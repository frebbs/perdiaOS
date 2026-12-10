#!/usr/bin/env python3
"""tools/capture_media.py: make the README's pictures and clips by running perdiaOS in QEMU.

Job: the pictures in README.md are made, not drawn: this tool boots the floppy image in QEMU (no window, as the short
check does), types on its keyboard and serial port as a person would, and saves the screen at the moments a shots
file names. Every picture can be made again with one command after a change, so the README never shows an older
system than the one in the repository. It follows the sibling projects' tool of the same name (PerDia Engine's
tools/capture_media.py and its docs/README_STANDARD.md: a shots file, stills and clips, every file checked), with two
differences that come from the machine:
  - the frames come from QEMU's screendump (through QMP, as tests/boot_test.py takes them), not from an engine's
    recorder: so a clip is taken in real time, a frame every 1/fps seconds of the host's clock;
  - the screen is 640 x 480 in 16 colours, so stills are PNG (lossless, and small for 16 colours), scaled up by a
    whole factor with nearest-neighbour so every VGA pixel stays a sharp square; clips are animated WebP, lossless.
QEMU's CPU is far faster than the PS/2's 286, so a clip shows the logic and the look, not the real machine's speed.

The shots file (docs/media/shots.cfg) is read a line at a time; # starts a comment. Its settings come first:
    prefix = perdiaos         the first part of every file name: <prefix>-<shot>.png / .webp
    scale = 2                 stills: the whole factor the 640 x 480 screen is scaled by
    clip_scale = 1            clips: the same for clips
    clip_fps = 8              frames a second in a clip
Then one or more RUNS; a run boots the machine once and does its steps in order:
    run NAME [memory=MB] [timeout=S]   a new boot (2 MB by default: the PS/2 Model 30-286's memory)
    send TEXT                 type TEXT on COM1 (escapes such as \r are understood), as the short check's --send
    keys TEXT                 press keys on the PS/2 keyboard: {alt+r}, {ret}, letters (boot_test's --keys)
    expect TEXT               wait until TEXT comes out of COM1
    wait-text Y=TEXT          wait until TEXT is drawn on scan line Y (boot_test's --pixel-text: the bar's titles)
    sleep S                   wait S seconds
    still NAME                save the screen as <prefix>-NAME.png
    clip NAME SECONDS         save SECONDS of the screen as <prefix>-NAME.webp
Words are split as a shell splits them, so a TEXT with spaces is quoted.

Usage:
    tools/capture_media.py docs/media/shots.cfg build/perdia.img [--out docs/media] [--only NAME,NAME]
    tools/capture_media.py --check docs/media/shots.cfg          read the file only, and say what is wrong
It needs QEMU (qemu-system-i386) and Python's Pillow with WebP.
"""

import argparse
import codecs
import io
import os
import pathlib
import shlex
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
import boot_test  # noqa: E402  (the short check's QEMU driver: its command line, QMP, keys and screendumps)

SETTINGS = {"prefix": str, "scale": int, "clip_scale": int, "clip_fps": int}
DEFAULTS = {"prefix": "perdiaos", "scale": 2, "clip_scale": 1, "clip_fps": 8}
STEPS = {"send": 1, "keys": 1, "expect": 1, "wait-text": 1, "sleep": 1, "still": 1, "clip": 2}
SCREEN = (640, 480)             # the graphical screen; a run's text-mode moments are 720 x 400 and are scaled the same
STEP_TIMEOUT = 60.0             # seconds an expect or wait-text may wait, unless the run says otherwise


class ShotsError(Exception):
    pass


