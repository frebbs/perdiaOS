#!/usr/bin/env python3
"""tests/pfs_test.py: the perdia file system's host tools, used as a person would use them.

Job: four checks of tools/mkpfs.py, tools/pfs_ls.py and tools/fsck_pfs.py (docs/PFS.md), each run as a command:
  mkfs       the PS/2's whole 112 MB disk (900 x 15 x 17): the MBR's partition entry (type 7Fh, active, from LBA 17
             to the disk's end, its CHS fields), the superblock, an empty root with /lost+found; fsck finds it clean;
             the image is sparse and making and checking it takes seconds. Then --into: a pfs made on the partition
             of an image full of other bytes, after its type is set.
  roundtrip  an image made from the given tree (disk/, the floppy's files) and one made from a tree of hard cases
             (hard links, short and long symbolic links, a file reaching the double indirect block, a sparse file,
             a name of 255 bytes, a directory of several blocks, a FIFO, set-uid and private modes): every name,
             type, mode, link count, size, the three times and every byte read back through pfs_ls; fsck finds
             each clean; --time makes the same image byte for byte twice.
  fsck       a clean image broken in one way at a time (CASES below: a wrong link count, bitmap bits, a dangling
             entry, a directory loop, ...): fsck must name each problem and exit 4; fsck --repair must fix the ones
             it can (exit 1) and then find the image clean (exit 0), with the files that were not broken intact.
  backup     the copy of the superblock in the partition's last block: mkpfs writes it, fsck finds it clean, and when
             block 1, the copy, or both are destroyed fsck says so, and --superblock reads the disk through the copy
             and (--repair) writes block 1 again; --no-backup leaves the last block to data.
The trees are copied to a scratch folder first and their times set apart from each other (atime after mtime), so
reading them does not change what is compared (a Linux mount's relatime updates atime only up to mtime).

Usage: pfs_test.py mkfs|roundtrip|fsck|backup --tree disk
"""

import argparse
import collections
import os
import pathlib
import random
import shutil
import stat as st
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
sys.path.insert(0, str(TOOLS))
import pfs  # noqa: E402

SMALL_GEOMETRY = (80, 4, 17)            # 2.7 MB: enough for disk/ (its manual pages too), quick to break and check
SMALL_SECTORS = SMALL_GEOMETRY[0] * SMALL_GEOMETRY[1] * SMALL_GEOMETRY[2]
CASES_GEOMETRY = (100, 4, 17)           # 3.4 MB: room for the hard cases' 1.2 MB file
BASE_TIME = 1796602500                  # 2026-12-07 00:15:00 UTC: the first file's mtime; each next one is later
TIME_LIMIT = 20                         # seconds to make and check the 112 MB disk
SPARSE_LIMIT = 2 * 1024 * 1024          # bytes the 112 MB image may take on the workstation's disk
LOST_TEXT = b"hello orphan\n"            # a file that only a damaged directory names (the "dots-lost" case)


class Failures(list):
    def check(self, ok, text):
        if not ok:
            self.append(text)
            print("FAIL: " + text)
        return ok


def run(tool, *args):
    """Run a tool; return (exit status, its output)."""
    result = subprocess.run([sys.executable, str(TOOLS / tool), *map(str, args)], capture_output=True, text=True)
    return result.returncode, result.stdout + result.stderr


def cat(image, path):
    return subprocess.run([sys.executable, str(TOOLS / "pfs_ls.py"), image, "cat", path], capture_output=True).stdout


def copy_tree(source, tree):
    """Copy source to tree, leaving out names starting with "." (as mkpfs does)."""
    shutil.copytree(source, tree, symlinks=True, ignore=shutil.ignore_patterns(".*"))


