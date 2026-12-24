"""Замок «только через VPN» на настоящей сетевой карте Windows: её выключают и включают посреди загрузки.
Нужны права администратора, в системе появляется новая карта — поэтому только внутри «Песочницы Windows»."""
from driver import *
from tracker import Tracker
from bt import make_torrent
from test_vpn import sockets

NAME = "Передача.bin"
# Оба адреса — у одной карты: между разными картами одного компьютера Windows данные не пропускает.
# Поэтому клиентам разрешено несколько соединений с одного адреса.
OWN, OTHER = "10.64.0.5", "10.64.0.6"
SAME = {"advanced": ["bt.allow_same_ip=1"]}


def shell(command):
    r = subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-Command", command], capture_output=True)
    if r.returncode:
        raise Failure(f"{command}: " + (r.stdout + r.stderr).decode("cp866", "replace")[-700:])
    return r.stdout.decode("cp866", "replace").strip()


def main():
    clean_work()
    if os.environ.get("USERNAME") != "WDAGUtilityAccount":
        print("Пропущено: только для «Песочницы Windows»")
        return
    card = pathlib.Path(__file__).resolve().parents[1] / "sandbox" / "adapter.ps1"
    shell(f"& '{card}'")
    tr = Tracker(host="0.0.0.0", shown=OTHER)
    src = WORK / "исходники"
    make_content(src, {NAME: 25_000_000}, 97)
    tor = WORK / "Передача.torrent"
    make_torrent(src / NAME, tor, [tr.url], piece=65536)
    a = Client("А", OTHER, 47281, upLimit=900 * 1024, **SAME).start()
    a.add_torrent(tor, folder=src)
    a.wait_state(NAME, "Раздаётся")

    print("1. Подключение есть")
    b = Client("Б", "", 47282, bindAdapter="Mullvad", bindIsVpn=True, **SAME).start()
    b.add_torrent(tor)
    b.wait("данные идут", lambda: b.task(NAME)["down"] > 50_000, 40)
    s, used = b.state(), sockets(b.proc.pid)
    check("программа нашла подключение по имени и работает через него", s["vpnText"] == "Через VPN Mullvad" and s["portText"] == "Порт 47282", f"{s['portText']} | {s['vpnText']}")
    check("все соединения — с адресов этого подключения", OWN in used and all(x.startswith(("10.64.0.", "fe80:")) for x in used), ", ".join(sorted(used)))
    b.select(NAME)
    b.do("set", widget="detailsPanel", value=3)
    row = b.wait("ответ трекера", lambda: next((r["cells"] for r in b.do("get", widget="detailsPanel/trackersView")["rows"] if r["cells"][0] == tr.url and r["cells"][1] == "работает"), None), 15)
    check("адрес IPv6, с которого до трекера не добраться, не выдаётся за ошибку", "не отвечает" not in b.task(NAME)["reason"] and row[6].startswith("получено адресов"), f"{row[1]}, {row[6]}")

    print("2. Подключение выключили посреди загрузки")
    t0 = time.time()
    shell("Disable-NetAdapter -Name Mullvad -Confirm:$false")
    t = b.wait_state(NAME, "Ждёт VPN", 10)
    check("обмен остановлен", not t["complete"], f"вместе с выключением карты прошло {time.time() - t0:.1f} с")
    time.sleep(2)
    check("у программы не осталось ни одного соединения", sockets(b.proc.pid) == set())

    print("3. Подключение включили снова")
    shell("Enable-NetAdapter -Name Mullvad -Confirm:$false")
    b.wait("подключение вернулось", lambda: b.state()["vpnText"] == "Через VPN Mullvad", 40)
    a.quit()  # раздающий адресом привязан к той же карте, ему проще начать заново
    a.start()
    b.wait("загрузка завершена", lambda: b.task(NAME)["complete"], 120)
    b.wait("файл на диске", lambda: sha256(b.downloads / NAME) == sha256(src / NAME), 20)
    check("обмен продолжился сам, файл загружен верно", True, "SHA-256 совпал")
    for x in (a, b):
        x.quit()
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
