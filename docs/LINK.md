# The serial link: driving a running machine from the development host

Decided 2026-12-07: the development host reaches a running perdiaOS machine, in 86Box or in QEMU, through **COM1**:
it types commands at the shell on tty1 and reads what they print, and it sends and fetches files with a checked
protocol, as Kermit and LapLink moved files between PCs of the period. Scripts (and people) use one tool for it,
`tools/perdia-link.py`.

## Using it
```sh
tools/run-qemu.sh --link                 # COM1 on build/link.sock (a window, as always)
tools/run-86box.sh --link ibmps2_m30_286 # COM1 on a pseudoterminal, linked as build/86box-com1
tools/perdia-link.py run uname -a        # prints what it printed, and exits with its status
tools/perdia-link.py put notes.txt /tmp/notes.txt
tools/perdia-link.py get /etc/motd motd.txt
tools/perdia-link.py shell               # this terminal is the machine's serial terminal; Ctrl+] leaves
```
`--port` names the other end (`unix:PATH`, `tcp:HOST:PORT`, or a socket or terminal path); without it the tool
takes `$PERDIA_LINK`, else `build/link.sock` when it exists, else `build/86box-com1`. `--timeout` bounds each
wait for the machine (10 s). In Python, `tools/perdia_link.py` is a module:
```python
from perdia_link import Link
with Link("build/link.sock") as link:
    output, status = link.run("ls /tmp")
    status, speed = link.put("notes.txt", "/tmp/notes.txt")
```

## Pacing (86Box)
Measured 2026-12-07 on the PS/2 Model 30-286 in 86Box 6.0, through its "Virtual Console" pseudoterminal: 86Box hands
the guest's UART each byte the moment the host writes it, whatever the baud rate, with no flow control, and the
board's 16450 holds a single byte, so a burst is lost (`uname -a` typed at once arrived as `n`). The tool therefore
waits after each byte it writes to a terminal device: **2 ms** for typed text (perdiaOS echoes and draws each
character; 1 ms lost bytes on a 69-character line) and **2 ms** for the bytes of a file block (read raw by rx; 1.5 ms
worked, 1 ms did not). `--type-pace` and `--data-pace` change them. QEMU's socket needs no pacing and gets none.
What it gives on the PS/2: `put` about 470 bytes/s, `get` about 8.9 KB/s (the machine sends at the line's speed and the
host never loses a byte), an 8 KB file of every byte value round-tripped intact. `run` takes the rest of the command
line as the command (`perdia-link.py run uname -a`).

## Commands
`run` clears the shell's line (Ctrl+U), presses Enter and waits for the prompt (`$ ` or `/dir$ ` at the end of
what came, then a silence of 0.15 s), types the command, reads its echo, and takes everything up to the next prompt
as its output. Then it types `echo __rc=$?` and reads the status. The shell sets `$?` only for programs: after a
built-in command (echo, cd...) it still holds the last program's status.

