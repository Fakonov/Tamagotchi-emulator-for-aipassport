# -*- coding: utf-8 -*-
"""icon_boxes.py -- draw the slot rectangles from tama_icons.h onto a screenshot.

The simulated models (Morino / Mothra / Umino / Genjintch) have hand-placed slot
coordinates, so the only honest check is "does the box actually contain the
printed icon?".  This overlays the 8 boxes on a device shot at ZOOM 100.

Usage:
    python tools\\icon_boxes.py MODEL shot.png out.png
"""
import pathlib
import re
import sys
from PIL import Image, ImageDraw

HDR = pathlib.Path(__file__).resolve().parents[1] / 'firmware/tama-passport/main/tama_icons.h'
ROW = re.compile(r'\{\s*(\d+),\s*(\d+),\s*(-?\d+),\s*(-?\d+),\s*(\d+),\s*(\d+),')


def slots(model):
    text = HDR.read_text(encoding='utf-8', errors='replace')
    start = text.index('static const tama_icon_t TAMA_ICONS_%s[10] = {' % model)
    body = text[start:text.index('};', start)]
    out = []
    for m in ROW.finditer(body):
        byte, bit, x, y, w, h = (int(g) for g in m.groups())
        if w == 0:
            continue
        out.append((x, y, w, h))
    return out


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    model, src, dst = sys.argv[1], sys.argv[2], sys.argv[3]
    im = Image.open(src).convert('RGB')
    d = ImageDraw.Draw(im)
    for i, (x, y, w, h) in enumerate(slots(model)):
        d.rectangle([x, y, x + w - 1, y + h - 1], outline=(255, 0, 0))
        d.rectangle([x + w // 2, y + h // 2, x + w // 2 + 1, y + h // 2 + 1], fill=(0, 128, 255))
        d.text((x, max(0, y - 9)), str(i), fill=(0, 0, 255))
    im.resize((im.width * 2, im.height * 2), Image.NEAREST).save(dst)
    print('%s: %d slots -> %s' % (model, len(slots(model)), dst))


if __name__ == '__main__':
    main()
