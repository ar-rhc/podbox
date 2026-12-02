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
lines, lock, subs, proc, link = [], threading.Lock(), [], None, None


LOGFILE = os.path.expanduser("~/Developer/ipod-move/live.log")


def emit(text):
    with lock:
        lines.append(text)
        try:                        # keep a file too, so the log can be read later
            if os.path.exists(LOGFILE) and os.path.getsize(LOGFILE) > 2_000_000:
                os.replace(LOGFILE, LOGFILE + ".old")
            with open(LOGFILE, "a") as f:
                f.write(time.strftime("%H:%M:%S ") + text + "\n")
        except OSError:
            pass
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
    global link
    sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
    import podlink
    while True:
        try:
            link = podlink.Link(path, on_log=emit)
            emit(f"-- connected {link.port} --")
            while link.s.is_open and link._alive():
                time.sleep(1)
        except SystemExit:
            time.sleep(2)
        emit("-- disconnected --")
        link = None


PAGE = r"""<!doctype html><meta charset=utf-8><title>PodBox console</title>
<style>
body{margin:0;font:13px -apple-system,sans-serif;background:#111;color:#ddd;display:grid;grid-template-columns:380px 1fr;height:100vh}
#ctl{padding:10px;border-left:1px solid #333;display:flex;flex-direction:column;gap:10px;align-items:center;overflow:auto}
#logcol{display:flex;flex-direction:column;min-width:0;height:100vh}
#cmds{display:flex;flex-wrap:wrap;gap:6px;max-width:330px;justify-content:center}
h3{margin:0;font-size:11px;letter-spacing:.08em;text-transform:uppercase;color:#888;align-self:flex-start}
#scr{width:320px;height:240px;background:#000;border:1px solid #444;border-radius:4px}
header{padding:8px 10px;background:#1c1c1c;display:flex;gap:8px;align-items:center;flex-wrap:wrap}
button{background:#2a2a2a;color:#ddd;border:1px solid #444;border-radius:4px;padding:4px 10px;cursor:pointer}
button:active{background:#444} input{background:#222;color:#ddd;border:1px solid #444;padding:4px;border-radius:4px}
#chart{height:90px;background:#161616;border-bottom:1px solid #333;position:relative}
canvas{width:100%;height:90px;display:block}
#log{flex:1;overflow:auto;font:12px ui-monospace,Menlo,monospace;padding:6px 10px;white-space:pre}
.l{color:#9cdcfe}.e{color:#888}.late{color:#f88}
#legend{position:absolute;right:8px;top:4px;font-size:11px}
#wheel{width:260px;height:260px;user-select:none}
#wheel .ring{fill:#e8e8e8;stroke:#999} #wheel .hub{fill:#d4d4d4;stroke:#999;cursor:pointer}
#wheel text{font:600 13px -apple-system,sans-serif;fill:#555;pointer-events:none}
#wheel .z{cursor:pointer} #wheel .z:hover{fill:#fff}
small{color:#777}
</style>
<div id=logcol>
<header>
<b>Log</b>
<input id=f placeholder="filter (e.g. video)" size=16>
<label><input type=checkbox id=all> all output</label>
<label><input type=checkbox id=lock checked> follow</label>
<button onclick="clr()">Clear</button>
</header>
<div id=chart><canvas id=cv></canvas><div id=legend>read <span style=color:#c586c0>&#9632;</span> decode <span style=color:#4ec9b0>&#9632;</span> scale <span style=color:#dcdcaa>&#9632;</span> blit <span style=color:#569cd6>&#9632;</span> (us/frame)</div></div>
<div id=log></div>
</div>
<div id=ctl>
<h3>Screen</h3><img id=scr alt="">
<small><label><input type=checkbox id=live checked> live</label> &nbsp; <button onclick="shot()">Refresh</button></small>
<h3>Rockbox UI</h3>
<svg id=wheel viewBox="0 0 260 260">
 <circle class=ring cx=130 cy=130 r=124 />
 <g id=zones></g>
 <circle class=hub cx=130 cy=130 r=48 onclick="k('select')"/>
 <text x=130 y=135 text-anchor=middle>SELECT</text>
 <text x=130 y=32 text-anchor=middle>MENU</text><text x=130 y=238 text-anchor=middle>PLAY</text>
 <text x=30 y=135 text-anchor=middle>&#9664;&#9664;</text><text x=230 y=135 text-anchor=middle>&#9654;&#9654;</text>
</svg>
<div><button onclick="k('up')" style="width:120px">&#9650; Scroll up</button> <button onclick="k('down')" style="width:120px">&#9660; Scroll down</button></div>
<h3>Commands</h3>
<div id=cmds>
<button onclick="c('status')">Status</button>
<button onclick="c('menu3')">Main menu</button>
<button onclick="c('usbcharge')">USB: Charge</button>
<button onclick="c('usbdisk')">USB: Disk</button>
<button onclick="c('save')">Save screenshot</button>
<button onclick="if(confirm('Restart the iPod?'))c('reboot')">Reboot</button>
</div>
<small>click the labels or the scroll buttons; the mouse wheel over the ring scrolls too; keys: arrows, Enter, Esc, Space</small>
</div>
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
function c(n){fetch('/cmd?name='+n,{method:'POST'}).then(r=>r.text()).then(t=>{if(t)add('-- '+t+' --');setTimeout(shot,500)})}
function clr(){rows=[];pts=[];log.innerHTML='';draw()}
let busy=false;
function k(n,after){fetch('/key?name='+n,{method:'POST'}).then(()=>{if(after!==false)setTimeout(shot,250)})}
function shot(){if(busy)return;busy=true;const i=document.getElementById('scr');i.onload=i.onerror=()=>{busy=false};i.src='/shot.png?'+Date.now()}
setInterval(()=>{if(document.getElementById('live').checked)shot()},1500);shot();
document.onkeydown=e=>{if(e.target===f)return;const m={Escape:'menu',Enter:'select',ArrowUp:'up',ArrowDown:'down',ArrowLeft:'left',ArrowRight:'right',' ':'play'}[e.key];if(m){k(m);e.preventDefault()}}
/* the wheel: zones are the four buttons by angle, the ring turns by drag or scroll */
const W=document.getElementById('wheel'),Z=document.getElementById('zones');
function arc(a0,a1,name){const r0=50,r1=124,p=(r,a)=>[130+r*Math.sin(a),130-r*Math.cos(a)].join(',');
 const e=document.createElementNS('http://www.w3.org/2000/svg','path');
 e.setAttribute('d',`M${p(r0,a0)} L${p(r1,a0)} A${r1},${r1} 0 0 1 ${p(r1,a1)} L${p(r0,a1)} A${r0},${r0} 0 0 0 ${p(r0,a0)}Z`);
 e.setAttribute('class','z');e.setAttribute('fill','transparent');e.onclick=()=>k(name);Z.appendChild(e)}
const q=Math.PI/4;arc(-q,q,'menu');arc(q,3*q,'right');arc(3*q,5*q,'play');arc(5*q,7*q,'left');
W.onwheel=e=>{e.preventDefault();k(e.deltaY>0?'down':'up',false)};
function draw(){const c=document.getElementById('cv'),w=c.width=c.clientWidth*devicePixelRatio,h=c.height=90*devicePixelRatio,g=c.getContext('2d');
 g.clearRect(0,0,w,h);if(!pts.length)return;const mx=Math.max(40000,...pts.map(p=>(p.read_us||0)+p.decode_us+p.scale_us+p.blit_us));
 const bw=w/150;pts.forEach((p,i)=>{let y=h;[['read_us','#c586c0'],['decode_us','#4ec9b0'],['scale_us','#dcdcaa'],['blit_us','#569cd6']].forEach(([k,col])=>{const v=(p[k]||0)/mx*h;y-=v;g.fillStyle=col;g.fillRect(i*bw,y,bw-1,v)})});
 const budget=1000000/30/mx*h;g.strokeStyle='#f55';g.beginPath();g.moveTo(0,h-budget);g.lineTo(w,h-budget);g.stroke()}
const es=new EventSource('/events');es.onmessage=e=>add(JSON.parse(e.data));
</script>"""


