perdiaOS
========

This floppy disk is a perdiaOS boot disk. It is an ordinary FAT12 disk: any
PC of the 1980s or later, and any modern system, can read the files on it.

What is on it
-------------
KERNEL.BIN   the perdiaOS kernel. The boot sector (the disk's first sector)
             finds this file in the root directory, follows its chain of
             clusters through the File Allocation Table, loads it at
             1000:0000 and jumps to it.
README.TXT   this file.
ETC/MOTD     the message the shell shows when it starts.
DEV/         empty: perdiaOS mounts its devices here (/dev/tty).

How the disk is laid out (720 KB, 3.5 inch, double density)
--------------------------------------------------------------
sector 0          the boot sector, with the BIOS Parameter Block
sectors 1 - 3     the File Allocation Table (FAT), first copy
sectors 4 - 6     the FAT, second copy
sectors 7 - 13    the root directory: 112 entries of 32 bytes
sectors 14 - 1439 the data area: clusters 2 to 714, two sectors each

A file's directory entry gives its name, its size and its first cluster.
The FAT gives, for every cluster, the next cluster of the same file, or an
end marker (FF8h to FFFh) for its last one. A FAT12 entry is 12 bits long,
so two entries share three bytes.

This file is longer than one cluster (1024 bytes) on purpose: reading it back
follows a chain of two clusters, which the tests check.

perdiaOS is a small operating system written from nothing, in assembly, to
learn how a PC works. It runs on an IBM PS/2 Model 30-286 with VGA.
