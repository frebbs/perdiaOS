#!/usr/bin/env python3
"""tests/pfs_write_test.py: pfs written by the kernel, checked on the host: the files, the order of writes, crashes.

Job: the checks of step 11c (kernel/storage/pfs_ops.inc and the files beside it; docs/PFS.md). Each boots the system
in QEMU with a copy of the pfs test floppy (tests/pfs_floppy.py) in drive B:, writable (boot_test.py's
--floppy-b-writes), has the shell change it, and then reads the copy on the host with tools/fsck_pfs.py and
tools/pfs_ls.py:
  sizes    files of each size class written and read back: a few bytes (a direct block), 9 KB (the indirect block),
           35 KB (/bin/wm), 300 000 bytes (the double indirect block); a directory grown past one block; mkdir, rmdir,
           mv, rm, ln, ln -s, chmod, touch, a file emptied by ">" (its double indirect blocks freed). After umount fsck
           must say "clean", every file must read back as written, the superblock must be clean and its copy (the
           volume's last block) equal to it. With --memory 1 the cache has 32 buffers: writing 300 KB through it makes
           it write dirty blocks back to make room.
  order    the ORDER OF WRITES (docs/PFS.md, rules 1, 2, 4, 5 and 6): QEMU is stopped right after one change, before
           the timer's write-back, so the disk holds the writes made at once and none of the lazy ones. fsck must find
           only what it repairs without guessing (fsck_problems: ALLOWED), and the trace the order leaves: a new file
           or directory whose inode is there and whose entry is not yet ("in no directory"); a hard link whose count
           went up first; a name removed whose inode is still counted; a rename done whole.
  crash    QEMU killed at random moments (a fixed seed) while the shell makes, copies, renames and removes files:
           every time, fsck finds only ALLOWED problems, "fsck --repair" fixes them all, and a second fsck says clean.
  timer    a file written and then 8 seconds of nothing: the timer's write-back (kernel/storage/gate.inc) has put
           it on the disk though nothing called sync, and QEMU is killed with the volume still mounted.
  reboot   reboot with the volume mounted: what was written is on the disk, which is marked clean with its copy
           written, as umount leaves it (sys_reboot syncs first). The check ends at the kernel's banner after the reboot,
           before /etc/rc mounts the volume again on /apps.
  unclean  a volume whose superblock is not marked clean is mounted read-only, with the console's message; writes
           give EROFS ("Read-only file system") and the image is not changed by a byte.
Each fails when the code it guards is broken: sizes and timer when the floppy driver does not write or a block is
lost; order when an ordered write is made lazily (the orphan inode is then missing, or an entry names a free inode).

Usage: pfs_write_test.py CHECK --qemu qemu-system-i386 --image build/perdia.img --floppy build/pfs_floppy.img
       [--memory MB]
"""

import argparse
import os
import pathlib
import random
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import time

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT / "tools"))
import pfs  # noqa: E402

FSCK = ROOT / "tools/fsck_pfs.py"
PFS_LS = ROOT / "tools/pfs_ls.py"
BLOCK = 1024
STATE_AT = BLOCK + 6                    # the superblock's state word (block 1 of a whole-device volume)
# /etc/rc has mounted the disk in B: on /apps (the applications disk's place): unmount it, and mount it on /mnt.
MOUNT = ["--expect", "$ ", "--send", "umount /apps\\r", "--expect", "umount /apps\r\n$ ",
         "--send", "mount /dev/fd1 /mnt pfs\\r", "--expect", "pfs\r\n$ "]
# What fsck may find after a crash: what docs/PFS.md's order of writes leaves, all repaired without guessing.
ALLOWED = [re.compile(p) for p in (
    r"link count \d+, should be \d+",
    r"(block|inode) \d+: .* in the (block|inode) bitmap",
    r"\.\.\. and \d+ more (block|inode) bitmap bits wrong",
    r"superblock: \d+ free (blocks|inodes), counted \d+",
    r"deleted \(link count 0\) but not freed",
    r"in no directory",
    r"'\.\.' is inode \d+, should be \d+",  # a directory in no directory, put in /lost+found: its ".." follows
    r"past its size",
    r"holds \d+ blocks, its count says \d+",
)]
CRASH_RUNS = 6
CRASH_SEED = 11
CRASH_STEPS = 24                        # command lines in a crash run's sequence (a few seconds of work)
WRITE_BACK_WAIT = 8                     # seconds: more than the timer's 5 and the disk's idle half second
ECHO_END = b"\r\n"                     # the shell's echo ends its line as a terminal's (user/sh/builtins.inc)


