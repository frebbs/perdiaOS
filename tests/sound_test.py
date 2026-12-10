#!/usr/bin/env python3
"""tests/sound_test.py: boot the image in QEMU with sound hardware, type at it, and listen to what it played.

Job: the short check's sound tests (docs/SOUND.md). QEMU is run as tests/boot_test.py runs it, with three sound
devices more: the PC speaker, a Sound Blaster 16 and an AdLib card (QEMU's Sound Blaster has no FM chip of its own),
all playing into one "audiodev" of the kind wav: QEMU writes what they play to a .wav file (44100 Hz, 16 bits,
stereo) and nothing reaches the host's loudspeakers. The file holds only the time during which a device was playing:
the silence between two speaker tones is not in it. The test runs its STEPS in the order given, as boot_test.py does:
  --expect TEXT   wait until TEXT appears on COM1
  --send TEXT     type TEXT on COM1
  --wait SECONDS  let that much time pass
then stops QEMU and checks the recording:
  --tones "750 440"    the tones heard, in order, in Hz (each within TONE_TOLERANCE): a run of sound of one pitch
                       is a tone; the pitch is counted from the wave's zero crossings, which is right for the
                       speaker's square wave and for a sine
  --notes "C4 E4 G4"   the notes heard, in order, by name (the FM chip's, or the speaker's): the pitch of each short
                       window of the recording is found by autocorrelation (its period is where the wave best
                       matches itself shifted), which tells a note whatever its instrument
  --seconds MIN-MAX    the recording's sound (its windows that are not silent) lasts between MIN and MAX seconds
  --silent             the recording holds no sound at all
  --pcm NAME           the recording is the sampled sound NAME of tools/mksound.py (ding, wide), sample for sample: the
                       sound worked out again, brought to the recording's rate, must match it closely
                       (PCM_MATCH) and last as long
  --rising LOW-HIGH    the pitch rises all the way from about LOW to about HIGH Hz (the chirp)
  --stereo "440 660"   the left channel plays one tone of the first frequency, the right one of the second
Options:
  --floppy-b IMAGE  the disk in drive B: (the applications disk: /apps, where ding.wav and perdia.tune are)
  --old-card      a Sound Blaster of DSP version 2.00 (QEMU's sb16 device with version=0x0200): 8-bit mono only; a
                  16-bit or stereo .wav file is then converted by /bin/play (user/libsnd/pcm.inc), and --pcm compares
                  with the conversion
  --no-card       no Sound Blaster and no AdLib: only the speaker (what the PS/2 has without the card)
  --patch OLD=NEW boot a copy of the image in which the bytes OLD are replaced by NEW (the same length): how a
                  test turns a setting of a file on the floppy on (/etc/rc's start-up chime)
  --slow          run at about a 286's speed (QEMU's -icount shift=8,sleep=on): what plays must still play whole
  --keep FILE     keep the recording as FILE, to listen to or look at when a test fails
It passes when every step has happened and every check holds.

Usage: sound_test.py --qemu qemu-system-i386 --image build/perdia.img --expect "$ " --send 'beep\r' --expect "$ " --tones 750
"""

import argparse
import array
import math
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import boot_test  # noqa: E402  (the same folder: QEMU's command line, QMP, the steps' option)
import mksound  # noqa: E402

WAV_HEADER = 44                 # QEMU's .wav: a 44-byte header, then 16-bit stereo samples
RATE = 44100
SILENCE = 400                   # a sample quieter than this (of 32768) is silence
WINDOW = 0.010                  # seconds: the recording is looked at in windows of this length
TONE_TOLERANCE = 0.03           # a tone's frequency: within 3 % of the one wanted
TONE_MIN_WINDOWS = 3            # a tone shorter than this many windows is the join between two
PITCH_WINDOW = 0.050            # seconds of sound a note's pitch is found from
PITCH_STEP = 2                  # the recording is thinned to a sample in two for it (22050 Hz)
PITCH_LOW, PITCH_HIGH = 100.0, 1200.0   # the pitches looked for, in Hz
NOTE_MIN_WINDOWS = 2            # a note must be heard in this many windows running
PCM_MATCH = 0.90                # --pcm: the least correlation between the recording and the sound
NOTE_NAMES = ("C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B")


