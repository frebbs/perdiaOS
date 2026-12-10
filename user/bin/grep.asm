; user/bin/grep.asm: /bin/grep: print the lines of a file, or of standard input, that hold a fixed string.
;
; Job: what "grep -F" does, without its options: "grep text [file]" prints each line in which "text" appears, as it
; is written (case counts), whole and in order. With no file it reads its standard input, to its end ("ls /bin |
; grep sh"). A line is the bytes up to a newline; one longer than GREP_LINE is looked at, and printed, in pieces of
; that length. The exit status is UNIX grep's: 0 when a line was printed, 1 when none was, 2 when the arguments are
; wrong or the file cannot be read.

GREP_LINE           equ 256
GREP_CHUNK          equ 512
EXIT_NONE           equ 1
EXIT_TROUBLE        equ 2

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, write, open, puts, complain, str_len

        section .rodata
grep_name           db "grep", 0
grep_stdin          db "-", 0
grep_usage          db "grep: usage: grep <text> [file]", 13, 10, 0

        section .bss
grep_text           resw 1              ; what is looked for
grep_text_len       resw 1
grep_path           resw 1              ; what is read, for a complaint
grep_fd             resw 1
grep_found          resb 1              ; 1 once a line has been printed
grep_line_len       resw 1
grep_line           resb GREP_LINE
grep_buffer         resb GREP_CHUNK

        section .text

; main: grep <text> [file].
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, 1 or 2
main:
        cmp cx, 2
        jb .usage
        cmp cx, 3
        ja .usage
        mov word [grep_path], grep_stdin
        mov bx, [si + 2]
        mov [grep_text], bx
        push si
        mov si, bx
        call str_len                    ; CX = the text's length
        pop si
        jcxz .usage
        mov [grep_text_len], cx
        xor ax, ax                      ; standard input, unless a file is named
        cmp word [si + 4], 0
        je .opened
        mov bx, [si + 4]
        mov [grep_path], bx
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
.opened:
        mov [grep_fd], ax
.read:  mov bx, [grep_fd]
        mov cx, grep_buffer
        mov dx, GREP_CHUNK
        call read                       ; AX = the bytes read
        jc .failed
        test ax, ax
        jz .end
        mov cx, ax
        mov si, grep_buffer
.byte:  lodsb
        mov bx, [grep_line_len]
        mov [grep_line + bx], al
        inc bx
        mov [grep_line_len], bx
        cmp al, 10
        je .line
        cmp bx, GREP_LINE
        jb .next
.line:  call grep_line_done
.next:  loop .byte
        jmp .read
.end:   cmp word [grep_line_len], 0
        je .status
        call grep_line_done             ; the last line, with no newline after it
.status:
        mov al, [grep_found]
        xor al, 1
        xor ah, ah                      ; 0 when something was printed, 1 when not
        ret
.failed:
        mov si, [grep_path]
        mov di, grep_name
        call complain
        mov ax, EXIT_TROUBLE
        ret
.usage: mov si, grep_usage
        call puts
        mov ax, EXIT_TROUBLE
        ret

; grep_line_done: a line (or a piece of one) is complete in grep_line: print it if the text is in it; empty the line.
;   in:  nothing
;   out: nothing
grep_line_done:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov dx, [grep_line_len]
        sub dx, [grep_text_len]
        jb .done                        ; shorter than the text
        mov bx, grep_line               ; BX = where the text is tried
.try:   mov si, [grep_text]
        mov di, bx
        mov cx, [grep_text_len]
        repe cmpsb
        je .found
        inc bx
        dec dx
        jns .try
        jmp .done
.found: mov byte [grep_found], 1
        mov bx, STDOUT
        mov cx, grep_line
        mov dx, [grep_line_len]
        call write
.done:  mov word [grep_line_len], 0
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

%include "user/libc/libc_shared.inc"
