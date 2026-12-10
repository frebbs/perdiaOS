#!/usr/bin/env python3
"""tests/image_test.py: check the floppy image with mtools, a FAT reader that is not ours.

Job: the image must be a FAT12 disk that another program reads as we meant it: mdir must show the volume label and
every file under its own name, in its case (mtools reads VFAT long names, and the lower-case marks of 8.3 names), and
mcopy must give back each file byte for byte (which also follows each file's cluster chain).

Usage: image_test.py --image build/perdia.img --label PERDIAOS --file KERNEL.BIN=build/kernel.bin [...]
"""

import argparse
import os
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--image", required=True)
    parser.add_argument("--label", required=True)
    parser.add_argument("--file", action="append", default=[], metavar="NAME=PATH")
    args = parser.parse_args()
    env = dict(os.environ, MTOOLS_SKIP_CHECK="0")
    failures = []

    listing = subprocess.run(["mdir", "-i", args.image, "::"], capture_output=True, text=True, env=env)
    print(listing.stdout)
    if listing.returncode != 0:
        failures.append(f"mdir failed: {listing.stderr.strip()}")
    if f"Volume in drive : is {args.label}" not in listing.stdout:
        failures.append(f"volume label {args.label} not shown")

    # Every path on the disk, one a line ("::/etc/a-long-file-name.txt"): each file must be there as it was named.
    paths = subprocess.run(["mdir", "-/", "-b", "-i", args.image, "::"], capture_output=True, text=True, env=env)
    print(paths.stdout)
    shown = set(paths.stdout.splitlines())
    for spec in args.file:
        name = spec.partition("=")[0]
        if "::/" + name not in shown:
            failures.append(f"{name}: not listed under that name")

    with tempfile.TemporaryDirectory() as tmp:
        for spec in args.file:
            name, _, path = spec.partition("=")
            out = os.path.join(tmp, name.replace("/", "_"))
            got = subprocess.run(["mcopy", "-n", "-i", args.image, "::" + name, out],
                                 capture_output=True, text=True, env=env)
            if got.returncode != 0:
                failures.append(f"mcopy {name}: {got.stderr.strip()}")
                continue
            with open(path, "rb") as f:
                want = f.read()
            with open(out, "rb") as f:
                have = f.read()
            if have != want:
                failures.append(f"{name}: {len(have)} bytes read back, {len(want)} expected, or different bytes")
            else:
                print(f"{name}: {len(want)} bytes read back intact")

    for line in failures:
        print("FAIL: " + line)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
