"""Управление NordTorrentTest.exe: отдельные профили, отдельные процессы, настоящая передача данных."""
import atexit, ctypes, hashlib, json, os, pathlib, shutil, subprocess, sys, threading, time

ROOT = pathlib.Path(__file__).resolve().parents[2]
EXE = pathlib.Path(os.environ.get("NORD_TEST_EXE", ROOT / "build" / "bin" / "NordTorrentTest.exe"))
WORK = pathlib.Path(os.environ.get("NORD_TEST_WORK", ROOT / "tests" / "work"))
LOG = os.environ.get("NORD_TEST_STDERR")  # куда писать сообщения библиотек (вместе с QT_FORCE_STDERR_LOGGING=1)

sys.stdout.reconfigure(encoding="utf-8")
sys.stderr.reconfigure(encoding="utf-8")


class Failure(AssertionError):
    pass


# Окна проверок открываются на отдельном рабочем столе Windows, которого не видно, а сами проверки
# идут с пониженным приоритетом: за компьютером в это время работают.
os.environ.setdefault("NORD_TEST_DESKTOP", "NordTorrentTests")
LOW = 0x4000  # BELOW_NORMAL_PRIORITY_CLASS

_started = []
atexit.register(lambda: stop_all())
HANG = 60  # секунд без ответа — программа зависла
_asked = {}  # кто и когда получил вопрос, на который ещё не ответил


def _watch_for_hangs():
    """Зависшую программу закрывает, но сначала записывает, на чём стоят её потоки."""
    while True:
        time.sleep(2)
        for c, (since, cmd) in list(_asked.items()):
            if time.time() - since < HANG or c.proc.poll() is not None:
                continue
            report = WORK / f"зависла {c.name}.txt"
            tool = EXE.with_name("stacks.exe")
            if tool.exists():
                with open(report, "wb") as f:
                    subprocess.run([str(tool), str(c.proc.pid), str(EXE.parent)], stdout=f, stderr=subprocess.STDOUT, timeout=120)
            print(f"!!! {c.name} не отвечает на команду {cmd}, потоки записаны в {report}", flush=True)
            c.proc.kill()


threading.Thread(target=_watch_for_hangs, daemon=True).start()


