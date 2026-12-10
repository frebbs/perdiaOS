# Sound: the PC speaker, the Sound Blaster 16 and its FM chip

perdiaOS makes sound three ways, each through the kernel and each wrapped for programs by **libsnd**:

| What | Hardware | A program reaches it through | Plays |
|---|---|---|---|
| Tones | the PC speaker: the 8254's counter 2 and port 61h (every PC) | ioctl on a terminal: `KIOCSOUND`, `KDMKTONE` | one square wave at a time |
| Sampled sound | a Sound Blaster 16 (220h, IRQ 5, DMA 1 and 5) | `/dev/dsp` (write samples; ioctls for rate and kind), `/dev/mixer` | 8-bit mono PCM to 22050 Hz as a Sound Blaster 2.0; 16-bit, stereo and 44100 Hz as a 16 |
| FM music | the OPL2/OPL3 chip at 388h (on the Sound Blaster, or an AdLib card) | `/dev/dmfm0` (write register and value pairs) | nine voices of two operators |

A machine without the card still has the speaker: every open of `/dev/dsp`, `/dev/mixer` or `/dev/dmfm0` there fails with
ENODEV ("No such device"), tunes fall back to the speaker, and sampled sound cannot be played.

Files: `kernel/drivers/speaker.inc` (the speaker), `kernel/drivers/sb16.inc` (the card's DSP, DMA, mixer and
the FM chip's ports), `kernel/fs/snd.inc` (the three devices), `kernel/syscall/snd_format.inc` (the requests and
layouts, shared with programs), `user/libsnd/` (the library), `user/bin/beep.asm`, `play.asm`, `mixer.asm` (the
programs), `tools/mksound.py` (the sampled sounds, worked out from formulas), `tests/sound_test.py` (the tests).
docs/HARDWARE.md has the registers.

## The speaker
The timer's counter 2, in mode 3, divides its 1 193 182 Hz clock by a 16-bit divisor into a square wave; bits 0 and 1
of port 61h gate the counter and connect it to the loudspeaker. `speaker_tone` (divisor, ticks) starts a tone and
`speaker_tick`, one of the timer's tick hooks, ends it: the kernel never waits for a tone, and a program that asked for
one may have ended. A tone's length is counted in ticks of 10 ms, rounded up.

Decided 2026-12-07: **programs ask through ioctl on a terminal, with Linux's console requests**, not through a device
of perdiaOS's own (BSD's /dev/speaker interprets a string of notes in the kernel, which the kernel's 64 KB has no
room for):

| Request | Registers | Does |
|---|---|---|
| `KIOCSOUND` (4B2Fh) | DX = the divisor, 0 for silence | a tone until the next request |
| `KDMKTONE` (4B30h) | DX = the divisor, SI = the length in ms | a tone that ends by itself; the call returns at once |

Linux packs KDMKTONE's divisor and milliseconds into one 32-bit argument; perdiaOS's registers are 16 bits, so they
come in DX and SI. Decided 2026-12-07: the requests are taken on **any** terminal's descriptor (the console or a
window's pseudo-terminal), because the machine has one speaker and every terminal is at that machine; Linux takes them
only on the console.

KIOCSOUND's tone lasts until the next request, also after the program that asked has ended, as on Linux; libsnd
uses KDMKTONE only, so a program that is killed leaves at most the end of one tone.

**The bell.** The character BEL (7, Ctrl+G, "\a") written to any terminal sounds 750 Hz for 120 ms (Linux's
console bell) and is drawn nowhere; on tty1 it is also sent to COM1, and it is not passed to a pseudo-terminal's
master (`console_putc`, kernel/console.inc).

**The start-up chime.** The first shell (pid 1) runs the lines of `/etc/rc` before its first prompt
(`user/sh/rc.inc`: one command a line, "#" for comments). The file as shipped holds the line
`#play /usr/share/sounds/startup.tune`: commented out, so the system starts silent; take the "#" off to hear the
chime at every start. Decided 2026-12-07: the setting is a line of /etc/rc, as on a UNIX, not a flag in the kernel
or in the CMOS: the kernel plays nothing by itself, and the same file can start anything else.

