"""Работа только через выбранное подключение: VPN включён, пропал, вернулся с другим адресом."""
from driver import *
from tracker import Tracker
from bt import make_torrent
from test_extras import Socks5

NAME = "Передача.bin"


def network(path, vpn):
    rows = [{"name": "Ethernet", "device": "127.0.0.3", "vpn": False}]
    if vpn:
        rows.append({"name": "Mullvad", "device": vpn, "vpn": True})
    tmp = path.with_suffix(".tmp")
    tmp.write_text(json.dumps(rows, ensure_ascii=False), "utf-8")
    os.replace(tmp, path)


def sockets(pid):
    """Адреса, с которых процесс слушает или соединён. Пара местных гнёзд, соединённых между собой
    (так сетевая библиотека будит собственный поток), наружу не ведёт и не считается."""
    q = (f"Get-NetTCPConnection -OwningProcess {pid} -ErrorAction SilentlyContinue | Where-Object State -ne 'TimeWait' | ForEach-Object {{ \"tcp $($_.LocalAddress) $($_.LocalPort) $($_.RemoteAddress) $($_.RemotePort)\" }};"
         f"Get-NetUDPEndpoint -OwningProcess {pid} -ErrorAction SilentlyContinue | ForEach-Object {{ \"udp $($_.LocalAddress) $($_.LocalPort) - 0\" }}")
    rows = [x.split() for x in subprocess.run(["powershell", "-NoProfile", "-Command", q], capture_output=True, text=True).stdout.splitlines() if x.strip()]
    links = {(r[1], r[2], r[3], r[4]) for r in rows}
    own = {r[2] for r in rows if (r[3], r[4], r[1], r[2]) in links and r[1] == r[3] == "127.0.0.1"}
    return {r[1] for r in rows if r[2] not in own}


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src, {NAME: 14_000_000, "Другая.bin": 3_000_000}, 95)
    tor = {}
    for n in (NAME, "Другая.bin"):
        tor[n] = WORK / f"{pathlib.Path(n).stem}.torrent"
        make_torrent(src / n, tor[n], [tr.url], piece=65536)
    a = Client("А", "127.0.0.2", 47261, upLimit=500 * 1024).start()
    for n in tor:
        a.add_torrent(tor[n], folder=src)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == 2 and all(t["state"] == "Раздаётся" for t in a.tasks()))
    from_b = lambda: [x["ip"] for x in tr.announces if x["ip"] != a.ip]

    adapters = WORK / "подключения.json"
    network(adapters, "127.0.0.7")
    env = {"NORD_TEST_ADAPTERS": str(adapters)}

    print("1. VPN включён")
    b = Client("Б", "127.0.0.3", 47262, bindAddress="", bindAdapter="Mullvad", bindIsVpn=True, dht=True, dhtBootstrap="127.0.0.1:9").start(env=env)
    b.add_torrent(tor[NAME])
    b.wait("данные идут", lambda: b.task(NAME)["down"] > 50_000, 30)
    s = b.state()
    check("внизу видно, через что идёт обмен", s["vpnText"] == "Через VPN Mullvad" and s["portText"] == "Порт 47262", f"{s['portText']} | {s['vpnText']}")
    used = sockets(b.proc.pid)
    check("все соединения программы — только с адреса VPN", used == {"127.0.0.7"}, ", ".join(sorted(used)))
    check("трекер видел только адрес VPN", from_b() and set(from_b()) == {"127.0.0.7"}, ", ".join(sorted(set(from_b()))))

    print("2. VPN отключился посреди загрузки")
    b.command("actForce", NAME)
    b.wait("запущено принудительно", lambda: b.task(NAME)["state"].startswith("[П]"), 10)
    seen = len(from_b())
    t0 = time.time()
    network(adapters, None)
    t = b.wait_state(NAME, "Ждёт VPN", 5)
    took = time.time() - t0
    check("обмен остановлен сразу, даже запущенный принудительно", took < 2.5 and not t["complete"], f"через {took:.1f} с: {t['reason']}")
    time.sleep(2)
    s = b.state()
    check("об этом сказано красным внизу окна", s["vpnText"] == "VPN Mullvad отключён" and s["messageText"].startswith("VPN «Mullvad» отключён, поэтому обмен стоит"), f"{s['vpnText']} | {s['messageText']}")
    before = b.task(NAME)["downloaded"]
    check("у программы не осталось ни одного соединения", sockets(b.proc.pid) == set(), "")
    b.do("action", name="actAddMagnet")
    b.wait_window("magnetDialog")
    b.do("set", widget="magnetDialog/magnetEdit", value="magnet:?xt=urn:btih:" + a.task("Другая.bin")["id"] + "&tr=" + tr.url)
    b.do("click", widget="magnetDialog/magnetOk")
    b.wait_window("addTorrentDialog")
    time.sleep(4)
    check("magnet-ссылка тоже ждёт VPN", not b.do("get", widget="addTorrentDialog/addTree")["visible"] and sockets(b.proc.pid) == set())
    check("трекеру не ушло ничего, даже прощания", len(from_b()) == seen and b.task(NAME)["downloaded"] == before, f"обращений как было, {seen}")

    print("3. VPN вернулся с другим адресом")
    network(adapters, "127.0.0.8")
    b.wait("обмен продолжился сам", lambda: b.task(NAME)["down"] > 50_000, 30)
    used = sockets(b.proc.pid)
    check("обмен продолжился сам с нового адреса", used == {"127.0.0.8"}, ", ".join(sorted(used)))
    b.wait("описание по magnet получено", lambda: b.do("get", widget="addTorrentDialog/addTree")["visible"], 40)
    b.do("click", widget="addTorrentDialog/addCancel")
    b.wait("загрузка завершена", lambda: b.task(NAME)["complete"], 60)
    b.wait("файл на диске", lambda: sha256(b.downloads / NAME) == sha256(src / NAME), 20)
    check("загрузка завершена, SHA-256 совпал", True)

    print("4. Файл .torrent по адресу из интернета")
    network(adapters, None)
    b.wait("VPN отключён", lambda: "отключён" in b.state()["vpnText"], 5)
    import http.server, threading
    asked = []

    class Site(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.append(self.client_address[0])
            if self.path.startswith("/go"):
                self.send_response(302)
                self.send_header("Location", "/другая.torrent".encode().decode("latin-1"))
                self.end_headers()
                return
            if self.path.startswith("/no"):
                self.send_error(404)
                return
            self.send_response(200)
            self.end_headers()
            self.wfile.write(tor["Другая.bin"].read_bytes())

        def log_message(self, *args):
            pass
    site = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
    threading.Thread(target=site.serve_forever, daemon=True).start()
    home = f"http://127.0.0.1:{site.server_port}"

    def ask_site(address):
        b.do("action", name="actAddMagnet")
        b.wait_window("magnetDialog")
        b.do("set", widget="magnetDialog/magnetEdit", value=address)
        b.do("click", widget="magnetDialog/magnetOk")
    ask_site(f"{home}/другая.torrent")
    b.wait("отказ", lambda: "не скачан" in (b.state().get("infoText") or ""), 10)
    time.sleep(1)
    check("без VPN программа не обращается и к сайтам", not asked, b.state()["infoText"])
    b.do("click", widget="infoClose")
    network(adapters, "127.0.0.7")
    b.wait("VPN включён", lambda: b.state()["vpnText"] == "Через VPN Mullvad", 10)
    ask_site(f"{home}/go")  # с переадресацией
    b.wait_window("addTorrentDialog", 15)
    check("с VPN файл скачан, и сайт видел только адрес VPN", asked == ["127.0.0.7"] * 2, ", ".join(asked))
    b.do("click", widget="addTorrentDialog/addCancel")
    b.wait_no_window("addTorrentDialog")
    ask_site(f"{home}/no")
    b.wait("ответ сайта", lambda: "кодом 404" in (b.state().get("infoText") or ""), 15)
    b.do("click", widget="infoClose")
    site.shutdown()
    site.server_close()
    ask_site(f"{home}/другая.torrent")
    b.wait("ответ об ошибке", lambda: "сервер не принимает подключения" in (b.state().get("infoText") or ""), 15)
    check("ошибки сайта объяснены и через VPN", True, b.state()["infoText"])
    b.do("click", widget="infoClose")

    print("5. Запуск программы без VPN")
    b.quit()
    network(adapters, None)
    seen = len(from_b())
    b.start(env=env)
    b.wait("список загружен", lambda: b.task(NAME), 20)
    time.sleep(4)
    check("без VPN программа молчит с самого запуска", sockets(b.proc.pid) == set() and len(from_b()) == seen, b.state()["messageText"])
    b.do("action", name="actSettings")
    b.wait_window("settingsDialog")
    b.do("row", widget="settingsDialog/settingsTree", value=3)
    check("в настройках выбор сохранён", b.text("settingsDialog/setBind") == "Только VPN: Mullvad — сейчас отключён", b.text("settingsDialog/setBind"))
    b.do("set", widget="settingsDialog/setBind", value=1)
    check("другие подключения видны с адресами", b.text("settingsDialog/setBind") == "Только Ethernet — 127.0.0.3", b.text("settingsDialog/setBind"))
    b.do("click", widget="settingsDialog/settingsOk")
    b.wait("обмен через другое подключение", lambda: b.state()["vpnText"] == "Через Ethernet" and "Раздаётся" in b.task(NAME)["state"], 15)
    b.wait("порт открыт", lambda: b.state()["portText"] == "Порт 47262", 10)
    used = sockets(b.proc.pid)
    check("выбор действует сразу, без перезапуска", used == {"127.0.0.3"}, ", ".join(sorted(used)))


    print("6. VPN вместе с прокси")
    proxy = Socks5("user", "pass")
    network(adapters, "127.0.0.7")
    b.quit()
    b.settings.update(bindAdapter="Mullvad", proxyType=2, proxyHost="127.0.0.1", proxyPort=proxy.port, proxyAuth=True, proxyUser="user")
    b.start(env=env)
    b.wait("список", lambda: b.task(NAME), 20)
    b.do("action", name="actSettings")
    b.wait_window("settingsDialog")
    b.do("row", widget="settingsDialog/settingsTree", value=3)
    b.do("set", widget="settingsDialog/setProxyPassword", value="pass")
    b.do("click", widget="settingsDialog/settingsOk")
    b.wait_no_window("settingsDialog")
    site = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Site)
    threading.Thread(target=site.serve_forever, daemon=True).start()
    proxy.seen.clear()
    proxy.asked.clear()
    ask_site(f"http://127.0.0.1:{site.server_port}/другая.torrent")
    b.wait_window("addTorrentDialog", 15)
    check("файл .torrent скачан через прокси, а к прокси — только с адреса VPN", ("127.0.0.1", site.server_port) in {(h, p) for _, h, p in proxy.seen} and {c for c, h, p in proxy.asked if p == site.server_port} == {"127.0.0.7"})
    b.do("click", widget="addTorrentDialog/addCancel")
    site.shutdown()

    print("7. VPN выбрали, когда обмен уже шёл")
    network(adapters, "127.0.0.7")
    c = Client("В", "", 47263, bindAddress="", utp=False, downLimit=400 * 1024).start(env=env)
    c.add_torrent(tor[NAME])
    c.wait("данные идут по обычному подключению", lambda: c.task(NAME)["down"] > 50_000, 30)
    plain = sockets(c.proc.pid)
    c.do("action", name="actSettings")
    c.wait_window("settingsDialog")
    c.do("row", widget="settingsDialog/settingsTree", value=3)
    c.do("set", widget="settingsDialog/setBind", value=2)
    chosen = c.text("settingsDialog/setBind")
    c.do("click", widget="settingsDialog/settingsOk")
    t0 = time.time()
    used = c.wait("все соединения через VPN", lambda: (lambda s: s if s == {"127.0.0.7"} else None)(sockets(c.proc.pid)), 10)
    check("прежние соединения закрыты, новые — только с адреса VPN", "127.0.0.7" not in plain and chosen.startswith("Только VPN: Mullvad"), f"было {', '.join(sorted(plain))}; через {time.time() - t0:.1f} с стало {', '.join(sorted(used))}")
    c.wait("загрузка продолжается", lambda: c.task(NAME)["down"] > 50_000, 30)
    check("загрузка продолжается через VPN", sockets(c.proc.pid) == {"127.0.0.7"})

    for x in (a, b, c):
        x.quit()
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
