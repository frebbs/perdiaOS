#!/usr/bin/env python3
"""tests/boot_test.py: boot the image in QEMU with no window and drive it like a person at the machine.

Job: the short check's boot and console tests. QEMU runs an ISA-only PC (-M isapc) from the floppy image (and, with
--hda, a hard disk on its ATA channel; with --boot-hd, from that disk alone, drive A: empty), with COM1
on QEMU's stdin and stdout and QEMU's machine protocol (QMP: JSON commands and replies) on a socket. The test then runs its STEPS in the order given:
  --expect TEXT   wait until TEXT appears on COM1 (after where the last --expect matched)
  --no-expect TEXT  check that TEXT has NOT appeared on COM1 since the last --expect matched (after a moment's wait)
  --send TEXT     type TEXT on COM1, as a serial terminal would (escapes such as \\r and \\b are understood)
  --keys TEXT     type TEXT on the PS/2 keyboard, through the monitor's sendkey (\\r is Enter, \\b Backspace);
                  {name} is one key by its QEMU name ({up}, {f1}, {caps_lock}), {a+b} keys held together ({ctrl+c})
  --mouse DX,DY[,BUTTONS[,WHEEL]][*N]  move the PS/2 mouse, through QMP's input-send-event: DX pixels to the right and
                  DY DOWN (the screen's directions: the mouse's own packet counts up as positive), with BUTTONS held
                  from then on (1 left, 2 right, 4 middle, added; left out: as they were) and the wheel turned WHEEL
                  clicks towards the user (negative: away); *N sends the same movement N times, a moment apart
  --screen TEXT   wait until TEXT is on the screen: the terminal's cell grid (80 x 30 cells at 0800:0000, two bytes
                  each: character, attribute; kernel/vt.inc) is read back through QMP, so this sees what the
                  kernel put on its screen, not what it sent to COM1
  --no-screen TEXT  check that TEXT is NOT on the screen now (after the steps before it)
  --tty N         from here on, --screen, --no-screen and --screen-attr read terminal ttyN's grid: tty1's at 0800:0000
                  (the default); a window terminal's (tty2-tty8) in the window server's second segment
                  (user/wm/vt.inc): the memory block the kernel gave it (fb_mem_unit, read from the kernel's map of
                  symbols, --kernel-map), which starts with SERVER_MAGIC and whose table gives, for each N, the offset
                  of ttyN's grid (0: no window has that terminal, and the screen reads as blank)
  --same NAME=REGEX  wait until REGEX is on COM1 (after where the last --expect or --same matched), and take its
                  first group: the first --same of a NAME remembers it, each later one must find the same text (the
                  free memory after programs have come and gone, whatever the programs' sizes)
  --screen-attr TEXT=HH  wait until TEXT is on the screen with its first character in colour attribute HH (hex:
                  0F bright white, 07 grey, 09 bright red: the palette is in ANSI's order), read from the attribute bytes of the grid
  --pixels TEXT   wait until the picture on the screen (QEMU's screendump) is exactly the grid drawn with perdiaOS's
                  font (tools/mkfont.py) and palette (lib/palette.inc), but for the cursor: the bottom
                  two scan lines of one cell, XORed with one colour. With TEXT, that cell must be the one just
                  after the last place TEXT is on the screen (a prompt); with "" there must be no other difference.
                  The cursor blinks, so this waits for a moment when it is shown
  --tty-pixels X,Y  wait until the picture shows the terminal --tty named, drawn from its grid with its top-left cell's
                  corner at pixel (X, Y), as the window server draws a terminal window: every cell of the grid's
                  size on the screen (as many columns and rows as fit before the picture's edge; "X,Y,COLSxROWS" to
                  say how many) must be its glyph in its colours, but for the cursor's underline in one cell
  --pixel X,Y=C   wait until the pixel at (X, Y) of the picture (QEMU's screendump) is colour C of perdiaOS's palette
                  (0-15, decimal): the window manager's borders, gaps and bar are checked so. C may be W: the
                  colour the wallpaper has at that pixel (wallpaper_colour: /etc/wm.conf's gradient, or that of the
                  configuration --config names, worked out here as user/wm/wallpaper.inc does it), and W8 that colour
                  where it must also be the wallpaper's second colour (so a pixel that can be told from a window's
                  black inside)
  --config FILE   the window manager configuration the test runs (a path on the disk: /etc/wm-tests/x.conf, read
                  in disk/, "source" lines followed in their place): its palette ("palette:colorN": a theme) is the
                  one every picture check compares with, and its wallpaper (kind, top, bottom, its two colours as
                  the palette's nearest) the one W means. Without it: /etc/wm.conf, the default theme
  --pixel-rgb X,Y=RRGGBB  wait until the pixel at (X, Y) shows the colour RRGGBB (hex, as a theme's rgb() writes it),
                  as the DAC shows it at 6 bits a channel: the window server's themes (user/wm/theme.inc)
  --never-pixel X,Y=C  from here to the end, the pixel at (X, Y) must never be colour C: after each key typed the
                  picture is watched for NEVER_WATCH seconds, and every picture taken later is checked too (the
                  frames of an animation that must not run)
  --pixel-text Y=TEXT  wait until TEXT is drawn in perdiaOS's font with its top on scan line Y, starting at an x
                  that is a multiple of 8, in one colour on another (the window manager's bar)
  --save-screen FILE  write the picture as it is now to FILE (a PPM image), to look at when a test fails
  --blink TEXT    watch the cursor's cell (just after the last place TEXT is on the screen) for BLINK_WATCH seconds
                  through screendumps: its underline must come and go about twice a second (kernel/vt.inc), between
                  BLINK_TOGGLES[0] and BLINK_TOGGLES[1] times a second
With --text-mode the screen is VGA text memory (B800:0000, 80 x 25), for a kernel built with PERDIA_TEXT_CONSOLE.
With --memory MB the machine has that much memory (2 MB by default, the PS/2 Model 30-286's: 639 KB below 640 KB and
1 MB above 1 MB; decided 2026-12-10, TECH_DEBT.md TD-085: every test runs on the PS/2's memory, which costs no time,
and the tests about a 1 MB machine say --memory 1).
With --kernel-map FILE the kernel's map of symbols (build/kernel_gfx.map) says where tty1's grid is (GRID_BASE) and
where the window server's grids are (fb_mem_unit, in the kernel's segment at KERNEL_BASE).
With --floppy-b IMAGE a second floppy drive (B:, BIOS drive 1) holds IMAGE, as the first holds --image (both with
snapshot=on: nothing the guest does reaches the files; --floppy-b-writes lets B:'s writes through, for the tests of
pfs written, tests/pfs_write_test.py); QEMU takes the kind of drive from the image's size.
With --slow QEMU runs at about a 286's speed in real time (-icount shift=8,align=on: 256 ns an instruction), so that
what is on the screen only for a moment (a window cleared before it is drawn again) is there long enough to be seen
by --never-pixel.
With --allow-reboot a reset (the guest's own reboot) restarts the machine; without it a reset stops QEMU, so a
crash that resets the CPU (a triple fault) fails the test.
It passes when every step has happened, and fails if QEMU stops first or --timeout seconds pass. QEMU is always
killed at the end.

Usage: boot_test.py --qemu qemu-system-i386 --image build/perdia.img --expect "> " --send 'hi\\r' --expect "you typed: hi"
"""

