"""Просмотр во время загрузки: местный адрес, порядок загрузки, перемотка, защита адреса."""
import http.client, socket, threading, urllib.parse
from driver import *
from tracker import Tracker
from bt import make_torrent

FILM = "Фильм.mkv"
PIECE = 262144
SIZE = 60_000_000
SPEED = 2500  # КБ/с


class Reader:
    """Читает файл с местного адреса так, как это делает плеер."""

    def __init__(self, url, start=0, end=None, timeout=60):
        u = urllib.parse.urlsplit(url)
        self.c = http.client.HTTPConnection(u.hostname, u.port, timeout=timeout)
        span = f"bytes={start}-{'' if end is None else end - 1}"
        self.c.request("GET", u.path, headers={"Range": span})
        self.r = self.c.getresponse()

    def read(self, n):
        out = b""
        while len(out) < n:
            chunk = self.r.read(n - len(out))
            if not chunk:
                break
            out += chunk
        return out

    def close(self):
        self.c.close()


def ask(url, method="GET", headers=None, path=None, host=None):
    u = urllib.parse.urlsplit(url)
    c = http.client.HTTPConnection(u.hostname, u.port, timeout=10)
    c.putrequest(method, path or u.path, skip_host=host is not None)
    if host is not None:
        c.putheader("Host", host)
    for k, v in (headers or {}).items():
        c.putheader(k, v)
    c.endheaders()
    r = c.getresponse()
    body = r.read() if method != "HEAD" else b""
    c.close()
    return r.status, dict(r.getheaders()), body


def open_stream(c, task, file=0):
    token = c.do("openStream", id=c.task(task)["id"], file=file)["token"]
    got = c.wait("ответ на просьбу открыть просмотр", lambda: c.do("streams")["opened"].get(token), 15)
    return got


