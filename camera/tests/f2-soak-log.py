#!/usr/bin/python3
"""Stage 105 F2.5 soak logger (root). Every INTERVAL s for DURATION s: gpu-thermal,
total CPU busy %, per-process CPU % (snapshot, bridge, phoc, pipewire, wireplumber),
battery, and whether the broker lease is still active. One JSON line per sample."""
import json, os, sys, time

duration, interval = float(sys.argv[1]), float(sys.argv[2])
HZ = os.sysconf('SC_CLK_TCK')
NAMES = {'snapshot', 'cmf-camera-brid', 'phoc', 'pipewire', 'wireplumber', 'phosh'}

def rd(p, d=None):
    try:
        with open(p) as f: return f.read().strip()
    except OSError: return d

def cpu_total():
    v = list(map(int, rd('/proc/stat').split('\n')[0].split()[1:]))
    return sum(v), v[3] + v[4]

def procs():
    out = {}
    for pid in filter(str.isdigit, os.listdir('/proc')):
        s = rd(f'/proc/{pid}/stat')
        if not s: continue
        comm = s[s.index('(') + 1:s.rindex(')')]
        if comm in NAMES:
            f = s[s.rindex(')') + 2:].split()
            out[comm] = out.get(comm, 0) + int(f[11]) + int(f[12])
    return out

t0 = time.monotonic(); tot0, idle0 = cpu_total(); p0 = procs(); w0 = t0
while True:
    time.sleep(interval)
    now = time.monotonic()
    tot1, idle1 = cpu_total(); p1 = procs(); dt = now - w0
    busy = 100.0 * (1 - (idle1 - idle0) / max(1, tot1 - tot0))
    per = {k: round(100.0 * (p1[k] - p0.get(k, p1[k])) / HZ / dt, 1) for k in p1}
    print(json.dumps(dict(
        t=round(now - t0), gpu_c=int(rd('/sys/class/thermal/thermal_zone0/temp', 0)) / 1000,
        cpu_busy=round(busy, 1), ncpu=os.cpu_count(), proc_cpu=per,
        batt=rd('/sys/class/power_supply/cmf-battery/capacity'),
        batt_ma=round(int(rd('/sys/class/power_supply/cmf-battery/current_now', 0)) / 1000),
        active=os.path.exists('/run/cmf-camera/active'),
        retained=os.path.exists('/run/cmf-camera/retained'),
        video0=os.path.exists('/dev/video0'))), flush=True)
    tot0, idle0, p0, w0 = tot1, idle1, p1, now
    if now - t0 >= duration: break
