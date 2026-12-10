#!/usr/bin/env python3
"""tools/wm_bench.py: time the window server on fixed workloads, in QEMU slowed to about a 286's speed.

Job: give numbers to "is the window server fluid?" (docs/GUI.md, "Speed"). QEMU runs the image with
-icount shift=8,align=on: every instruction takes 256 ns of the guest's time (about 3.9 million a second, the
order of a 286 at 10 to 16 MHz) whatever the host does, and the guest's time follows the wall clock. It measures the
logic's cost in instructions, not a real VGA's bus (every access to video memory is far slower on an ISA card than an
instruction); a run on the PS/2 in 86Box is the last word. The workloads, each with the wall time it took and the
CPU time the kernel counted against the window server (proc_t.ticks of "wm", read from the guest's memory, in
jiffies of 10 ms) and against no one (the idle count):
  cat      "cat /Documents/Counting-Clusters.txt" (256 lines, 16 KB) in a full-width terminal window
  repaint  the workspace drawn whole eight times (Alt+F, fullscreen on and off, with two terminal windows)
  echo     typing: the time from a key to its character in the window's grid, twenty keys
  busy     the same while /bin/spin (on build/perdia_tests.img only), a busy loop started from the console, takes all the CPU it is given
  btop     /bin/btop drawing itself in a window for five seconds beside a shell
  idle     five seconds with nothing to do
  mandel   /bin/mandel drawing the whole set beside the shell (its four passes of fills, 21 a write)
  tour     /bin/demo's fast tour ("demo -f": every scene, with btop, life and mandel drawing together)
Usage: tools/wm_bench.py [--image build/perdia.img] [--map build/kernel_gfx.map] [--only NAME]
"""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
sys.path.insert(0, str(ROOT / "tools"))
import boot_test  # noqa: E402  (the short check's QEMU driver: QMP, the grids, the keys)
from check_layout import read_map  # noqa: E402

PROC_MAX = 16                   # kernel/proc/proc.inc: the process table's entries,
PROC_TICKS = 28                 #   in a proc_t its ticks (a dword),
PROC_NAME = 32                  #   and its name
MEMORY_MB = 2


class Machine:
    """QEMU at a 286's speed, with what the workloads need to drive and measure it."""

    def __init__(self, qemu, image, symbols, tmp):
        self.tmp = tmp
        self.kernel = symbols["KERNEL_BASE"]
        self.symbols = symbols
        qmp_path = os.path.join(tmp, "qmp.sock")
        command = boot_test.qemu_command(qemu, image, MEMORY_MB, qmp_path) + ["-icount", "shift=8,align=on"]
        self.qemu = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL,
                                     stderr=subprocess.DEVNULL)
        self.qmp = boot_test.Qmp(qmp_path, time.monotonic() + 30)

    def word(self, name, size=4):
        data = boot_test.read_memory(self.qmp, self.tmp, self.kernel + self.symbols[name], size)
        return int.from_bytes(data, "little")

    def ticks(self, program):
        """The jiffies of CPU time counted against the first process of that name."""
        first, end = self.symbols["proc_table"], self.symbols["proc_table_end"]
        table = boot_test.read_memory(self.qmp, self.tmp, self.kernel + first, end - first)
        size = len(table) // PROC_MAX
        for at in range(0, len(table), size):
            entry = table[at:at + size]
            if entry[0] and entry[PROC_NAME:].split(b"\0")[0] == program.encode():
                return int.from_bytes(entry[PROC_TICKS:PROC_TICKS + 4], "little")
        return 0

    def keys(self, text, pause=0.06):
        for group in boot_test.key_groups(text):
            self.qmp.execute("send-key", keys=[{"type": "qcode", "data": name} for name in group],
                             **{"hold-time": 20})
            time.sleep(pause)

    def screen(self, tty):
        return boot_test.screen_text(self.qmp, self.tmp, ("tty", tty, MEMORY_MB))

    def wait(self, tty, text, timeout=120.0, count=1):
        end = time.monotonic() + timeout
        while self.screen(tty).count(text) < count:
            if time.monotonic() > end:
                sys.exit(f"wm_bench: {text!r} never came on tty{tty}:\n{self.screen(tty)}")
            time.sleep(0.02)

    def measure(self, work):
        """Run WORK and return (wall seconds, the server's jiffies, the busy jiffies of the whole machine)."""
        wm, idle, jiffies, start = self.ticks("wm"), self.word("sched_idle_ticks"), self.word("pit_jiffy_count"), \
            time.monotonic()
        work()
        wall = time.monotonic() - start
        busy = (self.word("pit_jiffy_count") - jiffies) - (self.word("sched_idle_ticks") - idle)
        return wall, self.ticks("wm") - wm, busy


