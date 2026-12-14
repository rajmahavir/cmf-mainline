#!/usr/bin/env python3
"""Provide mnld's init socket and capture its isolated, temporary output."""
import argparse
from collections import Counter
from contextlib import nullcontext
import csv
import ctypes
import os
from pathlib import Path
import re
import selectors
import signal
import socket
import struct
import subprocess
import time


GPS_UID = 1021
NMEA = re.compile(rb"\$([A-Z]{2})([A-Z]{3}),([^*$\r\n]{0,190})\*([0-9A-Fa-f]{2})")


def satellite_rows(match):
    talker, kind, payload = (value.decode("ascii") for value in match.groups()[:3])
    fields = payload.split(",")
    if kind == "GSV" and len(fields) >= 3:
        satellites = fields[3:]
        signal = satellites.pop() if len(satellites) % 4 == 1 else ""
        for index in range(0, len(satellites) - 3, 4):
            prn, elevation, azimuth, strength = satellites[index:index + 4]
            if prn:
                yield dict(talker=talker, sentence=kind, signal=signal, satellite=prn,
                           elevation=elevation, azimuth=azimuth, cn0_dbhz=strength, in_view=fields[2])
        if not satellites or not satellites[0]:
            yield dict(talker=talker, sentence=kind, signal=signal, in_view=fields[2])
    elif kind == "GSA" and len(fields) >= 17:
        yield dict(talker=talker, sentence=kind, system=fields[17] if len(fields) > 17 else "",
                   fix_type=fields[1], used_ids=" ".join(filter(None, fields[2:14])), hdop=fields[15])
    elif kind == "GGA" and len(fields) >= 8:
        yield dict(talker=talker, sentence=kind, quality=fields[5], used_count=fields[6], hdop=fields[7])
    elif kind == "RMC" and len(fields) >= 2:
        yield dict(talker=talker, sentence=kind, status=fields[1])


def nmea_counts(data, writer=None, elapsed=0):
    valid = Counter()
    fix = False
    for match in NMEA.finditer(data):
        checksum = 0
        for value in match.group(0)[1:-3]:
            checksum ^= value
        if checksum != int(match[4], 16):
            continue
        kind = match[2].decode("ascii")
        valid[kind] += 1
        if writer and match[3].isascii():
            for row in satellite_rows(match):
                writer.writerow(dict(seconds=round(elapsed, 3), **row))
        fields = match[3].split(b",")
        if kind == "GGA" and len(fields) > 5 and fields[5].isdigit():
            fix |= int(fields[5]) in {1, 2, 3, 4, 5} and bool(fields[1] and fields[3])
        if kind == "RMC" and len(fields) > 5:
            mode = fields[11] if len(fields) > 11 else b""
            fix |= fields[1] == b"A" and mode not in {b"N", b"E", b"M", b"S"} and bool(fields[2] and fields[4])
    return valid, fix


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("root", type=Path)
    parser.add_argument("mode", choices=("smoke", "gnss"))
    parser.add_argument("seconds", type=int)
    parser.add_argument("--standalone-acquisition", action="store_true")
    args = parser.parse_args()
    if not 1 <= args.seconds <= 600:
        parser.error("seconds must be within 1-600")

    stream_live = os.environ.get("CMF_GPS_LIVE") == "1"
    feed = None
    if stream_live:
        if args.mode != "gnss":
            parser.error("live requires GNSS mode")
        feed = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
        feed.connect("/run/cmf-gps/nmea.sock")
        feed.setblocking(False)
    work = args.root.parent
    has_shim = (args.root / "cmf/libpropshim.so").exists()
    if args.standalone_acquisition and (
        args.mode != "gnss" or not has_shim
        or not (args.root / "cmf/libgnss-acquisition.so").is_file()
    ):
        parser.error("standalone acquisition requires GNSS mode and both bionic shims")
    capture = args.mode == "gnss" and os.environ.get("CMF_GPS_SATELLITES") == "1"
    with (
        (open("/dev/null", "wb") if stream_live else (work / f"{args.mode}-process.log").open("wb")) as process_log,
        (open("/dev/null", "wb") if stream_live else (work / f"{args.mode}-android.log").open("wb")) as android_log,
        ((work / "satellites.csv").open("w", buffering=1, newline="") if capture else nullcontext()) as stream,
    ):
        writer = None
        if stream:
            columns = ("seconds talker sentence system signal satellite elevation azimuth cn0_dbhz "
                       "in_view fix_type used_ids quality used_count hdop status").split()
            writer = csv.DictWriter(stream, fieldnames=columns)
            writer.writeheader()
        os.chroot(args.root)
        os.chdir("/")
        return observe(args, process_log, android_log, has_shim, writer, feed)


