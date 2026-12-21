# Vibration (Stage 105, experimental)

The CMF Phone 1's vibration motor is driven by an **ICS RT6010** haptic controller on I2C bus 0 at address `0x5f`. Mainline Linux has no driver for it. `cmf_rt6010` is a small out-of-tree module that registers a force-feedback input device (`EV_FF` / `FF_RUMBLE`, name `CMF RT6010 haptics`), so **feedbackd** and Phosh can use it like any other vibra motor.

Tested on our reference phone (14 December 2026): pulses felt, button and keyboard feedback in Phosh, a pulse on screen unlock, module unload and reload, and two reboots with automatic start. Zero controller faults throughout.

## How the driver works

- The register sequence and waveform RAM format come from Nothing's GPL kernel source (`drivers/misc/haptic/rt6010.c`, `haptic_drv.c` and their headers).
- The device tree has no node for the chip. On a `nothing,tetris` machine the module creates the I2C client itself. The bootloader already powers the chip, and the module drives no GPIO.
- At probe it checks the chip ID (`0x6b`), reads the factory trim (read only; it never programs the efuse) and loads the phone's own waveform file, `/lib/firmware/cmf/haptic_config.bin` (375 bytes, header checked).
- It plays waveform 0 with **eight finite repeats** (never the controller's infinite loop), caps the gain at 88 of the stock 127, and stops any continuous request after **1.5 seconds**. A protection event or I2C error stops the motor and disables playback until the module is reloaded.
- `/sys/bus/i2c/devices/0-005f/stats` counts starts, stops, completions and faults.
- The Android RichTap interface isn't provided.

The waveform file is **not distributed**. On the first run, `load.sh` copies it from your phone's own Android vendor partition through the read-only `cmf-g1-vendor_a` mapping that the [GPS setup](../gps/) creates, and checks its SHA-256. If your phone has a different file, the check stops and nothing is loaded.

## Files

| File | What it does |
|---|---|
| `cmf_rt6010.c`, `Makefile`, `build.sh` | the module and its build |
| `load.sh` | loads the module (copies the waveform file on the first run); run by `cmf-haptics.service` |
| `install.sh` | installs the module, `load.sh`, `check.sh`, the udev rule and the service to `/opt/cmf-haptics` |
| `72-cmf-rt6010.rules` | tags the input device `FEEDBACKD_TYPE=vibra` |
| `check.sh` | checks the device, the udev tag and the fault counters |
| `cmf-tetris.json`, `setup-feedback.sh` | a feedbackd theme with pulses long enough to feel on this motor |
| `unlock.py`, `cmf-unlock-feedback.service` | a user service that pulses once when the screen is unlocked |
| `pulse.c` | a stand-alone 145 ms test pulse |

## Build

On the machine where you built the kernel ([guide step 2](../docs/guide/02-kernel.md)):

```sh
KSRC=~/linux KOUT=~/linux/out bash haptics/build.sh
```

This builds `cmf_rt6010.ko`, signs it with that kernel build's key and writes `SHA256SUMS`. The module only loads on the kernel it was built against.

## Install

1. Set up GPS first, or at least the read-only `cmf-g1-vendor_a` mapping it creates. It's only needed for the first run.
2. Copy this folder, with the built `cmf_rt6010.ko` and `SHA256SUMS`, to the phone. As root, run the first load with the vendor mapping available, then install:

   ```sh
   unshare -m --propagation private bash load.sh
   bash install.sh
   systemctl enable cmf-haptics.service
   ```

3. Phosh feedback: with your user logged in to Phosh, as root run `bash setup-feedback.sh <username>`.

The theme sets 48 ms pulses for keyboard presses, 74 ms for buttons and 140 ms for unlock, in the quiet profile. The full profile inherits them and silent stays silent. They apply to every app that uses these feedback events. The unlock helper follows the logind graphical session: when `LockedHint` goes from true to false, it waits 135 ms, checks the session is still active and unlocked, then asks feedbackd for one pulse. Waking the display alone doesn't trigger it. It never reads keyboard input or the PIN.

## Check

```sh
/opt/cmf-haptics/check.sh
fbcli -E button-pressed -w 1      # as the Phosh user
```

The `starts` and `stops` counters in `stats` should go up and `faults` should stay at 0. Short pulses can end before the controller reports `done`. For a test without feedbackd, build `cc -Wall -Werror pulse.c -o pulse` and run it as root on the device's `/dev/input/eventN` (find it under `/sys/bus/i2c/devices/0-005f/input/input*/`).

## Remove

As the Phosh user:

```sh
systemctl --user disable --now cmf-unlock-feedback.service
gsettings set org.sigxcpu.feedbackd theme default
```

Then as root: `systemctl disable --now cmf-haptics.service`. The boot image and the Android partitions are never changed.

## Known limits

- feedbackd 0.8.9 logs `FBD_IS_HAPTIC_MANAGER` assertions during `fbcli` tests; the motor and service keep working.
- A long feedback pattern is cut off after 1.5 s on purpose.
- Only the original motor variant was tested. The stock device trees also describe a variant with another driver (`ics,haptic_sfdc_rt`). The module refuses a chip that doesn't report ID `0x6b`.
