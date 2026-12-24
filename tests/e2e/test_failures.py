"""Сбои и перезапуски: обрыв загрузки, пауза, дубликаты, повреждённые файлы, пропавшая папка."""
from driver import *
from tracker import Tracker
from bt import make_torrent


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src / "Большой набор", {f"Часть {i}.bin": 6_000_000 for i in range(1, 8)}, 21)
    make_content(src, {"Малый файл.bin": 3_000_000, "Второй файл.bin": 2_500_000, "Третий файл.bin": 2_000_000}, 22)
    tor = {}
    for n in ("Большой набор", "Малый файл.bin", "Второй файл.bin", "Третий файл.bin"):
        tor[n] = WORK / f"{n}.torrent"
        make_torrent(src / n, tor[n], [tr.url])
    original = tree_hashes(src)

    print("1. Обрыв на середине и продолжение")
    a = Client("А", "127.0.0.2", 47111, upLimit=4_000 * 1024, maxActive=0, maxActiveDownloads=0).start()
    for n in tor:
        a.add_torrent(tor[n], folder=src)
        a.wait_state(n, "Раздаётся")
    check("имеющиеся файлы узнаны, ничего не скачано", all(t["downloaded"] == 0 and t["complete"] for t in a.tasks()))
    b = Client("Б", "127.0.0.3", 47112).start()
    big = "Большой набор"
    b.add_torrent(tor[big])
    b.wait("половина", lambda: b.task(big)["progress"] > 0.4, 60, 0.05)
    b.kill()
    part = sum(p.stat().st_size for p in b.downloads.rglob("*.bin"))
    b.start()
    info = b.wait("сообщение о сбое", lambda: b.state().get("infoText"), 10)
    check("о сбое сказано", "аварийно" in info, info)
    t = b.wait("продолжение загрузки", lambda: (lambda t: t if t and t["downloaded"] > 0 and t["down"] > 0 or (t and t["complete"]) else None)(b.task(big)), 40, 0.1)
    check("загрузка продолжилась сама, с сохранёнными данными", t["progress"] > 0.2, f"готово {t['progress']:.0%}, на диске было {part >> 20} МБ")
    b.quit()
    b.start()
    t0 = b.wait("задача на месте", lambda: b.task(big))
    b.wait_state(big, "Раздаётся", 90)
    total = sum((b.downloads / big / f"Часть {i}.bin").stat().st_size for i in range(1, 8))
    got = b.task(big)["downloaded"]
    check("после двух перезапусков набор полный, SHA-256 совпали", tree_hashes(b.downloads / big) == tree_hashes(src / big))
    check("лишнего скачано мало", got <= total * 1.25, f"{got >> 20} МБ из {total >> 20} МБ")

    print("2. Пауза и остановка сохраняются")
    b.add_torrent(tor["Малый файл.bin"], start=False)
    b.wait_state("Малый файл.bin", "Остановлен")
    a.command("actStop", "Второй файл.bin")
    b.add_torrent(tor["Второй файл.bin"])
    time.sleep(1.5)
    b.command("actPause", "Второй файл.bin")
    b.wait_state("Второй файл.bin", "Приостановлен")
    b.quit()
    a.command("actStart", "Второй файл.bin")
    b.start()
    b.wait("список загружен", lambda: len(b.tasks()) == 3)
    time.sleep(4)
    s, p = b.task("Малый файл.bin"), b.task("Второй файл.bin")
    check("остановленная осталась остановленной", s["state"].startswith("Остановлен") and s["downloaded"] == 0, s["state"])
    check("приостановленная осталась на паузе", p["state"].startswith("Приостановлен") and p["progress"] < 1, p["state"])
    check("завершённая снова раздаётся", b.task(big)["state"] == "Раздаётся")
    b.command("actStart", "Малый файл.bin", "Второй файл.bin")
    b.wait("обе скачаны", lambda: b.task("Малый файл.bin")["complete"] and b.task("Второй файл.bin")["complete"], 60)

    print("3. Дубликаты")
    b.do("select", ids=[])
    b.do("drop", paths=[str(tor[big])])
    b.wait_window("duplicateBox")
    check("повторный .torrent распознан", "уже есть" in b.do("box")["text"], b.do("box")["text"].replace("\n", " "))
    b.do("click", widget="duplicateGo")
    b.wait_no_window("duplicateBox")
    check("кнопка переводит к существующей задаче", b.do("selected")["ids"] == [b.task(big)["id"]])
    b.command("actCopyMagnet", "Малый файл.bin")
    magnet = b.wait("ссылка", lambda: (lambda s: s if b.task("Малый файл.bin")["id"] in s else None)(b.do("clipboard")["text"]))
    b.do("drop", paths=[], text=magnet)
    b.wait_window("duplicateBox")
    b.do("box", press="Закрыть")
    b.wait_no_window("duplicateBox")
    check("повторная magnet-ссылка распознана", len(b.tasks()) == 3)

    print("4. Повторная проверка испорченного файла")
    f = b.downloads / "Малый файл.bin"
    b.command("actStop", "Малый файл.bin")
    b.wait_state("Малый файл.bin", "Завершён")
    time.sleep(0.5)
    with open(f, "r+b") as h:
        h.seek(1_000_000)
        h.write(b"\0" * 200_000)
    before = b.task("Малый файл.bin")["downloaded"]
    b.command("actRecheck", "Малый файл.bin")
    t = b.wait("проверка нашла повреждение", lambda: (lambda t: t if not t["complete"] and 0.5 < t["progress"] < 1 else None)(b.task("Малый файл.bin")), 30)
    check("повреждение найдено", True, f"цело {t['progress']:.1%}")
    b.command("actStart", "Малый файл.bin")
    b.wait_state("Малый файл.bin", "Раздаётся")
    again = b.wait("счётчик", lambda: b.task("Малый файл.bin")["downloaded"] - before, 10)
    check("докачаны только испорченные части, SHA-256 совпал", sha256(f) == original["Малый файл.bin"] and 200_000 <= again <= 400_000, f"повторно скачано {again >> 10} КБ")

    print("5. Пропавшая папка")
    b.quit()
    moved = WORK / "перенесённое вручную"
    (b.downloads).rename(moved)
    b.start(make_folder=False)
    t = b.wait_state(big, "Папка недоступна")
    check("задача сохранена, причина названа", "Папка не найдена" in t["reason"] and "укажите папку заново" in t["reason"], t["reason"])
    check("программа не создала пустую папку и не начала качать заново", not b.downloads.exists() and t["downloaded"] > 0)
    moved.rename(b.downloads)
    b.wait_state(big, "Раздаётся", 60)
    check("папка вернулась — раздача продолжилась сама", True)
    other = WORK / "новое место"
    b.command("actStop", "Второй файл.bin")
    time.sleep(0.5)
    other.mkdir()
    (b.downloads / "Второй файл.bin").rename(other / "Второй файл.bin")
    b.command("actStart", "Второй файл.bin")
    b.wait_state("Второй файл.bin", "Папка недоступна", 30)
    b.command("actSetFolder", "Второй файл.bin")
    b.wait_window("QFileDialog")
    b.do("set", widget="QFileDialog/fileNameEdit", value=str(other))
    b.do("key", widget="QFileDialog/fileNameEdit", key="Return")
    t = b.wait_state("Второй файл.bin", "Раздаётся")
    check("после указания новой папки файлы проверены и раздаются", pathlib.Path(t["folder"]) == other and t["complete"], t["folder"])

    print("6. Завершённую раздачу можно продолжить из чужих файлов")
    c = Client("В", "127.0.0.4", 47113)
    c.downloads.mkdir(parents=True)
    shutil.copytree(src / big, c.downloads / big)
    (c.downloads / big / "Часть 3.bin").unlink()
    c.start()
    c.add_torrent(tor[big])
    c.wait_state(big, "Раздаётся", 60)
    t = c.wait("счётчик", lambda: (lambda t: t if t["downloaded"] > 5_500_000 else None)(c.task(big)), 10)
    check("скачана только недостающая часть", 5_500_000 < t["downloaded"] < 7_000_000 and tree_hashes(c.downloads / big) == tree_hashes(src / big), f"{t['downloaded']} байт")

    print("7. Повреждённый файл состояния")
    c.quit()
    task = next((c.profile / "tasks").glob("*.task"))
    check("у состояния есть резервная копия", task.with_suffix(".task.bak").exists())
    task.write_bytes(task.read_bytes()[:500])
    c.start()
    info = c.wait("сообщение о восстановлении", lambda: c.state().get("infoText"), 10)
    check("задача восстановлена из резервной копии", "резервной копии" in info, info)
    c.wait_state(big, "Раздаётся", 60)
    for x in (a, b, c):
        x.quit()
    check("все копии завершились штатно", True)
    print(f"Пройдено проверок: {len(results())}")


if __name__ == "__main__":
    main()
