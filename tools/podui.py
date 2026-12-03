#!/usr/bin/env python3
"""A small control page for the player: now playing, transport, switches.

  python3 tools/podui.py            then open http://127.0.0.1:8766/

It holds no serial port: every action runs tools/podcmd.sh, which takes the
shared lock, so the SketchyBar item and this page can run at the same time.
Needs the player in USB Mode Charge with USB Serial Log on.
"""
import http.server, json, os, re, subprocess, sys

HERE = os.path.dirname(os.path.abspath(__file__))
CMD = os.path.join(HERE, "podcmd.sh")
PORT = 8766
TRANSPORT = {"toggle": "toggle", "next": "next", "prev": "prev",
             "volup": "vol 2", "voldn": "vol -2"}


def pod(*args):
    try:
        r = subprocess.run([CMD, *args], capture_output=True, text=True, timeout=20)
        return r.stdout.strip()
    except subprocess.TimeoutExpired:
        return ""


def parse_now(reply):
    head, *text = reply.split("\t")
    f = head.split()
    if len(f) < 5 or f[0] != "now":
        return None
    text += [""] * (3 - len(text))
    return dict(state=int(f[1]), elapsed=int(f[2]), length=int(f[3]),
                volume=int(f[4]), title=text[0], artist=text[1], album=text[2])


def parse_settings(out):
    rows = []
    for l in out.splitlines():
        m = re.match(r"setting (.+?) = (\S+)( \(reboot to apply\))?$", l)
        if m:
            rows.append(dict(name=m[1], value=m[2], reboot=bool(m[3])))
    return rows


PAGE = r"""<!doctype html><meta charset="utf-8"><meta name="viewport" content="width=device-width">
<title>podbox</title>
<style>
:root{color-scheme:light dark;--bg:#f4f4f6;--card:#fff;--fg:#1c1c1e;--dim:#8a8a8e;--line:#d8d8dc;--acc:#2a6df4}
@media(prefers-color-scheme:dark){:root{--bg:#1c1c1e;--card:#2a2a2d;--fg:#eee;--line:#444;}}
body{font:15px -apple-system,system-ui,sans-serif;background:var(--bg);color:var(--fg);margin:0;display:flex;justify-content:center}
main{width:min(460px,94vw);padding:1.2rem 0}
.card{background:var(--card);border:1px solid var(--line);border-radius:14px;padding:1rem 1.1rem;margin-bottom:1rem}
h1{font-size:13px;letter-spacing:.06em;text-transform:uppercase;color:var(--dim);margin:0 0 .6rem;font-weight:600}
#title{font-size:21px;font-weight:650;min-height:1.3em}#sub{color:var(--dim);margin-top:.15rem;min-height:1.2em}
.bar{height:5px;background:var(--line);border-radius:3px;margin:.9rem 0 .3rem;overflow:hidden}#fill{height:100%;width:0;background:var(--acc)}
.time{display:flex;justify-content:space-between;color:var(--dim);font-size:12px;font-variant-numeric:tabular-nums}
.btns{display:flex;gap:.5rem;margin-top:.9rem}
button{flex:1;font:inherit;padding:.55rem .4rem;border-radius:9px;border:1px solid var(--line);background:var(--card);color:var(--fg);cursor:pointer}
button:hover{border-color:var(--acc)}button.main{background:var(--acc);border-color:var(--acc);color:#fff}
.row{display:flex;justify-content:space-between;align-items:center;padding:.5rem 0;border-top:1px solid var(--line)}
.row:first-of-type{border-top:0}.note{color:var(--dim);font-size:12px}
#status{color:var(--dim);font-size:12px;text-align:center}
</style>
<main>
<div class="card"><h1>Now playing</h1>
<div id="title">Connecting</div><div id="sub"></div>
<div class="bar"><div id="fill"></div></div><div class="time"><span id="el">0:00</span><span id="len">0:00</span></div>
<div class="btns"><button onclick="cmd('prev')">Previous</button><button id="pp" class="main" onclick="cmd('toggle')">Play / Pause</button><button onclick="cmd('next')">Next</button></div>
<div class="btns"><button onclick="cmd('voldn')">Volume down</button><button onclick="cmd('volup')">Volume up</button></div>
</div>
<div class="card"><h1>Library</h1>
<div class="btns" style="margin-top:0"><button onclick="lib(1)">Playlists</button><button onclick="lib(2)">Artists</button><button onclick="lib(3)">Albums</button><button onclick="lib(5)">Songs</button></div>
<div id="path" class="note" style="margin-top:.6rem"></div><div id="list"></div>
<div class="btns"><button id="more" style="display:none" onclick="more()">More</button><button id="again" style="display:none" onclick="again()">Start over</button></div></div>
<div class="card"><h1>Switches</h1><div id="sets" class="note">Loading</div></div>
<div id="status"></div>
</main>
<script>
const $=id=>document.getElementById(id);
const clock=ms=>{s=Math.floor(ms/1000);return Math.floor(s/60)+':'+String(s%60).padStart(2,'0')};
const H={'X-Pod':'1'};
async function now(){
  try{
    const n=await (await fetch('/api/now')).json();
    if(!n.ok){$('title').textContent='Player not connected';$('sub').textContent='USB Mode Charge, USB Serial Log on, devconsole stopped';$('fill').style.width=0;return}
    if(n.state==0){$('title').textContent='Nothing playing';$('sub').textContent='';$('fill').style.width=0;$('el').textContent='0:00';$('len').textContent='0:00';return}
    $('title').textContent=(n.state==2?'Paused: ':'')+n.title;
    $('sub').textContent=[n.artist,n.album].filter(Boolean).join(' - ');
    $('fill').style.width=(n.length?100*n.elapsed/n.length:0)+'%';
    $('el').textContent=clock(n.elapsed);$('len').textContent=clock(n.length);
  }catch(e){$('title').textContent='Page server not reachable'}
}
async function cmd(name){await fetch('/api/cmd?name='+name,{method:'POST',headers:H});now()}
async function sets(){
  const r=await (await fetch('/api/settings')).json();
  if(!r.length){$('sets').textContent='Not available: the player needs the settings firmware.';return}
  $('sets').innerHTML='';
  r.forEach(s=>{
    const on=!['never','off','0'].includes(s.value);
    const d=document.createElement('div');d.className='row';
    d.innerHTML='<div>'+s.name+(s.reboot?'<div class="note">Applies after a reboot</div>':'')+'</div>';
    const b=document.createElement('button');b.style.flex='0 0 5.5rem';b.textContent=s.value;
    b.onclick=async()=>{const nv=on?(s.name=='usb-dac'?'never':'off'):(s.name=='usb-dac'?'always':'on');
      const x=await (await fetch('/api/set?name='+encodeURIComponent(s.name)+'&value='+nv,{method:'POST',headers:H})).json();
      $('status').textContent=x.reply||'';sets()};
    d.appendChild(b);$('sets').appendChild(d)});
}
let L={type:0,first:0};
async function lib(type){
  if(!L.type||L.root!==type){await fetch('/api/lib/reset',{method:'POST',headers:H});}
  L={type:type,first:0,root:type};$('list').innerHTML='';$('path').textContent='';load();
}
async function load(){
  $('status').textContent='Loading';
  const r=await (await fetch('/api/lib?type='+L.type+'&first='+L.first+'&n=8')).json();
  $('status').textContent='';
  if(!r.rows.length&&!L.first){$('list').innerHTML='<div class="note">Nothing here: '+(r.error||'')+'</div>';}
  r.rows.forEach(x=>{
    const d=document.createElement('div');d.className='row';d.style.cursor='pointer';
    d.innerHTML='<div></div>';d.firstChild.textContent=x.name;d.onclick=()=>pick(x);$('list').appendChild(d)});
  L.first+=r.rows.length;
  $('more').style.display=r.rows.length==8?'':'none';$('again').style.display='';
}
function more(){load()}
async function pick(x){
  const t=L.type;
  const x1=await (await fetch('/api/lib/select?type='+t+'&index='+x.index,{method:'POST',headers:H})).json();
  $('status').textContent=x1.reply==='ok'?'':x1.reply;
  if(t==5){$('list').innerHTML='';$('path').textContent='Playing: '+x.name;$('more').style.display='none';setTimeout(now,800);return}
  $('path').textContent=($('path').textContent?$('path').textContent+' > ':'')+x.name;
  L={type:t==2?3:5,first:0,root:L.root};$('list').innerHTML='';load();
}
function again(){lib(L.root||2)}
now();sets();setInterval(now,2000);
</script>"""


