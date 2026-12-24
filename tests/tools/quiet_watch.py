"""Следит, чтобы окна проверок не вылезали поверх окон пользователя и не отбирали клавиатуру.
Смотрит только на порядок окон и на то, какой программе они принадлежат.

    python tests/tools/quiet_watch.py <секунд>
"""
import ctypes, ctypes.wintypes as w, pathlib, sys, time

sys.stdout.reconfigure(encoding="utf-8")
user32, kernel32, dwm = ctypes.windll.user32, ctypes.windll.kernel32, ctypes.windll.dwmapi
user32.GetForegroundWindow.restype = w.HWND
kernel32.OpenProcess.restype = w.HANDLE
WATCHED = {"nordtorrenttest.exe", "make_video.exe", "windowssandbox.exe", "windowssandboxclient.exe", "windowssandboxremotesession.exe"}
SHELL = {"Progman", "WorkerW", "Shell_TrayWnd", "Shell_SecondaryTrayWnd"}  # рабочий стол и панель задач
names = {}


def program(hwnd):
    pid = w.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    if pid.value not in names:
        h = kernel32.OpenProcess(0x1000, False, pid.value)
        size, buf = w.DWORD(1024), ctypes.create_unicode_buffer(1024)
        ok = h and kernel32.QueryFullProcessImageNameW(w.HANDLE(h), 0, buf, ctypes.byref(size))
        names[pid.value] = pathlib.PureWindowsPath(buf.value).name.lower() if ok else "?"
        if h:
            kernel32.CloseHandle(w.HANDLE(h))
    return names[pid.value]


def shown(hwnd):
    """Видит ли это окно человек: оно не скрыто, не свёрнуто, не прозрачно и не нулевого размера."""
    if not user32.IsWindowVisible(hwnd) or user32.IsIconic(hwnd):
        return False
    cloaked = w.DWORD()
    dwm.DwmGetWindowAttribute(hwnd, 14, ctypes.byref(cloaked), 4)
    r = w.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(r))
    return not cloaked.value and r.right - r.left > 1 and r.bottom - r.top > 1


def windows():
    """Видимые окна сверху вниз: [(окно, программа)]."""
    out = []

    @ctypes.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def each(hwnd, _):
        if shown(hwnd):
            name = ctypes.create_unicode_buffer(64)
            user32.GetClassNameW(hwnd, name, 64)
            if name.value not in SHELL:
                out.append((hwnd, program(hwnd)))
        return True

    user32.EnumWindows(each, 0)
    return out


def main():
    until, looks, above, focus, seen = time.time() + float(sys.argv[1]), 0, 0, 0, set()
    while time.time() < until:
        looks += 1
        rows = windows()
        mine = [i for i, (_, p) in enumerate(rows) if p in WATCHED]
        others = [i for i, (_, p) in enumerate(rows) if p not in WATCHED]
        seen.update(rows[i][0] for i in mine)
        above += bool(mine and others and mine[0] < others[-1])
        front = user32.GetForegroundWindow()
        focus += bool(front and program(front) in WATCHED)
        time.sleep(0.03)
    print(f"взглядов: {looks}, окон проверок замечено: {len(seen)}, раз окно проверок было выше чужого: {above}, раз оно было активным: {focus}")


if __name__ == "__main__":
    main()
