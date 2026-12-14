#!/usr/bin/python3
"""One CP40 camera lease with a root-only, per-lease receiver acknowledgement."""

import asyncio
import hashlib
import json
import os
import pwd
from pathlib import Path
import re
import secrets
import signal
import socket
import stat
import struct
import sys


PREFIX = Path('/opt/cmf-camera')
RUN_DIR = Path('/run/cmf-camera')
GATES = PREFIX / 'libexec/camera-gates.sh'
MEDIA = ('mc', 'videodev', 'v4l2_async', 'v4l2_fwnode')
APPROVED = {
    'videobuf2_common': 'cdd20403e9c24d07dd8aa68a62a2cee7a063f97aa8679d80dc52c88b42f7f621',
    'videobuf2_v4l2': '011727aca67105a4936c4e55cabc65599ad7db9335909264754748646d1f084c',
    'gc16b3c': 'e401bea8c73b20c5d34dd6eb41ddc9d2ee8612770f3fe2c0c85d1c211564221d',
    'cmf_camsv_video': '50afe9d20e92e5a824485da09498163cbebf7dda9943d5a8ededce3851ead4d7',
}
YUV_MODULE = 'cmf_yuva_probe'
YUV_APPROVED = {name: digest for name, digest in APPROVED.items() if name != 'cmf_camsv_video'}
YUV_APPROVED[YUV_MODULE] = '333721f00d09019be7d713e0b063574d11a5c3379848e7fba2b6e023d499a24a'
# Stage 105 R3: the probe reads the approved boot images from this list.
APPROVED_BOOTS = Path('/etc/cmf-camera/approved-boots')
YUV_FLAGS = ('arm=1 variant=23 imgo_sel=2 q2_trace=1 larb_tag=1 dense_trace=1 '
             'imgo_payload=1 imgo_full=1 am63_route=1 am64_apb_vote=1 am65_credit_trace=1 '
             'am66_export=1 am67_post_vf=1 am68_stream=1 am69_one_ahead=1 am70_copy=1 '
             'am72_irq=1 am72b_wb=1 am72c_long=1 am72d_kick=1 am73_v4l2=1 '
             'am74_restart=1 yuv_credit=3').split()
YUV_INPUTS = {
    'dm_file': ('dm.bin', 160, '5e98aac4f5b9d36732d62c130592b6d89f76b3116878f829434d304e69f17002'),
    'replay_file': ('replay.bin', 1264, '1dace396234d2df577af7c3f014c6f7e902870bf634bb7f9d39099b1a49290c5'),
    'init_file': ('init.bin', 452, '23dfe1c3323f1516cf2ad703064387aad839d948f241386791e6ed6a80acc38a'),
    'image_file_path': ('s.bin', 13324, 'bb200b594a63d1f8430b0335ef82771f510c4fd7c9fa3fc560fcb4fc33e6925b'),
    'stats_file': ('stats.bin', 252, 'eaec910a3dd13664b00c773e5f6549d4a2390ead87fe1067dfe32e937418d969'),
}
SUPPLIERS = {
    'mt6319_vmm_regulator': '41c9eec99b9eeec7d8a0106f2949cd948a1f830f9847b8eb5d1267092fa4de2e',
    'clk_mt6878_cam': 'dc5b1827818e0b57ed40885d1062345f3fe3de7b823ae26f77d66ba583a622a7',
}
LOAD_ORDER = (*MEDIA, *APPROVED)  # Lease-scoped modules only.
SUPPLIER_SECONDS = 10
SUPPLIER_POLL_SECONDS = 0.1
ENV = {'PATH': '/usr/sbin:/usr/bin:/sbin:/bin', 'LC_ALL': 'C', 'SYSTEMD_COLORS': '0'}
START_SECONDS = 10
ATTENTION = b'ERROR Camera needs attention, restart the phone.\n'


def log(message):
    print(message, flush=True)


