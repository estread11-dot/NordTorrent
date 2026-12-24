"""Встроенный плеер: фильм идёт во время загрузки, перемотка, нехватка данных, дорожки, серии, форматы."""
import socket

from driver import *
from tracker import Tracker
from bt import make_torrent
from test_vpn import sockets

MEDIA = pathlib.Path(os.environ.get("NORD_TEST_MEDIA", ROOT / "tests" / "media"))
MAKER = pathlib.Path(os.environ.get("NORD_VIDEO_MAKER", ROOT / "build" / "bin" / "make_video.exe"))
FPS = 25


def video(name, seconds, *options):
    """Ролик с номером кадра в картинке. Готовые не пересобираются."""
    p = MEDIA / name
    if not p.exists():
        MEDIA.mkdir(parents=True, exist_ok=True)
        r = subprocess.run([str(MAKER), str(p), str(seconds), *map(str, options)], capture_output=True, text=True, encoding="utf-8")
        if r.returncode:
            if p.exists():
                p.unlink()
            raise Failure(f"ролик {name} не сделан: {r.stderr}")
    return p


def player(c, **kw):
    return c.do("player", **kw)


def status(c):
    return c.text("playerWindow/playerStatus") or ""


def shown(c):
    """Какая секунда фильма видна на экране."""
    return player(c, code=True).get("code", -FPS) / FPS


def playing(c, after=-1, timeout=60):
    """Ждёт, пока картинка пойдёт, и возвращает состояние плеера."""
    def moving():
        p = player(c)
        if p["phase"] == "failed":
            raise Failure("плеер сообщил об ошибке: " + (c.text("playerWindow/playerMessage") or ""))
        return p if p["phase"] == "ready" and not p["buffering"] and p["position"] / 1000 > after else None
    try:
        return c.wait("картинка пошла", moving, timeout, 0.1)
    except Failure as e:
        raise Failure(f"{player(c)} | {status(c)} | {c.text('playerWindow/playerMessage')} | {str(e)[:300]}") from None


def arrived(c, second, timeout=40):
    """Ждёт, пока на экране окажется это место фильма, и возвращает, какой кадр виден."""
    def there():
        p = player(c, code=True)
        s = p.get("code", -FPS) / FPS
        return s if p["phase"] == "ready" and s >= second and abs(s - p["position"] / 1000) < 0.6 else None
    return c.wait(f"кадр с {second:.0f}-й секунды", there, timeout, 0.1)


def watch(c, task, file=-1):
    c.do("watch", id=c.task(task)["id"], file=file)
    c.wait_window("playerWindow")


def seek(c, share):
    c.do("click", widget="playerWindow/playerSeek", at=share)
    time.sleep(0.15)


def close(c):
    c.do("close", widget="playerWindow")
    c.wait_no_window("playerWindow", 10)


def menu(c, button, choose=None):
    c.do("click", widget=f"playerWindow/{button}")
    c.wait("меню плеера", lambda: c.ask("menu").get("ok"), 5)
    return c.do("menu", **({"choose": choose} if choose else {"close": True}))["items"]


