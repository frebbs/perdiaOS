#!/usr/bin/env python3
"""tests/speed_test.py: tools/ps2_check.py --speed run against QEMU, the way it is run against the PS/2 in 86Box.

Job: the speed measurements (tools/ps2_speed.py; docs/SPEED.md) must work before the PS/2 run needs them. This boots
the measuring floppy (build/perdia_prof.img: the measuring window server and /bin/wmstat) in QEMU with 4 MB, as the
PS/2 has, COM1 on a Unix socket, runs the tool with --save, and checks the FORM of what it gives, not its numbers
(QEMU's are not the PS/2's): the exit status is 0; the table has its header and a line for every workload, in order;
the CSV has the columns and the same rows; every timed row has a time, every window server row a count and video
bytes, every idle row the CPU's shares (each 0 to 100, the idle time's among them); and the typing workload measured
each of its 11 keys alone, none lost.

Usage: speed_test.py --qemu qemu-system-i386 --image build/perdia_prof.img
"""

import argparse
import csv
import os
import pathlib
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
sys.path.insert(0, str(ROOT / "tools"))
import boot_test  # noqa: E402
import ps2_speed  # noqa: E402

TOOL = ROOT / "tools/ps2_check.py"
TIMED = ["start: true (first)", "start: true (again)", "start: wmconf -e", "read: wc /bin/wm (35 KB)"]
SPANS = ["wm: first terminal", "typing: a key to the screen", "Alt+Enter: a terminal",
         "Alt+Shift+Left: tiles swapped", "Alt+R: the launcher", "Esc: the launcher closed",
         "Alt+2, Alt+1: workspace slides", "  animation steps", "Alt+Q: a terminal closed", "cat 16 KB: flushes"]
IDLE = ["idle: the window server alone"] + [f"idle: {p.split()[-1]}" for p in ps2_speed.IDLE_PROGRAMS]
WANTED = TIMED + SPANS + IDLE[:-1] + [IDLE[-1], "calc opened (libui)"]


def number(text):
    try:
        return float(text)
    except ValueError:
        return None


def check_rows(rows, failures):
    """The CSV's rows: the workloads in order, each with the values its kind has."""
    names = [r["workload"] for r in rows]
    if names != WANTED:
        failures.append(f"workloads {names}, expected {WANTED}")
        return
    for r in rows:
        name = r["workload"]
        if name in TIMED or name in SPANS or name == "calc opened (libui)":
            if number(r["ms"]) is None or number(r["ms"]) < 0:
                failures.append(f"{name}: no time ({r['ms']!r})")
        if name in SPANS or name == "calc opened (libui)":
            if any(number(r[c]) is None for c in ("count", "video_writes", "video_reads")):
                failures.append(f"{name}: no count or video bytes: {r}")
        if name in IDLE:
            shares = [number(r[c]) for c in ("cpu_wm_pct", "cpu_idle_pct")]
            if name != IDLE[0]:
                shares.append(number(r["cpu_program_pct"]))
            if any(s is None or not 0 <= s <= 100 for s in shares):
                failures.append(f"{name}: shares {shares}")
    typing = rows[WANTED.index("typing: a key to the screen")]
    if typing["count"] != "11" or "keys lost 0" not in typing["detail"]:
        failures.append(f"typing: {typing['count']} keys measured, {typing['detail']}")


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--floppy-b", help="an image for drive B: (the applications disk)")
    args = parser.parse_args()
    failures = []
    with tempfile.TemporaryDirectory() as tmp:
        link_path = os.path.join(tmp, "link.sock")
        saved = os.path.join(tmp, "speed.csv")
        command = boot_test.qemu_command(args.qemu, args.image, 4, os.path.join(tmp, "qmp.sock"),
                                         serial=f"unix:{link_path},server=on,wait=off", floppy_b=args.floppy_b)
        qemu = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        try:
            time.sleep(1)
            done = subprocess.run([sys.executable, str(TOOL), "--port", link_path, "--speed", "--save", saved,
                                   "--timeout", "30", "--idle-seconds", "3"], capture_output=True, text=True,
                                  timeout=840)
            print(done.stdout + done.stderr)
            if done.returncode != 0:
                failures.append(f"exit status {done.returncode}")
            lines = done.stdout.splitlines()
            if not lines or not lines[0].startswith("workload") or "video W" not in lines[0]:
                failures.append("no table header")
            for name in WANTED:
                if not any(line.startswith(name + " ") for line in lines):
                    failures.append(f"no table line for {name!r}")
            if os.path.exists(saved):
                with open(saved, newline="") as stream:
                    reader = csv.DictReader(stream)
                    if tuple(reader.fieldnames or ()) != ps2_speed.COLUMNS:
                        failures.append(f"CSV columns {reader.fieldnames}")
                    else:
                        check_rows(list(reader), failures)
            else:
                failures.append("--save wrote no file")
        finally:
            qemu.kill()
            output = qemu.communicate()[0].decode("utf-8", "replace")
    if failures:
        print("FAIL: " + "; ".join(failures))
        if output.strip():
            print("--- QEMU ---\n" + output)
        return 1
    print("speed: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
