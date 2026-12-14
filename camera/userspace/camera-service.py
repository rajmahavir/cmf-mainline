#!/usr/bin/python3
"""Systemd socket activation and phone-local admission for CMF Camera."""

import asyncio
import fcntl
import importlib.util
import json
import os
from pathlib import Path
import re
import signal
import socket
import tempfile
import time
import sys

# Isolated Python does not add the script directory to sys.path.
spec = importlib.util.spec_from_file_location('camera_broker', Path(__file__).with_name('camera-broker.py'))
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)

spec = importlib.util.spec_from_file_location('camera_floor', Path(__file__).with_name('camera-floor.py'))
floor_policy = importlib.util.module_from_spec(spec)
spec.loader.exec_module(floor_policy)

CONFIG = Path('/etc/cmf-camera/broker.conf')
CONTROL = core.RUN_DIR / 'control.sock'
BOOT_ID = Path('/proc/sys/kernel/random/boot_id')
BOOT_IMAGE = '/dev/disk/by-partlabel/boot_a'
RELEASE = '7.2.0-cmf-wifi-pmic-camera-m3+'
IMAGE_SHA256 = 'f75ac40ad909be23a782f815ce5f4697292be167a09deee790ca2b2ecb6c2ed5'
TRACK_B_IMAGE_SHA256 = '71ff9b4578ca429c3c2ec13ab6747f8f62a2bc676c9756f633249f2ecdd03137'
STAGE104_IMAGE_SHA256 = 'b0b0fc1e259a6cf0bf754e51cf1c9ea6e1c2aab050b304916a0e05f00db02eb0'
STAGE104B_IMAGE_SHA256 = '882e7a274940eb1a38a2d99d7ef36a55dcffec6837de6b5cb5315977f7bd29ed'
STAGE104C_IMAGE_SHA256 = '7078239f0b486fcb055bd05516a7684546172f967965c6edda8816181820b977'
STAGE104D_IMAGE_SHA256 = 'de62627a326ef00f4aa7ce81ba0ae1b86216921663dba5b19e54cb920256a457'
STAGE104F_IMAGE_SHA256 = '1bdc876c05b92cc011adcf419036d5c68cc15792f0d3ed95d706a3625ecbb3c7'
STAGE104G_IMAGE_SHA256 = '6ece7020c4a3b91ae78a84604dfc9c533aad6788428e021d6a426f8b42007ca4'
STAGE104I_IMAGE_SHA256 = 'ec3a84a271435af650af8d1097293320b0a87f2dfda81a5f36ff0ea5b4bf090f'
STAGE104E_IMAGE_SHA256 = '6e6609fa60b5a7b46734f7abc45c3361414568c0f3a6de3df63a425a8bd3abbb'
# Stage 105 R3: the approved images and their capabilities live in one root-owned
# list shared with the broker (and through it the probe) and gate.sh. The constants
# above are kept for reference and tests only.
APPROVED_BOOTS = Path('/etc/cmf-camera/approved-boots')
BOOT_CAPABILITIES = {'camsv', 'yuv', 'raw-exclusion'}


def load_approved_boots(path=APPROVED_BOOTS):
    """Return {sha256: frozenset(capabilities)} from the approved-boots list."""
    core.lock_down(path)
    info = path.lstat()
    if not path.is_file() or info.st_mode & 0o077 or info.st_size > 4096:
        raise RuntimeError(f'Untrusted approved-boots list: {path}')
    approved = {}
    for line in path.read_text().splitlines():
        line = line.split('#', 1)[0].strip()
        if not line:
            continue
        fields = line.split()
        if (len(fields) != 3 or not re.fullmatch(r'[0-9a-f]{64}', fields[0])):
            raise RuntimeError(f'Malformed approved-boots line: {line!r}')
        caps = frozenset(fields[2].split(','))
        if not caps or not caps <= BOOT_CAPABILITIES:
            raise RuntimeError(f'Unknown capability in approved-boots line: {line!r}')
        approved[fields[0]] = caps
    if not approved:
        raise RuntimeError('Empty approved-boots list')
    return approved
RAW_EXCLUSION_NODE = '/dev/cmf-camera-exclusion'
RAW_EXCLUSION_PENDING = ord('C') << 8
RAW_EXCLUSION_CLEAN = RAW_EXCLUSION_PENDING | 1
LOGIN = 'org.freedesktop.login1'
MANAGER = LOGIN + '.Manager'
MANAGER_PATH = '/org/freedesktop/login1'
SEAT_PATH = MANAGER_PATH + '/seat/seat0'
SESSION = LOGIN + '.Session'
PROPERTIES = 'org.freedesktop.DBus.Properties'
IDLE_SECONDS = 2.0


