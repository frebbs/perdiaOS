; kernel/proc/lib.inc: shared libraries: the table of those loaded, loading one from /lib, who uses each, and each
; process's copy of their instance data.
;
; Job: give programs their shared libraries, as OS/2 1.x did on the 286 (docs/LIBRARIES.md). A library is a file of
; perdiaOS's executable format with the library flag (kernel/syscall/exec_format.inc): code and constants, a table
; of its entry points, and perhaps the first values of its INSTANCE DATA. It is loaded ONCE, the first time a program
; that imports it is started, and every
; process that imports it reaches the same bytes through a descriptor in its own LDT: library n of the table is
; LDT entry LDT_LIB_FIRST + n (selector 17h for the first) in every process, a ring-3 code segment that may be read
; and called but not written, so one program cannot change the code another runs.
;
; Where they are read from: /lib of the root, whatever its file system (the boot floppy's FAT, or pfs on /dev/hda1 when
; the kernel started from the hard disk; decided 2026-12-10, step 11e); a /lib/NAME that is not a regular file is
; ELIBBAD.
;
; Where libraries live: each in a memory block of its own (kernel/proc/mem.inc, owner MEM_OWNER_LIBS), just its size
; (its text, then its data's first values), taken when it is loaded and given back when it is forgotten (decided
; 2026-12-10, TD-131 paid: until then all libraries shared one 64 KB slot).
;
; INSTANCE DATA (decided 2026-12-10, TD-130 paid; OS/2's word): a library whose header has a data size (data_size
; bytes of first values in the file after its text, bss_size more that start at zero) gets, in each process that
; imports it, a COPY of its own: at the start of the process's memory block, before the image, the libraries' copies
; one after another in the table's order (proc_t.inst bytes in all; lib_t.inst each, rounded up to a paragraph).
; Library n's copy is LDT entry LDT_LIBDATA_FIRST + n in every process (57h for the first), so its selector is the
; same everywhere: the loader writes it into the library's header (pex_header_t.data_sel) once, and a routine that
; needs its variables loads DS from CS:data_sel for a moment. execve gives a new program's copies their first values
; (lib_inst_init); fork copies them with the rest of the block, so a child goes on from its parent's values.
;
; Who uses what: each process has a mask of the libraries it imports (proc_t.libs, bit n for library n), and each
; library a count of the processes that import it (lib_t.users). lib_commit changes a process's mask: it counts
; users and writes or clears the LDT entries; execve, fork and exit call it. A library whose count falls to 0 is
; forgotten by lib_collect: its entry freed and its block given back.
; Loading happens inside execve before its point of no return, so a missing or bad library is an error the caller
; gets: ELIBACC (no such library), ELIBBAD (not a library, or a damaged one), ELIBMAX (LIB_MAX loaded already).
;
; A library may import others (decided 2026-12-07; libui calls libgfx, libwin and libc): its file then has an import
; table after its header, as a program's has, and lib_link fills it when the library is loaded, loading the
; libraries it names first. The far pointers are written into the library's own text, once: a library's selector is
; the same in every process. Each library remembers the libraries it needs (lib_t.needs), and a process that
; imports it gets those too in its mask, so their descriptors are in its LDT and their use counts follow.

LIB_PREFIX_LEN      equ 5               ; "/lib/"
LIB_PARAGRAPH       equ 16              ; each library's instance data is rounded up to a paragraph
LIB_INST_MAX        equ 0x1000          ; the most instance data a library may ask for (data and bss)
LIB_SIZE_MAX        equ 0xFFF0          ; the most text and data a library's file may hold

; A loaded library.
struc lib_t
    .users      resw 1                  ; the processes that import it (0: loaded for an execve not finished)
    .mem        resw 1                  ; its memory block's first unit
    .size       resw 1                  ; its text's bytes: its descriptor's limit + 1
    .data       resw 1                  ; the bytes of its instance data's first values, after its text
    .inst       resw 1                  ; the bytes of each process's copy (data and bss, rounded up to a paragraph)
    .name       resb PEX_LIBNAME_SIZE   ; its file's name in /lib; empty (a zero first) when the entry is free
    .needs      resw 1                  ; the mask of the libraries it imports, and of those they import
endstruc

        section .rodata
lib_prefix          db "/lib/"

        section .bss
        alignb 2
