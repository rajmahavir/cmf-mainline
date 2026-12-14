# Fingerprint board control (Stage 104, milestone M2)

The CMF Phone 1 has a Goodix G3T under-display optical sensor on SPI1. The
sensor is read and matched inside the Kinibi TEE by the Goodix trusted app,
so Linux never sees fingerprint images. Linux only has to switch the sensor's
power, reset, SPI clock and interrupt, which is what this driver does.

The plan (Stage 104, route F1a) is to run the phone's own fingerprint HAL in a
small Android container on top of this, then bridge it to fprintd and PAM so
Phosh can unlock with a fingerprint.

## What is here

| Piece | Where |
|---|---|
| MT6369 VFP 3.3 V supply | `kernel/patches/0023-regulator-mt636x-rf-add-the-MT6369-VFP-LDO.patch` |
| Supply, pins and sensor node | `kernel/dts/mt6878-cmf-phone-1*.dts` (`fingerprint`, `vfp`, `fingerprint-default`), checked against the phone's own DTBO |
| Board-control driver, `/dev/goodix_fp` | `cmf_goodix_fp.c`, `cmf_goodix_fp.h` (same ioctls and netlink 29 as the stock HAL expects) |
| Bring-up tool | `gf-ctl.c` (`on`, `off`, `reset`, `listen`) |
| M1 report of the vendor stack | `m1-inventory.sh` (read-only) |
| M2 test | `m2-test.sh` |
| Screen on/off for the HAL (M3 on) | `cmf-fp-screen-events` and its `.service` |
| Container support | `kernel/config-7.2.0-cmf`: binderfs, DMA-BUF heaps |

No vendor source or binaries are in this repository.

Like stock, the driver powers the sensor and its SPI clock at probe and keeps
them on, because the Goodix trusted app may talk to the sensor before the HAL
asks for power. `power_at_probe=0` leaves it off for testing.

## Build

```
make -C ~/cmf-build/linux O=~/cmf-build/out ARCH=arm64 LLVM=1 M=$PWD modules
```

Build it against the same `out/` tree as the boot image, so module signing
and symbol versions match.

## One-shot phone test (M1 + M2)

Android is not touched. Only `boot_a` is flashed, with the owner's OK for the
exact image, and Android still boots from the boot menu (it uses LK's own
device tree, not this one).

On the Mac:

```
scripts/build-kernel.sh ~/cmf-build            # from this branch
# build boot.img as in docs/guide/03-boot-image.md, keep the old one
sha256sum ~/cmf-build/boot.img                 # note it; keep the last image that booted and its hash
fastboot getvar current-slot                   # a
fastboot getvar is-userspace                   # no
fastboot flash boot_a ~/cmf-build/boot.img && fastboot reboot
make -C ~/cmf-build/linux O=~/cmf-build/out ARCH=arm64 LLVM=1 M=$PWD/drivers-oot/goodix-fp modules
scp -r drivers-oot/goodix-fp gps/runtime/lpmeta.py phone:fp/
```

On the phone (SSH):

```
cd fp/goodix-fp && sudo ./m1-inventory.sh      # report in /root/cmf-fp-m1.txt
sudo ./m2-test.sh ./cmf_goodix_fp.ko # touch the sensor area when asked
```

`m2-test.sh` prints `M2 PASS` when the node, supply, power, reset, clock and
interrupt all work. Its log is `/var/log/cmf-fp-m2.log`.

Rollback: `sudo rmmod cmf_goodix_fp` undoes the driver. If the new image does
not boot, get to fastboot (hold Power about 10 s, then Volume Up + Power) and flash the previous
`boot.img` to `boot_a` with the same commands (check its SHA-256 first), as in
`docs/guide/07-recovery.md`.

## Next milestones

- M1: list the vendor fingerprint stack on the phone, read-only (HAL, Goodix
  trusted app, its Kinibi UUID, SELinux contexts, which properties it reads).
- M3: start the stock HAL in a minimal Android container with `/vendor`
  mounted read-only. The container must share the host network namespace,
  because the netlink socket lives in the host one.
- M4: under-display light. The HAL waits for `ui_ready` before it captures;
  `echo ui_ready > /sys/class/misc/goodix_fp/event` (and `finger_down X Y`,
  `finger_up X Y`, `screen_on`, `screen_off`) feeds those events until the
  display and touch drivers send them.
- M5 to M7: enroll and match, fprintd and Phosh unlock, then polish.