def read_mode(path=CONFIG):
    if not path.is_file():
        raise ValueError('broker.conf must be a regular file')
    value = path.read_text().strip()
    if value not in ('trial', 'standalone'):
        raise ValueError('broker.conf must contain trial or standalone')
    return value


def atomic_json(path, value):
    with tempfile.NamedTemporaryFile(mode='w', dir=path.parent, delete=False) as out:
        temp = Path(out.name)
        try:
            json.dump(value, out)
            out.close()
            os.replace(temp, path)
        finally:
            temp.unlink(missing_ok=True)


class BootApproval:
    def __init__(self, directory, boot_id=BOOT_ID, kernel_release=lambda: os.uname().release):
        self.cache = directory / 'boot-verified.json'
        self.boot_id = boot_id
        self.kernel_release = kernel_release
        self.image_sha256 = None
        self.capabilities = frozenset()

    async def verify(self, read_image_hash):
        approved = load_approved_boots()
        boot = self.boot_id.read_text().strip()
        if not re.fullmatch(r'[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}', boot):
            raise RuntimeError('Invalid running boot ID')
        release = self.kernel_release()
        if release != RELEASE:
            raise RuntimeError(f'Unsupported running kernel release {release}')
        expected = {'boot_id': boot, 'release': release}
        try:
            saved = json.loads(self.cache.read_text())
        except FileNotFoundError:
            saved = None
        if any(saved == {**expected, 'image_sha256': digest}
               for digest in approved):
            self.image_sha256 = saved['image_sha256']
            self.capabilities = approved[self.image_sha256]
            core.log(f'Boot approval reused for {boot}')
            return boot
        image_hash = await read_image_hash()
        if image_hash not in approved:
            raise RuntimeError('Unapproved boot_a image hash')
        atomic_json(self.cache, {**expected, 'image_sha256': image_hash})
        self.image_sha256 = image_hash
        self.capabilities = approved[image_hash]
        core.log(f'Boot image and release verified for {boot}')
        return boot


class LeaseState:
    def __init__(self, directory):
        self.active = directory / 'active'
        self.retained = directory / 'retained'
        self.floor_pending = directory / 'cpu-floor.json'
        self.floor_trial = directory / 'cpu-floor-next.conf'

    def held(self):
        return self.active.exists() or self.retained.exists() or self.floor_pending.exists()

    def begin(self, boot, nonce):
        with self.active.open('x') as file:
            json.dump({'boot_id': boot, 'nonce': nonce}, file)

    def finish(self):
        self.active.unlink()


def accept_listener(environ, expected_path):
    if (environ.get('LISTEN_PID'), environ.get('LISTEN_FDS'), environ.get('LISTEN_FDNAMES')) != (
        str(os.getpid()), '1', 'control',
    ):
        raise RuntimeError('Expected the cmf-camera.socket listener on fd 3')
    listener = socket.socket(fileno=3)
    if (listener.family != socket.AF_UNIX or listener.type != socket.SOCK_STREAM
            or listener.getsockname() != str(expected_path)
            or not listener.getsockopt(socket.SOL_SOCKET, socket.SO_ACCEPTCONN)):
        listener.close()
        raise RuntimeError('Inherited camera listener has the wrong address or type')
    os.set_inheritable(listener.fileno(), False)
    return listener


