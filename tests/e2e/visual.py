"""Вид главного окна и диалогов на разных экранах: размеры — рабочая область за вычетом панели задач и заголовка."""
from driver import *
from shots import scene

out = ROOT / "tests" / "shots" / "screens"; out.mkdir(parents=True, exist_ok=True)
CASES = {  # имя: (масштаб Windows, ширина, высота экрана в точках)
    "1366x768-100": (1.0, 1366, 768), "1920x1080-100": (1.0, 1920, 1080),
    "1920x1080-125": (1.25, 1920, 1080), "1920x1080-150": (1.5, 1920, 1080),
}
for name, (scale, w, h) in CASES.items():
    if len(sys.argv) > 1 and sys.argv[1] not in name:
        continue
    clean_work()
    lw, lh = int(w / scale), int((h - 48 * scale - 31 * scale) / scale)
    tr, a, b = scene(font=9, scale=scale)
    b.do("resize", w=lw, h=lh)
    time.sleep(7)
    b.select("Лекции по астрономии (сезон 1)")
    for i, tab in ((1, "info"), (0, "files"), (5, "graphs")):
        b.do("set", widget="detailsPanel", value=i)
        time.sleep(1.4)
        b.do("grab", widget="mainWindow", path=str(out / f"{name}-{tab}.png"))
    sizes = b.do("get", widget="splitDown")["sizes"]
    side = b.do("get", widget="splitAcross")["sizes"]
    print(name, "окно", lw, "×", lh, "· таблица и подробности", sizes, "· слева", side[0], flush=True)
    b.do("action", name="actSettings"); b.wait_window("settingsDialog"); b.do("row", widget="settingsTree", value=3); time.sleep(0.4)
    b.do("grab", widget="settingsDialog", path=str(out / f"{name}-settings.png"))
    b.do("click", widget="settingsDialog/settingsCancel"); time.sleep(0.3)
    b.quit(); a.quit()
