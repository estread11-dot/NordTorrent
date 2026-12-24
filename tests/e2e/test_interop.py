"""Совместимость с другим клиентом: qBittorrent с отдельным профилем, обмен в обе стороны.
Уже работающая у пользователя копия qBittorrent не затрагивается: у этой свой профиль и свой порт."""
import base64, urllib.request, uuid
from driver import *
from tracker import Tracker

QB = pathlib.Path(os.environ.get("NORD_QBITTORRENT", r"C:\Program Files\qBittorrent\qbittorrent.exe"))


class QBittorrent:
    def __init__(self, ip, port, web):
        self.profile, self.downloads, self.web = WORK / "profile-qb", WORK / "downloads-qb", f"http://127.0.0.1:{web}/api/v2"
        config = self.profile / "qBittorrent" / "config"
        config.mkdir(parents=True)
        self.downloads.mkdir()
        # Без пароля qBittorrent не открывает канал управления. Пароль случайный и нигде не нужен:
        # с этого же компьютера вход разрешён без него.
        salt = os.urandom(16)
        key = hashlib.pbkdf2_hmac("sha512", os.urandom(24), salt, 100_000)
        secret = base64.b64encode(salt).decode() + ":" + base64.b64encode(key).decode()
        (config / "qBittorrent.ini").write_text(f"""[LegalNotice]
Accepted=true
[BitTorrent]
Session\\Port={port}
Session\\InterfaceAddress={ip}
Session\\DHTEnabled=false
Session\\LSDEnabled=false
Session\\DefaultSavePath={self.downloads.as_posix()}
[Network]
PortForwardingEnabled=false
[Preferences]
General\\Locale=ru
General\\StartMinimized=true
General\\CloseToTray=false
General\\ExitConfirm=false
Advanced\\updateCheck=false
WebUI\\Enabled=true
WebUI\\Address=127.0.0.1
WebUI\\Port={web}
WebUI\\LocalHostAuth=false
WebUI\\UseUPnP=false
WebUI\\Username=admin
WebUI\\Password_PBKDF2="@ByteArray({secret})"
""", "utf-8")
        self.proc = subprocess.Popen([str(QB), f"--profile={self.profile}", "--no-splash"])
        from driver import _started
        _started.append(self.proc)
        deadline = time.time() + 40
        while True:
            try:
                self.version = self.get("/app/version")
                return
            except OSError:
                if time.time() > deadline or self.proc.poll() is not None:
                    raise Failure("qBittorrent не ответил")
                time.sleep(0.5)

    def get(self, path):
        with urllib.request.urlopen(self.web + path, timeout=10) as r:
            return r.read().decode("utf-8")

    def post(self, path, fields=None, files=None):
        border = uuid.uuid4().hex
        body = b""
        for k, v in (fields or {}).items():
            body += f"--{border}\r\nContent-Disposition: form-data; name=\"{k}\"\r\n\r\n{v}\r\n".encode()
        for k, (name, data) in (files or {}).items():
            body += f"--{border}\r\nContent-Disposition: form-data; name=\"{k}\"; filename=\"{name}\"\r\nContent-Type: application/x-bittorrent\r\n\r\n".encode() + data + b"\r\n"
        body += f"--{border}--\r\n".encode()
        q = urllib.request.Request(self.web + path, body, {"Content-Type": f"multipart/form-data; boundary={border}"})
        with urllib.request.urlopen(q, timeout=15) as r:
            return r.read().decode("utf-8")

    def torrents(self):
        return json.loads(self.get("/torrents/info"))

    def quit(self):
        urllib.request.urlopen(urllib.request.Request(self.web + "/app/shutdown", b"", {"Content-Type": "application/x-www-form-urlencoded"}), timeout=15).close()
        self.proc.wait(40)


def main():
    if not QB.exists():
        print("Пропущено: qBittorrent не установлен")
        return
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    name = "Совместный архив"
    make_content(src / name, {"Документ № 1.bin": 2_000_000, "Снимки/Горы и море.bin": 7_000_000, "Снимки/ёлка.bin": 3_000_000, "пусто.txt": 0}, 81)
    original = tree_hashes(src / name)

    a = Client("А", "127.0.0.2", 47191).start()
    tor = WORK / "совместный.torrent"
    a.create_torrent(src / name, tor, [tr.url], comment="NordTorrent → qBittorrent")
    a.do("click", widget="createDialog/doneClose")
    a.wait_state(name, "Раздаётся")
    q = QBittorrent("127.0.0.20", 47192, 47193)
    print(f"1. NordTorrent отдаёт, qBittorrent {q.version} принимает")
    q.post("/torrents/add", {"savepath": str(q.downloads)}, {"torrents": ("t.torrent", tor.read_bytes())})
    a.wait("qBittorrent скачал", lambda: (lambda l: l and l[0]["progress"] == 1)(q.torrents()), 90)
    t = q.torrents()[0]
    check("qBittorrent принял наш .torrent: имя и хеш совпали", t["name"] == name and t["hash"] == a.task(name)["id"], t["hash"])
    a.wait("файлы на диске", lambda: tree_hashes(q.downloads / name) == original, 15)
    sent = a.wait("счётчик отданного", lambda: (lambda n: n if n > 11_000_000 else None)(a.task(name)["uploaded"]), 15)
    check("данные совпали по SHA-256", True, f"NordTorrent отдал {sent >> 10} КБ")

    print("2. qBittorrent отдаёт, NordTorrent принимает")
    a.quit()
    q.post("/torrents/setUploadLimit", {"hashes": t["hash"], "limit": 1_500_000})
    b = Client("Б", "127.0.0.3", 47194).start()
    b.add_torrent(tor)
    b.wait("подключение к qBittorrent", lambda: b.task(name)["downloaded"] > 0, 60)
    b.select(name)
    b.do("set", widget="detailsPanel", value=2)
    rows = b.wait("вкладка «Пиры»", lambda: b.do("get", widget="peersView")["rows"], 10)
    b.wait_state(name, "Раздаётся", 90)
    b.wait("файлы на диске", lambda: tree_hashes(b.downloads / name) == original, 15)
    who = rows[0]["cells"][1]
    check("NordTorrent скачал всё у qBittorrent, SHA-256 совпали", True, f"клиент на вкладке «Пиры»: {who}")

    print("3. Продолжение того, что скачал qBittorrent")
    q.quit()
    (q.downloads / name / "Снимки" / "ёлка.bin").unlink()
    c = Client("В", "127.0.0.4", 47195).start()
    c.add_torrent(tor, folder=q.downloads)
    c.wait_state(name, "Раздаётся", 60)
    got = c.task(name)["downloaded"]
    check("файлы другого клиента узнаны, докачан только недостающий", tree_hashes(q.downloads / name) == original and got < 4_000_000, f"скачано {got >> 10} КБ из {sum((src / name / f).stat().st_size for f in original) >> 10} КБ")
    b.quit()
    c.quit()
    check("все копии завершились штатно", True)
    print(f"Пройдено проверок: {len(results())}")


if __name__ == "__main__":
    main()
