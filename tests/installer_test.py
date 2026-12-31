r"""End-to-end test suite for the Mirror's Edge Unbound installer (installer/).

Never touches the real game folder. Builds real installer executables with dummy
payloads into a temporary directory via installer/build.bat and exercises:
  1. Fresh install + manifest + PhysXLoader.dll / PhysXLocal/PhysXLoader.dll untouched
  2. Unsupported MirrorsEdge.exe checksum refused (no files modified)
  3. Update preserving user-modified unbound.ini settings + non-overwriting backups
  4. Install over Framerate Independence mod (dinput8.dll + framerate-mod.ini) & restore
  5. Install over unknown dinput8.dll & restore
  6. Clean uninstall
  7. Uninstall after user modified installed files / added unexpected files / corrupted backup
  8. Repair of missing & corrupted installed files (preserving unbound.ini)
  9. Interrupted install (TerminateProcess between steps 1/2/3) + recovery via Repair & Uninstall
 10. Read-only files across install, update, repair, and uninstall
 11. Long (> 280 chars) and non-ASCII Unicode paths across full lifecycle
 12. Passing Binaries\ directly to /dir and verifying no stray registry entry by default
 13. Nothing of the player's is lost (nothing_is_lost): settings after repair and uninstall, kills at every step of an update,
     files held open, two setups at once, unreadable records, a newer version of the other mod, city.exe taken away
 14. All parts selections, licence notices, other mod messages and file safety

Usage:
  python tests/installer_test.py [path to verified MirrorsEdge.exe]
  (or set UNBOUND_EXE or UNBOUND_GAME)
"""

import ctypes
import configparser
import _winapi
import hashlib
import json
import os
from pathlib import Path
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import time
import winreg

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VERIFIED_SHA256 = "a0f653b63b299d5d3899b8b4fa6e4d47eeb390bf26b1f020710482eabfe297f0"
PACK_VERSION = int(Path(REPO_ROOT, "tools", "city", "city_version.h").read_text().split("UB_CITY_PACK_VERSION")[1].split()[0])

FILE_ATTRIBUTE_READONLY = 0x1
_k32 = ctypes.WinDLL("kernel32", use_last_error=True)


def ext_path(p: str) -> str:
    p = os.path.abspath(p)
    if p.startswith("\\\\?\\"):
        return p
    if p.startswith("\\\\"):
        return "\\\\?\\UNC\\" + p[2:]
    return "\\\\?\\" + p


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(ext_path(path), "rb") as f:
        while True:
            chunk = f.read(65536)
            if not chunk:
                break
            h.update(chunk)
    return h.hexdigest()


def read_bytes(path: str) -> bytes:
    with open(ext_path(path), "rb") as f:
        return f.read()


def write_bytes(path: str, data: bytes) -> None:
    os.makedirs(ext_path(os.path.dirname(path)), exist_ok=True)
    if os.path.exists(ext_path(path)):
        clear_readonly(path)
    with open(ext_path(path), "wb") as f:
        f.write(data)


def set_readonly(path: str) -> None:
    ep = ext_path(path)
    attrs = _k32.GetFileAttributesW(ep)
    assert attrs != 0xFFFFFFFF, f"GetFileAttributesW failed for {path}"
    ok = _k32.SetFileAttributesW(ep, attrs | FILE_ATTRIBUTE_READONLY)
    assert ok, f"SetFileAttributesW(+R) failed for {path}"


def clear_readonly(path: str) -> None:
    ep = ext_path(path)
    attrs = _k32.GetFileAttributesW(ep)
    if attrs != 0xFFFFFFFF and (attrs & FILE_ATTRIBUTE_READONLY):
        _k32.SetFileAttributesW(ep, attrs & ~FILE_ATTRIBUTE_READONLY)


def rmtree_safe(path: str) -> None:
    ep = ext_path(path)
    if not os.path.exists(ep):
        return
    for root, dirs, files in os.walk(ep, topdown=False):
        for name in files:
            p = os.path.join(root, name)
            _k32.SetFileAttributesW(p, 0x80)  # FILE_ATTRIBUTE_NORMAL
            os.remove(p)
        for name in dirs:
            p = os.path.join(root, name)
            _k32.SetFileAttributesW(p, 0x80)
            os.rmdir(p)
    _k32.SetFileAttributesW(ep, 0x80)
    os.rmdir(ep)


def make_fake_game(root: str, verified_exe_src: str, *, valid_exe: bool = True, with_physx: bool = True) -> str:
    bins = os.path.join(root, "Binaries")
    os.makedirs(ext_path(bins), exist_ok=True)
    dst_exe = os.path.join(bins, "MirrorsEdge.exe")
    if valid_exe:
        shutil.copyfile(ext_path(verified_exe_src), ext_path(dst_exe))
    else:
        write_bytes(dst_exe, b"FAKE_UNSUPPORTED_MIRRORSEDGE_EXE_GOG_OR_PATCHED")
    if with_physx:
        write_bytes(os.path.join(bins, "PhysXLoader.dll"), b"UNHOBBLEX_PHYSX_LOADER_DO_NOT_TOUCH")
        write_bytes(os.path.join(bins, "PhysXLocal", "PhysXLoader.dll"), b"STOCK_PHYSX_LOCAL_DO_NOT_TOUCH")
    return bins


def run_inst(exe: str, args: list[str], env_extra: dict[str, str] | None = None) -> subprocess.CompletedProcess:
    env = os.environ.copy()
    if env_extra:
        env.update(env_extra)
    return subprocess.run([exe, *args], capture_output=True, text=True, encoding="utf-8", errors="replace", env=env, timeout=60)


def build_test_installer(out_dir: str, name: str, dinput: bytes, dxvk: bytes, ini: bytes, city: bytes) -> str:
    p_dir = os.path.join(out_dir, f"payload_{name}")
    os.makedirs(p_dir, exist_ok=True)
    p_din = os.path.join(p_dir, "dinput8.dll")
    p_dxv = os.path.join(p_dir, "d3d9.dll")
    p_ini = os.path.join(p_dir, "unbound.ini")
    write_bytes(p_din, dinput)
    write_bytes(p_dxv, dxvk)
    write_bytes(os.path.join(p_dir, "city.exe"), city)
    write_bytes(p_ini, ini)
    out_exe = os.path.join(out_dir, f"build_{name}", f"UnboundSetup_{name}.exe")
    res = subprocess.run(
        ["cmd", "/c", r"installer\build.bat", p_din, p_dxv, p_ini, out_exe, os.path.join(p_dir, "city.exe"), "test"],
        cwd=REPO_ROOT, capture_output=True, text=True, encoding="utf-8", errors="replace",
    )
    assert res.returncode == 0, f"installer/build.bat failed:\nSTDOUT:\n{res.stdout}\nSTDERR:\n{res.stderr}"
    assert os.path.isfile(out_exe), f"Expected built installer at {out_exe}"
    return out_exe


def load_manifest(bins: str) -> dict:
    p = os.path.join(bins, "unbound_backup", "manifest.json")
    return json.loads(read_bytes(p).decode("utf-8"))


def assert_physx_untouched(bins: str) -> None:
    assert read_bytes(os.path.join(bins, "PhysXLoader.dll")) == b"UNHOBBLEX_PHYSX_LOADER_DO_NOT_TOUCH"
    assert read_bytes(os.path.join(bins, "PhysXLocal", "PhysXLoader.dll")) == b"STOCK_PHYSX_LOCAL_DO_NOT_TOUCH"


def check_hkcu_uninstall_absent() -> bool:
    try:
        k = winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Uninstall\MirrorsEdgeUnbound")
        winreg.CloseKey(k)
        return False
    except FileNotFoundError:
        return True


class held:
    """Another program has the file open. share: 0 nobody else may read it, 1 others may only read."""
    def __init__(self, path: str, share: int = 0):
        self.args = (ext_path(path), 0x80000000, share, None, 3, 0, None)

    def __enter__(self):
        _k32.CreateFileW.restype = ctypes.c_void_p
        self.h = _k32.CreateFileW(*self.args)
        assert self.h != ctypes.c_void_p(-1).value, ctypes.get_last_error()

    def __exit__(self, *_):
        _k32.CloseHandle(ctypes.c_void_p(self.h))


