#!/usr/bin/env python3
"""tests/paint_test.py: /bin/paint draws with every tool by the mouse, saves to the hard disk, and opens the file again.

Job: the test of /apps/bin/paint (user/bin/paint.c, user/paint/; docs/PROGRAMS.md, "paint"), the one that needs the
host: a 32 x 32 picture with a mask (-t) is drawn with each tool by the pointer on a hard disk image the guest may
write (a copy of the login disk), and the host then reads the files it wrote (tools/pfs_ls.py) and compares their
bytes with the picture this script worked out for itself, by rules that are not the program's own code (an ellipse by
the exact test "is the pixel's centre inside", an outline as the inside pixels with a neighbour outside, a fill as a
search over the picture), so that a slip in either shows. Boot 1 draws, saves with s (a file named on the command
line) and with Shift+S (the dialog, a second name), and reboots; boot 2 opens the first file from the command line
and the second and a system icon with o, makes a new picture with n, and checks each by the screen's pixels and the
program's own lines (-v).
  - the screen: the window is the tile at 328,30 (302 x 440), the 32 x 32 picture at 124,142 in it at zoom 4, so
    pixel (c, r)'s middle is at 454 + 4c, 174 + 4r on the screen; a swatch of the palette (at 8,380 in the window)
    in column k and row j has its middle at 383 + 16k, 417 + 16j. The program says where the picture is ("paint:
    window ..."), so a layout that changed fails with that line and not with a wrong pixel.
  - the strokes: pencil (left, then right button), line, rectangle and filled rectangle, ellipse and filled ellipse,
    eraser, picker, fill, and an undo of the fill; each says how many pixels it changed, which this script counts too.
Usage: paint_test.py --qemu qemu-system-i386 --hd build/perdia_login_hd.img --apps build/perdia_apps.img
                     --kernel-map build/kernel_gfx.map
"""

import argparse
import pathlib
import shutil
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
ROOT = HERE.parent
W = H = 32
ZOOM = 4
ORIGIN = (454, 174)             # the middle of picture pixel (0, 0) on the screen
SWATCH = (383, 417)             # the middle of palette swatch (0, 0)
TOOL = (348, 78)                # the middle of tool tile (0, 0); the tiles are 24 pixels apart
CLEAR = 16                      # a transparent pixel
CHANGED = {"pencil": "pencil", "line": "line"}


# The window server with a pointer that moves count for pixel (no acceleration), as /etc/wm-tests/mouse.conf has it
# (the login disk has no test data): a configuration written to /tmp by the shell, which reads /etc/wm.conf after it.
WM = ["--send", "echo input { > /tmp/m.conf\r", "--send", "echo accel_profile = flat >> /tmp/m.conf\r",
      "--send", "echo } >> /tmp/m.conf\r", "--send", "echo source = /etc/wm.conf >> /tmp/m.conf\r",
      "--send", "wm /tmp/m.conf\r"]


class Model:
    """The picture as the test expects it: a dict of (x, y) to 0-15 or CLEAR, all transparent to begin with."""

    def __init__(self):
        self.px = {(x, y): CLEAR for x in range(W) for y in range(H)}

    def put(self, points, value):
        """Set the points; the number that changed."""
        n = 0
        for p in points:
            if p in self.px and self.px[p] != value:
                self.px[p] = value
                n += 1
        return n

    def fill(self, start, value):
        """The pixels joined to START by 4-neighbours that have its value, set to VALUE: a search over the picture."""
        old = self.px[start]
        if old == value:
            return 0
        seen, todo = set(), [start]
        while todo:
            p = todo.pop()
            if p in seen or self.px.get(p) != old:
                continue
            seen.add(p)
            todo += [(p[0] + 1, p[1]), (p[0] - 1, p[1]), (p[0], p[1] + 1), (p[0], p[1] - 1)]
        return self.put(seen, value)

    def undo(self, saved):
        self.px = dict(saved)

    def file(self):
        """The PIC1 file: header, pixels two a byte, then the mask, a bit a pixel (leftmost in bit 7)."""
        pix = bytearray()
        for y in range(H):
            for x in range(0, W, 2):
                a, b = (self.px[(x, y)], self.px[(x + 1, y)])
                pix.append(((0 if a == CLEAR else a) << 4) | (0 if b == CLEAR else b))
        mask = bytearray()
        for y in range(H):
            for x in range(0, W, 8):
                byte = 0
                for k in range(8):
                    byte |= (self.px[(x + k, y)] != CLEAR) << (7 - k)
                mask.append(byte)
        return b"PIC1" + bytes([W, H]) + bytes(pix) + bytes(mask)


