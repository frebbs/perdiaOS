; user/bin/wc.asm: /bin/wc: count the lines, words and bytes of a file, or of standard input.
;
; Job: what UNIX's wc does, without its options: "wc [file]" prints the number of newlines, of words (runs of
; characters that are not spaces, tabs, carriage returns or newlines) and of bytes, in that order, separated by
; spaces: "2 5 31". With no file it counts its standard input, to its end: the end of a pipe ("cat /etc/motd | wc")
; or of a redirected file ("wc < /tmp/note"). The counts are 32 bits. The exit status is 1 when the file cannot be
; read.

WC_CHUNK            equ 512
EXIT_FAILURE        equ 1
WC_COUNTS           equ 3               ; lines, words, bytes

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, open, putchar, put_newline, put_udec32, complain

        section .rodata
wc_name             db "wc", 0
wc_stdin            db "-", 0           ; standard input's name in a complaint

        section .bss
wc_counts           resd WC_COUNTS      ; the lines, the words, the bytes
wc_in_word          resb 1              ; 1 while the last character read was in a word
wc_path             resw 1              ; what is counted, for a complaint
wc_buffer           resb WC_CHUNK

        section .text

; main: wc [file].
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        mov word [wc_path], wc_stdin
        xor ax, ax                      ; standard input, unless a file is named
        cmp cx, 2
        jb .count
        mov bx, [si + 2]
        mov [wc_path], bx
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
.count: mov di, ax                      ; DI = the descriptor
.read:  mov bx, di
        mov cx, wc_buffer
        mov dx, WC_CHUNK
        call read                       ; AX = the bytes read
        jc .failed
        test ax, ax
        jz .print
        add [wc_counts + 8], ax
        adc word [wc_counts + 10], 0
        mov cx, ax
        mov si, wc_buffer
.byte:  lodsb
        cmp al, 10
        jne .kind
        add word [wc_counts], 1         ; a newline: a line
        adc word [wc_counts + 2], 0
.kind:  cmp al, ' '
        ja .word
        mov byte [wc_in_word], 0        ; a space, a tab, a CR or LF (or another control character): between words
        jmp .next
.word:  cmp byte [wc_in_word], 0
        jne .next
        mov byte [wc_in_word], 1        ; a word starts
        add word [wc_counts + 4], 1
        adc word [wc_counts + 6], 0
.next:  loop .byte
        jmp .read
.print: mov si, wc_counts
        mov bx, WC_COUNTS
.number:
        lodsw
        mov dx, [si]
        add si, 2
        xor cx, cx                      ; no padding
        call put_udec32
        dec bx
        jz .done
        mov al, ' '
        call putchar
        jmp .number
.done:  call put_newline
        xor ax, ax
        ret
.failed:
        mov si, [wc_path]
        mov di, wc_name
        call complain
        mov ax, EXIT_FAILURE
        ret

%include "user/libc/libc_shared.inc"
