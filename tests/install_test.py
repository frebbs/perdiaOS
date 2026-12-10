#!/usr/bin/env python3
"""tests/install_test.py: perdiaOS installed on a blank hard disk and started from it; fdisk, mkfs and fsck on the machine.

Job: the tests of step 11e (docs/INSTALL.md; user/bin/install.c, fdisk.c, mkfs.c, fsck.c and user/libpfs/), each run
with tests/boot_test.py and a hard disk image on QEMU's first ATA channel, the PS/2's geometry (900 x 15 x 17):
  run     a blank disk (all zeros, sparse); the floppy booted with the applications disk in drive B:; "install -y" must
          end with "perdiaOS is installed" and status 0. The host then checks the disk: tools/fsck_pfs.py says
          "clean"; /boot/kernel is the kernel built, /bin/sh the shell, /apps/bin/snake the applications disk's
          (tools/pfs_ls.py). The disk is then started (no floppy in A:, -boot c): the prompt comes; /bin is listed;
          / is /dev/hda1, read-write, and the applications disk, still in drive B:, is not mounted over /apps,
          which has the applications already (/etc/rc's "ifmissing /apps/bin"); a file
          written survives a restart (written, "reboot", read again), and the host reads it after.
  fsck    a pfs disk made on the host and damaged there in five ways (a link count, a block held by two files, a
          file in no directory, a directory that does not start with "." and "..", a bitmap bit); /bin/fsck finds
          problems and leaves them (status 4), "fsck -y" fixes them all (status 1), a third run says "clean"
          (status 0), and the host's fsck_pfs.py agrees
  ask     fdisk and mkfs do not erase a disk when standard input is not a terminal and -y is not given (status 1),
          "fdisk -i -y" and "mkfs -y" make a disk fsck finds clean, fdisk lists the partition, and a mounted volume is
          not made or repaired over
The other arguments (--qemu, --image, --apps, --kernel, --bin) say where the built files are.

Usage: install_test.py run|fsck|ask --qemu qemu-system-i386 --image build/perdia.img --apps build/perdia_apps.img
                                    --kernel build/kernel_gfx.bin --bin build/bin
"""

import argparse
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "tools"))
import pfs  # noqa: E402

GEOMETRY = (900, 15, 17)
TOTAL = GEOMETRY[0] * GEOMETRY[1] * GEOMETRY[2]
INSTALL_TIMEOUT = 300                   # seconds: the install writes about 1 MB of metadata and copies the floppies
KEPT = "kept across a restart"
TIME = 1764491400


def command(text, expect):
    """The steps that type a command and wait for EXPECT and the next prompt."""
    return ["--send", text + "\r", "--expect", expect, "--expect", "$ "]


def status(text, value):
    """The steps of a command whose exit status must be VALUE."""
    return ["--send", text + "\r", "--expect", "$ "] + command("echo $?", f"\r\n{value}\r\n")


def boot(args, hda, steps, floppy=True, floppy_b=None, write=True, timeout=120, reboot=False):
    """Run boot_test.py; its COM1 output, or None when it failed (its output printed)."""
    cmd = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--timeout", str(timeout), "--hda", str(hda)]
    cmd += ["--image", args.image] if floppy else ["--boot-hd"]
    cmd += ["--floppy-b", floppy_b] if floppy_b else []
    cmd += ["--hda-write"] if write else []
    cmd += ["--allow-reboot"] if reboot else []
    run = subprocess.run(cmd + steps, capture_output=True, text=True)
    if run.returncode != 0:
        print(run.stdout + run.stderr)
        return None
    return run.stdout


def host(*argv):
    """A host tool of tools/: (exit status, its output as bytes)."""
    run = subprocess.run([sys.executable, str(ROOT / "tools" / argv[0])] + [str(a) for a in argv[1:]],
                         capture_output=True)
    return run.returncode, run.stdout


def fsck_host(hda):
    """tools/fsck_pfs.py on the disk: (exit status, its text)."""
    code, out = host("fsck_pfs.py", hda)
    return code, out.decode("latin-1").strip()


def blank(path):
    with open(path, "wb") as f:
        f.truncate(TOTAL * pfs.SECTOR)


def check_run(args, tmp):
    """The run check (this file's header)."""
    hda = tmp / "hda.img"
    blank(hda)
    if boot(args, hda, ["--expect", "$ "] + command("install -y", "perdiaOS is installed")
            + command("echo $?", "\r\n0\r\n"), floppy_b=args.apps, timeout=INSTALL_TIMEOUT) is None:
        return ["install -y did not finish"]
    problems = []
    code, text = fsck_host(hda)
    print(text)
    if code != 0 or ": clean," not in text:
        problems.append(f"fsck_pfs after the install: exit {code}")
    bin_dir = pathlib.Path(args.bin)
    for path, want in (("/boot/kernel", pathlib.Path(args.kernel).read_bytes()), ("/bin/sh", (bin_dir / "sh").read_bytes()),
                       ("/boot/pfsboot.bin", None), ("/etc/rc", None), ("/apps/bin/snake", None)):
        code, got = host("pfs_ls.py", hda, "cat", path)
        if code != 0 or (want is not None and got != want):
            problems.append(f"{path}: not on the disk as it should be ({len(got)} bytes)")
    if problems:
        return problems
    out = boot(args, hda, ["--expect", "boot drive 80h", "--expect", "$ "]
               + command("ls /bin", "install")
               + command("mount", "/dev/hda1 / pfs rw 0 0") + ["--no-expect", "/dev/fd1"]
               + command("ls /apps/bin", "snake")
               + command(f"echo {KEPT} > /keep.txt", "\r\n")
               + ["--send", "reboot\r", "--expect", "boot drive 80h", "--expect", "$ "]
               + command("cat /keep.txt", KEPT), floppy=False, floppy_b=args.apps, reboot=True)
    if out is None:
        return ["the installed disk did not start, or did not keep its file"]
    code, got = host("pfs_ls.py", hda, "cat", "/keep.txt")
    if not got.startswith(KEPT.encode()):
        problems.append(f"/keep.txt read by the host: {got!r}")
    return problems


