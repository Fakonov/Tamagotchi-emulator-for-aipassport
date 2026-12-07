#!/usr/bin/env python3
"""gen_skins2.py -- bake the 8 face skins for the split-icon build.

Two changes against gen_skins.py:

1. The eight status icons are HIDDEN while rendering the SVG.  They are separate
   <g id="16_x"> / <g id="137_x"> groups, so a one-line <style> with attribute
   selectors removes them and the raster comes out clean (no inpainting smears).
   The firmware draws those icons itself from tama_icons.h, which is what lets
   the background scale independently of the icons.

2. The glass is FLATTENED: every pixel within 17/255 of the model's glass tone is
   replaced by that tone.  That kills the glass gradient and the 1 px seams the
   raster has around the matrix rectangle (they showed up as faint coloured
   lines above and below the dot area), while leaving the pastel flowers and the
   shell untouched.

Render: headless Edge, 1:1 on the SVG's own size.  CSS id selectors cannot start
with a digit, hence [id="16_0"] instead of #16_0.
"""
import os, re, subprocess, sys, pathlib
import xml.etree.ElementTree as ET
from PIL import Image, ImageDraw, ImageFilter

ROOT = pathlib.Path(r"<workstation>\Desktop\dsh sth\tama dg roms\tama roms")
WORK = pathlib.Path(r"<workspace>\tama-passport\docs\ui-m1\faces")
OUT = pathlib.Path(r"<workspace>\tama-passport\docs\ui-m1\skins")
HEADER = pathlib.Path(r"<workspace>\tama-passport\firmware\tama-passport\main\tama_skin_pos.h")
ICONS_HDR = pathlib.Path(r"<workspace>\tama-passport\firmware\tama-passport\main\tama_icons.h")
EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
NS = "{http://www.w3.org/2000/svg}"
NUM = re.compile(r"-?\d+(?:\.\d+)?")

MAT_W, MAT_H = 192, 96
MAT_X = (320 - MAT_W) // 2
MAT_Y = (240 - MAT_H) // 2

MODELS = [
    ('P1',        'TamagotchiP1',        '#FFFBC6'),
    ('P1J',       'TamagotchiP1',        '#FFFBC6'),
    ('P2',        'TamagotchiP1',        '#FFFBC6'),
    ('ANGEL',     'TamagotchiAngel',     '#BDD9E2'),
    ('MORINO',    'TamagotchiMorino',    '#98B89D'),
    ('MOTHRA',    'TamagotchiMothra',    '#FFFDDD'),
    ('UMINO',     'TamagotchiUmino',     '#ACC5C8'),
    ('GENJINTCH', 'TamagotchiGenjintch', '#ADA5A3'),
]
FLAT_TOL = 17          # per-channel tolerance for "this pixel is glass"

# The two rows of printed icons sit outside the matrix rectangle, so hiding the
# SVG groups still leaves their drop shadow / anti-aliased fringe baked in.  The
# firmware paints those glyphs itself now, so anything left there is a ghost.
# Inside these bands we widen the flatten tolerance a lot; the shells and the
# pastel decoration are >60/255 away from the glass tone and survive.
ICON_BANDS = ((28, 68), (172, 216))
# keep the band flush with the dot-matrix window (x = MAT_X .. MAT_X+MAT_W-1) so
# the flattened strip cannot read as a light bar running past the glass edge
ICON_BAND_X = (MAT_X, MAT_X + MAT_W - 1)
BAND_TOL = 80          # Morino's teal stripes sit ~70/255 off its glass tone
ICON_PAD = 2           # grow each slot a little to swallow its anti-aliased rim


def parse_icon_boxes(model):
    """Screen-space bbox of every icon slot, read back from the generated header.

    The skins used to blank whole horizontal bands, which also wiped the glass
    bezel's shading and left the matrix window crowding the frame.  Blanking
    exactly the slot rectangles keeps the SVG's screen well intact."""
    try:
        t = ICONS_HDR.read_text(encoding='utf-8')
    except OSError:
        return []
    m = re.search(r'TAMA_ICONS_%s\s*\[\s*\d+\s*\]\s*=\s*\{(.*?)\n\};' % model, t, re.S)
    if not m:
        return []
    out = []
    for e in re.finditer(r'\{\s*\d+,\s*\d+,\s*(-?\d+),\s*(-?\d+),\s*(\d+),\s*(\d+),', m.group(1)):
        x, y, w, h = (int(e.group(i)) for i in (1, 2, 3, 4))
        if w > 0 and h > 0:
            out.append((x, y, w, h))
    return out


