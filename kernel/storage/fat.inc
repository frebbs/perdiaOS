; kernel/storage/fat.inc: the FAT12 file system, read-only, through the block cache.
;
; Job: find and read files and directories on the boot floppy (docs/DISK.md has the layout). fat_mount reads the
; BIOS Parameter Block from the disk's first sector and works out where each part starts. Every sector after that,
; the File Allocation Table's as the directories' and the files', is read through the block cache
; (kernel/storage/bcache.inc: fat_sector_at), which keeps whole tracks of the floppy: decided 2026-12-10, the FAT is
; no longer copied whole into the kernel's tables, nor the last sector read kept in the kernel's data (both were
; caches of their own). After that:
;   fat_read_chunk finds the bytes at any position of a file or directory, in the cache, following its cluster
;   chain: the VFS copies them from there to the program;
;   fat_dir_scan reads a directory's entries one named entry at a time, with their long names, a sector at a time;
;   fat_lookup finds a name in a directory, starting where the last search there ended;
;   fat_unix_time turns an entry's date and time into UNIX time (lib/time.inc does the calendar).
; A directory is named by its first cluster; 0 means the root directory, which is not a chain but a fixed run of
; sectors after the FATs. The last place reached in a cluster chain is kept (fat_walk), so reading a file from start
; to end follows each link of its chain once. It is code of the storage segment (kernel/storage/storage.inc): the
; VFS calls fat_mount, fat_lookup, fat_read_chunk, fat_dir_scan and fat_unix_time through its entries; its variables
; (fat_entry and fat_name, which the VFS reads, among them) are in the kernel's .bss.
;
; Names, 8.3 and long (VFAT), are kernel/storage/fat_names.inc's.

FAT_MAX_SECTORS     equ 12              ; the longest FAT12 FAT: 4085 clusters of 12 bits
FAT_BAD             equ 0x0FF0          ; 0xFF0-0xFF7 in an entry are reserved or bad: never a cluster
FAT_END             equ 0x0FF8          ; a FAT12 entry this or above ends a chain
FAT_ENTRY_SIZE      equ 32
FAT_ATTR_VOLUME     equ 0x08
FAT_ATTR_DIRECTORY  equ 0x10
FAT_DELETED         equ 0xE5
FAT_NAME_LEN        equ 11
FAT_HINTS           equ 4               ; directories whose last search fat_lookup remembers (fat_hint_start)
FAT_HINT_SIZE       equ 4               ; a hint: the directory's first cluster, the entry to start at
FAT_SCAN_ALL        equ 0xFFFF          ; fat_lookup's stop while it runs to the directory's end
FAT_DIRENT_CLUSTER  equ 26
FAT_DIRENT_SIZE     equ 28
FAT_DIRENT_ATTR     equ 11
FAT_DIRENT_ADATE    equ 18              ; the date last read (no time is kept for it)
FAT_DIRENT_WTIME    equ 22              ; the time last written
FAT_DIRENT_WDATE    equ 24              ; the date last written
FAT_EPOCH_YEAR      equ 1980            ; a FAT date's year counts from here
FAT_DATE_DAY        equ 0x1F            ; a date's bits 0-4
FAT_DATE_MONTH      equ 0x0F            ; bits 5-8, once shifted down
FAT_DATE_MONTH_SHIFT equ 5
FAT_DATE_YEAR_SHIFT equ 9               ; bits 9-15
FAT_TIME_SECONDS    equ 0x1F            ; a time's bits 0-4: seconds / 2
FAT_TIME_MINUTE     equ 0x3F            ; bits 5-10, once shifted down
FAT_TIME_MINUTE_SHIFT equ 5
FAT_TIME_HOUR_SHIFT equ 11              ; bits 11-15
BPB_BYTES_PER_SEC   equ 11              ; where the BPB's fields are in the boot sector
BPB_SEC_PER_CLUS    equ 13
BPB_RESERVED        equ 14
BPB_FAT_COUNT       equ 16
BPB_ROOT_ENTRIES    equ 17
BPB_TOTAL_SECTORS   equ 19              ; (0 when the disk has more than 65535: not a floppy)
BPB_SEC_PER_FAT     equ 22
BPB_SEC_PER_TRACK   equ 24
BPB_HEADS           equ 26

        section .bss