def credential_uid(writer):
    sock = writer.get_extra_info('socket')
    return struct.unpack('3i', sock.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))[1]


async def reply(writer, message):
    if writer.is_closing():
        return False
    try:
        writer.write(message)
        await asyncio.wait_for(writer.drain(), 0.25)
        return True
    except (OSError, TimeoutError):
        return False


async def close_stream(writer):
    writer.close()
    try:
        await asyncio.wait_for(writer.wait_closed(), 0.25)
    except (OSError, TimeoutError):
        pass


class SupplierError(RuntimeError):
    def __init__(self, code, message):
        self.code = code
        self.message = message
        super().__init__(f'{code}: {message}')


class Lease:
    def __init__(self, yuv=False):
        self.yuv = yuv
        self.nonce = secrets.token_hex(16)
        self.ack = asyncio.Event()
        self.awaiting_ack = False
        self.revoked = asyncio.Event()
        self.reason = 'STOP'
        self.hardware_started = False

    def revoke(self, reason):
        self.reason = reason
        self.revoked.set()


class Broker:
    def __init__(self, hardware, client_uid, admin_uid, deadline=START_SECONDS, *, mode='trial', policy=None):
        self.hardware = hardware
        self.client_uid = client_uid
        self.admin_uid = admin_uid
        self.deadline = deadline
        self.mode = mode
        self.policy = policy
        self.lease = None
        self.retained = False
        self.shutdown = asyncio.Event()
        self.idle = asyncio.Event()
        self.idle.set()

    async def acknowledge(self, reader, writer):
        try:
            if credential_uid(writer) != self.admin_uid:
                await reply(writer, b'ERROR Unauthorized acknowledgement\n')
                return
            line = await asyncio.wait_for(reader.readline(), 0.5)
            lease = self.lease
            if lease and lease.awaiting_ack and not lease.ack.is_set() and line == f'ACK {lease.nonce}\n'.encode():
                lease.ack.set()
                await reply(writer, b'OK\n')
            else:
                await reply(writer, b'ERROR No matching pending lease\n')
        except (TimeoutError, ValueError, OSError):
            pass
        finally:
            await close_stream(writer)

    async def connection(self, reader, writer):
        try:
            if credential_uid(writer) != self.client_uid:
                await reply(writer, b'ERROR Unauthorized camera client\n')
                return
            request = await asyncio.wait_for(reader.readline(), 0.5)
            yuv = request == b'ACQUIRE YUV\n' and self.mode == 'standalone' and self.policy is not None
            if request != b'ACQUIRE\n' and not yuv:
                await reply(writer, b'ERROR Invalid request\n')
                return
            if self.retained or (self.lease is None and self.policy and self.policy.state.held()):
                await reply(writer, ATTENTION)
                return
            if self.shutdown.is_set():
                await reply(writer, b'ERROR Camera helper is stopping.\n')
                return
            if self.lease is not None:
                await reply(writer, b'ERROR Camera is busy\n')
                return
            self.lease = Lease(yuv)
            self.idle.clear()
            await self.session(reader, writer, self.lease)
        except (TimeoutError, ValueError, OSError):
            pass
        finally:
            await close_stream(writer)

    async def setup(self, lease):
        async with asyncio.timeout(self.deadline) as startup:
            self.hardware.approved = YUV_APPROVED if lease.yuv else APPROVED
            if self.policy:
                await self.policy.admit(lease)
            lease.hardware_started = True
            await self.hardware.prepare(lease.nonce)
            if self.mode == 'trial':
                lease.awaiting_ack = True
                try:
                    self.hardware.mark(lease.nonce, 'ready')
                    await lease.ack.wait()
                finally:
                    lease.awaiting_ack = False
            else:
                self.hardware.mark(lease.nonce, 'start standalone')
            if self.policy:
                self.policy.verify_session()
            if self.mode == 'standalone':
                await self.hardware.load_suppliers(lease.nonce)
                # Binding gets its own 10 s after insertion. Preserve the remaining startup budget.
                loop = asyncio.get_running_loop()
                remaining = startup.when() - loop.time()
                if remaining <= 0:
                    raise TimeoutError
                startup.reschedule(None)
                await self.hardware.wait_for_suppliers(lease.nonce)
                startup.reschedule(loop.time() + remaining)
            if lease.yuv:
                await self.hardware.load(lease.nonce, broker_fd=self.policy.raw_exclusion.fd)
            else:
                await self.hardware.load(lease.nonce)
            await self.hardware.verify(lease.nonce)

    async def session(self, reader, writer, lease):
        setup = asyncio.create_task(self.setup(lease))
        departed = asyncio.create_task(reader.read(1))
        shutdown = asyncio.create_task(self.shutdown.wait())
        revoked = asyncio.create_task(lease.revoked.wait())
        interruptions = (departed, shutdown, revoked)
        streaming = False
        try:
            first, _ = await asyncio.wait((setup, *interruptions), return_when=asyncio.FIRST_COMPLETED)
            if shutdown in first or revoked in first:
                await reply(writer, b'ERROR Camera paused because the session changed.\n')
                return
            if departed in first:
                return
            try:
                await setup
            except SupplierError as exc:
                log(f'{lease.nonce} admission error {exc}')
                await reply(writer, f'ERROR {exc.code}: {exc.message}\n'.encode('ascii'))
                return
            except TimeoutError:
                log(f'{lease.nonce} admission error CAMERA_START_TIMEOUT')
                await reply(writer, b'ERROR Camera did not start within 10 seconds.\n')
                return
            except Exception as exc:
                log(f'{lease.nonce} admission error {exc}')
                await reply(writer, b'ERROR Camera admission failed. Check the broker journal.\n')
                return
            streaming = await reply(writer, b'READY\n')
            if streaming:
                await asyncio.wait(interruptions, return_when=asyncio.FIRST_COMPLETED)
        finally:
            setup.cancel()
            try:
                budget = self.policy.release_budget if self.policy else None
                async with asyncio.timeout(budget):
                    await asyncio.gather(setup, return_exceptions=True)
                    if self.policy:
                        self.policy.release_floor()
                    if streaming and not departed.done():
                        await reply(writer, f'RELEASE {lease.reason}\n'.encode())
                        await asyncio.wait_for(asyncio.shield(departed), 1.5)
                    await close_stream(writer)
                    if lease.hardware_started:
                        await self.hardware.cleanup(lease.nonce)
            except (Exception, asyncio.CancelledError) as exc:
                self.retained = True
                log(f'{lease.nonce} stop for review: {exc}')
                self.hardware.retain(lease.nonce)
                try:
                    await asyncio.wait_for(self.hardware.release_idle_inhibitors(), 0.25)
                except TimeoutError:
                    log(f'{lease.nonce} idle inhibitor shutdown timed out')
            finally:
                for task in interruptions:
                    task.cancel()
                try:
                    if self.policy:
                        self.policy.finish(self.retained)
                except Exception as exc:
                    self.retained = True
                    log(f'{lease.nonce} release bookkeeping failed: {exc}')
                    self.hardware.retain(lease.nonce)
                finally:
                    self.lease = None
                    self.idle.set()


