#!/bin/bash
# Install the signed module and the boot service. Run as root from a
# directory holding cmf_rt6010.ko, SHA256SUMS and the files of this folder.
set -euo pipefail
cd "$(dirname "$0")"
[[ $(id -u) == 0 ]]
sha256sum -c SHA256SUMS
install -d /opt/cmf-haptics
install -m644 cmf_rt6010.ko SHA256SUMS /opt/cmf-haptics/
install -m755 load.sh check.sh /opt/cmf-haptics/
install -m644 72-cmf-rt6010.rules /etc/udev/rules.d/
install -m644 cmf-haptics.service /etc/systemd/system/
systemd-analyze verify /etc/systemd/system/cmf-haptics.service
systemctl daemon-reload
udevadm control --reload
systemctl start cmf-haptics.service
udevadm settle
/opt/cmf-haptics/check.sh
