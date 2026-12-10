; kernel/drivers/kbd.inc: the keyboard, through the 8042 keyboard controller and IRQ 1.
;
; Job: turn the keyboard's scan codes into keys, without the BIOS. The keyboard tells the 8042 controller on the
; motherboard which key went down and which came up; the 8042 puts each byte in its output buffer, port 60h, and
; raises IRQ 1. Port 64h read is its status (bit 0: a byte is waiting in port 60h; bit 1: the controller has not yet
; taken the last byte written to it; bit 5: the byte came from the mouse port). kbd_irq takes each byte as it comes.
; The mouse's bytes come through the same port 60h with their own interrupt, IRQ 12 (kernel/drivers/mouse.inc): one
; routine, kbc_irq, serves both interrupts and gives each byte to the driver the status names; the controller's own
; commands go through kbc_command, and bytes for either device through kbd_send.
;
; SCAN CODES. On AT and PS/2 machines the 8042 translates what the keyboard sends into scan code SET 1, the XT's
; codes: a key going down sends its MAKE code (1Eh for A), coming up its BREAK code (the make code + 80h: 9Eh). Keys
; the 101-key keyboard added (the grey arrows, Home, End, Insert, Delete, right Ctrl and Alt, keypad Enter and /)
; send E0h first and then the code of the older key they copy (grey Up is E0 48h, keypad Up 48h). Inside this
; driver such a key is its code + 80h (grey Up is C8h) where the two must be told apart. Pause sends E1h and five
; more bytes, and is ignored; so are the false Shift codes (E0 2Ah, E0 36h) some keyboards wrap round grey keys.
;
; The driver keeps which modifiers are held (Shift, Ctrl, Alt: left and right apart) and the three locks (Caps Lock,
; Num Lock, Scroll Lock, each starting as the BIOS left it), and turns each key pressed into a KEY EVENT, stored in
; a ring buffer that kbd_poll reads without waiting. Decided 2026-12-10 (TD-113): the ring holds KBD_RING_SIZE
; (128) events, in the kernel's tables (KTAB_SEG), filled at the interrupt itself, so a long stay in the kernel (a
; floppy read, an animation) before the kernel's step takes them loses no key:
;   AL = the character in ASCII (US layout), or 0 for a key without one
;   AH = the key code: the key's set-1 make code without the E0h (so grey and keypad Up are both KBD_KEY_UP, 48h,
;        as the BIOS reports them), or KBD_KEY_VT1 + n - 1 for Alt+Fn (with Ctrl or Shift too, or not)
;   BL = the modifiers at that moment (KBD_MOD_*)
; Shift gives the upper row of each key; Caps Lock swaps the case of letters only; Ctrl turns a character from 40h
; up into a control character (Ctrl+C = 03h, as on a terminal). THE KEYPAD gives digits and "." while Num Lock is on,
; and the keys printed under them (Home, Up, PgUp, Left, Right, End, Down, PgDn, Insert, Delete) while it is off;
; Shift turns the other way for as long as it is held, as on a PC. Either way the event's key code is the key's own
; (keypad 8 is KBD_KEY_UP with "8", or KBD_KEY_UP with no character), as the BIOS reports it, so a reader that
; looks at the character first sees the digit. The grey keys (E0h) are never digits. Scroll Lock only switches its
; light: nothing in perdiaOS stops its output yet. Alt+F1..F12 are distinct events (KBD_KEY_VT1 to KBD_KEY_VT12)
; for switching terminals (PLAN.md, step 12), with Ctrl or Shift held too or not: Linux's console switches on Alt+Fn
; and X on Ctrl+Alt+Fn, and on an emulator the host's desktop takes Ctrl+Alt+Fn for its own consoles and never passes
; it on. Decided 2026-12-07: plain Alt+Fn switches too. Ctrl+Alt+Delete reboots the machine, warm, as a PC does.
;
; The lights are the keyboard's: the driver sends the keyboard command EDh ("set the lights") through port 60h,
; waits for its acknowledgement (FAh, which comes back as one more byte on IRQ 1), then the lights' byte
; (bit 0 Scroll Lock, bit 1 Num Lock, bit 2 Caps Lock), which is acknowledged in turn. The driver keeps the locks
; in those same bits (kbd_locks), and the BIOS keeps them four bits higher in its keyboard flags (0040:0017), so
; starting from the BIOS's state is one shift.
;
; Every key goes into the ring as an event and the driver decides nothing about it. Ctrl+C is not caught here: the
; terminal's ISIG path (tty_signal_key, kernel/tty.inc) turns the INTR character into SIGINT.
;
; Decided 2026-12-07: the BIOS's keyboard handler (int 9) is not called any more, so its buffer stays empty and
; int 16h is not used.

