#!/usr/bin/env python3
"""tools/ps2_check.py: run every check that needs no hands on a booted perdiaOS machine, over the serial link.

Job: the end-of-batch look at the real machine (the PS/2 Model 30-286 in 86Box) without a person at the keyboard. It
connects to COM1 as tools/perdia_link.py does (docs/LINK.md; on a terminal device it paces the bytes as 86Box's
16450 needs, 2 ms each), runs the programs below at the machine's shell, judges what they print and how long they
take, and prints a table: one row a check, with the technical-debt entry (TECH_DEBT.md) whose "Paying it" column
asks for it. The checks, in the order they run:
  uname, fetch    the system's name and its lines (the version, "protected mode")
  segv limit      TD-061: a read past a program's end is "Segmentation fault" (the 286 checks the limit; QEMU does not)
  segv lib        TD-132: a write through the shared library's selector is "Segmentation fault" (QEMU: only VERR/VERW)
  fptest, fcalc   TD-241: the mathematics library's digits, and an unmasked divide by zero ending as SIGFPE (the 287's
                  error through IRQ 13), and four expressions of fcalc
  mixer, play -n  TD-190: the Sound Blaster's DSP answers ("Sound Blaster DSP 4."); the shipped tunes and the sampled
                  sound are read without a mistake
  mousetest       TD-251: the line /bin/mousetest prints when it opens /dev/mouse ("ready", or why not), then Ctrl+C
  netd, ping      TD-222: the network stack comes up and 10.0.2.2 answers one ping
  put and get     TD-153: a file of 4 KB goes to /tmp and back, byte for byte; the speeds in bytes a second
  cache           the block cache (docs/STORAGE.md): /bin/wm read whole twice (sum /bin/wm), each timed by this
                  host's clock, with /bin/blkstat's counts between: the first read's drive reads and sectors, the
                  second's seconds; the second must read nothing from the disk
  hda             TD-452: the hard disk through the kernel's own driver (the XTA controller on the PS/2): its first
                  and last sectors' checksums (dd | sum) against the host's image of the disk (HDA_IMAGE, when it is
                  there), and its size (blockdev --getsz: 229 500 sectors for IBM type 9)
  mandel, btop, demo
                  TD-231, TD-262: the window server started in the background ("wm &"), then the workloads of
                  tools/wm_bench.py that a command line starts and ends by itself (mandel 1, btop 5, demo -f),
                  timed by this host's clock; the table gives seconds, to set beside tools/wm_bench.py's numbers
                  from QEMU. wm_bench's other workloads type into windows and need the keyboard: they are left out
The machine boots build/perdia_tests.img (tools/run-86box.sh MACHINE build/perdia_tests.img), not the floppy a person
gets: /bin/segv is only on the test images (CMakeLists.txt, PERDIA_TEST_PROGRAMS). The applications disk is in drive B:
(build/perdia_apps.img: tools/run-86box.sh and tools/run-qemu.sh put it there): fetch, fcalc, mandel, demo and the sounds
to play are on it (/apps).
A row is ok, FAIL (the exit status is then 1), or skip: a check that QEMU cannot make (it does not check segment
limits, has no card unless given one) says so and does not fail on QEMU; on the PS/2 the same check is a failure.
Nothing here pays a debt by itself: a person reads the table, and the entries are deleted when it is as they ask.

The machine is QEMU when the link is a socket and the PS/2 in 86Box when it is a terminal device (--machine says
otherwise). Run it after booting with tools/run-86box.sh --link ibmps2_m30_286 (press F1 at the BIOS), or
tools/run-qemu.sh --link --net. It leaves the machine with the window server running (the benchmarks come last).

With --speed it runs the speed measurements instead (tools/ps2_speed.py; docs/SPEED.md), on the MEASURING floppy
(build/perdia_prof.img, with its measuring window server and /bin/wmstat), and prints one table: each workload, its
time in milliseconds, the video memory bytes it moved, and the CPU's shares while programs idle; --save FILE writes
the rows as CSV, so that runs before and after a phase can be compared.

Usage: ps2_check.py [--port TARGET] [--machine auto|qemu|ps2] [--only NAME[,NAME...]] [--skip-wm] [--no-mouse]
                    [--put-size BYTES] [--timeout SECONDS] [--list]
       ps2_check.py --speed [--save FILE] [--idle-seconds N] [--settle SECONDS] [--port TARGET] [--machine ...]
"""

