#!/usr/bin/python3
"""Lease-owned minimum-frequency votes and early boot reset for CMF Camera."""

import errno
import json
from pathlib import Path
import re
import time


POLICIES = ('policy0', 'policy4')
CPUFREQ = Path('/sys/devices/system/cpu/cpufreq')
CONFIG = Path('/etc/cmf-camera/cpu-floor.conf')
BOOT_ID = Path('/proc/sys/kernel/random/boot_id')
UUID = re.compile(r'[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}')
NONCE = re.compile(r'[0-9a-f]{32}')
SETTLE_SECONDS = 0.5
SETTLE_POLL = 0.01
BOOT_WAIT_SECONDS = 30
BOOT_POLL = 0.1


def read_floors(path):
    fields = path.read_text().strip().split()
    if len(fields) != 2 or any(not re.fullmatch(r'[0-9]{1,7}', value) for value in fields):
        raise RuntimeError('Expected two CPU floor values in kHz (policy0 policy4)')
    return dict(zip(POLICIES, map(int, fields)))


class CpuFloor:
    def __init__(self, pending, atomic_json, log, cpufreq=CPUFREQ, boot_id=BOOT_ID):
        self.pending = pending
        self.atomic_json = atomic_json
        self.log = log
        self.cpufreq = cpufreq
        self.boot_id = boot_id
        self.settled_nonce = None

    def read(self, policy, field):
        return (self.cpufreq / policy / field).read_text().strip()

    def limits(self, policy):
        return [int(self.read(policy, field)) for field in ('scaling_min_freq', 'scaling_max_freq')]

    def write_minimum(self, policy, value):
        (self.cpufreq / policy / 'scaling_min_freq').write_text(f'{value}\n')

    def settle(self, policy, target, governor, started, *, allow_cap=False, observe_until_end=False):
        # A sysfs store submits a QoS request before the effective minimum is updated.
        deadline = started + SETTLE_SECONDS
        stable_min = None
        confirmations = 0
        while True:
            low, high = self.limits(policy)
            actual_governor = self.read(policy, 'scaling_governor')
            expected = min(target, high) if allow_cap else target
            now = time.monotonic()
            if actual_governor != governor:
                raise RuntimeError(f'{policy} governor {actual_governor}, expected {governor}')
            if low != expected:
                stable_min, confirmations = None, 0
            elif low != stable_min:
                stable_min, confirmations = low, 1
            else:
                confirmations += 1
            elapsed_ms = (now - started) * 1000
            can_poll = now + SETTLE_POLL <= deadline
            if confirmations >= 3 and now <= deadline and (not observe_until_end or not can_poll):
                return low, high, elapsed_ms
            if not can_poll:
                raise RuntimeError(
                    f'{policy} minimum did not settle within {elapsed_ms:.1f} ms: '
                    f'min={low} max={high} expected={expected} request={target} '
                    f'consecutive_matches={confirmations}'
                )
            time.sleep(SETTLE_POLL)

    def apply(self, nonce, requested):
        if self.pending.exists():
            raise RuntimeError('CPU floor recovery is pending')
        chosen = {}
        for policy, target in requested.items():
            if not target:
                continue
            low, high = self.limits(policy)
            hardware_min = int(self.read(policy, 'cpuinfo_min_freq'))
            hardware_max = int(self.read(policy, 'cpuinfo_max_freq'))
            governor = self.read(policy, 'scaling_governor')
            if (governor != 'schedutil' or not 0 < hardware_min <= low <= high <= hardware_max
                    or not hardware_min <= target <= hardware_max):
                raise RuntimeError(f'{policy} CPU floor {target} incompatible with governor {governor} '
                                   f'and limits {low}–{high} (hardware {hardware_min}–{hardware_max})')
            if target > low:
                chosen[policy] = [low, high, governor, target]
        if not chosen:
            self.log(f'{nonce} cpu-floor no write required')
            return
        boot = self.boot_id.read_text().strip()
        if not UUID.fullmatch(boot) or not NONCE.fullmatch(nonce):
            raise RuntimeError('Invalid boot or lease ID for CPU floor')
        self.atomic_json(self.pending, {'boot': boot, 'nonce': nonce, 'policies': chosen})
        all_raised = True
        for policy, (low, high, governor, target) in chosen.items():
            started = time.monotonic()
            self.write_minimum(policy, target)
            actual, ceiling, elapsed = self.settle(policy, target, governor, started, allow_cap=True)
            all_raised = all_raised and actual > low
            self.log(f'{nonce} cpu-floor set {policy} min={low}->{actual} request={target} '
                     f'max={ceiling} saved_max={high} governor={governor} settle_ms={elapsed:.1f}')
        self.settled_nonce = nonce if all_raised else None

    def restore(self):
        try:
            saved = json.loads(self.pending.read_text())
        except FileNotFoundError:
            return
        nonce = saved['nonce']
        policies = saved['policies']
        if (saved['boot'] != self.boot_id.read_text().strip() or not NONCE.fullmatch(nonce)
                or not policies or not set(policies).issubset(POLICIES)):
            raise RuntimeError('Invalid CPU floor recovery record')
        for low, high, governor, target in policies.values():
            if (governor != 'schedutil' or any(type(n) is not int for n in (low, high, target))
                    or not 0 < low <= high or target <= low):
                raise RuntimeError('Invalid saved CPU floor limits')
        errors = []
        for policy, (low, high, governor, _) in policies.items():
            try:
                started = time.monotonic()
                # Supersede the QoS request even if the effective minimum still reads as the original.
                self.write_minimum(policy, low)
                # On an interrupted apply, an initially correct read may predate older in-flight work.
                _, ceiling, elapsed = self.settle(
                    policy, low, governor, started, observe_until_end=nonce != self.settled_nonce,
                )
                self.log(f'{nonce} cpu-floor restored {policy} min={low} max={ceiling} '
                         f'saved_max={high} governor={governor} settle_ms={elapsed:.1f}')
            except (OSError, RuntimeError, ValueError) as exc:
                self.log(f'{nonce} cpu-floor restore failed {policy}: {exc}')
                errors.append(policy)
        if errors:
            raise RuntimeError(f'CPU floor restore failed on {", ".join(errors)}')
        self.pending.unlink()
        self.settled_nonce = None

    def wait_boot_policies(self):
        fields = ('cpuinfo_min_freq', 'scaling_min_freq', 'scaling_max_freq', 'scaling_governor')
        started = time.monotonic()
        deadline = started + BOOT_WAIT_SECONDS
        waiting = False
        while True:
            available, missing = {}, []
            for policy in POLICIES:
                values = []
                for field in fields:
                    try:
                        values.append(self.read(policy, field))
                    except OSError as exc:
                        if exc.errno not in (errno.ENOENT, errno.ENODEV):
                            raise
                        missing.append(f'{policy}/{field}')
                available[policy] = values
            if not missing:
                if waiting:
                    elapsed = time.monotonic() - started
                    self.log(f'cpu-floor boot policies ready after {elapsed:.3f} s')
                return available
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                raise RuntimeError(f'CPU floor boot timed out after {BOOT_WAIT_SECONDS} s waiting for readable '
                                   f'cpufreq policy attributes: {", ".join(missing)}')
            if not waiting:
                self.log(f'cpu-floor boot waiting for cpufreq policy attributes: {", ".join(missing)}')
                waiting = True
            time.sleep(min(BOOT_POLL, remaining))

    def reset_boot_floor(self):
        states = self.wait_boot_policies()
        for policy, values in states.items():
            hardware, low, high = map(int, values[:3])
            if not 0 < hardware <= low <= high or not values[3]:
                raise RuntimeError(f'Invalid boot CPU policy range for {policy}')
        errors = []
        for policy, values in states.items():
            hardware, low, high = map(int, values[:3])
            governor = values[3]
            try:
                started = time.monotonic()
                if low != hardware:
                    self.write_minimum(policy, hardware)
                _, ceiling, elapsed = self.settle(policy, hardware, governor, started)
                self.log(f'cpu-floor boot reset {policy} min={low}->{hardware} max={ceiling} '
                         f'initial_max={high} governor={governor} settle_ms={elapsed:.1f}')
            except (OSError, RuntimeError, ValueError) as exc:
                self.log(f'cpu-floor boot reset failed {policy}: {exc}')
                errors.append(policy)
        if errors:
            raise RuntimeError(f'Boot CPU floor reset failed on {", ".join(errors)}')
