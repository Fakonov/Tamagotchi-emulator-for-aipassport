# -*- coding: utf-8 -*-
"""社区素材：竖版 3:4（1152x1536）的封面与玩法图。

只用真机截图（`docs/shots/*.png` 320x240）按整数倍放大，保持像素感；
底色取拓麻歌子玻璃那种米黄，标题用系统中文字体。
不绘制任何虚构画面 —— 社区审核要的是"真实截图"，不是插画。

    python tools/make_cover.py
"""
import os
from PIL import Image, ImageDraw, ImageFilter, ImageFont

W, H = 1152, 1536
SHOTS = r"<workspace>\tama-passport\docs\shots"
OUT = r"<workstation>\Desktop\dsh sth\aip-tama\release\aip-tama-v1.1.4\docs\cover"

GLASS = (0xFF, 0xFB, 0xC6)          # the LCD backing colour used by the skins
INK = (0x3A, 0x33, 0x1E)
MUTED = (0x7A, 0x6E, 0x4A)

# Only the glass itself: the white shell and the "P2 95%" battery HUD at the
# bottom-right are internal state and must never reach a public image.
CROP = (64, 33, 258, 209)
# The settings panel and the cartridge list are drawn full-screen (they cover the
# whole glass, not just the matrix window), so they need a wider crop or the row
# labels get their first letters shaved off.
CROP_PANEL = (20, 19, 300, 221)

FONT_BOLD = r"C:\Windows\Fonts\msyhbd.ttc"
FONT_REG = r"C:\Windows\Fonts\msyh.ttc"


def font(path, size):
    try:
        return ImageFont.truetype(path, size)
    except OSError:
        return ImageFont.load_default()