import argparse
import os
import re
import pathlib
import random
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import perdia_link  # noqa: E402
import ps2_speed  # noqa: E402

OK, FAIL, SKIP = "ok", "FAIL", "skip"
HDA_IMAGE = ROOT / "build/86box/ibmps2_m30_286/hdd.img"     # the PS/2's disk (tools/run-86box.sh)
HDA_SECTORS = 900 * 15 * 17     # IBM type 9
SECTOR = 512
SOUNDS = "/usr/share/sounds"
APPS_SOUNDS = "/apps/share/sounds"      # on the applications disk, which must be in drive B: (docs/DISK.md)
PUT_SIZE = 4096                 # bytes: 9 s at the PS/2's 470 bytes a second
SLOW = 240.0                    # seconds a program may take on the PS/2 (fptest does arithmetic on a 287)
TAIL = 70                       # characters of the output shown in a row's detail
FPTEST_LINES = (
    "fptest: pi sqrt2 e ln10: 3.1415926536 1.4142135624 2.7182818285 2.3025850930",
    "fptest: sin1 cos1 sin10 cos10 sin-2: 0.8414709848 0.5403023059 -0.5440211109 -0.8390715291 -0.9092974268",
    "fptest: 2^10 (-2)^3 2^0.5 10^-2 exp(ln 5): 1024 -8 1.4142135624 0.01 5",
    "fptest: text: 0.3333 0.6667 0.00 123456789.125 6.02e23 1.5e-6 1e301 inf -inf nan",
)
FCALC = (("(1 + 2) * 3", "9"), ("2 ^ 0.5", "1.41421356237"), ("exp(1)", "2.71828182846"),
         ("sqrt(2)^2 + sin(1)^2 + cos(1)^2", "3"))


class Context:
    """What a check needs: the link, which machine it is, and the options."""

    def __init__(self, link, qemu, args):
        self.link, self.qemu, self.args = link, qemu, args
        self.wm_running = False

    def run(self, command, wait=None):
        return self.link.run(command, wait)


def tail(text):
    """The last line of text that has anything on it, cut to fit a table's column."""
    lines = [line.strip() for line in text.replace("\r", "").split("\n") if line.strip()]
    last = lines[-1] if lines else ""
    return last if len(last) <= TAIL else last[:TAIL - 3] + "..."


def has_lines(output, wanted):
    """The wanted lines that the output lacks (lines are compared stripped, whatever their ends)."""
    seen = {line.strip() for line in output.replace("\r", "").split("\n")}
    return [line for line in wanted if line not in seen]


def check_uname(ctx):
    output, status = ctx.run("uname -a")
    if status == 0 and "perdiaOS" in output:
        return OK, tail(output)
    return FAIL, f"status {status}: {tail(output)}"


def check_fetch(ctx):
    output, status = ctx.run("fetch", 60)
    missing = [text for text in ("perdiaOS", "protected mode", "FPU") if text not in output]
    return (OK, "the system's lines are there") if status == 0 and not missing else \
        (FAIL, f"status {status}, missing {missing}")


def check_segv_limit(ctx):
    output, status = ctx.run("segv limit")
    if "Segmentation fault" in output and status == 139:
        return OK, "Segmentation fault, status 139"
    if ctx.qemu and "still running" in output:
        return SKIP, "QEMU does not check a data segment's limit"
    return FAIL, f"status {status}: {tail(output)}"


def check_segv_lib(ctx):
    output, status = ctx.run("segv lib")
    if "Segmentation fault" in output and status == 139:
        return OK, "Segmentation fault, status 139"
    if ctx.qemu and "readable, not writable" in output:
        return SKIP, "QEMU does not stop a write to a code segment (VERR/VERW only)"
    return FAIL, f"status {status}: {tail(output)}"


def check_fptest(ctx):
    output, status = ctx.run("fptest", SLOW)
    missing = has_lines(output, FPTEST_LINES + ("fptest: ok",))
    if status != 0 or missing:
        return FAIL, f"status {status}, missing {missing[:1] or tail(output)}"
    output, status = ctx.run("fptest divide", SLOW)
    if status != 136 or "Floating point exception" not in output:
        return FAIL, f"fptest divide: status {status} (want 136): {tail(output)}"
    return OK, "digits, and SIGFPE for a divide by zero"


