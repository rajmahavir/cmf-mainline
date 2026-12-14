#!/usr/bin/python3 -I
"""Dedicated Chrome GPS profile. Private inherited pipes, no debugging port."""
import dbus, json, math, os, select, socket, sys, threading, time
from pathlib import Path

sample=None
def gps():
    global sample
    while True:
        try:
            with socket.create_connection(('127.0.0.1',2947),5) as s:
                s.sendall(b'?WATCH={"enable":true,"json":true};\n')
                for row in s.makefile():
                    d=json.loads(row)
                    if d.get('class')=='TPV':
                        sample=(time.monotonic(),d) if d.get('mode',0)>=2 else None
        except (OSError,ValueError):
            pass
        sample=None
        time.sleep(1)

def positions():
    global current
    service='org.freedesktop.GeoClue2'
    i=service+'.Client'
    while True:
        client=None
        try:
            bus=dbus.SystemBus(private=True)
            obj=lambda path:bus.get_object(service,path)
            manager=dbus.Interface(obj('/org/freedesktop/GeoClue2/Manager'),service+'.Manager')
            client=obj(manager.GetClient())
            p=dbus.Interface(client,'org.freedesktop.DBus.Properties')
            p.Set(i,'DesktopId',dbus.String('cmf-gps-chrome'))
            p.Set(i,'RequestedAccuracyLevel',dbus.UInt32(8))
            dbus.Interface(client,i).Start()
            while p.Get(i,'Active'):
                path=p.Get(i,'Location')
                snap=sample
                pos={}
                if path!='/' and snap and time.monotonic()-snap[0]<4:
                    loc=dbus.Interface(obj(path),'org.freedesktop.DBus.Properties').GetAll(service+'.Location')
                    lat,lon=map(float,(loc['Latitude'],loc['Longitude']))
                    d=snap[1]
                    delta=111320*math.hypot(lat-d['lat'],(lon-d['lon'])*math.cos(math.radians(lat)))
                    if -1<time.time()-loc['Timestamp'][0]<5 and delta<50:
                        acc=float(loc['Accuracy'])
                        if acc<=0:
                            acc=float(d.get('eph') or max(d.get('epx',0),d.get('epy',0)) or 50)
                        pos=dict(latitude=lat,longitude=lon,accuracy=max(1,acc))
                current=(time.monotonic(),pos)
                time.sleep(0.8)
        except (dbus.DBusException,KeyError,TypeError,ValueError) as e:
            print('GeoClue waiting',type(e).__name__,flush=True)
        finally:
            current=(0,{})
            if client is not None:
                try: dbus.Interface(client,i).Stop()
                except dbus.DBusException: pass
        time.sleep(15)

current=(0,{})
def fix():
    stamp,data=current
    return data if time.monotonic()-stamp<3 else {}

def main():
    if os.getuid()==0: raise SystemExit('Launch as desktop user')
    profile=Path.home()/'.config'/'cmf-gps-chrome'
    profile.mkdir(mode=0o700,parents=True,exist_ok=True)
    chrome='/opt/google/chrome/google-chrome'
    args=[chrome,'--user-data-dir='+str(profile),'--remote-debugging-pipe','--no-first-run',
          '--enable-wayland-ime','--wayland-text-input-version=3',
          '--no-default-browser-check','--ozone-platform='+('wayland' if os.getenv('WAYLAND_DISPLAY') else 'x11'),
          '--class=cmf-gps-chrome','--start-maximized','--touch-events=enabled','--disable-background-mode',
          '--disable-session-crashed-bubble']
    url=sys.argv[1] if len(sys.argv)>1 and sys.argv[1].startswith('http://127.0.0.1:18762/') else 'https://www.google.com/maps'
    args.append('--password-store=basic')
    if os.environ.get('CMF_PRIVATE_LAB')!='1': args.append('--incognito')
    args.append(url)
    r,w=os.pipe()
    rx,tx=os.pipe()
    pid=os.posix_spawn(chrome,args,os.environ,file_actions=[(os.POSIX_SPAWN_DUP2,r,3),(os.POSIX_SPAWN_DUP2,tx,4)])
    os.close(r); os.close(tx)
    seq=0
    def send(method,params,session=None):
        nonlocal seq
        seq+=1
        m={'id':seq,'method':method,'params':params}
        if session: m['sessionId']=session
        os.write(w,json.dumps(m,allow_nan=False).encode()+b'\0')
    sessions=set()
    send('Target.setAutoAttach',dict(autoAttach=True,waitForDebuggerOnStart=True,flatten=True,filter=[{'type':'page'}]))
    buf=b''
    update=0
    last=None
    refreshed=0
    started=False
    try:
        while True:
            if select.select([rx],[],[],0.25)[0]:
                block=os.read(rx,65536)
                if not block: break
                buf+=block
                while b'\0' in buf:
                    row,buf=buf.split(b'\0',1)
                    msg=json.loads(row)
                    p=msg.get('params',{})
                    if msg.get('method')=='Target.attachedToTarget':
                        sid=p['sessionId']
                        sessions.add(sid)
                        send('Emulation.setGeolocationOverride',fix(),sid)
                        send('Runtime.runIfWaitingForDebugger',{},sid)
                        if not started:
                            started=True
                            for target in (gps,positions): threading.Thread(target=target,daemon=True).start()
                            print('GPS profile connected',flush=True)
                    elif msg.get('method')=='Target.detachedFromTarget':
                        sessions.discard(p['sessionId'])
                    elif 'error' in msg:
                        print('Browser command error',msg['error']['code'],flush=True)
            if time.monotonic()>=update:
                data=fix()
                if data!=last or (data and time.monotonic()-refreshed>12):
                    for sid in sessions: send('Emulation.setGeolocationOverride',data,sid)
                    refreshed=time.monotonic()
                    last=data
                    print('GPS fix active' if data else 'Waiting for GPS fix',flush=True)
                update=time.monotonic()+0.5
    except (BrokenPipeError,ConnectionResetError):
        pass
    os.waitpid(pid,0)

if __name__=='__main__': main()
