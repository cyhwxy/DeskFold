import ctypes
import os

u = ctypes.windll.user32
print("screen", u.GetSystemMetrics(0), u.GetSystemMetrics(1))
desk = os.path.join(os.environ["USERPROFILE"], "Desktop")
pub = os.path.join(os.environ.get("PUBLIC", r"C:\Users\Public"), "Desktop")
print("user desktop dirs:", [n for n in os.listdir(desk) if os.path.isdir(os.path.join(desk, n))][:20])
if os.path.isdir(pub):
    print("public desktop dirs:", [n for n in os.listdir(pub) if os.path.isdir(os.path.join(pub, n))][:20])
for m in ("comtypes", "win32com", "pywinauto", "pyautogui", "PIL"):
    try:
        __import__(m)
        print(m, "ok")
    except Exception as e:
        print(m, "missing")

# find desktop listview
def find_defview():
    k = ctypes.windll.kernel32
    u = ctypes.windll.user32
    u.FindWindowW.restype = ctypes.c_void_p
    u.FindWindowExW.restype = ctypes.c_void_p
    pm = u.FindWindowW("Progman", None)
    if pm:
        d = u.FindWindowExW(ctypes.c_void_p(pm), None, "SHELLDLL_DefView", None)
        if d:
            return d
    res = []
    EnumProc = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    buf = ctypes.create_unicode_buffer(64)
    def cb(h, lp):
        u.GetClassNameW(ctypes.c_void_p(h), buf, 64)
        if buf.value == "WorkerW":
            d = u.FindWindowExW(ctypes.c_void_p(h), None, "SHELLDLL_DefView", None)
            if d:
                res.append(d)
                return False
        return True
    u.EnumWindows(EnumProc(cb), 0)
    return res[0] if res else None

dv = find_defview()
u.FindWindowExW.restype = ctypes.c_void_p
lv = u.FindWindowExW(ctypes.c_void_p(dv), None, "SysListView32", None) if dv else None
print("defview", dv, "listview", lv)
