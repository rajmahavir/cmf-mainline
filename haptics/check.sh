#!/bin/bash
set -eu
dev=/sys/bus/i2c/devices/0-005f
shopt -s nullglob
events=("$dev"/input/input*/event*)
[[ ${#events[@]} == 1 ]]
event=/dev/input/$(basename "${events[0]}")
udevadm info -q property "$event" | grep -Fx FEEDBACKD_TYPE=vibra
cat "$dev/stats"
grep -q 'faults=0 playing=0 blocked=0' "$dev/stats"
