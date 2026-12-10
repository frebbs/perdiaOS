#!/usr/bin/env python3
"""tests/hdboot_test.py: boot a hard disk image made on the host, with no floppy, through the loaders of docs/BOOT.md.

Job: the tests of the hard disk's boot chain (boot/mbr.asm, boot/pfsboot.asm, boot/pfsload.inc). Each CASE makes a disk
image with tools/mkpfs.py (--mbr-code, --boot-code, --kernel), damages it in one way or none, boots it in QEMU from
the first hard disk (-boot c, no floppy drive given a disk) and waits for its messages on COM1, in order:
  kernel         the real kernel is started from drive 80h with the system floppy's tree on the disk (read from
                 build/perdia.img with mtools' mcopy, names as the kernel shows them): its banner says "boot drive
                 80h", / is mounted from /dev/hda1 (step 11e) and the shell's prompt comes
  ps2_geometry   the same on the PS/2's geometry, 900 cylinders x 15 heads x 17 sectors with no translation (QEMU's
                 BIOS otherwise shows the disk as 16 heads x 63 sectors): every 1 KB block from LBA 17 crosses a
                 track every 8.5 blocks, and the loaders' reads must split there
  load           a stand-in kernel (tests/hdload.asm) of 300 blocks, its last ones behind the double indirect block,
                 one block a hole, the file crossing three 64 KB lines: it checks every block is where it belongs
  no_active      no partition marked active: the MBR says "no active partition"
  not_bootable   the boot block without its 55h AAh: the MBR says "partition not bootable"
  read_error     the partition's start past the disk's end: the MBR says "disk read error"
  no_stage2      the boot area empty: the boot block says "no second stage in the boot area"
  not_pfs        the superblock's magic broken: "not a pfs volume"
  no_kernel      a disk with no /boot/kernel: "/boot/kernel: not found"
  not_file       /boot/kernel a directory: "/boot/kernel: not a regular file"
  bad_inode      /boot's entry for "kernel" naming an inode past the table: "an inode number out of range"
  bad_pointer    the kernel's first block pointer into the inode table: "a block number out of range"
  bad_indirect   its indirect block's pointer past the partition's end: checked before the block is read, so the
                 message is the same and no read is tried (one would fail: "disk read error")
  bad_dir        a record length in /boot's directory that runs past its block: "a directory is damaged"
  disk           no boot: the kernel case's disk written to --out, for tests that need a root they may write (the
                 login screen's: /etc/passwd)
Images are made in a temporary directory and booted with snapshot=on: nothing is left behind.

Usage: hdboot_test.py CASE --qemu qemu-system-i386 --mbr build/mbr.bin --pfsboot build/pfsboot.bin
                           --kernel build/kernel_gfx.bin --hdload build/hdload.bin --image build/perdia.img
"""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
import threading
import time

HERE = pathlib.Path(__file__).resolve().parent
TOOLS = HERE.parent / "tools"
sys.path.insert(0, str(TOOLS))
import pfs  # noqa: E402  (tools/ is not a package; its folder is put on the path above)

TIMEOUT = 15.0                          # seconds for every message to come (a boot to the banner takes about one)
PS2_GEOMETRY = "cyls=900,heads=15,secs=17,bios-chs-trans=none"
LOAD_BLOCKS = 300                       # past 263: the double indirect block is used (docs/PFS.md, "Inodes")
LOAD_HOLE = 100                         # a block of zeros, which mkpfs leaves a hole (in the indirect block's range)
LOAD_FILL = 0xA5                        # the bytes of a block between its two numbered words
HDLOAD_BLOCKS_AT = 2                    # tests/hdload.asm's two words: its blocks, its hole
HDLOAD_HOLE_AT = 4


def hdload_file(stand_in):
    """The stand-in kernel followed by blocks 1 .. LOAD_BLOCKS - 1, each starting and ending with its number."""
    first = bytearray(stand_in.ljust(pfs.BLOCK, b"\0"))
    first[HDLOAD_BLOCKS_AT:HDLOAD_BLOCKS_AT + 2] = LOAD_BLOCKS.to_bytes(2, "little")
    first[HDLOAD_HOLE_AT:HDLOAD_HOLE_AT + 2] = LOAD_HOLE.to_bytes(2, "little")
    data = bytearray(first)
    for k in range(1, LOAD_BLOCKS):
        if k == LOAD_HOLE:
            data += bytes(pfs.BLOCK)
            continue
        number = k.to_bytes(2, "little")
        data += number + bytes([LOAD_FILL]) * (pfs.BLOCK - 4) + number
    return bytes(data)


