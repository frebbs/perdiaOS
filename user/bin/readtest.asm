; user/bin/readtest.asm: /bin/readtest, a test program: a file read through again and again, to time the read path.
;
; Job: let the short check time the kernel's way from read() to the block cache (fs.read_speed,
; tests/read_speed_test.py). "readtest FILE" opens FILE, reads it to its end READTEST_CHUNK (512) bytes a read, as wc
; and most programs do, and closes it, READTEST_PASSES times; then it prints the bytes of one pass ("readtest: 35082
; bytes"). It does nothing with the bytes, so under /bin/time nearly all of its time is the kernel's: the path walked
; at each open, and each read's way through the VFS, the file system, the cache and the copy to the program. The exit
; status is 1 when the file cannot be opened or read.

READTEST_CHUNK      equ 512
READTEST_PASSES     equ 4
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, close, puts, put_newline, put_udec32, complain

        section .rodata
readtest_name       db "readtest", 0
readtest_said       db "readtest: ", 0
readtest_bytes      db " bytes", 0

        section .bss
readtest_path       resw 1
readtest_count      resw 2              ; the bytes of the last pass
readtest_buffer     resb READTEST_CHUNK

        section .text

; main: readtest FILE.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 2
        jb .usage
        mov bx, [si + 2]
        mov [readtest_path], bx
        mov bp, READTEST_PASSES
.pass:  mov word [readtest_count], 0
        mov word [readtest_count + 2], 0
        mov bx, [readtest_path]
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
        mov di, ax                      ; DI = the descriptor
.read:  mov bx, di
        mov cx, readtest_buffer
        mov dx, READTEST_CHUNK
        call read                       ; AX = the bytes read
        jc .failed
        test ax, ax
        jz .end
        add [readtest_count], ax
        adc word [readtest_count + 2], 0
        jmp .read
.end:   mov bx, di
        call close
        dec bp
        jnz .pass
        mov si, readtest_said
        call puts
        mov ax, [readtest_count]
        mov dx, [readtest_count + 2]
        xor cx, cx                      ; no padding
        call put_udec32
        mov si, readtest_bytes
        call puts
        call put_newline
        xor ax, ax
        ret
.usage: mov word [readtest_path], readtest_name
        mov ax, EINVAL                  ; no file named
.failed:
        mov si, [readtest_path]
        mov di, readtest_name
        call complain
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
