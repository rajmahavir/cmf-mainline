# CMF GPU stack

Our own graphics stack for the CMF Phone 1's Mali-G615 MC2: a Mesa fork (Panfrost for
OpenGL ES, PanVK for Vulkan) tuned for this one GPU, plus Panthor kernel power tuning. The
goal is to beat both stock Mesa and Android's Mali driver on the same benchmark, at the
same or lower power.

Every target below is relative to a measured baseline, never to a guessed number.

## Where it starts

- Kernel: Panthor, Mali CSF firmware built in, GPU power and clocks through GPUEB
  (`mtk-mfg-pmdomain`, patch 0003). The OPP table is read from the GPUEB firmware at boot,
  so the frequencies Panthor's devfreq can pick are the firmware's own.
- Userland: Mesa 26.3 + the five titan2-tools fixes in `/opt/cmf-mesa-26.3`; Phosh renders
  with GLES2; PanVK only runs with `PAN_I_WANT_A_BROKEN_VULKAN_DRIVER=1`.

## Phases

| Phase | Work | Done when (measured with `bench/`) |
|---|---|---|
| 0. Baseline | Run `bench/cmf-gpu-bench.sh` on today's Mesa, and the same glmark2 source offscreen on Android, with GPU clock, temperature and battery power logged | Three runs each, scores within 3% of each other |
| 1. Build and compiler | Reproducible cloud build (`mesa/`, CI `gpu-mesa`); `tuned` profile: assertions off, Cortex-A78 scheduling | `tuned` ≥ `stock` glmark2 score in 3 of 3 runs, no scene more than 3% slower |
| 2. Clocks and power | Panthor devfreq governor and thresholds over the firmware OPP table; idle down-clocking | Same or higher score at lower average battery power than phase 1; GPU at its lowest OPP while the screen is static |
| 3. Driver | Backport Panfrost/PanVK fixes for Valhall v11 from Mesa main; make PanVK pass vkmark and a dEQP-VK subset; Zink on PanVK for desktop GL | vkmark completes every scene; Phosh and GTK run without the broken-Vulkan flag |
| 4. Beat Android | Per-scene work on the slowest scenes from phase 0 | glmark2 score ≥ Android's and energy per frame ≤ Android's |

## First wins being prepared

1. **Compiler profile** (`mesa/build-mesa.sh tuned`): assertions
   off and ARMv8.2-A code scheduled for the Cortex-A78 cores. Built next to the stock profile
   for a clean A/B.
2. **GPU clocks**: no vendor table to copy; Panthor already gets the firmware's OPPs.
   Panthor's devfreq uses `simple_ondemand` with upthreshold 45, downdifferential 5 and
   50 ms polling (mainline `panthor_devfreq.c`), never tuned for this phone. The kernel
   config now also builds the `performance`, `powersave` and `userspace` governors, so the
   benchmark can pin each OPP and measure its speed and power; the thresholds are then
   chosen from those numbers. Takes effect with the next boot image (flash needs the
   owner's OK).
3. **Vulkan**: PanVK on this GPU is behind its broken-driver flag. vkmark and dEQP-VK
   results from phase 0 pick the first fixes to backport.

## Install a build on the phone (owner's OK first)

The build installs to its own prefix, so the running stack is untouched and rollback is
one line:

```bash
phone# tar -C / -xJf cmf-gpu-mesa-26.3.0-tuned-arm64.tar.xz       # -> /opt/cmf-gpu-mesa-tuned
phone$ gpu/bench/cmf-gpu-bench.sh /opt/cmf-gpu-mesa-tuned          # A/B against /opt/cmf-mesa-26.3
```

Phosh switches only when `LD_LIBRARY_PATH` in
`/etc/systemd/system/phosh.service.d/cmf.conf` points at the new prefix; put
`/opt/cmf-mesa-26.3/lib` back to roll back.
