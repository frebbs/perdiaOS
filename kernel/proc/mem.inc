; kernel/proc/mem.inc: physical memory: a map of every block and its owner, and memory given by units of 256 bytes.
;
; Job: hand out the memory that processes, the shared libraries and /tmp live in, and know who owns each byte of it.
; Decided 2026-12-10 (TECH_DEBT.md TD-080, paid): memory is given in BLOCKS of just the size asked for, counted in
; UNITS of 256 bytes (16 paragraphs), not in 64 KB slots: /bin/true takes 3.25 KB, not 64. A unit is named by its
; number, the physical address >> 8: a 286 addresses 16 MB, 65 536 units, so a unit's number fits a word and every
; sum here is 16-bit arithmetic (a paragraph's number would need 20 bits). A block starts on a 256-byte boundary;
; the 286's descriptors place a segment on any byte, so a process's image may start inside its block.
;
; THE MAP (mem_map, in the kernel's tables: KTAB_SEG) is a list of records (memblock_t: the first unit, the size in
; units, the owner) in address order, which together cover all of memory from 0 to the top, with no gap:
;   00000-0FFFF  the interrupt vectors, the BIOS's data and tty1's grid (GRID_BASE)   MEM_OWNER_LOW
;   10000-1FFFF  the kernel's segment (KERNEL_BASE)                                     MEM_OWNER_KERNEL
;   20000-7FFFF  free memory for blocks (PROGRAM_BASE up to the process area, or to what int 12h reported)
;   80000-8FFFF  the process area (PROC_AREA_BASE: kernel stacks, LDTs)                 MEM_OWNER_PROCS
;   90000-9FFFF  the kernel's tables (KTAB_BASE) and the BIOS's last KB                 MEM_OWNER_TABLES
;   A0000-FFFFF  video memory and the ROMs                                              MEM_OWNER_ROM
;   100000-      extended memory, as int 15h AH=88h reported it (the A20 line is open: kernel/pm/switch.inc)
; The fixed records are made by mem_init from the constants of kernel/pm/gdt.inc, the same ones the kernel.layout
; test checks for overlaps (tests/check_layout.py); every other byte is FREE (owner 0) or given out by mem_alloc to an
; owner: a process (its pid), the shared libraries (MEM_OWNER_LIBS), /tmp (MEM_OWNER_TMP), the storage segment's
; code (MEM_OWNER_STORAGE) or the block cache (MEM_OWNER_CACHE: docs/STORAGE.md). /dev/memmap gives the
; map to programs (kernel/fs/dev.inc; /bin/memmap prints it), and the tests read it to find what they look at.
;
; FIRST FIT: mem_alloc takes the first free block big enough, from the lowest address, so conventional memory is used
; before extended memory, and cuts it in two when it is bigger. mem_alloc_high looks above 1 MB first: for what the
; kernel keeps for good at start (the storage segment, the block cache), so that conventional memory stays for
; programs, which on a machine with extended memory then find it all theirs. mem_free gives a block back and MERGES it with a free
; neighbour on each side, so free memory is never two records in a row. mem_resize grows a block into the free block
; after it, or shrinks it, in place (execve and brk use it before they look elsewhere). A free block never crosses a
; fixed record, so none crosses 1 MB. The map has MEM_BLOCKS_MAX records: a cut that would need one more fails as if
; memory were short (ENOMEM). Nothing is swapped (TD-080's later part). Invariant: the records' sizes add up to the
; top, each record starts where the one before ends, and no two free records are neighbours.

MEM_UNIT_SHIFT      equ 8               ; a unit is 256 bytes
MEM_UNIT            equ 1 << MEM_UNIT_SHIFT
MEM_KB_SHIFT        equ 2               ; 4 units a KB
MEM_BLOCKS_MAX      equ 64              ; records in the map
MEM_NONE            equ 0               ; "no block": unit 0 is the interrupt vectors', never given out
MEM_HIGH_UNIT       equ 0x1000          ; 1 MB: where extended memory starts
MEM_TOP_UNITS       equ 0xFFFF          ; the end of what is counted: 16 MB less a unit, so a unit number fits a word
MEM_SEGMENT_LIMIT   equ 0xFFFF          ; a whole segment's limit: 64 KB
MEM_SEGMENT_UNITS   equ 0x10000 >> MEM_UNIT_SHIFT
MEM_COPY_UNITS      equ 0x80            ; mem_copy moves 32 KB at a time
MEM_MAP_END         equ mem_map + MEM_BLOCKS_MAX * memblock_t_size
%if MEM_BLOCKS_MAX * memblock_t_size > DEV_BUFFER_SIZE
%error "the memory map does not fit /dev's buffer (kernel/fs/dev.inc: /dev/memmap)"
%endif

        section .ktab
mem_map             resb MEM_BLOCKS_MAX * memblock_t_size

        section .bss
        alignb 2
mem_end             resw 1              ; the map's end: the offset after its last record (in KTAB_SEG)

        section .text

; mem_init: the map: the fixed records, conventional memory free from PROGRAM_BASE, and extended memory free.
;   in:  nothing (the kernel's tables are zeroed)
;   out: nothing
mem_init:
        pusha
        mov word [mem_end], mem_map
        xor ax, ax                      ; AX = where the next record starts
        mov cx, KERNEL_BASE >> MEM_UNIT_SHIFT
        mov dx, MEM_OWNER_LOW
        call mem_append
        mov cx, (PROGRAM_BASE - KERNEL_BASE) >> MEM_UNIT_SHIFT
        mov dx, MEM_OWNER_KERNEL
        call mem_append
        call machine_conventional_kb
        shl ax, MEM_KB_SHIFT            ; the units below the BIOS's top (639 KB: 9FCh)
        cmp ax, PROC_AREA_BASE >> MEM_UNIT_SHIFT
        jbe .top
        mov ax, PROC_AREA_BASE >> MEM_UNIT_SHIFT
.top:   mov cx, ax
        mov ax, PROGRAM_BASE >> MEM_UNIT_SHIFT
        sub cx, ax
        xor dx, dx                      ; MEM_OWNER_FREE
        call mem_append
        mov cx, PROC_AREA_BASE >> MEM_UNIT_SHIFT
        sub cx, ax                      ; a machine with less than 512 KB: no memory up to the process area
        mov dx, MEM_OWNER_NONE
        call mem_append
        mov cx, (KTAB_BASE - PROC_AREA_BASE) >> MEM_UNIT_SHIFT
        mov dx, MEM_OWNER_PROCS
        call mem_append
        mov cx, (VGA_BASE - KTAB_BASE) >> MEM_UNIT_SHIFT
        mov dx, MEM_OWNER_TABLES
        call mem_append
        mov cx, MEM_HIGH_UNIT - (VGA_BASE >> MEM_UNIT_SHIFT)
        mov dx, MEM_OWNER_ROM
        call mem_append
        call machine_extended_kb
        jc .done
        cmp ax, (MEM_TOP_UNITS - MEM_HIGH_UNIT) >> MEM_KB_SHIFT
        jbe .high
        mov ax, (MEM_TOP_UNITS - MEM_HIGH_UNIT) >> MEM_KB_SHIFT
.high:  shl ax, MEM_KB_SHIFT
        mov cx, ax
        mov ax, MEM_HIGH_UNIT
        xor dx, dx
        call mem_append
.done:  popa
        ret

; mem_append: add a record at the map's end (mem_init's helper; nothing when its size is 0).
;   in:  AX = its first unit, CX = its size in units, DX = its owner
;   out: AX = the unit after it
mem_append:
        jcxz .done
        push bx
        push es
        push KTAB_SEG
        pop es
        mov bx, [mem_end]
        mov [es:bx + memblock_t.base], ax
        mov [es:bx + memblock_t.size], cx
        mov [es:bx + memblock_t.owner], dx
        add word [mem_end], memblock_t_size
        add ax, cx
        pop es
        pop bx
.done:  ret

; mem_alloc: take a block of memory: the first free one big enough, from the lowest address, cut to the size asked.
;   in:  CX = its size in units (at least 1), DX = its owner (a pid, or MEM_OWNER_LIBS ...)
;   out: CF clear and AX = its first unit; or CF set and AX = ENOMEM
mem_alloc:
        push bx
        push es
        push KTAB_SEG
        pop es
        mov bx, mem_map
.next:  cmp bx, [mem_end]
        jae .none
        cmp word [es:bx + memblock_t.owner], MEM_OWNER_FREE
        jne .skip
        cmp [es:bx + memblock_t.size], cx
        jae .found
.skip:  add bx, memblock_t_size
        jmp .next
.found: je .whole
        call mem_split                  ; the rest stays free, as a record of its own
        jc .none
.whole: mov [es:bx + memblock_t.owner], dx
        mov ax, [es:bx + memblock_t.base]
        clc
        jmp .done
.none:  mov ax, ENOMEM
        stc
.done:  pop es
        pop bx
        ret

; mem_alloc_high: take a block above 1 MB if one is free and big enough (the first there), else as mem_alloc does.
;   in:  CX = its size in units (at least 1), DX = its owner
;   out: CF clear and AX = its first unit; or CF set and AX = ENOMEM
mem_alloc_high:
        push bx
        push es
        push KTAB_SEG
        pop es
        mov bx, mem_map
.next:  cmp bx, [mem_end]
        jae .low
        cmp word [es:bx + memblock_t.base], MEM_HIGH_UNIT
        jb .skip
        cmp word [es:bx + memblock_t.owner], MEM_OWNER_FREE
        jne .skip
        cmp [es:bx + memblock_t.size], cx
        jae .found
.skip:  add bx, memblock_t_size
        jmp .next
.found: je .whole
        call mem_split
        jc .low
.whole: mov [es:bx + memblock_t.owner], dx
        mov ax, [es:bx + memblock_t.base]
        clc
        pop es
        pop bx
        ret
.low:   pop es
        pop bx
        jmp mem_alloc

; mem_free: give a block back; it merges with a free neighbour on either side. MEM_NONE is ignored.
;   in:  AX = its first unit
;   out: nothing
mem_free:
        test ax, ax
        jz .none
        pusha
        push es
        push KTAB_SEG
        pop es
        call mem_find                   ; BX = its record
        jc .done
        mov word [es:bx + memblock_t.owner], MEM_OWNER_FREE
        lea si, [bx + memblock_t_size]  ; the next record, if it is free, joins it
        cmp si, [mem_end]
        jae .prev
        cmp word [es:si + memblock_t.owner], MEM_OWNER_FREE
        jne .prev
        mov ax, [es:si + memblock_t.size]
        add [es:bx + memblock_t.size], ax
        push bx
        mov bx, si
        call mem_close
        pop bx
.prev:  cmp bx, mem_map                 ; and it joins the record before, if that one is free
        je .done
        lea si, [bx - memblock_t_size]
        cmp word [es:si + memblock_t.owner], MEM_OWNER_FREE
        jne .done
        mov ax, [es:bx + memblock_t.size]
        add [es:si + memblock_t.size], ax
        call mem_close
.done:  pop es
        popa
.none:  ret

; mem_resize: make a block bigger or smaller where it is: it grows into the free block after it, and what it gives
; up is free (joined to the free block after it, if there is one). Its contents up to the smaller size stay.
;   in:  AX = its first unit, CX = its new size in units (at least 1)
;   out: CF clear; or CF set and AX = ENOMEM (no room after it, or no record for the part given back), the block
;        unchanged
mem_resize:
        push bx
        push cx
        push dx
        push si
        push es
        push ax
        push KTAB_SEG
        pop es
        call mem_find                   ; BX = its record
        jc .fail
        lea si, [bx + memblock_t_size]  ; SI = the record after it
        xor dx, dx                      ; DX = the free units after it
        cmp si, [mem_end]
        jae .room
        cmp word [es:si + memblock_t.owner], MEM_OWNER_FREE
        jne .room
        mov dx, [es:si + memblock_t.size]
.room:  mov ax, cx
        sub ax, [es:bx + memblock_t.size]       ; AX = the units it grows by (negative: shrinks)
        je .ok
        jb .shrink                      ; (a borrow: it shrinks)
        cmp ax, dx
        ja .fail
        mov [es:bx + memblock_t.size], cx
        add [es:si + memblock_t.base], ax
        sub [es:si + memblock_t.size], ax
        jnz .ok
        mov bx, si                      ; the free block after it is all taken: its record goes
        call mem_close
        jmp .ok
.shrink:
        test dx, dx
        jz .cut
        mov [es:bx + memblock_t.size], cx       ; the units given back join the free block after it
        add [es:si + memblock_t.base], ax
        sub [es:si + memblock_t.size], ax
        jmp .ok
.cut:   call mem_split                  ; a free record of their own
        jc .fail
.ok:    pop ax
        clc
        jmp .done
.fail:  pop ax
        mov ax, ENOMEM
        stc
.done:  pop es
        pop si
        pop dx
        pop cx
        pop bx
        ret

; mem_find: the record of a block.
;   in:  AX = its first unit, ES = KTAB_SEG
;   out: CF clear and BX = its record; or CF set when no record starts there
mem_find:
        mov bx, mem_map
.next:  cmp bx, [mem_end]
        jae .none
        cmp [es:bx + memblock_t.base], ax
        je .found
        add bx, memblock_t_size
        jmp .next
.found: clc
        ret
.none:  stc
        ret

; mem_split: cut a record in two: it keeps its first CX units, and the rest becomes a free record after it.
;   in:  ES:BX = the record, CX = the units it keeps (fewer than its size)
;   out: CF clear; or CF set when the map has no room for another record (nothing changed)
mem_split:
        cmp word [mem_end], MEM_MAP_END
        jae .full
        push ax
        push si
        lea si, [bx + memblock_t_size]
        call mem_open                   ; a record's room at SI
        mov ax, [es:bx + memblock_t.base]
        add ax, cx
        mov [es:si + memblock_t.base], ax
        mov ax, [es:bx + memblock_t.size]
        sub ax, cx
        mov [es:si + memblock_t.size], ax
        mov word [es:si + memblock_t.owner], MEM_OWNER_FREE
        mov [es:bx + memblock_t.size], cx
        pop si
        pop ax
        clc
        ret
.full:  stc
        ret

; mem_open: make room for one record: those from SI on move up by one.
;   in:  SI = where the room is wanted (a record, or the map's end)
;   out: nothing
mem_open:
        pusha
        push ds
        mov cx, [mem_end]
        add word [mem_end], memblock_t_size
        sub cx, si
        shr cx, 1                       ; the words to move
        mov si, [mem_end]
        sub si, memblock_t_size + 2     ; the last word of the last record
        lea di, [si + memblock_t_size]
        push KTAB_SEG
        pop ds
        std                             ; from the end down, as the two overlap
        rep movsw
        cld
        pop ds
        popa
        ret

; mem_close: take one record out of the map: those after it move down by one, and the room at the end is zeroed.
;   in:  BX = the record
;   out: nothing
mem_close:
        pusha
        push ds
        push es
        sub word [mem_end], memblock_t_size
        mov cx, [mem_end]
        sub cx, bx                      ; the bytes after it
        shr cx, 1
        mov di, bx
        lea si, [bx + memblock_t_size]
        push KTAB_SEG
        pop es
        push es
        pop ds
        rep movsw
        mov cx, memblock_t_size / 2
        xor ax, ax
        rep stosw
        pop es
        pop ds
        popa
        ret

; mem_units: the units a block of so many bytes needs (the bytes may be up to 128 KB, given as two words to add).
;   in:  AX, DX = byte counts (their sum is the size)
;   out: CX = units
mem_units:
        push ax
        xor cx, cx
        add ax, dx
        adc cl, 0
        add ax, MEM_UNIT - 1
        adc cl, 0
        mov ch, cl                      ; (CL:AX) >> 8
        mov cl, ah
        pop ax
        ret

; mem_unit_base: a unit's physical address.
;   in:  AX = the unit
;   out: DL:AX = its address (DH = 0)
mem_unit_base:
        mov dl, ah
        xor dh, dh
        mov ah, al
        xor al, al
        ret

; mem_point: point one of the kernel's windows (SEL_SLOT, SEL_COPY) at 64 KB of memory.
;   in:  DL:AX = the physical address, SI = the window's selector
;   out: nothing
mem_point:
        pusha
        push es
        push ds
        pop es                          ; (the GDT is in the kernel's data)
        lea di, [pm_gdt + si]
        mov cx, MEM_SEGMENT_LIMIT
        mov bl, ACC_KDATA
        call gdt_write_descriptor
        pop es
        popa
        ret

; mem_window: point SEL_SLOT at a block, so the kernel can read and write its first 64 KB.
;   in:  AX = its first unit
;   out: nothing
mem_window:
        push ax
        push dx
        push si
        call mem_unit_base
        mov si, SEL_SLOT
        call mem_point
        pop si
        pop dx
        pop ax
        ret

; mem_copy: copy units of memory from one block to another, 32 KB at a time through SEL_SLOT and SEL_COPY.
;   in:  AX = the first unit to copy from, DX = to, CX = how many
;   out: nothing
mem_copy:
        pusha
.chunk: jcxz .done
        mov bx, cx
        cmp bx, MEM_COPY_UNITS
        jbe .some
        mov bx, MEM_COPY_UNITS
.some:  pusha
        call mem_window                 ; SEL_SLOT: from
        mov ax, dx
        call mem_unit_base
        mov si, SEL_COPY                ; SEL_COPY: to
        call mem_point
        mov cx, bx
        shl cx, MEM_UNIT_SHIFT - 1      ; the words
        push ds
        push es
        push SEL_SLOT
        pop ds
        push SEL_COPY
        pop es
        xor si, si
        xor di, di
        rep movsw
        pop es
        pop ds
        popa
        add ax, bx
        add dx, bx
        sub cx, bx
        jmp .chunk
.done:  popa
        ret

; mem_count_kb: the KB of the blocks one owner has (rounded up), or of free memory below and above 1 MB.
;   in:  DX = the owner (MEM_OWNER_FREE: free memory)
;   out: AX = KB (free: below 1 MB), DX = free: KB above 1 MB (else 0)
mem_count_kb:
        push bx
        push cx
        push si
        push es
        push KTAB_SEG
        pop es
        xor ax, ax                      ; AX = units below 1 MB, SI above
        xor si, si
        mov bx, mem_map
.next:  cmp bx, [mem_end]
        jae .sum
        cmp [es:bx + memblock_t.owner], dx
        jne .skip
        mov cx, [es:bx + memblock_t.size]
        cmp word [es:bx + memblock_t.base], MEM_HIGH_UNIT
        jae .high
        add ax, cx
        jmp .skip
.high:  add si, cx
.skip:  add bx, memblock_t_size
        jmp .next
.sum:   test dx, dx
        jz .free
        add ax, si                      ; an owner's: all of it, rounded up
        add ax, (1 << MEM_KB_SHIFT) - 1
        shr ax, MEM_KB_SHIFT
        xor dx, dx
        jmp .done
.free:  shr ax, MEM_KB_SHIFT            ; free memory: whole KB
        mov dx, si
        shr dx, MEM_KB_SHIFT
.done:  pop es
        pop si
        pop cx
        pop bx
        ret

; mem_map_copy: the map as /dev/memmap gives it: its records, as they are.
;   in:  DI = where they go (room for MEM_BLOCKS_MAX of them)
;   out: CX = their length in bytes
mem_map_copy:
        push si
        push di
        push ds
        mov cx, [mem_end]
        sub cx, mem_map
        push cx
        mov si, mem_map
        push KTAB_SEG
        pop ds
        rep movsb
        pop cx
        pop ds
        pop di
        pop si
        ret
