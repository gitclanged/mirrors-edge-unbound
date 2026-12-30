"""Lists Wooting vendor HID interfaces (usage page, report length) and samples
only active-key count and deepest raw value for <= 1.5 s. Never prints key codes,
never opens FF55, and never writes to the keyboard."""
import ctypes
from ctypes import wintypes
import sys
import time

WOOTING_VIDS = (0x31E3, 0x03EB)
USAGE_PAGE_V2 = 0xFF53
USAGE_PAGE_V1 = 0xFF54
USAGE_PAGE_CFG = 0xFF55

RIM_TYPEHID = 2
RIDI_DEVICENAME = 0x20000007
RIDI_DEVICEINFO = 0x2000000B
GENERIC_READ = 0x80000000
FILE_SHARE_READ = 1
FILE_SHARE_WRITE = 2
OPEN_EXISTING = 3
FILE_FLAG_OVERLAPPED = 0x40000000
INVALID_HANDLE_VALUE = ctypes.c_void_p(-1).value
ERROR_IO_PENDING = 997
HIDP_STATUS_SUCCESS = 0x00110000

user32 = ctypes.WinDLL('user32', use_last_error=True)
kernel32 = ctypes.WinDLL('kernel32', use_last_error=True)
hid = ctypes.WinDLL('hid', use_last_error=True)


class RAWINPUTDEVICELIST(ctypes.Structure):
    _fields_ = [('hDevice', wintypes.HANDLE), ('dwType', wintypes.DWORD)]


class RID_DEVICE_INFO_HID(ctypes.Structure):
    _fields_ = [
        ('dwVendorId', wintypes.DWORD),
        ('dwProductId', wintypes.DWORD),
        ('dwVersionNumber', wintypes.DWORD),
        ('usUsagePage', wintypes.USHORT),
        ('usUsage', wintypes.USHORT),
    ]


class RID_DEVICE_INFO_U(ctypes.Union):
    _fields_ = [('hid', RID_DEVICE_INFO_HID), ('pad', wintypes.DWORD * 6)]


class RID_DEVICE_INFO(ctypes.Structure):
    _fields_ = [('cbSize', wintypes.DWORD), ('dwType', wintypes.DWORD), ('u', RID_DEVICE_INFO_U)]


class HIDP_CAPS(ctypes.Structure):
    _fields_ = [
        ('Usage', wintypes.USHORT),
        ('UsagePage', wintypes.USHORT),
        ('InputReportByteLength', wintypes.USHORT),
        ('OutputReportByteLength', wintypes.USHORT),
        ('FeatureReportByteLength', wintypes.USHORT),
        ('Reserved', wintypes.USHORT * 17),
        ('Counts', wintypes.USHORT * 10),
    ]


class OVERLAPPED(ctypes.Structure):
    _fields_ = [
        ('Internal', ctypes.c_void_p),
        ('InternalHigh', ctypes.c_void_p),
        ('Offset', wintypes.DWORD),
        ('OffsetHigh', wintypes.DWORD),
        ('hEvent', wintypes.HANDLE),
    ]


kernel32.CreateFileW.restype = wintypes.HANDLE
kernel32.CreateEventW.restype = wintypes.HANDLE


def query_input_len(path, usage_page):
    if usage_page == USAGE_PAGE_CFG:
        return None  # Never open FF55
    h = kernel32.CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             None, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, None)
    if h == INVALID_HANDLE_VALUE or not h:
        return None
    try:
        pp = ctypes.c_void_p()
        if not hid.HidD_GetPreparsedData(wintypes.HANDLE(h), ctypes.byref(pp)) or not pp:
            return None
        try:
            caps = HIDP_CAPS()
            if hid.HidP_GetCaps(pp, ctypes.byref(caps)) != HIDP_STATUS_SUCCESS:
                return None
            return caps.InputReportByteLength
        finally:
            hid.HidD_FreePreparsedData(pp)
    finally:
        kernel32.CloseHandle(wintypes.HANDLE(h))


def summarize(proto, data):
    if not data or data[0] != 0:
        return None
    p = data[1:]
    count = 0
    deepest = 0
    if proto == 2 and len(p) >= 64:
        for g in range(16):
            b2 = p[g * 4 + 2]
            b3 = p[g * 4 + 3]
            val = (b3 << 2) | (b2 >> 6)
            if val == 0:
                continue
            if ((b2 >> 2) & 0x0F) > 1:
                return None
            count += 1
            if val > deepest:
                deepest = val
        return count, deepest
    if proto == 1 and len(p) >= 48:
        for g in range(16):
            code = (p[g * 3] << 8) | p[g * 3 + 1]
            val = p[g * 3 + 2]
            if val == 0:
                if code != 0:
                    return None
                continue
            if not ((0x04 <= code <= 0xA4) or (0xE0 <= code <= 0xE7)):
                return None
            count += 1
            if val > deepest:
                deepest = val
        return count, deepest
    return None