def bench_cat(m):
    def work():
        m.keys("\r", 0)
        end = time.monotonic() + 300
        while not m.screen(2).rstrip().endswith("line 16: read by following the file's FAT chain....\n$"):
            if time.monotonic() > end:
                sys.exit("wm_bench: cat never ended")
            time.sleep(0.02)
    m.keys("clear\r")
    time.sleep(1)
    m.keys("cat /Documents/Counting-Clusters.txt")
    time.sleep(1)
    return m.measure(work)


def bench_repaint(m):
    m.keys("{alt+ret}")
    m.wait(3, "$")
    time.sleep(1)

    def work():
        for _ in range(8):
            m.keys("{alt+f}", 0)
            time.sleep(0.6)
    result = m.measure(work)
    m.keys("exit\r")
    time.sleep(1.5)
    return result


def bench_busy(m):
    m.qemu.stdin.write(b"spin &\r")
    m.qemu.stdin.flush()
    time.sleep(2)
    return bench_echo(m, "busy")


def bench_echo(m, name="echo"):
    m.keys("clear\r")
    time.sleep(1)
    times = []

    def work():
        typed = ""
        for char in "abcdefghijklmnopqrst":
            typed += char
            start = time.monotonic()
            m.keys(char, 0)
            while ("$ " + typed) not in m.screen(2):
                if time.monotonic() - start > 5:
                    sys.exit("wm_bench: a key was never echoed")
            times.append(time.monotonic() - start)
            time.sleep(0.137)           # (not a multiple of the tick: the keys fall anywhere in it)
    result = m.measure(work)
    m.keys("{ctrl+c}")
    times.sort()
    print(f"  {name:7} a key to its cell: median {times[len(times) // 2] * 1000:.1f} ms, "
          f"worst {times[-1] * 1000:.1f} ms (the probe itself takes about a millisecond)")
    return result


def bench_btop(m):
    m.keys("btop 5\r")
    time.sleep(1.0)
    result = m.measure(lambda: time.sleep(5.0))
    time.sleep(2.5)
    return result


def bench_idle(m):
    time.sleep(1)
    return m.measure(lambda: time.sleep(5.0))


def bench_mandel(m):
    def work():
        m.keys("\r", 0)
        time.sleep(2)
        end = time.monotonic() + 600
        while not m.screen(2).rstrip().endswith("$"):
            if time.monotonic() > end:
                sys.exit("wm_bench: mandel never ended")
            time.sleep(0.1)
    m.keys("clear\r")
    time.sleep(1)
    m.keys("mandel 1")
    time.sleep(1)
    return m.measure(work)


def bench_tour(m):
    def work():
        m.keys("\r", 0)
        time.sleep(3)
        end = time.monotonic() + 600
        while not m.screen(2).rstrip().endswith("$"):
            if time.monotonic() > end:
                sys.exit("wm_bench: the tour never ended")
            time.sleep(0.1)
    m.keys("clear\r")
    time.sleep(1)
    m.keys("demo -f")
    time.sleep(1)
    return m.measure(work)


BENCHES = {"cat": bench_cat, "repaint": bench_repaint, "echo": bench_echo, "btop": bench_btop, "idle": bench_idle,
           "mandel": bench_mandel, "tour": bench_tour, "busy": bench_busy}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", default="qemu-system-i386")
    parser.add_argument("--image", default=str(ROOT / "build/perdia.img"))
    parser.add_argument("--map", default=str(ROOT / "build/kernel_gfx.map"))
    parser.add_argument("--only", choices=sorted(BENCHES))
    args = parser.parse_args()
    symbols = read_map(args.map)
    with tempfile.TemporaryDirectory() as tmp:
        m = Machine(args.qemu, args.image, symbols, tmp)
        try:
            time.sleep(4)
            m.qemu.stdin.write(b"wm\r")
            m.qemu.stdin.flush()
            m.wait(2, "$")
            time.sleep(2)
            print("workload   wall s   wm jiffies   busy jiffies")
            for name, bench in BENCHES.items():
                if args.only in (None, name):
                    wall, wm, busy = bench(m)
                    print(f"  {name:8} {wall:6.2f}   {wm:10}   {busy:12}")
        finally:
            m.qemu.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