def boot(args, image, steps, memory=None, timeout=60, extra=()):
    """Boot with IMAGE in B: (written through) and the steps; the COM1 output, or None (printed) when it failed."""
    command = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--image", args.image,
               "--floppy-b", str(image), "--floppy-b-writes", "--timeout", str(timeout),
               "--memory", str(memory or args.memory)] + list(extra) + steps
    run = subprocess.run(command, capture_output=True, text=True)
    if run.returncode != 0:
        print(run.stdout + run.stderr)
        return None
    return run.stdout


def lines(commands, prompt="\r\n$ "):
    """boot_test.py steps that type each command and wait for the prompt after it."""
    steps = []
    for command in commands:
        steps += ["--send", command + "\\r", "--expect", prompt]
    return steps


def fsck(image, repair=False):
    """tools/fsck_pfs.py on a whole-device image: (exit status, output)."""
    run = subprocess.run([sys.executable, str(FSCK), str(image), "--partition", "0"] + (["--repair"] if repair else []),
                         capture_output=True, text=True)
    return run.returncode, run.stdout + run.stderr


def fsck_problems(output):
    """The problems an fsck run named (its lines that are not the summary or the state's note)."""
    return [line for line in output.splitlines()
            if line and not line.startswith("fsck_pfs:") and not line.startswith("superblock: not cleanly")]


def disallowed(problems):
    """The problems that a crash must never leave (not in ALLOWED)."""
    return [p for p in problems if not any(a.search(p) for a in ALLOWED)]


def cat(image, path):
    """A file's bytes in an image (tools/pfs_ls.py cat), or None when it is not there."""
    run = subprocess.run([sys.executable, str(PFS_LS), str(image), "--partition", "0", "cat", path],
                         capture_output=True)
    return run.stdout if run.returncode == 0 else None


def check_sizes(args, tmp):
    """The sizes check (this file's header)."""
    image = tmp / "sizes.img"
    shutil.copy(args.floppy, image)
    names = [f"a-file-with-a-name-of-some-length-{n:02d}" for n in range(40)]
    out = boot(args, image, MOUNT + lines([
        "mkdir /mnt/w /mnt/w/sub /mnt/gone",
        "echo small > /mnt/w/small.txt",
        "cp /mnt/big.txt /mnt/w/indirect.txt",
        "cp /bin/wm /mnt/w/wm",
        "cp /mnt/sparse.bin /mnt/w/double.bin",
        "cp /mnt/sparse.bin /mnt/w/shrink.bin",
        "echo short > /mnt/w/shrink.bin",
        "cp /mnt/hello.txt /mnt/w/sub/hello.txt",
        "mv /mnt/w/sub/hello.txt /mnt/w/moved.txt",
        "ln /mnt/w/moved.txt /mnt/w/hard",
        "ln -s ../hello.txt /mnt/w/soft",
        "chmod 600 /mnt/w/indirect.txt",
        "touch /mnt/w/empty",
        "rmdir /mnt/gone",
        "rm /mnt/big.txt",
    ] + [f"echo {n} > /mnt/w/sub/{n}" for n in names] + [
        "rm /mnt/w/sub/" + names[0],
        "ls /mnt/w/sub",
        "rmdir /mnt/w/sub",
        "umount /mnt",
    ]), timeout=120)
    if out is None:
        return 1
    problems = []
    if "rmdir: /mnt/w/sub: Directory not empty" not in out:
        problems.append("rmdir of a directory with names in it did not fail")
    status, report = fsck(image)
    print(report.strip())
    if status != 0 or ": clean," not in report:
        problems.append(f"fsck after umount: exit {status}, not clean")
    original = args.floppy
    want = {
        "/w/small.txt": b"small" + ECHO_END,
        "/w/indirect.txt": cat(original, "/big.txt"),
        "/w/wm": (pathlib.Path(args.image).parent / "bin/wm").read_bytes(),
        "/w/double.bin": cat(original, "/sparse.bin"),
        "/w/shrink.bin": b"short" + ECHO_END,
        "/w/moved.txt": cat(original, "/hello.txt"),
        "/w/hard": cat(original, "/hello.txt"),
        "/w/soft": cat(original, "/hello.txt"),
        "/w/empty": b"",
        "/hello.txt": cat(original, "/hello.txt"),
    }
    want.update({f"/w/sub/{n}": n.encode() + ECHO_END for n in names[1:]})
    for path, data in want.items():
        got = cat(image, path)
        if got != data:
            problems.append(f"{path}: {len(got) if got is not None else 'no'} bytes, not the {len(data)} written")
    for gone in ("/big.txt", "/gone", "/w/sub/" + names[0], "/w/sub/hello.txt"):
        if cat(image, gone) is not None or subprocess.run(
                [sys.executable, str(PFS_LS), str(image), "--partition", "0", "stat", gone],
                capture_output=True).returncode == 0:
            problems.append(f"{gone} is still there")
    with pfs.Image(str(image), partition=0) as volume:
        hard = volume.read_inode(volume.lookup("/w/hard"))
        moved = volume.lookup("/w/moved.txt")
        if volume.lookup("/w/hard") != moved or hard.links != 2:
            problems.append("the hard link is not the same inode with 2 links")
        if volume.read_inode(volume.lookup("/w/indirect.txt")).mode & 0o7777 != 0o600:
            problems.append("chmod 600 was not kept")
        shrink = volume.read_inode(volume.lookup("/w/shrink.bin"))
        if shrink.blocks != 1:
            problems.append(f"the file emptied by '>' holds {shrink.blocks} blocks, not 1")
        if volume.read_inode(volume.lookup("/w/sub")).size < 2 * BLOCK:
            problems.append("/w/sub did not grow past one block")
        if not volume.sb.state & pfs.STATE_CLEAN:
            problems.append("the superblock is not marked clean after umount")
        raw = image.read_bytes()
        backup = volume.sb.backup_block
        if not backup or raw[backup * BLOCK:(backup + 1) * BLOCK] != raw[BLOCK:2 * BLOCK]:
            problems.append("the superblock's copy is not the superblock")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