import argparse
import codecs
import json
import os
import pathlib
import re
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mkfont  # noqa: E402  (tools/ is not a package: it is put on the path first)

GRID = (0x8000, 30)             # kernel/vt.inc's cell grid: its physical address (GRID_BASE, from --kernel-map) and rows
SERVER_MAGIC = b"perdiaOS wm vt\0\0"  # the window server's grids' segment (user/wm/vt.inc, vt_magic)
SERVER_TABLE = 16               # its table of grids: a word per ttyN, from tty0
UNIT_SHIFT = 8                  # the kernel gives memory in units of 256 bytes (kernel/proc/mem.inc)
KERNEL_SYMBOLS = {}             # --kernel-map's symbols: {name: value}
TEXT_SCREEN = (0xB8000, 25)     # VGA text memory, in the text-mode kernel
COLS = 80
GLYPH_W, GLYPH_H = 8, 16
UNDERLINE = (14, 15)            # the cursor's scan lines in its cell
BLINK_WATCH = 2.0               # --blink: seconds of watching
BLINK_TOGGLES = (3, 5)          # --blink: the cursor shows or hides 4 times a second; this is the range allowed
NEVER_WATCH = 0.3               # --never-pixel: seconds of watching after each key (an animation lasts about 0.1)
MOUSE_BUTTONS = ((1, "left"), (2, "right"), (4, "middle"))  # --mouse: a button's bit and its QEMU name
MOUSE_PAUSE = 0.03              # --mouse: seconds after each movement sent (the mouse reports 60 times a second)
# The real-time clock starts at this time (UTC) in every test, so that dates on the screen can be checked; it runs on
# from there with the host's clock.
RTC_START = "2026-12-07T10:15:00"
# --hda: the hard disk's geometry as the drive reports it (IDENTIFY), the PS/2 Model 30-286's: IBM type 9.
HDA_GEOMETRY = (900, 15, 17)
# QEMU's key names ("qcodes") for the characters --keys can type, on a US keyboard.
KEY_NAMES = {" ": "spc", "\r": "ret", "\n": "ret", "\b": "backspace", "/": "slash", ".": "dot", "-": "minus",
             ",": "comma", "=": "equal", ";": "semicolon", "'": "apostrophe", "\\": "backslash"}
SHIFTED = {"?": "slash", ":": "semicolon", "_": "minus", "+": "equal", "!": "1", "@": "2", "$": "4", "&": "7"}


def key_groups(text):
    """Split --keys text into the keys to press, one group (keys held together) per item: a character, or {name}."""
    for token in re.findall(r"\{[a-z0-9_+]+\}|.", text, re.DOTALL):
        yield token[1:-1].split("+") if token.startswith("{") else key_codes(token)


def key_codes(char):
    """The keys to hold down together for one character, as QEMU qcodes: ['h'], or ['shift', 'h'] for 'H'."""
    if char.isascii() and (char.isdigit() or char.islower()):
        return [char]
    if char.isascii() and char.isupper():
        return ["shift", char.lower()]
    if char in SHIFTED:
        return ["shift", SHIFTED[char]]
    if char in KEY_NAMES:
        return [KEY_NAMES[char]]
    sys.exit(f"boot_test: no key for {char!r}")


