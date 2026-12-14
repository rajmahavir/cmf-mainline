#!/usr/bin/python3 -IB
"""CMF 104k USB2 automatic role policy. Only the signed kernel module may source VBUS."""
import ctypes as ct
import os, fcntl, time, subprocess, signal, sys, hashlib
from pathlib import Path
from time import monotonic as now, sleep

ROLE=Path('/sys/class/usb_role/11201000.usb0-role-switch/role')
UDC=Path('/sys/kernel/config/usb_gadget/g1/UDC')
STATE=Path('/sys/class/udc/11201000.usb0/state')
PORT=Path('/sys/bus/usb/devices/1-1')
POWER=Path('/sys/class/power_supply/cmf-usb-input/online')
BAT=Path('/sys/class/power_supply/cmf-battery/capacity')
ACTIVE=Path('/sys/module/cmf_source/parameters/active')
RUN=Path('/run/cmf-usb-auto')
DRIVER='/opt/cmf-usb/cmf_source.ko'
SERIAL='serial-getty@ttyGS0.service'
GADGET='11201000.usb0'
DRP=0x4a
SINK=0x0a
BOOT='25d23bc99653d36e50db21ffff9df2b912186a474ff1d0d5f064e3250b00c80a'
MODULE='1b77682d99a06c2d652e2af12291659645cb4768531e349aa24a0a0bf6d436b6'
stop=False
last=''
def read(path): return path.read_text().strip()
def status(msg):
    global last
    if msg!=last:
        print(msg,flush=True)
        (RUN/'next').write_text(msg+'\n')
        (RUN/'next').replace(RUN/'state')
        last=msg

def command(*args):
    subprocess.run(args,check=True,timeout=12)
def require(v,reason):
    if not v: raise RuntimeError(reason)
class Msg(ct.Structure):
    _fields_=[('addr',ct.c_ushort),('flags',ct.c_ushort),('size',ct.c_ushort),('buf',ct.c_void_p)]
class Transfer(ct.Structure):
    _fields_=[('ptr',ct.POINTER(Msg)),('count',ct.c_uint)]
def r(reg):
    require(not ACTIVE.exists(),'source owns TCPC')
    addr=ct.c_ubyte(reg)
    result=ct.c_ubyte()
    msgs=(Msg*2)(Msg(0x4e,0,1,ct.addressof(addr)), Msg(0x4e,1,1,ct.addressof(result)))
    require(fcntl.ioctl(fd,0x707,Transfer(msgs,2))==2,'partial TCPC read')
    return result.value
def w(reg,val):
    require(not ACTIVE.exists(),'source owns TCPC')
    require(reg in (0x1a,0x23,0x8f),'unexpected register')
    require(os.write(fd,bytes([reg,val]))==2,'I2C write failed')
def source():
    return ACTIVE.exists() and read(ACTIVE)=='Y'
def wake():
    require([r(i) for i in range(4)]==[0xcf,0x29,0x75,0x63],'MT6375 identity mismatch')
    require(r(0x8f) in (0x12,0x32),'unexpected TCPC mode')
    w(0x8f,0x32)
    sleep(.055)
def sink():
    if r(0x1a)!=SINK:
        w(0x1a,SINK)
        sleep(.055)
    require(r(0x1a)==SINK,'failed to restore sink')
def pins():
    cc=r(0x1d)
    power=r(0x1e)
    mt=r(0x9f)
    fault=r(0x1f)
    sys2=r(0x90)
    if fault&0x7f or mt&4 or sys2!=3:
        print('TCPC fault',hex(fault),hex(mt),hex(sys2),flush=True)
        return 'fault'
    if power&4 or mt&32:
        return 'powered'
    if power!=8 or not mt&2:
        return 'wait'
    if cc&32: return 'looking'
    if cc in (2,6,8,9): return 'accessory'
    if cc in (0,16): return 'open'
    return 'other'
def scan():
    if r(0x1a)==DRP and r(0x1d)&32: return
    sink()
    if pins()!='open': return
    w(0x1a,DRP)
    sleep(.001)
    w(0x23,0x99)
    sleep(.08)