def make_damaged(hda, tree):
    """A pfs disk of a small tree, damaged on the host in the five ways of this file's header."""
    for rel, data in (("a.txt", b"first file\n" * 200), ("b.txt", b"second file\n" * 100), ("c.txt", b"lost\n"),
                      ("d/e.txt", b"in a directory\n"), ("d/f.txt", b"another\n")):
        (tree / rel).parent.mkdir(parents=True, exist_ok=True)
        (tree / rel).write_bytes(data)
    subprocess.run([sys.executable, str(ROOT / "tools/mkpfs.py"), "--out", str(hda), "--tree", str(tree), "--time",
                    str(TIME)], check=True, capture_output=True)
    with pfs.Image(str(hda), writable=True) as image:
        root = image.read_inode(pfs.ROOT_INO)
        a, b, d = (image.find(root, name) for name in ("a.txt", "b.txt", "d"))
        inode = image.read_inode(a)                     # a link count of 3 for a file one entry names
        inode.links = 3
        image.write_inode(a, inode)
        held = image.read_inode(b)                      # b's first block is a's too
        image.free_block(held.ptrs[0])
        held.ptrs[0] = inode.ptrs[0]
        image.write_inode(b, held)
        image.remove_entry(pfs.ROOT_INO, "c.txt")       # c.txt in no directory
        block = image.bmap(image.read_inode(d), 0)      # d's first entry is no longer "."
        data = bytearray(image.read_block(block))
        data[6] = ord("x")
        image.write_block(block, bytes(data))
        image.free_block(image.sb.first_data_block)     # the root's block marked free in the bitmap
        image.flush()


def check_fsck(args, tmp):
    """The fsck check (this file's header)."""
    hda = tmp / "hda.img"
    tree = tmp / "tree"
    make_damaged(hda, tree)
    code, text = fsck_host(hda)
    print("before, on the host:\n" + text)
    out = boot(args, hda, ["--expect", "$ "]
               + status("fsck /dev/hda1", 4)
               + status("fsck -y /dev/hda1", 1)
               + command("fsck /dev/hda1", "fsck: /dev/hda1: clean, ")
               + command("echo $?", "\r\n0\r\n")
               + command("mount /dev/hda1 /mnt pfs", "\r\n")
               + command("cat /mnt/a.txt /mnt/lost+found/*", "first file")
               + command("umount /mnt", "\r\n"), timeout=60)
    if out is None:
        return ["fsck did not find, fix and then pass the damaged disk"]
    problems = []
    for want in ("is held by an earlier inode too", "link count 3, should be 1", "in no directory",
                 "does not start with '.' and '..'", "in the block bitmap", ": fixed"):
        if want not in out:
            problems.append(f"fsck did not say {want!r}")
    code, text = fsck_host(hda)
    print("after, on the host:\n" + text)
    if code != 0 or ": clean," not in text:
        problems.append(f"fsck_pfs after fsck -y: exit {code}")
    return problems


def check_ask(args, tmp):
    """The ask check (this file's header)."""
    hda = tmp / "hda.img"
    blank(hda)
    out = boot(args, hda, ["--expect", "$ "]
               + command("echo y | fdisk -i /dev/hda", "no: standard input is not a terminal")
               + command("echo $?", "\r\n1\r\n")
               + command("fdisk", "no partition table")
               + status("fdisk -i -y", 0)
               + command("fdisk /dev/hda", "/dev/hda1    *   7Fh         17     229483    112")
               + command("echo y | mkfs /dev/hda1", "no: standard input is not a terminal")
               + command("echo $?", "\r\n1\r\n")
               + command("mkfs -y /dev/hda1", "mkfs: /dev/hda1: 114741 blocks of 1024 bytes, 14352 inodes, data from "
                                              "block 946")
               + status("fsck /dev/hda1", 0)
               + command("mount /dev/hda1 /mnt pfs", "\r\n")
               + command("fsck -y /dev/hda1", "fsck: /dev/hda1 is mounted read-write: unmount it first")
               + command("mkfs -y /dev/hda1", "mkfs: /dev/hda1 is mounted: unmount it first")
               + command("install -y", "is mounted")
               + command("umount /mnt", "\r\n"), write=False, timeout=60)
    return [] if out is not None else ["fdisk, mkfs or fsck did not answer as they should"]


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("check", choices=("run", "fsck", "ask"))
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--apps", required=True)
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--bin", required=True)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        problems = {"run": check_run, "fsck": check_fsck, "ask": check_ask}[args.check](args, pathlib.Path(tmp))
    for problem in problems:
        print("FAIL: " + problem)
    if not problems:
        print(f"install_test: {args.check}: ok")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
