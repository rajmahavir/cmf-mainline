#!/usr/bin/python3
"""Forward the private HAL feed to gpsd through a raw pseudo-terminal."""
import os, socket, tty, pty, time
from pathlib import Path
base = Path('/run/cmf-gps')
feed = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
feed.bind(str(base/'nmea.sock'))
os.chmod(base/'nmea.sock', 0o600)
master, slave = pty.openpty()
tty.setraw(slave)
os.set_blocking(master, False)
os.symlink(os.ttyname(slave), base/'receiver')
with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as notify:
    notify.sendto(b'READY=1', os.environ['NOTIFY_SOCKET'].replace('@','\0',1))
while True:
    line=feed.recv(256)
    if not (line.startswith(b'$') and line.endswith(b'\r\n')):
        continue
    try:
        os.write(master,line)
    except BlockingIOError:
        pass
