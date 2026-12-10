; kernel/pm/gdt.inc: the global descriptor table, its selectors, and the task state segment.
;
; Job: describe every segment the kernel uses, and each process's LDT, as protected mode needs (docs/PROTECTED_MODE.md).
; In protected mode a segment register holds a SELECTOR, not a paragraph number: the offset of an 8-byte DESCRIPTOR
; in this table (bits 3-15), whether it is in this table or a local one (bit 2: 0 here), and the privilege level
; asked for (RPL, bits 0-1). The CPU loads the descriptor into a hidden part of the register and checks every
; access against it. A 286 descriptor:
;   bytes 0-1  the limit: the segment's last valid offset (at most FFFFh: 64 KB)
;   bytes 2-4  the base: where the segment starts in physical memory (24 bits: 16 MB)
;   byte 5     the access byte: present (bit 7), privilege level DPL (bits 5-6), 1 for a code or data segment
;              (bit 4), code (bit 3), and for code "readable" or for data "writable" (bit 1); system descriptors
;              (bit 4 clear) have a type instead, 1 for an available 286 task state segment
;   bytes 6-7  zero (the 386 later put more limit and base bits here)
; The kernel's code and data have the same base, where the boot sector loaded KERNEL.BIN (KERNEL_BASE, 10000h; but
; gdt_init reads the real one from CS, so the kernel runs wherever it was put), so an offset means the same byte in
; both, as it did in real mode. Several drivers name their segment by a constant
; (BDA_SEGMENT, VGA_GFX_SEG, VGA_TEXT_SEG, VT_GRID_SEG): those constants are these selectors now.
;
; The TASK STATE SEGMENT (TSS) is used for one thing: when an interrupt or INT 80h comes while a program runs at
; ring 3, the CPU switches to the ring-0 stack the TSS names (SS0:SP0) before it pushes anything. Each process has a
; kernel stack of its own, and the scheduler rewrites SP0 at every switch (kernel/proc/sched.inc).
;
; PROGRAMS ARE NOT IN THIS TABLE. Each process has a LOCAL descriptor table (LDT): its code and its data, both over
; the image in its own memory block (kernel/proc/proc.inc, mem.inc), and the code of the shared libraries it imports
; (kernel/proc/lib.inc; docs/LIBRARIES.md); every process uses the same selectors, 07h and 0Fh for its own code and
; data (bit 2 set: "in the LDT"), and the CPU finds the running one's LDT through the LDTR, which
; the scheduler loads at each switch (LLDT). An LDT is itself a segment, so this table holds a descriptor for each
; process's LDT (SEL_LDT_FIRST on), and the LDTs themselves are in the process area. SEL_SLOT and SEL_COPY are the
; kernel's windows onto any memory block: fork copies a parent's memory into the child's through them. SEL_RAMFS is
; /tmp's memory block (kernel/fs/ramfs.inc). SEL_PROC is the PROCESS AREA, 64 KB of its own (PROC_AREA_BASE), which holds
; each process's kernel stack and its view of the files (kernel/proc/proc.inc): kept out of the kernel's segment,
; whose 64 KB are nearly full. Once processes run, SS is SEL_PROC in the kernel (DS and ES stay SEL_KDATA).
;
; THE KERNEL'S TABLES (SEL_KTAB, KTAB_SEG). Decided 2026-12-07: the kernel's large tables that need no starting value
; live in a segment of their own, not in its 64 KB: the IDT (2 KB), the floppy's track buffer (18 KB: every DMA read
; of the disks lands there, kernel/storage/disk.inc), the terminals' lines and histories (2 KB), the pseudo-terminals' output rings, the serial
; device's buffer and the font (TECH_DEBT.md, TD-110 and TD-141 paid). Each module puts them in the section .ktab
; (kernel/kernel.asm), which NASM lays out from offset 0 but which takes no room in the kernel's segment (the font's
; bytes come in KERNEL.BIN and are moved there at start): kernel_clear_ktab zeroes the rest, as kernel_clear_bss does
; .bss. It is at KTAB_BASE, physical 90000h, and must end below the BIOS's last KB at 9FC00h (KTAB_TOP; the
; kernel.layout test checks both): conventional memory, so it is there on QEMU's 1 MB test machine as on the PS/2's
; 2 MB, and inside the 64 KB page 90000h-9FFFFh, so a floppy run read into it by DMA never crosses a 64 KB
; boundary. Its descriptor's limit is the section's size, so a stray offset past the
; tables faults (#GP) instead of reaching the BIOS's memory. Code reaches it through ES (or DS for a moment, for a
; string instruction), and puts the register back.

