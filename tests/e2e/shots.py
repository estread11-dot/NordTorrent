"""Снимки окна во время настоящей передачи данных (собственные тестовые файлы)."""
from driver import *
from tracker import Tracker

def scene(font="", out="shots", size=None, scale=None):
    """Два клиента: А раздаёт три торрента, Б качает два и раздаёт один."""
    env = {}
    if font: env["NORD_TEST_FONT"] = str(font)
    if scale: env["QT_SCALE_FACTOR"] = str(scale)
    tr = Tracker()
    src = WORK / "Раздаю"
    make_content(src / "Лекции по астрономии (сезон 1)", {f"{i:02d}. Лекция {n}.bin": 9_000_000 + i * 700_000 for i, n in enumerate(["Солнце", "Луна", "Планеты", "Кометы", "Звёзды", "Галактики"], 1)}, 11)
    make_content(src / "Фотоархив 2026", {f"{m}/Снимок {i}.bin": 2_500_000 for m in ("Январь", "Февраль", "Март") for i in range(1, 5)}, 12)
    make_content(src, {"Запись концерта.bin": 30_000_000}, 13)
    a = Client("А", "127.0.0.2", 47021, upLimit=900 * 1024).start(env=env)
    files = {}
    for name in ("Лекции по астрономии (сезон 1)", "Фотоархив 2026", "Запись концерта.bin"):
        files[name] = WORK / f"{name}.torrent"
        a.create_torrent(src / name, files[name], [tr.url], comment="Проверочный торрент NordTorrent")
        a.do("click", widget="createDialog/doneClose"); a.wait_no_window("createDialog")
    b = Client("Б", "127.0.0.3", 47022).start(env=env)
    if size: b.do("resize", w=size[0], h=size[1])
    b.add_torrent(files["Запись концерта.bin"])
    b.wait("первый скачан", lambda: (b.task("Запись концерта.bin") or {}).get("complete"), 90)
    b.add_torrent(files["Лекции по астрономии (сезон 1)"], only=[["Лекции по астрономии (сезон 1)", f] for f in ("01. Лекция Солнце.bin", "02. Лекция Луна.bin", "04. Лекция Кометы.bin")], label="Учёба")
    time.sleep(1)
    b.add_torrent(files["Фотоархив 2026"], label="Фото")
    return tr, a, b

if __name__ == "__main__":
    font = sys.argv[1] if len(sys.argv) > 1 else ""
    clean_work()
    out = ROOT / "tests" / "shots"; out.mkdir(exist_ok=True)
    tr, a, b = scene(font)
    time.sleep(16)
    b.select("Лекции по астрономии (сезон 1)")
    time.sleep(1.5)
    for i, n in enumerate(["files", "info", "peers", "trackers", "pieces", "graphs", "log"]):
        b.do("set", widget="detailsPanel", value=i); time.sleep(1.3)
        b.do("grab", widget="mainWindow", path=str(out / f"main-{n}{font}.png"))
    b.quit(); a.quit()
