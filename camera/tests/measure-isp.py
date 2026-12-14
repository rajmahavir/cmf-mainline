#!/usr/bin/env python3
"""Capture and measure the F3 PipeWire NV21 baseline as the Phosh user (UID 1000).

RGB uses BT.601 limited-range video coefficients: Y 16..235, C 16..240.
NV21 from this V4L2/PipeWire video path is nominally limited-range; the
saved raw frame allows the range assumption to be revisited without recapture.
"""
import argparse
import json
import os
from pathlib import Path
import time

W, H = 1080, 1440


def rgb_at(data, x, y):
    yy = data[y * W + x]
    uv = W * H + (y // 2) * W + (x & ~1)
    v, u = data[uv], data[uv + 1]
    c, d, e = max(0, yy - 16), u - 128, v - 128
    return tuple(max(0, min(255, z)) for z in (
        (298 * c + 409 * e + 128) >> 8,
        (298 * c - 100 * d - 208 * e + 128) >> 8,
        (298 * c + 516 * d + 128) >> 8))


def measure(data, box):
    x0, y0, x1, y1 = box
    if not (0 <= x0 < x1 <= W and 0 <= y0 < y1 <= H):
        raise ValueError('ROI outside 1080x1440 frame')
    # Sample every fourth pixel to keep pure-Python analysis quick on the phone.
    sums = [0, 0, 0]
    clipped = count = 0
    for y in range(y0, y1, 4):
        for x in range(x0, x1, 4):
            rgb = rgb_at(data, x, y)
            for i in range(3):
                sums[i] += rgb[i]
            clipped += any(v in (0, 255) for v in rgb)
            count += 1
    r, g, b = (v / count for v in sums)
    return {'box_xyxy': box, 'sample_count': count,
            'rgb': [r, g, b], 'r_over_g': r / g if g else None,
            'b_over_g': b / g if g else None,
            'luma_601': (0.299 * r + 0.587 * g + 0.114 * b),
            'clipped_pct': 100 * clipped / count}


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--frames', type=int, default=30)
    p.add_argument('--roi', type=int, nargs=4, metavar=('X0', 'Y0', 'X1', 'Y1'),
                   help='user-chosen ROI in output-frame pixels')
    p.add_argument('--save', type=Path, required=True,
                   help='private .nv21 destination for the final frame')
    a = p.parse_args()
    if os.getuid() != 1000:
        p.error('run as the Phosh user (UID 1000)')
    if a.frames < 1:
        p.error('--frames must be positive')
    import gi
    gi.require_version('Gst', '1.0')
    gi.require_version('GstApp', '1.0')
    from gi.repository import Gst, GstApp  # noqa: F401; registers appsink methods
    Gst.init(None)
    pipe = Gst.parse_launch(
        f'pipewiresrc target-object=cmf-front num-buffers={a.frames} ! '
        'video/x-raw,format=NV21,width=1080,height=1440 ! '
        'appsink name=sink sync=false max-buffers=8 drop=false')
    sink = pipe.get_by_name('sink')
    frame = None
    started = time.monotonic()
    try:
        pipe.set_state(Gst.State.PLAYING)
        for i in range(a.frames):
            sample = sink.try_pull_sample((20 if i == 0 else 3) * Gst.SECOND)
            if sample is None:
                raise RuntimeError(f'missing frame {i}')
            buf = sample.get_buffer()
            ok, mapped = buf.map(Gst.MapFlags.READ)
            if not ok:
                raise RuntimeError('GStreamer buffer map failed')
            try:
                if len(mapped.data) < W * H * 3 // 2:
                    raise RuntimeError(f'short NV21 frame: {len(mapped.data)}')
                if i == a.frames - 1:
                    frame = bytes(mapped.data[:W * H * 3 // 2])
            finally:
                buf.unmap(mapped)
    finally:
        pipe.set_state(Gst.State.NULL)
        pipe.get_state(5 * Gst.SECOND)
    a.save.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    a.save.write_bytes(frame)
    os.chmod(a.save, 0o600)
    result = {'frames': a.frames, 'duration_s': time.monotonic() - started,
              'size': [W, H], 'format': 'NV21', 'range': 'BT.601 limited',
              'frame': str(a.save),
              'centre': measure(frame, (W * 2 // 5, H * 2 // 5, W * 3 // 5, H * 3 // 5)),
              'roi': measure(frame, tuple(a.roi)) if a.roi else None}
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
