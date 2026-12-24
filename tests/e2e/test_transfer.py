"""Обмен данными между изолированными профилями: создание, выборочная загрузка, вторая раздача, magnet."""
from driver import *
from tracker import Tracker

NAME = "Мои записи 2026"
SPEC = {
    "Прочти меня.txt": 4321,
    "Видео с отпуска/День 1 — море.bin": 23_000_000,
    "Видео с отпуска/День 2 (горы).bin": 17_500_001,
    "Музыка/Альбом № 1/01 Вступление.bin": 6_100_000,
    "Музыка/Альбом № 1/02 Песня ёлки.bin": 5_000_003,
    "Документы/Отчёт за год.bin": 1_234_567,
    "Документы/пустой файл.txt": 0,
    "Папка с пробелами/ещё одна/файл 1.bin": 777_777,
}


def main():
    clean_work()
    tracker = Tracker()
    src_parent = WORK / "исходники А"
    src = src_parent / NAME
    make_content(src, SPEC, seed=1)
    (src / "Документы" / "скрытый.tmp").write_bytes(b"hidden")
    hide(src / "Документы" / "скрытый.tmp")
    original = {k: v for k, v in tree_hashes(src).items() if not k.endswith("скрытый.tmp")}
    before = {p: p.stat().st_mtime_ns for p in src.rglob("*")}

    print("1. Создание раздачи")
    a = Client("А", "127.0.0.2", 47011).start()
    torrent = WORK / "Мои записи.torrent"
    summary = a.create_torrent(src, torrent, [tracker.url, tracker.udp_url], comment="Проверка: «кавычки» и ёлки")
    check("список файлов посчитан верно", "8 файлов" in summary and "скрытых: 1" in summary, summary)
    t = a.wait_state(NAME, "Раздаётся")
    check("раздача начата сразу, без скачивания", t["downloaded"] == 0 and t["progress"] == 1, f"скачано {t['downloaded']}")
    check("путь указывает на исходные данные", pathlib.Path(t["folder"]) == src_parent, t["folder"])
    check("лишняя папка не создана", not (src / NAME).exists() and not any(a.downloads.iterdir()))
    check("исходные файлы не изменились", before == {p: p.stat().st_mtime_ns for p in src.rglob("*")})
    a.wait("трекеры ответили", lambda: {x["proto"] for x in tracker.announces} == {"http", "udp"})
    check("HTTP- и UDP-трекеры получили анонс", True)
    check("кнопка magnet видна у публичной раздачи", a.do("get", widget="createDialog/doneMagnet")["visible"])
    a.do("click", widget="createDialog/doneMagnet")
    magnet = a.wait("magnet в буфере", lambda: (lambda s: s if s.startswith("magnet:?xt=urn:btih:") else None)(a.do("clipboard")["text"]))
    a.do("click", widget="createDialog/doneClose")

    print("2. Выборочная загрузка на втором клиенте")
    b = Client("Б", "127.0.0.3", 47012).start()
    only = [[NAME, "Документы"], [NAME, "Музыка", "Альбом № 1", "01 Вступление.bin"]]
    chosen = {"Документы/Отчёт за год.bin", "Документы/пустой файл.txt", "Музыка/Альбом № 1/01 Вступление.bin"}
    b.add_torrent(torrent, only=only, label="Проверка")
    t = b.wait_state(NAME, "Раздаётся")
    b.wait("данные на диске", lambda: tree_hashes(b.downloads / NAME) == {k: v for k, v in original.items() if k in chosen}, 20)
    extra = [p for p in b.downloads.iterdir() if p.name != NAME]
    check("рядом только скрытый служебный файл частей", all(p.suffix == ".parts" and p.stat().st_file_attributes & 2 for p in extra), str([p.name for p in extra]))
    check("скачаны только выбранные файлы, SHA-256 совпали", True, ", ".join(sorted(chosen)))
    check("метка сохранена", t["label"] == "Проверка")

    print("3. Догрузка остальных файлов через вкладку «Файлы»")
    b.select(NAME)
    b.do("set", widget="detailsPanel", value=0)
    time.sleep(1)
    b.do("check", widget="detailsPanel/detailsFiles", path=[NAME], value=True)
    b.wait("полная загрузка", lambda: (lambda t: t["complete"] and t["wantedDone"] == sum(SPEC.values()))(b.task(NAME)))
    b.wait("данные на диске", lambda: tree_hashes(b.downloads / NAME) == original, 20)
    check("полный набор совпал с оригиналом", True, f"{len(original)} файлов")
    down_b = b.task(NAME)["downloaded"]
    check("повторно ничего не скачано", down_b < sum(SPEC.values()) * 1.05, f"{down_b} из {sum(SPEC.values())}")
    b.wait("служебный файл частей удалён", lambda: {p.name for p in b.downloads.iterdir()} == {NAME}, 20)
    check("после полной загрузки служебных файлов не осталось", True)

    print("4. Второй клиент раздаёт третьему без первого")
    a.quit()
    check("первый клиент сообщил трекеру об остановке", any(x["event"] == "stopped" and x["ip"] == a.ip for x in tracker.announces))
    up_before = b.task(NAME)["uploaded"]
    c = Client("В", "127.0.0.4", 47013).start()
    c.add_torrent(torrent, by="second-instance")
    c.wait("полная загрузка", lambda: (c.task(NAME) or {}).get("complete"))
    c.wait("данные на диске", lambda: tree_hashes(c.downloads / NAME) == original, 20)
    up = b.wait("учёт отдачи", lambda: (lambda u: u if u >= sum(SPEC.values()) else None)(b.task(NAME)["uploaded"] - up_before), 15)
    check("третий скачал всё у второго, SHA-256 совпали", True, f"второй отдал {up} байт")

    print("5. Загрузка по magnet-ссылке")
    d = Client("Г", "127.0.0.5", 47014).start()
    d.do("action", name="actAddMagnet")
    d.wait_window("magnetDialog")
    d.do("set", widget="magnetDialog/magnetEdit", value=magnet)
    d.do("click", widget="magnetDialog/magnetOk")
    d.wait_window("addTorrentDialog")
    d.wait("описание получено", lambda: d.do("get", widget="addTorrentDialog/addTree")["visible"])
    rows = d.do("get", widget="addTorrentDialog/addTree")["rows"]
    check("метаданные получены: видно дерево файлов", rows[0]["cells"][0] == NAME and len(rows[0]["children"]) == 5)
    time.sleep(2)
    check("до подтверждения содержимое не скачивалось", not d.tasks() and not any(d.downloads.iterdir()) and not any(p.is_file() for p in (d.profile / "metadata").rglob("*")))
    d.fill_add_dialog()
    d.wait("полная загрузка", lambda: (d.task(NAME) or {}).get("complete"))
    d.wait("данные на диске", lambda: tree_hashes(d.downloads / NAME) == original, 20)
    check("загрузка по magnet завершена, SHA-256 совпали", True)

    for x in (b, c, d):
        x.quit()
    check("все копии программы завершились штатно", not any((x.profile / "running.flag").exists() for x in (a, b, c, d)))
    tracker.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