fat_disk            resb blockdev_t_size
fat_sec_per_clus    resw 1
fat_cluster_bytes   resw 1
fat_lba             resw 1              ; the first FAT's first sector
fat_root_lba        resw 1
fat_root_entries    resw 1
fat_data_lba        resw 1              ; cluster 2's first sector
fat_cluster_end     resw 1              ; the first number that is no cluster of this volume (fat_next refuses it)
fat_entry           resb FAT_ENTRY_SIZE ; the entry fat_dir_scan and fat_lookup found
fat_walk_first      resw 1              ; the chain fat_walk last walked (its first cluster; 0: none) ...
fat_walk_place      resw 1              ; ... the place in it reached (0: the first cluster) ...
fat_walk_cluster    resw 1              ; ... and that place's cluster
fat_hints           resw FAT_HINTS * FAT_HINT_SIZE / 2  ; where fat_lookup starts in a directory (fat_hint_start)
fat_hint_next       resw 1              ; the hint taken next for a directory that has none
fat_scan_from       resw 1              ; fat_lookup: the entry it started at ...
fat_scan_stop       resw 1              ; ... and the one it stops at (FAT_SCAN_ALL: on to the directory's end)
fat_time            resb tm_t_size      ; fat_unix_time's date

        section .storage

; fat_mount: read the disk's BPB, ready for the other routines. The cache forgets the drive's blocks first (it may
; hold another disk's).
;   in:  AL = the BIOS drive
;   out: CF clear; or CF set and AX = EIO (the disk could not be read) or EINVAL (not a FAT12 disk we can use)
fat_mount:
        push bx
        push cx
        push dx
        push si
        push es
        mov [fat_disk + blockdev_t.drive], al
        mov word [fat_disk + blockdev_t.spt], 1  ; sector 0 is cylinder 0, head 0, sector 1 whatever the geometry
        mov word [fat_disk + blockdev_t.heads], 1
        call bcache_drop
        call fat_hints_forget
        xor ax, ax
        xor dx, dx
        mov si, fat_disk
        call disk_read_direct           ; the boot sector, at KTAB_SEG:disk_track (past the cache: no geometry yet)
        jc .done
        push KTAB_SEG
        pop es
        mov si, disk_track
        cmp word [es:si + BPB_BYTES_PER_SEC], SECTOR_SIZE
        jne .invalid
        mov ax, [es:si + BPB_SEC_PER_TRACK]
        test ax, ax
        jz .invalid
        cmp ax, DISK_TRACK_SECTORS
        ja .invalid
        mov [fat_disk + blockdev_t.spt], ax
        mov ax, [es:si + BPB_HEADS]
        test ax, ax
        jz .invalid
        mov [fat_disk + blockdev_t.heads], ax
        mov al, [es:si + BPB_SEC_PER_CLUS]
        xor ah, ah
        test ax, ax
        jz .invalid
        mov [fat_sec_per_clus], ax
        mov cl, 9
        shl ax, cl                      ; * 512
        mov [fat_cluster_bytes], ax
        mov ax, [es:si + BPB_RESERVED]
        mov [fat_lba], ax
        mov cx, [es:si + BPB_SEC_PER_FAT]
        cmp cx, FAT_MAX_SECTORS
        ja .invalid
        mov al, [es:si + BPB_FAT_COUNT]
        xor ah, ah
        mul cx                          ; AX = sectors in all the FATs
        add ax, [fat_lba]
        mov [fat_root_lba], ax
        mov bx, [es:si + BPB_ROOT_ENTRIES]
        mov [fat_root_entries], bx
        shr bx, 4                       ; 16 entries a sector
        add ax, bx
        mov [fat_data_lba], ax
        mov ax, [es:si + BPB_TOTAL_SECTORS]
        test ax, ax
        jnz .total
        dec ax                          ; (no 16-bit count: the FAT12 ceiling below decides)
.total: sub ax, [fat_data_lba]          ; the sectors of the data area ...
        jb .invalid
        xor dx, dx
        div word [fat_sec_per_clus]     ; ... in clusters
        add ax, 2                       ; (clusters are numbered from 2)
        cmp ax, FAT_BAD
        jbe .ends
        mov ax, FAT_BAD                 ; a FAT12 chain never names 0xFF0 or above as data
.ends:  mov [fat_cluster_end], ax
        mov word [fat_walk_first], 0    ; a new disk: no chain walked yet
        clc
        jmp .done
.invalid:
        mov ax, EINVAL
        stc
.done:  pop es
        pop si
        pop dx
        pop cx
        pop bx
        ret

; fat_sector_at: a sector of the disk, through the block cache: its 1 KB block (the even sector and the odd one).
;   in:  DX:AX = the LBA
;   out: CF clear and AX:BX = the sector's 512 bytes (AX a selector of the cache, valid until the next read); or CF
;        set and AX = EIO
fat_sector_at:
        push cx
        push si
        mov cx, ax
        and ax, ~1
        mov si, fat_disk
        call bcache_read                ; AX:BX = the block
        jc .done
        test cl, 1
        jz .done                        ; (CF clear)
        add bx, SECTOR_SIZE             ; the odd sector: the second half
        clc
.done:  pop si
        pop cx
        ret

; fat_byte: one byte of the first FAT, through the cache.
;   in:  BX = its offset in the FAT
;   out: CF clear and AL = the byte (AH kept); or CF set and AX = EIO
fat_byte:
        push bx
        push cx
        push dx
        mov cx, bx
        and cx, SECTOR_SIZE - 1         ; CX = its offset in its sector
        mov dl, ah
        push dx
        mov ax, bx
        shr ax, 9
        add ax, [fat_lba]               ; its sector
        xor dx, dx
        call fat_sector_at              ; AX:BX = the sector
        pop dx
        jc .done
        add bx, cx
        push ds
        mov ds, ax
        mov al, [bx]
        pop ds
        mov ah, dl
        clc
.done:  pop dx
        pop cx
        pop bx
        ret

; fat_next: the cluster after a cluster in its chain. A FAT12 entry is 12 bits, so two share three bytes: entry N
; is the word at byte N * 3 / 2, its low 12 bits when N is even and its high 12 bits when N is odd. The word's two
; bytes may be in two sectors, so each is read alone (fat_byte).
;   in:  AX = a cluster
;   out: CF clear and AX = the next cluster (FAT_END or above at the end of the chain); or CF set and AX = EIO (the
;        disk could not be read, or the entry names no cluster of the volume: below 2, FAT_BAD to FAT_END - 1, or
;        past the last cluster: a damaged disk must not send the reader to a sector outside it)
fat_next:
        push bx
        push cx
        push ax                         ; N
        mov bx, ax
        shr bx, 1
        add bx, ax                      ; BX = N * 3 / 2
        call fat_byte
        jc .error
        mov cl, al
        inc bx
        call fat_byte
        jc .error
        mov ch, al                      ; CX = the word
        pop ax
        test al, 1
        mov ax, cx
        jz .even
        shr ax, 4
.even:  and ax, 0x0FFF
        cmp ax, FAT_END
        jae .good                       ; (the end of the chain is not a cluster, and is returned as it is)
        cmp ax, 2
        jb .bad
        cmp ax, FAT_BAD
        jae .bad
        cmp ax, [fat_cluster_end]
        jae .bad
.good:  clc
        jmp .done
.bad:   mov ax, EIO
        stc
        jmp .done
.error: add sp, 2                       ; AX holds the error
        stc
.done:  pop cx
        pop bx
        ret

; fat_walk: the cluster at a place in a chain. Following a chain means reading one FAT entry per link, so the place
; last reached is kept: when the same chain is asked for at that place or further on, the walk goes on from there
; instead of from the chain's start (a file read from start to end then follows each link once).
;   in:  BX = the chain's first cluster, AX = the place (0: the first cluster, 1: the one after it...)
;   out: CF clear and AX = the cluster; or CF set and AX = 0 when the chain ends before that place, or EIO
fat_walk:
        push cx
        push dx
        mov dx, ax                      ; DX = the place wanted
        mov cx, ax                      ; CX = the links to follow: from the start ...
        mov ax, bx
        cmp bx, [fat_walk_first]
        jne .link
        cmp dx, [fat_walk_place]
        jb .link
        mov cx, dx                      ; ... or from the place last reached
        sub cx, [fat_walk_place]
        mov ax, [fat_walk_cluster]
.link:  jcxz .found
.next:  call fat_next
        jc .done                        ; (AX = EIO)
        cmp ax, FAT_END
        jae .end
        loop .next
.found: mov [fat_walk_first], bx
        mov [fat_walk_place], dx
        mov [fat_walk_cluster], ax
        clc
        jmp .done
.end:   xor ax, ax
        stc
.done:  pop dx
        pop cx
        ret

; fat_read_chunk: where a position of a file or directory is, in memory: in its sector, in the block cache. The VFS
; copies a file's bytes from there straight to the program (kernel/fs/vfs.inc), as it does pfs's (pfs_read_chunk):
; decided 2026-12-10 (fix/read-speed), over a copy into the VFS's buffer first, which moved every byte twice.
;   in:  BX = the first cluster (0: the root directory), DX:AX = the position
;   out: CF clear, AX:SI = the bytes from the position (AX a selector of the cache, valid until the next read through
;        it) and CX = how many there are, to the end of their sector (0 past the end of the chain or of the root
;        directory: a file's size is its caller's business); or CF set and AX = EIO
fat_read_chunk:
        push bx
        push dx
        push di
        test bx, bx
        jnz .chain
        mov bx, SECTOR_SIZE             ; the root directory: sector root_lba + pos / 512, if inside it
        KCALL math_div32                ; DX:AX = the sector within, CX = the offset
        test dx, dx
        jnz .end
        mov di, [fat_root_entries]
        shr di, 4                       ; 16 entries a sector: the root directory's sectors
        cmp ax, di
        jae .end                        ; past the root directory's end
        add ax, [fat_root_lba]
        jmp .sector                     ; (DX = 0)
.chain: push bx
        mov bx, [fat_cluster_bytes]
        KCALL math_div32                ; DX:AX = the cluster's place in the chain, CX = the offset in it
        pop bx
        test dx, dx
        jnz .end                        ; further than any chain on a floppy
        call fat_walk                   ; AX = the cluster
        jc .walked                      ; past the chain's end, or EIO
        sub ax, 2                       ; its first sector: data_lba + (cluster - 2) * sectors per cluster
        mul word [fat_sec_per_clus]     ; DX:AX
        add ax, [fat_data_lba]
        adc dx, 0
        mov di, cx                      ; plus offset / 512
        shr di, 9
        add ax, di
        adc dx, 0
        and cx, SECTOR_SIZE - 1         ; the offset in the sector
.sector:
        call fat_sector_at              ; AX:BX = the sector, in the cache (CX kept)
        jc .done                        ; (AX = EIO)
        mov si, bx
        add si, cx
        neg cx
        add cx, SECTOR_SIZE             ; from the offset to the sector's end
        clc
        jmp .done
.walked:
        test ax, ax
        stc
        jnz .done                       ; EIO
.end:   xor cx, cx                      ; (CF clear)
.done:  pop di
        pop dx
        pop bx
        ret

; fat_dir_scan: the next named entry of a directory, from an entry number on. Free and deleted entries and the volume
; label are passed over; the pieces of a long name are gathered on the way (kernel/storage/fat_names.inc). The
; entries are taken from the cache a sector at a time (fat_read_chunk), each copied to fat_entry: one look in the
; cache for 16 entries, not one for each.
;   in:  BX = the directory's first cluster (0: the root), AX = the number of the entry to start at
;   out: CF clear, AX = the 8.3 entry's number, SI = fat_entry (a copy of it), fat_name = its name (the long name
;        when it has a valid one) and CX = that name's length; or CF set and AX = 0 at the directory's end (or EIO)
fat_dir_scan:
        push dx
        push di
        push bp
        call fat_lfn_forget
        mov bp, ax                      ; BP = the entry's number
        xor cx, cx                      ; CX = the bytes of entries left in the sector in hand: none yet
.next:  test cx, cx
        jnz .copy
        mov ax, FAT_ENTRY_SIZE
        mul bp                          ; DX:AX = the entry's position
        call fat_read_chunk             ; AX:SI = the entries from it to its sector's end, CX = their bytes
        jc .end                         ; (AX = EIO)
        jcxz .end_zero                  ; past the directory's end
        mov dx, ax                      ; DX:DI = the entry, in the cache (valid while nothing else is read)
        mov di, si
.copy:  mov si, di
        mov di, fat_entry
        push cx
        push ds
        mov ds, dx
        mov cx, FAT_ENTRY_SIZE / 2
        rep movsw
        pop ds
        pop cx
        xchg si, di                     ; DI = the next entry in the cache
        sub si, FAT_ENTRY_SIZE          ; SI = fat_entry
        sub cx, FAT_ENTRY_SIZE
        cmp byte [si], 0                ; an entry starting with 0: nothing after it
        je .end_zero
        cmp byte [si], FAT_DELETED
        je .forget
        mov al, [si + FAT_DIRENT_ATTR]
        and al, FAT_ATTR_KINDS
        cmp al, FAT_ATTR_LFN
        jne .not_lfn
        call fat_lfn_take
        jmp .skip
.not_lfn:
        test al, FAT_ATTR_VOLUME
        jnz .forget
        call fat_entry_name             ; CX = the name's length
        mov ax, bp
        clc
        jmp .done
.forget:
        call fat_lfn_forget
.skip:  inc bp
        jmp .next
.end_zero:
        xor ax, ax
.end:   stc
.done:  pop bp
        pop di
        pop dx
        ret

; fat_lookup: find a name in a directory. FAT ignores case in names: the name matches an entry's long name, or its
; 8.3 name, in any mix of upper and lower case ("a-long-file-name.txt", "A-LONG~1.TXT" and "a-long~1.txt" all find
; the same file). The search starts at the file the last one in the same directory found (fat_hint_start: the first
; entry of its name, its long name's first piece) and goes round to the directory's start, ending where it started:
; a file opened again is found at once, and files opened in the order a directory lists them (the launcher's
; manifests) each one entry further on, not after all the ones before them.
;   in:  BX = the directory's first cluster (0: the root), SI = the name (zero-terminated)
;   out: CF clear and fat_entry = its entry; or CF set and AX = ENOENT (or EIO)
fat_lookup:
        push cx
        push dx
        push di
        mov dx, si                      ; DX = the name we want
        call fat_hint_start             ; AX = the entry to start at, DI = the directory's hint
        push di
        mov [fat_scan_from], ax
        mov word [fat_scan_stop], FAT_SCAN_ALL
.next:  call fat_dir_scan               ; SI = fat_entry, fat_name = its name
        jc .end
        cmp ax, [fat_scan_stop]
        jae .absent                     ; round to where the search started: every entry was looked at
        mov di, dx
        push si
        mov si, fat_name
        KCALL str_equal_nocase
        pop si
        jnc .found
        cmp byte [fat_name_pieces], 0
        je .other                       ; fat_name was the 8.3 name: nothing more to compare
        mov di, fat_short_name          ; the 8.3 name too, when the long name was shown
        call fat_name_from_83
        push si
        mov si, fat_short_name
        mov di, dx
        KCALL str_equal_nocase
        pop si
        jnc .found
.other: inc ax
        jmp .next
.end:   test ax, ax                     ; EIO came back: pass it on
        jnz .error
        cmp word [fat_scan_stop], FAT_SCAN_ALL
        jne .absent                     ; the second part ended too
        mov ax, [fat_scan_from]         ; the directory's end: on from its start to where the search started
        test ax, ax
        jz .absent
        mov [fat_scan_stop], ax
        xor ax, ax
        jmp .next
.found: pop di
        mov cl, [fat_name_pieces]
        xor ch, ch
        sub ax, cx                      ; its long name's first piece, or its 8.3 entry
        mov [di + 2], ax                ; the next search here starts at this file
        mov si, dx
        clc
        jmp .done
.absent:
        mov ax, ENOENT
.error: pop di
        mov si, dx
        stc
.done:  pop di
        pop dx
        pop cx
        ret

; fat_hint_start: where a search of a directory starts: its hint, the first entry of the file the last search there
; found. FAT_HINTS directories have one, the oldest replaced (each step of a path's walk is a search of its own, so
; one hint would be lost to the steps before the last directory); a directory without one starts at entry 0. A hint
; that is wrong costs only time: the search goes round the whole directory whatever the start.
;   in:  BX = the directory's first cluster (0: the root)
;   out: AX = the entry to start at, DI = the directory's hint (a word: its first cluster, then the entry)
fat_hint_start:
        mov di, fat_hints
.look:  cmp [di], bx
        je .have
        add di, FAT_HINT_SIZE
        cmp di, fat_hints + FAT_HINTS * FAT_HINT_SIZE
        jb .look
        mov di, [fat_hint_next]         ; none: the oldest one is taken for this directory
        mov [di], bx
        mov word [di + 2], 0
        lea ax, [di + FAT_HINT_SIZE]
        cmp ax, fat_hints + FAT_HINTS * FAT_HINT_SIZE
        jb .turn
        mov ax, fat_hints
.turn:  mov [fat_hint_next], ax
.have:  mov ax, [di + 2]
        ret

; fat_hints_forget: no directory has a hint (fat_mount: the disk may be another). An empty hint names the root at
; entry 0, which is where a search without one starts anyway.
;   in:  nothing
;   out: nothing
fat_hints_forget:
        push ax
        push cx
        push di
        mov di, fat_hints
        mov cx, FAT_HINTS * FAT_HINT_SIZE / 2
        xor ax, ax
        rep stosw
        mov word [fat_hint_next], fat_hints
        pop di
        pop cx
        pop ax
        ret

; fat_unix_time: a FAT date and time in UNIX time. FAT packs a date in 16 bits as (year - 1980) << 9 | month << 5 |
; day, and a time as hours << 11 | minutes << 5 | seconds / 2; it keeps local time with no time zone, which perdiaOS
; takes as UTC. A date of 0 (none kept) gives 0, the start of 1970.
;   in:  AX = the date, CX = the time
;   out: DX:AX = the seconds since 1970-01-01 00:00:00
fat_unix_time:
        test ax, ax
        jnz .date
        xor dx, dx
        ret
.date:  push bx
        push cx
        mov bx, ax
        and bl, FAT_DATE_DAY
        mov [fat_time + tm_t.day], bl
        mov bx, ax
        mov cl, FAT_DATE_MONTH_SHIFT
        shr bx, cl
        and bl, FAT_DATE_MONTH
        mov [fat_time + tm_t.month], bl
        mov cl, FAT_DATE_YEAR_SHIFT
        shr ax, cl
        add ax, FAT_EPOCH_YEAR
        mov [fat_time + tm_t.year], ax
        pop cx
        push cx
        mov ax, cx
        and al, FAT_TIME_SECONDS
        shl al, 1                       ; kept in 2-second steps
        mov [fat_time + tm_t.second], al
        mov ax, cx
        mov cl, FAT_TIME_MINUTE_SHIFT
        shr ax, cl
        and al, FAT_TIME_MINUTE
        mov [fat_time + tm_t.minute], al
        pop ax
        push ax
        mov cl, FAT_TIME_HOUR_SHIFT
        shr ax, cl
        mov [fat_time + tm_t.hour], al
        mov bx, fat_time
        KCALL time_from_civil
        pop cx
        pop bx
        ret
