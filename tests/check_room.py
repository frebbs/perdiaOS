#!/usr/bin/env python3
"""tests/check_room.py: the system floppy keeps room for the next feature.

Job: the rule of PLAN.md, "The system disk and the applications disk": at least MIN bytes of build/perdia.img's data
area are free (64 KB by default), so that a new program, a page or a growing kernel does not need a second disk. When
it fails, the next program that is not needed to start and use the system goes to the applications disk
(CMakeLists.txt, PERDIA_APPS_PROGRAMS), and what is only for the tests to the test images.
A host test: it reads the image's FAT (docs/DISK.md), not a running machine.

Usage: check_room.py IMAGE [MIN_BYTES]
"""
import struct
import sys

MIN_FREE = 65536


def free_bytes(image):
    """The bytes in the image's free clusters: the FAT's entries that are 000h, counted over the data area."""
    boot = open(image, "rb").read()
    sector, per_cluster, reserved, fats, root_entries, total, _, per_fat = struct.unpack_from("<HBHBHHBH", boot, 11)
    fat = boot[reserved * sector:(reserved + per_fat) * sector]
    data_sectors = total - reserved - fats * per_fat - root_entries * 32 // sector
    clusters = data_sectors // per_cluster
    free = 0
    for number in range(2, clusters + 2):
        pair = struct.unpack_from("<H", fat, number * 3 // 2)[0]
        entry = pair >> 4 if number & 1 else pair & 0xFFF
        free += entry == 0
    return free * per_cluster * sector


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    minimum = int(sys.argv[2]) if len(sys.argv) > 2 else MIN_FREE
    free = free_bytes(sys.argv[1])
    if free < minimum:
        print(f"check_room: {sys.argv[1]}: {free} bytes free, at least {minimum} wanted: move something to the "
              "applications disk or the test images")
        return 1
    print(f"check_room: {sys.argv[1]}: {free} bytes free (at least {minimum})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