class Step(argparse.Action):
    """Keeps the step options in one list, in the order they were given."""

    def __call__(self, parser, namespace, value, option_string=None):
        steps = getattr(namespace, "steps", None) or []
        steps.append((option_string.lstrip("-"), codecs.decode(value, "unicode_escape")))
        namespace.steps = steps


def mouse_events(spec, held):
    """--mouse "DX,DY[,BUTTONS[,WHEEL]]" as (the events for QMP's input-send-event, the buttons held after them);
    HELD is the buttons held before."""
    numbers = [int(n) for n in spec.split(",")]
    events = []
    for axis, value in zip("xy", numbers):
        if value:
            events.append({"type": "rel", "data": {"axis": axis, "value": value}})
    buttons = numbers[2] if len(numbers) > 2 else held
    for bit, name in MOUSE_BUTTONS:
        if (buttons ^ held) & bit:
            events.append({"type": "btn", "data": {"down": bool(buttons & bit), "button": name}})
    wheel = numbers[3] if len(numbers) > 3 else 0
    for _ in range(abs(wheel)):         # a click of the wheel is a press of a button of its own
        events.append({"type": "btn", "data": {"down": True, "button": "wheel-down" if wheel > 0 else "wheel-up"}})
    return events, buttons


class Qmp:
    """QEMU's machine protocol on a Unix socket: one JSON object per line each way. After the greeting the client must
    send qmp_capabilities; then each command gets a {"return": ...} or {"error": ...}. Lines with "event" in them are
    news from QEMU (a key released, the guest reset...) and are skipped."""

    def __init__(self, path, deadline):
        while True:
            try:
                self.sock = socket.socket(socket.AF_UNIX)
                self.sock.connect(path)
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        self.lines = self.sock.makefile("r")
        json.loads(self.lines.readline())                 # the greeting
        self.execute("qmp_capabilities")

    def execute(self, command, **arguments):
        self.sock.sendall(json.dumps({"execute": command, "arguments": arguments}).encode() + b"\n")
        while True:
            reply = json.loads(self.lines.readline())
            if "return" in reply:
                return reply["return"]
            if "error" in reply:
                raise OSError(f"{command}: {reply['error'].get('desc')}")


def read_memory(qmp, tmp, address, size):
    """SIZE bytes of the guest's physical memory from ADDRESS, through QMP's pmemsave."""
    path = os.path.join(tmp, "memory.bin")
    qmp.execute("pmemsave", val=address, size=size, filename=path)
    with open(path, "rb") as f:
        return f.read()


def read_kernel_map(path):
    """The symbols of a NASM map of the kernel (as tests/check_layout.py reads it), as {name: value}."""
    symbols = {}
    with open(path) as f:
        for line in f:
            parts = line.split()
            if len(parts) >= 2 and re.fullmatch(r"[0-9A-Fa-f]+", parts[-2]) and re.fullmatch(r"[A-Za-z_][\w.]*", parts[-1]):
                symbols[parts[-1]] = int(parts[-2], 16)
    return symbols


def server_grid(qmp, tmp, number):
    """(the physical address of ttyN's grid in the window server's second segment, its rows), or None when no
    window has ttyN (or no server runs). The segment is the block the kernel's fb_mem_unit names."""
    unit_at = KERNEL_SYMBOLS["KERNEL_BASE"] + KERNEL_SYMBOLS["fb_mem_unit"]
    base = int.from_bytes(read_memory(qmp, tmp, unit_at, 2), "little") << UNIT_SHIFT
    if not base:
        return None
    header = read_memory(qmp, tmp, base, SERVER_TABLE + 2 * 9)
    if header[:len(SERVER_MAGIC)] != SERVER_MAGIC:
        return None
    offset = int.from_bytes(header[SERVER_TABLE + 2 * number:][:2], "little")
    return (base + offset, GRID[1]) if offset else None


def screen_cells(qmp, tmp, screen):
    """The screen's cells as rows of (characters, attributes): 80 cells a row, two bytes a cell. SCREEN is (the
    physical address, the rows): GRID or TEXT_SCREEN; or ("tty", N) for a window server's terminal."""
    if screen[0] == "tty":
        screen = server_grid(qmp, tmp, screen[1])
        if screen is None:
            return [(" " * COLS, bytes(COLS)) for _ in range(GRID[1])]
    address, rows = screen
    path = os.path.join(tmp, "screen.bin")
    qmp.execute("pmemsave", val=address, size=rows * COLS * 2, filename=path)
    with open(path, "rb") as f:
        memory = f.read()
    return [(memory[r * 160:(r + 1) * 160:2].decode("cp437"), memory[r * 160 + 1:(r + 1) * 160:2])
            for r in range(rows)]


def attr_of(cells, text):
    """The attribute of TEXT's first character where TEXT is on the screen, or None."""
    for chars, attrs in cells:
        column = chars.find(text)
        if column >= 0:
            return attrs[column]
    return None


def screen_text(qmp, tmp, screen):
    """The screen as a string, a line a row: the characters of its cells, not their colours."""
    return "\n".join(chars.rstrip() for chars, _ in screen_cells(qmp, tmp, screen))


