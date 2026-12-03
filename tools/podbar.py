#!/usr/bin/env python3
"""Menu-bar controller for the player: now playing and transport over the USB
serial link (USB Mode = Charge, USB Serial Log on).

Run with: uv run --with pyserial --with rumps python3 tools/podbar.py
"""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))


def parse_now(reply):
    """'now 1 5000 200000 -30<TAB>title<TAB>artist<TAB>album' -> dict."""
    head, *text = reply.split("\t")
    f = head.split()
    if len(f) < 5 or f[0] != "now":
        return None
    text += [""] * (3 - len(text))
    return dict(state=int(f[1]), elapsed=int(f[2]), length=int(f[3]),
                volume=int(f[4]), title=text[0], artist=text[1], album=text[2])


def clock(ms):
    s = ms // 1000
    return "%d:%02d" % (s // 60, s % 60)


def main():
    import rumps
    import podlink

    class Bar(rumps.App):
        def __init__(self):
            super().__init__("podbox", quit_button="Quit")
            self.link = None
            self.title_item = rumps.MenuItem("Not connected")
            self.detail_item = rumps.MenuItem("")
            self.menu = [self.title_item, self.detail_item, None,
                         rumps.MenuItem("Play / Pause", callback=lambda _: self.send("toggle")),
                         rumps.MenuItem("Next", callback=lambda _: self.send("next")),
                         rumps.MenuItem("Previous", callback=lambda _: self.send("prev")),
                         rumps.MenuItem("Volume up", callback=lambda _: self.send("vol 2")),
                         rumps.MenuItem("Volume down", callback=lambda _: self.send("vol -2")),
                         None]
            rumps.Timer(self.poll, 2).start()

        def connect(self):
            port = podlink.find_port(seconds=2)
            if port:
                self.link = podlink.Link(port)

        def send(self, line):
            if self.link:
                try:
                    self.link.cmd(line)
                except Exception:
                    self.link = None
            self.poll(None)

        def poll(self, _):
            if not self.link or not self.link._alive():
                self.link = None
                try:
                    self.connect()
                except SystemExit:
                    pass
            if not self.link:
                self.title, self.title_item.title = "podbox", "Not connected (Charge mode, Serial Log on)"
                self.detail_item.title = ""
                return
            try:
                n = parse_now(self.link.cmd("now", timeout=3))
            except Exception:
                self.link = None
                return
            if not n or n["state"] == 0:
                self.title, self.title_item.title = "podbox", "Nothing playing"
                self.detail_item.title = ""
                return
            mark = "Paused: " if n["state"] == 2 else ""
            self.title = (mark + n["title"])[:40]
            self.title_item.title = n["title"]
            self.detail_item.title = "%s - %s   %s / %s" % (
                n["artist"], n["album"], clock(n["elapsed"]), clock(n["length"]))

    Bar().run()


if __name__ == "__main__":
    main()
