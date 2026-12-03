#!/usr/bin/env python3
"""Control the player over its USB serial link (USB Serial Log on).

  podctl.py ping | status | reboot
  podctl.py now | play | pause | toggle | next | prev | vol <steps>
  podctl.py key menu [n]            press a key: menu select play left right up down
  podctl.py keys "select down down select"
  podctl.py shot screen.png         save the screen
  podctl.py usbmode charge|disk     switch the USB mode, no replug
  podctl.py put local /remote/path  copy a small file to the player (slow: a few KB/s)
  podctl.py get /remote/path local

Run with: uv run --with pyserial python3 tools/podctl.py ...
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import podlink

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main(a):
    if not a:
        sys.exit(__doc__)
    link = podlink.Link()
    c = a[0]
    if c in ("ping", "status", "reboot", "now", "play", "pause", "toggle", "next", "prev"):
        print(link.cmd(c))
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


if __name__ == "__main__":
    main(sys.argv[1:])
