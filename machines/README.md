# Machines

perdiaOS is built for the IBM PS/2 Model 30-286 (decided 2026-12-07); the Amstrad PC2086 is kept, unused.

One folder per real machine, each holding the `86box.cfg` that `tools/run-86box.sh <id>` starts. The files name the
machine, its CPU and FPU, its memory and memory cards, its video, its hard disk and its floppy drive. No ROM is kept
here: 86Box reads them from `PERDIA_ROMS`. [docs/HARDWARE.md](../docs/HARDWARE.md) lists every part and where the
system meets it.

| Folder | Machine | CPU, FPU | Memory | Video | Hard disk | Floppy |
|---|---|---|---|---|---|---|
| `pc2086` | Amstrad PC2086 | 8086 10 MHz, 8087 | 640 KB + 2 MB EMS (BocaRAM/XT) | Paradise PVGA1A, 256 KB | 40 MB, WDXT-150 (XTA) | 720 KB 3.5" |
| `ibmps2_m30_286` | IBM PS/2 Model 30-286 | 286 16 MHz, 287XL | 2 MB | IBM VGA, 256 KB | 112 MB, IBM XTA | 1.44 MB 3.5" (A:), and a second one (B:) for the applications disk |

The Model 30-286 also carries a Creative Sound Blaster 16 (base 220h, IRQ 5, DMA 1 and 5, with its FM chip; decided
2026-12-07: `[Sound]` and `[Sound Blaster 16 #1]` in its cfg, docs/SOUND.md); every 86Box machine has the PC speaker.

`tools/run-86box.sh` keeps a working copy of each machine in `build/86box/<id>/`. The hard disk image (`hdd.img`) is
made blank on the first run and then kept: what is installed on it lives there, and goes if `build/` is deleted.
Starting a machine closes that machine's earlier window and puts the new one on the preferred monitor
(`tools/place-window.sh`, from the workstation's own `~/.config/perdia/monitors`; KDE only). Each window opens at twice its size (`scale = 3` in
`[General]`: 86Box's View > Window scale menu counts 0.5x, 1x, 1.5x, 2x, ... from 0), for 4K monitors.
