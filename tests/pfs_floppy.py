#!/usr/bin/env python3
"""tests/pfs_floppy.py: make the pfs floppies the kernel's pfs tests mount as the second drive (B:).

Job: build a small tree of hard cases on the workstation and turn it into a 1.44 MB pfs floppy with no MBR
(tools/mkpfs.py --no-mbr; docs/PFS.md, "Whole-device volumes"), and a copy of it with a superblock the kernel must
refuse. The tree is made here rather than kept in git, because git keeps neither hard links nor times:
  hello.txt                  a small file, 0644, written 2026-11-30 08:30:00 UTC
  big.txt                    150 numbered lines (9 KB): blocks 7 and 8 through the indirect block; 0600, from 2025
  sparse.bin                 300 000 bytes, all holes but its last block, which the double indirect block reaches
  this-is-a-rather-long-file-name-on-the-perdia-file-system.txt
  long/<a name of 255 bytes> the longest name a directory entry holds
  docs/hello-again.txt       a hard link to hello.txt (both have 2 links, one inode)
  docs/link-to-hello         a symbolic link, relative: ../hello.txt (a fast one, in the inode)
  docs/far                   a symbolic link of more than 36 bytes, kept in a block of its own
  docs/notes/deep/file.txt   three directories down (docs/notes is 0750)
  deep                       a symbolic link to a directory: docs/notes/deep
  motd-link                  a symbolic link out of the volume, absolute: /etc/motd on the boot floppy
  loop                       a symbolic link to itself
Two broken copies: one with version 2 in its superblock (--bad), one whose magic number is "PFS" and a zero
(--bad-magic); each is refused only by the check of that one field.

Usage: pfs_floppy.py --out build/pfs_floppy.img --bad build/pfs_bad.img --bad-magic build/pfs_bad_magic.img
"""

import argparse
import calendar
import os
import pathlib
import subprocess
import sys
import tempfile

ROOT = pathlib.Path(__file__).resolve().parent.parent
MKPFS = ROOT / "tools/mkpfs.py"
SUPERBLOCK_AT = 1024                    # block 1 of a whole-device volume
VERSION_AT = SUPERBLOCK_AT + 4
BAD_VERSION = 2
MAGIC_LAST_AT = SUPERBLOCK_AT + 3       # the magic number's last byte, 1Ah
LONG_NAME = ("a-name-of-255-bytes-" + "x" * 255)[:251] + ".txt"
FAR_TARGET = "../docs/notes/../notes/./deep/file.txt"


def when(text):
    """A UTC time "YYYY-MM-DD HH:MM:SS" as UNIX time."""
    return calendar.timegm(tuple(map(int, text.replace("-", " ").replace(":", " ").split())) + (0, 0, 0))


NOW = when("2026-11-30 08:30:00")
OLD = when("2025-06-01 12:00:00")


def make_tree(top):
    """The tree described above, under top, with its modes and times."""
    def put(rel, data, mode=0o644, mtime=NOW):
        path = top / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
        path.chmod(mode)
        os.utime(path, (mtime, mtime))

    put("hello.txt", b"Hello from the perdia file system.\n")
    put("big.txt", b"".join(b"big.txt line %03d: the quick brown fox jumps over the lazy dog\n" % n
                            for n in range(1, 151)), 0o600, OLD)
    end = b"the end of a sparse file\n"
    put("sparse.bin", bytes(300000 - len(end)) + end)
    put("this-is-a-rather-long-file-name-on-the-perdia-file-system.txt", b"A long name.\n")
    put("long/" + LONG_NAME, b"The longest name a directory can hold.\n")
    put("docs/notes/deep/file.txt", b"A file three directories down.\n")
    os.link(top / "hello.txt", top / "docs/hello-again.txt")
    for link, target in (("docs/link-to-hello", "../hello.txt"), ("docs/far", FAR_TARGET),
                         ("deep", "docs/notes/deep"), ("motd-link", "/etc/motd"), ("loop", "loop")):
        os.symlink(target, top / link)
        os.utime(top / link, (NOW, NOW), follow_symlinks=False)
    (top / "docs/notes").chmod(0o750)
    for directory in ("docs/notes/deep", "docs/notes", "docs", "long", "."):     # children first: each changes its parent
        os.utime(top / directory, (NOW, NOW))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--out", required=True)
    parser.add_argument("--bad", required=True)
    parser.add_argument("--bad-magic", required=True)
    args = parser.parse_args()
    assert len(LONG_NAME) == 255 and len(FAR_TARGET) > 36
    with tempfile.TemporaryDirectory() as tmp:
        top = pathlib.Path(tmp) / "tree"
        top.mkdir()
        make_tree(top)
        subprocess.run([sys.executable, str(MKPFS), "--out", args.out, "--no-mbr", "--geometry", "80,2,18",
                        "--boot-blocks", "0", "--label", "pfs-floppy", "--tree", str(top)],
                       check=True, stdout=subprocess.DEVNULL)
    good = pathlib.Path(args.out).read_bytes()
    image = bytearray(good)
    image[VERSION_AT:VERSION_AT + 2] = BAD_VERSION.to_bytes(2, "little")
    pathlib.Path(args.bad).write_bytes(image)
    image = bytearray(good)
    image[MAGIC_LAST_AT] = 0
    pathlib.Path(args.bad_magic).write_bytes(image)
    return 0


if __name__ == "__main__":
    sys.exit(main())
