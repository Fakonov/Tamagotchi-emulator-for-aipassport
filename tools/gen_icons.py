# gen_icons.py -- extract the eight icon segment groups (`<byte>_<bit>`, e.g.
# 16_0, 137_3, 157_3, 36_0) from each face and bake 8-bit alpha masks.
#
# Every model has eight lamps.  The segment numbers differ: P1/P1J/P2/Angel/Morino
# use 16_0..16_3 over 137_0..137_3, while Mothra/Umino/Genjintch use 16_0/34_0/
# 36_0/38_0 over 159_3/157_3/155_3/137_3.  Those numbers are hardware, so the
# table must carry them verbatim -- the firmware reads `vram[byte] >> bit` and
# nothing else.  (Whether the ROM ever lights a given lamp is a ROM question; the
# emulator answers it live, the firmware must not invent a cursor.)
#
# Where the box comes from: the lamp groups in this library are not clean.  Some
# carry the id on a `<g>`, some on a bare `<path>` (Morino is mixed).  Several mix
# the lamp with a background blob one row down (Umino 36_0), with a stray control
# point 185 px away (Genjintch 38_0), or with a 289 x 289 decoration triangle
# (Morino 137_1).  Path data therefore cannot decide the box: the face is
# rendered once with every lamp painted its own flat colour and the box is read
# back from the pixels.  What is painted is what the player sees.
import os, re, subprocess
import pathlib
import xml.etree.ElementTree as ET
from PIL import Image

ROOT = pathlib.Path(r'<workstation>\Desktop\dsh sth\tama dg roms\tama roms')
WORK = pathlib.Path(r'<workspace>\tama-passport\docs\ui-m1\faces')
HDR  = pathlib.Path(r'<workspace>\tama-passport\firmware\tama-passport\main\tama_icons.h')
EDGE = r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
NS = '{http://www.w3.org/2000/svg}'
NUM = re.compile(r'-?\d+(?:\.\d+)?')
SEGID = re.compile(r'^(\d+)_(\d+)$')
# The eight lamp addresses.  Everything else that carries an `X_Y` id is a matrix
# dot from the `<g id="display">` grid, not an icon -- the grid spells its cells
# the same way (0_0, 2_0, 4_0 ...), so a bare regex match is not enough.
ICON_BYTES = (16, 34, 36, 38, 137, 155, 157, 159)
MAX_ICONS = 10

MODELS = ['P1', 'P1J', 'P2', 'ANGEL', 'MORINO', 'MOTHRA', 'UMINO', 'GENJINTCH']
SVG_OF = {'P1': 'TamagotchiP1.svg', 'P1J': 'TamagotchiP1.svg', 'P2': 'TamagotchiP1.svg',
          'ANGEL': 'TamagotchiAngel.svg', 'MORINO': 'TamagotchiMorino.svg',
          'MOTHRA': 'TamagotchiMothra.svg', 'UMINO': 'TamagotchiUmino.svg',
          'GENJINTCH': 'TamagotchiGenjintch.svg'}
PNG_OF = {'P1': 'TamagotchiP1.png', 'P1J': 'TamagotchiP1.png', 'P2': 'TamagotchiP1.png',
          'ANGEL': 'TamagotchiAngel.png', 'MORINO': 'TamagotchiMorino.png',
          'MOTHRA': 'TamagotchiMothra.png', 'UMINO': 'TamagotchiUmino.png',
          'GENJINTCH': 'TamagotchiGenjintch.png'}

# One opaque colour per lamp for the measuring render.  Every pair is >120 apart in
# L1 RGB -- the first attempt used a yellow/orange pair 80 apart and the two lamps
# bled into each other's box.  Nothing ships with these colours.
TAG_RGB = [(255, 0, 0), (0, 160, 0), (0, 0, 255), (255, 255, 0),
           (0, 255, 255), (255, 0, 255), (255, 128, 0), (128, 0, 255)]
TAG_TOL = 70      # L1 distance in RGB; nearest colour wins inside this radius

# Fallback geometry for the faces whose lamp shares an element with a decoration
# that is painted too (Morino 137_0/137_1, Genjintch 137_3): the painted box then
# spans half the shell and pixels alone cannot separate the glyph.  The eight lamps
# live on exactly two rows -- measured across all eight faces, the top row spans
# y 299..352 and the bottom row y 555..620 -- so a point cluster inside the row
# band is the next best witness.
ROW_BANDS = ((288, 368), (540, 640))
CLUSTER_R = 40.0