def backdrop():
    """Warm paper: solid glass tone with a soft vignette so the shot pops."""
    bg = Image.new("RGB", (W, H), GLASS)
    d = ImageDraw.Draw(bg)
    step = 6
    for i in range(0, min(W, H) // 2, step):
        a = i / (max(W, H) / 2)
        shade = int(255 - 26 * a)
        col = (min(255, shade), min(250, int(shade * 0.985)), int(0xC6 * (1 - 0.10 * a)))
        d.rectangle([i, i, W - i, H - i], outline=col, width=step)
    return bg


def centred(draw, y, text, f, fill=INK):
    w = draw.textlength(text, font=f)
    draw.text(((W - w) // 2, y), text, font=f, fill=fill)


def compose(shot_name, out_name, title, subtitle, footer, caption=None, zoom=5, top=290, crop=None):
    bg = backdrop()
    shot = Image.open(os.path.join(SHOTS, shot_name)).convert("RGB").crop(crop or CROP)
    big = shot.resize((shot.width * zoom, shot.height * zoom), Image.NEAREST)

    x = (W - big.width) // 2
    y = top

    pad = 9
    # soft drop shadow under the device, so the panel reads as an object
    shadow = Image.new("RGB", (big.width + pad * 2 + 26, big.height + pad * 2 + 26), GLASS)
    ds = ImageDraw.Draw(shadow)
    ds.rectangle([0, 0, shadow.width - 1, shadow.height - 1], fill=(0x9C, 0x8F, 0x62))
    shadow = shadow.filter(ImageFilter.GaussianBlur(11))
    bg.paste(shadow, (x - pad - 13, y - pad + 4))

    frame = Image.new("RGB", (big.width + pad * 2, big.height + pad * 2), (0x2E, 0x28, 0x18))
    frame.paste(big, (pad, pad))
    bg.paste(frame, (x - pad, y - pad))

    d = ImageDraw.Draw(bg)
    centred(d, 88, title, font(FONT_BOLD, 100))
    centred(d, 206, subtitle, font(FONT_REG, 42), MUTED)

    if caption:
        centred(d, y + big.height + 46, caption, font(FONT_REG, 40), MUTED)
    centred(d, H - 118, footer, font(FONT_REG, 34), MUTED)

    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, out_name)
    bg.save(path, "PNG", optimize=True)
    print(path, bg.size)


def compose_strip(shot_name, out_name, title, subtitle, footer, caption=None, bullets=(), width=1100, top=400):
    """A wide real-device montage (several machines side by side) on the 3:4 sheet.

    The montage already carries its own black backing, so it is framed like a
    print instead of being cropped to one glass window. `subtitle` may be a
    tuple of lines when the machine list is too long for one row.
    """
    bg = backdrop()
    strip = Image.open(os.path.join(SHOTS, shot_name)).convert("RGB")
    scale = width / strip.width
    big = strip.resize((width, max(1, round(strip.height * scale))), Image.BOX)

    pad = 10
    x = (W - big.width) // 2
    shadow = Image.new("RGB", (big.width + pad * 2 + 26, big.height + pad * 2 + 26), GLASS)
    ds = ImageDraw.Draw(shadow)
    ds.rectangle([0, 0, shadow.width - 1, shadow.height - 1], fill=(0x9C, 0x8F, 0x62))
    shadow = shadow.filter(ImageFilter.GaussianBlur(11))
    bg.paste(shadow, (x - pad - 13, top - pad + 4))

    frame = Image.new("RGB", (big.width + pad * 2, big.height + pad * 2), (0x2E, 0x28, 0x18))
    frame.paste(big, (pad, pad))
    bg.paste(frame, (x - pad, top - pad))

    d = ImageDraw.Draw(bg)
    centred(d, 96, title, font(FONT_BOLD, 100))

    lines = (subtitle,) if isinstance(subtitle, str) else tuple(subtitle)
    y = 228 if len(lines) > 1 else 244
    for line in lines:
        centred(d, y, line, font(FONT_REG, 36), MUTED)
        y += 50

    y = top + big.height + 46
    if caption:
        centred(d, y, caption, font(FONT_REG, 46), MUTED)
        y += 82
    for line in bullets:
        centred(d, y, line, font(FONT_REG, 36), MUTED)
        y += 56
    centred(d, H - 122, footer, font(FONT_REG, 34), MUTED)

    os.makedirs(OUT, exist_ok=True)
    path = os.path.join(OUT, out_name)
    bg.save(path, "PNG", optimize=True)
    print(path, bg.size)


if __name__ == "__main__":
    compose("v113-clib.png", "cover.png",
            "拓麻歌子 7 合 1",
            "七台机型 · 一块玻璃 · 随身带",
            "FoloToy AI Passport 固件 · V1.1.4",
            caption="喂食 · 清理 · 看病 · 长大", zoom=5, top=282)
    compose("m1-morino.png", "gallery-1.png",
            "从一颗蛋开始",
            "P1 / P2 / Angel / Morino",
            "Mothra · Umino · Genjintch",
            caption="七台机型，八个卡带位", zoom=5, top=288)
    compose("m1-mothra.png", "gallery-2.png",
            "它自己会饿",
            "喂食、清理、陪玩、看病",
            "养歪了只能从头再来",
            caption="图标由 ROM 自己点亮", zoom=5, top=288)
    compose("v114-settings.png", "gallery-3.png",
            "想快就快",
            "亮度 · 音量 · 快进时间",
            "长按中键一秒半打开",
            caption="设置面板调时间、亮度、音量", zoom=4, top=286, crop=CROP_PANEL)
    compose_strip("v114-all-roms-label.png", "gallery-4.png",
                  "一台机器，八张脸",
                  ("P1 · P1J · P2 · Angel · Morino",
                   "Mothra · Umino · Genjintch"),
                  "FoloToy AI Passport 固件 · V1.1.4",
                  caption="七个机型，八块屏幕，各有各的节奏",
                  bullets=("八个卡带位随便换，同一台机器还能占两个槽",
                           "存档可以导到电脑上收着，也能导回去接着养"))