class Client:
    """Один запущенный экземпляр программы с собственным профилем, адресом и портом."""

    def __init__(self, name, ip, port, **settings):
        self.name, self.ip, self.port = name, ip, port
        self.profile = WORK / f"profile-{name}"
        self.downloads = WORK / f"downloads-{name}"
        self.settings = dict(port=port, bindAddress=ip, upnp=False, natpmp=False, dht=False, lsd=False, pex=True,
                             downloadDirOn=True, downloadDir=str(self.downloads), checkAssociations=False, notifyOnComplete=False, preventSleep=False)
        self.settings.update(settings)
        self.proc = self.pipe = None
        self.runs = 0

    # --- запуск и остановка
    def start(self, args=(), env=None, fresh_settings=True, make_folder=True):
        self.profile.mkdir(parents=True, exist_ok=True)
        view = self.profile / "window.ini"
        if not view.exists():  # плеер молчит: рядом могут смотреть кино
            view.write_text("[player]\nmuted=true\n", "utf-8")
        if make_folder:
            self.downloads.mkdir(parents=True, exist_ok=True)
        path = self.profile / "settings.json"
        if fresh_settings:
            current = json.loads(path.read_text("utf-8")) if path.exists() else {}
            current.update(self.settings)
            path.write_text(json.dumps(current, ensure_ascii=False), "utf-8")
        self.runs += 1
        channel = f"nord-test-{os.getpid()}-{self.name}-{self.runs}"
        self.proc = subprocess.Popen([str(EXE), "--profile", str(self.profile), "--automation", channel, *map(str, args)],
                                     env={**os.environ, **(env or {})}, stderr=open(LOG, "ab") if LOG else None, creationflags=LOW)
        _started.append(self.proc)
        deadline = time.time() + 20
        while True:
            try:
                self.pipe = open(rf"\\.\pipe\{channel}", "r+b", buffering=0)
                break
            except OSError:
                if time.time() > deadline or self.proc.poll() is not None:
                    raise Failure(f"{self.name}: программа не запустилась, код {self.proc.poll()}")
                time.sleep(0.1)
        self.buffer = b""
        return self

    def ask(self, cmd, **kw):
        _asked[self] = (time.time(), cmd)
        try:
            self.pipe.write(json.dumps({"cmd": cmd, **kw}, ensure_ascii=False).encode("utf-8") + b"\n")
            while b"\n" not in self.buffer:
                chunk = self.pipe.read(65536)
                if not chunk:
                    raise Failure(f"{self.name}: связь потеряна на команде {cmd}")
                self.buffer += chunk
        finally:
            _asked.pop(self, None)
        line, self.buffer = self.buffer.split(b"\n", 1)
        return json.loads(line.decode("utf-8").replace("\u00a0", " "))  # неразрывные пробелы в подписях

    def do(self, cmd, **kw):
        r = self.ask(cmd, **kw)
        if not r.get("ok"):
            raise Failure(f"{self.name}: {cmd} {kw}: {r.get('error')}")
        return r

    def quit(self, timeout=40):
        self.do("action", name="actExit")
        self.pipe.close()
        code = self.proc.wait(timeout)
        if code != 0:
            raise Failure(f"{self.name}: код завершения {code}")

    def kill(self):
        """Аварийное завершение, как при сбое питания программы."""
        self.proc.kill()
        self.proc.wait(10)
        try:
            self.pipe.close()
        except OSError:
            pass

    # --- состояние
    def state(self):
        return self.do("state")

    def tasks(self):
        return self.state()["tasks"]

    def task(self, name_or_id):
        for t in self.tasks():
            if name_or_id in (t["name"], t["id"]):
                return t
        return None

    def text(self, widget):
        return self.do("get", widget=widget).get("text")

    def wait(self, what, condition, timeout=60, step=0.25):
        deadline = time.time() + timeout
        last = None
        while time.time() < deadline:
            if self.proc.poll() is not None:
                raise Failure(f"{self.name}: программа завершилась с кодом {self.proc.poll()} во время ожидания «{what}»")
            last = condition()
            if last:
                return last
            time.sleep(step)
        raise Failure(f"{self.name}: не дождались «{what}» за {timeout} с. Состояние: "
                      + json.dumps(self.state(), ensure_ascii=False)[:1800])

    def wait_window(self, name, timeout=15):
        return self.wait(f"окно {name}", lambda: any(w["name"] == name for w in self.state()["windows"]), timeout)

    def wait_no_window(self, name, timeout=15):
        return self.wait(f"закрытие окна {name}", lambda: not any(w["name"] == name for w in self.state()["windows"]), timeout)

    def wait_state(self, task, text, timeout=60):
        return self.wait(f"«{task}» → {text}", lambda: (lambda t: t if t and t["state"].startswith(text) else None)(self.task(task)), timeout)

    def select(self, *names):
        self.do("select", ids=[self.task(n)["id"] for n in names])

    def command(self, action, *names):
        if names:
            self.select(*names)
            time.sleep(0.15)
        self.do("action", name=action)

    # --- частые действия через окна программы
    def add_torrent(self, path, folder=None, only=None, start=True, label=None, by="drop"):
        """Открывает .torrent и проходит окно «Добавить торрент»."""
        if by == "drop":
            self.do("drop", paths=[str(path)])
        else:  # вторая копия программы передаёт файл первой, как Проводник
            subprocess.run([str(EXE), "--profile", str(self.profile), str(path)], check=True, timeout=30)
        self.wait_window("addTorrentDialog")
        self.fill_add_dialog(folder, only, start, label)

    def fill_add_dialog(self, folder=None, only=None, start=True, label=None, done=True):
        self.do("set", widget="addTorrentDialog/addFolder/folderCombo", value=str(folder or self.downloads))
        if only is not None:
            self.do("click", widget="addTorrentDialog/selectNone")
            time.sleep(0.2)
            for p in only:
                self.do("check", widget="addTorrentDialog/addTree", path=p, value=True)
        if label:
            self.do("set", widget="addTorrentDialog/addLabel", value=label)
        self.do("set", widget="addTorrentDialog/addStart", value=start)
        self.wait("кнопка «Добавить»", lambda: self.do("get", widget="addTorrentDialog/addOk")["enabled"], 10)
        self.do("click", widget="addTorrentDialog/addOk")
        if done:
            self.wait_no_window("addTorrentDialog", 20)

    def create_torrent(self, source, output, trackers=(), private=False, hidden=False, start=True, comment="", timeout=60):
        self.do("action", name="actCreate")
        self.wait_window("createDialog")
        self.do("set", widget="createDialog/createSource", value=str(source))
        self.do("set", widget="createDialog/createTrackers", value="\n".join(trackers))
        self.do("set", widget="createDialog/createComment", value=comment)
        self.do("set", widget="createDialog/createPrivate", value=private)
        self.do("set", widget="createDialog/createHidden", value=hidden)
        self.do("set", widget="createDialog/createStart", value=start)
        self.do("set", widget="createDialog/createOutput", value=str(output))
        self.wait("кнопка «Создать»", lambda: self.do("get", widget="createDialog/createOk")["enabled"], 15)
        summary = self.text("createDialog/createSummary")
        self.do("click", widget="createDialog/createOk")
        self.wait("раздача создана", lambda: self.do("get", widget="createDialog/doneText")["visible"], timeout)
        return summary


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.hexdigest()


def tree_hashes(root):
    root = pathlib.Path(root)
    return {p.relative_to(root).as_posix(): sha256(p) for p in sorted(root.rglob("*")) if p.is_file()}


def make_content(root, spec, seed):
    """Собственные тестовые файлы с воспроизводимым содержимым."""
    import random
    rnd = random.Random(seed)
    for rel, size in spec.items():
        p = pathlib.Path(root) / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        with open(p, "wb") as f:
            left = size
            while left > 0:
                n = min(left, 1 << 20)
                f.write(rnd.randbytes(n))
                left -= n


def clean_work():
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True)


def stop_all():
    """Если проверка прервалась, закрываем только запущенные ею копии программы."""
    for p in _started:
        if p.poll() is None:
            p.kill()


def hide(path):
    ctypes.windll.kernel32.SetFileAttributesW(str(path), 2)


_results = []
_t0 = time.time()


def check(name, ok, detail=""):
    _results.append((name, bool(ok), detail))
    print(f"  {'✓' if ok else '✗'} {name}" + (f" — {detail}" if detail else "") + f"  [{time.time() - _t0:.0f} с]", flush=True)
    if not ok:
        raise Failure(f"{name}: {detail}")


def results():
    return _results
