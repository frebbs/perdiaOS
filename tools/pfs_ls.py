#!/usr/bin/env python3
"""tools/pfs_ls.py: look inside a pfs disk image from the workstation: its superblock, ls, cat, stat, find.

Job: read what tools/mkpfs.py wrote (or, later, what perdiaOS wrote on its hard disk) without booting: the commands
a person would use to inspect a file system, working on the image through tools/pfs.py. Nothing is written.

  info               the superblock: sizes, where each area starts, free counts, state and times
  ls [-l] [-a] PATH  a directory's entries (or a file's own line); -l the long form, -a "." and ".." too
  cat PATH           a file's contents, to stdout (symbolic links on the way are followed)
  stat PATH          an inode's every field, the block pointers included (a final symbolic link is not followed)
  find [PATH]        every name under PATH, one a line, with its inode's fields as numbers (for scripts and tests):
                     inode mode(octal) links uid gid size atime mtime ctime path [-> target]
Times are UNIX times (seconds since 1970-01-01 00:00 UTC) on the disk and are shown in UTC.

Usage: pfs_ls.py IMAGE [--partition N] COMMAND [ARGS]   (--partition 0: the whole image, a floppy with no MBR)
"""

import argparse
import pathlib
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import pfs  # noqa: E402


def utc(seconds):
    return time.strftime("%Y-%m-%d %H:%M:%S", time.gmtime(seconds))


def long_line(image, inode, name):
    text = (f"{pfs.mode_string(inode.mode)} {inode.links:3} {inode.uid:5} {inode.gid:5} {inode.size:9} "
            f"{utc(inode.mtime)[:16]} {name}")
    if inode.is_symlink():
        text += " -> " + image.read_data(inode).decode("utf-8", "surrogateescape")
    return text


def cmd_info(image, _args):
    sb = image.sb
    for name, _ in pfs.SUPERBLOCK_FIELDS:
        value = getattr(sb, name)
        if name.endswith("_time"):
            value = f"{value} ({utc(value)} UTC)"
        elif name == "label":
            value = value.rstrip(b"\0").decode(errors="replace")
        elif name == "state":
            value = f"{value} ({'clean' if value & pfs.STATE_CLEAN else 'not clean'}"
            value += ", errors)" if sb.state & pfs.STATE_ERRORS else ")"
        print(f"{name:20} {value}")
    return 0


def cmd_ls(image, args):
    ino = image.lookup(args.path)
    inode = image.read_inode(ino)
    if not inode.is_dir():
        print(long_line(image, inode, args.path) if args.long else args.path)
        return 0
    for name, child, _ in sorted(image.entries(inode)):
        if name in (".", "..") and not args.all:
            continue
        print(long_line(image, image.read_inode(child), name) if args.long else name)
    return 0


def cmd_cat(image, args):
    inode = image.read_inode(image.lookup(args.path))
    if inode.is_dir():
        raise pfs.FsError(f"{args.path}: Is a directory")
    sys.stdout.buffer.write(image.read_data(inode))
    return 0


def cmd_stat(image, args):
    ino = image.lookup(args.path, follow=False)
    inode = image.read_inode(ino)
    print(f"  File: {args.path}")
    print(f"  Size: {inode.size:<10} Blocks: {inode.blocks:<6} Inode: {ino:<6} Links: {inode.links}")
    print(f"Access: ({inode.mode & 0o7777:04o}/{pfs.mode_string(inode.mode)})  Uid: {inode.uid}  Gid: {inode.gid}"
          f"  Mode: {inode.mode:06o}")
    for label, value in (("Access", inode.atime), ("Modify", inode.mtime), ("Change", inode.ctime)):
        print(f"{label}: {utc(value)} UTC ({value})")
    if inode.is_device():
        print(f"Device: {inode.ptrs[0] >> 8},{inode.ptrs[0] & 0xFF}")
    elif inode.has_blocks():
        print("Direct: " + " ".join(str(p) for p in inode.ptrs[:pfs.N_DIRECT]))
        print(f"Indirect: {inode.ptrs[pfs.IND]}  Double indirect: {inode.ptrs[pfs.DIND]}")
    return 0


def cmd_find(image, args):
    start = args.path
    def visit(ino, path):
        inode = image.read_inode(ino)
        line = (f"{ino} {inode.mode:o} {inode.links} {inode.uid} {inode.gid} {inode.size} {inode.atime} "
                f"{inode.mtime} {inode.ctime} {path}")
        if inode.is_symlink():
            line += " -> " + image.read_data(inode).decode("utf-8", "surrogateescape")
        print(line)
        if inode.is_dir():
            for name, child, _ in sorted(image.entries(inode)):
                if name not in (".", ".."):
                    visit(child, path.rstrip("/") + "/" + name)
    visit(image.lookup(start, follow=False), start)
    return 0


COMMANDS = {"info": cmd_info, "ls": cmd_ls, "cat": cmd_cat, "stat": cmd_stat, "find": cmd_find}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("image")
    parser.add_argument("--partition", type=int, default=1)
    sub = parser.add_subparsers(dest="command", required=True)
    sub.add_parser("info")
    ls = sub.add_parser("ls")
    ls.add_argument("-l", dest="long", action="store_true")
    ls.add_argument("-a", dest="all", action="store_true")
    ls.add_argument("path", nargs="?", default="/")
    for name in ("cat", "stat"):
        sub.add_parser(name).add_argument("path")
    sub.add_parser("find").add_argument("path", nargs="?", default="/")
    args = parser.parse_args()
    try:
        with pfs.Image(args.image, args.partition) as image:
            return COMMANDS[args.command](image, args)
    except (pfs.FsError, OSError) as error:
        print(f"pfs_ls: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