def rect_points(a, b, filled):
    x0, x1, y0, y1 = min(a[0], b[0]), max(a[0], b[0]), min(a[1], b[1]), max(a[1], b[1])
    return [(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1)
            if filled or x in (x0, x1) or y in (y0, y1)]


def ellipse_points(a, b, filled):
    """The pixels whose centres are inside the ellipse inscribed in the rectangle; an outline: those with a
    4-neighbour outside it."""
    x0, x1, y0, y1 = min(a[0], b[0]), max(a[0], b[0]), min(a[1], b[1]), max(a[1], b[1])
    w, h = x1 - x0 + 1, y1 - y0 + 1

    def inside(x, y):
        dx, dy = 2 * x - (x0 + x1), 2 * y - (y0 + y1)
        return x0 <= x <= x1 and y0 <= y <= y1 and dx * dx * h * h + dy * dy * w * w <= w * w * h * h

    return [(x, y) for x in range(x0, x1 + 1) for y in range(y0, y1 + 1) if inside(x, y) and (
        filled or not all(inside(x + i, y + j) for i, j in ((1, 0), (-1, 0), (0, 1), (0, -1))))]


class Pointer:
    """The mouse steps: QEMU's mouse moves by amounts, from the middle of the screen (the window server puts it
    there), so each place is reached by the difference from the last."""

    def __init__(self):
        self.x, self.y = 320, 240
        self.steps = []

    def go(self, x, y, buttons=0):
        while (x, y) != (self.x, self.y):
            dx, dy = max(-100, min(100, x - self.x)), max(-100, min(100, y - self.y))
            self.steps += [f"--mouse={dx},{dy},{buttons}" if buttons else f"--mouse={dx},{dy}"]
            self.x, self.y = self.x + dx, self.y + dy

    def button(self, buttons):
        self.steps += [f"--mouse=0,0,{buttons}"]

    def pixel(self, c, r):
        return ORIGIN[0] + ZOOM * c, ORIGIN[1] + ZOOM * r

    def drag(self, a, b, buttons=1):
        self.go(*self.pixel(*a))
        self.button(buttons)
        self.go(*self.pixel(*b), buttons)
        self.button(0)

    def click_swatch(self, k, j, buttons):
        self.go(SWATCH[0] + 16 * k, SWATCH[1] + 16 * j)
        self.button(buttons)
        self.button(0)

    def take(self):
        steps, self.steps = self.steps, []
        return steps


def run_boot(args, hd, steps, floppy=True, timeout=120):
    cmd = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--boot-hd", "--hda", str(hd),
           "--hda-write", "--floppy-b", args.apps, "--kernel-map", args.kernel_map, "--allow-reboot",
           "--timeout", str(timeout), "--memory", "2"] + steps
    run = subprocess.run(cmd, capture_output=True, text=True)
    if run.returncode != 0:
        print(run.stdout + run.stderr)
        return False
    return True


def host_cat(hd, path):
    run = subprocess.run([sys.executable, str(ROOT / "tools/pfs_ls.py"), str(hd), "cat", path], capture_output=True)
    return run.stdout if run.returncode == 0 else None


def swatch_value(model, p):
    """The screen colour a picture pixel shows at its top left corner: its colour, or the line colour (8) of a
    transparent one (the dark dot of it is inside)."""
    return 8 if model.px[p] == CLEAR else model.px[p]