def icon_ids(svg_name):
    """The lamp ids that actually appear in this face, in document order."""
    t = (ROOT / svg_name).read_text(encoding='utf-8', errors='replace')
    out = []
    for i in re.findall(r'id="([^"]+)"', t):
        m = SEGID.match(i)
        if m and int(m.group(1)) in ICON_BYTES and i not in out:
            out.append(i)
    return out


def _bbox_of_colours(png):
    """Nearest-colour bbox of every TAG colour in a rendered face, in pixels."""
    im = Image.open(png).convert('RGB')
    W, H = im.size
    raw = im.tobytes()
    bb = {}
    for y in range(H):
        row = y * W * 3
        for x in range(W):
            i = row + x * 3
            r = raw[i]; g = raw[i + 1]; b = raw[i + 2]
            # the shell is grey and desaturated; only a painted lamp carries
            # enough chroma to be worth a match, and skipping the rest keeps this
            # a fraction of a second per face
            if abs(r - g) + abs(g - b) + abs(r - b) < 60:
                continue
            k, bd = -1, 1 << 30
            for j, (tr, tg, tb) in enumerate(TAG_RGB):
                d = abs(r - tr) + abs(g - tg) + abs(b - tb)
                if d < bd: k, bd = j, d
            if bd >= TAG_TOL:
                continue
            cur = bb.get(k)
            if cur is None: bb[k] = [x, y, x, y]
            else:
                if x < cur[0]: cur[0] = x
                if y < cur[1]: cur[1] = y
                if x > cur[2]: cur[2] = x
                if y > cur[3]: cur[3] = y
    return {k: (v[0], v[1], v[2] + 1, v[3] + 1) for k, v in bb.items()}


def lamp_boxes(svg_name, ids):
    """Visible-pixel bbox of every lamp, in SVG user units.

    Renders the face once with each lamp painted its own flat colour.  An id that
    only lives inside <defs>/<clipPath> is never painted and simply drops out, so
    the decoy copies handle themselves."""
    txt = (ROOT / svg_name).read_text(encoding='utf-8', errors='replace')
    m = re.search(r'<svg[^>]*>', txt)
    head = m.group(0)
    wm = re.search(r'width="([\d.]+)"', head)
    hm = re.search(r'height="([\d.]+)"', head)
    W = int(float(wm.group(1))) if wm else 696
    H = int(float(hm.group(1))) if hm else 858

    css = ['<style>']
    for i, c in zip(ids, TAG_RGB):
        r, g, b = c
        sel = '[id="%s"],[id="%s"] *' % (i, i)
        css.append('%s{fill:rgb(%d,%d,%d)!important;stroke:rgb(%d,%d,%d)!important}'
                   % (sel, r, g, b, r, g, b))
    css.append('</style>')
    out_svg = txt[:m.end()] + ''.join(css) + txt[m.end():]
    tmp = (WORK / ('_lamp_' + pathlib.Path(svg_name).stem + '.svg')).resolve()
    png = (WORK / ('_lamp_' + pathlib.Path(svg_name).stem + '.png')).resolve()
    tmp.write_text(out_svg, encoding='utf-8')
    if png.exists(): png.unlink()
    subprocess.run([EDGE, '--headless=new', '--disable-gpu', '--hide-scrollbars',
                    '--force-device-scale-factor=1', '--window-size=%d,%d' % (W, H),
                    '--screenshot=%s' % png, 'file:///' + str(tmp).replace('\\', '/')],
                   check=False, capture_output=True)
    if not png.exists():
        raise SystemExit('edge produced no png for ' + svg_name)

    px = _bbox_of_colours(png)
    return {gid: px[k] for k, gid in enumerate(ids) if k in px}


def _densest_box(pts, r=CLUSTER_R):
    """bbox of the densest cluster of points."""
    best = []
    for s in pts:
        near = [p for p in pts
                if abs(p[0] - s[0]) <= r and abs(p[1] - s[1]) <= r]
        if len(near) > len(best): best = near
    xs = [p[0] for p in best]; ys = [p[1] for p in best]
    return min(xs), min(ys), max(xs), max(ys)


