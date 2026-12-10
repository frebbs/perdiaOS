; user/wm/ansi.inc: ANSI escape sequences in the window server's terminals.
;
; Job: make a terminal window behave like a UNIX terminal, as the kernel's console does (kernel/ansi.inc, which this
; is lifted from). A program changes colours, clears the screen or moves the
; cursor by writing ESCAPE SEQUENCES: the byte ESC (1Bh), "[", numbers separated by ";", and a final letter. The
; same sequences work on the console. Understood here:
;   ESC [ <n> ; ... m     colours and brightness (SGR): 0 normal, 1 bright, 22 not bright, 30-37 foreground,
;                         39 default foreground, 40-47 background, 49 default background, 90-97 a bright
;                         foreground, 100-107 a bright background
;   ESC [ 2 J             clear the screen (the cursor stays; send ESC [ H to move it home)
;   ESC [ <row> ; <col> H move the cursor (counting from 1; no numbers means the top left); "f" does the same
;   ESC [ ? n ; ... h / l set or reset xterm's private modes: 1000 (report the mouse's buttons), 1002 (and its
;                         drags), 1006 (in the SGR form); user/wm/term_mouse.inc reports them; others are ignored
;   ESC c                 a hard reset (xterm's RIS): the screen cleared, the cursor top left, the colours normal,
;                         the mouse's modes off
; Anything else that starts with ESC is read to its final letter and dropped, so it never shows as junk.
;
; ANSI numbers its colours black, red, green, yellow, blue, magenta, cyan, white, and perdiaOS's palette is in that
; order (lib/palette.inc), so a colour's number goes into the terminal's attribute byte as it is. What a sequence does to the screen is done by the terminal, user/wm/vt.inc. Each terminal reads
; its own sequences: the reader's state is kept in the terminal's record (vt_t), and these routines act on vt_this.

ASCII_ESC           equ 0x1B
ANSI_NORMAL         equ 0               ; the states of the reader
ANSI_ESCAPE         equ 1               ; ESC seen
ANSI_CSI            equ 2               ; ESC [ seen: reading numbers
ANSI_PRIVATE        equ 3               ; ESC [ ? seen: a private sequence's numbers (ESC [ ? 1000 h)
ANSI_MAX_PARAMS     equ VT_ANSI_PARAMS  ; (its room is in vt_t)
ATTR_FG_MASK        equ 0x07
ATTR_FG_BRIGHT      equ 0x08
ATTR_BG_MASK        equ 0x70
ATTR_BG_BRIGHT      equ 0x80

        section .text

; ansi_putc: one byte of output for the screen: shown, or taken as part of an escape sequence.
;   in:  AL = the byte
;   out: nothing
ansi_putc:
        push ax
        push bx
        push di
        mov di, [vt_this]               ; DI = the terminal, whose reader this is
        cmp byte [di + vt_t.ansi_state], ANSI_ESCAPE
        je .escape
        cmp byte [di + vt_t.ansi_state], ANSI_CSI
        je .csi
        cmp byte [di + vt_t.ansi_state], ANSI_PRIVATE
        je .csi
        cmp al, ASCII_ESC
        je .start
        call vt_putc
        jmp .done
.start: mov byte [di + vt_t.ansi_state], ANSI_ESCAPE
        jmp .done
.escape:
        cmp al, 'c'
        jne .not_ris
        call tm_reset                   ; ESC c: a hard reset
        jmp .reset
.not_ris:
        cmp al, '['
        jne .reset                      ; not a sequence we know: drop it
        mov byte [di + vt_t.ansi_state], ANSI_CSI
        mov byte [di + vt_t.ansi_count], 0
        mov word [di + vt_t.ansi_params], 0
        mov word [di + vt_t.ansi_params + 2], 0
        jmp .done
.csi:   cmp al, '0'
        jb .not_digit
        cmp al, '9'
        ja .not_digit
        sub al, '0'                     ; a digit: params[count] = params[count] * 10 + digit
        push cx
        mov cl, al                      ; CL = the digit (MUL below overwrites all of AX)
        mov bl, [di + vt_t.ansi_count]
        xor bh, bh
        mov al, [bx + di + vt_t.ansi_params]
        mov ah, 10
        mul ah                          ; AX = old * 10 (at most 2550: it fits)
        add al, cl
        adc ah, 0                       ; AH is not 0 when old * 10 + digit passed 255:
        jz .stored
        cmp byte [di + vt_t.ansi_state], ANSI_PRIVATE
        je .stored                      ; (a private mode's number keeps its low byte: 1000 is 1000 & 0xFF, as
                                        ; user/wm/term_mouse.inc compares it; TD-524)
        mov al, 255                     ; the number saturates (ESC[258J is ESC[255J, not ESC[2J)
.stored:
        mov [bx + di + vt_t.ansi_params], al
        pop cx
        jmp .done
.not_digit:
        cmp al, '?'
        jne .not_mark
        mov byte [di + vt_t.ansi_state], ANSI_PRIVATE
        jmp .done
.not_mark:
        cmp al, ';'
        jne .final
        cmp byte [di + vt_t.ansi_count], ANSI_MAX_PARAMS - 1
        jae .done
        inc byte [di + vt_t.ansi_count]
        jmp .done
.final: inc byte [di + vt_t.ansi_count]           ; the count of numbers, the last one included
        cmp byte [di + vt_t.ansi_state], ANSI_PRIVATE
        jne .public
        call tm_modes                   ; ESC [ ? ... h or l: the mouse's modes (user/wm/term_mouse.inc)
        jmp .reset
.public:
        cmp al, 'm'
        jne .not_m
        call ansi_sgr
        jmp .reset
.not_m: cmp al, 'J'
        jne .not_j
        cmp byte [di + vt_t.ansi_params], 2
        jne .reset
        call vt_clear_keep_cursor
        jmp .reset
.not_j: cmp al, 'H'
        je .move
        cmp al, 'f'
        jne .reset
.move:  call ansi_move
.reset: mov byte [di + vt_t.ansi_state], ANSI_NORMAL
.done:  pop di
        pop bx
        pop ax
        ret

; ansi_sgr: apply "ESC [ ... m": set the terminal's attribute from each number its reader holds.
;   in:  nothing (vt_this: its ansi_params, ansi_count)
;   out: nothing
ansi_sgr:
        push ax
        push bx
        push si
        mov bx, [vt_this]
        xor si, si
.next:  mov al, [bx + si + vt_t.ansi_params]
        mov ah, [bx + vt_t.attr]        ; AH = the attribute, changed below
        cmp al, 0
        jne .not_reset
        mov ah, ATTR_NORMAL
        jmp .store
.not_reset:
        cmp al, 1
        jne .not_bright
        or ah, ATTR_FG_BRIGHT
        jmp .store
.not_bright:
        cmp al, 22
        jne .not_normal
        and ah, ~ATTR_FG_BRIGHT & 0xFF
        jmp .store
.not_normal:
        cmp al, 39
        jne .not_fg_default
        and ah, ~ATTR_FG_MASK & 0xFF
        or ah, ATTR_NORMAL & ATTR_FG_MASK
        jmp .store
.not_fg_default:
        cmp al, 49
        jne .not_bg_default
        and ah, ATTR_FG_MASK | ATTR_FG_BRIGHT
        jmp .store
.not_bg_default:
        cmp al, 30
        jb .store
        cmp al, 37
        ja .not_fg
        sub al, 30
        and ah, ~ATTR_FG_MASK & 0xFF
        or ah, al
        jmp .store
.not_fg:
        cmp al, 40
        jb .store
        cmp al, 47
        ja .not_bg
        sub al, 40
.bg:    push cx
        mov cl, 4
        shl al, cl
        pop cx
        and ah, ATTR_FG_MASK | ATTR_FG_BRIGHT
        or ah, al
        jmp .store
.not_bg:
        cmp al, 90
        jb .store
        cmp al, 97
        ja .not_bright_fg
        sub al, 90                      ; 90-97: a bright foreground, whatever "bright" (1) says
        or al, ATTR_FG_BRIGHT
        and ah, ATTR_BG_MASK | ATTR_BG_BRIGHT
        or ah, al
        jmp .store
.not_bright_fg:
        cmp al, 100
        jb .store
        cmp al, 107
        ja .store
        sub al, 100                     ; 100-107: a bright background (a selection: black on the accent)
        or al, ATTR_FG_BRIGHT
        jmp .bg
.store: mov [bx + vt_t.attr], ah
        inc si
        mov ax, si
        cmp al, [bx + vt_t.ansi_count]
        jb .next
        pop si
        pop bx
        pop ax
        ret

; ansi_move: apply "ESC [ row ; col H": move the cursor (1-based; 0 or missing means 1).
;   in:  nothing (vt_this: its ansi_params)
;   out: nothing
ansi_move:
        push bx
        push dx
        mov bx, [vt_this]
        mov dh, [bx + vt_t.ansi_params]
        mov dl, [bx + vt_t.ansi_params + 1]
        test dh, dh
        jz .row_ok
        dec dh
.row_ok:
        test dl, dl
        jz .col_ok
        dec dl
.col_ok:
        call vt_set_cursor
        pop dx
        pop bx
        ret