def hal_address(name):
    # The Tetris gps.default.so binds and sends a 110-byte sockaddr_un,
    # including the 2-byte family and all 108 bytes of sun_path.
    return (b"\0" + name).ljust(108, b"\0")


def hal_command(sock, command, payload=b""):
    sock.sendto(struct.pack("<II", 1, command) + payload, hal_address(b"mtk_hal2mnl"))

def send_start(sock, android_mode):
    if android_mode:
        # MTK set_position_mode observed immediately before START on the A015.
        # MS-based, periodic, 997 ms, preferred accuracy/time unset, normal power.
        hal_command(sock, 108, struct.pack("<IIIIIB", 1, 0, 997, 0, 0, 0))
    hal_command(sock, 102, struct.pack("<I", 0x3fb33333))


def enter_gps_user(libc, wake_alarm):
    # Replicate the Android service's one declared capability without root.
    cap_wake_alarm = 35
    if wake_alarm and libc.prctl(8, 1, 0, 0, 0) != 0:  # PR_SET_KEEPCAPS
        raise OSError(ctypes.get_errno(), "PR_SET_KEEPCAPS")
    os.setgroups([])
    os.setgid(GPS_UID)
    os.setuid(GPS_UID)
    if not wake_alarm:
        return

    header = (ctypes.c_uint32 * 2)(0x20080522, 0)
    caps = (ctypes.c_uint32 * 6)()
    for field in (3, 4, 5):  # high-word effective, permitted, inheritable
        caps[field] = 1 << (cap_wake_alarm - 32)
    if libc.capset(ctypes.byref(header), ctypes.byref(caps)) != 0:
        raise OSError(ctypes.get_errno(), "capset")
    if libc.prctl(47, 2, cap_wake_alarm, 0, 0) != 0:  # PR_CAP_AMBIENT_RAISE
        raise OSError(ctypes.get_errno(), "PR_CAP_AMBIENT_RAISE")

