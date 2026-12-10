#!/usr/bin/env bash
# tools/place-window.sh: put an emulator's window on the preferred monitor, optionally at a given size.
#
# Usage: tools/place-window.sh <window class> <title text> [width height]
#   Waits (a few seconds at most) for the window whose class contains the class given (any case: 86Box's is
#   "net.86box.86Box", QEMU's "qemu-system-i386") and whose title contains the text (a window's process
#   number is not reliable under Wayland), then, through a KWin script, moves it to the
#   first monitor named "prefer" in ~/.config/perdia/monitors (by EDID serial number; never one named "avoid"),
#   centred, and gives it the size asked for (logical pixels). The file is the workstation's own, not the
#   repository's:
#       prefer <serial>
#       avoid <serial>
#   Without the file, or without KDE's KWin (qdbus6), it does nothing. tools/run-86box.sh and tools/run-qemu.sh
#   start it beside the emulator.
set -u
class=${1:?usage: place-window.sh <window class> <title text> [width height]}
title=${2:?usage: place-window.sh <window class> <title text> [width height]}
width=${3:-0}
height=${4:-0}
config=${XDG_CONFIG_HOME:-$HOME/.config}/perdia/monitors
command -v qdbus6 >/dev/null || exit 0
[[ -f $config ]] || exit 0
prefer=$(awk '$1 == "prefer" { printf "%s\"%s\"", sep, $2; sep = "," }' "$config")
avoid=$(awk '$1 == "avoid" { printf "%s\"%s\"", sep, $2; sep = "," }' "$config")
script=$(mktemp --suffix=.js)
trap 'rm -f "$script"' EXIT
cat >"$script" <<JS
const prefer = [$prefer], avoid = [$avoid];
function pick() {
    for (const serial of prefer)
        for (const o of workspace.screens) if (o.serialNumber === serial) return o;
    for (const o of workspace.screens) if (avoid.indexOf(o.serialNumber) < 0) return o;
    return null;
}
for (const w of workspace.windowList()) {
    if (w.resourceClass.toLowerCase().indexOf("$class".toLowerCase()) < 0 || w.caption.indexOf("$title") < 0 ||
        !w.normalWindow) continue;
    const o = pick();
    if (!o) continue;
    workspace.sendClientToScreen(w, o);
    const width = $width > 0 ? $width : w.frameGeometry.width;
    const height = $height > 0 ? $height : w.frameGeometry.height;
    w.frameGeometry = {x: o.geometry.x + (o.geometry.width - width) / 2,
                       y: o.geometry.y + (o.geometry.height - height) / 2, width: width, height: height};
}
JS
# The window appears a moment after the process starts, and QEMU resizes it again when the machine changes video
# mode; place it twenty times over about 15 seconds while it settles (each run is cheap and puts it in the same
# place). A slow start (86Box loading its ROMs while other work runs) once outlasted a shorter wait.
for _ in $(seq 20); do
    sleep 0.75
    name=perdia-place-$$-$RANDOM
    id=$(qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript "$script" "$name" 2>/dev/null) || exit 0
    qdbus6 org.kde.KWin "/Scripting/Script$id" org.kde.kwin.Script.run >/dev/null 2>&1
    qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.unloadScript "$name" >/dev/null 2>&1
done
