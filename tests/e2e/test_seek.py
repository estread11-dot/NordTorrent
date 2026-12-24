"""Плеер под нагрузкой: фильмы открываются в случайный миг загрузки, перематываются по нескольку раз
подряд, закрываются и удаляются. Ни разу плеер не должен застрять.
Ошибка, которую ловит эта проверка, проявлялась примерно в одном случае из десяти."""
import random
from driver import *
from tracker import Tracker
from bt import make_torrent
from test_player import video

ROUNDS = int(os.environ.get("NORD_SEEK_ROUNDS", 24))


def main():
    clean_work()
    rnd = random.Random(int(os.environ.get("NORD_SEEK_SEED", 2026)))
    tr = Tracker()
    src = WORK / "исходники"
    src.mkdir()
    names = {"film.mkv": (60, "--rate", 1500, "--audio", "rus,eng", "--subs", "rus"), "film.mp4": (60, "--rate", 1500, "--audio", "rus"),
             "short.avi": (7, "--rate", 900, "--audio", "rus")}
    for n, options in names.items():
        shutil.copy(video(n, *options), src / n)
        make_torrent(src / n, WORK / f"{n}.torrent", [tr.url], piece=rnd.choice([32768, 65536, 262144]))
    a = Client("А", "127.0.0.2", 47291, upLimit=1500 * 1024, maxActive=0).start()
    for n in names:
        a.add_torrent(WORK / f"{n}.torrent", folder=src)
    b = Client("Б", "127.0.0.3", 47292).start()
    opened, seeks = [], []

    def shows(after):
        """Картинка идёт, и на ней то самое место, которое показывают часы."""
        p = b.ask("player", code=True)
        return p.get("phase") == "ready" and not p["buffering"] and p["position"] > after and abs(p.get("code", -99) * 40 - p["position"]) < 700

    for i in range(ROUNDS):
        n = rnd.choice(list(names))
        folder = WORK / f"загрузка-{i}"
        folder.mkdir()
        b.add_torrent(WORK / f"{n}.torrent", folder=folder)
        time.sleep(rnd.choice([0, 0, 0.1, 0.3, 0.8, 2]))
        b.do("watch", id=b.task(n)["id"])
        t0 = time.time()
        b.wait(f"картинка, попытка {i + 1}", lambda: shows(300), 40, 0.05)
        opened.append(time.time() - t0)
        for _ in range(rnd.choice([1, 2, 3])):
            total = b.do("player")["duration"]
            share = rnd.uniform(0.02, 0.85)
            b.do("click", widget="playerWindow/playerSeek", at=share)
            t0 = time.time()
            if rnd.random() < 0.4:  # передумал и тут же щёлкнул в другом месте
                time.sleep(rnd.uniform(0, 0.6))
                share = rnd.uniform(0.02, 0.85)
                b.do("click", widget="playerWindow/playerSeek", at=share)
            b.wait(f"перемотка, попытка {i + 1}", lambda: abs(b.do("player")["position"] - share * total) < 6000 and shows(0), 40, 0.05)
            seeks.append(time.time() - t0)
        if rnd.random() < 0.5:
            b.do("close", widget="playerWindow")
            b.wait_no_window("playerWindow", 10)
        b.command("actRemove", n)
        b.wait("торрент убран", lambda: not b.task(n), 10)
    check(f"открыто фильмов: {ROUNDS}, плеер ни разу не застрял", True, f"первая картинка в среднем через {sum(opened) / len(opened):.1f} с, самое долгое {max(opened):.1f} с")
    check(f"перемоток: {len(seeks)}, на экране всегда верное место", True, f"в среднем {sum(seeks) / len(seeks):.1f} с, самая долгая {max(seeks):.1f} с")
    for x in (a, b):
        x.quit()
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