def parse(path):
    """The shots file as (settings, runs); a run is (name, options, [(step, args, line)])."""
    settings = dict(DEFAULTS)
    runs = []
    for number, raw in enumerate(pathlib.Path(path).read_text().splitlines(), 1):
        line = raw.split("#", 1)[0].strip() if not raw.lstrip().startswith(("send", "keys", "expect", "wait-text")) \
            else raw.strip()
        if not line or line.startswith("#"):
            continue
        where = f"{path}:{number}"
        if "=" in line.split()[0] or (len(line.split()) > 1 and line.split()[1] == "="):
            key, _, value = (part.strip() for part in line.partition("="))
            if runs:
                raise ShotsError(f"{where}: a setting after the first run: {key}")
            if key not in SETTINGS:
                raise ShotsError(f"{where}: no such setting: {key}")
            try:
                settings[key] = SETTINGS[key](value)
            except ValueError:
                raise ShotsError(f"{where}: {key}: not a {SETTINGS[key].__name__}: {value}") from None
            continue
        try:
            words = shlex.split(line)
        except ValueError as error:
            raise ShotsError(f"{where}: {error}") from None
        step, args = words[0], words[1:]
        if step == "run":
            if not args:
                raise ShotsError(f"{where}: run needs a name")
            options = {"memory": 2, "timeout": STEP_TIMEOUT}
            for option in args[1:]:
                key, _, value = option.partition("=")
                if key not in options:
                    raise ShotsError(f"{where}: no such run option: {key}")
                options[key] = float(value) if key == "timeout" else int(value)
            runs.append((args[0], options, []))
            continue
        if step not in STEPS:
            raise ShotsError(f"{where}: no such step: {step}")
        if not runs:
            raise ShotsError(f"{where}: {step} before the first run")
        if len(args) != STEPS[step]:
            raise ShotsError(f"{where}: {step} takes {STEPS[step]} argument(s), not {len(args)}")
        if step in ("sleep", "clip"):
            try:
                float(args[-1])
            except ValueError:
                raise ShotsError(f"{where}: {step}: not a number of seconds: {args[-1]}") from None
        if step == "wait-text" and "=" not in args[0]:
            raise ShotsError(f"{where}: wait-text takes Y=TEXT")
        runs[-1][2].append((step, args, where))
    names = [args[0] for _, _, steps in runs for step, args, _ in steps if step in ("still", "clip")]
    doubles = {name for name in names if names.count(name) > 1}
    if doubles:
        raise ShotsError(f"{path}: shots named twice: {', '.join(sorted(doubles))}")
    return settings, runs


def picture(shot):
    """A screendump (width, height, RGB bytes) as a Pillow image."""
    from PIL import Image
    width, height, pixels = shot
    return Image.frombytes("RGB", (width, height), pixels[:width * height * 3])


def scaled(image, factor):
    from PIL import Image
    return image.resize((image.width * factor, image.height * factor), Image.NEAREST)


def check_file(path, kind, frames=0):
    """Read back a file just written: its kind, its size, its frames. Raises ShotsError when it is wrong."""
    from PIL import Image
    with Image.open(path) as image:
        if image.format != kind:
            raise ShotsError(f"{path}: {image.format}, not {kind}")
        if image.width < SCREEN[0] // 2 or image.height < SCREEN[1] // 2:
            raise ShotsError(f"{path}: too small: {image.width} x {image.height}")
        count = getattr(image, "n_frames", 1)
        if frames and count < frames // 2:
            raise ShotsError(f"{path}: {count} frames, not about {frames}")
    return path


