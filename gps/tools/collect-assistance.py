"""Stage satellite assistance only from the paired CMF in a fresh private folder."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile

NAMES = ("EPO.DAT", "QEPO.DAT", "QEPO_BD.DAT", "QEPO_GA.DAT",
         "MTKNAV.DAT", "MTKNAV.MD5")

def collect(device, serial, destination):
    def adb(*args):
        return subprocess.check_output(["adb", "-s", device, *args], timeout=20)
    if adb("shell", "getprop", "ro.serialno").strip().decode() != serial:
        raise RuntimeError("Wrong device")
    if destination.exists():
        raise FileExistsError(destination)
    with tempfile.TemporaryDirectory(dir=destination.parent) as workspace:
        staged = Path(workspace) / "assistance"
        staged.mkdir(mode=0o700)
        for name in NAMES:
            path = "/data/vendor/gps/" + name
            blob = adb("exec-out", "su", "-c", "cat " + path)
            digest = adb("exec-out", "su", "-c", "sha256sum " + path).decode().split()[0]
            if not 0 < len(blob) <= 1048576 or hashlib.sha256(blob).hexdigest() != digest:
                raise ValueError("Invalid or changing assistance file " + name)
            (staged / name).write_bytes(blob)
            print(name, len(blob), digest)
        staged.rename(destination)

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    parser.add_argument("--device", required=True, help="adb device, for example HOST:PORT")
    parser.add_argument("--serial", required=True, help="the phone's ro.serialno; any other phone is refused")
    args = parser.parse_args()
    collect(args.device, args.serial, args.destination)

