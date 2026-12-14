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
| MT6369 VFP 3.3 V supply | `kernel/patches/0021-regulator-mt636x-rf-add-the-MT6369-VFP-LDO.patch` |
| Supply, pins and sensor node | `kernel/dts/mt6878-cmf-phone-1*.dts` (`fingerprint`, `vfp`, `fingerprint-default`) |
| Board-control driver, `/dev/goodix_fp` | `cmf_goodix_fp.c`, `cmf_goodix_fp.h` (same ioctls and netlink 29 as the stock HAL expects) |
| Bring-up tool | `gf-ctl.c` |
| Container support | `kernel/config-7.2.0-cmf`: binderfs, DMA-BUF heaps |

No vendor source or binaries are in this repository.

## Build

```
make -C ~/cmf-build/linux O=~/cmf-build/out ARCH=arm64 LLVM=1 M=$PWD modules
```

Build it against the same `out/` tree as the boot image, so module signing
and symbol versions match. On the phone: `cc -O2 -Wall -o gf-ctl gf-ctl.c`.

## M2 test on the phone

Android is not touched. Only `boot_a` is flashed, with the owner's OK for the
exact image.

1. Build the kernel and DTB from this branch and flash `boot_a`.
2. `sudo insmod cmf_goodix_fp.ko` and check `dmesg | grep -i goodix`.
3. `ls -l /dev/goodix_fp` and `cat /sys/class/misc/goodix_fp/state`.
4. `sudo ./gf-ctl reset`: power, clock and a reset pulse, then off again.
5. `sudo ./gf-ctl on` in one shell, then in another:
   `sudo cat /sys/kernel/debug/regulator/regulator_summary | grep -i vfp`
   shows the supply on at 3.3 V.
6. `sudo ./gf-ctl listen` and touch the sensor area: each touch should print
   `event 1 (irq)`, and `irq_count` in `state` goes up.

M2 passes when steps 2 to 6 work and the phone still boots Android normally.

Rollback: `sudo rmmod cmf_goodix_fp`, or flash the previous `boot_a`.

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
