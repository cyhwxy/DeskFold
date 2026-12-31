"""Multi-step E2E flow test for DeskFold (hover prefetch, warm show, resize, Esc, outside click, open item)."""
import ctypes
import os
import shutil
import subprocess
import sys
import time
from ctypes import wintypes

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_e2e as T

u = T.u
user32 = ctypes.windll.user32

BUILD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build")

VK_ESCAPE = 0x1B


def key_tap(vk):
    user32.keybd_event(vk, 0, 0, 0)
    time.sleep(0.02)
    user32.keybd_event(vk, 0, 2, 0)


def find_target(name, timeout=12.0):
    """Wait until the desktop layout is stable and the target rect lies in-screen."""
    sw, sh = u.GetSystemMetrics(0), u.GetSystemMetrics(1)
    prev = None
    deadline = time.time() + timeout
    while time.time() < deadline:
        T.ensure_desktop()
        items, lv = T.list_desktop_items()
        hits = [(n, r) for (n, r) in items if n == name]
        if hits:
            l, t, r, b = hits[0][1]
            if 0 <= l < r <= sw and 0 <= t < b <= sh:
                if prev == hits[0][1]:
                    return hits[0][1], items
                prev = hits[0][1]
            else:
                prev = None
        else:
            prev = None
        time.sleep(0.3)
    return None, None


def wait_visible(vis, timeout=2.0):
    t0 = time.perf_counter()
    while time.perf_counter() - t0 < timeout:
        st = T.popup_state()
        if st and st[1] == vis:
            return st, time.perf_counter() - t0
        time.sleep(0.002)
    return None, timeout


def center(r):
    return (r[0] + r[2]) // 2, (r[1] + r[3]) // 2


def section(title):
    print(f"\n=== {title} ===")


def main():
    results = []

    def check(name, ok, info=""):
        results.append((name, ok))
        print(("PASS " if ok else "FAIL ") + name + (f"  {info}" if info else ""))

    # Clean up leftovers from a previous run.
    desk = os.path.join(os.environ.get("USERPROFILE", r"C:\Users\Administrator"), "Desktop")
    testdir = os.path.join(desk, "DeskFoldTest")
    if os.path.isdir(testdir):
        shutil.rmtree(testdir, ignore_errors=True)

    section("A. hover prefetch + warm click on 影音")
    rect, items = find_target("影音")
    if not rect:
        print("cannot stabilize layout; abort")
        return 1
    cx, cy = center(rect)
    T.ensure_desktop()
    u.SetCursorPos(cx, cy)
    time.sleep(0.45)  # let hover prefetch finish
    before = T.popup_state()
    T.click_at(cx, cy)
    st, dt = wait_visible(True, 2.0)
    check("popup visible on click", st is not None, f"latency={dt*1000:.1f}ms state={st}")
    time.sleep(0.45)
    from PIL import ImageGrab
    ImageGrab.grab().save(os.path.join(BUILD, "flow_a_yingyin.png"))

    section("B. Esc closes popup")
    key_tap(VK_ESCAPE)
    st, dt = wait_visible(False, 1.0)
    check("Esc hides popup", st is not None, f"{dt*1000:.1f}ms")

    section("C. click empty desktop hides popup")
    T.ensure_desktop()
    T.click_at(cx, cy)
    st, dt = wait_visible(True, 2.0)
    check("popup re-opened", st is not None, f"{dt*1000:.1f}ms")
    time.sleep(0.15)
    # pick an empty desktop point: scan for a point not inside any item rect and not inside popup
    pop = T.popup_state()
    pr = pop[2] if pop else (0, 0, 0, 0)
    empty = None
    for (yy, xx) in [(400, 900), (300, 960), (450, 820), (520, 900), (250, 760)]:
        if all(not (l <= xx <= r and t <= yy <= b) for _, (l, t, r, b) in items):
            if not (pr[0] <= xx <= pr[2] and pr[1] <= yy <= pr[3]):
                empty = (xx, yy)
                break
    if empty:
        T.click_at(*empty)
        st, dt = wait_visible(False, 1.0)
        check("click outside hides popup", st is not None, f"pt={empty} {dt*1000:.1f}ms")
    else:
        check("click outside hides popup", False, "no empty point found")

    section("D. A -> B -> A (resize keeps icons)")
    rect, items = find_target("影音")
    if rect:
        T.ensure_desktop()
        T.click_at(*center(rect))
        st, dt = wait_visible(True, 2.0)
        popA = st[2] if st else None
        time.sleep(0.35)
        rect2, items2 = find_target("游戏")
        if rect2:
            T.ensure_desktop()
            T.click_at(*center(rect2))
            time.sleep(0.35)
            st2 = T.popup_state()
            popB = st2[2] if st2 else None
            ImageGrab.grab().save(os.path.join(BUILD, "flow_d_game.png"))
            check("switched to 游戏", st2 is not None and st2[1], f"rect={popB}")
            T.ensure_desktop()
            T.click_at(*center(rect))
            time.sleep(0.5)
            st3 = T.popup_state()
            check("back to 影音 visible", st3 is not None and st3[1], f"rect={st3[2] if st3 else None}")
            ImageGrab.grab().save(os.path.join(BUILD, "flow_d_back.png"))
            key_tap(VK_ESCAPE)
            wait_visible(False, 0.6)
        else:
            check("source B layout", False)

    section("E. open item from popup (test folder)")
    os.makedirs(testdir, exist_ok=True)
    with open(os.path.join(testdir, "打开我.txt"), "w", encoding="utf-8") as f:
        f.write("hello deskfold\n")
    time.sleep(1.0)  # desktop change event -> rect cache rebuild
    rect, items = find_target("DeskFoldTest")
    if rect:
        T.ensure_desktop()
        T.click_at(*center(rect))
        st, dt = wait_visible(True, 2.0)
        check("test folder popup visible", st is not None, f"latency={dt*1000:.1f}ms rect={st[2] if st else None}")
        time.sleep(0.4)
        if st:
            l, t, r, b = st[2]
            # single item: cell center x = l + 10 + 39, y = t + 10 + 26 + 47
            T.click_at(l + 49, t + 10 + 26 + 47)
            time.sleep(0.8)
            fg = u.GetForegroundWindow()
            fg_cls = T.cls_of(fg) if fg else ""
            st_after = T.popup_state()
            opened = fg_cls in ("Notepad", "ApplicationFrameWindow") or (st_after is not None and not st_after[1])
            check("item click hides popup", st_after is not None and not st_after[1], f"fg={fg_cls}")
            # .txt association on this machine opens the "Open With" chooser; both count as launched.
            check("item launched (shell handler opened)",
                  any(k in fg_cls for k in ("Notepad", "ApplicationFrame", "Open With")), f"fg={fg_cls}")
            if "Open With" in fg_cls:
                subprocess.run(["cmd", "/c", "taskkill", "/F", "/IM", "OpenWith.exe"], capture_output=True)
            # close notepad
            if "Notepad" in fg_cls:
                subprocess.run(["cmd", "/c", "taskkill", "/F", "/IM", "notepad.exe"], capture_output=True)
            ImageGrab.grab().save(os.path.join(BUILD, "flow_e_after_open.png"))
    else:
        check("test folder found on desktop", False)
    shutil.rmtree(testdir, ignore_errors=True)

    print("\nSUMMARY:", sum(1 for _, ok in results if ok), "/", len(results), "passed")
    return 0 if all(ok for _, ok in results) else 2


if __name__ == "__main__":
    sys.exit(main())
