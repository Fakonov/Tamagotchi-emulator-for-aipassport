# preview_faces4.py -- each model's SVG face rendered as-is (shell, bezel,
# icon bands), with the 32x16 matrix area repainted to that model's glass colour
# and the lit segments painted back.  The SVG owns every edge and icon; only the
# grid area is ours.
import os, re, subprocess, json
import xml.etree.ElementTree as ET
from PIL import Image, ImageDraw

ROOT  = r'<workstation>\Desktop\dsh sth\tama dg roms\tama roms'
WORK  = r'<workspace>\tama-passport\docs\ui-m1\faces'
TMP   = os.path.join(WORK, 'plain')
EDGE  = r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
NS    = '{http://www.w3.org/2000/svg}'
NUM   = re.compile(r'-?\d+(?:\.\d+)?')
INK   = (26, 30, 22)

MODELS = [
    ('P1',        'TamagotchiP1.svg',        r'<workstation>\tama-probe\p1_vram.bin',    '#FFFBC6'),
    ('P1J',       'TamagotchiP1.svg',        r'<workstation>\tama-probe\p1_vram.bin',    '#FFFBC6'),
    ('P2',        'TamagotchiP1.svg',        r'<workstation>\tama-probe\p1_vram.bin',    '#FFFBC6'),
    ('ANGEL',     'TamagotchiAngel.svg',     r'<workstation>\tama-probe\angel.vram',    '#BDD9E2'),
    ('MORINO',    'TamagotchiMorino.svg',    r'<workstation>\tama-probe\morino.vram',   '#98B89D'),
    ('MOTHRA',    'TamagotchiMothra.svg',    r'<workstation>\tama-probe\p1_vram.bin',    '#FFFDDD'),
    ('UMINO',     'TamagotchiUmino.svg',     r'<workstation>\tama-probe\umino.vram',    '#ACC5C8'),
    ('GENJINTCH', 'TamagotchiGenjintch.svg', r'<workstation>\tama-probe\p1_vram.bin',    '#ADA5A3'),
]
SEGS = json.load(open(r'<workspace>\tama-passport\tools\segmaps.json', encoding='utf-8'))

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

def render(name, svg):
    png = os.path.join(TMP, name + '.png')
    os.makedirs(TMP, exist_ok=True)
    if not os.path.exists(png):
        uri = 'file:///' + os.path.abspath(os.path.join(ROOT, svg)).replace(' ', '%20').replace('\\', '/')
        subprocess.run([EDGE, '--headless', '--disable-gpu', '--hide-scrollbars',
                        '--default-background-color=FFFFFFFF', '--window-size=696,858',
                        '--screenshot=' + png, uri],
                       stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120)
    return png

def make(name, svg, vram_path, base):
    src = Image.open(render(name, svg)).convert('RGB')
    gx0, gy0, gx1, gy1 = grid_rect(svg)

    cx0, cy0 = gx0 - 12, gy0 - 82
    cx1, cy1 = gx1 + 12, gy1 + 82
    crop = src.crop((int(cx0), int(cy0), int(cx1), int(cy1)))
    cw, ch = crop.size
    scale = 240.0 / ch
    out_w = int(round(cw * scale))
    crop = crop.resize((out_w, 240), Image.LANCZOS)

    canvas = Image.new('RGB', (320, 240), base)
    ox = (320 - out_w) // 2
    canvas.paste(crop, (ox, 0))

    vram = open(vram_path, 'rb').read()
    grid = SEGS[svg.replace('.svg', '')]
    px = (gx1 - gx0) * scale / 32.0
    py = (gy1 - gy0) * scale / 16.0
    gx = ox + (gx0 - cx0) * scale
    gy = (gy0 - cy0) * scale

    d = ImageDraw.Draw(canvas)
    d.rectangle([gx, gy, gx + px * 32, gy + py * 16], fill=base)
    for r in range(16):
        for c in range(32):
            idx, bit = grid[r][c]
            if idx < len(vram) and ((vram[idx] >> bit) & 1):
                x0 = gx + c * px + px * 0.08
                y0 = gy + r * py + py * 0.08
                d.rectangle([x0, y0, x0 + px * 0.84, y0 + py * 0.84], fill=INK)
    return canvas

def main():
    outs = []
    for name, svg, vram, base in MODELS:
        im = make(name, svg, vram, base)
        p = os.path.join(WORK, 'preview4_%s.png' % name)
        im.save(p)
        outs.append((name, im))
        print('wrote', p)
    sheet = Image.new('RGB', (320 * 2 + 10, 240 * 4 + 30), (12, 12, 14))
    for i, (name, im) in enumerate(outs):
        sheet.paste(im, ((i % 2) * 330, (i // 2) * 250))
    sheet.save(os.path.join(WORK, 'preview4_all.png'))
    print('wrote preview4_all.png', sheet.size)

if __name__ == '__main__':
    main()

