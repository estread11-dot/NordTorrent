"""Нехватка места и отключение диска. Нужны права администратора: создаётся маленький виртуальный диск.
Запускается внутри «Песочницы Windows», см. packaging/sandbox."""
from driver import *
from tracker import Tracker
from bt import make_torrent
from test_stream import Reader, open_stream

LETTER = "V"


def diskpart(*lines):
    script = WORK / "diskpart.txt"
    script.write_text("\n".join(lines), "ascii")
    r = subprocess.run(["diskpart", "/s", str(script)], capture_output=True)
    if r.returncode:
        raise Failure("diskpart: " + r.stdout.decode("cp866", "replace")[-600:])


def main():
    clean_work()
    if not ctypes.windll.shell32.IsUserAnAdmin():
        print("Пропущено: нужны права администратора")
        return
    vhd = WORK / "small.vhdx"
    diskpart(f"create vdisk file={vhd} maximum=200 type=expandable", f"select vdisk file={vhd}", "attach vdisk", "create partition primary",
             "format fs=ntfs quick", f"assign letter={LETTER}")
    root = pathlib.Path(f"{LETTER}:/")
    tr = Tracker()
    src = WORK / "src"
    make_content(src / "Большая загрузка", {f"Файл {i}.bin": 10_000_000 for i in range(1, 8)}, 71)
    tor = WORK / "big.torrent"
    make_torrent(src / "Большая загрузка", tor, [tr.url], piece=262144)
    filler = root / "занято.bin"
    free = shutil.disk_usage(root).free
    with open(filler, "wb") as f:
        f.write(b"\1" * (free - 52_000_000))
    a = Client("A", "127.0.0.2", 47181).start()
    a.add_torrent(tor, folder=src)
    a.wait_state("Большая загрузка", "Раздаётся")

    print("1. Нет места")
    b = Client("B", "127.0.0.3", 47182, downloadDir=f"{LETTER}:\\Загрузки").start()
    b.do("drop", paths=[str(tor)])
    b.wait_window("addTorrentDialog")
    b.do("set", widget="addTorrentDialog/addFolder/folderCombo", value=f"{LETTER}:\\Загрузки")
    size = b.wait("предупреждение", lambda: (lambda s: s if "не хватает" in s else None)(b.text("addTorrentDialog/addInfoSize")), 10)
    check("нехватка места видна ещё в окне добавления", True, size)
    b.do("click", widget="addTorrentDialog/addOk")
    t = b.wait_state("Большая загрузка", "Нет места на диске", 60)
    check("загрузка не начата, причина понятна", "Освободите место" in t["reason"] and not t["complete"], t["reason"])
    left = shutil.disk_usage(root).free
    check("диск не забит", left > 40_000_000, f"осталось {left >> 20} МБ")
    b.select("Большая загрузка")
    b.do("set", widget="detailsPanel", value=0)
    for i in range(3, 8):  # выбираем меньше файлов — теперь места хватает
        b.do("check", widget="detailsFiles", path=["Большая загрузка", f"Файл {i}.bin"], value=False)
    b.wait_state("Большая загрузка", "Раздаётся", 60)
    check("после выбора меньшего числа файлов загрузка пошла сама", all(sha256(root / "Загрузки" / "Большая загрузка" / f"Файл {i}.bin") == sha256(src / "Большая загрузка" / f"Файл {i}.bin") for i in (1, 2)))
    for i in range(3, 8):
        b.do("check", widget="detailsFiles", path=["Большая загрузка", f"Файл {i}.bin"], value=True)
    b.wait_state("Большая загрузка", "Нет места на диске", 30)
    opened = [open_stream(b, "Большая загрузка", i) for i in (0, 5)]
    r = Reader(opened[0]["url"], 1_000_000, 2_000_000)
    whole = (src / "Большая загрузка" / "Файл 1.bin").read_bytes()
    check("без места готовый файл всё равно открывается, незагруженный — нет", not opened[0]["error"] and r.read(1_000_000) == whole[1_000_000:2_000_000] and opened[1]["error"], opened[1]["error"])
    r.close()
    b.do("closeStream", key=opened[0]["key"])
    filler.unlink()
    b.wait_state("Большая загрузка", "Раздаётся", 90)
    check("место освободилось — загрузка закончилась сама, SHA-256 совпали", tree_hashes(root / "Загрузки" / "Большая загрузка") == tree_hashes(src / "Большая загрузка"))

    print("2. Отключение диска")
    make_content(src, {"Без источников.bin": 3_000_000}, 72)
    make_torrent(src / "Без источников.bin", WORK / "later.torrent", [tr.url], piece=262144)
    b.add_torrent(WORK / "later.torrent", folder=f"{LETTER}:\\Загрузки")  # ещё ничего не скачано
    diskpart(f"select vdisk file={vhd}", "detach vdisk")
    t = b.wait_state("Большая загрузка", "Папка недоступна", 40)
    check("задача сохранена, причина названа", "Диск" in t["reason"] and "недоступ" in t["reason"], t["reason"])
    b.quit()
    b.start(make_folder=False)
    b.wait_state("Большая загрузка", "Папка недоступна", 20)
    check("после перезапуска без диска задачи на месте", len(b.tasks()) == 2)
    diskpart(f"select vdisk file={vhd}", "attach vdisk")
    if not root.exists():
        diskpart(f"select vdisk file={vhd}", "select partition 1", f"assign letter={LETTER}")
    b.wait_state("Большая загрузка", "Раздаётся", 60)
    check("диск подключён — раздача продолжилась сама", b.task("Большая загрузка")["complete"])
    t = b.wait("вторая задача ожила", lambda: (lambda t: t if t["errorKind"] == 0 else None)(b.task("Без источников.bin")), 40)
    check("и та, что ещё ничего не скачала, тоже", "Нет источников" in t["reason"] or t["state"] in ("Загрузка", "Нет источников"), t["state"])
    b.command("actRemove", "Без источников.bin")

    print("3. Выход во время переноса на другой диск")
    target = WORK / "другой диск"
    target.mkdir()
    b.command("actMove", "Большая загрузка")
    b.wait_window("QFileDialog")
    b.do("set", widget="QFileDialog/fileNameEdit", value=str(target))
    b.do("key", widget="QFileDialog/fileNameEdit", key="Return")
    b.wait_no_window("QFileDialog")
    # Список задач обновляется раз в секунду: ждём, пока программа сама покажет перенос, и только тогда выходим.
    b.wait("перенос начался", lambda: b.task("Большая загрузка")["state"].startswith("Перенос"), 10, 0.02)
    b.do("action", name="actExit")
    b.wait("вопрос", lambda: b.ask("box").get("ok"), 5, 0.02)
    text = b.do("box")["text"]
    b.do("box", press="Закрыть после переноса")
    b.pipe.close()
    check("программа предупреждает о переносе и закрывается после него", "переносятся" in text and b.proc.wait(120) == 0, text.split("\n")[0])
    b.start()
    t = b.wait_state("Большая загрузка", "Раздаётся", 60)
    check("файлы на новом месте, и программа об этом знает", pathlib.Path(t["folder"]) == target and t["complete"] and tree_hashes(target / "Большая загрузка") == tree_hashes(src / "Большая загрузка")
          and not (root / "Загрузки" / "Большая загрузка").exists(), t["folder"])
    b.quit()
    a.quit()
    diskpart(f"select vdisk file={vhd}", "detach vdisk")
    check("все копии завершились штатно", True)
    print(f"Пройдено проверок: {len(results())}")


if __name__ == "__main__":
    main()
