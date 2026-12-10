#!/usr/bin/env python3
"""tests/net_test.py: boot the image in QEMU with an NE2000 card on QEMU's user-mode network, and drive it.

Job: the network's tests (docs/NETWORK.md). It is tests/boot_test.py (the same steps: --expect, --send, --screen ...)
run on a machine with a network card:
    -netdev user,id=n0 -device ne2k_isa,netdev=n0,iobase=0x300,irq=9
QEMU's user-mode network needs nothing from the host and reaches no real network unless the guest asks: it is a
small network inside QEMU, 10.0.2.0/24, with a DHCP server (it lends 10.0.2.15), a gateway that answers ping
(10.0.2.2), a name server (10.0.2.3, which passes questions on to the host's resolver) and, at 10.0.2.2, the host's
own loopback: a guest that connects to 10.0.2.2:PORT reaches 127.0.0.1:PORT here. So this script starts small
servers on the host's loopback, on ports the system picks, and puts their port numbers into the steps' text:
    {http}   an HTTP/1.0 server: /hello.txt (a line of text), /big.bin (--big bytes: "0000 the quick brown fox...\n"
             lines, numbered, so any byte lost or doubled shows), /slow.txt (sent in pieces with pauses); any other
             path gets 404
    {echo}   a TCP server that sends back whatever it receives; with --echo-log FILE what it received is written
             there when the test ends
    {dns}    a UDP name server that knows "perdia.test" (10.1.2.3) and "www.perdia.test" (a CNAME to it), and
             answers "no such name" for anything else
    {closed} a TCP port nothing listens on
    {listen} --connect-to PORT: once the guest's COM1 shows --connect-after TEXT, the script connects to the
             guest's PORT (hostfwd from a host port to 10.0.2.15:PORT), sends --connect-send TEXT, and prints
             what comes back on its own output for --connect-expect to check
With --pcap FILE every frame the card sends or receives is recorded (QEMU's filter-dump), and --pcap-has NAME
(arp, icmp, udp, tcp, dhcp: may repeat) then checks that such a frame is in the file. With --icount N QEMU counts
instructions (-icount shift=N,sleep=off): at shift 8 the guest runs about as many instructions a second of its own
time as a 286. With --real-time as well (sleep=on) its time is the host's, so the host's servers send at full speed
to a machine of a 286's speed: the case in which a card's receive ring fills before a slow program empties it.
--no-card runs the machine without a card (-nic none: the driver must find none). Left to itself, QEMU's isapc
machine has an NE2000 at 300h, IRQ 9 on its user-mode network, so the other tests (tests/boot_test.py) run with a
card that nothing uses.

Usage: net_test.py --qemu qemu-system-i386 --image build/perdia.img [options] <boot_test.py's steps>
"""

import argparse
import http.server
import pathlib
import socket
import socketserver
import struct
import sys
import threading
import time

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import boot_test  # noqa: E402

LOOPBACK = "127.0.0.1"
KNOWN = {b"perdia.test": "10.1.2.3"}
ALIAS = {b"www.perdia.test": b"perdia.test"}
HELLO = b"Hello from the host, over TCP.\n"


