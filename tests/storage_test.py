#!/usr/bin/env python3
"""tests/storage_test.py: the block cache and the floppy's track reads, measured by their counts.

Job: two checks of the storage segment (kernel/storage/; docs/STORAGE.md), each a boot_test.py run whose COM1
output is then read for /bin/blkstat's counts ("disk:    N reads, M sectors, 0 writes"):
  counts  a program read twice reads the disk only the first time: blkstat, wc /bin/wm, blkstat, wc /bin/wm,
          blkstat. The first wc must add reads and at least the file's sectors; the second must add no read at all,
          only hits.
  track   a whole disk read through the cache, a cylinder at a time, gives the same bytes as the image: sum /dev/fd0
          (/bin/sum, BSD's checksum) must print what the host computes from the image file, and the reads it took
          must be about one a cylinder (at most TRACK_READS_MAX for the 80 cylinders, with at least
          TRACK_SECTORS_MIN sectors a read on average): sector by sector it would be 1440 reads.
  speed   reading a file whose blocks are in the cache is fast (fix/read-speed; docs/STORAGE.md, "Reading from the
          cache"): /bin/readtest (a test program: a file opened and read through 512 bytes a read, four times) is
          timed by /bin/time with QEMU counting instructions (-icount shift=8,sleep=off: 256 ns of the machine's time
          an instruction, the same count every run), once the file is in the cache. /bin/wm (35 KB) must take less
          than READ_MS_MAX and /etc/wm.conf (6 KB in a directory of many entries, so the opens count) less than
          OPEN_MS_MAX; readtest's byte counts must be the host's, and a search that goes round a directory (a file
          before the one last found, a name that is not there) must still find it, or say so.
The other arguments (--qemu, --image) go to boot_test.py; speed needs the test image (build/perdia_tests.img).

Usage: storage_test.py counts|track|speed --qemu qemu-system-i386 --image build/perdia.img
"""

import argparse
import pathlib
import re
import subprocess
import sys

HERE = pathlib.Path(__file__).resolve().parent
DISK = re.compile(r"lookups: (\d+) hits, (\d+) misses\r?\ndisk: +(\d+) reads, (\d+) sectors")
SUM = re.compile(r"(\d{5}) +(\d+) /dev/fd0")
SECTOR = 512
TRACK_READS_MAX = 90                    # 80 cylinders, and a few more for blocks the cache let go meanwhile
TRACK_SECTORS_MIN = 9                   # a 720 KB disk's cylinder is 18 sectors; one sector a read would be 1
# readtest's times at -icount shift=8 (2026-12-10): /bin/wm 194.3 ms before fix/read-speed and 92.3 after,
# /etc/wm.conf 56.2 and 26.8. Each bound sits between the two, about 1.4 times the time after: what other kernel work
# costs a program (its start, its calls) moves them a little; a read path that copies every byte twice, or a search
# that starts each open at the directory's first entry, does not fit under them.
READ_MS_MAX = 130
OPEN_MS_MAX = 38
ICOUNT = ["--qemu-arg=-icount", "--qemu-arg=shift=8,sleep=off"]
REAL = re.compile(r"real (\d+\.\d+) ms")
READTEST = re.compile(r"readtest: (\d+) bytes")


def bsd_sum(data):
    """BSD's 16-bit checksum (GNU's sum -r): for each byte, rotate right by one bit and add the byte."""
    s = 0
    for byte in data:
        s = ((s >> 1) | (s << 15)) & 0xFFFF
        s = (s + byte) & 0xFFFF
    return s


def boot(args, steps, extra=()):
    """Run boot_test.py with the steps; its COM1 output, or None when it failed (its output printed)."""
    command = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--image", args.image,
               "--timeout", "60"] + list(extra) + steps
    run = subprocess.run(command, capture_output=True, text=True)
    if run.returncode != 0:
        print(run.stdout + run.stderr)
        return None
    return run.stdout


def counts(text):
    """Every blkstat in the output, as (hits, misses, reads, sectors)."""
    return [tuple(int(n) for n in m.groups()) for m in DISK.finditer(text)]


