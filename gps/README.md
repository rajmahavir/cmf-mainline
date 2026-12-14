# GPS (Stage 105, experimental)

The phone's own MediaTek GNSS receiver. The vendor location daemon (`mnld`) is used read-only from the phone's Android vendor partition, in a sandbox; its NMEA goes to GPSD and GeoClue, so Linux apps get the location. See [docs/status.md](../docs/status.md) for what has been tested.

| Folder | What it holds |
|---|---|
| `kernel/` | `linux-7.2-gps.patch` (GNSS power, clocks and DSP loading), `gps-emi-teardown.patch`, `gps-pwr-bind-only.patch`, `gps-native-clock.patch` (finds the MT6685 clock regmap through the consys node), the `gps-104k*.dtso` overlays (with and without the stock EMI layout), and `package-gps-selector.py`, which signs the GPS DTB into the selector image. |
| `runtime/` | The services (`cmf-mnld`, `cmf-gps-feed`, `cmf-geo`), the sandbox launcher (`bionic-root.sh`, `run-mnld.py`, `control.sh`), GPSD and GeoClue settings, the Chrome GPS launcher, `lpmeta.py` (reads the Android super partition table), `propshim.c` and `gnss-acquisition.c` (small preload libraries for the vendor daemon) and `install.sh`. [runtime/README.md](runtime/README.md) explains how they fit. |
| `tools/` | `test-gnss.py` and `summarize-gnss.py` for timed receiver runs, and `collect-assistance.py`, which copies satellite assistance files from the phone's Android side over adb (`--device` and `--serial` are required). |

No location logs, NMEA captures or factory calibration records are included. The receiver needs the phone's own factory GPS record, which `bionic-root.sh` reads read-only from the phone's `nvdata` partition at run time.
