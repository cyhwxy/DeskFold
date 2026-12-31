"""End-to-end test for DeskFold popup.

Usage: python tools/test_e2e.py <folder_display_name> [--no-click] [--out name.png]
Requires: app already running, comtypes, pyautogui, Pillow.
"""
import ctypes
import os
import sys
import time
from ctypes import wintypes

import comtypes
import comtypes.client
import pyautogui
from PIL import ImageGrab

ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
u = ctypes.windll.user32
u.FindWindowW.restype = ctypes.c_void_p
u.FindWindowW.argtypes = [ctypes.c_wchar_p, ctypes.c_wchar_p]
u.FindWindowExW.restype = ctypes.c_void_p
u.FindWindowExW.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_wchar_p]
u.GetWindowRect.argtypes = [ctypes.c_void_p, ctypes.POINTER(wintypes.RECT)]
u.IsWindowVisible.argtypes = [ctypes.c_void_p]
u.GetForegroundWindow.restype = ctypes.c_void_p
u.GetClassNameW.argtypes = [ctypes.c_void_p, ctypes.c_wchar_p, ctypes.c_int]

DESKTOP_CLASSES = {"Progman", "WorkerW", "SHELLDLL_DefView", "SysListView32"}


def cls_of(hwnd):
    buf = ctypes.create_unicode_buffer(64)
    u.GetClassNameW(ctypes.c_void_p(hwnd), buf, 64)
    return buf.value


def find_defview():
    pm = u.FindWindowW("Progman", None)
    if pm:
        d = u.FindWindowExW(ctypes.c_void_p(pm), None, "SHELLDLL_DefView", None)
        if d:
            return d
    res = []
    EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)

    def cb(h, lp):
        if cls_of(h) == "WorkerW":
            d = u.FindWindowExW(ctypes.c_void_p(h), None, "SHELLDLL_DefView", None)
            if d:
                res.append(d)
                return False
        return True

    u.EnumWindows(EnumProc(cb), 0)
    return res[0] if res else None


def list_desktop_items():
    """Return list of (name, (l,t,r,b)) for desktop listview items via MSAA."""
    comtypes.CoInitializeEx(comtypes.COINIT_APARTMENTTHREADED)
    acc_mod = comtypes.client.GetModule("oleacc.dll")
    dv = find_defview()
    lv = u.FindWindowExW(ctypes.c_void_p(dv), None, "SysListView32", None)
    pacc = ctypes.POINTER(acc_mod.IAccessible)()
    ctypes.oledll.oleacc.AccessibleObjectFromWindow(
        ctypes.c_void_p(lv), ctypes.c_ulong(-4), ctypes.byref(acc_mod.IAccessible._iid_),
        ctypes.cast(ctypes.byref(pacc), ctypes.c_void_p))
    acc = pacc.QueryInterface(acc_mod.IAccessible)
    # MSAA item coords are window-origin-relative when the desktop listview is
    # offset from the virtual-screen origin; normalize them.
    r = wintypes.RECT()
    u.GetWindowRect(ctypes.c_void_p(lv), ctypes.byref(r))
    ox = r.left - u.GetSystemMetrics(76)
    oy = r.top - u.GetSystemMetrics(77)
    n = acc.accChildCount
    out = []
    for i in range(1, n + 1):
        try:
            name = acc.accName(i)
            l, t, w, h = acc.accLocation(i)
            out.append((name, (l - ox, t - oy, l + w - ox, t + h - oy)))
        except Exception:
            pass
    return out, lv


def popup_state():
    h = u.FindWindowW("DeskFoldPopup", None)
    if not h:
        return None
    vis = bool(u.IsWindowVisible(ctypes.c_void_p(h)))
    r = wintypes.RECT()
    u.GetWindowRect(ctypes.c_void_p(h), ctypes.byref(r))
    return h, vis, (r.left, r.top, r.right, r.bottom)


def wait_popup(pred, timeout=2.0):
    t0 = time.perf_counter()
    while time.perf_counter() - t0 < timeout:
        st = popup_state()
        if st and pred(st):
            return st, time.perf_counter() - t0
        time.sleep(0.001)
    return None, timeout