class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def send(self, body, ctype="application/json"):
        data = body if isinstance(body, bytes) else body.encode()
        self.send_response(200)
        self.send_header("Content-Type", ctype + "; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        if self.path == "/":
            self.send(PAGE, "text/html")
        elif self.path == "/api/now":
            n = parse_now(pod("now"))
            self.send(json.dumps(dict(ok=True, **n) if n else dict(ok=False)))
        elif self.path.startswith("/api/lib?"):
            q = dict(p.split("=", 1) for p in self.path.split("?", 1)[1].split("&") if "=" in p)
            t, f, n = q.get("type", ""), q.get("first", "0"), q.get("n", "8")
            if not (t.isdigit() and f.isdigit() and n.isdigit()):
                return self.send_error(400)
            rows = []
            m = re.match(r"lib count \d+ (\d+)", pod("lib", "count", t))
            total = int(m[1]) if m else 0
            n = str(max(0, min(int(n), total - int(f))))
            for l in (pod("lib", "name", t, f, n).splitlines() if n != "0" else []):
                m = re.match(r"lib (\d+)\t(.*)$", l)
                if m:
                    rows.append(dict(index=int(m[1]), name=m[2]))
            self.send(json.dumps(dict(rows=rows, error=None if rows else pod("lib", "count", t))))
        elif self.path == "/api/settings":
            self.send(json.dumps(parse_settings(pod("settings"))))
        else:
            self.send_error(404)

    def do_POST(self):
        # a web page elsewhere cannot add this header without a preflight
        if self.headers.get("X-Pod") != "1":
            return self.send_error(403)
        path, _, query = self.path.partition("?")
        q = dict(p.split("=", 1) for p in query.split("&") if "=" in p)
        if path == "/api/cmd" and q.get("name") in TRANSPORT:
            self.send(json.dumps(dict(reply=pod(*TRANSPORT[q["name"]].split()))))
        elif path == "/api/lib/reset":
            self.send(json.dumps(dict(reply=pod("lib", "reset"))))
        elif path == "/api/lib/select" and q.get("type", "").isdigit() and q.get("index", "").isdigit():
            self.send(json.dumps(dict(reply=pod("lib", "select", q["type"], q["index"]))))
        elif path == "/api/set":
            from urllib.parse import unquote
            name, value = unquote(q.get("name", "")), unquote(q.get("value", ""))
            if re.fullmatch(r"[a-z ]+", name) and re.fullmatch(r"[a-z0-9]+", value):
                self.send(json.dumps(dict(reply=pod("set", name, value))))
            else:
                self.send_error(400)
        else:
            self.send_error(404)


if __name__ == "__main__":
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", PORT), Handler)
    print("podbox page: http://127.0.0.1:%d/" % PORT, flush=True)
    srv.serve_forever()
