#!/usr/bin/env python3
"""Build an AVB-signed GPS selector with USB dual-role kernel and DTB."""

import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess
import sys


BASE_HASH = "7acf04c01d2c53ded293c55e205d9f4f58a1630eb324be4bd830433e32f4dba7"
BASE_DTB_HASH = "e1302c7247e37dfbabb6f9244d0c5fb72f47dfef9ac716227d8d4dc9d34965ea"
OTG_DTB_HASH = "f99d685ce9fdc51eb8fa722e1315f5f8e62ba4fe90c2555a86efa926cd3797d8"
PAGE, DT, LK, LINUX, ANDROID, SLOT = 0x1000, 0x1000, 0x10000, 0x200000, 0x2200000, 0x4000000
SALT = "41f437c6c6ddf0d52f27abb40c05cfde29545ac16ee749600fd761112679b877"
FINGERPRINT = (
    "alps/hal_mgvi_64_64only_ww_armv82/mgvi_64_64only_ww_armv82:14/"
    "UP1A.231005.007/2609281140:user/release-keys"
)


def sha(data):
    return hashlib.sha256(data).hexdigest()


def unpack(raw):
    assert raw[:8] == b"ANDROID!" and struct.unpack_from("<I", raw, 40)[0] == 4
    size, ramdisk = struct.unpack_from("<II", raw, 8)
    assert ramdisk == 0
    return gzip.decompress(raw[PAGE:PAGE + size])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("base", "image", "dtb", "avbtool", "key", "public-key", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    if args.output.name != "boot.img":
        parser.error("--output must be named boot.img so AVB can locate the boot partition")
    old = args.base.read_bytes()
    dtb = args.dtb.read_bytes()
    assert len(old) == SLOT and sha(old) == BASE_HASH
    dtb_hash = sha(dtb)
    assert dtb_hash == OTG_DTB_HASH
    assert struct.unpack_from(">II", dtb) == (0xD00DFEED, len(dtb))
    assert len(dtb) <= LK - DT
    avb = [sys.executable, str(args.avbtool)]
    subprocess.run([*avb, "verify_image", "--image", str(args.base),
                    "--key", str(args.public_key)], check=True)

    base = unpack(old)
    magic, length = struct.unpack_from(">II", base, DT)
    assert magic == 0xD00DFEED and DT + length <= LK
    assert sha(base[DT:DT + length]) == BASE_DTB_HASH
    assert not any(base[DT + length:LK])
    image = args.image.read_bytes()
    assert sha(base[LINUX:LINUX+32850432]) == "e9002ac5a8c73858fe2c8fb8ae350ef3f006420cc444e84b8461a475b4e63808"
    assert not any(base[LINUX+32850432:ANDROID])
    assert image[56:60] == b"ARMd" and sha(image) == "b237ef12eb9c54912eb04d314d603f1d001b910e8807d8c46c97b74940620a52"
    off, extent = struct.unpack_from("<QQ", image, 8)
    assert off == 0 and len(image) <= extent <= ANDROID-LINUX
    print("Image", sha(image), len(image), "extent", extent)
    payload = (base[:DT] + dtb.ljust(LK-DT, b"\0") + base[LK:LINUX] +
               image.ljust(ANDROID-LINUX, b"\0") + base[ANDROID:])
    assert len(payload) == len(base)

    compressed = gzip.compress(payload, compresslevel=9, mtime=0)
    header = bytearray(old[:PAGE])
    struct.pack_into("<I", header, 8, len(compressed))
    with args.output.open("xb") as output:
        output.write(header)
        output.write(compressed)
        output.write(b"\0" * (-len(compressed) % PAGE))
    subprocess.run([*avb, "add_hash_footer", "--image", str(args.output),
                    "--partition_name", "boot", "--partition_size", str(SLOT),
                    "--key", str(args.key), "--algorithm", "SHA256_RSA2048",
                    "--salt", SALT, "--flags", "0",
                    "--prop", "com.android.build.boot.os_version:14",
                    "--prop", f"com.android.build.boot.fingerprint:{FINGERPRINT}",
                    "--prop", "com.android.build.boot.security_patch:2026-04-05"], check=True)
    subprocess.run([*avb, "verify_image", "--image", str(args.output),
                    "--key", str(args.public_key)], check=True)

    signed = args.output.read_bytes()
    actual = unpack(signed)
    assert len(signed) == SLOT and actual == payload
    assert signed[:8] == old[:8] and signed[12:PAGE] == old[12:PAGE]
    for label, start, end in (("shim", 0, DT), ("LK/menu helper", LK, LINUX),
                              ("OTG DT padding", DT + len(dtb), LK),
                              ("embedded Android payload", ANDROID, len(base))):
        assert actual[start:end] == base[start:end]
        print(f"PASS {label} byte-identical [{start:#x}, {end:#x}), SHA-256 {sha(actual[start:end])}")
    print(f"PASS GPS/OTG DTB {dtb_hash}")
    print(f"{sha(signed)}  {args.output.name}")


if __name__ == "__main__":
    main()

