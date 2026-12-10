#!/usr/bin/env python3
"""tools/mandel_bench.py: time /bin/mandel's drawing, pictures a second, at full speed and at about a 286's.

Job: give numbers to "does /bin/mandel use the CPU it is given, and does it still answer its keys?"
(docs/PROGRAMS.md, "mandel"). QEMU boots the image with no window, the window server is started and mandel beside
the shell (the window of the short check's mandel tests: 302 x 440), and these pictures are timed, each from its key
to its status text ("Zoom x1  Iter 64  FPU") on the screen:
  set, fixed   the whole set in fixed point (f pressed on an FPU picture)
  set, FPU     the whole set on the FPU (f pressed on a fixed-point picture)
  zoom, fixed  x2 to x64 around c = 0.99, outside the set: quick pictures, every point escapes early
  zoom, FPU    x128 to x2^17 at the same place, on the FPU
With each: the wall time, the pictures a second, and how much of that time the machine had nothing to run (the
kernel's idle count over its jiffies): a program that draws as fast as the machine allows leaves none. Then the
time q takes to close the window while a whole-set picture is being drawn, on the FPU and in fixed point: the wait
for the slice of work in hand to end, and for the window server.
With --slow QEMU runs with -icount shift=8,align=on (256 ns an instruction, about a 286's pace; tools/wm_bench.py
says what that does and does not measure). An FPU instruction then costs what any other does, where a real 287
takes 100 to 150 clock cycles for a multiplication: the FPU's numbers under --slow are those of a machine whose
FPU is as fast as its CPU, and only a run on the real machine says how fast a 287 draws.
Usage: tools/mandel_bench.py [--slow] [--image build/perdia.img] [--map build/kernel_gfx.map]
"""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
sys.path.insert(0, str(ROOT / "tools"))
import boot_test  # noqa: E402  (the short check's QEMU driver: QMP, the keys, the screen's pixels)
import mkfont  # noqa: E402
from check_layout import read_map  # noqa: E402

STATUS_X, STATUS_Y = 328, 454   # the status text's place in this window (as the short check's tests read it)
TITLE_Y = 2                     # the bar's text
OUTSIDE = "338,40"              # a pixel of the window far outside the set: indigo (4); black once the window is gone
FIXED_ZOOMS = 6                 # x64: the last zoom 13 bits can show in this window
FPU_ZOOMS = 17                  # the deepest zoom timed: x2^17
CLOSE_SAMPLES = 5               # how many times q is timed, each way


class Machine:
    """QEMU with the image, COM1 on its pipes, and the screen and the kernel's counters through QMP."""

    def __init__(self, qemu, image, symbols, tmp, slow):
        self.tmp = tmp
        self.kernel = symbols["KERNEL_BASE"]
        self.symbols = symbols
        self.colours = boot_test.palette()
        glyphs, default = mkfont.load(ROOT / "fonts/perdia8x16.txt")
        self.font = mkfont.table(glyphs, default)
        qmp_path = os.path.join(tmp, "qmp.sock")
        command = boot_test.qemu_command(qemu, image, 1, qmp_path)
        if slow:
            command += ["-icount", "shift=8,align=on"]
        self.qemu = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                     stderr=subprocess.DEVNULL)
        self.received = bytearray()
        self.position = 0
        threading.Thread(target=self.reader, daemon=True).start()
        self.qmp = boot_test.Qmp(qmp_path, time.monotonic() + 30)

    def reader(self):
        while chunk := self.qemu.stdout.read1(4096):
            self.received.extend(chunk)

    def send(self, text):
        self.qemu.stdin.write(text.encode("ascii"))
        self.qemu.stdin.flush()

    def expect(self, text, timeout=300.0):
        """Wait for TEXT on COM1, after where the last one matched."""
        end = time.monotonic() + timeout
        while (found := bytes(self.received).decode("ascii", "replace").find(text, self.position)) < 0:
            if time.monotonic() > end:
                sys.exit(f"mandel_bench: {text!r} never came on COM1")
            time.sleep(0.02)
        self.position = found + len(text)

    def keys(self, text):
        for group in boot_test.key_groups(text):
            self.qmp.execute("send-key", keys=[{"type": "qcode", "data": name} for name in group])
            time.sleep(0.03)

    def wait(self, problem, what, timeout=600.0):
        """Wait until PROBLEM(the screen's picture) is None."""
        end = time.monotonic() + timeout
        while problem(boot_test.screendump(self.qmp, self.tmp)) is not None:
            if time.monotonic() > end:
                sys.exit(f"mandel_bench: {what} never came on the screen")

    def text(self, y, text, x=None):
        """Wait for TEXT drawn on scan line Y: at X when given (one place to look at: a quick check, for what is
        timed), else anywhere along the line."""
        if x is None:
            self.wait(lambda shot: boot_test.pixel_text_problem(shot, self.colours, self.font, f"{y}={text}"),
                      repr(text))
        else:
            self.wait(lambda shot: None if boot_test.text_drawn_at(shot, self.colours, self.font, x, y, text)
                      else "not yet", repr(text))

    def pixel(self, spec):
        self.wait(lambda shot: boot_test.pixel_problem(shot, self.colours, spec), f"pixel {spec}")

    def word(self, name):
        data = boot_test.read_memory(self.qmp, self.tmp, self.kernel + self.symbols[name], 4)
        return int.from_bytes(data, "little")

    def measure(self, work):
        """Run WORK and return (wall seconds, the jiffies gone by, those of them with nothing to run)."""
        idle, jiffies, start = self.word("sched_idle_ticks"), self.word("pit_jiffy_count"), time.monotonic()
        work()
        wall = time.monotonic() - start
        return wall, self.word("pit_jiffy_count") - jiffies, self.word("sched_idle_ticks") - idle