def floppy_tree(image, tmp):
    """The system floppy's files in a host directory, named as the kernel shows them (an 8.3 name in lower case; a
    long name as it is), less KERNEL.BIN (the kernel goes to /boot/kernel)."""
    tree = pathlib.Path(tmp) / "tree"
    tree.mkdir()
    subprocess.run(["mcopy", "-s", "-n", "-m", "-i", image, "::/*", str(tree)], check=True, capture_output=True)
    for directory, dirs, files in os.walk(tree, topdown=False):
        for name in dirs + files:
            if name.upper() == name and name.lower() != name:
                os.rename(os.path.join(directory, name), os.path.join(directory, name.lower()))
    (tree / "kernel.bin").unlink()
    return tree


def make_image(path, args, kernel=None, with_kernel=True, tree=None):
    """A PS/2-sized disk with the loaders and, unless with_kernel is false, the kernel at /boot/kernel."""
    command = [sys.executable, str(TOOLS / "mkpfs.py"), "--out", str(path), "--time", "0",
               "--mbr-code", args.mbr, "--boot-code", args.pfsboot]
    if with_kernel:
        command += ["--kernel", kernel or args.kernel]
    if tree:
        command += ["--tree", str(tree)]
    subprocess.run(command, check=True, stdout=subprocess.DEVNULL)


def patch(path, offset, data):
    with open(path, "r+b") as f:
        f.seek(offset)
        f.write(data)


def partition_offset(path):
    with open(path, "rb") as f:
        start, _ = pfs.find_partition(f, 1)
    return start * pfs.SECTOR


def kernel_inode(path):
    """(the inode number of /boot/kernel, the number of /boot), read with the host's pfs."""
    with pfs.Image(str(path)) as image:
        boot = image.find(image.read_inode(pfs.ROOT_INO), "boot")
        return image.find(image.read_inode(boot), "kernel"), boot


