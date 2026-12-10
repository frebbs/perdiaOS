#!/usr/bin/env python3
"""tools/perdia_link.py: drive a running perdiaOS machine over its serial link (COM1): commands and files.

Job: the development host's end of the serial link (docs/LINK.md). It connects to the machine's COM1, as 86Box or
QEMU make it reachable (tools/run-86box.sh --link, tools/run-qemu.sh --link), and
  run CMD        types CMD at the shell on tty1, prints what the command printed, and exits with its status (read by
                 typing "echo __rc=$?" after it, as the shell keeps the last program's status in $?)
  put LOCAL REMOTE   sends a file: types "rx REMOTE" and is the YMODEM sender (/bin/rx receives it; only /tmp can be
                 written)
  get REMOTE LOCAL   fetches a file: types "tx REMOTE" and is the YMODEM receiver (/bin/tx sends it)
  shell          passes this terminal's keys to the machine and its output back, until Ctrl+]
YMODEM (user/ymodem/ymodem.inc): blocks of 1024 bytes with a CRC-16, each answered ACK or NAK, a block 0 with the
file's name and length first, two CANs to cancel. The Python standard library is all it needs: a Unix socket
(QEMU's -serial unix:...), a TCP socket, or a terminal device (86Box's pseudoterminal) opened with termios.

As a module:
    from perdia_link import Link
    with Link("build/link.sock") as link:
        output, status = link.run("ls /tmp")
        link.put("notes.txt", "/tmp/notes.txt")

Usage: perdia_link.py [--port TARGET] [--timeout S] run CMD... | put LOCAL REMOTE | get REMOTE LOCAL | shell
TARGET is unix:PATH, tcp:HOST:PORT, or a path (a socket, or a terminal device such as /dev/pts/5); by default
$PERDIA_LINK, else build/link.sock (QEMU) if it exists, else build/86box-com1 (86Box).
"""

import argparse
import os
import pathlib
import re
import select
import socket
import stat
import sys
import termios
import time
import tty

ROOT = pathlib.Path(__file__).resolve().parent.parent
SOH, STX, EOT, ACK, NAK, CAN, CRC = 0x01, 0x02, 0x04, 0x06, 0x15, 0x18, ord("C")
PAD = 0x1A
BLOCK, BLOCK_1K = 128, 1024
RETRIES = 10
BLOCK_WAIT = 3.0                # seconds for an answer to a block (perdiaOS's own waits are one second)
QUIET = 0.15                    # seconds of silence after a prompt before it counts as the prompt
PROMPT = re.compile(rb"(?:^|\r\n)[^\r\n]*\$ $")
STATUS = re.compile(rb"__rc=(\d+)\r\n")
CTRL_U = b"\x15"                # the line editor's "kill": clears what is typed
LEAVE = 0x1D                    # Ctrl+]: leaves "shell"


class LinkError(Exception):
    """The machine did not answer as the protocol says, or a command could not be started."""


def crc16(data, crc=0):
    """CRC-16/XMODEM (polynomial 1021h, start 0), as lib/crc16.inc works it out."""
    for byte in data:
        crc ^= byte << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


TYPE_PACE = 0.002       # seconds after each typed byte on a terminal device (86Box): see Link.__init__
DATA_PACE = 0.002       # seconds after each byte of a file block (1.5 ms worked, 1 ms lost bytes)


def default_target():
    """$PERDIA_LINK, else QEMU's socket if there is one, else 86Box's pseudoterminal link."""
    if os.environ.get("PERDIA_LINK"):
        return os.environ["PERDIA_LINK"]
    qemu = ROOT / "build/link.sock"
    return str(qemu) if qemu.exists() else str(ROOT / "build/86box-com1")


