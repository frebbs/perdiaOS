; kernel/drivers/mouse.inc: the PS/2 mouse, through the 8042's second (auxiliary) port and IRQ 12.
;
; Job: find the mouse, set it up, and turn the bytes it sends into MOVEMENT PACKETS for whoever has asked for them
; (mouse_notify: the device /dev/mouse, kernel/fs/mouse.inc). docs/MOUSE.md has the whole path.
;
; THE SECOND PORT. The 8042 controller that serves the keyboard (kernel/drivers/kbd.inc) has, from the PS/2 on, a
; second serial port of the same kind for a pointing device. Its bytes arrive in the SAME output buffer, port 60h,
; and are told from the keyboard's by bit 5 of the status (port 64h, KBC_STATUS_AUX); they raise IRQ 12, on the
; second interrupt controller, where the keyboard's raise IRQ 1. Commands for the CONTROLLER go to port 64h
; (kbc_command): A8h switches the second port on, A7h off, 60h says "the next byte written to port 60h is your mode
; byte", D4h "the next byte written to port 60h is for the mouse" (without it the byte goes to the keyboard).
; Decided 2026-12-07: the mode byte is written whole (47h: both interrupts on, both ports clocked, scan codes
; translated to set 1, the system flag), not read and changed: the answer to "read the mode" comes through port 60h
; with nothing to tell it from a key's byte that arrives at the same moment.
;
; THE MOUSE answers every byte it is sent with FAh (acknowledge). FFh resets it: FAh, then its self-test's result
; AAh and its kind 00h; after a reset it sends nothing until told to (F4h, "enable data reporting"). F3h n sets how
; many packets a second it sends while it moves (10 to 200; here 60), E8h n its resolution (3: eight counts a
; millimetre), F2h asks its kind. While it reports, every movement or button change sends a PACKET of three bytes:
;   byte 0   bit 0 left button, bit 1 right, bit 2 middle (1: held); bit 3 always 1; bit 4 the sign of X, bit 5
;            the sign of Y; bits 6 and 7: X or Y overflowed (the count did not fit)
;   byte 1   the movement in X since the last packet, the low 8 bits of a 9-bit two's complement number whose sign
;            is byte 0's bit 4: positive is to the RIGHT
;   byte 2   the same for Y: positive is UP (away from the user), the opposite of the screen's rows
; THE WHEEL. Microsoft's IntelliMouse keeps the three bytes until it is sent the sample rates 200, 100 and 80 in a
; row (a "knock" no older driver would send); asked its kind after that, it says 3 instead of 0 and from then on
; sends a fourth byte: the wheel's movement, two's complement, positive when the wheel turns TOWARDS the user. A
; mouse without a wheel takes the three rates as rates and still says 0. The driver knocks, and uses what it gets.
;
; PACKETS ARE ASSEMBLED a byte an interrupt (mouse_byte). A byte can be lost (a full controller, a noisy cable), and
; then every later packet would be read a byte off: so the first byte of a packet must have bit 3 set, and a byte
; that comes MOUSE_GAP_TICKS or more after the one before starts a new packet whatever came before (the bytes of
; one packet follow each other within two milliseconds). A packet whose overflow bits are set is thrown away. While
; nobody has asked for packets (mouse_notify is 0) they are dropped as soon as they are whole.
;
; With no mouse (nothing answers the reset) the second port is switched off again, so that nothing can fill the
; controller's buffer with bytes no handler takes, and mouse_size stays 0: /dev/mouse then gives ENODEV. A mouse
; plugged in later is not found (TECH_DEBT.md, TD-250). A kernel assembled with -DPERDIA_TEST_NO_MOUSE takes the
; mouse for absent once it is set up and reporting (the test of that path on a machine whose mouse cannot be taken
; out, QEMU: if the port were left on, the first movement would stop the keyboard); one assembled
; with -DPERDIA_TEST_NO_WHEEL does not knock, for the test of three-byte packets with a mouse that has a wheel.

