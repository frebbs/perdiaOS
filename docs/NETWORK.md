# The network (step 18)

How perdiaOS reaches a network: an NE2000 card driven by the kernel, a TCP/IP stack that is a program, and sockets
that are file descriptors. The code: `kernel/drivers/ne2000.inc`, `kernel/fs/eth.inc`, `kernel/fs/net.inc`,
`kernel/syscall/net_format.inc`; `user/bin/netd.asm` and `user/netd/`; `user/libnet/`; the tools in `user/bin/`.

## The layers

| Layer | Where | What it does |
|---|---|---|
| The card | `kernel/drivers/ne2000.inc` | finds the NE2000 (300h, IRQ 9), reads its address, moves whole frames between the card's memory and a caller's buffer, recovers from a ring overflow (docs/HARDWARE.md) |
| `/dev/eth0` | `kernel/fs/eth.inc` | the card as a file for ONE program: read one frame (sleeping until the card's interrupt), write one frame, two ioctls (the address, the counters) |
| `/dev/net` | `kernel/fs/net.inc` | the relay between programs' sockets and the stack: requests one way, replies the other |
| The stack, `/bin/netd` | `user/bin/netd.asm`, `user/netd/` | Ethernet, ARP, IPv4, ICMP, UDP, DHCP, TCP; the sockets |
| The library | `user/libnet/` | socket, connect, bind, listen, accept, shutdown...; addresses as text; the DNS resolver |
| Programs | `user/bin/` | `ifconfig`, `ping`, `host`, `wget`, `nc` |

Decided 2026-12-07: **the kernel drives the card and nothing more; TCP/IP is a server program**, as the window
manager is (docs/GUI.md, "The window server"). The kernel's 64 KB segment is the reason (docs/CONVENTIONS.md): the
driver, both devices and the relay take about 2.3 KB of it; the stack's 6.5 KB of code and 37 KB of buffers live in
a memory block of their own (its size: about 43 KB). A stack that fails takes no kernel with it: `kill` ends it, sockets then give
`ENETDOWN`, and `netd` starts another.

## The relay: a socket is a descriptor of /dev/net

Decided 2026-12-07: **programs reach the stack through a device, `/dev/net`, not through new system calls**
(Linux's `socketcall` family was the other candidate). A program opens `/dev/net`; the descriptor is its socket.
What it then does becomes a REQUEST the kernel hands to the stack, and the program sleeps until the stack's REPLY:

| The program's call | The request | The reply |
|---|---|---|
| `ioctl(fd, NET_CTL + op, block)` | a control request (`NET_OP_SOCKET`, `CONNECT`, `BIND`, `LISTEN`, `ACCEPT`, `PEER`, `TIMEOUT`, `SHUTDOWN`, `INFO`, `STATS`) with a block of 32 bytes | the result, and the block filled again |
| `read(fd, buffer, n)` | `NET_OP_READ`, n | the bytes received (TCP: what has arrived, up to n; UDP, ICMP: one datagram); 0 at the end of a TCP stream |
| `write(fd, buffer, n)` | `NET_OP_WRITE` and the bytes (at most 1024 a call) | how many were taken |
| `close(fd)` | `NET_OP_CLOSE` | none: nothing is waited for |

So once a socket is connected, `read`, `write` and `close` are the ordinary calls, as on UNIX, and the kernel
needs no socket code at all: it does not know what an address or a port is. The reasons for a device: no new system
calls (the numbers stay Linux's, and `socketcall`'s arguments, a pointer to a block of longs, would have needed a
marshaller in the kernel for every call), the relay is the pattern `/dev/win` already set, and it costs about
900 bytes of kernel. The library (`user/libnet/net.inc`) gives the calls their BSD names, so a program reads like a
UNIX one.

**A rendezvous, not a queue.** Unlike `/dev/win`'s messages, which wait in a ring because drawing is not answered,
every network request is answered, so the relay keeps one RECORD per socket (8 at most) and one buffer of 1 KB per
socket in the kernel's tables: the request's bytes, then the reply's. A record is IDLE, PENDING (the stack has not
read the request), TAKEN (it has; the program sleeps), REPLIED, or CLOSING. Nothing of `kernel/fs/win.inc` or
`win_queue.inc` is used or changed. The stack, on its own descriptor (`ioctl NET_SERVE`):

- `ioctl(NET_WAIT, jiffies)` rests until a request waits, a frame waits in the card, or the time has passed, and
  says which: the one place the stack sleeps (the card's interrupt and a program's request both wake it);
- `read` gives the next request (a `net_msg_t` header and its bytes), `write` takes a reply.

A request that cannot be answered yet (a read with nothing received, a connect under way) stays pending in the
stack, which answers later; the program sleeps in the kernel meanwhile. A signal wakes the program (`-EINTR`): the
stack's late reply is then refused (`ESRCH`), which tells the stack not to count the bytes as read.

**The state line.** A descriptor of `/dev/net` on which no request has been made reads as text: the line the
stack posted (`ioctl NET_POST`): `up 10.0.2.15` once the interface has its address, `down` before, and `down`
from the kernel itself when no stack runs. `cat /dev/net` shows it, and a status bar can open, read and close the
device as often as it likes without waiting for the stack or taking a socket.

Limits: one request at a time per socket (a second process using a forked copy of the descriptor gets `EBUSY`
while the first waits, so one process cannot read while another writes: `nc` takes turns); a socket belongs to its
open file (a copy given by fork or dup uses the same socket, which ends when the last descriptor naming it is
closed: kernel/fs/files.inc); 8 sockets in the
kernel, of which the stack serves 6 at once.

## The stack, /bin/netd

```sh
netd                 # start it: comes back with "netd: up 10.0.2.15", or after 10 s without an address
netd -f &            # the same in the foreground of a job
netd -c FILE         # another configuration file than /etc/net.conf
```

It is started by hand (no test or boot starts it). It ignores
SIGINT and SIGHUP; `kill <pid>` ends it. One process, one loop: sleep in `NET_WAIT`; read a frame and pass it up
(`user/netd/eth.inc` to `arp.inc` or `ip.inc`, then `icmp.inc`, `udp.inc`, `tcp_in.inc`); read the programs'
requests (`sock.inc`); run the timers; answer every pending request that has become answerable (`sock_poll.inc`).

**/etc/net.conf** (`user/netd/conf.inc`): `address = dhcp` (also what a missing file means), or a fixed
`address`, `netmask`, `gateway` and `dns`, one `name = value` a line, `#` for comments.

| Protocol | File | What is there | Limits |
|---|---|---|---|
| Ethernet | `eth.inc` | frames in and out, by type | Ethernet II only (no 802.3 LLC, no VLAN) |
| ARP (RFC 826) | `arp.inc` | a cache of 8 neighbours; requests repeated every second, three times; answers requests for this machine | entries do not age; no gratuitous ARP, no probe of its own address |
| IPv4 (RFC 791) | `ip.inc` | header checks and checksum; this network or the gateway by the netmask | **no fragments**: a fragment is dropped, nothing above 1500 bytes is sent; options skipped; one interface, one gateway, no loopback to its own address |
| ICMP (RFC 792) | `icmp.inc` | answers echo requests; echo for `ping` through a SOCK_RAW socket; "destination unreachable" gives its socket ECONNREFUSED or EHOSTUNREACH | sends no unreachable or time-exceeded messages; no redirects |
| UDP (RFC 768) | `udp.inc` | datagrams to and from sockets, with checksums | 1024 bytes from a socket; a datagram for a port nobody has is dropped silently |
| DHCP (RFC 2131) | `dhcp.inc` | DISCOVER, OFFER, REQUEST, ACK; the address, netmask, gateway, name server and lease; renewal at half the lease | the first offer is taken; renewals are broadcast; an expired lease keeps its address while renewal is retried |
| TCP (RFC 793) | `tcp.inc`, `tcp_in.inc` | active and passive open, the whole state machine, in-order data, FIN in both directions, RST, retransmission with a timer (1 s doubling to 16 s, six tries), window probes, the MSS option | no round-trip estimate, no congestion control, no fast retransmit, no out-of-order queue, no delayed ACKs; window 2 KB, MSS 1024; a listening socket takes ONE connection and becomes it (no backlog); TIME_WAIT is 2 s |
| DNS (RFC 1035) | `user/libnet/dns.inc` | A records over UDP, three tries of 2 s; CNAMEs followed inside one answer | in the library, as on UNIX, not in the stack; no cache, no TCP, no /etc/hosts, IPv4 only |

Decided 2026-12-07: **the resolver is part of the library**, as UNIX's is part of libc: the stack only says which
name server the interface has (`NET_OP_INFO`). And: **a small static library**, `user/libnet/*.inc`, included by
the programs that use it; not a shared library in /lib (written when the library table had four entries: docs/LIBRARIES.md).

## The library and the tools

`user/libnet/net.inc`: `socket` (AX = SOCK_STREAM, SOCK_DGRAM or SOCK_RAW), `connect`, `bind`, `listen`,
`accept`, `shutdown`, `getpeername`, `setrcvtimeo`, `netinfo`, `netstats`, `send_all`, `put_inet`;
`inet.inc`: `inet_aton`, `inet_ntoa`; `dns.inc`: `gethostbyname`, `dns_resolve`. Each returns as the C
library's wrappers do (AX, or -errno with CF set). New errno values, Linux's: EPIPE, EMSGSIZE, EADDRINUSE, ENETDOWN,
ENETUNREACH, ECONNRESET, EISCONN, ENOTCONN, ETIMEDOUT, ECONNREFUSED, EHOSTUNREACH.

| Program | Does |
|---|---|
| `ifconfig` | the interface: flags, address, netmask, gateway, name server, the card's address and counters |
| `ping [-c N] HOST` | ICMP echo, once a second; the time in multiples of 10 ms (the kernel's tick) |
| `host NAME [SERVER [PORT]]` | a name's address from the DNS |
| `wget [-O FILE] URL` | an HTTP/1.0 GET saved in /tmp (or `-O -`: standard output) |
| `nc HOST PORT`, `nc -l PORT` | a TCP connection on the terminal, taking turns: what arrives is printed until the peer is quiet, then one typed line is sent; a line with only a dot ends the sending side |

## Machines

- **QEMU**: `tools/run-qemu.sh --net` adds `-netdev user,id=n0 -device ne2k_isa,netdev=n0,iobase=0x300,irq=9`.
  (QEMU's `isapc` machine has that card by default; the option makes it explicit.) QEMU's user-mode network is
  10.0.2.0/24: it lends 10.0.2.15, its gateway 10.0.2.2 answers ping and is also the host's loopback, 10.0.2.3 is a
  name server that asks the host's.
- **86Box**: `machines/ibmps2_m30_286/86box.cfg` has a Novell NE2000 at 300h, IRQ 9 (the AT's "IRQ 2" pin), on
  86Box's SLiRP network (the same addresses as QEMU's). Not yet run there (TECH_DEBT.md TD-222).

## Tests

`tests/net_test.py` is `tests/boot_test.py` on a machine with the card; it starts an HTTP server, a TCP echo
server and a small name server on the host's loopback (10.0.2.2 from the guest) and can record every frame
(`--pcap`). No test needs a real network. `net.no_card` (no card: ENODEV, `down`), `net.dhcp`, `net.ping` (and
an address with no ARP answer), `net.static` (a fixed address; a bad line reported), `net.dns` (A, CNAME, no such
name; and one question to QEMU's own name server whose answer may be anything), `net.tcp` (GET, 404, a refused
port, a page in pieces), `net.tcp_big` (30 000 bytes compared at the end; eight connections in a row),
`net.slow_cpu` (the same at a 286's speed, `-icount shift=8,sleep=on`: no error, nothing dropped), `net.echo`
(both directions, FIN), `net.listen` (a passive open from the host through QEMU's `hostfwd`; Ctrl+C on a waiting
listener), `net.stop` (Ctrl+C on a waiting ping; the stack killed and started again).

Not tested: the overflow recovery of the card's ring (QEMU's NE2000 never reports an overflow: it holds frames back
instead), a real card's CRC bytes after each frame, and 86Box (TD-222).