def prepare(case, path, args, tmp):
    """Make the case's image; return the messages to wait for and the extra QEMU options."""
    found = ["perdiaOS boot", "kernel loaded"]
    drive = []
    if case in ("kernel", "ps2_geometry"):
        make_image(path, args, tree=floppy_tree(args.image, tmp))
        if case == "ps2_geometry":
            drive = [PS2_GEOMETRY]
        return found + ["boot drive 80h", "Welcome to perdiaOS", "$ "], drive
    if case == "load":
        stand_in = pathlib.Path(tmp) / "hdload"
        stand_in.write_bytes(hdload_file(pathlib.Path(args.hdload).read_bytes()))
        make_image(path, args, kernel=str(stand_in))
        return found + ["hdload: drive 80h, ds 0000, es 0000", f"hdload: {LOAD_BLOCKS:04X}h blocks ok"], [PS2_GEOMETRY]
    make_image(path, args, with_kernel=case not in ("no_kernel", "not_file"))
    part = partition_offset(path)
    if case == "no_active":
        patch(path, pfs.MBR_TABLE, b"\0")
        return ["perdiaOS MBR: no active partition"], drive
    if case == "not_bootable":
        patch(path, part + pfs.MBR_SIGNATURE_AT, b"\0\0")
        return ["perdiaOS MBR: partition not bootable"], drive
    if case == "read_error":
        size = os.path.getsize(path) // pfs.SECTOR
        patch(path, pfs.MBR_TABLE + 8, (size + 1000).to_bytes(4, "little"))
        return ["perdiaOS MBR: disk read error"], drive
    if case == "no_stage2":
        patch(path, part + pfs.BOOT_AREA * pfs.BLOCK, bytes(pfs.BLOCK))
        return ["perdiaOS boot", "perdiaOS boot: no second stage in the boot area"], drive
    if case == "not_pfs":
        patch(path, part + pfs.SUPERBLOCK_BLOCK * pfs.BLOCK, b"XFS\x1a")
        return ["perdiaOS boot", "perdiaOS boot: not a pfs volume"], drive
    if case == "no_kernel":
        return ["perdiaOS boot", "perdiaOS boot: /boot/kernel: not found"], drive
    if case in ("bad_pointer", "bad_indirect"):
        ino, _ = kernel_inode(path)
        with pfs.Image(str(path), writable=True) as image:
            inode = image.read_inode(ino)
            if case == "bad_pointer":
                inode.ptrs[0] = image.sb.inode_table        # a block of the inode table, not of the data area
            else:
                inode.ptrs[pfs.IND] = image.sb.blocks + 1000    # past the partition, and the disk
            image.write_inode(ino, inode)
        return ["perdiaOS boot", "perdiaOS boot: a block number out of range"], drive
    if case == "not_file":
        with pfs.Image(str(path), writable=True) as image:
            boot = image.mkdir(pfs.ROOT_INO, "boot")
            image.mkdir(boot, "kernel")
            image.flush()
        return ["perdiaOS boot", "perdiaOS boot: /boot/kernel: not a regular file"], drive
    if case == "bad_inode":
        _, boot = kernel_inode(path)
        with pfs.Image(str(path), writable=True) as image:
            block = image.bmap(image.read_inode(boot), 0)
            data = bytearray(image.read_block(block))
            offset = 0
            while data[offset + 6:offset + 6 + data[offset + 4]] != b"kernel":
                offset += int.from_bytes(data[offset + 2:offset + 4], "little")
            data[offset:offset + 2] = (image.sb.inodes + 1).to_bytes(2, "little")
            image.write_block(block, bytes(data))
        return ["perdiaOS boot", "perdiaOS boot: an inode number out of range"], drive
    if case == "bad_dir":
        _, boot = kernel_inode(path)
        with pfs.Image(str(path), writable=True) as image:
            block = image.bmap(image.read_inode(boot), 0)
            data = bytearray(image.read_block(block))
            data[2:4] = (pfs.BLOCK + 2).to_bytes(2, "little")   # ".": a record running past the block's end
            image.write_block(block, bytes(data))
        return ["perdiaOS boot", "perdiaOS boot: a directory is damaged"], drive
    raise SystemExit(f"hdboot_test: no case {case}")


def boot(qemu, path, drive_options, expected):
    """Boot the image from the first hard disk; True when every expected text came on COM1, in order."""
    drive = f"if=none,id=hd0,format=raw,file={path},snapshot=on"
    device = ",".join(["ide-hd", "drive=hd0", "bus=ide.0"] + drive_options)
    command = [qemu, "-M", "isapc", "-cpu", "486", "-m", "2", "-display", "none", "-drive", drive,
               "-device", device, "-boot", "c", "-serial", "stdio", "-monitor", "none", "-no-reboot"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    output = bytearray()

    def reader():
        while True:
            chunk = process.stdout.read1(4096)
            if not chunk:
                return
            output.extend(chunk)

    threading.Thread(target=reader, daemon=True).start()
    deadline = time.monotonic() + TIMEOUT
    try:
        while time.monotonic() < deadline:
            text = output.decode("latin-1")
            at = 0
            for want in expected:
                found = text.find(want, at)
                if found < 0:
                    break
                at = found + len(want)
            else:
                return True
            if process.poll() is not None:
                break
            time.sleep(0.05)
        print(f"hdboot_test: waited for {expected!r}; COM1 said:\n{output.decode('latin-1')}")
        return False
    finally:
        process.kill()
        process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("case")
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--mbr", required=True)
    parser.add_argument("--pfsboot", required=True)
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--hdload", required=True)
    parser.add_argument("--image", required=True, help="the system floppy, whose files the kernel case puts on the disk")
    parser.add_argument("--out", help="the case \"disk\": write the kernel case's disk here, for other tests, and boot nothing")
    args = parser.parse_args()
    if args.case == "disk":
        with tempfile.TemporaryDirectory() as tmp:
            make_image(pathlib.Path(args.out), args, tree=floppy_tree(args.image, tmp))
        print(f"hdboot_test: disk: {args.out}")
        return 0
    with tempfile.TemporaryDirectory() as tmp:
        path = pathlib.Path(tmp) / "hd.img"
        expected, drive = prepare(args.case, path, args, tmp)
        if not boot(args.qemu, path, drive, expected):
            return 1
    print(f"hdboot_test: {args.case}: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
