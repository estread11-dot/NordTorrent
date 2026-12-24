"""Очередь, пределы скорости, цель раздачи, расписание, лимит трафика, ошибки трекера."""
from driver import *
from tracker import Tracker
from bt import make_torrent

NAMES = ["Первый.bin", "Второй.bin", "Третий.bin", "Четвёртый.bin"]


def rate(client, seconds=10):
    """Настоящая средняя скорость приёма по счётчикам скачанного, КБ/с."""
    total = lambda: sum(t["downloaded"] for t in client.tasks())

    def tick():  # счётчики обновляются раз в секунду — меряем от обновления до обновления
        x = total()
        client.wait("обновление счётчика", lambda: total() != x, 10, 0.02)
        return total(), time.time()

    x0, t0 = tick()
    time.sleep(seconds)
    x1, t1 = tick()
    return (x1 - x0) / (t1 - t0) / 1024


def main():
    clean_work()
    tr = Tracker()
    src = WORK / "исходники"
    make_content(src, {n: 5_000_000 for n in NAMES[:3]}, 41)
    make_content(src, {NAMES[3]: 8_000_000}, 42)
    tor = {}
    for n in NAMES:
        tor[n] = WORK / f"{n}.torrent"
        make_torrent(src / n, tor[n], [tr.url], piece=32768)
    a = Client("А", "127.0.0.2", 47131, maxActive=0, maxActiveDownloads=0, upLimit=700 * 1024).start()
    for n in NAMES:
        a.add_torrent(tor[n], folder=src)
    a.wait("всё раздаётся", lambda: len(a.tasks()) == 4 and all(t["state"] == "Раздаётся" for t in a.tasks()))

    print("1. Очередь загрузок")
    b = Client("Б", "127.0.0.3", 47132, maxActiveDownloads=1, maxActive=8).start()
    for n in NAMES[:3]:
        b.add_torrent(tor[n])
    b.wait("первая качается", lambda: b.task(NAMES[0])["down"] > 0, 30)
    st = [b.task(n) for n in NAMES[:3]]
    check("одновременно работает одна загрузка, остальные ждут", [t["state"] for t in st[1:]] == ["В очереди"] * 2 and [t["queue"] for t in st] == [1, 2, 3], st[1]["reason"])
    check("названа причина ожидания", "предел одновременных загрузок (1)" in st[1]["reason"])
    b.command("actTop", NAMES[2])
    b.wait("третья стала первой", lambda: b.task(NAMES[2])["queue"] == 1 and b.task(NAMES[2])["state"] == "Загрузка" and b.task(NAMES[0])["state"] == "В очереди")
    check("перестановка в очереди меняет, что качается", True)
    b.command("actPause", NAMES[2])
    b.wait_state(NAMES[2], "Приостановлен")
    time.sleep(1.5)
    check("пауза сохраняет место: остальные ждут", all(b.task(n)["state"] == "В очереди" for n in NAMES[:2]))
    b.command("actStop", NAMES[2])
    b.wait("место освободилось", lambda: b.task(NAMES[0])["state"] == "Загрузка")
    check("остановка освобождает место следующей", b.task(NAMES[1])["state"] == "В очереди")
    b.command("actForce", NAMES[1])
    b.wait("принудительная работает", lambda: b.task(NAMES[1])["state"].startswith("[П] "))
    check("принудительный запуск — вне очереди", b.task(NAMES[0])["state"] == "Загрузка")
    b.command("actStart", NAMES[2])
    b.wait("все три скачаны по очереди", lambda: all(b.task(n)["complete"] for n in NAMES[:3]), 60)
    check("следующая загрузка начинается сама", all(sha256(b.downloads / n) == sha256(src / n) for n in NAMES[:3]), "SHA-256 совпали")

    print("2. Ограничение скорости")
    b.do("click", widget="downBadge", right=True)
    b.wait("меню скорости", lambda: b.ask("menu").get("ok"))
    b.do("menu", choose="250 КБ/с")
    b.wait("лимит показан", lambda: "[250 КБ/с]" in b.state()["downText"])
    b.add_torrent(tor[NAMES[3]])
    b.wait("пошли данные", lambda: b.task(NAMES[3])["down"] > 100 * 1024, 20)
    time.sleep(2)
    r = rate(b)
    check("общий предел приёма соблюдается", 180 < r < 290, f"{r:.0f} КБ/с при пределе 250")
    b.select(NAMES[3])
    b.do("action", name="actLimits")
    b.wait_window("limitsDialog")
    b.do("set", widget="limitsDialog/limitDown", value=100)
    b.do("click", widget="limitsDialog/limitsOk")
    b.wait("предел торрента", lambda: b.task(NAMES[3])["downLimit"] == 100 * 1024)
    time.sleep(3)
    r = rate(b)
    check("предел отдельного торрента соблюдается", 72 < r < 110, f"{r:.0f} КБ/с при пределе 100")
    check("медленная загрузка не вызывает ложных предупреждений", b.state()["infoText"] == "" and b.task(NAMES[3])["state"] == "Загрузка")
    b.quit()

    print("3. Расписание")
    grid = lambda mode: str(mode) * 168
    c = Client("В", "127.0.0.4", 47133, planOn=True, planGrid=grid(3)).start()
    c.add_torrent(tor[NAMES[0]])
    t = c.wait_state(NAMES[0], "Ждёт по расписанию")
    check("в час «Стоп» ничего не качается", t["downloaded"] == 0 and "остановлен" in t["reason"] and c.wait("строка состояния", lambda: c.state()["messageText"] == t["reason"], 5), t["reason"])
    c.command("actForce", NAMES[0])
    c.wait("принудительно качается", lambda: c.task(NAMES[0])["downloaded"] > 0, 30)
    check("принудительный запуск расписанию не подчиняется", True)
    c.quit()
    c.settings.update(planGrid=grid(1), planDownLimit=120 * 1024)
    c.start()
    c.add_torrent(tor[NAMES[1]])
    c.wait("пошли данные", lambda: sum(t["down"] for t in c.tasks()) > 50 * 1024, 30)
    time.sleep(2)
    r = rate(c)
    check("в час «Ограничение» действует свой предел", 84 < r < 130 and "[120 КБ/с]" in c.state()["downText"], f"{r:.0f} КБ/с при пределе 120")
    c.quit()
    c.settings.update(planGrid=grid(0))
    c.start()
    c.wait("обе скачаны", lambda: len(c.tasks()) == 2 and all(t["complete"] for t in c.tasks()), 60)
    c.quit()
    c.settings.update(planGrid=grid(2))
    c.start()
    c.add_torrent(tor[NAMES[2]])
    c.wait_state(NAMES[2], "Ждёт по расписанию")
    check("в час «Только раздача» раздачи работают, загрузки ждут", c.wait_state(NAMES[1], "Раздаётся")["complete"])
    c.quit()

    print("4. Лимит трафика и работа пользователя")
    d = Client("Г", "127.0.0.5", 47134, trafficCapOn=True, trafficCapValue=2, trafficCapUnit=0, trafficCapDays=7).start()
    d.add_torrent(tor[NAMES[0]])
    t = d.wait_state(NAMES[0], "Лимит трафика", 60)
    time.sleep(2)
    got = d.task(NAMES[0])["downloaded"]
    check("обмен остановлен по достижении лимита", 1_500_000 < got < 3_800_000, f"скачано {got / 1e6:.1f} МБ при лимите 2 МБ; {t['reason']}")
    d.quit()
    d.start()
    d.wait_state(NAMES[0], "Лимит трафика")
    check("после перезапуска учёт сохранён", True)
    d.do("action", name="actSettings")
    d.wait_window("settingsDialog")
    d.do("row", widget="settingsTree", value=6)
    used = d.text("settingsDialog/setTraffic2")
    d.do("click", widget="settingsDialog/setTrafficReset")
    d.wait("вопрос", lambda: d.ask("box").get("ok"))
    d.do("box", press="Да")
    d.wait("обнулено", lambda: d.text("settingsDialog/setTraffic2") == "0 Б" or d.text("settingsDialog/setTraffic2") != used, 10)
    d.do("click", widget="settingsDialog/settingsCancel")
    d.wait("продолжилось", lambda: d.task(NAMES[0])["downloaded"] > got, 30)
    check("обнуление истории снимает остановку", True, f"было учтено {used}")
    d.quit()
    d.settings.update(trafficCapOn=False, stopOnActivity=True, activityIdleSec=10 ** 9)
    d.start()
    t = d.wait_state(NAMES[0], "Вы за компьютером")
    check("остановка при активности пользователя", "работаете" in t["reason"], t["reason"])
    d.quit()
    d.settings.update(activityIdleSec=0)
    d.start()
    d.wait_state(NAMES[0], "Раздаётся", 60)
    check("без активности обмен идёт", sha256(d.downloads / NAMES[0]) == sha256(src / NAMES[0]))
    d.quit()

    print("5. Цель раздачи")
    e = Client("Д", "127.0.0.6", 47135, maxActive=0).start()
    e.add_torrent(tor[NAMES[3]], folder=src)
    e.wait_state(NAMES[3], "Раздаётся")
    a.command("actStop", NAMES[3])
    e.command("actProperties", NAMES[3])
    e.wait_window("propertiesDialog")
    e.do("set", widget="propertiesDialog/propertiesOverride", value=True)
    e.do("set", widget="propertiesDialog/propertiesRatio", value=40)
    e.do("set", widget="propertiesDialog/propertiesUp", value=600)
    e.do("click", widget="propertiesDialog/propertiesOk")
    f = Client("Е", "127.0.0.7", 47136).start()
    f.add_torrent(tor[NAMES[3]])
    t = e.wait_state(NAMES[3], "Завершён", 60)
    check("раздача остановилась, достигнув 40 %", 0.39 < t["ratio"] < 0.75 and "цель достигнута" in t["reason"], f"соотношение {t['ratio']}; {t['reason']}")
    time.sleep(2)
    check("получатель ждёт и не теряет данные", not f.task(NAMES[3])["complete"])
    e.command("actStart", NAMES[3])
    f.wait_state(NAMES[3], "Раздаётся", 60)
    check("повторный запуск пользователем снимает цель", e.task(NAMES[3])["state"] == "Раздаётся" and sha256(f.downloads / NAMES[3]) == sha256(src / NAMES[3]))

    print("6. Ошибки трекера и секретный ключ")
    key = "0123456789abcdef0123456789abcdef"
    tr.failure = f"Неверный ключ passkey={key}"
    make_torrent(src / NAMES[0], WORK / "приватный.torrent", [tr.url + f"?passkey={key}"], private=True)
    f.add_torrent(WORK / "приватный.torrent")
    f.wait("ответ трекера", lambda: "Трекер не отвечает" in (f.task(NAMES[0]) or {}).get("reason", ""), 20)
    reason = f.task(NAMES[0])["reason"]
    f.select(NAMES[0])
    f.do("set", widget="detailsPanel", value=3)
    rows = f.wait("вкладка «Трекеры»", lambda: (lambda r: r if len(r) == 4 and r[3]["cells"][1].startswith("ошибка") else None)(f.do("get", widget="trackersView")["rows"]), 10)
    check("ошибка трекера показана словами", "Неверный ключ" in rows[3]["cells"][6], f"{rows[3]['cells'][1]}: {rows[3]['cells'][6]}")
    check("в приватном торренте DHT, обмен пирами и локальный поиск отключены", all(r["cells"][1] == "отключено" and "приватный" in r["cells"][6] for r in rows[:3]))
    f.do("set", widget="detailsPanel", value=6)
    journal = json.dumps(f.do("get", widget="logView")["rows"], ensure_ascii=False)
    f.quit()
    logs = "".join(p.read_text("utf-8") for p in (f.profile / "logs").glob("*"))
    check("секретный ключ не попал ни в журнал, ни в причину", key not in logs and key not in journal and key not in reason and "Неверный ключ" in logs)
    for x in (a, e):
        x.quit()
    check("все копии завершились штатно", True)
    print(f"Пройдено проверок: {len(results())}")


if __name__ == "__main__":
    main()
