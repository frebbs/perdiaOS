#!/usr/bin/env python3
"""tests/hd_test.py: the hard disk in QEMU: the ATA driver, /dev/hda and its partitions, a pfs volume on /dev/hda1.

Job: the checks of step 11b (kernel/storage/hd.inc, ata.inc; kernel/fs/blk.inc), each a boot_test.py run with a hard
disk image on QEMU's first ATA channel, with the PS/2's geometry (900 x 15 x 17, IBM type 9). The image is made here,
sparse (a few hundred KB on the host): an MBR with two partitions, a pfs volume in the first made by tools/mkpfs.py
from a small tree, and a pattern in the second:
  partition 1  type 7Fh, LBA 17 (cylinder 0, head 1: an odd LBA, so pfs's blocks lie across tracks) to the last
               cylinder: hello.txt, big.bin (BIG_SIZE bytes of a pattern), docs/notes.txt
  partition 2  type DAh (raw data), the last cylinder (255 sectors): PATTERN_SECTORS sectors of a pattern
  partitions 3 and 4 empty
The checks:
  read    the banner's line; the MBR read through /dev/hda (its BSD checksum, /bin/sum, against the host's); the
          sizes of /dev/hda, /dev/hda1 and /dev/hda2 (/bin/blockdev: lseek's SEEK_END); partition 2's pattern read
          through /dev/hda2 (the partition's start added: an odd LBA) and through /dev/hda (blocks at even LBAs)
  mount   /dev/hda1 mounted as pfs: a file read, a larger one's checksum against the host's, /dev/mounts's line, the
          device's number in stat; /dev/hda2 is no pfs (EINVAL); /dev/hda overlaps the mounted /dev/hda1 (EBUSY)
  write   the guest's writes kept in a scratch copy: a sector of partition 2 read (so the cache holds it), written in
          part by dd (read, changed, written) and read back through the cache; /bin/sum's bytes written over whole
          sectors; a write at the partition's end refused (ENOSPC). The host then reads the copy: the bytes written,
          the rest of the sector kept, nothing written outside partition 2
  pfs_write  /dev/hda1's pfs mounted read-write (step 11c) in a scratch copy: a directory made, a file copied from the
          volume (big.bin, across tracks), one from the floppy (/bin/wm), one written by echo, one removed; umount. The
          host's tools/fsck_pfs.py must say "clean" and tools/pfs_ls.py read every file back. The superblock's sector,
          read through /dev/hda1 before the mount (so the cache holds it under the raw device's even LBA) and again
          after umount, must show what pfs wrote there under its own, odd one: a write updates every cached copy
  errors  an empty partition (ENXIO); the floppy's /dev/fd0 is not written (EROFS at open)
  none    no hard disk: no banner line (the floppy's line is followed by the memory's), and /dev/hda is ENXIO
The other arguments (--qemu, --image) go to boot_test.py.

Usage: hd_test.py read|mount|write|pfs_write|errors|none --qemu qemu-system-i386 --image build/perdia.img
"""

import argparse
import pathlib
import re
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "tools"))
import pfs  # noqa: E402

SECTOR = 512
GEOMETRY = (900, 15, 17)
TOTAL = GEOMETRY[0] * GEOMETRY[1] * GEOMETRY[2]         # 229 500 sectors
CYLINDER = GEOMETRY[1] * GEOMETRY[2]                     # 255 sectors
P1_START = GEOMETRY[2]                                   # the second track, as DOS's FDISK puts it
P2_START = TOTAL - CYLINDER                              # the last cylinder
P1_SECTORS = P2_START - P1_START
P2_SECTORS = CYLINDER
RAW_TYPE = 0xDA                                          # "non-file-system data"
PATTERN_SECTORS = 16
BIG_SIZE = 40000                                         # 40 blocks: across tracks of 17 sectors and the cache's runs
TIME = 1764491400                                        # 2025-11-30 08:30:00 UTC
WRITTEN = b"hello-from-perdia"


def pattern(length, seed):
    """Bytes no sector of zeros or of another pattern can be mistaken for."""
    return bytes((n * 31 + seed + (n >> 8)) & 0xFF for n in range(length))


def bsd_sum(data):
    """BSD's 16-bit checksum (GNU's sum -r), as /bin/sum prints it."""
    s = 0
    for byte in data:
        s = ((s >> 1) | (s << 15)) & 0xFFFF
        s = (s + byte) & 0xFFFF
    return s


def sum_line(data, name=""):
    """/bin/sum's line for DATA: the checksum and the size in KB, rounded up."""
    line = f"{bsd_sum(data):05d} {(len(data) + 1023) // 1024:5d}"
    return line + (f" {name}" if name else "")