def stream(c, key):
    return c.do("streams")["states"].get(key) or {}


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src, {FILM: SIZE}, 71)
    make_content(src, {"Сериал/01.mkv": 9_000_000, "Сериал/02.mkv": 9_000_001, "Сериал/03.mkv": 8_999_999}, 72)
    make_content(src, {"Лишняя загрузка.bin": 30_000_000}, 73)
    data = (src / FILM).read_bytes()
    tor = {n: WORK / f"{pathlib.Path(n).stem}.torrent" for n in (FILM, "Сериал", "Лишняя загрузка.bin")}
    for n, t in tor.items():
        make_torrent(src / n, t, [tr.url], piece=PIECE if n != "Сериал" else 65536)
    a = Client("А", "127.0.0.2", 47211, maxActive=0, maxActiveDownloads=0, upLimit=SPEED * 1024).start()
    for n in tor:
        a.add_torrent(tor[n], folder=src)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == 3 and all(t["state"] == "Раздаётся" for t in a.tasks()))

    print("1. Фильм смотрят, пока он загружается")
    b = Client("Б", "127.0.0.3", 47212, maxActiveDownloads=1).start()
    b.add_torrent(tor["Лишняя загрузка.bin"])
    b.wait("первая загрузка идёт", lambda: b.task("Лишняя загрузка.bin")["down"] > 0)
    b.add_torrent(tor[FILM])
    b.wait_state(FILM, "В очереди")
    s = open_stream(b, FILM)
    check("адрес местный и со случайным ключом", s["url"].startswith("http://127.0.0.1:") and len(s["key"]) == 32 and not s["error"], s["url"].split(s["key"])[0] + "<ключ>/" + s["url"].rsplit("/", 1)[1])
    t = b.wait("загрузка началась вне очереди", lambda: (lambda t: t if t["state"] == "Загрузка" and t["down"] > 0 else None)(b.task(FILM)), 20)
    check("просмотр не ждёт очереди", True)
    b.command("actStop", "Лишняя загрузка.bin")

    r = Reader(s["url"])
    t0 = time.time()
    head = r.read(4_000_000)
    first = time.time() - t0
    t = b.task(FILM)
    check("начало фильма отдано до конца загрузки, байты совпали", head == data[:4_000_000] and not t["complete"], f"4 МБ за {first:.1f} с, загружено {t['progress']:.0%}")
    check("ответ понимает перемотку", r.r.status == 206 and r.r.getheader("Content-Range") == f"bytes 0-{SIZE - 1}/{SIZE}" and r.r.getheader("Content-Type") == "video/x-matroska")
    st = b.wait("начало загружено подряд", lambda: (lambda x: x if x.get("ready") and x["ready"][0][0] == 0 and x["ready"][0][1] > 4_000_000 else None)(stream(b, s["key"])))
    front = st["ready"][0][1]
    stray = [(x, y) for x, y in st["ready"][1:] if x > front + 20 * PIECE and x < SIZE - 10 * PIECE]
    check("загрузка идёт по порядку, а не вразброс", not stray, f"подряд {front / 1e6:.1f} МБ, в стороне {sum(y - x for x, y in stray)} байт")

    print("2. Перемотка в ещё не загруженное место")
    r.close()
    at = int(SIZE * 0.7) + 12345
    check("это место ещё не загружено", not any(x <= at < y for x, y in stream(b, s["key"])["ready"]))
    t0 = time.time()
    r = Reader(s["url"], at)
    part = r.read(1)
    first = time.time() - t0
    part += r.read(2_999_999)
    took = time.time() - t0
    have = b.task(FILM)["progress"]
    check("данные с нового места пришли раньше середины фильма", part == data[at:at + 3_000_000] and took < 12 and have < 0.7, f"первый байт через {first:.1f} с, 3 МБ за {took:.1f} с, загружено {have:.0%}")
    r.close()
    tail = Reader(s["url"], SIZE - 70_000)
    check("конец файла доступен сразу", tail.read(70_000) == data[-70_000:])
    tail.close()

    print("3. Чтение до конца и обычное завершение")
    r = Reader(s["url"], 0)
    check("файл целиком с местного адреса совпал с оригиналом", r.read(SIZE) == data, f"{SIZE} байт")
    r.close()
    b.wait("загрузка завершена", lambda: b.task(FILM)["complete"], 60)
    b.wait("файл на диске", lambda: sha256(b.downloads / FILM) == sha256(src / FILM), 20)
    check("на диске верный файл, лишнего не скачано", b.task(FILM)["downloaded"] < SIZE * 1.1, f"скачано {b.task(FILM)['downloaded'] / SIZE:.1%} от размера")

    print("4. Готовый и остановленный торрент")
    b.do("closeStream", key=s["key"])
    b.wait("адрес закрыт", lambda: ask(s["url"])[0] == 404, 10)
    check("после закрытия просмотра адрес не работает", True)
    b.command("actStop", FILM)
    b.wait_state(FILM, "Завершён")
    s = open_stream(b, FILM)
    r = Reader(s["url"], 1_000_000, 3_000_000)
    check("остановленный торрент смотрится и не запускается", r.read(2_000_000) == data[1_000_000:3_000_000] and b.task(FILM)["state"] == "Завершён")
    r.close()

    print("5. Защита адреса")
    u = urllib.parse.urlsplit(s["url"])
    check("HEAD и точный участок", ask(s["url"], "HEAD")[1]["Content-Length"] == str(SIZE) and ask(s["url"], headers={"Range": "bytes=10-19"})[2] == data[10:20]
          and ask(s["url"], headers={"Range": "bytes=-5"})[2] == data[-5:])
    check("участок вне файла отклонён", ask(s["url"], headers={"Range": f"bytes={SIZE}-"})[0] == 416)
    check("без верного ключа ничего не получить", ask(s["url"], path="/" + "0" * 32 + "/x")[0] == 404 and ask(s["url"], path="/")[0] == 404)
    check("страница из браузера не дотянется", ask(s["url"], headers={"Origin": "https://example.com"})[0] == 403 and ask(s["url"], host="example.com")[0] == 403)
    check("запись невозможна", ask(s["url"], "POST")[0] == 405)
    others = ({i[4][0] for i in socket.getaddrinfo(socket.gethostname(), None, socket.AF_INET)} | {"127.0.0.2"}) - {"127.0.0.1"}
    open_at = []
    for ip in others:
        with socket.socket() as k:
            k.settimeout(1.5)
            if k.connect_ex((ip, u.port)) == 0:
                open_at.append(ip)
    check("по сети адрес недоступен", not open_at, f"проверено адресов: {len(others)}")

    print("6. Серии: снятая галочка, порядок, удаление во время просмотра")
    b.add_torrent(tor["Сериал"], only=[["Сериал", "01.mkv"]], start=False)
    b.wait_state("Сериал", "Остановлен")
    s = open_stream(b, "Сериал", 1)
    r = Reader(s["url"])
    ep = (src / "Сериал/02.mkv").read_bytes()
    check("невыбранная серия выбирается и загружается", r.read(1_000_000) == ep[:1_000_000])
    r.close()
    b.select("Сериал")
    b.do("set", widget="detailsPanel", value=0)
    b.wait("галочка появилась", lambda: [x.get("check") for x in b.do("get", widget="detailsPanel/detailsFiles")["rows"][0]["children"]] == [2, 2, 0])
    check("в списке файлов она теперь отмечена", True)
    r = Reader(s["url"], 8_500_000)
    failed = []
    threading.Thread(target=lambda: failed.append(len(r.read(600_000))), daemon=True).start()
    b.command("actRemove", "Сериал")
    b.wait("просмотр закрыт", lambda: "closed" in stream(b, s["key"]), 10)
    check("удаление торрента закрывает просмотр с объяснением", stream(b, s["key"])["closed"] == "Торрент удалён из списка.")
    b.wait("чтение оборвано", lambda: failed, 10)

    print("7. Две программы читают один файл")
    c = Client("Е", "127.0.0.7", 47217).start()
    c.add_torrent(tor[FILM])
    one, two = open_stream(c, FILM), open_stream(c, FILM)
    first = Reader(one["url"])
    first.read(1_000_000)
    waits = []
    for k in range(8):  # вторая просит место чуть впереди первой: их сроки приходятся на одни и те же части
        first_at = 1_000_000 + k * 2_000_000
        at = (first_at // PIECE + 3) * PIECE
        t0 = time.time()
        second = Reader(two["url"], at, timeout=25)
        got = []
        th = threading.Thread(target=lambda: got.append(second.read(100_000)), daemon=True)
        th.start()
        body = first.read(2_000_000)
        th.join(25)
        second.close()
        waits.append(time.time() - t0)
        if body != data[first_at:first_at + 2_000_000] or got != [data[at:at + 100_000]]:
            break
    check("обе получают верные данные и не ждут друг друга вечно", len(waits) == 8 and max(waits) < 20, f"дольше всего {max(waits):.1f} с")
    first.close()
    for x in (one, two):
        c.do("closeStream", key=x["key"])
    c.wait("просмотр закончен", lambda: not c.task(FILM)["watching"], 10)

    print("8. Плеер закрыли раньше, чем он открылся")
    for _ in range(25):
        c.do("watch", id=c.task(FILM)["id"], file=0)
        c.do("close", widget="playerWindow") if c.ask("get", widget="playerWindow").get("ok") else None
    c.wait_no_window("playerWindow")
    time.sleep(1)
    check("торрент не остаётся «в просмотре»", not c.task(FILM)["watching"])

    print("9. Проверка файлов остановлена на полпути")
    c.command("actRemove", FILM)
    c.wait("убран", lambda: not c.tasks())
    c.add_torrent(tor[FILM], folder=src)
    c.wait_state(FILM, "Раздаётся")
    c.select(FILM)
    c.do("action", name="actRecheck")
    c.do("action", name="actStop")
    c.wait("остановлен", lambda: c.task(FILM)["mode"] == 2, 5)
    halted = c.task(FILM)["state"]
    s = c.wait("файл открылся", lambda: (lambda x: x if not x["error"] else time.sleep(0.4))(open_stream(c, FILM)), 30)
    r = Reader(s["url"], 5_000_000, 6_000_000)
    check("«Смотреть» доводит проверку до конца, торрент остаётся остановленным", r.read(1_000_000) == data[5_000_000:6_000_000] and c.task(FILM)["mode"] == 2, f"до этого: {halted}")
    r.close()
    c.quit()

    print("10. Расписание запрещает обмен")
    c.settings.update(planOn=True, planGrid="3" * 168)
    c.start()
    c.wait("список", lambda: c.task(FILM), 20)
    c.command("actStart", FILM)
    c.wait_state(FILM, "Ждёт по расписанию")
    s = open_stream(c, FILM)
    r = Reader(s["url"], 5_000_000, 6_000_000)
    check("готовый фильм смотрится, но раздача из-за этого не начинается", r.read(1_000_000) == data[5_000_000:6_000_000] and c.task(FILM)["state"] == "Ждёт по расписанию" and c.task(FILM)["watching"])
    r.close()
    c.quit()

    print("11. Перенос готового файла во время просмотра")
    done = WORK / "Готовое"
    c = Client("В", "127.0.0.4", 47213, moveDoneOn=True, moveDoneDir=str(done), moveDoneOnlyDefault=False).start()
    c.add_torrent(tor["Лишняя загрузка.bin"])
    s = open_stream(c, "Лишняя загрузка.bin")
    whole = (src / "Лишняя загрузка.bin").read_bytes()
    r = Reader(s["url"])
    got = r.read(5_000_000)
    c.wait("файл перенесён", lambda: c.task("Лишняя загрузка.bin")["folder"].endswith("Готовое"), 60)
    got += r.read(len(whole) - len(got))
    check("чтение продолжается из новой папки", got == whole and sha256(done / "Лишняя загрузка.bin") == sha256(src / "Лишняя загрузка.bin") and not (c.downloads / "Лишняя загрузка.bin").exists())
    r.close()

    print("12. Сторонний плеер")
    # Вместо плеера — curl из состава Windows: он честно прочитает фильм по адресу, который ему дали.
    curl = pathlib.Path(os.environ["SystemRoot"]) / "System32" / "curl.exe"
    played = WORK / "просмотрено.bin"
    (WORK / "_curlrc").write_text(f'output = "{played.as_posix()}"\n', "utf-8")
    d = Client("Г", "127.0.0.5", 47214, player=str(curl)).start(env={"CURL_HOME": str(WORK)})
    d.add_torrent(tor[FILM])
    d.do("watch", id=d.task(FILM)["id"])
    d.wait("плеер запущен", lambda: "открывается в программе curl" in d.state()["messageText"], 20)
    st = d.wait("плеер читает", lambda: next((x for x in d.do("streams")["states"].values() if x.get("readPos", 0) > 3_000_000), None), 30)
    t = d.task(FILM)
    check("фильм читается во время загрузки, встроенный плеер не открывается", not t["complete"] and not any(w["name"] == "playerWindow" for w in d.state()["windows"]), f"прочитано {st['readPos'] / 1e6:.0f} МБ, загружено {t['progress']:.0%}")
    d.wait("плеер дочитал до конца", lambda: played.stat().st_size == SIZE, 90)
    check("сторонний плеер получил весь фильм без ошибок", sha256(played) == sha256(src / FILM), "SHA-256 совпал")

    for x in (a, b, c, d):
        x.quit()
    check("все копии завершились штатно", not any((x.profile / "running.flag").exists() for x in (a, b, c, d)))
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
