"""Проверка загруженного антивирусом: чистое, заражённое, сбой, прерванная проверка."""
from driver import *
from tracker import Tracker
from bt import make_torrent

FAKE = pathlib.Path(__file__).with_name("fake_defender.py")
LOG = WORK / "спрошено.log"
ENV = {"NORD_TEST_SCANNER": f"{sys.executable}|{FAKE}", "NORD_FAKE_LOG": str(LOG)}


def scan_line(c, task):
    c.select(task)
    c.do("set", widget="detailsPanel", value=1)
    return c.text("detailsPanel/info_scan")


def defender_works():
    import winreg
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows Defender") as k:
            exe = pathlib.Path(winreg.QueryValueEx(k, "InstallLocation")[0]) / "MpCmdRun.exe"
        sample = WORK / "проба.txt"
        sample.write_text("обычный текст", "utf-8")
        r = subprocess.run([str(exe), "-Scan", "-ScanType", "3", "-File", str(sample), "-DisableRemediation"], capture_output=True, timeout=120)
        return r.returncode == 0
    except (OSError, subprocess.SubprocessError):
        return False


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src, {"Чистое/книга.bin": 900_000, "Чистое/ещё/обложка.bin": 300_000, "Свежее.bin": 700_000, "Обычный.bin": 500_000}, 91)
    (src / "Опасное").mkdir()
    (src / "Опасное" / "установка программы.bin").write_bytes(os.urandom(200_000) + b"NORD-TEST-THREAT" + os.urandom(200_000))
    (src / "Опасное" / "прочти.txt").write_bytes(b"text" * 100)
    (src / "Медленное.bin").write_bytes(os.urandom(300_000) + b"NORD-TEST-SLOW")
    (src / "Неудача.bin").write_bytes(os.urandom(300_000) + b"NORD-TEST-BROKEN")
    names = ["Чистое", "Опасное", "Медленное.bin", "Неудача.bin", "Свежее.bin", "Обычный.bin"]
    tor = {}
    for n in names:
        tor[n] = WORK / f"{pathlib.Path(n).stem}.torrent"
        make_torrent(src / n, tor[n], [tr.url], piece=32768)
    a = Client("А", "127.0.0.2", 47251, maxActive=0, maxActiveDownloads=0).start(env=ENV)
    for n in names:
        a.add_torrent(tor[n], folder=src)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == len(names) and all(t["state"] == "Раздаётся" for t in a.tasks()))
    time.sleep(1)
    check("файлы, которые уже лежали на диске, сами не проверяются", not LOG.exists() and scan_line(a, "Чистое") == "файлы ещё не проверялись")

    print("1. Настоящий антивирус Windows")
    works = defender_works()
    r = Client("Н", "127.0.0.5", 47255).start()
    r.add_torrent(tor["Обычный.bin"])
    r.wait("ответ антивируса", lambda: r.task("Обычный.bin") and not scan_line(r, "Обычный.bin").startswith("файлы"), 120)
    line = scan_line(r, "Обычный.bin")
    if works:
        check("загруженное проверено защитником Windows", line.startswith("угроз не найдено") and "(Microsoft Defender)" in line, line)
    else:
        check("антивируса в этой Windows нет — программа так и говорит и работает дальше", line.startswith("проверить не удалось") and r.task("Обычный.bin")["state"] == "Раздаётся", line)
    r.quit()

    print("2. Чистый торрент")
    done = WORK / "Готовое"
    marker = WORK / "запущено.txt"
    script = WORK / "после загрузки.py"
    script.write_text("import sys; open(sys.argv[1], 'a', encoding='utf-8').write(sys.argv[2] + '\\n')", "utf-8")
    run = f'"{sys.executable}" "{script}" "{marker}" "%N"'
    b = Client("Б", "127.0.0.3", 47252, moveDoneOn=True, moveDoneDir=str(done), moveDoneOnlyDefault=False, runOnDone=run, player=sys.executable).start(env=ENV)
    b.add_torrent(tor["Чистое"])
    b.wait("перенесено", lambda: (b.task("Чистое") or {}).get("folder", "").endswith("Готовое"), 40)
    b.wait("программа запущена", lambda: marker.exists() and "Чистое" in marker.read_text("utf-8"), 20)
    check("сначала проверка, потом перенос и запуск вашей программы", LOG.read_text("utf-8").split("\n")[0] == str(b.downloads / "Чистое"), LOG.read_text("utf-8").split("\n")[0])
    line = scan_line(b, "Чистое")
    check("результат виден на вкладке «Информация»", line.startswith("угроз не найдено, проверено ") and "Microsoft Defender" in line, line)

    print("3. Заражённый торрент")
    b.add_torrent(tor["Опасное"])
    t = b.wait_state("Опасное", "Найдена угроза", 40)
    check("раздача остановлена, угроза и файл названы", t["mode"] == 2 and t["error"] == "Антивирус нашёл угрозу: Virus:Test/NordHarmless — Опасное\\установка программы.bin", t["error"])
    time.sleep(1.5)
    check("заражённое не перенесено и программе не передано", pathlib.Path(t["folder"]) == b.downloads and not (done / "Опасное").exists() and "Опасное" not in marker.read_text("utf-8"))
    check("сама программа ничего не удалила", (b.downloads / "Опасное" / "установка программы.bin").exists())
    s = b.state()
    check("есть заметное предупреждение", "Антивирус нашёл угрозу в «Опасное»" in (s.get("infoText") or ""), s.get("infoText"))
    b.command("actStart", "Опасное")
    box = b.wait("вопрос перед запуском", lambda: (lambda q: q if q.get("ok") else None)(b.ask("box")), 10)
    check("перед запуском заражённого программа переспрашивает", "заражённые файлы получат и другие" in box["text"])
    b.do("box", press="Нет" if "Нет" in box["buttons"] else box["buttons"][-1])
    time.sleep(1)
    check("после «Нет» торрент стоит", b.task("Опасное")["state"] == "Найдена угроза")
    b.do("watch", id=b.task("Опасное")["id"], file=0)  # «Смотреть» в стороннем плеере
    box = b.wait("вопрос перед открытием", lambda: (lambda q: q if q.get("ok") else None)(b.ask("box")), 10)
    check("и перед открытием файла в другой программе тоже", "Открывать файлы из него опасно" in box["text"])
    b.do("box", press="Нет")

    print("4. Сбой проверки")
    b.add_torrent(tor["Неудача.bin"])
    b.wait("перенесено", lambda: (b.task("Неудача.bin") or {}).get("folder", "").endswith("Готовое"), 40)
    line = scan_line(b, "Неудача.bin")
    check("если антивирус не ответил, об этом сказано, а работа продолжается", line == "проверить не удалось: защитник Windows ответил кодом 0x80508023", line)

    print("5. Выход из программы во время проверки")
    b.add_torrent(tor["Медленное.bin"])
    b.wait("проверка идёт", lambda: b.task("Медленное.bin") and scan_line(b, "Медленное.bin") == "файлы проверяются…", 30)
    t0 = time.time()
    b.quit()
    check("программа закрывается, не дожидаясь антивируса", time.time() - t0 < 12, f"{time.time() - t0:.1f} с")
    b.start(env=ENV)
    check("предупреждение об угрозе пережило перезапуск", b.wait("список", lambda: b.task("Опасное"), 20)["state"] == "Найдена угроза")
    b.wait("проверка доведена до конца", lambda: b.task("Медленное.bin")["folder"].endswith("Готовое"), 40)
    check("прерванная проверка повторена, перенос выполнен", scan_line(b, "Медленное.bin").startswith("угроз не найдено"))

    print("6. Выключено в настройках, проверка вручную")
    c = Client("В", "127.0.0.4", 47253, scanOnDone=False).start(env=ENV)
    c.add_torrent(tor["Свежее.bin"])
    c.wait_state("Свежее.bin", "Раздаётся")
    time.sleep(1.5)
    check("без галочки проверки нет", scan_line(c, "Свежее.bin") == "файлы ещё не проверялись")
    c.command("actScan", "Свежее.bin")
    c.wait("проверено", lambda: scan_line(c, "Свежее.bin").startswith("угроз не найдено"), 20)
    check("команда «Проверить антивирусом» работает", True)

    print("7. Другой антивирус вместо защитника Windows")
    d = Client("Г", "127.0.0.6", 47256).start(env={"NORD_TEST_SCANNER": "guard|Пробный антивирус"})
    d.add_torrent(tor["Чистое"])
    d.wait("ответ", lambda: d.task("Чистое") and scan_line(d, "Чистое").startswith("файлы проверяет сам"), 30)
    line = scan_line(d, "Чистое")
    check("сказано, кто на самом деле следит за файлами", line == "файлы проверяет сам Пробный антивирус, ни один не заблокирован", line)

    for x in (a, b, c, d):
        x.quit()
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
