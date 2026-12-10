#!/usr/bin/env python3
"""tools/mksound.py: make the sampled sounds of the floppy, from formulas.

Job: /usr/share/sounds holds small .wav files (docs/SOUND.md). They are not recordings: each is worked out here,
sample by sample, so the repository holds no binary sound and the same sources always give the same bytes. A .wav
file is a RIFF file: "RIFF", the size of what follows, "WAVE"; a "fmt " chunk (16 bytes: format 1 = PCM, channels,
samples a second, bytes a second, bytes a sample frame, bits a sample); a "data" chunk with the samples. 8-bit
samples are unsigned (128 is silence); 16-bit ones are signed.

The sounds:
  ding    a notification: two tones that ring and die away, 0.5 s at 8000 Hz, 8-bit mono
  chirp   a tone that rises from 300 Hz to 1200 Hz in 1 s at 11025 Hz, 8-bit mono: more than the kernel's ring of
          samples holds at once, for the test that a long sound plays whole
  wide    the ding again as 16-bit samples at 11025 Hz, its first quarter second: what a Sound Blaster 16 adds
  pair    two tones at once, 440 Hz on the left and 660 Hz on the right: 8-bit stereo, 0.3 s at 11025 Hz
  fast    a 1000 Hz tone, 0.1 s at 44100 Hz, 8-bit mono: a rate only a Sound Blaster 16 plays
  sys_beep, sys_error, sys_notify
          the system sounds (user/libsnd/system.inc) as samples, 8000 Hz, 8-bit mono: a beep (0.15 s), two low tones
          (0.5 s) and two rising ones (0.3 s), each struck and dying away
  odd     a few 24-bit samples: a file /bin/play must refuse, as no Sound Blaster plays them

Usage: mksound.py NAME OUT.wav
The tests import this file to know what each sound should be when it comes out of the sound card.
"""

import math
import struct
import sys

DING_RATE = 8000
CHIRP_RATE = 11025
CHIRP_FROM, CHIRP_TO = 300.0, 1200.0


def ding():
    """(rate, samples 0-255): 880 Hz then 1320 Hz, each struck and dying away."""
    count = DING_RATE // 2
    samples = []
    for i in range(count):
        t = i / DING_RATE
        first = math.sin(2 * math.pi * 880 * t) * math.exp(-t * 9)
        late = t - 0.12
        second = math.sin(2 * math.pi * 1320 * late) * math.exp(-late * 7) if late >= 0 else 0.0
        fade = min(1.0, (count - i) / 200)          # no click at the end
        samples.append(128 + round(100 * fade * (0.55 * first + 0.45 * second)))
    return DING_RATE, bytes(samples)


SYSTEM_RATE = 8000
SYSTEM_SOUNDS = {                   # name: ((Hz, start s, length s), ...), as snd_system's tones, a little longer
    "sys_beep": ((750, 0.0, 0.15),),
    "sys_error": ((220, 0.0, 0.2), (165, 0.2, 0.3)),
    "sys_notify": ((880, 0.0, 0.12), (1320, 0.12, 0.18)),
}


def system_sound(name):
    """(rate, samples 0-255) of a system sound: each tone struck, then dying away; the last also fades out."""
    tones = SYSTEM_SOUNDS[name]
    count = round(max(start + length for _, start, length in tones) * SYSTEM_RATE)
    samples = []
    for i in range(count):
        t = i / SYSTEM_RATE
        value = 0.0
        for hz, start, length in tones:
            if start <= t < start + length:
                local = t - start
                value += math.sin(2 * math.pi * hz * local) * min(1.0, local * 400, (length - local) * 400)
        samples.append(128 + round(100 * value))
    return SYSTEM_RATE, bytes(samples)


def sys_beep():
    return system_sound("sys_beep")


def sys_error():
    return system_sound("sys_error")


def sys_notify():
    return system_sound("sys_notify")


def chirp_frequency(t):
    """The chirp's frequency t seconds after its start (it lasts one second)."""
    return CHIRP_FROM + (CHIRP_TO - CHIRP_FROM) * t


def chirp():
    """(rate, samples 0-255): a tone rising evenly from CHIRP_FROM to CHIRP_TO Hz in one second."""
    samples = []
    phase = 0.0
    for i in range(CHIRP_RATE):
        phase += 2 * math.pi * chirp_frequency(i / CHIRP_RATE) / CHIRP_RATE
        fade = min(1.0, i / 100, (CHIRP_RATE - i) / 100)
        samples.append(128 + round(100 * fade * math.sin(phase)))
    return CHIRP_RATE, bytes(samples)


def wav(rate, data, bits=8, channels=1):
    """The bytes of a PCM .wav file."""
    frame = bits // 8 * channels
    fmt = struct.pack("<HHIIHH", 1, channels, rate, rate * frame, frame, bits)
    body = b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(data)) + data
    return b"RIFF" + struct.pack("<I", len(body)) + body


def wide():
    """(rate, samples -32768 to 32767): the ding's first quarter second, worked out at CHIRP_RATE in 16 bits."""
    samples = []
    count = CHIRP_RATE // 4
    for i in range(count):
        t = i / CHIRP_RATE
        first = math.sin(2 * math.pi * 880 * t) * math.exp(-t * 9)
        late = t - 0.12
        second = math.sin(2 * math.pi * 1320 * late) * math.exp(-late * 7) if late >= 0 else 0.0
        fade = min(1.0, (count - i) / 200)
        samples.append(round(25000 * fade * (0.55 * first + 0.45 * second)))
    return CHIRP_RATE, samples


PAIR_LEFT, PAIR_RIGHT = 440.0, 660.0


def pair():
    """(rate, bytes): left and right samples in turn, 0-255: PAIR_LEFT Hz on the left, PAIR_RIGHT on the right."""
    data = bytearray()
    count = CHIRP_RATE * 3 // 10
    for i in range(count):
        fade = min(1.0, i / 100, (count - i) / 100)
        for frequency in (PAIR_LEFT, PAIR_RIGHT):
            data.append(128 + round(100 * fade * math.sin(2 * math.pi * frequency * i / CHIRP_RATE)))
    return CHIRP_RATE, bytes(data)


FAST_RATE = 44100


def fast():
    """(rate, samples 0-255): 1000 Hz for a tenth of a second at FAST_RATE."""
    count = FAST_RATE // 10
    return FAST_RATE, bytes(128 + round(100 * min(1.0, i / 100, (count - i) / 100)
                                        * math.sin(2 * math.pi * 1000 * i / FAST_RATE)) for i in range(count))


def odd():
    """A 24-bit file: 32 samples."""
    data = b"".join(struct.pack("<i", round(8000000 * math.sin(i / 5)))[:3] for i in range(32))
    return wav(DING_RATE, data, bits=24)


def build(name):
    """The bytes of the sound NAME's file."""
    if name == "ding":
        return wav(*ding())
    if name == "chirp":
        return wav(*chirp())
    if name == "wide":
        rate, samples = wide()
        return wav(rate, b"".join(struct.pack("<h", s) for s in samples), bits=16)
    if name == "pair":
        rate, data = pair()
        return wav(rate, data, channels=2)
    if name == "fast":
        return wav(*fast())
    if name in SYSTEM_SOUNDS:
        return wav(*system_sound(name))
    if name == "odd":
        return odd()
    sys.exit(f"mksound: no sound called {name!r} (ding, chirp, wide, pair, fast, odd, sys_beep, sys_error, sys_notify)")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__.strip().splitlines()[-2])
    with open(sys.argv[2], "wb") as f:
        f.write(build(sys.argv[1]))


if __name__ == "__main__":
    main()
