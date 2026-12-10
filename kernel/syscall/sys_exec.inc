; kernel/syscall/sys_exec.inc: execve (11): replace the running process's program with one loaded from a file.
;
; Job: load a program file in perdiaOS's executable format (kernel/syscall/exec_format.inc; docs/EXECUTABLE.md) and
; start it, in the calling process's own memory block (kernel/proc/mem.inc), reached through its LDT's data
; selector. execve:
;   1. copies the argument and environment strings (argv, envp) into the kernel, since the caller's memory may be
;      the very segment the program is loaded into;
;   2. opens the file through the VFS (sys_open and sys_read, with syscall_user_ds pointed at the kernel's buffer
;      or the program's segment), and checks its header: the magic number, the version, sizes that fit in 64 KB;
;   3. makes the process's block the size the new program needs (its image, after the instance data of the libraries
;      it imports): the block grows or shrinks where it is when it can, else a new one is taken and the old one
;      given back (-ENOMEM, the caller unchanged, when there is none); gives the process's LDT descriptors the
;      image's size as their limit, reads the text and data to offset 0 of the image (the header lands at 0 too),
;      zeroes the bss and the stack, and gives each library's instance data its first values. A PROGRAM OF TWO
;      SEGMENTS (PEX_FLAG_SPLIT: kernel/syscall/exec_format.inc) has its text in a code segment of its own, first
;      in the image's place, and its data, bss and stack in the data segment after it: the text is written through
;      the code descriptor made a data segment for the while (proc_set_segments), the data at offset 0 of the data
;      segment;
;   4. lays out the stack as Linux does for a new program: at the top the strings, below them envp's pointers and a
;      zero, below those argv's pointers and a zero, and argc where SP points. Below argc goes a user frame (see
;      kernel/syscall/syscall.inc), at the top of the process's kernel stack, with CS = 07h and DS = ES = SS = 0Fh
;      (the LDT's code and data), IP = the header's entry, the interrupt flag set and the other registers zero;
;      pointing syscall_user_ss:syscall_user_sp at it makes the system call's return start the program.
; The process keeps its pid, parent, files and current directory; its name (for ps) becomes the file's last name,
; and a parent waiting in vfork is woken. Up to the block's new size a failure returns -errno to the caller, which
; still exists. From the reading on (the point of no return) the caller's memory is gone; a failure then ends it as if killed
; (SIGKILL). The kernel itself calls execve once, to start /bin/sh as the first process (kernel/proc/proc.inc):
; its "caller's segment" is then the kernel's, and a failure returns to it.
;
; ONE AT A TIME. execve keeps its work in variables of its own (the strings, the header, the file, the libraries) and
; sleeps while the disk is read, so two processes in execve at once would mix them: the children of a pipeline
; ("cat x | wc", user/sh/pipe.inc) start together. Decided 2026-12-10: execve is a critical section, entered by one
; process at a time (exec_busy; the others sleep on it until it is left); and a process that ends meanwhile does not
; forget the libraries an execve has loaded and not yet counted (exec_collect).
;
; THE NEW PROGRAM STARTS LAST. Decided 2026-12-10 (step 11a): a successful execve asks for a switch on its way back to
; ring 3 (sched_need_resched), so the processes it made runnable (the pollers of /dev/procs, which proc_changed woke)
; and those the timer's ticks woke meanwhile run first, and go back to sleep, before the new program's first
; instruction. Until the block cache, reading the program from the floppy used up the caller's quantum and did the
; same by chance; a program found in the cache starts within its quantum, and "ps" then saw the window server and the
; shells it had woken still runnable.
;
; FAT keeps no execute permission, so any regular file may be run, from the boot floppy, a mounted pfs volume or
; /tmp (where the serial link puts programs: docs/LINK.md); the header decides. A directory or a device gives
; -EACCES, as on Linux.

PROGRAM_TOP_MAX     equ 0xFFF0          ; the largest image (text, data, bss and stack) a program may ask for
EXEC_STRINGS_MAX    equ 512             ; the argument and environment strings together, their zeros included
EXEC_VECTOR_MAX     equ 32              ; the most strings in argv, and in envp

        SYSCALL SYS_execve, sys_execve

        section .bss
exec_header         resb pex_header_t_size
exec_strings        resb EXEC_STRINGS_MAX
exec_strings_len    resw 1
exec_argc           resw 1
exec_envc           resw 1
exec_pointer        resw 1              ; one pointer of argv or envp, read from the caller
exec_fd             resw 1
exec_caller_ds      resw 1
exec_top            resw 1              ; the image's size, bss and stack included: where the stack starts
exec_text           resw 1              ; a program of two segments: its code segment's bytes (the text); else 0
exec_inst           resw 1              ; the bytes of instance data of the libraries it imports, before the image
exec_name           resb PROC_NAME_MAX  ; the file's last name: the process's name once the program runs
exec_libs           resb 1              ; the libraries the program imports (a mask: kernel/proc/lib.inc)
exec_busy           resb 1              ; 1 while a process is in execve (its address: where the others wait)

        section .text

; sys_execve: execve(path, argv, envp).
;   in:  BX = the path, CX = argv, DX = envp (each a zero-ended list of string offsets, or 0 for an empty list)
;   out: CF clear and AX = 0, the new program about to start (the caller is gone); or CF set and AX = ENOENT,
;        ENOTDIR, ENAMETOOLONG, EACCES, ENOEXEC, ENOMEM, E2BIG, EMFILE, ENFILE, EIO, or ELIBACC, ELIBBAD,
;        ELIBMAX
sys_execve:
        call exec_enter
        call exec_run
        jmp exec_leave

; exec_enter: wait until no other process is in execve, then be the one (the file's header).
;   in:  nothing
;   out: nothing; AX changed
exec_enter:
.look:  cli
        cmp byte [exec_busy], 0
        je .take
        mov ax, exec_busy
        call proc_sleep
        sti
        jmp .look
.take:  mov byte [exec_busy], 1
        sti
        ret

; exec_leave: the execve is over: the next one waiting may go on.
;   in:  nothing
;   out: nothing; every register kept, the flags too
exec_leave:
        mov byte [exec_busy], 0
        push ax
        mov ax, exec_busy
        call proc_wakeup
        pop ax
        ret

; exec_collect: forget the libraries no process uses (lib_collect), unless an execve is under way: those it has
; loaded are not counted yet (a process's end calls this: kernel/syscall/sys_proc.inc).
;   in:  nothing
;   out: nothing
exec_collect:
        cmp byte [exec_busy], 0
        jne .later
        jmp lib_collect
.later: ret

; exec_run: sys_execve's work, inside the critical section.
;   in:  as sys_execve
;   out: as sys_execve
exec_run:
        mov ax, [syscall_user_ds]
        mov [exec_caller_ds], ax
        mov word [exec_strings_len], 0
        mov si, cx
        call exec_copy_vector
        jc .done
        mov [exec_argc], cx
        mov si, dx
        call exec_copy_vector
        jc .done
        mov [exec_envc], cx
        xor cx, cx                      ; O_RDONLY
        call sys_open                   ; BX = the path, in the caller's segment
        jc .done
        mov [exec_fd], ax
        call exec_take_name             ; (from vfs_path, where sys_open left the path)
        mov ax, EACCES
        mov dl, [vfs_node + file_t.kind]
        cmp dl, NODE_FAT_FILE           ; a regular file of any file system
        je .regular
        cmp dl, NODE_PFS_FILE
        je .regular
        cmp dl, NODE_RAM_FILE
        jne .failed
.regular:
        call exec_read_header
        jc .failed
        call exec_link                  ; its shared libraries
        jc .failed
        call exec_check_room
        jc .failed
        call exec_memory                ; the process's block, sized for the program
        jc .failed
        call exec_load                  ; the point of no return
        jc .late
        call exec_close
        call exec_build_stack
        mov si, exec_name
        mov di, [proc_current]
        mov di, [di + proc_t.ctx]
        add di, PROC_NAME               ; (its name is in the process area)
        mov cx, PROC_NAME_MAX
        push es
        push SEL_PROC
        pop es
        rep movsb
        pop es
        call proc_signals_exec          ; handlers back to SIG_DFL (kernel/syscall/sys_signal.inc)
        call vfs_close_on_exec          ; descriptors with FD_CLOEXEC closed (kernel/fs/files.inc)
        call proc_changed               ; (/dev/procs' pollers: kernel/proc/sched.inc)
        call proc_release_vfork         ; a parent waiting in vfork goes on
        mov byte [sched_need_resched], 1    ; the new program starts after the others that are runnable (below)
        xor ax, ax
        clc
.done:  ret
.failed:
        push ax
        call exec_close
        pop ax
        stc
        ret
.late:  push ax
        call exec_close
        pop ax
        mov bx, [exec_caller_ds]
        and bx, ~RPL3
        cmp bx, SEL_LDT_DATA            ; the caller was the program whose memory was just overwritten
        je .killed
        stc                             ; the caller is the kernel (starting init): it gets the error
        ret
.killed:
        call exec_leave
        mov ax, SIGKILL                 ; the caller was overwritten: it ends
        jmp proc_exit

; exec_take_name: keep the last name of the path just opened (in vfs_path) as the new program's name, cut to
; PROC_NAME_MAX - 1 characters.
;   in:  nothing
;   out: nothing
exec_take_name:
        push ax
        push cx
        push si
        push di
        mov si, vfs_path
        mov di, si                      ; DI = after the last "/"
.scan:  lodsb
        test al, al
        jz .copy
        cmp al, '/'
        jne .scan
        mov di, si
        jmp .scan
.copy:  mov si, di
        mov di, exec_name
        mov cx, PROC_NAME_MAX - 1
.char:  lodsb
        test al, al
        jz .end
        stosb
        loop .char
.end:   xor al, al
        rep stosb                       ; the rest of the field (and the zero) cleared
        stosb
        pop di
        pop si
        pop cx
        pop ax
        ret

; exec_close: close the program file, point copies back at the caller's segment, and forget libraries loaded for a
; program that did not start.
;   in:  nothing
;   out: nothing
exec_close:
        call lib_collect
        push ax
        push bx
        mov ax, [exec_caller_ds]
        mov [syscall_user_ds], ax
        mov bx, [exec_fd]
        call sys_close
        pop bx
        pop ax
        ret

; exec_copy_vector: copy a list of strings (argv or envp) from the caller onto the end of exec_strings.
;   in:  SI = the list's offset in the caller's segment (string offsets ending with 0), or 0 for an empty list
;   out: CF clear and CX = how many strings; or CF set and AX = E2BIG (too many, or too long), or a bad pointer (the
;        list or a string not in the caller's segment: the call gives -EFAULT)
exec_copy_vector:
        push bx
        push dx
        push si
        push di
        xor dx, dx                      ; DX = the strings so far
        test si, si
        jz .ok
.next:  mov di, exec_pointer
        mov cx, 2
        call copy_from_user
        jc .done                        ; a bad pointer: no exec (the call gives -EFAULT)
        add si, 2
        mov bx, [exec_pointer]
        test bx, bx
        jz .ok
        cmp dx, EXEC_VECTOR_MAX
        jae .too_big
        mov di, exec_strings
        add di, [exec_strings_len]
        mov cx, EXEC_STRINGS_MAX
        sub cx, [exec_strings_len]
        jz .too_big
        push si
        mov si, bx
        call copy_string_from_user
        pop si
        jc .too_big
        push si
        mov si, di
        call str_len                    ; CX = its length
        pop si
        inc cx                          ; its zero too
        add [exec_strings_len], cx
        inc dx
        jmp .next
.ok:    mov cx, dx
        clc
        jmp .done
.too_big:
        mov ax, E2BIG
        stc
.done:  pop di
        pop si
        pop dx
        pop bx
        ret

; exec_read_header: read the program file's header into exec_header and check it.
;   in:  nothing (exec_fd is open at its start)
;   out: CF clear, exec_top = the image's size (a program of two segments: its data segment's) and exec_text = the
;        code segment's (0: one segment); or CF set and AX = ENOEXEC or EIO
exec_read_header:
        mov [syscall_user_ds], ds       ; sys_read copies "to the caller": here, the kernel
        mov bx, [exec_fd]
        mov cx, exec_header
        mov dx, pex_header_t_size
        call sys_read
        jc .done
        cmp ax, pex_header_t_size
        jne .noexec
        cmp word [exec_header + pex_header_t.magic], PEX_MAGIC & 0xFFFF
        jne .noexec
        cmp word [exec_header + pex_header_t.magic + 2], PEX_MAGIC >> 16
        jne .noexec
        mov al, [exec_header + pex_header_t.version]
        cmp al, PEX_VERSION
        je .version
        cmp al, PEX_VERSION_SHARED
        jne .noexec
.version:
        test byte [exec_header + pex_header_t.flags], ~PEX_FLAG_SPLIT & 0xFF   ; a library (or an unknown flag) is
        jnz .noexec                     ; not run
        cmp word [exec_header + pex_header_t.header_size], pex_header_t_size
        jne .noexec
        mov ax, [exec_header + pex_header_t.imports_size]       ; (zero in version 1: reserved)
        cmp ax, PROC_IMPORTS_MAX
        ja .noexec
        add ax, pex_header_t_size
        cmp [exec_header + pex_header_t.text_size], ax
        jb .noexec                      ; the import table is in the text
        mov ax, [exec_header + pex_header_t.text_size]
        cmp [exec_header + pex_header_t.entry], ax
        jae .noexec                     ; the entry must be in the text
        mov word [exec_text], 0
        test byte [exec_header + pex_header_t.flags], PEX_FLAG_SPLIT
        jz .one
        mov [exec_text], ax             ; two segments: the text is the code segment,
        xor ax, ax                      ;   and the image (the data segment) starts after it
.one:   add ax, [exec_header + pex_header_t.data_size]
        jc .noexec
        add ax, [exec_header + pex_header_t.bss_size]
        jc .noexec
        add ax, [exec_header + pex_header_t.stack_size]
        jc .noexec
        cmp ax, PROGRAM_TOP_MAX
        ja .noexec
        inc ax
        and ax, ~1                      ; the stack starts at an even address
        mov [exec_top], ax
        clc
.done:  ret
.noexec:
        mov ax, ENOEXEC
        stc
        ret

; exec_link: read the program's import table (version 2) into the process area, load each library it names that is
; not loaded yet (kernel/proc/lib.inc), and write over each entry point's ordinal its far pointer: its offset in
; the library and the library's selector. exec_load copies the linked table into the program.
;   in:  nothing (exec_header read and checked; the file is read up to the end of the header)
;   out: CF clear and exec_libs = the libraries imported; or CF set and AX = ENOEXEC (a bad table or ordinal),
;        ELIBACC, ELIBBAD, ELIBMAX, ENOMEM or EIO
exec_link:
        mov byte [exec_libs], 0
        mov dx, [exec_header + pex_header_t.imports_size]
        test dx, dx
        jz .done                        ; (CF clear)
        mov word [syscall_user_ds], SEL_PROC
        mov bx, [exec_fd]
        mov cx, PROC_IMPORTS
        push dx
        call sys_read                   ; (which keeps no register but AX)
        pop dx
        jc .done
        cmp ax, dx
        jne .noexec
        mov si, PROC_IMPORTS            ; SI walks the records, up to DI
        mov di, si
        add di, dx
        push es
        mov ax, SEL_PROC
        mov es, ax
.record:
        cmp si, di
        jae .linked
        lea ax, [si + pex_import_t_size]
        cmp ax, di
        ja .bad
        cmp byte [es:si], 0             ; a name, and its zero inside the field
        je .bad
        cmp byte [es:si + PEX_LIBNAME_SIZE - 1], 0
        jne .bad
        mov cx, [es:si + pex_import_t.count]
        push es
        push ds
        pop es
        call lib_get                    ; BX = the library, DX = its selector, AL = its bit
        pop es
        jc .failed
        or [exec_libs], al
        add si, pex_import_t_size
.pointer:
        jcxz .record
        lea ax, [si + PEX_FAR_SIZE]
        cmp ax, di
        ja .bad
        mov ax, [es:si]                 ; the ordinal
        call lib_entry
        jc .failed
        mov [es:si], ax
        mov [es:si + 2], dx
        add si, PEX_FAR_SIZE
        dec cx
        jmp .pointer
.linked:
        clc
        jmp .failed
.bad:   mov ax, ENOEXEC
        stc
.failed:
        pop es
.done:  ret
.noexec:
        mov ax, ENOEXEC
        stc
        ret

; exec_check_room: do the arguments fit on the new program's stack? (The image fits a segment: the header's sizes
; were checked to add up to at most PROGRAM_TOP_MAX.)
;   in:  nothing (exec_header, exec_top, the strings and their counts are ready)
;   out: CF clear; or CF set and AX = E2BIG
exec_check_room:
        call exec_stack_needs           ; AX = the bytes the arguments and the frame take
        cmp ax, [exec_header + pex_header_t.stack_size]
        ja .too_big
        clc
        ret
.too_big:
        mov ax, E2BIG
        stc
        ret

; exec_stack_needs: the stack the new program starts with: its strings, argc, the two lists with their zeros, and
; a reserve of the user frame's size (the frame itself is on the kernel's stack, so a stack_size this much smaller
; would do; the reserve is kept as the program's first pushes' room).
;   in:  nothing
;   out: AX = bytes
exec_stack_needs:
        mov ax, [exec_argc]
        add ax, [exec_envc]
        add ax, 3                       ; argc, and the two zeros
        shl ax, 1
        add ax, [exec_strings_len]
        inc ax                          ; the strings end at an even address
        add ax, user_frame_t_size       ; (a reserve: exec_build_stack puts the frame on the kernel's stack)
        ret

; exec_memory: make the process's block the size the new program needs: the instance data of the libraries it imports
; (exec_libs), then the image (exec_top). The block grows or shrinks where it is if it can; else a new block is
; taken and the old one given back. A process the kernel starts (init, the window server) has no block yet.
;   in:  nothing (exec_top and exec_libs are known)
;   out: CF clear, and the process's mem, inst, size, heap and text set; or CF set and AX = ENOMEM, nothing changed
exec_memory:
        mov al, [exec_libs]
        call lib_inst_size              ; CX = their instance data's bytes
        mov [exec_inst], cx
        mov ax, cx
        add ax, [exec_text]             ; (the code of a program of two segments, before its image)
        jc .no_room
        mov dx, [exec_top]
        call mem_units                  ; CX = the units wanted
        mov bx, [proc_current]
        mov ax, [bx + proc_t.mem]
        test ax, ax
        jz .new
        call mem_resize                 ; where it is
        jnc .have
.new:   mov dx, [bx + proc_t.pid]
        call mem_alloc                  ; AX = a new block
        jc .done
        push ax
        mov ax, [bx + proc_t.mem]
        call mem_free                   ; the old one (MEM_NONE is ignored)
        pop ax
.have:  mov [bx + proc_t.mem], ax
        mov ax, [exec_inst]
        mov [bx + proc_t.inst], ax
        mov ax, [exec_top]
        mov [bx + proc_t.size], ax
        mov [bx + proc_t.heap], ax
        mov ax, [exec_text]
        mov [bx + proc_t.text], ax
        clc
.done:  ret
.no_room:
        mov ax, ENOMEM
        stc
        ret

; exec_load: read the text and data into the process's image (with the linked import table after the header), zero
; the bss and the stack, and give the process the libraries the program imports, with their instance data. The text
; goes through the code descriptor, made a data segment while it is written (a code segment cannot be written), the
; data through the data descriptor: after the text in a program of one segment (the two descriptors cover the same
; bytes), at offset 0 in a program of two. The process is past the point of no return: nothing runs its code meanwhile.
;   in:  nothing (exec_header has been read and checked; exec_memory has sized the block)
;   out: CF clear; or CF set and AX = ENOEXEC (the file is shorter than its header says) or EIO
exec_load:
        mov bx, [proc_current]          ; its segments become exactly the image's size: past it, an access faults
        call fpu_drop                   ; the new program starts with a fresh FPU (kernel/proc/fpu.inc)
        call proc_new_ldt
        mov al, ACC_UDATA
        call proc_set_segments          ; (the code descriptor writable, for the text)
        push es
        mov ax, SEL_LDT_CODE
        mov es, ax
        mov si, exec_header             ; the header, already read, is the text's first bytes
        xor di, di
        mov cx, pex_header_t_size
        rep movsb
        mov cx, [exec_header + pex_header_t.imports_size]       ; then the import table, linked
        push ds
        mov ax, SEL_PROC
        mov ds, ax
        mov si, PROC_IMPORTS
        rep movsb
        pop ds
        pop es
        mov word [syscall_user_ds], SEL_UCODE3
        mov cx, di                      ; the rest of the text, straight after them
        mov dx, [exec_header + pex_header_t.text_size]
        sub dx, cx
        call exec_read
        jc .done
        xor cx, cx                      ; the data: at the data segment's start (two segments),
        cmp [exec_text], cx
        jne .data
        mov cx, [exec_header + pex_header_t.text_size]  ; or after the text (one)
.data:  mov word [syscall_user_ds], SEL_UDATA3
        mov dx, [exec_header + pex_header_t.data_size]
        call exec_read
        jc .done
        mov di, cx
        add di, dx
        mov cx, [exec_top]              ; zero from the end of the data to the top
        sub cx, di
        push es
        mov ax, SEL_LDT_DATA
        mov es, ax
        xor al, al
        rep stosb
        pop es
        mov bx, [proc_current]
        call proc_set_memory            ; the code descriptor a code segment again
        mov al, [exec_libs]             ; its libraries, in its LDT (and the old program's let go)
        call lib_commit
        call lib_inst_init              ; their instance data's first values
        clc
.done:  ret

; exec_read: read the next bytes of the program file into its image, through syscall_user_ds.
;   in:  CX = the offset to read to, DX = how many bytes
;   out: CF clear; or CF set and AX = ENOEXEC (the file is shorter than its header says) or EIO
exec_read:
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, [exec_fd]
        call sys_read                   ; (which keeps no register but AX)
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        jc .done
        cmp ax, dx
        je .done                        ; (CF clear)
        mov ax, ENOEXEC
        stc
.done:  ret

; exec_build_stack: the new program's stack (strings, envp, argv, argc) and the user frame that starts it.
;   in:  nothing (the image is loaded; exec_strings holds argc + envc strings)
;   out: nothing (syscall_user_ss:syscall_user_sp point at the frame)
exec_build_stack:
        push es
        mov ax, SEL_LDT_DATA
        mov es, ax
        mov cx, [exec_strings_len]      ; the strings, at the top
        mov di, [exec_top]
        sub di, cx
        and di, ~1
        mov dx, di                      ; DX = where the first string is, in the program's segment
        mov si, exec_strings
        rep movsb
        mov ax, [exec_argc]             ; argc and the lists, below the strings
        add ax, [exec_envc]
        add ax, 3
        shl ax, 1
        mov di, dx
        sub di, ax                      ; DI = the program's SP: argc
        mov bx, di
        mov ax, [exec_argc]
        stosw
        mov si, exec_strings
        mov cx, [exec_argc]
        call exec_put_pointers
        mov cx, [exec_envc]
        call exec_put_pointers
        pop es                          ; BX = the program's SP, at argc
        mov di, [proc_current]          ; the frame goes at the top of the process's kernel stack, where its own
        mov di, [di + proc_t.kstack_top]        ; INT 80h will put its frames too; IRET from it pops SS:SP as
        sub di, user_frame_t_size       ; well, since it returns to ring 3
        mov [syscall_user_sp], di
        mov word [syscall_user_ss], SEL_PROC    ; (kernel stacks are in the process area)
        push es
        mov ax, SEL_PROC
        mov es, ax
        push di
        mov cx, user_frame_t_size / 2
        xor ax, ax
        rep stosw
        pop di
        mov word [es:di + user_frame_t.es], SEL_UDATA3
        mov word [es:di + user_frame_t.ds], SEL_UDATA3
        mov word [es:di + user_frame_t.cs], SEL_UCODE3
        mov ax, [exec_header + pex_header_t.entry]
        mov [es:di + user_frame_t.ip], ax
        mov word [es:di + user_frame_t.flags], FLAGS_IF        ; IOPL 0: no IN, OUT, CLI or STI for the program
        mov [es:di + user_frame_t.sp], bx
        mov word [es:di + user_frame_t.ss], SEL_UDATA3
        pop es
        ret

; exec_put_pointers: write a list of string pointers, and its zero, onto the new program's stack.
;   in:  CX = how many strings, DS:SI = the first of them in exec_strings, DX = where it is in the program,
;        ES:DI = where the list goes
;   out: SI, DX past the strings, DI past the list's zero
exec_put_pointers:
        push ax
.next:  jcxz .end
        mov ax, dx
        stosw
        push cx
        call str_len
        inc cx                          ; its zero too
        add si, cx
        add dx, cx
        pop cx
        dec cx
        jmp .next
.end:   xor ax, ax
        stosw
        pop ax
        ret
