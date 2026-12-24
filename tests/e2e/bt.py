"""Независимое от программы создание .torrent — для проверок."""
import hashlib, pathlib
from tracker import bencode


def make_torrent(source, output, trackers=(), piece=65536, private=False, webseeds=(), comment=None):
    """Собирает торрент v1 из файла или папки. Возвращает info-hash."""
    source = pathlib.Path(source)
    files = [source] if source.is_file() else sorted((p for p in source.rglob("*") if p.is_file()), key=lambda p: p.as_posix())
    hashes, buf = [], b""
    for f in files:
        with open(f, "rb") as h:
            while chunk := h.read(1 << 20):
                buf += chunk
                while len(buf) >= piece:
                    hashes.append(hashlib.sha1(buf[:piece]).digest())
                    buf = buf[piece:]
    if buf:
        hashes.append(hashlib.sha1(buf).digest())
    info = {"name": source.name, "piece length": piece, "pieces": b"".join(hashes)}
    if source.is_file():
        info["length"] = source.stat().st_size
    else:
        info["files"] = [{"length": f.stat().st_size, "path": list(f.relative_to(source).parts)} for f in files]
    if private:
        info["private"] = 1
    meta = {"info": info, "created by": "nord-tests"}
    if trackers:
        meta["announce"] = trackers[0]
        meta["announce-list"] = [[t] for t in trackers]
    if webseeds:
        meta["url-list"] = list(webseeds)
    if comment:
        meta["comment"] = comment
    pathlib.Path(output).write_bytes(bencode(meta))
    return hashlib.sha1(bencode(info)).hexdigest()
