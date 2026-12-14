"""Stage 105 R3: admission from the shared approved-boots list (capabilities, not
hard-coded image hashes), plus the list parser's trust and format checks."""
import asyncio
import importlib.util
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace

source = Path(__file__).with_name('camera-service.py')
spec = importlib.util.spec_from_file_location('camera_service', source)
service = importlib.util.module_from_spec(spec)
spec.loader.exec_module(service)
opened = []
LIST = Path(__file__).with_name('approved-boots')


class Exclusion:
    def __init__(self, yuv):
        opened.append(yuv)
        self.fd = 123


class Guard:
    session_id = 'test-session'
    def __init__(self, lease): pass
    def start(self): pass


class Hardware:
    environment = {}
    def verify_runtime(self): pass


class State:
    def begin(self, boot, nonce):
        assert (boot, nonce) == ('test-boot', 'test-nonce')


service.RawExclusion = Exclusion


def approval(digest, approved):
    class Approval:
        image_sha256 = digest
        capabilities = approved[digest]
        async def verify(self, image_hash):
            return 'test-boot'
    return Approval()


def parse(text, mode=0o600):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp) / 'approved-boots'
        path.write_text(text)
        os.chmod(path, mode)
        return service.load_approved_boots(path)


async def main():
    # The shipped list parses and keeps today's behaviour for every image.
    service.core.lock_down = lambda path: None  # test files are not root-owned
    approved = parse(LIST.read_text())
    assert len(approved) == 13
    usb2 = '25d23bc99653d36e50db21ffff9df2b912186a474ff1d0d5f064e3250b00c80a'
    k = '13eca734f1d588007134cfc70b96776c30cf53de538b620b83a17596285eabbc'
    gps = '7acf04c01d2c53ded293c55e205d9f4f58a1630eb324be4bd830433e32f4dba7'
    yuv = {d for d, c in approved.items() if 'yuv' in c}
    assert yuv == {service.STAGE104G_IMAGE_SHA256, service.STAGE104I_IMAGE_SHA256, k, gps, usb2}
    raw = {d for d, c in approved.items() if 'raw-exclusion' in c}
    assert raw == {service.STAGE104_IMAGE_SHA256, service.STAGE104B_IMAGE_SHA256,
                   service.STAGE104C_IMAGE_SHA256, service.STAGE104D_IMAGE_SHA256,
                   service.STAGE104E_IMAGE_SHA256, service.STAGE104F_IMAGE_SHA256,
                   service.STAGE104G_IMAGE_SHA256, service.STAGE104I_IMAGE_SHA256, k, gps, usb2}
    assert all('camsv' in c for c in approved.values())
    print('PASS shipped list: 13 images, YUV on 104g/104i/104k/104k-gps/104k-usb2, RAW exclusion from 104')

    for name, digest in [('104g', service.STAGE104G_IMAGE_SHA256), ('104i', service.STAGE104I_IMAGE_SHA256), ('104k', k), ('104k-gps', gps), ('104k-usb2', usb2)]:
        opened.clear()
        admission = service.Admission(Hardware(), approval(digest, approved),
                                      State(), guard_factory=Guard)
        await admission.admit(SimpleNamespace(yuv=True, nonce='test-nonce'))
        assert opened == [True] and admission.raw_exclusion.fd == 123
        print(f'PASS {name} YUV admission opens RAW A exclusion')
    opened.clear()
    admission = service.Admission(Hardware(), approval(service.STAGE104F_IMAGE_SHA256, approved),
                                  State(), guard_factory=Guard)
    try:
        await admission.admit(SimpleNamespace(yuv=True, nonce='test-nonce'))
    except RuntimeError as error:
        assert 'yuv capability' in str(error) and opened == []
        print('PASS 104f YUV admission refused before any exclusion')
    else:
        raise AssertionError('104f YUV lease admitted')

    # A new image is approved by adding one line: no code change.
    new = 'ab' * 32
    approved2 = parse(LIST.read_text() + f'{new}  104j  camsv,yuv,raw-exclusion\n')
    opened.clear()
    admission = service.Admission(Hardware(), approval(new, approved2), State(), guard_factory=Guard)
    await admission.admit(SimpleNamespace(yuv=True, nonce='test-nonce'))
    assert opened == [True]
    print('PASS a new image line admits YUV without any code change')

    # Trust and format checks refuse rather than guess.
    good = f'{new}  x  camsv\n'
    for label, text, mode in (('group/other mode', good, 0o644),
                              ('short digest', 'abcd  x  camsv\n', 0o600),
                              ('unknown capability', f'{new}  x  camsv,teleport\n', 0o600),
                              ('missing capability field', f'{new}  x\n', 0o600),
                              ('empty list', '# nothing\n', 0o600)):
        try:
            parse(text, mode)
        except RuntimeError:
            print(f'PASS refuses {label}')
        else:
            raise AssertionError(f'accepted {label}')
    assert parse(f'  # c\n\n{new}  x  camsv   # trailing\n') == {new: frozenset({'camsv'})}
    print('PASS comments, blank lines and trailing comments are ignored')

asyncio.run(main())
