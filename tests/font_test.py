#!/usr/bin/env python3
"""tests/font_test.py: perdiaOS's font builds and has every glyph the terminal needs.

Job: fail, saying why, unless fonts/perdia8x16.txt
  - reads without a mistake (tools/mkfont.py's load: every glyph 16 rows, every row 8 characters of "#" and "."),
  - draws every printable ASCII character (20h-7Eh), the codepage-437 single and double box-drawing characters
    (B3h-DAh) and the solid block (DBh), each with at least one pixel (but the space, which has none),
  - gives different printable characters different glyphs,
and tools/mkfont.py writes a 4096-byte font and a preview sheet from it.
"""

import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mkfont  # noqa: E402  (tools/ is not a package: it is put on the path first)

SOURCE = ROOT / "fonts/perdia8x16.txt"
REQUIRED = list(range(0x20, 0x7F)) + list(range(0xB3, 0xDB)) + [0xDB]


def main():
    problems = []
    try:
        glyphs, default = mkfont.load(SOURCE)
    except mkfont.FontError as error:
        print(f"FAIL: {error}")
        return 1
    for code in REQUIRED:
        if code not in glyphs:
            problems.append(f"glyph 0x{code:02X} is missing")
        elif code != 0x20 and not any("#" in row for row in glyphs[code]):
            problems.append(f"glyph 0x{code:02X} is blank")
    seen = {}
    for code in range(0x21, 0x7F):
        if code in glyphs:
            drawing = tuple(glyphs[code])
            if drawing in seen:
                problems.append(f"{chr(code)!r} looks the same as {chr(seen[drawing])!r}")
            seen.setdefault(drawing, code)
    with tempfile.TemporaryDirectory() as tmp:
        out, sheet = pathlib.Path(tmp, "font.bin"), pathlib.Path(tmp, "sheet.png")
        subprocess.run([sys.executable, ROOT / "tools/mkfont.py", SOURCE, "--out", out, "--preview", sheet], check=True)
        if out.stat().st_size != mkfont.GLYPHS * mkfont.HEIGHT:
            problems.append(f"the font is {out.stat().st_size} bytes, not {mkfont.GLYPHS * mkfont.HEIGHT}")
        if not sheet.read_bytes().startswith(b"\x89PNG"):
            problems.append("the preview is not a PNG")
    for line in problems:
        print("FAIL: " + line)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