def check_counts(args):
    """The counts check (this file's header)."""
    out = boot(args, ["--expect", "$ ", "--send", "blkstat\r", "--expect", "writes\r\n$ ",
                      "--send", "wc /bin/wm\r", "--expect", "\r\n$ ",
                      "--send", "blkstat\r", "--expect", "writes\r\n$ ",
                      "--send", "wc /bin/wm\r", "--expect", "\r\n$ ",
                      "--send", "blkstat\r", "--expect", "writes\r\n$ "])
    if out is None:
        return 1
    seen = counts(out)
    if len(seen) != 3:
        print(f"FAIL: {len(seen)} blkstat outputs, not 3\n{out}")
        return 1
    (h0, m0, r0, s0), (h1, m1, r1, s1), (h2, m2, r2, s2) = seen
    wm = (pathlib.Path(args.image).parent / "bin" / "wm").stat().st_size
    print(f"first read of /bin/wm ({wm} bytes): {r1 - r0} reads, {s1 - s0} sectors, {m1 - m0} misses, "
          f"{h1 - h0} hits; second: {r2 - r1} reads, {m2 - m1} misses, {h2 - h1} hits")
    problems = []
    if r1 <= r0 or s1 - s0 < wm // SECTOR:
        problems.append("the first read of /bin/wm did not read it from the disk")
    if r2 != r1 or s2 != s1 or m2 != m1:
        problems.append("the second read of /bin/wm read the disk again")
    if h2 - h1 < wm // 1024:
        problems.append("the second read of /bin/wm was not found in the cache")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def check_track(args):
    """The track check (this file's header)."""
    image = pathlib.Path(args.image).read_bytes()
    want = f"{bsd_sum(image):05d} {len(image) // 1024:5d} /dev/fd0"
    out = boot(args, ["--expect", "$ ", "--send", "blkstat\r", "--expect", "writes\r\n$ ",
                      "--send", "sum /dev/fd0\r", "--expect", "/dev/fd0\r\n$ ",
                      "--send", "blkstat\r", "--expect", "writes\r\n$ "])
    if out is None:
        return 1
    seen, got = counts(out), SUM.search(out)
    problems = []
    if not got or got.group(0) != want:
        problems.append(f"sum /dev/fd0 gave {got.group(0) if got else 'nothing'!r}, the image {want!r}")
    if len(seen) != 2:
        problems.append(f"{len(seen)} blkstat outputs, not 2")
    else:
        reads, sectors = seen[1][2] - seen[0][2], seen[1][3] - seen[0][3]
        print(f"the whole disk: {reads} reads, {sectors} sectors ({sectors / max(reads, 1):.1f} a read)")
        if reads > TRACK_READS_MAX or sectors < TRACK_SECTORS_MIN * reads:
            problems.append(f"{reads} reads of {sectors} sectors: not a cylinder at a time")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def check_speed(args):
    """The speed check (this file's header)."""
    root = HERE.parent
    sizes = {"/bin/wm": (pathlib.Path(args.image).parent / "bin" / "wm").stat().st_size,
             "/etc/wm.conf": (root / "disk/etc/wm.conf").stat().st_size,
             "/etc/motd": (root / "disk/etc/motd").stat().st_size}
    prompt = "\r\n$ "
    steps = ["--expect", "$ "]
    for command in ("readtest /bin/wm", "time readtest /bin/wm", "readtest /etc/wm.conf",
                    "time readtest /etc/wm.conf", "readtest /etc/motd", "readtest /etc/wm.conf"):
        steps += ["--send", command + "\r", "--expect", "bytes" + prompt if "time" not in command else "ms" + prompt]
    steps += ["--send", "readtest /etc/nope\r", "--expect", "readtest: /etc/nope: No such file or directory",
              "--expect", prompt]
    out = boot(args, steps, ICOUNT)
    if out is None:
        return 1
    times = [float(t) for t in REAL.findall(out)]
    counts = [int(n) for n in READTEST.findall(out)]
    want = [sizes[p] for p in ("/bin/wm", "/bin/wm", "/etc/wm.conf", "/etc/wm.conf", "/etc/motd", "/etc/wm.conf")]
    problems = []
    if counts != want:
        problems.append(f"readtest read {counts} bytes, the files have {want}")
    if len(times) != 2:
        problems.append(f"{len(times)} times from /bin/time, not 2")
    else:
        print(f"cached, four times through: /bin/wm {times[0]} ms (at most {READ_MS_MAX}), "
              f"/etc/wm.conf {times[1]} ms (at most {OPEN_MS_MAX})")
        if times[0] >= READ_MS_MAX:
            problems.append(f"/bin/wm read from the cache in {times[0]} ms: not under {READ_MS_MAX}")
        if times[1] >= OPEN_MS_MAX:
            problems.append(f"/etc/wm.conf opened and read from the cache in {times[1]} ms: not under {OPEN_MS_MAX}")
    for problem in problems:
        print("FAIL: " + problem)
    return 1 if problems else 0


def main():
    """The check named on the command line."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("check", choices=("counts", "track", "speed"))
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    args = parser.parse_args()
    return {"counts": check_counts, "track": check_track, "speed": check_speed}[args.check](args)


if __name__ == "__main__":
    sys.exit(main())
