; kernel/storage/fdc_write.inc: the floppy controller's writes: a run of sectors in one WRITE DATA.
;
; Job: write the sectors the block cache gives back (kernel/storage/bcache_write.inc, through disk_write_run) to a
; floppy drive. It is the other half of kernel/storage/fdc.inc, which has the controller, its registers and its
; commands: a write is a READ DATA turned round, so it shares everything there (fdc_run_setup's cylinder, head and
; sector, the seek, the motor, fdc_tries' resets and tries, fdc_transfer's command and result bytes) and differs in
; three things, which fdc_transfer reads from fdc_writing:
;   - the command is WRITE DATA (45h, C5h with the multi-track bit) instead of READ DATA (46h, C6h);
;   - the 8237 reads memory (its mode's direction bits 10, dma_setup_write) instead of writing it;
;   - the bytes come from the track buffer at fdc_offset: disk_write_run writes a run of up to 36 sectors that may
;     cross from one cylinder to the next, one command a cylinder, each from its own place in the buffer.
; A run is never shortened to its first block as a read is (fdc_read_run): a write must write what it was given.
; A disk with its write-protect tab open makes the controller stop at once with ST1's NW bit (not writable): the
; write gives EROFS, which pfs's mount takes as "mount read-only" (kernel/storage/pfs_ops.inc).
; Decided 2026-12-10 (step 11c): the floppy driver writes, so that pfs is written on a floppy (/dev/fd1) and tested
; in QEMU before the hard disks' drivers (step 11b) write too.

FDC_ST1_NOT_WRITABLE equ 0x02           ; ST1's NW bit: the disk is write-protected

        section .storage

; fdc_write_run: write a run of sectors from the track buffer to a floppy drive: from an LBA to the end of its
; cylinder at most, in one WRITE DATA. The kind of disk must be known (the disk was read before: a mounted one was).
;   in:  SI = the blockdev_t, DX:AX = the LBA, CX = the most sectors to write (1 to DISK_TRACK_SECTORS), BX = where the
;        first is in the track buffer (an offset from disk_track)
;   out: CF clear and CX = the sectors written (from 1 to the CX given: the rest of the cylinder at most); or CF set
;        and AX = EIO, or EROFS (the disk is write-protected)
fdc_write_run:
        push bx
        push ax                         ; (kept, unless an error comes back in it)
        call fdc_run_setup
        jc .eio
        mov [fdc_offset], bx            ; (fdc_transfer's: put back to 0 below, for the reads)
        call fdc_motor_on
        mov ax, [si + blockdev_t.spt]
        call fdc_media_find             ; BX = the kind of disk its geometry says
        jc .idle
        mov byte [fdc_writing], 1
        call fdc_tries
        mov byte [fdc_writing], 0       ; (MOV keeps CF)
.idle:  call fdc_motor_idle             ; (keeps CF)
        mov word [fdc_offset], 0
        jc .failed
        mov cl, [fdc_count]
        xor ch, ch
        pop ax
        clc
        jmp .done
.failed:
        test byte [fdc_result + 1], FDC_ST1_NOT_WRITABLE
        jz .eio
        add sp, 2                       ; the caller's AX: the error comes back instead
        mov ax, EROFS
        stc
        jmp .done
.eio:   add sp, 2
        mov ax, EIO
        stc
.done:  pop bx
        ret
