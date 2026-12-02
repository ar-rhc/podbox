#!/usr/bin/env python3
"""Read the player's live log over USB serial.

Set Settings > System > Debug Logs > USB Serial Log on, and USB Mode to
Charge, then plug the player in. This finds its serial port, prints each line
and appends it to a CSV (key=value fields become columns by name).

  python3 tools/livelog.py [--port /dev/cu.usbmodemXXXX] [--csv live.csv]
"""
import argparse, csv, glob, sys, time


def find_port():
    """The port that is sending the player's lines: other USB serial devices
    stay silent or send something else."""
    import serial
    for port in glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"):
        try:
            with serial.Serial(port, 115200, timeout=1) as s:
                end = time.time() + 4
                while time.time() < end:
                    if b" hb " in s.readline():
                        return port
        except (OSError, serial.SerialException):
            pass
    return None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    ap.add_argument("--csv", default="live.csv")
    a = ap.parse_args()
    try:
        import serial
    except ImportError:
        sys.exit("needs pyserial: uv run --with pyserial python3 tools/livelog.py")
    rows, cols = [], ["host_time", "player_ms", "tag"]
    print("waiting for the player's serial port ...", file=sys.stderr)
    while True:
        port = a.port or find_port()
        if not port:
            time.sleep(1)
            continue
        try:
            with serial.Serial(port, 115200, timeout=1) as s:
                print("connected:", port, file=sys.stderr)
                while True:
                    line = s.readline().decode("utf-8", "replace").strip()
                    if not line:
                        continue
                    print(line, flush=True)
                    parts = line.split()
                    row = {"host_time": time.strftime("%H:%M:%S"),
                           "player_ms": parts[0], "tag": parts[1] if len(parts) > 1 else ""}
                    for p in parts[2:]:
                        if "=" in p:
                            k, v = p.split("=", 1)
                            row[k] = v
                            if k not in cols:
                                cols.append(k)
                    rows.append(row)
                    with open(a.csv, "w", newline="") as f:
                        w = csv.DictWriter(f, fieldnames=cols, restval="")
                        w.writeheader()
                        w.writerows(rows)
        except (OSError, serial.SerialException):
            print("disconnected; waiting ...", file=sys.stderr)
            time.sleep(1)


if __name__ == "__main__":
    main()