def snapshot(tree):
    """Set every entry of tree apart in time and return what pfs_ls find must print for an image made from it:
    {path: (mode, links, uid, gid, size, atime, mtime, ctime, link target)}, sizes of directories left out (None).

    On a mount that updates atime at every read (as /tmp's tmpfs does), listing a directory or reading a symbolic
    link changes its atime; so names and targets are read first, then the times are set (an mtime of its own for
    each entry, atime an hour ahead), then each entry's inode is looked at with lstat, which reads nothing. mkpfs
    looks at each entry before it reads it, so it copies the same times."""
    tree = pathlib.Path(tree)
    paths = [tree] + sorted(tree.rglob("*"))
    targets = {path: os.readlink(path) for path in paths if path.is_symlink()}
    subdirs = collections.Counter(path.parent for path in paths[1:] if path.is_dir() and not path.is_symlink())
    ahead = int(time.time()) + 3600
    for n, path in enumerate(reversed(paths)):
        os.utime(path, (ahead - n, BASE_TIME + 60 * n), follow_symlinks=False)
    stats = {path: path.lstat() for path in paths}
    names = collections.Counter((s.st_dev, s.st_ino) for s in stats.values())
    want = {}
    for path, s in stats.items():
        target = targets.get(path)
        if st.S_ISDIR(s.st_mode):
            links, size = 2 + subdirs[path] + (1 if path == tree else 0), None      # the root has /lost+found
        else:
            links = names[(s.st_dev, s.st_ino)]
            size = len(os.fsencode(target)) if target else (s.st_size if st.S_ISREG(s.st_mode) else 0)
        name = "/" + str(path.relative_to(tree)) if path != tree else "/"
        want[name] = (s.st_mode, links, 0, 0, size, int(s.st_atime), int(s.st_mtime), int(s.st_ctime), target)
    return want


def hard_cases(root):
    """A tree of the cases a file system gets wrong first."""
    rng = random.Random(7)
    root = pathlib.Path(root)
    root.mkdir()
    (root / "deep/a/b/c/d").mkdir(parents=True)
    (root / "deep/a/b/c/d/leaf").write_text("deep\n")
    (root / "big").write_bytes(rng.randbytes(1200 * 1024 + 123))      # past 7 + 256 blocks: the double indirect
    with open(root / "sparse", "wb") as f:                              # data, a 300 KB hole, data
        f.write(b"start" * 300)
        f.seek(301 * 1024)
        f.write(b"end\n")
    (root / "empty").write_bytes(b"")
    (root / "original").write_text("one inode, two names\n")
    os.link(root / "original", root / "hardlink")
    os.symlink("deep/a/b/c/d/leaf", root / "short-link")
    os.symlink("deep/a/b/c/d" + "/../../c/d" * 12 + "/leaf", root / "long-link")       # 145 bytes: a block
    (root / ("n" * 251 + ".txt")).write_text("a name of 255 bytes\n")
    many = root / "many"
    many.mkdir()
    for n in range(150):
        (many / f"entry-number-{n:04}").write_text(f"{n}\n")
    os.mkfifo(root / "fifo")
    (root / "setuid").write_bytes(b"\x7fprogram")
    os.chmod(root / "setuid", 0o4755)
    (root / "private").write_text("secret\n")
    os.chmod(root / "private", 0o600)


def read_listing(image, failures):
    code, out = run("pfs_ls.py", image, "find")
    failures.check(code == 0, f"pfs_ls find exit {code}: {out}")
    got = {}
    for line in out.splitlines():
        fields = line.split(" ", 9)
        path, _, target = fields[9].partition(" -> ")
        mode, links, uid, gid, size, atime, mtime, ctime = (int(fields[1], 8),) + tuple(map(int, fields[2:9]))
        got[path] = (int(fields[0]), mode, links, uid, gid, size, atime, mtime, ctime, target or None)
    return got


def compare(image, tree, want, failures):
    """Every name in tree must be in the image with the fields in want and the same contents; nothing else may be."""
    got = read_listing(image, failures)
    failures.check(set(got) == set(want) | {"/lost+found"}, f"names differ: only in the image "
                   f"{sorted(set(got) - set(want) - {'/lost+found'})}, only in the tree {sorted(set(want) - set(got))}")
    inodes = {}
    for path, fields in want.items():
        if path not in got:
            continue
        ino, *seen = got[path]
        if fields[4] is None:
            seen[4] = None
        failures.check(tuple(seen) == fields, f"{path}: image {tuple(seen)}, tree {fields}")
        host = (tree / path.lstrip("/"))
        inodes.setdefault(host.lstat().st_ino, set()).add(ino)
        if host.is_file() and not host.is_symlink():
            failures.check(cat(image, path) == host.read_bytes(), f"{path}: contents differ")
    failures.check(all(len(group) == 1 for group in inodes.values()), "hard links did not keep one inode")
    print(f"{image}: {len(want)} names compared")