def lock_down(path):
    for part in (path, *path.parents):
        data = part.lstat()
        if stat.S_ISLNK(data.st_mode) or data.st_uid != 0 or data.st_mode & 0o022:
            raise RuntimeError(f'Untrusted owner, mode or symlink: {part}')


def sha256(path):
    with path.open('rb') as file:
        return hashlib.file_digest(file, 'sha256').hexdigest()


def module_path(name):
    return PREFIX / 'modules' / (name.replace('_', '-') + '.ko')


class TrialHardware:
    def __init__(self, *, standalone=False):
        self.standalone = standalone
        self.approved = APPROVED
        self.inhibitors = []
        self.load_attempted = False
        self.uncertain = False
        self.cursor = ''
        self.environment = ENV.copy()
        if standalone:
            self.environment['CMF_CAMERA_STANDALONE'] = '1'

    async def command(self, *args, limit=2.5, pass_fds=()):
        process = await self.spawn(*args, capture=True, pass_fds=pass_fds)
        communication = asyncio.create_task(process.communicate())
        try:
            data, _ = await asyncio.wait_for(asyncio.shield(communication), limit)
        except (TimeoutError, asyncio.CancelledError):
            self.terminate_group(process)
            try:
                await asyncio.wait_for(asyncio.shield(communication), 0.6)
            except TimeoutError:
                self.uncertain = True
            raise
        output = data.decode('utf-8', errors='replace').strip()
        if process.returncode:
            raise RuntimeError(f'{args[0]} {args[1:3]} exited {process.returncode}: {output}')
        return output

    async def spawn(self, *args, capture=False, pass_fds=()):
        launch = asyncio.create_task(asyncio.create_subprocess_exec(
            *args, stdin=asyncio.subprocess.DEVNULL,
            stdout=asyncio.subprocess.PIPE if capture else None,
            stderr=asyncio.subprocess.STDOUT if capture else None,
            env=self.environment, start_new_session=True, pass_fds=pass_fds,
        ))
        try:
            return await asyncio.shield(launch)
        except asyncio.CancelledError:
            process = await launch
            self.terminate_group(process)
            try:
                await asyncio.wait_for(process.communicate(), 0.6)
            except TimeoutError:
                self.uncertain = True
            raise

    @staticmethod
    def terminate_group(process):
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass

    async def gate(self, stage, *args, limit=2.5):
        output = await self.command('/bin/bash', str(GATES), stage, *args, limit=limit)
        if output:
            log(f'{stage}\n{output}')
        return output

    def verify_runtime(self):
        lock_down(GATES)
        manifest = PREFIX / 'libexec/libcamera-manifest.json'
        lock_down(manifest)
        runtime = Path('/opt/cmf-libcamera')
        lock_down(runtime)
        expected = json.loads(manifest.read_text())
        present = {str(p.relative_to(runtime)) for p in runtime.rglob('*') if p.is_symlink() or p.is_file()}
        if present != set(expected):
            raise RuntimeError('Private libcamera file list differs from CP39')
        for relative, entry in expected.items():
            path = runtime / relative
            if 'target' in entry:
                lock_down(path.parent)
                if not path.is_symlink() or path.lstat().st_uid != 0 or str(path.readlink()) != entry['target']:
                    raise RuntimeError(f'Unexpected runtime symlink: {relative}')
            else:
                lock_down(path)
                if not path.is_file() or sha256(path) != entry['sha256']:
                    raise RuntimeError(f'Unexpected runtime bytes: {relative}')

    async def preflight(self):
        self.verify_runtime()
        await self.gate('preflight', limit=60)

    async def inhibitor(self, *command):
        self.inhibitors.append(await self.spawn(*command))

    def verify_module_hash(self, name, digest):
        path = module_path(name)
        lock_down(path)
        if not path.is_file() or sha256(path) != digest:
            if name in SUPPLIERS:
                raise SupplierError('CAMERA_SUPPLIER_HASH_MISMATCH', f'Incorrect module hash for {name}.')
            raise RuntimeError(f'Incorrect approved module hash: {name}')

    async def prepare(self, nonce):
        for name, digest in self.approved.items():
            self.verify_module_hash(name, digest)
        if self.standalone:
            for name, digest in SUPPLIERS.items():
                self.verify_module_hash(name, digest)
        await self.gate('prepare')
        reason = f'cmf-camera {nonce}'
        await self.inhibitor('/usr/bin/systemd-inhibit', '--what=idle', '--mode=block',
                             '--who=cmf-camera', f'--why={reason}', '/usr/bin/sleep', 'infinity')
        await self.inhibitor('/usr/sbin/runuser', '-u', pwd.getpwuid(1000).pw_name, '--', '/usr/bin/env',
                             'XDG_RUNTIME_DIR=/run/user/1000',
                             'DBUS_SESSION_BUS_ADDRESS=unix:path=/run/user/1000/bus',
                             '/usr/bin/gnome-session-inhibit', '--app-id=cmf-camera',
                             f'--reason={reason}', '--inhibit=idle', '--inhibit-only')
        await asyncio.sleep(0.25)
        await self.gate('before-suppliers' if self.standalone else 'before-load', nonce)
        self.cursor = await self.gate('cursor')
        if not self.cursor or '\n' in self.cursor:
            raise RuntimeError('No kernel journal cursor')

    def mark(self, nonce, message):
        with open('/dev/kmsg', 'w') as kmsg:
            kmsg.write(f'<6>cmf-camera: {nonce} {message}\n')
        log(f'cmf-camera: {nonce} {message}')

    async def load_suppliers(self, nonce):
        for name in SUPPLIERS:
            if not self.module_present(name):
                try:
                    await self.command('/usr/sbin/insmod', str(module_path(name)))
                except (OSError, RuntimeError) as exc:
                    log(f'{nonce} supplier insertion {name}: {exc}')
                    raise SupplierError('CAMERA_SUPPLIER_LOAD_FAILED', f'Could not load {name}.') from exc
                log(f'{nonce} load {name} (kept for this boot)')

    async def wait_for_suppliers(self, nonce):
        check = 'camera-power-controller'
        try:
            async with asyncio.timeout(SUPPLIER_SECONDS):
                while True:
                    status = await self.command('/bin/bash', str(GATES), 'supplier-status', limit=SUPPLIER_SECONDS)
                    if status == 'ready':
                        log(f'{nonce} camera power controller bound and camera domains off-0')
                        return
                    if status not in ('camera-power-controller', 'camera-domains-off'):
                        raise RuntimeError(f'Invalid camera supplier status: {status}')
                    check = status
                    await asyncio.sleep(SUPPLIER_POLL_SECONDS)
        except TimeoutError as exc:
            log(f'{nonce} camera gate stage=supplier-status check={check}')
            raise SupplierError('CAMERA_SUPPLIER_BIND_TIMEOUT',
                                'Camera power controller or domains were not ready within 10 seconds.') from exc

    async def load(self, nonce, *, broker_fd=None):
        await self.gate('before-load', nonce)
        self.load_attempted = True
        for name in MEDIA:
            await self.command('/usr/sbin/modprobe', '--ignore-install', name.replace('_', '-'))
            log(f'{nonce} load {name}')
        for name in self.approved:
            if name == YUV_MODULE:
                if broker_fd is None:
                    raise RuntimeError('Missing YUV lease fd')
                inputs = []
                for param, (filename, size, digest) in YUV_INPUTS.items():
                    path = PREFIX / 'private/yuva' / filename
                    lock_down(path)
                    if (not path.is_file() or path.stat().st_mode & 0o077 or
                            path.stat().st_size != size or sha256(path) != digest):
                        raise RuntimeError(f'Unapproved YUV input {filename}')
                    inputs.append(f'{param}={path}')
                await self.gate('yuv-before-insert')
                lock_down(APPROVED_BOOTS)
                if not APPROVED_BOOTS.is_file() or APPROVED_BOOTS.lstat().st_mode & 0o077:
                    raise RuntimeError(f'Untrusted approved-boots list: {APPROVED_BOOTS}')
                await self.command('/usr/sbin/insmod', str(module_path(name)), *YUV_FLAGS,
                                   *inputs, f'boot_list={APPROVED_BOOTS}',
                                   f'broker_fd={broker_fd}', pass_fds=(broker_fd,), limit=6)
                log(f'{nonce} load {name}')
                continue
            await self.command('/usr/sbin/insmod', str(module_path(name)))
            log(f'{nonce} load {name}')

    async def verify(self, nonce):
        await self.gate('verify-yuv' if YUV_MODULE in self.approved else 'verify', nonce)

    def module_present(self, name):
        return (Path('/sys/module') / name).exists()

    async def release_idle_inhibitors(self):
        for process in self.inhibitors:
            if process.returncode is None:
                self.terminate_group(process)
        for process in self.inhibitors:
            try:
                await asyncio.wait_for(process.wait(), 0.8)
            except TimeoutError:
                self.uncertain = True
        self.inhibitors.clear()

    async def cleanup(self, nonce):
        try:
            if self.uncertain:
                raise RuntimeError('At least one privileged subprocess did not terminate')
            if self.load_attempted:
                await self.gate('safe-unload', self.cursor, limit=8)
                # Reconcile sysfs after partial failure, including insertion completed during cancellation.
                for name in reversed((*MEDIA, *self.approved)):
                    if self.module_present(name):
                        await self.command('/usr/sbin/rmmod', name)
                        log(f'{nonce} unload {name}')
            stage = 'prelaunch' if self.standalone and not self.load_attempted else 'postflight'
            await self.gate(stage, limit=5)
        finally:
            await self.release_idle_inhibitors()
        if self.uncertain:
            raise RuntimeError('Idle inhibitor cleanup uncertain')
        await self.gate('inhibitors-off', nonce)
        self.load_attempted = False
        self.cursor = ''
        self.mark(nonce, 'end cleanup')

    def retain(self, nonce):
        (RUN_DIR / 'retained').write_text(f'{nonce}\n')
        self.mark(nonce, 'HOLD teardown uncertain')


