#!/usr/bin/env python3
"""Append the existing CMF SHA-512 CMS module signature."""
from pathlib import Path
import argparse
import struct
import subprocess
import tempfile

p = argparse.ArgumentParser()
p.add_argument('unsigned', type=Path)
p.add_argument('signed', type=Path)
p.add_argument('--key', type=Path, required=True)
a = p.parse_args()
with tempfile.TemporaryDirectory(prefix='cmf-am80-sign-') as temporary:
    signature = Path(temporary) / 'signature.der'
    subprocess.run(['openssl', 'cms', '-sign',
                    '-in', str(a.unsigned), '-signer', str(a.key),
                    '-inkey', str(a.key), '-md', 'sha512', '-binary',
                    '-noattr', '-nocerts', '-nosmimecap', '-outform', 'DER',
                    '-out', str(signature)], check=True)
    blob = a.unsigned.read_bytes()
    sig = signature.read_bytes()
    a.signed.write_bytes(blob + sig + struct.pack('>BBBBB3xI', 0, 0, 2, 0, 0, len(sig)) +
                         b'~Module signature appended~\n')