def fsck_clean(image, failures):
    code, out = run("fsck_pfs.py", image)
    failures.check(code == 0 and ": clean," in out, f"fsck of {image}: exit {code}: {out}")


def test_mkfs(args, scratch, failures):
    image = scratch / "disk.img"
    started = time.monotonic()
    code, out = run("mkpfs.py", "--out", image)
    print(out)
    failures.check(code == 0, f"mkpfs exit {code}")
    fsck_clean(image, failures)
    took = time.monotonic() - started
    print(f"made and checked in {took:.1f} s")
    failures.check(took < TIME_LIMIT, f"making and checking the 112 MB disk took {took:.1f} s")
    failures.check(image.stat().st_size == 900 * 15 * 17 * 512, f"image size {image.stat().st_size}")
    failures.check(image.stat().st_blocks * 512 < SPARSE_LIMIT, f"image takes {image.stat().st_blocks * 512} bytes")
    mbr = image.read_bytes()[:512]
    entry = pfs.PARTITION_ENTRY.unpack_from(mbr, pfs.MBR_TABLE)
    failures.check(entry == (0x80, bytes([1, 1, 0]), 0x7F, bytes([14, 17 | 3 << 6, 899 & 0xFF]), 17, 229483),
                   f"partition entry {entry}")
    failures.check(mbr[510:] == b"\x55\xaa" and mbr[pfs.MBR_TABLE + 16:510] == bytes(48), "MBR signature or entries")
    code, out = run("pfs_ls.py", image, "info")
    for line in ("blocks               114741", "first_data_block     946", "backup_block         114740", "state                1 (clean)",
                 "label                perdiaOS", "magic                b'PFS\\x1a'"):
        failures.check(line in out, f"pfs_ls info lacks {line!r}")
    code, out = run("pfs_ls.py", image, "ls", "-la", "/")
    failures.check(out.split()[-1] == "lost+found" and out.count("\n") == 3, f"empty root: {out}")
    # --into: a pfs on a partition of an image that was full of other bytes; the type must be set first.
    other = scratch / "other.img"
    other.write_bytes(pfs.make_mbr(SMALL_GEOMETRY, 17, SMALL_SECTORS - 17, ptype=0x83)
                      + b"\xaa" * (SMALL_SECTORS * 512 - 512))
    code, out = run("mkpfs.py", "--into", other)
    failures.check(code == 1 and "type 83h, not 7Fh" in out, f"mkpfs --into a type 83h partition: {code} {out}")
    code, out = run("mkpfs.py", "--into", other, "--set-type", "--tree", args.tree)
    failures.check(code == 0, f"mkpfs --into --set-type: {code} {out}")
    fsck_clean(other, failures)
    failures.check(cat(other, "/etc/motd") == (pathlib.Path(args.tree) / "etc/motd").read_bytes(), "--into: motd")


def test_roundtrip(args, scratch, failures):
    for name, fill, geometry in (("disk", lambda tree: copy_tree(args.tree, tree), SMALL_GEOMETRY),
                                 ("cases", hard_cases, CASES_GEOMETRY)):
        tree = scratch / name
        fill(tree)
        want = snapshot(tree)
        image = scratch / (name + ".img")
        code, out = run("mkpfs.py", "--out", image, "--geometry", ",".join(map(str, geometry)), "--tree", tree)
        print(out)
        failures.check(code == 0, f"mkpfs {name}: exit {code}")
        compare(image, tree, want, failures)
        fsck_clean(image, failures)
    code, out = run("pfs_ls.py", scratch / "cases.img", "cat", "/long-link")
    failures.check(out == "deep\n", f"cat through a long symbolic link: {out!r}")
    code, out = run("pfs_ls.py", scratch / "cases.img", "stat", "/sparse")
    # 2 blocks of data at the start, then at file block 301: the double indirect block, an indirect block, data.
    failures.check("Blocks: 5 " in out, f"the sparse file holds other than 5 blocks: {out}")
    code, out = run("pfs_ls.py", scratch / "cases.img", "stat", "/big")
    failures.check("Double indirect: 0" not in out, f"the big file has no double indirect block: {out}")
    images = []
    for n in range(2):
        images.append(scratch / f"same{n}.img")
        run("mkpfs.py", "--out", images[-1], "--geometry", "100,4,17", "--tree", scratch / "cases", "--time", BASE_TIME)
    failures.check(images[0].read_bytes() == images[1].read_bytes(), "--time: two images of one tree differ")


