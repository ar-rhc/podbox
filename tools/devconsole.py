#!/usr/bin/env python3
"""Live log and key control for the simulator or the player, in a browser.

  python3 tools/devconsole.py               start the simulator, open the page
  python3 tools/devconsole.py --ipod        read the player's USB serial log
                                            (needs pyserial: uv run --with pyserial ...)
  options: --port 8765  --serial /dev/cu.usbmodemXXXX  --no-open

The page lists every line the player logs ("<ms> <tag> key=value ..."), with
a filter, a chart of the video stage times, and key buttons. Keys reach the
simulator only; the player's remote control is not built yet.
"""
import argparse, glob, json, os, queue, subprocess, sys, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SIMDIR = os.path.join(ROOT, "build-sim-ipod6g")
lines, lock, subs, proc = [], threading.Lock(), [], None


def emit(text):
    with lock:
        lines.append(text)
        del lines[:-5000]
        for q in subs:
            q.put(text)


def run_sim():
    global proc
    exe = os.path.join(SIMDIR, "rockboxui")
    proc = subprocess.Popen([exe], cwd=SIMDIR, stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, bufsize=1)
    for l in proc.stdout:
        emit(l.rstrip("\n"))
    emit("-- simulator exited --")


def run_ipod(path):
    import serial
    while True:
        port = path or next(iter(glob.glob("/dev/cu.usbmodem*")), None)
        if not port:
            time.sleep(1)
            continue
        try:
            with serial.Serial(port, 115200, timeout=1) as s:
                emit(f"-- connected {port} --")
                while True:
                    l = s.readline().decode("utf-8", "replace").strip()
                    if l:
                        emit(l)
        except (OSError, serial.SerialException):
            emit("-- disconnected --")
            time.sleep(1)


PAGE = r"""<!doctype html><meta charset=utf-8><title>PodBox console</title>
<style>
body{margin:0;font:13px -apple-system,sans-serif;background:#111;color:#ddd;display:flex;flex-direction:column;height:100vh}
header{padding:8px 10px;background:#1c1c1c;display:flex;gap:8px;align-items:center;flex-wrap:wrap}
button{background:#2a2a2a;color:#ddd;border:1px solid #444;border-radius:4px;padding:4px 10px;cursor:pointer}
button:active{background:#444} input{background:#222;color:#ddd;border:1px solid #444;padding:4px;border-radius:4px}
#chart{height:90px;background:#161616;border-bottom:1px solid #333;position:relative}
canvas{width:100%;height:90px;display:block}
#log{flex:1;overflow:auto;font:12px ui-monospace,Menlo,monospace;padding:6px 10px;white-space:pre}
.l{color:#9cdcfe}.e{color:#888}.late{color:#f88}
#legend{position:absolute;right:8px;top:4px;font-size:11px}
</style>
<header>
<b>PodBox</b>
<input id=f placeholder="filter (e.g. video)" size=18>
<label><input type=checkbox id=all> all output</label>
<label><input type=checkbox id=lock checked> follow</label>
<button onclick="clr()">Clear</button>
<span style="flex:1"></span>
<button onclick="k('menu')">Menu</button><button onclick="k('up')">Up</button><button onclick="k('select')">Select</button>
<button onclick="k('left')">&#9664;</button><button onclick="k('down')">Down</button><button onclick="k('right')">&#9654;</button>
<button onclick="k('play')">Play</button>
</header>
<div id=chart><canvas id=cv></canvas><div id=legend>read <span style=color:#c586c0>■</span> decode <span style=color:#4ec9b0>■</span> scale <span style=color:#dcdcaa>■</span> blit <span style=color:#569cd6>■</span> (us/frame)</div></div>
<div id=log></div>
<script>
const log=document.getElementById('log'),f=document.getElementById('f'),all=document.getElementById('all');
let rows=[],pts=[];
function kv(s){const o={};for(const m of s.matchAll(/(\w+)=(-?\d+)/g))o[m[1]]=+m[2];return o}
function show(t){const live=/^\d+ \w+/.test(t);if(!live&&!all.checked)return false;
 const q=f.value.trim();if(q&&!t.includes(q))return false;return true}
function add(t){rows.push(t);const live=/^\d+ video /.test(t);
 if(live){const o=kv(t);if('decode_us'in o){pts.push(o);if(pts.length>150)pts.shift();draw()}}
 if(show(t)){const d=document.createElement('div');d.textContent=t;d.className=/^\d+ \w+/.test(t)?(kv(t).late>0?'late':'l'):'e';log.appendChild(d);
  if(log.childElementCount>3000)log.firstChild.remove();if(document.getElementById('lock').checked)log.scrollTop=log.scrollHeight}}
function redo(){log.innerHTML='';const r=rows;rows=[];r.forEach(add)}
f.oninput=redo;all.onchange=redo;
function clr(){rows=[];pts=[];log.innerHTML='';draw()}
function k(n){fetch('/key?name='+n,{method:'POST'})}
document.onkeydown=e=>{if(e.target===f)return;const m={Escape:'menu',Enter:'select',ArrowUp:'up',ArrowDown:'down',ArrowLeft:'left',ArrowRight:'right',' ':'play'}[e.key];if(m){k(m);e.preventDefault()}}
function draw(){const c=document.getElementById('cv'),w=c.width=c.clientWidth*devicePixelRatio,h=c.height=90*devicePixelRatio,g=c.getContext('2d');
 g.clearRect(0,0,w,h);if(!pts.length)return;const mx=Math.max(40000,...pts.map(p=>(p.read_us||0)+p.decode_us+p.scale_us+p.blit_us));
 const bw=w/150;pts.forEach((p,i)=>{let y=h;[['read_us','#c586c0'],['decode_us','#4ec9b0'],['scale_us','#dcdcaa'],['blit_us','#569cd6']].forEach(([k,col])=>{const v=(p[k]||0)/mx*h;y-=v;g.fillStyle=col;g.fillRect(i*bw,y,bw-1,v)})});
 const budget=1000000/30/mx*h;g.strokeStyle='#f55';g.beginPath();g.moveTo(0,h-budget);g.lineTo(w,h-budget);g.stroke()}
const es=new EventSource('/events');es.onmessage=e=>add(JSON.parse(e.data));
</script>"""


