#!/usr/bin/env python3
"""tests/chain_test.py: the boot sector must follow KERNEL.BIN's cluster chain, and stop on a chain that is broken.

Job, case "chain" (the default): build a second image whose KERNEL.BIN is three clusters long with its clusters
stored backwards (the chain runs 4 -> 3 -> 2), check it with mtools, and boot it in QEMU. The file is a far jump,
zeros, and the real kernel at byte 2048, in the THIRD cluster of the chain: the jump goes to segment 1080h (1000h +
2048 / 16), so the kernel runs at offset 0 of its own segment as it expects. A boot sector that reads only the first
cluster, or reads clusters in disk order instead of following the FAT, jumps into zeros and never prints its message.

The other cases damage the FAT of an image with a one-cluster KERNEL.BIN (cluster 2), and the boot sector must stop
with its message (--expect gives it) instead of loading on (boot/boot.asm, the checks in its loop):
  loop       cluster 2's entry points at cluster 2: a chain with no end, every cluster in it valid. Only the ceiling
             on the kernel's size stops it (ES reaching KERNEL_END_SEG); without it ES climbs into the video memory
             and the ROMs and wraps round to the interrupt table
  zero       cluster 2's entry is 0 (a free cluster): cluster 0 is not a cluster, and its sectors would be computed
             from (0 - 2), before the data area
  past_end   cluster 2's entry is FF7h (a bad cluster), far past the volume's last cluster

Usage: chain_test.py --qemu qemu-system-i386 --boot build/boot.bin --kernel build/kernel.bin --expect TEXT [...]
       [--case chain|loop|zero|past_end]
"""

import argparse
import os
import pathlib
import subprocess
import sys
import tempfile

HERE = pathlib.Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "tools"))
import mkimage  # noqa: E402  (tools/ is not a package; its folder is put on the path above)

# What each damaged case writes into the FAT entry of KERNEL.BIN's only cluster, cluster 2.
BROKEN_NEXT = {"loop": 2, "zero": 0, "past_end": 0xFF7}


def chain_image(boot, kernel):
    """The image of case "chain", and the file it holds as KERNEL.BIN."""
    offset = 2048                                       # two clusters of 1 KB before the kernel
    far_jump = bytes((0xEA, 0x00, 0x00)) + (0x1000 + offset // 16).to_bytes(2, "little")  # jmp 1080:0000
    padded = far_jump + bytes(offset - len(far_jump)) + kernel
    return mkimage.build(boot, [("KERNEL.BIN", padded)], reverse_clusters=True), padded


def broken_image(boot, case):
    """An image whose KERNEL.BIN is one cluster, cluster 2, followed in the FAT (both copies) by BROKEN_NEXT[case]."""
    image = bytearray(mkimage.build(boot, [("KERNEL.BIN", bytes(1024))]))
    bpb = mkimage.read_bpb(boot)
    fat_bytes = bpb["sectors_per_fat"] * mkimage.SECTOR
    for copy in range(bpb["fat_count"]):
        start = bpb["reserved_sectors"] * mkimage.SECTOR + copy * fat_bytes
        fat = image[start:start + fat_bytes]
        mkimage.set_fat12(fat, 2, BROKEN_NEXT[case])
        image[start:start + fat_bytes] = fat
    return bytes(image)


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--qemu", required=True)
    parser.add_argument("--boot", required=True)
    parser.add_argument("--kernel", required=True)
    parser.add_argument("--expect", action="append", required=True)
    parser.add_argument("--case", choices=["chain"] + sorted(BROKEN_NEXT), default="chain")
    args = parser.parse_args()

    boot = pathlib.Path(args.boot).read_bytes()
    with tempfile.TemporaryDirectory() as tmp:
        img = os.path.join(tmp, "chain.img")
        boot_it = [sys.executable, str(HERE / "boot_test.py"), "--qemu", args.qemu, "--image", img]
        boot_it += [x for e in args.expect for x in ("--expect", e)]
        if args.case == "chain":
            image, padded = chain_image(boot, pathlib.Path(args.kernel).read_bytes())
            kern = os.path.join(tmp, "kernel.bin")
            pathlib.Path(kern).write_bytes(padded)
            checks = [[sys.executable, str(HERE / "image_test.py"), "--image", img, "--label", "PERDIAOS",
                       "--file", f"KERNEL.BIN={kern}"], boot_it]
        else:
            image = broken_image(boot, args.case)
            checks = [boot_it]
        pathlib.Path(img).write_bytes(image)
        for command in checks:
            if subprocess.run(command).returncode != 0:
                return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