## Files: YMODEM
Decided 2026-12-07: files go by **YMODEM** (Chuck Forsberg, 1985), rather than a protocol of
perdiaOS's own: it is of the period, it is small on both sides, and its block 0 carries the file's true length, which
plain XMODEM loses (it pads the last block with 1Ah). Standard programs speak it too (lrzsz's `sb` and `rb`).

| Byte | Meaning |
|---|---|
| SOH 01h | a block of 128 bytes follows |
| STX 02h | a block of 1024 bytes follows |
| EOT 04h | the file has ended |
| ACK 06h, NAK 15h | the block was good; send it again |
| CAN 18h | two in a row cancel the transfer (perdiaOS sends five) |
| "C" 43h | the receiver asks for blocks with a CRC-16 |

A block is: SOH or STX, its number (mod 256), 255 minus its number, the bytes, and their CRC-16/XMODEM (polynomial
1021h, start 0, high byte first; `lib/crc16.inc`). The receiver drives the transfer:

1. The receiver sends "C" (again each second, up to ten times).
2. The sender sends block 0: the file's name, a zero, its length in decimal, a zero, zeros to 128 bytes. ACK, then "C".
3. Blocks 1, 2, ... of 1024 bytes (a last piece of up to 128 bytes goes in a 128-byte block), the last one padded
   with 1Ah. Each is answered ACK, or NAK when its number, complement or CRC is wrong, or when the line falls silent
   for a second inside it (the receiver first reads until the line is quiet, so the NAK finds the sender listening).
   A block that comes again after its ACK was lost is answered ACK and not written twice. Ten faults in a row end it.
4. EOT; ACK; "C"; the sender's empty block 0 (no more files); ACK.

On perdiaOS the two ends are programs: **`rx PATH`** receives into PATH (made with O_CREAT and O_TRUNC; only /tmp can
be written) and writes only as many bytes as block 0's length says; **`rx DIR`** (a directory) takes a BATCH: every
file the sender has, each made in DIR under the last part of the name its block 0 gives (an empty name, "." or ".." is
refused), and `rx PATH` refuses a second file; **`tx PATH...`** sends any files that can be read, each named by its
last part, one batch: after each file's EOT the receiver's "C" asks for the next block 0, and after the last an empty
one (decided 2026-12-10). A block of 1024 bytes that fails three tries is sent as eight of 128, and so is the rest of
the file (a line that loses bytes keeps the small blocks whole more often). The host's module has `put_many` and
`get_many` for batches (tools/perdia_link.py; the command line sends and fetches one file). Both open **/dev/ttyS0** (`kernel/fs/ttys.inc`): COM1 as raw bytes, every value passing
unchanged both ways, a read that waits at most a second and returns 0 when nothing came. While it is open the console
steps aside: tty1's output is drawn on the screen only and nothing reads COM1 as keys, so Ctrl+C typed on COM1 is data;
Ctrl+C on the keyboard still ends the program. On close (or the program's end) COM1 is tty1's line again. Either side
may cancel; the program then exits with status 1 and says why ("rx: cancelled by the sender"). The host side types
`rx PATH` or `tx PATH` and then plays the other end; a program that fails before the transfer (a path on the read-only
floppy, a missing file) prints its error, which the tool reports.

## Not done
YMODEM-g (streaming without ACKs); the XMODEM fallback (checksum blocks, a NAK start) for old senders: TD-152.

## Writing files: /tmp
Decided 2026-12-07: received files go to **/tmp, a file system in memory** (`kernel/fs/ramfs.inc`), not to the floppy:
the kernel's FAT12 and pfs are read-only, and a RAM disk is much the smaller job (no allocation table on a disk, no
ordered writes) and useful in its own right. It takes one 64 KB memory block from the programs' memory the first time a
file is made, and holds 16 files and 64 KB in all; it is empty at each boot (TECH_DEBT.md TD-151).

## Speed
Decided 2026-12-07: COM1 runs at **115200 bits per second** (divisor 1; `SERIAL_BAUD` in kernel/drivers/serial.inc),
the 8250's fastest, for the console as for the link: about 11 500 bytes a second on the wire, so about 10 KB/s of file
on the PS/2, where the 16450 (no FIFO) raises an interrupt for each byte; the receive handler only moves the byte
into a 2 KB ring, larger than a block, and the protocol's ACK per block keeps the sender from running ahead.
86Box takes the speed from the emulated chip; a real terminal on COM1 must be set to 115200 8N1. QEMU does not pace a
serial line: there, put moves about 85 KB/s and get about 600 KB/s (the short check prints it: link.files).

## How the host reaches COM1
- **QEMU**: `-serial unix:build/link.sock,server=on,wait=off` (`tools/run-qemu.sh --link`), or `-serial pty`, whose
  /dev/pts path QEMU prints. The short check's link tests (`tests/link_test.py`) put COM1 on a socket the same way
  and keep QMP for the keyboard and the screen.
- **86Box 6.0**: the COM port's device "Virtual Console" (`serial1_device = stdio` in `[Ports (COM & LPT)]`), whose
  section `[Virtual Console (COM) #1]` has `mode`: 0 standard input and output, 1 a pseudoterminal (its path shown in
  a message box), 2 a terminal emulator, 3 a pseudoterminal and a custom `command` run with its path in `$PTY`.
  `tools/run-86box.sh --link` adds mode 3 with `command = ln -sfn "$PTY" build/86box-com1` to the run's copy of the
  machine's cfg, so the path is known without reading the window. (86Box 6.0's sources: src/char/char_stdio.c,
  src/config.c.)

## Checking the machine: tools/ps2_check.py
Decided 2026-12-10: the checks of a booted machine that need no hands are one tool, `tools/ps2_check.py`, which runs
over this link, paced as the PS/2 in 86Box needs, and prints a table (one row a check, with the TECH_DEBT.md entry that
asks for it; `ok`, `FAIL` or `skip`; seconds; a detail): `uname` and `fetch`; `segv limit` and `segv lib`, which must end in
"Segmentation fault" (QEMU cannot, and skips them); `fptest` with its digits and `fcalc`; `mixer` and `play -n`;
`mousetest`'s first line, ended with Ctrl+C; `netd` and `ping 10.0.2.2`; a put and a get of 4 KB compared byte for byte, with
their speeds; and, with the window server started in the background, `mandel 1`, `btop 5` and `demo -f` timed by the host's
clock (the workloads of tools/wm_bench.py that a command line starts and ends; the others type into windows). It exits 1
if a check fails. `tests/ps2_check_test.py` (ctest `link.ps2_check`) runs it against QEMU with a sound card and a network
card; on the PS/2 it takes a few minutes. With `--speed` (and `--save FILE`) it runs the speed measurements instead,
on the measuring floppy build/perdia_prof.img: docs/SPEED.md (ctest `link.speed`).
```sh
tools/run-86box.sh --link ibmps2_m30_286     # press F1 at the BIOS
tools/ps2_check.py                           # --only NAME,NAME  --skip-wm  --no-mouse  --put-size BYTES  --list
```

## Checking it on the PS/2
At the end of the step: `tools/ps2_check.py` (above), or by hand: `tools/run-86box.sh --link ibmps2_m30_286`, then `perdia-link.py run echo hi`, a put and a get
of some tens of KB compared byte for byte, and the retry count and speed perdia-link prints (TECH_DEBT.md TD-153).
