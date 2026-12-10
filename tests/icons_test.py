#!/usr/bin/env python3
"""tests/icons_test.py: the desktop's icons build, have the right sizes, and every manifest's icon exists.

Job: fail, saying why, unless
  - every icons/NAME.txt reads without a mistake (tools/mkicon.py: rows all as long as the first, a multiple of 8,
    only "." and the digits 0-9 a-f) and encodes to a PIC1 file (docs/ICONS.md) that decodes back to the same picture,
  - every icon has both sizes, NAME.txt 32 x 32 and NAME16.txt 16 x 16, and draws at least one pixel,
  - the icons the desktop needs are all there,
  - every manifest (disk/usr/share/apps and disk-apps/share/apps) names an icon with "icon = NAME" that exists.
Usage: icons_test.py [REPOSITORY]
"""

import re
import sys
from pathlib import Path

ROOT = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mkicon  # noqa: E402  (tools/ is not a package: it is put on the path first)

REQUIRED = ["perdia", "terminal", "folder", "files", "document", "computer", "settings", "chart", "clock", "chip",
            "list", "sliders", "wave", "app", "logoff", "shutdown"]
SIZES = {"": 32, "16": 16}


def main():
    problems = []
    names = set()
    for source in sorted((ROOT / "icons").glob("*.txt")):
        try:
            width, height, pixels = mkicon.parse_text(source.read_text(), str(source.relative_to(ROOT)))
            data = mkicon.encode(width, height, pixels)
            if mkicon.decode(data) != (width, height, pixels):
                problems.append(f"{source.name}: does not decode back to what was drawn")
        except mkicon.IconError as error:
            problems.append(str(error))
            continue
        names.add(source.stem)
        base = source.stem[:-2] if source.stem.endswith("16") else source.stem
        size = SIZES["16" if source.stem.endswith("16") else ""]
        if (width, height) != (size, size):
            problems.append(f"{source.name}: {width} x {height}, not {size} x {size}")
        if not any(p is not None for row in pixels for p in row):
            problems.append(f"{source.name}: draws nothing")
        if base not in REQUIRED and not (ROOT / "icons" / f"{base}.txt").exists():
            problems.append(f"{source.name}: no 32 x 32 {base}.txt beside it")
    for name in REQUIRED:
        for suffix in SIZES:
            if name + suffix not in names:
                problems.append(f"icons/{name}{suffix}.txt is missing")
    for manifest in sorted(list((ROOT / "disk/usr/share/apps").glob("*.app")) + list((ROOT / "disk-apps/share/apps").glob("*.app"))):
        found = re.search(r"^\s*icon\s*=\s*(\S+)\s*$", manifest.read_text(), re.M)
        where = manifest.relative_to(ROOT)
        if not found:
            problems.append(f"{where}: no icon")
        elif found.group(1) not in names or found.group(1) + "16" not in names:
            problems.append(f"{where}: the icon {found.group(1)} is not in icons/ (both sizes)")
    for problem in problems:
        print(f"FAIL: {problem}")
    if not problems:
        print(f"ok: {len(names)} icons")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
