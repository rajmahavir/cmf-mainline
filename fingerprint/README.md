# Fingerprint userspace (Stage 105, M3–M5)

On 14 December 2026 a fingerprint was enrolled from Linux for the first time
on the CMF Phone 1 (Phosh, boot image FP2). The phone's own Goodix stack ran
in a read-only sandbox: the HAL, the Goodix trusted app in the Kinibi TEE,
and Trustonic KeyMint and Gatekeeper. The enrolment collected 19 good
samples, and the trusted app saved the template. The match test
(`sandbox/auth.sh`) is written and its dry run passes: a new session loads
the template and `authenticate` starts. Finger runs are still to do.

Kernel side: `drivers-oot/goodix-fp` (`/dev/goodix_fp`, netlink 29 events),
patch 0023 (VFP supply), and the device tree nodes.

## How it works

| Piece | Where | What it does |
|---|---|---|
| Panel HBM | `kernel/patches/0024-…` | `hbm` sysfs attribute on the s6e8fc3x02 panel (stock HBM pack `53 E0`, `51 05 F4`) |
| FOD touches | `kernel/patches/0025-…` | FT3519 `fod_enable` (reg `0xCF`=3) and a poll()able `fod_state` (`down X Y` / `up`) |
| Illumination | `illum/fp-illum.py`, `illum/fp-disc.py`, `illum/fp-disc-start.sh` | On FOD down: driver `finger_down X Y`, lit white disc (gtk-layer-shell overlay), HBM, `ui_ready`. Reverse order on up, with a 300 ms debounce. **Without the disc, most captures fail as SENSOR_DIRTY.** |
| Sandbox | `sandbox/fp-root.sh`, `sandbox/run-fp.py`, `sandbox/fp-props` | Maps `vendor_a`/`system_a` read-only from `super` (dm, erofs) into a private mount and PID namespace. Uses a tmpfs `/sys` with only what the HAL needs. Runs the vendor processes as `system` with the APEX linker and a property shim. |
| TEE store | `FP_STORE_IMG` in `fp-root.sh` | A RAM-backed ext4 image per boot, mounted as `/mnt/vendor/persist`. It holds a **read-only copy** of Android's `Store_1.tf` (factory calibration) and `Store_0.tf` (templates, formatted by the TEE). The TEE discovers its partitions once per boot, at the daemon's first connection, so the first run of a boot must pass both `--P1` and `--P0`. |
| Shims | `shims/` | `selinuxshim` (servicemanager without SELinux), `binderctxshim` (refuse `BINDER_SET_CONTEXT_MGR_EXT`), `nosidshim` (HAL without calling SIDs), `fppower` (stand-in `IMtkPowerService`; without it the HAL's perf lock waits and every capture ends TOO_FAST) |
| Clients | `clients/` | NDK binder clients loaded into `/system/bin/service`: `fpclient`/`fpprops` (probes), `fpenroll` (early enrol), **`fphat`** (shared secret → Gatekeeper enrol/verify → auth token → `ISession.enroll`), **`fpauth`** (`authenticate`, prints success/failure counts only) |
| Run scripts | `sandbox/enroll.sh`, `sandbox/auth.sh` | Wake the session, start the overlay and illumination, then run the sandbox with the daemon, servicemanager, fppower, KeyMint, Gatekeeper, the HAL and the client |
| Tools | `tools/` | Calibration inventory and read-only transfer, factory-UI prompt and resource readers, boot-hash pin helper |

Build: each `.c` file has its build line in its header (`clang
--target=aarch64-linux-android34 -nostdlib -shared -fPIC -fuse-ld=lld`). The
clients link against `clients/fpclient-stub.c`, which stands in for
`libbinder_ndk` at link time. The run scripts expect the built `.so` files
and `fp-root.sh` in `/var/tmp/cmf-fp/m3` on the phone, and the scripts from
`illum/` in `/opt/cmf-fp`.

## Rules

- **Biometric data stays on the phone.** Clients and logs print events and
  result codes only. They never print images, templates or match scores.
- **Android's storage is never written.** `persist` is read only (block
  device `--setro`, mount `ro,noload`) for the calibration copy. `vendor_a`
  and `system_a` are mapped read-only. Hash `persist`, `protect1/2`,
  `nvdata`, `nvcfg` and `metadata` before and after every run.
- **No vendor binaries or device-specific values in this repository.** Do not
  copy the sensor's eFuse bytes or the platform RPMB value from the kernel
  log.
- The Gatekeeper PIN in `fphat.c` is a fixed test value for the RAM-only
  sandbox. A persistent store must not reuse it.

## Not done yet

Finger runs of the match test, a persistent Linux TEE store, the Goodix module
and illumination as services, and an fprintd/PAM bridge (M6).
