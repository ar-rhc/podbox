#!/usr/bin/env python3
"""Control the player over its USB serial link (USB Serial Log on).

  podctl.py ping | status | reboot
  podctl.py lib reset | count <type> | name <type> <first> <n> | select <type> <index> | up <type>
                                    (types: 1 playlist 2 artist 3 album 4 genre 5 track)
  podctl.py mods | mod <folder> on|off
  podctl.py settings | setting <name> | set <name> <value>
  podctl.py now | play | pause | toggle | next | prev | vol <steps>
  podctl.py key menu [n]            press a key: menu select play left right up down
  podctl.py keys "select down down select"
  podctl.py shot screen.png         save the screen
  podctl.py usbmode charge|disk     switch the USB mode, no replug
  podctl.py put local /remote/path  copy a small file to the player (slow: a few KB/s)
  podctl.py get /remote/path local

Run with: uv run --with pyserial python3 tools/podctl.py ...
"""
import fcntl, os, queue, sys, time
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import podlink

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def open_link():
    """The player's link, opened on the remembered port when there is one."""
    link = podlink.Link()
    podlink.remember_port(link.port)
    return link


def main(a, link=None):
    if not a:
        sys.exit(__doc__)
    link = link or open_link()
    c = a[0]
    if c in ("ping", "status", "reboot", "now", "play", "pause", "toggle", "next", "prev"):
        print(link.cmd(c))
    elif c in ("settings", "mods"):
        print(link.cmd(c))
        while True:
            try:
                l = link.replies.get(timeout=1)
            except queue.Empty:
                break
            print(l)
            if l == "end":
                break
    elif c == "lib":
        first = link.cmd("lib " + " ".join(a[1:]), timeout=20)
        print(first)
        while a[1:2] == ["name"] and first != "end" and not first.startswith("err"):
            try:
                first = link.replies.get(timeout=2)
            except queue.Empty:
                break
            print(first)
    elif c == "mod":
        print(link.cmd("mod " + " ".join(a[1:])))
    elif c == "setting":
        print(link.cmd("setting " + " ".join(a[1:])))
    elif c == "set":
        print(link.cmd("set " + " ".join(a[1:])))
    elif c == "vol":
        print(link.cmd("vol " + (a[1] if len(a) > 1 else "0")))
    elif c == "key":
        print(link.cmd("key " + " ".join(a[1:])))
    elif c == "keys":
        for k in a[1].split():
            print(k, link.cmd("key " + k))
    elif c == "shot":
        w, h, rgb = link.shot()
        open(a[1], "wb").write(podlink.png(w, h, rgb))
        print("saved", a[1])
    elif c == "usbmode":
        print(link.cmd("usbmode " + a[1]))
    elif c == "put":
        n = link.put(a[1], a[2], lambda o, t: print("%d/%d" % (o, t), end="\r", flush=True))
        print("copied", n, "bytes")
    elif c == "get":
        print("copied", link.get(a[1], a[2]), "bytes")
    elif c == "firmware":
        sys.exit("firmware goes on in disk mode (USB Mode: Disk, then mount it), not over the serial link")
    else:
        sys.exit(__doc__)


def locked(a):
    """One call at a time (a bar and a person may both call), no queue of
    waiting calls, and one retry on a stale port name: the name changes when
    the player is replugged."""
    os.makedirs(os.path.dirname(podlink.PORT_CACHE), exist_ok=True)
    miss = podlink.PORT_CACHE + ".miss"
    with open(podlink.PORT_CACHE + ".lock", "w") as lock:
        for _ in range(40):
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
                break
            except OSError:
                time.sleep(0.1)
        else:
            sys.exit("busy")
        used_cache = podlink.cached_port() is not None
        # A scan that found nothing is not repeated for 15 seconds
        if (not used_cache and os.path.exists(miss)
                and time.time() - os.path.getmtime(miss) < 15):
            sys.exit("no player on USB serial")
        try:
            main(a)
        except (queue.Empty, OSError, podlink.serial.SerialException, SystemExit) as e:
            if isinstance(e, SystemExit) and not str(e.code).startswith("no player"):
                raise
            port = podlink.find_port() if used_cache else None
            if used_cache:
                podlink.forget_port()
            if not port:
                open(miss, "w").close()
                sys.exit("no player on USB serial")
            main(a, podlink.Link(port))
            podlink.remember_port(port)
            return
        if os.path.exists(miss):
            os.remove(miss)


if __name__ == "__main__":
    locked(sys.argv[1:])
