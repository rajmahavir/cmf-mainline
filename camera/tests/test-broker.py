"""Exercise the public broker protocol and descriptor handoff with isolated hardware."""
import asyncio
import importlib.util
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace

spec = importlib.util.spec_from_file_location('broker', Path(__file__).with_name('camera-broker.py'))
core = importlib.util.module_from_spec(spec)
spec.loader.exec_module(core)


class Hardware(core.TrialHardware):
    async def prepare(self, nonce):
        self.route = self.approved

    async def load(self, nonce, *, broker_fd=None):
        if self.route == core.YUV_APPROVED:
            assert broker_fd is not None
            data = await self.command('/bin/cat', f'/proc/self/fd/{broker_fd}', pass_fds=(broker_fd,))
            assert data == 'lease proof'
        else:
            assert self.route == core.APPROVED and broker_fd is None

    async def noop(self, *args):
        pass

    def mark(self, *args):
        pass

    cleanup = verify = load_suppliers = wait_for_suppliers = noop


async def main():
    with tempfile.TemporaryDirectory() as scratch:
        path = Path(scratch)
        proof = path / 'fd'
        proof.write_text('lease proof')
        class Policy:
            state = SimpleNamespace(held=lambda: False)
            release_budget = 3
            releases = []
            def verify_session(self): pass
            def release_floor(self): pass
            async def admit(self, lease):
                self.raw_exclusion = SimpleNamespace(fd=os.open(proof, os.O_RDONLY))
            def finish(self, retained):
                self.releases.append(retained)
                os.close(self.raw_exclusion.fd)
        policy = Policy()
        broker = core.Broker(Hardware(standalone=True), os.getuid(), os.getuid(), mode='standalone', policy=policy)
        address = str(path / 'control')
        async def request(line, expected):
            reader, writer = await asyncio.open_unix_connection(address)
            writer.write(line + b'\n')
            await writer.drain()
            actual = await asyncio.wait_for(reader.readline(), 3)
            assert actual == expected, (actual, expected)
            return writer
        async with await asyncio.start_unix_server(broker.connection, address):
            for route in (b'ACQUIRE YUV', b'ACQUIRE', b'ACQUIRE YUV'):
                owner = await request(route, b'READY\n')
                for rival in (b'ACQUIRE', b'ACQUIRE YUV'):
                    w = await request(rival, b'ERROR Camera is busy\n')
                    w.close()
                    await w.wait_closed()
                owner.close()
                await owner.wait_closed()
                await asyncio.wait_for(broker.idle.wait(), 3)
            assert policy.releases == [False, False, False]
            w = await request(b'ACQUIRE YUV 123', b'ERROR Invalid request\n')
            w.close()
            await w.wait_closed()
    print('PASS broker routes, inherited fd, contention, clean release and reacquisition')

asyncio.run(main())
