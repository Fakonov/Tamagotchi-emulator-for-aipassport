# preview_faces2.py -- hide the 512 grid cells in the BrickEmuPy face SVG,
# render the remaining shell (bezel + icon bands), then paint only the LIT
# segments on top.  The result is exactly the SVG artwork with a live 32x16
# matrix where the grid used to be.
import os, re, subprocess, sys
import xml.etree.ElementTree as ET
from PIL import Image, ImageDraw

ROOT  = r'<workstation>\Desktop\dsh sth\tama dg roms\tama roms'
WORK  = r'<workspace>\tama-passport\docs\ui-m1\faces'
TMP   = os.path.join(WORK, 'blank')
EDGE  = r'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe'
NS    = '{http://www.w3.org/2000/svg}'
NUM   = re.compile(r'-?\d+(?:\.\d+)?')

MODELS = [
    ('P1',        'TamagotchiP1.svg',        r'<workstation>\tama-probe\p1_vram.bin'),
    ('P1J',       'TamagotchiP1.svg',        r'<workstation>\tama-probe\p1_vram.bin'),
    ('P2',        'TamagotchiP1.svg',        r'<workstation>\tama-probe\p1_vram.bin'),
    ('ANGEL',     'TamagotchiAngel.svg',     r'<workstation>\tama-probe\angel.vram'),
    ('MORINO',    'TamagotchiMorino.svg',    r'<workstation>\tama-probe\morino.vram'),
    ('MOTHRA',    'TamagotchiMothra.svg',    r'<workstation>\tama-probe\p1_vram.bin'),
    ('UMINO',     'TamagotchiUmino.svg',     r'<workstation>\tama-probe\umino.vram'),
    ('GENJINTCH', 'TamagotchiGenjintch.svg', r'<workstation>\tama-probe\p1_vram.bin'),
]
SEGS = __import__('json').load(open(r'<workspace>\tama-passport\tools\segmaps.json', encoding='utf-8'))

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
    x0, y0 = min(xs), min(ys)
    # assume a 10 px pitch (true for every face here): 32x16 cells
    pitch = 10.0
    return x0, y0, x0 + 32 * pitch, y0 + 16 * pitch

def blank_svg(name, svg):
    src = open(os.path.join(ROOT, svg), encoding='utf-8', errors='replace').read()
    out = re.sub(r'<g id="col_\d+">.*?</g>', '', src, flags=re.S)
    p = os.path.join(TMP, name + '.svg')
    os.makedirs(TMP, exist_ok=True)
    open(p, 'w', encoding='utf-8').write(out)
    return p

def render(svg_path, png_path):
    uri = 'file:///' + os.path.abspath(svg_path).replace(' ', '%20').replace('\\', '/')
    subprocess.run([EDGE, '--headless', '--disable-gpu', '--hide-scrollbars',
                    '--default-background-color=FFFFFFFF', '--window-size=696,858',
                    '--screenshot=' + png_path, uri],
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120)

def make(name, svg, vram_path):
    blank = blank_svg(name, svg)
    png = os.path.join(TMP, name + '.png')
    if not os.path.exists(png):
        render(blank, png)
    src = Image.open(png).convert('RGB')
    gx0, gy0, gx1, gy1 = grid_rect(svg)

    # crop: grid + icon bands + a little bezel (measured off the face renders)
    cx0, cy0 = gx0 - 28, gy0 - 72
    cx1, cy1 = gx1 + 48, gy1 + 78
    crop = src.crop((int(cx0), int(cy0), int(cx1), int(cy1)))
    cw, ch = crop.size
    scale = 240.0 / ch
    out_w = int(round(cw * scale))
    crop = crop.resize((out_w, 240), Image.LANCZOS)

    canvas = Image.new('RGB', (320, 240), (18, 20, 22))
    ox = (320 - out_w) // 2
    canvas.paste(crop, (ox, 0))

    # the SVG has no glass backplate: with the 512 cells hidden the decorative
    # pattern shows through, so paint the LCD base over the matrix area
    vram = open(vram_path, 'rb').read()
    grid = SEGS[svg.replace('.svg', '')]
    p = (gx1 - gx0) / 32.0 * scale
    gx = ox + (gx0 - cx0) * scale
    gy = (gy0 - cy0) * scale
    d = ImageDraw.Draw(canvas)
    d.rectangle([gx, gy, gx + p * 32, gy + p * 16], fill=(0xA9, 0xB4, 0x7E))
    for r in range(16):
        for c in range(32):
            idx, bit = grid[r][c]
            if idx < len(vram) and ((vram[idx] >> bit) & 1):
                x0 = gx + c * p + p * 0.10
                y0 = gy + r * p + p * 0.10
                d.rectangle([x0, y0, x0 + p * 0.80, y0 + p * 0.80], fill=(26, 30, 22))
    return canvas

def main():
    outs = []
    for name, svg, vram in MODELS:
        im = make(name, svg, vram)
        p = os.path.join(WORK, 'preview2_%s.png' % name)
        im.save(p)
        outs.append((name, im))
        print('wrote', p)
    sheet = Image.new('RGB', (320 * 2 + 10, 240 * 4 + 30), (12, 12, 14))
    for i, (name, im) in enumerate(outs):
        sheet.paste(im, ((i % 2) * 330, (i // 2) * 250))
    sheet.save(os.path.join(WORK, 'preview2_all.png'))
    print('wrote preview2_all.png', sheet.size)

if __name__ == '__main__':
    main()

