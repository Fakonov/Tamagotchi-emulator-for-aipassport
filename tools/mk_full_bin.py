#!/usr/bin/env python3
"""Build the merged flash image used by the simulator (and for rescue flashes).

    python tools/mk_full_bin.py
    python tools/mk_full_bin.py --rom 0=...\\TamagotchiP1.bin:P1
    python tools/mk_full_bin.py --skin 0=docs/ui-m1/skins/P1.565

Layout inside the 'roms' partition (dg_rom_store.h):
    0x000000 + slot*0x8000   8 ROM slots, firmware DG_ROM_SLOTS (4 KiB header + 16 KiB payload)
    0x040000 + skin*0x25800  8 face skins (320x240 RGB565, see tama_skin.h)
"""

import argparse
import json
import os
import pathlib
import struct
import zlib

ROM_MAGIC = 0x31524744  # "DGR1"
ROM_SLOT_STRIDE = 0x8000
ROM_DATA_OFF = 0x1000
ROM_NAME_LEN = 12
ROM_MAX_LEN = 16384
ROM_SLOTS = 8           # firmware DG_ROM_SLOTS
SKIN_BASE = 0x40000
SKIN_COUNT = 8
SKIN_SIZE = 320 * 240 * 2
FLASH_SIZE = 8 * 1024 * 1024     # sdkconfig CONFIG_ESPTOOLPY_FLASHSIZE_8MB

DEFAULT_BUILD = pathlib.Path(__file__).resolve().parent.parent / "firmware" / "tama-passport" / "build"


def rom_header(payload: bytes, name: str, seq: int = 0) -> bytes:
    if len(payload) > ROM_MAX_LEN:
        raise SystemExit(f"ROM is {len(payload)} B, the slot holds {ROM_MAX_LEN}")
    raw_name = name.encode("ascii", "replace")[: ROM_NAME_LEN - 1]
    head = struct.pack("<IIII", ROM_MAGIC, len(payload), zlib.crc32(payload) & 0xFFFFFFFF, seq)
    head += raw_name.ljust(ROM_NAME_LEN, b"\x00")
    return head + struct.pack("<I", zlib.crc32(head) & 0xFFFFFFFF)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", default=str(DEFAULT_BUILD))
    ap.add_argument("--out", default=None)
    ap.add_argument("--rom", action="append", default=[], metavar="SLOT=FILE[:NAME]")
    ap.add_argument("--skin", action="append", default=[], metavar="INDEX=FILE")
    args = ap.parse_args()

    build = pathlib.Path(args.build)
    flash_args = build / "flasher_args.json"
    if not flash_args.exists():
        raise SystemExit(f"{flash_args} missing -- run build_local.ps1 first")
    meta = json.loads(flash_args.read_text(encoding="utf-8"))

    blobs = []
    for off, name in meta["flash_files"].items():
        blobs.append((int(off, 16), (build / name).read_bytes()))

    roms_partition = None
    table = None
    for off, data in blobs:
        if off == 0x8000:
            table = data
    if table is None:
        raise SystemExit("partition table blob not found in flasher_args.json")
    for i in range(0, len(table), 32):
        entry = table[i : i + 32]
        if len(entry) < 32 or entry[0:2] != b"\xaa\x50":
            break
        _, ptype, psub, offset, size = struct.unpack("<HBBII", entry[:12])
        label = entry[12:28].rstrip(b"\x00").decode()
        if label == "roms":
            roms_partition = (offset, size)

    rom_images = []
    for spec in args.rom:
        slot_s, rest = spec.split("=", 1)
        slot = int(slot_s, 10)
        if not 0 <= slot < ROM_SLOTS:
            raise SystemExit(f"rom slot {slot} out of range 0..{ROM_SLOTS - 1} (firmware only scans {ROM_SLOTS})")
        if ":" in rest:
            path_s, name = rest.rsplit(":", 1)
        else:
            path_s, name = rest, f"V{slot + 1}"
        payload = pathlib.Path(path_s).read_bytes()
        rom_images.append((slot, payload, name))
    if (rom_images or args.skin) and roms_partition is None:
        raise SystemExit("no 'roms' partition in the built table -- check partitions.csv")

    # Pre-fill only the ROM slot area; skins live after it and are written below.
    if roms_partition:
        base, size = roms_partition
        blobs.append((base, b"\xff" * min(size, SKIN_BASE)))

    for slot, payload, name in rom_images:
        base, size = roms_partition
        slot_off = base + slot * ROM_SLOT_STRIDE
        if slot * ROM_SLOT_STRIDE + ROM_DATA_OFF + len(payload) > size:
            raise SystemExit(f"slot {slot} does not fit the roms partition")
        blobs.append((slot_off, rom_header(payload, name)))
        blobs.append((slot_off + ROM_DATA_OFF, payload.ljust(ROM_MAX_LEN, b"\xff")))

    for spec in args.skin:
        idx_s, path_s = spec.split("=", 1)
        idx = int(idx_s, 10)
        if not 0 <= idx < SKIN_COUNT:
            raise SystemExit(f"skin index {idx} out of range 0..{SKIN_COUNT - 1}")
        data = pathlib.Path(path_s).read_bytes()
        if len(data) != SKIN_SIZE:
            raise SystemExit(f"skin {idx} is {len(data)} B, expected {SKIN_SIZE}")
        base, size = roms_partition
        off = base + SKIN_BASE + idx * SKIN_SIZE
        if SKIN_BASE + idx * SKIN_SIZE + SKIN_SIZE > size:
            raise SystemExit(f"skin {idx} does not fit the roms partition")
        blobs.append((off, data))

    # A negative offset would make the slice assignment below address the image
    # from the end (silently patching the skin area); refuse instead.
    if any(off < 0 for off, _ in blobs):
        raise SystemExit("internal error: negative flash offset")

    blobs.sort(key=lambda b: b[0])
    end = max(off + len(data) for off, data in blobs)
    if end > FLASH_SIZE:
        raise SystemExit(f"merged image would be {end} B, the flash is {FLASH_SIZE} B")
    image = bytearray(b"\xff" * end)
    for off, data in blobs:
        image[off : off + len(data)] = data

    out = pathlib.Path(args.out) if args.out else build / "FoloToy-AI-Passport-full.bin"
    # Write next to the target and rename, so an interrupted run cannot leave a
    # truncated image that the flasher would happily burn.
    tmp = out.with_name(out.name + ".tmp")
    tmp.write_bytes(image)
    os.replace(tmp, out)
    print(f"{out}  {len(image)} B")
    for slot, payload, name in rom_images:
        print(f"  rom slot {slot}: {name} {len(payload)} B crc {zlib.crc32(payload) & 0xFFFFFFFF:08x}")
    for spec in args.skin:
        print(f"  skin {spec.split('=')[0]}")
    if roms_partition:
        print(f"  roms partition @0x{roms_partition[0]:06x} size 0x{roms_partition[1]:06x}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
