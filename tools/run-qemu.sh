#!/usr/bin/env bash
# tools/run-qemu.sh: boot the perdiaOS image in QEMU, in a window, with COM1 on this terminal.
#
# Usage: tools/run-qemu.sh [--gdb] [--link] [--net] [more qemu options]
#   --gdb   start halted and wait for gdb on localhost:1234:
#             gdb -ex 'target remote :1234' -ex 'set architecture i8086' -ex 'break *0x7c00' -ex continue
#   --link  COM1 on a Unix socket, build/link.sock, instead of this terminal: the serial link's end for
#           tools/perdia-link.py (run, put, get, shell; docs/LINK.md), which finds the socket there by itself
#   --net   an NE2000 network card (300h, IRQ 9) on QEMU's user-mode network (docs/NETWORK.md): in the guest, "netd"
#           gets 10.0.2.15 by DHCP; 10.0.2.2 is the gateway and this host's loopback, 10.0.2.3 a name server
# The image is build/perdia.img (PERDIA_IMAGE overrides it). The guest's writes are thrown away (snapshot=on).
# Drive B: holds the applications disk, build/perdia_apps.img (docs/DISK.md; PERDIA_APPS names another image, "none" leaves
# drive B: empty: /etc/rc then mounts nothing on /apps).
# Sound (docs/SOUND.md): the PC speaker, a Sound Blaster 16 (220h, IRQ 5, DMA 1) and an AdLib card (388h: QEMU's
# Sound Blaster has no FM chip of its own) play through the first of QEMU's host sound drivers that this QEMU was
# built with (PipeWire, PulseAudio, ALSA, SDL); with none of them the machine is silent. PERDIA_AUDIO names a
# driver, or "none" for silence.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
img=${PERDIA_IMAGE:-$root/build/perdia.img}
[[ -f $img ]] || { echo "no image at $img: run cmake --build build first" >&2; exit 1; }
apps=${PERDIA_APPS:-$root/build/perdia_apps.img}
extra=()
if [[ $apps != none ]]; then
    [[ -f $apps ]] || { echo "no applications disk at $apps: run cmake --build build first (PERDIA_APPS=none: no disk)" >&2; exit 1; }
    extra+=(-drive "if=floppy,index=1,format=raw,file=$apps,snapshot=on")
fi
serial=stdio
while [[ ${1:-} == --gdb || ${1:-} == --link || ${1:-} == --net ]]; do
    if [[ $1 == --gdb ]]; then extra+=(-s -S); fi
    if [[ $1 == --net ]]; then extra+=(-netdev user,id=n0 -device ne2k_isa,netdev=n0,iobase=0x300,irq=9); fi
    if [[ $1 == --link ]]; then
        rm -f "$root/build/link.sock"
        serial="unix:$root/build/link.sock,server=on,wait=off"
        echo "COM1 is the serial link: tools/perdia-link.py --port $root/build/link.sock"
    fi
    shift
done

# The host's sound driver: the first that "-audiodev help" lists, of those worth trying.
audio=${PERDIA_AUDIO:-}
if [[ -z $audio ]]; then
    drivers=$(qemu-system-i386 -audiodev help 2>/dev/null || true)
    audio=none
    for driver in pipewire pa alsa sdl; do
        if grep -qx "$driver" <<<"$drivers"; then audio=$driver; break; fi
    done
fi
[[ $audio != none ]] || echo "no host sound driver (this QEMU has none of PipeWire, PulseAudio, ALSA, SDL): silent" >&2
sound=(-audiodev "$audio,id=snd" -machine pcspk-audiodev=snd -device sb16,audiodev=snd -device adlib,audiodev=snd)

# One window: close the window an earlier run of this script left open (its command line names -display gtk; the
# tests run QEMU with -display none and are left alone).
pkill -f -- "qemu-system-i386 -M isapc .*-display gtk" && sleep 1 || true
# -display gtk: a window (the qemu-ui-gtk package). Without it QEMU would quietly start a VNC server instead;
# asking for gtk by name makes a missing package an error.
# The window opens at twice VGA's 720x400 text size, for 4K monitors, on the preferred monitor
# (tools/place-window.sh); zoom-to-fit scales the picture to the window, whatever size it is dragged to.
"$root/tools/place-window.sh" qemu QEMU 1440 860 &
exec qemu-system-i386 -M isapc -cpu 486 -m 1 -no-reboot -display gtk,zoom-to-fit=on \
    -drive "if=floppy,index=0,format=raw,file=$img,snapshot=on" -boot a \
    "${sound[@]}" -serial "$serial" "${extra[@]}" "$@"
