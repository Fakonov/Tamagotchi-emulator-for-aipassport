# preview_faces.py -- compose a 320x240 preview of each Tamagotchi face:
#   SVG face (shell + icons + bezel)  +  the emulator glass frame, aligned on
#   the 32x16 grid that the SVG itself defines.
import json, os, re, sys
from PIL import Image
import xml.etree.ElementTree as ET

ROOT = r'<workstation>\Desktop\dsh sth\tama dg roms\tama roms'
SHOTS = r'<workspace>\tama-passport\docs\ui-m1'
FACES = os.path.join(SHOTS, 'faces')
NS = '{http://www.w3.org/2000/svg}'
NUM = re.compile(r'-?\d+(?:\.\d+)?')

MODELS = [
    ('P1',        'TamagotchiP1.svg',        'P1'),
    ('P1J',       'TamagotchiP1.svg',        'P1J'),
    ('P2',        'TamagotchiP1.svg',        'P2'),
    ('ANGEL',     'TamagotchiAngel.svg',     'ANGEL'),
    ('MORINO',    'TamagotchiMorino.svg',    'MORINO'),
    ('MOTHRA',    'TamagotchiMothra.svg',    'MOTHRA'),
    ('UMINO',     'TamagotchiUmino.svg',     'UMINO'),
    ('GENJINTCH', 'TamagotchiGenjintch.svg', 'GENJINTCH'),
]

def grid_bbox(svg):
    """bbox of the 512 grid cells, from the path geometry (same source the
    segmap generator used)."""
    t = ET.parse(os.path.join(ROOT, svg)); r = t.getroot()
    disp = None
    for g in r.iter(NS + 'g'):
        if g.get('id') == 'display':
            disp = g; break
    xs, ys = [], []
    for p in disp.iter(NS + 'path'):
        pid = p.get('id')
        if not pid or '_' not in pid: continue
        a, b = pid.split('_')
        if not (a.isdigit() and b.isdigit()): continue
        byte, bit = int(a), int(b)
        if byte > 159:      # icon segments (16_*, 137_*)
            continue
        v = [float(x) for x in NUM.findall(p.get('d', ''))]
        xs += v[0::2]; ys += v[1::2]
    return min(xs), min(ys), max(xs), max(ys)

def make(model, svg, shot_name, pad_x=22, pad_top=72, pad_bot=72):
    src = Image.open(os.path.join(FACES, os.path.splitext(svg)[0] + '.png')).convert('RGB')
    gx0, gy0, gx1, gy1 = grid_bbox(svg)
    # the glass panel: the grid plus the icon bands above/below and a little
    # bezel on the sides (measured from the SVG render)
    cx0, cy0 = gx0 - pad_x, gy0 - pad_top
    cx1, cy1 = gx1 + pad_x, gy1 + pad_bot
    crop = src.crop((int(cx0), int(cy0), int(cx1), int(cy1)))
    cw, ch = crop.size
    scale = 240.0 / ch
    out_w = max(1, int(round(cw * scale)))
    crop = crop.resize((out_w, 240), Image.LANCZOS)

    canvas = Image.new('RGB', (320, 240), (24, 26, 28))
    ox = (320 - out_w) // 2
    canvas.paste(crop, (ox, 0))

    # glass frame from the emulator screenshot: 288x144 at (16,42) in 320x240
    shot = Image.open(os.path.join(SHOTS, shot_name, '00_boot.png')).convert('RGB')
    glass = shot.crop((16, 42, 16 + 288, 42 + 144))
    gw = int(round((gx1 - gx0) * scale))
    gh = int(round((gy1 - gy0) * scale))
    gx = ox + int(round((gx0 - cx0) * scale))
    gy = int(round((gy0 - cy0) * scale))
    glass = glass.resize((gw, gh), Image.LANCZOS)
    canvas.paste(glass, (gx, gy))
    return canvas

def main():
    outs = []
    for name, svg, shot in MODELS:
        im = make(name, svg, shot)
        p = os.path.join(FACES, 'preview_%s.png' % name)
        im.save(p)
        outs.append((name, im))
        print('wrote', p)
    # contact sheet 2 x 4
    sheet = Image.new('RGB', (320 * 2 + 10, 240 * 4 + 30), (16, 16, 18))
    for i, (name, im) in enumerate(outs):
        x = (i % 2) * 330; y = (i // 2) * 250
        sheet.paste(im, (x, y))
    sheet.save(os.path.join(FACES, 'preview_all.png'))
    print('wrote preview_all.png', sheet.size)

if __name__ == '__main__':
    main()

