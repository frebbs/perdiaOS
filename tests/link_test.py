#!/usr/bin/env python3
"""tests/link_test.py: the serial link's tests: commands and files moved over COM1 by tools/perdia_link.py.

Job: boot the image in QEMU as tests/boot_test.py does (its qemu_command), but with COM1 on a Unix socket instead of
stdio, and drive the machine through the link's own module (tools/perdia_link.py), as a script on the development
host would; QMP stays connected for the keyboard and the screen. One SCENARIO per ctest test:
  run        "echo hi" gives "hi" and status 0; "false" gives status 1; /dev/ttyS0 is listed
  files      a file of random bytes (every value, 1Ah, 00h, CR, LF, Ctrl+C and CAN among them) goes to /tmp by put
             and comes back by get, byte for byte; ls -l shows its length; a floppy file (/etc/motd) comes back as
             the disk has it; a larger file measures the speed both ways (printed)
  retry      a byte changed in one block on the way, once each way (the link's test hooks): the block is sent again,
             and the file still arrives intact
  cancel     the host cancels a put after one block: rx stops with status 1 and says so, and the console (COM1 and
             the screen) works again
  interrupt  rx waits for a sender that never comes; Ctrl+C on the keyboard ends it (the "^C" shown on the screen
             only: the console's output stepped aside from COM1 while rx had it), and COM1 is the console's again
  batch      three files go into a directory in one put_many (rx DIR), each under its own name, and come back in one
             get_many (tx a b c); a directory and a plain file name: rx FILE takes only one file and refuses two
  split      a block of the file damaged three times on its way from tx: tx sends it again as blocks of 128
  errors     put to the read-only floppy and get of a missing file report the program's error, and the shell goes on
It passes when every check holds; it fails if QEMU stops or a check fails.

Usage: link_test.py --qemu qemu-system-i386 --image build/perdia.img SCENARIO
"""

import argparse
import os
import pathlib
import random
import subprocess
import sys
import tempfile
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
sys.path.insert(0, str(ROOT / "tests"))
import boot_test  # noqa: E402
import perdia_link  # noqa: E402

SPECIAL = bytes([0x1A, 0x00, 0x0D, 0x0A, 0x03, 0x18, 0x04, 0x01, 0x02, 0x06, 0x15, 0x43, 0x7F, 0xFF])


class Check(Exception):
    """A check that did not hold."""


def check(condition, what):
    if not condition:
        raise Check(what)


def test_data(size, seed):
    """SIZE bytes: every byte value, the protocol's own bytes, and random ones."""
    rng = random.Random(seed)
    data = bytes(range(256)) + SPECIAL * 8 + bytes(rng.randrange(256) for _ in range(size))
    return data[:size]


def round_trip(link, tmp, name, data, **hooks):
    """put DATA to /tmp/NAME, get it back; returns (put's speed, get's speed, retries both ways)."""
    local = os.path.join(tmp, name)
    back = local + ".back"
    pathlib.Path(local).write_bytes(data)
    link.corrupt_block = hooks.get("corrupt_put")
    status, put_speed = link.put(local, f"/tmp/{name}")
    put_retries = link.retries
    check(status == 0, f"rx's status is {status}")
    link.corrupt_block = hooks.get("corrupt_get")
    status, get_speed = link.get(f"/tmp/{name}", back)
    check(status == 0, f"tx's status is {status}")
    got = pathlib.Path(back).read_bytes()
    if got != data:
        first = next((i for i, (a, b) in enumerate(zip(got, data)) if a != b), min(len(got), len(data)))
        raise Check(f"/tmp/{name} came back as {len(got)} bytes, not {len(data)}; first difference at {first}")
    return put_speed, get_speed, put_retries, link.retries


def scenario_run(link, qmp, tmp):
    output, status = link.run("echo hi")
    check(output == "hi\r\n" and status == 0, f"echo hi gave {output!r}, status {status}")
    _, status = link.run("false")
    check(status == 1, f"false gave status {status}")
    output, _ = link.run("ls /dev")
    check("ttyS0" in output, f"ls /dev: {output!r}")