async def serve():
    import pwd

    owner = pwd.getpwuid(1000)  # the Phosh user
    hardware = TrialHardware()
    await hardware.preflight()
    RUN_DIR.mkdir(mode=0o755)  # Existing state prevents an unsafe restart.
    broker = Broker(hardware, owner.pw_uid, 0)
    servers = []
    try:
        for name, handler, uid, gid in (
            ('control.sock', broker.connection, owner.pw_uid, owner.pw_gid),
            ('ack.sock', broker.acknowledge, 0, 0),
        ):
            path = RUN_DIR / name
            server = await asyncio.start_unix_server(handler, path, limit=128, start_serving=False)
            servers.append(server)
            path.chmod(0o600)
            os.chown(path, uid, gid)
            await server.start_serving()
        loop = asyncio.get_running_loop()
        for sig in (signal.SIGINT, signal.SIGTERM):
            loop.add_signal_handler(sig, broker.shutdown.set)
        log('CP40 trial broker listening')
        await broker.shutdown.wait()
        await broker.idle.wait()
    finally:
        for server in servers:
            server.close()
            await server.wait_closed()
        if not broker.retained:
            RUN_DIR.rmdir()


def acknowledge(nonce):
    if not re.fullmatch('[0-9a-f]{32}', nonce):
        raise RuntimeError('Expected exactly one receiver nonce')
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as conn:
        conn.settimeout(1)
        conn.connect(str(RUN_DIR / 'ack.sock'))
        conn.sendall(f'ACK {nonce}\n'.encode())
        with conn.makefile('rb') as response:
            if response.readline(128) != b'OK\n':
                raise RuntimeError('Broker rejected acknowledgement')


if __name__ == '__main__':
    if os.geteuid() != 0:
        sys.exit('CP40 broker requires root')
    os.umask(0o077)
    if sys.argv[1:] == ['--serve']:
        if os.path.lexists('/etc/cmf-camera/broker.conf'):
            sys.exit('Installed camera modes use cmf-camera.socket. Select the mode in broker.conf.')
        # Set the directory mode explicitly so only socket ownership grants access.
        os.umask(0o022)
        asyncio.run(serve())
    elif len(sys.argv) == 3 and sys.argv[1] == '--ack':
        acknowledge(sys.argv[2])
    else:
        sys.exit('Use --serve or --ack NONCE')