KERNEL_BASE         equ 0x10000         ; the kernel's segment, 1000h in real mode
PROGRAM_BASE        equ 0x20000         ; the first memory for programs, above the kernel (kernel/proc/mem.inc)
PROC_AREA_BASE      equ 0x80000         ; the process area: kernel stacks and file views (SEL_PROC)
PROC_AREA_LIMIT     equ 0xFFFF
BDA_BASE            equ 0x00400
GRID_BASE           equ 0x08000         ; the terminal's cell grid and what may follow it, below the kernel
VGA_BASE            equ 0xA0000
TEXT_BASE           equ 0xB8000
KTAB_BASE           equ 0x90000         ; the kernel's tables (SEL_KTAB): a 64 KB page's start, below the BIOS's last KB
KTAB_TOP            equ 0x9FC00         ; where they must end: the BIOS's last KB (int 12h says 639 KB)
KTAB_LIMIT          equ ktab_end - ktab_start - 1

ACC_PRESENT         equ 0x80
ACC_DPL3            equ 0x60
ACC_SEGMENT         equ 0x10            ; a code or data segment (not a system descriptor)
ACC_CODE            equ 0x08
ACC_READ_WRITE      equ 0x02            ; code: readable; data: writable
ACC_TSS286          equ 0x01            ; system type 1: an available 286 TSS
ACC_LDT_TYPE        equ 0x02            ; system type 2: a local descriptor table
ACC_KCODE           equ ACC_PRESENT | ACC_SEGMENT | ACC_CODE | ACC_READ_WRITE
ACC_KDATA           equ ACC_PRESENT | ACC_SEGMENT | ACC_READ_WRITE
ACC_UCODE           equ ACC_KCODE | ACC_DPL3
ACC_UDATA           equ ACC_KDATA | ACC_DPL3
ACC_TSS             equ ACC_PRESENT | ACC_TSS286
ACC_LDT             equ ACC_PRESENT | ACC_LDT_TYPE
RPL3                equ 3
SEL_TI_LDT          equ 4               ; a selector's bit 2: the descriptor is in the LDT

