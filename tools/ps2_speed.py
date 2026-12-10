#!/usr/bin/env python3
"""tools/ps2_speed.py: the speed measurements of tools/ps2_check.py --speed (docs/SPEED.md), over the serial link.

Job: phase 0 of PLAN.md's "Speed, memory and the hard disk": measure, on the PS/2 in 86Box and in QEMU alike, where the
time goes, so that the next phases are ordered by numbers. QEMU's -icount numbers did not predict the PS/2 (PLAN.md,
2026-12-07), so everything is measured by the machine itself and only read over the link: /bin/time and the window
server's counters use the fine clock (clock_gettime: the timer chip's count, about 1 us), and the window server of the
measuring floppy (build/perdia_prof.img, user/wm/prof.inc) counts the bytes of video memory each kind of work moves.
The workloads, in the order they run:
  start, read   at the console's shell, before the window server: /bin/time of "true" twice (the second from the
                block cache), of "wmconf -e" (a program that reads a file) and of "wc" on a 35 KB file, each with the
                disk's reads, sectors and the cache's hits it caused (/bin/blkstat before and after)
  wm            the window server started ("wm &"): its first terminal, from the exec to the shell's prompt drawn
  typing        "echo hello" and Enter typed by the server ("@key": one key at a time, as a person types): a key's
                time from its arrival to the end of the flush that shows it (mean and longest)
  Alt+Enter, Alt+Shift+Left, Alt+R, Esc, Alt+2/Alt+1, Alt+Q
                a terminal opened (to its prompt), two tiles swapped, the launcher opened (to its list) and closed, a
                workspace's slide there and back, a window closed
  cat 16 KB     a long file listed in a new window: the flushes, the cells drawn and the rows scrolled
  calc opened   a libui program (three libraries) opened floating: from the exec to its window drawn
  idle          each program left alone for some seconds (none, snake, mandel, btop, clock, launch, calc): the CPU's
                share of the program, of the window server and of the idle time (/dev/procs's ticks): a program that
                spins instead of sleeping shows a large share
Each row of the result: the workload, its time in milliseconds (a mean where it is several), the longest, how many,
the video memory bytes written and read, the CPU shares, and a detail. run_speed() returns the rows; table() and
save_csv() print and save them (ps2_check.py --speed --save FILE).
"""

import csv
import re
import time

import perdia_link

KBD_SHIFT, KBD_CTRL, KBD_ALT = 1, 2, 4          # the modifiers' bits (kernel/drivers/kbd.inc, KBD_MOD_*)
# The keys the workloads type: (key code, character) as the keyboard's events give them (set 1 scan codes).
SCAN = {"e": 0x12, "c": 0x2E, "h": 0x23, "o": 0x18, "l": 0x26, " ": 0x39, "\r": 0x1C, "r": 0x13, "q": 0x10,
        "1": 0x02, "2": 0x03, "esc": 0x01, "left": 0x4B}
CHAR = {"\r": 13, "esc": 27, "left": 0}
KINDS = ("key", "bind", "pointer", "flush", "open", "gopen", "move", "close", "anim", "bar", "wall", "gdraw",
         "pass")
KEYS_A_LINE = 4                  # keys in one "wmstat -k" (the shell passes a program at most 16 words)
IDLE_PROGRAMS = ("snake", "mandel", "btop", "clock", "launch", "[float] calc")
COLUMNS = ("workload", "ms", "max_ms", "count", "video_writes", "video_reads", "cpu_program_pct", "cpu_wm_pct",
           "cpu_idle_pct", "detail")
TABLE_RE = re.compile(r"^(\w+)\s+(\d+)\s+([\d.]+)\s+([\d.]+)\s+([\d.]+)\s+(\d+)\s+(\d+)\s*$")
TOTALS_RE = re.compile(r"cells (\d+), rows scrolled (\d+), keys lost (\d+), video bytes written (\d+), read (\d+)")
CPU_RE = re.compile(r"^\s*(\d+) (\S+)\s+(\d+)\s+([\d.]+)%\s*$")
REAL_RE = re.compile(r"real (\d+\.\d+) ms")
BLKSTAT_RE = re.compile(r"lookups: (\d+) hits, (\d+) misses.*disk: +(\d+) reads, (\d+) sectors", re.S)


class SpeedError(Exception):
    """A workload that could not be measured (what the machine printed is in the message)."""


def key(name, mods=0):
    """A key as "@key" takes it: "A M", A = key code * 256 + character."""
    char = CHAR.get(name, ord(name) if len(name) == 1 else 0)
    return f"{SCAN[name] * 256 + char} {mods}"


