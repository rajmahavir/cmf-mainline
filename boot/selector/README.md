# One-time Android selector

`package.py` turns a 104k `boot_a` image into one that can boot Android **once** on request,
without touching the boot menu, DTB, Linux kernel or the embedded Android payload.
`select-os.py` is the PC side that asks for the switch.

## How it works
- A small ARM64 shim in front of the menu helper compares a 24-byte token in the
  ramoops pmsg area (`0x480ef000`) with `CMF-ANDROID-ONCE-104K-v1`.
  On a match it clears the token and takes the Android branch; otherwise the normal menu runs.
  Volume Down still selects Android, and the next ordinary reboot defaults to Linux.
- `package.py` checks the base image hash, emulates the shim with Unicorn (menu, every
  malformed record, Android once and consumption), re-signs with AVB and proves that the DTB,
  menu helper, Linux Image and Android payload are byte-identical.
- A cold power cycle may discard a request.

## Build
Needs Python 3.9+, Keystone, Unicorn, OpenSSL and AVB's `avbtool`. Keep signing keys out of the build folder.
```sh
python3 package.py --base 104k-boot.img --avbtool avbtool.py \
    --key <your AVB key> --public-key <your AVB public key> --output out/boot.img
```

## Use
Set your own phone's values (nothing is hard-coded):
```sh
export CMF_SERIAL=<ro.serialno> CMF_BOOT_SHA256=<sha256 of the installed boot_a>
export CMF_SSH_HOST=root@<phone> CMF_KNOWN_HOSTS=<pinned known_hosts file>
python3 select-os.py android          # Linux -> Android once (checks boot hash, startup marker, idle camera)
python3 select-os.py linux            # Android -> Linux (checks the serial over adb)
python3 select-os.py linux --device <adb transport>
```
Add `--check` to verify the running OS without rebooting.