def check_fcalc(ctx):
    for expression, want in FCALC:
        output, status = ctx.run("fcalc " + expression, 60)
        if status != 0 or has_lines(output, [want]):
            return FAIL, f"fcalc {expression}: status {status}, wanted {want}: {tail(output)}"
    return OK, f"{len(FCALC)} expressions"


def check_mixer(ctx):
    output, status = ctx.run("mixer")
    if status == 0 and "Sound Blaster DSP 4." in output:
        return OK, next(line.strip() for line in output.split("\n") if "DSP" in line)
    if ctx.qemu and "No such device" in output:
        return SKIP, "no sound card in this QEMU (run-qemu.sh has one)"
    return FAIL, f"status {status}: {tail(output)}"


def check_play(ctx):
    output, status = ctx.run(f"play -n {APPS_SOUNDS}/perdia.tune {SOUNDS}/startup.tune {APPS_SOUNDS}/ding.wav", 60)
    if status == 0:
        return OK, "3 files read, no mistake"
    if ctx.qemu and "No such device" in output:
        return SKIP, "no sound card in this QEMU"
    return FAIL, f"status {status}: {tail(output)}"


def check_mouse(ctx):
    link = ctx.link
    link.sync()
    link.type_line("mousetest")
    _, found = link.take(rb"mousetest: ([^\r\n]*)\r\n", 20)
    line = found.group(1).decode("cp437")
    link.write(b"\x03")                 # Ctrl+C on the console ends it (nothing has been moved)
    link.prompt()
    present = line == "ready"
    if present == (not ctx.args.no_mouse):
        return OK, f"mousetest: {line}"
    return FAIL, f"mousetest: {line} (wanted {'no mouse' if ctx.args.no_mouse else 'ready'})"


def check_net(ctx):
    output, status = ctx.run("netd", 60)
    if status != 0 and "runs already" not in output:
        if ctx.qemu and "No such device" in output:
            return SKIP, "no network card in this QEMU (tools/run-qemu.sh --net has one)"
        return FAIL, f"netd: status {status}: {tail(output)}"
    up = tail(output)
    output, status = ctx.run("ping -c 1 10.0.2.2", 60)
    if status == 0 and "1 packets transmitted, 1 received" in output:
        return OK, f"{up}; ping 10.0.2.2 answered"
    return FAIL, f"ping: status {status}: {tail(output)}"


def check_put_get(ctx):
    link, size = ctx.link, ctx.args.put_size
    data = bytes(random.Random(7).randrange(256) for _ in range(size))
    with tempfile.TemporaryDirectory() as tmp:
        local, back = os.path.join(tmp, "out.bin"), os.path.join(tmp, "back.bin")
        pathlib.Path(local).write_bytes(data)
        status, put_speed = link.put(local, "/tmp/ps2check.bin")
        put_retries = link.retries
        if status != 0:
            return FAIL, f"put: rx's status {status}"
        status, get_speed = link.get("/tmp/ps2check.bin", back)
        if status != 0 or pathlib.Path(back).read_bytes() != data:
            return FAIL, f"get: status {status}, the file came back different"
    return OK, f"{size} bytes: put {put_speed:.0f} B/s ({put_retries} retries), get {get_speed:.0f} B/s ({link.retries})"


BLKSTAT = re.compile(r"disk: +(\d+) reads, (\d+) sectors")


def blkstat(ctx):
    """The drives' reads and sectors so far, from /bin/blkstat (None when it printed no counts)."""
    output, _ = ctx.run("blkstat")
    found = BLKSTAT.search(output)
    return (int(found.group(1)), int(found.group(2))) if found else None


