# Programs: what some of the programs in /bin do

Each section below is one program: what it shows, its keys and arguments, how it is built, and its tests. The
programs use only the shared libraries (docs/LIBRARIES.md) and the system calls, and add no kernel code of their own
(docs/CONVENTIONS.md, "The kernel's 64 KB": btop reads the CPU time the kernel counts for every process,
docs/PROCESSES.md); each is installed with a manifest in /usr/share/apps (docs/APPLICATIONS.md, "Manifests"). Programs that exist only for the
tests (uitest, ptrtest, spin and the others PLAN.md, "Manual pages", lists) are in /bin of build/perdia_tests.img, not of
the floppy a person gets; the tests that run them boot that image. Every program installed has a manual page
(/usr/share/man, `man NAME`; CLAUDE.md).

**On the applications disk** (docs/DISK.md; decided 2026-12-10): snake, life, mandel, demo (the tour), fetch, calc, fcalc,
clock, mines, stack and solitaire are not on the system floppy. Each is `/apps/bin/NAME` when the disk in drive B: is mounted on /apps (the
shell, the window server and the launcher look there after /bin), its manifest is `/apps/share/apps/NAME.app` (the
tour's is tour.app) and its page `/apps/share/man/man1/NAME.1`; read `/bin/NAME` below as `/apps/bin/NAME` for them.
Their tests boot with the disk in B: (`BOOT_TEST` in CMakeLists.txt).

## btop
`/bin/btop` (`user/bin/btop.asm`, its drawing in `user/btop/draw.inc` and `user/btop/rows.inc`; the manifest
`/usr/share/apps/btop.app`, "Sys monitor", terminal = false) is a system monitor in the look of btop, in a graphical
window (docs/WINDOWS.md) drawn with libgfx and libwin:

    ╭─ cpu ─────────── 10:15:42 ──── up 0:01:23 ─╮
    │                                      ▂▅███ │   the CPU's use, a bar a second, scrolling left:
    │                                      █████ │   green, yellow, red from the foot to the top
    ╰─ CPU  37% ─────────────────────────────────╯
    ╭─ mem ──────────────────────── 639K total ──╮
    │ Used  ████████░░░░░░░░░░░░░░░░░░    268K  │   the memory used and free, and the libraries'
    │ Free  ██████████████████░░░░░░░░    371K  │   blocks; the used meter turns yellow from
    │ Libs  ░░░░░░░░░░░░░░░░░░░░░░░░░░      3K  │   50 %, red from 80 %
    ╰────────────────────────────────────────────╯
    ╭─ proc ──────────────────────── 3 procs ────╮
    │   PID NAME       S TTY  CPU%  MEM          │   the busiest first; the selected one in the
    │     2 spin       R tty1  98%   2K          │   theme's accent colour
    │     1 sh         S tty1   0%  13K          │
    ╰─ k kill  q quit ───────────────────────────╯

- **Keys:** Up and Down select a process (the selection follows it when the order changes), k or Delete send it
  SIGTERM (it leaves the list once it has ended), q, Esc or the window's close (Alt+Q) end btop. SIGTERM ends btop
  too, and the window closes with it. `btop N` ends by itself after N seconds.
- **Any tile:** the boxes are sized from the window's inside on every expose: the cpu box a quarter of the height
  (40 to 200 pixels), the mem box only in a window at least 260 pixels tall, the list the rest; rows are cut to the
  width. The corners are rounded with short lines (libgfx has no small arcs).
- **The numbers:** once a second (a timer event) btop reads `/dev/procs` and takes the differences of the CPU ticks
  since the last reading (docs/PROCESSES.md, "CPU time"): a process's CPU% is its share of all the ticks, the CPU's
  use 100 % less the idle record's share. Zombies are not listed (they hold no memory and run no more). MEM is each
  process's memory block in KB (/dev/procs' `mem`: its image and its libraries' instance data), and the Libs meter
  sysinfo's `sharedram`, the libraries' blocks (docs/PROCESSES.md, "Memory"). The time (UTC, shown as the zone of /etc/TZ makes it: docs/HARDWARE.md) and the uptime come from time() and sysinfo().
- **Cheap on a 286:** an expose draws everything; each second then draws only what changed: the bars whose height
  changed, and only the part that changed (a growing bar gets its new part, a shrinking one has its top rubbed out),
  the meters whose value changed, the rows whose text changed (each row's last text is kept), the count, and the
  time and uptime in the border. It all goes in libgfx batches, sent at the end.
- **Tests:** `btop.monitor` (beside `spin &`: the border, a rounded corner, the titles, spin first with its bar at
  100 %, three processes, the selection moved with Down and Up, k ends spin and the count drops to two, q closes the
  window), `btop.tile` (a third tile, 302 x 214: no mem box; Alt+Q; `btop 2` ending by itself; kill closing the
  window) and `btop.launcher` (started from the launcher; Esc), in CMakeLists.txt. `launch.console` lists it.

## calc
`/bin/calc` (`user/bin/calc.asm`; the manifest `/usr/share/apps/calc.app`, "Calculator", terminal = false) is a
pocket calculator written with the widget library (docs/APPLICATIONS.md, "Writing a libui program"): a display, the
pending operation above it ("12 +"), and twenty buttons in five rows that fill the window:

    C   +/-  %   /
    7   8    9   *
    4   5    6   -
    1   2    3   +
    0   <-       =

- **Keys:** the digits, `+ - * / %`, `=`, Backspace (the last digit off), c or Delete (clear), n (the sign) do
  what the buttons do; the arrows and Tab walk the buttons and Enter or Space press the focused one. After a key
  typed the focus is on "=", so Enter gives the result. q, Esc or the window's close end it.
- **The arithmetic:** whole numbers of 32 bits, signed (to 2147483647 either way), kept as two words: add with
  carry, multiply a word at a time on the magnitudes, divide by shifting and subtracting; operations are worked
  out left to right as they are typed, with no precedence; an operator typed after another replaces it. `/`
  rounds towards 0 and `%` has the dividend's sign, as C's. A result that does not fit says "Overflow", a
  division by zero "Cannot divide by zero"; the next key starts again.
- **The program is its table:** each button's record holds the key it stands for (`.value`), and one handler
  serves them all; the mouse will press them with no change here (step 13).
- **Tests:** `calc.keys` (the sums above from the keyboard, both errors, the remainder, the sign), `calc.buttons`
  (the arrows and Enter or Space on the buttons, the focus's colour), `calc.launcher` (Alt+R, Calculator: it floats, as its manifest asks).

## demo
`/bin/demo [-f]` (`user/bin/demo.asm`, its script in `user/demo/scenes.inc`; the manifest
`/usr/share/apps/tour.app`, "Tour", terminal = true) is THE TOUR: a terminal program that shows perdiaOS by running
its other applications, a scene at a time, each on a workspace of its own, and closing each when its scene is over.
Alt+R, Tour, Enter starts it. Its own window is the narration: a title in colour, a few lines saying what is shown
and what to notice, and the free memory (sysinfo, below and above 1 MB) before the scene, while its programs run and
after they have ended, so each program is seen to give its memory block back.

| Scene | Workspace | Runs |
|---|---|---|
| perdiaOS tour | 2 | `fetch`, in the tour's own terminal |
| the Game of Life | 3 | `life 120` (30 seconds) |
| the Mandelbrot set | 4 | `mandel 4` (4 seconds after the drawing, which takes what the CPU needs) |
| Snake | 5 | `snake -d 25`: the program plays |
| multitasking | 6 | `btop 60`, `life 160` and `mandel 4` at once; btop shows the CPU shared and ends last |
| the end | 1 | the free memory at the start and at the end, the same |

- **How a scene runs:** the tour moves its own window to the scene's workspace (`ioctl(0, VT_WMWORKSPACE, n)`, not
  silent, so the screen follows: docs/WINDOWS.md, "Where it opens"), clears it, prints the narration, then runs the
  programs as a shell does (fork, execve in the child). A child is not its terminal's session leader, so a graphical
  program opens a new window beside the tour's instead of taking it over (docs/WINDOWS.md, "A terminal window's
  place"): each scene is the narration and its applications side by side. Each program ends by itself (its
  argument); the tour polls wait4 with WNOHANG every quarter of a second, and past a scene's guard (from 40 seconds
  to 4 minutes) it sends SIGTERM to those still running, SIGKILL two seconds later. Typed in a shell's window, where
  VT_WMWORKSPACE is refused, the tour plays every scene where it is.
