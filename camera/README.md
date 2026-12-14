# Front camera (Stage 105, experimental)

The front GC16B3C camera through the MT6878 hardware ISP, as it runs on the 104k images. Apps see it as **"CMF front camera"** through PipeWire. See [docs/status.md](../docs/status.md) for what has been tested.

| Folder | What it holds |
|---|---|
| `kernel/isp/` | `cmf-yuva-probe` (SENINF → ISP → V4L2 `/dev/video0`, NV21 1440×1082) and the `gc16b3c` sensor driver, with their headers. The sensor mode tables come from Nothing's GPL kernel modules; their MediaTek headers are kept. |
| `kernel/clk/` | `clk-mt6878-cam` camera clock gates and the camera-vcore gate, with the MT6878 clock IDs header. |
| `kernel/display-iommu/` | `mt6878-disp-iommu.c` as built into 104i–104k: the display IOMMU with the camera DMA windows (`mt6878_disp_iommu_camera_*`, `mt6878_disp_iommu_rawa_*`) and the scanout pool read from the device tree. It replaces the file from patch 0003. |
| `userspace/` | `camera-broker.py` and `camera-service.py` (one lease at a time, released on lock), `gate.sh` (pre- and post-flight checks), and `cmf-camera-bridge` (the PipeWire node, with the upright NV21 rotation) with its user service and WirePlumber rule. |
| `tests/` | The F2 lease, lock, crash, cycle and soak tests and the F3 measurement scripts. |

## Build and install

1. Kernel: build the patched kernel (`scripts/build-kernel.sh`); patches 0021–0022 add the camera clocks, power domains and display IOMMU camera windows, and boot `out/cmf-phone-1-camera.dtb`. Build `kernel/isp` and `kernel/clk` as external modules against that tree (`make -C <kernel out> M=$PWD modules`). `clk-mt6878-cam.c` expects `mt6878-cam-vcore-gate.h` under `include/linux/clk/` and the clock IDs header under `include/dt-bindings/clock/`.
2. Bridge, on the phone: `userspace/build.sh`, then `sudo userspace/install.sh`.
3. The broker and gate only admit boot images listed in `/etc/cmf-camera/approved-boots` (root, 0600, one `sha256 name modes` line per qualified image). Qualify a new image with the F2 tests before adding its line.

The camera DT nodes are in `kernel/dts/mt6878-cmf-phone-1-camera.dtsi` and the display IOMMU header (`include/linux/soc/mediatek/mt6878-disp-iommu.h`) is in patch 0022. The DT leaves out `mediatek,csi-efuse`, the factory CSI trim of one handset: read your own phone's value and add it to the SENINF node locally.

No calibration data, register dumps or captured frames are included. The ISP takes its stock start-up words from Nothing's GPL camera driver; `am33-private.h` holds only hashes of the private stock words, not the values.