def draw_steps():
    """Boot 1's steps and the picture they leave."""
    m, p, steps = Model(), Pointer(), []

    def expect(tool, n):
        steps.extend(p.take())
        steps.extend(["--expect", f"paint: {tool} {n} pixels"])

    keys = lambda k: steps.extend(p.take() + ["--keys", k])  # noqa: E731
    steps.extend(["--expect", "$ "] + WM + ["--pixel", "8,200=14", "--send",
                  "paint -v -n 32x32 -z 4 -t /pic.icn\r", "--expect", "paint: new 32x32 masked",
                  "--expect", "paint: window 302x440, picture 32x32 at 124,142, zoom 4, view 32x32 at 0,0, tools 8,36, "
                  "palette 8,380"])
    # 1: the pencil, left button, colour 15: a stroke across row 2 from pixel 2 to 9 (a fast move: no gaps)
    n = m.put([(x, 2) for x in range(2, 10)], 15)
    p.drag((2, 2), (9, 2))
    expect("pencil", n)
    # 2: the palette: left button on swatch 9 (row 1, column 0) is the foreground, right on 12 the background
    p.click_swatch(0, 1, 1)
    steps.extend(p.take() + ["--expect", "paint: fg 9 bg 0"])
    p.click_swatch(3, 1, 2)
    steps.extend(p.take() + ["--expect", "paint: fg 9 bg 12"])
    # the pencil again, right button (the background): row 0, pixels 20 to 24
    n = m.put([(x, 0) for x in range(20, 25)], 12)
    p.drag((20, 0), (24, 0), 2)
    expect("pencil", n)
    # 3: a line at 45 degrees, left (fg 9)
    keys("l")
    steps.extend(["--expect", "paint: tool line"])
    n = m.put([(2 + k, 4 + k) for k in range(8)], 9)
    p.drag((2, 4), (9, 11))
    expect("line", n)
    # 4: a rectangle outline, right button (bg 12): the tool by a click on its tile (tile 3: row 1, column 0)
    p.go(TOOL[0], TOOL[1] + 24)
    p.button(1)
    p.button(0)
    steps.extend(p.take() + ["--expect", "paint: tool rect"])
    n = m.put(rect_points((12, 2), (19, 7), False), 12)
    p.drag((12, 2), (19, 7), 2)
    expect("rect", n)
    # 5: a filled rectangle, left (fg 9)
    keys("R")
    steps.extend(["--expect", "paint: tool rect+"])
    n = m.put(rect_points((12, 9), (19, 14), True), 9)
    p.drag((12, 9), (19, 14))
    expect("rect+", n)
    # 6: an ellipse outline (a circle in 8 x 8), left (fg 9)
    keys("e")
    steps.extend(["--expect", "paint: tool oval"])
    n = m.put(ellipse_points((2, 14), (9, 21), False), 9)
    p.drag((2, 14), (9, 21))
    expect("oval", n)
    # 7: a filled ellipse, right button (bg 12), the corners given from the lower right to the upper left
    keys("E")
    steps.extend(["--expect", "paint: tool oval+"])
    n = m.put(ellipse_points((12, 16), (19, 23), True), 12)
    p.drag((19, 23), (12, 16), 2)
    expect("oval+", n)
    # 8: the eraser: transparent pixels through the filled rectangle, row 10 from 14 to 17
    keys("d")
    steps.extend(["--expect", "paint: tool erase"])
    n = m.put([(x, 10) for x in range(14, 18)], CLEAR)
    p.drag((14, 10), (17, 10))
    expect("erase", n)
    # 9: the picker: a left click on pixel (2, 2) makes colour 15 the foreground
    keys("k")
    steps.extend(["--expect", "paint: tool pick"])
    p.go(*p.pixel(2, 2))
    p.button(1)
    p.button(0)
    steps.extend(p.take() + ["--expect", "paint: fg 15 bg 12"])
    # 10: the fill: a click on a transparent pixel far from everything paints every transparent pixel joined to it
    keys("f")
    steps.extend(["--expect", "paint: tool fill"])
    before = dict(m.px)
    n = m.fill((28, 28), 15)
    p.go(*p.pixel(28, 28))
    p.button(1)
    p.button(0)
    expect("fill", n)
    # 11: undo takes the whole fill back (one stroke); the fill again
    keys("u")
    steps.extend(["--expect", f"paint: undo {n} pixels"])
    m.undo(before)
    n = m.fill((28, 28), 15)
    p.go(*p.pixel(28, 28))
    p.button(1)
    p.button(0)
    expect("fill", n)
    # the pointer out of the picture, then the screen against the picture: a pixel's corner (a transparent one is
    # the line colour, 8, with a dark dot inside) and its middle
    p.go(300, 300)
    steps.extend(p.take())
    for q in [(2, 2), (9, 2), (2, 4), (9, 11), (12, 2), (19, 2), (12, 9), (15, 12), (15, 10), (5, 17), (5, 14), (15, 19),
              (22, 0), (28, 28), (31, 31), (0, 0), (3, 17)]:
        x, y = ORIGIN[0] + ZOOM * q[0] - 2, ORIGIN[1] + ZOOM * q[1] - 2
        steps.extend(["--pixel", f"{x},{y}={swatch_value(m, q)}"])
    # 12: save to the name on the command line, then to a second name by the dialog (Shift+S, Ctrl+U clears the
    # field, which holds the first name), then leave; the volume is closed by a reboot so that the host sees it whole
    keys("s")
    steps.extend(["--expect", "paint: saved /pic.icn 646 bytes"])
    keys("S")
    steps.extend(["--pixel-text", "38=Save picture as:", "--keys", "{ctrl+u}/copy.icn{ret}",
                  "--expect", "paint: saved /copy.icn 646 bytes", "--keys", "q", "--expect", "$ ",
                  "--send", "reboot\r", "--expect", "boot drive 80h"])
    return m, steps


