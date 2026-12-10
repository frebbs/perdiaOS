; kernel/fs/dev.inc: the device directory, /dev: the devices it holds, the clock's two device files and the process list.
;
; Job: list the devices behind /dev in one table: each has a name, the kind of node it is to the VFS (NODE_TTY ...,
; kernel/fs/vfs.inc), a mode (stat's st_mode: a character device and its permissions) and a device number (major
; and minor, as Linux numbers the same devices). The VFS looks names up here (dev_lookup), lists the table as /dev's
; entries (dev_entry) and stats a device from it (dev_stat); a read or write of the clock's files comes here too.
;   tty    the calling process's controlling terminal (kernel/syscall/sys_tty.inc)
;   tty1-tty8  the terminals: tty1 the console, tty2-tty8 pseudo-terminals (kernel/tty.inc, kernel/fs/pty.inc);
;          each entry carries the terminal's unit (dev_t.unit), which the VFS keeps in the open file
;   rtc    the real-time clock (kernel/drivers/cmos.inc), read-only. Decided 2026-12-07: a read gives the date and
;          time as a line of text, "2026-12-07 10:15:00" and a newline (20 bytes, UTC), so that "cat /dev/rtc"
;          shows it. Linux's /dev/rtc is another thing: a read waits for the clock's interrupt and returns a count,
;          and the time is read with the RTC_RD_TIME ioctl, which perdiaOS does not have.
;   fd0, fd1  the floppy drives A: and B: as block devices (Linux's numbers: major 2, minors 0 and 1), what the mount
;          system call takes as a source (kernel/fs/vfs_mount.inc). Decided 2026-12-07: a drive is named by its device
;          file, as on UNIX, not by its BIOS number. Read, they give the disk's bytes from the position, and lseek
;          moves it (kernel/fs/files.inc); kernel/fs/blk.inc reads them.
;   hda, hda1-hda4  the hard disk and the four partitions of its MBR as block devices (Linux's numbers: major 3,
;          minors 0-4), read and written from the position, with a size (lseek's SEEK_END): kernel/fs/blk.inc.
;   mounts the mounted file systems, read-only, as text, as Linux's /proc/mounts gives them: a line each of the device,
;          the mount point, the type, "ro" or "rw", and two zeros ("/dev/fd0 / vfat ro 0 0"): the boot floppy at "/",
;          the devices at /dev, /tmp, then each pfs volume (kernel/fs/vfs_mount.inc); the shell's "mount" with no
;          arguments shows it. A node of kind NODE_PROCS with the unit DEV_UNIT_MOUNTS; minor 244.
;   nvram  the clock's CMOS memory, as Linux's nvram driver gives it on a PC: the bytes from 0Eh to 7Fh (114
;          bytes; the clock's own registers, 00h-0Dh, are not in it), byte n of the file being CMOS byte 0Eh + n.
;          86Box gives the PS/2 Model 30-286 128 bytes of CMOS, as QEMU gives its PC. A write puts bytes into the
;          CMOS from the file's position, and then the AT's checksum (2Eh-2Fh, over 10h-2Dh) is worked out again,
;          as Linux's driver does, and on IBM's PS/2 its CRC (32h-33h, over 10h-31h) after it (cmos_update_checksum). Decided 2026-12-07: unlike Linux, which refuses a write (EIO) while the checksum
;          is wrong and repairs it only through ioctls (NVRAM_INIT, NVRAM_SETCKS), perdiaOS lets the write through:
;          here writing is the way to repair the memory (/bin/cmos fix).
;   ttyS0  the first serial port, COM1, as raw bytes (kernel/fs/ttys.inc): no line editing, no echo, no CR added;
;          while it is open, the console leaves COM1 alone. One process at a time (EBUSY). The serial link's /bin/rx
;          and /bin/tx move files over it (docs/LINK.md). Linux's number: major 4, minor 64.
;   procs  the process table, read-only: one procinfo_t record (kernel/syscall/calls.inc) per process, after the
;          idle record (pid 0: the ticks the CPU rested), as proc_info fills them (kernel/proc/proc.inc); /bin/ps and
;          /bin/btop read it. Decided 2026-12-07: a device of records
;          rather than Linux's /proc (a file system of text files) or a system call of perdiaOS's own: it needs
;          no new kind of file system, and the calls stay Linux's. Its number is a misc device's (major 10) with a
;          minor from the range Linux leaves for local use (240-254).
;   memmap the memory map, read-only (kernel/proc/mem.inc): one memblock_t record (kernel/syscall/calls.inc) per
;          block, in address order, each with its owner; /bin/memmap prints it. Decided 2026-12-10: a third unit of
;          the process list's kind of node (dev_t.unit 2, after /dev/mounts' 1), so the VFS needs no new kind. Minor 245.
;   blkstat the block cache's counts, read-only: one blkstat_t record (kernel/syscall/calls.inc), as bcache_stat
;          fills it in the storage segment (kernel/storage/bcache.inc; docs/STORAGE.md): hits, misses, reads and
;          sectors read, the buffers; /bin/blkstat prints it. Decided 2026-12-10: unit 3 of the same kind. Minor 246.
;   ptmx   a new pseudo-terminal at each open (kernel/fs/pty.inc): the descriptor is its master, the terminal it
;          gives is one of tty2-tty8 (ioctl TIOCGPTN says which). Linux's number: major 5, minor 2.
;   fb0    the screen for one program, the window server (kernel/fs/fb.inc): the VGA's planes and ports, its keys,
;          and screen 7 in turn with the console. Linux's number: major 29, minor 0. Not in the text-mode kernel.
;   win    a graphical window (kernel/fs/win.inc, docs/WINDOWS.md): each descriptor opened on it may make one window,
;          draw in it and read its events. A misc device of perdiaOS's own, minor 241.
;   dsp, mixer, dmfm0  the sound card (kernel/fs/snd.inc, docs/SOUND.md): sampled sound, the volumes, the FM chip.
;          Opening one on a machine without the card gives ENODEV.
;   eth0   the network card's Ethernet frames, for one program, the network stack (kernel/fs/eth.inc;
;          docs/NETWORK.md). A misc device of perdiaOS's own, minor 242; opening it without a card gives ENODEV.
;   net    a socket: the relay between programs and the network stack, /bin/netd (kernel/fs/net.inc); read before
;          any request, it gives the stack's state as a line of text ("up 10.0.2.15", "down"). Minor 243.
;   mouse  the mouse's movements and buttons, for one program (kernel/fs/mouse.inc; docs/MOUSE.md): the packets of
;          Linux's /dev/input/mice, and its number (major 13, minor 63); opening it without a mouse gives ENODEV.
; Each read builds the device's whole content afresh and gives the part from the file's position: /dev/rtc read in
; pieces could mix two seconds (cat reads it whole). lseek moves the position (kernel/fs/files.inc), so a
; program need not open the file again to go back to its start.

DEV_RTC_LENGTH      equ 20              ; "YYYY-MM-DD HH:MM:SS" and a newline
NVRAM_FIRST         equ 0x0E            ; the first CMOS byte in /dev/nvram
NVRAM_SIZE          equ 0x80 - NVRAM_FIRST  ; to the last of 128 bytes: 114
RTC_RDEV            equ 0x0A87          ; Linux's numbers: the misc devices (major 10), rtc minor 135,
NVRAM_RDEV          equ 0x0A90          ; nvram minor 144
PROCS_RDEV          equ 0x0AF0          ; procs: perdiaOS's own, minor 240
MEMMAP_RDEV         equ 0x0AF5          ; memmap: minor 245
DEV_MEMMAP_UNIT     equ 2               ; the process list's kind of node, unit 2: the memory map
BLKSTAT_RDEV        equ 0x0AF6          ; blkstat: minor 246
DEV_BLKSTAT_UNIT    equ 3               ; unit 3: the block cache's counts
DEV_PROCS_SIZE      equ (PM_LDT_COUNT + 1) * procinfo_t_size    ; the idle record, and one for each process
%if DEV_PROCS_SIZE > NVRAM_SIZE
DEV_BUFFER_SIZE     equ DEV_PROCS_SIZE
%else
DEV_BUFFER_SIZE     equ NVRAM_SIZE
%endif
MOUNTS_RDEV         equ 0x0AF4          ; mounts: perdiaOS's own, minor 244
DEV_UNIT_MOUNTS     equ 1               ; dev_t.unit of /dev/mounts (/dev/procs: 0)
FD_CYLINDERS        equ 80              ; a 3.5" floppy's cylinders (720 KB and 1.44 MB): where /dev/fd0's bytes end
FD0_RDEV            equ 0x0200          ; the floppy drives: block major 2, minor = the drive (fd1: 0201h)
DECIMAL             equ 10
DEV_TTY_NAME_SIZE   equ 5               ; "ttyn" and its zero
DEV_HD_NAME_SIZE    equ 5               ; "hdan" and its zero

; One device of /dev.
struc dev_t
    .name       resw 1
    .kind       resb 1                  ; the kind of node (vfs.inc)
    .unit       resb 1                  ; a terminal's unit (kernel/tty.inc; TTY_CTTY for /dev/tty), else 0
    .mode       resw 1                  ; stat's st_mode
    .rdev       resw 1                  ; the device number: major * 256 + minor
endstruc

        section .rodata
dev_table:
        dw dev_name_tty
        db NODE_TTY, TTY_CTTY
        dw S_IFCHR | 0o666, CTTY_RDEV
%assign dev_unit 0
%rep TTY_MAX
        dw dev_name_ttys + dev_unit * DEV_TTY_NAME_SIZE
        db NODE_TTY, dev_unit
        dw S_IFCHR | 0o666, TTY_RDEV + dev_unit + 1
%assign dev_unit dev_unit + 1
%endrep
        dw dev_name_rtc
        db NODE_RTC, 0
        dw S_IFCHR | 0o444, RTC_RDEV
        dw dev_name_nvram
        db NODE_NVRAM, 0
        dw S_IFCHR | 0o644, NVRAM_RDEV
        dw dev_name_procs
        db NODE_PROCS, 0
        dw S_IFCHR | 0o444, PROCS_RDEV
        dw dev_name_mounts
        db NODE_PROCS, DEV_UNIT_MOUNTS
        dw S_IFCHR | 0o444, MOUNTS_RDEV
        dw dev_name_memmap
        db NODE_PROCS, DEV_MEMMAP_UNIT
        dw S_IFCHR | 0o444, MEMMAP_RDEV
        dw dev_name_blkstat
        db NODE_PROCS, DEV_BLKSTAT_UNIT
        dw S_IFCHR | 0o444, BLKSTAT_RDEV
        dw dev_name_fd0
        db NODE_FD0, 0
        dw S_IFBLK | 0o660, FD0_RDEV
        dw dev_name_fd1
        db NODE_FD1, 0
        dw S_IFBLK | 0o660, FD0_RDEV + 1
        dw dev_name_hda                 ; the hard disk, and its partitions (kernel/fs/blk.inc)
        db NODE_HD, 0
        dw S_IFBLK | 0o660, HD_RDEV
%assign dev_unit 1
%rep HD_PARTITIONS
        dw dev_name_hdas + (dev_unit - 1) * DEV_HD_NAME_SIZE
        db NODE_HD, dev_unit
        dw S_IFBLK | 0o660, HD_RDEV + dev_unit
%assign dev_unit dev_unit + 1
%endrep
        dw dev_name_ttys0
        db NODE_TTYS, 0
        dw S_IFCHR | 0o660, TTYS_RDEV
        dw dev_name_win
        db NODE_WIN, 0
        dw S_IFCHR | 0o666, WIN_RDEV
        dw dev_name_ptmx
        db NODE_PTMX, 0
        dw S_IFCHR | 0o666, PTMX_RDEV
        dw dev_name_eth0                ; the network (kernel/fs/eth.inc, kernel/fs/net.inc)
        db NODE_ETH, 0
        dw S_IFCHR | 0o660, ETH_RDEV
        dw dev_name_net
        db NODE_NET, 0
        dw S_IFCHR | 0o666, NET_RDEV
%ifndef PERDIA_TEXT_CONSOLE
        dw dev_name_fb0
        db NODE_FB, 0
        dw S_IFCHR | 0o660, FB0_RDEV
%endif
        dw dev_name_dsp                 ; sound (kernel/fs/snd.inc)
        db NODE_DSP, 0
        dw S_IFCHR | 0o666, DSP_RDEV
        dw dev_name_mixer
        db NODE_MIXER, 0
        dw S_IFCHR | 0o666, MIXER_RDEV
        dw dev_name_dmfm0
        db NODE_FM, 0
        dw S_IFCHR | 0o666, FM_RDEV
        dw dev_name_mouse               ; the mouse (kernel/fs/mouse.inc)
        db NODE_MOUSE, 0
        dw S_IFCHR | 0o660, MOUSE_RDEV
dev_table_end:
DEV_COUNT           equ (dev_table_end - dev_table) / dev_t_size
dev_name_tty        db "tty", 0
dev_name_ttys:                          ; "tty1" to "tty8", DEV_TTY_NAME_SIZE bytes each
%assign dev_unit 1
%rep TTY_MAX
                    db "tty", '0' + dev_unit, 0
%assign dev_unit dev_unit + 1
%endrep
dev_name_ttys0      db "ttyS0", 0
dev_name_win        db "win", 0
dev_name_ptmx       db "ptmx", 0
dev_name_eth0       db "eth0", 0
dev_name_net        db "net", 0
dev_name_fb0        db "fb0", 0
dev_name_rtc        db "rtc", 0
dev_name_nvram      db "nvram", 0
dev_name_procs      db "procs", 0
dev_name_mounts     db "mounts", 0
dev_name_memmap     db "memmap", 0
dev_name_blkstat    db "blkstat", 0
dev_name_fd0        db "fd0", 0
dev_name_fd1        db "fd1", 0
dev_name_hda        db "hda", 0
dev_name_hdas:                          ; "hda1" to "hda4", DEV_HD_NAME_SIZE bytes each
%assign dev_unit 1
%rep HD_PARTITIONS
                    db "hda", '0' + dev_unit, 0
%assign dev_unit dev_unit + 1
%endrep
dev_name_dsp        db "dsp", 0
dev_name_mixer      db "mixer", 0
dev_name_dmfm0      db "dmfm0", 0
dev_name_mouse      db "mouse", 0
; /dev/rtc's line: for each number, its offset in tm_t (the year is a word, the rest bytes), its digits, and the
; character after it.
dev_rtc_format      db tm_t.year, 4, '-'
                    db tm_t.month, 2, '-'
                    db tm_t.day, 2, ' '
                    db tm_t.hour, 2, ':'
                    db tm_t.minute, 2, ':'
                    db tm_t.second, 2, ASCII_LF
dev_rtc_format_end:

; /dev/mounts' first lines: the boot floppy (its drive's digit is put in at DEV_MOUNTS_DRIVE), the devices, /tmp.
dev_mounts_fixed    db "/dev/fd0 / vfat ro 0 0", ASCII_LF
DEV_MOUNTS_FAT_SIZE equ $ - dev_mounts_fixed    ; the FAT's line: left out when / is the hard disk's (vfs_root_hd)
                    db "devfs /dev devfs rw 0 0", ASCII_LF
                    db "tmpfs /tmp tmpfs rw 0 0", ASCII_LF
