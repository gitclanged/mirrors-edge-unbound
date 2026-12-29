"""Local inputs for tools and offline tests. Importing this file creates nothing."""
import os
from pathlib import Path
import re
import sys

LAB = Path(os.environ.get('UNBOUND_LAB') or
           Path(os.environ.get('LOCALAPPDATA') or Path.home()) / 'Unbound' / 'lab').absolute()
PYTHON = os.environ.get('UNBOUND_PYTHON') or sys.executable
SKIP = 77


def steam_roots():
    if sys.platform != 'win32':
        return
    import winreg
    for hive, value, view in [(winreg.HKEY_CURRENT_USER, 'SteamPath', 0),
                              (winreg.HKEY_LOCAL_MACHINE, 'InstallPath', winreg.KEY_WOW64_32KEY)]:
        try:
            with winreg.OpenKey(hive, r'Software\Valve\Steam', 0, winreg.KEY_READ | view) as key:
                yield Path(winreg.QueryValueEx(key, value)[0])
        except OSError:
            continue


def libraries(root):
    yield root
    try:
        data = (root / 'steamapps/libraryfolders.vdf').read_text(encoding='utf-8-sig')
    except OSError:
        return
    for folder in re.findall(r'^\s*"(?:path|\d+)"\s*"([^"]+)"', data, re.M | re.I):
        yield Path(folder.replace('\\\\', '\\'))


def executable(path):
    path = Path(path).absolute()
    if path.name.lower() == 'mirrorsedge.exe':
        return path
    if path.name.lower() != 'binaries':
        path /= 'Binaries'
    return path / 'MirrorsEdge.exe'


def game_exe():
    """Steam launch target. Never launch from the offline reference override."""
    override = os.environ.get('UNBOUND_GAME')
    if override:
        return None if override == '-' else executable(override)
    for steam in steam_roots():
        for folder in libraries(steam):
            apps = folder / 'steamapps'
            name = 'mirrors edge'
            try:
                data = (apps / 'appmanifest_17410.acf').read_text(encoding='utf-8-sig')
                match = re.search(r'"installdir"\s*"([^"]+)"', data, re.I)
                if match:
                    name = match[1]
            except OSError:
                pass
            exe = executable(apps / 'common' / name)
            if exe.is_file():
                return exe
    return None


def reference():
    path = os.environ.get('UNBOUND_EXE')
    return Path(path).absolute() if path else game_exe()


if __name__ == '__main__':
    if sys.argv[1:] == ['--wide']:
        # The C++ tests handle UNBOUND_EXE before asking for the installation.
        exe = game_exe()
        if exe:
            sys.stdout.buffer.write(str(exe).encode('utf-16-le'))
    elif (exe := reference()) and exe.is_file():
        print(exe)
    else:
        sys.exit('skipped, no game file')