class paused:
    """An installer that stands still after a step (step * 10: between writing the file of that step and looking at it) until go() or kill()."""
    def __init__(self, exe: str, action: str, game: str, step: int, *more: str):
        self.marker = os.path.join(os.path.dirname(game), f"pause_{os.path.basename(game)}_{step}.txt")
        self.p = subprocess.Popen([exe, "/quiet", action, "/dir", game, *more], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                  env={**os.environ, "UNBOUND_TEST_PAUSE_STEP": str(step), "UNBOUND_TEST_PAUSE_MARKER": self.marker})
        deadline = time.time() + 15
        while not os.path.exists(self.marker):
            assert self.p.poll() is None, f"Installer exited before reaching step {step}"
            assert time.time() < deadline, f"Timed out waiting for pause at step {step}"
            time.sleep(0.02)

    def go(self) -> tuple[int, str]:
        os.remove(self.marker)
        out = self.p.communicate(timeout=30)[0].decode("utf-8", "replace")
        return self.p.returncode, out

    def kill(self) -> None:
        self.p.kill()
        self.p.communicate()


def nothing_is_lost(work: str, verified_exe: str, v1: tuple, v2: tuple, cache: str, pack: bytes) -> None:
    """v1, v2: installer, dinput8.dll, d3d9.dll, unbound.ini, city.exe"""
    names = ("dinput8.dll", "unbound/d3d9.dll", "unbound.ini", "city.exe")
    other = b"DLL OF ANOTHER MOD"

    def game(name: str, **files: bytes) -> tuple[str, str]:
        g = os.path.join(work, name)
        b = make_fake_game(g, verified_exe)
        for f, data in files.items():
            write_bytes(os.path.join(b, f + (".ini" if f == "unbound" else ".exe" if f == "city" else ".dll")), data)
        return g, b

    def run(v: tuple, action: str, g: str, *more: str, expect: int = 0) -> str:
        r = run_inst(v[0], ["/quiet", action, "/dir", g, *more])
        assert r.returncode == expect, f"{action} gave {r.returncode}, not {expect}: {r.stdout} {r.stderr}"
        return r.stdout + r.stderr

    def there(b: str) -> dict:
        return {n: read_bytes(os.path.join(b, n)) for n in names if os.path.exists(ext_path(os.path.join(b, n)))}

    def tree(b: str) -> dict:
        return {os.path.join(d, f): read_bytes(os.path.join(d, f)) for d, _, fs in os.walk(b) for f in fs}

    def menu(b: str, value: bytes = b"165") -> bytes:  # as Save Settings does it
        ini = os.path.join(b, "unbound.ini")
        assert _k32.WritePrivateProfileStringA(b"Rate", b"Limit", value, ini.encode())
        return read_bytes(ini)

    # Settings survive repair or update and then uninstall. A file without any goes.
    for i, runs in enumerate([[(v1, "/repair")], [(v1, "/install")], [(v2, "/install")], [(v1, "/repair"), (v2, "/install"), (v2, "/repair")]]):
        g, b = game(f"t11_{i}")
        run(v1, "/install", g)
        for v, action in runs:
            run(v, action, g)
        assert run(runs[-1][0], "/uninstall", g) and there(b) == {}, there(b)
        run(v1, "/install", g)
        menu(b)
        for v, action in runs:
            run(v, action, g)
        run(runs[-1][0], "/uninstall", g)
        assert list(there(b)) == ["unbound.ini"] and b"Limit=165" in there(b)["unbound.ini"], there(b)
    print("PASS 11: settings survive repair, update and uninstall")

    # An update that is killed anywhere, between writing a file and looking at it as well.
    for step in (1, 20, 2, 30, 3, 40, 4, 50, 5, 60, 6):
        for action in ("/uninstall", "/install"):
            g, b = game(f"t12_{step}{action[1]}", dinput8=other)
            run(v1, "/install", g)
            menu(b)
            paused(v2[0], "/install", g, step).kill()
            run(v2, action, g)
            if action == "/install":
                now = there(b)
                assert b"Limit=165" in now["unbound.ini"] and [now[n] for n in names if n != "unbound.ini"] == [v2[1], v2[2], v2[4]], step
                run(v2, "/uninstall", g)
            assert set(there(b)) == {"dinput8.dll", "unbound.ini"} and there(b)["dinput8.dll"] == other and b"Limit=165" in there(b)["unbound.ini"], (step, action, there(b))
    # A scanner has the new file open for a moment.
    g, b = game("t12_scan", dinput8=other)
    p = paused(v1[0], "/install", g, 30)
    with held(os.path.join(b, "dinput8.dll")):
        os.remove(p.marker)
        time.sleep(0.4)
    assert p.p.wait(timeout=30) == 0
    p.p.stdout.close()
    print("PASS 12: an update can be killed at every step, a scanner does not stop an install")

    # Uninstall while a file is open: what is left goes the next time, and Unbound counts as installed until then.
    for name, share in (("dinput8.dll", 1), ("dinput8.dll", 0), ("backup", 0)):
        g, b = game(f"t13_{name[0]}{share}", dinput8=other)
        run(v1, "/install", g)
        path = name if name != "backup" else os.path.join("unbound_backup", load_manifest(b)["backups"][0]["backup_path"])
        with held(os.path.join(b, path), share):
            assert "again" in run(v1, "/uninstall", g, expect=1)
        assert "UnboundInstalled: yes" in run_inst(v1[0], ["/check", "/dir", g]).stdout
        run(v1, "/uninstall", g)
        assert there(b) == {"dinput8.dll": other}, there(b)
        assert load_manifest(b)["installed"] is False
    print("PASS 13: an uninstall with a file in use can be finished later")

    # Files from before Unbound come back, also when the first try to install failed, and always the newest ones.
    mine = b"[Rate]\r\nLimit=240\r\n; made by hand\r\n"
    g, b = game("t14_first", dinput8=other, unbound=mine, city=b"another program")
    with held(os.path.join(b, "dinput8.dll")):
        run(v1, "/install", g, expect=1)
    run(v1, "/install", g)
    assert b"Limit=240" in there(b)["unbound.ini"]
    run(v1, "/uninstall", g)
    assert there(b) == {"dinput8.dll": other, "unbound.ini": mine, "city.exe": b"another program"}, there(b)
    g, b = game("t14_newer", dinput8=other)
    run(v1, "/install", g)
    write_bytes(os.path.join(b, "dinput8.dll"), b"NEWER DLL")
    run(v2, "/install", g)
    run(v2, "/uninstall", g)
    assert there(b) == {"dinput8.dll": b"NEWER DLL"}
    run(v1, "/install", g)
    write_bytes(os.path.join(b, "dinput8.dll"), b"NEWEST DLL")
    for _ in range(2):
        run(v1, "/uninstall", g)
        assert there(b) == {"dinput8.dll": b"NEWEST DLL"}
        run(v1, "/install", g)
    print("PASS 14: the newest files from before Unbound come back")

    # Records that cannot be read stop everything, and one setup works at a time.
    g, b = game("t15", dinput8=other)
    run(v1, "/install", g)
    before = tree(b)
    with held(os.path.join(b, "unbound_backup", "manifest.json")):
        run(v2, "/install", g, expect=1)
        run(v2, "/uninstall", g, expect=6)
    assert tree(b) == before
    pending = os.path.join(b, "unbound_backup", "pending.json")
    write_bytes(pending, b"{ damaged")
    before = tree(b)
    run(v2, "/repair", g, expect=1)
    run(v2, "/uninstall", g, expect=6)
    assert tree(b) == before
    os.remove(pending)
    p = paused(v2[0], "/install", g, 2)
    for action in ("/install", "/uninstall"):
        assert "Another setup" in run(v1, action, g, expect=1)
    assert p.go()[0] == 0
    assert there(b) == dict(zip(names, v2[1:]))
    run(v2, "/uninstall", g)
    assert there(b) == {"dinput8.dll": other}
    run(v1, "/install", g)
    before = tree(b)
    with held(os.path.join(b, "unbound.ini")):
        run(v1, "/install", g, expect=1)
    assert {f: d for f, d in tree(b).items() if "unbound_backup" not in f} == {f: d for f, d in before.items() if "unbound_backup" not in f}
    print("PASS 15: unreadable records and a second setup change nothing")

    # city.exe is no condition for the rest.
    g, b = game("t16_held")
    run(v1, "/install", g)
    with held(os.path.join(b, "city.exe"), 1):
        assert "WARNING: city.exe" in run(v2, "/install", g)
    assert there(b) == dict(zip(names, (*v2[1:4], v1[4])))
    run(v2, "/uninstall", g)
    assert there(b) == {}
    g, b = game("t16_taken")
    p = paused(v1[0], "/install", g, 60)
    os.remove(os.path.join(b, "city.exe"))
    code, out = p.go()
    assert code == 0 and "WARNING: city.exe" in out, out
    assert there(b) == dict(zip(names[:3], v1[1:4])) and load_manifest(b)["installed"]
    run(v1, "/repair", g)
    assert there(b)["city.exe"] == v1[4]
    # Files only a newer version has, and the setup behind the entry in the Windows settings. (Never uninstall here: that would remove a real entry.)
    write_bytes(os.path.join(b, "future.bin"), b"future")
    m = load_manifest(b)
    m["installed_files"].append({"path": "future.bin", "size": 6, "sha256": sha256_bytes(b"future"), "date": "2027-01-01T00:00:00Z"})
    write_bytes(os.path.join(b, "unbound_backup", "manifest.json"), json.dumps(m).encode())
    run(v2, "/install", g)
    assert not os.path.exists(os.path.join(b, "unbound_backup", "UnboundSetup.exe"))
    run(v2, "/uninstall", g)
    assert there(b) == {} and not os.path.exists(os.path.join(b, "future.bin"))
    g, b = game("t16_entry")
    run(v1, "/install", g)
    m = load_manifest(b)
    m["uninstall_reg_hive"] = "HKCU"
    write_bytes(os.path.join(b, "unbound_backup", "manifest.json"), json.dumps(m).encode())
    run(v2, "/install", g)
    assert read_bytes(os.path.join(b, "unbound_backup", "UnboundSetup.exe")) == read_bytes(v2[0])
    print("PASS 16: city.exe is optional, records of other versions stay")

    # The prepared maps: a second chance, a word when they stay, and only what is ours.
    g, b = game("t17")
    run(v1, "/install", g)
    shutil.rmtree(cache)
    parent, real = os.path.dirname(cache), os.path.join(work, "elsewhere")
    os.rename(parent, real)
    write_bytes(os.path.join(real, "city", "edge.pack"), pack)
    _winapi.CreateJunction(real, parent)
    assert "somewhere else" in run(v1, "/uninstall", g, "/remove-city-cache")
    assert read_bytes(os.path.join(cache, "edge.pack")) == pack
    os.rmdir(parent)
    os.rename(real, parent)
    run(v1, "/uninstall", g, expect=6)
    foreign, old, newer = bytearray(pack), bytearray(pack[:40]), bytearray(pack)
    foreign[200:204] = b"mine"
    old[8] = 1
    newer[8] = PACK_VERSION + 1
    for name, data in (("mall.pack", foreign), ("mall.pack.12-0.new", old), ("boat.pack", newer)):
        write_bytes(os.path.join(cache, name), bytes(data))
    run(v1, "/uninstall", g, "/remove-city-cache")
    assert sorted(os.listdir(cache)) == ["boat.pack", "mall.pack", "mall.pack.12-0.new"]
    shutil.rmtree(cache)
    assert "No prepared maps" in run(v1, "/uninstall", g, "/remove-city-cache")
    print("PASS 17: prepared maps can be removed later, nothing stays without a word")


