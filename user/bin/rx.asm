; user/bin/rx.asm: /bin/rx: receive files over the serial link, by YMODEM, into a file or a directory.

; Job: the receiving end of "perdia-link put" (tools/perdia_link.py; docs/LINK.md). "rx /tmp/notes.txt" makes the
; file (open with O_CREAT and O_TRUNC: only /tmp can be written today), opens /dev/ttyS0, which takes COM1 away from
; the console, and asks the sender for the file with "C". "rx /tmp" (a directory) takes a BATCH: every file the
; sender has, each made in the directory under the last part of the name its block 0 gives. Each block that arrives is checked: its first byte (SOH or
; STX), its number and that number's complement, and its CRC-16 (user/ymodem/ymodem.inc). A good block is written to
; the file and answered ACK; a block with any fault, or a silence of a second inside one, is answered NAK and comes
; again. Block 0 gives the file's length, so the last block's padding is not written. When the sender ends a file with
; EOT, rx answers, asks for the next file with "C", and takes block 0 again: another name (a batch), or the empty one
; that says there are no more. A file named on the command line takes one file: a second one is refused. Then it
; closes the serial device (COM1 is the console's again). It says "rx: <n> bytes into <path>" for each file.
; It gives up after YM_RETRIES faults or silences in a row, and stops at two CANs from the sender; either way it sends
; CANs itself, says why, and exits with status 1 (a file keeps what had arrived). A name block 0 gives that is empty,
; "." or ".." is refused ("rx: a file name that cannot be used").

EXIT_FAILURE        equ 1
RX_FLAGS            equ O_WRONLY | O_CREAT | O_TRUNC
RX_DIR_MAX          equ 120             ; a batch's path: the directory's, "/", the file's name,
RX_NAME_MAX         equ 100             ;   in rx_pathbuf (PATH_MAX bytes)

%include "user/libc/crt0.inc"

        section .rodata
rx_name             db "rx", 0
rx_usage            db "rx: usage: rx <file>|<directory>   (receive files over the serial link, by YMODEM)", 13, 10, 0
rx_msg_cancelled    db "rx: cancelled by the sender", 13, 10, 0
rx_msg_no_sender    db "rx: no sender answered", 13, 10, 0
rx_msg_errors       db "rx: too many bad blocks", 13, 10, 0
rx_msg_order        db "rx: a block came out of order", 13, 10, 0
rx_msg_bytes        db "rx: ", 0
rx_msg_into         db " bytes into ", 0
rx_msg_eol          db 13, 10, 0
rx_msg_more         db "rx: the sender has more files: name a directory to receive them all", 13, 10, 0
rx_msg_name         db "rx: a file name that cannot be used", 13, 10, 0

        section .bss
rx_path             resw 1              ; the command line's argument
rx_current          resw 1              ; the path of the file being received (rx_path, or in rx_pathbuf)
rx_batch            resb 1              ; 1 when the argument is a directory
rx_done             resb 1              ; 1 once a file has been received
rx_file             resw 1
rx_stat             resb stat_t_size
rx_pathbuf          resb PATH_MAX + 1
rx_expected         resb 1              ; the number of the next block
rx_sized            resb 1              ; 1 when block 0 gave a length
rx_errors           resw 1              ; faults in a row
rx_left             resw 2              ; bytes of the file still to come (when sized)
rx_written          resw 2              ; bytes written

        section .text

; main: rx <file>, or rx <directory>.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 2
        jne .usage
        mov bx, [si + 2]
        mov [rx_path], bx
        mov byte [rx_batch], 0
        mov cx, rx_stat
        call stat
        jc .named                       ; (a path that is not there: the file to make)
        mov ax, [rx_stat + stat_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        jne .named
        mov byte [rx_batch], 1          ; a directory: the files go into it, each under the name block 0 gives
.named: cmp byte [rx_batch], 0
        jne .line
        call rx_open_file               ; one file, named on the command line: made before the line is taken, so a
        jc .failed_early                ;   path that cannot be written is only an error message
.line:  call ym_open
        jc .failed_open
        call rx_header                  ; the first block 0
        jc .fail
.file:  cmp byte [ym_block + YM_HEAD], 0
        je .end                         ; an empty name: no more files
        cmp byte [rx_batch], 0
        je .have
        call rx_open_file               ; (a batch: the file is made when its name is known)
        jc .fail
.have:  call rx_parse_length
        mov al, YM_ACK                  ; block 0 is taken: now the data
        call ym_putc
        mov al, YM_CRC
        call ym_putc
        mov byte [rx_expected], 1
        call rx_data                    ; blocks 1 on, and EOT
        pushf
        push si
        mov bx, [rx_file]
        call close
        pop si
        popf
        jc .fail
        mov byte [rx_done], 1
        call rx_report
        call rx_next                    ; the next block 0
        cmp byte [rx_batch], 0
        jne .file
        cmp byte [ym_block + YM_HEAD], 0
        je .end
        mov si, rx_msg_more             ; a file's own name was given, and the sender has another
        jmp .fail
.end:   cmp byte [rx_batch], 0
        jne .ack
        cmp byte [rx_done], 0
        jne .ack
        mov bx, [rx_file]               ; (no file came: the one made early stays empty)
        call close
.ack:   mov al, YM_ACK                  ; the empty block 0
        call ym_putc
        call ym_close
        xor ax, ax
        ret
.fail:  call ym_cancel                  ; SI = what went wrong
        call ym_close
        call puts
        mov ax, EXIT_FAILURE
        ret
.failed_early:
        mov ax, EXIT_FAILURE            ; (rx_open_file has printed the error)
        ret
.failed_open:
        mov si, ym_device
        mov di, rx_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.usage: mov si, rx_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; rx_open_file: make the file block 0 names: the path given on the command line, or in a directory, the name's last
; part under it.
;   in:  block 0 at ym_block
;   out: CF clear, rx_file = the descriptor, rx_current = the path; or CF set and SI = the message to give up with
;        (an open's error has been printed)
rx_open_file:
        mov bx, [rx_path]
        cmp byte [rx_batch], 0
        je .open
        mov si, ym_block + YM_HEAD      ; the name's last part: what follows the last "/"
        mov bx, si
.find:  lodsb
        test al, al
        jz .found
        cmp al, '/'
        jne .find
        mov bx, si
        jmp .find
.found: mov si, rx_msg_name
        cmp byte [bx], 0
        je .bad                         ; no name
        cmp byte [bx], '.'
        jne .join
        cmp byte [bx + 1], 0
        je .bad                         ; "."
        cmp word [bx + 1], '.' + 0      ; ".." (a dot and the zero)
        je .bad
.join:  push bx                         ; the directory, "/", the name
        mov si, [rx_path]
        mov di, rx_pathbuf
        mov cx, RX_DIR_MAX
        call str_copy
        add di, cx
        mov byte [di], '/'
        inc di
        pop si
        mov cx, RX_NAME_MAX
        call str_copy
        mov bx, rx_pathbuf
.open:  mov [rx_current], bx
        mov cx, RX_FLAGS
        call open
        jc .failed
        mov [rx_file], ax
        clc
        ret
.failed:
        mov si, [rx_current]
        mov di, rx_name
        call complain
        mov si, rx_msg_eol + 2          ; (an empty message: complain said it)
.bad:   stc
        ret

; rx_report: say "rx: <n> bytes into <path>".
;   in:  rx_written, rx_current
;   out: nothing
rx_report:
        mov si, rx_msg_bytes
        call puts
        mov ax, [rx_written]
        mov dx, [rx_written + 2]
        xor cx, cx
        call put_udec32
        mov si, rx_msg_into
        call puts
        mov si, [rx_current]
        call puts
        mov si, rx_msg_eol
        jmp puts

; rx_header: ask for CRC blocks ("C") until block 0 comes.
;   in:  nothing
;   out: CF clear (block 0 is at ym_block, not yet answered); or CF set and SI = the message to give up with
rx_header:
        mov word [rx_errors], 0
.ask:   mov si, rx_msg_no_sender
        cmp word [rx_errors], YM_RETRIES
        jae .give_up
        inc word [rx_errors]
        mov al, YM_CRC
        call ym_putc
        call rx_block                   ; AL = its number
        jnc .got
        mov si, rx_msg_cancelled
        cmp ah, YM_CAN
        je .give_up
        jmp .ask                        ; nothing, or a bad block: ask again
.got:   test al, al
        jnz .ask
        clc
        ret
.give_up:
        stc
        ret

; rx_parse_length: block 0's fields: the name (it has been used), then its length in decimal, if there is one, into
; rx_left; the count of bytes written starts again.
;   in:  block 0 at ym_block
;   out: nothing
rx_parse_length:
        mov word [rx_written], 0
        mov word [rx_written + 2], 0
        mov si, ym_block + YM_HEAD
.name:  lodsb
        test al, al
        jnz .name
        xor ax, ax
        xor dx, dx
        mov byte [rx_sized], 0
.digit: mov cl, [si]
        sub cl, '0'
        cmp cl, 9
        ja .done
        mov byte [rx_sized], 1
        mov bx, 10
        call math_mul32                 ; DX:AX = DX:AX * 10 + the digit
        add al, cl
        adc ah, 0
        adc dx, 0
        inc si
        jmp .digit
.done:  mov [rx_left], ax
        mov [rx_left + 2], dx
        ret

; rx_data: take blocks 1, 2, ... into the file, until EOT.
;   in:  nothing
;   out: CF clear; or CF set and SI = the message to give up with
rx_data:
        mov word [rx_errors], 0
.next:  mov si, rx_msg_errors
        cmp word [rx_errors], YM_RETRIES
        jae .give_up
        call rx_block                   ; AL = its number, CX = its size
        jnc .block
        cmp ah, YM_EOT
        je .eot
        mov si, rx_msg_cancelled
        cmp ah, YM_CAN
        je .give_up
        inc word [rx_errors]            ; a bad block or a silence: again
        mov al, YM_NAK
        call ym_putc
        jmp .next
.block: mov word [rx_errors], 0
        cmp al, [rx_expected]
        je .new
        inc al
        cmp al, [rx_expected]
        je .ack                         ; the last block again (our ACK was lost): already written
        mov si, rx_msg_order
        jmp .give_up
.new:   call rx_write
        jc .give_up
        inc byte [rx_expected]
.ack:   mov al, YM_ACK
        call ym_putc
        jmp .next
.eot:   mov al, YM_ACK
        call ym_putc
        clc
        ret
.give_up:
        stc
        ret

; rx_write: write a block's bytes to the file: all of them, or, when the length is known, no more than are left.
;   in:  CX = the block's size; its bytes at ym_block + YM_HEAD
;   out: CF clear; or CF set and SI = the message (the error has been printed)
rx_write:
        cmp byte [rx_sized], 0
        je .write
        cmp word [rx_left + 2], 0
        jne .write
        cmp cx, [rx_left]
        jbe .write
        mov cx, [rx_left]               ; the last block: its padding is not the file's
.write: sub [rx_left], cx
        sbb word [rx_left + 2], 0
        add [rx_written], cx
        adc word [rx_written + 2], 0
        mov bx, [rx_file]
        mov dx, cx
        mov cx, ym_block + YM_HEAD
        call write
        jc .failed
        cmp ax, dx
        jne .full
        clc
        ret
.full:  mov ax, -ENOSPC                 ; a short write: the file system is full
.failed:
        mov si, [rx_path]
        mov di, rx_name
        call complain
        mov si, rx_msg_eol + 2          ; (an empty message: complain said it)
        stc
        ret

; rx_next: after EOT, ask for the next file ("C") and take its block 0: a name, or the empty one that says there are
; no more. A sender that has already stopped is not waited for long: the answer is then an empty name.
;   in:  nothing
;   out: block 0 at ym_block (a name, or empty: ym_block + YM_HEAD is zero)
rx_next:
        mov word [rx_errors], YM_RETRIES
.ask:   mov al, YM_CRC
        call ym_putc
        call rx_block
        jc .again
        test al, al
        jz .done                        ; (block 0, answered by the caller)
        xor ah, ah                      ; a data block again: not what was asked for
        jmp .next
.again: cmp ah, YM_EOT
        jne .next
        mov al, YM_ACK                  ; our ACK of the EOT was lost: the EOT came again
        call ym_putc
.next:  cmp ah, YM_CAN
        je .none
        dec word [rx_errors]
        jnz .ask
.none:  mov byte [ym_block + YM_HEAD], 0
.done:  ret

; rx_block: read one block from the line and check it.
;   in:  nothing
;   out: CF clear, AL = the block's number, CX = its size (its bytes at ym_block + YM_HEAD); or CF set and AH = YM_EOT
;        (the sender's end), YM_CAN (cancelled) or 0 (nothing came, or a bad block: what was left of it is skipped)
rx_block:
        push bx
        push di
        call .take
        pop di
        pop bx
        ret
.take:  call ym_getc
        jc .silent
        mov cx, YM_BLOCK
        cmp al, YM_SOH
        je .read
        mov cx, YM_BLOCK_1K
        cmp al, YM_STX
        je .read
        mov ah, al
        cmp al, YM_EOT
        je .stop
        cmp al, YM_CAN
        jne .bad
        call ym_is_cancel
        jnc .silent
        mov ah, YM_CAN
        stc
        ret
.read:  mov [ym_block], al
        push cx
        add cx, YM_HEAD - 1 + YM_TAIL
        mov di, ym_block + 1
        call ym_read
        pop cx
        jc .silent
        mov al, [ym_block + 1]
        mov ah, [ym_block + 2]
        not ah
        cmp al, ah
        jne .bad
        call ym_crc                     ; AX = the CRC of its bytes
        mov bx, cx
        xchg al, ah                     ; (sent high byte first)
        cmp ax, [ym_block + YM_HEAD + bx]
        jne .bad
        mov al, [ym_block + 1]
        clc
        ret
.bad:   call rx_skip
.silent:
        xor ah, ah
.stop:  stc
        ret

; rx_skip: after a bad block, read and drop bytes until the line is silent, so the NAK finds the sender listening.
;   in:  nothing
;   out: nothing
rx_skip:
        push ax
.next:  call ym_getc
        jnc .next
        pop ax
        ret

%include "user/ymodem/ymodem.inc"
%include "lib/crc16.inc"
%include "user/libc/libc.inc"
