"""Создание раздач: приватный режим, отмена, .torrent внутри своей же папки, скрытые файлы, один файл."""
from driver import *
from tracker import Tracker
from bt import make_torrent


def bdecode(b, i=0):
    """Разбор .torrent независимо от программы."""
    c = b[i:i + 1]
    if c == b"i":
        e = b.index(b"e", i)
        return int(b[i + 1:e]), e + 1
    if c in (b"l", b"d"):
        out, i = [], i + 1
        while b[i:i + 1] != b"e":
            v, i = bdecode(b, i)
            out.append(v)
        return (out if c == b"l" else dict(zip(out[::2], out[1::2]))), i + 1
    e = b.index(b":", i)
    n = int(b[i:e])
    return b[e + 1:e + 1 + n], e + 1 + n


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    folder = src / "Моя раздача"
    make_content(folder, {"один.bin": 1_000_000, "папка/два.bin": 800_000}, 51)
    (folder / "скрытый.ini").write_bytes(b"hidden data")
    hide(folder / "скрытый.ini")
    make_content(src, {"Один файл.bin": 1_500_000, "Для отмены.bin": 900_000_000}, 52)
    a = Client("А", "127.0.0.2", 47141).start()

    print("1. Приватный режим")
    a.do("action", name="actCreate")
    a.wait_window("createDialog")
    a.do("set", widget="createDialog/createSource", value=str(folder))
    a.do("set", widget="createDialog/createPrivate", value=True)
    a.wait("список готов", lambda: "Войдёт" in a.text("createDialog/createSummary"))
    check("без трекера приватную раздачу создать нельзя", not a.do("get", widget="createDialog/createOk")["enabled"], a.text("createDialog/createTrackerHint"))
    rows = a.do("get", widget="createDialog/createList")["rows"]
    hidden = [r["cells"] for r in rows if r["cells"][0] == "скрытый.ini"]
    check("про скрытый файл сказано прямо", hidden and "не входит" in hidden[0][2], str(hidden))
    a.do("set", widget="createDialog/createTrackers", value=tr.url)
    out = folder / "Моя раздача.torrent"  # намеренно внутри самой раздаваемой папки
    a.do("set", widget="createDialog/createOutput", value=str(out))
    a.do("set", widget="createDialog/createHidden", value=True)
    a.wait("кнопка «Создать»", lambda: a.do("get", widget="createDialog/createOk")["enabled"], 15)
    a.do("click", widget="createDialog/createOk")
    a.wait("раздача создана", lambda: a.do("get", widget="createDialog/doneText")["visible"], 30)
    check("у приватной раздачи magnet не предлагается", not a.do("get", widget="createDialog/doneMagnet")["visible"])
    info = bdecode(out.read_bytes())[0]
    names = sorted("/".join(p.decode() for p in f[b"path"]) for f in info[b"info"][b"files"])
    check("формат v1, признак приватности записан", info[b"info"][b"private"] == 1 and b"pieces" in info[b"info"] and b"meta version" not in info[b"info"])
    check("скрытый файл вошёл по желанию, сам .torrent — нет", names == ["один.bin", "папка/два.bin", "скрытый.ini"], ", ".join(names))
    a.do("click", widget="createDialog/doneClose")
    t = a.wait_state("Моя раздача", "Раздаётся")
    check("раздача начата с исходных файлов", t["downloaded"] == 0 and t["private"] and pathlib.Path(t["folder"]) == src)
    a.select("Моя раздача")
    a.do("set", widget="detailsPanel", value=3)
    rows = a.wait("трекеры", lambda: (lambda r: r if len(r) == 4 else None)(a.do("get", widget="trackersView")["rows"]))
    check("DHT, обмен пирами и локальный поиск для неё отключены", all(r["cells"][1] == "отключено" for r in rows[:3]), rows[0]["cells"][6])
    check("команда magnet недоступна", not next(x for x in a.do("actions")["actions"] if x["name"] == "actCopyMagnet")["enabled"])
    check("идентификатор совпал с независимым расчётом", len(t["id"]) == 40 and make_torrent_id(info) == t["id"], t["id"])
    paths = [folder.joinpath(*(p.decode() for p in f[b"path"])) for f in info[b"info"][b"files"]]
    check("хеши всех частей совпали с независимым расчётом", pieces_of(paths, info[b"info"][b"piece length"]) == info[b"info"][b"pieces"], f"частей: {len(info[b'info'][b'pieces']) // 20}")

    print("2. Отмена хеширования")
    a.do("action", name="actCreate")
    a.wait_window("createDialog")
    a.do("set", widget="createDialog/createSource", value=str(src / "Для отмены.bin"))
    out2 = WORK / "Для отмены.torrent"
    a.do("set", widget="createDialog/createOutput", value=str(out2))
    a.wait("кнопка «Создать»", lambda: a.do("get", widget="createDialog/createOk")["enabled"], 15)
    a.do("click", widget="createDialog/createOk")
    seen = a.wait("ход хеширования", lambda: (lambda g: g["text"] if g["visible"] and g["text"] else None)(a.do("get", widget="createDialog/createProgressText")), 10, 0.02)
    t0 = time.time()
    a.do("state")
    check("окно отвечает во время хеширования", time.time() - t0 < 0.3, seen)
    a.do("click", widget="createDialog/createCancel")
    a.wait("отмена принята", lambda: a.do("get", widget="createDialog/createOk")["enabled"], 10)
    for pause in (0, 0.01, 0.03, 0.05, 0.08):  # отмена в разные мгновения
        a.do("click", widget="createDialog/createOk")
        time.sleep(pause)
        a.do("click", widget="createDialog/createCancel")
        a.wait("отмена принята", lambda: a.do("get", widget="createDialog/createOk")["enabled"], 10)
    check("после отмены не осталось ни файла, ни задачи", not out2.exists() and len(a.tasks()) == 1 and not list(WORK.glob("Для отмены.torrent*")))
    a.do("click", widget="createDialog/createCancel")
    a.wait_no_window("createDialog")

    t0 = time.time()
    a.create_torrent(src / "Для отмены.bin", out2, start=False)
    took = time.time() - t0
    a.do("click", widget="createDialog/doneClose")
    info = bdecode(out2.read_bytes())[0]
    check("большой файл: хеши совпали с независимым расчётом", pieces_of([src / "Для отмены.bin"], info[b"info"][b"piece length"]) == info[b"info"][b"pieces"], f"900 МБ за {took:.1f} с")
    a.command("actRemove", "Для отмены.bin")

    print("3. Один файл без трекера и автозапуска")
    out3 = WORK / "Один файл.torrent"
    a.create_torrent(src / "Один файл.bin", out3, start=False)
    check("magnet предлагается", a.do("get", widget="createDialog/doneMagnet")["visible"])
    a.do("click", widget="createDialog/doneClose")
    t = a.wait("задача", lambda: a.task("Один файл.bin"))
    a.wait("данные узнаны", lambda: a.task("Один файл.bin")["complete"], 15)
    check("без автозапуска раздача добавлена остановленной", a.task("Один файл.bin")["state"] == "Завершён")
    info = bdecode(out3.read_bytes())[0]
    check("раздача одного файла без лишней папки", info[b"info"][b"length"] == 1_500_000 and info[b"info"][b"name"].decode() == "Один файл.bin")

    print("4. Изменение файла во время раздачи видно при проверке")
    with open(src / "Один файл.bin", "r+b") as f:
        f.seek(700_000)
        f.write(b"\xff" * 10)
    a.command("actRecheck", "Один файл.bin")
    t = a.wait("изменение замечено", lambda: (lambda t: t if not t["complete"] and t["progress"] > 0.5 else None)(a.task("Один файл.bin")), 20)
    check("изменённые исходные данные не выдаются за целые", t["progress"] < 1, f"цело {t['progress']:.1%}")
    a.quit()
    check("программа завершилась штатно", True)
    print(f"Пройдено проверок: {len(results())}")


def make_torrent_id(meta):
    from tracker import bencode
    return hashlib.sha1(bencode(_plain(meta[b"info"]))).hexdigest()


def pieces_of(files, size):
    """SHA-1 каждой части, посчитанные без участия программы."""
    out, buf = [], b""
    for f in files:
        with open(f, "rb") as h:
            while chunk := h.read(8 << 20):
                buf += chunk
                while len(buf) >= size:
                    out.append(hashlib.sha1(buf[:size]).digest())
                    buf = buf[size:]
    if buf:
        out.append(hashlib.sha1(buf).digest())
    return b"".join(out)


def _plain(v):
    """Ключи словарей — строки: так их ждёт bencode()."""
    if isinstance(v, dict):
        return {k.decode(): _plain(x) for k, x in v.items()}
    if isinstance(v, list):
        return [_plain(x) for x in v]
    return v


if __name__ == "__main__":
    main()
