#!/usr/bin/env python3
"""tools/mkpfs.py: make a perdiaOS hard disk image with a pfs file system, and copy a directory tree into it.

Job: what mkfs and genext2fs do for ext2, for the perdia file system (docs/PFS.md). With --out it makes a new disk
image of a geometry (cylinders, heads, sectors; the PS/2's 112 MB XTA disk by default): the MBR with one active
partition of perdiaOS's type (7Fh) from the second track to the disk's end, and an empty pfs in it. With --into it
makes the file system on a partition of an image that already has an MBR. With --out and --no-mbr the image has no MBR
and the file system fills it from sector 0, as on a floppy (--geometry 80,2,18: a 1.44 MB disk, 2880 sectors); the
other tools read such an image with --partition 0. --tree then copies a host directory into
the new file system with its files, directories, symbolic links, hard links, modes and times.

A new image is SPARSE: the file is made its full size by truncate(), which writes nothing, and only the blocks the
file system uses are written, so a 112 MB image takes a few hundred KB on the workstation's disk and is made in
well under a second. A block that was never written reads as zeros, which is what an empty bitmap or inode is.

Files belong to root (uid 0, gid 0) unless --keep-owner, as the system's own files would. Each keeps its host
permission bits and its three times (atime, mtime, ctime: ctime cannot be set on the host, so it is copied as the
host has it); --time T gives every file and the superblock the UNIX time T instead, so the same tree always makes
the same image byte for byte. Names starting with "." are skipped (as tools/mkimage.py does: disk/dev/.keep only
keeps an empty folder in git) unless --all.

A disk that boots (docs/BOOT.md): --mbr-code build/mbr.bin puts the MBR's code before the partition table,
--boot-code build/pfsboot.bin the partition's boot block (block 0) and the second stage (the boot area, blocks 2 on),
and --kernel FILE copies the kernel to /boot/kernel, where the second stage looks for it. The installer (step 11e)
writes the same bytes from the machine.

Usage: mkpfs.py --out build/hdd.img [--geometry 900,15,17] [--tree disk] [--label perdiaOS] [--time T]
       mkpfs.py --out hdd.img --mbr-code build/mbr.bin --boot-code build/pfsboot.bin --kernel build/kernel_gfx.bin
       mkpfs.py --out build/fd.img --no-mbr --geometry 80,2,18 [--boot-blocks 0] [--tree DIR]
       mkpfs.py --into hdd.img [--partition 1] [--set-type] [--tree DIR]
Other options: --inodes N, --bytes-per-inode N (8192), --boot-blocks N (30), --mbr-code FILE (at most 446 bytes),
--no-backup (keep no copy of the superblock in the partition's last block).
"""

import argparse
import os
import pathlib
import stat as st
import sys
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import pfs  # noqa: E402

TIME_LIMIT = 0xFFFFFFFF                 # times are unsigned 32-bit seconds since 1970: up to the year 2106


def clamp_time(seconds):
    return max(0, min(TIME_LIMIT, int(seconds)))


