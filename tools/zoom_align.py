# -*- coding: utf-8 -*-
"""zoom_align.py -- check that the firmware's icon layer really rides the skin.

The printed icons are LVGL objects standing at *skin* coordinates, while the
skin itself is drawn through lv_image_set_scale() (an image scales around its
own centre, i.e. 160,120 on a 320x240 panel).  So for a shot taken at ZOOM z
every glyph centre is expected at

    screen = 160 + (skin - 160) * z / 100

and mapping a measured screen position back with that formula has to give the
same skin coordinate at every zoom.  This script measures the dark ink blobs in
the two icon bands of a screenshot, un-maps them and prints the skin-space
positions; run it on two zooms and diff the columns -- a drift means the icon
layer and the artwork disagree (HANDOFF 10.2).

Usage:
    python tools\\zoom_align.py docs\\shots\\z100.png 100
    python tools\\zoom_align.py docs\\shots\\z120.png 120

The lit tile is a dark rounded box, not ink, so blobs are dropped when they are
bigger than MAX_INK px or fill their bounding box too solidly.
"""
import sys
from PIL import Image

INK_T = 110        # grey level under which a pixel counts as ink
MIN_INK = 12       # ignore single specks / grid dots
MAX_INK = 800      # lit tiles are ~1300 px, glyphs stay well under 500
SKIN_W, SKIN_H = 320, 240
HUD = (238, 214)   # bottom-right corner: the HUD tags live here


def blobs(im):
    """4-connected components of dark pixels -> [(area, x0, y0, x1, y1)]."""
    w, h = im.size
    px = im.load()
    dark = [[max(px[x, y]) < INK_T for x in range(w)] for y in range(h)]
    seen = [[False] * w for _ in range(h)]
    out = []
    for y in range(h):
        for x in range(w):
            if seen[y][x] or not dark[y][x]:
                continue
            stack = [(x, y)]
            seen[y][x] = True
            x0 = x1 = x
            y0 = y1 = y
            n = 0
            while stack:
                cx, cy = stack.pop()
                n += 1
                if cx < x0: x0 = cx
                if cx > x1: x1 = cx
                if cy < y0: y0 = cy
                if cy > y1: y1 = cy
                for nx, ny in ((cx + 1, cy), (cx - 1, cy), (cx, cy + 1), (cx, cy - 1)):
                    if 0 <= nx < w and 0 <= ny < h and not seen[ny][nx] and dark[ny][nx]:
                        seen[ny][nx] = True
                        stack.append((nx, ny))
            out.append((n, x0, y0, x1, y1))
    return out


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    path, zpct = sys.argv[1], float(sys.argv[2])
    z = zpct / 100.0
    im = Image.open(path).convert('RGB')
    rows = []
    for n, x0, y0, x1, y1 in blobs(im):
        if n < MIN_INK or n > MAX_INK:
            continue
        bw, bh = x1 - x0 + 1, y1 - y0 + 1
        if n > 0.92 * bw * bh:          # solid rectangle: lit tile
            continue
        if x0 > HUD[0] and y0 > HUD[1]:  # HUD text
            continue
        cx = (x0 + x1) / 2.0
        cy = (y0 + y1) / 2.0
        rows.append(dict(
            n=n, screen=(cx, cy), box=(bw, bh),
            skin=(SKIN_W / 2 + (cx - SKIN_W / 2) / z,
                  SKIN_H / 2 + (cy - SKIN_H / 2) / z),
            skin_box=(bw / z, bh / z)))
    rows.sort(key=lambda r: (r['skin'][1] > 120, r['skin'][0]))
    print('%-6s %-18s %-16s %-14s %s' % ('area', 'screen', 'skin', 'box(px)', 'skin box'))
    for r in rows:
        print('%6d (%6.1f,%6.1f) (%7.2f,%7.2f) %4dx%-4d %5.1fx%-5.1f' % (
            r['n'], r['screen'][0], r['screen'][1],
            r['skin'][0], r['skin'][1], r['box'][0], r['box'][1],
            r['skin_box'][0], r['skin_box'][1]))
    print('%d ink blobs at ZOOM %g' % (len(rows), zpct))


if __name__ == '__main__':
    main()
