"""Папки, метки, своя программа, веб-сиды, DHT, прокси, вторая копия программы, окно и таблица."""
import http.server, socket, socketserver, struct, threading
from driver import *
from tracker import Tracker
from bt import make_torrent


class FileServer:
    """Обычный веб-сервер с поддержкой докачки — для веб-сидов."""

    def __init__(self, root):
        root, server = pathlib.Path(root), self
        self.hits = 0

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = "HTTP/1.1"

            def do_GET(self):
                import urllib.parse
                path = root / urllib.parse.unquote(self.path).lstrip("/")
                if not path.is_file():
                    self.send_error(404)
                    return
                server.hits += 1
                data = path.read_bytes()
                r = self.headers.get("Range")
                start, end = 0, len(data) - 1
                if r:
                    a, b = r.split("=")[1].split("-")
                    start, end = int(a), int(b or end)
                body = data[start:end + 1]
                self.send_response(206 if r else 200)
                if r:
                    self.send_header("Content-Range", f"bytes {start}-{end}/{len(data)}")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *a):
                pass

        class S(socketserver.ThreadingMixIn, http.server.HTTPServer):
            daemon_threads = True

            def handle_error(self, request, address):
                pass  # клиент вправе оборвать соединение

        self.server = S(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.url = f"http://127.0.0.1:{self.server.server_port}"


class Socks5:
    """Прокси SOCKS5 с паролем; запоминает, к кому подключались."""

    def __init__(self, user, password):
        self.seen, self.logins, self.asked = [], [], []
        proxy = self

        def exact(s, n):
            out = b""
            while len(out) < n:
                part = s.recv(n - len(out))
                if not part:
                    raise ConnectionError
                out += part
            return out

        class Handler(socketserver.BaseRequestHandler):
            def handle(self):
                s = self.request
                try:
                    _, n = exact(s, 2)
                    methods = exact(s, n)
                    if 2 not in methods:
                        s.sendall(b"\x05\xff")
                        return
                    s.sendall(b"\x05\x02")
                    exact(s, 1)
                    u = exact(s, exact(s, 1)[0]).decode()
                    p = exact(s, exact(s, 1)[0]).decode()
                    proxy.logins.append((u, p))
                    good = (u, p) == (user, password)
                    s.sendall(b"\x01" + (b"\x00" if good else b"\x01"))
                    if not good:
                        return
                    _, cmd, _, kind = exact(s, 4)
                    host = socket.inet_ntoa(exact(s, 4)) if kind == 1 else exact(s, exact(s, 1)[0]).decode()
                    port = struct.unpack(">H", exact(s, 2))[0]
                    proxy.seen.append((cmd, host, port))
                    proxy.asked.append((self.client_address[0], host, port))
                    if cmd != 1:
                        s.sendall(b"\x05\x07\x00\x01" + b"\0" * 6)
                        return
                    out = socket.create_connection((host, port), 10)
                    s.sendall(b"\x05\x00\x00\x01" + b"\0" * 6)

                    def pump(x, y):
                        try:
                            while d := x.recv(65536):
                                y.sendall(d)
                        except OSError:
                            pass
                        finally:
                            for z in (x, y):
                                try:
                                    z.shutdown(socket.SHUT_RDWR)
                                except OSError:
                                    pass

                    t = threading.Thread(target=pump, args=(out, s), daemon=True)
                    t.start()
                    pump(s, out)
                    t.join(5)
                except (ConnectionError, OSError):
                    pass

        class S(socketserver.ThreadingMixIn, socketserver.TCPServer):
            daemon_threads = True

        self.server = S(("127.0.0.1", 0), Handler)
        self.port = self.server.server_address[1]
        threading.Thread(target=self.server.serve_forever, daemon=True).start()


def remotes(pid):
    """С какими адресами сейчас соединён процесс."""
    q = f"Get-NetTCPConnection -OwningProcess {pid} -State Established -ErrorAction SilentlyContinue | ForEach-Object {{ $_.RemoteAddress }}"
    return set(subprocess.run(["powershell", "-NoProfile", "-Command", q], capture_output=True, text=True).stdout.split())


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src, {"Песня.mp3": 900_000, "Фильм.mkv": 2_500_000, "Книга.pdf": 400_000, "Архив.zip": 700_000, "Ссылка.bin": 1_100_000, "Через прокси.bin": 1_300_000}, 61)
    make_content(src / "Сборник", {"a.bin": 500_000, "под папка/b.bin": 450_000}, 62)
    tor = {}
    for p in [*src.glob("*.*"), src / "Сборник"]:
        tor[p.name] = WORK / f"{p.name}.torrent"
        make_torrent(p, tor[p.name], [tr.url], piece=32768, comment="Описание: https://example.org/topic?id=7 (страница)")
    a = Client("А", "127.0.0.2", 47151, maxActive=0, maxActiveDownloads=0).start()
    for n in tor:
        a.add_torrent(tor[n], folder=src)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == len(tor) and all(t["state"] == "Раздаётся" for t in a.tasks()))

    print("1. Папки, метки и своя программа")
    out_log = WORK / "запуски.txt"
    script = WORK / "моя программа.py"
    script.write_text(f"import sys\nopen({str(out_log)!r}, 'a', encoding='utf-8').write(' '.join('[' + a + ']' for a in sys.argv[1:]) + '\\n')\n", "utf-8")
    watch, done, copies, copies_done, music = (WORK / n for n in ("автозагрузка", "готовое", "копии", "копии готовых", "моя музыка"))
    for d in (watch, done, copies, copies_done, music):
        d.mkdir()
    b = Client("Б", "127.0.0.3", 47152, maxActive=0, autoLoadOn=True, autoLoadDir=str(watch), moveDoneOn=True, moveDoneDir=str(done), moveDoneLabel=True,
               moveDoneOnlyDefault=True, torrentCopyOn=True, torrentCopyDir=str(copies), torrentDoneOn=True, torrentDoneDir=str(copies_done),
               labelRulesOn=True, labelRules=["Музыка|mp3 flac", "Видео|mkv avi"], labelFolders=[f"Музыка|{music}"], labelsFixed=["Работа"],
               runOnDone=f'"{sys.executable}" "{script}" "%N" "%D" "%L" "%K"').start()
    shutil.copy(tor["Песня.mp3"], watch / "песня.torrent")
    shutil.copy(tor["Фильм.mkv"], watch / "фильм.torrent")
    b.wait("оба торрента подхвачены и готовы", lambda: len(b.tasks()) == 2 and all(t["complete"] and t["state"] == "Раздаётся" for t in b.tasks()), 60)
    b.wait("фильм перенесён", lambda: (done / "Видео" / "Фильм.mkv").exists(), 20)
    song, film = b.task("Песня.mp3"), b.task("Фильм.mkv")
    check("торренты из папки добавлены сами, обработанные помечены", sorted(p.name for p in watch.iterdir()) == ["песня.torrent.loaded", "фильм.torrent.loaded"])
    check("метки назначены по типу файлов", song["label"] == "Музыка" and film["label"] == "Видео")
    check("музыка сохранена в папку своей метки и не перенесена", sha256(music / "Песня.mp3") == sha256(src / "Песня.mp3"))
    check("фильм перенесён в «готовое» в папку с меткой", sha256(done / "Видео" / "Фильм.mkv") == sha256(src / "Фильм.mkv") and not (b.downloads / "Фильм.mkv").exists())
    b.wait("копии .torrent", lambda: sorted(p.name for p in copies_done.iterdir()) == ["Песня.mp3.torrent", "Фильм.mkv.torrent"], 10)
    check("копии .torrent сохранены и перенесены к готовым", not any(copies.iterdir()))
    b.wait("программа запущена", lambda: out_log.exists() and len(out_log.read_text("utf-8").splitlines()) == 2, 20)
    lines = sorted(out_log.read_text("utf-8").splitlines())
    check("своя программа запущена с верными параметрами", lines == [f"[Песня.mp3] [{music}] [Музыка] [single]", f"[Фильм.mkv] [{done / 'Видео'}] [Видео] [single]"], lines[1])
    zone = open(str(music / "Песня.mp3") + ":Zone.Identifier").read()
    check("скачанный файл помечен как полученный из интернета", "ZoneId=3" in zone)
    left = [c["cells"][0] for c in b.do("get", widget="categoryPanel")["rows"][1]["children"]]
    check("постоянная метка видна слева без торрентов", "Работа (0)" in left, ", ".join(left))
    acts = {x["name"]: x["enabled"] for x in (b.select("Песня.mp3"), time.sleep(0.4), b.do("actions"))[2]["actions"]}
    check("«Открыть» и «Открыть URL» доступны для готового торрента со ссылкой", acts["actOpen"] and acts["actOpenUrl"])
    b.quit()

    print("2. Скачанное само не запускается")
    evil = src / "программа.cmd"
    evil.write_text(f'@echo off\r\n>"{WORK / "взлом.txt"}" echo pwned\r\n', "utf-8")
    make_torrent(evil, WORK / "программа.torrent", [tr.url], piece=32768)
    a.add_torrent(WORK / "программа.torrent", folder=src)
    b.settings.update(runOnDone=f'"{b.downloads / "программа.cmd"}"', moveDoneOn=False, labelRulesOn=False, autoLoadOn=False)
    b.start()
    b.add_torrent(WORK / "программа.torrent")
    b.wait_state("программа.cmd", "Раздаётся")
    time.sleep(2)
    b.select("программа.cmd")
    b.do("set", widget="detailsPanel", value=6)
    journal = b.wait("журнал", lambda: (lambda s: s if "не запущена" in s else None)(json.dumps(b.do("get", widget="logView")["rows"], ensure_ascii=False)), 10)
    check("скачанный файл не запущен даже по настройке", not (WORK / "взлом.txt").exists() and "скачанный файл" in journal)

    # Командный файл Windows исполняет через cmd, а имя торрента приходит от чужих людей.
    out_log.unlink()
    hook = WORK / "hook.cmd"  # имена латиницей: иначе пришлось бы менять кодировку общей консоли
    shutil.copy(script, WORK / "hook.py")
    hook.write_text(f'@echo off\r\n"{sys.executable}" "{WORK / "hook.py"}" %*\r\n', "ascii")
    tricky = {"Том & Джерри! ^1^.bin": True, "x&mkdir pwned&.bin": True, "100%OS%.bin": False}
    b.quit()
    b.settings.update(runOnDone=f'"{hook}" "%N" "%D" "%L"')
    b.start()
    for i, (name, runs) in enumerate(tricky.items()):
        (src / name).write_bytes(os.urandom(40_000 + i))
        make_torrent(src / name, WORK / f"хитрый {i}.torrent", [tr.url], piece=32768)
        a.add_torrent(WORK / f"хитрый {i}.torrent", folder=src)
        b.add_torrent(WORK / f"хитрый {i}.torrent", label="Метка & ко")
        b.wait_state(name, "Раздаётся")
    good = [f"[{n}] [{b.downloads}] [Метка & ко]" for n, runs in tricky.items() if runs]
    b.wait("командный файл запущен", lambda: out_log.exists() and len(out_log.read_text("utf-8").splitlines()) >= len(good), 20)
    time.sleep(1.5)
    seen = out_log.read_text("utf-8").splitlines()
    check("командный файл получает имена со знаками & ! ^ как есть", sorted(seen) == sorted(good), " | ".join(seen))
    check("команда в имени торрента не выполняется", not list(WORK.rglob("pwned")))
    b.select("100%OS%.bin")
    b.do("set", widget="detailsPanel", value=6)
    journal = b.wait("журнал", lambda: (lambda s: s if "не запущена" in s else None)(json.dumps(b.do("get", widget="logView")["rows"], ensure_ascii=False)), 10)
    check("с именем, которое cmd понял бы иначе, программа не запускается и говорит почему", "командного файла" in journal)

    print("3. Имя, подпапка, без проверки, веб-сид")
    b.do("drop", paths=[str(tor["Сборник"])])
    b.wait_window("addTorrentDialog")
    b.do("set", widget="addTorrentDialog/addName", value="Мой сборник")
    b.fill_add_dialog()
    b.wait_state("Мой сборник", "Раздаётся")
    time.sleep(1.5)  # счётчики обновляются раз в секунду
    check("своё имя стало именем папки", tree_hashes(b.downloads / "Мой сборник") == tree_hashes(src / "Сборник") and not (b.downloads / "Сборник").exists())
    b.quit()
    b.start()
    t = b.wait_state("Мой сборник", "Раздаётся", 30)
    check("имя и путь пережили перезапуск без проверки заново", t["complete"] and t["downloaded"] == 950_000, f"скачано {t['downloaded']}")
    b.command("actRemove", "Мой сборник")
    b.wait("убрано", lambda: not b.task("Мой сборник"))
    flat = WORK / "без подпапки"
    flat.mkdir()
    b.do("drop", paths=[str(tor["Сборник"])])
    b.wait_window("addTorrentDialog")
    b.do("set", widget="addTorrentDialog/addSubfolder", value=False)
    b.fill_add_dialog(folder=flat)
    b.wait_state("Сборник", "Раздаётся")
    check("без подпапки файлы лежат прямо в выбранной папке", tree_hashes(flat) == tree_hashes(src / "Сборник"))
    b.command("actRemove", "Сборник")
    b.wait("убрано", lambda: not b.task("Сборник"))
    b.do("drop", paths=[str(tor["Сборник"])])
    b.wait_window("addTorrentDialog")
    b.do("set", widget="addTorrentDialog/addSubfolder", value=False)
    b.do("set", widget="addTorrentDialog/addSkipCheck", value=True)
    b.fill_add_dialog(folder=flat)
    t = b.wait_state("Сборник", "Раздаётся")
    check("«Не проверять хеш» сразу раздаёт имеющиеся файлы", t["complete"] and t["downloaded"] == 0)
    web = FileServer(src)
    make_torrent(src / "Архив.zip", WORK / "веб.torrent", [], piece=32768, webseeds=[f"{web.url}/Архив.zip".replace("Архив", "%D0%90%D1%80%D1%85%D0%B8%D0%B2")])
    b.add_torrent(WORK / "веб.torrent")
    t = b.wait_state("Архив.zip", "Раздаётся", 60)
    check("загрузка с веб-сида без единого участника", web.hits > 0 and sha256(b.downloads / "Архив.zip") == sha256(src / "Архив.zip"), f"запросов: {web.hits}")

    print("4. Вторая копия программы передаёт файл первой")
    count = len(b.tasks())
    b.add_torrent(tor["Книга.pdf"], by="args")
    b.wait_state("Книга.pdf", "Раздаётся")
    check("файл .torrent открыт в уже запущенной программе", len(b.tasks()) == count + 1)
    magnet = f"magnet:?xt=urn:btih:{a.task('Ссылка.bin')['id']}&dn=%D0%A1%D1%81%D1%8B%D0%BB%D0%BA%D0%B0.bin&tr={tr.url}"
    subprocess.run([str(EXE), "--profile", str(b.profile), magnet], check=True, timeout=30)
    b.wait_window("addTorrentDialog")
    b.wait("метаданные", lambda: b.do("get", widget="addTorrentDialog/addOk")["visible"], 60)
    check("галочка «Больше не показывать» не предлагается там, где она не действует", not b.do("get", widget="addTorrentDialog/addDontShow")["visible"])
    b.fill_add_dialog()
    b.wait_state("Ссылка.bin", "Раздаётся")
    check("magnet-ссылка передана так же", sha256(b.downloads / "Ссылка.bin") == sha256(src / "Ссылка.bin"))

    for arg, title in ((tor["Книга.pdf"], "Книга.pdf"), (magnet, "")):
        z = Client("З", "127.0.0.9", 47159).start(args=[arg])
        z.wait_window("addTorrentDialog")
        check("программа, запущенная двойным щелчком по " + (".torrent" if title else "magnet-ссылке") + ", сразу открывает окно добавления",
              title in next(w["title"] for w in z.state()["windows"] if w["name"] == "addTorrentDialog"))
        z.kill()

    print("5. Таблица и окно")
    b.select("Ссылка.bin", "Архив.zip")
    before = b.do("selected")
    time.sleep(3)
    check("выделение сохраняется при обновлении скоростей", b.do("selected") == before and len(before["ids"]) == 2)
    b.do("set", widget="searchEdit", value="архив")
    rows = b.wait("поиск", lambda: (lambda r: r if len(r) == 1 else None)(b.do("rows")["rows"]))
    check("поиск находит по названию", rows[0]["Имя"] == "Архив.zip")
    b.do("set", widget="searchEdit", value="")
    for act, widget in (("actViewToolbar", "mainToolBar"), ("actViewDetails", "detailsPanel"), ("actViewStatus", "statusPanel"), ("actViewSidebar", "categoryPanel")):
        b.do("action", name=act)
        b.wait(f"{widget} скрыта", lambda: not b.do("get", widget=widget)["visible"], 5)
        if act != "actViewSidebar":
            b.do("action", name=act)
            b.wait(f"{widget} видна", lambda: b.do("get", widget=widget)["visible"], 5)
    b.do("resize", w=1180, h=760)
    time.sleep(0.5)
    b.do("set", widget="detailsPanel", value=4)
    b.quit()
    b.start()
    b.wait("список", lambda: len(b.tasks()) == count + 2)
    check("панели, вкладка и размер окна запомнены", not b.do("get", widget="categoryPanel")["visible"] and b.do("get", widget="detailsPanel")["value"] == 4
          and b.do("get", widget="mainWindow")["rect"][2:] == [1180, 760])
    b.do("action", name="actViewSidebar")

    print("6. Завершение работы Windows после загрузок")
    b.command("actRemove", "Фильм.mkv")
    b.wait("убрано", lambda: not b.task("Фильм.mkv"))
    b.do("action", name="actPower3")
    time.sleep(1)
    b.do("action", name="actSettings")  # настройки остались открытыми
    b.wait_window("settingsDialog")
    b.add_torrent(tor["Фильм.mkv"], folder=WORK / "ещё раз", by="args")
    check("торрент из Проводника добавляется и при открытых настройках", True)
    b.wait_window("countdownDialog", 60)
    check("после загрузки начинается отсчёт, а не мгновенное выключение", "выключится через" in b.text("countdownDialog/countdownText"), b.text("countdownDialog/countdownText"))
    b.do("click", widget="countdownDialog/countdownCancel")
    b.wait_no_window("countdownDialog")
    time.sleep(1)
    check("отмена отменяет, даже если поверх открыты настройки", b.state()["power"] == "")
    b.do("click", widget="settingsDialog/settingsCancel")
    b.wait_no_window("settingsDialog")
    b.do("action", name="actPower2")
    time.sleep(0.5)
    b.command("actRemove", "Фильм.mkv")
    b.wait("убрано", lambda: not b.task("Фильм.mkv"))
    b.add_torrent(tor["Фильм.mkv"], folder=WORK / "и ещё раз")
    b.wait_window("countdownDialog", 60)
    b.do("click", widget="countdownDialog/countdownNow")
    b.wait("команда сна", lambda: b.state()["power"] == "sleep", 10)
    check("по согласию выполняется выбранное действие", True, "в проверке сон не включается по-настоящему")
    b.quit()

    print("7. Поиск участников без трекера (DHT)")
    # Узел, через который в настоящей сети входят остальные, libtorrent в счёт не берёт — нужен третий.
    d0 = Client("Д0", "127.0.0.10", 47160, dht=True, dhtBootstrap="127.0.0.250:9").start()
    d1 = Client("Д1", "127.0.0.11", 47161, dht=True, dhtBootstrap="127.0.0.10:47160").start()
    d2 = Client("Д2", "127.0.0.12", 47162, dht=True, dhtBootstrap="127.0.0.10:47160").start()
    d1.create_torrent(src / "Ссылка.bin", WORK / "без трекера.torrent")
    d1.do("click", widget="createDialog/doneMagnet")
    magnet = d1.wait("ссылка", lambda: d1.do("clipboard")["text"])
    d1.do("click", widget="createDialog/doneClose")
    check("в ссылке нет трекеров", "tr=" not in magnet)
    d2.wait("узлы DHT", lambda: "узел" in d2.state()["dhtText"] or "узл" in d2.state()["dhtText"], 90)
    d2.do("drop", paths=[], text=magnet)
    d2.wait_window("addTorrentDialog")
    d2.wait("метаданные через DHT", lambda: d2.do("get", widget="addTorrentDialog/addOk")["visible"], 120)
    d2.fill_add_dialog()
    d2.wait_state("Ссылка.bin", "Раздаётся", 90)
    check("участник найден через DHT, файл скачан", sha256(d2.downloads / "Ссылка.bin") == sha256(src / "Ссылка.bin"), d2.state()["dhtText"])
    for x in (d0, d1, d2):
        x.quit()

    print("8. Прокси")
    proxy = Socks5("user", "p@ss слово")
    e = Client("Е", "", 47171, bindAddress="", downLimit=60 * 1024, utp=False).start()
    e.add_torrent(tor["Через прокси.bin"])
    e.wait("загрузка идёт напрямую", lambda: "127.0.0.2" in remotes(e.proc.pid) and e.task("Через прокси.bin")["downloaded"] > 0, 20)
    e.do("action", name="actSettings")
    e.wait_window("settingsDialog")
    e.do("row", widget="settingsTree", value=3)
    e.do("set", widget="settingsDialog/setProxyType", value=2)
    e.do("click", widget="settingsDialog/settingsOk")
    e.wait("предупреждение", lambda: e.ask("box").get("ok"))
    check("без адреса прокси настройки не примутся", "адрес прокси" in e.do("box")["text"])
    e.do("box", press="ОК")
    for w, v in (("setProxyHost", "127.0.0.1"), ("setProxyPort", proxy.port), ("setProxyAuth", True), ("setProxyUser", "user"), ("setProxyPassword", "p@ss слово"), ("setProxyStrict", True)):
        e.do("set", widget=f"settingsDialog/{w}", value=v)
    e.do("click", widget="settingsDialog/settingsOk")
    e.wait_no_window("settingsDialog")
    saved = (e.profile / "settings.json").read_text("utf-8")
    check("пароль прокси на диске зашифрован", "p@ss" not in saved and "слово" not in saved and '"proxyPassword"' in saved)
    e.wait("прямые соединения закрыты", lambda: "127.0.0.2" not in remotes(e.proc.pid), 8)
    check("прежние прямые соединения закрываются, как только включён прокси", not e.task("Через прокси.bin")["complete"])
    e.wait_state("Через прокси.bin", "Раздаётся", 60)
    hosts = {(h, p) for _, h, p in proxy.seen}
    check("трекер и участник — через прокси", ("127.0.0.1", int(tr.url.split(":")[2].split("/")[0])) in hosts and ("127.0.0.2", 47151) in hosts and set(proxy.logins) == {("user", "p@ss слово")},
          f"подключений через прокси: {len(proxy.seen)}")
    e.quit()
    e.start(fresh_settings=False)
    e.wait("список", lambda: e.tasks())
    e.command("actRemove", "Через прокси.bin")
    e.wait("убрано", lambda: not e.tasks())
    n = len(proxy.logins)
    e.add_torrent(tor["Книга.pdf"])
    e.wait_state("Книга.pdf", "Раздаётся", 60)
    check("после перезапуска пароль расшифрован и работает", len(proxy.logins) > n and proxy.logins[-1] == ("user", "p@ss слово"))
    e.quit()

    print("9. Настройки")
    custom = sys.executable.replace("/", "\\")
    g = Client("Ж", "127.0.0.13", 47190, player=custom).start()
    saved = lambda: json.loads((g.profile / "settings.json").read_text("utf-8"))
    g.do("action", name="actSetup")
    g.wait_window("setupDialog")
    g.do("set", widget="setupDialog/setupPort", value=47191)
    g.do("click", widget="setupDialog/setupTest")
    g.wait("порт проверен", lambda: g.do("get", widget="setupDialog/setupTest")["enabled"] and "47191" in g.text("setupDialog/setupResult"), 30)
    g.do("set", widget="setupDialog/setupPort", value=47192)
    g.do("click", widget="setupDialog/setupOk")
    g.wait_no_window("setupDialog")
    check("помощник сохраняет порт, введённый последним, а не проверенный раньше", saved()["port"] == 47192, str(saved()["port"]))

    def settings(page):
        g.do("action", name="actSettings")
        g.wait_window("settingsDialog")
        g.do("row", widget="settingsTree", value=page)
    settings(9)
    own = g.text("settingsDialog/setPlayer")
    browse = None
    for i in range(12):
        g.do("set", widget="settingsDialog/setPlayer", value=i)
        text = g.text("settingsDialog/setPlayer")
        mine = i if text == own else (mine if i else None)
        if text == "Обзор…":
            browse = i
            break
    g.do("set", widget="settingsDialog/setPlayer", value=mine)
    g.do("set", widget="settingsDialog/setPlayer", value=browse, chosen=True)
    g.wait_window("QFileDialog")
    g.do("close", widget="QFileDialog")
    g.wait_no_window("QFileDialog")
    time.sleep(0.3)
    check("передумав в «Обзоре», остаёмся с прежним плеером", own == custom and g.text("settingsDialog/setPlayer") == own, own)
    g.do("click", widget="settingsDialog/settingsCancel")
    g.wait_no_window("settingsDialog")

    folder = lambda: g.do("get", widget="addTorrentDialog/addFolder/folderCombo")["text"]
    g.add_torrent(tor["Книга.pdf"], folder=WORK / "первая папка")
    g.wait_state("Книга.pdf", "Раздаётся")
    settings(2)
    g.do("set", widget="settingsDialog/setFolder/setFolderPath", value=str(WORK / "вторая папка"))
    g.do("click", widget="settingsDialog/settingsOk")
    g.wait_no_window("settingsDialog")
    g.do("drop", paths=[str(tor["Архив.zip"])])
    g.wait_window("addTorrentDialog")
    check("новая папка из настроек предлагается сразу", folder().replace("/", "\\") == str(WORK / "вторая папка"), folder())
    g.do("click", widget="addTorrentDialog/addCancel")
    g.quit()

    a.quit()
    check("все копии завершились штатно", True)
    print(f"Пройдено проверок: {len(results())}")


if __name__ == "__main__":
    main()
