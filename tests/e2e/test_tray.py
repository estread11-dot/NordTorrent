"""Крестик прячет окно, программа работает дальше; выход — через значок возле часов."""
from driver import *
from tracker import Tracker
from bt import make_torrent


def end_session(pid):
    """Говорит окнам программы то же, что Windows перед выключением. Ищет и скрытые окна."""
    user32 = ctypes.windll.user32
    user32.OpenDesktopW.restype = ctypes.c_void_p
    found = []

    @ctypes.WINFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p)
    def each(hwnd, _):
        owner = ctypes.c_ulong()
        user32.GetWindowThreadProcessId(ctypes.c_void_p(hwnd), ctypes.byref(owner))
        title = ctypes.create_unicode_buffer(200)
        user32.GetWindowTextW(ctypes.c_void_p(hwnd), title, 200)
        if owner.value == pid and title.value.startswith("NordTorrent"):
            found.append(hwnd)
        return 1

    def send():
        # Окна проверок стоят на своём рабочем столе, а послать им сообщение можно только оттуда же.
        desktop = user32.OpenDesktopW(os.environ["NORD_TEST_DESKTOP"], 0, False, 0x01FF)
        if not desktop or not user32.SetThreadDesktop(ctypes.c_void_p(desktop)):
            return
        user32.EnumDesktopWindows(ctypes.c_void_p(desktop), each, None)
        for message in (0x0011, 0x0016):  # WM_QUERYENDSESSION, WM_ENDSESSION
            for hwnd in found:
                result = ctypes.c_size_t()
                user32.SendMessageTimeoutW(ctypes.c_void_p(hwnd), message, ctypes.c_size_t(int(message == 0x0016)), ctypes.c_size_t(0), 0, 10000, ctypes.byref(result))

    thread = threading.Thread(target=send)  # новый поток: сменить рабочий стол может только поток без окон
    thread.start()
    thread.join()
    return len(found)


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "src"
    make_content(src, {"Фильм.mkv": 12_000_000, "Книга.pdf": 300_000}, 5)
    for n in ("Фильм.mkv", "Книга.pdf"):
        make_torrent(src / n, WORK / f"{n}.torrent", [tr.url], piece=65536)
    a = Client("А", "127.0.0.2", 47801, upLimit=900 * 1024).start()
    for n in ("Фильм.mkv", "Книга.pdf"):
        a.add_torrent(WORK / f"{n}.torrent", folder=src)
        a.wait_state(n, "Раздаётся")

    shown = lambda c: c.do("get", widget="mainWindow")["visible"]
    cross = lambda c: c.do("close", widget="mainWindow")
    hint = "NordTorrent продолжает работать"

    print("1. Новая установка")
    b = Client("Б", "127.0.0.3", 47802).start()
    check("значок возле часов есть сразу", b.do("tray")["visible"])
    b.add_torrent(WORK / "Фильм.mkv.torrent")
    b.wait("загрузка пошла", lambda: b.task("Фильм.mkv")["downloaded"] > 0)
    cross(b)
    b.wait("окно спрятано", lambda: not shown(b), 5)
    at = b.task("Фильм.mkv")["downloaded"]
    b.wait("загрузка идёт без окна", lambda: b.task("Фильм.mkv")["downloaded"] > at + 1_000_000, 20)
    check("крестик прячет окно, загрузка продолжается", b.proc.poll() is None and not shown(b) and b.do("tray")["visible"])
    check("программа один раз подсказывает, где её искать", b.state()["notices"].count(hint) == 1)
    b.do("tray", click=True)
    b.wait("окно вернулось", lambda: shown(b), 5)
    check("щелчок по значку возвращает окно", True)
    cross(b)
    b.wait("окно спрятано", lambda: not shown(b), 5)
    check("второй раз подсказки нет", b.state()["notices"].count(hint) == 1)
    subprocess.run([str(EXE), "--profile", str(b.profile)], check=True, timeout=30)
    b.wait("окно вернулось", lambda: shown(b), 10)
    check("повторный запуск программы тоже возвращает окно", True)
    cross(b)
    b.wait("окно спрятано", lambda: not shown(b), 5)
    b.add_torrent(WORK / "Книга.pdf.torrent", by="args")
    b.wait_state("Книга.pdf", "Раздаётся")
    check("файл .torrent открывается, пока программа спрятана", shown(b))
    cross(b)
    b.wait("окно спрятано", lambda: not shown(b), 5)
    b.wait_state("Фильм.mkv", "Раздаётся")
    items = b.do("tray")["items"]
    check("в меню значка есть выход", items[-1] == "Выход", ", ".join(items))
    b.do("tray", choose="Выход")
    b.pipe.close()
    check("«Выход» в меню значка завершает программу", b.proc.wait(30) == 0)
    check("файл загружен целиком", sha256(b.downloads / "Фильм.mkv") == sha256(src / "Фильм.mkv"))

    print("2. Настройки от первой версии")
    c = Client("В", "127.0.0.4", 47803, closeToTray=False).start()  # так записала бы прежняя программа
    cross(c)
    c.wait("окно спрятано", lambda: not shown(c), 5)
    check("после обновления крестик прячет окно сам", c.proc.poll() is None)
    c.do("tray", click=True)
    c.wait("окно вернулось", lambda: shown(c), 5)
    c.do("action", name="actSettings")
    c.wait_window("settingsDialog")
    c.do("set", widget="settingsDialog/setCloseTray", value=False)
    c.do("click", widget="settingsDialog/settingsOk")
    c.wait_no_window("settingsDialog")
    c.quit()
    c.start(fresh_settings=False)
    cross(c)
    c.pipe.close()
    check("снятая галочка «Закрывать в трей» запоминается: крестик завершает программу", c.proc.wait(30) == 0)

    print("3. Выход и сразу новый запуск")
    tr.slow_stop = 6  # трекер медлит, поэтому программа закрывается не мгновенно
    d = Client("Г", "127.0.0.5", 47804).start()
    d.add_torrent(WORK / "Книга.pdf.torrent")
    d.wait_state("Книга.pdf", "Раздаётся")
    d.do("action", name="actExit")
    d.pipe.close()
    time.sleep(0.3)
    old, t0 = d.proc, time.time()
    d.start(args=[WORK / "Фильм.mkv.torrent"], fresh_settings=False)
    took = time.time() - t0
    d.wait_window("addTorrentDialog", 20)
    check("файл, открытый во время выхода, не потерян: его откроет новая копия", old.poll() == 0 and took > 1 and len(d.tasks()) == 1, f"новая копия ждала {took:.1f} с")
    d.do("click", widget="addTorrentDialog/addCancel")
    d.wait_no_window("addTorrentDialog")
    tr.slow_stop = 0
    d.quit()

    print("4. Windows выключается, а окно ни разу не открывали")
    d.start(args=["--minimized"], fresh_settings=False)
    d.wait_state("Книга.pdf", "Раздаётся")
    check("программа запущена свёрнутой, видно только значок", not shown(d) and d.do("tray")["visible"])
    told = d.wait("окно программы найдено", lambda: end_session(d.proc.pid), 10, 0.5)
    d.wait("состояние сохранено", lambda: not (d.profile / "running.flag").exists(), 15)
    d.kill()
    d.start(fresh_settings=False)
    d.wait_state("Книга.pdf", "Раздаётся")
    check("состояние сохранено, после включения никаких сообщений об аварии", told > 0 and "аварийно" not in (d.state().get("infoText") or ""))

    print("5. Несколько файлов открыли разом, а программа не запущена")
    d.quit()
    many = [WORK / f"файл {i}.torrent" for i in range(6)]
    for i, t in enumerate(many):
        make_content(src, {f"мелочь {i}.bin": 20_000 + i}, 60 + i)
        make_torrent(src / f"мелочь {i}.bin", t, [tr.url], piece=32768)
    for attempt in range(4):
        f = Client(f"Много {attempt}", "127.0.0.6", 47805, showAddDialog=False)
        f.profile.mkdir(parents=True)
        f.downloads.mkdir(parents=True)
        (f.profile / "settings.json").write_text(json.dumps(f.settings, ensure_ascii=False), "utf-8")
        names = [f"nord-many-{os.getpid()}-{attempt}-{i}" for i in range(len(many))]
        copies = [subprocess.Popen([str(EXE), "--profile", str(f.profile), "--automation", n, str(t)]) for n, t in zip(names, many)]
        deadline = time.time() + 30
        while time.time() < deadline and sum(c.poll() is None for c in copies) > 1:
            time.sleep(0.1)
        left = [i for i, c in enumerate(copies) if c.poll() is None]
        if len(left) != 1 or any(c.poll() for c in copies):
            check("осталась одна копия программы", False, f"коды {[c.poll() for c in copies]}")
        f.proc, f.buffer = copies[left[0]], b""
        f.pipe = open(rf"\\.\pipe\{names[left[0]]}", "r+b", buffering=0)
        f.wait("все торренты добавлены", lambda: len(f.tasks()) == len(many), 20)
        f.quit()
    check("ни один файл не потерян, программа запущена в одном экземпляре", True, f"по {len(many)} файлов, {attempt + 1} раза")
    d.start(fresh_settings=False)

    print("6. Щелчок по уведомлению")
    d.settings["notifyOnComplete"] = True
    d.quit()
    d.start()
    d.add_torrent(WORK / "Фильм.mkv.torrent", start=False)
    d.command("actStart", "Фильм.mkv")
    rows = [x["cells"][0] for x in d.do("get", widget="categoryPanel")["rows"][0]["children"]]
    d.do("row", widget="categoryPanel", value=0, child=next(i for i, x in enumerate(rows) if x.startswith("Загру")))
    d.do("set", widget="searchEdit", value="нет такого")
    cross(d)
    d.wait_state("Фильм.mkv", "Раздаётся")
    d.wait("уведомление", lambda: "Загрузка завершена" in d.state()["notices"], 10)
    d.do("tray", message=True)
    d.wait("окно открылось на этом торренте", lambda: shown(d) and d.do("selected")["ids"] == [d.task("Фильм.mkv")["id"]], 10)
    check("уведомление открывает окно на загруженном торренте, даже если он был скрыт отбором", len(d.do("rows")["rows"]) == 2)
    d.quit()
    a.quit()
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