def status(level, path):
    zoom = f"x{1 << level}" if level < 16 else f"x2^{level}"
    return f"Zoom {zoom}  Iter 64  {path}"


def report(name, pictures, result):
    wall, jiffies, idle = result
    print(f"  {name:12} {pictures:8}   {wall:6.2f}   {pictures / wall:14.2f}   {100 * idle // max(jiffies, 1):5} %",
          flush=True)


def close_times(m, pid, path, delay):
    """CLOSE_SAMPLES times: start mandel, let it draw the whole set for about DELAY seconds (on the FPU: f first), and
    time q, from the key (QEMU holds it down for 0.1 s; its press is what counts) to the shell's window drawn over
    mandel's. Returns the next process number."""
    times = []
    for sample in range(CLOSE_SAMPLES):
        m.send("mandel &\r")
        m.expect(f"[1] {pid}")
        m.text(TITLE_Y, "Mandelbrot")
        m.pixel(OUTSIDE + "=4")
        if path == "FPU":
            m.keys("f")
        time.sleep(delay + 0.07 * sample)               # (the keys fall at different places in a slice)
        start = time.monotonic()
        m.keys("q")
        m.pixel(OUTSIDE + "=0")
        times.append((time.monotonic() - start) * 1000)
        end = time.monotonic() + 60
        while b"Done" not in m.received[m.position:]:   # the shell says so at its next prompt after the end
            if time.monotonic() > end:
                sys.exit("mandel_bench: mandel never ended")
            m.send("\r")
            time.sleep(0.5)
        m.expect("Done")
        pid += 1
    times.sort()
    print(f"  q while the set is drawn, {path:5}: the window closed after {times[len(times) // 2]:.0f} ms "
          f"(median of {len(times)}; the longest {times[-1]:.0f} ms)", flush=True)
    return pid


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--image", default=str(ROOT / "build/perdia.img"))
    parser.add_argument("--map", default=str(ROOT / "build/kernel_gfx.map"))
    parser.add_argument("--slow", action="store_true", help="run at about a 286's speed, in real time")
    args = parser.parse_args()
    symbols = read_map(args.map)
    sets = 1 if args.slow else 3                        # whole-set pictures timed, each way
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(args.qemu, args.image, symbols, tmp, args.slow)
        try:
            m.expect("$ ")
            m.send("wm\r")
            m.pixel("8,200=14")
            m.send("mandel &\r")
            m.expect("[1] 4")
            m.text(STATUS_Y, status(0, "fixed"), STATUS_X)
            print("pictures       count   wall s   pictures a second   idle", flush=True)
            fpu = [0.0, 0, 0]
            fixed = [0.0, 0, 0]
            for _ in range(sets):
                for total, path in ((fpu, "FPU"), (fixed, "fixed")):
                    def work(path=path):
                        m.keys("f")
                        m.text(STATUS_Y, status(0, path), STATUS_X)
                    for i, value in enumerate(m.measure(work)):
                        total[i] += value
            report("set, fixed", sets, fixed)
            report("set, FPU", sets, fpu)
            m.keys("{right}{right}")                    # c = 0.99 at the centre: outside the set
            m.pixel("526,250=12")
            m.text(STATUS_Y, status(0, "fixed"), STATUS_X)

            def zooms(first, last, path):
                def work():
                    for level in range(first, last + 1):
                        m.keys("z")
                        m.text(STATUS_Y, status(level, path if level > FIXED_ZOOMS else "fixed"), STATUS_X)
                return work
            report("zoom, fixed", FIXED_ZOOMS, m.measure(zooms(1, FIXED_ZOOMS, "fixed")))
            report("zoom, FPU", FPU_ZOOMS - FIXED_ZOOMS, m.measure(zooms(FIXED_ZOOMS + 1, FPU_ZOOMS, "FPU")))
            m.keys("q")
            m.text(TITLE_Y, "tty2 - sh")
            m.send("\r")
            m.expect("Done")
            delay = 3.0 if args.slow else 0.3
            close_times(m, close_times(m, 5, "FPU", delay), "fixed", delay)
        finally:
            m.qemu.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
