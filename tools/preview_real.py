# preview_real.py -- "as on the toy" preview: the SVG's icons and bezel are
# flattened to dark ink on a single LCD colour, exactly like a real Tamagotchi
# segment panel, then the live 32x16 matrix is painted on top.
import os, json
from PIL import Image, ImageDraw

WORK = r'<workspace>\tama-passport\docs\ui-m1\faces'
SEGS = json.load(open(r'<workspace>\tama-passport\tools\segmaps.json', encoding='utf-8'))
INK = (30, 34, 24)

# name -> (render png, glass bbox, grid bbox, lcd colour, vram file, segmap key)
FACES = {
    'P1':        ('TamagotchiP1.png',        (160, 285, 545, 640), (173.5, 370.0, 524.5, 545.0), '#A8B37A', r'<workstation>\tama-probe\p1_vram.bin', 'TamagotchiP1'),
    'ANGEL':     ('TamagotchiAngel.png',     (155, 270, 540, 630), (172.4, 362.6, 523.4, 537.6), '#9FB9B0', r'<workstation>\tama-probe\angel.vram', 'TamagotchiAngel'),
    'MORINO':    ('TamagotchiMorino.png',    (155, 270, 540, 630), (172.4, 362.6, 523.4, 537.6), '#94A87E', r'<workstation>\tama-probe\morino.vram', 'TamagotchiMorino'),
    'MOTHRA':    ('TamagotchiMothra.png',    (160, 285, 545, 640), (173.5, 370.0, 524.5, 545.0), '#C9C08A', r'<workstation>\tama-probe\p1_vram.bin', 'TamagotchiMothra'),
    'UMINO':     ('TamagotchiUmino.png',     (155, 270, 540, 630), (172.4, 362.6, 523.4, 537.6), '#9DB4B2', r'<workstation>\tama-probe\umino.vram', 'TamagotchiUmino'),
    'GENJINTCH': ('TamagotchiGenjintch.png', (160, 285, 545, 640), (173.5, 370.0, 524.5, 545.0), '#A9A0A0', r'<workstation>\tama-probe\p1_vram.bin', 'TamagotchiGenjintch'),
}

def hex2rgb(h):
    h = h.lstrip('#')
    return tuple(int(h[i:i + 2], 16) for i in (0, 2, 4))

def make(name):
    png, glass_box, grid_box, base, vram_path, segname = FACES[name]
    src = Image.open(os.path.join(WORK, png)).convert('RGB')
    crop = src.crop(glass_box)
    gray = crop.convert('L')
    mask = gray.point(lambda v: 255 if v < 120 else 0, '1')
    flat = Image.new('RGB', crop.size, hex2rgb(base))
    flat.paste(INK, (0, 0), mask)

    cw, ch = flat.size
    scale = 240.0 / ch
    out_w = int(round(cw * scale))
    flat = flat.resize((out_w, 240), Image.LANCZOS)
    canvas = Image.new('RGB', (320, 240), hex2rgb(base))
    ox = (320 - out_w) // 2
    canvas.paste(flat, (ox, 0))

    gx0, gy0, gx1, gy1 = grid_box
    vram = open(vram_path, 'rb').read()
    grid = SEGS[segname]
    px = (gx1 - gx0) * scale / 32.0
    py = (gy1 - gy0) * scale / 16.0
    gx = ox + (gx0 - glass_box[0]) * scale
    gy = (gy0 - glass_box[1]) * scale
    d = ImageDraw.Draw(canvas)
    # the SVG grid is solid black; wipe the matrix area back to glass before
    # painting the live segments, otherwise it reads as a striped bar
    d.rectangle([gx - 2, gy - 2, gx + px * 32 + 2, gy + py * 16 + 2], fill=hex2rgb(base))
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
    for n in FACES:
        im = make(n)
        p = os.path.join(WORK, 'real_%s.png' % n)
        im.save(p)
        outs.append((n, im))
        print('wrote', p)
    sheet = Image.new('RGB', (320 * 2 + 10, 240 * 3 + 20), (12, 12, 14))
    for i, (n, im) in enumerate(outs):
        sheet.paste(im, ((i % 2) * 330, (i // 2) * 250))
    sheet.save(os.path.join(WORK, 'real_all.png'))
    print('wrote real_all.png', sheet.size)