class Copier:
    """Copies host files into an open pfs Image, remembering host inodes so hard links stay hard links."""

    def __init__(self, image, args):
        self.image, self.args = image, args
        self.links = {}                 # (host device, host inode) -> pfs inode number
        self.counts = dict(files=0, directories=0, links=0, symlinks=0, others=0)

    def attributes(self, s):
        """(uid, gid, (atime, mtime, ctime)) for the host stat result s."""
        if self.args.time is not None:
            times = (self.args.time,) * 3
        else:
            times = tuple(clamp_time(t) for t in (s.st_atime, s.st_mtime, s.st_ctime))
        if self.args.keep_owner:
            return s.st_uid, s.st_gid, times
        return 0, 0, times

    def set_root(self, host_dir):
        """The root directory takes the tree's own permissions and times."""
        s = os.stat(host_dir)
        uid, gid, (atime, mtime, ctime) = self.attributes(s)
        root = self.image.read_inode(pfs.ROOT_INO)
        root.mode = st.S_IFDIR | st.S_IMODE(s.st_mode)
        root.uid, root.gid, root.atime, root.mtime, root.ctime = uid, gid, atime, mtime, ctime
        self.image.write_inode(pfs.ROOT_INO, root)

    def copy_tree(self, host_dir, parent):
        for entry in sorted(os.scandir(host_dir), key=lambda e: e.name):
            if entry.name.startswith(".") and not self.args.all:
                continue
            s = entry.stat(follow_symlinks=False)
            uid, gid, times = self.attributes(s)
            key = (s.st_dev, s.st_ino)
            if not st.S_ISDIR(s.st_mode) and key in self.links:
                self.image.link(parent, entry.name, self.links[key])
                self.counts["links"] += 1
                continue
            if st.S_ISDIR(s.st_mode):
                ino = self.image.mkdir(parent, entry.name, st.S_IMODE(s.st_mode), uid, gid, times)
                self.counts["directories"] += 1
                self.copy_tree(entry.path, ino)
                continue
            if st.S_ISLNK(s.st_mode):
                data, counter = os.fsencode(os.readlink(entry.path)), "symlinks"
            elif st.S_ISREG(s.st_mode):
                data, counter = pathlib.Path(entry.path).read_bytes(), "files"
            else:
                data, counter = b"", "others"
            rdev = os.major(s.st_rdev) << 8 | os.minor(s.st_rdev) if st.S_ISCHR(s.st_mode) or st.S_ISBLK(s.st_mode) else 0
            ino = self.image.create(parent, entry.name, s.st_mode, data, uid, gid, times, rdev)
            self.counts[counter] += 1
            if s.st_nlink > 1:
                self.links[key] = ino


def new_image(path, geometry, mbr_code):
    """Make path a sparse disk image of geometry with an MBR whose one partition starts on the second track (LBA
    sectors-per-track, as DOS's FDISK puts it: cylinder 0, head 1, sector 1) and runs to the disk's end."""
    cylinders, heads, sectors = geometry
    total = cylinders * heads * sectors
    start = sectors
    with open(path, "wb") as f:
        f.truncate(total * pfs.SECTOR)
        f.write(pfs.make_mbr(geometry, start, total - start, code=mbr_code))
    return start, total - start


def new_whole_image(path, geometry):
    """Make path a sparse image of geometry with no MBR: the file system is to fill it from sector 0 (a floppy)."""
    cylinders, heads, sectors = geometry
    with open(path, "wb") as f:
        f.truncate(cylinders * heads * sectors * pfs.SECTOR)


def add_kernel(image, data, now):
    """Copy the kernel to /boot/kernel (pfs.KERNEL_PATH), making /boot when the tree had none."""
    directory, name = pfs.KERNEL_PATH.rsplit("/", 1)
    parent = pfs.ROOT_INO
    for part in filter(None, directory.split("/")):
        found = image.find(image.read_inode(parent), part)
        parent = found if found else image.mkdir(parent, part, 0o755, times=(now,) * 3)
    if image.find(image.read_inode(parent), name):
        raise pfs.FsError(f"{pfs.KERNEL_PATH} is in the tree already")
    image.create(parent, name, st.S_IFREG | 0o644, data, times=(now,) * 3)


def set_partition_type(path, number):
    with open(path, "r+b") as f:
        pfs.find_partition(f, number)
        f.seek(pfs.MBR_TABLE + (number - 1) * pfs.MBR_ENTRY_SIZE + 4)
        f.write(bytes([pfs.PARTITION_TYPE]))