def point_boxes(svg_name):
    """Fallback bbox per lamp: densest point cluster inside the icon row band.

    A lamp sits on one of exactly two rows, so a blob between them (Umino 36_0,
    Genjintch 38_0) cannot win the cluster vote; a decoration triangle sharing the
    element (Morino 137_0/137_1) is far enough away to fall outside CLUSTER_R."""
    root = ET.parse(ROOT / svg_name).getroot()
    found = {}
    for el in root.iter():
        gid = el.get('id') or ''
        m = SEGID.match(gid)
        if not m or int(m.group(1)) not in ICON_BYTES: continue
        tag = el.tag[len(NS):] if el.tag.startswith(NS) else el.tag
        if tag == 'g':      paths = list(el.iter(NS + 'path'))
        elif tag == 'path': paths = [el]
        else: continue
        pts = []
        for p in paths:
            v = [float(x) for x in NUM.findall(p.get('d', ''))]
            pts += list(zip(v[0::2], v[1::2]))
        if len(pts) < 4: continue

        band, best_n = None, -1
        for lo, hi in ROW_BANDS:
            n = sum(1 for p in pts if lo <= p[1] <= hi)
            if n > best_n: best_n, band = n, (lo, hi)
        inner = [p for p in pts if band[0] <= p[1] <= band[1]]
        if len(inner) >= 4: pts = inner

        x0, y0, x1, y1 = _densest_box(pts)
        if (x1 - x0) > 90 or (y1 - y0) > 90: continue
        old = found.get(gid)
        if old is None or (x1 - x0) * (y1 - y0) < (old[2] - old[0]) * (old[3] - old[1]):
            found[gid] = (x0, y0, x1, y1)
    return found


def groups(svg_name):
    """The eight icon groups of one face, in reading order.

    Returns [(byte, bit, gid, x0, y0, x1, y1)] with the box in SVG user units.
    The order is geometric -- TAMA_ICONS[i] decides which lamp bit lights which
    tile, so the tiles must run left to right with the top row first."""
    ids = icon_ids(svg_name)
    px = lamp_boxes(svg_name, ids)
    pt = None
    out = []
    for gid in ids:
        b = px.get(gid)
        if b is None or (b[2] - b[0]) > 90 or (b[3] - b[1]) > 90:
            if pt is None: pt = point_boxes(svg_name)
            b = pt.get(gid)
            if b is None:
                print('  no box for', gid)
                continue
            print('  point-box for', gid, b[2] - b[0], b[3] - b[1])
        x0, y0, x1, y1 = b
        if (x1 - x0) > 90 or (y1 - y0) > 90:
            print('  drop group', gid, x1 - x0, y1 - y0)
            continue
        m = SEGID.match(gid)
        out.append((int(m.group(1)), int(m.group(2)), gid, x0, y0, x1, y1))
    # The two icon rows sit ~266 SVG px apart, so a 120 px bucket splits them
    # cleanly; inside a row, x decides.
    out.sort(key=lambda e: (round((e[4] + e[6]) / 120.0), e[3]))
    return out


def grid_rect(svg_name):
    t = ET.parse(ROOT / svg_name); r = t.getroot()
    disp = None
    for g in r.iter(NS + 'g'):
        if g.get('id') == 'display': disp = g; break
    xs, ys = [], []
    for g in disp:
        if not (g.get('id') or '').startswith('col_'): continue
        for p in g.iter(NS + 'path'):
            v = [float(x) for x in NUM.findall(p.get('d', ''))]
            xs += v[0::2]; ys += v[1::2]
    return min(xs), min(ys), max(xs), max(ys)


def to_a8(im, w, h):
    """8-bit alpha: how much ink covers this pixel.

    The tile comes out of the LANCZOS-scaled face, so the glyph edges carry
    proper antialiasing.  Thresholding that to 1 bpp (the old to_a1) threw the
    ramp away and the firmware-drawn icons came out with hard stair-steps.

    alpha is measured against the LOCAL background (a blurred copy of the tile),
    not against the brightest pixel: the tiles sit on pale pink/blue blobs, and a
    global reference turned the blob's own tint into a faint grey box around
    every icon.  With a local reference only pixels darker than their
    surroundings become ink, so bare blob stays fully transparent."""
    from PIL import ImageFilter
    bg = im.filter(ImageFilter.GaussianBlur(6)).load()
    px = im.load()
    out = bytearray(w * h)
    for y in range(h):
        for x in range(w):
            r, g, b = px[x, y][:3]
            br, bgc, bb = bg[x, y][:3]
            lum = (r * 299 + g * 587 + b * 114) // 1000
            bl = (br * 299 + bgc * 587 + bb * 114) // 1000
            if bl < 24:
                bl = 24
            a = (bl - lum) * 255 // bl
            out[y * w + x] = 0 if a < 0 else (255 if a > 255 else a)
    return bytes(out)