def check_cache(ctx):
    ctx.run("sum /bin/sum")                 # sum and blkstat themselves read once, before the counts start
    before = blkstat(ctx)
    began = time.monotonic()
    ctx.run("sum /bin/wm", 300)
    cold = time.monotonic() - began
    middle = blkstat(ctx)
    began = time.monotonic()
    ctx.run("sum /bin/wm", 300)
    warm = time.monotonic() - began
    after = blkstat(ctx)
    if None in (before, middle, after):
        return FAIL, "blkstat printed no counts"
    detail = (f"cold {cold:.1f} s ({middle[0] - before[0]} reads, {middle[1] - before[1]} sectors), "
              f"warm {warm:.1f} s ({after[0] - middle[0]} reads)")
    return (OK if after == middle else FAIL), detail


def bsd_sum(data):
    """BSD's 16-bit checksum (GNU's sum -r), as /bin/sum prints it."""
    s = 0
    for byte in data:
        s = ((s >> 1) | (s << 15)) & 0xFFFF
        s = (s + byte) & 0xFFFF
    return s


def check_hda(ctx):
    sums = []
    for lba in (0, HDA_SECTORS - 1):            # the MBR; the last cylinder's last head and sector
        output, status = ctx.run(f"dd if=/dev/hda skip={lba} count=1 | sum", 60)
        if "No such device or address" in output:
            return (SKIP, "no hard disk (QEMU without one)") if ctx.qemu else \
                (FAIL, "no hard disk found: the banner's hda: line, or its absence, says what the controller gave")
        found = re.search(r"(\d{5}) +1\s", output)
        if not found:
            return FAIL, f"sector {lba}: {tail(output)}"
        sums.append(int(found.group(1)))
    output, _ = ctx.run("blockdev --getsz /dev/hda")
    found = re.search(r"^(\d+)\s*$", output.replace("\r", ""), re.M)
    size = int(found.group(1)) if found else None
    detail = f"sums {sums[0]:05d} {sums[1]:05d}, {size} sectors"
    if size is None or (not ctx.qemu and size != HDA_SECTORS):
        return FAIL, detail + f" (want {HDA_SECTORS})"
    if not ctx.qemu and HDA_IMAGE.exists():
        with open(HDA_IMAGE, "rb") as f:
            want = [bsd_sum(f.read(SECTOR))]
            f.seek((HDA_SECTORS - 1) * SECTOR)
            want.append(bsd_sum(f.read(SECTOR)))
        if want != sums:
            return FAIL, detail + f" (the image's: {want[0]:05d} {want[1]:05d})"
    return OK, detail


def start_wm(ctx):
    """The window server in the background, once; the check waits until it has drawn its first terminal."""
    if not ctx.wm_running:
        ctx.run("wm &")
        time.sleep(5)
        ctx.wm_running = True


def timed(command, ok_status=0):
    """A check that runs COMMAND with the window server up, and reports the seconds it took (this host's clock)."""
    def check(ctx):
        start_wm(ctx)
        began = time.monotonic()
        output, status = ctx.run(command, 900)
        seconds = time.monotonic() - began
        if status != ok_status:
            return FAIL, f"status {status} after {seconds:.1f} s: {tail(output)}"
        return OK, f"{seconds:.1f} s"
    return check


# name, the debt entry it is for, the function, and whether it needs the window server (so comes last)
CHECKS = (
    ("uname", "", check_uname, False),
    ("fetch", "", check_fetch, False),
    ("segv limit", "TD-061", check_segv_limit, False),
    ("segv lib", "TD-132", check_segv_lib, False),
    ("fptest", "TD-241", check_fptest, False),
    ("fcalc", "TD-241", check_fcalc, False),
    ("mixer", "TD-190", check_mixer, False),
    ("play -n", "TD-190", check_play, False),
    ("mousetest", "TD-251", check_mouse, False),
    ("netd + ping", "TD-222", check_net, False),
    ("put and get", "TD-153", check_put_get, False),
    ("cache", "", check_cache, False),
    ("hda", "TD-452", check_hda, False),
    ("mandel 1", "TD-231", timed("mandel 1"), True),
    ("btop 5", "TD-231", timed("btop 5"), True),
    ("demo -f", "TD-262", timed("demo -f"), True),
)
NAMES = [name for name, *_ in CHECKS]