def parse_geometry(text):
    parts = tuple(int(p) for p in text.split(","))
    if len(parts) != 3 or not all(parts):
        raise argparse.ArgumentTypeError("geometry is CYLINDERS,HEADS,SECTORS")
    return parts


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    where = parser.add_mutually_exclusive_group(required=True)
    where.add_argument("--out", help="a new disk image")
    where.add_argument("--into", help="an existing disk image with an MBR")
    parser.add_argument("--geometry", type=parse_geometry, default=pfs.PS2_GEOMETRY, help="CYLINDERS,HEADS,SECTORS")
    parser.add_argument("--partition", type=int, default=1, choices=range(1, pfs.MBR_ENTRIES + 1))
    parser.add_argument("--set-type", action="store_true", help="with --into: give the partition type 7Fh")
    parser.add_argument("--no-mbr", action="store_true",
                        help="with --out: no MBR, the file system fills the image (a floppy: --geometry 80,2,18)")
    parser.add_argument("--tree", help="a host directory to copy into the root")
    parser.add_argument("--all", action="store_true", help="copy names starting with '.' too")
    parser.add_argument("--label", default="perdiaOS")
    parser.add_argument("--no-backup", action="store_true", help="keep no copy of the superblock in the last block")
    parser.add_argument("--inodes", type=int)
    parser.add_argument("--bytes-per-inode", type=int, default=pfs.DEFAULT_BYTES_PER_INODE)
    parser.add_argument("--boot-blocks", type=int, default=pfs.DEFAULT_BOOT_BLOCKS)
    parser.add_argument("--time", type=int, help="UNIX time for every file and the superblock")
    parser.add_argument("--keep-owner", action="store_true", help="keep host uid and gid (else 0 and 0)")
    parser.add_argument("--mbr-code", type=pathlib.Path, help="boot code for the MBR's first 446 bytes")
    parser.add_argument("--boot-code", type=pathlib.Path,
                        help="the partition's loader (build/pfsboot.bin): block 0 and the boot area")
    parser.add_argument("--kernel", type=pathlib.Path, help=f"a file to copy to {pfs.KERNEL_PATH}")
    args = parser.parse_args()

    label = args.label.encode()
    if len(label) > 16:
        parser.error("a label is at most 16 bytes")
    now = args.time if args.time is not None else clamp_time(time.time())
    try:
        if args.no_mbr:
            if not args.out:
                parser.error("--no-mbr makes a new image: it needs --out")
            new_whole_image(args.out, args.geometry)
            args.partition = pfs.WHOLE_DEVICE
            path, zero = args.out, False
        elif args.out:
            code = args.mbr_code.read_bytes() if args.mbr_code else pfs.MBR_STUB
            new_image(args.out, args.geometry, code)
            path, zero = args.out, False
        else:
            if args.set_type:
                set_partition_type(args.into, args.partition)
            with open(args.into, "rb") as f:
                types = {entry[0]: entry[2] for entry in pfs.read_partitions(f)}
            if types.get(args.partition) != pfs.PARTITION_TYPE:
                raise pfs.FsError(f"partition {args.partition} has type {types.get(args.partition, 0):02X}h, not "
                                  f"{pfs.PARTITION_TYPE:02X}h (--set-type changes it)")
            path, zero = args.into, True
        image = pfs.make_fs(path, args.partition, args.inodes, args.bytes_per_inode, args.boot_blocks, label, now,
                            zero, not args.no_backup)
        with image:
            copier = Copier(image, args)
            if args.tree:
                copier.set_root(args.tree)
                copier.copy_tree(args.tree, pfs.ROOT_INO)
            if args.kernel:
                add_kernel(image, args.kernel.read_bytes(), now)
            if args.boot_code:
                pfs.write_boot_code(image, args.boot_code.read_bytes())
            image.flush()
            sb = image.sb
    except (pfs.FsError, OSError) as error:
        print(f"mkpfs: {error}", file=sys.stderr)
        return 1
    print(f"mkpfs: {path}: partition {args.partition} at LBA {image.offset // pfs.SECTOR}, {sb.blocks} blocks of "
          f"{pfs.BLOCK} bytes, {sb.inodes} inodes, data from block {sb.first_data_block}")
    if args.tree:
        print("mkpfs: copied " + ", ".join(f"{n} {what}" for what, n in copier.counts.items()) + f" from {args.tree}")
    print(f"mkpfs: {sb.free_blocks} blocks and {sb.free_inodes} inodes free")
    return 0


if __name__ == "__main__":
    sys.exit(main())