# --- fsck: one way of breaking an image at a time ------------------------------------------------------------------

def ino(image, path):
    return image.lookup(path, follow=False)


def change_inode(path, **fields):
    def corrupt(image):
        n = ino(image, path)
        inode = image.read_inode(n)
        for name, value in fields.items():
            setattr(inode, name, value(image, inode) if callable(value) else value)
        image.write_inode(n, inode)
    return corrupt


def change_bits(*changes):
    """changes: (bitmap name, a function giving the bit from the image, the value)."""
    def corrupt(image):
        for bitmap, where, value in changes:
            pfs.bit_put(getattr(image, bitmap), where(image), value)
        image.flush()
    return corrupt


def change_entry(directory, index, ino_of=None, rec_len=None, ftype=None):
    """Rewrite entry index of directory's first block: its inode (ino_of(image)), record length or type."""
    def corrupt(image):
        block = image.read_inode(ino(image, directory)).ptrs[0]
        data = bytearray(image.read_block(block))
        entries = pfs.parse_dir_block(data)[0]
        at = index
        if isinstance(at, str):                 # an entry named, not counted: the directory's files may change
            at = next(n for n, e in enumerate(entries) if e[3] in (index, index.encode()))
        offset, entry_ino, entry_len, name, entry_type = entries[at]
        pfs.DIRENT.pack_into(data, offset, ino_of(image) if ino_of else entry_ino, rec_len or entry_len, len(name),
                             entry_type if ftype is None else ftype)
        image.write_block(block, data)
    return corrupt


def add_entry(directory, name, target):
    def corrupt(image):
        image.add_entry(ino(image, directory), name, ino(image, target), pfs.FILE_TYPES[st.S_IFDIR])
    return corrupt


def unlink(name, links=None, directory=False):
    """Take /name out of the root without the rest of what unlink or rmdir does (its link count, its blocks)."""
    def corrupt(image):
        n = image.remove_entry(pfs.ROOT_INO, name)
        if links is not None:
            inode = image.read_inode(n)
            inode.links = links
            image.write_inode(n, inode)
        if directory:
            root = image.read_inode(pfs.ROOT_INO)
            root.links -= 1
            image.write_inode(pfs.ROOT_INO, root)
    return corrupt


def free_inode(path):
    def corrupt(image):
        n = ino(image, path)
        image.write_inode(n, pfs.Inode())
        image.free_inode(n)
        image.flush()
    return corrupt


def break_superblock(field, value):
    def corrupt(image):
        setattr(image.sb, field, value(image.sb) if callable(value) else value)
        image.write_block(pfs.SUPERBLOCK_BLOCK, image.sb.to_bytes())
    return corrupt


def share_blocks(path, other):
    """Make path hold the blocks of other (pointers, size and count): every one of them is held twice."""
    def corrupt(image):
        source = image.read_inode(ino(image, other))
        change_inode(path, ptrs=list(source.ptrs), size=source.size, blocks=source.blocks)(image)
    return corrupt


def break_dots(directory, lose=False):
    """Rename a directory's "." and ".." (to "a" or, with lose, "t" naming an inode in no other directory, and "bb")."""
    def corrupt(image):
        block = image.read_inode(ino(image, directory)).ptrs[0]
        data = bytearray(image.read_block(block))
        first, second = pfs.parse_dir_block(data)[0][:2]
        stray = first[1]
        if lose:
            stray = image.create(pfs.ROOT_INO, "stray", st.S_IFREG | 0o644, LOST_TEXT)
            image.remove_entry(pfs.ROOT_INO, "stray")
            image.flush()
        image.pack_entry(data, first[0], stray, first[2], b"t" if lose else b"a", first[4])
        image.pack_entry(data, second[0], second[1], second[2], b"bb", second[4])
        image.write_block(block, data)
    return corrupt