def make_image(path, tree):
    """The disk image of this file's header."""
    for rel, data in (("hello.txt", b"Hello from the hard disk.\n"), ("big.bin", pattern(BIG_SIZE, 5)),
                      ("docs/notes.txt", b"A note in a directory of the hard disk.\n")):
        (tree / rel).parent.mkdir(parents=True, exist_ok=True)
        (tree / rel).write_bytes(data)
    mbr = bytearray(SECTOR)
    mbr[:len(pfs.MBR_STUB)] = pfs.MBR_STUB
    for number, (start, count, ptype) in enumerate(((P1_START, P1_SECTORS, pfs.PARTITION_TYPE),
                                                    (P2_START, P2_SECTORS, RAW_TYPE))):
        at = pfs.MBR_TABLE + number * pfs.MBR_ENTRY_SIZE
        mbr[at:at + pfs.MBR_ENTRY_SIZE] = pfs.PARTITION_ENTRY.pack(
            pfs.PARTITION_ACTIVE if number == 0 else 0, pfs.lba_to_chs(start, GEOMETRY), ptype,
            pfs.lba_to_chs(start + count - 1, GEOMETRY), start, count)
    mbr[pfs.MBR_SIGNATURE_AT:] = pfs.MBR_SIGNATURE
    with open(path, "wb") as f:
        f.truncate(TOTAL * SECTOR)
        f.write(mbr)
        f.seek(P2_START * SECTOR)
        f.write(pattern(PATTERN_SECTORS * SECTOR, 9))
    subprocess.run([sys.executable, str(ROOT / "tools/mkpfs.py"), "--into", str(path), "--partition", "1",
                    "--tree", str(tree), "--time", str(TIME)], check=True, capture_output=True)
    return bytes(mbr)


def boot(args, hda, steps, write=False):
    """Run boot_test.py with the steps; its COM1 output, or None when it failed (its output printed)."""
    command = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--image", args.image,
               "--timeout", "60"]
    if hda:
        command += ["--hda", str(hda)] + (["--hda-write"] if write else [])
    run = subprocess.run(command + steps, capture_output=True, text=True)
    if run.returncode != 0:
        print(run.stdout + run.stderr)
        return None
    return run.stdout


def command(text, expect):
    """The steps that type a command and wait for EXPECT and the next prompt."""
    return ["--send", text + "\r", "--expect", expect, "--expect", "$ "]


def check_read(args, hda, mbr):
    """The read check (this file's header)."""
    part2 = pattern(PATTERN_SECTORS * SECTOR, 9)
    return boot(args, hda, ["--expect", "hda: ATA, LBA, 900 x 15 x 17, 112 MB\r\n", "--expect", "$ "]
                + command("dd if=/dev/hda count=1 | sum", sum_line(mbr) + "\r\n")
                + command("blockdev --getsz /dev/hda", f"\r\n{TOTAL}\r\n")
                + command("blockdev --getsz /dev/hda1", f"\r\n{P1_SECTORS}\r\n")
                + command("blockdev --getsize64 /dev/hda2", f"\r\n{P2_SECTORS * SECTOR}\r\n")
                + command(f"dd if=/dev/hda2 count={PATTERN_SECTORS} | sum", sum_line(part2) + "\r\n")
                + command(f"dd if=/dev/hda skip={P2_START + 1} count=2 | sum", sum_line(part2[SECTOR:3 * SECTOR]) + "\r\n")
                ) is not None


def check_mount(args, hda):
    """The mount check (this file's header)."""
    return boot(args, hda, ["--expect", "$ "]
                + command("mount /dev/hda1 /mnt pfs", "pfs\r\n")
                + command("cat /mnt/hello.txt /mnt/docs/notes.txt",
                          "\r\nHello from the hard disk.\r\nA note in a directory of the hard disk.\r\n")
                + command("sum /mnt/big.bin", sum_line(pattern(BIG_SIZE, 5), "/mnt/big.bin") + "\r\n")
                + command("mount", "/dev/hda1 /mnt pfs rw 0 0\r\n")
                + command("stat /mnt/hello.txt", "Device: 3,1 ")
                + command("mount /dev/hda2 /etc pfs", "mount: /dev/hda2 on /etc: Invalid argument")
                + command("mount /dev/hda /etc pfs", "mount: /dev/hda on /etc: Device or resource busy")
                + command("umount /mnt", "umount /mnt\r\n")
                + command("cat /mnt/hello.txt", "No such file or directory")
                ) is not None


def check_write(args, hda):
    """The write check (this file's header): the guest writes into a scratch copy, the host reads it."""
    before = pathlib.Path(hda).read_bytes()
    sum_bin = (pathlib.Path(args.image).parent / "bin" / "sum").read_bytes()
    out = boot(args, hda, ["--expect", "$ "]
               + command("dd if=/dev/hda2 skip=1 count=1 | sum", sum_line(pattern(PATTERN_SECTORS * SECTOR, 9)
                                                                          [SECTOR:2 * SECTOR]) + "\r\n")
               + command(f"echo {WRITTEN.decode()} | dd of=/dev/hda2 seek=1", "0+1 records out\r\n")
               + command("dd if=/dev/hda2 skip=1 count=1 | head -n 1", f"\r\n{WRITTEN.decode()}")
               + command("dd if=/bin/sum of=/dev/hda2 seek=8", "records out\r\n")
               + command(f"echo x | dd of=/dev/hda2 seek={P2_SECTORS}", "dd: /dev/hda2: No space left on device"),
               write=True)
    if out is None:
        return False
    after = pathlib.Path(hda).read_bytes()
    problems = []
    second = (P2_START + 1) * SECTOR
    sector = after[second:second + SECTOR]
    end = sector.find(b"\n", len(WRITTEN)) + 1         # echo's line: the word, and the line's end
    if not sector.startswith(WRITTEN) or end <= 0:
        problems.append(f"partition 2's sector 1 starts {sector[:32]!r}, not with {WRITTEN!r}")
    elif sector[end:] != before[second + end:second + SECTOR]:
        problems.append("the rest of partition 2's sector 1 was not kept (read, change, write)")
    at = (P2_START + 8) * SECTOR
    if after[at:at + len(sum_bin)] != sum_bin:
        problems.append("/bin/sum's bytes are not in partition 2 from its sector 8")
    changed_from = second
    changed_to = at + len(sum_bin)
    if after[:changed_from] != before[:changed_from] or after[second + SECTOR:at] != before[second + SECTOR:at] \
            or after[changed_to:] != before[changed_to:]:
        problems.append("bytes outside what was written changed")
    for problem in problems:
        print("FAIL: " + problem)
    return not problems


