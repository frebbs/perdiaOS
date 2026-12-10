#!/usr/bin/env python3
"""tools/mkapps.py: make the applications disk: a 1.44 MB pfs floppy for drive B: (/apps).

Job: put the games, demos and extras that are not on the system floppy (PLAN.md, "The system disk and the applications
disk") on a disk of their own. The disk is a pfs volume with no MBR (tools/mkpfs.py --no-mbr: 80 cylinders, 2 heads, 18
sectors, 2880 sectors), whose root holds what /apps is when drive B: is mounted there (docs/DISK.md):
    bin/            the programs (the shell, the launcher and the window server look here after /bin)
    share/apps/     their manifests (the launcher reads these after /usr/share/apps)
    share/man/      their manual pages (man looks here after /usr/share/man)
    share/sounds/ and whatever else moves with them (fcalc's files)

Usage: mkapps.py --out build/perdia_apps.img [--tree disk-apps] [--file NAME=PATH ...]
  --tree DIR        everything under DIR, with its directories (names starting with "." are skipped)
  --file NAME=PATH  the file at PATH, on the disk as NAME (a path such as bin/snake makes its directories)
Files under bin/ are executable (0755), the others 0644, and every file has the same date (2026-12-07), so the same
sources always make the same image, byte for byte.
"""

import argparse
import calendar
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
MKPFS = ROOT / "tools/mkpfs.py"
GEOMETRY = "80,2,18"                    # a 1.44 MB 3.5" floppy
LABEL = "perdiaApps"
WHEN = calendar.timegm((2026, 12, 7, 0, 0, 0))   # as tools/mkimage.py dates the system floppy


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", required=True)
    parser.add_argument("--tree", action="append", default=[], metavar="DIR")
    parser.add_argument("--file", action="append", default=[], metavar="NAME=PATH")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        stage = pathlib.Path(tmp) / "stage"
        stage.mkdir()
        for top in args.tree:
            for path in sorted(pathlib.Path(top).rglob("*")):
                relative = path.relative_to(top)
                if any(part.startswith(".") for part in relative.parts):
                    continue
                if path.is_dir():
                    (stage / relative).mkdir(parents=True, exist_ok=True)
                else:
                    (stage / relative).parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(path, stage / relative)
        for spec in args.file:
            name, _, source = spec.partition("=")
            target = stage / name
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(source, target)
        for path in stage.rglob("*"):
            if path.is_dir():
                os.chmod(path, 0o755)
            else:
                os.chmod(path, 0o755 if path.relative_to(stage).parts[0] == "bin" else 0o644)
        out = pathlib.Path(args.out)
        out.unlink(missing_ok=True)
        done = subprocess.run([sys.executable, str(MKPFS), "--out", str(out), "--no-mbr", "--geometry", GEOMETRY,
                               "--label", LABEL, "--time", str(WHEN), "--tree", str(stage)],
                              capture_output=True, text=True)
        if done.returncode:
            sys.exit(done.stdout + done.stderr)
        print(done.stdout.strip().splitlines()[-1].replace("mkpfs", "mkapps"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