class LoginGuard:
    """Watch the physical Phosh session and hold a logind sleep-delay FD until release."""

    def __init__(self, lease):
        from gi.repository import Gio, GLib
        self.Gio, self.GLib = Gio, GLib
        self.lease = lease
        self.conn = Gio.bus_get_sync(Gio.BusType.SYSTEM)
        self.subscriptions = []
        self.task = None
        self.fd = None
        self.session_id = None
        self.session_path = None
        self.budget = 4.0

    def call(self, path, interface, method, sig=None, args=()):
        parameters = self.GLib.Variant(sig, args) if sig else None
        return self.conn.call_sync(
            LOGIN, path, interface, method, parameters, None,
            self.Gio.DBusCallFlags.NO_AUTO_START, 700, None,
        ).unpack()

    def prop(self, path, interface, name):
        return self.call(path, PROPERTIES, 'Get', '(ss)', (interface, name))[0]

    def watch(self, sender, interface, signal_name, path=None, arg0=None):
        self.subscriptions.append(self.conn.signal_subscribe(
            sender, interface, signal_name, path, arg0, self.Gio.DBusSignalFlags.NONE,
            self.event, None,
        ))

    def event(self, _connection, _sender, path, interface, signal_name, value, *_unused):
        fields = value.unpack()
        if interface == MANAGER and signal_name == 'PrepareForSleep':
            if fields == (True,):
                self.lease.revoke('SUSPEND')
        elif interface == 'org.freedesktop.DBus' and signal_name == 'NameOwnerChanged':
            if fields[0] == LOGIN and fields[1]:
                self.lease.revoke('STOP')
        elif path == self.session_path:
            if interface == SESSION and signal_name == 'Lock':
                self.lease.revoke('LOCK')
            elif interface == PROPERTIES and fields[0] == SESSION:
                changed, invalidated = fields[1:]
                if (changed.get('LockedHint') is True or changed.get('Active') is False
                        or {'LockedHint', 'Active'}.intersection(invalidated)):
                    self.lease.revoke('LOCK')
        elif path == SEAT_PATH and interface == PROPERTIES and fields[0] == LOGIN + '.Seat':
            changed, invalidated = fields[1:]
            if ('ActiveSession' in invalidated or ('ActiveSession' in changed
                and changed['ActiveSession'] != (self.session_id, self.session_path))):
                self.lease.revoke('LOCK')

    def dispatch(self):
        context = self.GLib.MainContext.default()
        while context.pending():
            context.iteration(False)
        if self.conn.is_closed():
            self.lease.revoke('STOP')

    async def pump(self):
        while True:
            self.dispatch()
            await asyncio.sleep(0.025)

    def verify(self):
        seat = self.prop(SEAT_PATH, LOGIN + '.Seat', 'ActiveSession')
        details = self.call(self.session_path, PROPERTIES, 'GetAll', '(s)', (SESSION,))[0]
        if (seat != (self.session_id, self.session_path)
                or details.get('User', (None,))[0] != 1000
                or details.get('Type') != 'wayland'
                or details.get('Active') is not True or details.get('Remote') is not False
                or details.get('LockedHint') is not False):
            raise RuntimeError('No active unlocked local Phosh Wayland session')
        if self.prop(MANAGER_PATH, MANAGER, 'PreparingForSleep'):
            self.lease.revoke('SUSPEND')
        self.dispatch()
        if self.lease.revoked.is_set():
            raise RuntimeError('Camera session is locking or sleeping')

    def start(self):
        self.session_id, self.session_path = self.prop(SEAT_PATH, LOGIN + '.Seat', 'ActiveSession')
        if not self.session_id or self.session_path == '/':
            raise RuntimeError('No active session on seat0')
        self.watch(LOGIN, SESSION, 'Lock', self.session_path)
        self.watch(LOGIN, PROPERTIES, 'PropertiesChanged', self.session_path)
        self.watch(LOGIN, PROPERTIES, 'PropertiesChanged', SEAT_PATH)
        self.watch(LOGIN, MANAGER, 'PrepareForSleep', MANAGER_PATH)
        self.watch('org.freedesktop.DBus', 'org.freedesktop.DBus', 'NameOwnerChanged',
                   '/org/freedesktop/DBus', LOGIN)
        delay = self.prop(MANAGER_PATH, MANAGER, 'InhibitDelayMaxUSec') / 1_000_000
        self.budget = min(4.0, delay - 0.5)
        if self.budget <= 0:
            raise RuntimeError('logind provides no usable sleep-delay interval')
        answer, descriptors = self.conn.call_with_unix_fd_list_sync(
            LOGIN, MANAGER_PATH, MANAGER, 'Inhibit',
            self.GLib.Variant('(ssss)', ('sleep', 'cmf-camera', 'Release camera before suspend', 'delay')),
            self.GLib.VariantType.new('(h)'), self.Gio.DBusCallFlags.NO_AUTO_START, 700, None, None,
        )
        self.fd = descriptors.get(answer.unpack()[0])
        os.set_inheritable(self.fd, False)
        self.verify()
        self.task = asyncio.create_task(self.pump())

    def close(self):
        if self.task:
            self.task.cancel()
        for subscription in self.subscriptions:
            self.conn.signal_unsubscribe(subscription)
        if self.fd is not None:
            os.close(self.fd)
            self.fd = None