def observe(args, process_log, android_log, has_shim, writer=None, feed=None):
    socket_dir = Path("/dev/socket")
    endpoint = socket_dir / "mnld"
    log_endpoint = socket_dir / "logdw"
    with (
        socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as init_socket,
        socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as log_socket,
        socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as hal_socket,
    ):
        init_socket.bind(str(endpoint))
        log_socket.bind(str(log_endpoint))
        if args.mode == "gnss":
            hal_socket.bind(hal_address(b"mtk_mnl2hal"))
        for path in (endpoint, log_endpoint):
            os.chown(path, GPS_UID, GPS_UID)
            path.chmod(0o660)
        env = {
            "ANDROID_SOCKET_mnld": str(init_socket.fileno()),
            "ANDROID_ROOT": "/system",
            "ANDROID_DATA": "/data",
            "PATH": "/system/bin:/vendor/bin",
            "LD_LIBRARY_PATH": (
                "/apex/com.android.runtime/lib64/bionic:/vendor/lib64:"
                "/system/lib64:/apex/com.android.runtime/lib64"
            ),
        }
        if has_shim:
            env["LD_PRELOAD"] = "/cmf/libpropshim.so"
        if args.standalone_acquisition:
            env["LD_PRELOAD"] = "/cmf/libgnss-acquisition.so:" + env["LD_PRELOAD"]

        libc = ctypes.CDLL(None, use_errno=True)

        def enter():
            enter_gps_user(libc, args.mode == "gnss")

        command = ["/apex/com.android.runtime/bin/linker64", "/vendor/bin/mnld"]
        child = subprocess.Popen(command, env=env, preexec_fn=enter,
                                 pass_fds=(init_socket.fileno(),),
                                 stdout=process_log, stderr=subprocess.STDOUT)
        started = False
        try:
            monitor = selectors.DefaultSelector()
            monitor.register(log_socket, selectors.EVENT_READ)
            if args.mode == "gnss":
                monitor.register(hal_socket, selectors.EVENT_READ)
            begin = time.monotonic()
            deadline = begin + args.seconds
            start_at = None
            next_init = time.monotonic()
            frames = Counter()
            hal_packets = 0
            fixed = False
            stopping = False
            def stop(*unused):
                nonlocal stopping
                stopping = True
            signal.signal(signal.SIGTERM, stop)
            last_sentence = begin
            while not stopping and (feed or time.monotonic() < deadline) and child.poll() is None:
                if feed and time.monotonic() - last_sentence > 75:
                    raise TimeoutError("No NMEA heartbeat")
                now = time.monotonic()
                if args.mode == "gnss" and start_at is None and now >= next_init:
                    try:
                        hal_command(hal_socket, 101)
                        start_at = now + 0.5
                        print("Stock HAL init sent", flush=True)
                    except ConnectionRefusedError:
                        next_init = now + 0.5
                if start_at is not None and not started and now >= start_at:
                    # 0x3fb33333 is the IEEE-754 float sent by the stock START call.
                    send_start(hal_socket, os.environ.get("CMF_GPS_ANDROID_MODE") == "1")
                    started = True
                    print("Stock HAL start sent", flush=True)
                for sock, _ in monitor.select(timeout=0.25):
                    packet = sock.fileobj.recv(65536)
                    if sock.fileobj is log_socket:
                        android_log.write(packet + b"\n")
                        android_log.flush()
                    else:
                        hal_packets += 1
                    count, fix = nmea_counts(packet, writer, now - begin)
                    if feed and count and sock.fileobj is hal_socket:
                        for match in NMEA.finditer(packet):
                            if match[2] not in (b"GGA", b"RMC", b"GSA", b"GSV", b"VTG", b"ZDA"):
                                continue
                            line = match[0]
                            if not nmea_counts(line)[0]:
                                continue
                            last_sentence = time.monotonic()
                            try:
                                feed.send(line + b"\r\n")
                            except BlockingIOError:
                                pass
                    frames.update(count)
                    fixed |= fix
                if not feed and fixed and writer is None:
                    break
            alive = child.poll() is None
            listening = init_socket.getsockopt(socket.SOL_SOCKET, socket.SO_ACCEPTCONN)
            print(f"mnld is listening on its Android init socket: {bool(listening)}")
            print(f"mnld alive after observation: {alive}, exit: {child.poll()}")
            print(f"Stock HAL start sent: {started}, HAL datagrams received: {hal_packets}")
            print(f"Checksum-valid NMEA by sentence type: {dict(frames)}")
            print(f"GPS fix confirmed by NMEA: {fixed}")
            status = 0 if alive else 1
        finally:
            if started and child.poll() is None:
                try:
                    hal_command(hal_socket, 103)
                    print("Stock HAL stop sent", flush=True)
                    time.sleep(2)
                except ConnectionRefusedError:
                    print("HAL stop endpoint no longer available", flush=True)
            if child.poll() is None:
                child.send_signal(signal.SIGTERM)
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    child.kill()
                    child.wait()
            endpoint.unlink(missing_ok=True)
            log_endpoint.unlink(missing_ok=True)
    return status


if __name__ == "__main__":
    raise SystemExit(main())