lib_table           resb LIB_MAX * lib_t_size
lib_table_end:
lib_header          resb pex_header_t_size  ; the header of the library being loaded
lib_fd              resw 1              ; the library file being loaded
lib_path            resb LIB_PREFIX_LEN + PEX_LIBNAME_SIZE  ; "/lib/" and the name, for sys_open

        section .text

; lib_get: the library an import record names, loaded now if it is not yet (its users unchanged).
;   in:  SI = the record's name in the process area (zero-terminated within PEX_LIBNAME_SIZE bytes)
;   out: CF clear and BX = its entry, DX = its selector (RPL 3), AL = its bit in a process's mask with the bits of
;        the libraries it needs; or CF set and AX = ELIBACC, ELIBBAD, ELIBMAX, ENOMEM, ENOEXEC or EIO
lib_get:
        push cx
        push si
        push di
        push ds
        mov di, lib_path                ; "/lib/" and the name
        push si
        mov si, lib_prefix
        mov cx, LIB_PREFIX_LEN
        rep movsb
        pop si
        mov ax, SEL_PROC
        mov ds, ax
        mov cx, PEX_LIBNAME_SIZE
        rep movsb
        pop ds
        call lib_find
        pop di
        pop si
        pop cx
        ret

; lib_find: the library named in lib_path, loaded now if it is not yet (its users unchanged).
;   in:  nothing (lib_path = "/lib/" and its name)
;   out: CF clear and BX = its entry, DX = its selector (RPL 3), AL = its bit in a process's mask with the bits of
;        the libraries it needs; or CF set and AX = ELIBACC, ELIBBAD, ELIBMAX, ENOMEM, ENOEXEC or EIO
lib_find:
        push cx
        push si
        push di
        mov si, lib_path + LIB_PREFIX_LEN
        mov bx, lib_table
.find:  lea di, [bx + lib_t.name]
        call str_equal_nocase
        jnc .found
        add bx, lib_t_size
        cmp bx, lib_table_end
        jb .find
        call lib_load
        jc .done
.found: mov ax, bx                      ; its number: (BX - lib_table) / lib_t_size
        sub ax, lib_table
        mov cl, lib_t_size
        div cl
        mov cl, al
        add al, LDT_LIB_FIRST
        mov dx, 8
        mul dl
        or al, SEL_TI_LDT | RPL3
        mov dx, ax
        mov al, 1
        shl al, cl
        or al, [bx + lib_t.needs]
        clc
.done:  pop di
        pop si
        pop cx
        ret

; lib_load: load the library named in lib_path into a free entry and a memory block of its own.
;   in:  nothing (lib_path = "/lib/" and its name)
;   out: CF clear and BX = its entry (users 0); or CF set and AX = ELIBACC, ELIBBAD, ELIBMAX, ENOMEM or EIO
lib_load:
        push cx
        push dx
        push si
        push di
        push es
        mov bx, lib_table
.free:  cmp byte [bx + lib_t.name], 0
        je .entry
        add bx, lib_t_size
        cmp bx, lib_table_end
        jb .free
        mov ax, ELIBMAX
        stc
        jmp .done