def scenario_files(link, qmp, tmp):
    data = test_data(5000, 1)
    round_trip(link, tmp, "data.bin", data)
    output, status = link.run("ls -l /tmp")
    check(" 5000 " in output and "data.bin" in output, f"ls -l /tmp: {output!r}")
    motd = os.path.join(tmp, "motd")
    status, _ = link.get("/etc/motd", motd)
    check(status == 0 and pathlib.Path(motd).read_bytes() == (ROOT / "disk/etc/motd").read_bytes(),
          "/etc/motd came back different")
    big = test_data(32768, 2)
    put_speed, get_speed, _, _ = round_trip(link, tmp, "big.bin", big)
    print(f"speed: put {put_speed:.0f} bytes/s, get {get_speed:.0f} bytes/s (32 KB)")


def scenario_retry(link, qmp, tmp):
    data = test_data(4000, 3)
    _, _, put_retries, get_retries = round_trip(link, tmp, "retry.bin", data, corrupt_put=2, corrupt_get=3)
    check(put_retries >= 1, "put: the damaged block was not sent again")
    check(get_retries >= 1, "get: the damaged block was not asked for again")
    print(f"retries: put {put_retries}, get {get_retries}")


def scenario_batch(link, qmp, tmp):
    names = ("one.bin", "two.txt", "three.dat")
    datas = [test_data(1500, 11), b"a short file\n", test_data(3000, 12)]
    out = os.path.join(tmp, "out")
    os.mkdir(out)
    for name, data in zip(names, datas):
        pathlib.Path(tmp, name).write_bytes(data)
    status = link.put_many([os.path.join(tmp, name) for name in names], "/tmp")
    check(status == 0, f"rx /tmp (a batch) gave status {status}")
    output, _ = link.run("ls -l /tmp")
    for name, data in zip(names, datas):
        check(name in output and f" {len(data)} " in output, f"ls -l /tmp: {output!r}")
    status, got = link.get_many([f"/tmp/{name}" for name in names], out)
    check(status == 0 and got == list(names), f"tx of three files gave status {status}, files {got}")
    for name, data in zip(names, datas):
        check(pathlib.Path(out, name).read_bytes() == data, f"{name} came back different")
    # A file's own name takes one file: two are refused, and the console works after.
    try:
        link.put_many([os.path.join(tmp, names[0]), os.path.join(tmp, names[1])], "/tmp/single.bin")
        raise Check("rx FILE took two files")
    except perdia_link.LinkError:
        pass
    wait_screen(qmp, tmp, "rx: the sender has more files")
    output, _ = link.run("echo hi")
    check(output == "hi\r\n", f"after the refusal, echo hi gave {output!r}")


def scenario_split(link, qmp, tmp):
    data = test_data(4000, 5)
    local = os.path.join(tmp, "split.bin")
    back = local + ".back"
    pathlib.Path(local).write_bytes(data)
    status, _ = link.put(local, "/tmp/split.bin")
    check(status == 0, f"put gave status {status}")
    link.corrupt_block = 2
    link.corrupt_times = 3              # three tries of the block of 1024 fail: tx sends it as eight of 128
    status, _ = link.get("/tmp/split.bin", back)
    check(status == 0, f"tx's status is {status}")
    check(pathlib.Path(back).read_bytes() == data, "the file came back different after a split")
    check(link.retries >= 3, f"the damaged block was asked for {link.retries} times")
    check(link.small_blocks >= 8, f"{link.small_blocks} blocks of 128 came: the block was not split")


def scenario_cancel(link, qmp, tmp):
    local = os.path.join(tmp, "cancel.bin")
    pathlib.Path(local).write_bytes(test_data(6000, 4))
    link.cancel_after = 1
    status, _ = link.put(local, "/tmp/cancel.bin")
    link.cancel_after = None
    check(status == 1, f"rx's status after a cancel is {status}")
    wait_screen(qmp, tmp, "rx: cancelled by the sender")
    output, _ = link.run("echo hi")     # (a built-in command: $? stays rx's)
    check(output == "hi\r\n", f"after the cancel, echo hi gave {output!r}")


