; tests/hdload.asm: a stand-in kernel that checks the hard disk's second stage loaded it whole, block by block.
;
; Job: tests/hdboot_test.py ("load") puts this file at /boot/kernel, followed by blocks that say where they belong:
; block k of the file (k >= 1) starts and ends with the word k, and one block (HOLE) is all zeros, so mkpfs leaves it a
; hole. The file is longer than 263 blocks, so its last blocks are reached through the double indirect block
; (docs/PFS.md, "Inodes"); at 1000:0000 and up it crosses the 64 KB lines at 20000h, 30000h and 40000h, where the
; second stage must split its reads (boot/pfsboot.asm, boot_read). Started as the kernel is, at 1000:0000 with DL =
; the drive, it checks the two words of every block where the block must be and says on COM1
;   "hdload: drive 80h, ds 0000, es 0000" then "hdload: 300 blocks ok", or "hdload: block NNNN wrong"
; and stops. The test writes the file's blocks and its hole's number into the two words after the first jump.
;
; cpu 8086, real mode, as the loaders: nothing here needs more.

        cpu 8086
        bits 16
        org 0

COM1                equ 0x3F8
UART_LSR            equ 5
UART_LSR_THRE       equ 0x20
LOAD_SEG            equ 0x1000          ; where the loader put this file
BLOCK_PARAGRAPHS    equ 1024 / 16
BLOCK_LAST_WORD     equ 1024 - 2

        section .text

; hdload_start: the loader jumps here, at 1000:0000.
;   in:  DL = the drive; DS, ES as the loader left them
;   Does not return.
hdload_start:
        jmp short hdload_main
hdload_blocks       dw 0                ; byte 2: the file's blocks (written by the test)
hdload_hole         dw 0                ; byte 4: the block that is a hole

; hdload_main: say what the loader handed over, check every block, and stop.
;   in:  as hdload_start
;   Does not return.
hdload_main:
        mov bx, ds                      ; the segment registers as handed over, before they change
        mov bp, es
        mov ax, cs
        mov ds, ax
        cld
        call hdload_uart
        mov si, msg_drive
        call hdload_puts
        mov al, dl
        call hdload_hex8
        mov si, msg_ds
        call hdload_puts
        mov ax, bx
        call hdload_hex16
        mov si, msg_es
        call hdload_puts
        mov ax, bp
        call hdload_hex16
        mov si, msg_newline
        call hdload_puts

        mov cx, 1                       ; CX = the block checked
.block: cmp cx, [hdload_blocks]
        jae .ok
        mov ax, cx                      ; its segment: LOAD_SEG + k * 64
        push cx
        mov cl, 6
        shl ax, cl
        pop cx
        add ax, LOAD_SEG
        mov es, ax
        mov ax, cx                      ; the word it must start and end with
        cmp cx, [hdload_hole]
        jne .compare
        xor ax, ax
.compare:
        cmp [es:0], ax
        jne .wrong
        cmp [es:BLOCK_LAST_WORD], ax
        jne .wrong
        inc cx
        jmp .block
.ok:    mov si, msg_ok
        call hdload_puts
        mov ax, [hdload_blocks]
        call hdload_hex16
        mov si, msg_ok_tail
        call hdload_puts
        jmp .halt
.wrong: mov si, msg_wrong
        call hdload_puts
        mov ax, cx
        call hdload_hex16
        mov si, msg_wrong_tail
        call hdload_puts
.halt:  cli
        hlt
        jmp .halt

; hdload_uart: COM1 at 9600 bits per second, 8N1 (as boot/bios.inc's bios_uart_init).
;   in:  nothing
;   out: nothing
hdload_uart:
        push ax
        push dx
        mov dx, COM1 + 1
        xor al, al
        out dx, al
        mov dl, (COM1 + 3) & 0xFF
        mov al, 0x80
        out dx, al
        mov dl, COM1 & 0xFF
        mov al, 12
        out dx, al
        inc dx
        xor al, al
        out dx, al
        mov dl, (COM1 + 3) & 0xFF
        mov al, 0x03
        out dx, al
        pop dx
        pop ax
        ret

; hdload_putc: one character on COM1.
;   in:  AL = the character
;   out: nothing
hdload_putc:
        push ax
        push dx
        mov ah, al
        mov dx, COM1 + UART_LSR
.wait:  in al, dx
        test al, UART_LSR_THRE
        jz .wait
        mov dl, COM1 & 0xFF
        mov al, ah
        out dx, al
        pop dx
        pop ax
        ret

; hdload_puts: a zero-terminated string on COM1.
;   in:  DS:SI = the string
;   out: nothing
hdload_puts:
        push ax
        push si
.next:  lodsb
        test al, al
        jz .done
        call hdload_putc
        jmp .next
.done:  pop si
        pop ax
        ret

; hdload_hex16: a word as four hex digits on COM1.
;   in:  AX = the word
;   out: nothing
hdload_hex16:
        push ax
        mov al, ah
        call hdload_hex8
        pop ax
        jmp hdload_hex8

; hdload_hex8: a byte as two hex digits on COM1.
;   in:  AL = the byte
;   out: nothing
hdload_hex8:
        push ax
        push cx
        mov ah, al
        mov cl, 4
        shr al, cl
        call .digit
        mov al, ah
        and al, 0x0F
        call .digit
        pop cx
        pop ax
        ret
.digit: add al, '0'
        cmp al, '9'
        jbe .put
        add al, 'A' - '9' - 1
.put:   jmp hdload_putc

msg_drive           db 13, 10, "hdload: drive ", 0
msg_ds              db "h, ds ", 0
msg_es              db ", es ", 0
msg_newline         db 13, 10, 0
msg_ok              db "hdload: ", 0
msg_ok_tail         db "h blocks ok", 13, 10, 0
msg_wrong           db "hdload: block ", 0
msg_wrong_tail      db "h wrong", 13, 10, 0
