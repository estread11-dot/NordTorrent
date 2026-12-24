"""Собирает docs/TESTS.md из журналов последнего прогона (tests/logs и tests/sandbox-results)."""
import pathlib, re, sys
sys.stdout.reconfigure(encoding="utf-8")
ROOT = pathlib.Path(__file__).resolve().parents[1]
TITLES = {"test_transfer": "Обмен данными между изолированными профилями", "test_failures": "Сбои и перезапуски", "test_delete": "Удаление и перенос",
          "test_create": "Создание раздач", "test_queue": "Очередь, скорость, расписание, трекеры", "test_extras": "Папки, метки, DHT, прокси, окно",
          "test_tray": "Крестик и значок возле часов", "test_stream": "Просмотр во время загрузки", "test_player": "Встроенный плеер", "test_seek": "Плеер под нагрузкой", "test_antivirus": "Проверка антивирусом", "test_vpn": "Работа только через VPN",
          "test_interop": "Обмен с qBittorrent", "test_disk": "Нехватка места и отключение диска", "test_adapter": "VPN-замок на настоящей сетевой карте"}
out = ["# Проверки и их результаты", "",
       "Все сценарии управляют настоящей программой и передают настоящие данные: собственные тестовые файлы, локальный трекер, отдельные профили.",
       "Файлы сверяются по SHA-256. Публичные трекеры и чужие раздачи не использовались.", ""]


def lines(path):
    return path.read_text("utf-8", "replace").splitlines() if path.exists() else []


def section(title, text):
    rows = [re.sub(r"\s+\[\d+ с\]$", "", l) for l in text]
    # Адреса самого компьютера в отчёт не попадают: он лежит в открытой папке проекта.
    rows = [re.sub(r"было (?:[0-9a-f.:%]+, )+[0-9a-f.:%]+;", "было на всех адресах компьютера;", r) for r in rows]
    good = [r for r in rows if r.startswith("  ✓")]
    bad = [r for r in rows if r.startswith("  ✗")]
    if not good and not bad:
        return
    out.extend([f"### {title}: {len(good)} из {len(good) + len(bad)}", ""])
    for r in rows:
        if r.startswith("  ✓"):
            out.append("- " + r[4:].strip())
        elif r.startswith("  ✗"):
            out.append("- **не прошло:** " + r[4:].strip())
        elif re.match(r"\d+\. ", r):
            out.extend(["", f"**{r}**", ""])
    out.append("")


out.append("## На рабочем компьютере")
out.append("")
for name, title in TITLES.items():
    section(title, lines(ROOT / "tests" / "logs" / f"{name}.txt"))
# Итог проверки в чистой Windows пишется вручную: сценарий песочницы каждый раз стирает прежние журналы.
box = ROOT / "docs" / "TESTS-sandbox.md"
if box.exists():
    out.extend(box.read_text("utf-8").rstrip().splitlines())
(ROOT / "docs" / "TESTS.md").write_text("\n".join(out) + "\n", "utf-8")
print("готово")