ORDER_CASES = [
    # (name, the commands after the mount, what fsck must name: a trace of the order of writes)
    ("create", ["echo new > /mnt/new.txt"], r"inode \d+: a regular file of \d+ bytes in no directory"),
    ("mkdir", ["mkdir /mnt/newdir"], r"inode \d+: a directory of 1024 bytes in no directory"),
    ("link", ["ln /mnt/big.txt /mnt/big-again"], r"big\.txt\)?: link count 2, should be 1"),
    ("unlink", ["rm /mnt/docs/hello-again.txt"], r"hello\.txt\)?: link count 2, should be 1"),
    ("rename", ["mv /mnt/hello.txt /mnt/docs/moved.txt"], None),
]


def check_order(args, tmp):
    """The order check (this file's header)."""
    problems = []
    for name, commands, trace in ORDER_CASES:
        image = tmp / f"order-{name}.img"
        shutil.copy(args.floppy, image)
        if boot(args, image, MOUNT + lines(commands)) is None:
            return 1
        status, report = fsck(image)
        found = fsck_problems(report)
        print(f"{name}: fsck exit {status}: " + "; ".join(found))
        bad = disallowed(found)
        if bad:
            problems.append(f"{name}: fsck found what the order of writes must not leave: {bad}")
        if trace and not any(re.search(trace, line) for line in found):
            problems.append(f"{name}: fsck did not find /{trace}/: the ordered write did not reach the disk first")
        if name == "rename" and (cat(image, "/docs/moved.txt") is None or cat(image, "/hello.txt") is not None):
            problems.append("rename: the disk does not show the new name alone")
        if image.read_bytes()[STATE_AT] & pfs.STATE_CLEAN:
            problems.append(f"{name}: the volume was marked clean while mounted")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def crash_commands(rng):
    """A crash run's command lines: files made, copied, renamed, linked and removed in a scratch directory."""
    commands = ["mkdir /mnt/c"]
    made = []
    for n in range(CRASH_STEPS):
        pick = rng.randrange(6)
        if pick == 0 or not made:
            name = f"/mnt/c/f{n}"
            commands.append(f"echo line {n} > {name}")
            made.append(name)
        elif pick == 1:
            commands.append(f"cp /mnt/big.txt /mnt/c/copy{n}")
            made.append(f"/mnt/c/copy{n}")
        elif pick == 2:
            old = made.pop(rng.randrange(len(made)))
            commands.append(f"mv {old} /mnt/c/moved{n}")
            made.append(f"/mnt/c/moved{n}")
        elif pick == 3:
            commands.append(f"ln {rng.choice(made)} /mnt/c/link{n}")
            made.append(f"/mnt/c/link{n}")
        elif pick == 4:
            commands.append(f"rm {made.pop(rng.randrange(len(made)))}")
        else:
            commands.append(f"mkdir /mnt/c/d{n}")
    return commands