def first_block(path):
    return lambda image: image.read_inode(ino(image, path)).ptrs[0]


def in_lost_found(path, name_of):
    """After repair: the file once at path is in /lost+found under "#<its inode>"."""
    def after(image, tree, failures):
        with pfs.Image(image) as img:
            lost = [name for name, _, _ in img.entries(img.read_inode(ino(img, "/lost+found")))]
        failures.check(any(n.startswith("#") for n in lost), f"/lost+found holds {lost}")
        number = next(n for n in lost if n.startswith("#"))
        failures.check(cat(image, f"/lost+found/{number}{name_of}") == (tree / path).read_bytes(),
                       f"{path} not readable in /lost+found/{number}{name_of}")
    return after


def has_stray(image, tree, failures):
    with pfs.Image(image) as img:
        lost = [name for name, _, _ in img.entries(img.read_inode(ino(img, "/lost+found")))]
    strays = [n for n in lost if n.startswith("#")]
    failures.check(len(strays) == 1 and cat(image, f"/lost+found/{strays[0]}") == LOST_TEXT,
                   f"/lost+found holds {lost}, not one file of {LOST_TEXT!r}")


def same_contents(path, other, own_size=False):
    """After repair: path reads as other did (as far as path's own size, with own_size), and other is as it was."""
    def after(image, tree, failures):
        want = (tree / other.lstrip("/")).read_bytes()
        size = len((tree / path.lstrip("/")).read_bytes()) if own_size else len(want)
        failures.check(cat(image, other) == want, f"{other} changed")
        failures.check(cat(image, path) == want[:size], f"{path} is not a copy of {other}")
    return after


def lists(directory, name):
    def after(image, tree, failures):
        code, out = run("pfs_ls.py", image, "ls", directory)
        failures.check(code == 0 and name in out.split(), f"{directory} no longer lists {name}: {out}")
    return after


def lacks(directory, name):
    def after(image, tree, failures):
        code, out = run("pfs_ls.py", image, "ls", directory)
        failures.check(code == 0 and name not in out.split(), f"{directory} still lists {name}: {out}")
    return after