class RawExclusion:
    def __init__(self, yuv=False):
        self.fd = os.open(RAW_EXCLUSION_NODE, os.O_RDWR | os.O_CLOEXEC)
        try:
            fcntl.ioctl(self.fd, RAW_EXCLUSION_PENDING + (2 if yuv else 0))
        except BaseException:
            os.close(self.fd)
            raise

    def close(self, clean):
        try:
            if clean:
                fcntl.ioctl(self.fd, RAW_EXCLUSION_CLEAN)
        finally:
            os.close(self.fd)


class Admission:
    def __init__(self, hardware, approval, state, guard_factory=LoginGuard, *, floor=None, floors=None):
        self.hardware = hardware
        self.approval = approval
        self.state = state
        self.guard_factory = guard_factory
        self.guard = None
        self.journaled = False
        self.raw_exclusion = None
        self.runtime_verified = False
        self.floor, self.floors = floor, floors

    @property
    def release_budget(self):
        return self.guard.budget if self.guard else 4.0

    async def image_hash(self):
        return (await self.hardware.command('/usr/bin/sha256sum', BOOT_IMAGE, limit=6)).split()[0]

    async def admit(self, lease):
        boot = await self.approval.verify(self.image_hash)
        if lease.yuv and 'yuv' not in self.approval.capabilities:
            raise RuntimeError('YUV lease requires an approved image with the yuv capability')
        if not lease.yuv and 'camsv' not in self.approval.capabilities:
            raise RuntimeError('CAMSV lease requires an approved image with the camsv capability')
        if not self.runtime_verified:
            self.hardware.verify_runtime()
            self.runtime_verified = True
        self.guard = self.guard_factory(lease)
        self.guard.start()
        self.hardware.environment.update(CMF_CAMERA_BOOT_ID=boot, CMF_CAMERA_SESSION=self.guard.session_id)
        if 'raw-exclusion' in self.approval.capabilities:
            self.raw_exclusion = RawExclusion(lease.yuv)
        self.state.begin(boot, lease.nonce)
        self.journaled = True
        if self.floor:
            self.floor.apply(lease.nonce, self.lease_floors(lease.nonce))

    def lease_floors(self, nonce):
        trial = self.state.floor_trial
        try:
            age = time.time() - trial.lstat().st_mtime
        except FileNotFoundError:
            return self.floors
        core.lock_down(trial)
        if not trial.is_file():
            raise RuntimeError('CPU floor trial must be a regular file')
        try:
            if 0 <= age <= 60:
                chosen = floor_policy.read_floors(trial)
                core.log(f'{nonce} cpu-floor consumed one-lease trial')
                return chosen
            core.log(f'{nonce} cpu-floor discarded expired one-lease trial')
            return self.floors
        finally:
            trial.unlink()


    def verify_session(self):
        self.guard.verify()

    def release_floor(self):
        if self.floor:
            try:
                self.floor.restore()
            except Exception as exc:
                # Try again in finish. Never bypass camera teardown on a CPU I/O error.
                core.log(f'CPU floor restore will retry at lease finish: {exc}')

    def finish(self, retained):
        clean = False
        try:
            if self.floor:
                self.floor.restore()
            if self.journaled and not retained:
                clean = True
        finally:
            self.journaled = False
            try:
                if self.guard:
                    self.guard.close()
                    self.guard = None
            finally:
                if self.raw_exclusion:
                    exclusion, self.raw_exclusion = self.raw_exclusion, None
                    exclusion.close(clean)
        if clean:
            self.state.finish()


async def run_listener(listener, broker, ack_path, idle_seconds=IDLE_SECONDS):
    loop = asyncio.get_running_loop()
    clients = 0
    last = loop.time()

    async def connection(reader, writer):
        nonlocal clients, last
        clients += 1
        try:
            await broker.connection(reader, writer)
        finally:
            clients -= 1
            last = loop.time()

    server = await asyncio.start_unix_server(connection, sock=listener, limit=128, cleanup_socket=False)
    ack_server = None
    try:
        if os.path.lexists(ack_path):
            existing = ack_path.lstat()
            if not ack_path.is_socket() or ack_path.is_symlink() or existing.st_uid != 0:
                raise RuntimeError('Unexpected trial acknowledgement path')
            ack_path.unlink()
        if broker.mode == 'trial':
            ack_server = await asyncio.start_unix_server(
                broker.acknowledge, path=ack_path, limit=128, start_serving=False,
            )
            ack_path.chmod(0o600)
            await ack_server.start_serving()
        core.log(f'Camera socket serving in {broker.mode} mode')
        while not broker.shutdown.is_set():
            if not clients and loop.time() - last >= idle_seconds:
                core.log('Camera service idle exit')
                break
            await asyncio.sleep(0.05)
    finally:
        server.close()
        if ack_server:
            ack_server.close()
        broker.shutdown.set()
        await broker.idle.wait()
        await server.wait_closed()
        if ack_server:
            await ack_server.wait_closed()


