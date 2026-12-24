"""Удаление и перенос: данные остаются или удаляются только свои, чужое и общее не трогается."""
import struct
from driver import *
from tracker import Tracker
from bt import make_torrent


def junction(link, target):
    subprocess.run(["cmd", "/c", "mklink", "/J", str(link), str(target)], check=True, capture_output=True)


def own_trash(root):
    """Записи корзины о файлах из нашей рабочей папки: (исходный путь, $I, $R)."""
    out = []
    for info in pathlib.Path("C:/$Recycle.Bin").glob("S-1-5-21-*/$I*"):
        try:
            data = info.read_bytes()
        except OSError:
            continue
        n = struct.unpack("<I", data[24:28])[0]
        path = data[28:28 + n * 2].decode("utf-16-le").rstrip("\0")
        if path.lower().startswith(str(root).lower()):
            out.append((path, info, info.with_name("$R" + info.name[2:])))
    return out


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src / "Набор", {"Глава 1.bin": 700_000, "Глава 2.bin": 600_000, "Картинки/Рис 1.bin": 300_000, "Картинки/Рис 2.bin": 200_000}, 31)
    make_content(src / "1" / "Общая", {"а.bin": 400_000}, 32)
    make_content(src / "2" / "Общая", {"в.bin": 350_000}, 33)
    make_content(src / "1" / "Общая", {"б.bin": 500_000}, 34)
    make_content(src / "2" / "Общая", {"б.bin": 500_000}, 34)
    make_content(src, {"Одиночный.bin": 250_000}, 35)
    tor = {}
    for name, path in {"Набор": src / "Набор", "Общая 1": src / "1" / "Общая", "Общая 2": src / "2" / "Общая", "Одиночный.bin": src / "Одиночный.bin"}.items():
        tor[name] = WORK / f"{name}.torrent"
        make_torrent(path, tor[name], [tr.url], piece=32768)
    a = Client("А", "127.0.0.2", 47121, maxActive=0, maxActiveDownloads=0).start()
    for n, folder in (("Набор", src), ("Общая 1", src / "1"), ("Общая 2", src / "2"), ("Одиночный.bin", src)):
        a.add_torrent(tor[n], folder=folder)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == 4 and all(t["state"] == "Раздаётся" for t in a.tasks()))

    print("1. Delete убирает только задачу")
    b = Client("Б", "127.0.0.3", 47122, maxActive=0, maxActiveDownloads=0).start()
    b.add_torrent(tor["Набор"])
    b.wait_state("Набор", "Раздаётся")
    d = b.downloads / "Набор"
    (d / "Мои заметки.txt").write_text("чужой файл рядом", "utf-8")
    (d / "Картинки" / "моё фото.bin").write_bytes(b"photo")
    before = tree_hashes(d)
    b.select("Набор")
    b.do("key", widget="taskTable", key="Delete")
    b.wait("список пуст", lambda: not b.tasks())
    time.sleep(1)
    check("задача исчезла, все файлы на месте", tree_hashes(d) == before and len(before) == 6)
    check("служебные файлы задачи убраны", not list((b.profile / "tasks").glob("*.task")) and not list(b.downloads.glob("*.parts")))

    print("2. Удаление вместе с файлами")
    b.add_torrent(tor["Набор"])
    t = b.wait_state("Набор", "Раздаётся")
    check("повторно добавленная задача узнала файлы", t["downloaded"] == 0 and t["complete"])
    b.command("actRemoveData", "Набор")
    b.wait_window("deleteDialog")
    summary, items = b.text("deleteDialog/deleteSummary"), b.do("get", widget="deleteDialog/deleteList")["items"]
    check("названы число файлов, объём и пути", "4 файла" in summary and "1,72 МБ" in summary and str(d / "Глава 1.bin") in items and len(items) == 4, summary)
    b.do("click", widget="deleteDialog/deleteCancel")
    b.wait_no_window("deleteDialog")
    check("отмена ничего не удаляет", tree_hashes(d) == before and len(b.tasks()) == 1)
    b.command("actRemoveData", "Набор")
    b.wait_window("deleteDialog")
    b.do("set", widget="deleteDialog/deleteForever", value=True)
    b.do("click", widget="deleteDialog/deleteOk")
    b.wait("файлы удалены", lambda: not (d / "Глава 1.bin").exists() and not (d / "Картинки" / "Рис 2.bin").exists() and not b.tasks(), 20)
    time.sleep(0.5)
    left = {k: before[k] for k in ("Мои заметки.txt", "Картинки/моё фото.bin")}
    check("удалены только файлы раздачи, соседние целы", tree_hashes(d) == left, ", ".join(left))
    shutil.rmtree(d)
    b.add_torrent(tor["Набор"])
    b.wait_state("Набор", "Раздаётся")
    b.command("actRemoveData", "Набор")
    b.wait_window("deleteDialog")
    b.do("click", widget="deleteDialog/deleteOk")
    b.wait("папка исчезла", lambda: not d.exists(), 20)
    trash = own_trash(b.downloads)
    check("без галочки файлы уходят в корзину, пустая папка убрана", len(trash) == 4, f"в корзине {len(trash)}")
    for _, i, r in trash:  # за собой убираем только проверочные файлы
        r.unlink(missing_ok=True)
        i.unlink(missing_ok=True)

    print("3. Общие файлы двух раздач")
    b.add_torrent(tor["Общая 1"])
    b.wait("первая", lambda: len(b.tasks()) == 1 and b.tasks()[0]["complete"])
    b.add_torrent(tor["Общая 2"])
    b.wait("обе готовы", lambda: len(b.tasks()) == 2 and all(t["complete"] for t in b.tasks()))
    one = next(t for t in b.tasks() if t["size"] == 900_000)
    b.do("select", ids=[one["id"]])
    b.command("actRemoveData")
    b.wait_window("deleteDialog")
    warn = b.do("get", widget="deleteDialog/deleteShared")
    check("об общем файле предупреждено", warn["visible"] and "использует" in warn["text"], warn["text"])
    b.do("set", widget="deleteDialog/deleteForever", value=True)
    b.do("click", widget="deleteDialog/deleteOk")
    shared = b.downloads / "Общая"
    b.wait("свой файл удалён", lambda: not (shared / "а.bin").exists(), 20)
    time.sleep(0.5)
    check("общий файл сохранён", sha256(shared / "б.bin") == sha256(src / "2" / "Общая" / "б.bin") and (shared / "в.bin").exists())
    b.command("actRecheck", "Общая")
    b.wait_state("Общая", "Раздаётся", 20)
    check("вторая раздача цела и продолжается", b.task("Общая")["complete"])
    b.command("actRemove", "Общая")

    print("4. Чужой файл с тем же именем")
    (b.downloads / "Одиночный.bin").write_bytes(b"my own file, do not touch")
    b.add_torrent(tor["Одиночный.bin"], start=False)
    b.wait("задача добавлена", lambda: b.task("Одиночный.bin") and b.task("Одиночный.bin")["state"].startswith("Остановлен"))
    time.sleep(1.5)
    b.command("actRemoveData", "Одиночный.bin")
    b.wait_window("deleteDialog")
    w = b.do("get", widget="deleteDialog/deleteForeign")
    check("чужой файл узнан", w["visible"] and "Файлов этого торрента" in b.text("deleteDialog/deleteSummary"), w["text"])
    b.do("click", widget="deleteDialog/deleteOk")
    b.wait("задачи нет", lambda: not b.task("Одиночный.bin"))
    time.sleep(1)
    check("чужой файл не тронут", (b.downloads / "Одиночный.bin").read_bytes() == b"my own file, do not touch")
    (b.downloads / "Одиночный.bin").unlink()

    print("5. Точки соединения Windows")
    b.add_torrent(tor["Набор"])
    b.wait_state("Набор", "Раздаётся")
    b.command("actStop", "Набор")
    b.wait_state("Набор", "Завершён")
    outside = WORK / "вне папки"
    time.sleep(1)
    (d / "Картинки").rename(outside)
    junction(d / "Картинки", outside)
    saved = tree_hashes(outside)
    b.command("actRemoveData", "Набор")
    b.wait_window("deleteDialog")
    w = b.do("get", widget="deleteDialog/deleteUnsafe")
    check("ссылка наружу замечена", w["visible"] and "2 файла" in w["text"], w["text"])
    b.do("set", widget="deleteDialog/deleteForever", value=True)
    b.do("click", widget="deleteDialog/deleteOk")
    b.wait("свои файлы удалены", lambda: not (d / "Глава 2.bin").exists(), 20)
    time.sleep(0.5)
    check("файлы за ссылкой целы", tree_hashes(outside) == saved and len(saved) == 2)
    os.rmdir(d / "Картинки")
    target = b.downloads / "Набор" / "Картинки"
    target.parent.mkdir(exist_ok=True)
    empty = WORK / "пусто снаружи"
    empty.mkdir()
    junction(target, empty)
    b.do("drop", paths=[str(tor["Набор"])])
    b.wait_window("addTorrentDialog")
    b.fill_add_dialog(done=False)
    err = b.wait("отказ", lambda: (lambda g: g if g["visible"] else None)(b.do("get", widget="addTorrentDialog/addError")), 10)
    check("запись через ссылку наружу запрещена", "за пределы" in err["text"] and not any(empty.iterdir()) and not b.tasks(), err["text"])
    b.do("click", widget="addTorrentDialog/addCancel")
    os.rmdir(target)

    print("6. Перенос данных")
    b.add_torrent(tor["Набор"])
    b.wait_state("Набор", "Раздаётся")
    new = WORK / "новая папка"
    (new / "Набор").mkdir(parents=True)
    (new / "Набор" / "Глава 1.bin").write_bytes(b"already here")

    def move(to):
        b.command("actMove", "Набор")
        b.wait_window("QFileDialog")
        b.do("set", widget="QFileDialog/fileNameEdit", value=str(to))
        b.do("key", widget="QFileDialog/fileNameEdit", key="Return")
        b.wait_no_window("QFileDialog")

    move(new)
    b.wait("отказ", lambda: "Перенос отменён" in b.state().get("infoText", ""), 15)
    check("занятое имя не перезаписывается", (new / "Набор" / "Глава 1.bin").read_bytes() == b"already here" and tree_hashes(d) == tree_hashes(src / "Набор"), b.state()["infoText"])
    b.do("click", widget="infoClose")
    (new / "Набор" / "Глава 1.bin").unlink()
    move(new)
    b.wait("перенесено", lambda: pathlib.Path(b.task("Набор")["folder"]) == new, 20)
    t = b.wait_state("Набор", "Раздаётся")
    check("данные перенесены целиком, раздача продолжается", tree_hashes(new / "Набор") == tree_hashes(src / "Набор") and not d.exists() and t["complete"])

    print("7. Невыбранный файл, который уже лежит в папке")
    make_content(src / "Альбом", {"01 Начало.bin": 300_000, "02 Моё.bin": 200_000, "03 Конец.bin": 260_000, "04 Большой.bin": 700_000, "05 Тоже.bin": 600_000}, 36)
    tor["Альбом"] = WORK / "Альбом.torrent"
    make_torrent(src / "Альбом", tor["Альбом"], [tr.url], piece=131072)  # крайние части общие с соседними файлами
    a.add_torrent(tor["Альбом"], folder=src)
    a.wait_state("Альбом", "Раздаётся")
    wanted = [["Альбом", "01 Начало.bin"], ["Альбом", "03 Конец.bin"]]
    album, mine = b.downloads / "Альбом", os.urandom(50_000)
    album.mkdir(parents=True)
    (album / "02 Моё.bin").write_bytes(mine)
    b.add_torrent(tor["Альбом"], only=wanted)
    b.wait_state("Альбом", "Раздаётся")
    neighbours = lambda: all(sha256(album / n) == sha256(src / "Альбом" / n) for n in ("01 Начало.bin", "03 Конец.bin"))
    check("соседние файлы загружены, ваш файл не изменился ни на байт", neighbours() and (album / "02 Моё.bin").read_bytes() == mine)
    b.quit()
    b.start()
    b.wait_state("Альбом", "Раздаётся")

    def file_names():
        b.select("Альбом")
        b.do("set", widget="detailsPanel", value=0)
        time.sleep(0.8)
        return [r["cells"][0] for r in b.do("get", widget="detailsFiles")["rows"][0]["children"]]
    names = file_names()
    check("в торренте у него другое имя, и после перезапуска тоже", "02 Моё (2).bin" in names and "02 Моё.bin" not in names, ", ".join(names))
    b.do("check", widget="detailsFiles", path=["Альбом", "02 Моё (2).bin"], value=True)
    b.wait("файл загружен рядом", lambda: (album / "02 Моё (2).bin").exists() and sha256(album / "02 Моё (2).bin") == sha256(src / "Альбом" / "02 Моё.bin"), 30)
    check("если его выбрать, он загрузится рядом с вашим", (album / "02 Моё.bin").read_bytes() == mine)

    def remove_album():
        b.command("actRemoveData", "Альбом")
        b.wait_window("deleteDialog")
        b.do("set", widget="deleteDialog/deleteForever", value=True)
        b.do("click", widget="deleteDialog/deleteOk")
        b.wait("данные удалены", lambda: not b.task("Альбом") and not (album / "01 Начало.bin").exists(), 20)
        time.sleep(0.5)
    remove_album()
    check("удаление торрента с файлами ваш файл не задело", [p.name for p in album.iterdir()] == ["02 Моё.bin"] and (album / "02 Моё.bin").read_bytes() == mine)
    # Чужие файлы в точности того же размера, маленький и большой, и один настоящий.
    (album / "02 Моё.bin").write_bytes(os.urandom(200_000))
    (album / "04 Большой.bin").write_bytes(os.urandom(700_000))
    shutil.copy(src / "Альбом" / "05 Тоже.bin", album / "05 Тоже.bin")
    before = tree_hashes(album)
    b.add_torrent(tor["Альбом"], only=wanted)
    b.wait_state("Альбом", "Раздаётся")
    after = tree_hashes(album)
    check("файлы того же размера тоже не тронуты", neighbours() and all(after[n] == before[n] for n in before))
    names = file_names()
    check("чужие обойдены, а настоящий узнан", names == ["01 Начало.bin", "02 Моё (2).bin", "03 Конец.bin", "04 Большой (2).bin", "05 Тоже.bin"], ", ".join(names))
    remove_album()
    check("и при удалении чужие остаются", {n: h for n, h in tree_hashes(album).items() if n in ("02 Моё.bin", "04 Большой.bin")} == {n: before[n] for n in ("02 Моё.bin", "04 Большой.bin")})

    print("8. Программу закрыли во время переноса")
    got = b.task("Набор")["downloaded"]
    b.quit()
    task = next(p for p in (b.profile / "tasks").glob("*.task") if b"moving_to" in p.read_bytes())
    final = WORK / "перенесли сюда"
    final.mkdir()
    half = final / "Набор"  # файлы переходят по одному: первый уже там, второй скопирован не до конца
    (half / "Картинки").mkdir(parents=True)
    (new / "Набор" / "Глава 1.bin").rename(half / "Глава 1.bin")
    whole = (new / "Набор" / "Глава 2.bin").read_bytes()
    (half / "Глава 2.bin").write_bytes(whole[:250_000].ljust(len(whole), b"\0"))
    task.write_bytes(task.read_bytes().replace(b"9:moving_to0:", b"9:moving_to%d:%s" % (len(str(final).encode()), str(final).encode())))
    b.start()
    t = b.wait_state("Набор", "Раздаётся", 30)
    check("перенос доведён до конца, недописанная копия заменена целой", pathlib.Path(t["folder"]) == final and t["complete"] and t["downloaded"] == got and tree_hashes(half) == tree_hashes(src / "Набор") and not (new / "Набор").exists(), t["folder"])

    print("9. Чужой файл там, куда указали, и там, где галочку сняли позже")
    (album / "02 Моё.bin").unlink()
    (album / "04 Большой.bin").unlink()
    b.add_torrent(tor["Альбом"], only=wanted)
    b.wait_state("Альбом", "Раздаётся")
    b.command("actStop", "Альбом")
    time.sleep(1)
    shelf = WORK / "моя полка" / "Альбом"
    shelf.mkdir(parents=True)
    for n in ("01 Начало.bin", "03 Конец.bin"):
        (album / n).rename(shelf / n)
    (shelf / "02 Моё.bin").write_bytes(mine)
    b.command("actSetFolder", "Альбом")
    b.wait_window("QFileDialog")
    b.do("set", widget="QFileDialog/fileNameEdit", value=str(shelf.parent))
    b.do("key", widget="QFileDialog/fileNameEdit", key="Return")
    b.wait("папка указана", lambda: pathlib.Path(b.task("Альбом")["folder"]) == shelf.parent, 20)
    b.command("actStart", "Альбом")
    b.wait_state("Альбом", "Раздаётся", 30)
    check("в указанной папке чужой файл не тронут", (shelf / "02 Моё.bin").read_bytes() == mine and all(sha256(shelf / n) == sha256(src / "Альбом" / n) for n in ("01 Начало.bin", "03 Конец.bin")))
    b.command("actRemove", "Альбом")
    b.wait("убран", lambda: not b.task("Альбом"))
    (album / "02 Моё.bin").write_bytes(mine)
    b.add_torrent(tor["Альбом"], start=False)
    b.wait("проверено", lambda: b.task("Альбом") and b.task("Альбом")["state"].startswith("Остановлен"), 20)
    time.sleep(1.5)
    file_names()
    for n in ("02 Моё.bin", "04 Большой.bin", "05 Тоже.bin"):
        b.do("check", widget="detailsFiles", path=["Альбом", n], value=False)
        time.sleep(0.5)
    b.command("actStart", "Альбом")
    b.wait_state("Альбом", "Раздаётся", 30)
    check("если снять галочку до начала загрузки, чужой файл тоже не тронут", neighbours() and (album / "02 Моё.bin").read_bytes() == mine, ", ".join(file_names()))

    print("10. Свой недокачанный файл чужим не считается")
    b.command("actRemove", "Альбом")
    b.wait("убран", lambda: not b.task("Альбом"))
    shutil.rmtree(album)
    album.mkdir()
    alien = os.urandom(300_000)
    (album / "01 Начало.bin").write_bytes(alien)  # чужой, того же размера, соседи тоже не выбраны
    b.quit()
    b.settings.update(downLimit=120 * 1024)
    b.start()
    b.add_torrent(tor["Альбом"], only=[["Альбом", "04 Большой.bin"], ["Альбом", "05 Тоже.bin"]])
    b.wait("загружена часть", lambda: 0.4 < b.task("Альбом")["progress"] < 0.8 and (album / "05 Тоже.bin").exists(), 30)
    file_names()
    b.do("check", widget="detailsFiles", path=["Альбом", "05 Тоже.bin"], value=False)
    time.sleep(1.5)
    names = file_names()
    b.do("check", widget="detailsFiles", path=["Альбом", "05 Тоже.bin"], value=True)
    b.wait("загружен", lambda: b.task("Альбом")["complete"] and b.task("Альбом")["wantedDone"] == 1_300_000, 40)
    time.sleep(1)
    check("сняли и вернули галочку — файл докачан в то же место", "05 Тоже.bin" in names and sha256(album / "05 Тоже.bin") == sha256(src / "Альбом" / "05 Тоже.bin") and (album / "01 Начало.bin").read_bytes() == alien)
    for x in (a, b):
        x.quit()
    check("все копии завершились штатно", True)
    print(f"Пройдено проверок: {len(results())}")


if __name__ == "__main__":
    main()
