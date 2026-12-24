"""Снимки окон целиком, с заголовком, во время настоящей передачи — для инструкции и отчёта."""
import ctypes, ctypes.wintypes as w
from PIL import Image
from driver import *
from tracker import Tracker

user32, gdi32, dwm = ctypes.windll.user32, ctypes.windll.gdi32, ctypes.windll.dwmapi
user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
for f in (user32.GetWindowDC, gdi32.CreateCompatibleDC, gdi32.CreateCompatibleBitmap, gdi32.SelectObject):
    f.restype = ctypes.c_void_p
FILM = "Северное сияние (2026) 1080p.mkv"


def capture(client, widget, path):
    """Просит само окно нарисовать себя: оно может быть и позади других, чужие окна в снимок не попадут."""
    hwnd = ctypes.c_void_p(int(client.do("hwnd", widget=widget, active=True)["hwnd"]))
    full, seen = w.RECT(), w.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(full))
    dwm.DwmGetWindowAttribute(hwnd, 9, ctypes.byref(seen), ctypes.sizeof(seen))
    width, height = full.right - full.left, full.bottom - full.top
    dc = ctypes.c_void_p(user32.GetWindowDC(hwnd))
    mem = ctypes.c_void_p(gdi32.CreateCompatibleDC(dc))
    bmp = ctypes.c_void_p(gdi32.CreateCompatibleBitmap(dc, width, height))
    gdi32.SelectObject(mem, bmp)
    user32.PrintWindow(hwnd, mem, 2)
    head = (ctypes.c_int32 * 10)(40, width, -height, 1 | 32 << 16, 0, 0, 0, 0, 0, 0)
    data = ctypes.create_string_buffer(width * height * 4)
    gdi32.GetDIBits(mem, bmp, 0, height, data, head, 0)
    gdi32.DeleteObject(bmp); gdi32.DeleteDC(mem); user32.ReleaseDC(hwnd, dc)
    image = Image.frombuffer("RGB", (width, height), data, "raw", "BGRX", 0, 1)
    image.crop((seen.left - full.left, seen.top - full.top, seen.right - full.left, seen.bottom - full.top)).save(path)


def main():
    from test_antivirus import ENV
    from test_player import MEDIA, MAKER
    from test_vpn import network
    out = ROOT / "docs" / "screenshots"
    out.mkdir(parents=True, exist_ok=True)
    for old in out.glob("*.png"):
        old.unlink()
    demo = MEDIA / "demo.mkv"
    if not demo.exists():
        subprocess.run([sys.executable, str(ROOT / "tests" / "tools" / "demo_film.py"), str(demo), str(MAKER)], check=True)
    clean_work()
    tr = Tracker()
    src = WORK / "Раздаю"
    lectures, photos, concert, tool = "Лекции по астрономии (сезон 1)", "Фотоархив 2026", "Запись концерта.flac", "Бесплатный ускоритель"
    make_content(src / lectures, {f"{i:02d}. Лекция {n}.mp3": 9_000_000 + i * 700_000 for i, n in enumerate(["Солнце", "Луна", "Планеты", "Кометы", "Звёзды", "Галактики"], 1)}, 11)
    make_content(src / photos, {f"{m}/Снимок {i}.jpg": 2_500_000 for m in ("Январь", "Февраль", "Март") for i in range(1, 5)}, 12)
    make_content(src, {concert: 30_000_000}, 13)
    (src / tool).mkdir()
    (src / tool / "setup.exe").write_bytes(os.urandom(400_000) + b"NORD-TEST-THREAT")  # безобидная метка для проверок
    shutil.copy(demo, src / FILM)
    adapters = WORK / "подключения.json"
    network(adapters, "127.0.0.7")
    a = Client("А", "127.0.0.2", 47021, upLimit=1400 * 1024, maxActive=0).start()
    files = {}
    for name in (lectures, photos, concert, tool, FILM):
        files[name] = WORK / f"{name}.torrent"
        a.create_torrent(src / name, files[name], [tr.url], comment="Проверочный торрент NordTorrent")
        a.do("click", widget="createDialog/doneClose"); a.wait_no_window("createDialog")
    b = Client("Б", "127.0.0.3", 47022, bindAddress="", bindAdapter="Mullvad", bindIsVpn=True).start(env={**ENV, "NORD_TEST_ADAPTERS": str(adapters)})
    b.add_torrent(files[concert])
    b.wait("первый скачан", lambda: (b.task(concert) or {}).get("complete"), 90)
    b.add_torrent(files[lectures], only=[[lectures, f"{i:02d}. Лекция {n}.mp3"] for i, n in ((1, "Солнце"), (2, "Луна"), (4, "Кометы"))], label="Учёба")
    b.add_torrent(files[photos], label="Фото")
    b.add_torrent(files[FILM], label="Видео")
    b.select(FILM); time.sleep(8)

    def grab(widget, name):
        capture(b, widget, out / f"{name}.png")

    b.do("watch", id=b.task(FILM)["id"])
    b.wait("фильм идёт", lambda: (lambda p: p["phase"] == "ready" and not p["buffering"] and p["position"] > 5500)(b.do("player")), 60)
    grab("playerWindow", "1 Фильм во время загрузки")
    b.do("close", widget="playerWindow"); time.sleep(1.2)
    for tab, name in ((1, "2 Главное окно, Информация"), (0, "3 Главное окно, Файлы"), (5, "4 Главное окно, Графики")):
        b.select(FILM if tab == 1 else lectures)
        b.do("set", widget="detailsPanel", value=tab); time.sleep(1.5)
        grab("mainWindow", name)
    make_content(WORK / "ещё" / "Сборник рассказов", {"Том 1/01 Начало.mp3": 4_900_000, "Том 1/02 Встреча.mp3": 5_800_000, "Том 2/03 Финал.mp3": 6_700_000, "обложка.jpg": 290_000, "Прочти.txt": 1200}, 5)
    a.create_torrent(WORK / "ещё" / "Сборник рассказов", WORK / "Сборник рассказов.torrent", [tr.url], comment="Сборник для проверки программы")
    b.do("drop", paths=[str(WORK / "Сборник рассказов.torrent")]); b.wait_window("addTorrentDialog"); time.sleep(1)
    grab("addTorrentDialog", "5 Выбор файлов")
    b.do("click", widget="addTorrentDialog/addCancel"); time.sleep(0.3)
    b.do("action", name="actCreate"); b.wait_window("createDialog")
    b.do("set", widget="createDialog/createSource", value=str(WORK / "ещё" / "Сборник рассказов")); time.sleep(1.5)
    b.do("set", widget="createDialog/createTrackers", value="udp://tracker.example:6969/announce"); time.sleep(0.3)
    grab("createDialog", "6 Создание раздачи")
    b.do("click", widget="createDialog/createCancel"); time.sleep(0.3)
    b.do("action", name="actSettings"); b.wait_window("settingsDialog"); time.sleep(0.5)
    b.do("row", widget="settingsTree", value=3); time.sleep(0.3)
    grab("settingsDialog", "7 Настройки, VPN")
    b.do("click", widget="settingsDialog/settingsCancel")
    b.add_torrent(files[tool]); b.wait_state(tool, "Найдена угроза", 40)
    b.select(tool); b.do("set", widget="detailsPanel", value=1); time.sleep(0.5)
    network(adapters, None); time.sleep(10)  # короткое сообщение внизу успеет смениться постоянным
    grab("mainWindow", "8 Угроза найдена, VPN отключён")
    b.quit(); a.quit(); tr.close(); print("готово")


if __name__ == "__main__":
    main()
