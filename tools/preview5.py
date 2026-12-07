# preview5.py -- keep as much of the face SVG as possible: the icon bands, the
# coloured flowers behind them, the bezel and a slice of the shell on both sides.
# The only thing we replace is the 32x16 matrix itself, which becomes the live
# glass (base colour + lit segments).
import os, json
import xml.etree.ElementTree as ET
from PIL import Image, ImageDraw

ROOT = r'<workstation>\Desktop\dsh sth\tama dg roms\tama roms'
WORK = r'<workspace>\tama-passport\docs\ui-m1\faces'
SEGS = json.load(open(r'<workspace>\tama-passport\tools\segmaps.json', encoding='utf-8'))
NS = '{http://www.w3.org/2000/svg}'
import re
NUM = re.compile(r'-?\d+(?:\.\d+)?')
INK = (26, 30, 22)

MODELS = [
    ('P1',        'TamagotchiP1.png',        r'<workstation>\tama-probe\p1_vram.bin',    '#FFFBC6', 'TamagotchiP1'),
    ('P1J',       'TamagotchiP1.png',        r'<workstation>\tama-probe\p1_vram.bin',    '#FFFBC6', 'TamagotchiP1'),
    ('P2',        'TamagotchiP1.png',        r'<workstation>\tama-probe\p1_vram.bin',    '#FFFBC6', 'TamagotchiP1'),
    ('ANGEL',     'TamagotchiAngel.png',     r'<workstation>\tama-probe\angel.vram',    '#BDD9E2', 'TamagotchiAngel'),
    ('MORINO',    'TamagotchiMorino.png',    r'<workstation>\tama-probe\morino.vram',   '#98B89D', 'TamagotchiMorino'),
    ('MOTHRA',    'TamagotchiMothra.png',    r'<workstation>\tama-probe\p1_vram.bin',    '#FFFDDD', 'TamagotchiMothra'),
    ('UMINO',     'TamagotchiUmino.png',     r'<workstation>\tama-probe\umino.vram',    '#ACC5C8', 'TamagotchiUmino'),
    ('GENJINTCH', 'TamagotchiGenjintch.png', r'<workstation>\tama-probe\p1_vram.bin',    '#ADA5A3', 'TamagotchiGenjintch'),
]

def grid_rect(svg):
    t = ET.parse(os.path.join(ROOT, svg)); r = t.getroot()
    disp = None
    for g in r.iter(NS + 'g'):
        if g.get('id') == 'display':
            disp = g; break
    xs, ys = [], []
    for g in disp:
        if not (g.get('id') or '').startswith('col_'): continue
        for p in g.iter(NS + 'path'):
            v = [float(x) for x in NUM.findall(p.get('d', ''))]
            xs += v[0::2]; ys += v[1::2]
    return min(xs), min(ys), max(xs), max(ys)

SVG_OF = {
    'TamagotchiP1': 'TamagotchiP1.svg', 'TamagotchiAngel': 'TamagotchiAngel.svg',
    'TamagotchiMorino': 'TamagotchiMorino.svg', 'TamagotchiMothra': 'TamagotchiMothra.svg',
    'TamagotchiUmino': 'TamagotchiUmino.svg', 'TamagotchiGenjintch': 'TamagotchiGenjintch.svg',
}

def hex2rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))

def make(name, png, vram_path, base, segname):
    src = Image.open(os.path.join(WORK, png)).convert('RGB')
    gx0, gy0, gx1, gy1 = grid_rect(SVG_OF[segname])

    # keep the icon bands (about 100 px above/below) and 60 px of shell on the sides
    cx0, cy0 = max(0, gx0 - 120), max(0, gy0 - 110)
    cx1, cy1 = min(src.width, gx1 + 120), min(src.height, gy1 + 140)
    crop = src.crop((int(cx0), int(cy0), int(cx1), int(cy1)))

    cw, ch = crop.size
    scale = 320.0 / cw                 # fill the panel width, crop vertically
    out_h = int(round(ch * scale))
    crop = crop.resize((320, out_h), Image.LANCZOS)

    canvas = Image.new('RGB', (320, 240), hex2rgb(base))
    oy = (out_h - 240) // 2
    canvas.paste(crop, (0, -oy))

    vram = open(vram_path, 'rb').read()
    grid = SEGS[segname]
    px = (gx1 - gx0) * scale / 32.0
    py = (gy1 - gy0) * scale / 16.0
    gx = (gx0 - cx0) * scale
    gy = (gy0 - cy0) * scale - oy

    d = ImageDraw.Draw(canvas)
    d.rectangle([gx, gy, gx + px * 32, gy + py * 16], fill=hex2rgb(base))
    for r in range(16):
        for c in range(32):
            idx, bit = grid[r][c]
            if idx < len(vram) and ((vram[idx] >> bit) & 1):
                x0 = gx + c * px + px * 0.10
                y0 = gy + r * py + py * 0.10
                d.rectangle([x0, y0, x0 + px * 0.80, y0 + py * 0.80], fill=INK)
    return canvas

if __name__ == '__main__':
    outs = []
    for name, png, vram, base, seg in MODELS:
        im = make(name, png, vram, base, seg)
        p = os.path.join(WORK, 'detail_%s.png' % name)
        im.save(p)
        outs.append((name, im))
        print('wrote', p)
    sheet = Image.new('RGB', (320 * 2 + 10, 240 * 4 + 30), (12, 12, 14))
    for i, (name, im) in enumerate(outs):
        sheet.paste(im, ((i % 2) * 330, (i // 2) * 250))
    sheet.save(os.path.join(WORK, 'detail_all.png'))
    print('wrote detail_all.png', sheet.size)