class Machine:
    """One boot of the image in QEMU, driven as tests/boot_test.py drives it."""

    def __init__(self, image, memory, timeout):
        self.tmp = tempfile.mkdtemp(prefix="perdia_capture_")
        qmp_path = os.path.join(self.tmp, "qmp.sock")
        command = boot_test.qemu_command(shutil.which("qemu-system-i386") or "qemu-system-i386", image, memory,
                                         qmp_path)
        self.qemu = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.received = bytearray()
        self.position = 0
        self.timeout = timeout
        threading.Thread(target=self.reader, daemon=True).start()
        self.qmp = boot_test.Qmp(qmp_path, time.monotonic() + timeout)
        self.colours = boot_test.palette()
        glyphs, default = boot_test.mkfont.load(ROOT / "fonts/perdia8x16.txt")
        self.font = boot_test.mkfont.table(glyphs, default)

    def reader(self):
        while chunk := self.qemu.stdout.read1(4096):
            self.received.extend(chunk)

    def screendump(self):
        return boot_test.screendump(self.qmp, self.tmp)

    def wait(self, what, test):
        deadline = time.monotonic() + self.timeout
        while not test():
            if self.qemu.poll() is not None:
                raise ShotsError(f"{what}: QEMU stopped")
            if time.monotonic() > deadline:
                raise ShotsError(f"{what}: not seen in {self.timeout:g} s")
            time.sleep(0.05)

    def step(self, step, args):
        text = codecs.decode(args[0], "unicode_escape") if step in ("send", "keys", "expect", "wait-text") else None
        if step == "send":
            self.qemu.stdin.write(text.encode("ascii"))
            self.qemu.stdin.flush()
        elif step == "keys":
            for group in boot_test.key_groups(text):
                self.qmp.execute("send-key", keys=[{"type": "qcode", "data": name} for name in group])
                time.sleep(0.03)
        elif step == "expect":
            def seen():
                found = bytes(self.received).decode("ascii", "replace").find(text, self.position)
                if found >= 0:
                    self.position = found + len(text)
                return found >= 0
            self.wait(f"expect {text!r}", seen)
        elif step == "wait-text":
            self.wait(f"wait-text {text!r}", lambda: boot_test.pixel_text_problem(
                self.screendump(), self.colours, self.font, text) is None)
        elif step == "sleep":
            time.sleep(float(args[0]))

    def close(self):
        self.qemu.kill()
        self.qemu.communicate()
        shutil.rmtree(self.tmp, ignore_errors=True)


def capture(settings, runs, image, out, only):
    """Run every run that holds a wanted shot; return the files written."""
    written = []
    for name, options, steps in runs:
        wanted = [args[0] for step, args, _ in steps if step in ("still", "clip") and (not only or args[0] in only)]
        if not wanted:
            continue
        print(f"run {name}: {', '.join(wanted)}", flush=True)
        machine = Machine(image, options["memory"], options["timeout"])
        try:
            for step, args, where in steps:
                try:
                    if step == "still":
                        if only and args[0] not in only:
                            continue
                        path = out / f"{settings['prefix']}-{args[0]}.png"
                        scaled(picture(machine.screendump()), settings["scale"]).save(path, optimize=True)
                        written.append(check_file(path, "PNG"))
                    elif step == "clip":
                        if only and args[0] not in only:
                            time.sleep(float(args[1]))
                            continue
                        written.append(clip(machine, settings, out, args[0], float(args[1])))
                    else:
                        machine.step(step, args)
                except ShotsError as error:
                    raise ShotsError(f"{where}: {error}") from None
        finally:
            machine.close()
    return written


def clip(machine, settings, out, name, seconds):
    """SECONDS of the screen, a frame every 1/clip_fps seconds, as a looping lossless WebP."""
    every = 1.0 / settings["clip_fps"]
    frames = []
    start = time.monotonic()
    for index in range(round(seconds * settings["clip_fps"])):
        while time.monotonic() < start + index * every:
            time.sleep(0.005)
        frames.append(scaled(picture(machine.screendump()), settings["clip_scale"]))
    path = out / f"{settings['prefix']}-{name}.webp"
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=round(every * 1000), loop=0,
                   lossless=True, method=4)
    return check_file(path, "WEBP", len(frames))


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("shots", help="the shots file (docs/media/shots.cfg)")
    parser.add_argument("image", nargs="?", help="the floppy image (build/perdia.img)")
    parser.add_argument("--out", help="where the files go (default: the shots file's folder)")
    parser.add_argument("--only", help="only these shots, by name, comma-separated")
    parser.add_argument("--check", action="store_true", help="read the shots file only")
    args = parser.parse_args()
    try:
        settings, runs = parse(args.shots)
        if args.check:
            shots = sum(1 for _, _, steps in runs for step, _, _ in steps if step in ("still", "clip"))
            print(f"{args.shots}: {len(runs)} run(s), {shots} shot(s)")
            return 0
        if not args.image:
            parser.error("give the floppy image (or --check)")
        out = pathlib.Path(args.out) if args.out else pathlib.Path(args.shots).parent
        out.mkdir(parents=True, exist_ok=True)
        only = set(args.only.split(",")) if args.only else None
        for path in capture(settings, runs, args.image, out, only):
            print(f"  {path} ({path.stat().st_size // 1024} KB)")
    except ShotsError as error:
        print(f"capture_media: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