def check_pfs_write(args, hda):
    """The pfs_write check (this file's header)."""
    wm = (pathlib.Path(args.image).parent / "bin" / "wm").read_bytes()
    raw_super = "dd if=/dev/hda1 skip=2 count=1 | sum"      # the superblock's first sector (pfs block 1)
    out = boot(args, hda, ["--expect", "$ "]
               + command(raw_super, "\r\n")
               + command("mount /dev/hda1 /mnt pfs", "pfs\r\n")
               + command("mount", "/dev/hda1 /mnt pfs rw 0 0\r\n")
               + command("mkdir /mnt/new", "\r\n")
               + command("cp /mnt/big.bin /mnt/new/big.copy", "\r\n")
               + command("cp /bin/wm /mnt/new/wm", "\r\n")
               + command("echo written on the hard disk > /mnt/new/note.txt", "\r\n")
               + command("rm /mnt/hello.txt", "\r\n")
               + command("umount /mnt", "umount /mnt\r\n")
               + command(raw_super, "\r\n"),
               write=True)
    if out is None:
        return False
    problems = []
    run = subprocess.run([sys.executable, str(ROOT / "tools/fsck_pfs.py"), str(hda)], capture_output=True, text=True)
    print(run.stdout.strip())
    if run.returncode != 0 or ": clean," not in run.stdout:
        problems.append(f"fsck_pfs after umount: exit {run.returncode}")
    want = {"/new/big.copy": pattern(BIG_SIZE, 5), "/new/wm": wm, "/new/note.txt": b"written on the hard disk\r\n",
            "/docs/notes.txt": b"A note in a directory of the hard disk.\n"}
    for path, data in want.items():
        got = subprocess.run([sys.executable, str(ROOT / "tools/pfs_ls.py"), str(hda), "cat", path],
                             capture_output=True).stdout
        if got != data:
            problems.append(f"{path}: {len(got)} bytes read back, not the {len(data)} written")
    if subprocess.run([sys.executable, str(ROOT / "tools/pfs_ls.py"), str(hda), "stat", "/hello.txt"],
                      capture_output=True).returncode == 0:
        problems.append("/hello.txt was not removed")
    image = pathlib.Path(hda).read_bytes()
    at = (P1_START + 2) * SECTOR
    sums = re.findall(r"(\d{5}) +1\r?\n", out)
    if len(sums) != 2 or sums[1] != f"{bsd_sum(image[at:at + SECTOR]):05d}":
        problems.append(f"the superblock read through /dev/hda1 after umount is not the disk's: {sums}")
    for problem in problems:
        print("FAIL: " + problem)
    return not problems


def check_errors(args, hda):
    """The errors check (this file's header)."""
    return boot(args, hda, ["--expect", "$ "]
                + command("cat /dev/hda3", "cat: /dev/hda3: No such device or address")
                + command("blockdev --getsz /dev/hda4", "blockdev: /dev/hda4: No such device or address")
                + command("echo x | dd of=/dev/fd0", "dd: /dev/fd0: Read-only file system")
                ) is not None


def check_none(args):
    """The none check (this file's header)."""
    return boot(args, None, ["--expect", "kbit/s\r\nmemory ", "--expect", "$ "]
                + command("cat /dev/hda", "cat: /dev/hda: No such device or address")
                ) is not None


def main():
    """The check named on the command line."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("check", choices=("read", "mount", "write", "pfs_write", "errors", "none"))
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    args = parser.parse_args()
    if args.check == "none":
        return 0 if check_none(args) else 1
    with tempfile.TemporaryDirectory() as tmp:
        hda = pathlib.Path(tmp) / "hda.img"
        mbr = make_image(hda, pathlib.Path(tmp) / "tree")
        checks = {"read": lambda: check_read(args, hda, mbr), "mount": lambda: check_mount(args, hda),
                  "write": lambda: check_write(args, hda), "pfs_write": lambda: check_pfs_write(args, hda),
                  "errors": lambda: check_errors(args, hda)}
        return 0 if checks[args.check]() else 1


if __name__ == "__main__":
    sys.exit(main())
