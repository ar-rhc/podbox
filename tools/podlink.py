"""The player's USB serial link: log lines in, commands out.

Used by podctl.py and devconsole.py. Needs pyserial. Lines the player logs are
"<ms> <tag> key=value ..."; replies start "> " and file or picture data "d ".
"""
import base64, glob, os, queue, struct, threading, time, zlib

PORT_CACHE = os.path.expanduser("~/.cache/podbox-port")

try:
    import serial
except ImportError:
    raise SystemExit("needs pyserial: uv run --with pyserial python3 ...")


def find_port(seconds=4):
    """The port sending the player's heartbeat; other devices stay silent."""
    for port in glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"):
        try:
            with serial.Serial(port, 115200, timeout=1) as s:
                end = time.time() + seconds
                while time.time() < end:
                    if b" hb " in s.readline():
                        return port
        except (OSError, serial.SerialException):
            pass
    return None


def cached_port():
    """The port name from the last good connection, or None."""
    try:
        port = open(PORT_CACHE).read().strip()
        return port if os.path.exists(port) else None
    except OSError:
        return None


def remember_port(port):
    os.makedirs(os.path.dirname(PORT_CACHE), exist_ok=True)
    open(PORT_CACHE, "w").write(port)


def forget_port():
    try:
        os.remove(PORT_CACHE)
    except OSError:
        pass


class Link:
    def __init__(self, port=None, on_log=None):
        self.port = port or cached_port() or find_port()
        if not self.port:
            raise SystemExit("no player on USB serial: set USB Serial Log on and plug it in")
        self.s = serial.Serial(self.port, 115200, timeout=0.2)
        self.on_log = on_log or (lambda l: None)
        self.replies, self.data = queue.Queue(), queue.Queue()
        self.lock = threading.Lock()
        self.thread = threading.Thread(target=self._read, daemon=True)
        self.thread.start()

    def _read(self):
        buf = b""
        while True:
            try:
                b = self.s.read(1)
                if b:
                    b += self.s.read(self.s.in_waiting)
                buf += b
            except (OSError, serial.SerialException):
                self.on_log("-- disconnected --")
                return
            while b"\n" in buf:
                raw, buf = buf.split(b"\n", 1)
                l = raw.decode("utf-8", "replace").strip()
                if l.startswith("> "):
                    self.replies.put(l[2:])
                elif l.startswith("d "):
                    self.data.put(l[2:])
                elif l:
                    self.on_log(l)

    def _alive(self):
        return self.thread.is_alive()

    def _send(self, line):
        self.s.write(line.encode() + b"\n")

    def _reply(self, timeout=5):
        return self.replies.get(timeout=timeout)

    def cmd(self, line, timeout=5):
        """One command, its one-line reply."""
        with self.lock:
            while not self.replies.empty():
                self.replies.get_nowait()
            self._send(line)
            return self._reply(timeout)

    def shot(self):
        """The screen as (width, height, rgb bytes)."""
        with self.lock:
            while not self.data.empty():
                self.data.get_nowait()
            self._send("shot")
            head = self._reply().split()
            if head[0] != "shot":
                raise IOError(" ".join(head))
            w, h = int(head[1]), int(head[2])
            raw, crc = b"", 0
            while True:
                try:
                    chunk = base64.b64decode(self.data.get(timeout=0.05))
                    raw += chunk
                    continue
                except queue.Empty:
                    pass
                try:
                    r = self.replies.get(timeout=0.2).split()
                except queue.Empty:
                    continue
                if r[0] == "end":
                    break
                raise IOError(" ".join(r))
            while not self.data.empty():
                raw += base64.b64decode(self.data.get_nowait())
        if zlib.crc32(raw) != int(r[1], 16):
            raise IOError("screenshot crc mismatch")
        px = struct.unpack("<%dH" % (w * h), raw)
        rgb = bytearray()
        for v in px:
            rgb += bytes(((v >> 11) * 255 // 31, ((v >> 5) & 63) * 255 // 63, (v & 31) * 255 // 31))
        return w, h, bytes(rgb)

    def put(self, local, remote, progress=None):
        data = open(local, "rb").read()
        r = self.cmd("put %s %d" % (remote, len(data)))
        if r != "put ok":
            raise IOError(r)
        with self.lock:
            chunk, window, pending = 300, 4, 0
            for off in range(0, len(data), chunk):
                self._send("d " + base64.b64encode(data[off:off + chunk]).decode())
                pending += 1
                if pending >= window:
                    a = self._reply(30)
                    pending -= 1
                    if not a.startswith("a "):
                        raise IOError(a)
                if progress and off % 65536 < chunk:
                    progress(off, len(data))
            while pending:
                a = self._reply(30)
                pending -= 1
                if not a.startswith("a "):
                    raise IOError(a)
            self._send("end %08x" % zlib.crc32(data))
            r = self._reply(90)
        if not r.startswith("end ok"):
            raise IOError(r)
        return len(data)

    def get(self, remote, local):
        with self.lock:
            while not self.data.empty():
                self.data.get_nowait()
            self._send("get " + remote)
            head = self._reply().split()
            if head[0] != "get":
                raise IOError(" ".join(head))
            raw = b""
            while True:
                try:
                    raw += base64.b64decode(self.data.get(timeout=0.05))
                    continue
                except queue.Empty:
                    pass
                try:
                    r = self.replies.get(timeout=0.2).split()
                except queue.Empty:
                    continue
                if r[0] == "end":
                    break
                raise IOError(" ".join(r))
            while not self.data.empty():
                raw += base64.b64decode(self.data.get_nowait())
        if zlib.crc32(raw) != int(r[1], 16) or len(raw) != int(head[1]):
            raise IOError("copy crc mismatch")
        open(local, "wb").write(raw)
        return len(raw)


def png(w, h, rgb):
    def chunk(t, d):
        c = struct.pack(">I", len(d)) + t + d
        return c + struct.pack(">I", zlib.crc32(t + d))
    rows = b"".join(b"\x00" + rgb[y * w * 3:(y + 1) * w * 3] for y in range(h))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(rows)) + chunk(b"IEND", b""))