# MT6375 F_IAICR, 100 + (selector - 2) * 25 mA. The board's
# 5-0034 dummy client is read-only fuel gauge telemetry on this build.
MAXPOWER=UDC.parent/'configs/c.1/MaxPower'
def input_cap(ma):
    require(not ACTIVE.exists() and ma in (100,250,500),'invalid sink state')
    require(read(Path('/sys/bus/i2c/devices/5-0034/name'))=='dummy','unexpected charger owner')
    def get():
        addr=ct.c_ubyte(0x22)
        value=ct.c_ubyte()
        msgs=(Msg*2)(Msg(0x34,0,1,ct.addressof(addr)),Msg(0x34,1,1,ct.addressof(value)))
        require(fcntl.ioctl(fd,0x707,Transfer(msgs,2))==2,'input limit read failed')
        return value.value
    old=get()
    val=2+(ma-100)//25
    if old==val: return
    # Never clear ILIM_EN or override an unknown limit.
    require(old in (2,8,18,38),'unexpected charger input setting')
    buf=(ct.c_ubyte*2)(0x22,val)
    msgs=(Msg*1)(Msg(0x34,0,2,ct.addressof(buf)))
    require(fcntl.ioctl(fd,0x707,Transfer(msgs,1))==1 and get()==val,'input limit verify failed')
    print('USB input limit',ma,'mA',flush=True)

def pc_budget(state):
    if state=='configured' and read(ROLE)=='device' and read(UDC)==GADGET:
        return min(500,int(read(MAXPOWER)))
    return 100

def unbind():
    # Hang up the detached USB serial line before waiting for agetty
    # to exit. A blocking stop with the old gadget still bound can stall.
    command('systemctl','--no-block','stop',SERIAL)
    UDC.write_text('\n')
    sleep(.3)
    for _ in range(32):
        state=subprocess.check_output(['systemctl','show',SERIAL,'-p','ActiveState','--value'],text=True,timeout=4).strip()
        if state in ('inactive','failed'):
            if state=='failed':
                command('systemctl','reset-failed',SERIAL)
            return
        sleep(.2)
    raise RuntimeError('ttyGS0 did not stop')

def gadget(reset=False):
    require(not ACTIVE.exists(),'module still owns port')
    if read(ROLE)!='device':
        ROLE.write_text('device\n')
        for _ in range(40):
            if read(ROLE)=='device': break
            sleep(.05)
        require(read(ROLE)=='device','device switch timed out')
        sleep(.15)
    if read(MAXPOWER)=='250':
        reset=True
    if reset and read(UDC):
        unbind()
    if not read(UDC):
        if read(MAXPOWER)=='250':
            MAXPOWER.write_text('500\n')
        require(read(MAXPOWER)=='500','unexpected gadget power')
        UDC.write_text(GADGET+'\n')
        command('systemctl','--no-block','start',SERIAL)
    require(read(UDC)==GADGET,'unexpected USB gadget')
def host():
    if read(ROLE)=='host': return
    require(read(UDC)==GADGET,'unexpected gadget')
    command('modprobe','usb-storage')
    unbind()
    ROLE.write_text('host\n')
    for _ in range(40):
        if read(ROLE)=='host': break
        sleep(.05)
    require(read(ROLE)=='host','host switch timed out')
    sleep(.18)

def stable(kind,seconds):
    end=now()+seconds
    while now()<end:
        if stop or pins()!=kind: return False
        sleep(.04)
    return True

def wait_source():
    status('host: phone supplying 5 V, 500 mA limit')
    while not stop and source(): sleep(.18)
    if stop and source() and PORT.exists(): return
    command('rmmod','cmf_source')
    fcntl.ioctl(fd,0x703,0x4e)
    wake()
    sink()
    gadget()
    status('device: source stopped, waiting for disconnect or incoming power')
    # Do not re-energize a faulted attachment. Check for a still-connected Rd.
    sleep(.35)
    while not stop:
        if pins()=='powered': return
        scan()
        if stable('looking',.55): return
        if pins()=='accessory':
            status('device: source inhibited until unplug')
            while not stop and pins()=='accessory': sleep(.2)
        sleep(.2)

def sample_power():
    try: return read(POWER)
    except OSError: return None

def unpowered():
    if not stable('accessory',.14): return
    # A Swift with PD input can present Rd until it finishes starting.
    # Remain in device mode with Rd for the entire startup window.
    status('device: checking accessory for incoming power')
    sink()
    if not stable('open',1.65): return
    try: capacity=int(read(BAT))
    except (OSError,ValueError): capacity=0
    if sample_power()!='0' or capacity<20:
        status('device: waiting for bus discharge or battery charge')
        sleep(.5)
        return
    scan()
    until=now()+.55
    while not stop and pins()=='looking' and now()<until: sleep(.03)
    if not stable('accessory',.18): return
    sink()
    if not stable('open',.45): return
    status('detected unpowered accessory')
    host()
    if pins()=='powered':
        # Hold the current role through any late external-power transition.
        external_host()
        return
    # Hand the TCPC back in Rd mode. The module independently verifies
    # the controller, partner, safe zero voltage and host role before enable.
    sink()
    if pins()!='open':
        sleep(1)
        gadget()
        return
    res=subprocess.run(['insmod',DRIVER],timeout=10)
    if res.returncode:
        gadget()
        status('device: source refused, unplug accessory to retry')
        scan()
        while not stop and pins()=='accessory': sleep(.25)
        return
    wait_source()