def parse_stat(output):
    """wmstat's table as {kind: {count, total, mean, max, writes, reads}} and its totals as a dict."""
    kinds = {}
    for line in output.replace("\r", "").split("\n"):
        found = TABLE_RE.match(line)
        if found and found.group(1) in KINDS:
            count, total, mean, longest, writes, reads = found.groups()[1:]
            kinds[found.group(1)] = dict(count=int(count), total=float(total), mean=float(mean), max=float(longest),
                                         writes=int(writes), reads=int(reads))
    totals = TOTALS_RE.search(output)
    if len(kinds) != len(KINDS) or not totals:
        raise SpeedError(f"wmstat: {output.strip()[-200:]}")
    cells, rows, lost, writes, reads = (int(x) for x in totals.groups())
    return kinds, dict(cells=cells, rows=rows, lost=lost, writes=writes, reads=reads)


def parse_cpu(output):
    """wmstat -c's lines as {name: (pid, share)}; the idle time's name is "(idle)"."""
    shares = {}
    for line in output.replace("\r", "").split("\n"):
        found = CPU_RE.match(line)
        if found:
            pid, name, _, share = found.groups()
            shares[name] = (int(pid), float(share))
    return shares


def row(workload, ms=None, max_ms=None, count=None, writes=None, reads=None, cpu=(None, None, None), detail=""):
    return dict(zip(COLUMNS, (workload, ms, max_ms, count, writes, reads, *cpu, detail)))


class Speed:
    """The workloads, run over a link (perdia_link.Link) on a booted measuring floppy."""

    def __init__(self, link, qemu, idle_seconds, settle):
        self.link, self.qemu = link, qemu
        self.idle_seconds = idle_seconds
        self.settle = settle            # seconds a program is given to load and draw before it is watched
        self.rows = []

    def run(self, command, wait=None, ok=(0,)):
        output, status = self.link.run(command, wait or 300)
        if status not in ok:
            raise SpeedError(f"{command}: status {status}: {output.strip()[-200:]}")
        return output

    def stat(self, kind=None, count=1):
        """The server's counters, once it has done COUNT of KIND (wmstat -w), or now."""
        command = f"wmstat -w {kind} {count}" if kind else "wmstat"
        return parse_stat(self.run(command, 300, ok=(0, 1)))

    def keys(self, *keys):
        """Counters to 0, then keys for the server to type (KEYS_A_LINE a command: a line is short)."""
        self.run("wmstat -r")
        for first in range(0, len(keys), KEYS_A_LINE):
            self.run("wmstat -k " + " ".join(keys[first:first + KEYS_A_LINE]))

    def blkstat(self):
        """The block cache's counts (/bin/blkstat, docs/STORAGE.md): (hits, misses, reads, sectors)."""
        output = self.run("blkstat")
        found = BLKSTAT_RE.search(output.replace("\r", ""))
        if not found:
            raise SpeedError(f"blkstat: {output.strip()[-200:]}")
        return tuple(int(x) for x in found.groups())

    def timed(self, workload, command, detail=""):
        """A command at the console's shell timed by /bin/time, with what it cost the disk: the block cache's counts
        before and after (blkstat's own start, from the cache once it has run, adds a few hits)."""
        before = self.blkstat()
        output = self.run("time " + command, ok=(0, 1))
        after = self.blkstat()
        found = REAL_RE.search(output)
        if not found:
            raise SpeedError(f"time {command}: {output.strip()[-200:]}")
        hits, _, reads, sectors = (a - b for a, b in zip(after, before))
        disk = f"disk: {reads} reads, {sectors} sectors, {hits} cache hits"
        self.rows.append(row(workload, float(found.group(1)), count=1,
                             detail=(detail + "; " if detail else "") + disk))

    def span(self, workload, kinds, kind, detail=""):
        """A row from one kind's counters."""
        k = kinds[kind]
        self.rows.append(row(workload, k["mean"], k["max"], k["count"], k["writes"], k["reads"],
                             detail=detail or f"{kind} span"))

    def start(self):
        self.blkstat()                  # (blkstat itself read once, so that its own start is from the cache)
        self.timed("start: true (first)", "true")
        self.timed("start: true (again)", "true")
        self.timed("start: wmconf -e", "wmconf -e", "a program that reads /etc/wm.conf")
        self.timed("read: wc /bin/wm (35 KB)", "wc /bin/wm", "the file read through, 512 bytes a read")

    def window_server(self):
        self.run("wm &")
        began = time.monotonic()
        while True:
            try:
                kinds, _ = self.stat("open", 1)
                break
            except SpeedError:
                if time.monotonic() - began > 120:
                    raise
        self.span("wm: first terminal", kinds, "open", "exec to the shell's prompt drawn")

    def typing(self):
        text = list("echo hello") + ["\r"]
        self.keys(*(key(c) for c in text))
        kinds, totals = self.stat("key", len(text))
        self.span("typing: a key to the screen", kinds, "key",
                  f"{len(text)} keys of 'echo hello'; keys lost {totals['lost']}")

    def bind(self, workload, keys, kind, count, detail):
        self.keys(*keys)
        kinds, _ = self.stat(kind, count)
        self.span(workload, kinds, kind, detail)
        return kinds

    def flood(self):
        self.run("wmstat -r")
        self.run("wmstat -e cat /Documents/Counting-Clusters.txt")
        self.stat("open", 1)
        time.sleep(self.settle)
        kinds, totals = self.stat()
        k = kinds["flush"]
        self.rows.append(row("cat 16 KB: flushes", k["mean"], k["max"], k["count"], k["writes"], k["reads"],
                             detail=f"cells {totals['cells']}, rows scrolled {totals['rows']}, "
                                    f"first output after {kinds['open']['max']:.1f} ms"))
        self.close_focused()

    def close_focused(self):
        """Alt+Q on the focused window (the one opened last), and its close waited for."""
        self.keys(key("q", KBD_ALT))
        self.stat("close", 1)

    def idle(self):
        self.cpu_row("idle: the window server alone", None)
        for program in IDLE_PROGRAMS:
            self.run("wmstat -r")
            self.run("wmstat -e " + program)
            self.stat("open", 1)
            time.sleep(self.settle)
            name = program.split()[-1]
            self.cpu_row(f"idle: {name}", name)
            if name == "calc":
                kinds, _ = self.stat()
                self.span("calc opened (libui)", kinds, "open", "exec to the window drawn: three libraries loaded")
            self.keys(key("q", KBD_ALT))
            self.stat("close", 1)
            self.gone(name)

    def cpu_row(self, workload, name):
        shares = parse_cpu(self.run(f"wmstat -c {self.idle_seconds}", 60 + 2 * self.idle_seconds))
        program = shares.get(name, (0, 0.0))[1] if name else None
        wm = shares.get("wm", (0, 0.0))[1]
        idle = shares.get("(idle)", (0, 0.0))[1]
        others = ", ".join(f"{n} {s:.1f}%" for n, (_, s) in shares.items() if n not in (name, "wm", "(idle)"))
        self.rows.append(row(workload, cpu=(program, wm, idle),
                             detail=f"over {self.idle_seconds} s" + (f"; also {others}" if others else "")))

    def gone(self, name):
        """A program asked to close (Alt+Q) that is still there is killed."""
        time.sleep(1)
        output = self.run("ps")
        for line in output.replace("\r", "").split("\n"):
            parts = line.split()
            if len(parts) >= 5 and parts[-1] == name and parts[0].isdigit():
                self.run(f"kill -9 {parts[0]}", ok=(0, 1))

    def all(self):
        self.start()
        self.window_server()
        self.typing()
        kinds = self.bind("Alt+Enter: a terminal", [key("\r", KBD_ALT)], "open", 1, "exec to the shell's prompt drawn")
        self.rows[-1]["detail"] += f"; the bind itself {kinds['bind']['max']:.1f} ms"
        self.bind("Alt+Shift+Left: tiles swapped", [key("left", KBD_ALT | KBD_SHIFT)], "move", 1, "relayout and drawing")
        self.bind("Alt+R: the launcher", [key("r", KBD_ALT)], "open", 1, "exec to its list drawn")
        self.bind("Esc: the launcher closed", [key("esc")], "close", 1, "its window closed, what it covered drawn")
        kinds = self.bind("Alt+2, Alt+1: workspace slides", [key("2", KBD_ALT), key("1", KBD_ALT)], "bind", 2,
                          "two binds, with their animations")
        self.span("  animation steps", kinds, "anim", "one drawing of the outlines, or one push of a slide")
        self.bind("Alt+Q: a terminal closed", [key("q", KBD_ALT)], "close", 1, "wm_close and the relayout")
        self.flood()
        self.idle()
        return self.rows


