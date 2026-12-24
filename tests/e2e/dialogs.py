"""Снимки всех окон программы для сверки вида."""
from driver import *
from shots import scene

font = sys.argv[1] if len(sys.argv) > 1 else ""
out = ROOT / "tests" / "shots"; out.mkdir(exist_ok=True)
clean_work()
tr, a, b = scene(font)
g = lambda w, n: b.do("grab", widget=w, path=str(out / f"{n}{font}.png"))
time.sleep(5)
b.select("Лекции по астрономии (сезон 1)"); time.sleep(1.2)
for i, n in enumerate(["files", "info", "peers", "trackers", "pieces", "graphs", "log"]):
    b.do("set", widget="detailsPanel", value=i); time.sleep(1.3); g("mainWindow", f"main-{n}")
# добавление
make_content(WORK / "ещё" / "Сборник рассказов", {"Том 1/01 Начало.bin": 900000, "Том 1/02 Встреча.bin": 800000, "Том 2/03 Финал.bin": 700000, "обложка.bin": 90000}, 5)
a.create_torrent(WORK / "ещё" / "Сборник рассказов", WORK / "Сборник рассказов.torrent", [tr.url], comment="https://example.org/topic?id=42")
b.do("drop", paths=[str(WORK / "Сборник рассказов.torrent")]); b.wait_window("addTorrentDialog"); time.sleep(0.8)
g("addTorrentDialog", "dlg-add")
b.do("click", widget="addTorrentDialog/addMore"); b.wait_window("propertiesDialog"); time.sleep(0.5); g("propertiesDialog", "dlg-more"); b.do("key", widget="propertiesDialog", key="Escape"); time.sleep(0.3)
b.do("click", widget="addTorrentDialog/addCancel"); time.sleep(0.3)
# свойства
b.command("actProperties"); b.wait_window("propertiesDialog"); time.sleep(0.6); g("propertiesDialog", "dlg-props1")
b.do("set", widget="propertiesTabs", value=1); time.sleep(0.3); g("propertiesDialog", "dlg-props2"); b.do("key", widget="propertiesDialog", key="Escape"); time.sleep(0.3)
# настройки
b.do("action", name="actSettings"); b.wait_window("settingsDialog"); time.sleep(0.5)
for i, n in enumerate(["general", "interface", "folders", "connection", "speed", "bittorrent", "traffic", "queue", "scheduler", "playback", "labels", "advanced"]):
    b.do("row", widget="settingsTree", value=i); time.sleep(0.3); g("settingsDialog", f"dlg-set-{n}")
for i, n in enumerate(["extras", "cache", "programs"]):
    b.do("row", widget="settingsTree", value=11, child=i); time.sleep(0.3); g("settingsDialog", f"dlg-set-{n}")
b.do("click", widget="settingsCancel"); time.sleep(0.3)
# создание
b.do("action", name="actCreate"); b.wait_window("createDialog"); b.do("set", widget="createDialog/createSource", value=str(WORK / "ещё" / "Сборник рассказов")); time.sleep(1.2); g("createDialog", "dlg-create"); b.do("click", widget="createDialog/createCancel"); time.sleep(0.3)
for act, name in (("actSetup", "setupDialog"), ("actStats", "statsDialog"), ("actAddMagnet", "magnetDialog"), ("actRemoveData", "deleteDialog"), ("actAbout", "aboutDialog"), ("actHelp", "helpDialog")):
    b.do("action", name=act); b.wait_window(name); time.sleep(0.5); g(name, f"dlg-{name}"); b.do("key", widget=name, key="Escape"); time.sleep(0.3)
# меню
for i, n in enumerate(["file", "options", "help"]):
    b.do("menubar", index=i); time.sleep(0.4); b.do("grabmenu", path=str(out / f"menu-{n}{font}.png")); b.do("menu", close=True); time.sleep(0.3)
b.do("click", widget="taskTable", right=True); time.sleep(0.5); b.do("grabmenu", path=str(out / f"menu-context{font}.png")); b.do("menu", close=True); time.sleep(0.3)
b.quit(); a.quit(); print("готово")