# name, how the image is broken, what fsck must say, its exit status (checking, repairing, checking again), and
# what must hold after the repair.
FIXED, LEFT = (4, 1, 0), (4, 4, 4)
CASES = (
    ("link-count", change_inode("/etc/motd", links=3), ["(/etc/motd): link count 3, should be 1"], FIXED, None),
    ("block-bitmap", change_bits(("block_map", first_block("/readme.txt"), 0), ("block_map", lambda i: i.sb.blocks - 2, 1)),
     ["in use but free in the block bitmap", "free but marked in use in the block bitmap"],
     FIXED, None),
    ("inode-bitmap", change_bits(("inode_map", lambda i: ino(i, "/etc/colours") - 1, 0)),
     ["in use but free in the inode bitmap"], FIXED, None),
    ("dangling", free_inode("/etc/colours"), ["entry /etc/colours: points to unused inode",
     "free but marked in use in the block bitmap"], FIXED, lacks("/etc", "colours")),
    ("loop", add_entry("/etc", "loop", "/"), ["entry /etc/loop: directory loop: leads back to inode 1 (/)"], FIXED,
     lacks("/etc", "loop")),
    ("loop-self", add_entry("/Documents", "me", "/Documents"), ["entry /Documents/me: directory loop"], FIXED, None),
    ("dir-link", add_entry("/etc", "docs", "/Documents"), ["entry /etc/docs: second link to directory"], FIXED,
     lacks("/etc", "docs")),
    ("dotdot", change_entry("/Documents", 1, ino_of=lambda i: ino(i, "/etc")),
     ["directory /Documents: '..' is inode", ", should be 1"], FIXED, None),
    ("orphan", unlink("readme.txt"), ["a regular file of 1561 bytes in no directory"], FIXED,
     in_lost_found("readme.txt", "")),
    ("orphan-dir", unlink("etc", directory=True), ["a directory of 1024 bytes in no directory"], FIXED,
     in_lost_found("etc/motd", "/motd")),
    ("deleted", unlink("readme.txt", links=0), ["deleted (link count 0) but not freed"], FIXED, None),
    ("size", change_inode("/Documents/Counting-Clusters.txt", size=3000),
     ["past its size 3000", "holds 4 blocks, its count says 17"], FIXED, None),
    ("pointer", change_inode("/readme.txt", ptrs=lambda i, inode: [5] + inode.ptrs[1:]),
     ["data block pointer 5 outside the data area"], FIXED, None),
    ("type", change_entry("/etc", "motd", ftype=2), ["entry /etc/motd: type 2, the inode's type is 1"], FIXED, None),
    ("record", change_entry("/etc", 2, rec_len=3), ["entry at", "has record length 3",
     "a regular file of 294 bytes in no directory"], FIXED, in_lost_found("etc/a-long-file-name.txt", "")),
    ("free-count", break_superblock("free_inodes", lambda sb: sb.free_inodes + 5), ["free inodes, counted"], FIXED,
     None),
    ("duplicate", change_inode("/etc/motd", ptrs=lambda i, inode: [first_block("/readme.txt")(i)] + inode.ptrs[1:]),
     ["is claimed by inode"], FIXED, same_contents("/etc/motd", "/readme.txt", own_size=True)),
    ("duplicate-tables", share_blocks("/etc/motd", "/Documents/Counting-Clusters.txt"),
     ["is claimed by inode"], FIXED, same_contents("/etc/motd", "/Documents/Counting-Clusters.txt")),
    ("hole", change_inode("/etc", size=3 * pfs.BLOCK), ["directory /etc: block 1 is a hole",
     "directory /etc: block 2 is a hole"], FIXED, lists("/etc", "motd")),
    ("hole-first", change_inode("/etc", ptrs=lambda i, inode: [0] + inode.ptrs[1:]),
     ["directory /etc: block 0 is a hole", "in no directory"], FIXED, None),
    ("dots", break_dots("/etc"), ["directory /etc: block", "does not start with '.' and '..'"], FIXED,
     lists("/etc", "motd")),
    ("dots-lost", break_dots("/etc", lose=True), ["does not start with '.' and '..'", "in no directory"], FIXED,
     has_stray),
    ("superblock", break_superblock("magic", b"EXT2"), ["bad magic number"], (8, 8, 8), None),
    ("not-clean", break_superblock("state", 0), ["not cleanly unmounted"], (0, 0, 0), None),
)


def test_fsck(args, scratch, failures):
    tree = scratch / "tree"
    copy_tree(args.tree, tree)
    snapshot(tree)
    base = scratch / "base.img"
    code, out = run("mkpfs.py", "--out", base, "--geometry", ",".join(map(str, SMALL_GEOMETRY)), "--tree", tree)
    failures.check(code == 0, f"mkpfs: {out}")
    fsck_clean(base, failures)
    keep = "/Documents/Counting-Clusters.txt"
    for name, corrupt, messages, codes, after in CASES:
        image = scratch / f"{name}.img"
        shutil.copyfile(base, image)
        with pfs.Image(image, writable=True) as img:
            corrupt(img)
        outputs = []
        for step, options in enumerate(([], ["--repair"], [])):
            code, out = run("fsck_pfs.py", image, *options)
            outputs.append(out)
            print(f"--- {name}: fsck {' '.join(options)} (exit {code})\n{out}", end="")
            failures.check(code == codes[step], f"{name}: fsck {' '.join(options)} exit {code}, expected {codes[step]}")
        for text in messages:
            failures.check(text in outputs[0], f"{name}: fsck did not say {text!r}")
        if codes[1] == 1:
            failures.check(": fixed" in outputs[1], f"{name}: --repair fixed nothing")
        if codes == FIXED and name != "size":
            failures.check(cat(image, keep) == (tree / keep.lstrip("/")).read_bytes(), f"{name}: {keep} changed")
        if after:
            after(image, tree, failures)


