# The hardware perdiaOS runs on

perdiaOS is built for one machine (decided 2026-12-07): the IBM PS/2 Model 30-286 below, in 86Box
(`machines/ibmps2_m30_286/86box.cfg`). Every part listed for it is hardware the system is expected to drive as it
grows. Decided 2026-12-07: the machine carries the best its chip family and bus took in its day; the CPU stays a
genuine 286 (not IBM's 486SLC upgrade), because the point is to show what a 286 does. When a driver for a part is
written, its registers and behaviour are added to that part's section here.

The ladder step that first uses each part is in brackets (PLAN.md, "The ladder").

## IBM PS/2 Model 30-286 (`ibmps2_m30_286`): the 286 machine

| Part | What is fitted | Where the OS meets it |
|---|---|---|
| CPU | Intel 80286 at 16 MHz (86Box's top 286; sold at 10 MHz) | real mode, then 16-bit protected mode [7] |
| FPU | Intel 287XL | found at start (`fpu: present`); its state kept for each process that uses it, lazily; its errors through IRQ 13 (`kernel/proc/fpu.inc`, "The floating-point unit" below) |
| Memory | 4 MB on the board | 640 KB conventional; the rest above 1 MB is extended memory, reached in protected mode [7] (or through int 15h AH=87h). Decided 2026-12-10: 4 MB, the most the board takes, for a block cache and back buffers (PLAN.md, "Speed, memory and the hard disk"); it was 2 MB from 2026-12-07. Not the 15 MB the 286 can take (4 MB on the board and an 11 MB card), because the cold-boot memory test of 15 MB takes over a minute; an IBM PC/AT Memory Expansion card brings it back when a step needs it |
| Video | IBM VGA on the board, 256 KB | text mode [2]; mode 12h (640x480x16), the drawn terminal [6]; mode 12h and 13h (320x200x256) as `/dev/fb0` [12] |
| Hard disk controller | IBM XTA controller on the board | IBM drive type 9; `/dev/hda` [10] |
| Hard disk | 900 cylinders x 15 heads x 17 sectors = 112 MB | `build/86box/ibmps2_m30_286/hdd.img` |
| Floppy | 3.5" 1.44 MB, drive A: (reads the 720 KB disk) | BIOS drive 00h; FAT12 [1, 5]; our own NEC 765 / 8237 DMA driver (`kernel/storage/fdc.inc`, in the storage segment: docs/STORAGE.md), whole cylinders read at once into the block cache [8]; `/dev/fd0`, and `/dev/fd1` for a drive B: with a pfs floppy (docs/PFS.md) |
| Keyboard and mouse | PS/2 keyboard and PS/2 mouse (86Box's with a wheel), through the 8042 controller | ports 60h/64h, IRQ 1 [7] and IRQ 12, `/dev/mouse` [13] (`kernel/drivers/mouse.inc`; docs/MOUSE.md) |
| Clock / CMOS | MC146818-type clock with battery-backed CMOS memory: 128 bytes in 86Box (its `nvrmask` 127) | ports 70h/71h; `/dev/rtc`, `/dev/nvram` (`kernel/drivers/cmos.inc`) |
| Timer and interrupts | 8253/8254 timer, two 8259 interrupt controllers | ports 40h-43h, 20h/21h and A0h/A1h [7] |
| BIOS data | The PS/2 BIOS keeps 1 KB of its own (the extended BIOS data area) at the top of conventional memory, so int 12h reports 639 KB: the kernel must not use that last KB | 9FC00h; its segment is the word at 0040:000E |
| Serial | COM1 on the board | 3F8h, IRQ 4 [0] |
| Speaker | the PC speaker on the board | the timer's counter 2 (42h) and port 61h; tones through ioctl on a terminal (docs/SOUND.md) |
| Sound card | Creative Sound Blaster 16 (ISA; decided 2026-12-07), with its OPL3 FM chip | base 220h, IRQ 5, DMA 1 (8-bit) and 5 (16-bit), FM at 388h; `/dev/dsp`, `/dev/mixer`, `/dev/dmfm0` (docs/SOUND.md) |
| Network | Novell NE2000 (a 16-bit ISA card, DP8390 controller) on 86Box's SLiRP network | ports 300h-31Fh, IRQ 9; `/dev/eth0` (`kernel/drivers/ne2000.inc`) [18]; the TCP/IP stack is a program (docs/NETWORK.md) |

**Power-on:** the BIOS tests all memory on a cold boot and cannot be told to skip it; a warm reboot (Ctrl+Alt+Del,
or software that stores 1234h at 0040:0072 before resetting) skips the test. A fresh CMOS gives POST errors 162 (configuration),
163 (clock) and an F1 prompt; F1 carries on. A real PS/2 sets its CMOS from IBM's Reference Diskette; under perdiaOS,
`cmos fix` and `date -s` do (see "Real-time clock and CMOS memory" below).

## Amstrad PC2086 (`pc2086`): kept, not in use

The second machine until 2026-12-07, a true 8086. Its config is kept and `tools/run-86box.sh pc2086` still starts it;
nothing is written for its own parts (the BocaRAM/XT, its XTA disk), and the step numbers below are no longer used.

| Part | What is fitted | Where the OS meets it |
|---|---|---|
| CPU | Intel 8086 at 10 MHz (the board's top speed in 86Box; sold at 8 MHz) | real mode only |
| FPU | Intel 8087 | `fninit` / `fnstsw` to detect it [8] |
| Memory | 640 KB, fixed on the board | conventional memory 0000:0000-9FFF:FFFF |
| Expanded memory | BocaRAM/XT, 2 MB of LIM EMS 4.0 | I/O base 268h, page frame D000:0000 (64 KB = four 16 KB windows); our own EMS driver [9] |
| Video | Paradise PVGA1A VGA on the board, 256 KB | VGA BIOS at C000:0000; all standard VGA modes; Paradise extended modes that fit 256 KB (640x400x256) [2, 5] |
| Hard disk controller | Western Digital WDXT-150 (XTA: IDE on the 8-bit bus) | I/O 320h, IRQ 5, DMA 3, BIOS at C800:0000; BIOS drive 80h [7] |
| Hard disk | 977 cylinders x 5 heads x 17 sectors = 40 MB | `build/86box/pc2086/hdd.img` |
| Floppy | 3.5" 720 KB, drive A: | BIOS drive 00h; FAT12 [1, 4] (docs/DISK.md) |
| Keyboard | Amstrad XT-type | int 16h [2], then IRQ 1 [6] |
| Clock | Amstrad's CMOS clock (keeps a two-digit year: it shows 1926 in 2026) | CMOS ports 70h/71h [6] |
| Serial | COM1 on the board | 3F8h, IRQ 4 [0] |

## Drivers written so far

### Protected mode (step 8, `kernel/pm/`)
The kernel switches the 286 into 16-bit protected mode right after start (docs/PROTECTED_MODE.md): A20 opened through
the 8042 (command D1h, output port DFh), both 8259s reprogrammed to vectors 20h-2Fh, the GDT and IDT loaded, PE set
with LMSW. From then on no BIOS routine is called: every driver below is the kernel's own. Programs run at ring 3 with
IOPL 0, in a segment exactly their size; a fault ends them as SIGSEGV, SIGILL or SIGFPE would.

### VGA graphics, mode 12h (step 6, `kernel/drivers/vga_gfx.inc`)
The terminal is drawn in 640 x 480 with 16 colours: 80 x 30 cells of 8 x 16 pixels, in perdiaOS's own font
(`fonts/perdia8x16.txt`, built by `tools/mkfont.py`). The mode is set by writing the registers, not by int 10h, so it
works after the BIOS is retired:

| Registers | Port (index, data) | Values for mode 12h, from index 0 |
|---|---|---|
| Sequencer reset | 3C4h/3C5h, index 00h | 01h (hold) while the clock changes, then 03h (run) |
| Miscellaneous output | 3C2h (write), 3CCh (read) | E3h: 25 MHz dot clock, CRTC at 3D4h, negative syncs (480 lines) |
| Sequencer 01h-04h | 3C4h/3C5h | 01 0F 00 06: 8-dot characters, all four planes, planar memory |
| CRTC 00h-18h | 3D4h/3D5h | 5F 4F 50 82 54 80 0B 3E 00 40 00 00 00 00 00 00 EA 8C DF 28 00 E7 04 E3 FF |
| Graphics controller 00h-08h | 3CEh/3CFh | 00 00 00 00 00 00 05 0F FF: write mode 0, A000h for 64 KB, graphics |
| Attribute controller 00h-14h | 3C0h (index then value; read 3DAh first) | 00-0F (colour n is palette entry n), 01 00 0F 00 00; then 20h turns the display on |
| DAC palette 0-15 | 3C8h (first entry), 3C9h (red, green, blue, 6 bits each) | perdiaOS's 16 colours (`gfx_palette`, from `lib/palette.inc`); the window server loads a theme's over them while the screen is its own (`user/wm/theme.inc`) |

CRTC register 11h's bit 7 write-protects registers 0-7 (except bit 4 of 07h): it is cleared before the table is
written. **Memory:** four planes of 64 KB at A000:0000, one bit of each pixel's colour in each; a scan line is 80
bytes, the leftmost pixel in bit 7. The sequencer's map mask (index 02h) chooses the planes a write reaches; in write
mode 0 the graphics controller's set/reset (00h) and enable set/reset (01h) fill chosen planes with a colour's bits,
its function (03h; 18h is XOR) combines with the latches (loaded by a read), and the bit mask (08h) protects pixels.
A glyph is drawn without reading: planes where foreground and background agree come from set/reset, the others take
the glyph's bytes (inverted in a second pass where the foreground bit is 0).

**The palette** (6-bit red, green, blue; `lib/palette.inc`), "perdia night", in ANSI's order: 0 background 01 01 02,
1 red 2F 04 0F, 2 green 19 28 03, 3 amber 36 1D 01, 4 indigo 13 11 39, 5 magenta 30 09 34, 6 teal 03 29 31, 7 text
30 33 36, 8 line 0D 0F 17, 9 rose 3E 1C 21, 10 lime 28 39 0D, 11 yellow 3E 2F 09, 12 violet 29 22 3E, 13 pink
3A 1E 3E, 14 cyan 08 34 3B, 15 bright text 39 3B 3C. Decided 2026-12-07 (step 15a): a dark theme with neon accents
in place of the PC's classic 16, numbered as ANSI numbers its colours (red is 1, blue 4), so a terminal's colour n
is DAC entry n with no table between, and each number keeps a role (docs/GUI.md, "Themes"). VGA text mode
(the `PERDIA_TEXT_CONSOLE` build) keeps the VGA's own order and colours.

**Hardware scrolling:** a text row is 1280 bytes; each plane holds a ring of 51 rows (65,280 bytes). CRTC registers
0Ch/0Dh (the start address, high then low) say which byte is drawn top left: scrolling adds 1280 and paints the new
bottom row; nothing is copied (copying through the latches, write mode 1, measured about 40 times slower). When the
30 rows shown pass the ring's end, the line compare register (18h, bit 8 in 07h bit 4, bit 9 in 09h bit 6) names
the last scan line before the CRTC goes back to address 0, the ring's first row; 3FFh turns it off. The start address
is latched as the vertical retrace begins (input status 1, port 3DAh, bit 3 set during the retrace), while line
compare is compared on every scan line: so the start is written during the frame and line compare once the retrace
has begun, each wait ending after 65535 reads of 3DAh (about 100 ms on the PS/2) if no retrace is seen. A scroll
then costs up to one frame on a real VGA.
**The cursor** has no hardware in graphics: an underline is XORed into the cell's scan lines 14-15 (function XOR, in
the colour that turns the background into the foreground), and XORed away before the cell is drawn again. It blinks
from the timer's tick hook every 25 ticks (two blinks a second, as text mode's cursor), only while the terminal is not
drawing; after output it is solid for a half-period.
**The cell grid** behind the screen is at 0800:0000 (physical 8000h), 80 x 30 cells in text mode's layout
(`kernel/vt.inc`); the kernel's tables, the font among them, are at physical 90000h (SEL_KTAB, `kernel/pm/gdt.inc`).
**Rectangles at any pixel** (`gfx_fill_box`, `user/wm/vga.inc`: the window server's; the kernel draws only cells
and rows since step 14d): the graphics controller's bit mask (index 08h)
protects the pixels whose bit is 0; a read of the byte first loads the latches, so the write keeps those pixels as
they were. A rectangle's first and last byte on each line are written so, with the masks `FFh >> (x0 mod 8)` and
`80h` shifted right arithmetically by `(x1 - 1) mod 8`; the bytes between whole. **Copying** (`gfx_copy_box`, a
window's terminal scrolling): the GC's mode register (index 05h) set to write mode 1 makes every write store the
latches, so a read and a write move one byte of all four planes at once. The window manager's screen shows video
memory from address 0 with line compare off; the console's ring is repainted from its grid when it comes back.

### VGA text mode, the fallback (step 2, `kernel/drivers/vga_text.inc`)
Built with `-DPERDIA_TEXT_CONSOLE` (CMake: `PERDIA_TEXT_CONSOLE=ON` puts it on the floppy; `build/perdia_text.img`
always has it). Mode 3: 80 x 25 cells, two bytes each, at B800:0000 (4000 bytes): the character, then its attribute (low nibble
the foreground colour, high nibble the background; 07h light grey on black, 0Fh white). The cursor is drawn by the
CRT controller: write a register number to port 3D4h and its value to 3D5h; registers 0Eh/0Fh hold the cursor's
cell number (row * 80 + col), high byte then low. The BIOS data area keeps the mode at 0040:0049 and page 0's
cursor (column, row) at 0040:0050; the kernel reads it at start and keeps it up to date.

### Interrupt controllers (ahead of step 8, `kernel/drivers/pic.inc`)
Two 8259s: the master at 20h (command) / 21h (data), the slave at A0h / A1h, wired to the master's IRQ 2. The data
port reads and writes the mask (bit n = IRQ n, or n + 8 on the slave; 1 = off). A handler ends with EOI (20h to the
command port; to the slave first, then the master, for IRQ 8-15), unless it jumps on to a handler that sends it.
The BIOS's vectors are kept for now: IRQ 0-7 at 08h-0Fh, IRQ 8-15 at 70h-77h; `pic_set_handler` writes the vector
(0000:vector*4) with interrupts off and returns the old one. In protected mode 08h-0Fh are CPU exceptions, so step 8
reprograms both chips (ICW1-ICW4) to other vectors. In use: IRQ 0 timer, IRQ 1 keyboard, IRQ 4 COM1, IRQ 5 the
Sound Blaster (unmasked only when the card is found), IRQ 6 floppy.

### Timer (ahead of step 8, `kernel/drivers/pit.inc`)
8253/8254 fed at 1 193 182 Hz; counter 0 (port 40h) raises IRQ 0 each time it counts down its divisor; port 43h
takes the mode (the BIOS's 36h: counter 0, low then high byte, mode 3 square wave, binary; the kernel's 34h, mode 2,
the rate generator, since 2026-12-10, so that the count read back is the time into the jiffy: the fine clock,
`pit_fine` and clock_gettime, docs/SPEED.md; command 00h latches counter 0's count). The BIOS leaves divisor 65536
(18.2 Hz). The kernel sets 11932 (HZ = 100, 99.998 Hz) and counts jiffies; the BIOS's own IRQ 0 handler is still
called at its 18.2 Hz (when the sum of divisors passes 65536, about every 5.5 ticks) for its tick count and its
hard disk code (int 13h for drive 80h, until step 11). Drivers may have routines called at every tick, up to six
(`pit_add_tick_hook`, a table read in order): the terminal's cursor blink, the floppy driver's motor switch-off, the
scheduler, and the end of the speaker's tone (counter 2, port 42h, is the speaker's: `kernel/drivers/speaker.inc`). `pit_jiffies` reads the count, `pit_wait` waits with HLT;
sysinfo's uptime and nanosleep use them.

### Keyboard (ahead of step 8, `kernel/drivers/kbd.inc`)
The 8042 controller: port 60h data (scan codes in; commands to the keyboard out), port 64h status (bit 0 a byte
waiting, bit 1 the controller busy with the last byte written, bit 5 the byte is the mouse's). IRQ 1 on each byte.
The 8042 translates to scan code set 1: make code on press, make + 80h on release; E0h before the 101-key keyboard's
grey keys and right Ctrl/Alt; E1h and five bytes for Pause. Keyboard command EDh then a byte sets the lights (bit 0
Scroll, bit 1 Num, bit 2 Caps); the keyboard answers each byte with FAh. The BIOS's int 9 and int 16h are not
used. Key events (ASCII for a US layout, the key code, the modifiers) go into a 16-entry ring that `kbd_poll`
reads. Ctrl+letter gives control characters; Ctrl+Alt+F1..F12 are key codes 80h-8Bh; Ctrl+Alt+Delete reboots warm.
At start, the locks are taken from the BIOS's flags at 0040:0017 (bit 4 Scroll, bit 5 Num, bit 6 Caps Lock: the
lights' byte shifted left 4). The keypad's make codes 47h-53h are 7 8 9 - 4 5 6 + 1 2 3 0 . with Num Lock on (or
Shift held with it off), and Home, Up, PgUp, -, Left, (5), Right, +, End, Down, PgDn, Insert, Delete otherwise;
the grey copies of those keys come with E0h and are never digits. Num Lock is 45h, Scroll Lock 46h.

### Mouse (step 13, `kernel/drivers/mouse.inc`)
The 8042's second port. Its bytes come through port 60h like the keyboard's, with status bit 5 set, and raise
IRQ 12 (the second 8259's line 4); one handler serves IRQ 1 and IRQ 12 and sorts the bytes by that bit
(`kbc_irq`, kernel/drivers/kbd.inc). Controller commands (port 64h): A8h second port on, A7h off, 60h "the next
byte to port 60h is the mode byte" (bit 0 IRQ 1 on, bit 1 IRQ 12 on, bit 2 the system flag, bit 4 keyboard clock
off, bit 5 second port's clock off, bit 6 translate to set 1: the kernel writes 47h), D4h "the next byte to port
60h goes to the mouse". Mouse commands, each answered FAh: FFh reset (then AAh, 00h; reporting is off afterwards),
F4h start reporting, F5h stop, F3h n the sample rate (10, 20, 40, 60, 80, 100, 200 a second; the kernel sets 60),
E8h n the resolution (0-3: 1, 2, 4, 8 counts a millimetre; the kernel sets 3), F2h "your kind" (00h; 03h an
IntelliMouse after the rates 200, 100, 80 were set in a row, which then adds a fourth byte, the wheel). A packet:

| Byte | Bits |
|---|---|
| 0 | 0 left, 1 right, 2 middle button; 3 always 1; 4 X's sign, 5 Y's sign; 6 X overflowed, 7 Y overflowed |
| 1 | X's movement, low 8 bits of 9 (two's complement with byte 0's bit 4): positive to the right |
| 2 | Y's movement, the same with bit 5: positive UP |
| 3 | (IntelliMouse) the wheel, two's complement: positive towards the user |

A lost byte is caught by bit 3 of the first byte and by time (a byte 30 ms after the last starts a packet). With
no mouse nothing answers the reset, and the port is switched off again. `/dev/mouse` gives packets with the
movement added up between reads (docs/MOUSE.md). Checked on QEMU only so far (TECH_DEBT.md, TD-251).

### Memory sizes and reboot (step 3, `kernel/drivers/machine.inc`)
int 12h: conventional KB. int 15h AH=88h: extended KB (CF set on an 8086-class BIOS). Reboot: 1234h at 0040:0072
makes it warm (no memory test); then command FEh to the 8042 at port 64h (after waiting for its status bit 1 to
clear) pulls the CPU's reset line; with no 8042 (port 64h reads FFh), a far jump to FFFF:0000.

### The floating-point unit (`kernel/proc/fpu.inc`)
The 80287 sits in a socket beside the 286 and executes the instructions whose opcodes start D8h-DFh (ESC), which
the CPU hands to it; from the 486DX on it is inside the CPU. Eight 80-bit registers used as a stack, a control word
(rounding, precision, the six error masks), a status word (the errors seen, the comparison bits C0-C3, the stack's
top) and a tag word: 94 bytes as FNSAVE writes them in 16-bit protected mode (14 of environment, 8 x 10 of numbers).
- **Finding it.** FNINIT, then FNSTSW into a word that held 5A5Ah (a coprocessor leaves 0 in its low byte; an empty
  socket leaves the word alone), then FNSTCW (the low six bits, the masks, are 3Fh after FNINIT). The forms with N do
  not wait for the coprocessor, so an empty socket cannot hang them. FSETPM then tells a 287 that the CPU is in
  protected mode (so the addresses it saves are selectors and offsets; a 287XL or later ignores it). The kernel
  does not tell an 8087, a 287 and a 387 apart: it uses nothing that differs between them.
- **The machine status word** (LMSW; a 386's CR0, low bits): MP (bit 1) makes WAIT trap as the FPU's instructions do
  while TS is set; EM (bit 2) makes every FPU instruction trap with interrupt 7 (#NM); TS (bit 3) makes the next one
  trap, until CLTS. With an FPU: MP set, EM clear, TS set at each task switch (docs/PROCESSES.md, "The FPU"). With
  none: EM set, MP clear, so a program that uses the FPU is ended ("no coprocessor (#NM)", SIGILL) and does not
  compute rubbish. There is no emulator (not a goal: PLAN.md, "Not goals").
- **Errors.** An error whose mask is clear is reported, on an AT-class board, by the 287's ERROR line raising
  **IRQ 13** (the slave 8259's line 5) through a latch that any write to port **F0h** clears; the 286 has no input
  for it, and exception 16 (#MF) exists only from the 486 on, when CR0's NE bit is set (LMSW cannot reach NE, so
  QEMU's 486 reports through IRQ 13 too). The 287 computes while the CPU goes on, so the interrupt can come a few
  instructions after the one that failed, or after a switch to another process: the kernel ends the FPU's *owner*
  with SIGFPE (and when another process took the FPU first, the error is found in the state saved for the owner:
docs/PROCESSES.md, "The FPU"). The handler clears the latch, then the error flags (the environment stored with FNSTENV, the status
  word's low byte zeroed, loaded back with FLDENV: QEMU lets go of its latch only when a status word with no error
  is loaded, where FNCLEX would do on a board), then sends the EOIs.
- **Programs** ask sysinfo (its `fpu` byte: 1 when there is one; `fp_has_fpu` in user/libm/math.inc) and must not
  look themselves: without an FPU the first FPU instruction, FNINIT included, ends them.
- **Assembler.** NASM holds a file to its `cpu` line for the FPU as well: under `cpu 8086` only the 8087's
  instructions assemble, under `cpu 286` the 287's too (FSETPM, FSTSW AX); the 387's (FSIN, FCOS, FPREM1, FUCOM)
  are refused under both. Programs and user/libm use the 8087's only.
- A kernel assembled with `-DPERDIA_NO_FPU` does not look and sets EM: QEMU's CPU always has an FPU, and honours
  EM, so the short check runs the machine without one on `build/perdia_nofpu.img`.
- **Not verified on the PS/2 in 86Box** (TD-241): the boot line, IRQ 13's arrival from the 287XL, and the mathematics
  library's range reduction on a real 287's FPREM and FPTAN.

### Real-time clock and CMOS memory (ahead of step 8, `kernel/drivers/cmos.inc`)
An MC146818-compatible clock that keeps counting on its battery while the machine is off, and battery-backed memory
beside it. Port 70h takes the index (bits 0-6); its bit 7 masks the NMI on an AT, and the port cannot be read back,
so the driver keeps that bit in a variable, clear (NMI on) as the BIOS leaves it, and writes it with every index.
Port 71h reads or writes the byte chosen. Interrupts are off between the two.

| Index | Holds |
|---|---|
| 00h, 02h, 04h | seconds, minutes, hours (in 12-hour mode 1-12, bit 7 for PM) |
| 06h, 07h, 08h, 09h | day of the week (1 = Sunday), day of the month, month, year (two digits) |
| 0Ah | register A: bit 7 UIP (an update in progress, about 2 ms a second); bits 4-6 the divider (010b: the clock runs, anything else stops it); bits 0-3 the periodic rate (0110b: 1024 Hz) |
| 0Bh | register B: bit 7 SET (the clock stops while set), bit 2 binary (clear: BCD), bit 1 24-hour, bits 4-6 interrupt enables, bit 0 summer time |
| 0Ch, 0Dh | register C (interrupt flags); register D: bit 7 VRT, clear when the battery ran down |
| 0Eh | the BIOS's diagnostic status at power-on: bit 7 battery (POST error 161), 6 checksum (162), 5 configuration (162), 4 memory size (164), 3 hard disk, 2 time (163) |
| 10h | floppy types: A: high nibble, B: low (1 360 KB, 2 1.2 MB, 3 720 KB, 4 1.44 MB) |
| 11h (PS/2) | the hard disk's type, a whole byte (9 for the Model 30-286's drive); reserved on an AT |
| 12h | hard disk types: C: high nibble, D: low (15: the type is in 19h / 1Ah) |
| 14h | equipment: bits 7-6 floppy drives less one, 5-4 display (00 EGA/VGA), 1 coprocessor, 0 floppy drives fitted |
| 15h-16h, 17h-18h, 30h-31h | base memory, extended memory, and extended memory counted at power-on, in KB (low byte first) |
| 2Eh-2Fh | the checksum: the 16-bit sum of 10h-2Dh, high byte first |
| 32h-33h (PS/2) | the PS/2's check: the CRC-16 of 10h-31h, high byte at 32h, low byte at 33h |
| 35h-36h (PS/2) | the memory the BIOS counted at power-on, written by the BIOS itself |
| 32h (AT, QEMU), 37h (PS/2) | the century, kept by the BIOS in BCD |

- **Reading the time:** wait for UIP to clear (bounded: an update that never ends is EIO), then, with interrupts
  off, read every field: an update never starts sooner than 244 us after UIP clears. Register B says BCD or binary
  and 12 or 24 hours; the driver follows it both ways. Decided 2026-12-07: `cmos_init` asks the BIOS (int 15h
  AH=C0h) for the machine's model; the PS/2 Model 30-286 (model FCh, submodel 09h) keeps its century at 37h, every
  other machine at 32h; the same test chooses the PS/2's check (below). A century byte not holding 19-21 is not trusted: two-digit years 70-99 are 19xx, 00-69 20xx,
  as Linux reads them.
- **Setting the time:** SET in register B, the fields, the day of the week and the century, then SET cleared; a
  stopped divider (a fresh chip) is started with register A = 26h, as the BIOS starts it.
- Decided 2026-12-07: **the clock keeps UTC**, as on UNIX systems (DOS and Windows keep local time in it). Decided
  2026-12-10: the time on the wall is the **zone** in `/etc/TZ`, a line in POSIX's TZ form (`CET-1CEST,M3.5.0,M10.5.0/3`;
  lib/tz.inc: the Mm.w.d rules of daylight saving time and the day-of-year forms Jn and n, a name in `<...>`,
  offsets in hours and minutes); `date`, `/bin/clock`, the window server's bar, `ls -l`, `stat` and /bin/files show
  it, `date -s` takes it (`tz_unlocal`: the hour the clocks go back means the later of its two times), and the inodes'
  times and `time()` stay UTC. No file, or a wrong one, is UTC. The floppy has no `/etc/TZ` (the time zone is a thing to add to
  `disk/etc`); the tests use floppies that have one (tests/tz).
- **/dev/rtc** reads as a line, "2026-12-07 10:15:00"; **/dev/nvram** is the bytes 0Eh-7Fh as a file (114 bytes,
  Linux's layout), and the kernel works the checksum out again after every write (`kernel/fs/dev.inc`).
- **86Box** (`src/machine/machine_table.c`, `src/nvr_at.c`): the Model 30-286 has `nvr_at_device` with
  `NVR_PS`: the century at 37h, a fresh memory filled with zeros, 128 bytes, IRQ 8. A machine with no saved NVR
  file reports VRT clear once (161), finds 0Eh = FFh, and has register A = 06h: the divider is stopped and the clock
  does not run until something sets it. 86Box's `time_sync` (the machine's `[Machine]` section) sets the clock
  from the host at every start unless it is `disabled`. Decided 2026-12-07: `disabled` for this machine, so the
  clock is the guest's own and what `date -s` sets is what the next power-on finds, as on a PS/2 with a good
  battery (86Box's clock stands still while 86Box is closed). The NVR file lives beside the copied cfg in
  `build/86box/ibmps2_m30_286/`, so it lasts between runs.
- **What the BIOS checks at power-on**: register D's VRT (161), the configuration's check (162), the equipment
  byte against what POST finds, the display and the floppy drives (162), the memory sizes against what it counts
  (164), and the clock's registers and divider (163). Found 2026-12-07 by cold boots of the Model 30-286 in 86Box
  6.0 (the BIOS's code was not read: no ROM enters this repository), the error byte 0Eh coming back 00h only with
  all of these:
  - **The check is a CRC, not the AT's sum.** The BIOS runs a CRC-16 over 10h-33h and wants 0: the CRC of 10h-31h
    is kept at 32h (high byte) and 33h (low byte). The CRC is CRC-16/CCITT-FALSE (`lib/crc.inc`): a 16-bit
    remainder starting at FFFFh; for each byte, the byte XORed into the remainder's high half, then 8 times a shift
    left, XORing in the polynomial 1021h (x^16 + x^12 + x^5 + 1) when the bit shifted out is 1; bits from the top,
    no reflection, no final XOR. Example: 10h-31h = 40 09 90 00 03 80 02 80 05, 21 zeros, 01 DA 80 05 give BB49h
    (32h = BBh, 33h = 49h); `tests/cmos_crc_test.py` checks it. The AT's sum at 2Eh-2Fh and 30h-31h are inside the
    CRC's bytes.
  - **The hard disk's type is read from 11h** (not 12h as on the AT) and compared with the type the XTA controller
    reports (9 in 86Box, `src/disk/hdc_xta_ps1.c`'s sense summary block): 11h must be 09h, or POST error 162 (0Eh
    bit 5).
  - **The century is at 37h** (86Box's `NVR_PS`), so 32h-33h are free for the CRC. On an AT, 32h is the century: the
    CRC is written only on the PS/2 (`cmos_init` finds it by its model, FCh, and submodel, 09h).
  - **35h-36h** are written by the BIOS itself (the memory it counted), and 17h-18h are compared with them (164).
  - **2Eh-2Fh**: the kernel writes the AT's sum on every machine: harmless on the PS/2 (the CRC covers it), needed on
    an AT.

  After every write to /dev/nvram the kernel writes the AT's sum, then on the PS/2 the CRC (`cmos_update_checksum`,
  `kernel/drivers/cmos.inc`); a kernel assembled with `PERDIA_PS2_CMOS` takes the PS/2's layout on any machine, for
  the short check. `cmos` shows 11h and 32h-33h, and says whether 32h-33h hold the CRC a PS/2 wants (on an AT they
  hold the century). `cmos fix` writes 0Eh = 00h, 10h = 40h, 11h = 09h, 12h = 90h (type 9: 900 x 15 x 17 in the AT's
  table, the drive fitted), 14h = 01h or 03h (with a coprocessor, as the kernel found at start: sysinfo's
  `fpu` byte), 15h-16h = 640, 17h-18h and 30h-31h = the extended memory sysinfo reports (int 15h AH=88h, which IBM's
  BIOS answers from 30h-31h); the kernel adds the checks. `date -s` gives a valid time and starts the divider.
  Not verified: whether the BIOS reads the AT's sum at 2Eh-2Fh at all (the accepted configuration above held 01DAh
  there, the sum of its bytes less 11h's 09h), and whether it checks the equipment byte's coprocessor bit.
- **To check on the PS/2 in 86Box:** boot perdiaOS (press F1 past any 161/162/163), run `cmos`, then `cmos fix`
  (the checksum line must say "valid", and the PS/2 CRC line "valid on a PS/2") and `date -s "YYYY-MM-DD HH:MM:SS"` with the time in UTC; `date` twice a few seconds apart
  shows the clock running. Close 86Box and start it again: the BIOS must stop with no 161, 162, 163 or 164 and no F1
  prompt, and `date` must go on from the time set (less the time 86Box was closed). If an error remains, `cmos`
  shows which bits of 0Eh the BIOS set.

### Floppy disk controller (ahead of step 8, `kernel/storage/fdc.inc`)
A NEC 765-compatible controller (an Intel 82077 or its kind on the PS/2 and in QEMU), IRQ 6, DMA channel 2.
Decided 2026-12-07: floppies are read by this driver, not the BIOS; since step 11b the hard disk is too ("Hard disk
controllers", below). Since 2026-12-10 (step 11a) the driver is
code of the storage segment (docs/STORAGE.md), under the block cache: `kernel/storage/disk.inc` sends each read to
the drive's driver by its number (below 80h: a floppy).

| Port | Register | Bits |
|---|---|---|
| 3F2h | DOR, digital output (write) | 0-1 drive select; 2 clear = held in reset; 3 IRQ and DMA on; 4-7 motors of drives 0-3 |
| 3F4h | MSR, main status (read) | 7 RQM: the FIFO is ready; 6 DIO: 1 = a byte for the CPU, 0 = the controller wants one; 4 busy |
| 3F5h | FIFO, data | command bytes in, result bytes out |
| 3F7h | CCR, configuration control (write) | 0-1 data rate: 0 = 500 kbit/s, 1 = 300, 2 = 250, 3 = 1 Mbit/s |

A command is written byte by byte into the FIFO, each after the MSR shows RQM set and DIO clear; its results are read
the same way with DIO set. Commands used: SPECIFY (03h, DFh, 02h: step rate 3 ms at 500 kbit/s, head unload and load
times, DMA mode), RECALIBRATE (07h, drive), SEEK (0Fh, head * 4 + drive, cylinder), SENSE INTERRUPT STATUS (08h:
ST0 and the cylinder, after a reset, a recalibrate or a seek), READ DATA (46h: MFM; then drive, cylinder, head,
sector, size 2 = 512 bytes, the track's last sector, gap 1Bh, FFh; seven result bytes: ST0, ST1, ST2, C, H, R, N);
with the multi-track bit (80h: C6h) it reads on from head 0's last sector to head 1's first. ST0's bits 6-7 are 00
for a normal end; any bit in ST1 or ST2 is an error. Decided 2026-12-10 (step 11a): a read is a RUN, from the sector
asked for to the end of its cylinder (at most 36 sectors, the track buffer's size), in one READ DATA, multi-track when
it crosses to head 1: the DMA count runs out at the run's end and its TC signal ends the command. A cylinder of a
720 KB disk (18 sectors) costs about two turns of the disk (400 ms at 300 rpm) where 18 one-sector commands could
cost up to 18 turns. A run that fails is tried again as its first two sectors (the block asked for) alone.
Decided 2026-12-10 (step 11c): the driver WRITES too: WRITE DATA (45h, C5h multi-track) takes the same bytes and gives
the same results, the 8237 reading memory (mode 48h) out of the same track buffer; a run of dirty blocks is written to
the end of a cylinder in one command, the rest in the next (kernel/storage/fdc_write.inc). A write is never shortened
as a failed read is; ST1's bit 1 (NW) says the disk is write-protected, and the write gives EROFS.

- **Reset:** the DOR's bit 2 low, held one tick, then high (bit 3 stays set, or the interrupt that follows is held
  back); then IRQ 6, four SENSE INTERRUPT STATUS (one per possible drive), the data rate and SPECIFY. Every drive is
  then recalibrated before its next seek. In QEMU a read of the MSR also ends a reset, so the reset is held with
  the timer and no register is read meanwhile.
- **The disk's kind:** the data rate comes from the BPB's sectors per track (9: 720 KB at 250 kbit/s, 18: 1.44 MB at
  500 kbit/s; also 15 and 36). Before the BPB is read, the rates are tried in that order until sector 1 of
  cylinder 0 reads. QEMU refuses a read at the wrong rate, as a real drive would fail to find the sectors. The
  kernel prints the result at start: `fdc: 720 KB, 250 kbit/s`.
- **Two drives:** drive 0 is A:, drive 1 is B:. The DOR selects one and runs its motor; each drive keeps where its
  heads are and the kind of disk it last read, since A: can hold the 720 KB boot disk (250 kbit/s) and B: a 1.44 MB
  pfs floppy (500 kbit/s); the data rate is the controller's, so it is written before every READ DATA, for the drive
  being read. A disk with no BPB (a pfs floppy) is probed: `disk_probe` reads sector 1 of cylinder 0 trying each rate,
  and the kind that read gives the sectors per track (`fdc_drive_spt`). QEMU's isapc has two drives
  (`tests/boot_test.py --floppy-b`).
- **Errors:** a read is tried three times; before each new try the controller is reset and the drive recalibrated,
  as the BIOS did. A recalibrate is tried twice (a 765 steps at most 77 times, short of an 80-track drive's 79). A
  wait for IRQ 6 (HLT, woken by every tick) gives up after 2 s, a wait on the FIFO after 0.5 s. Then EIO.
- **The motor:** switched on (and the drive selected) before a read, with a 500 ms wait when it was off; a 20 ms
  settling wait after each seek that moves the heads. Decided 2026-12-07: it is switched off by the timer, three
  seconds after the last read: `storage_tick` is called at every tick of `pit.inc` (one of its tick hooks) and counts
  down; a read stops the count first, so the tick and the driver never write the DOR at once.
- **The BIOS:** its timer handler is still called at 18.2 Hz (for its time of day and its hard disk code) and counts
  down a motor timeout at 0040:0040; at 0 it writes 0Ch to the DOR (motors off). IBM's BIOS counts down without
  checking for 0, so 0 is no way to stop it. Decided 2026-12-07: `storage_tick` sets that count to FFh at every tick,
  so it never reaches 0. The BIOS's own floppy state (0040:003E-003F) is left alone after start, when its motor
  bits tell the driver which motor the boot sector's reads left running. int 13h is closed to floppies: its vector
  goes to a guard that passes hard disk calls on to the BIOS and stops the kernel with a panic on a floppy call.
- **To check on the PS/2 Model 30-286 in 86Box:** its controller also has status registers A and B (3F0h, 3F1h,
  not used); its disk-change line (3F7h read, bit 7) reads the other way round from an AT's (not used yet); on an
  82077 in PS/2 mode the DOR's bit 3 is ignored. Whether it interrupts after a reset with bit 3 set, the step rate
  for its 1.44 MB drive reading a 720 KB disk at 250 kbit/s (6 ms), and the spin-up and settle waits are what the
  real machine shows and QEMU cannot. A second drive (B:) has not run on the PS/2: the machine has one drive bay, and
  whether 86Box's ibmps2_m30_286 takes a second drive, and its BIOS then counts two (CMOS 10h, the equipment byte),
  is to be seen; the driver's second-drive path is tested in QEMU only.

### PC speaker (`kernel/drivers/speaker.inc`)
The 8254's counter 2 (port 42h) in mode 3 (command B6h to port 43h, then the divisor's low and high bytes) makes a
square wave of 1 193 182 / divisor Hz; port 61h's bit 0 is the counter's gate and bit 1 connects its output to the
loudspeaker (both set: the tone sounds; the port's other bits are kept). `speaker_tone` starts a tone;
`speaker_tick`, a tick hook, ends it after its ticks. Programs ask with ioctl KIOCSOUND and KDMKTONE on a terminal;
the terminal's bell (BEL) is a tone of 750 Hz for 120 ms. docs/SOUND.md has the interface.

### Sound Blaster 16 and its FM chip (`kernel/drivers/sb16.inc`)
An ISA card at base 220h, IRQ 5, 8-bit DMA channel 1, 16-bit DMA channel 5; the driver takes these as fixed.
- **The DSP**: reset by writing 1, then 0, to 226h; it answers AAh at 22Ah (readable when 22Eh's bit 7 is set). A
  command or argument is written to 22Ch once its bit 7 reads 0. Detection is that reset (a machine without the
  card reads FFh). Commands used: E1h (version: 4.xx is a Sound Blaster 16; 2.00 the oldest the driver takes), D1h
  (output on), 40h (time constant: 256 - 1 000 000 / rate), 48h (block size less one), 1Ch (8-bit auto-initialised
  output), DAh (stop after this block), D0h (stop now); and the 16's own: 41h (the rate in Hz, high byte first),
  B6h / C6h (16-bit / 8-bit auto-initialised output, then a mode byte, 10h signed and 20h stereo, and the block's
  length in samples less one), D9h and D5h (as DAh and D0h, for 16-bit).
- **The interrupt** (IRQ 5) comes at the end of each block; reading 22Eh acknowledges an 8-bit transfer's, 22Fh a
  16-bit one's.
- **DMA**: channel 1 of the first 8237 (address 02h, count 03h, page 83h; mode 59h: single, auto-initialise, memory
  to device) over a 4 KB ring in the kernel's tables; for 16-bit samples channel 5 of the second 8237 (address C4h
  and count C6h, both in words; page 8Bh; mask D4h, mode D6h, flip-flop D8h), over the same ring.
- **The mixer**: 224h takes a register's number, 225h its value; 30h-35h are the master, voice and FM volumes, left
  and right (the top 5 bits of each byte). They are `/dev/mixer`'s six bytes.
- **The FM chip** (OPL2-compatible, 388h the register's number and the status, 389h the value): detected by its
  timers (status E0h bits 00h with both timers reset, C0h once timer 1, started from FFh, has run out); written with
  six status reads after the number and thirty-five after the value, the waits the OPL2 needs.
In QEMU the card is `-device sb16` and the FM chip `-device adlib`; in 86Box the card carries both.

### DMA controller (ahead of step 8, `kernel/storage/dma.inc`)
The first 8237 (8-bit channels 0-3); the floppy controller uses channel 2, the PS/2's XTA hard disk controller
channel 3 (address 06h, count 07h, page 82h; mode 47h to read the disk, 4Bh to write it: `dma_setup` takes the mode
with its channel). Setting up a read (from the device into
memory): mask channel 2 (0Ah = 06h), clear the byte flip-flop (0Ch), mode 46h (0Bh: single transfer, address counts
up, no auto-initialise, write to memory, channel 2), the address's low 16 bits (04h, low then high), its bits 16-23
in the page register (81h), the count minus one (05h, low then high), and unmask (0Ah = 02h). The 8237 counts only
the low 16 bits, so a buffer must not cross a 64 KB boundary, and the page register reaches 16 MB. Since 2026-12-10
the floppy's one DMA buffer is the TRACK BUFFER (`disk_track`, 18 KB: a 1.44 MB floppy's cylinder) in the kernel's
tables (KTAB_SEG, 90000h on, inside the page 90000h-9FFFFh, which kernel.layout checks); the block cache copies each
block of a run out of it into its buffers in extended memory (docs/STORAGE.md). `dma_setup_read` takes the buffer's
physical address, checks the boundary anyway and panics if a buffer ever crosses it.

### Hard disk controllers (step 11b, `kernel/storage/hd.inc`, `xta.inc`, `ata.inc`)
The one hard disk is drive 80h, `/dev/hda` (docs/STORAGE.md, "The hard disk"). At start the ATA ports are tried, then
the XTA controller's; an empty bus reads FFh, so each machine finds its own. The banner then says what was found:
"hda: XTA, IBM type 9 (CMOS 9), 900 x 15 x 17, 112 MB" on the PS/2, "hda: ATA, LBA, 900 x 15 x 17, 112 MB" in QEMU.
- **XTA (the PS/2 Model 30-286's board; 86Box's "internal" controller, `src/disk/hdc_xta_ps1.c`):** 320h DATA, 322h
  ASR (read: 02h interrupt request, 04h busy, 10h data request) and ACR (written: 01h DMA, 02h interrupt, 80h reset),
  324h ISR (read, cleared by it: 80h termination, 40h invalid command, 20h command rejected, 01h equipment check;
  02h is a corrected sector, not an error) and ATTENTION (written: 10h data, 20h sense summary block, 80h command
  control block). IRQ 14, DMA channel 3. A command is a 6-byte CCB written through DATA (each byte when the ASR shows
  data request): the command (READ 1, WRITE 9) in bits 4-7 of byte 0 with AUTO-SEEK (04h) and ECC (01h: 86Box checks
  every sector against a 48-bit code, and fails every read without it), the head and the cylinder's bits 8-9, the
  cylinder's low byte, the sector (from 1), 02h, the count; then ATTENTION's data bit, the sectors by DMA, and at the
  end busy clear and interrupt request set. The drive's IBM type is byte 12 of the 14-byte sense summary block, made
  afresh by a reset; IBM's table of types 1-44 gives the geometry (type 9: 900 x 15 x 17), and the CMOS's byte 11h is
  the fallback. Not run in QEMU (it has no XTA controller): checked on the PS/2 by the banner's line and
  `tools/ps2_check.py`'s hda row (TECH_DEBT.md TD-452).
- **ATA (an AT's IDE channel; QEMU's `-device ide-hd` with `cyls=900,heads=15,secs=17`):** 1F0h data (16 bits),
  1F2h count, 1F3h-1F5h sector and cylinder or LBA bits 0-23, 1F6h drive and head or LBA bits 24-27 (A0h CHS, E0h
  LBA), 1F7h status (80h busy, 08h DRQ, 20h fault, 01h error) and command (ECh IDENTIFY, 20h READ SECTORS, 30h WRITE
  SECTORS), 3F6h control (02h nIEN, 04h SRST). Polled with nIEN set: IRQ 14 never comes from it. IDENTIFY's words 1, 3
  and 6 give the geometry, 49 bit 9 LBA, 60-61 the sectors.
- **Errors:** a command is tried three times, the controller reset between; a read tried again reads its first block
  only. A wait gives up after 2 s (a byte of an XTA block after 0.5 s). Then EIO.

### COM1 (steps 0-2, `kernel/drivers/serial.inc`)
8250-compatible at 3F8h, 115200 8N1 (divisor 1, `SERIAL_BAUD`): line status (3FDh) bit 5 = ready to send, bit 0 = a byte has arrived; FFh means
no chip. COM1 is a second console: what is typed there is read like keys, and a terminal's escape sequences for its cursor
and editing keys (ESC [ A, ESC O A, ESC [ 3 ~, ...) are read as those keys (kernel/console.inc); an ESC with nothing
after it for 50 ms is the Esc key. Bytes are sent by polling. A received byte raises IRQ 4 (IER bit 0, MCR OUT2, IRQ 4
unmasked through pic.inc), whose handler takes every byte waiting (while LSR bit 0 is set) into a 2 KB ring (in the kernel's tables) and
sends the 8259 its EOI; reading for a key takes from the ring. Taking bytes at once lets Ctrl+C (03h) stop a busy
program (kernel/console.inc). ISA interrupts are edge triggered and the chip holds its line high while a byte waits,
so a byte that arrives just as the handler finishes raises no new interrupt: every read also takes what the chip holds.
When the ring is full the byte is left in the chip and IER is set to 0 until there is room, so the sender is held
back rather than bytes lost (in QEMU; a real 16450 overruns instead).
The Model 30-286's port is a 16450 (86Box: `ns16450`): no FIFO, so at 115200 an interrupt comes every 87 us and a
byte not taken before the next one is lost; 86Box, like the chip, reads its host side at the set speed whether or not
the guest keeps up. The ring holds more than the serial link's largest block (1029 bytes) and each block is
acknowledged, so the sender never has more than a block in flight; a block hurt by an overrun is sent again
(docs/LINK.md). While a program has /dev/ttyS0 open (kernel/fs/ttys.inc), COM1 carries its raw bytes and the console
leaves it alone.

### NE2000 network card (step 18, `kernel/drivers/ne2000.inc`)
Decided 2026-12-07: the network card is Novell's NE2000, the ISA card most systems of the period had a driver for
(86Box's `novell_ne2k`, QEMU's `ne2k_isa`), at 300h with IRQ 9 (the card's "IRQ 2" setting: on an AT that pin is
the second interrupt controller's IRQ 9). Both are fixed in the driver (`NE_BASE`, `NE_IRQ`).

The card is National Semiconductor's DP8390 controller, 16 KB of memory of its own, and a PROM with its address:
- **Ports** 300h-30Fh are the controller's registers, in pages chosen by the top bits of the command register (CR,
  300h): page 0 the working registers (PSTART/PSTOP/BNRY: the receive ring; TPSR/TBCR: the frame to send; ISR/IMR:
  events and which of them interrupt; RSAR/RBCR: remote DMA; RCR/TCR/DCR: set-up), page 1 the station address
  (PAR0-5), CURR and the multicast filter. 310h is the data port; reading and then writing 31Fh resets the card.
- **Its memory** (4000h-7FFFh, pages 40h-7Fh) is reached only through "remote DMA": an address and a count are
  written, then the data port is read or written a word at a time. Pages 40h-45h hold the frame being sent, 46h-7Fh
  are the receive ring. The first 32 bytes of address 0 are the PROM: each byte of the address twice.
- **Probe**: reset; write "stop" (21h) to CR and read it back: an empty slot reads FFh.
- **Set-up**, in the datasheet's order: stop; DCR 49h (word transfers); RBCR 0; RCR monitor; TCR loopback; the ring's
  pages; ISR cleared; the station address and CURR in page 1; then IMR 1Fh, RCR 04h (frames for this address, and
  broadcasts), TCR 0, start (22h).
- **Receiving**: the controller stores each frame at page CURR behind four bytes (status, the next frame's page, the
  length with those four bytes). The driver keeps the next page to read; the ring is empty when it equals CURR; BNRY
  is set to the page before it. A frame is read straight into the caller's buffer (REP INSW), in two pieces when it
  wraps round the ring's end. A real card stores the frame's CRC too (four more bytes); QEMU's does not.
- **Sending**: remote write to page 40h (zeros up to 60 bytes), the length in TBCR, CR 26h; the TXP bit of CR stays
  set until the frame is out.
- **The interrupt** only acknowledges ISR (writing a bit clears it), counts, and wakes the sleepers; it reads ISR
  until it is clear, since the 8259 sees edges.
- **Overflow** (ISR bit 4: a frame arrived with the ring full): the datasheet's procedure, in `ne_read`: note TXP,
  stop, wait at least 1.6 ms, clear RBCR, loopback, start, take a frame out, clear the overflow bit, leave loopback,
  and send again a frame whose transmission the stop cut short.
- The counters (`ETH_GETSTATS`): frames in and out, from the driver; errors and missed frames also from the
  controller's own tallies (page 0, read at 0Dh-0Fh).
Checked on QEMU only so far (TECH_DEBT.md TD-222): QEMU's card never raises the overflow bit (it holds frames back
when the ring is full), so the overflow procedure is written from the datasheet and not exercised by a test.

## QEMU (`-M isapc`), the test machine
A generic ISA PC with a 486, 1 MB, a standard VGA and a 1.44 MB floppy drive. It runs the short check only; nothing
in perdiaOS is written for it alone. Unless told otherwise (`-nic none`), QEMU gives this machine an NE2000 at 300h,
IRQ 9 on its user-mode network: the kernel's driver finds it in every test, and only the network's tests
(tests/net_test.py, docs/NETWORK.md) use it. The sound tests add `-device sb16`, `-device adlib` and the PC speaker, all
recording into a .wav file (docs/SOUND.md, "Machines"); the other tests run without a sound card. The 486 has its
FPU inside and reports its errors through IRQ 13, as an AT with a 287 does; `build/perdia_nofpu.img` is the same
floppy with a kernel that behaves as on a machine without one (the `fpu.none` tests). The machine's
8042 has a PS/2 mouse with a wheel on IRQ 12, which the tests move through QMP (docs/MOUSE.md, "Tests").

## Notes on the emulation (86Box 6.0)
- 86Box reads `86box.cfg` (lower case) from the VM folder; a card's own settings are in a section named
  `[<card name> #<n>]` (for example `[BocaRAM/XT #1]`), with numbers in decimal.
- The Intel AboveBoard and the AST RAMpage are compiled out of the 6.0 release build; the BocaRAM/XT is the
  period EMS board that is built in.
- 86Box 6.0's WDXT-150 runs Amstrad's own XTA BIOS (the PC3086's `c800.bin`): its setup for the plain card falls
  through to the PC3086 case.
- Both machines' video is fixed to the board; no other card can be fitted in its place.
- A sound card is named in `[Sound]` (`sndcard = sb16`) and its settings are in `[Sound Blaster 16 #1]` (the card's
  name and its place among the sound cards): `base` in hexadecimal (0220), `irq`, `dma`, `dma16` and `opl` in
  decimal. Read from 86Box's source (src/sound/sound.c, src/sound/snd_sb.c, src/config.c), not yet run.

## POST error 1101 in 86Box
Seen 2026-12-07 on the PS/2 Model 30-286 in 86Box 6.0, with a valid CMOS: POST shows `1101` (the serial port) and
waits for F1. The BIOS's test puts the board's UART into loopback (MCR = 10h), sends one byte, waits about 27 ms and
expects it back; 86Box's UART does not return it. With 86Box's own COM ports switched on or off the result is the
same, so it is the emulator, before perdiaOS runs. A real Model 30-286 passes it. Still to see: whether COM1 works
for perdiaOS in 86Box outside loopback (the serial console and the serial link need it).