def big_file(size):
    """SIZE bytes of numbered lines of 32 bytes."""
    lines = (b"%04d the quick brown fox jumps.\n" % (n % 10000) for n in range(size // 32 + 1))
    return b"".join(lines)[:size]


class Http(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.0"
    big = b""

    def do_GET(self):
        body = {"/hello.txt": HELLO, "/big.bin": self.big, "/slow.txt": HELLO * 8}.get(self.path)
        if body is None:
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        if self.path == "/slow.txt":
            for start in range(0, len(body), 50):
                self.wfile.write(body[start:start + 50])
                self.wfile.flush()
                time.sleep(0.05)
        else:
            self.wfile.write(body)

    def log_message(self, *args):
        pass


class Echo(socketserver.BaseRequestHandler):
    received = bytearray()

    def handle(self):
        while data := self.request.recv(4096):
            Echo.received.extend(data)
            self.request.sendall(data)


def dns_name(packet, offset):
    """The name at OFFSET of a DNS message (no compression: a question's), and the offset after it."""
    labels = []
    while packet[offset]:
        labels.append(packet[offset + 1:offset + 1 + packet[offset]])
        offset += 1 + packet[offset]
    return b".".join(labels).lower(), offset + 1


class Dns(socketserver.BaseRequestHandler):
    def handle(self):
        packet, sock = self.request
        ident, flags, questions = struct.unpack(">HHH", packet[:6])
        name, end = dns_name(packet, 12)
        question = packet[12:end + 4]
        answers = b""
        count = 0
        if name in ALIAS:                               # a CNAME first, its name compressed (a pointer to offset 12)
            target = b"".join(bytes([len(p)]) + p for p in ALIAS[name].split(b".")) + b"\0"
            answers += b"\xc0\x0c" + struct.pack(">HHIH", 5, 1, 60, len(target)) + target
            count += 1
            name = ALIAS[name]
        if name in KNOWN:
            answers += b"\xc0\x0c" + struct.pack(">HHIH", 1, 1, 60, 4) + socket.inet_aton(KNOWN[name])
            count += 1
        rcode = 0 if count else 3
        header = struct.pack(">HHHHHH", ident, 0x8180 | rcode, 1, count, 0, 0)
        sock.sendto(header + question + answers, self.client_address)


def serve(server):
    threading.Thread(target=server.serve_forever, daemon=True).start()
    return server.server_address[1]


def free_port():
    with socket.socket() as s:
        s.bind((LOOPBACK, 0))
        return s.getsockname()[1]


def pcap_kinds(path):
    """The kinds of frame in a pcap file: a set of "arp", "icmp", "udp", "tcp", "dhcp"."""
    kinds = set()
    data = pathlib.Path(path).read_bytes()
    offset = 24
    while offset + 16 <= len(data):
        length = struct.unpack("<I", data[offset + 8:offset + 12])[0]
        frame = data[offset + 16:offset + 16 + length]
        offset += 16 + length
        if frame[12:14] == b"\x08\x06":
            kinds.add("arp")
        if frame[12:14] == b"\x08\x00" and len(frame) > 34:
            kinds.add({1: "icmp", 6: "tcp", 17: "udp"}.get(frame[23], "ip"))
            if frame[23] == 17 and frame[34:38] in (b"\x00\x44\x00\x43", b"\x00\x43\x00\x44"):
                kinds.add("dhcp")
    return kinds


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--pcap")
    parser.add_argument("--pcap-has", action="append", default=[])
    parser.add_argument("--icount", type=int)
    # (--real-time: with --icount, sleep=on)
    parser.add_argument("--real-time", action="store_true")
    parser.add_argument("--no-card", action="store_true")
    parser.add_argument("--big", type=int, default=20000)
    parser.add_argument("--echo-log")
    parser.add_argument("--echo-has", action="append", default=[], help="text the echo server must have received")
    parser.add_argument("--connect-to", type=int)
    parser.add_argument("--connect-send", default="")
    parser.add_argument("--connect-expect")
    args, rest = parser.parse_known_args()

    Http.big = big_file(args.big)
    socketserver.TCPServer.allow_reuse_address = True
    ports = {
        "http": serve(http.server.ThreadingHTTPServer((LOOPBACK, 0), Http)),
        "echo": serve(socketserver.ThreadingTCPServer((LOOPBACK, 0), Echo)),
        "dns": serve(socketserver.UDPServer((LOOPBACK, 0), Dns)),
        "closed": free_port(),
        "listen": free_port(),
    }
    rest = [text.format(**ports) if "{" in text and not text.startswith("{") and "+" not in text else text
            for text in rest]

    plain = boot_test.qemu_command

    def with_card(*a, **k):
        command = plain(*a, **k)
        if args.no_card:
            command += ["-nic", "none"]         # (QEMU's isapc has an NE2000 at 300h, IRQ 9, unless told otherwise)
        else:
            netdev = "user,id=n0"
            if args.connect_to:
                netdev += f",hostfwd=tcp:{LOOPBACK}:{ports['listen']}-10.0.2.15:{args.connect_to}"
            command += ["-netdev", netdev, "-device", "ne2k_isa,netdev=n0,iobase=0x300,irq=9"]
            if args.pcap:
                command += ["-object", f"filter-dump,id=f0,netdev=n0,file={args.pcap}"]
        if args.icount is not None:
            command += ["-icount", f"shift={args.icount},sleep={'on' if args.real_time else 'off'}"]
        return command

    boot_test.qemu_command = with_card
    answer = []

    def connector():
        """Connect to the guest's listening port (through hostfwd) until it answers; keep what it says."""
        end = time.monotonic() + 60
        while time.monotonic() < end:
            try:
                with socket.create_connection((LOOPBACK, ports["listen"]), timeout=5) as s:
                    s.sendall(args.connect_send.encode())
                    data = s.recv(200)
                    if data:
                        answer.append(data)
                        return
            except OSError:
                pass
            time.sleep(0.5)

    if args.connect_to:
        threading.Thread(target=connector, daemon=True).start()
    sys.argv = [sys.argv[0]] + rest
    status = boot_test.main()
    if args.echo_log:
        pathlib.Path(args.echo_log).write_bytes(bytes(Echo.received))
    for text in args.echo_has:
        if text.encode() not in bytes(Echo.received):
            print(f"FAIL: the echo server did not receive {text!r} (it got {bytes(Echo.received)[:200]!r})")
            status = 1
    if args.connect_expect and status == 0:
        end = time.monotonic() + 5
        while not answer and time.monotonic() < end:
            time.sleep(0.1)
        if not answer or args.connect_expect.encode() not in answer[0]:
            print(f"FAIL: the guest's listener answered {answer!r}, not {args.connect_expect!r}")
            status = 1
    if args.pcap and status == 0:
        kinds = pcap_kinds(args.pcap)
        print("--- frames --- " + " ".join(sorted(kinds)))
        for kind in args.pcap_has:
            if kind not in kinds:
                print(f"FAIL: no {kind} frame was recorded")
                status = 1
    return status


if __name__ == "__main__":
    sys.exit(main())