- **The narration** is at most 36 columns a line, the width of a half-screen window. Decided 2026-12-07: the tour
  starts on workspace 2, not 1, because workspace 1 holds the console's shell window, which would halve the tour's
  window, and fetch's lines are 70 columns wide; it ends on workspace 1, where the person started it. The tour's
  window then holds until a key.
- **Ctrl+C** in the tour's window ends the tour and the programs of its scene: they are in its process group, the
  terminal's foreground group, and SIGINT's default action ends each; their windows close with them.
- **`demo -f`** plays every scene in a few seconds (life 8 or 16 generations, mandel 1, snake -d 3, btop 8, short
  pauses), for the tests and for recording; plain `demo` is paced for a person: about three minutes on a 286.

Tests: `demo.tour` (the fast tour from a test manifest, `disk-tests/etc/wm-tests/apps/tourfast.app`, on a 2 MB machine:
each scene's workspace, title and application, the three windows of the multitasking scene, the free memory before,
during and after, the same at the end; the window holds until a key), `demo.interrupt` (Ctrl+C stops the tour started
from its own manifest, and the fast tour during the life scene: life's window closes, ps lists only the shell) and
`demo.usage`. `launch.console` lists it.

## fcalc
`/bin/fcalc [EXPRESSION | -f FILE]` (`user/bin/fcalc.asm`; the manifest `/usr/share/apps/fcalc.app`, "FPU calc",
terminal = true) is a line calculator with real numbers, as UNIX's bc: it reads a line of arithmetic from the
terminal, prints its value, and reads the next, until end of file (Ctrl+D) or `quit`; `-f FILE` reads the lines of
a file instead. With other arguments it works them out as one line and ends (`fcalc 2^0.5`; status 1 for a line it
cannot read).

| It reads | Meaning |
|---|---|
| `12`, `0.5`, `.5`, `6.02e23` | numbers |
| `0x1F` | a whole number in hexadecimal (64 bits are exact) |
| `+ - * /` | the four operations; `*` and `/` first |
| `^` | a power, before the others and from the right: `2^3^2` is 512, `-2^2` is -4 |
| `( )` | parentheses, as deep as a line allows |
| `sqrt sin cos tan asin acos atan ln exp abs` | functions of a parenthesis; angles in radians |
| `pi`, `e` | the constants |
| `ans` | the last line's value (0 at the start) |
| `x = 2 * pi` | sets a variable (prints nothing); a name is a letter, then letters, digits and `_`, up to 8, in any case; 16 at most; fcalc's own names cannot be set |
| `hex 255` | the value as a whole number in hexadecimal: `0xFF` (rounded; below 2^63) |

Results have 12 significant digits, without zeros at the end (`0.1+0.2` is `0.3`); a number too large or too small
for that is written with a power of ten (`1e21`, `1.25e-8`). The FPU's errors stay masked: `1/0` is `inf`,
`sqrt(-1)` is `nan`; `0^0` is 1, as C's pow says. A line that is not arithmetic gets "fcalc: syntax error" (or
"fcalc: unknown name: y") and the next is read.

