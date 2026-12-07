#!/usr/bin/env python3
"""tama_shot.py -- turn a `SHOT` console dump into a PNG.

    powershell -NoProfile -ExecutionPolicy Bypass -File tools\\tama_shot.ps1 -Out shots.txt
    python tools\\tama_shot.py shots.txt out.png

The firmware has no framebuffer to read back: the panel renders in 320x40 strips
(single partial buffer, no PSRAM), so `SHOT` arms a hook on LVGL's FLUSH_START,
forces a full-screen invalidate and streams every flushed strip as run-length
hex with its coordinates:

    STRIP <x> <y> <w> <h>
    <run><colour> ... 8 pairs per line, 4 hex digits each
    STRIPEND

Data is native little-endian RGB565 (esp_lvgl_port swaps the bytes only later,
in its own flush callback).  Strips are pasted back by coordinate; log lines
between strips are ignored.
"""
import argparse
import struct
import sys
import zlib

W, H = 320, 240
HEX = set("0123456789ABCDEFabcdef")


def parse(path):
    img = [[0] * W for _ in range(H)]
    covered = [[False] * W for _ in range(H)]
    strip = None
    runs = []          # completed rows of the current strip
    cur = []           # runs accumulated for the row being read
    cur_len = 0

    def paste(x0, y0, w, h, runs):
        for y in range(h):
            row = runs[y] if y < len(runs) else []
            x = 0
            for count, colour in row:
                for _ in range(count):
                    if x < w:
                        # Clip to the panel, not just to the strip width: Python
                        # negative indices wrap to the other edge, so a corrupt
                        # STRIP line silently painted the wrong side and still
                        # counted as "covered".
                        px, py = x0 + x, y0 + y
                        if 0 <= px < W and 0 <= py < H:
                            img[py][px] = colour
                            covered[py][px] = True
                        x += 1

    with open(path, "r", encoding="ascii", errors="replace") as f:
        for line in f:
            line = line.strip()
            if line.startswith("STRIP "):
                parts = line.split()
                # A malformed header must drop the previous strip: keeping it
                # made every following data row land at the old coordinates.
                strip = None
                runs = []
                cur = []
                cur_len = 0
                if len(parts) == 5:
                    try:
                        vals = tuple(int(p) for p in parts[1:])
                    except ValueError:
                        vals = None
                    if (vals and 0 <= vals[0] < W and 0 <= vals[1] < H
                            and 0 < vals[2] <= W and 0 < vals[3] <= H):
                        strip = vals
            elif line.startswith("STRIPEND"):
                if strip:
                    if cur:
                        runs.append(cur)
                        cur, cur_len = [], 0
                    paste(strip[0], strip[1], strip[2], strip[3], runs)
                    strip = None
            elif strip and line and len(line) % 8 == 0 and set(line) <= HEX:
                for i in range(0, len(line), 8):
                    count = int(line[i:i + 4], 16)
                    colour = int(line[i + 4:i + 8], 16)
                    cur.append((count, colour))
                    cur_len += count
                # a row is w pixels wide; the firmware wraps every 8 runs and
                # ends the row with a short line
                if cur_len >= strip[2]:
                    runs.append(cur)
                    cur, cur_len = [], 0

    missing = sum(row.count(False) for row in covered)
    return img, missing


def write_png(path, img):
    raw = bytearray()
    for y in range(H):
        raw.append(0)
        for x in range(W):
            v = img[y][x]
            r, g, b = (v >> 11) & 0x1F, (v >> 5) & 0x3F, v & 0x1F
            raw += bytes(((r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2)))

    def chunk(tag, data):
        return (struct.pack(">I", len(data)) + tag + data +
                struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF))

    png = b"\x89PNG\r\n\x1a\n"
    png += chunk(b"IHDR", struct.pack(">IIBBBBB", W, H, 8, 2, 0, 0, 0))
    png += chunk(b"IDAT", zlib.compress(bytes(raw), 9))
    png += chunk(b"IEND", b"")
    with open(path, "wb") as f:
        f.write(png)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("out")
    a = ap.parse_args()
    img, missing = parse(a.dump)
    write_png(a.out, img)
    print(f"{a.out}  {W}x{H}  missing_px={missing}")
    return 0 if missing == 0 else 1


if __name__ == "__main__":
    raise SystemExit(main())
