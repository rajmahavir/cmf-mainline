import importlib.util
import re
import struct
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
spec = importlib.util.spec_from_file_location("runner", HERE / "run-mnld.py")
runner = importlib.util.module_from_spec(spec)
spec.loader.exec_module(runner)

class Socket:
    def __init__(self):
        self.frames = []

    def sendto(self, frame, destination):
        assert destination == b"\0mtk_hal2mnl".ljust(108, b"\0")
        self.frames.append(frame)

def nmea(body):
    checksum = 0
    for c in body:
        checksum ^= c
    return b"$" + body + b"*%02X" % checksum

class TestGnss(unittest.TestCase):
    def test_captured_mode_and_start(self):
        trace = (HERE / "android-trace/hal-start.txt").read_text()
        packets = [bytes.fromhex(row.replace("\\x", "")) for row in
                   re.findall(r" (?:29|12) (\\x\S+)", trace)]
        sock = Socket()
        runner.send_start(sock, True)
        self.assertEqual(sock.frames, packets[:2])
        self.assertEqual(len(sock.frames[0]),29)
        old = Socket()
        runner.send_start(old, False)
        self.assertEqual(old.frames, packets[1:2])

    def test_fix_requires_checksum_and_position(self):
        good = nmea(b"GNGGA,010000,0100.00,N,00100.00,E,1,12,0.8,,,,,,")
        self.assertTrue(runner.nmea_counts(good)[1])
        self.assertFalse(runner.nmea_counts(good.replace(b",12,",b",13,"))[1])
        self.assertFalse(runner.nmea_counts(nmea(b"GNGGA,010000,,,,,1,12,0.8,,,,,,"))[1])
        self.assertFalse(runner.nmea_counts(nmea(b"GNRMC,010000,V,,,,,,,,,N"))[1])

if __name__ == "__main__":
    unittest.main()