PART_NAMES = ("FrameRate", "Performance", "Graphics", "Glass", "Interface", "Sound")
PART_INI = b"[Parts]\r\n" + b"".join(name.encode() + b"=1\r\n" for name in PART_NAMES) + b"\r\n"


def parts_tests(work: str, verified_exe: str, setup: str, update: str) -> None:
    game = os.path.join(work, "t18_parts")
    bins = make_fake_game(game, verified_exe)
    ini = os.path.join(bins, "unbound.ini")
    manifest = os.path.join(bins, "unbound_backup", "manifest.json")
    pending = os.path.join(bins, "unbound_backup", "pending.json")
    city = os.path.join(bins, "city.exe")
    renderer = os.path.join(bins, "unbound", "d3d9.dll")

    def run(*args, expect=0, exe=setup):
        r = run_inst(exe, ["/quiet", "/dir", game, *args])
        assert r.returncode == expect, (args, r.returncode, r.stdout, r.stderr)
        return r.stdout + r.stderr

    graphics = ("unbound/upscale64.exe", "unbound/amd_fidelityfx_loader_vk.dll",
                "unbound/amd_fidelityfx_upscaler_vk.dll")
    stock = os.path.join(bins, "OpenAL32.dll")
    write_bytes(stock, b"original router")

    def verify(mask, custom=False):
        assert read_bytes(stock) == b"original router"
        m = load_manifest(bins)
        assert m["installed"] and m["parts"] == mask and not os.path.exists(pending)
        values = configparser.ConfigParser(interpolation=None)
        values.read_string(read_bytes(ini).decode())
        for i, name in enumerate(PART_NAMES):
            assert values.getint("Parts", name) == ((mask >> i) & 1), (mask, name)
        assert values.getint("Rate", "Limit") == (165 if custom else 0)
        expected = {"dinput8.dll", "unbound.ini", "unbound/LICENSES.txt"}
        if mask & 32:
            expected.update(("unbound/OpenAL32.dll", "unbound/sound.conf"))
        if mask & 4:
            expected.add("city.exe")
            expected.update(graphics)
        if mask & (1 | 2 | 4 | 16):
            expected.add("unbound/d3d9.dll")
        assert {f["path"] for f in m["installed_files"]} == expected
        for name in (*graphics, "city.exe", "unbound/d3d9.dll", "unbound/OpenAL32.dll", "unbound/sound.conf"):
            assert os.path.exists(os.path.join(bins, name)) == (name in expected)
        for f in m["installed_files"]:
            if not custom or f["path"] != "unbound.ini":
                assert sha256_file(os.path.join(bins, f["path"])) == f["sha256"]

    for args in (["/parts"], ["/parts", ""], ["/parts", "glass,"], ["/parts", "unknown"],
                 ["/parts", "glass,glass"], ["/parts", "all,graphics"], ["/parts", "all", "/parts", "none"],
                 ["/parts", "all", "/repair"], ["/uninstall", "/parts", "none"], ["/check", "/parts", "all"]):
        run(*args, expect=1)
        assert not os.path.exists(ini) and not os.path.exists(manifest)
    assert "/parts" in run("/help")
    # A truncated UTF-16 file must not turn a core-only choice into all parts.
    truncated = b"\xff\xfe[\x00R"
    write_bytes(ini, truncated)
    run("/install", "/parts", "none", expect=1)
    assert read_bytes(ini) == truncated and not os.path.exists(pending)
    assert not os.path.exists(os.path.join(bins, "dinput8.dll"))
    os.remove(ini)
    for mask in range(1 << len(PART_NAMES)):
        selected = ",".join(n.lower() for i, n in enumerate(PART_NAMES) if mask & (1 << i)) or "none"
        run("/install", "/parts", selected)
        verify(mask)
    run("/parts", "GlAsS")
    verify(8)
    os.remove(ini)
    run("/repair")
    verify(8)
    run("/install", exe=update)
    verify(8)
    run("/parts", "all", exe=update)
    verify(63)
    run("/uninstall")
    assert not os.path.exists(ini)
    assert read_bytes(stock) == b"original router"
    companion = os.path.join(bins, "unbound", "OpenAL32.dll")
    write_bytes(companion, b"prior library")
    run("/parts", "Sound")
    os.remove(companion)
    run("/repair")
    verify(32)
    run("/parts", "none")
    assert read_bytes(companion) == b"prior library"
    run("/uninstall")
    assert read_bytes(stock) == b"original router" and read_bytes(companion) == b"prior library"
    os.remove(companion)
    # Repair, removal and interrupted writes must cover all three files.
    original = b"pre-existing file"
    for name in graphics:
        write_bytes(os.path.join(bins, name), original)
    run("/parts", "Graphics")
    verify(4)
    for name in graphics:
        os.remove(os.path.join(bins, name))
    report = run("/check")
    assert all(os.path.basename(name) in report for name in graphics)
    run("/repair")
    verify(4)
    assert "Run Repair for" not in run("/check")
    run("/parts", "FrameRate")
    assert os.path.exists(renderer)
    run("/uninstall")
    for name in graphics:
        assert read_bytes(os.path.join(bins, name)) == original
        os.remove(os.path.join(bins, name))
    paused(setup, "/install", game, 120, "/parts", "Graphics").kill()
    run("/repair")
    verify(4)
    run("/uninstall")
    assert all(not os.path.exists(os.path.join(bins, name)) for name in graphics)
    print("PASS FSR 4: Graphics files checked, repaired, recovered and originals restored")
    print("PASS 18: all 64 choices, invalid lists, update, repair without INI and clean uninstall")

    run()
    old = load_manifest(bins)
    old.pop("parts")
    old["installer_version"] = "1.1.0"
    write_bytes(manifest, json.dumps(old).encode())
    write_bytes(ini, read_bytes(ini).replace(PART_INI, b"").replace(b"Limit=0", b"Limit=165"))
    assert b"[Parts]" not in read_bytes(ini)
    assert "downgrade" not in run("/install", exe=update).lower()
    verify(63, True)
    assert load_manifest(bins)["installer_version"] != old["installer_version"]
    write_bytes(ini, read_bytes(ini).replace(b"Graphics=1", b"Graphics=0"))
    run("/repair")
    verify(59, True)
    run("/install", "/reset-ini")
    verify(59)
    run("/uninstall")
    print("PASS 19: pre-Parts update, manual choice, Repair and reset")

    # Resume both before and after the INI write. A second interruption
    # after restoring the old files must leave them intact on uninstall.
    for step in (1, 20, 30, 50, 7, 8):
        write_bytes(city, b"older city")
        write_bytes(renderer, b"older renderer")
        run("/parts", "all")
        write_bytes(ini, read_bytes(ini).replace(b"Limit=0", b"Limit=165"))
        paused(update, "/install", game, step, "/parts", "glass").kill()
        assert json.loads(read_bytes(pending))["parts"] == 8
        if step != 8:
            run("/repair", exe=update)
            assert load_manifest(bins)["parts"] == 8 and b"Graphics=0" in read_bytes(ini)
        run("/uninstall")
        assert read_bytes(city) == b"older city" and read_bytes(renderer) == b"older renderer"
        assert b"Limit=165" in read_bytes(ini)
        for path in (city, renderer, ini):
            os.remove(path)
    run("/parts", "glass")
    paused(update, "/install", game, 40, "/parts", "all").kill()
    run("/repair", exe=update)
    verify(63)
    with held(renderer):
        run("/parts", "glass", expect=1, exe=update)
        assert os.path.exists(pending)
    run("/repair", exe=update)
    verify(8)
    run("/parts", "graphics", exe=update)
    write_bytes(city, b"changed")
    assert "kept" in run("/parts", "glass", exe=update)
    run("/uninstall")
    assert read_bytes(city) == b"changed" and not os.path.exists(renderer)
    print("PASS 20: interrupted removal, restoration, adding parts, held and modified files")