def damage(image, at, size=pfs.BLOCK):
    """Write zeros over size bytes at byte at of the partition (block 1 is at pfs.BLOCK)."""
    with pfs.Image(image, writable=True, check=False) as img:
        img.file.seek(img.offset + at)
        img.file.write(bytes(size))


def test_backup(args, scratch, failures):
    """The superblock's copy in the partition's last block: written by mkfs, checked, and used when block 1 is lost."""
    tree = scratch / "tree"
    copy_tree(args.tree, tree)
    base = scratch / "base.img"
    code, out = run("mkpfs.py", "--out", base, "--geometry", ",".join(map(str, SMALL_GEOMETRY)), "--tree", tree)
    failures.check(code == 0, f"mkpfs: {out}")
    fsck_clean(base, failures)
    with pfs.Image(base) as img:
        last = img.partition_blocks() - 1
        failures.check(img.sb.backup_block == last, f"backup_block {img.sb.backup_block}, the last block is {last}")
        failures.check(img.read_block(last) == img.read_block(pfs.SUPERBLOCK_BLOCK), "the copy differs from block 1")
        failures.check(pfs.bit_get(img.block_map, last), "the copy's block is free in the block bitmap")
    keep = "/etc/motd"
    want = (tree / "etc/motd").read_bytes()
    # (name, what to destroy, fsck's options and what each run must exit with and say)
    runs = (
        ("primary", lambda image: damage(image, pfs.BLOCK),
         (([], 8, ["bad magic number", "try --superblock"]), (["--superblock"], 4, ["superblock in block 1 is damaged"]),
          (["--superblock", "--repair"], 1, ["superblock in block 1 is damaged", ": fixed"]), ([], 0, []))),
        ("copy", lambda image: damage(image, damage_at_last(image)),
         (([], 4, ["copy in block", "is damaged"]), (["--repair"], 1, ["is damaged"]), ([], 0, []))),
        ("both", lambda image: (damage(image, pfs.BLOCK), damage(image, damage_at_last(image))),
         (([], 8, ["bad magic number"]), (["--superblock"], 8, ["bad magic number"]))),
    )
    for name, corrupt, steps in runs:
        image = scratch / f"{name}.img"
        shutil.copyfile(base, image)
        corrupt(image)
        for options, exit_code, messages in steps:
            code, out = run("fsck_pfs.py", image, *options)
            print(f"--- {name}: fsck {' '.join(options)} (exit {code})\n{out}", end="")
            failures.check(code == exit_code, f"{name}: fsck {' '.join(options)} exit {code}, expected {exit_code}")
            for text in messages:
                failures.check(text in out, f"{name}: fsck {' '.join(options)} did not say {text!r}")
        if name != "both":
            failures.check(cat(image, keep) == want, f"{name}: {keep} changed")
    # An image made without a copy: the last block is data, --superblock finds nothing, and nothing is claimed.
    bare = scratch / "bare.img"
    code, out = run("mkpfs.py", "--out", bare, "--geometry", ",".join(map(str, SMALL_GEOMETRY)), "--tree", tree,
                    "--no-backup")
    failures.check(code == 0, f"mkpfs --no-backup: {out}")
    fsck_clean(bare, failures)
    code, out = run("fsck_pfs.py", bare, "--superblock")
    failures.check(code == 8, f"fsck --superblock on an image with no copy: exit {code}")
    with pfs.Image(bare) as img:
        failures.check(img.sb.backup_block == 0 and not pfs.bit_get(img.block_map, img.sb.blocks - 1),
                       "--no-backup still keeps the last block")


def damage_at_last(image):
    with pfs.Image(image, check=False) as img:
        return (img.partition_blocks() - 1) * pfs.BLOCK


TESTS = {"mkfs": test_mkfs, "roundtrip": test_roundtrip, "fsck": test_fsck, "backup": test_backup}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("test", choices=TESTS)
    parser.add_argument("--tree", required=True, help="the tree to copy in (the repository's disk/)")
    args = parser.parse_args()
    failures = Failures()
    with tempfile.TemporaryDirectory() as scratch:
        TESTS[args.test](args, pathlib.Path(scratch), failures)
    print(f"{len(failures)} failures" if failures else "pfs " + args.test + ": all passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
