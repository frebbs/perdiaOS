; kernel/storage/storage.inc: the storage segment: a code segment of the kernel's own for its disks and file systems.
;
; Job: hold the kernel's block devices and disk file systems outside the kernel's 64 KB (docs/STORAGE.md;
; docs/CONVENTIONS.md, "The kernel's 64 KB", rule 4). Decided 2026-12-10 (PLAN.md, step 11's plan): the floppy
; driver, the block cache, the FAT reader and pfs are code of a second segment, SEL_STORAGE, reached from the
; kernel by far calls through the ENTRY TABLE below; step 11b's hard disk drivers (XTA, ATA) and 11c's writing of pfs
; go in it too. Its files, each in the section .storage (offsets from 0 in the segment):
;   storage.inc     this file: the section, the entry table, KCALL
;   dma.inc         the 8237's channel 2, for the floppy controller
;   fdc.inc         the floppy controller: a run of sectors (the rest of a cylinder) in one READ DATA
;   fdc_write.inc   ... and in one WRITE DATA (step 11c)
;   disk.inc        the block devices: a run read or written by the drive's driver, the track buffer, one sector, the
;                   probe; every write updates the cache's copies of what it wrote
;   hd.inc          the hard disk: its controller, geometry, runs and partitions (/dev/hda)
;   xta.inc         the PS/2's XTA hard disk controller (DMA channel 3, IRQ 14)
;   ata.inc         an AT's ATA (IDE) controller, polled: QEMU's -hda
;   bcache.inc      the block cache in extended memory: 1 KB buffers, a hash, least recently used replacement
;   bcache_list.inc the cache's lists: the hash chains and the use order
;   bcache_write.inc  dirty buffers, written back in runs (step 11c)
;   fat.inc, fat_names.inc    FAT12 with long names, read through the cache
;   pfs.inc, pfs_cache.inc    pfs, read through the cache, and its inode cache
;   pfs_file.inc, pfs_alloc.inc, pfs_dir.inc, pfs_ops.inc, pfs_rename.inc, pfs_volume.inc
;                   pfs written (step 11c): a file's blocks, the bitmaps, directories, the calls, rename, the mount
;                   rules and sync
; The kernel's side (the segment's placing at start, the floppy's interrupt and tick, the gates back into the kernel)
; is kernel/storage/gate.inc, assembled into the kernel's segment.
;
; ONE ASSEMBLY, TWO SEGMENTS. Decided 2026-12-10: the segment is assembled with the kernel, from kernel/kernel.asm,
; as a section of its own (vstart=0) placed in KERNEL.BIN after the kernel's bytes, not as a file of its own: the
; boot sector already loads all of KERNEL.BIN, nothing has to find a second file before the FAT reader is there to
; find it, and the two sides share every constant, structure and variable by name. The cost is that NASM would let a
; near call cross from one segment into the other; tests/check_asm.py refuses one. The segment's code works on the
; kernel's data (DS = ES = SEL_KDATA on every entry, as docs/CONVENTIONS.md has it), so its variables stay in the
; kernel's .data and .bss (a few hundred bytes) and its large memory is elsewhere: the block cache in a block of its
; own, the track buffer in the kernel's tables. What the segment itself holds is code and constant tables, which its
; code reads with a CS: prefix (CS is SEL_STORAGE, a readable code segment).
;
; THE ENTRY TABLE. Each entry is "call routine" then RETF (4 bytes), made by STORAGE_ENTRY; the kernel calls an
; entry with "STORAGE routine" (kernel/storage/gate.inc). The routine is an ordinary near routine of the segment, with
; the comment block that gives its registers. The entries are the segment's whole interface: nothing else in it is
; called from outside. 11b put the hard disks behind disk_read_run, disk_write_run and disk_probe and added
; disk_write_sector and hd_partition (/dev/hda and its partitions); 11c added pfs's writing calls (pfs_make to
; pfs_sync, below).
;
; KCALL name: the segment calls a kernel routine through its gate (kgate_name, gate.inc). The macros of both ways
; are kernel/storage/calls.inc.

        section .storage
storage_start:                          ; offset 0: the entry table first
        STORAGE_ENTRY disk_init         ; the floppy controller and the block cache (storage_init)
        STORAGE_ENTRY disk_read_sector  ; one sector, through the cache (/dev/fd0, /dev/fd1)
        STORAGE_ENTRY disk_probe        ; a floppy's geometry, from the rate it reads at
        STORAGE_ENTRY disk_write_sector ; one sector written, and the cache's copies of it (/dev/hda)
        STORAGE_ENTRY hd_partition      ; where /dev/hda's partitions are (the MBR)
        STORAGE_ENTRY fdc_media_name    ; the kind of disk a drive read (the banner)
        STORAGE_ENTRY bcache_stat       ; the cache's counts (/dev/blkstat)
        STORAGE_ENTRY bcache_flush      ; write every dirty buffer of a drive
        STORAGE_ENTRY fat_mount
        STORAGE_ENTRY fat_lookup
        STORAGE_ENTRY fat_read_chunk    ; a file's bytes at a position, in the cache (read)
        STORAGE_ENTRY fat_dir_scan
        STORAGE_ENTRY fat_unix_time
        STORAGE_ENTRY pfs_volume_of
        STORAGE_ENTRY pfs_mount
        STORAGE_ENTRY pfs_unmount
        STORAGE_ENTRY pfs_node
        STORAGE_ENTRY pfs_node_inode
        STORAGE_ENTRY pfs_lookup
        STORAGE_ENTRY pfs_read_chunk
        STORAGE_ENTRY pfs_dir_entry
        STORAGE_ENTRY pfs_link_target
        STORAGE_ENTRY pfs_make          ; step 11c: pfs written (kernel/fs/vfs_pfs.inc)
        STORAGE_ENTRY pfs_remove
        STORAGE_ENTRY pfs_link
        STORAGE_ENTRY pfs_rename
        STORAGE_ENTRY pfs_write_chunk
        STORAGE_ENTRY pfs_write_end
        STORAGE_ENTRY pfs_truncate
        STORAGE_ENTRY pfs_set_mode
        STORAGE_ENTRY pfs_set_times
        STORAGE_ENTRY pfs_release
        STORAGE_ENTRY pfs_sync

%include "kernel/storage/dma.inc"
%include "kernel/storage/fdc.inc"
%include "kernel/storage/fdc_write.inc"
%include "kernel/storage/disk.inc"
%include "kernel/storage/hd.inc"
%include "kernel/storage/xta.inc"
%include "kernel/storage/ata.inc"
%include "kernel/storage/bcache.inc"
%include "kernel/storage/bcache_list.inc"
%include "kernel/storage/bcache_write.inc"
%include "kernel/storage/fat.inc"
%include "kernel/storage/fat_names.inc"
%include "kernel/storage/pfs.inc"
%include "kernel/storage/pfs_cache.inc"
%include "kernel/storage/pfs_file.inc"
%include "kernel/storage/pfs_alloc.inc"
%include "kernel/storage/pfs_dir.inc"
%include "kernel/storage/pfs_ops.inc"
%include "kernel/storage/pfs_rename.inc"
%include "kernel/storage/pfs_volume.inc"
