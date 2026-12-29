"""CPU evaluation of fxc's actual ps_3_0 listing. Run after build.bat build_char.
Requires numpy and Pillow. No renderer, window, game assets or live captures.
"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image, ImageDraw, ImageFont


def quad_delta(x, axis):
    """Same derivative on both sides of a 2x2 pixel quad."""
    return np.repeat(np.diff(x, axis=axis).take(range(0, x.shape[axis], 2), axis), 2, axis)


@np.errstate(divide="ignore", invalid="ignore")
def evaluate(program, inputs, constants, samples):
    # This is deliberately limited to the straight-line instructions used by this PS.
    # Fail loudly if the shader changes. Registers have shape (4, height, width).
    regs = {k: np.float32(v).reshape(4, 1, 1) for k, v in constants.items()}
    regs.update(inputs)
    dims = (4, *samples["s2"].shape[1:])
    lanes = "xyzw"

    def read(s):
        key, _, mask = s.lstrip("-").partition(".")
        val = regs[key.removesuffix("_abs")]
        if mask:
            assert len(mask) in (1, 4)
            val = val[[lanes.index(c) for c in mask]]
        if key.endswith("_abs"):
            val = abs(val)
        return -val if s.startswith("-") else val

    for line in program:
        op, dest, *args = line.replace(",", "").split()
        if op == "def":
            regs[dest] = np.float32(args).reshape(4, 1, 1)
            continue
        if op.startswith("dcl"):
            assert dest.split(".")[0] in regs or dest in samples
            continue
        name, _, mask = dest.partition(".")
        if name not in regs:
            regs[name] = np.zeros(dims, np.float32)
        operation = op.removesuffix("_sat")
        if operation == "texld":
            assert args[0] == "v2"  # samples supplied analytically at the interpolated UV
            value = samples[args[1]]
        else:
            a, *rest = map(read, args)
            b, c = (rest + [None, None])[:2]
            value = {
                "mov": lambda: a, "mul": lambda: a * b, "add": lambda: a + b,
                "mad": lambda: a * b + c, "lrp": lambda: a * b + (1 - a) * c,
                "dp3": lambda: (a[:3] * b[:3]).sum(0, keepdims=True),
                "dp2add": lambda: (a[:2] * b[:2]).sum(0, keepdims=True) + c[:1],
                "cmp": lambda: np.where(a >= 0, b, c), "max": lambda: np.maximum(a, b),
                "frc": lambda: a - np.floor(a), "rsq": lambda: 1 / np.sqrt(abs(a[:1])),
                "rcp": lambda: 1 / a[:1], "dsx": lambda: quad_delta(a, 2),
                "dsy": lambda: quad_delta(a, 1),
            }[operation]()
        if op.endswith("_sat"):
            value = value.clip(0, 1)
        selected = [lanes.index(j) for j in mask or lanes]
        regs[name][selected] = np.broadcast_to(value, dims)[selected]
    assert np.isfinite(regs["oC0"]).all() and not regs["oC0"][3].any()
    return regs["oC0"][:3]


def unit(v):
    return v / np.maximum(1e-7, np.linalg.norm(v, axis=0))


def cross(a, b):
    return np.cross(a, b, axis=0)


def geometry():
    y, x = np.mgrid[:264, :480].astype(np.float32) + .5
    cylinder = x > 255
    u = np.where(cylinder, (x - 362) / 80, (x - 132) / 108)
    z = (132 - y) / 108
    visible = np.where(cylinder, (abs(u) < 1) & (abs(z) < 1), u*u + z*z < 1)
    u = u.clip(-.99999, .99999)
    h = np.where(cylinder, 0, z)
    front = np.sqrt(np.maximum(0, 1 - u*u - h*h))
    n = unit(np.stack([u, -front, h]))
    t = unit(np.stack([front, u, x*0]))
    b = cross(n, t)
    uv = np.stack([np.arctan2(u, front) * .067, z * .073])
    # A synthetic low-frequency embossed normal field beneath the thread detail.
    dx = .12 * np.sin(uv[0]*141 + np.cos(uv[1]*66))
    dy = .07 * np.cos(uv[1]*119 + np.sin(uv[0]*89))
    m = unit(np.stack([dx, dy, np.ones_like(x)]))
    world = unit(t*m[0] + b*m[1] + n*m[2])
    one = np.ones_like(x)
    eye = -np.stack([t[1], b[1], n[1]]) * 68
    inputs = {"v0": np.stack([*(.5*n + .5), one]), "v1": np.stack([*(.5*t + .5), one]),
              "v2": np.stack([*uv, one, one]), "v3": np.stack([*eye, one])}
    return inputs, np.stack([*(.5*m + .5), one]), world, visible, cylinder, z


def preview(folder):
    header = (folder / "shaders" / "character_light.h").read_text()
    shader = header.split("ps_3_0\n")[1].split("// approximately")[0].strip().splitlines()
    inputs, sample, normal, visible, cylinder, z = geometry()
    skin = cylinder & (z > .12)
    rgb = lambda v: np.float32(v)[:, None, None]
    base = np.where(skin, rgb([.46, .24, .16]), np.where(cylinder, rgb([.13, .009, .006]), rgb([.021, .026, .034])))
    samples = {"s2": sample, "s3": np.stack([*base, np.ones_like(z)])}
    palette = [
        ("outdoor", "Bright outdoor", [.76, .81, .93], [-.63, -.41, .81], .54),
        ("green", "Green room", [.108, .32, .177], [.74, -.50, .32], .48),
        ("corridor", "Dark corridor", [.012, .009, .007], [-.71, .11, .42], .32),
    ]
    constants = {"c0": [0]*4, "c9": [1, 0, 0, 0], "c10": [0, 1, 0, 0], "c11": [0, 0, 1, 0]}

    def run(response, vertices=inputs):
        return evaluate(shader, vertices, dict(constants, c20=response), samples)

    def text(draw, pos, message, size=16):
        draw.text(pos, message, font=ImageFont.truetype("segoeui.ttf", size), fill="#ecf2f5")

    panels = []
    for name, title, dc, direction, contrast in palette:
        light = unit(np.float32(direction))
        constants["c2"] = [*dc, 0]
        for k, channel in zip(("c3", "c5", "c7"), dc):
            constants[k] = [*(channel * contrast * light[[1, 2, 0]] * [-1, 1, -1]), 0]
        cloth = run([1, 1, 0, 1])
        glove = run([1, .8, 0, 1])
        wrapped = run([1, 0, 1, 1])
        delta = np.where(skin, wrapped, np.where(cylinder, glove, cloth))
        assert delta.min() >= 0
        # Synthetic stock diffuse, DC and first band only, with the same exposure on both sides.
        nl = (normal * rgb(light)).sum(0)
        before = base * rgb(dc) * np.maximum(0, .88622755 + 1.023327 * contrast * nl)
        after = before + delta
        panel = Image.new("RGB", (966, 305), "#171d23")
        draw = ImageDraw.Draw(panel)
        text(draw, (14, 8), title + "     /     Before")
        text(draw, (500, 8), "Character lighting     /     Strength 1")
        for i, linear in enumerate([before, after]):
            display = np.where(linear < .0031308, linear * 12.92, 1.055 * linear**(1/2.4) - .055)
            image = np.where(visible, display, rgb([.215, .235, .25]))
            panel.paste(Image.fromarray(np.uint8((image.clip(0, 1)*255).round().transpose(1, 2, 0))), (486*i, 41))
        sphere = visible & ~cylinder
        def luma(a):
            return (a * rgb([.2126, .7152, .0722])).sum(0)[sphere].mean()
        print(f"{title}: linear sphere mean {luma(before):.6f} -> {luma(after):.6f}, peak added RGB {delta[:,visible].max():.6f}")
        panel.save(folder / f"character_{name}.png")
        panels.append(panel)
    assert not run([0, 1, 0, 1]).any()
    assert np.allclose(run([2, 1, 0, 1]), cloth * 2)
    far = {**inputs, "v3": inputs["v3"] * 4}
    # A half-period phase shift moves every thread, but cannot change a distant pixel.
    def shift(v):
        shifted = v["v2"].copy()
        shifted[:2] += .5 / 192
        return {**v, "v2": shifted}
    assert np.array_equal(run([1, 1, 0, 1], far), run([1, 1, 0, 1], shift(far)))
    assert not np.array_equal(cloth, run([1, 1, 0, 1], shift(inputs)))
    assert np.array_equal(wrapped, run([1, 0, 1, 1], shift(inputs)))
    # At grazing angles the thread spacing alone should suppress the pattern.
    dense = {**inputs, "v2": inputs["v2"] * 4}
    assert np.array_equal(run([1, 1, 0, 1], dense), run([1, 1, 0, 1], shift(dense)))
    constants["c0"] = [1]*4
    assert not run([1, 1, 0, 1]).any()
    constants["c0"] = [0]*4
    for k in ("c3", "c5", "c7"):
        constants[k] = [0]*4
    assert run([1, 1, 0, 1]).max() > 0
    constants["c2"] = [0]*4
    assert not run([1, 1, 0, 1]).any() and not run([1, 0, 1, 0]).any()
    sheet = Image.new("RGB", (966, 972), "#171d23")
    text(ImageDraw.Draw(sheet), (14, 9), "Synthetic SH lighting     /     Uniform, skin and glove     /     Fixed exposure", 19)
    for i, panel in enumerate(panels):
        sheet.paste(panel, (0, 41 + i * 310))
    sheet.save(folder / "character_comparison.png")
    print("Zero light, off, double strength, isotropic light, material mask, alpha and both detail fades passed")


if __name__ == "__main__":
    preview(Path(sys.argv[1] if len(sys.argv) > 1 else "build_char"))
