#!/usr/bin/env python3
"""tools/mkicon.py: turn perdiaOS's text-drawn icons into the PIC1 pictures the desktop draws.

Job: read icons/NAME.txt (an icon drawn as text: one character a pixel, "." transparent, "0"-"9" and "a"-"f" the
palette number 0-15 of "perdia night", lib/palette.inc; the rows all as long as the first; lines starting with ";"
are comments) and write NAME.icn, the PIC1 format of docs/ICONS.md:
  bytes 0-3 "PIC1", byte 4 the width, byte 5 the height (each a multiple of 8, 8 to 248), then the pixels (height
  rows of width/2 bytes, two pixels a byte, the left one in the high nibble) and then the mask (height rows of
  width/8 bytes, the leftmost pixel in bit 7, 1 = drawn, 0 = transparent).
A pixel that is transparent has the number 0 in the pixel data.

    mkicon.py icons/folder.txt --out build/icons/folder.icn
    mkicon.py --sheet build/icons.png build/icons/*.icn      # every icon on the dark background, to look at

The tests import this file too: parse_text(), encode(), decode() and read_icn() are how tests/icons_test.py checks
the icons.
"""

import argparse
import re
import struct
import sys
import zlib
from pathlib import Path

MAGIC = b"PIC1"
HEX = "0123456789abcdef"
MAX_SIZE = 248


class IconError(Exception):
    """A mistake in an icon's source or file."""


def parse_text(text, where="icon"):
    """Read an icon drawn as text. Returns (width, height, pixels): pixels is a list of rows, each a list of
    palette numbers 0-15 or None for a transparent pixel. Raises IconError."""
    rows = [line.rstrip("\r") for line in text.split("\n") if line.strip() and not line.startswith(";")]
    if not rows:
        raise IconError(f"{where}: no rows")
    width, height = len(rows[0]), len(rows)
    for what, size in (("width", width), ("height", height)):
        if size % 8 or not 8 <= size <= MAX_SIZE:
            raise IconError(f"{where}: the {what} is {size}, not a multiple of 8 from 8 to {MAX_SIZE}")
    pixels = []
    for number, row in enumerate(rows, 1):
        if len(row) != width:
            raise IconError(f"{where}: row {number} has {len(row)} characters, not {width}")
        line = []
        for ch in row:
            if ch == ".":
                line.append(None)
            elif ch.lower() in HEX:
                line.append(HEX.index(ch.lower()))
            else:
                raise IconError(f"{where}: row {number} has the character {ch!r}")
        pixels.append(line)
    return width, height, pixels


def encode(width, height, pixels):
    """The PIC1 bytes of an icon."""
    out = bytearray(MAGIC + bytes([width, height]))
    for row in pixels:
        for x in range(0, width, 2):
            out.append(((row[x] or 0) << 4) | (row[x + 1] or 0))
    for row in pixels:
        for x in range(0, width, 8):
            byte = 0
            for bit in range(8):
                if row[x + bit] is not None:
                    byte |= 0x80 >> bit
            out.append(byte)
    return bytes(out)


def decode(data, where="icon"):
    """Read PIC1 bytes. Returns (width, height, pixels) as parse_text does. Raises IconError."""
    if len(data) < 6 or data[:4] != MAGIC:
        raise IconError(f"{where}: not a PIC1 file")
    width, height = data[4], data[5]
    if width % 8 or height % 8 or not width or not height:
        raise IconError(f"{where}: the size {width} x {height} is not a multiple of 8")
    pixel_bytes = height * width // 2
    mask_bytes = height * width // 8
    if len(data) != 6 + pixel_bytes + mask_bytes:
        raise IconError(f"{where}: {len(data)} bytes, not {6 + pixel_bytes + mask_bytes}")
    pixels = []
    for y in range(height):
        row = []
        for x in range(width):
            byte = data[6 + y * width // 2 + x // 2]
            value = byte >> 4 if x % 2 == 0 else byte & 15
            mask = data[6 + pixel_bytes + y * width // 8 + x // 8] & (0x80 >> (x % 8))
            row.append(value if mask else None)
        pixels.append(row)
    return width, height, pixels


def read_icn(path):
    return decode(Path(path).read_bytes(), str(path))


def palette(root=None):
    """The 16 colours as (r, g, b), read from the comments of lib/palette.inc (one entry a line: "#rrggbb")."""
    root = Path(root) if root else Path(__file__).resolve().parent.parent
    colours = []
    for line in (root / "lib/palette.inc").read_text().splitlines():
        found = re.match(r"\s*db .*;\s*(\d+)\s.*#([0-9a-f]{6})\s*$", line)
        if found:
            colours.append(tuple(int(found.group(2)[i:i + 2], 16) for i in (0, 2, 4)))
    if len(colours) != 16:
        raise IconError("lib/palette.inc: the palette is not 16 colours")
    return colours


def write_png(path, width, height, rgb_rows):
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    raw = b"".join(b"\x00" + bytes(row) for row in rgb_rows)
    data = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(raw, 9)) + chunk(b"IEND", b""))
    Path(path).write_bytes(data)


def sheet(paths, out, root=None, zoom=4, columns=8):
    """A contact sheet: every icon on the dark background (colour 0), zoomed, with a one-to-one copy beside it."""
    colours = palette(root)
    background = colours[0]
    cell = 32 * zoom + 8 + 32 + 16
    rows_count = (len(paths) + columns - 1) // columns
    width, height = cell * columns, (32 * zoom + 16) * rows_count
    image = [[background] * width for _ in range(height)]
    for index, path in enumerate(paths):
        w, h, pixels = read_icn(path)
        left = (index % columns) * cell + 8
        top = (index // columns) * (32 * zoom + 16) + 8
        for y in range(h):
            for x in range(w):
                value = pixels[y][x]
                if value is None:
                    continue
                for dy in range(zoom):
                    for dx in range(zoom):
                        image[top + y * zoom + dy][left + x * zoom + dx] = colours[value]
                image[top + y][left + w * zoom + 8 + x] = colours[value]
    write_png(out, width, height, [[c for rgb in row for c in rgb] for row in image])


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("files", nargs="+", help="icon sources (.txt), or with --sheet the .icn files")
    parser.add_argument("--out", help="the .icn file to write (one source)")
    parser.add_argument("--sheet", help="write a PNG contact sheet of the given .icn files instead")
    args = parser.parse_args()
    try:
        if args.sheet:
            sheet(args.files, args.sheet)
            return 0
        if not args.out or len(args.files) != 1:
            parser.error("give one source and --out")
        source = Path(args.files[0])
        width, height, pixels = parse_text(source.read_text(), str(source))
        Path(args.out).write_bytes(encode(width, height, pixels))
    except IconError as error:
        print(f"mkicon: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