KBC_DATA            equ 0x60            ; the 8042's output buffer (read) and the keyboard's input (write)
KBC_STATUS_FULL     equ 0x01            ; status: a byte is waiting in port 60h
KBC_STATUS_AUX      equ 0x20            ; status: that byte came from the mouse port
KBD_IRQ             equ 1
KBC_FRAME_CS        equ 22              ; the interrupted CS, from SP in kbc_irq: above ES, DS, PUSHA's 8 words and IP
KBD_ACK             equ 0xFA            ; the keyboard's answer to a command
KBD_RESEND          equ 0xFE            ; the keyboard's "say that again"
KBD_PREFIX_E0       equ 0xE0
KBD_PREFIX_E1       equ 0xE1
KBD_PAUSE_REST      equ 2               ; bytes after an E1h that belong to it
KBD_BREAK           equ 0x80            ; set in a break code; in this driver's key numbers, the E0h prefix
KBD_CMD_LEDS        equ 0xED
KBD_LED_SCROLL      equ 0x01            ; the lights' byte, and kbd_locks: Scroll Lock,
KBD_LED_NUM         equ 0x02            ; Num Lock,
KBD_LED_CAPS        equ 0x04            ; Caps Lock
KBD_LED_ALL         equ KBD_LED_SCROLL | KBD_LED_NUM | KBD_LED_CAPS
KBD_SEND_TRIES      equ 0xFFFF          ; how long to wait for the 8042 to take a byte
KBD_RING_SIZE       equ 128             ; key events the ring holds (a power of two; in the kernel's tables)
KBD_EVENT_SIZE      equ 4               ; character, key code, modifiers, unused
KBD_TABLE_SIZE      equ 0x59            ; codes 00h-58h have a place in the character tables

; Make codes of the keys with a meaning of their own (and the key codes kbd_poll returns for them in AH).
KBD_KEY_ESC         equ 0x01
KBD_KEY_1           equ 0x02            ; 1-9 are 02h-0Ah (the window manager's workspace keys)
KBD_KEY_TAB         equ 0x0F
KBD_KEY_Q           equ 0x10
KBD_KEY_R           equ 0x13            ; (Alt+R: the launcher)
KBD_KEY_F           equ 0x21
KBD_KEY_SPACE       equ 0x39
KBD_KEY_LSHIFT      equ 0x2A
KBD_KEY_RSHIFT      equ 0x36
KBD_KEY_CTRL        equ 0x1D            ; right Ctrl is E0 1Dh
KBD_KEY_ALT         equ 0x38            ; right Alt is E0 38h
KBD_KEY_CAPS        equ 0x3A
KBD_KEY_NUM         equ 0x45
KBD_KEY_SCROLL      equ 0x46
KBD_KEY_ENTER       equ 0x1C
KBD_KEY_SLASH       equ 0x35            ; keypad / is E0 35h
KBD_KEY_F1          equ 0x3B            ; F1-F10 are 3Bh-44h
KBD_KEY_F10         equ 0x44
KBD_KEY_F11         equ 0x57
KBD_KEY_F12         equ 0x58
KBD_KEY_HOME        equ 0x47
KBD_KEY_UP          equ 0x48
KBD_KEY_PGUP        equ 0x49
KBD_KEY_LEFT        equ 0x4B
KBD_KEY_RIGHT       equ 0x4D
KBD_KEY_END         equ 0x4F
KBD_KEY_DOWN        equ 0x50
KBD_KEY_PGDN        equ 0x51
KBD_KEY_INSERT      equ 0x52
KBD_KEY_DELETE      equ 0x53
KBD_KEYPAD_FIRST    equ KBD_KEY_HOME    ; the keypad's keys with a digit: 47h (7) to 53h (.)
KBD_KEYPAD_LAST     equ KBD_KEY_DELETE
KBD_KEY_VT1         equ 0x80            ; Ctrl+Alt+F1; Ctrl+Alt+Fn is KBD_KEY_VT1 + n - 1, up to 8Bh

; The modifiers held (kbd_held: one bit per key) and those reported with each event (KBD_MOD_*).
KBD_HELD_LSHIFT     equ 0x01
KBD_HELD_RSHIFT     equ 0x02
KBD_HELD_LCTRL      equ 0x04
KBD_HELD_RCTRL      equ 0x08
KBD_HELD_LALT       equ 0x10
KBD_HELD_RALT       equ 0x20
KBD_MOD_SHIFT       equ 0x01
KBD_MOD_CTRL        equ 0x02
KBD_MOD_ALT         equ 0x04
KBD_MOD_CAPS        equ 0x08            ; Caps Lock is on
KBD_MOD_NUM         equ 0x10            ; Num Lock is on
BDA_KBD_FLAGS       equ 0x0017          ; the BIOS's keyboard flags (segment 0040h): bits 4-6 Scroll, Num, Caps Lock
BDA_KBD_LOCKS_SHIFT equ 4               ; ...which is the lights' byte shifted left 4

        section .rodata
; The character of each make code 00h-58h, without Shift and with it (0: none). 0Eh Backspace, 0Fh Tab, 1Ch Enter.
kbd_plain:
        db 0, ASCII_ESC, "1234567890-=", 8, 9                       ; 00h-0Fh
        db "qwertyuiop[]", 13, 0, "as"                              ; 10h-1Fh
        db "dfghjkl;'`", 0, "\zxcv"                                 ; 20h-2Fh
        db "bnm,./", 0, "*", 0, " ", 0, 0, 0, 0, 0, 0               ; 30h-3Fh (37h keypad *)
        db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "-", 0, 0, 0, "+", 0       ; 40h-4Fh (the keypad from 47h)
        db 0, 0, 0, 0, 0, 0, 0, 0, 0                                ; 50h-58h
kbd_shifted:
        db 0, ASCII_ESC, "!@#$%^&*()_+", 8, 9
        db "QWERTYUIOP{}", 13, 0, "AS"
        db 'DFGHJKL:"~', 0, "|ZXCV"
        db "BNM<>?", 0, "*", 0, " ", 0, 0, 0, 0, 0, 0
        db 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, "-", 0, 0, 0, "+", 0
        db 0, 0, 0, 0, 0, 0, 0, 0, 0

; The keypad's characters with Num Lock on, for make codes 47h-53h (- and + are the same either way).
kbd_keypad          db "789-456+1230."

; The lock keys and their bit in kbd_locks (and in the lights' byte).
kbd_lock_keys:
        db KBD_KEY_CAPS, KBD_LED_CAPS
        db KBD_KEY_NUM, KBD_LED_NUM
        db KBD_KEY_SCROLL, KBD_LED_SCROLL
kbd_lock_keys_end:

; The modifier keys: their number in this driver (E0h keys + 80h) and their bit in kbd_held.
kbd_modifier_keys:
        db KBD_KEY_LSHIFT, KBD_HELD_LSHIFT
        db KBD_KEY_RSHIFT, KBD_HELD_RSHIFT
        db KBD_KEY_CTRL, KBD_HELD_LCTRL
        db KBD_KEY_CTRL | KBD_BREAK, KBD_HELD_RCTRL
        db KBD_KEY_ALT, KBD_HELD_LALT
        db KBD_KEY_ALT | KBD_BREAK, KBD_HELD_RALT
kbd_modifier_keys_end:

; The function keys in order, for Ctrl+Alt+Fn.
kbd_function_keys:
        db KBD_KEY_F1, KBD_KEY_F1 + 1, KBD_KEY_F1 + 2, KBD_KEY_F1 + 3, KBD_KEY_F1 + 4
        db KBD_KEY_F1 + 5, KBD_KEY_F1 + 6, KBD_KEY_F1 + 7, KBD_KEY_F1 + 8, KBD_KEY_F10, KBD_KEY_F11, KBD_KEY_F12
kbd_function_keys_end:

        section .ktab
kbd_ring            resb KBD_RING_SIZE * KBD_EVENT_SIZE ; (KTAB_SEG: kernel/pm/gdt.inc)

        section .bss
kbd_head            resb 1              ; the next event kbd_poll takes
kbd_tail            resb 1              ; where kbd_irq puts the next one (head = tail: empty)
kbd_held            resb 1              ; KBD_HELD_* bits
kbd_locks           resb 1              ; the locks that are on: KBD_LED_* bits
kbd_prefix          resb 1              ; KBD_BREAK after an E0h, else 0
kbd_skip            resb 1              ; bytes still to drop (the rest of Pause)
kbd_led_due         resb 1              ; 1 while the keyboard has to acknowledge EDh before the lights' byte

        section .text

; kbd_init: take the keyboard over from the BIOS: the locks as the BIOS left them, our IRQ 1 handler, and the
; lights.
;   in:  nothing
;   out: nothing
kbd_init:
        push ax
        push bx
        push cx
        push dx
        push es
        mov ax, BDA_SEGMENT
        mov es, ax
        mov al, [es:BDA_KBD_FLAGS]
        pop es
        mov cl, BDA_KBD_LOCKS_SHIFT
        shr al, cl
        and al, KBD_LED_ALL
        mov [kbd_locks], al
        pushf
        cli
        mov al, KBD_IRQ
        mov bx, kbd_irq
        call pic_set_handler
.drain: in al, KBC_STATUS               ; drop what the BIOS left unread
        test al, KBC_STATUS_FULL
        jz .drained
        in al, KBC_DATA
        jmp .drain
.drained:
        mov al, KBD_IRQ
        call pic_unmask
        call kbd_set_lights
        popf
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; kbd_irq: IRQ 1's handler: the 8042 has a byte, which is the keyboard's unless the mouse's came first (kbc_irq).
;   in:  nothing (an interrupt)
;   out: nothing; every register kept
kbd_irq:
        pusha
        mov al, KBD_IRQ
; kbc_irq: what both of the 8042's interrupts do (IRQ 1, and the mouse's IRQ 12: kernel/drivers/mouse.inc): take the
; byte from the controller and give it to the driver the STATUS says it belongs to, not the one the interrupt's
; number suggests: the two devices share one buffer, and when a byte of each comes close together either handler
; can find the other's. DS may be anything (the interrupt can come while a program runs), so DS and ES are set to
; the kernel's data for the routines called. When the mouse's driver says a process waits for what the byte brought
; (CF from mouse_byte) and a program was interrupted, the handler returns through the timer's user hook
; (kernel/drivers/pit.inc: the scheduler's switch on the way back to ring 3), so that process runs now and not at
; the next tick.
;   in:  AL = the IRQ; PUSHA's registers on the stack, above the interrupt's frame
;   out: nothing; every register kept (it returns from the interrupt)
kbc_irq:
        push ds
        push es
        push ax
        mov ax, SEL_KDATA
        mov ds, ax
        mov es, ax
        cld
        in al, KBC_STATUS
        mov dh, al                      ; DH = the status, DL = the byte
        test al, KBC_STATUS_FULL
        jz .eoi                         ; nothing there after all
        in al, KBC_DATA
        mov dl, al
.eoi:   pop ax
        call pic_eoi
        mov al, dl
        test dh, KBC_STATUS_FULL
        jz .done
        test dh, KBC_STATUS_AUX
        jnz .mouse
        call kbd_byte
        jmp .done
.mouse: call mouse_byte
        jnc .done
        mov bx, sp
        test byte [ss:bx + KBC_FRAME_CS], RPL3
        jz .done                        ; the kernel was interrupted: it switches on its own way back to ring 3
        call [pit_user_hook]
.done:  pop es
        pop ds
        popa
        iret

; kbc_command: give the 8042 itself a command (port 64h), once it has taken the last byte written to it.
;   in:  AL = the command
;   out: nothing
kbc_command:
        call pm_kbc_wait                ; (kernel/pm/switch.inc)
        out KBC_COMMAND, al
        ret

; kbd_byte: one byte from the keyboard: a prefix, an answer to a command, a modifier, or a key.
;   in:  AL = the byte
;   out: nothing; AX, BX, CX, SI changed (kbd_irq keeps them)
kbd_byte:
        cmp byte [kbd_skip], 0
        je .not_pause
        dec byte [kbd_skip]
        ret
.not_pause:
        cmp al, KBD_ACK
        jne .not_ack
        jmp kbd_acknowledged
.not_ack:
        cmp al, KBD_RESEND
        je .done                        ; a lost light setting: the next lock key sets them again
        cmp al, KBD_PREFIX_E1
        jne .not_e1
        mov byte [kbd_skip], KBD_PAUSE_REST
        ret
.not_e1:
        cmp al, KBD_PREFIX_E0
        jne .code
        mov byte [kbd_prefix], KBD_BREAK
        ret
.code:  mov ah, al                      ; AH bit 7: a break code
        and al, ~KBD_BREAK & 0xFF
        or al, [kbd_prefix]             ; AL = the key's number in this driver
        mov byte [kbd_prefix], 0
        cmp al, KBD_KEY_LSHIFT | KBD_BREAK
        je .done                        ; a false Shift round a grey key
        cmp al, KBD_KEY_RSHIFT | KBD_BREAK
        je .done
        mov si, kbd_modifier_keys
.modifier:
        cmp si, kbd_modifier_keys_end
        jae .not_modifier
        cmp al, [si]
        je .held
        add si, 2
        jmp .modifier
.held:  mov bl, [si + 1]
        test ah, KBD_BREAK
        jnz .released
        or [kbd_held], bl
        ret
.released:
        not bl
        and [kbd_held], bl
        ret
.not_modifier:
        test ah, KBD_BREAK
        jnz .done                       ; other keys matter only as they go down
        mov si, kbd_lock_keys
.lock:  cmp al, [si]
        je .locked
        add si, 2
        cmp si, kbd_lock_keys_end
        jb .lock
        jmp .key
.locked:
        mov bl, [si + 1]
        xor [kbd_locks], bl             ; a lock key switches its lock and its light
        jmp kbd_set_lights
.key:   call kbd_event                  ; AX = the event, BL = the modifiers; CF set: none
        jc .done
        cmp ah, KBD_KEY_DELETE
        jne .put
        mov bh, bl
        and bh, KBD_MOD_CTRL | KBD_MOD_ALT
        cmp bh, KBD_MOD_CTRL | KBD_MOD_ALT
        jne .put
        jmp machine_reboot              ; Ctrl+Alt+Delete
.put:   call kbd_put
.done:  ret

; kbd_event: the key event for a key that went down.
;   in:  AL = the key's number in this driver (its make code, + 80h after an E0h)
;   out: CF clear, AL = the character (0: none), AH = the key code, BL = the modifiers (KBD_MOD_*); or CF set when
;        the key has no place in the tables (the Windows keys, codes past F12); CX, SI changed
kbd_event:
        call kbd_modifiers              ; BL
        mov ah, al
        and ah, ~KBD_BREAK & 0xFF       ; AH = the key code
        cmp ah, KBD_TABLE_SIZE
        jae .none
        test ah, ah
        jz .none                        ; 00h: the keyboard's error code
        mov si, kbd_plain
        test bl, KBD_MOD_SHIFT
        jz .lookup
        mov si, kbd_shifted
.lookup:
        test al, KBD_BREAK
        mov al, ah
        jz .table
        cmp al, KBD_KEY_ENTER           ; of the grey keys only keypad Enter and / have characters
        je .table
        cmp al, KBD_KEY_SLASH
        mov al, 0
        jne .ctrl
        mov al, '/'
        jmp .ctrl
.table: call kbd_keypad_digit           ; a keypad digit with Num Lock: AL = it
        jnc .ctrl
        mov cx, bx                      ; (keep BL: XLATB-like look-up through SI)
        mov bl, al
        xor bh, bh
        mov al, [si + bx]
        mov bx, cx
        test bl, KBD_MOD_CAPS
        jz .ctrl
        call kbd_swap_case
.ctrl:  test bl, KBD_MOD_CTRL
        jz .vt
        cmp al, '@'
        jb .vt
        and al, 0x1F                    ; Ctrl+letter: 01h-1Ah; Ctrl+[ \ ] ^ _ : 1Bh-1Fh
.vt:    test bl, KBD_MOD_ALT            ; Alt+Fn, Ctrl+Alt+Fn or Alt+Shift+Fn: a host's desktop takes Ctrl+Alt+Fn for
        jz .done                        ; its own consoles before an emulator sees it, and leaves the others alone
        mov si, kbd_function_keys       ; AH = KBD_KEY_VT1 + n - 1
.fkey:  cmp si, kbd_function_keys_end
        jae .done
        cmp ah, [si]
        je .switch
        inc si
        jmp .fkey
.switch:
        sub si, kbd_function_keys
        mov ax, si
        add al, KBD_KEY_VT1
        mov ah, al
        xor al, al
.done:  clc
        ret
.none:  stc
        ret

; kbd_keypad_digit: the keypad's digit or "." for a key, when Num Lock is on and Shift is not held, or the other
; way round.
;   in:  AL = the key's make code (not a grey key), BL = the modifiers (KBD_MOD_*)
;   out: CF clear and AL = the character; or CF set and AL unchanged (not a keypad key, or it acts as a cursor key)
kbd_keypad_digit:
        cmp al, KBD_KEYPAD_FIRST
        jb .no
        cmp al, KBD_KEYPAD_LAST
        ja .no
        push bx
        and bl, KBD_MOD_NUM | KBD_MOD_SHIFT
        jz .no_pop                      ; neither: the cursor keys
        cmp bl, KBD_MOD_NUM | KBD_MOD_SHIFT
        je .no_pop                      ; both: Shift turns Num Lock round
        xor bh, bh
        mov bl, al
        mov al, [kbd_keypad + bx - KBD_KEYPAD_FIRST]
        pop bx
        clc
        ret
.no_pop:
        pop bx
.no:    stc
        ret

; kbd_swap_case: Caps Lock's work: a letter to the other case; anything else unchanged.
;   in:  AL = a character
;   out: AL = the character, its case swapped if it is a letter
kbd_swap_case:
        push ax
        or al, 0x20                     ; lower case, if it is a letter at all
        cmp al, 'a'
        jb .not_letter
        cmp al, 'z'
        ja .not_letter
        pop ax
        xor al, 0x20                    ; upper and lower case differ in bit 5 only
        ret
.not_letter:
        pop ax
        ret

; kbd_modifiers: the modifiers held now, as reported with an event.
;   in:  nothing
;   out: BL = KBD_MOD_* bits
kbd_modifiers:
        push ax
        mov al, [kbd_held]
        xor bl, bl
        test al, KBD_HELD_LSHIFT | KBD_HELD_RSHIFT
        jz .ctrl
        or bl, KBD_MOD_SHIFT
.ctrl:  test al, KBD_HELD_LCTRL | KBD_HELD_RCTRL
        jz .alt
        or bl, KBD_MOD_CTRL
.alt:   test al, KBD_HELD_LALT | KBD_HELD_RALT
        jz .caps
        or bl, KBD_MOD_ALT
.caps:  test byte [kbd_locks], KBD_LED_CAPS
        jz .num
        or bl, KBD_MOD_CAPS
.num:   test byte [kbd_locks], KBD_LED_NUM
        jz .done
        or bl, KBD_MOD_NUM
.done:  pop ax
        ret

; kbd_put: add an event to the ring; when the ring is full, the event is dropped (as a
; PC beeps and drops the key). Runs inside kbd_irq, with interrupts off.
;   in:  AL = the character, AH = the key code, BL = the modifiers
;   out: nothing
kbd_put:
        push bx
        push cx
        push si
        mov cl, [kbd_tail]
        mov ch, cl
        inc ch
        and ch, KBD_RING_SIZE - 1
        cmp ch, [kbd_head]
        je .full
        mov [kbd_tail], ch
        mov si, cx
        and si, 0x00FF
        shl si, 1
        shl si, 1                       ; SI = the event's offset (KBD_EVENT_SIZE = 4)
        push es
        push KTAB_SEG
        pop es
        mov [es:kbd_ring + si], ax
        mov [es:kbd_ring + si + 2], bl
        pop es
.full:  pop si
        pop cx
        pop bx
        ret

; kbd_poll: take the next key event if there is one; never waits.
;   in:  nothing
;   out: CF clear, AL = the character (0: none), AH = the key code, BL = the modifiers (KBD_MOD_*); or CF set (AX
;        and BL unchanged) when no key is waiting
kbd_poll:
        push cx
        push si
        pushf
        cli                             ; the ring must not change under us
        mov cl, [kbd_head]
        cmp cl, [kbd_tail]
        je .none
        mov si, cx
        and si, 0x00FF
        shl si, 1
        shl si, 1                       ; SI = the event's offset (KBD_EVENT_SIZE = 4)
        push es
        push KTAB_SEG
        pop es
        mov ax, [es:kbd_ring + si]
        mov bl, [es:kbd_ring + si + 2]
        pop es
        inc cl
        and cl, KBD_RING_SIZE - 1
        mov [kbd_head], cl
        popf
        pop si
        pop cx
        clc
        ret
.none:  popf
        pop si
        pop cx
        stc
        ret

; kbd_acknowledged: the keyboard has acknowledged a command; if it was "set the lights", send them now.
;   in:  nothing
;   out: nothing
kbd_acknowledged:
        cmp byte [kbd_led_due], 0
        je .done
        mov byte [kbd_led_due], 0
        push ax
        mov al, [kbd_locks]             ; the lights' byte
        call kbd_send
        pop ax
.done:  ret

; kbd_set_lights: start setting the keyboard's lights to match the locks: the command now, the lights' byte when the
; keyboard has acknowledged it (kbd_acknowledged).
;   in:  nothing
;   out: nothing
kbd_set_lights:
        push ax
        mov byte [kbd_led_due], 1
        mov al, KBD_CMD_LEDS
        call kbd_send
        pop ax
        ret

; kbd_send: write a byte to the keyboard through port 60h, once the 8042 has taken the last one (a while, not for
; ever: with no controller the byte is lost). After the controller's command D4h the byte goes to the mouse instead,
; and after 60h it is the controller's mode (kernel/drivers/mouse.inc).
;   in:  AL = the byte
;   out: nothing
kbd_send:
        push ax
        push cx
        mov ah, al
        mov cx, KBD_SEND_TRIES
.wait:  in al, KBC_STATUS
        test al, KBC_STATUS_BUSY
        loopnz .wait
        mov al, ah
        out KBC_DATA, al
        pop cx
        pop ax
        ret