SEL_KCODE           equ 0x08
SEL_KDATA           equ 0x10
SEL_TSS             equ 0x18
SEL_BDA             equ 0x20
SEL_GRID            equ 0x28
SEL_VGA             equ 0x30
SEL_TEXT            equ 0x38
SEL_SLOT            equ 0x40            ; the kernel's window onto a memory block (its base is set before each use)
SEL_PROC            equ 0x48            ; the process area: kernel stacks and file views (kernel/proc/proc.inc)
SEL_KTAB            equ 0x50            ; the kernel's tables (section .ktab)
SEL_RAMFS           equ 0x58            ; /tmp's memory block (kernel/fs/ramfs.inc; its base set when it is taken)
SEL_COPY            equ 0x60            ; a second window, for copying from one block to another (kernel/proc/mem.inc)
SEL_LDT_FIRST       equ 0x68            ; the first process's LDT; the next one's 8 bytes on
KTAB_SEG            equ SEL_KTAB        ; the name the modules use for the tables' segment
PM_LDT_COUNT        equ 16              ; LDT descriptors: one per entry of the process table (PROC_MAX)
; The storage segment's (docs/STORAGE.md), after the LDTs' descriptors: its code (kernel/storage/gate.inc writes it
; over the segment's block at start), the block cache's headers, and one descriptor per 64 KB of the cache's
; buffers (kernel/storage/bcache.inc), all written by bcache_init.
SEL_STORAGE         equ SEL_LDT_FIRST + PM_LDT_COUNT * 8    ; E8h
SEL_BCACHE          equ SEL_STORAGE + 8 ; F0h
SEL_BCACHE_BUF      equ SEL_BCACHE + 8  ; F8h, then 8 bytes on for each 64 KB more
BCACHE_CHUNKS_MAX   equ 16              ; 1 MB of buffers at most (BCACHE_MAX_KB)
; A process's own selectors, in its LDT: code is entry 0, data (and stack) entry 1; with RPL 3 for the program, or
; RPL 0 for the kernel reaching the running process's memory. Entries 2 on are the shared libraries' code, one per
; entry of the library table (kernel/proc/lib.inc): library n is entry LDT_LIB_FIRST + n in every LDT, 17h for the
; first; it is present only in the LDTs of processes that import it. Entries LDT_LIBDATA_FIRST on are the libraries'
; INSTANCE DATA, the process's own copy of each library's variables (docs/LIBRARIES.md, "Instance data"): library n's
; at LDT_LIBDATA_FIRST + n, 57h for the first, present in a process that imports a library that has data.
SEL_LDT_CODE        equ 0 * 8 | SEL_TI_LDT
SEL_LDT_DATA        equ 1 * 8 | SEL_TI_LDT
SEL_UCODE3          equ SEL_LDT_CODE | RPL3     ; 07h
SEL_UDATA3          equ SEL_LDT_DATA | RPL3     ; 0Fh
LIB_MAX             equ 8               ; libraries loaded at once (kernel/proc/lib.inc): a bit each in a byte's mask
LDT_LIB_FIRST       equ 2
LDT_LIBDATA_FIRST   equ LDT_LIB_FIRST + LIB_MAX     ; the libraries' instance data
LDT_FB              equ LDT_LIBDATA_FIRST + LIB_MAX ; the VGA's planes, for the owner of /dev/fb0 (kernel/fs/fb.inc)
SEL_FB3             equ LDT_FB * 8 | SEL_TI_LDT | RPL3  ; 97h
LDT_FBMEM           equ LDT_FB + 1      ; its second segment (FBIOMEM, kernel/fs/fb.inc)
SEL_FBMEM3          equ LDT_FBMEM * 8 | SEL_TI_LDT | RPL3   ; 9Fh
LDT_SIZE            equ (LDT_FBMEM + 1) * 8

; The 286's task state segment: what the CPU reads on a privilege change (SS0:SP0) and, for task switches perdiaOS
; does not make yet, every register.
struc tss286_t
    .backlink   resw 1
    .sp0        resw 1
    .ss0        resw 1
    .sp1        resw 1
    .ss1        resw 1
    .sp2        resw 1
    .ss2        resw 1
    .ip         resw 1
    .flags      resw 1
    .regs       resw 8                  ; AX, CX, DX, BX, SP, BP, SI, DI
    .es         resw 1
    .cs         resw 1
    .ss         resw 1
    .ds         resw 1
    .ldt        resw 1
endstruc

; DESCRIPTOR base, limit, access: one 8-byte entry.
%macro DESCRIPTOR 3
        dw (%2)
        dw (%1) & 0xFFFF
        db ((%1) >> 16) & 0xFF
        db (%3)
        dw 0
%endmacro

        section .data
        align 2
pm_gdt:
        dw 0, 0, 0, 0                   ; 00h: the null descriptor, which no access may use
        DESCRIPTOR KERNEL_BASE, 0xFFFF, ACC_KCODE
        DESCRIPTOR KERNEL_BASE, 0xFFFF, ACC_KDATA
        DESCRIPTOR 0, tss286_t_size - 1, ACC_TSS      ; base filled in by gdt_init
        DESCRIPTOR BDA_BASE, 0x00FF, ACC_KDATA
        DESCRIPTOR GRID_BASE, KERNEL_BASE - GRID_BASE - 1, ACC_KDATA
        DESCRIPTOR VGA_BASE, 0xFFFF, ACC_KDATA
        DESCRIPTOR TEXT_BASE, 0x7FFF, ACC_KDATA
        DESCRIPTOR PROGRAM_BASE, 0xFFFF, ACC_KDATA    ; SEL_SLOT: its base set before each use
        DESCRIPTOR PROC_AREA_BASE, PROC_AREA_LIMIT, ACC_KDATA ; SEL_PROC
        DESCRIPTOR KTAB_BASE, KTAB_LIMIT, ACC_KDATA   ; SEL_KTAB
        DESCRIPTOR PROGRAM_BASE, 0xFFFF, ACC_KDATA    ; SEL_RAMFS: its base set when /tmp takes its block
        DESCRIPTOR PROGRAM_BASE, 0xFFFF, ACC_KDATA    ; SEL_COPY: its base set before each use
        times PM_LDT_COUNT * 8 db 0     ; the processes' LDTs: filled in by proc_init
        times (2 + BCACHE_CHUNKS_MAX) * 8 db 0  ; SEL_STORAGE, SEL_BCACHE, SEL_BCACHE_BUF...: filled in at start
pm_gdt_end:

; LGDT's operand: the table's limit, then its 24-bit physical base (and a byte the 286 ignores).
pm_gdt_ptr          dw pm_gdt_end - pm_gdt - 1
                    dw 0, 0             ; base filled in by gdt_init

        section .bss
        alignb 2
pm_kernel_base      resw 2              ; where the kernel is in physical memory (CS * 16 in real mode)
pm_tss              resb tss286_t_size

        section .text

; gdt_init: fill in what only the running kernel knows: where it is (CS * 16, into the kernel's two descriptors),
; the physical addresses of the table itself and of the TSS, and the TSS's ring-0 stack segment, the process area
; (its SP0 is each process's own, set by the scheduler). Runs in real mode, before the switch.
;   in:  nothing (real mode; DS = CS = the kernel's segment)
;   out: nothing
gdt_init:
        push ax
        push bx
        push cx
        push dx
        mov ax, cs                      ; DX:AX = CS * 16
        mov dx, ax
        mov cl, 4
        shl ax, cl
        mov cl, 12
        shr dx, cl
        mov [pm_kernel_base], ax
        mov [pm_kernel_base + 2], dx
        mov [pm_gdt + SEL_KCODE + 2], ax
        mov [pm_gdt + SEL_KCODE + 4], dl
        mov [pm_gdt + SEL_KDATA + 2], ax
        mov [pm_gdt + SEL_KDATA + 4], dl
        mov bx, pm_gdt                  ; the table's physical base
        call gdt_physical
        mov [pm_gdt_ptr + 2], ax
        mov [pm_gdt_ptr + 4], dx
        mov bx, pm_tss                  ; the TSS descriptor's base
        call gdt_physical
        mov [pm_gdt + SEL_TSS + 2], ax
        mov [pm_gdt + SEL_TSS + 4], dl
        mov word [pm_tss + tss286_t.ss0], SEL_PROC      ; every kernel stack is in the process area
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; gdt_physical: the physical address of a byte of the kernel.
;   in:  BX = its offset in the kernel
;   out: DX:AX = its physical address
gdt_physical:
        mov ax, [pm_kernel_base]
        mov dx, [pm_kernel_base + 2]
        add ax, bx
        adc dx, 0
        ret

; gdt_write_descriptor: fill in one descriptor (of the GDT, with ES = the kernel's data; or of an LDT, with ES =
; SEL_PROC: the LDTs are in the process area).
;   in:  ES:DI = the descriptor, DL:AX = the segment's physical base (24 bits), CX = its limit (the last valid
;        offset), BL = the access byte
;   out: nothing
gdt_write_descriptor:
        pushf
        cli                             ; a descriptor is never seen half written
        mov [es:di], cx
        mov [es:di + 2], ax
        mov [es:di + 4], dl
        mov [es:di + 5], bl
        mov word [es:di + 6], 0
        popf
        ret
