#!/usr/bin/env python3
"""Control the player over its USB serial link (USB Serial Log on).

  podctl.py ping | status | reboot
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
import fcntl, os, queue, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import podlink

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def open_link():
    """The player's link, opened on the remembered port when there is one."""
    try:
        link = podlink.Link()
    except (SystemExit, OSError):
        podlink.forget_port()
        link = podlink.Link(podlink.find_port())
    podlink.remember_port(link.port)
    return link


def main(a, link=None):
    if not a:
        sys.exit(__doc__)
    link = link or open_link()
    c = a[0]
    if c in ("ping", "status", "reboot", "now", "play", "pause", "toggle", "next", "prev"):
        print(link.cmd(c))
    elif c == "settings":
        print(link.cmd("settings"))
        while True:
            try:
                l = link.replies.get(timeout=1)
            except queue.Empty:
                break
            print(l)
            if l == "end":
                break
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
    """One call at a time (a bar and a person may both call), and one retry on
    a stale port name: the name changes when the player is replugged."""
    os.makedirs(os.path.dirname(podlink.PORT_CACHE), exist_ok=True)
    with open(podlink.PORT_CACHE + ".lock", "w") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        try:
            main(a)
        except (queue.Empty, OSError, podlink.serial.SerialException):
            podlink.forget_port()
            port = podlink.find_port()
            if not port:
                sys.exit("no player on USB serial")
            main(a, podlink.Link(port))
            podlink.remember_port(port)


if __name__ == "__main__":
    locked(sys.argv[1:])
