#!/usr/bin/env python3
"""Measure a private, downscaled Snapshot JPEG on the Mac using ffmpeg."""
import argparse
import json
import subprocess
from pathlib import Path


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('jpeg', type=Path)
    p.add_argument('--roi', type=int, nargs=4, metavar=('X0', 'Y0', 'X1', 'Y1'))
    a = p.parse_args()
    info = json.loads(subprocess.check_output([
        'ffprobe', '-v', 'error', '-select_streams', 'v:0',
        '-show_entries', 'stream=width,height', '-of', 'json', str(a.jpeg)]))
    w, h = (info['streams'][0][k] for k in ('width', 'height'))
    pixels = subprocess.check_output([
        'ffmpeg', '-v', 'error', '-i', str(a.jpeg), '-frames:v', '1',
        '-f', 'rawvideo', '-pix_fmt', 'rgb24', '-'])
    if len(pixels) != w * h * 3:
        p.error('unexpected decoded JPEG length')

    def measure(box):
        x0, y0, x1, y1 = box
        if not (0 <= x0 < x1 <= w and 0 <= y0 < y1 <= h):
            p.error('ROI outside JPEG')
        sums = [0, 0, 0]
        clipped = n = 0
        for y in range(y0, y1):
            for x in range(x0, x1):
                i = (y * w + x) * 3
                rgb = pixels[i:i+3]
                for channel in range(3):
                    sums[channel] += rgb[channel]
                clipped += any(v in (0, 255) for v in rgb)
                n += 1
        r, g, b = (v / n for v in sums)
        return {'box_xyxy': box, 'rgb': [r, g, b],
                'r_over_g': r / g if g else None,
                'b_over_g': b / g if g else None,
                'luma_601': .299*r + .587*g + .114*b,
                'clipped_pct': 100*clipped/n}

    print(json.dumps({'jpeg': str(a.jpeg), 'size': [w, h],
                      'centre': measure((w*2//5, h*2//5, w*3//5, h*3//5)),
                      'roi': measure(a.roi) if a.roi else None}, indent=2))


if __name__ == '__main__':
    main()