def grid_rect(svg):
    r = ET.parse(svg).getroot()
    disp = None
    for g in r.iter(NS + 'g'):
        if g.get('id') == 'display':
            disp = g
            break
    xs, ys = [], []
    for g in disp:
        if not (g.get('id') or '').startswith('col_'):
            continue
        for p in g.iter(NS + 'path'):
            v = [float(x) for x in NUM.findall(p.get('d', ''))]
            xs += v[0::2]
            ys += v[1::2]
    return min(xs), min(ys), max(xs), max(ys)


# Which SVG ids are the eight function icons, per model.
#
# The P1 family and MORINO carry them as <g id="16_0">..<g id="137_3"> (four
# segments per band).  MOTHRA / UMINO / GENJINTCH use a different segment set:
# one segment in the 16/137 space plus 34_0 / 36_0 / 38_0 on the top band and
# 155_3 / 157_3 / 159_3 on the bottom one.  The old regex only matched (16|137)_x,
# so those three models kept six printed icons baked into the skin -- that is
# what put the faked selection layer on top of static artwork.
ICON_IDS = {
    'TamagotchiP1':        ['16_0', '16_1', '16_2', '16_3', '137_0', '137_1', '137_2', '137_3'],
    'TamagotchiAngel':     ['16_0', '16_1', '16_2', '16_3', '137_0', '137_1', '137_2', '137_3'],
    'TamagotchiMorino':    ['16_0', '16_1', '16_2', '16_3', '137_0', '137_1', '137_2', '137_3'],
    'TamagotchiMothra':    ['16_0', '34_0', '36_0', '38_0', '159_3', '157_3', '155_3', '137_3'],
    'TamagotchiUmino':     ['16_0', '34_0', '36_0', '38_0', '159_3', '157_3', '155_3', '137_3'],
    'TamagotchiGenjintch': ['16_0', '34_0', '36_0', '38_0', '159_3', '157_3', '155_3', '137_3'],
}


def icon_ids(svg):
    stem = svg.stem
    if stem in ICON_IDS:
        return ICON_IDS[stem]
    t = svg.read_text(encoding='utf-8', errors='replace')
    return [i for i in re.findall(r'id="([^"]+)"', t) if re.fullmatch(r'(16|137)_\d+', i)]


def render_no_icons(svg, png, hide='icons'):
    ids = icon_ids(svg)
    t = svg.read_text(encoding='utf-8', errors='replace')
    if hide == 'icons':
        # Hide the printed icons AND the dot grid.  The firmware paints both
        # itself now; leaving the SVG grid in bakes a second lattice into the
        # glass that the matrix can never line up with.
        ids = list(ids) + ['display']
    elif hide == 'grid':
        # keep the printed icons, drop only the dot lattice: the 32 col_* groups
        # fuse into one black slab once the SVG is rasterised at 320 px.  The
        # icon groups live inside <g id="display"> too, so hiding the parent
        # would take them with it -- select the columns by prefix instead.
        css = ('<style>[id^="col_"]{display:none}</style>')
        i = t.index('>', t.index('<svg')) + 1
        tmp = WORK / ('_raw_grid_' + svg.stem + '.svg')
        tmp.write_text(t[:i] + css + t[i:], encoding='utf-8')
        m = re.search(r'<svg[^>]*width="(\d+)"[^>]*height="(\d+)"', t)
        w, h = (m.group(1), m.group(2)) if m else ('696', '858')
        if png.exists():
            png.unlink()
        subprocess.run([EDGE, '--headless=new', '--disable-gpu', '--hide-scrollbars',
                        '--force-device-scale-factor=1', '--window-size=%s,%s' % (w, h),
                        '--screenshot=%s' % png, 'file:///' + str(tmp).replace('\\', '/')],
                       check=False, capture_output=True)
        if not png.exists():
            raise SystemExit('edge produced no png for %s' % svg.name)
        return list(ids) + ['col_*']
    elif hide == 'none':
        ids = []            # keep the artwork exactly as drawn
    css = '<style>' + ','.join('[id="%s"]' % i for i in ids) + '{display:none}</style>' if ids else ''
    i = t.index('>', t.index('<svg')) + 1
    tmp = WORK / ('_noicon_' + svg.stem + '.svg')
    tmp.write_text(t[:i] + css + t[i:], encoding='utf-8')
    m = re.search(r'<svg[^>]*width="(\d+)"[^>]*height="(\d+)"', t)
    w, h = (m.group(1), m.group(2)) if m else ('696', '858')
    if png.exists():
        png.unlink()
    subprocess.run([EDGE, '--headless=new', '--disable-gpu', '--hide-scrollbars',
                    '--force-device-scale-factor=1', '--window-size=%s,%s' % (w, h),
                    '--screenshot=%s' % png, 'file:///' + str(tmp).replace('\\', '/')],
                   check=False, capture_output=True)
    if not png.exists():
        raise SystemExit('edge produced no png for %s' % svg.name)
    return ids


