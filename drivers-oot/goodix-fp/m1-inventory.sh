#!/bin/bash
# M1: map the phone's own fingerprint software, read-only, from Linux.
#   sudo ./m1-inventory.sh            report in /root/cmf-fp-m1.txt
#
# Maps vendor_a and system_a from the super partition read-only (as the GPS
# sandbox does, with gps/runtime/lpmeta.py), lists the fingerprint HAL,
# its libraries, init services, Kinibi trusted apps, properties, device nodes
# and SELinux labels, then unmaps everything. Nothing is written to any
# Android partition, and no fingerprint data is read: Android keeps enrolled
# prints in /data, which this script never opens.
set -euo pipefail
[[ $(id -u) == 0 ]] || { echo "run as root"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
for c in "$HERE/lpmeta.py" "$HERE/../lpmeta.py" "$HERE/../../gps/runtime/lpmeta.py"; do
	[[ -f $c ]] && { LPMETA=${LPMETA:-$c}; break; }
done
[[ -n ${LPMETA:-} ]] || { echo "lpmeta.py not found (copy gps/runtime/lpmeta.py next to this script)"; exit 2; }
SUPER=/dev/disk/by-partlabel/super
OUT=${OUT:-/root/cmf-fp-m1.txt}
WORK=$(mktemp -d /run/cmf-fp-m1.XXXXXX)
maps=(); mounts=(); loaded=0

cleanup() {
	local i rc=$?
	trap - EXIT
	for ((i=${#mounts[@]}-1; i>=0; i--)); do umount "${mounts[i]}" || rc=1; done
	for ((i=${#maps[@]}-1; i>=0; i--)); do dmsetup remove "${maps[i]}" || rc=1; done
	(( loaded )) && { rmmod erofs || rc=1; }
	rmdir "$WORK"/* "$WORK" 2>/dev/null || true
	exit "$rc"
}
trap cleanup EXIT

[[ -d /sys/module/erofs ]] || { modprobe erofs; loaded=1; }
for p in vendor_a system_a; do
	mkdir -p "$WORK/$p"
	table=$(python3 -I "$LPMETA" "$SUPER" --table "$p")
	dmsetup create "cmf-fp-$p" --readonly --table "$table"
	maps+=("cmf-fp-$p")
	[[ $(blockdev --getro "/dev/mapper/cmf-fp-$p") == 1 ]]
	mount -t erofs -o ro,nodev,nosuid,noexec "/dev/mapper/cmf-fp-$p" "$WORK/$p"
	mounts+=("$WORK/$p")
done
V=$WORK/vendor_a
PAT='fingerprint|goodix|libgf|gf_hal|gf_ta|biometrics'

needed() {
	if command -v readelf >/dev/null; then
		readelf -d "$1" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p' | tr '\n' ' '
	fi
}

{
echo "# CMF fingerprint stack, $(date -u +%F)"
echo
echo "## Files"
find "$V" "$WORK/system_a" -xdev \( -iname '*fingerprint*' -o -iname '*goodix*' \
	-o -iname 'libgf*' -o -iname '*gf_*' \) -type f 2>/dev/null | sort |
while read -r f; do
	printf '%s  %s bytes  sha256 %s\n' "${f#$WORK/}" "$(stat -c %s "$f")" "$(sha256sum "$f" | cut -c1-16)"
	n=$(needed "$f" || true); [[ -n $n ]] && echo "    needs: $n"
done

echo
echo "## Init services"
grep -l -i -E "$PAT" "$V"/etc/init/*.rc 2>/dev/null | while read -r rc; do
	echo "### ${rc#$WORK/}"; cat "$rc"; echo
done

echo "## VINTF"
grep -l -i -E 'fingerprint|biometrics' "$V"/etc/vintf/manifest*.xml "$V"/etc/vintf/manifest/*.xml 2>/dev/null |
	while read -r x; do echo "### ${x#$WORK/}"; grep -i -A4 -E 'fingerprint|biometrics' "$x"; done

echo
echo "## Kinibi trusted apps (mcRegistry)"
ls -l "$V"/app/mcRegistry 2>/dev/null || echo "(none)"

echo
echo "## Strings from the HAL and its libraries"
find "$V" -xdev \( -iname '*fingerprint*' -o -iname 'libgf*' -o -iname '*goodix*' \) -type f \
	\( -name '*.so' -o -path '*/bin/*' \) 2>/dev/null | while read -r f; do
	echo "### ${f#$WORK/}"
	s=$(strings -n 6 "$f")
	echo "devices:";    grep -o -E '/dev/[A-Za-z0-9_./-]+' <<<"$s" | sort -u | sed 's/^/  /' || true
	echo "data paths:"; grep -o -E '/(data|mnt|persist)/[A-Za-z0-9_./-]+' <<<"$s" | sort -u | sed 's/^/  /' || true
	echo "properties:"; grep -o -E '\b(ro|persist|vendor|sys)\.[A-Za-z0-9_.]+' <<<"$s" | grep -i -E 'fp|finger|goodix|gf|biometric|tee|mobicore' | sort -u | sed 's/^/  /' || true
	echo "TA UUIDs:";   grep -o -E '\b[0-9a-fA-F]{32}\b|\b[0-9a-fA-F]{8}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{4}-[0-9a-fA-F]{12}\b' <<<"$s" | sort -u | sed 's/^/  /' || true
	echo "services:";   grep -o -E '(android|vendor)\.hardware\.[A-Za-z0-9_.]+' <<<"$s" | sort -u | sed 's/^/  /' || true
done

echo
echo "## SELinux labels"
grep -h -i -E "$PAT|goodix_fp" "$V"/etc/selinux/vendor_file_contexts 2>/dev/null || echo "(none)"
} > "$OUT"
chmod 600 "$OUT"
echo "report: $OUT ($(wc -l < "$OUT") lines)"
