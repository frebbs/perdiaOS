; user/bin/memmap.asm: /bin/memmap: the memory map: every block of memory, where it is and who owns it.
;
; Job: print the kernel's memory map (kernel/proc/mem.inc; docs/PROCESSES.md, "Memory"), which /dev/memmap gives as
; memblock_t records (kernel/syscall/calls.inc): a block's first unit of 256 bytes, its size in units, its owner. The
; owner is a process (named from /dev/procs) or one of the kernel's: the shared libraries, /tmp, the storage segment's
; code, the block cache (docs/STORAGE.md), or a fixed region
; (the interrupt vectors and tty1's grid, the kernel, the process area, the kernel's tables, video memory and the
; ROMs). A line a block, its addresses in hex as the PC's documents give them:
;       START   END        SIZE  OWNER
;       000000  00FFFF      64K  vectors, BIOS data, tty1's grid
;       020000  0233FF      13K  1 sh
; SIZE is in KB, rounded up. On a 2 MB machine the last line is the free memory above 1 MB.

MEMMAP_BLOCKS_MAX   equ 64              ; the kernel's MEM_BLOCKS_MAX
MEMMAP_PROCS_MAX    equ 17              ; the idle record and sixteen processes
MEMMAP_UNIT_KB_SHIFT equ 2              ; four units a KB
MEMMAP_SIZE_WIDTH   equ 6
HEX_DIGITS_UNIT     equ 4

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, close, puts, putchar, put_newline, put_udec32, complain

        section .rodata
path_memmap         db "/dev/memmap", 0
path_procs          db "/dev/procs", 0
text_header         db "START   END        SIZE  OWNER", 13, 10, 0
text_k              db "K  ", 0
hex_digits          db "0123456789ABCDEF"
; The names of the kernel's owners, from MEM_OWNER_LIBS (FFF0h) on; 0 where none is given.
owner_names         dw name_libs, name_tmp, name_storage, name_cache, 0, 0, 0, 0
                    dw name_low, name_kernel, name_procs, name_tables, name_rom, name_none
OWNER_NAMES_END     equ 0xFFFE
name_memmap         db "memmap", 0
name_free           db "free", 0
name_libs           db "shared libraries", 0
name_tmp            db "/tmp", 0
name_storage        db "storage segment", 0
name_cache          db "block cache", 0
name_low            db "vectors, BIOS data, tty1's grid", 0
name_kernel         db "kernel", 0
name_procs          db "process area: kernel stacks, LDTs", 0
name_tables         db "kernel's tables, BIOS's last KB", 0
name_rom            db "video memory, ROMs", 0
name_none           db "no memory", 0
name_other          db "?", 0

        section .bss
map                 resb MEMMAP_BLOCKS_MAX * memblock_t_size
map_end             resw 1
procs               resb MEMMAP_PROCS_MAX * procinfo_t_size
procs_end           resw 1

        section .text

; main: read the map and the processes, and print a line a block.
;   in:  nothing used
;   out: AX = 0, or 1 when /dev/memmap cannot be read
main:
        mov si, path_memmap
        mov cx, map
        mov dx, MEMMAP_BLOCKS_MAX * memblock_t_size
        call memmap_read_file
        jc .failed
        mov [map_end], ax
        mov si, path_procs
        mov cx, procs
        mov dx, MEMMAP_PROCS_MAX * procinfo_t_size
        call memmap_read_file
        jnc .procs
        xor ax, ax                      ; (no names, then)
.procs: add ax, procs
        mov [procs_end], ax
        mov si, text_header
        call puts
        mov bx, map
.next:  cmp bx, [map_end]
        jae .done
        call memmap_line
        add bx, memblock_t_size
        jmp .next
.done:  xor ax, ax
        ret
.failed:
        mov di, name_memmap
        call complain
        mov ax, 1
        ret

; memmap_read_file: read a device whole.
;   in:  SI = its path, CX = the buffer, DX = its size
;   out: CF clear and AX = the end of what was read (an offset in the buffer + CX); or CF set and AX = -errno, SI the path
memmap_read_file:
        push bx
        push cx
        mov bx, si
        push cx
        xor cx, cx                      ; O_RDONLY
        call open
        pop cx
        jc .done
        mov bx, ax
        call read                       ; AX = the bytes
        pushf
        push ax
        call close
        pop ax
        popf
        jc .done
        pop cx
        add ax, cx
        pop bx
        clc
        ret
.done:  pop cx
        pop bx
        ret

; memmap_line: one block's line.
;   in:  BX = its record
;   out: nothing
memmap_line:
        mov ax, [bx + memblock_t.base]
        call memmap_put_unit             ; "000000"
        mov si, text_k + 1              ; two spaces
        call puts
        mov ax, [bx + memblock_t.base]
        add ax, [bx + memblock_t.size]
        dec ax
        call memmap_put_hex
        mov si, hex_ff
        call puts
        mov ax, [bx + memblock_t.size]
        add ax, (1 << MEMMAP_UNIT_KB_SHIFT) - 1
        mov cl, MEMMAP_UNIT_KB_SHIFT
        shr ax, cl
        xor dx, dx
        mov cx, MEMMAP_SIZE_WIDTH
        call put_udec32
        mov si, text_k
        call puts
        mov ax, [bx + memblock_t.owner]
        call memmap_put_owner
        call put_newline
        ret

; memmap_put_owner: an owner's name: a process's pid and name, "free", or the kernel's name for it.
;   in:  AX = the owner
;   out: nothing
memmap_put_owner:
        push bx
        mov si, name_free
        test ax, ax
        jz .put
        cmp ax, MEM_OWNER_LIBS
        jae .kernel
        xor dx, dx                      ; a pid
        xor cx, cx
        call put_udec32
        mov bx, procs
.find:  cmp bx, [procs_end]
        jae .done
        cmp [bx + procinfo_t.pid], ax
        je .named
        add bx, procinfo_t_size
        jmp .find
.named: mov al, ' '
        call putchar
        lea si, [bx + procinfo_t.name]
        jmp .put
.kernel:
        mov si, name_other
        cmp ax, OWNER_NAMES_END
        jae .put
        sub ax, MEM_OWNER_LIBS
        shl ax, 1
        mov bx, ax
        mov ax, [owner_names + bx]
        test ax, ax
        jz .put
        mov si, ax
.put:   call puts
.done:  pop bx
        ret

; memmap_put_unit: a unit's address, six hex digits: the unit's four, then "00".
;   in:  AX = the unit
;   out: nothing
memmap_put_unit:
        call memmap_put_hex
        mov si, hex_00
        jmp puts

; memmap_put_hex: a word in four hex digits.
;   in:  AX = the word
;   out: nothing
memmap_put_hex:
        push ax
        push bx
        push cx
        push dx
        mov dx, ax
        mov cx, HEX_DIGITS_UNIT
.digit: push cx
        mov cl, 4
        rol dx, cl
        pop cx
        mov bx, dx
        and bx, 0x0F
        mov al, [hex_digits + bx]
        call putchar
        loop .digit
        pop dx
        pop cx
        pop bx
        pop ax
        ret

        section .rodata
hex_00              db "00", 0
hex_ff              db "FF  ", 0

%include "user/libc/libc_shared.inc"