DEV_MOUNTS_FIXED_SIZE equ $ - dev_mounts_fixed
DEV_MOUNTS_DRIVE    equ 7               ; "/dev/fd" before it
dev_mounts_pfs      db " pfs r"
dev_mounts_pfs_mode db "o 0 0", ASCII_LF, 0     ; "ro", or "rw" for a volume mounted read-write
DEV_MOUNTS_MODE_BACK equ $ - dev_mounts_pfs_mode - 1    ; the mode's last letter, counted back from the line's end
%if DEV_MOUNTS_FIXED_SIZE + MOUNT_MAX * (BLK_NAME_MAX + MOUNT_PATH_SIZE + 12) > DEV_BUFFER_SIZE
%error "/dev/mounts' text does not fit dev_buffer"
%endif

        section .bss
dev_tm              resb tm_t_size
dev_buffer          resb DEV_BUFFER_SIZE    ; a device's content, on its way to or from a program

        section .text

; dev_lookup: find a device of /dev by its name.
;   in:  SI = the name (zero-terminated)
;   out: CF clear, AL = its kind of node and AH = its unit (a terminal's; else 0); or CF set when /dev has no such
;        device
dev_lookup:
        push bx
        push di
        mov bx, dev_table
.next:  cmp bx, dev_table_end
        jae .none
        mov di, [bx + dev_t.name]
        call str_equal_nocase           ; (not str_match_word: "ttyS0" has a capital)
        jnc .found
        add bx, dev_t_size
        jmp .next
.found: mov ax, [bx + dev_t.kind]       ; AL = the kind, AH = the unit (CF is clear)
        jmp .done
.none:  stc
.done:  pop di
        pop bx
        ret

; dev_entry: /dev's entry of a number, for getdents.
;   in:  AX = the entry's number (0 is the first)
;   out: CF clear, SI = the device's name, AX = its device number and DL = its d_type (DT_CHR or DT_BLK); or CF
;        set past the last entry
dev_entry:
        cmp ax, DEV_COUNT
        jae .end
        push bx
        mov bx, dev_t_size
        mul bx                          ; (DX is an output)
        mov bx, ax
        mov si, [dev_table + bx + dev_t.name]
        mov dl, DT_CHR
        mov ax, [dev_table + bx + dev_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFBLK
        jne .type
        mov dl, DT_BLK
.type:  mov ax, [dev_table + bx + dev_t.rdev]
        pop bx
        clc
        ret
.end:   stc
        ret

; dev_stat: the mode and device number of a device node, for stat.
;   in:  AL = the node's kind, AH = its unit (a terminal's)
;   out: CF clear, AX = its st_mode and DX = its device number; or CF set (AX kept) when it is not a device
dev_stat:
        cmp al, NODE_PIPE               ; a pipe (kernel/fs/pipe.inc): a FIFO, as Linux shows one
        jne .table
        mov ax, S_IFIFO | 0o600
        xor dx, dx
        clc
        ret
.table: push bx
        mov bx, dev_table
.next:  cmp bx, dev_table_end
        jae .none
        cmp al, [bx + dev_t.kind]
        jne .other
        cmp al, NODE_TTY
        je .unit
        cmp al, NODE_PROCS              ; (and /dev/procs, /dev/mounts or /dev/memmap)
        je .unit
        cmp al, NODE_HD                 ; (and /dev/hda's partitions)
        jne .found
.unit:  cmp ah, [bx + dev_t.unit]       ; a terminal, or one of procs' kind: the entry of its unit
        je .found
.other:
        add bx, dev_t_size
        jmp .next
.found: mov ax, [bx + dev_t.mode]
        mov dx, [bx + dev_t.rdev]
        pop bx
        clc
        ret
.none:  pop bx
        stc
        ret

; dev_read: read(fd, buffer, count) on /dev/rtc, /dev/nvram, /dev/procs, /dev/mounts, /dev/memmap or /dev/blkstat: the device's content from the file's
; position.
;   in:  BX = the open file (a file_t), CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes read (0 at the end); or CF set and AX = EIO when the clock cannot be read
dev_read:
        push cx
        cmp byte [bx + file_t.kind], NODE_RTC
        jne .nvram
        call dev_rtc_text               ; CX = the content's length
        jmp .filled
.nvram: cmp byte [bx + file_t.kind], NODE_PROCS
        je .procs
        call dev_nvram_bytes
        jmp .filled
.procs: cmp byte [bx + FILE_TTY_UNIT], DEV_UNIT_MOUNTS
        jne .table
        call dev_mounts_text            ; CX = its length
        jmp .filled
.table: mov di, dev_buffer
        cmp byte [bx + FILE_TTY_UNIT], DEV_MEMMAP_UNIT
        je .memmap
        cmp byte [bx + FILE_TTY_UNIT], DEV_BLKSTAT_UNIT
        je .blkstat
        call proc_info                  ; CX = the records' length (kernel/proc/proc.inc)
        jmp .filled
.memmap:
        call mem_map_copy               ; (kernel/proc/mem.inc)
        clc
        jmp .filled
.blkstat:
        STORAGE bcache_stat             ; CX = its length (kernel/storage/bcache.inc)
        clc
.filled:
        pop di                          ; DI = the caller's buffer
        jc .failed
        xor ax, ax
        cmp word [bx + file_t.pos + 2], 0
        jne .done                       ; far past the end
        mov si, [bx + file_t.pos]
        sub cx, si                      ; CX = what is left from the position
        jbe .done                       ; (AX = 0)
        cmp cx, dx
        jbe .sized
        mov cx, dx
.sized: add si, dev_buffer
        call copy_to_user
        add [bx + file_t.pos], cx
        mov ax, cx
.done:  clc
.failed:
        ret

; dev_mounts_text: /dev/mounts' content, into dev_buffer (the file's header).
;   in:  nothing
;   out: CF clear and CX = its length
dev_mounts_text:
        push ax
        push bx
        push dx
        push si
        push di
        mov si, dev_mounts_fixed
        mov di, dev_buffer
        mov cx, DEV_MOUNTS_FIXED_SIZE
        mov al, [boot_drive]
        test al, al
        jns .copy
        add si, DEV_MOUNTS_FAT_SIZE     ; a hard disk boot: "/" is the first slot's line, below
        sub cx, DEV_MOUNTS_FAT_SIZE
.copy:  rep movsb
        and al, 1                       ; (a floppy: 00h or 01h; 80h adds nothing)
        add [dev_buffer + DEV_MOUNTS_DRIVE], al
        xor al, al
.slot:  call vfs_mount_slot             ; BX = the slot (kernel/fs/vfs_mount.inc)
        cmp byte [bx + mount_t.used], 0
        je .next
        push ax
        STORAGE pfs_volume_of           ; SI = its volume (kernel/storage/pfs.inc)
        mov dl, [si + pfs_volume_t.flags]
        call blk_volume_name            ; "/dev/fd1 ", "/dev/hda1 " (kernel/fs/blk.inc)
        lea si, [bx + mount_t.path]
        call dev_append
        mov si, dev_mounts_pfs
        call dev_append
        test dl, PFS_VOL_RW
        jz .read_only
        mov byte [di - DEV_MOUNTS_MODE_BACK], 'w'
.read_only:
        pop ax
.next:  inc al
        cmp al, MOUNT_MAX
        jb .slot
        mov cx, di
        sub cx, dev_buffer
        pop di
        pop si
        pop dx
        pop bx
        pop ax
        clc
        ret

; dev_append: copy a zero-terminated string, without its zero.
;   in:  SI = the string, DI = where it goes
;   out: DI past it; SI changed
dev_append:
        push ax
.next:  lodsb
        test al, al
        jz .done
        stosb
        jmp .next
.done:  pop ax
        ret

; dev_write: write(fd, buffer, count) on /dev/nvram: the bytes go into the CMOS from the file's position, and the
; checksum is made right afterwards.
;   in:  BX = the open file (a file_t), CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes written (0 at the file's end); or CF set for a bad buffer (nothing written: the
;        call gives -EFAULT)
dev_write:
        xor ax, ax
        cmp word [bx + file_t.pos + 2], 0
        jne .done
        mov di, [bx + file_t.pos]
        mov ax, NVRAM_SIZE
        sub ax, di                      ; AX = the room from the position
        jbe .none
        cmp ax, dx
        jbe .sized
        mov ax, dx
.sized: test ax, ax
        jz .done
        mov si, cx
        mov cx, ax
        push di
        mov di, dev_buffer
        call copy_from_user
        pop ax
        jc .fault                       ; a bad pointer: the CMOS is not written (the call gives -EFAULT)
        add al, NVRAM_FIRST             ; AL = the first CMOS byte written
        mov si, dev_buffer
        push cx
.byte:  mov ah, [si]
        call cmos_write
        inc si
        inc al
        loop .byte
        pop cx
        call cmos_update_checksum
        add [bx + file_t.pos], cx
        mov ax, cx
        jmp .done
.none:  xor ax, ax
.done:  clc
.fault: ret

; dev_open: open's part for the devices with an owner or hardware that may be missing, after the VFS's own (sys_open):
; the network's (kernel/fs/net.inc) and the mouse (kernel/fs/mouse.inc); any other node passes.
;   in:  vfs_node = the node being opened
;   out: CF clear; or CF set and AX = ENODEV or EBUSY
dev_open:
        call net_node_open
        jc .done
        cmp byte [vfs_node + file_t.kind], NODE_MOUSE
        je mouse_open
        clc
.done:  ret

; dev_close: the CLOSE HOOK: the last descriptor naming an open file is gone (kernel/fs/files.inc): tell its device,
; for those that hold something while open: /dev/ttyS0 gives COM1 back, a master hangs its terminal up, /dev/fb0
; gives the screen back, a window closes, a socket ends, a pipe's end is closed.
;   in:  BX = the open file
;   out: nothing; AX changed
dev_close:
        mov al, [bx + file_t.kind]
        cmp al, NODE_PIPE
        je pipe_close                   ; (kernel/fs/pipe.inc)
        cmp al, NODE_WIN
        je win_close                    ; (kernel/fs/win.inc)
        call net_kind
        je net_node_close               ; the network card given back, a socket closed (kernel/fs/net.inc)
        cmp al, NODE_MOUSE
        je mouse_close                  ; the mouse given back (kernel/fs/mouse.inc)
        cmp byte [bx + file_t.kind], NODE_TTYS
        jne .master
        jmp ttys_release
.master:
        cmp byte [bx + file_t.kind], NODE_PTMX
        jne .fb
        jmp pty_close
.fb:    SND_NODE byte [bx + file_t.kind], snd_close     ; the sound devices (kernel/fs/snd.inc)
%ifndef PERDIA_TEXT_CONSOLE
        cmp byte [bx + file_t.kind], NODE_FB
        jne .done
        jmp fb_close
%endif
.done:  ret

; dev_nvram_bytes: /dev/nvram's content: the CMOS bytes from NVRAM_FIRST on, into dev_buffer.
;   in:  nothing
;   out: CF clear and CX = the length (NVRAM_SIZE)
dev_nvram_bytes:
        push ax
        push di
        mov di, dev_buffer
        mov al, NVRAM_FIRST
.byte:  push ax
        call cmos_read
        mov [di], al
        pop ax
        inc di
        inc al
        cmp al, NVRAM_FIRST + NVRAM_SIZE
        jb .byte
        mov cx, NVRAM_SIZE
        pop di
        pop ax
        clc
        ret

; dev_rtc_text: /dev/rtc's content: the clock's date and time as a line, "2026-12-07 10:15:00", into dev_buffer.
;   in:  nothing
;   out: CF clear and CX = the length (DEV_RTC_LENGTH); or CF set and AX = EIO when the clock cannot be read
dev_rtc_text:
        push bx
        push si
        push di
        mov bx, dev_tm
        call cmos_get_time
        jc .done
        push ax
        mov si, dev_rtc_format
        mov di, dev_buffer
.number:
        mov bl, [si]                    ; BX = the field's offset in tm_t
        xor bh, bh
        mov ax, [dev_tm + bx]
        test bx, bx
        jz .word                        ; the year is a word; the others a byte
        xor ah, ah
.word:  mov cl, [si + 1]
        xor ch, ch
        call dev_put_digits
        mov al, [si + 2]
        mov [di], al
        inc di
        add si, 3
        cmp si, dev_rtc_format_end
        jb .number
        pop ax
        mov cx, DEV_RTC_LENGTH
        clc
.done:  pop di
        pop si
        pop bx
        ret

; dev_put_digits: a number in decimal, in a fixed count of digits (leading zeros included).
;   in:  AX = the number, CX = the digits (1 or more), DI = where they go
;   out: DI = past them
dev_put_digits:
        push ax
        push bx
        push cx
        push dx
        add di, cx
        push di
        mov bx, DECIMAL
.digit: xor dx, dx
        div bx
        add dl, '0'
        dec di
        mov [di], dl
        loop .digit
        pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret
