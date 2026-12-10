#!/usr/bin/env python3
"""tests/fdc_test.py: the floppy driver's read errors and its motor, which the ordinary boot tests cannot show.

Job: two checks of kernel/storage/fdc.inc, each a boot_test.py run with something added:
  --bad-cluster NAME   boot a copy of the image in which the FAT sends the root file NAME's second cluster past
                       the disk's last sector: the controller cannot find it, the driver tries again (reset,
                       recalibrate) and gives up with EIO, which the program reading the file reports.
  --motor-off          run QEMU with its trace of the controller's ports (fdc_ioport_write) and check, once the
                       steps are done, that the last floppy command was followed by a write to the DOR that
                       switches every motor off and keeps the controller running: the timer's idle switch-off.
The other arguments (--qemu, --image and the steps) go to boot_test.py as they are.

Usage: fdc_test.py --bad-cluster README.TXT --qemu qemu-system-i386 --image build/perdia.img --expect ... [...]
"""

import argparse
import os
import pathlib
import re
import shlex
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
DOR, FIFO = 2, 5                       # the controller's registers, as offsets from 3F0h
DOR_RUN, DOR_MOTORS = 0x04, 0xF0
TRACE = re.compile(r"fdc_ioport_write write reg 0x([0-9a-f]+) val 0x([0-9a-f]+)")


def bad_cluster_image(image, name):
    """A copy of IMAGE in which root file NAME's first cluster links to a cluster past the end of the disk."""
    disk = bytearray(image)
    sector = int.from_bytes(disk[11:13], "little")
    per_cluster, reserved, fats = disk[13], int.from_bytes(disk[14:16], "little"), disk[16]
    root_entries = int.from_bytes(disk[17:19], "little")
    total = int.from_bytes(disk[19:21], "little")
    per_fat = int.from_bytes(disk[22:24], "little")
    root = (reserved + fats * per_fat) * sector
    data = root // sector + root_entries * 32 // sector
    wanted = name.upper().split(".")
    wanted = (wanted[0].ljust(8) + (wanted[1] if len(wanted) > 1 else "").ljust(3)).encode()
    for entry in range(root_entries):
        at = root + entry * 32
        if disk[at:at + 11] == wanted:
            first = int.from_bytes(disk[at + 26:at + 28], "little")
            break
    else:
        sys.exit(f"fdc_test: no {name} in the root directory")
    beyond = (total - data) // per_cluster + 2 + 64    # 64 clusters past the last one: off the disk's last cylinder
    for fat in range(fats):
        at = (reserved + fat * per_fat) * sector + first * 3 // 2
        word = int.from_bytes(disk[at:at + 2], "little")
        word = (word & 0x000F) | beyond << 4 if first & 1 else (word & 0xF000) | beyond
        disk[at:at + 2] = word.to_bytes(2, "little")
    return bytes(disk)


def motor_switched_off(trace):
    """True when, after the last command byte written to the FIFO, a DOR write turned every motor off and left the
    controller running."""
    writes = [(int(reg, 16), int(val, 16)) for reg, val in TRACE.findall(trace)]
    last_command = max((i for i, (reg, _) in enumerate(writes) if reg == FIFO), default=-1)
    return any(reg == DOR and val & DOR_MOTORS == 0 and val & DOR_RUN for reg, val in writes[last_command + 1:])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--bad-cluster", metavar="NAME")
    parser.add_argument("--motor-off", action="store_true")
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    args, steps = parser.parse_known_args()

    with tempfile.TemporaryDirectory() as tmp:
        image, qemu, trace = args.image, args.qemu, os.path.join(tmp, "trace.log")
        if args.bad_cluster:
            image = os.path.join(tmp, "bad.img")
            pathlib.Path(image).write_bytes(bad_cluster_image(pathlib.Path(args.image).read_bytes(), args.bad_cluster))
        if args.motor_off:
            qemu = os.path.join(tmp, "qemu-traced")           # QEMU with the trace on, its stderr into a file
            pathlib.Path(qemu).write_text(
                f'#!/bin/sh\nexec {shlex.quote(args.qemu)} -trace fdc_ioport_write "$@" 2>>{shlex.quote(trace)}\n')
            os.chmod(qemu, 0o755)
        command = [sys.executable, str(HERE / "boot_test.py"), "--qemu", qemu, "--image", image] + steps
        if subprocess.run(command).returncode != 0:
            return 1
        if args.motor_off and not motor_switched_off(pathlib.Path(trace).read_text()):
            print("FAIL: the motor was not switched off after the last read")
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
