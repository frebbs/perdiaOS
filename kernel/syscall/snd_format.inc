; kernel/syscall/snd_format.inc: the sound devices' requests and layouts, shared by the kernel and by programs.
;
; Job: name what a program says to the sound devices (docs/SOUND.md), as kernel/syscall/win_format.inc does for the
; window device. Programs reach them through libsnd (user/libsnd/); the kernel's side is kernel/fs/snd.inc.
;   - THE SPEAKER, through ioctl on any terminal's descriptor, with Linux's console requests:
;       KIOCSOUND  start a tone that lasts until the next request: DX = the timer's divisor (the tone is
;                  1 193 182 / divisor Hz), or 0 for silence;
;       KDMKTONE   a tone that ends by itself: DX = the divisor, SI = its length in milliseconds (0: silence now).
;                  Linux packs both in one 32-bit argument (the divisor low, the milliseconds high); a 16-bit
;                  register cannot hold it, so perdiaOS takes its two halves in DX and SI.
;   - /dev/dsp, sampled sound (8-bit unsigned mono PCM, 8000 Hz until told otherwise), with OSS's requests (their
;     low 16 bits: perdiaOS's ioctl takes a 16-bit request). An argument is the address of an int (4 bytes):
;       SNDCTL_DSP_RESET   stop at once and forget what was written and not yet played;
;       SNDCTL_DSP_SYNC    start what is written and wait until all of it has been played;
;       SNDCTL_DSP_SPEED   set the sample rate: the int holds the rate wanted, from DSP_RATE_MIN to DSP_RATE_MAX
;                          (to DSP_RATE_MAX16 on a Sound Blaster 16); the rate the card will really use is written
;                          back there;
;       SNDCTL_DSP_SETFMT  the samples' kind: AFMT_U8 (a byte each, unsigned: 80h is silence) or AFMT_S16_LE (two
;                          bytes each, low first, signed: 0 is silence; a Sound Blaster 16 only);
;       SNDCTL_DSP_CHANNELS  1 (mono) or 2 (stereo: a left sample, then a right; a Sound Blaster 16 only);
;       SNDCTL_DSP_VERSION perdiaOS's own: returns the card's DSP version, major * 256 + minor (0405h: 4.05).
;   - /dev/mixer: a file of MIXER_BYTES bytes, the card's volumes, each 0 (silent) to 255 (full; the card keeps the
;     top 5 bits): byte MIXER_MASTER_L and the others below. Read it to know them, write it to set them.
;   - /dev/dmfm0, the FM chip: write pairs of bytes (a register of the OPL2, the value to put in it); read one byte,
;     the chip's status.

        section .text

KIOCSOUND           equ 0x4B2F
KDMKTONE            equ 0x4B30
KD_IOCTL_GROUP      equ 0x4B            ; the requests' high byte: Linux's console (keyboard and display) group

SNDCTL_DSP_RESET    equ 0x5000
SNDCTL_DSP_SYNC     equ 0x5001
SNDCTL_DSP_SPEED    equ 0x5002
SNDCTL_DSP_SETFMT   equ 0x5005
SNDCTL_DSP_CHANNELS equ 0x5006
AFMT_U8             equ 8               ; OSS's format numbers
AFMT_S16_LE         equ 16
SNDCTL_DSP_VERSION  equ 0x50F0
DSP_RATE_MIN        equ 4000
DSP_RATE_MAX        equ 22050           ; the Sound Blaster 2.0's top speed for its normal playing commands
DSP_RATE_MAX16      equ 44100           ; the Sound Blaster 16's
DSP_RATE_DEFAULT    equ 8000            ; what /dev/dsp plays at when it is opened, as on Linux

MIXER_MASTER_L      equ 0               ; /dev/mixer's bytes: the master volume, left and right;
MIXER_MASTER_R      equ 1
MIXER_PCM_L         equ 2               ; sampled sound (/dev/dsp);
MIXER_PCM_R         equ 3
MIXER_FM_L          equ 4               ; the FM chip's music
MIXER_FM_R          equ 5
MIXER_BYTES         equ 6

PIT_INPUT_CLOCK     equ 1193182         ; the timer's clock in Hz: a tone's divisor is this over its frequency