def notice_tests(work, verified_exe, setup, update):
    root = Path(REPO_ROOT)
    sys.path.insert(0, str(root / "tools"))
    try:
        from notices import licence_files, licence_text
        from public_check import SETUP_ASSETS, plain_icon, plain_png
        from release import inspect, package
    finally:
        sys.path.pop(0)
    sources = [root / "LICENSE", root / "CREDITS.md", *sorted((root / "LICENSES").glob("*.txt"))]
    for name, expected in SETUP_ASSETS.items():
        data = (root / name).read_bytes()
        assert hashlib.sha256(data).hexdigest() == expected, name
        if name.endswith((".png", ".ico")):
            check = plain_png if name.endswith(".png") else plain_icon
            assert check(data) and not check(data + b"trailing data"), name
            assert not check(data.replace(b"IDAT", b"tEXt", 1)), name
        else:
            assert data in read_bytes(setup), name
    # A pair of adjacent HIGHLOW relocations can resemble a drive prefix.
    inspect('proxy.dll', b'MZ' + bytes.fromhex('43 3a 5c 3a'))
    for path in [b'C:\\', b'c:\\private', b'C:\\folder', 'C:\\file'.encode('utf-16-le')]:
        try:
            inspect('proxy.dll', b'MZ' + path)
        except ValueError as error:
            assert 'drive path' in str(error)
        else:
            raise AssertionError('missed a local path')
    files = licence_files()
    assert b"Copyright 2020 The Archivo Project Authors" in files["LICENSES/Archivo.txt"]
    assert b"No reverse engineering, decompilation, or disassembly" in files["LICENSES/FidelityFX-FSR4.txt"]
    text = licence_text(files)
    assert files["CREDITS.md"] == sources[1].read_bytes()
    assert all(source.read_bytes() in text for source in sources)
    assert text in read_bytes(setup) and text in read_bytes(update)
    scratch = Path(work) / "notices"
    (scratch / "LICENSES").mkdir(parents=True)
    for source in sources:
        shutil.copyfile(source, scratch / source.relative_to(root))
    assert licence_files(scratch) == files
    for source in sources:
        copy = scratch / source.relative_to(root)
        copy.unlink()
        try:
            licence_files(scratch)
            raise AssertionError(f"Missing notice accepted: {source.name}")
        except (FileNotFoundError, ValueError) as error:
            assert source.name in str(error)
        shutil.copyfile(source, copy)
    amd = scratch / "LICENSES" / "FidelityFX-FSR4.txt"
    full = amd.read_bytes()
    amd.write_bytes(full[:full.rindex(b"DISCLAIMER:")])
    try:
        licence_files(scratch)
        raise AssertionError("Missing AMD disclaimer accepted")
    except ValueError as error:
        assert amd.name in str(error)
    amd.write_bytes(full)
    (scratch / "LICENSES" / "New.txt").write_bytes(b"New library notice")
    assert b"New library notice" in licence_text(licence_files(scratch))
    # A release with all four binary/config inputs but stale notices must stop before packaging.
    (scratch / "dinput8.dll").write_bytes(b"proxy")
    (scratch / "city.exe").write_bytes(b"city")
    payload = b"proxy city renderer " + (root / "unbound.ini").read_bytes()
    (scratch / "UnboundSetup.exe").write_bytes(payload + text[:-1])
    try:
        package(scratch, scratch / "out", b"renderer", files)
        raise AssertionError("Release accepted incomplete notices")
    except ValueError as error:
        assert "licence" in str(error), error
    assert not (scratch / "out").exists()
    print("PASS 21: every licence and credits required, new texts included, stale installer refused")

    game = os.path.join(work, "t22_notices")
    bins = Path(make_fake_game(game, verified_exe))
    path = bins / "unbound" / "LICENSES.txt"
    path.parent.mkdir()
    before = b"Player's original file"
    path.write_bytes(before)

    def run(action, *args, exe=setup, expect=0):
        r = run_inst(exe, ["/quiet", action, "/dir", game, *args])
        assert r.returncode == expect, (r.returncode, r.stdout, r.stderr)
        return r.stdout + r.stderr

    with held(str(path), 1):
        # Windows can report denied access or a sharing violation on rename.
        r = run_inst(setup, ["/quiet", "/install", "/dir", game, "/parts", "none"])
        assert r.returncode in (1, 5) and "LICENSES.txt" in r.stderr, r
        assert path.read_bytes() == before and not (bins / "dinput8.dll").exists()
    run("/repair")
    assert path.read_bytes() == text and load_manifest(bins)["parts"] == 0
    run("/uninstall")
    assert path.read_bytes() == before
    paused(setup, "/install", game, 20, "/parts", "none").kill()
    assert path.read_bytes() == text
    run("/uninstall")
    assert path.read_bytes() == before
    run("/install", "/parts", "none")
    path.unlink()
    run("/repair")
    assert path.read_bytes() == text
    path.write_bytes(b"incomplete")
    run("/repair")
    assert path.read_bytes() == text
    set_readonly(str(path))
    run("/install", exe=update)
    assert path.read_bytes() == text
    record = next(b for b in load_manifest(bins)["backups"] if b["sha256"] == sha256_bytes(before))
    assert (bins / "unbound_backup" / record["backup_path"]).read_bytes() == before
    with held(str(path)):
        run("/uninstall", expect=1)
        assert load_manifest(bins)["installed"]
    run("/uninstall")
    assert path.read_bytes() == before
    run("/install")
    path.write_bytes(b"edited")
    assert "kept" in run("/uninstall") and path.read_bytes() == b"edited"
    print("PASS 22: core-only notices, backup, interruption, repair, update, held file, restore and edited file")


def mod_tests(work, verified_exe, setup):
    game = os.path.join(work, "t23_mods")
    bins = Path(make_fake_game(game, verified_exe))
    proxy, renderer = bins / "dinput8.dll", bins / "d3d9.dll"
    fr = bins / "framerate-mod.ini"
    multi = bins / "mmultiplayer.dll"

    def run(action):
        r = run_inst(setup, ["/quiet", action, "/dir", game])
        assert r.returncode == 0, (r.stdout, r.stderr)
        return r.stdout

    proxy.write_bytes(b"unknown")
    renderer.write_bytes(b"another unknown")
    multi.write_bytes(b"multiplayer")
    check = run("/check")
    assert "Unknown mod uses dinput8.dll" in check and "Unknown mod uses d3d9.dll" in check
    assert "Direct3D 9" in check and "Backend=native" in check and "Vulkan" in check and "mmultiplayer.dll" in check
    assert "PhysXLoader.dll" in check and "particle fix" in check
    assert not (bins / "unbound_backup").exists()
    # Use our own version resource as inert test data. Change only its UTF-16
    # product label. No third-party executable or DLL is needed.
    name = "Mirror's Edge Unbound"
    data = read_bytes(setup)
    reshade = data.replace(name.encode("utf-16le"), "ReShade".ljust(len(name), "\0").encode("utf-16le"))
    assert reshade != data
    proxy.write_bytes(reshade)
    renderer.write_bytes(data)
    check = run("/check")
    assert "Reconfigure ReShade" in check and "Vulkan layer" in check
    assert name + " Installer" in check and "uses d3d9.dll" in check
    result = run("/install")
    assert result.index("Reconfigure ReShade") < result.index("Backed up")
    assert renderer.read_bytes() == data and multi.read_bytes() == b"multiplayer"
    assert "uses dinput8.dll" not in run("/check")
    assert b"LoadAlso" not in (bins / "unbound.ini").read_bytes()
    fr.write_bytes(b"old INI")
    assert "moves framerate-mod.ini" in run("/check")
    run("/repair")
    run("/uninstall")
    assert proxy.read_bytes() == reshade and renderer.read_bytes() == data and fr.read_bytes() == b"old INI"
    assert_physx_untouched(bins)
    print("PASS 23: mod labels, conflicts and coexistence notes before quiet install, no auto-loading")


