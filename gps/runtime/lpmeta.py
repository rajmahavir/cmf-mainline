#!/usr/bin/env python3
"""Inspect slot A of a single-device Android super image (or its metadata prefix).

The default report includes the group and each extent. --table emits only the
specified partition's dm table. The caller must create mappings read-only.
"""

import argparse
import hashlib
import re
import struct
import sys


def verify(data, offset):
    digest = hashlib.sha256(data[:offset] + bytes(32) + data[offset + 32:]).digest()
    if data[offset:offset + 32] != digest:
        raise ValueError("LP checksum mismatch")


def name(raw):
    value = raw.rstrip(b"\0")
    if not re.fullmatch(rb"[A-Za-z0-9_-]+", value):
        raise ValueError("invalid LP name")
    return value.decode("ascii")


def read_partitions(src, device):
    src.seek(4096)
    geom = src.read(4096)
    magic, size = struct.unpack_from("<II", geom)
    if magic != 0x616C4467 or size != 52:
        raise ValueError("invalid primary LP geometry")
    verify(geom[:size], 8)
    limit, slots, block = struct.unpack_from("<III", geom, 40)
    if not slots or limit < 512 or limit % 512 or block < 512 or block % 512:
        raise ValueError("invalid slot geometry")
    src.seek(12288)
    header = src.read(128)
    magic, major, minor, size = struct.unpack_from("<IHHI", header)
    if (magic, major) != (0x414C5030, 10) or minor > 2 or size != (256 if minor == 2 else 128):
        raise ValueError("unsupported primary LP header")
    header += src.read(size - 128)
    verify(header, 12)
    length, = struct.unpack_from("<I", header, 44)
    if length > limit - size or length > 16 * 1024 * 1024:
        raise ValueError("oversized LP tables")
    tables = src.read(length)
    if len(tables) != length or hashlib.sha256(tables).digest() != header[48:80]:
        raise ValueError("invalid LP tables")

    def rows(descriptor, fmt):
        start, count, stride = struct.unpack_from("<III", header, descriptor)
        end = start + count * stride
        if stride != struct.calcsize(fmt) or end > len(tables):
            raise ValueError("invalid LP table descriptor")
        return list(struct.iter_unpack(fmt, tables[start:end]))

    partitions = rows(80, "<36sIIII")
    extents = rows(92, "<QIQI")
    groups = rows(104, "<36sIQ")
    devices = rows(116, "<QIIQ36sI")
    if len(devices) != 1:
        raise ValueError("expected one backing device")
    first_sector, _, _, capacity, raw_device, flags = devices[0]
    if flags or name(raw_device) != "super" or first_sector * 512 < 12288 + slots * limit * 2:
        raise ValueError("unexpected super device layout")
    result = {}
    for raw, attrs, first, count, group in partitions:
        part = name(raw)
        if part in result or group >= len(groups) or first + count > len(extents):
            raise ValueError("invalid partition descriptor")
        if attrs & ~15 or attrs & 2:
            raise ValueError("unsupported partition attributes")
        logical = 0
        lines = []
        for sectors, kind, sector, source in extents[first:first + count]:
            if not sectors or source:
                raise ValueError("invalid extent length or source")
            if kind == 0 and first_sector <= sector and sector + sectors <= capacity // 512:
                target = f"linear {device} {sector}"
            elif kind == 1 and sector == 0:
                target = "zero"
            else:
                raise ValueError("invalid extent target")
            lines.append(f"{logical} {sectors} {target}")
            logical += sectors
        result[part] = (name(groups[group][0]), attrs, lines)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image")
    parser.add_argument("--device", default="/dev/disk/by-partlabel/super")
    parser.add_argument("--table", metavar="PARTITION")
    args = parser.parse_args()
    try:
        with open(args.image, "rb") as src:
            partitions = read_partitions(src, args.device)
        if args.table:
            _, attrs, lines = partitions[args.table]
            if attrs & 8 or not lines:
                raise ValueError("partition is disabled or empty")
            print("\n".join(lines))
        else:
            for part, (group, attrs, lines) in partitions.items():
                print(f"{part} group={group} attributes={attrs:#x} extents={len(lines)}")
                for line in lines:
                    print(f"  {line}")
    except (OSError, KeyError, ValueError, struct.error) as err:
        sys.exit(f"lpmeta: {err}")


if __name__ == "__main__":
    main()
