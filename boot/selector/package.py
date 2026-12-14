#!/usr/bin/env python3
"""Build an AVB-signed 104k one-time Android selector."""

import argparse
import gzip
import hashlib
from pathlib import Path
import struct
import subprocess
import sys


BASE_HASH = "13eca734f1d588007134cfc70b96776c30cf53de538b620b83a17596285eabbc"
BASE_DTB_HASH = "e4a42dcdc07dafe0daef95303d4849e350dd8b42765ac313d6c84c4b6e88e0f3"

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


from keystone import Ks, KS_ARCH_ARM64, KS_MODE_LITTLE_ENDIAN
from unicorn import Uc, UC_MODE_ARM, UC_ARCH_ARM64
from unicorn.arm64_const import UC_ARM64_REG_PC, UC_ARM64_REG_W0

# 104k ramoops starts at 0x48090000, with 0x1f000 dmesg then 0x40000 console.
PMSG = 0x480ef000
TOKEN = b"CMF-ANDROID-ONCE-104K-v1"
RECORD = struct.pack("<III", 0x43474244, len(TOKEN), len(TOKEN)) + TOKEN

def selector(base):
    ks = Ks(KS_ARCH_ARM64, KS_MODE_LITTLE_ENDIAN)
    def asm(src, addr):
        return bytes(ks.asm(src, addr)[0])
    assert base[0x64:0x68] == asm("cbz w0, 0x84", 0x64)
    assert not any(base[0x100:DT])
    # Keep the original menu and w0 choice. Compare aligned words with MMU off.
    src = ["movz x10, #0xf000", "movk x10, #0x480e, lsl #16"]
    for offset in range(0, len(RECORD), 4):
        word, = struct.unpack_from("<I", RECORD, offset)
        src.extend([f"ldr w11, [x10, #{offset}]", f"movz w12, #{word & 65535}",
                    f"movk w12, #{word >> 16}, lsl #16", "cmp w11, w12", "b.ne menu"])
    src.extend(["str wzr, [x10, #12]", "dsb sy", "b 0x68",
                "menu: cbz w0, 0x84", "b 0x68"])
    code = asm("\n".join(src), 0x100)
    assert 0x100 + len(code) <= DT
    shim = bytearray(base[:DT])
    shim[0x64:0x68] = asm("b 0x100", 0x64)
    shim[0x100:0x100+len(code)] = code
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    cpu.mem_map(0x40000000, DT)
    cpu.mem_write(0x40000000, bytes(shim))
    cpu.mem_map(PMSG, DT)
    def choose(button):
        cpu.reg_write(UC_ARM64_REG_W0, button)
        cpu.emu_start(0x40000064, 0, count=100, timeout=100000)
        return cpu.reg_read(UC_ARM64_REG_PC) - 0x40000000
    from unicorn import UC_HOOK_CODE
    def stop(cpu, pc, size, data):
        if pc in (0x40000068, 0x40000084):
            cpu.emu_stop()
    cpu.hook_add(UC_HOOK_CODE, stop)
    for i in range(len(RECORD)):
        bad = bytearray(RECORD)
        bad[i] ^= 1
        cpu.mem_write(PMSG, bytes(bad))
        assert choose(0) == 0x84 and choose(1) == 0x68
        assert cpu.mem_read(PMSG, len(bad)) == bad
    for button in (0, 1):
        cpu.mem_write(PMSG, RECORD)
        assert choose(button) == 0x68 and choose(0) == 0x84
    print("PASS menu, malformed records, Android once and consumption")
    return bytes(shim) + base[DT:]


if not __debug__: raise RuntimeError('Enable validation')

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("base", "avbtool", "key", "public-key", "output"):
        parser.add_argument("--" + name, type=Path, required=True)
    args = parser.parse_args()
    if args.output.name != "boot.img":
        parser.error("--output must be named boot.img so AVB can locate the boot partition")
    old = args.base.read_bytes()

    assert len(old) == SLOT and sha(old) == BASE_HASH
    avb = [sys.executable, str(args.avbtool)]
    subprocess.run([*avb, "verify_image", "--image", str(args.base),
                    "--key", str(args.public_key)], check=True)

    base = unpack(old)
    magic, length = struct.unpack_from(">II", base, DT)
    assert magic == 0xD00DFEED and DT + length <= LK
    assert sha(base[DT:DT + length]) == BASE_DTB_HASH
    assert not any(base[DT + length:LK])
    payload = selector(base)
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
    for label, start, end in (("DTB", DT, LK), ("LK/menu helper", LK, LINUX),
                              ("104k Linux Image and padding", LINUX, ANDROID),
                              ("embedded Android payload", ANDROID, len(base))):
        assert actual[start:end] == base[start:end]
        print(f"PASS {label} byte-identical [{start:#x}, {end:#x}), SHA-256 {sha(actual[start:end])}")

    print(f"{sha(signed)}  {args.output.name}")


if __name__ == "__main__":
    main()