def main():
    duration = min(float(sys.argv[1]) if len(sys.argv) > 1 else 0.5, 1.8)
    n = wintypes.UINT(0)
    user32.GetRawInputDeviceList(None, ctypes.byref(n), ctypes.sizeof(RAWINPUTDEVICELIST))
    if n.value == 0:
        print('No raw input devices.')
        return 0
    arr = (RAWINPUTDEVICELIST * (n.value + 8))()
    cnt = wintypes.UINT(len(arr))
    got = user32.GetRawInputDeviceList(arr, ctypes.byref(cnt), ctypes.sizeof(RAWINPUTDEVICELIST))
    if got == 0xFFFFFFFF:
        print('GetRawInputDeviceList failed.')
        return 1

    analog_target = None
    found = 0
    for i in range(got):
        if arr[i].dwType != RIM_TYPEHID:
            continue
        info = RID_DEVICE_INFO(cbSize=ctypes.sizeof(RID_DEVICE_INFO))
        sz = wintypes.UINT(ctypes.sizeof(info))
        if user32.GetRawInputDeviceInfoW(arr[i].hDevice, RIDI_DEVICEINFO, ctypes.byref(info), ctypes.byref(sz)) == 0xFFFFFFFF:
            continue
        vid = info.u.hid.dwVendorId
        pid = info.u.hid.dwProductId
        up = info.u.hid.usUsagePage
        usage = info.u.hid.usUsage
        if vid not in WOOTING_VIDS or up < 0xFF00:
            continue
        found += 1
        chars = wintypes.UINT(0)
        user32.GetRawInputDeviceInfoW(arr[i].hDevice, RIDI_DEVICENAME, None, ctypes.byref(chars))
        buf = ctypes.create_unicode_buffer(chars.value + 2)
        user32.GetRawInputDeviceInfoW(arr[i].hDevice, RIDI_DEVICENAME, buf, ctypes.byref(chars))
        path = buf.value
        if up == USAGE_PAGE_CFG:
            print(f'Wooting {vid:04X}:{pid:04X} usage_page=0x{up:04X} usage=0x{usage:04X} input_bytes=(skipped config FF55)')
            continue
        rlen = query_input_len(path, up)
        print(f'Wooting {vid:04X}:{pid:04X} usage_page=0x{up:04X} usage=0x{usage:04X} input_bytes={rlen}')
        proto = 2 if up == USAGE_PAGE_V2 else (1 if up == USAGE_PAGE_V1 else 0)
        if proto and rlen and (analog_target is None or proto > analog_target[0]):
            analog_target = (proto, path, rlen)

    if not found:
        print('No Wooting vendor HID interfaces found.')
        return 0
    if not analog_target or duration <= 0:
        return 0

    proto, path, rlen = analog_target
    h = kernel32.CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             None, OPEN_EXISTING, FILE_FLAG_OVERLAPPED, None)
    if h == INVALID_HANDLE_VALUE or not h:
        print(f'Open analog interface failed: {ctypes.get_last_error()}')
        return 1
    ev = kernel32.CreateEventW(None, True, False, None)
    try:
        deadline = time.monotonic() + duration
        reports = 0
        max_keys = 0
        deepest = 0
        rbuf = (ctypes.c_ubyte * rlen)()
        ov = OVERLAPPED(hEvent=ev)
        pending = False
        while time.monotonic() < deadline:
            if not pending:
                kernel32.ResetEvent(ev)
                got_bytes = wintypes.DWORD(0)
                if kernel32.ReadFile(wintypes.HANDLE(h), rbuf, rlen, ctypes.byref(got_bytes), ctypes.byref(ov)):
                    s = summarize(proto, bytes(rbuf[:got_bytes.value]))
                    if s:
                        reports += 1
                        max_keys = max(max_keys, s[0])
                        deepest = max(deepest, s[1])
                    continue
                if ctypes.get_last_error() != ERROR_IO_PENDING:
                    break
                pending = True
            wait_ms = max(1, int((deadline - time.monotonic()) * 1000))
            w = kernel32.WaitForSingleObject(ev, wait_ms)
            if w == 0:
                pending = False
                got_bytes = wintypes.DWORD(0)
                if kernel32.GetOverlappedResult(wintypes.HANDLE(h), ctypes.byref(ov), ctypes.byref(got_bytes), False):
                    s = summarize(proto, bytes(rbuf[:got_bytes.value]))
                    if s:
                        reports += 1
                        max_keys = max(max_keys, s[0])
                        deepest = max(deepest, s[1])
            else:
                break
        if pending:
            kernel32.CancelIo(wintypes.HANDLE(h))
        print(f'protocol={proto} sample_s={duration:.2f} reports={reports} keys_down={max_keys} deepest={deepest}')
    finally:
        kernel32.CloseHandle(ev)
        kernel32.CloseHandle(wintypes.HANDLE(h))
    return 0


if __name__ == '__main__':
    sys.exit(main())