def main():
    icons = {}
    for name in MODELS:
        src = Image.open(WORK / PNG_OF[name]).convert('RGB')
        gx0, gy0, gx1, gy1 = grid_rect(SVG_OF[name])
        scale = 192.0 / (gx1 - gx0)
        cw = 320.0 / scale
        ch = 240.0 / scale
        cx = (gx0 + gx1) / 2.0 - cw / 2.0
        cy = (gy0 + gy1) / 2.0 - ch / 2.0
        crop = src.crop((int(round(cx)), int(round(cy)),
                         int(round(cx + cw)), int(round(cy + ch)))).resize((320, 240), Image.LANCZOS)
        items = []
        for byte, bit, gid, x0, y0, x1, y1 in groups(SVG_OF[name]):
            sx = int(round((x0 - cx) * scale)) - 1
            sy = int(round((y0 - cy) * scale)) - 1
            sw = max(2, int(round((x1 - x0) * scale)) + 2)
            sh = max(2, int(round((y1 - y0) * scale)) + 2)
            if sw > 70 or sh > 70:
                print('  skip', name, gid, 'too big', sw, sh)
                continue
            sx = max(0, min(320 - sw, sx))
            sy = max(0, min(240 - sh, sy))
            tile = crop.crop((sx, sy, sx + sw, sy + sh))
            items.append((byte, bit, sx, sy, sw, sh, to_a8(tile, sw, sh)))
            if len(items) >= MAX_ICONS: break
        icons[name] = items
        print(name, 'icons', len(items))
        for i, (byte, bit, x, y, w, h, _bits) in enumerate(items):
            print('   %d  %s  screen (%3d,%3d) %2dx%2d' % (i, '%d_%d' % (byte, bit), x, y, w, h))
        if len(items) != 8:
            print('  !! %s: expected 8 icon groups, got %d' % (name, len(items)))

    lines = ['/* tama_icons.h -- generated by tools/gen_icons.py',
             ' * Per-model icon segments: (VRAM byte, bit) + 8-bit alpha mask.',
             ' * Eight lamps on every model; the segment numbers are hardware.',
             ' */',
             '#pragma once',
             '#include <stdint.h>',
             '#include "lvgl.h"',
             '']
    for name in MODELS:
        for i, (byte, bit, x, y, w, h, bits) in enumerate(icons[name]):
            var = 'ICON_%s_%d' % (name, i)
            lines.append('static const uint8_t %s[%d] = {' % (var, max(1, len(bits))))
            if bits:
                for k in range(0, len(bits), 16):
                    lines.append('    ' + ', '.join('0x%02X' % b for b in bits[k:k + 16]) + ',')
            else:
                lines.append('    0x00,')
            lines.append('};')
    lines.append('')
    lines.append('typedef struct { uint8_t byte, bit; int16_t x, y; uint8_t w, h; const uint8_t *bits; } tama_icon_t;')
    lines.append('')
    for name in MODELS:
        lines.append('static const tama_icon_t TAMA_ICONS_%s[%d] = {' % (name, MAX_ICONS))
        for i, (byte, bit, x, y, w, h, bits) in enumerate(icons[name]):
            lines.append('    { %d, %d, %d, %d, %d, %d, ICON_%s_%d },' % (byte, bit, x, y, w, h, name, i))
        for _ in range(MAX_ICONS - len(icons[name])):
            lines.append('    { 0, 0, 0, 0, 0, 0, NULL },')
        lines.append('};')
    lines.append('')
    lines.append('static const tama_icon_t *const TAMA_ICONS[8] = {')
    for name in MODELS:
        lines.append('    TAMA_ICONS_%s,' % name)
    lines.append('};')
    lines.append('')
    HDR.write_text('\n'.join(lines) + '\n', encoding='utf-8', newline='\n')
    print('wrote', HDR, HDR.stat().st_size, 'bytes')

    # one contact sheet: rows = models, columns = the eight lamps in table order,
    # so a mis-clustered mask is visible at a glance instead of on the device
    S = 44
    sheet = Image.new('L', (8 * S, len(MODELS) * S), 255)
    for r, name in enumerate(MODELS):
        for i, (byte, bit, x, y, w, h, bits) in enumerate(icons[name]):
            if not bits: continue
            sheet.paste(Image.frombytes('L', (w, h), bits), (i * S + 4, r * S + 4))
    out_png = WORK / '_icons_sheet.png'
    sheet.save(out_png)
    print('wrote', out_png)


if __name__ == '__main__':
    main()