def palette(config=None):
    """perdiaOS's 16 colours as (r, g, b) from 0 to 255, read from the PERDIA_PALETTE table in lib/palette.inc (where
    they are 0-63, the DAC's 6 bits; QEMU shows a 6-bit value v as about v * 4), and changed by the "palette:colorN"
    settings of the configuration the test names (--config), as the window server's theme is."""
    source = (ROOT / "lib/palette.inc").read_text()
    table = source[source.index("%macro PERDIA_PALETTE"):]
    colours = re.findall(r"db\s+0x([0-9A-F]{2}),\s*0x([0-9A-F]{2}),\s*0x([0-9A-F]{2})", table)[:16]
    colours = [tuple(int(v, 16) * 255 // 63 for v in colour) for colour in colours]
    for n in range(16):
        rgb = (config or {}).get(f"palette:color{n}")
        if rgb:
            colours[n] = tuple((v >> 2) * 255 // 63 for v in rgb)
    return colours


def read_wm_config(path, settings=None, depth=0):
    """The settings of a window manager configuration (lib/conf.inc's syntax) as {full name: value}, a colour as
    its (r, g, b); a "source = FILE" is read in the line's place, as the window server reads it. PATH is the file's
    place on the disk (disk/etc/wm.conf is /etc/wm.conf)."""
    settings = {} if settings is None else settings
    sections = []
    place = ROOT / "disk" / path.lstrip("/")
    if not place.exists():              # the data of the tests (/etc/wm-tests) is in disk-tests/, on the test images
        place = ROOT / "disk-tests" / path.lstrip("/")
    for line in place.read_text().splitlines():
        line = re.sub(r"(?<!#)#(?!#).*", "", line).replace("##", "#").strip()
        for piece in re.split(r"([{}])", line):
            piece = piece.strip()
            if piece == "{":
                continue
            if piece == "}":
                sections and sections.pop()
            elif piece.endswith("{") or not piece:
                continue
            elif "=" in piece:
                name, _, value = (part.strip() for part in piece.partition("="))
                if name.startswith("$") or name in ("bind", "bindm", "windowrule"):
                    continue
                full = ":".join(sections + [name]).lower()
                colour = re.fullmatch(r"(?:rgba?\(|0x)([0-9a-fA-F]{6,8})\)?", value)
                if colour:
                    digits = colour.group(1)
                    digits = digits[2:] if value.lower().startswith("0x") else digits[:6]
                    settings[full] = tuple(int(digits[i:i + 2], 16) for i in (0, 2, 4))
                else:
                    settings[full] = value
                if full == "source" and depth < 3:
                    read_wm_config(value, settings, depth + 1)
            else:
                sections.append(piece)
        # a section opened on this line ("general {") is the text before its "{"
    return settings


def screendump(qmp, tmp):
    """The picture QEMU shows, as (width, height, rows of RGB bytes), through QMP's screendump (a PPM file)."""
    path = os.path.join(tmp, "screen.ppm")
    qmp.execute("screendump", filename=path)
    with open(path, "rb") as f:
        data = f.read()
    magic, size, _maxval, pixels = data.split(b"\n", 3)
    width, height = map(int, size.split())
    return width, height, pixels


def picture_problems(cells, shot, colours, font, cursor_after, origin=None, size=None):
    """Compare the screendump with the grid drawn as the kernel should draw it. Returns a list of problems (empty
    when the picture is right). The cursor is allowed in one cell: its underline lines XORed with one colour.
    With ORIGIN (x, y) the grid is a window's terminal, its first cell's corner there, and only its SIZE
    (columns, rows) of cells are compared."""
    width, height, pixels = shot
    left, top = origin or (0, 0)
    columns, rows = size or (COLS, len(cells))
    if origin is None and (width, height) != (COLS * GLYPH_W, len(cells) * GLYPH_H):
        return [f"the screen is {width} x {height}, not {COLS * GLYPH_W} x {len(cells) * GLYPH_H}"]
    if left + columns * GLYPH_W > width or top + rows * GLYPH_H > height:
        return [f"{columns} x {rows} cells from ({left}, {top}) do not fit the screen"]
    index, seen = {}, bytearray(width * height)    # every pixel as a palette index
    for i in range(width * height):
        rgb = pixels[i * 3:i * 3 + 3]
        if rgb not in index:
            near = min(range(16), key=lambda c: sum((a - b) ** 2 for a, b in zip(rgb, colours[c])))
            if max(abs(a - b) for a, b in zip(rgb, colours[near])) > 4:
                return [f"colour {tuple(rgb)} is not one of perdiaOS's palette"]
            index[rgb] = near
        seen[i] = index[rgb]
    lines = {}                                      # (glyph byte, fg, bg) -> the 8 pixels it draws
    wrong = {}                                      # (row, col) -> [(line, x, expected, seen)]
    for row, (chars, attrs) in enumerate(cells[:rows]):
        for col in range(columns):
            glyph = font[chars[col].encode("cp437")[0] * GLYPH_H:][:GLYPH_H]
            fg, bg = attrs[col] & 15, attrs[col] >> 4
            for line in range(GLYPH_H):
                key = (glyph[line], fg, bg)
                if key not in lines:
                    lines[key] = bytes(fg if glyph[line] & (0x80 >> x) else bg for x in range(GLYPH_W))
                start = (top + row * GLYPH_H + line) * width + left + col * GLYPH_W
                got = seen[start:start + GLYPH_W]
                if got != lines[key]:
                    wrong.setdefault((row, col), []).extend(
                        (line, x, w, s) for x, (w, s) in enumerate(zip(lines[key], got)) if w != s)
    problems = []
    cursor = [cell for cell, bad in wrong.items()
              if all(line in UNDERLINE for line, *_ in bad) and len({w ^ s for _, _, w, s in bad}) == 1]
    if len(cursor) == 1:
        cursor_cell = cursor[0]
        del wrong[cursor_cell]
    else:
        cursor_cell = None
    for (row, col), bad in sorted(wrong.items())[:8]:
        problems.append(f"cell row {row} col {col} ({cells[row][0][col]!r}): {len(bad)} pixels differ")
    if cursor_after:
        screen = [chars for chars, _ in cells]
        rows = [r for r, chars in enumerate(screen) if cursor_after in chars]
        if not rows:
            problems.append(f"{cursor_after!r} is not on the screen")
        else:
            row = rows[-1]
            want = (row, screen[row].rindex(cursor_after) + len(cursor_after))
            if cursor_cell != want:
                problems.append(f"the cursor is drawn at {cursor_cell}, not at {want}")
    return problems


# The window server's wallpaper (user/wm/wallpaper.inc): Bayer's 8 x 8 ordered dither between two colours, the level
# growing down the screen from wallpaper:top per cent to wallpaper:bottom per cent of the second colour.
BAYER = ((0, 32, 8, 40, 2, 34, 10, 42), (48, 16, 56, 24, 50, 18, 58, 26), (12, 44, 4, 36, 14, 46, 6, 38),
         (60, 28, 52, 20, 62, 30, 54, 22), (3, 35, 11, 43, 1, 33, 9, 41), (51, 19, 59, 27, 49, 17, 57, 25),
         (15, 47, 7, 39, 13, 45, 5, 37), (63, 31, 55, 23, 61, 29, 53, 21))
WALLPAPER_COLOURS = (0, 8)              # the default theme's background and line colours (--config can change them)
SCREEN_LINES = 480
WALLPAPER = {"kind": "gradient", "top": 32 * 64 // 100, "bottom": 8 * 64 // 100}   # --config sets it (wallpaper_setup)


def nearest_colour(colours, rgb):
    """The palette colour nearest to an rgb() colour, compared at the DAC's 6 bits (user/wm/draw.inc)."""
    return min(range(16), key=lambda c: sum(((a >> 2) - (b * 63 // 255)) ** 2 for a, b in zip(rgb, colours[c])))


def wallpaper_setup(settings, colours):
    """The wallpaper a configuration makes (user/wm/wallpaper.inc): its two colours as palette numbers (a colour
    written rgb() is the nearest the palette has, the others stay the theme's background and line colours, 0 and 8),
    its kind, and the levels at its top and bottom (of 64)."""
    global WALLPAPER_COLOURS
    first, second = 0, 8
    if "misc:background_color" in settings:
        first = nearest_colour(colours, settings["misc:background_color"])
    if "wallpaper:color" in settings:
        second = nearest_colour(colours, settings["wallpaper:color"])
    WALLPAPER_COLOURS = (first, second)
    WALLPAPER.update(kind=settings.get("wallpaper:kind", "gradient").lower(),
                     top=int(settings.get("wallpaper:top", 32)) * 64 // 100,
                     bottom=int(settings.get("wallpaper:bottom", 8)) * 64 // 100)


def wallpaper_colour(x, y):
    """The palette colour of the wallpaper's pixel at (x, y): the default's, /etc/wm.conf's gradient, or that of the
    configuration the test names (--config)."""
    top, bottom = WALLPAPER["top"], WALLPAPER["bottom"]
    if WALLPAPER["kind"] == "solid":
        top = bottom = 0
    elif WALLPAPER["kind"] == "pattern":
        bottom = top
    change = (bottom - top) * y
    level = top + (abs(change) // (SCREEN_LINES - 1)) * (1 if change >= 0 else -1)
    return WALLPAPER_COLOURS[BAYER[y % 8][x % 8] < level]


PALETTE_SEEN = {}               # (palette, rgb bytes) -> the palette colour: a screen has few colours, each worked out once


def palette_index(shot, colours, x, y):
    """The palette colour (0-15) of the pixel at (x, y) of a screendump, or None when it is none of them."""
    width, _height, pixels = shot
    rgb = pixels[(y * width + x) * 3:(y * width + x) * 3 + 3]
    key = (id(colours), rgb)
    if key not in PALETTE_SEEN:
        near = min(range(16), key=lambda c: sum((a - b) ** 2 for a, b in zip(rgb, colours[c])))
        PALETTE_SEEN[key] = near if max(abs(a - b) for a, b in zip(rgb, colours[near])) <= 4 else None
    return PALETTE_SEEN[key]


def pixel_problem(shot, colours, spec):
    """--pixel X,Y=C: None when the pixel has colour C, else what it has."""
    where, _, wanted = spec.partition("=")
    x, y = map(int, where.split(","))
    seen = palette_index(shot, colours, x, y)
    if wanted.startswith("W"):
        colour = wallpaper_colour(x, y)
        if wanted == "W8" and colour != WALLPAPER_COLOURS[1]:
            return f"the wallpaper's pixel ({x}, {y}) is its first colour: the test must name another pixel"
        return None if seen == colour else f"pixel ({x}, {y}) is colour {seen}, not the wallpaper's {colour}"
    return None if seen == int(wanted) else f"pixel ({x}, {y}) is colour {seen}, not {wanted}"


def pixel_rgb_problem(shot, spec):
    """--pixel-rgb X,Y=RRGGBB: None when the pixel shows that colour (at the DAC's 6 bits), else what it shows."""
    where, _, wanted = spec.partition("=")
    x, y = map(int, where.split(","))
    width, _height, pixels = shot
    seen = pixels[(y * width + x) * 3:(y * width + x) * 3 + 3]
    want = [(int(wanted[i:i + 2], 16) >> 2) * 255 // 63 for i in (0, 2, 4)]
    if max(abs(a - b) for a, b in zip(seen, want)) <= 4:
        return None
    return f"pixel ({x}, {y}) is rgb({seen.hex()}), not rgb({wanted})"


def text_drawn_at(shot, colours, font, x, y, text):
    """Is TEXT drawn in the font from (x, y): every glyph pixel in one colour, every other pixel in another?"""
    fg = bg = None
    for i, char in enumerate(text):
        glyph = font[char.encode("cp437")[0] * GLYPH_H:][:GLYPH_H]
        for line in range(GLYPH_H):
            for bit in range(GLYPH_W):
                seen = palette_index(shot, colours, x + i * GLYPH_W + bit, y + line)
                if glyph[line] & (0x80 >> bit):
                    fg = seen if fg is None else fg
                    if seen != fg:
                        return False
                else:
                    bg = seen if bg is None else bg
                    if seen != bg:
                        return False
                if fg is not None and fg == bg:
                    return False                            # one colour for both: no text here (an empty area)
    return fg != bg


TEXT_FOUND_AT = {}              # scan line -> the x where --pixel-text last found a text on it


def pixel_text_problem(shot, colours, font, spec):
    """--pixel-text Y=TEXT: None when TEXT is drawn on scan line Y at some x on a byte, else a complaint. The x
    where a text was last found on that line is tried first: a status line or a title is drawn at the same place
    each time, and trying every x of the line is the slow case in Python."""
    where, _, text = spec.partition("=")
    y = int(where)
    width = shot[0]
    places = list(range(0, width - len(text) * GLYPH_W + 1, GLYPH_W))
    if TEXT_FOUND_AT.get(y) in places:
        places.insert(0, TEXT_FOUND_AT[y])
    for x in places:
        if text_drawn_at(shot, colours, font, x, y, text):
            TEXT_FOUND_AT[y] = x
            return None
    return f"{text!r} is not drawn from scan line {y}"


def cursor_cell(cells, after):
    """The cell (row, column) just after the last place AFTER is on the screen, or None."""
    rows = [r for r, (chars, _) in enumerate(cells) if after in chars]
    if not rows:
        return None
    return rows[-1], cells[rows[-1]][0].rindex(after) + len(after)


def underline_shown(cells, shot, colours, font, cell):
    """Is the cursor's underline drawn in CELL? Its two scan lines are compared with the cell's glyph as drawn."""
    width, _height, pixels = shot
    row, col = cell
    chars, attrs = cells[row]
    glyph = font[chars[col].encode("cp437")[0] * GLYPH_H:][:GLYPH_H]
    fg, bg = attrs[col] & 15, attrs[col] >> 4
    for line in UNDERLINE:
        for x in range(GLYPH_W):
            start = ((row * GLYPH_H + line) * width + col * GLYPH_W + x) * 3
            want = colours[fg if glyph[line] & (0x80 >> x) else bg]
            if max(abs(a - b) for a, b in zip(pixels[start:start + 3], want)) > 4:
                return True
    return False


def blink_problem(qmp, tmp, where, colours, font, after):
    """Watch the cursor after AFTER for BLINK_WATCH seconds: None when it blinks at the right rate, else what is
    wrong."""
    cells = screen_cells(qmp, tmp, where)
    cell = cursor_cell(cells, after)
    if cell is None:
        return f"{after!r} is not on the screen"
    states, end = [], time.monotonic() + BLINK_WATCH
    while time.monotonic() < end:
        states.append(underline_shown(cells, screendump(qmp, tmp), colours, font, cell))
        time.sleep(0.01)
    toggles = sum(1 for a, b in zip(states, states[1:]) if a != b)
    low, high = (rate * BLINK_WATCH for rate in BLINK_TOGGLES)
    if not low <= toggles <= high:
        return (f"the cursor at {cell} changed {toggles} times in {BLINK_WATCH} s ({len(states)} looks), "
                f"not {low:.0f}-{high:.0f}")
    return None


def tty_pixels_spec(spec, width, height):
    """--tty-pixels "X,Y" or "X,Y,COLSxROWS": ((x, y), (columns, rows)); without a size, the cells that fit."""
    numbers = spec.replace("x", ",").split(",")
    x, y = int(numbers[0]), int(numbers[1])
    if len(numbers) >= 4:
        return (x, y), (int(numbers[2]), int(numbers[3]))
    return (x, y), (min(COLS, (width - x) // GLYPH_W), min(GRID[1], (height - y) // GLYPH_H))


def qemu_command(qemu, image, memory, qmp_path, serial="stdio", floppy_b=None, allow_reboot=False, hda=None,
                 hda_write=False, floppy_b_writes=False):
    """QEMU's command line for a test machine: an ISA PC booting IMAGE, COM1 on SERIAL (QEMU's -serial: stdio, or a
    socket for the serial link's tests, tests/link_test.py), QMP on a Unix socket at QMP_PATH. HDA is a hard disk
    image on the first ATA channel, with the PS/2's geometry (HDA_GEOMETRY); its writes are kept only with
    HDA_WRITE. With FLOPPY_B_WRITES the guest's writes to drive B: reach FLOPPY_B's file (the tests of pfs written
    copy the image first). With no IMAGE drive A: is empty and the machine boots from the hard disk (-boot c)."""
    command = [
        qemu, "-M", "isapc", "-cpu", "486", "-m", str(memory), "-display", "none",
        "-serial", serial, "-monitor", "none", "-qmp", f"unix:{qmp_path},server=on,wait=off",
        "-rtc", f"base={RTC_START}",
    ]
    if image:
        # snapshot=on: the guest's writes go to a temporary file, never into the built image
        command += ["-drive", f"if=floppy,index=0,format=raw,file={image},snapshot=on", "-boot", "a"]
    else:
        command += ["-boot", "c"]
    if floppy_b:
        snapshot = "" if floppy_b_writes else ",snapshot=on"
        command += ["-drive", f"if=floppy,index=1,format=raw,file={floppy_b}{snapshot}"]
    if hda:
        cylinders, heads, sectors = HDA_GEOMETRY
        snapshot = "" if hda_write else ",snapshot=on"
        command += ["-drive", f"if=none,id=hda,format=raw,file={hda}{snapshot}",
                    "-device", f"ide-hd,drive=hda,bus=ide.0,unit=0,cyls={cylinders},heads={heads},secs={sectors}"]
    if not allow_reboot:
        command.append("-no-reboot")
    return command


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", help="the floppy in drive A:, booted (else --boot-hd)")
    parser.add_argument("--boot-hd", action="store_true", help="no floppy in A:: boot from --hda (-boot c)")
    parser.add_argument("--floppy-b", help="an image for the second floppy drive (B:)")
    parser.add_argument("--floppy-b-writes", action="store_true",
                        help="the guest's writes to B: go into the --floppy-b file (no snapshot)")
    parser.add_argument("--hda", help="a hard disk image on the first ATA channel (the guest's writes are thrown away)")
    parser.add_argument("--hda-write", action="store_true", help="with --hda: the guest's writes go into the image")
    parser.add_argument("--timeout", type=float, default=10.0)
    parser.add_argument("--memory", type=int, default=2, help="the machine's memory in MB")
    parser.add_argument("--kernel-map", help="the kernel's map of symbols: where tty1's and the server's grids are")
    parser.add_argument("--allow-reboot", action="store_true", help="let the guest reset the machine")
    parser.add_argument("--config", metavar="FILE",
                        help="the window manager configuration the test runs (a path on the disk: /etc/wm-tests/x.conf): "
                        "its palette and wallpaper are the ones --pixel, --pixel-text and --pixels compare with")
    parser.add_argument("--text-mode", action="store_true", help="read the screen from VGA text memory")
    parser.add_argument("--slow", action="store_true", help="run at about a 286's speed, in real time")
    parser.add_argument("--qemu-arg", action="append", default=[], metavar="ARG",
                        help="one more argument for QEMU (a card: --qemu-arg=-device --qemu-arg=sb16,audiodev=snd)")
    for option in ("--expect", "--send", "--keys", "--screen", "--no-screen", "--screen-attr", "--pixels", "--blink",
                   "--pixel", "--pixel-text", "--pixel-rgb", "--save-screen", "--never-pixel", "--tty", "--no-expect",
                   "--tty-pixels", "--mouse", "--same"):
        parser.add_argument(option, action=Step, dest="steps", metavar="TEXT")
    args = parser.parse_args()
    if not args.image and not (args.boot_hd and args.hda):
        parser.error("--image, or --boot-hd with --hda")
    if args.boot_hd:
        args.image = None
    global GRID
    if args.kernel_map:
        KERNEL_SYMBOLS.update(read_kernel_map(args.kernel_map))
        GRID = (KERNEL_SYMBOLS.get("GRID_BASE", GRID[0]), GRID[1])
    where = TEXT_SCREEN if args.text_mode else GRID
    settings = read_wm_config(args.config or "/etc/wm.conf")
    colours = palette(settings)
    wallpaper_setup(settings, colours)
    glyphs, default = mkfont.load(ROOT / "fonts/perdia8x16.txt")
    font = mkfont.table(glyphs, default)

    with tempfile.TemporaryDirectory() as tmp:
        qmp_path = os.path.join(tmp, "qmp.sock")
        command = qemu_command(args.qemu, args.image, args.memory, qmp_path, floppy_b=args.floppy_b,
                               allow_reboot=args.allow_reboot, hda=args.hda, hda_write=args.hda_write,
                               floppy_b_writes=args.floppy_b_writes)
        if args.slow:
            command += ["-icount", "shift=8,align=on"]
        command += args.qemu_arg
        qemu = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        received = bytearray()

        def reader():
            while chunk := qemu.stdout.read1(4096):
                received.extend(chunk)

        threading.Thread(target=reader, daemon=True).start()
        deadline = time.monotonic() + args.timeout
        position = 0
        failure = None
        screen = ""
        never = []                                      # --never-pixel specs in force
        remembered = {}                                 # --same: NAME -> the text its first match found
        held = 0                                        # --mouse: the buttons held

        def dump():
            """A screendump, checked against every --never-pixel in force (OSError when one is seen)."""
            shot = screendump(qmp, tmp)
            for spec in never:
                if pixel_problem(shot, colours, spec) is None:
                    raise OSError(f"never-pixel {spec!r}: it was seen")
            return shot

        try:
            qmp = Qmp(qmp_path, deadline)
            for kind, text in args.steps or []:
                if kind == "never-pixel":
                    never.append(text)
                    continue
                if kind == "tty":
                    number = int(text)
                    where = GRID if number == 1 else ("tty", number)
                    continue
                if kind == "send":
                    qemu.stdin.write(text.encode("ascii"))
                    qemu.stdin.flush()
                    continue
                if kind == "keys":
                    for group in key_groups(text):
                        keys = [{"type": "qcode", "data": name} for name in group]
                        qmp.execute("send-key", keys=keys)
                        if never:
                            watch_end = time.monotonic() + NEVER_WATCH
                            while time.monotonic() < watch_end:
                                dump()
                        else:
                            time.sleep(0.03)
                    continue
                if kind == "mouse":
                    spec, _, times = text.partition("*")
                    for _ in range(int(times or 1)):
                        events, held = mouse_events(spec, held)
                        if events:
                            qmp.execute("input-send-event", events=events)
                        time.sleep(MOUSE_PAUSE)
                    continue
                if kind == "blink":
                    failure = blink_problem(qmp, tmp, where, colours, font, text)
                    if failure:
                        failure = f"blink {text!r}: {failure}"
                        break
                    continue
                if kind == "save-screen":
                    width, height, pixels = screendump(qmp, tmp)
                    with open(text, "wb") as f:
                        f.write(b"P6\n%d %d\n255\n" % (width, height) + pixels)
                    continue
                if kind == "no-expect":
                    time.sleep(0.3)                        # let what would print it happen
                    if bytes(received).decode("ascii", "replace").find(text, position) >= 0:
                        failure = f"no-expect {text!r}: it was printed"
                        break
                    continue
                if kind == "no-screen":
                    time.sleep(0.2)                        # let the screen settle after the last key
                    screen = screen_text(qmp, tmp, where)
                    if text in screen:
                        failure = f"no-screen {text!r}: it is on the screen"
                        break
                    continue
                while True:
                    if kind == "screen-attr":
                        wanted_text, _, wanted_attr = text.rpartition("=")
                        cells = screen_cells(qmp, tmp, where)
                        screen = "\n".join(chars.rstrip() for chars, _ in cells)
                        if attr_of(cells, wanted_text) == int(wanted_attr, 16):
                            break
                    elif kind == "pixels":
                        cells = screen_cells(qmp, tmp, where)
                        screen = "\n".join(chars.rstrip() for chars, _ in cells)
                        problems = picture_problems(cells, dump(), colours, font, text)
                        if not problems:
                            break
                    elif kind == "tty-pixels":
                        cells = screen_cells(qmp, tmp, where)
                        screen = "\n".join(chars.rstrip() for chars, _ in cells)
                        shot = dump()
                        origin, size = tty_pixels_spec(text, shot[0], shot[1])
                        problems = picture_problems(cells, shot, colours, font, "", origin, size)
                        if not problems:
                            break
                    elif kind == "pixel":
                        problems = [pixel_problem(dump(), colours, text)]
                        if problems == [None]:
                            break
                    elif kind == "pixel-rgb":
                        problems = [pixel_rgb_problem(dump(), text)]
                        if problems == [None]:
                            break
                    elif kind == "pixel-text":
                        problems = [pixel_text_problem(dump(), colours, font, text)]
                        if problems == [None]:
                            break
                    elif kind == "same":
                        name, _, pattern = text.partition("=")
                        match = re.compile(pattern).search(bytes(received).decode("ascii", "replace"), position)
                        if match:
                            position = match.end()
                            value = remembered.setdefault(name, match.group(1))
                            if value != match.group(1):
                                failure = f"same {name}: {match.group(1)!r}, not {value!r} as before"
                            break
                    elif kind == "expect":
                        found = bytes(received).decode("ascii", "replace").find(text, position)
                        if found >= 0:
                            position = found + len(text)
                            break
                    else:
                        screen = screen_text(qmp, tmp, where)
                        if text in screen:
                            break
                    if qemu.poll() is not None or time.monotonic() > deadline:
                        failure = f"{kind} {text!r}: not seen"
                        if kind in ("pixels", "tty-pixels"):
                            failure = f"{kind} {text!r}: the picture is wrong:\n  " + "\n  ".join(problems)
                        elif kind in ("pixel", "pixel-text", "pixel-rgb"):
                            failure = f"{kind} {text!r}: {problems[0]}"
                        break
                    time.sleep(0.05)
                if failure:
                    break
        except OSError as error:
            failure = str(error) if str(error).startswith("never-pixel") else f"QMP: {error}"
        finally:
            qemu.kill()
            errors = qemu.communicate()[1].decode("utf-8", "replace")
        print("--- COM1 ---\n" + bytes(received).decode("ascii", "replace"))
        if failure:
            print("FAIL: " + failure)
            if screen:
                print("--- screen ---\n" + screen)
            if errors.strip():
                print("--- QEMU ---\n" + errors)
            return 1
        return 0


if __name__ == "__main__":
    sys.exit(main())
