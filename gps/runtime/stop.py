#!/usr/bin/python3
"""Ask the runner to stop mnld before the namespace owner unmounts its files."""
import os,signal,sys,time
from pathlib import Path
base=Path('/sys/fs/cgroup/system.slice/cmf-mnld.service/cgroup.procs')
main=Path('/proc')/sys.argv[1]
for pid in base.read_text().splitlines():
    try:
        fd=os.pidfd_open(int(pid))
        try:
            args=(Path('/proc')/pid/'cmdline').read_bytes().split(b'\0')
            if args[:3]==[b'python3',b'./run-mnld.py',b'/run/cmf-g1-bionic.live/root']:
                signal.pidfd_send_signal(fd,signal.SIGTERM)
                break
        finally:
            os.close(fd)
    except ProcessLookupError:
        continue
    except FileNotFoundError:
        continue
for _ in range(130):
    if not main.exists():break
    time.sleep(0.1)