class H(BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def do_GET(self):
        if self.path == "/events":
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.end_headers()
            q = queue.Queue()
            with lock:
                backlog = list(lines)
                subs.append(q)
            try:
                for t in backlog:
                    self.wfile.write(f"data: {json.dumps(t)}\n\n".encode())
                while True:
                    try:
                        t = q.get(timeout=15)
                        self.wfile.write(f"data: {json.dumps(t)}\n\n".encode())
                    except queue.Empty:
                        self.wfile.write(b": ping\n\n")
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError):
                pass
            finally:
                with lock:
                    subs.remove(q)
            return
        body = PAGE.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        name = self.path.split("name=")[-1] if "name=" in self.path else ""
        ok = proc is not None and proc.poll() is None and name.isalpha()
        if ok:
            proc.stdin.write(f"key {name}\n")
            proc.stdin.flush()
        self.send_response(204 if ok else 409)
        self.end_headers()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--ipod", action="store_true")
    ap.add_argument("--serial")
    ap.add_argument("--port", type=int, default=8765)
    ap.add_argument("--no-open", action="store_true")
    a = ap.parse_args()
    target = lambda: run_ipod(a.serial) if a.ipod else run_sim()
    threading.Thread(target=target, daemon=True).start()
    srv = ThreadingHTTPServer(("127.0.0.1", a.port), H)
    url = f"http://127.0.0.1:{a.port}/"
    print("console:", url, flush=True)
    if not a.no_open:
        chrome = "/Applications/Google Chrome.app"
        if os.path.exists(chrome):
            subprocess.Popen(["open", "-na", "Google Chrome", "--args", f"--app={url}",
                              "--window-size=760,820", "--window-position=900,40"])
        else:
            subprocess.Popen(["open", url])
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        if proc and proc.poll() is None:
            proc.terminate()


if __name__ == "__main__":
    main()