def read_recording(path):
    """The recording's left and right channels, each an array of signed 16-bit samples (the header's sizes are not
    trusted: QEMU writes them when it ends)."""
    with open(path, "rb") as f:
        data = f.read()[WAV_HEADER:]
    samples = array.array("h")
    samples.frombytes(data[:len(data) // 4 * 4])
    if sys.byteorder == "big":
        samples.byteswap()
    return samples[::2], samples[1::2]


def loud_windows(samples):
    """For each window of the recording: is there sound in it?"""
    size = int(RATE * WINDOW)
    return [max(abs(s) for s in samples[i:i + size]) >= SILENCE for i in range(0, len(samples) - size + 1, size)]


def crossings_frequency(samples):
    """A run of samples' frequency, from the times of its first and last upward zero crossings."""
    ups = [i for i in range(1, len(samples)) if samples[i - 1] < 0 <= samples[i]]
    if len(ups) < 2:
        return 0.0
    return (len(ups) - 1) * RATE / (ups[-1] - ups[0])


def tones(samples):
    """The tones of the recording, as (Hz, seconds): each window's frequency from its zero crossings; windows that
    follow each other with nearly the same frequency are one tone."""
    size = int(RATE * WINDOW)
    runs = []                                       # [frequency of its first window, first sample, last sample]
    for start in range(0, len(samples) - size + 1, size):
        window = samples[start:start + size]
        if max(abs(s) for s in window) < SILENCE:
            continue
        frequency = crossings_frequency(samples[max(0, start - size):start + 2 * size])
        if runs and runs[-1][2] == start and abs(frequency - runs[-1][0]) <= runs[-1][0] * TONE_TOLERANCE:
            runs[-1][2] = start + size
        else:
            runs.append([frequency, start, start + size])
    return [(crossings_frequency(samples[first:last]), (last - first) / RATE)
            for _, first, last in runs if last - first >= TONE_MIN_WINDOWS * size]


def pitch(window, rate):
    """The pitch of a window of sound in Hz, by autocorrelation: the shortest shift at which the wave matches itself
    nearly as well as at its best shift. 0 when it has no clear pitch."""
    mean = sum(window) / len(window)
    wave = [s - mean for s in window]
    energy = sum(s * s for s in wave)
    if energy == 0:
        return 0.0
    first, last = int(rate / PITCH_HIGH), min(int(rate / PITCH_LOW), len(wave) // 2)
    scores = {}
    for lag in range(first - 1, last + 2):
        count = len(wave) - lag
        scores[lag] = sum(wave[i] * wave[i + lag] for i in range(count)) / count
    best = max(scores[lag] for lag in range(first, last + 1))
    if best < 0.3 * energy / len(wave):
        return 0.0
    for lag in range(first, last + 1):
        if scores[lag] >= 0.9 * best and scores[lag] >= scores[lag - 1] and scores[lag] >= scores[lag + 1]:
            a, b, c = scores[lag - 1], scores[lag], scores[lag + 1]
            shift = 0.5 * (a - c) / (a - 2 * b + c) if a - 2 * b + c else 0.0     # the peak of a parabola through them
            return rate / (lag + shift)
    return 0.0


def note_name(frequency):
    """The name of the note nearest a frequency: A4 is 440 Hz, C4 middle C."""
    number = round(69 + 12 * math.log2(frequency / 440.0))
    return f"{NOTE_NAMES[number % 12]}{number // 12 - 1}"


def notes(samples):
    """The notes of the recording, in order: the pitch of each window with sound in it, named; a name counts once
    it is heard in NOTE_MIN_WINDOWS windows running, and again only after another note or a silence."""
    thin = samples[::PITCH_STEP]
    rate = RATE / PITCH_STEP
    size = int(rate * PITCH_WINDOW)
    heard, last, run, counted = [], None, 0, False
    for start in range(0, len(thin) - size + 1, size):
        window = thin[start:start + size]
        name = None
        if max(abs(s) for s in window) >= SILENCE:
            frequency = pitch(window, rate)
            name = note_name(frequency) if frequency else None
        if name == last:
            run += 1
        else:
            last, run, counted = name, 1, False
        if name and run >= NOTE_MIN_WINDOWS and not counted:
            heard.append(name)
            counted = True
    return heard


def pcm_problem(samples, name, old_card=False):
    """--pcm: None when the recording is the sound NAME, else what is wrong. The sound's samples are stretched to the
    recording's rate (the card plays 1 000 000 / a whole number of microseconds a sample) and laid over the
    recording from its first sound; a few shifts are tried, as the first sample may be too quiet to be seen."""
    rate, data = getattr(mksound, name)()
    if old_card:                                    # what /bin/play makes of it: 8-bit mono, the channels averaged
        if isinstance(data, bytes) and name == "pair":
            data = bytes((data[i] + data[i + 1]) // 2 for i in range(0, len(data), 2))
        elif not isinstance(data, bytes):
            data = bytes((s >> 8) + 128 for s in data)
    if isinstance(data, bytes):                     # 8-bit: the Sound Blaster 2.0's way,
        period = round(1000000 / rate)              # at the card's time constant: whole microseconds a sample
        card_rate = 1000000 / period
        data = [(s - 128) * 256 for s in data]
    else:                                           # 16-bit: the Sound Blaster 16's, at the rate itself
        card_rate = rate
    want = [data[min(len(data) - 1, int(i * card_rate / RATE))] for i in range(int(len(data) * RATE / card_rate))]
    first = next((i for i, s in enumerate(samples) if abs(s) >= SILENCE), None)
    if first is None:
        return "the recording is silent"
    best = 0.0
    for shift in range(-RATE // 100, RATE // 100, 4):
        got = samples[max(0, first + shift):][:len(want)]
        if len(got) < len(want) * 0.9:
            continue
        pairs = list(zip(want, got))
        dot = sum(w * g for w, g in pairs)
        norm = math.sqrt(sum(w * w for w, _ in pairs) * sum(g * g for _, g in pairs))
        best = max(best, dot / norm if norm else 0.0)
    if best < PCM_MATCH:
        return f"the recording matches the sound {name} only {best:.2f} (at least {PCM_MATCH} wanted)"
    sound = sum(loud_windows(samples)) * WINDOW
    if sound > len(want) / RATE + 0.1:
        return f"{sound:.2f} s of sound, more than {name}'s {len(want) / RATE:.2f} s"
    return None


def rising_problem(samples, spec):
    """--rising LOW-HIGH: None when the pitch starts near LOW, ends near HIGH and never falls back far."""
    low, high = (float(v) for v in spec.split("-"))
    size = int(RATE * 0.05)
    loud = [i for i, s in enumerate(samples) if abs(s) >= SILENCE]
    if not loud:
        return "the recording is silent"
    sound = samples[loud[0]:loud[-1] + 1]
    track = [crossings_frequency(sound[i:i + size]) for i in range(0, len(sound) - size + 1, size)]
    track = [f for f in track if f]
    if len(track) < 4:
        return f"too little sound: {len(sound) / RATE:.2f} s"
    if abs(track[0] - low) > low * 0.2 or abs(track[-1] - high) > high * 0.2:
        return f"the pitch goes from {track[0]:.0f} to {track[-1]:.0f} Hz, not from {low:.0f} to {high:.0f}"
    falls = [(a, b) for a, b in zip(track, track[1:]) if b < a * 0.9]
    if falls:
        return f"the pitch falls back: {falls[0][0]:.0f} then {falls[0][1]:.0f} Hz"
    return None


def check(samples, right, args):
    """The problems of the recording (its left channel, and its right for --stereo) against the checks asked for (a
    list, empty when there are none)."""
    problems = []
    if args.stereo:
        heard = [tones(side) for side in (samples, right)]
        print("left and right: " + " | ".join(", ".join(f"{hz:.1f} Hz" for hz, _ in side) for side in heard))
        wanted = [float(v) for v in args.stereo.split()]
        if any(len(side) != 1 or abs(side[0][0] - want) > want * TONE_TOLERANCE for side, want in zip(heard, wanted)):
            problems.append(f"left and right play {[[round(h) for h, _ in side] for side in heard]}, not {wanted}")
    sound = sum(loud_windows(samples)) * WINDOW
    print(f"the recording: {len(samples) / RATE:.2f} s, {sound:.2f} s of it sound")
    if args.silent and sound:
        problems.append(f"{sound:.2f} s of sound where silence was wanted")
    if args.seconds:
        low, high = (float(v) for v in args.seconds.split("-"))
        if not low <= sound <= high:
            problems.append(f"{sound:.2f} s of sound, not {low}-{high}")
    if args.tones is not None:
        heard = tones(samples)
        print("tones: " + ", ".join(f"{hz:.1f} Hz for {seconds:.2f} s" for hz, seconds in heard))
        wanted = [float(v) for v in args.tones.split()]
        if len(heard) != len(wanted) or any(abs(h - w) > w * TONE_TOLERANCE for (h, _), w in zip(heard, wanted)):
            problems.append(f"the tones heard are {[round(h) for h, _ in heard]}, not {wanted}")
    if args.notes is not None:
        heard = notes(samples)
        print("notes: " + " ".join(heard))
        if heard != args.notes.split():
            problems.append(f"the notes heard are {' '.join(heard) or 'none'}, not {args.notes}")
    if args.pcm:
        problem = pcm_problem(samples, args.pcm, args.old_card)
        if problem:
            problems.append(problem)
    if args.rising:
        problem = rising_problem(samples, args.rising)
        if problem:
            problems.append(problem)
    return problems


def patched(image, spec, folder):
    """A copy of IMAGE in FOLDER with the bytes OLD replaced by NEW ("OLD=NEW", the same length, OLD there once)."""
    old, _, new = (part.encode() for part in spec.partition("="))
    with open(image, "rb") as f:
        data = f.read()
    if len(old) != len(new) or data.count(old) != 1:
        sys.exit(f"sound_test: --patch {spec!r}: the two must be as long, and the first be in the image once "
                 f"(it is there {data.count(old)} times)")
    path = os.path.join(folder, "patched.img")
    with open(path, "wb") as f:
        f.write(data.replace(old, new))
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--image", required=True)
    parser.add_argument("--floppy-b", help="an image for the second floppy drive (B:): the applications disk")
    parser.add_argument("--timeout", type=float, default=20.0)
    parser.add_argument("--no-card", action="store_true", help="the speaker only: no Sound Blaster, no AdLib")
    parser.add_argument("--old-card", action="store_true", help="a Sound Blaster of DSP version 2.00")
    parser.add_argument("--patch", metavar="OLD=NEW", help="replace bytes in a copy of the image")
    parser.add_argument("--slow", action="store_true", help="about a 286's speed")
    parser.add_argument("--keep", metavar="FILE", help="keep the recording")
    parser.add_argument("--tones", metavar="HZ ...")
    parser.add_argument("--notes", metavar="NAME ...")
    parser.add_argument("--seconds", metavar="MIN-MAX")
    parser.add_argument("--silent", action="store_true")
    parser.add_argument("--pcm", metavar="NAME")
    parser.add_argument("--rising", metavar="LOW-HIGH")
    parser.add_argument("--stereo", metavar="LEFT RIGHT")
    for option in ("--expect", "--send", "--wait"):
        parser.add_argument(option, action=boot_test.Step, dest="steps", metavar="TEXT")
    args = parser.parse_args()

    with tempfile.TemporaryDirectory() as tmp:
        image = patched(args.image, args.patch, tmp) if args.patch else args.image
        recording = os.path.join(tmp, "sound.wav")
        qmp_path = os.path.join(tmp, "qmp.sock")
        command = boot_test.qemu_command(args.qemu, image, 1, qmp_path, floppy_b=args.floppy_b)
        command[command.index("isapc")] = "isapc,pcspk-audiodev=snd"
        command += ["-audiodev", f"wav,id=snd,path={recording}"]
        if args.slow:
            command += ["-icount", "shift=8,sleep=on"]
        if not args.no_card:
            sb16 = "sb16,audiodev=snd,version=0x0200" if args.old_card else "sb16,audiodev=snd"
            command += ["-device", sb16, "-device", "adlib,audiodev=snd"]
        qemu = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        received = bytearray()

        def reader():
            while chunk := qemu.stdout.read1(4096):
                received.extend(chunk)

        threading.Thread(target=reader, daemon=True).start()
        deadline = time.monotonic() + args.timeout
        position = 0
        failure = None
        try:
            qmp = boot_test.Qmp(qmp_path, deadline)
            for kind, text in args.steps or []:
                if kind == "send":
                    qemu.stdin.write(text.encode("ascii"))
                    qemu.stdin.flush()
                    continue
                if kind == "wait":
                    time.sleep(float(text))
                    continue
                while True:
                    found = bytes(received).decode("ascii", "replace").find(text, position)
                    if found >= 0:
                        position = found + len(text)
                        break
                    if qemu.poll() is not None or time.monotonic() > deadline:
                        failure = f"expect {text!r}: not seen"
                        break
                    time.sleep(0.05)
                if failure:
                    break
            try:
                qmp.execute("quit")                 # QEMU ends by itself, and so finishes the recording's file
            except (OSError, ValueError):
                pass
            qemu.wait(timeout=5)
        except (OSError, subprocess.TimeoutExpired) as error:
            failure = failure or f"QEMU: {error}"
        finally:
            qemu.kill()
            errors = qemu.communicate()[1].decode("utf-8", "replace")
        print("--- COM1 ---\n" + bytes(received).decode("ascii", "replace"))
        problems = [failure] if failure else []
        if not failure:
            if args.keep:
                shutil.copy(recording, args.keep)
            problems = check(*read_recording(recording), args)
        for problem in problems:
            print("FAIL: " + problem)
        if problems and errors.strip():
            print("--- QEMU ---\n" + errors)
        return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
