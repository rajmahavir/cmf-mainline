# USB host and automatic roles (Stage 105, experimental)

| Folder | What it holds |
|---|---|
| `host/` | The 104k-usb2 kernel change: USB dual role (`CONFIG_USB_MTU3_DUAL_ROLE`, `EXTCON`), the `otg.dtso` overlay, and a controlled role-switch test. [host/README.md](host/README.md) |
| `otg-source/` | `cmf_source`, an MT6375 source-only module that powers a flash drive or hub from the phone (5 V, 500 mA cap, battery above 20%), and `sign-module.py` (bring your own module signing key). [otg-source/README.md](otg-source/README.md) |
| `auto/` | `cmf-usb-auto.service` and `auto.py`: automatic switching between the PC serial console with charging, a phone-powered hub and a charger-powered hub, with a 500 mA input policy. `cmf-usb` is the manual helper. [auto/README.md](auto/README.md) |

USB 2.0 High Speed only. No PD negotiation, fast charging or HDMI.