## Sampled sound: /dev/dsp
`write` gives the card samples; the kernel plays them and the call returns once they are queued, not once they have
been heard. A descriptor starts at 8000 Hz, 8-bit unsigned, one channel (as Linux's /dev/dsp does).

| Request (OSS's, low 16 bits) | Argument | Does |
|---|---|---|
| `SNDCTL_DSP_SPEED` (5002h) | DX = the address of an int: the rate | sets the rate (4000-22050 Hz; to 44100 on a Sound Blaster 16) and writes back the rate the card will use |
| `SNDCTL_DSP_SETFMT` (5005h) | an int: 8 (`AFMT_U8`) or 16 (`AFMT_S16_LE`) | 8-bit unsigned samples, or 16-bit signed ones (a Sound Blaster 16 only) |
| `SNDCTL_DSP_CHANNELS` (5006h) | an int: 1 or 2 | mono, or stereo: left sample, then right (a Sound Blaster 16 only) |
| `SNDCTL_DSP_SYNC` (5001h) | none | starts what is queued and sleeps until all of it has been played |
| `SNDCTL_DSP_RESET` (5000h) | none | stops at once and drops what is queued |
| `SNDCTL_DSP_VERSION` (50F0h, perdiaOS's own) | none | returns the DSP's version, major * 256 + minor |

Each of the first three waits, like SYNC, for what was already written: it is played as it was written. One process
at a time has the device open: another's open gives EBUSY, also while the last owner's sound is still being played
out. `close` does not wait: what is queued plays on. A process ended by a signal (Ctrl+C, kill) is silenced at once.
There is no recording.

### How the driver plays
Playback must not hold the system, so nothing waits and nothing is copied at interrupt time:

- A **ring** of 4096 bytes (four blocks of 1024) in the kernel's tables (KTAB_SEG, so it costs none of the kernel's
  64 KB and never crosses a 64 KB page) is given to the 8237 DMA controller in **auto-initialise** mode: when the
  controller reaches the ring's end it starts again at its start. The DSP is told to play **auto-initialised blocks**
  of 1024 bytes: it raises IRQ 5 after each block and plays on without a gap.
- **Writers** copy samples into the ring at its head (256 bytes at most with interrupts off) and **sleep** on a
  channel (CHAN_SND) when the ring is full; the interrupt wakes them. Playing starts by itself once two blocks are
  queued, or at SYNC or close with less.
- **The interrupt** counts one block less queued. When the block that has just started is the last one queued, it
  tells the DSP "stop after this block" (command DAh; D9h for 16-bit); if more samples have come by the time that
  block ends, it starts the DSP again (the DMA channel has kept its place: nothing is lost and there is no gap to
  hear), and if not, playing is over. A last block that is not full is filled up with silence.
- So a writer that is late costs a moment of silence, and old sound is never played twice.

8-bit mono sound up to 22050 Hz is played with the **Sound Blaster 2.0's** commands (time constant 40h, block size 48h,
1Ch) through DMA channel 1, on any card from DSP 2.00 up. Anything else needs a **Sound Blaster 16** (DSP 4.xx) and is
played with its own commands (the rate itself, 41h; B6h or C6h with a mode byte), 16-bit samples through the second
DMA controller's channel 5.

At 8000 Hz a block lasts 128 ms and the ring 512 ms; at 22050 Hz 46 ms and 186 ms; at 44100 Hz 16-bit stereo
(176 KB a second) a block lasts 6 ms: a 286 keeps up with the copying, but its floppy does not with the reading.

## The mixer: /dev/mixer
A file of six bytes, the card's volumes, each 0 (silent) to 255 (full); the card keeps the top five bits (32 steps):

| Byte | Volume |
|---|---|
| 0, 1 | master, left and right |
| 2, 3 | sampled sound (/dev/dsp), left and right |
| 4, 5 | FM music, left and right |

Read it to know the volumes, write it to set them (from the file's position, as /dev/nvram). Decided 2026-12-07: a
file of bytes, not OSS's mixer ioctls: OSS tells a read from a write by the top 16 bits of the request, which
perdiaOS's 16-bit ioctl does not carry. **Reading the volume is cheap**: a status bar that shows it opens /dev/mixer,
reads two bytes (the master's left and right; two port writes and two port reads in the kernel, no waiting) and
closes it; `value * 100 / 255` is the percent (libsnd's `mixer_get` works from the card's 32 steps). The open
fails with ENODEV on a machine without a Sound Blaster 16, which is how a bar knows to show no volume. The device
needs DSP 4.xx: older cards' mixers have other registers.

## FM music: /dev/dmfm0
The Yamaha OPL2 (the AdLib's chip; the Sound Blaster 16's OPL3 answers the same way) makes notes from sine waves
that bend each other's pitch ("frequency modulation"): nine channels, two operators each, set through about 240
registers at ports 388h (the register's number) and 389h (its value). A program at ring 3 cannot use ports (IOPL 0,
and the 286 has no per-port permissions), so the kernel gives the chip's registers as a device:

- `write`: pairs of bytes, a register and its value; the kernel writes each with the waits the chip needs;
- `read`: one byte, the chip's status;
- `close`: every channel's key is released, so a program that ends (or is killed) leaves no note sounding.

Decided 2026-12-07: **the notes, the instruments and the tunes are in libsnd, not in the kernel**: the kernel's side
of FM is under a hundred bytes. The chip is looked for once, at start, by its timers (as programs of its day did);
without it the open gives ENODEV. The name is OSS's for its "direct FM" device.

## libsnd
Decided 2026-12-07: libsnd is a **static** library, files a program includes (as user/libapp), not a shared
/lib/libsnd.so: the loader had four library entries and they were spoken for (eight since 2026-12-10, TD-131 paid:
it could become one). A program includes
the files it needs after `user/libc/crt0_shared.inc` and imports from libc what they call (each file's header says
what).

| File | Routines |
|---|---|
| `user/libsnd/snd.inc` | `snd_tone` (Hz, ms), `snd_note` (a MIDI note number, ms), `snd_wait` (ms), `snd_beep` (a tone, waited for), `snd_system` (the system sounds: `SND_BEEP`, `SND_ERROR`, `SND_NOTIFY`); all on the speaker |
| `user/libsnd/fm.inc` | `fm_open`, `fm_close`, `fm_reg`, `fm_program` (a channel's instrument: piano, organ, flute, bell, lead), `fm_note_on`, `fm_note_off` |
| `user/libsnd/pcm.inc` | `pcm_open`, `pcm_format`, `pcm_rate`, `pcm_write`, `pcm_close` (which waits for the end), `pcm_play_wav` (a .wav file; 16-bit and stereo are converted to 8-bit mono, in place, on a card that does not play them: the high byte of each sample, the channels averaged; the rate is not changed), `mixer_get`, `mixer_set` (volumes in percent) |
| `user/libsnd/system.inc` | `snd_system_sample`: a system sound as a sampled sound on the card (`/usr/share/sounds/system/beep.wav`, `error.wav`, `notify.wav`, 8000 Hz, made by tools/mksound.py), else `snd_system`'s tones on the speaker; /etc/sound.conf's line `system tones` asks for the tones always (`system samples`, the default) |
| `user/libsnd/tune.inc` | `tune_play`: a tune from its text, on the FM chip or the speaker |

**The system sounds** (decided 2026-12-10): `beep error`, `beep notify` and `beep beep` play the recordings on the card when the machine has one and the file is there, and the speaker's tones when not (no card, a card busy, no file) or when /etc/sound.conf says `system tones`. The terminal's bell is the kernel's speaker tone and is not changed by this (a setting for it needs kernel code: TD-195).

**The speaker is the fallback**: `tune_play` opens the FM chip and, when there is none, plays the same tune on the
speaker (a chord as its first note). Sampled sound has no fallback on the speaker: playing samples on it takes the whole
CPU, and is not done.

## Tunes
A tune is a text file of words separated by spaces or new lines; "#" starts a comment that runs to the line's end.

| Word | Means |
|---|---|
| `c4/4` | a note: its letter (a-g), "#" (sharp) or "b" (flat) if any, its octave (c4 is middle C), "/" and its length as a fraction of a whole note; `c` alone takes the octave and length set |
| `g4/4.` | a "." at the end: half as long again |
| `c4+e4+g4/2` | a chord: up to three notes joined by "+" (the speaker plays the first) |
| `r/8` | a rest |
| `tempo=120` | quarter notes a minute (30-600; 120 at the start) |
| `octave=4`, `length=4` | the octave (0-8) and length (1-64) of notes written without them |
| `voice=piano` | the FM instrument: piano, organ, flute, bell or lead |

Each note sounds for seven eighths of its time. A file is at most 4096 bytes.
`/usr/share/sounds/startup.tune` (the chime) and `perdia.tune` are original tunes written for perdiaOS;
`ding.wav` is worked out from a formula by `tools/mksound.py` when the disk is built (no recording, and no
binary in the repository). The system floppy holds the chime and the system sounds (`/usr/share/sounds/system`); `perdia.tune`
and `ding.wav` are on the applications disk (`/apps/share/sounds`, docs/DISK.md), and the sounds only the tests play
(`/usr/share/sounds/tests`, chirp.wav, wide.wav, pair.wav, fast.wav, odd.wav) on the test images (`disk-tests/`).

## The programs
| Program | Does |
|---|---|
| `beep [HZ [MS]]` | a tone on the speaker (750 Hz, 200 ms); `beep error`, `beep notify`: a system sound |
| `play [-s | -n] FILE...` | plays tunes (on the FM chip, else the speaker; `-s`: the speaker) and .wav files (PCM, 8 or 16 bits, mono or stereo); `-n` only checks tunes. A .wav of up to 32 KB is read whole before it plays, so the floppy's speed makes no gaps |
| `mixer [master|pcm|fm PERCENT]` | shows the card's DSP version and volumes, or sets one |
| `dsptest [kill]` | a test program: the driver's harder paths (tests/sound_test.py listens) |

## Machines
- **QEMU** (tests): `-audiodev wav,id=snd,path=FILE -machine pcspk-audiodev=snd -device sb16,audiodev=snd -device adlib,audiodev=snd`.
  QEMU's Sound Blaster 16 has no FM chip of its own: the AdLib card gives the OPL2 at 388h. The `wav` audiodev
  writes what is played to a file and uses no sound hardware: **the tests never use the host's loudspeakers**.
  `tools/run-qemu.sh` gives the same three devices a real host driver (PipeWire, PulseAudio, ALSA or SDL, the first
  this QEMU has; `PERDIA_AUDIO` names one), for people to listen. QEMU's card keeps the mixer's bytes but does
  not turn its volume by them.
- **86Box** (the PS/2 Model 30-286): `machines/ibmps2_m30_286/86box.cfg` fits a Sound Blaster 16 with its OPL3:
  `[Sound] sndcard = sb16` and `[Sound Blaster 16 #1]` with base 0220, irq 5, dma 1, dma16 5, opl 1 (86Box's
  defaults for the card, written out). The PC speaker is always fitted. The keys were taken from 86Box's source
  (src/sound/sound.c, snd_sb.c, config.c); the card has not yet been heard in 86Box (TECH_DEBT.md, TD-190).

## Tests
`tests/sound_test.py` boots QEMU with the three devices recording into a .wav file, types commands, stops QEMU
and listens: the frequencies of the speaker's tones (from the wave's zero crossings), the notes of an FM tune (by
autocorrelation), the samples of a .wav played through the DSP against the same sound worked out again, the left and
right channels, the seconds of sound. `--no-card` is a machine with the speaker only; `--slow` runs at about a
286's speed; `--old-card` is a Sound Blaster of DSP 2.00 (QEMU's `sb16,version=0x0200`: 8-bit mono only, so
`play` converts 16-bit and stereo files); `--patch` changes bytes in a copy of the image (the start-up chime's "#",
/etc/sound.conf's `system samples`). The tests are the
`sound.*` ones of the short check.

## What it costs
The kernel's segment: 1 770 bytes (measured 2026-12-07: the speaker 140 bytes; the card's DSP, DMA and mixer 550; the
FM chip's ports and detection 120; the three devices 750; the device table, the VFS's and ioctl's hooks and the
variables 200). The ring's 4 KB are in the kernel's tables.

## Not done
Recording; several programs playing at once (the kernel neither mixes nor queues: the second gets EBUSY); MIDI
(the MPU-401) and MIDI files; the OPL3's extra voices and stereo; sampled sound on the speaker; a volume control
that works without the card; the card at other addresses than 220h, IRQ 5, DMA 1 and 5. TECH_DEBT.md, TD-190 to
TD-196.
