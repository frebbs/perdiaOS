# The mouse

How perdiaOS reads a PS/2 mouse and what it gives programs (step 13, the kernel's side). The pointer on the screen
is the window server's work (docs/GUI.md, "The pointer": `user/wm/pointer.inc`, `cursor.inc`).

| Part | File | Job |
|---|---|---|
| The driver | `kernel/drivers/mouse.inc` | the 8042's second port, finding and setting up the mouse, IRQ 12, packets put together a byte at a time |
| The controller | `kernel/drivers/kbd.inc` (`kbc_irq`, `kbc_command`, `kbd_send`) | one handler for both of the 8042's interrupts; the routines both drivers write through |
| The device | `kernel/fs/mouse.inc` | `/dev/mouse`: movement added up, buttons kept apart, read and poll |
| Pointer events | `kernel/syscall/win_format.inc`, `kernel/fs/win_queue.inc` | `WIN_EV_POINTER` from the window server to a window's program |
| Test programs | `user/bin/mousetest.asm`, `user/bin/ptrtest.asm` | the packets as text; the pointer events' relay |

## The hardware
The 8042 keyboard controller has a second port for a pointing device (the PS/2's "auxiliary" port). Its bytes come
out of the same buffer as the keyboard's, port 60h; bit 5 of the status (port 64h) says whose the waiting byte is,
and the mouse's bytes raise IRQ 12, on the second interrupt controller, where the keyboard's raise IRQ 1.
docs/HARDWARE.md ("Mouse") has the commands and the packet's bits.

**One handler for both interrupts** (decided 2026-12-07). The two devices share one buffer, so the handler of
either interrupt can find the other device's byte waiting; a handler that dropped it would lose a key or shift
every later mouse packet by a byte. `kbc_irq` serves IRQ 1 and IRQ 12 alike: it reads the status, then the byte,
and hands it to the keyboard's driver or the mouse's by the status bit, as Linux's i8042 driver does. The
keyboard's lights still work while the mouse reports: their command and its acknowledgement travel on the
keyboard's side of the controller.

**Starting.** `mouse_init` runs before the keyboard's driver takes its interrupt, with both interrupts masked,
and reads answers by polling with a time limit (0.6 s an answer). It switches the second port on (A8h), writes the
controller's mode byte whole (47h: decided 2026-12-07, written rather than read and changed, since the answer to
"read the mode" cannot be told from a key's byte arriving at that moment), resets the mouse (FFh: FAh, AAh, 00h),
knocks for the wheel, sets 60 packets a second and 8 counts a millimetre, starts the reporting (F4h) and unmasks
IRQ 12.

**No mouse.** When nothing answers the reset (or any later command), the second port is switched off again
(A7h) and `/dev/mouse` gives ENODEV; the keyboard is as it was. Switching the port off matters: a byte from a
port nobody reads would sit in the controller's buffer and stop the keyboard behind it. A mouse plugged in later
is not found (TD-250).

**The wheel.** The driver sends the IntelliMouse's knock (sample rates 200, 100, 80) and asks the mouse its kind:
3 means packets of four bytes, the fourth the wheel; a mouse that says 0 keeps three.

**Packets.** Each interrupt brings one byte. The first byte of a packet must have bit 3 set; a byte that comes
30 ms or more after the one before starts a new packet whatever was half read (the bytes of one packet are a
millisecond or two apart); a packet with an overflow bit is dropped. So a lost byte costs at most the packets
until the mouse next rests, not every packet from then on. While no program has the device open, whole packets
are dropped at once.

## /dev/mouse
Decided 2026-12-07: the interface is Linux's `/dev/input/mice` (and its device number, major 13, minor 63), under
the name `/dev/mouse`: /dev has no subdirectories (kernel/fs/dev.inc), and one would cost more of the kernel than
the device does. Each `read` gives ONE packet of four bytes, the same from any mouse:

| Byte | Holds |
|---|---|
| 0 | bit 0 the left button, bit 1 the right, bit 2 the middle (1: held); bit 3 always 1; bit 4 set when dx is negative, bit 5 when dy is |
| 1 | dx: the movement to the right, a signed byte, -127 to 127 |
| 2 | dy: the movement UP, a signed byte (the mouse's own direction: a pointer on the screen subtracts it) |
| 3 | the wheel, a signed byte: positive when it turns towards the user; 0 from a mouse without one |

- **Movement adds up between reads.** A reader that comes back late finds one packet with the sum of everything
  since, never a backlog: the window server on a 286 cannot fall behind the mouse. A sum too large for a byte is
  given over as many reads as it takes (127 at a time).
- **Buttons are never merged.** When the buttons change, the kernel starts a new packet behind the one it was
  adding to (a ring of 8), so a press and its release between two reads are both read, in order, each with the
  movement that came with and after it. Only with seven changes unread does the newest packet take the buttons and
  a change is lost.
- **read** sleeps until there is a packet (or a signal: EINTR); a count below 4 is EINVAL. **poll** says POLLIN when
  a read would not sleep (kernel/syscall/sys_poll.inc).
- **The reader is woken from the interrupt**, and handed the CPU (`sched_hand_to`): when the interrupt came while
  a program ran, the handler returns through the scheduler's switch, so the reader runs before the interrupted
  program goes on, not at the next tick. This happens once per batch: only a packet that finds nothing waiting
  wakes anybody; those that add to what waits cost a few instructions.
- **One process at a time**: a second open gives EBUSY (a child given the descriptor by fork may read; its closing
  does not count). Without a mouse an open gives ENODEV. The window server opens the device when it starts and
  keeps it: while /bin/wm runs, /bin/mousetest finds it busy.

## Pointer events
The window server reads /dev/mouse, keeps the pointer, and sends the graphical window under it (over its inside;
or the window a button was pressed in, until every button is released: a grab) an event through /dev/win
(docs/WINDOWS.md): `WIN_EV_POINTER` (8), a and b the pointer's x and y in pixels of the window's inside (signed), c
the buttons held (`WIN_BUTTON_LEFT` 1, `_RIGHT` 2, `_MIDDLE` 4). A press or a release is a change of c between two
events; libui (docs/APPLICATIONS.md, "The pointer") turns them into what its widgets do, and libwin's
`win_next_event` returns x and y in CX and DX.

In a window's queue (8 events) a pointer event that only moves the pointer replaces the movement queued before it,
when that one is still unread and is the newest event in the queue: a slow program finds where the pointer is now
and is never flooded. An event that changes the buttons is always queued, and so is the first movement after it:
a press and a release reach the program in order, at the place they happened, and a key keeps its place among
them. The kernel knows a movement from a change by the buttons of the pointer event before it, which it keeps
with the window.

## Test programs
- `mousetest` prints each packet ("mouse: b=1 dx=12 dy=-3 dz=0"), waiting in poll; `-b` sleeps in read; `-k` reads
  only when Enter is typed, then everything that waits (what a slow reader finds); `-q` adds the movements up and
  prints the sums at each change of the buttons.
- `ptrtest` takes the window server's place (it cannot run beside /bin/wm), opens a window in a child, posts
  eleven events in one write and prints the seven the child reads.
- /bin/wintest prints "wintest: pointer X,Y B" for a pointer event, and /bin/uitest "pointer X,Y B" for one on no
  widget (a widget's are its usual lines).

## Tests
`tests/boot_test.py --mouse DX,DY[,BUTTONS[,WHEEL]][*N]` moves QEMU's PS/2 mouse through QMP (`input-send-event`);
DY counts down the screen, so the packet's dy has the other sign. QEMU's mouse answers the wheel's knock and cannot
be taken out of the machine, so two more kernels are built: `-DPERDIA_TEST_NO_MOUSE` (the mouse is set up and left
reporting, then taken for absent) and `-DPERDIA_TEST_NO_WHEEL` (no knock).

| Test | Checks |
|---|---|
| `mouse.device` | /dev/mouse in /dev; a movement, one longer than a byte, each button, the wheel both ways; poll, then read; EBUSY for a second opener, free again after the first ends |
| `mouse.sums` | three movements unread are one packet; a press and release unread are two; a drag comes apart at the changes of buttons; nothing gives nothing; ten changes unread fill the ring and end on the buttons as they are |
| `mouse.none` | no mouse: ENODEV, and the keyboard and its lights work while the machine's mouse is moved |
| `mouse.no_wheel` | packets of three bytes: the same four from the device, the wheel 0 |
| `mouse.text_console` | the text-mode kernel has the mouse |
| `mouse.relay` | pointer events through /dev/win: movements merged, changes of buttons and a key kept in order |
| `mouse.slow_cpu` | at a 286's speed: the mouse moved hard while the console scrolls and keys are typed: every key arrives, Caps Lock's light command is answered, and no movement is missing from the sums |

A terminal window reports the pointer to a program that asks for it, as xterm does: docs/GUI.md, "The pointer" (the
mouse in a terminal).

The window server's tests of the pointer (`wm.pointer` and the others) are listed in docs/GUI.md, "How the tests
check it".

## Limits
TECH_DEBT.md, TD-250 to TD-252: no hot-plug, no resend on a refused command, no acceleration or scaling, one
reader, no five-button mice; the 86Box machine's mouse has not been run. The window server's side: TD-266.