async def serve():
    import pwd

    core.lock_down(CONFIG)
    core.lock_down(core.RUN_DIR)
    pwd.getpwuid(1000)  # the reviewed client is the Phosh user (UID 1000)
    mode = read_mode()
    listener = accept_listener(os.environ, CONTROL)
    hardware = core.TrialHardware(standalone=mode == 'standalone')
    state = LeaseState(core.RUN_DIR)
    cpu_floor = None
    floors = None
    if mode == 'standalone':
        core.lock_down(floor_policy.CONFIG)
        floors = floor_policy.read_floors(floor_policy.CONFIG)
        cpu_floor = floor_policy.CpuFloor(state.floor_pending, atomic_json, core.log)
    policy = Admission(hardware, BootApproval(core.RUN_DIR), state, floor=cpu_floor, floors=floors)
    broker = core.Broker(hardware, 1000, 0, mode=mode, policy=policy)
    broker.retained = state.held()
    if broker.retained:
        core.log('Camera retained state or interrupted lease. Restart required or root review.')
    for sig in (signal.SIGINT, signal.SIGTERM):
        asyncio.get_running_loop().add_signal_handler(sig, broker.shutdown.set)
    await run_listener(listener, broker, core.RUN_DIR / 'ack.sock')


async def clear_latch():
    # Do not clear an uncertain lease while it can still be observed by the broker.
    for unit in ('cmf-camera.socket', 'cmf-camera.service'):
        status = await asyncio.create_subprocess_exec(
            '/usr/bin/systemctl', 'is-active', '--quiet', unit,
        )
        if await status.wait() == 0:
            raise RuntimeError('Stop cmf-camera.socket and cmf-camera.service before clearing the latch')
    if not core.RUN_DIR.exists():
        return
    core.lock_down(core.RUN_DIR)
    state = LeaseState(core.RUN_DIR)
    if not state.held():
        return
    hardware = core.TrialHardware()
    approval = BootApproval(core.RUN_DIR)
    policy = Admission(hardware, approval, state)
    hardware.environment['CMF_CAMERA_BOOT_ID'] = await approval.verify(policy.image_hash)
    await clear_after_postflight(state, hardware)
    (core.RUN_DIR / 'ack.sock').unlink(missing_ok=True)
    core.log('Camera latch cleared after safe postflight')


async def clear_after_postflight(state, hardware):
    if state.floor_pending.exists():
        raise RuntimeError('Restore the pending CPU floor before clearing the camera latch')
    await hardware.gate('postflight', limit=5)
    for name in (state.retained, state.active):
        name.unlink(missing_ok=True)


def floor_maintenance(boot_reset):
    state = LeaseState(core.RUN_DIR)
    floor = floor_policy.CpuFloor(state.floor_pending, atomic_json, core.log)
    if core.RUN_DIR.exists():
        core.lock_down(core.RUN_DIR)
    if state.floor_pending.exists():
        core.lock_down(state.floor_pending)
    if boot_reset:
        if state.held():
            raise RuntimeError('Camera state present during boot CPU reset')
        floor.reset_boot_floor()
    else:
        floor.restore()


if __name__ == '__main__':
    if os.geteuid() != 0:
        sys.exit('Camera service requires root')
    os.umask(0o077)
    if sys.argv[1:] == ['--socket']:
        asyncio.run(serve())
    elif sys.argv[1:] == ['--clear-latch']:
        asyncio.run(clear_latch())
    elif sys.argv[1:] == ['--reset-floor']:
        floor_maintenance(boot_reset=True)
    elif sys.argv[1:] == ['--recover-floor']:
        floor_maintenance(boot_reset=False)
    else:
        sys.exit('Use --socket, --clear-latch, --reset-floor or --recover-floor')
