; user/bin/tx.asm: /bin/tx: send files over the serial link, by YMODEM.

; Job: the sending end of "perdia-link get" (tools/perdia_link.py; docs/LINK.md). "tx /etc/motd" opens the file (any
; file that can be read), learns its length (fstat), opens /dev/ttyS0, which takes COM1 away from the console, and
; waits for the receiver's "C". It sends block 0 (the file's name, without its directories, and its length in
; decimal), then the file in blocks of 1024 bytes (or one of 128 for a last piece that fits in it), the last block
; padded with 1Ah, each with its CRC-16 (user/ymodem/ymodem.inc), and waits for each block's ACK; a NAK or a silence
; of a second sends the block again, and after three failed tries a block of 1024 is sent as eight of 128 (and the
; rest of the file in blocks of 128). Then EOT. "tx a b c" sends a BATCH: after each file's EOT the receiver asks for
; the next block 0 with "C" and gets the next file's, and after the last file's an empty block 0. It closes the serial
; device (COM1 is the console's again) and says "tx: <n> bytes from <path>" for each file.
; It gives up after YM_RETRIES tries of one block, and stops at two CANs from the receiver; either way it sends CANs
; itself, says why, and exits with status 1.

EXIT_FAILURE        equ 1
DECIMAL             equ 10
TX_SAVE_SIZE        equ 1024            ; YM_BLOCK_1K (user/ymodem/ymodem.inc comes last, after the variables)
TX_SPLIT_AFTER      equ 3               ; failed tries of a 1024-byte block after which 128-byte blocks are used

%include "user/libc/crt0.inc"

        section .rodata
tx_name             db "tx", 0
tx_usage            db "tx: usage: tx <file>...   (send files over the serial link, by YMODEM)", 13, 10, 0
tx_msg_cancelled    db "tx: cancelled by the receiver", 13, 10, 0
tx_msg_no_receiver  db "tx: no receiver answered", 13, 10, 0
tx_msg_bytes        db "tx: ", 0
tx_msg_from         db " bytes from ", 0
tx_msg_eol          db 13, 10, 0

        section .bss
tx_path             resw 1              ; the file being sent
tx_args             resw 1              ; where the next file's name is in argv
tx_count            resw 1              ; files still to send after the one open
tx_isopen           resb 1
tx_file             resw 1
tx_chunk            resw 1              ; the bytes a block carries: 1024, or 128 after a split
tx_have             resw 1              ; the file's bytes in the block being sent
tx_save             resb TX_SAVE_SIZE    ; a block's data while it is sent again in pieces
tx_size             resw 2              ; the file's length (fstat)
tx_sent             resw 2              ; the file's bytes sent
tx_tries            resw 1
tx_number           resb 1              ; the next block's number
tx_digits           resb DECIMAL + 1
tx_stat             resb stat_t_size

        section .text

; main: tx <file>...: each file in turn, one batch.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 2
        jb .usage
        dec cx
        mov [tx_count], cx              ; the files to send
        lea ax, [si + 2]
        mov [tx_args], ax               ; the next one's place in argv
        mov word [tx_chunk], YM_BLOCK_1K
        call tx_open_next               ; the first file, before the line is taken: its error is only printed
        jc .exit_failed
        call ym_open
        jc .failed_open
        call tx_wait_c                  ; the receiver's first "C"
        jc .fail
.file:  call tx_header                  ; block 0
        jc .fail
        call tx_wait_c
        jc .fail
        call tx_data                    ; blocks 1 on
        jc .fail
        call tx_eot                     ; EOT, until it is answered
        jc .fail
        mov bx, [tx_file]
        call close
        mov byte [tx_isopen], 0
        call tx_report
        call tx_wait_c                  ; "C": the next block 0 is asked for
        jc .no_c
        cmp word [tx_count], 0
        je .last
        call tx_open_next               ; the next file
        jc .fail_quiet
        jmp .file
.no_c:  cmp word [tx_count], 0          ; a receiver that asks no more: the files are there all the same, unless some
        jne .fail                       ;   were still to send
        jmp .done
.last:  call tx_empty                   ; the empty block 0: no more files
        jc .fail
.done:  call ym_close
        xor ax, ax
        ret
.fail:  call ym_cancel                  ; SI = what went wrong
        call ym_close
        call puts
        jmp .exit_failed
.fail_quiet:
        call ym_cancel                  ; (the open's error has been printed)
        call ym_close
.exit_failed:
        cmp byte [tx_isopen], 0
        je .out
        mov bx, [tx_file]
        call close
.out:   mov ax, EXIT_FAILURE
        ret
.failed_open:
        mov si, ym_device
        mov di, tx_name
        call complain
        jmp .exit_failed
.usage: mov si, tx_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; tx_open_next: open the next file of the command line and learn its length.
;   in:  tx_args, tx_count
;   out: CF clear (tx_path, tx_file, tx_size set); or CF set (the error has been printed)
tx_open_next:
        mov bx, [tx_args]
        mov bx, [bx]
        mov [tx_path], bx
        add word [tx_args], 2
        dec word [tx_count]
        mov cx, O_RDONLY
        call open
        jc .failed
        mov [tx_file], ax
        mov byte [tx_isopen], 1
        mov bx, ax
        mov cx, tx_stat
        call fstat
        jc .failed_file
        mov ax, [tx_stat + stat_t.size]
        mov [tx_size], ax
        mov ax, [tx_stat + stat_t.size + 2]
        mov [tx_size + 2], ax
        mov word [tx_sent], 0
        mov word [tx_sent + 2], 0
        clc
        ret
.failed_file:
        push ax
        mov bx, [tx_file]
        call close
        mov byte [tx_isopen], 0
        pop ax
.failed:
        mov si, [tx_path]
        mov di, tx_name
        call complain
        stc
        ret

; tx_report: say "tx: <n> bytes from <path>".
;   in:  tx_sent, tx_path
;   out: nothing
tx_report:
        mov si, tx_msg_bytes
        call puts
        mov ax, [tx_sent]
        mov dx, [tx_sent + 2]
        xor cx, cx
        call put_udec32
        mov si, tx_msg_from
        call puts
        mov si, [tx_path]
        call puts
        mov si, tx_msg_eol
        jmp puts

; tx_wait_c: wait for the receiver's "C" (other bytes are passed over), at most YM_RETRIES seconds of silence.
;   in:  nothing
;   out: CF clear; or CF set and SI = the message to give up with
tx_wait_c:
        mov word [tx_tries], YM_RETRIES
.next:  call ym_getc
        jc .silent
        cmp al, YM_CRC
        je .done
        cmp al, YM_CAN
        jne .next
        call ym_is_cancel
        jnc .next
        mov si, tx_msg_cancelled
        stc
        ret
.silent:
        dec word [tx_tries]
        jnz .next
        mov si, tx_msg_no_receiver
        stc
        ret
.done:  clc
        ret

; tx_header: send block 0: the file's name (its last part) and a zero, its length in decimal and a zero, zeros.
;   in:  nothing
;   out: CF clear; or CF set and SI = the message to give up with
tx_header:
        mov di, ym_block + YM_HEAD
        mov cx, YM_BLOCK
        xor al, al
        rep stosb
        mov si, [tx_path]               ; the name: what follows the last "/"
        mov bx, si
.find:  lodsb
        test al, al
        jz .found
        cmp al, '/'
        jne .find
        mov bx, si
        jmp .find
.found: mov si, bx
        mov di, ym_block + YM_HEAD
        mov cx, YM_BLOCK / 2            ; (room left for the length)
        call str_copy
        add di, cx
        inc di                          ; past the name's zero
        mov ax, [tx_size]
        mov dx, [tx_size + 2]
        call tx_decimal
        xor al, al                      ; block number 0
        mov cx, YM_BLOCK
        jmp tx_block

; tx_decimal: a 32-bit number in decimal, written at DI.
;   in:  DX:AX = the number, DI = where
;   out: nothing
tx_decimal:
        push ax
        push bx
        push cx
        push dx
        push si
        mov si, tx_digits + DECIMAL
        mov bx, DECIMAL
.digit: call math_div32                 ; CX = the digit
        dec si
        add cl, '0'
        mov [si], cl
        mov cx, ax
        or cx, dx
        jnz .digit
.copy:  lodsb
        stosb
        cmp si, tx_digits + DECIMAL
        jb .copy
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; tx_data: send the file, a block at a time, until it ends. A block of 1024 bytes that is not taken after
; TX_SPLIT_AFTER tries is sent again as blocks of 128 (a line that loses bytes keeps the smaller ones whole more
; often), and so are the rest of the file's blocks.
;   in:  nothing
;   out: CF clear; or CF set and SI = the message to give up with
tx_data:
        mov byte [tx_number], 1
.next:  call tx_fill                    ; CX = the bytes read into the block
        jc .failed
        jcxz .done
        add [tx_sent], cx
        adc word [tx_sent + 2], 0
        mov [tx_have], cx
        call tx_send_data
        jnc .sent
        test si, si
        jnz .stop                       ; (SI = 0: the block is to be split)
        mov word [tx_chunk], YM_BLOCK
        call tx_split
        jc .stop
.sent:  inc byte [tx_number]
        jmp .next
.done:  clc
.stop:  ret
.failed:
        mov si, [tx_path]
        mov di, tx_name
        call complain
        mov si, tx_msg_eol + 2          ; (an empty message: complain said it)
        stc
        ret

; tx_send_data: pad the block just read (1Ah) and send it: 128 bytes when it fits, else 1024.
;   in:  CX = the bytes in the block, tx_number
;   out: as tx_block
tx_send_data:
        mov dx, cx
        mov cx, YM_BLOCK
        cmp dx, cx
        jbe .pad
        mov cx, YM_BLOCK_1K
.pad:   mov di, ym_block + YM_HEAD      ; the rest of the block: 1Ah
        add di, dx
        push cx
        sub cx, dx
        mov al, YM_PAD
        rep stosb
        pop cx
        mov al, [tx_number]
        jmp tx_block

; tx_split: the block of 1024 that was not taken, sent as blocks of 128, numbered on from tx_number. The block's data
; is copied to tx_save first, and each piece from there into the block (a block's CRC is written just after its data).
;   in:  tx_have = the bytes of the block that are the file's, the block in ym_block (padded to 1024)
;   out: CF clear, tx_number = the number of the last piece sent; or CF set and SI = the message to give up with
tx_split:
        mov si, ym_block + YM_HEAD
        mov di, tx_save
        mov cx, YM_BLOCK_1K / 2
        rep movsw
        mov dx, [tx_have]               ; DX = the bytes still to send
        xor bx, bx                      ; BX = the piece's offset
.piece: mov si, tx_save
        add si, bx
        mov di, ym_block + YM_HEAD
        mov cx, YM_BLOCK / 2
        rep movsw
        push bx
        push dx
        mov al, [tx_number]
        mov cx, YM_BLOCK
        call tx_block
        pop dx
        pop bx
        jc .stop
        add bx, YM_BLOCK
        cmp dx, YM_BLOCK
        jbe .done
        sub dx, YM_BLOCK
        inc byte [tx_number]            ; (the last piece's number stays: tx_data counts it)
        jmp .piece
.done:  clc
.stop:  ret

; tx_fill: read the file's next tx_chunk bytes (1024, or 128 after a split; fewer only at its end) into the block.
;   in:  nothing
;   out: CF clear and CX = the bytes (0 at the end); or CF set and AX = -errno
tx_fill:
        push bx
        push dx
        xor cx, cx
.more:  cmp cx, [tx_chunk]
        jae .done
        mov bx, [tx_file]
        mov dx, [tx_chunk]
        sub dx, cx
        push cx
        add cx, ym_block + YM_HEAD
        call read
        pop cx
        jc .out
        test ax, ax
        jz .done
        add cx, ax
        jmp .more
.done:  clc
.out:   pop dx
        pop bx
        ret

; tx_block: send a block until it is answered ACK: again on NAK or a second's silence, at most YM_RETRIES times.
; Other bytes are passed over (a "C" the receiver sent before the block arrived).
;   in:  AL = its number, CX = its size; its bytes at ym_block + YM_HEAD
;   out: CF clear; or CF set and SI = the message to give up with
tx_block:
        mov byte [ym_block], YM_SOH
        cmp cx, YM_BLOCK
        je .head
        mov byte [ym_block], YM_STX
.head:  mov [ym_block + 1], al
        not al
        mov [ym_block + 2], al
        mov bx, cx
        call ym_crc
        xchg al, ah                     ; the high byte first
        mov [ym_block + YM_HEAD + bx], ax
        add cx, YM_HEAD + YM_TAIL
        mov word [tx_tries], YM_RETRIES
.send:  mov bx, [ym_fd]
        push cx
        mov dx, cx
        mov cx, ym_block
        call write
        pop cx
.wait:  call ym_getc
        jc .again
        cmp al, YM_ACK
        je .done
        cmp al, YM_NAK
        je .again
        cmp al, YM_CAN
        jne .wait
        call ym_is_cancel
        jnc .wait
        mov si, tx_msg_cancelled
        stc
        ret
.again: dec word [tx_tries]
        jz .none
        cmp byte [ym_block], YM_STX
        jne .send
        cmp word [tx_tries], YM_RETRIES - TX_SPLIT_AFTER
        jne .send
        xor si, si                      ; a block of 1024 failed TX_SPLIT_AFTER times: SI = 0 asks for 128-byte blocks
        stc
        ret
.none:  mov si, tx_msg_no_receiver
        stc
        ret
.done:  clc
        ret

; tx_eot: send EOT until it is answered ACK.
;   in:  nothing
;   out: CF clear; or CF set and SI = the message to give up with
tx_eot:
        mov word [tx_tries], YM_RETRIES
.send:  mov al, YM_EOT
        call ym_putc
.wait:  call ym_getc
        jc .again
        cmp al, YM_ACK
        je .acked
        cmp al, YM_NAK
        je .again
        jmp .wait
.again: dec word [tx_tries]
        jnz .send
        mov si, tx_msg_no_receiver
        stc
        ret
.acked: clc
        ret

; tx_empty: send the empty block 0: no more files.
;   in:  nothing
;   out: CF clear; or CF set and SI = the message to give up with
tx_empty:
        mov di, ym_block + YM_HEAD
        mov cx, YM_BLOCK
        xor al, al
        rep stosb
        mov cx, YM_BLOCK
        jmp tx_block                    ; (AL = 0: block number 0)

%include "user/ymodem/ymodem.inc"
%include "lib/crc16.inc"
%include "user/libc/libc.inc"