def safety_tests(work, verified_exe, setup):
    game = os.path.join(work, "t24_safety")
    bins = Path(make_fake_game(game, verified_exe))
    root = bins / "unbound_backup"
    root.mkdir()
    manifest, pending = root / "manifest.json", root / "pending.json"
    lock = root / "lock"
    proxy = bins / "dinput8.dll"
    log = bins / "unbound.log"

    def run(*args, expect=0):
        r = run_inst(setup, ["/quiet", "/dir", game, *args])
        assert r.returncode == expect, (args, r.stdout, r.stderr)
        return r.stdout + r.stderr

    mine = b"personal"
    for path in (lock, log, bins / "notes.unbound_tmp_copy", root / "report.unbound_tmp_1_2"):
        path.write_bytes(mine)
    run("/install", expect=1)
    assert lock.read_bytes() == mine and not proxy.exists()
    lock.unlink()
    assert "WARNING" in run("/check", "/log", str(log)) and log.read_bytes() == mine
    run("/check", "/log", str(root / "check.txt"))
    assert b"ExeStatus" in (root / "check.txt").read_bytes()
    run("/dir", game, expect=1)
    # Even a parser regression must not fall through to game discovery.
    assert run_inst(setup, ["/help", "/dir", ""]).returncode == 1
    assert not proxy.exists()
    other = Path(work) / "other-folder"
    other.mkdir()
    _winapi.CreateJunction(str(other), str(bins / "unbound"))
    try:
        run("/install", expect=1)
        assert not list(other.iterdir()) and not proxy.exists()
    finally:
        (bins / "unbound").rmdir()
    stale = bins / "dinput8.dll.unbound_tmp_123_456"
    stale.write_bytes(b"interrupted")
    run("/install")
    assert not stale.exists()
    original = manifest.read_bytes()
    with held(str(manifest), 1):
        run("/uninstall", expect=6)
    assert proxy.is_file() and manifest.read_bytes() == original
    for path in (manifest, pending):
        path.write_bytes(b"{}")
        run("/repair", expect=1)
        run("/uninstall", expect=6)
        assert path.read_bytes() == b"{}" and proxy.is_file()
        path.unlink()
        manifest.write_bytes(original)
    run("/uninstall")
    for path in (log, bins / "notes.unbound_tmp_copy", root / "report.unbound_tmp_1_2"):
        assert path.read_bytes() == mine
    print("PASS 24: protected player files, new logs, invalid folders, redirected folder, held and incomplete records")


