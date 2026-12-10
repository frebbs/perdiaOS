#!/usr/bin/env python3
"""tests/check_sizes.py: no source file over 800 lines (CLAUDE.md, "Working rules").

Job: walk the source folders and fail, naming each file, when one is too long. Small files are easier to read,
which is the point of this project.
"""

import pathlib
import sys

LIMIT = 800
FOLDERS = ("boot", "kernel", "lib", "user", "tools", "tests", "cmake")
SUFFIXES = (".asm", ".inc", ".py", ".sh", ".c", ".h", ".cmake")


def main():
    root = pathlib.Path(sys.argv[1])
    too_long = []
    for folder in FOLDERS:
        for path in sorted((root / folder).rglob("*")):
            if path.suffix in SUFFIXES:
                lines = len(path.read_text().splitlines())
                if lines > LIMIT:
                    too_long.append(f"{path.relative_to(root)}: {lines} lines (limit {LIMIT})")
    for line in too_long:
        print(line)
    return 1 if too_long else 0


if __name__ == "__main__":
    sys.exit(main())
