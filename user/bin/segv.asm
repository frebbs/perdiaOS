; user/bin/segv.asm: /bin/segv, a program that does what protected mode forbids, to show the CPU stopping it.
;
; Job: test the protection the 286 gives once perdiaOS runs in protected mode (docs/PROTECTED_MODE.md). Each
; argument picks one misdeed:
;   segv selector   load the kernel's data selector (10h) into DS: a ring-3 program may not, so the CPU raises a
;                   general protection fault (#GP) and the kernel ends the program with SIGSEGV
;   segv limit      read a word just past the program's own segment, whose limit execve set to the program's size:
;                   #GP again
;   segv cli        execute CLI: a program at ring 3 with IOPL 0 may not turn interrupts off: #GP
;   segv lib        ask the CPU (VERR, VERW) whether the selector of /lib/libc.so (from an import's far pointer) can
;                   be read and written, print "readable, not writable" when that is the answer, then write a byte
;                   through it: a library is a code segment, which can be called and read but never written: #GP
;                   (QEMU's emulation does not check writes to a code segment: there the write is not stopped)
;   segv efault     ask write() to print 32 bytes from an address past the program's segment: the kernel checks the
;                   pointer (copy_from_user) and the call returns -EFAULT (-14) instead of faulting; prints the result
; In the first four cases the shell shows "Segmentation fault" and "$?" is 139 (128 + 11), as on Linux.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC write, puts, put_newline, put_udec32, str_match_word

KERNEL_DATA_SELECTOR equ 0x10
BAD_LENGTH          equ 32

        section .rodata
arg_selector        db "selector", 0
arg_limit           db "limit", 0
arg_cli             db "cli", 0
arg_lib             db "lib", 0
arg_efault          db "efault", 0
usage_text          db "usage: segv selector | limit | cli | lib | efault", 13, 10, 0
efault_text         db "write(past the segment) = -", 0
lib_text            db "segv: /lib/libc.so's selector ", 0
lib_text_end        db ": readable, not writable", 13, 10, 0
still_here_text     db "segv: still running: the CPU did not stop it", 13, 10, 0

        section .text

; main: do the misdeed the first argument names.
;   in:  CX = argc, SI = argv
;   out: AX = 1 (when it is still running: the misdeed was not stopped, or the usage was wrong)
main:
        cmp cx, 2
        jb .usage
        mov si, [si + 2]                ; argv[1]
        mov di, arg_selector
        call str_match_word
        jnc .selector
        mov di, arg_limit
        call str_match_word
        jnc .limit
        mov di, arg_cli
        call str_match_word
        jnc .cli
        mov di, arg_lib
        call str_match_word
        jnc .lib
        mov di, arg_efault
        call str_match_word
        jnc .efault
.usage: mov si, usage_text
        call puts
        mov ax, 1
        ret
.selector:
        mov ax, KERNEL_DATA_SELECTOR
        mov ds, ax                      ; #GP here
        jmp .survived
.limit: mov ax, [0xFFFE]                ; #GP here: past the segment's limit (programs are far smaller than 64 KB)
        jmp .survived
.cli:   cli                             ; #GP here
        jmp .survived
.lib:   mov bx, [import_puts + 2]  ; the library's selector, from a far pointer execve filled in
        cpu 286                         ; (VERR and VERW: the 286's own questions about a selector)
        verr bx
        jnz .lib_write                  ; (not readable: the line below is not printed)
        verw bx
        jz .lib_write                   ; (writable: nor here)
        cpu 8086
        mov si, lib_text
        call puts
        mov ax, bx
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, lib_text_end
        call puts
.lib_write:
        mov es, bx                      ; loading it into ES is allowed (it is a readable code segment)
        mov al, [es:0]                  ; and so is reading it
        mov [es:0], al                  ; #GP here: it is code
        jmp .survived
.efault:
        mov bx, STDOUT
        mov cx, 0xFFE0                  ; an address past the program's segment
        mov dx, BAD_LENGTH
        call write
        neg ax
        push ax
        mov si, efault_text
        call puts
        pop ax
        xor dx, dx
        xor cx, cx
        call put_udec32
        call put_newline
        xor ax, ax
        ret
.survived:
        mov si, still_here_text
        call puts
        mov ax, 1
        ret

%include "user/libc/libc_shared.inc"