def run_speed(link, qemu, idle_seconds=5, settle=None):
    """Every workload; returns the rows (dicts with COLUMNS)."""
    return Speed(link, qemu, idle_seconds, settle if settle is not None else (2 if qemu else 10)).all()


def cell(value, digits=1):
    if value is None:
        return "-"
    return f"{value:.{digits}f}" if isinstance(value, float) else str(value)


def table(rows):
    """The rows as a text table: one line a workload."""
    head = ("workload", "ms", "max ms", "n", "video W", "video R", "cpu prog %", "wm %", "idle %", "detail")
    lines = [[r["workload"], cell(r["ms"]), cell(r["max_ms"]), cell(r["count"]), cell(r["video_writes"]),
              cell(r["video_reads"]), cell(r["cpu_program_pct"]), cell(r["cpu_wm_pct"]), cell(r["cpu_idle_pct"]),
              r["detail"]] for r in rows]
    widths = [max(len(x[i]) for x in [head] + lines) for i in range(9)]
    out = []
    for cells in [head, ["-" * w for w in widths] + ["------"]] + lines:
        out.append("  ".join(c.ljust(widths[i]) if i == 0 else c.rjust(widths[i]) for i, c in enumerate(cells[:9]))
                   + "  " + cells[9])
    return "\n".join(out)


def save_csv(rows, path):
    with open(path, "w", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=COLUMNS)
        writer.writeheader()
        for r in rows:
            writer.writerow({k: ("" if v is None else v) for k, v in r.items()})