def check_crash(args, tmp):
    """The crash check (this file's header)."""
    rng = random.Random(CRASH_SEED)
    problems = []
    for run in range(CRASH_RUNS):
        image = tmp / f"crash-{run}.img"
        shutil.copy(args.floppy, image)
        steps = MOUNT + lines(crash_commands(rng))
        command = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--image", args.image,
                   "--floppy-b", str(image), "--floppy-b-writes", "--timeout", "60",
                   "--memory", str(args.memory)] + steps
        delay = rng.uniform(1.5, 5.0)
        child = subprocess.Popen(command, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                 start_new_session=True)
        try:
            child.wait(timeout=delay)
        except subprocess.TimeoutExpired:
            os.killpg(child.pid, signal.SIGKILL)       # boot_test.py and its QEMU: the power cut
            child.wait()
        time.sleep(0.1)
        status, report = fsck(image)
        found = fsck_problems(report)
        state = "unclean" if image.read_bytes()[STATE_AT] & pfs.STATE_CLEAN == 0 else "clean"
        print(f"run {run}: killed after {delay:.1f} s, {state}, fsck exit {status}, {len(found)} problems")
        bad = disallowed(found)
        if bad:
            problems.append(f"run {run}: fsck found what a crash must not leave: {bad}")
            print(report)
            continue
        status, report = fsck(image, repair=True)
        if status > 1:
            problems.append(f"run {run}: fsck --repair left problems (exit {status})\n{report}")
            continue
        status, report = fsck(image)
        if status != 0:
            problems.append(f"run {run}: not clean after the repair (exit {status})\n{report}")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def check_timer(args, tmp):
    """The timer check (this file's header)."""
    image = tmp / "timer.img"
    shutil.copy(args.floppy, image)
    if boot(args, image, MOUNT + lines(["mkdir /mnt/t", "echo kept by the timer > /mnt/t/kept.txt",
                                        f"sleep {WRITE_BACK_WAIT}"])) is None:
        return 1
    problems = []
    got = cat(image, "/t/kept.txt")
    if got != b"kept by the timer" + ECHO_END:
        problems.append(f"the file written {WRITE_BACK_WAIT} s before the crash reads {got!r}")
    status, report = fsck(image)
    found = fsck_problems(report)
    print(f"fsck exit {status}: " + "; ".join(found))
    if found:
        problems.append(f"after the write-back fsck still finds {found}")
    if image.read_bytes()[STATE_AT] & pfs.STATE_CLEAN:
        problems.append("the volume is marked clean while it was mounted")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def check_reboot(args, tmp):
    """The reboot check (this file's header)."""
    image = tmp / "reboot.img"
    shutil.copy(args.floppy, image)
    if boot(args, image, MOUNT + lines(["echo kept at reboot > /mnt/r.txt"]) + [
            "--send", "reboot\\r", "--expect", "kernel loaded", "--expect", "fpu: present"],
            extra=["--allow-reboot"]) is None:
        return 1
    problems = []
    if cat(image, "/r.txt") != b"kept at reboot" + ECHO_END:
        problems.append("the file written before reboot is not on the disk")
    status, report = fsck(image)
    print(report.strip())
    if status != 0 or ": clean," not in report:
        problems.append(f"fsck after reboot: exit {status}")
    raw = image.read_bytes()
    if not raw[STATE_AT] & pfs.STATE_CLEAN:
        problems.append("reboot did not mark the volume clean")
    with pfs.Image(str(image), partition=0) as volume:
        backup = volume.sb.backup_block
    if raw[backup * BLOCK:(backup + 1) * BLOCK] != raw[BLOCK:2 * BLOCK]:
        problems.append("reboot did not write the superblock's copy")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def check_unclean(args, tmp):
    """The unclean check (this file's header)."""
    image = tmp / "unclean.img"
    data = bytearray(pathlib.Path(args.floppy).read_bytes())
    data[STATE_AT] &= ~pfs.STATE_CLEAN & 0xFF
    image.write_bytes(data)
    out = boot(args, image, [
        "--expect", "$ ", "--send", "umount /apps\\r", "--expect", "umount /apps\r\n$ ",
        "--send", "mount /dev/fd1 /mnt pfs\\r",
        "--expect", "not cleanly unmounted: mounted read-only; run fsck",
        "--expect", "$ ", "--send", "mount\\r", "--expect", "/dev/fd1 /mnt pfs ro 0 0",
        "--expect", "$ ", "--send", "echo x > /mnt/x.txt\\r", "--expect", "Read-only file system",
        "--expect", "$ ", "--send", "mkdir /mnt/d\\r", "--expect", "mkdir: /mnt/d: Read-only file system",
        "--expect", "$ ", "--send", "rm /mnt/hello.txt\\r", "--expect", "rm: /mnt/hello.txt: Read-only file system",
        "--expect", "$ ", "--send", "cat /mnt/hello.txt\\r", "--expect", "Hello from the perdia file system.",
        "--expect", "$ ", "--send", "umount /mnt\\r", "--expect", "umount /mnt\r\n$ "])
    if out is None:
        return 1
    if image.read_bytes() != bytes(data):
        print("FAIL: the volume mounted read-only was written")
        return 1
    return 0


CHECKS = {"sizes": check_sizes, "order": check_order, "crash": check_crash, "timer": check_timer,
          "reboot": check_reboot, "unclean": check_unclean}


def main():
    """The check named on the command line."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("check", choices=sorted(CHECKS))
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--floppy", required=True, help="the pfs test floppy (tests/pfs_floppy.py)")
    parser.add_argument("--memory", type=int, default=2)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        return CHECKS[args.check](args, pathlib.Path(tmp))


if __name__ == "__main__":
    sys.exit(main())
