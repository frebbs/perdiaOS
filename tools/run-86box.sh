#!/usr/bin/env bash
# tools/run-86box.sh: boot the perdiaOS image on a real machine of the period, in 86Box.
#
# Usage: tools/run-86box.sh [--link] <machine id> [image]   machine ids: the folders in machines/ (pc2086, ibmps2_m30_286)
#   image   the floppy for drive A: (build/perdia.img); "none" leaves drive A: empty, so the machine starts from its
#           hard disk (docs/INSTALL.md)
#   --link  COM1 becomes the serial link (docs/LINK.md): the working copy of the cfg gets 86Box 6.0's "Virtual Console"
#           on COM1 in its "Run custom command" mode, which makes a pseudoterminal and runs a command with its path in
#           $PTY; the command links build/86box-com1 to it, where tools/perdia-link.py looks by default. The keys:
#             [Ports (COM & LPT)]          serial1_device = stdio
#             [Virtual Console (COM) #1]   mode = 3 (run custom command; 1 would only show the path in a message box)
#                                          command = ln -sfn "$PTY" <root>/build/86box-com1
#           COM1 runs at 115200 bits per second (SERIAL_BAUD, kernel/drivers/serial.inc); 86Box takes the speed from
#           the chip, so nothing else is set.
#
# 86Box writes into its VM folder (the CMOS/NVRAM, window positions, the floppy image), so each run gets a working copy
# in build/86box/<id>/: the committed machines/<id>/86box.cfg is copied over the old one every time, and so is the
# image (86Box reads "86box.cfg", all lower case, from -P's folder). A setting changed in 86Box's own dialog lasts only until the next run; copy the cfg back to keep it.
# The ROMs come from PERDIA_ROMS (default: ../PerDia_PC_ROMs, the 86Box ROM set beside this repository).
# The applications disk (docs/DISK.md), build/perdia_apps.img, goes into drive B: of a machine whose cfg has one
# (fdd_02_type; the PS/2's does); PERDIA_APPS names another image, "none" leaves drive B: empty.
set -euo pipefail
link=0
if [[ ${1:-} == --link ]]; then link=1; shift; fi
root=$(cd "$(dirname "$0")/.." && pwd)
id=${1:?usage: tools/run-86box.sh [--link] <machine id> [image]}
img=${2:-$root/build/perdia.img}
roms=${PERDIA_ROMS:-$root/../PerDia_PC_ROMs}
cfg=$root/machines/$id/86box.cfg
[[ -f $cfg ]] || { echo "no machine $id (no $cfg)" >&2; exit 1; }
[[ $img == none || -f $img ]] || { echo "no image at $img: run cmake --build build first" >&2; exit 1; }
[[ -d $roms/machines ]] || { echo "no ROM set at $roms (set PERDIA_ROMS)" >&2; exit 1; }
vm=$root/build/86box/$id

# One window per machine: close this machine's earlier window first (86Box can ignore SIGTERM, so KILL after 2 s).
if pgrep -f -- "-P $vm " >/dev/null; then
    pkill -f -- "-P $vm " || true
    sleep 2
    pkill -9 -f -- "-P $vm " || true
fi
mkdir -p "$vm"
cp "$cfg" "$vm/86box.cfg"
drive_a=()
if [[ $img != none ]]; then
    cp "$img" "$vm/perdia.img"
    drive_a=(-I "a:$vm/perdia.img")
fi
apps=${PERDIA_APPS:-$root/build/perdia_apps.img}
drive_b=()
if [[ $apps != none ]] && grep -q '^fdd_02_type = [^n]' "$cfg"; then
    [[ -f $apps ]] || { echo "no applications disk at $apps: run cmake --build build first (PERDIA_APPS=none: no disk)" >&2; exit 1; }
    cp "$apps" "$vm/perdia_apps.img"
    drive_b=(-I "b:$vm/perdia_apps.img")
fi
if (( link )); then
    if grep -q '^\[Ports (COM & LPT)\]' "$vm/86box.cfg"; then
        echo "$cfg has a [Ports (COM & LPT)] section already: set COM1 there by hand" >&2
        exit 1
    fi
    rm -f "$root/build/86box-com1"
    cat >>"$vm/86box.cfg" <<EOF

[Ports (COM & LPT)]
serial1_device = stdio

[Virtual Console (COM) #1]
mode = 3
command = ln -sfn "\$PTY" "$root/build/86box-com1"
EOF
    echo "COM1 is the serial link: build/86box-com1 (tools/perdia-link.py finds it there)"
fi

# The hard disk: a raw image whose size is cylinders * heads * sectors * 512, from the cfg's
# "hdd_01_parameters = <sectors>, <heads>, <cylinders>, ...". Made blank once and then KEPT: it is the machine's
# disk, and what is installed on it survives between runs (and is lost if build/ is deleted).
params=$(sed -n 's/^hdd_01_parameters *= *//p' "$cfg")
if [[ -n $params && ! -f $vm/hdd.img ]]; then
    IFS=', ' read -r spt hpc cyl _ <<<"$params"
    truncate -s $((cyl * hpc * spt * 512)) "$vm/hdd.img"
    echo "made a blank hard disk: $cyl cylinders, $hpc heads, $spt sectors ($((cyl * hpc * spt / 2048)) MB)"
fi
# On the preferred monitor (tools/place-window.sh): 86Box's window is found by its class and by the machine's id,
# which its title carries ("ibmps2_m30_286 - 86Box 6.0").
"$root/tools/place-window.sh" 86box "$id" &
exec 86Box -R "$roms" -P "$vm" "${drive_a[@]}" "${drive_b[@]}" -N