MOUSE_IRQ           equ 12
KBC_CMD_WRITE_MODE  equ 0x60            ; the controller's commands (port 64h): the next byte is the mode byte,
KBC_CMD_AUX_OFF     equ 0xA7            ;   switch the second port off,
KBC_CMD_AUX_ON      equ 0xA8            ;   and on,
KBC_CMD_WRITE_AUX   equ 0xD4            ;   the next byte is for the mouse
KBC_MODE            equ 0x47            ; the mode byte: IRQ 1, IRQ 12, the system flag, translation to set 1
MOUSE_CMD_RESET     equ 0xFF            ; the mouse's commands
MOUSE_CMD_REPORT    equ 0xF4            ; start sending packets
MOUSE_CMD_RATE      equ 0xF3            ; then: packets a second
MOUSE_CMD_ID        equ 0xF2            ; answer: its kind
MOUSE_CMD_RESOLUTION equ 0xE8           ; then: 0-3, counts a millimetre as a power of two
MOUSE_ACK           equ 0xFA
MOUSE_TEST_PASSED   equ 0xAA            ; the self-test's result after a reset
MOUSE_ID_WHEEL      equ 3               ; an IntelliMouse after the knock
MOUSE_RATE          equ 60              ; packets a second: more than a 286 redraws a pointer
MOUSE_RESOLUTION    equ 3               ; 8 counts a millimetre
MOUSE_SYNC          equ 0x08            ; byte 0: always 1
MOUSE_X_SIGN        equ 0x10
MOUSE_Y_SIGN        equ 0x20
MOUSE_OVERFLOW      equ 0xC0
MOUSE_BUTTONS       equ 0x07            ; left, right, middle
MOUSE_WAIT_TICKS    equ 60              ; jiffies to wait for an answer (a reset's self-test takes up to half a second)
MOUSE_GAP_TICKS     equ 3               ; a byte this many jiffies after the last starts a packet

        section .rodata
; What the mouse is sent after its reset, each byte acknowledged: the wheel's knock and "your kind?", whose answer
; is read at mouse_setup_id; then the rate, the resolution, and "report".
mouse_setup         db MOUSE_CMD_RATE, 200, MOUSE_CMD_RATE, 100, MOUSE_CMD_RATE, 80, MOUSE_CMD_ID
mouse_setup_id      db MOUSE_CMD_RATE, MOUSE_RATE, MOUSE_CMD_RESOLUTION, MOUSE_RESOLUTION, MOUSE_CMD_REPORT
mouse_setup_end:

        section .bss
        alignb 2
mouse_notify        resw 1              ; the routine given each whole packet (in an interrupt), or 0: dropped
mouse_stamp         resw 1              ; the jiffy (low word) of the last byte
mouse_size          resb 1              ; a packet's bytes: 3, 4 with a wheel; 0: no mouse
mouse_index         resb 1              ; how many bytes of the packet have come
mouse_packet        resb 4

        section .text

; mouse_init: switch the 8042's second port on and look for a mouse: reset it, knock for the wheel, set its rate and
; resolution, start it reporting, and take IRQ 12. Runs before the keyboard's driver starts (kbd_init), with IRQ 1
; and IRQ 12 still masked: answers are read by polling, and a key's byte that comes meanwhile is dropped.
;   in:  nothing (interrupts on: the waits count jiffies)
;   out: nothing (mouse_size says what was found)
mouse_init:
        pusha
        mov al, KBC_CMD_AUX_ON
        call kbc_command
        mov al, KBC_CMD_WRITE_MODE
        call kbc_command
        mov al, KBC_MODE
        call kbd_send                   ; (to port 60h: the controller takes it as its mode)
        mov al, MOUSE_CMD_RESET
        call mouse_command
        jc .absent
        call mouse_recv                 ; the self-test's result,
        jc .absent
        cmp al, MOUSE_TEST_PASSED
        jne .absent
        call mouse_recv                 ; and its kind (0)
        mov byte [mouse_size], 3
        mov si, mouse_setup
%ifdef PERDIA_TEST_NO_WHEEL
        mov si, mouse_setup_id          ; a test kernel: no knock, so any mouse stays one without a wheel
%endif
.next:  lodsb
        call mouse_command
        jc .absent
        cmp si, mouse_setup_id
        jne .more
        call mouse_recv                 ; its kind now: 3 when it understood the knock
        jc .absent
        cmp al, MOUSE_ID_WHEEL
        jne .more
        inc byte [mouse_size]           ; a fourth byte, the wheel
.more:  cmp si, mouse_setup_end
        jb .next
%ifdef PERDIA_TEST_NO_MOUSE
        jmp .absent                     ; a test kernel: a mouse left reporting, the worst one to give up on
%endif
        mov al, MOUSE_IRQ
        mov bx, mouse_irq
        call pic_set_handler
        call pic_unmask
        jmp .done
.absent:
        mov byte [mouse_size], 0
        mov al, KBC_CMD_AUX_OFF         ; nothing may fill the controller's buffer with bytes nobody reads
        call kbc_command
.done:  popa
        ret

; mouse_command: send the mouse a byte and wait for its acknowledgement.
;   in:  AL = the byte
;   out: CF clear when it answered FAh; CF set when it did not answer, or answered otherwise; AX changed
mouse_command:
        push ax
        mov al, KBC_CMD_WRITE_AUX
        call kbc_command
        pop ax
        call kbd_send
        call mouse_recv
        jc .done
        cmp al, MOUSE_ACK
        je .done                        ; (CF clear)
        stc
.done:  ret

; mouse_recv: wait for the mouse's next byte by looking at the controller (no interrupt takes it yet), for
; MOUSE_WAIT_TICKS at most. A byte from the keyboard is read and dropped.
;   in:  nothing (interrupts on)
;   out: CF clear and AL = the byte; or CF set when none came; AH changed
mouse_recv:
        push cx
        mov cx, [pit_jiffy_count]
.wait:  in al, KBC_STATUS
        test al, KBC_STATUS_FULL
        jz .none
        mov ah, al
        in al, KBC_DATA
        test ah, KBC_STATUS_AUX
        jnz .done                       ; (CF clear)
.none:  mov ax, [pit_jiffy_count]
        sub ax, cx
        cmp ax, MOUSE_WAIT_TICKS
        jb .wait
        stc
.done:  pop cx
        ret

; mouse_irq: IRQ 12's handler: the 8042 has a byte, which is the mouse's unless the keyboard's came first: the two
; share one handler, which looks at the status to tell (kbc_irq, kernel/drivers/kbd.inc).
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
mouse_irq:
        pusha
        mov al, MOUSE_IRQ
        jmp kbc_irq

; mouse_byte: one byte from the mouse (inside kbc_irq): the next of its packet; a whole packet is decoded and given
; to mouse_notify.
;   in:  AL = the byte (interrupts off, DS = ES = the kernel's segment)
;   out: CF set when mouse_notify asks for the process it woke to run at once; AX, BX, CX, DX, SI changed
mouse_byte:
        mov cx, [pit_jiffy_count]
        mov bx, cx
        sub bx, [mouse_stamp]
        mov [mouse_stamp], cx
        cmp bx, MOUSE_GAP_TICKS
        jb .next
        mov byte [mouse_index], 0       ; after a pause a packet starts, whatever was half read
.next:  mov bl, [mouse_index]
        xor bh, bh
        test bl, bl
        jnz .keep
        test al, MOUSE_SYNC
        jz .done                        ; not a packet's first byte: wait for one (CF clear)
.keep:  mov [mouse_packet + bx], al
        inc bx
        cmp bl, [mouse_size]
        jae .whole
        mov [mouse_index], bl
.none:  clc
.done:  ret
.whole: mov byte [mouse_index], 0
        mov si, [mouse_notify]
        test si, si
        jz .done                        ; nobody listens (CF clear)
        mov ax, [mouse_packet]          ; AL = the buttons and signs, AH = X's low byte
        test al, MOUSE_OVERFLOW
        jnz .none
        mov cl, ah
        xor ch, ch
        test al, MOUSE_X_SIGN
        jz .y
        dec ch                          ; CX = X, 9 bits made 16
.y:     mov dx, [mouse_packet + 2]      ; DL = Y's low byte, DH = the wheel (0 from a mouse without one)
        mov ah, dh
        xor dh, dh
        test al, MOUSE_Y_SIGN
        jz .tell
        dec dh
.tell:  and al, MOUSE_BUTTONS
        jmp si                          ; AL = the buttons, AH = the wheel, CX = X, DX = Y; it returns CF