- **It needs the FPU.** Without one it prints "fcalc: this machine has no floating-point unit (FPU)" and ends with
  status 1: the kernel has no emulator (docs/PROCESSES.md, "The FPU"). (`calc` is the name of the integer
  calculator of the graphical applications; this one is the FPU's.)
- **A recursive descent parser**, one routine per level of the grammar (the file's header has the grammar). A
  value that must wait while the next operand is read is moved from the FPU's stack (eight registers) to the CPU's
  stack, 10 bytes, so nesting is limited by the program's 4 KB stack, not by the FPU.
- **Its input is read in reads of 128 characters**, and cut into lines (ended by a newline or a carriage return):
  a terminal gives a line a read, a file as much as fits. A line of 128 characters or more is thrown away with
  "fcalc: line too long"; the last line of a file may lack its newline.
- **The arithmetic is user/libm's** (`user/libm/math.inc`, `user/libm/text.inc`): a small static library, included
  as user/libapp is. `fp_has_fpu` (sysinfo's answer); `fp_exp`, `fp_ln`, `fp_pow`, `fp_pow2`, `fp_pow10`;
  `fp_sin`, `fp_cos`, `fp_sincos`; `fp_atan`, `fp_asin`, `fp_acos`; `fp_format` (a number as text, with a number of decimals or of significant
  digits) and `fp_parse`. Arguments and results are on the FPU's stack. Only the 8087's instructions are used: the
  287 has no sine, so an angle is reduced with FPREM to an eighth of the circle and FPTAN's ratio gives both sine
  and cosine; the arctangent is FPATAN, whose 8087 range (0 <= y < x) is kept by taking 1/t past 1 and pi/2 less
  the angle, and asin and acos are built on it (Decided 2026-12-10); exponentials go through F2XM1 and FSCALE, logarithms through FYL2X; text through FBSTP, the FPU's
  18 decimal digits. A square root is the instruction FSQRT.

Tests: `fpu.fcalc` (thirty lines and their answers, the mistakes, the arguments), `fpu.fcalc_names` (ans,
variables, hexadecimal both ways, the inverse trigonometric functions, 0^0, `-f` on a file with a line too long and
no last newline), `launch.console` (its manifest listed), `fpu.shared` (beside two other
programs using the FPU), `fpu.none` (the refusal).

## fptest
`/bin/fptest` (`user/bin/fptest.asm`) tests the FPU from a program (docs/PROCESSES.md, "The FPU"). It prints
numbers worked out and written by user/libm (pi, roots, e, logarithms, sines, powers, numbers read back from text),
whose digits the short check compares; then it forks and has parent and child count in the FPU at once, each
with its own numbers in all eight registers and its own control word, for two seconds; checks that a child of
fork has its parent's FPU and that a program started by execve has a fresh one; and that 1 / 0 with its mask
cleared ends a child with SIGFPE, also when the child never executes another FPU instruction and the error is
found at a switch. Without an FPU it says so and checks that an FPU instruction ends a child with
SIGILL. `fptest divide` and `fptest touch` do the two fatal things in the program itself, for the shell to
report. It ends with "fptest: ok", or "fptest: FAILED" after the last step that passed.

## fetch
`/bin/fetch` (`user/bin/fetch.asm`; the manifest `fetch.app`, terminal = true) prints the system at a glance, as
neofetch does on Linux: perdiaOS's logo, a "P" in codepage 437's block characters fading from cyan to blue, and
beside it `root@perdia`, the system and its version, the kernel (release, build, "286 protected mode"), the CPU
(with ", FPU" when the kernel found one), the
memory used and in all (below 1 MB, and above it on a machine that has some), the uptime, the shell, the window
manager, the display, the processes running and the shared libraries in /lib; under them the sixteen colours of the
palette in two rows of swatches. The labels are bright cyan, the values grey (ANSI escapes, kernel/ansi.inc).

Every value comes from a system call: `uname` (the names, the release, and the CPU as the kernel detected it before
it entered protected mode: i8086, i286 or i386; a 386 or later is shown as "run as a 286"), `sysinfo` (uptime,
memory, the process count, which is the number of records /dev/procs gives) and `getdents` on /lib (its `.so`
files). There are no users yet, so the user is always `root`. The widest line is under 80 columns; a narrower
window wraps lines, as the terminal does not tell programs its width (no TIOCGWINSZ yet).

Test: `fetch.run` (the values on the serial line, the labels' and values' colours in the grid).

## files
`/bin/files [DIR]` (`user/bin/files.asm`, a file's opening in `user/files/open.inc`; the manifest
`/usr/share/apps/files.app`, "Files", terminal = false) is a file manager written with the widget library:

    ( /Documents                         )      the path, in a field
    ────────────────────────────────────
     ../                      2026-12-07        directories first, in the second accent colour
     Counting-Clus    16384   2026-12-07        then files by name: the size in bytes, the day last written
    ────────────────────────────────────
    2 items                                     the status line: the count, "Find: co", what Enter did

- **Keys:** Up, Down, Page Up, Page Down, Home and End move the selection; Enter goes into a directory, or opens
  a file; Backspace goes to the directory above; letters typed select the first entry whose name starts with
  them (forgotten after two seconds); Shift+Tab or Tab reach the path's field, where a path typed and Enter go
  to that directory; Esc or the window's close end it.
- **Enter on a file** looks at its first bytes: a program (the executable format's magic) is started in a child
  process, as a shell starts one, and Files stays; it writes on the terminal Files was started from, and a
  graphical one opens its window beside Files'. **F2** shows the ARGUMENTS field under the list (a hidden widget
  until then: the keys go to it; Enter gives them back to the list): what is typed there, cut at spaces, is the
  program's argv after its name, for as long as the field is shown; F2 again hides it (no arguments). A text is
  shown in the VIEWER, a second face of the same window: its rows in a scrolling list (the same keys), Esc, q or
  Backspace going back. The rows are WRAPPED at the list's width (and made again when the window's width changes);
  the file is read a WINDOW of 8 KB at a time: Down, Page Down or End at the last row, with the selection already
  there, reads the next window (the file is opened again and lseek goes to the window), Up, Page Up or Home at the first row of a later window reads the one before; the status line
  says "256 lines at byte 8192 (more)" (the rows, where the window starts in the file, whether it goes on). The
  starts of the last 32 windows are kept. Anything else is said in the
  status line: "kernel.bin: not a text file", "libc.so: a shared library", "tty1: a device" (a device is never
  opened: its read might never return).
- **What it reads:** the program's own current directory is the one shown (chdir), so names need no paths:
  getdents for the names, stat for each entry's kind, size and time. /dev, /tmp and a floppy mounted on /mnt are
  directories like the others.
- **Copy, delete, rename** (user/files/ops.inc): F5 copies the selected file into /tmp, Delete removes it (unlink),
  F6 renames it to the name typed in the Arguments field (F2); each says so in the status line. A directory is
  never touched (no mkdir or rmdir).
- **Limits** (TD-203): 160 entries a directory; names of 63 characters (the row shows what the width leaves); a
  window of a text is 8 KB and 384 rows; no mkdir; only /tmp can be written.
- **Tests:** `files.browse` (the root, into /Documents, a long name cut, the text viewer paged to its end, back
  and up), `files.kinds` (finding by letters, a text, a file that is none, a device, a library, the path's
  field with a wrong path and a right one), `files.run` (`files /bin`: hello writes on the console and leaves no
  zombie; clock opens its own window), `files.many` (a directory of 132 entries and a name of 57 characters),
  `files.args` (F2, the Arguments field, hello's argv).

## life
`/bin/life [GENERATIONS]` (`user/bin/life.asm`; the manifest `life.app`, terminal = false) is John Conway's Game of
Life in a graphical window (docs/WINDOWS.md). Cells are 6 pixels apart, drawn as 5 x 5 squares in lime under
a line holding the generation's number ("Gen 123", and "paused" while paused) and, in a window wide enough, the
keys. The grid is as large as the window's inside allows (at most 104 x 76 cells; a half screen holds 50 x 70), and
its edges wrap. It starts with Gosper's glider gun at the top left, a pulsar at the bottom right and the
R-pentomino at the bottom left, each placed only when it fits with a free row and column round it.

| Key | Does |
|---|---|
| space | pause, and go on |
| n | one generation, while paused |
| r | a random soup (about 31 % of the cells alive; the series starts from the time), generation 0 |
| c | an empty grid with the patterns again, generation 0 |
| q, Esc, Alt+Q | end |

With a number, `life 200` ends by itself after that many generations (a tour of the programs starts it so). SIGTERM's
default action ends it as well; its window closes when the process ends, however it ends.

How it stays cheap on a 286: a cell is a byte, and the grid has a ghost border one cell wide that is filled from the
opposite edges before each generation, so counting a cell's eight neighbours is eight additions with no test for an
edge; the next generation is worked out into a second grid and copied back (two grids of 106 x 78 bytes, 16 KB of
the program's 64 KB). Only the cells that changed are drawn, each one fill request, in batches of 256 bytes (libgfx);
an expose draws everything. A timer event every 25 jiffies runs a generation, four a second; the window manager
keeps one timer event unread at most, so a slow machine skips ticks instead of falling behind. A resize keeps the
cells that are in both the old and the new grid. Decided 2026-12-07: cells of 6 pixels rather than 8, so that the
glider gun (36 cells wide) fits a half-screen tile without touching itself across the wrapped edge.

Tests: `life.keys` (the patterns drawn; space pauses, c resets, n runs one generation, checked on the R-pentomino's
cells; the counter climbs again; q ends), `life.resize` (a split redraws it at its new size; Alt+Q ends it) and
`life.end` (the usage; "life 8" ends by itself; SIGTERM ends it and closes its window). Each was checked by breaking
the code it guards.

## mandel
`/bin/mandel [SECONDS]` (`user/bin/mandel.asm`; the manifest `/usr/share/apps/mandel.app`, terminal = false) draws
the Mandelbrot set in a graphical window (docs/WINDOWS.md): the points c of the plane for which z = z * z + c, repeated
from z = 0, never leaves the circle of radius 2 are black; the others are coloured by how many steps z took to leave,
in bands of the 16 colours (indigo far outside, then violet, teal, cyan, green, lime, yellow, amber, rose, red,
magenta, pink and the text's greys, round again). At the start it shows -2.5 to 1.0 across, centred on -0.75, sized to the window's inside.

- **Fixed point first.** Decided 2026-12-07: the numbers are fixed point, format 3.13 (a 16-bit integer counting
  1/8192ths: 1.0 is 8192, the range -4 to 4), multiplied with the 286's IMUL (16 x 16 bits into DX:AX) and shifted
  back: integers are what every 286 has, and several times faster than a 287 (IMUL takes about 20 clock cycles, a
  287's FMUL 100 to 150). An overflow always means the point has escaped, so it is tested, not avoided. The 13
  bits limit the zoom (a pixel is at least 1/8192 of the plane): without an FPU, + stops there (x64 in half the
  screen).
- **The FPU below that.** Decided 2026-12-07: with an FPU (sysinfo says; `user/mandel/fpu.inc`) the view's centre
  and step are kept as doubles, and each drawing chooses its arithmetic: fixed point while the zoom allows it, the
  FPU from the first zoom fixed point cannot show, down to x2^40 (a pixel is then about 5e-15 of the plane, the
  end of a double's 16 digits). **f** draws on the FPU at any zoom, and back. The status text ends with the
  arithmetic in use, "fixed" or "FPU". Decided 2026-12-10: the two count an escape the same way, so they give the
  same picture: a fixed-point overflow (a part of z of 4 or more, which the FPU computes and tests at the next
  step) counts as the escape of the next step, and a c outside fixed point's range as an escape after one step.
- **Drawn progressively**, as the fractal programs of the era were: a pass of 8 x 8 blocks, then 4, 2 and 1, each
  pass computing only the points the passes before it did not (their colours are kept in a grid of nibbles, 38 KB at
  most) and sending each row's blocks of one colour as one rectangle, batched by libgfx.
- **It stays answerable while it draws, and takes all the CPU it is given** (`user/mandel/pace.inc`). A 286 at
  8-10 MHz does about 70 000 steps a second, so a picture takes seconds to a minute. The work is cut into slices:
  a slice computes points until its count of steps is reached (about 16 000 in fixed point), stopping in the
  middle of a row if need be, and sends what it drew; the program then looks whether an event waits (`poll` with a
  timeout of 0, which never sleeps; libc's `poll`) and reads it, or does the next slice at once. Keys, Alt+Q and exposes are so
  read between slices, and a key waits for one slice at most. A view change or an expose (a resize, the workspace
  shown again) starts the drawing again.
  Decided 2026-12-07: slices follow each other with no wait, and no timer event starts one. Before, each timer
  event (one a jiffy) brought one slice: right on a 286, whose slice outlasts the jiffy, but a faster machine
  slept until the next tick after each slice (QEMU at full speed: idle 96 to 100 % of the time while drawing).
  Decided 2026-12-07: an FPU slice's count of steps is measured, not fixed, because a step costs a 287 several
  times what it costs a 287XL or a 486: the kernel's jiffies are read before and after the slice (`times`), and
  the budget for the next is halved when it took over 200 ms and doubled under 50 ms (128 to 32 768 steps, 1 024
  at the start). The first version doubled past its largest budget into 0 (a 16-bit shift), which left one row a
  slice, one slice a tick: nine seconds a picture on any fast machine.
  Decided 2026-12-07: a slice may end inside a row (the row's next point and its run of blocks wait for the next
  slice), so that a row deep in the set, in a wide window or with many steps, no longer holds the keys for its
  whole length.
- When finished it writes "Zoom x1  Iter 64  fixed" at the bottom left ("Zoom x2^17  Iter 64  FPU" past x32768).

| Key | Does |
|---|---|
| arrows | move the view by a quarter of the window |
| + (or =, z) | zoom in by 2 (to x2^40 with an FPU) |
| - (or x) | zoom out by 2 |
| i | 32 more steps at most (up to 1024; 64 at the start) |
| f | with an FPU: draw on it at every zoom, or (again) only where fixed point ends |
| r | the starting view |
| q, Esc | end (as Alt+Q and SIGTERM do) |

`mandel SECONDS` ends the program SECONDS after the drawing is finished (`mandel 0` at once), for a tour of the
programs; any other argument prints the usage line and gives status 2.

Tests: `mandel.draw` (the window beside the shell; black in the main cardioid and indigo far outside, at
pixels worked out by the same fixed-point sums in Python; the status text; Right, r, + and i; q), `mandel.auto`
(`mandel 1` ends by itself; a bad argument) and `mandel.close` (Alt+Q while it draws ends it at once, "Done"
rather than killed after the grace; SIGTERM ends it with its window); `fpu.mandel` (f at the first view: the same
black and indigo; the seventh zoom drawn by the FPU by itself; x2^17; back to fixed point at x64: 23 pictures in
about 6 s, which a program that waited between its slices could not draw within the test's 60 s) and
`fpu.mandel_none` (without an FPU: fixed point, f ignored, the zoom stops at x64).

**Measured** with `tools/mandel_bench.py` (the window beside the shell, 302 x 440; each picture from its key to its
status text; 2026-12-07, 0.42.0 against the pacing above). "Idle" is the share of the time the machine had nothing
to run. At QEMU's full speed, pictures a second:

| Pictures | 0.42.0 | idle | now | idle |
|---|---|---|---|---|
| the whole set, fixed point | 1.09 | 100 % | 2.36 | 5 % |
| the whole set, FPU | 0.13 | 99 % | 1.73 | 4 % |
| zooms x2 to x64 outside the set, fixed point | 1.75 | 96 % | 3.32 | 6 % |
| zooms x128 to x2^17 there, FPU | 0.12 | 100 % | 3.04 | 8 % |

With `--slow` (QEMU's `-icount shift=8,align=on`: 256 ns an instruction, about a 286's pace, where the machine
was never idle before either) the pictures take what they took, within 3 % (two more instructions a point, and
three system calls a slice): the whole set 18.0 s then and 18.2 s now in fixed point, 10.3 s and 10.5 s on the FPU;
the six fixed-point zooms 52.2 s and 53.0 s, the eleven FPU zooms 56.4 s and 58.0 s. q pressed while the whole set
is drawn closes the window after 104 ms (the median of five; 176 ms the longest) in fixed point and 76 ms (115 ms)
on the FPU; at full speed after 33 ms, which is the measurement's own floor. Under `-icount` an FPU instruction
costs what any other does, so these FPU times are not a 287's (several times slower: TD-244); the tour
(`tools/wm_bench.py --only tour`) takes 65.9 s, as before (65.8 s).

## settings
`/bin/settings` (`user/bin/settings.asm`; the manifest `/usr/share/apps/settings.app`, "Settings", terminal =
false) is the system's panel, written with the widget library. Above, ABOUT THIS MACHINE: the system and its
version and the CPU (uname), the memory used of all there is with a meter, the time since boot and the number of
processes (sysinfo), read again every second; a line is drawn again only when its text changed. Below, the WINDOW
MANAGER's look: toggles for the gaps between windows, rounded corners and animations, and a list of colours for the
focused window's border.

- **Nothing is pretended.** "Live figures" starts and stops the window's own timer. **Apply** writes the choices
  to `/tmp/wm.conf` in the window manager's syntax (docs/CONFIG.md) and has the window server read it, as the
  shell's `wm /tmp/wm.conf` does (ioctl VT_WMCONFIG): the windows are laid out and drawn again at once. The line
  beside the button says what happened ("Applied: /tmp/wm.conf", or what failed).
- **What it shows and keeps** (decided 2026-12-10): it opens with the values of the configuration file in use,
  /tmp/wm.conf if an earlier Apply wrote it, else /etc/wm.conf (its five settings: gaps_in, gaps_out,
  col.active_border, rounding, animations' enabled). Apply writes a COPY of that file with those five lines
  replaced (and any the file lacks added at the end), so the binds, the rules, the wallpaper, the bar and the theme
  are kept. A file that only said `source = /etc/wm.conf` would not do: the window server reads a sourced file
  last, so its settings win over the panel's.
- **What it cannot do** (TD-202): the panel cannot ask the server what is set now (a server started with another
  file is not what it shows); /tmp is memory, so nothing lasts past a reboot (/etc is on the read-only floppy);
  the request goes through the program's standard input.
- **Keys:** Tab and the arrows move between the widgets, Space or Enter switch a toggle and press Apply, Up and
  Down choose a colour; q, Esc or the window's close end it.
- **Tests:** `settings.about` (each line, the meter's length, the uptime counting), `settings.apply` (the file's
  lines and the binds kept, the window moved by the gaps going and coming back), `settings.read` (a second
  Settings opens with the gaps off).

## snake
`/bin/snake [-d [SECONDS]]` (`user/bin/snake.asm`, with `user/snake/field.inc` and `user/snake/bot.inc`; the
manifest `/usr/share/apps/snake.app`, terminal = false): the game of the snake in a graphical window of its own
(docs/WINDOWS.md). Our own design: no graphics are copied, everything is drawn as rectangles.

- **The window**: a text line at the top ("Score 3  Best 12  Game over"), and under it the FIELD, a grid of square
  cells in a frame of the theme's accent colour. A cell is a twentieth of the window's smaller side (5 to 16 pixels;
  at most 64 x 48 cells), so the game fits a tile of any size; when the window changes size a new game starts on
  the new field (the best score stays). The snake is lime with a yellow head, the food rose.
- **Playing**: the snake starts three cells long in the middle row, facing right, with the first food ahead of it.
  An arrow key, or W, A, S, D, starts it that way (Space or Enter: to the right) and then turns it; two keys typed
  within one step make two turns, never a U-turn. Each food eaten adds a point and a cell, and the next food appears
  on a free cell chosen by a linear congruential generator seeded from the time of day. A step takes 16 jiffies
  (0.16 s) at first and a jiffy less every four foods, down to 7. The game ends when the head runs into the wall or
  the snake; Space or Enter plays again. P pauses and goes on. Q, Esc or Alt+Q (the close event) leave.
- **The attract mode**: after ten seconds on the start screen with no key, or from the start with `-d`, the program
  plays by itself ("Demo" on the text line): of straight on, left and right it takes the free cell nearest the food,
  avoiding a cell with no free cell beyond it (one step of lookahead); after a game over the next demo game starts
  two seconds later. A key ends an idle demo; a demo asked for with `-d` ignores keys but Q and Esc.
  `snake -d N` ends by itself after N seconds (at most 600; `-d 0` never), for a tour of the applications.
- **Cheap on a 286**: the steps come from the window's timer (win_timer), so the program sleeps in win_next_event
  between them; a step draws only the cell the tail left, the old head, the new head and, after a meal, the new food
  and the text line, in one write of three to five requests. The whole field is drawn only on an expose or a new
  game. Its state is about 9.5 KB: the body as a ring of cells (two bytes each) and a byte per cell saying whether
  the snake is on it, so a step costs the same however long the snake is.
- **Ending**: on SIGTERM (`kill`) the default action ends it and the kernel closes its window, as for any
  process that ends.

Tests: `snake.wall` (the start screen, the frame, the snake and the food; Up into the top wall, "Game over"; Space
plays again; Esc ends it), `snake.turn` (S turns it down to the bottom wall; P pauses; it eats the food and is a
cell longer when it dies on the right wall; q ends it), `snake.demo` (`snake -d 3` ends by itself; `-d` ignores
a key and ends on Alt+Q; a wrong argument gets the usage), `snake.idle` (the demo after ten idle seconds; a key
ends it; SIGTERM closes the window). Each was checked by breaking the code it guards (WASD, the demo's time limit,
the idle demo).

## mines
`/apps/bin/mines [-s SEED] [-v] [small|medium|large|COLSxROWS,MINES]` (`user/bin/mines.c`, in C with libgfx, libui and
libgame; the manifest `/apps/share/apps/mines.app`, floating, 400x440): Minesweeper in a window. Its page is mines(1).

- **The window**: a header (the mine counter, the face, the timer), the board in a space of its own, and three buttons
  (Small, Medium, Large). Sizes: 9x9 with 10 mines, 16x16 with 40, 30x16 with 99.
- **Colours**: closed cells 8, open cells 0, the numbers 1 to 8 in 14 10 9 12 11 6 13 7, flags 9, the cursor 14, the
  exploded cell 1.
- **Cells**: the largest square that fits the space, at most 32 pixels; the board starts 5 pixels in from the space's
  edge, for the frame. A partial expose draws only the parts it covers.
- **Playing**: the left button opens a cell (on a number whose flags match it, a chord opens the rest), the right flags,
  the middle chords. From the keyboard the arrows move the cursor, Space or Enter opens, F flags, N or F2 starts again,
  1 to 3 choose a size, Q or Esc leave. The first cell opened and its neighbours are never mines; `-s SEED` fixes the
  mines for a test. With no widget focused every key is the program's (docs/APPLICATIONS.md, "The keyboard").

Tests: `mines.pointer` (clicks, flags, chords, the faces), `mines.keys` (the keyboard, the sizes, `-s`), `mines.launcher`
(the launcher lists it and starts it), `c.ui_headers` (docs/C.md).

## stack
`/apps/bin/stack [-v] [-t] [-s SEED]` (`user/bin/stack.c`, in C with libgfx, libui and libgame; the manifest
`/apps/share/apps/stack.app`, floating, 400x440): the falling-blocks game in a window. Its page is stack(1).

- **The game**: seven pieces (each a 4 x 4 box of cells, dealt from a bag of seven in random order) fall into a well
  10 cells wide and 20 high. A turn that does not fit tries a cell aside or up (a wall kick). Rows cleared at once
  score 100, 300, 500 or 800 times the level; Down scores a point a row, Space (a drop) two. Every ten rows raise
  the level and the fall time shortens. The game is over when a new piece has no room.
- **The window**: the well, and at its side the next piece, the piece held, the score, the level and the rows. An outline
  shows where the piece would land. Drawing goes by a picture of the well: only the cells that differ are drawn.
- **The clock**: the window's timer (ui_timer), set to the level's fall time; off while paused or over. `-t` leaves it
  off for a test.
- **Playing**: Left and Right move, Up or x turns clockwise, z anticlockwise, Down falls a row, Space drops, c holds, p
  pauses, n or F2 starts again, Q or Esc leave. The mouse: left turns, right drops, middle holds, a click on a finished
  game starts a new one. `-s SEED` fixes the order of the pieces.

Tests: `stack.keys` (moves, turns, drops, hold, pause), `stack.over` (the end of the game and a new one), `stack.clock` (the
timer and the fall), `stack.tiles` (the layout at several window sizes), `stack.launcher` (the launcher lists and starts it).

## solitaire
`/apps/bin/solitaire [-3] [-s SEED] [-v] [-t]` (`user/bin/solitaire.c` with `user/solitaire/rules.c` and `table.c`, in C
with libgfx, libui and libgame's card library; the manifest `/apps/share/apps/solitaire.app`): Klondike patience in a
window. Its page is solitaire(1).

- **The layout**: the stock and the waste at the top left, the four foundations at the top right, and below them the
  seven tableau piles. The pitch between piles is 48, 40 or 32 pixels by the window's width. A tableau pile fans its cards
  6 rows apart when covered and 18 when turned up, closing up to 3 and 8 when the pile grows long.
- **Moving**: a card or a run is dragged, and an **outline** follows the pointer; the cards move at the release.
  Decided 2026-12-10: drawing the cards themselves at every mouse step is too slow on a 16 MHz 286 (the reason is in
  user/solitaire/table.c's header). A click on the stock deals (one or three); on an empty stock it turns the waste
  over. A double click or the right button sends a card to a foundation.
- **The redraw of a part**: `draw_area` draws only what an expose covers, using WIN_REQ_CLIP. The batch is written before
  a card that might not fit, and the clip is asked again after it.
- **Keys**: the arrows move the cursor, Space picks up and puts down, F sends to a foundation, D deals, U undoes, N or F2
  starts again, 1 and 3 choose the draw, Esc cancels a pick-up, Q leaves. Undo goes back through every move to the deal
  (a ring of 256).
- **Options**: `-3` draws three; `-s SEED` fixes the deal; `-v` prints the deal and every move on stdout; `-t` deals
  a game four kings from the end, to test the win.

Tests: `solitaire.pointer` (clicks, the drag, double clicks), `solitaire.keys` (the keyboard, undo, the win),
`solitaire.launcher` (the launcher lists and starts it).

## notes
`/apps/bin/notes [-v] [FILE]` (`user/bin/notes.c` with `user/notes/`: view.c, bar.c and notes.h; in C with libui, libgfx and
libtext; the manifest `/apps/share/apps/notes.app`; its page is notes(1)): a text editor in a window, in both sessions.

- **The window**: a row of buttons at the top, the text area with its line numbers and a scroll bar, a bar under the text
  that asks a question when one is needed (a file's name, whether to save, the text to find or replace), and a status
  line: the file, `[modified]`, the line and the column.
- **Keys and mouse**: as notes(1): Ctrl+O, N, S (Ctrl+Shift+S saves as), F and F3, H, L, Z, Y, A, C, X, V and Q; a click
  puts the caret, a drag selects, the scroll bar is clicked or dragged, the wheel moves the caret.
- **A narrow window**: Replace, Save as, then New are left out of the button row when they would not fit; their keys
  still work.
- **The limit**: a file of at most 34 816 bytes: the largest block after the code, less 4 KB for undo, 4 KB for the
  clipboard and 1 KB for typing. A larger file is refused before the window changes.
- **Alt+Q** closes the window; changes not saved go to FILE.save. **-v** writes each change on standard output.

Tests: `notes.keys` (movement, selection, typing, undo, the clipboard), `notes.find` (find and replace), `notes.pointer`
(the clicks, the drag, the scroll bar), `notes.disk` (open, save, save as, the limit, FILE.save).

## paint
`/apps/bin/paint [-v] [FILE]` (`user/bin/paint.c` with `user/paint/`: app.h, view.c, stroke.c, canvas.c, tools.c, file.c and
paint.h; in C with libui and libgfx; the manifest `/apps/share/apps/paint.app`; its page is paint(1)): a picture editor in
a window, for the 16-colour PIC1 pictures (the icons among them).

- **The picture**: PIC1 as the file keeps it, 4 bits a pixel and a 1-bit mask. A side is a multiple of 8 up to 248 and
  the picture has at most 40 000 pixels. A masked picture has a transparent colour besides the 16 and its eraser makes
  pixels transparent; an unmasked one saves a full mask and its eraser paints the background colour.
- **Tools**: nine, among them the pencil, line, rectangle, ellipse and flood fill. A shape is an outline over the canvas
  while the button is down and is drawn at the release, as one stroke. Undo takes back the last 16 strokes (up to 4 096
  changed pixels in all; a larger stroke cannot be undone and empties the log).
- **The view**: zoom 1, 2, 4 or 8; the arrows (the keyboard's pixel) or the middle button scroll; thin bars show the
  position. A fill so tangled that its 600 seeds run out is painted as far as it went and the status line says so.
- **Keys and mouse**: as paint(1). Space draws at the keyboard's pixel; the colour keys, the zoom and the dialogs (New,
  Open, Save) are in the page.

Tests: `paint.keys` (argument errors, the keyboard's pixel, strokes by Space, line, undo, colour keys, scrolling, zoom, a
short tile, the unsaved warning), `paint.draw` (tests/paint_test.py: every tool by the pointer in a 32 x 32 masked picture,
saved by s and by Save as; the host compares both files, 646 bytes, with a picture it worked out by independent rules;
a second boot opens both and a system icon, makes a 16 x 24 picture with New and meets a refusal), `paint.launcher`
(a floating window titled "Paint").

## edit
`/bin/edit [FILE]` (`user/bin/edit.c` and `user/edit/`, in C with libtui and libtext; its page is edit(1)): a text editor
with nano's keys. It runs in the console, in a terminal window and on a serial terminal (COM1 sees the same
escapes); it needs no window of its own.

- **The screen**: the menu bar at the top, the text with its line numbers (the gutter) and a scroll bar on the right,
  and the status line at the bottom: the file, `[modified]`, the line and the column.
- **Keys**: as edit(1): Ctrl+O and Ctrl+S save, Ctrl+X quits, Ctrl+W and F3 find, Ctrl+\ replaces, Ctrl+_ goes to a line,
  Ctrl+K and Ctrl+U cut and paste a line, Ctrl+Z and Ctrl+Y undo and redo, Ctrl+G or F1 lists the keys. F10, Esc or
  Alt and a letter open the menus; in a terminal window a click does (docs/GUI.md, "The pointer").
- **Colours** follow the file's name: .asm and .inc assembly, .c and .h C, .sh, rc and files starting "#!" shell, .conf,
  .cfg and .ini settings. Enter keeps the indent of the line.
- **The limit**: a file of at most 24 576 bytes. The program is a C program of one segment (docs/C.md): the text, its
  undo records and the program's data share the 64 KB, so a larger file would leave no room for them.
- **Saving** truncates the file (O_TRUNC) and writes it again. On the system floppy that fails with EROFS and the
  status line says so. When the terminal goes away (SIGHUP or SIGTERM), changes not saved go to FILE.save.

Tests: `edit.console` (the screen and its keys on the console), `edit.commands` (cut, paste, find, replace, undo, go to
a line), `edit.window` (the same in a terminal window), `edit.resize` (SIGWINCH), `edit.mouse` (a click opens a menu),
`edit.disk` (saving, EROFS, FILE.save), and `repo.textbuf` (libtext on the host against an array, with ASan and UBSan).

## uitest
`/bin/uitest` (`user/bin/uitest.asm`; no manifest: it is for the short check) opens a window with one of every
widget of the widget library and prints each event the library gives it ("activate two", "change list 4",
"change field abc", "paint 302x440"); its function keys play the pointer through `ui_pointer` (F2 to F8: presses
and releases at places worked out from the widgets' rectangles), F9 and F10 change between two widget tables.
`uitest -q` opens the window and closes it at once. The tests `ui.widgets`, `ui.pointer`, `ui.tables`,
`lib.imports` and `lib.reuse` drive it (docs/APPLICATIONS.md, "Writing a libui program"; docs/LIBRARIES.md). A
pointer event from the window on no widget is printed as "pointer X,Y B".

## mousetest and ptrtest
`/bin/mousetest` (`user/bin/mousetest.asm`) prints the mouse's packets from /dev/mouse as text, and `/bin/ptrtest`
(`user/bin/ptrtest.asm`) plays the window server to check pointer events through /dev/win; both are for the short
check (the `mouse.*` tests) and are described in docs/MOUSE.md, "Test programs".

## wc, grep and head
Three small filters, after UNIX's, for pipelines (docs/PROCESSES.md, "Open files"; user/sh/pipe.inc): each reads a
file named after its arguments, or its standard input to its end. `wc [file]` prints the lines, words and bytes
("2 6 40"); `grep text [file]` prints the lines holding a fixed string, case counting (status 0 when one was
printed, 1 when none, 2 on trouble; a line longer than 256 bytes is looked at in pieces); `head [-n count] [file]`
prints the first lines (10 when not given) and stops, so a program writing into its pipe is ended by SIGPIPE. No
manifests: they are for the terminal. Tests: `shell.pipes` ("hello one two | grep argv | head -n 2 | wc").

## rm and mv
`rm file ...` takes files' names away (unlink, 10) and `mv old new` gives one another name (rename, 38); both
work on /tmp's files (kernel/fs/ramfs.inc) and, since step 11c, on a pfs volume mounted read-write (docs/PFS.md):
the boot floppy is read-only (EROFS), and a new name on another file system is EXDEV (mv does not copy). A file
removed while a program has it open goes when that program closes it. Tests: `shell.redirect`, `pfs.write_sizes`.

## sync, cp, mkdir, rmdir, ln, chmod and touch
Decided 2026-12-10 (step 11c): the commands for writing a pfs volume (mounted read-write: `mount /dev/fd1 /mnt pfs`;
docs/PFS.md) are small C programs (user/bin/*.c; docs/C.md), each UNIX's command without its options:
`sync` (the system call sync: everything changed goes to the disk now), `cp from to` and `cp from ... dir` (a
block at a time), `mkdir dir ...` (rwxr-xr-x), `rmdir dir ...` (empty ones), `ln target name` and
`ln -s target name`, `chmod octal file ...`, `touch file ...` (now, or a new empty file). Each reports a failure
as "mkdir: /mnt/docs: File exists" and exits 1. Tests: `pfs.write_sizes`, `pfs.write_errors`.

## fdisk, mkfs, fsck and install
Step 11e (docs/INSTALL.md): the programs that make, check and fill a hard disk, in C with the static library libpfs.
`fdisk [DEVICE]` shows the partitions and `fdisk -i` gives the whole disk to perdiaOS; `mkfs DEVICE` makes an empty
pfs; `fsck [-y] [-b] DEVICE` checks one, and repairs it with -y, as tools/fsck_pfs.py does; `install` puts the system
(and the applications disk in B:) on the hard disk. Those that erase ask y/N unless -y, and do nothing on a pipe
without it. Tests: `install.run`, `install.fsck`, `install.ask`.

## time, clocktest and wmstat
`/bin/time COMMAND` (`user/bin/time.asm`) runs a command and prints `real 12.345 ms`, its time from the fork to the
wait on the fine clock (clock_gettime); its status is the command's. `/bin/clocktest` checks that clock and prints a
call's cost. `/bin/wmstat` (on the measuring floppy only, build/perdia_prof.img) asks the measuring window server for
its numbers and shows the CPU's use of each process (`wmstat -c 5`). All three are for docs/SPEED.md.