def run_checks(ctx, only=None, skip_wm=False):
    """Run the checks (those in only, if given); returns [(name, debt, result, seconds, detail)]."""
    rows = []
    for name, debt, function, needs_wm in CHECKS:
        if (only and name not in only) or (needs_wm and skip_wm):
            continue
        began = time.monotonic()
        try:
            result, detail = function(ctx)
        except (perdia_link.LinkError, OSError) as error:
            result, detail = FAIL, f"link: {str(error)[:TAIL]}"
            try:
                ctx.link.sync(wait=30)      # back to a prompt for the next check, if the machine still answers
            except (perdia_link.LinkError, OSError):
                pass
        rows.append((name, debt, result, time.monotonic() - began, detail))
        print(f"  {name}: {result}", file=sys.stderr, flush=True)
    return rows


def table(rows):
    """The rows as a text table."""
    head = ("check", "debt", "result", "s", "detail")
    cells = [head] + [(name, debt, result, f"{seconds:.1f}", detail) for name, debt, result, seconds, detail in rows]
    widths = [max(len(row[i]) for row in cells) for i in range(4)]
    lines = []
    for row in cells:
        lines.append("  ".join(row[i].ljust(widths[i]) if i != 3 else row[i].rjust(widths[i]) for i in range(4))
                     + "  " + row[4])
        if row is head:
            lines.append("  ".join("-" * w for w in widths) + "  " + "-" * 6)
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", help="the link: unix:PATH, tcp:HOST:PORT, or a path (default: as perdia-link.py)")
    parser.add_argument("--machine", choices=("auto", "qemu", "ps2"), default="auto",
                        help="which machine: a socket link is QEMU, a terminal device the PS/2 in 86Box")
    parser.add_argument("--only", help="comma-separated check names (--list gives them)")
    parser.add_argument("--list", action="store_true", help="list the checks and end")
    parser.add_argument("--skip-wm", action="store_true", help="leave out the benchmarks that start the window server")
    parser.add_argument("--no-mouse", action="store_true", help="the machine has no mouse (mousetest must say so)")
    parser.add_argument("--put-size", type=int, default=PUT_SIZE)
    parser.add_argument("--timeout", type=float, default=20.0, help="seconds to wait for the machine at each step")
    parser.add_argument("--speed", action="store_true", help="the speed measurements (build/perdia_prof.img)")
    parser.add_argument("--save", metavar="FILE", help="--speed: write the rows as CSV")
    parser.add_argument("--idle-seconds", type=int, default=5, help="--speed: seconds each idle program is watched")
    parser.add_argument("--settle", type=float, help="--speed: seconds a program is given to start (QEMU 2, PS/2 10)")
    args = parser.parse_args()
    if args.speed:
        return speed(args)
    if args.list:
        print("\n".join(NAMES))
        return 0
    only = set(args.only.split(",")) if args.only else None
    if only and not only <= set(NAMES):
        parser.error(f"unknown check(s) {sorted(only - set(NAMES))}; --list gives the names")
    try:
        with perdia_link.Link(args.port, args.timeout) as link:
            qemu = link.sock is not None if args.machine == "auto" else args.machine == "qemu"
            link.sync(wait=120)
            rows = run_checks(Context(link, qemu, args), only, args.skip_wm)
    except (perdia_link.LinkError, OSError) as error:
        print(f"ps2_check: {error}", file=sys.stderr)
        return 2
    print(table(rows))
    failed = [row[0] for row in rows if row[2] == FAIL]
    print(f"ps2_check: {len(rows)} checks, {sum(r[2] == OK for r in rows)} ok, "
          f"{sum(r[2] == SKIP for r in rows)} skipped, {len(failed)} failed" + (f": {', '.join(failed)}" if failed else ""))
    return 1 if failed else 0


def speed(args):
    """--speed: the measurements of tools/ps2_speed.py, their table, and the CSV."""
    try:
        with perdia_link.Link(args.port, args.timeout) as link:
            qemu = link.sock is not None if args.machine == "auto" else args.machine == "qemu"
            link.sync(wait=120)
            rows = ps2_speed.run_speed(link, qemu, args.idle_seconds, args.settle)
    except (perdia_link.LinkError, OSError, ps2_speed.SpeedError) as error:
        print(f"ps2_check: {error}", file=sys.stderr)
        return 2
    print(ps2_speed.table(rows))
    if args.save:
        ps2_speed.save_csv(rows, args.save)
    print(f"ps2_check: {len(rows)} speed rows" + (f", saved to {args.save}" if args.save else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())