def ensure_desktop(timeout=3.0):
    """Bring desktop to the foreground unless it already is."""
    t0 = time.perf_counter()
    while time.perf_counter() - t0 < timeout:
        fg = u.GetForegroundWindow()
        c = cls_of(fg) if fg else ""
        if c in DESKTOP_CLASSES:
            return True
        pyautogui.FAILSAFE = False
        pyautogui.hotkey("win", "d")
        time.sleep(0.7)
    print("WARNING: could not confirm desktop foreground; fg class =", cls_of(u.GetForegroundWindow()))
    return False


def click_at(x, y):
    """Fast synthetic click via SendInput (no pyautogui pause)."""
    class MOUSEINPUT(ctypes.Structure):
        _fields_ = [("dx", ctypes.c_long), ("dy", ctypes.c_long), ("mouseData", ctypes.c_ulong),
                    ("dwFlags", ctypes.c_ulong), ("time", ctypes.c_ulong),
                    ("dwExtraInfo", ctypes.c_size_t)]

    class INPUT(ctypes.Structure):
        class _U(ctypes.Union):
            _fields_ = [("mi", MOUSEINPUT), ("pad", ctypes.c_byte * 32)]
        _anonymous_ = ("u",)
        _fields_ = [("type", ctypes.c_ulong), ("u", _U)]

    def send(dx, dy, flags):
        inp = INPUT()
        inp.type = 0
        inp.mi = MOUSEINPUT(dx, dy, 0, flags, 0, 0)
        u.SendInput(1, ctypes.byref(inp), ctypes.sizeof(INPUT))

    u.SetCursorPos(int(x), int(y))
    time.sleep(0.03)
    send(0, 0, 0x0001)  # MOVE
    send(0, 0, 0x0002)  # LEFTDOWN
    time.sleep(0.02)
    send(0, 0, 0x0004)  # LEFTUP


if __name__ == "__main__":
    args = [a for a in sys.argv[1:]]
    target = None
    no_click = "--no-click" in args
    out_name = "shot_popup.png"
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--out":
            out_name = args[i + 1]
            i += 2
            continue
        if a == "--no-click":
            i += 1
            continue
        if target is None:
            target = a
        i += 1

    comtypes.CoInitializeEx(comtypes.COINIT_APARTMENTTHREADED)
    ensure_desktop()

    # The display layout in this environment changes now and then (a virtual
    # second monitor appears/disappears), which shifts MSAA rects. Wait until
    # the target's rect is stable and lies inside the primary monitor.
    sw, sh = u.GetSystemMetrics(0), u.GetSystemMetrics(1)
    prev_rect = None
    hit = None
    name = None
    deadline = time.time() + 15.0
    while time.time() < deadline:
        ensure_desktop()
        items, lv = list_desktop_items()
        hits = [(n, rc) for (n, rc) in items if n == target]
        if hits and all(0 <= hits[0][1][0] < hits[0][1][2] <= sw and 0 <= hits[0][1][1] < hits[0][1][3] <= sh for _ in [0]):
            if prev_rect == hits[0][1]:
                hit = hits[0]
                break
            prev_rect = hits[0][1]
        else:
            prev_rect = None
        time.sleep(0.3)
    if hit is None:
        items, lv = list_desktop_items()
        print(f"desktop items: {len(items)} screen=({sw},{sh})")
        print("target not stable/in-screen:", target, "| candidates:", [n for n, _ in items][:40])
        sys.exit(1)
    name, (l, t, r, b) = hit
    cx, cy = (l + r) // 2, (t + b) // 2
    print(f"target {name!r} rect=({l},{t},{r},{b}) click=({cx},{cy})")

    if no_click:
        sys.exit(0)

    before = popup_state()
    print("popup before:", before)
    click_at(cx, cy)
    st, dt = wait_popup(lambda s: s[1] and s != before)
    print("popup after:", st, "latency_s:", round(dt, 4))
    time.sleep(0.5)
    shot = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", out_name)
    ImageGrab.grab().save(shot)
    print("screenshot:", os.path.abspath(shot))