def link():
    # MTU3 can retain "configured" after disconnect, even after a
    # gadget rebind. A negotiated speed confirms a live PC session.
    speed=read(STATE.with_name('current_speed')).lower()
    return read(STATE) if speed not in ('unknown','not attached','') else 'idle'

def powered():
    sink()
    input_cap(pc_budget(link()))
    if not stable('powered',.25): return
    gadget()
    status('device: external power, checking for PC')
    start=now()
    pc=False
    while not stop and pins()=='powered':
        state=link()
        input_cap(pc_budget(state))
        if state in ('configured','suspended','addressed','default'):
            if state in ('configured','suspended'):
                pc=True
                status('device: PC connected, external power')
        elif not pc and now()-start>5:
            break
        sleep(.15)
    if stop: return
    if pins()!='powered':
        sleep(.2)
        if pins()!='powered': gadget(reset=True)
        return
    if link() in ('configured','suspended','addressed','default'): return
    # A charger and a powered hub can advertise the same current. Only
    # retain host mode if a USB peripheral actually enumerates.
    status('external power: checking for USB peripheral')
    host()
    external_host()

def external_host():
    until=now()+7
    found=False
    while not stop and pins()=='powered':
        if PORT.exists():
            if not found: input_cap(500)
            found=True
            status('host: externally powered peripheral')
        elif found or now()>until:
            break
        sleep(.15)
    if stop and PORT.exists(): return
    if not stop and PORT.exists() and pins()!='powered':
        status('host: waiting for USB disconnect')
        while not stop and PORT.exists() and pins()!='powered': sleep(.1)
        if PORT.exists(): return
    gadget()
    if pins()=='powered':
        status('device: external power, no USB peripheral detected')
        while not stop and pins()=='powered':
            state=link()
            input_cap(500 if state=='idle' else pc_budget(state))
            if state in ('configured','suspended'):
                status('device: PC connected, external power')
            sleep(.25)
        if not stop: gadget(reset=True)

def run():
    if ACTIVE.exists(): wait_source()
    else: wake()
    if stop: return
    if read(ROLE)=='host' and PORT.exists():
        status('host: existing external peripheral')
        while not stop and PORT.exists(): sleep(.2)
        if stop: return
    serial_failed=subprocess.run(['systemctl','is-failed','--quiet',SERIAL]).returncode==0
    gadget(reset=serial_failed)
    while not stop:
        k=pins()
        if k=='fault':
            sink()
            status('device: controller fault, phone power inhibited')
            sleep(1)
        elif k=='powered': powered()
        elif k=='accessory': unpowered()
        elif k in ('open','looking'):
            input_cap(100)
            scan()
            status('device: waiting for USB cable')
            sleep(.12)
        else:
            status('device: waiting for stable cable state')
            sleep(.2)

def quit_signal(*_):
    global stop
    stop=True

def digest(path):
    with open(path,'rb') as f:
        h=hashlib.sha256()
        for data in iter(lambda:f.read(1048576),b''): h.update(data)
        return h.hexdigest()

if __name__=='__main__':
    signal.signal(signal.SIGTERM,quit_signal)
    signal.signal(signal.SIGINT,quit_signal)
    require(digest(DRIVER)==MODULE,'module changed')
    for _ in range(90):
        if stop: sys.exit(0)
        if all(p.exists() for p in (ROLE,UDC,STATE,POWER,BAT,Path('/dev/i2c-5'),Path('/dev/disk/by-partlabel/boot_a'))) and (read(UDC)==GADGET or read(ROLE)=='host'): break
        sleep(1)
    else: raise RuntimeError('USB devices not ready')
    require(digest('/dev/disk/by-partlabel/boot_a')==BOOT,'unqualified boot')
    lock=open('/run/lock/cmf-usb.lock','a')
    fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
    fd=os.open('/dev/i2c-5',os.O_RDWR)
    # The source module owns this address while loaded. Do not access
    # it from this process until the module relinquishes it.
    if not ACTIVE.exists(): fcntl.ioctl(fd,0x703,0x4e)
    try:
        run()
    finally:
        if not ACTIVE.exists():
            if [r(i) for i in range(4)]==[0xcf,0x29,0x75,0x63]:
                sink()
                w(0x8f,0x12)
            if not PORT.exists(): gadget()
        os.close(fd)