def reopen_steps(m):
    """Boot 2: the two files opened, a system icon, a new picture, a refusal."""
    p = Pointer()
    steps = ["--expect", "$ "] + WM + ["--pixel", "8,200=14", "--send", "paint -v /pic.icn\r",
             "--expect", "paint: opened 32x32 masked", "--expect", "paint: window 302x440, picture 32x32 at 124,142"]
    for q in [(2, 2), (9, 11), (12, 2), (15, 10), (28, 28), (5, 17), (22, 0)]:
        x, y = ORIGIN[0] + ZOOM * q[0] - 2, ORIGIN[1] + ZOOM * q[1] - 2
        steps.extend(["--pixel", f"{x},{y}={swatch_value(m, q)}"])
    # o: the second file; then an icon of the system (32 x 32 too), then a name that is not there
    steps.extend(["--keys", "o", "--pixel-text", "38=Open picture:", "--keys", "{ctrl+u}/copy.icn{ret}",
                  "--expect", "paint: opened /copy.icn 32x32 masked", "--pixel", f"{ORIGIN[0] + 4 * 2 - 2},{ORIGIN[1] + 8 - 2}=15",
                  "--keys", "o", "--keys", "{ctrl+u}/usr/share/icons/folder.icn{ret}",
                  "--expect", "paint: opened /usr/share/icons/folder.icn 32x32 masked",
                  "--keys", "o", "--keys", "{ctrl+u}/nothing.icn{ret}", "--expect", "paint: cannot open /nothing.icn: No such file or directory", "--keys", "{ret}"])
    # n: a new picture 16 x 24 with no mask (the width and height typed over the 64 the fields start with)
    steps.extend(["--keys", "n", "--pixel-text", "38=New picture", "--keys", "{ctrl+u}16{tab}{ctrl+u}24{ret}",
                  "--expect", "paint: new 16x24", "--expect", "paint: window 302x440, picture 16x24",
                  "--keys", "q", "--expect", "$ "])
    return steps


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--hd", required=True, help="the login disk: a copy of it is written")
    parser.add_argument("--apps", required=True)
    parser.add_argument("--kernel-map", required=True)
    args = parser.parse_args()
    model, steps = draw_steps()
    want = model.file()
    with tempfile.TemporaryDirectory() as tmp:
        hd = pathlib.Path(tmp) / "hd.img"
        subprocess.run(["cp", "--sparse=always", args.hd, str(hd)], check=True)
        if not run_boot(args, hd, steps):
            return 1
        for path in ("/pic.icn", "/copy.icn"):
            got = host_cat(hd, path)
            if got != want:
                where = next((i for i in range(min(len(got or b""), len(want))) if got[i] != want[i]), None)
                print(f"paint_test: {path} is not the picture drawn: {len(got or b'')} bytes, wanted {len(want)}, "
                      f"first difference at byte {where}")
                return 1
        if not run_boot(args, hd, reopen_steps(model)):
            return 1
    print("paint_test: both files hold the picture drawn, 646 bytes each; they open again")
    return 0


sys.exit(main())