def bake(png, base_hex, svg, boxes=()):
    gx0, gy0, gx1, gy1 = grid_rect(svg)
    src = Image.open(png).convert('RGB')
    scale = MAT_W / (gx1 - gx0)
    cw, ch = 320.0 / scale, 240.0 / scale
    cx = (gx0 + gx1) / 2.0 - cw / 2.0
    cy = (gy0 + gy1) / 2.0 - ch / 2.0
    im = src.crop((int(round(cx)), int(round(cy)),
                   int(round(cx + cw)), int(round(cy + ch)))).resize((320, 240), Image.LANCZOS)

    base = tuple(int(base_hex[i:i + 2], 16) for i in (1, 3, 5))
    px = im.load()
    flat = 0

    # Only the slots themselves get blanked, not the whole band: the glass well
    # in the SVG carries a bezel shadow that must survive, and the matrix window
    # sits inside it rather than on top of it.
    pads = []
    for (bx, by, bw, bh) in boxes:
        pads.append((bx - ICON_PAD, by - ICON_PAD,
                     bx + bw - 1 + ICON_PAD, by + bh - 1 + ICON_PAD))

    for (x0, y0, x1, y1) in pads:
        for y in range(max(0, y0), min(240, y1 + 1)):
            for x in range(max(0, x0), min(320, x1 + 1)):
                c = px[x, y]
                if max(abs(c[0] - base[0]), abs(c[1] - base[1]), abs(c[2] - base[2])) <= BAND_TOL:
                    px[x, y] = base
                    flat += 1

    # The matrix window itself is no longer painted here: the firmware's canvas
    # samples the skin underneath, so the glass keeps its stripes and its bezel
    # shadow instead of turning into a flat plate.  Only the icon slots are
    # blanked, and only their own pixels.
    return im, flat


def to_rgb565(im):
    out = bytearray()
    px = im.load()
    for y in range(im.height):
        for x in range(im.width):
            r, g, b = px[x, y]
            v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            out += bytes((v & 0xFF, v >> 8))
    return bytes(out)


def main():
    OUT.mkdir(parents=True, exist_ok=True)
    WORK.mkdir(parents=True, exist_ok=True)
    # RAW=1 bakes the artwork untouched: the printed icons and the dot grid stay
    # on the skin, and the firmware's ink layer is expected to be switched off so
    # nothing doubles.  That is the only way to keep the shell's shading intact.
    # RAW=grid keeps the printed icons but drops the lattice, which is the only
    # combination that shows the real shell while leaving room for the matrix.
    raw = os.environ.get('RAW', 'grid')
    cache = {}
    for name, stem, base in MODELS:
        svg = ROOT / (stem + '.svg')
        png = WORK / (('_raw_' + raw + '_') + stem + '.png')
        if stem not in cache:
            cache[stem] = render_no_icons(svg, png, raw)
        boxes = [] if raw != 'icons' else parse_icon_boxes(name)
        im, flat = bake(png, base, svg, boxes)
        im.save(OUT / (name + '.png'))
        (OUT / (name + '.565')).write_bytes(to_rgb565(im))
        print('%-10s %-12s px flattened: %5d (%d slots)' %
              (name, raw + ',', flat, len(boxes)))


if __name__ == '__main__':
    main()