class Link:
    """A connection to a perdiaOS machine's COM1. TIMEOUT bounds each wait for the machine (seconds). The test
    hooks make a transfer misbehave on purpose: CORRUPT_BLOCK n changes a byte of data block n once (put: in the block
    sent; get: in the block received), CANCEL_AFTER n cancels a put after n data blocks."""

    def __init__(self, target=None, timeout=10.0, corrupt_block=None, cancel_after=None, type_pace=None,
                 data_pace=None):
        self.timeout = timeout
        self.corrupt_block = corrupt_block
        self.cancel_after = cancel_after
        self.small_blocks = 0           # data blocks of 128 received (tx sends them after a split, and for a short end)
        self.corrupt_times = 1          # how many times the block is damaged (get: tx splits a block damaged three times)
        self.buffer = bytearray()
        self.retries = 0                # blocks sent or asked for again, in the last transfer
        self.sock = None
        self.fd = None
        self._connect(target or default_target())
        # PACING. 86Box's serial passthrough hands the guest's UART every byte the moment it comes, with no regard for
        # the baud rate and no flow control; the PS/2's 16450 holds one byte, so a burst overruns it. Measured
        # 2026-12-07 on the Model 30-286 at 16 MHz: typed text (echoed and drawn by the terminal) needs 2 ms a byte;
        # file data (read raw by rx) needs DATA_PACE. QEMU's socket paces itself and gets none.
        paced = self.fd is not None
        self.type_pace = TYPE_PACE if type_pace is None and paced else (type_pace or 0.0)
        self.data_pace = DATA_PACE if data_pace is None and paced else (data_pace or 0.0)

    def _connect(self, target):
        if target.startswith("tcp:"):
            host, port = target[4:].rsplit(":", 1)
            self.sock = socket.create_connection((host, int(port)), self.timeout)
        else:
            path = target[5:] if target.startswith("unix:") else target
            deadline = time.monotonic() + self.timeout
            while True:
                try:
                    mode = os.stat(path).st_mode
                    break
                except FileNotFoundError:
                    if time.monotonic() > deadline:
                        raise LinkError(f"{path}: no such socket or terminal (is the machine started with --link?)")
                    time.sleep(0.05)
            if target.startswith("unix:") or stat.S_ISSOCK(mode):
                self.sock = socket.socket(socket.AF_UNIX)
                self.sock.connect(path)
            else:
                self.fd = os.open(path, os.O_RDWR | os.O_NOCTTY)
                tty.setraw(self.fd)
                attrs = termios.tcgetattr(self.fd)
                attrs[4] = attrs[5] = termios.B115200
                termios.tcsetattr(self.fd, termios.TCSANOW, attrs)
        if self.sock:
            self.sock.setblocking(False)

    def close(self):
        if self.sock:
            self.sock.close()
        if self.fd is not None:
            os.close(self.fd)

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def fileno(self):
        return self.sock.fileno() if self.sock else self.fd

    # Bytes, both ways.
    def write(self, data, pace=None):
        """Write bytes; on a terminal device each is followed by PACE seconds (typing's pace unless given)."""
        pace = self.type_pace if pace is None else pace
        if self.sock:
            self.sock.setblocking(True)
            self.sock.sendall(data)
            self.sock.setblocking(False)
        elif pace:
            for byte in data:
                os.write(self.fd, bytes((byte,)))
                until = time.perf_counter() + pace
                while time.perf_counter() < until:
                    pass
        else:
            view = memoryview(data)
            while view:
                view = view[os.write(self.fd, view):]

    def _fill(self, wait):
        """Read what has come into the buffer, waiting at most WAIT seconds for something. False when nothing came."""
        ready, _, _ = select.select([self.fileno()], [], [], max(wait, 0))
        if not ready:
            return False
        try:
            chunk = self.sock.recv(65536) if self.sock else os.read(self.fd, 65536)
        except BlockingIOError:
            return False
        if not chunk:
            raise LinkError("the machine closed the link")
        self.buffer.extend(chunk)
        return True

    def read_byte(self, wait):
        """The next byte, or None when none comes within WAIT seconds."""
        if not self.buffer and not self._fill(wait):
            return None
        byte = self.buffer[0]
        del self.buffer[0]
        return byte

    def read_exact(self, count, wait):
        """COUNT bytes, or None when the line is silent for WAIT seconds first."""
        while len(self.buffer) < count:
            if not self._fill(wait):
                return None
        data = bytes(self.buffer[:count])
        del self.buffer[:count]
        return data

    def take(self, pattern, wait=None):
        """Read until the regular expression PATTERN (bytes) matches what has come; return all of it up to the match's
        end, and the match."""
        deadline = time.monotonic() + (self.timeout if wait is None else wait)
        while True:
            found = re.search(pattern, bytes(self.buffer))  # (a copy: the match must outlive the buffer's change)
            if found:
                data = bytes(self.buffer[:found.end()])
                del self.buffer[:found.end()]
                return data, found
            if time.monotonic() > deadline:
                raise LinkError(f"waited for {pattern!r}; got {bytes(self.buffer)[-200:]!r}")
            self._fill(deadline - time.monotonic())

    def drain(self, quiet=QUIET):
        """Read and drop everything until the line has been silent for QUIET seconds."""
        self.buffer.clear()
        while self._fill(quiet):
            self.buffer.clear()

    def prompt(self, wait=None):
        """Read up to the shell's prompt ("$ ", or "/dir$ "), followed by a silence; return what came before it (with
        the newline that ended it)."""
        deadline = time.monotonic() + (self.timeout if wait is None else wait)
        while True:
            if PROMPT.search(self.buffer) and not self._fill(QUIET):
                data = bytes(self.buffer)
                self.buffer.clear()
                start = PROMPT.search(data).start()
                return data[:start + 2] if data.startswith(b"\r\n", start) else data[:start]  # (its last newline kept)
            if time.monotonic() > deadline:
                raise LinkError(f"no prompt; got {bytes(self.buffer)[-200:]!r}")
            self._fill(min(QUIET, max(deadline - time.monotonic(), 0)))

    # The shell.
    def sync(self, wait=None):
        """Make sure the shell is at its prompt with an empty line: clear the line, press Enter, wait for the prompt."""
        self.drain()
        self.write(CTRL_U + b"\r")
        self.prompt(wait)

    def type_line(self, line):
        """Type a command line and read its echo back."""
        if "\r" in line or "\n" in line:
            raise LinkError("a command is one line")
        data = line.encode("ascii")
        self.write(data + b"\r")
        self.take(re.escape(data) + rb"\r\n")

    def status(self):
        """The last command's exit status: "echo __rc=$?" typed at the prompt."""
        self.type_line("echo __rc=$?")
        _, found = self.take(STATUS)
        self.prompt()
        return int(found.group(1))

    def run(self, command, wait=None):
        """Run a command line; return (what it printed, as text, its exit status)."""
        self.sync()
        self.type_line(command)
        output = self.prompt(wait)
        return output.decode("cp437"), self.status()

    # YMODEM, sending.
    def _block(self, number, data):
        size = BLOCK if len(data) <= BLOCK else BLOCK_1K
        data = data.ljust(size, bytes([PAD]) if number else b"\0")
        return bytes([SOH if size == BLOCK else STX, number & 0xFF, 0xFF - (number & 0xFF)]) + data + \
            crc16(data).to_bytes(2, "big")

    def _send_block(self, block, damaged=None):
        """Send a block until it is answered ACK (a "C" in the meantime is passed over)."""
        for attempt in range(RETRIES):
            self.write(damaged if damaged and attempt == 0 else block, self.data_pace)
            if attempt:
                self.retries += 1
            while True:
                answer = self.read_byte(BLOCK_WAIT)
                if answer == ACK:
                    return
                if answer == CAN and self.read_byte(1.0) == CAN:
                    raise LinkError("cancelled by the receiver")
                if answer in (NAK, None):
                    break
        raise LinkError("no ACK for a block")

    def _wait_crc(self):
        for _ in range(RETRIES):
            answer = self.read_byte(BLOCK_WAIT)
            if answer == CRC:
                return
            if answer == CAN and self.read_byte(1.0) == CAN:
                raise LinkError("cancelled by the receiver")
        raise LinkError("the receiver did not ask for blocks")

    def _start(self, command, first_wait):
        """Type a transfer's command; return its program's first byte, or raise with what it printed instead."""
        self.sync()
        self.type_line(command)
        first = first_wait()
        if first is None or first not in (CRC, SOH, STX):
            if first is not None:
                self.buffer[0:0] = bytes([first])   # (the message's first byte, back in front)
            text, _ = self.take(rb"(?s).*?(?=\r\n[^\r\n]*\$ )", self.timeout)
            self.sync()                     # (any "C" typed meanwhile is cleared from the line)
            raise LinkError(f"{command}: {text.decode('cp437').strip()}")
        return first

    def _send_file(self, local):
        """Send one file: block 0, the blocks, EOT, then wait for the receiver's "C" that asks for the next block 0.
        Returns the file's length, or None when the test hook cancelled it."""
        data = pathlib.Path(local).read_bytes()
        header = pathlib.PurePath(local).name.encode() + b"\0" + str(len(data)).encode() + b"\0"
        self._send_block(self._block(0, header))
        self._wait_crc()
        for number, offset in enumerate(range(0, len(data), BLOCK_1K), 1):
            if self.cancel_after is not None and number > self.cancel_after:
                self.write(bytes([CAN]) * 5)
                self.prompt()
                return None
            block = self._block(number, data[offset:offset + BLOCK_1K])
            damaged = None
            if number == self.corrupt_block:
                damaged = bytearray(block)
                damaged[3 + 7] ^= 0x55              # one byte of the data, once
                damaged = bytes(damaged)
            self._send_block(block, damaged)
        for _ in range(RETRIES):
            self.write(bytes([EOT]))
            if self.read_byte(BLOCK_WAIT) == ACK:
                break
        else:
            raise LinkError("no ACK for EOT")
        self._wait_crc()
        return len(data)

    def put(self, local, remote):
        """Send the file LOCAL to REMOTE on the machine. Returns (rx's exit status, bytes per second)."""
        self.retries = 0
        self._start(f"rx {remote}", lambda: self.read_byte(self.timeout))
        began = time.monotonic()
        length = self._send_file(local)
        if length is None:
            return self.status(), 0
        self._send_block(self._block(0, b""))
        speed = length / max(time.monotonic() - began, 1e-6)
        self.prompt()
        return self.status(), speed

    def put_many(self, locals_, remote_dir):
        """Send the files LOCALS as one batch into the directory REMOTE_DIR (rx makes each under its own name).
        Returns rx's exit status."""
        self.retries = 0
        self._start(f"rx {remote_dir}", lambda: self.read_byte(self.timeout))
        for local in locals_:
            self._send_file(local)
        self._send_block(self._block(0, b""))
        self.prompt()
        return self.status()

    # YMODEM, receiving.
    def _receive_block(self, first):
        """The rest of a block whose first byte was FIRST: (number, data), or None when it was bad."""
        size = BLOCK if first == SOH else BLOCK_1K
        rest = self.read_exact(2 + size + 2, BLOCK_WAIT)
        if rest is not None and rest[0] and rest[0] == self.corrupt_block:
            self.corrupt_times -= 1
            if self.corrupt_times <= 0:
                self.corrupt_block = None           # the test hook: one byte changed on the way, once (or n times)
            rest = bytearray(rest)
            rest[2 + 7] ^= 0x55
        if rest is None or rest[0] != 0xFF - rest[1] or crc16(rest[2:2 + size]) != int.from_bytes(rest[-2:], "big"):
            self.drain(0.3)
            return None
        if first == SOH and rest[0]:
            self.small_blocks += 1                  # (a block of 128 that is not block 0)
        return rest[0], rest[2:2 + size]

    def _next_block(self, ask):
        """Read blocks (answering a bad one NAK) until a good one, or EOT: (number, data), or "EOT"."""
        for _ in range(RETRIES):
            first = self.read_byte(BLOCK_WAIT)
            if first == EOT:
                return "EOT"
            if first == CAN and self.read_byte(1.0) == CAN:
                raise LinkError("cancelled by the sender")
            if first in (SOH, STX):
                block = self._receive_block(first)
                if block:
                    return block
            self.retries += 1
            self.write(bytes([ask]))
        raise LinkError("too many bad blocks")

    def _ask_for_blocks(self):
        """Send "C" until the sender answers: its first byte, or None."""
        for _ in range(int(self.timeout / 0.25) + 1):
            self.write(bytes([CRC]))
            byte = self.read_byte(0.25)
            if byte is not None:
                return byte
        return None

    def _receive_file(self, block):
        """Take a file whose block 0 is BLOCK: its data, cut to the length block 0 gives, and the next block (the
        next file's block 0, or the empty one: a block; or "EOT" when the sender stopped)."""
        length = block[1].split(b"\0")[1:2]
        length = int(length[0].split()[0]) if length and length[0].strip() else None
        self.write(bytes([ACK, CRC]))
        data = bytearray()
        expected = 1
        while True:
            block = self._next_block(NAK)
            if block == "EOT":
                self.write(bytes([ACK, CRC]))
                break
            number, payload = block
            if number == expected:
                data.extend(payload)
                expected = (expected + 1) & 0xFF
            elif number != (expected - 1) & 0xFF:
                self.write(bytes([CAN]) * 5)
                raise LinkError(f"block {number} out of order")
            self.write(bytes([ACK]))
        if length is not None:
            del data[length:]
        return data

    def get(self, remote, local):
        """Fetch the file REMOTE from the machine into LOCAL. Returns (tx's exit status, bytes per second)."""
        self.retries = 0
        first = self._start(f"tx {remote}", self._ask_for_blocks)
        began = time.monotonic()
        block = self._receive_block(first) if first in (SOH, STX) else None
        if not block or block[0] != 0:
            block = self._next_block(CRC)
        data = self._receive_file(block)
        final = self._next_block(CRC)
        if final != "EOT":
            self.write(bytes([ACK]))
        pathlib.Path(local).write_bytes(data)
        speed = len(data) / max(time.monotonic() - began, 1e-6)
        self.prompt()
        return self.status(), speed

    def get_many(self, remotes, local_dir):
        """Fetch the files REMOTES as one batch (tx REMOTES) into the directory LOCAL_DIR, each under its own name.
        Returns (tx's exit status, the names received)."""
        self.retries = 0
        first = self._start("tx " + " ".join(remotes), self._ask_for_blocks)
        block = self._receive_block(first) if first in (SOH, STX) else None
        if not block or block[0] != 0:
            block = self._next_block(CRC)
        names = []
        while block != "EOT" and block[1].split(b"\0")[0]:
            name = block[1].split(b"\0")[0].decode()
            data = self._receive_file(block)
            pathlib.Path(local_dir, name).write_bytes(data)
            names.append(name)
            block = self._next_block(CRC)
        if block != "EOT":
            self.write(bytes([ACK]))
        self.prompt()
        return self.status(), names

    # By hand.
    def shell(self):
        """This terminal's keys to the machine, its output here, until Ctrl+]."""
        stdin = sys.stdin.fileno()
        saved = termios.tcgetattr(stdin) if os.isatty(stdin) else None
        print("perdia-link: connected; Ctrl+] leaves", file=sys.stderr)
        try:
            if saved:
                tty.setraw(stdin)
            while True:
                ready, _, _ = select.select([stdin, self.fileno()], [], [])
                if self.fileno() in ready:
                    self._fill(0)
                    os.write(sys.stdout.fileno(), bytes(self.buffer))
                    self.buffer.clear()
                if stdin in ready:
                    keys = os.read(stdin, 1024)
                    if not keys or LEAVE in keys:
                        return
                    self.write(keys.replace(b"\n", b"\r"))
        finally:
            if saved:
                termios.tcsetattr(stdin, termios.TCSADRAIN, saved)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--port", help="unix:PATH, tcp:HOST:PORT, or a socket or terminal path")
    parser.add_argument("--timeout", type=float, default=10.0, help="seconds to wait for the machine")
    parser.add_argument("--corrupt-block", type=int, help=argparse.SUPPRESS)   # test hooks (tests/link_test.py)
    parser.add_argument("--cancel-after", type=int, help=argparse.SUPPRESS)
    parser.add_argument("--type-pace", type=float, help="seconds after each typed byte (86Box: %g)" % TYPE_PACE)
    parser.add_argument("--data-pace", type=float, help="seconds after each byte of a file block (86Box: %g)" % DATA_PACE)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("run").add_argument("words", nargs=argparse.REMAINDER)
    put = commands.add_parser("put")
    put.add_argument("local")
    put.add_argument("remote")
    get = commands.add_parser("get")
    get.add_argument("remote")
    get.add_argument("local")
    commands.add_parser("shell")
    args = parser.parse_args()
    try:
        with Link(args.port, args.timeout, args.corrupt_block, args.cancel_after, args.type_pace,
                  args.data_pace) as link:
            if args.command == "run":
                output, status = link.run(" ".join(args.words))
                sys.stdout.write(output.replace("\r\n", "\n"))
                return status
            if args.command == "shell":
                link.shell()
                return 0
            if args.command == "put":
                status, speed = link.put(args.local, args.remote)
            else:
                status, speed = link.get(args.remote, args.local)
            print(f"perdia-link: {args.command}: status {status}, {speed:.0f} bytes/s, {link.retries} retries",
                  file=sys.stderr)
            return status
    except (LinkError, OSError) as error:
        print(f"perdia-link: {error}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    sys.exit(main())
