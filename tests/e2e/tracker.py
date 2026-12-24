"""Маленький локальный трекер: HTTP и UDP на 127.0.0.1. Нужен только для проверок."""
import http.server, os, socket, socketserver, struct, threading, time, urllib.parse


def bencode(v):
    if isinstance(v, int):
        return b"i%de" % v
    if isinstance(v, str):
        v = v.encode()
    if isinstance(v, bytes):
        return b"%d:%s" % (len(v), v)
    if isinstance(v, list):
        return b"l" + b"".join(map(bencode, v)) + b"e"
    return b"d" + b"".join(bencode(k) + bencode(v[k]) for k in sorted(v)) + b"e"


class Tracker:
    def __init__(self, http_port=0, udp_port=0, host="127.0.0.1", shown="127.0.0.1"):
        self.swarms, self.announces = {}, []
        self.lock = threading.Lock()
        self.failure = None  # текст отказа, если нужно проверить ошибку
        self.slow_stop = 0  # сколько секунд не отвечать на прощание
        tracker = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                url = urllib.parse.urlsplit(self.path)
                q = {k: v[0] for k, v in urllib.parse.parse_qs(url.query, encoding="latin-1").items()}
                if url.path.endswith("/scrape"):
                    ih = q["info_hash"].encode("latin-1")
                    s = tracker.swarms.get(ih, {})
                    body = bencode({"files": {ih: {"complete": sum(p["left"] == 0 for p in s.values()), "downloaded": 0,
                                                   "incomplete": sum(p["left"] > 0 for p in s.values())}}})
                elif tracker.failure:
                    body = bencode({"failure reason": tracker.failure})
                else:
                    peers, full, part = tracker.announce("http", q["info_hash"].encode("latin-1"), self.client_address[0], int(q["port"]),
                                                         int(q.get("left", 0)), q.get("event", ""), int(q.get("uploaded", 0)),
                                                         int(q.get("downloaded", 0)), q.get("key", ""), self.path)
                    body = bencode({"interval": 1800, "min interval": 5, "complete": full, "incomplete": part,
                                    "peers": b"".join(socket.inet_aton(ip) + struct.pack(">H", port) for ip, port in peers)})
                if q.get("event") == "stopped" and tracker.slow_stop:
                    time.sleep(tracker.slow_stop)
                try:
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(body)))
                    self.end_headers()
                    self.wfile.write(body)
                except ConnectionError:
                    pass  # программа уже не ждёт

            def log_message(self, *a):
                pass

        class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
            daemon_threads = True

        self.http = Server((host, http_port), Handler)
        threading.Thread(target=self.http.serve_forever, daemon=True).start()
        self.url = f"http://{shown}:{self.http.server_port}/announce"

        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind((host, udp_port))
        self.udp_url = f"udp://{shown}:{self.udp.getsockname()[1]}/announce"
        threading.Thread(target=self._serve_udp, daemon=True).start()

    def announce(self, proto, ih, ip, port, left, event, up, down, key, raw=""):
        with self.lock:
            swarm = self.swarms.setdefault(ih, {})
            self.announces.append(dict(proto=proto, hash=ih.hex(), ip=ip, port=port, left=left, event=event, up=up, down=down, time=time.time(), raw=raw))
            if event == "stopped":
                swarm.pop((ip, port), None)
            else:
                swarm[(ip, port)] = {"left": left}
            peers = [p for p in swarm if p != (ip, port)]
            return peers, sum(p["left"] == 0 for p in swarm.values()), sum(p["left"] > 0 for p in swarm.values())

    def _serve_udp(self):
        conns = set()
        while True:
            try:
                data, addr = self.udp.recvfrom(4096)
            except ConnectionResetError:
                continue
            except OSError:
                return
            if len(data) < 16:
                continue
            cid, action, tid = struct.unpack(">QII", data[:16])
            if action == 0 and cid == 0x41727101980:
                new = int.from_bytes(os.urandom(8), "big")
                conns.add(new)
                self.udp.sendto(struct.pack(">IIQ", 0, tid, new), addr)
            elif action == 1 and cid in conns and len(data) >= 98:
                ih = data[16:36]
                down, left, up, event = struct.unpack(">QQQI", data[56:84])
                port = struct.unpack(">H", data[96:98])[0]
                names = {0: "", 1: "completed", 2: "started", 3: "stopped"}
                peers, full, part = self.announce("udp", ih, addr[0], port, left, names.get(event, ""), up, down, "")
                self.udp.sendto(struct.pack(">IIIII", 1, tid, 1800, part, full)
                                + b"".join(socket.inet_aton(i) + struct.pack(">H", p) for i, p in peers), addr)
            elif action == 2 and cid in conns:
                ih = data[16:36]
                s = self.swarms.get(ih, {})
                self.udp.sendto(struct.pack(">IIIII", 2, tid, sum(p["left"] == 0 for p in s.values()), 0, sum(p["left"] > 0 for p in s.values())), addr)

    def close(self):
        self.http.shutdown()
        self.http.server_close()
        self.udp.close()
