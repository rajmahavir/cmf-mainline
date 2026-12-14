import os,time,socket,datetime,operator,functools
if any(n not in ('lo','sit0') for _,n in socket.if_nameindex()) or os.stat('/run/cmf-gps').st_uid!=os.getuid() or os.getuid()==0:
    raise SystemExit('Only run in isolated lab')
s=socket.socket(socket.AF_UNIX,socket.SOCK_DGRAM)
s.connect('/run/cmf-gps/nmea.sock')
for tick in range(41):
    if 22<=tick<32:
        time.sleep(1)
        continue
    y='0100.0000' if tick<16 else '0100.0600'
    t=datetime.datetime.now(datetime.timezone.utc)
    h=t.strftime('%H%M%S')+'.00'
    d=t.strftime('%d%m%y')
    for b in [f'GNGGA,{h},{y},N,00200.0000,W,1,08,0.90,15.0,M,0.0,M,,',
              'GNGSA,A,3,01,02,03,04,05,06,07,08,,,,,1.5,0.9,1.2,1',
              f'GNRMC,{h},A,{y},N,00200.0000,W,0.0,0.0,{d},,,A']:
        b=b.encode()
        s.send(b'$'+b+b'*%02X\r\n'%functools.reduce(operator.xor,b,0))
    time.sleep(1)