def run_command(name):
    """The page's command buttons; the answer goes into the log."""
    if link is None:
        return "no player connected"
    import podlink
    try:
        if name == "status":
            return link.cmd("status")
        if name == "menu3":
            return link.cmd("key menu 3")
        if name in ("usbcharge", "usbdisk"):
            return link.cmd("usbmode " + ("charge" if name == "usbcharge" else "disk"))
        if name == "reboot":
            return link.cmd("reboot")
        if name == "save":
            w, h, rgb = link.shot()
            d = os.path.expanduser("~/Developer/ipod-move/screens")
            os.makedirs(d, exist_ok=True)
            path = os.path.join(d, time.strftime("%H%M%S") + ".png")
            open(path, "wb").write(podlink.png(w, h, rgb))
            return "saved " + path
    except Exception as e:
        return "failed: %s" % e
    return "unknown command"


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
        if self.path.startswith("/shot.png"):
            try:
                import podlink
                w, h, rgb = link.shot()
                body = podlink.png(w, h, rgb)
                self.send_response(200)
                self.send_header("Content-Type", "image/png")
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)
            except Exception:
                self.send_response(503)
                self.end_headers()
            return
        body = PAGE.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        if self.path.startswith("/cmd?"):
            body = run_command(self.path.split("name=")[-1]).encode()
            self.send_response(200)
            self.end_headers()
            self.wfile.write(body)
            return
        name = self.path.split("name=")[-1] if "name=" in self.path else ""
        ok = False
        if name.isalpha():
            if link is not None:
                try:
                    ok = link.cmd("key " + name) == "key ok"
                except Exception:
                    ok = False
            elif proc is not None and proc.poll() is None:
                proc.stdin.write(f"key {name}\n")
                proc.stdin.flush()
                ok = True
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