.entry: pusha                           ; (a system call's handler keeps no register but those it returns)
        mov word [syscall_user_ds], SEL_KDATA
        mov bx, lib_path
        xor cx, cx                      ; O_RDONLY
        call sys_open
        mov [lib_fd], ax
        popa
        mov ax, ELIBACC
        jc .done
        cmp byte [vfs_node + file_t.kind], NODE_FAT_FILE        ; a regular file of the root's file system:
        je .file                        ; the boot floppy's FAT, or the hard disk's pfs (vfs_root_hd)
        cmp byte [vfs_node + file_t.kind], NODE_PFS_FILE
        jne .bad
.file:
        mov ax, SEL_KDATA               ; its header first, into the kernel
        mov cx, lib_header
        mov dx, pex_header_t_size
        call lib_read
        jc .close
        call lib_check_header           ; DX = the bytes after the header
        jc .close
        mov ax, [lib_header + pex_header_t.text_size]
        push dx
        mov dx, [lib_header + pex_header_t.data_size]
        call mem_units                  ; CX = its block's units: its text and its data's first values
        mov dx, MEM_OWNER_LIBS
        call mem_alloc
        pop dx
        jc .close
        mov [bx + lib_t.mem], ax
        call mem_window                 ; SEL_SLOT reaches its block
        mov ax, SEL_SLOT
        mov es, ax
        mov si, lib_header              ; the header, then the rest from the file
        xor di, di
        mov cx, pex_header_t_size / 2
        rep movsw
        push ds
        pop es                          ; (the file system reads its sectors through ES: the kernel's)
        mov cx, di
        call lib_read                   ; (AX = SEL_SLOT)
        jc .unload
        mov ax, SEL_SLOT                ; ES = SEL_SLOT: its block
        mov es, ax
        mov dx, [lib_header + pex_header_t.text_size]
        mov di, [lib_header + pex_header_t.exports]
        mov cx, di                      ; the export table, its count and a word each, inside the text
        add cx, 2
        jc .broken
        cmp cx, dx
        ja .broken
        mov cx, [es:di]
        shl cx, 1
        jc .broken
        add cx, 2
        jc .broken
        add cx, di
        jc .broken
        cmp cx, dx
        ja .broken
        mov [bx + lib_t.size], dx
        mov ax, [lib_header + pex_header_t.data_size]
        mov [bx + lib_t.data], ax
        add ax, [lib_header + pex_header_t.bss_size]
        add ax, LIB_PARAGRAPH - 1
        and ax, ~(LIB_PARAGRAPH - 1)
        mov [bx + lib_t.inst], ax
        mov word [bx + lib_t.users], 0
        mov word [bx + lib_t.needs], 0
        test ax, ax                     ; its instance data's selector, in its header (the same in every process)
        jz .named
        mov ax, bx
        sub ax, lib_table
        mov cl, lib_t_size
        div cl                          ; AL = its number
        add al, LDT_LIBDATA_FIRST
        mov ah, 8
        mul ah
        or al, SEL_TI_LDT | RPL3
        mov [es:pex_header_t.data_sel], ax
.named: lea di, [bx + lib_t.name]
        push ds
        pop es
        mov si, lib_path + LIB_PREFIX_LEN
        mov cx, PEX_LIBNAME_SIZE
        rep movsb
        xor ax, ax                      ; (CF clear)
        jmp .close
.broken:
        mov ax, ELIBBAD
.unload:
        push ax
        mov ax, MEM_NONE
        xchg ax, [bx + lib_t.mem]
        call mem_free
        pop ax
        stc
        jmp .close
.bad:   mov ax, ELIBBAD
        stc
.close: pushf
        pusha
        mov bx, [lib_fd]
        call sys_close
        popa
        popf
        jc .done
        call lib_link                   ; its own imports, now that its file is closed
.done:  pop es
        pop di
        pop si
        pop dx
        pop cx
        ret

; lib_link: fill a loaded library's own import table: for each record find the library it names (loading it first:
; lib_find, which may come back here for that library's imports; LIB_MAX entries bound the depth) and write each
; entry point's far pointer over its ordinal, as exec_link does for a program.
;   in:  BX = the library's entry (its bytes in its block, its file closed)
;   out: CF clear; or CF set and AX = ENOEXEC (a bad table or ordinal), ELIBACC, ELIBBAD, ELIBMAX, ENOMEM or EIO
lib_link:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push es
        mov ax, [bx + lib_t.mem]
        call mem_window                 ; SEL_SLOT reaches its block
        mov ax, SEL_SLOT
        mov es, ax
        mov di, [es:pex_header_t.imports_size]
        mov si, pex_header_t_size       ; SI walks the records, up to DI
        add di, si
.record:
        cmp si, di
        jae .done                       ; (CF clear)
        lea ax, [si + pex_import_t_size]
        cmp ax, di
        ja .bad
        push bx                         ; the importer
        push si
        push di
        mov di, lib_path + LIB_PREFIX_LEN
        mov cx, PEX_LIBNAME_SIZE - 1
.name:  mov al, [es:si]
        mov [di], al
        inc si
        inc di
        loop .name
        mov [di], cl                    ; (a name always ends inside its field)
        pop di
        pop si
        mov cx, [es:si + pex_import_t.count]
        push es
        push ds
        pop es
        call lib_find                   ; BX = the library, DX = its selector, AL = its bits
        pop es
        mov bp, bx                      ; BP = the library imported (a number here, not an address used)
        pop bx
        jc .done
        push ax                         ; (loading it may have moved SEL_SLOT: back to this one's block)
        mov ax, [bx + lib_t.mem]
        call mem_window
        pop ax
        or [bx + lib_t.needs], al
        add si, pex_import_t_size
.pointer:
        jcxz .record
        lea ax, [si + PEX_FAR_SIZE]
        cmp ax, di
        ja .bad
        mov ax, [es:si]                 ; the ordinal
        xchg bx, bp
        call lib_entry
        xchg bx, bp
        jc .done
        mov [es:si], ax
        mov [es:si + 2], dx
        add si, PEX_FAR_SIZE
        dec cx
        jmp .pointer
.bad:   mov ax, ENOEXEC
        stc
.done:  pop es
        pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; lib_read: read the library file's next bytes.
;   in:  AX = the segment they go to (SEL_KDATA, SEL_SLOT), CX = where in it, DX = how many
;   out: CF clear; or CF set and AX = ELIBBAD (the file is shorter) or EIO
lib_read:
        pusha
        mov [syscall_user_ds], ax
        mov bx, [lib_fd]
        call sys_read
        mov bp, sp
        jc .done
        cmp ax, [bp + PUSHA_DX]
        mov ax, ELIBBAD
        stc
        jne .done
        clc
.done:  mov [bp + PUSHA_AX], ax
        popa
        ret

; lib_check_header: is a header a library's: text with its import table inside, no stack, at most LIB_INST_MAX bytes
; of instance data, and a file that fits a segment?
;   in:  nothing (lib_header read)
;   out: CF clear and DX = the bytes after the header (the rest of the text, and the data); or CF set and
;        AX = ELIBBAD
lib_check_header:
        mov ax, ELIBBAD
        cmp word [lib_header + pex_header_t.magic], PEX_MAGIC & 0xFFFF
        jne .bad
        cmp word [lib_header + pex_header_t.magic + 2], PEX_MAGIC >> 16
        jne .bad
        cmp word [lib_header + pex_header_t.version], PEX_VERSION_SHARED | (PEX_FLAG_LIBRARY << 8)
        jne .bad
        cmp word [lib_header + pex_header_t.header_size], pex_header_t_size
        jne .bad
        cmp word [lib_header + pex_header_t.stack_size], 0
        jne .bad
        mov dx, [lib_header + pex_header_t.data_size]
        add dx, [lib_header + pex_header_t.bss_size]
        jc .bad
        cmp dx, LIB_INST_MAX
        ja .bad
        mov dx, [lib_header + pex_header_t.text_size]
        sub dx, pex_header_t_size
        jb .bad
        cmp dx, [lib_header + pex_header_t.imports_size]        ; its import table, if it has one, inside its text
        jb .bad
        add dx, [lib_header + pex_header_t.data_size]
        jc .bad
        cmp dx, LIB_SIZE_MAX - pex_header_t_size
        ja .bad
        clc
        ret
.bad:   stc
        ret

; lib_entry: the offset of one of a library's entry points (read through SEL_COPY, so SEL_SLOT is left alone).
;   in:  BX = the library's entry, AX = the ordinal (from 1); any ES
;   out: CF clear and AX = its offset in the library's segment; or CF set and AX = ENOEXEC (no such entry point)
lib_entry:
        push dx
        push si
        push es
        push ax
        mov ax, [bx + lib_t.mem]
        call mem_unit_base
        mov si, SEL_COPY
        call mem_point
        mov es, si
        pop ax
        mov si, [es:pex_header_t.exports]
        test ax, ax
        jz .none
        cmp ax, [es:si]
        ja .none
        shl ax, 1
        add si, ax
        mov ax, [es:si]
        clc
        jmp .done
.none:  mov ax, ENOEXEC
        stc
.done:  pop es
        pop si
        pop dx
        ret

; lib_commit: give a process a new set of libraries: count it as a user of each library in the new mask and no
; longer of those in its old one, and write its LDT's library entries (a ring-3 code descriptor over each library
; it imports; zero for the others, so a selector of a library it does not import faults), then those of their
; instance data (lib_map_data).
;   in:  BX = the process's entry (its block set), AL = the new mask (0: none, as at exit)
;   out: nothing
lib_commit:
        pusha
        push es
        mov dx, SEL_PROC
        mov es, dx
        mov ah, [bx + proc_t.libs]      ; AH = the libraries it had, AL = those it will have
        mov [bx + proc_t.libs], al
        push bx
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT + LDT_LIB_FIRST * 8
        mov si, lib_table
.next:  shr ah, 1
        sbb word [si + lib_t.users], 0  ; one user fewer
        shr al, 1
        push ax
        jnc .absent
        inc word [si + lib_t.users]     ; one more
        mov ax, [si + lib_t.mem]
        call mem_unit_base              ; DL:AX = its block
        mov cx, [si + lib_t.size]
        dec cx
        mov bl, ACC_UCODE
        call gdt_write_descriptor
        add di, 8
        jmp .step
.absent:
        xor ax, ax
        mov cx, 4
        rep stosw
.step:  pop ax
        add si, lib_t_size
        cmp si, lib_table_end
        jb .next
        pop bx
        call lib_map_data
        pop es
        popa
        ret

; lib_map_data: write a process's LDT entries for its libraries' instance data: a ring-3 data descriptor over each
; copy, at the start of its block in the table's order (as lib_inst_size counts them); zero for the others.
;   in:  BX = the process's entry (its block and its mask set)
;   out: nothing
lib_map_data:
        pusha
        push es
        mov ax, SEL_PROC
        mov es, ax
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT + LDT_LIBDATA_FIRST * 8
        mov ax, [bx + proc_t.mem]
        call mem_unit_base              ; DL:AX = the block's start: the first copy
        mov bh, [bx + proc_t.libs]
        mov si, lib_table
.next:  mov cx, [si + lib_t.inst]
        shr bh, 1
        jnc .absent
        jcxz .absent
        dec cx
        mov bl, ACC_UDATA
        call gdt_write_descriptor
        add ax, [si + lib_t.inst]       ; the next copy, after it
        adc dl, 0
        add di, 8
        jmp .step
.absent:
        push ax
        xor ax, ax
        mov cx, 4
        rep stosw
        pop ax
.step:  add si, lib_t_size
        cmp si, lib_table_end
        jb .next
        pop es
        popa
        ret

; lib_inst_size: the instance data a set of libraries gives a process: their copies' bytes added up.
;   in:  AL = the mask
;   out: CX = bytes
lib_inst_size:
        push ax
        push si
        xor cx, cx
        mov si, lib_table
.next:  shr al, 1
        jnc .step
        add cx, [si + lib_t.inst]
.step:  add si, lib_t_size
        cmp si, lib_table_end
        jb .next
        pop si
        pop ax
        ret

; lib_inst_init: give a new program's copies of its libraries' instance data their first values: the bytes after
; each library's text, then zeros (its bss).
;   in:  BX = the process's entry (its block and its mask set)
;   out: nothing
lib_inst_init:
        pusha
        push es
        mov ax, [bx + proc_t.mem]
        call mem_unit_base              ; DL:AX = the first copy
        mov bh, [bx + proc_t.libs]
        mov si, lib_table
.next:  shr bh, 1
        jnc .step
        cmp word [si + lib_t.inst], 0
        je .step
        pusha
        mov di, si                      ; DI = the library
        mov si, SEL_SLOT
        call mem_point                  ; SEL_SLOT: the copy
        mov ax, [di + lib_t.mem]
        call mem_unit_base
        add ax, [di + lib_t.size]
        adc dl, 0
        mov si, SEL_COPY
        call mem_point                  ; SEL_COPY: the first values, after the text
        mov cx, [di + lib_t.data]
        mov dx, [di + lib_t.inst]
        sub dx, cx                      ; DX = the bytes that start at zero
        push ds
        mov ax, SEL_COPY
        mov ds, ax
        mov ax, SEL_SLOT
        mov es, ax
        xor si, si
        xor di, di
        rep movsb
        mov cx, dx
        xor al, al
        rep stosb
        pop ds
        popa
        add ax, [si + lib_t.inst]
        adc dl, 0
.step:  add si, lib_t_size
        cmp si, lib_table_end
        jb .next
        pop es
        popa
        ret

; lib_collect: forget the libraries no process uses (those loaded for an execve that failed, or whose last user has
; ended), and give their blocks back.
;   in:  nothing
;   out: nothing
lib_collect:
        push ax
        push bx
        mov bx, lib_table
.next:  cmp byte [bx + lib_t.name], 0
        je .step
        cmp word [bx + lib_t.users], 0
        jne .step
        mov byte [bx + lib_t.name], 0
        mov ax, MEM_NONE
        xchg ax, [bx + lib_t.mem]
        call mem_free
.step:  add bx, lib_t_size
        cmp bx, lib_table_end
        jb .next
        pop bx
        pop ax
        ret