def main() -> int:
    game = os.environ.get("UNBOUND_GAME", "")
    fallback = os.path.join(game, "Binaries", "MirrorsEdge.exe") if game else ""
    if game and os.path.basename(os.path.normpath(game)).lower() == "binaries":
        fallback = os.path.join(game, "MirrorsEdge.exe")
    if game and os.path.basename(game).lower() == "mirrorsedge.exe":
        fallback = game
    verified_exe = (sys.argv[1:] or [os.environ.get("UNBOUND_EXE", fallback)])[0]
    if not os.path.isfile(verified_exe):
        print("Installer tests skipped, no game file. Set UNBOUND_EXE or UNBOUND_GAME.")
        return 77
    assert sha256_file(verified_exe) == VERIFIED_SHA256, "Reference exe does not match expected Steam 1.0.1.0 hash"

    build = os.path.join(REPO_ROOT, "build")
    os.makedirs(build, exist_ok=True)
    work = tempfile.mkdtemp(prefix="inst_", dir=build)
    # All child processes, including those stopped mid-install, see only this test account's cache.
    old_local = os.environ.get("LOCALAPPDATA")
    os.environ["LOCALAPPDATA"] = local = os.path.join(work, "local")
    cache = os.path.join(local, "Unbound", "city")
    try:
        # Build v1 and v2 test installers with distinct dummy payloads.
        v1_din  = b"UNBOUND_DINPUT8_V1_" + bytes(range(256)) * 16
        v1_dxvk = b"UNBOUND_DXVK_V1_" + bytes(range(255, -1, -1)) * 16
        v1_ini  = (
            "; Mirror's Edge Unbound v1\r\n"
            "[Rate]\r\n"
            "; FPS limit\r\n"
            "Limit=0\r\n"
            "\r\n"
            "[Render]\r\n"
            "Backend=dxvk\r\n"
            "Borderless=1\r\n"
            "\r\n"
            "[Overlay]\r\n"
            "FrameRate=0\r\n"
            "\r\n"
            "[Modules]\r\n"
            "; disable a module\r\n"
        ).encode("utf-8")

        v2_din  = b"UNBOUND_DINPUT8_V2_" + bytes(range(256)) * 20
        v2_dxvk = b"UNBOUND_DXVK_V2_" + bytes(range(255, -1, -1)) * 20
        v2_ini  = (
            "; Mirror's Edge Unbound v2 (updated comments)\r\n"
            "[Rate]\r\n"
            "; FPS limit\r\n"
            "Limit=0\r\n"
            "NewV2Option=42\r\n"
            "\r\n"
            "[Render]\r\n"
            "Backend=dxvk\r\n"
            "Borderless=1\r\n"
            "AntiLag=1\r\n"
            "\r\n"
            "[Overlay]\r\n"
            "FrameRate=0\r\n"
            "\r\n"
            "[Modules]\r\n"
            "; disable a module\r\n"
        ).encode("utf-8")

        v1_ini = PART_INI + v1_ini
        v2_ini = PART_INI + v2_ini
        print("Building v1 and v2 test installers via installer/build.bat...")
        v1_city, v2_city = b"CITY_TOOL_V1", b"CITY_TOOL_V2"
        inst_v1 = build_test_installer(work, "v1", v1_din, v1_dxvk, v1_ini, v1_city)
        inst_v2 = build_test_installer(work, "v2", v2_din, v2_dxvk, v2_ini, v2_city)

        had_reg_before = not check_hkcu_uninstall_absent()

        # ------------------------------------------------------------------
        # Test 1: Unsupported exe version refused cleanly
        # ------------------------------------------------------------------
        g_bad = os.path.join(work, "t1_bad_exe")
        b_bad = make_fake_game(g_bad, verified_exe, valid_exe=False)
        r = run_inst(inst_v1, ["/quiet", "/install", "/dir", g_bad])
        assert r.returncode == 3, f"Expected exit 3 for bad exe, got {r.returncode}: {r.stdout} {r.stderr}"
        assert "1.0.1.0" in (r.stdout + r.stderr), f"Expected clear version refusal text: {r.stderr}"
        assert not os.path.exists(os.path.join(b_bad, "dinput8.dll"))
        assert not os.path.exists(os.path.join(b_bad, "unbound"))
        assert not os.path.exists(os.path.join(b_bad, "unbound_backup"))
        assert_physx_untouched(b_bad)
        print("PASS 1: unsupported exe checksum refused without touching folder")

        # ------------------------------------------------------------------
        # Test 2: Fresh install + manifest + PhysX reported & untouched + clean uninstall
        # ------------------------------------------------------------------
        g_fresh = os.path.join(work, "t2_fresh")
        b_fresh = make_fake_game(g_fresh, verified_exe)
        r = run_inst(inst_v1, ["/quiet", "/install", "/dir", g_fresh])
        assert r.returncode == 0, f"Fresh install failed ({r.returncode}): {r.stdout} {r.stderr}"
        assert "PhysXLoader.dll" in r.stdout, f"Expected PhysXLoader.dll report: {r.stdout}"
        assert read_bytes(os.path.join(b_fresh, "dinput8.dll")) == v1_din
        assert read_bytes(os.path.join(b_fresh, "city.exe")) == v1_city
        assert read_bytes(os.path.join(b_fresh, "unbound", "d3d9.dll")) == v1_dxvk
        assert read_bytes(os.path.join(b_fresh, "unbound.ini")) == v1_ini
        assert_physx_untouched(b_fresh)

        m = load_manifest(b_fresh)
        assert m["installed"] is True
        assert m["game_exe"]["sha256"] == VERIFIED_SHA256
        assert len(m["installed_files"]) == 10
        assert any(f["path"] == "city.exe" for f in m["installed_files"])
        for rec in m["installed_files"]:
            assert rec["path"] and rec["size"] > 0 and len(rec["sha256"]) == 64 and rec["date"].endswith("Z")
            assert sha256_file(os.path.join(b_fresh, rec["path"].replace("/", os.sep))) == rec["sha256"]
        if not had_reg_before:
            assert check_hkcu_uninstall_absent(), "Quiet install without /register-uninstall must not touch HKCU registry"

        # Clean uninstall, including the log the mod writes
        # FileHead + a Source record at the end, and an interrupted Output.
        pack = bytearray(264)
        struct.pack_into("<8sII8xQ", pack, 0, b"MECPACK", 2, 200, len(pack))
        struct.pack_into("<I", pack, 52, 1)
        pack[200:204] = b"tool"
        # `pack` is a map of 0.9.0. The current version has to go as well.
        now = bytearray(pack)
        struct.pack_into("<I", now, 8, PACK_VERSION)
        for name, data in [("edge.pack", pack), ("mall.pack", now), ("tt_edgea01.pack.1234-0.new", pack[:40]),
                           ("prepare.log", b"Unbound city preparation\r\n@ 0 of 34 edge\r\n")]:
            write_bytes(os.path.join(cache, name), data)
        sibling = os.path.join(local, "Unbound", "other", "edge.pack")
        write_bytes(sibling, pack)
        write_bytes(os.path.join(b_fresh, "unbound.log"), b"Unbound 1.0.0\r\nlog")
        r = run_inst(inst_v1, ["/quiet", "/uninstall", "/remove-city-cache", "/dir", g_fresh])
        assert r.returncode == 0, f"Clean uninstall failed ({r.returncode}): {r.stdout} {r.stderr}"
        assert not os.path.exists(os.path.join(b_fresh, "dinput8.dll"))
        assert not os.path.exists(os.path.join(b_fresh, "city.exe"))
        assert not os.path.exists(cache)
        assert read_bytes(sibling) == pack
        assert not os.path.exists(os.path.join(b_fresh, "unbound", "d3d9.dll"))
        assert not os.path.exists(os.path.join(b_fresh, "unbound"))
        assert not os.path.exists(os.path.join(b_fresh, "unbound.ini"))
        assert not os.path.exists(os.path.join(b_fresh, "unbound.log"))
        assert_physx_untouched(b_fresh)
        m = load_manifest(b_fresh)
        assert m["installed"] is False and m["installed_files"] == []
        print("PASS 2: fresh install, manifest verification, PhysX untouched, clean uninstall")

        # ------------------------------------------------------------------
        # Test 3: Update with changed unbound.ini + non-overwriting backups
        # ------------------------------------------------------------------
        g_upd = os.path.join(work, "t3_update_ini")
        b_upd = make_fake_game(g_upd, verified_exe)
        assert run_inst(inst_v1, ["/quiet", "/install", "/dir", g_upd]).returncode == 0

        # User edits unbound.ini (changes values, adds module toggle & custom section)
        user_ini = (
            "[Rate]\r\n"
            "Limit=240\r\n"
            "[Render]\r\n"
            "Backend=native\r\n"
            "Borderless=0\r\n"
            "[Overlay]\r\n"
            "FrameRate=1\r\n"
            "[Modules]\r\n"
            "SharpFonts=0\r\n"
            "[UserCustom]\r\n"
            "MyNote=KeepMe\r\n"
        ).encode("utf-8")
        write_bytes(os.path.join(b_upd, "unbound.ini"), user_ini)

        # Update to v2
        r = run_inst(inst_v2, ["/quiet", "/install", "/dir", g_upd])
        assert r.returncode == 0, f"Update failed ({r.returncode}): {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_upd, "dinput8.dll")) == v2_din
        assert read_bytes(os.path.join(b_upd, "city.exe")) == v2_city
        assert read_bytes(os.path.join(b_upd, "unbound", "d3d9.dll")) == v2_dxvk
        merged = read_bytes(os.path.join(b_upd, "unbound.ini")).decode("utf-8")
        assert "Limit=240" in merged, merged
        assert "Backend=native" in merged, merged
        assert "Borderless=0" in merged, merged
        assert "FrameRate=1" in merged, merged
        assert "SharpFonts=0" in merged, merged
        assert "MyNote=KeepMe" in merged, merged
        assert "NewV2Option=42" in merged, merged
        assert "AntiLag=1" in merged, merged
        assert "updated comments" in merged, merged

        # Run a second update immediately (same second!) to verify backup slots never overwrite each other
        r2 = run_inst(inst_v1, ["/quiet", "/install", "/dir", g_upd])
        assert r2.returncode == 0, f"Second update failed: {r2.stdout} {r2.stderr}"
        m = load_manifest(b_upd)
        slot_ids = sorted({b["id"] for b in m["backups"]})
        assert len(slot_ids) >= 2, f"Expected >= 2 distinct backup slots, got {slot_ids}"
        for b in m["backups"]:
            bp = os.path.join(b_upd, "unbound_backup", b["backup_path"].replace("/", os.sep))
            assert os.path.isfile(bp), f"Missing backup file {bp}"
            assert sha256_file(bp) == b["sha256"]
            assert os.path.getsize(bp) == b["size"]
        print("PASS 3: update preserves user unbound.ini settings & never overwrites older backups")

        # ------------------------------------------------------------------
        # Test 4: Install over other framerate mod (dinput8.dll + framerate-mod.ini) -> update -> uninstall
        # ------------------------------------------------------------------
        g_fr = os.path.join(work, "t4_framerate_mod")
        b_fr = make_fake_game(g_fr, verified_exe)
        other_din = b"FRAMERATE_INDEPENDENCE_0_9_0_DINPUT8" * 30
        other_ini = b"[Framerate]\r\nCap=500\r\n"
        write_bytes(os.path.join(b_fr, "dinput8.dll"), other_din)
        write_bytes(os.path.join(b_fr, "framerate-mod.ini"), other_ini)

        r = run_inst(inst_v1, ["/quiet", "/install", "/dir", g_fr])
        assert r.returncode == 0, f"Install over framerate mod failed: {r.stdout} {r.stderr}"
        assert "Framerate Independence" in r.stdout and "Do not load both" in r.stdout, r.stdout
        assert not os.path.exists(os.path.join(b_fr, "framerate-mod.ini")), "framerate-mod.ini should be moved to backup"
        assert read_bytes(os.path.join(b_fr, "dinput8.dll")) == v1_din

        # Update to v2 (must NOT lose original framerate mod backup!)
        assert run_inst(inst_v2, ["/quiet", "/install", "/dir", g_fr]).returncode == 0
        m = load_manifest(b_fr)
        restore_entries = [b for b in m["backups"] if b["restore_on_uninstall"]]
        assert {b["path"] for b in restore_entries} == {"dinput8.dll", "framerate-mod.ini"}

        # Uninstall -> restores original framerate mod byte-for-byte
        write_bytes(os.path.join(cache, "boat.pack"), pack)
        r = run_inst(inst_v2, ["/quiet", "/uninstall", "/dir", g_fr])
        assert read_bytes(os.path.join(cache, "boat.pack")) == pack
        os.remove(os.path.join(cache, "boat.pack"))
        os.rmdir(cache)
        assert r.returncode == 0, f"Uninstall over framerate mod failed: {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_fr, "dinput8.dll")) == other_din
        assert read_bytes(os.path.join(b_fr, "framerate-mod.ini")) == other_ini
        assert not os.path.exists(os.path.join(b_fr, "unbound.ini"))
        assert not os.path.exists(os.path.join(b_fr, "unbound"))
        assert_physx_untouched(b_fr)
        print("PASS 4: install over other framerate mod, update, and exact verified restore on uninstall")

        # ------------------------------------------------------------------
        # Test 5: Install over another unknown dinput8.dll (without framerate-mod.ini)
        # ------------------------------------------------------------------
        g_oth = os.path.join(work, "t5_other_dinput8")
        b_oth = make_fake_game(g_oth, verified_exe)
        unknown_din = b"SOME_OTHER_THIRD_PARTY_DINPUT8_WRAPPER" * 10
        write_bytes(os.path.join(b_oth, "dinput8.dll"), unknown_din)
        write_bytes(os.path.join(b_oth, "city.exe"), b"another program")
        r = run_inst(inst_v1, ["/quiet", "/install", "/dir", g_oth])
        assert r.returncode == 0
        assert "dinput8.dll" in r.stdout
        assert run_inst(inst_v1, ["/quiet", "/uninstall", "/dir", g_oth]).returncode == 0
        assert read_bytes(os.path.join(b_oth, "dinput8.dll")) == unknown_din
        assert read_bytes(os.path.join(b_oth, "city.exe")) == b"another program"
        # Simulate the first update of an install from before the tool was bundled.
        g_old = os.path.join(work, "t5_before_city")
        b_old = make_fake_game(g_old, verified_exe)
        assert run_inst(inst_v1, ["/quiet", "/install", "/dir", g_old]).returncode == 0
        m = load_manifest(b_old)
        m["installed_files"] = [f for f in m["installed_files"] if f["path"] != "city.exe"]
        write_bytes(os.path.join(b_old, "unbound_backup", "manifest.json"), json.dumps(m).encode())
        write_bytes(os.path.join(b_old, "city.exe"), b"older program")
        assert run_inst(inst_v2, ["/quiet", "/install", "/dir", g_old]).returncode == 0
        assert read_bytes(os.path.join(b_old, "city.exe")) == v2_city
        # A junction to a different folder must leave the link and its target alone.
        _winapi.CreateJunction(os.path.dirname(sibling), cache)
        try:
            assert run_inst(inst_v2, ["/quiet", "/uninstall", "/remove-city-cache", "/dir", g_old]).returncode == 0
            assert read_bytes(os.path.join(b_old, "city.exe")) == b"older program"
            assert read_bytes(os.path.join(cache, "edge.pack")) == pack
        finally:
            os.rmdir(cache)
        print("PASS 5: install over another dinput8.dll and restore on uninstall")

        # ------------------------------------------------------------------
        # Test 6: Uninstall after user changed files & unexpected file + corrupted backup check
        # ------------------------------------------------------------------
        g_mod = os.path.join(work, "t6_user_changed")
        b_mod = make_fake_game(g_mod, verified_exe)
        orig_din = b"ORIGINAL_THIRD_PARTY_DIN"
        write_bytes(os.path.join(b_mod, "dinput8.dll"), orig_din)
        assert run_inst(inst_v1, ["/quiet", "/install", "/dir", g_mod]).returncode == 0

        # User modifies unbound.ini and adds an unexpected file in unbound/
        modified_ini = v1_ini + b"\r\n; user edited after install\r\n"
        write_bytes(os.path.join(b_mod, "unbound.ini"), modified_ini)
        extra_file = os.path.join(b_mod, "unbound", "user_notes.txt")
        write_bytes(extra_file, b"do not delete my notes")
        write_bytes(os.path.join(b_mod, "city.exe"), b"edited")
        keep = {"edge.pack": b"personal", "prepare.log": b"user log", "draft.new": pack,
                "edge.pack.new": pack, "edge.pack.123-0.new": b"notes", "deeper/edge.pack": pack,
                "bad.pack": pack[:-1], "notes.txt": pack}
        for name, data in keep.items():
            write_bytes(os.path.join(cache, name), data)
        write_bytes(os.path.join(cache, "mall.pack"), pack)

        r = run_inst(inst_v1, ["/quiet", "/uninstall", "/remove-city-cache", "/dir", g_mod])
        assert r.returncode == 0, f"Uninstall with modified file failed: {r.stdout} {r.stderr}"
        assert "WARNING:" in r.stdout and "unbound.ini" in r.stdout
        assert "user_notes.txt" in r.stdout
        assert read_bytes(os.path.join(b_mod, "unbound.ini")) == modified_ini, "Modified unbound.ini must NOT be deleted!"
        assert read_bytes(extra_file) == b"do not delete my notes", "Unexpected file in unbound/ must NOT be deleted!"
        assert read_bytes(os.path.join(b_mod, "city.exe")) == b"edited"
        assert not os.path.exists(os.path.join(cache, "mall.pack"))
        for name, data in keep.items():
            assert read_bytes(os.path.join(cache, name)) == data
        assert not os.path.exists(os.path.join(b_mod, "unbound", "d3d9.dll")), "Unmodified d3d9.dll should be removed"
        assert read_bytes(os.path.join(b_mod, "dinput8.dll")) == orig_din, "Original dinput8.dll should be restored"

        # Sub-case 6b: User modifies dinput8.dll itself -> uninstall keeps user's modified dinput8.dll and does NOT overwrite it
        g_mod2 = os.path.join(work, "t6b_user_changed_din")
        b_mod2 = make_fake_game(g_mod2, verified_exe)
        write_bytes(os.path.join(b_mod2, "dinput8.dll"), orig_din)
        assert run_inst(inst_v1, ["/quiet", "/install", "/dir", g_mod2]).returncode == 0
        user_din = b"USER_MANUALLY_REPLACED_DINPUT8"
        write_bytes(os.path.join(b_mod2, "dinput8.dll"), user_din)
        r = run_inst(inst_v1, ["/quiet", "/uninstall", "/dir", g_mod2])
        assert r.returncode == 0
        assert read_bytes(os.path.join(b_mod2, "dinput8.dll")) == user_din, "Must not overwrite user-modified dinput8.dll"
        assert "WARNING:" in r.stdout

        # Sub-case 6c: Corrupted backup detected during uninstall (exit 6)
        g_cor = os.path.join(work, "t6c_corrupt_backup")
        b_cor = make_fake_game(g_cor, verified_exe)
        write_bytes(os.path.join(b_cor, "dinput8.dll"), orig_din)
        assert run_inst(inst_v1, ["/quiet", "/install", "/dir", g_cor]).returncode == 0
        mc = load_manifest(b_cor)
        bak_path = os.path.join(b_cor, "unbound_backup", mc["backups"][0]["backup_path"].replace("/", os.sep))
        write_bytes(bak_path, b"CORRUPTED_BACKUP_BYTES")
        r = run_inst(inst_v1, ["/quiet", "/uninstall", "/dir", g_cor])
        assert r.returncode == 6, f"Expected exit 6 on corrupted backup, got {r.returncode}: {r.stdout} {r.stderr}"
        assert not os.path.exists(os.path.join(b_cor, "dinput8.dll")), "Corrupted backup must not be restored"
        assert load_manifest(b_cor)["installed"]
        write_bytes(bak_path, orig_din)
        assert run_inst(inst_v1, ["/quiet", "/uninstall", "/dir", g_cor]).returncode == 0
        assert read_bytes(os.path.join(b_cor, "dinput8.dll")) == orig_din
        print("PASS 6: uninstall keeps user-changed/unexpected files and detects corrupted backups")

        # ------------------------------------------------------------------
        # Test 7: Repair fixes missing/corrupted files while keeping unbound.ini edits
        # ------------------------------------------------------------------
        g_rep = os.path.join(work, "t7_repair")
        b_rep = make_fake_game(g_rep, verified_exe)
        assert run_inst(inst_v1, ["/quiet", "/install", "/dir", g_rep]).returncode == 0
        os.remove(os.path.join(b_rep, "unbound", "d3d9.dll"))
        os.remove(os.path.join(b_rep, "city.exe"))
        write_bytes(os.path.join(b_rep, "dinput8.dll"), b"TRUNCATED_CORRUPT_DLL")
        write_bytes(os.path.join(b_rep, "unbound.ini"), v1_ini.replace(b"Limit=0", b"Limit=165"))

        r = run_inst(inst_v1, ["/quiet", "/repair", "/dir", g_rep])
        assert r.returncode == 0, f"Repair failed ({r.returncode}): {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_rep, "dinput8.dll")) == v1_din
        assert read_bytes(os.path.join(b_rep, "unbound", "d3d9.dll")) == v1_dxvk
        assert read_bytes(os.path.join(b_rep, "city.exe")) == v1_city
        write_bytes(os.path.join(b_rep, "city.exe"), b"corrupted")
        assert run_inst(inst_v1, ["/quiet", "/repair", "/dir", g_rep]).returncode == 0
        assert read_bytes(os.path.join(b_rep, "city.exe")) == v1_city
        assert b"Limit=165" in read_bytes(os.path.join(b_rep, "unbound.ini"))
        print("PASS 7: repair restores missing/corrupted files while preserving unbound.ini")

        # ------------------------------------------------------------------
        # Test 8: Interrupted install (kill between steps!) -> recovery via Repair AND via Uninstall
        # ------------------------------------------------------------------
        for kill_step, recovery_action in [(1, "/repair"), (2, "/repair"), (3, "/install"), (4, "/install"),
                                           (2, "/uninstall"), (3, "/uninstall"), (4, "/uninstall"),
                                           (20, "/uninstall"), (30, "/uninstall"), (60, "/uninstall")]:
            g_int = os.path.join(work, f"t8_kill_s{kill_step}_{recovery_action.lstrip('/')}")
            b_int = make_fake_game(g_int, verified_exe)
            pre_din = b"PRE_UNBOUND_FR_MOD_DINPUT8_" * 15
            pre_ini = b"[FR]\r\nEnabled=1\r\n"
            write_bytes(os.path.join(b_int, "dinput8.dll"), pre_din)
            write_bytes(os.path.join(b_int, "framerate-mod.ini"), pre_ini)

            paused(inst_v1, "/install", g_int, kill_step).kill()

            assert os.path.isfile(os.path.join(b_int, "unbound_backup", "pending.json")), "pending.json must exist after kill"
            chk = run_inst(inst_v1, ["/check", "/dir", g_int])
            assert "InterruptedInstall: yes" in chk.stdout, f"Expected InterruptedInstall: yes, got:\n{chk.stdout}"

            # Now recover!
            rec = run_inst(inst_v1, ["/quiet", recovery_action, "/dir", g_int])
            assert rec.returncode == 0, f"Recovery ({recovery_action} after kill@{kill_step}) failed: {rec.stdout} {rec.stderr}"
            assert not os.path.exists(os.path.join(b_int, "unbound_backup", "pending.json"))

            if recovery_action == "/uninstall":
                assert read_bytes(os.path.join(b_int, "dinput8.dll")) == pre_din
                assert read_bytes(os.path.join(b_int, "framerate-mod.ini")) == pre_ini
                assert not os.path.exists(os.path.join(b_int, "unbound"))
                assert not os.path.exists(os.path.join(b_int, "city.exe"))
            else:
                assert read_bytes(os.path.join(b_int, "dinput8.dll")) == v1_din
                assert read_bytes(os.path.join(b_int, "city.exe")) == v1_city
                assert read_bytes(os.path.join(b_int, "unbound", "d3d9.dll")) == v1_dxvk
                assert read_bytes(os.path.join(b_int, "unbound.ini")) == v1_ini
                # And uninstalling afterwards MUST still restore original pre-Unbound mod!
                u = run_inst(inst_v1, ["/quiet", "/uninstall", "/dir", g_int])
                assert u.returncode == 0, f"Post-recovery uninstall failed: {u.stdout} {u.stderr}"
                assert read_bytes(os.path.join(b_int, "dinput8.dll")) == pre_din
                assert read_bytes(os.path.join(b_int, "framerate-mod.ini")) == pre_ini
            assert_physx_untouched(b_int)
        print("PASS 8: interrupted install recovered by repair/install and uninstall")

        # ------------------------------------------------------------------
        # Test 9: Read-only files across install, update, repair, and uninstall
        # ------------------------------------------------------------------
        g_ro = os.path.join(work, "t9_readonly")
        b_ro = make_fake_game(g_ro, verified_exe)
        ro_din = b"READONLY_OLD_DINPUT8" * 20
        ro_ini = b"[Old]\r\nReadOnly=1\r\n"
        write_bytes(os.path.join(b_ro, "dinput8.dll"), ro_din)
        write_bytes(os.path.join(b_ro, "framerate-mod.ini"), ro_ini)
        set_readonly(os.path.join(b_ro, "dinput8.dll"))
        set_readonly(os.path.join(b_ro, "framerate-mod.ini"))

        r = run_inst(inst_v1, ["/quiet", "/install", "/dir", g_ro])
        assert r.returncode == 0, f"Install over read-only files failed: {r.stdout} {r.stderr}"

        # Mark all installed files read-only before update!
        set_readonly(os.path.join(b_ro, "city.exe"))
        set_readonly(os.path.join(b_ro, "dinput8.dll"))
        set_readonly(os.path.join(b_ro, "unbound", "d3d9.dll"))
        set_readonly(os.path.join(b_ro, "unbound.ini"))

        r = run_inst(inst_v2, ["/quiet", "/install", "/dir", g_ro])
        assert r.returncode == 0, f"Update over read-only files failed: {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_ro, "dinput8.dll")) == v2_din
        assert read_bytes(os.path.join(b_ro, "city.exe")) == v2_city

        # Mark all installed files read-only again before uninstall!
        set_readonly(os.path.join(b_ro, "city.exe"))
        set_readonly(os.path.join(b_ro, "dinput8.dll"))
        set_readonly(os.path.join(b_ro, "unbound", "d3d9.dll"))
        set_readonly(os.path.join(b_ro, "unbound.ini"))

        r = run_inst(inst_v2, ["/quiet", "/uninstall", "/dir", g_ro])
        assert r.returncode == 0, f"Uninstall of read-only files failed: {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_ro, "dinput8.dll")) == ro_din
        assert read_bytes(os.path.join(b_ro, "framerate-mod.ini")) == ro_ini
        assert not os.path.exists(os.path.join(b_ro, "city.exe"))
        print("PASS 9: read-only files handled cleanly across install, update, and uninstall")

        # ------------------------------------------------------------------
        # Test 10: Long (> 280 chars) AND non-ASCII Unicode paths + Binaries\ dir normalization
        # ------------------------------------------------------------------
        deep_segments = [
            "t10_日本語_MirrorsÉdge_ÄÖÜ_Тест",
            "folder_with_spaces_and_(parens)_0123456789_abcdefghij",
            "second_very_long_segment_日本語_0123456789_abcdefghij",
            "third_very_long_segment_Ελληνικά_0123456789_abcdefghij",
            "fourth_segment_한국어_0123456789_abcdefghij_mirrors edge",
        ]
        g_long = os.path.join(work, *deep_segments)
        b_long = make_fake_game(g_long, verified_exe)
        assert len(os.path.join(b_long, "unbound_backup", "20261226T120000Z_001", "unbound", "d3d9.dll")) > 300, \
            f"Expected > 300 char path, got {len(b_long)}"

        long_old_din = b"UNICODE_LONG_PATH_OLD_DINPUT8" * 10
        write_bytes(os.path.join(b_long, "dinput8.dll"), long_old_din)

        # Also test passing the Binaries\ subfolder directly to /dir!
        r = run_inst(inst_v1, ["/quiet", "/install", "/dir", b_long])
        assert r.returncode == 0, f"Long/Unicode install failed ({r.returncode}): {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_long, "dinput8.dll")) == v1_din
        assert read_bytes(os.path.join(b_long, "unbound", "d3d9.dll")) == v1_dxvk
        assert read_bytes(os.path.join(b_long, "city.exe")) == v1_city
        assert read_bytes(os.path.join(b_long, "unbound.ini")) == v1_ini

        # Edit ini, update to v2, repair, then uninstall on the >300-char Unicode path!
        write_bytes(os.path.join(b_long, "unbound.ini"), v1_ini.replace(b"FrameRate=0", b"FrameRate=1"))
        r = run_inst(inst_v2, ["/quiet", "/install", "/dir", g_long])
        assert r.returncode == 0, f"Long/Unicode update failed: {r.stdout} {r.stderr}"
        assert b"FrameRate=1" in read_bytes(os.path.join(b_long, "unbound.ini"))
        assert b"NewV2Option=42" in read_bytes(os.path.join(b_long, "unbound.ini"))

        r = run_inst(inst_v2, ["/quiet", "/repair", "/dir", g_long])
        assert r.returncode == 0, f"Long/Unicode repair failed: {r.stdout} {r.stderr}"

        r = run_inst(inst_v2, ["/quiet", "/uninstall", "/dir", g_long])
        assert r.returncode == 0, f"Long/Unicode uninstall failed: {r.stdout} {r.stderr}"
        assert read_bytes(os.path.join(b_long, "dinput8.dll")) == long_old_din
        assert not os.path.exists(ext_path(os.path.join(b_long, "city.exe")))
        assert not os.path.exists(ext_path(os.path.join(b_long, "unbound")))
        assert_physx_untouched(b_long)
        print(f"PASS 10: long ({len(b_long)}+ chars) & non-ASCII Unicode paths + Binaries\\ /dir normalization")

        nothing_is_lost(work, verified_exe, (inst_v1, v1_din, v1_dxvk, v1_ini, v1_city), (inst_v2, v2_din, v2_dxvk, v2_ini, v2_city), cache, bytes(pack))
        parts_tests(work, verified_exe, inst_v1, inst_v2)
        notice_tests(work, verified_exe, inst_v1, inst_v2)
        mod_tests(work, verified_exe, inst_v1)
        safety_tests(work, verified_exe, inst_v1)
        print("\nALL 24 INSTALLER TEST SUITES PASSED.")
        return 0
    finally:
        if old_local is None:
            os.environ.pop("LOCALAPPDATA", None)
        else:
            os.environ["LOCALAPPDATA"] = old_local
        rmtree_safe(work)


if __name__ == "__main__":
    sys.exit(main())