def scenario_interrupt(link, qmp, tmp):
    link.sync()
    link.type_line("rx /tmp/never.bin")
    time.sleep(1.5)                     # rx has COM1 and asks for blocks ("C" each second)
    qmp.execute("send-key", keys=[{"type": "qcode", "data": "ctrl"}, {"type": "qcode", "data": "c"}])
    output = link.prompt()
    wait_screen(qmp, tmp, "rx /tmp/never.bin\n^C")
    # The "^C" is shown while rx still has COM1 (it is taken as rx ends, before its files are closed): it goes to the
    # screen only, and COM1 has carried nothing but rx's "C"s; the console's output to COM1 stepped aside.
    check(b"^C" not in output and not output.replace(b"C", b"").strip(), f"COM1 during rx: {output!r}")
    check(link.status() == 130, "rx did not end by SIGINT")
    output, status = link.run("echo hi")
    check(output == "hi\r\n", f"after Ctrl+C, echo hi gave {output!r}")


def scenario_errors(link, qmp, tmp):
    local = os.path.join(tmp, "small.bin")
    pathlib.Path(local).write_bytes(b"small")
    for action, message in ((lambda: link.put(local, "/etc/new.bin"), "rx: /etc/new.bin: Read-only file system"),
                            (lambda: link.get("/etc/nope", os.path.join(tmp, "nope")),
                             "tx: /etc/nope: No such file or directory")):
        try:
            action()
            raise Check(f"no error: {message}")
        except perdia_link.LinkError as error:
            check(message in str(error), f"the error was {error}, not {message!r}")
    output, status = link.run("echo still here")
    check(output == "still here\r\n", f"after the errors, echo gave {output!r}")


def scenario_exec(link, qmp, tmp):
    """A program sent over the link runs from /tmp (execve takes a regular file of any file system)."""
    program = ROOT / "build/bin/hello"
    status, _ = link.put(str(program), "/tmp/hello")
    check(status == 0, f"put /bin/hello to /tmp: status {status}")
    output, status = link.run("/tmp/hello")
    check("Hello" in output and status == 0, f"/tmp/hello ran: {output!r}, status {status}")


def wait_screen(qmp, tmp, text, wait=5.0):
    deadline = time.monotonic() + wait
    while text not in boot_test.screen_text(qmp, tmp, boot_test.GRID):
        if time.monotonic() > deadline:
            raise Check(f"{text!r} is not on the screen")
        time.sleep(0.05)


SCENARIOS = {name[len("scenario_"):]: function for name, function in globals().items()
             if name.startswith("scenario_")}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--floppy-b", help="an image for drive B: (the applications disk)")
    parser.add_argument("--timeout", type=float, default=30.0)
    parser.add_argument("scenario", choices=sorted(SCENARIOS))
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        qmp_path = os.path.join(tmp, "qmp.sock")
        link_path = os.path.join(tmp, "link.sock")
        command = boot_test.qemu_command(args.qemu, args.image, 1, qmp_path, floppy_b=args.floppy_b,
                                         serial=f"unix:{link_path},server=on,wait=off")
        qemu = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        failure = None
        try:
            deadline = time.monotonic() + args.timeout
            qmp = boot_test.Qmp(qmp_path, deadline)
            with perdia_link.Link(link_path, timeout=10.0) as link:
                link.sync(wait=args.timeout)    # the machine has booted: the shell answers
                SCENARIOS[args.scenario](link, qmp, tmp)
        except (Check, perdia_link.LinkError, OSError) as error:
            failure = f"{type(error).__name__}: {error}"
        finally:
            qemu.kill()
            output = qemu.communicate()[0].decode("utf-8", "replace")
        if failure:
            print("FAIL: " + failure)
            if output.strip():
                print("--- QEMU ---\n" + output)
            return 1
        print(f"link.{args.scenario}: passed")
        return 0


if __name__ == "__main__":
    sys.exit(main())