def decoys(a, b, tr, src):
    spy = socket.create_server(("127.0.0.9", 0))
    spy.setblocking(False)
    port = spy.getsockname()[1]
    rtp = 47980  # этот порт плеер открыл бы у нас, поэтому сами его не занимаем
    kinds = {"поток RTP": f"v=0\r\no=- 0 0 IN IP4 127.0.0.9\r\ns=film\r\nc=IN IP4 127.0.0.9\r\nt=0 0\r\nm=video {rtp} RTP/AVP 96\r\na=rtpmap:96 H264/90000\r\n",
             "список HLS": f"#EXTM3U\n#EXT-X-VERSION:3\n#EXT-X-TARGETDURATION:10\n#EXTINF:10,\nhttp://127.0.0.9:{port}/1.ts\n#EXT-X-ENDLIST\n",
             "список склейки": f"ffconcat version 1.0\nfile http://127.0.0.9:{port}/1.ts\nduration 10\n"}
    for title, text in kinds.items():
        name = f"Обманка, {title}.mp4"
        (src / name).write_bytes(text.encode().ljust(40_000, b"\n"))
        make_torrent(src / name, WORK / f"{name}.torrent", [tr.url], piece=16384)
        a.add_torrent(WORK / f"{name}.torrent", folder=src)
        b.add_torrent(WORK / f"{name}.torrent")
        b.wait("обманка загружена", lambda: b.task(name)["complete"], 30)
        before, traces, t0 = sockets(b.proc.pid), set(), time.time()
        watch(b, name)
        while time.time() - t0 < 4:
            traces |= {f"открыл {x}" for x in sockets(b.proc.pid) - before}
            try:
                spy.accept()[0].close()
                traces.add("обратился к чужому адресу")
            except BlockingIOError:
                pass
        p = player(b)
        check(f"{title}: плеер никуда не обратился", not traces and p["phase"] == "failed", "; ".join(sorted(traces)) or b.text("playerWindow/playerMessage") or p["phase"])
    spy.close()


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    film = src / "Фильм"
    film.mkdir(parents=True)
    shutil.copy(video("film.mkv", 60, "--rate", 1500, "--audio", "rus,eng", "--subs", "rus"), film / "Фильм.mkv")
    lines = "".join(f"{i + 1}\r\n00:00:{i * 5:02d},000 --> 00:00:{i * 5 + 4:02d},500\r\n<i>Реплика №{i}</i>\r\n\r\n" for i in range(12))
    (film / "Фильм.rus.srt").write_bytes(lines.encode("cp1251"))
    shutil.copy(video("film.mp4", 60, "--rate", 1500, "--audio", "rus"), src / "Кино.mp4")
    series = src / "Сериал"
    series.mkdir()
    for i in (1, 2, 10):
        shutil.copy(video("short.avi", 7, "--rate", 900, "--audio", "rus"), series / f"Серия {i}.avi")
    (series / "Серия 1 sample.avi").write_bytes(b"x" * 1000)
    (src / "Испорченный.mkv").write_bytes(os.urandom(700_000))
    tor = {}
    for n in ("Фильм", "Кино.mp4", "Сериал", "Испорченный.mkv"):
        tor[n] = WORK / f"{pathlib.Path(n).stem}.torrent"
        make_torrent(src / n, tor[n], [tr.url], piece=65536)
    a = Client("А", "127.0.0.2", 47231, maxActive=0, maxActiveDownloads=0, upLimit=450 * 1024).start()
    for n in tor:
        a.add_torrent(tor[n], folder=src)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == 4 and all(t["state"] == "Раздаётся" for t in a.tasks()))

    print("1. Фильм начинается, пока загружается")
    b = Client("Б", "127.0.0.3", 47232).start()
    b.add_torrent(tor["Фильм"])
    b.select("Фильм")
    b.wait("кнопка «Смотреть»", lambda: any(x["name"] == "actWatch" and x["enabled"] for x in b.do("actions")["actions"]), 5)
    t0 = time.time()
    b.command("actWatch", "Фильм")
    b.wait_window("playerWindow")
    p = playing(b, 1)
    t = b.task("Фильм")
    check("картинка пошла, когда загружена лишь часть фильма", not t["complete"] and t["progress"] < 0.6, f"через {time.time() - t0:.1f} с, загружено {t['progress']:.0%}")
    x0, t0 = player(b)["position"], time.time()
    time.sleep(4)
    p = player(b, code=True)
    went, real = (p["position"] - x0) / 1000, time.time() - t0
    check("фильм идёт с обычной скоростью", abs(went - real) < 0.7, f"за {real:.1f} с прошло {went:.1f} с фильма")
    check("на экране именно то место, что показывают часы", abs(p["code"] / FPS - p["position"] / 1000) < 0.5, f"кадр {p['code'] / FPS:.1f} с, часы {p['position'] / 1000:.1f} с")
    check("видно, сколько загружено", status(b).startswith("Загружено "), status(b))

    print("2. Перемотка")
    ready = list(b.do("streams")["states"].values())[-1]["ready"]
    check("конец фильма ещё не загружен", not any(x <= t["size"] * 0.72 < y for x, y in ready))
    t0 = time.time()
    seek(b, 0.72)
    s = arrived(b, 43)
    check("перемотка туда, где ещё ничего нет", s < 46 and not b.task("Фильм")["complete"], f"кадр {s:.1f} с, ждали {time.time() - t0:.1f} с")
    t0 = time.time()
    seek(b, 0.05)
    b.wait("начало фильма", lambda: shown(b) < 8, 20, 0.05)
    took = time.time() - t0
    check("назад, к уже загруженному, — сразу", took < 2 and 2.5 < arrived(b, 2.5) < 8, f"{took:.1f} с")
    b.do("key", widget="playerWindow", key="Right")
    s = arrived(b, 12.5)
    check("стрелка — на десять секунд вперёд", s < 20, f"кадр {s:.1f} с")
    b.do("key", widget="playerWindow", key="Space")
    time.sleep(0.5)
    x = player(b)["position"]
    time.sleep(1.2)
    check("пробел останавливает фильм", player(b)["position"] == x and not player(b)["wantsPlay"])
    b.do("key", widget="playerWindow", key="Space")
    arrived(b, x / 1000 + 0.5, 15)

    print("3. Звук и субтитры")
    names = [i["text"] for i in menu(b, "playerAudio")]
    check("звуковые дорожки названы по-русски", names == ["Русский — Дубляж", "Английский — Original"], " | ".join(names))
    menu(b, "playerAudio", names[1])
    b.wait("дорожка сменилась", lambda: [i["checked"] for i in menu(b, "playerAudio")] == [False, True], 10)
    playing(b, player(b)["position"] / 1000 + 0.3, 15)
    check("дорожка переключается на ходу", True)
    names = [i["text"] for i in menu(b, "playerSubtitles")]
    check("видны и вшитые субтитры, и файл из торрента", names[:3] == ["Без субтитров", "Русский", "Фильм.rus.srt"], " | ".join(names))
    menu(b, "playerSubtitles", "Русский")
    seek(b, 0.2)
    got = b.wait("вшитая реплика", lambda: player(b)["subtitle"] or None, 15, 0.05)
    second = player(b)["position"] / 1000
    check("вшитые субтитры идут вовремя", got.startswith("Строка ") and -0.4 <= second - int(got.split()[1]) < 2.6, f"«{got}» на {second:.1f} с")
    menu(b, "playerSubtitles", "Фильм.rus.srt")
    got = b.wait("реплика из файла", lambda: (lambda s: s if s.startswith("Реплика") else None)(player(b)["subtitle"]), 20, 0.05)
    second = player(b)["position"] / 1000
    check("файл в старой кодировке прочитан, разметка убрана", got == f"Реплика №{int(second // 5)}", f"«{got}» на {second:.1f} с")

    print("4. Во весь экран")
    before = player(b)["rect"]
    b.do("key", widget="playerWindow", key="F")
    b.wait("во весь экран", lambda: player(b)["full"], 5)
    time.sleep(0.6)
    wide = player(b)["rect"]
    check("фильм занял весь экран и не остановился", wide[2] > before[2] and playing(b, player(b)["position"] / 1000 + 0.3, 10)["full"], f"{wide[2]}×{wide[3]}")
    b.wait("панель спряталась", lambda: not b.do("get", widget="playerBar")["visible"], 10)
    b.do("key", widget="playerWindow", key="Escape")
    b.wait("обратно", lambda: not player(b)["full"], 5)
    time.sleep(0.5)
    check("после Esc окно прежнего размера, панель на месте", player(b)["rect"] == before and b.do("get", widget="playerWindow/playerBar")["visible"])

    print("5. Продолжение с того же места")
    b.wait("фильм загружен", lambda: b.task("Фильм")["complete"], 60)
    seek(b, 0.5)
    arrived(b, 31)
    seek(b, 0.96)
    b.wait("конец фильма", lambda: player(b)["phase"] == "ended", 20)
    check("после перемоток фильм заканчивается как положено", b.text("playerWindow/playerMessage") == "Просмотр закончен.")
    seek(b, 0.5)
    arrived(b, 31)
    left = player(b)["position"] / 1000
    close(b)
    check("закрытие плеера не мешает торренту", b.wait_state("Фильм", "Раздаётся", 10)["complete"])
    watch(b, "Фильм")
    arrived(b, left - 2, 15)
    p = player(b)
    check("открывается там, где остановились", abs(p["position"] / 1000 - left) < 2.5, f"остановились на {left:.1f} с, продолжили с {p['position'] / 1000:.1f} с")
    names = [i["checked"] for i in menu(b, "playerAudio")]
    check("выбранный язык запомнен", names == [False, True])
    close(b)

    print("6. Загрузка медленнее фильма")
    for c, v in ((a, 110),):
        c.do("click", widget="upBadge", right=True)
        c.wait("меню скорости", lambda: c.ask("menu").get("ok"))
        c.do("menu", choose="100 КБ/с")
    b.add_torrent(tor["Кино.mp4"])
    t0 = time.time()
    watch(b, "Кино.mp4")
    b.wait("плеер честно ждёт", lambda: "Загружаем начало" in (b.text("playerWindow/playerMessage") or "") or "Буферизация" in status(b), 20)
    check("видно, чего он ждёт", True, b.text("playerWindow/playerMessage"))
    a.do("click", widget="upBadge", right=True)
    a.wait("меню скорости", lambda: a.ask("menu").get("ok"))
    a.do("menu", choose="Неограничено")
    a.do("click", widget="upBadge", right=True)
    a.wait("меню скорости", lambda: a.ask("menu").get("ok"))
    a.do("menu", choose="250 КБ/с")
    playing(b, 0.5, 60)
    check("MP4 с оглавлением в конце файла пошёл до конца загрузки", not b.task("Кино.mp4")["complete"], f"загружено {b.task('Кино.mp4')['progress']:.0%}")
    a.do("click", widget="upBadge", right=True)
    a.wait("меню скорости", lambda: a.ask("menu").get("ok"))
    a.do("menu", choose="100 КБ/с")
    text = b.wait("данных не хватило", lambda: status(b) if player(b)["buffering"] else None, 60)
    at = player(b)["position"]
    time.sleep(1.5)
    check("при нехватке данных фильм ждёт, а не рвётся", player(b)["position"] == at and player(b)["wantsPlay"], text)
    a.do("click", widget="upBadge", right=True)
    a.wait("меню скорости", lambda: a.ask("menu").get("ok"))
    a.do("menu", choose="Неограничено")
    s = arrived(b, at / 1000 + 1, 60)
    check("данные пришли — фильм продолжился сам", s < at / 1000 + 5, f"ждали на {at / 1000:.1f} с, теперь кадр {s:.1f} с")
    close(b)

    print("7. Закрыть, не дождавшись данных")
    a.command("actStop", "Сериал")
    b.add_torrent(tor["Сериал"])
    watch(b, "Сериал")
    time.sleep(2)
    t0 = time.time()
    close(b)
    b.state()
    check("окно закрывается сразу", time.time() - t0 < 2, f"{time.time() - t0:.1f} с")
    a.command("actStart", "Сериал")

    print("8. Серии")
    watch(b, "Сериал")
    playing(b, 0.5, 40)
    names = [i["text"].split("\t")[0] for i in menu(b, "playerFiles")]
    check("серии по порядку, рекламный отрывок пропущен", names == ["Серия 1.avi", "Серия 2.avi", "Серия 10.avi"], " | ".join(names))
    titles = ["Серия 1.avi"]
    b.wait("вторая серия включилась сама", lambda: player(b)["title"].startswith("Серия 2.avi") and player(b)["phase"] == "ready", 30)
    b.do("click", widget="playerWindow/playerNext")
    b.wait("кнопка «Следующий файл»", lambda: player(b)["title"].startswith("Серия 10.avi") and player(b)["phase"] == "ready", 15)
    check("следующая серия включается сама и кнопкой", True)
    b.wait("конец сериала", lambda: player(b)["phase"] == "ended", 30)
    check("в конце плеер останавливается", b.text("playerWindow/playerMessage") == "Просмотр закончен." and b.text("playerWindow/playerAgain") == "Смотреть ещё раз")
    b.do("click", widget="playerWindow/playerAgain")
    playing(b, 0.5, 15)
    check("«Смотреть ещё раз» работает", shown(b) < 5)
    b.do("key", widget="playerWindow", key="Space")
    time.sleep(0.4)
    menu(b, "playerFiles", next(i["text"] for i in menu(b, "playerFiles") if i["text"].startswith("Серия 10.avi")))
    b.wait("продолжение", lambda: player(b)["wantsPlay"], 5)
    playing(b, player(b)["position"] / 1000 + 0.3, 10)
    check("выбор той же серии в списке снимает её с паузы", True)

    print("9. Испорченный файл и файл из списка")
    b.add_torrent(tor["Испорченный.mkv"])
    b.wait("файл загружен", lambda: b.task("Испорченный.mkv")["complete"], 30)
    watch(b, "Испорченный.mkv")
    b.wait("ошибка показана", lambda: player(b)["phase"] == "failed", 30)
    check("непонятный файл — понятное сообщение", b.text("playerWindow/playerMessage").startswith("Не удалось разобрать этот файл") and b.do("get", widget="playerWindow/playerElsewhere")["visible"])
    b.select("Сериал")
    b.do("set", widget="detailsPanel", value=0)
    time.sleep(0.8)
    b.do("row", widget="detailsPanel/detailsFiles", value=0, child=1)
    b.do("click", widget="detailsPanel/detailsFiles", right=True)
    b.wait("меню файла", lambda: b.ask("menu").get("ok"))
    items = [i["text"] for i in b.do("menu", choose="Смотреть")["items"]]
    b.wait("выбранная серия", lambda: player(b)["title"].startswith("Серия 2.avi") and player(b)["phase"] == "ready", 15)
    check("из списка файлов включается выбранная серия", items[:2] == ["Смотреть", "Открыть"])

    print("10. Обманки: под видом фильма — список, который велит обратиться к чужому адресу")
    decoys(a, b, tr, src)

    print("11. Субтитры в файле, который не выбран для загрузки")
    close(b)
    extra = src / "С титрами"
    extra.mkdir()
    shutil.copy(film / "Фильм.mkv", extra / "Фильм.mkv")
    late = "".join(f"{i}\r\n02:{i // 60:02d}:{i % 60:02d},000 --> 02:{i // 60:02d}:{i % 60:02d},900\r\nПосле конца фильма {i}\r\n\r\n" for i in range(3000))
    (extra / "Фильм.rus.srt").write_bytes(lines.encode("cp1251") + late.encode("cp1251"))  # больше одной части торрента
    (extra / "Фильм.пусто.srt").write_bytes(b"no subtitles here\n" * 5)
    make_torrent(extra, WORK / "С титрами.torrent", [tr.url], piece=32768)
    a.add_torrent(WORK / "С титрами.torrent", folder=src)
    b.add_torrent(WORK / "С титрами.torrent", only=[["С титрами", "Фильм.mkv"]])
    b.wait("фильм загружен", lambda: b.task("С титрами")["complete"], 60)
    watch(b, "С титрами")
    playing(b, 0.5, 20)
    menu(b, "playerSubtitles", "Фильм.пусто.srt")
    said = b.wait("объяснение", lambda: (lambda s: s if "нет субтитров" in s else None)(status(b)), 20, 0.05)
    menu(b, "playerSubtitles", "Фильм.rus.srt")
    got = b.wait("реплика из файла", lambda: (lambda s: s if s.startswith("Реплика") else None)(player(b)["subtitle"]), 20, 0.05)
    b.wait("файл загружен вместе с торрентом", lambda: (b.downloads / "С титрами" / "Фильм.rus.srt").exists() and b.task("С титрами")["complete"], 20)
    check("выбранные в плеере субтитры загружаются сами", sha256(b.downloads / "С титрами" / "Фильм.rus.srt") == sha256(extra / "Фильм.rus.srt"), f"«{got}»; о пустом файле: «{said}»")
    close(b)
    b.wait("торрент вернулся к обычной жизни", lambda: not b.task("С титрами")["watching"] and b.task("С титрами")["state"] == "Раздаётся", 10)

    print("12. Форматы")
    samples = [("H.264", "h264.mp4", ["--codec", "h264_mf", "--size", "1280x720", "--rate", 4000, "--audio", "rus", "--front"]),
               ("H.265", "hevc.mp4", ["--codec", "hevc_mf", "--size", "1280x720", "--rate", 4000, "--audio", "rus"]),
               ("AV1", "av1.mp4", ["--codec", "av1_mf", "--size", "1280x720", "--rate", 4000, "--audio", "rus"]),
               ("музыка AAC", "music.m4a", ["--codec", "none", "--audio", "rus"])]
    for title, name, options in samples:
        try:
            path = video(name, 12, *options)
        except Failure as e:
            print(f"  – {title}: пропущено, этот компьютер не умеет записывать такие ролики ({e})")
            continue
        shutil.copy(path, src / name)
        make_torrent(src / name, WORK / f"{name}.torrent", [tr.url], piece=65536)
        a.add_torrent(WORK / f"{name}.torrent", folder=src)
        b.add_torrent(WORK / f"{name}.torrent")
        watch(b, name)
        b.wait(name, lambda: player(b)["title"].startswith(name), 10)
        p = playing(b, 1.5, 40)
        if title.startswith("музыка"):
            check(f"{title}: звучит, вместо картинки — название", p["duration"] > 11000 and b.do("get", widget="playerWindow/playerTitle")["visible"])
        else:
            s = arrived(b, 1.5)
            check(f"{title}: картинка верная", True, f"{player(b, code=True)['frameSize']}, кадр {s:.1f} с")

    close(b)
    for x in (a, b):
        x.quit()
    check("обе копии завершились штатно", not any((x.profile / "running.flag").exists() for x in (a, b)))
    tr.close()


if __name__ == "__main__":
    main()
    print(f"Пройдено проверок: {len(results())}")
