#!/usr/bin/env python3
"""tools/mkfont.py: turn perdiaOS's text-drawn font into the table the kernel draws from.

Job: read fonts/perdia8x16.txt (each glyph a header line "0x<code> <name>" and 16 rows of 8 characters, "#" a
foreground pixel, "." a background one; "default" names the glyph used for codes the file does not draw) and write
a 4096-byte binary: 256 glyphs of 16 bytes, one byte a row, the leftmost pixel in the top bit. That is the layout
the VGA's planes want, so the kernel copies a glyph's bytes straight to the screen (kernel/drivers/vga_gfx.inc).

    mkfont.py fonts/perdia8x16.txt --out build/font.bin
    mkfont.py fonts/perdia8x16.txt --preview sheet.png     # all 256 glyphs, 16 x 16, to look at

The tests import this file too: load() and glyph_bytes() are how tests/boot_test.py draws the picture the screen
should show, and tests/font_test.py checks the font.
"""

import argparse
import re
import struct
import sys
import zlib

WIDTH = 8
HEIGHT = 16
GLYPHS = 256
HEADER = re.compile(r"^(default|0x[0-9A-Fa-f]{2})(\s.*)?$")


class FontError(Exception):
    """A mistake in the font's source, with its line number."""


def load(path):
    """Read the font's source. Returns (glyphs, default): glyphs maps a code to its 16 rows (strings of "#" and "."),
    default is the rows drawn for a code with no glyph. Raises FontError on any malformed line."""
    glyphs, default = {}, None
    current, rows, start = None, [], 0

    def finish():
        nonlocal default
        if current is None:
            return
        if len(rows) != HEIGHT:
            raise FontError(f"{path}:{start}: glyph {current} has {len(rows)} rows, not {HEIGHT}")
        if current == "default":
            default = list(rows)
        elif current in glyphs:
            raise FontError(f"{path}:{start}: glyph 0x{current:02X} is drawn twice")
        else:
            glyphs[current] = list(rows)

    with open(path, encoding="ascii") as f:
        for number, line in enumerate(f, 1):
            line = line.rstrip("\n")
            if not line.strip() or line.startswith(";"):
                continue
            header = HEADER.match(line)
            if header:
                finish()
                current = "default" if header.group(1) == "default" else int(header.group(1), 16)
                rows, start = [], number
                continue
            if current is None:
                raise FontError(f"{path}:{number}: a row before any glyph's header")
            if len(line) != WIDTH or set(line) - {"#", "."}:
                raise FontError(f"{path}:{number}: a row must be {WIDTH} characters of '#' and '.': {line!r}")
            rows.append(line)
    finish()
    if default is None:
        raise FontError(f"{path}: no 'default' glyph")
    return glyphs, default


def glyph_bytes(rows):
    """One glyph's 16 rows as 16 bytes, the leftmost pixel in bit 7."""
    return bytes(int(row.replace("#", "1").replace(".", "0"), 2) for row in rows)


def table(glyphs, default):
    """The whole font: 256 glyphs of 16 bytes, in code order."""
    return b"".join(glyph_bytes(glyphs.get(code, default)) for code in range(GLYPHS))


def write_png(path, width, height, grey):
    """A greyscale PNG (no library needed: PNG is zlib-compressed rows in tagged, checksummed chunks)."""
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF)
    raw = b"".join(b"\0" + bytes(grey[y * width:(y + 1) * width]) for y in range(height))
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 0, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))


def preview(font, path, scale=2):
    """A sheet of all 256 glyphs, 16 to a row, each in a 1-pixel grid, scaled up: white on black."""
    cell_w, cell_h = (WIDTH + 1) * scale, (HEIGHT + 1) * scale
    width, height = 16 * cell_w + scale, 16 * cell_h + scale
    grey = [60] * (width * height)                      # the grid lines show between the cells
    for code in range(GLYPHS):
        x0 = (code % 16) * cell_w + scale
        y0 = (code // 16) * cell_h + scale
        for row in range(HEIGHT):
            bits = font[code * HEIGHT + row]
            for col in range(WIDTH):
                value = 255 if bits & (0x80 >> col) else 0
                for dy in range(scale):
                    for dx in range(scale):
                        grey[(y0 + row * scale + dy) * width + x0 + col * scale + dx] = value
    write_png(path, width, height, grey)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source")
    parser.add_argument("--out", help="the 4096-byte font for the kernel")
    parser.add_argument("--preview", help="a PNG sheet of all glyphs")
    args = parser.parse_args()
    try:
        glyphs, default = load(args.source)
    except FontError as error:
        sys.exit(f"mkfont: {error}")
    font = table(glyphs, default)
    if args.out:
        with open(args.out, "wb") as f:
            f.write(font)
    if args.preview:
        preview(font, args.preview)
    return 0


if __name__ == "__main__":
    sys.exit(main())
