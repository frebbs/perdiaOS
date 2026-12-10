#!/usr/bin/env python3
"""tests/ps2_check_test.py: tools/ps2_check.py run against QEMU, the way it is run against the PS/2 in 86Box.

Job: the end-of-batch tool (tools/ps2_check.py: every check that needs no hands, over the serial link, in a table) must
work before the 86Box run needs it. This boots the image in QEMU as tests/link_test.py does (COM1 on a Unix socket),
with 2 MB of memory (the window server's benchmarks need them), a Sound Blaster 16 playing into no audio device and an
NE2000 card on QEMU's user-mode network (the machine tools/run-qemu.sh --link --net gives) and a blank hard disk of
the PS/2's geometry on the ATA channel (for the hda row: QEMU has no XTA controller), runs the tool, and checks
its table: every check is there, none FAILs, the ones QEMU cannot make (segment limits, the library's write protection)
are skipped and every other is ok, and the exit status is 0. A second run with --only checks that the options select.

Usage: ps2_check_test.py --qemu qemu-system-i386 --image build/perdia.img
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
import boot_test  # noqa: E402

TOOL = ROOT / "tools/ps2_check.py"
SKIPPED_ON_QEMU = {"segv limit", "segv lib"}
EXTRA = ["-netdev", "user,id=n0", "-device", "ne2k_isa,netdev=n0,iobase=0x300,irq=9",
         "-audiodev", "none,id=snd", "-device", "sb16,audiodev=snd"]


def rows_of(output):
    """The table's rows as {check: result}: the lines between the header's rule and the summary."""
    lines = output.splitlines()
    start = next(i for i, line in enumerate(lines) if line.startswith("-----")) + 1
    rows = {}
    for line in lines[start:]:
        if line.startswith("ps2_check:"):
            break
        parts = line.split("  ")
        cells = [cell.strip() for cell in parts if cell.strip()]
        for result in ("ok", "FAIL", "skip"):
            if result in cells:
                rows[cells[0]] = result
    return rows


def run_tool(port, *options, timeout=600):
    done = subprocess.run([sys.executable, str(TOOL), "--port", port, *options], capture_output=True, text=True,
                          timeout=timeout)
    print(done.stdout + done.stderr)
    return done


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--floppy-b", help="an image for drive B: (the applications disk)")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        link_path = os.path.join(tmp, "link.sock")
        hda = os.path.join(tmp, "hda.img")
        cylinders, heads, sectors = boot_test.HDA_GEOMETRY
        with open(hda, "wb") as f:
            f.truncate(cylinders * heads * sectors * 512)
        command = boot_test.qemu_command(args.qemu, args.image, 2, os.path.join(tmp, "qmp.sock"),
                                         serial=f"unix:{link_path},server=on,wait=off", hda=hda,
                                         floppy_b=args.floppy_b) + EXTRA
        qemu = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        failures = []
        try:
            time.sleep(1)
            done = run_tool(link_path, "--timeout", "30")
            rows = rows_of(done.stdout)
            if done.returncode != 0:
                failures.append(f"exit status {done.returncode}")
            wanted = ["uname", "fetch", "segv limit", "segv lib", "fptest", "fcalc", "mixer", "play -n", "mousetest",
                      "netd + ping", "put and get", "cache", "hda", "mandel 1", "btop 5", "demo -f"]
            for name in wanted:
                want = "skip" if name in SKIPPED_ON_QEMU else "ok"
                if rows.get(name) != want:
                    failures.append(f"{name}: {rows.get(name)}, expected {want}")
            done = run_tool(link_path, "--only", "uname,put and get", "--put-size", "300", "--timeout", "30")
            if rows_of(done.stdout).keys() != {"uname", "put and get"} or done.returncode != 0:
                failures.append(f"--only: {rows_of(done.stdout)}, exit {done.returncode}")
            done = run_tool(link_path, "--only", "nosuchcheck")
            if done.returncode == 0:
                failures.append("--only with an unknown name was accepted")
        finally:
            qemu.kill()
            output = qemu.communicate()[0].decode("utf-8", "replace")
        if failures:
            print("FAIL: " + "; ".join(failures))
            if output.strip():
                print("--- QEMU ---\n" + output)
            return 1
    print("ps2_check: passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
