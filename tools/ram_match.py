# -*- coding: utf-8 -*-
"""ram_match.py -- which probe stage does the live unit look like?

`RAM` on the tama console dumps 0x000..0x2FF as one nibble per byte.  The probes
in C:\\Users\\<user>\\tama-probe write the same 768-nibble image (`name.ram`),
plus the matching 160-nibble VRAM.  Diffing the live dump against every probe
dump tells us what screen the ROM is actually showing when the GATE line reports
values no measured table knows about (HANDOFF 10.5 / 10.6).

Usage:
    python tools\\ram_match.py docs\\shots\\m4-ram.log
"""
import pathlib
import re
import sys

PROBE = pathlib.Path(r"<workstation>\tama-probe")
RAM_LINE = re.compile(r'RAM ([0-9A-F]{2,3}) ([0-9A-F]{16})')


def load_log(path, nib=None):
    if nib is None:
        nib = [None] * 768
    for line in pathlib.Path(path).read_text(encoding='utf-8', errors='replace').splitlines():
        m = RAM_LINE.search(line)
        if not m:
            continue
        base = int(m.group(1), 16)
        for i, ch in enumerate(m.group(2)):
            if base + i < 768:
                nib[base + i] = int(ch, 16)
    return nib, sum(1 for v in nib if v is None)


def load_probe(path):
    d = path.read_bytes()
    if len(d) != 768:
        return None
    return list(d)


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    live = None
    missing = 0
    for p in sys.argv[1:]:
        live, missing = load_log(p, live)
    print('live dump: %d/768 bytes, %d missing' % (768 - missing, missing))
    if missing:
        return
    rows = []
    for p in sorted(PROBE.glob('*.ram')):
        ref = load_probe(p)
        if ref is None:
            continue
        diff = [i for i in range(768) if live[i] != ref[i]]
        rows.append((len(diff), p.stem, diff))
    rows.sort()
    print('%-6s %-14s %s' % ('diff', 'probe', 'first bytes that differ'))
    for n, name, diff in rows[:14]:
        print('%6d %-14s %s' % (n, name, ' '.join('%02X' % i for i in diff[:16])))
    print('\nlive M003=%X M211=%X M004=%X M009=%X' % (
        live[0x003], live[0x211], live[0x004], live[0x009]))


if __name__ == '__main__':
    main()

