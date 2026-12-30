"""Build only the Vulkan FSR 3.1 permutations used by Unbound, without SDK tools."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile


def reflect(words):
    """Read OpName and Binding decorations. The SDK matches bindings by name."""
    names, slots = {}, {}
    i = 5
    while i < len(words):
        count, op = divmod(words[i], 65536)
        if not count or i + count > len(words):
            raise ValueError('Malformed SPIR-V')
        if op == 5:
            names[words[i+1]] = b''.join(struct.pack('<I', w) for w in words[i+2:i+count]).split(b'\0')[0].decode()
        if op == 71 and words[i+2] == 33:
            slots[words[i+1]] = words[i+3]
        i += count
    return sorted((slot, names[key]) for key, slot in slots.items())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('dest', type=Path)
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1] / 'third_party/fsr3'
    src = root / 'src/backends/vk/shaders/fsr3upscaler'
    gpu = root / 'include/FidelityFX/gpu'
    passes = sorted(src.glob('*.glsl'))
    if len(passes) != 8:
        parser.error('incomplete FSR 3.1 shader set')
    body, table = [], []
    with tempfile.TemporaryDirectory() as tmp:
        for file in passes:
            name = file.stem.removeprefix('ffx_fsr3upscaler_').removesuffix('_pass')
            # Both SPD shaders in SDK 1.1.4 have empty SpdStoreH callbacks.
            fp32 = name == 'rcas' or name.endswith('_pyramid')
            for half in range(1 if fp32 else 2):
                for sharpen in range(2 if name == 'accumulate' else 1):
                    defines = dict(UPSAMPLE_SAMPLERS_USE_DATA_HALF=0, ACCUMULATE_SAMPLERS_USE_DATA_HALF=0,
                                   REPROJECT_SAMPLERS_USE_DATA_HALF=1, POSTPROCESSLOCKSTATUS_SAMPLERS_USE_DATA_HALF=0,
                                   UPSAMPLE_USE_LANCZOS_TYPE=2, REPROJECT_USE_LANCZOS_TYPE=0, HDR_COLOR_INPUT=1,
                                   LOW_RESOLUTION_MOTION_VECTORS=1, JITTERED_MOTION_VECTORS=0, INVERTED_DEPTH=0,
                                   APPLY_SHARPENING=sharpen)
                    spv = Path(tmp) / 'pass.spv'
                    subprocess.run(['glslang', '--quiet', '-V', '--target-env', 'vulkan1.2', '-S', 'comp',
                                    '-DFFX_GPU=1', '-DFFX_GLSL=1', '-DFFX_WAVE=1', f'-DFFX_HALF={half}',
                                    *(f'-DFFX_FSR3UPSCALER_OPTION_{k}={v}' for k, v in defines.items()),
                                    f'-I{gpu}', '-o', spv, file], check=True)
                    data = spv.read_bytes()
                    words = struct.unpack(f'<{len(data)//4}I', data)
                    key = name + ('_sharpen' if sharpen else '')
                    symbol = key + str(half)
                    bindings = reflect(words)
                    if any(not n.startswith(('r_', 'rw_', 's_', 'cb')) for _, n in bindings):
                        raise ValueError(bindings)
                    if len(bindings) > 20:
                        raise ValueError('Too many descriptors')
                    body.append(f'static const uint32_t {symbol}[] = {{')
                    body.extend(','.join(map(str, words[i:i+16])) + ',' for i in range(0, len(words), 16))
                    body.append('};')
                    fields = ','.join(f'{{{slot},L"{n}"}}' for slot, n in bindings)
                    table.append(f'  {{FFX_FSR3UPSCALER_PASS_{key.upper()}, {half}, {symbol}, sizeof({symbol}), {{{fields}}}}},')
    args.dest.write_text('\n'.join(body + ['static const Shader shaders[] = {'] + table + ['};', '']), encoding='ascii')


if __name__ == '__main__':
    main()
