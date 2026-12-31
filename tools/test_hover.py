"""Verify hover prefetch: move real mouse over a folder icon, wait, click, check trace shows enum cached=1."""
import ctypes, os, sys, time
from ctypes import wintypes
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_e2e as T

u = ctypes.windll.user32
u.GetCursorPos.argtypes = [ctypes.POINTER(wintypes.POINT)]
u.SetCursorPos.argtypes = [ctypes.c_int, ctypes.c_int]

class MOUSEINPUT(ctypes.Structure):
    _fields_ = [("dx", ctypes.c_long), ("dy", ctypes.c_long), ("mouseData", ctypes.c_ulong),
                ("dwFlags", ctypes.c_ulong), ("time", ctypes.c_ulong), ("dwExtraInfo", ctypes.c_size_t)]
class INPUT(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [("mi", MOUSEINPUT), ("pad", ctypes.c_byte * 32)]
    _anonymous_ = ("u",)
    _fields_ = [("type", ctypes.c_ulong), ("u", _U)]

def move_to(x, y):
    pt = wintypes.POINT()
    u.GetCursorPos(ctypes.byref(pt))
    u.SetCursorPos(pt.x, pt.y)  # no-op anchor
    u.SetCursorPos(x, y)
    inp = INPUT(); inp.type = 0
    inp.mi = MOUSEINPUT(1, 1, 0, 0x0001, 0, 0)  # MOVE (relative +1,+1 from new pos? use absolute instead)
    # use absolute: normalize to 0..65535
    sw, sh = u.GetSystemMetrics(0), u.GetSystemMetrics(1)
    inp.mi = MOUSEINPUT(int(x * 65535 / (sw - 1)), int(y * 65535 / (sh - 1)), 0, 0x8001, 0, 0)
    u.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))

name = sys.argv[1] if len(sys.argv) > 1 else "开发与终端"
target = None
deadline = time.time() + 12
prev = None
while time.time() < deadline:
    T.ensure_desktop()
    items, lv = T.list_desktop_items()
    hits = [r for (n, r) in items if n == name]
    if hits and 0 <= hits[0][0] and hits[0][2] <= u.GetSystemMetrics(0) and 0 <= hits[0][1] and hits[0][3] <= u.GetSystemMetrics(1):
        if prev == hits[0]:
            target = hits[0]; break
        prev = hits[0]
    else:
        prev = None
    time.sleep(0.3)
if not target:
    print("target not stable"); sys.exit(1)
cx, cy = (target[0] + target[2]) // 2, (target[1] + target[3]) // 2
log = os.path.join(os.environ.get("TEMP", ""), "deskfold_trace.log")
pos = os.path.getsize(log) if os.path.exists(log) else 0
T.ensure_desktop()
move_to(900, 400); time.sleep(0.1)
move_to(cx, cy); time.sleep(0.6)   # give hover prefetch time to finish
T.click_at(cx, cy)
time.sleep(0.3)
with open(log, "rb") as f:
    f.seek(pos)
    chunk = f.read().decode("utf-8", "replace")
print(chunk)
print("RESULT:", "PASS" if "cached=1" in chunk else "FAIL")
