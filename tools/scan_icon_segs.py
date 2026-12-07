#!/usr/bin/env python3
"""scan_icon_segs.py -- where are the eight function icons in each face SVG?

The P1 family carries them as <g id="16_0">..<g id="137_3">; the 16 KiB models
use a different set of LCD segments (MORINO: 16_0-3 + 137_0-3, the other three:
16_0 / 137_3 / 155_3 / 157_3 / 159_3 / 34_0 / 36_0 / 38_0).  gen_skins2.py
only ever hid (16|137)_x, which is why MOTHRA / UMINO / GENJINTCH kept six
printed icons on the skin.

This tool prints the bounding box of every candidate element so the eight icons
can be ordered into screen slots (top row left->right, then bottom row).

    python tools/scan_icon_segs.py <svg...>
"""
import re
import sys
import pathlib
import xml.etree.ElementTree as ET

NS = '{http://www.w3.org/2000/svg}'
NUM = re.compile(r'-?\d+(?:\.\d+)?')

# Segments that are NOT part of the 32x16 matrix (the matrix is drawn by
# <g id="display"> with col_* groups).
CANDIDATE = re.compile(r'^(16|137|155|157|159|34|36|38)_\d+$')


def path_points(el):
    xs, ys = [], []
    for p in el.iter(NS + 'path'):
        v = [float(x) for x in NUM.findall(p.get('d', ''))]
        xs += v[0::2]
        ys += v[1::2]
    return xs, ys


def scan(svg):
    """Return id -> bbox, keeping the SMALLEST element per id.

    Several ids appear more than once in the file (a <defs>/<clipPath> copy and
    the visible one); the visible icon is the compact one, the decoys can span
    the whole panel.
    """
    root = ET.parse(svg).getroot()
    best = {}
    for el in root.iter():
        eid = el.get('id') or ''
        if not CANDIDATE.match(eid):
            continue
        xs, ys = path_points(el)
        if not xs:
            continue
        box = (min(xs), min(ys), max(xs), max(ys))
        area = (box[2] - box[0]) * (box[3] - box[1])
        if eid not in best or area < best[eid][0]:
            best[eid] = (area, box)
    return {k: v[1] for k, v in best.items()}


def main():
    files = sys.argv[1:]
    if not files:
        print(__doc__)
        return
    for f in files:
        p = pathlib.Path(f)
        found = scan(p)
        print('=== %s : %d candidate segments ===' % (p.name, len(found)))
        ordered = sorted(found.items(), key=lambda kv: (round(kv[1][1] / 60), kv[1][0]))
        for eid, (x0, y0, x1, y1) in ordered:
            print('  %-8s x %6.1f..%6.1f  y %6.1f..%6.1f   cx %6.1f cy %6.1f  %5.1f x %5.1f'
                  % (eid, x0, x1, y0, y1, (x0 + x1) / 2, (y0 + y1) / 2, x1 - x0, y1 - y0))
        print()


if __name__ == '__main__':
    main()
