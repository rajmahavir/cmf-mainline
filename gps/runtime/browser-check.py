#!/usr/bin/python3
from http.server import BaseHTTPRequestHandler, HTTPServer
import json, socket, time, threading, math, secrets
stamp=secrets.token_hex(12)
last=None
def gps():
    global last
    with socket.create_connection(('127.0.0.1',2947)) as s:
        s.sendall(b'?WATCH={"enable":true,"json":true};\n')
        for row in s.makefile():
            d=json.loads(row)
            if d.get('class')=='TPV' and d.get('mode',0)>=2 and 'lat' in d and 'lon' in d:
                last=(time.monotonic(),d['lat'],d['lon'])
def page():
    return b"""<!doctype html><meta name=viewport content="width=device-width,initial-scale=1">
    <title>CMF GPS check</title><style>body{background:#112431;color:#fcfcfc;font:20px system-ui;padding:22px}strong{color:#6bf5bc}button{font:inherit;padding:12px;border-radius:12px}</style>
    <h2>CMF GPS check</h2><p id="status">Waiting for Chrome location permission and GPS reception.</p>
    <p>Live comparison on this phone. No coordinates saved.</p><button onclick="location.reload()">Retry</button>
    <script>
    let el=document.getElementById('status');
    function send(obj){fetch(location.pathname,{method:"POST",body:JSON.stringify(obj)}).then(r=>r.text()).then(t=>el.textContent=t)}
    navigator.geolocation.watchPosition(p=>send([p.coords.latitude,p.coords.longitude,p.coords.accuracy,p.timestamp]),e=>send([e.code]),{enableHighAccuracy:true,maximumAge:0,timeout:120000})
    </script>"""
class Page(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def respond(self,b,typ='text/plain'):
        self.send_response(200)
        self.send_header('Content-Type',typ)
        self.send_header('Cache-Control','no-store')
        self.end_headers()
        self.wfile.write(b)
    def valid(self):
        return self.path=='/'+stamp and self.headers.get('Host')=='127.0.0.1:18762'
    def do_GET(self):
        if not self.valid():return self.send_error(404)
        print("Chrome page loaded",flush=True)
        self.respond(page(),'text/html')
    def do_POST(self):
        if not self.valid() or self.headers.get('Origin')!='http://127.0.0.1:18762':
            return self.send_error(403)
        values=json.loads(self.rfile.read(min(256,int(self.headers['Content-Length']))))
        if len(values)==1:
            msg={1:'Location permission denied',2:'Position unavailable',3:'Waiting for fix, timeout'}.get(values[0],'Unknown error')
        elif not last or time.monotonic()-last[0]>6:
            msg="Chrome responded. Waiting for a fresh GPSD fix."
        else:
            lat,lon,accuracy,t=values
            d=111320*math.hypot(lat-last[1],(lon-last[2])*math.cos(math.radians(lat)))
            msg=f"Chrome location updated. GPSD separation {d:.1f} m. Browser accuracy estimate {accuracy:.1f} m. Age {time.time()-t/1000:.1f} s."
        print(msg,flush=True)
        self.respond(msg.encode())
server=HTTPServer(('127.0.0.1',18762),Page)
threading.Thread(target=gps,daemon=True).start()
print('http://127.0.0.1:18762/'+stamp,flush=True)
server.serve_forever()
