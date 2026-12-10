; user/login/screen.inc: the login screen's picture: its layout, what is drawn where, and what a click lands on.
;
; Job: draw the login screen in perdiaOS's own look (decided 2026-12-10, PLAN.md, "the desktop's look is dark and
; modern"): perdia night's palette as the kernel loads it (lib/palette.inc: 0 the background, 8 lines, 7 text, 15
; bright text, 14 the accent, 9 an error), a dot grid on the background, and in the middle a CARD: a flat dark panel
; with a thin line border, rounded corners and a soft shadow, holding the user's initial in an accent circle, the
; name, the password field, the choice of session (two buttons side by side, the chosen one filled with the accent),
; a line for a message, the "Log in" button and a "Console" link. The focused part has a bright ring (the field: an
; accent border and the caret). Every box is a constant of this file; texts sit on x a multiple of 8, so a glyph is
; one byte of a scan line (user/login/draw.inc).
;   lg_draw_all       the whole screen (when /dev/fb0 gives it: FB_EV_ACQUIRE)
;   lg_draw_parts     the parts that change (a key, a click)
;   lg_hit            the part under a point
; The parts are numbered (LG_PART_*): the focus moves through the first four with Tab.

LG_C_BG             equ 0               ; perdia night's roles (lib/palette.inc)
LG_C_LINE           equ 8
LG_C_TEXT           equ 7
LG_C_BRIGHT         equ 15
LG_C_ACCENT         equ 14
LG_C_ERROR          equ 9
LG_C_PRESSED        equ 6               ; the button while it is held (the accent's darker teal)
LG_GRID_STEP        equ 8               ; the background's dots: every 8 pixels each way,
LG_GRID_DOT         equ 0x80            ;   the leftmost pixel of each byte
LG_SHADOW           equ 6               ; the card's shadow: this far right and down
LG_RING             equ 2               ; a focus ring: this far outside its part
LG_CARD_X           equ 176
LG_CARD_Y           equ 104
LG_CARD_W           equ 288
LG_CARD_H           equ 272
LG_MIDDLE           equ 320             ; the screen's middle, where the name is centred
LG_AVATAR_X         equ 300             ; the circle (32 x 32) and the initial in it (centred at x 316)
LG_AVATAR_Y         equ 124
LG_INITIAL_X        equ 312
LG_INITIAL_Y        equ 132
LG_NAME_Y           equ 164
LG_COMMENT_Y        equ 184
LG_FIELD_TEXT_X     equ 208             ; the password field's first character
LG_FIELD_TEXT_Y     equ 217
LG_CARET_W          equ 2
LG_SESSION_LABEL_X  equ 200
LG_SESSION_LABEL_Y  equ 253
LG_MESSAGE_X        equ 200
LG_MESSAGE_Y        equ 286
LG_COMMENT_MAX      equ 30

LG_PART_PASSWORD    equ 0               ; the parts, in Tab's order:
LG_PART_SESSION     equ 1
LG_PART_LOGIN       equ 2
LG_PART_CONSOLE     equ 3
LG_FOCUS_PARTS      equ 4
LG_PART_TILING      equ 4               ;   and the two halves of the session's choice, for a click
LG_PART_DESKTOP     equ 5
LG_PART_NONE        equ 0xFF
LG_SESSION_TILING   equ 0               ; the sessions, in lg_sessions' order
LG_SESSION_DESKTOP  equ 1

        section .rodata
lg_screen_box       dw 0, 0, LG_WIDTH, LG_HEIGHT
lg_card_box         dw LG_CARD_X, LG_CARD_Y, LG_CARD_W, LG_CARD_H
lg_shadow_box       dw LG_CARD_X + LG_SHADOW, LG_CARD_Y + LG_SHADOW, LG_CARD_W, LG_CARD_H
lg_field_box        dw 200, 212, 240, 26
lg_field_inside     dw 201, 213, 238, 24
lg_tiling_box       dw 272, 248, 80, 26
lg_desktop_box      dw 356, 248, 80, 26
lg_login_box        dw 200, 310, 240, 28
lg_console_box      dw 280, 346, 80, 24
lg_message_box      dw LG_MESSAGE_X, LG_MESSAGE_Y, 240, 16
; The parts a click may land on: each box, and the part it is.
lg_hits             db LG_PART_PASSWORD, LG_PART_TILING, LG_PART_DESKTOP, LG_PART_LOGIN, LG_PART_CONSOLE
lg_hit_boxes        dw lg_field_box, lg_tiling_box, lg_desktop_box, lg_login_box, lg_console_box
LG_HITS             equ 5
; The texts.
lg_session_label    db "Session", 0
lg_tiling_text      db "Tiling", 0
lg_desktop_text     db "Desktop", 0
lg_login_text       db "Log in", 0
lg_console_text     db "Console", 0
lg_placeholder      db "Password", 0
; The sessions' names, as /etc/passwd and /bin/wm's "-s" name them, in LG_SESSION_* order.
lg_session_tiling   db "tiling", 0
lg_session_desktop  db "desktop", 0
lg_sessions         dw lg_session_tiling, lg_session_desktop
lg_session_buttons  dw lg_tiling_box, lg_desktop_box
lg_session_texts    dw lg_tiling_text, lg_desktop_text
lg_session_text_x   dw 288, 368

; The pictures: the pointer's arrow (12 x 19: a dark outline, bright inside) and the circle behind the initial.
lg_arrow:
        LG_LAYER LG_C_BG, 19, 0, 0, lg_arrow_b0
        LG_LAYER LG_C_BRIGHT, 16, 0, 2, lg_arrow_w0
        db LG_ART_END
lg_avatar:
        LG_LAYER LG_C_ACCENT, 32, 0, 0, lg_avatar_a0
        LG_LAYER LG_C_ACCENT, 32, 16, 0, lg_avatar_a1
        db LG_ART_END
lg_arrow_b0:
        dw 0x8000, 0xC000, 0xA000, 0x9000, 0x8800, 0x8400, 0x8200, 0x8100
        dw 0x8080, 0x8040, 0x8020, 0x81F0, 0x8900, 0x9900, 0xA480, 0xC480
        dw 0x8240, 0x0240, 0x0180
lg_arrow_w0:
        dw 0x4000, 0x6000, 0x7000, 0x7800, 0x7C00, 0x7E00, 0x7F00, 0x7F80
        dw 0x7FC0, 0x7E00, 0x7600, 0x6600, 0x4300, 0x0300, 0x0180, 0x0180
lg_avatar_a0:
        dw 0x0007, 0x003F, 0x00FF, 0x03FF, 0x07FF, 0x0FFF, 0x1FFF, 0x1FFF
        dw 0x3FFF, 0x3FFF, 0x7FFF, 0x7FFF, 0x7FFF, 0xFFFF, 0xFFFF, 0xFFFF
        dw 0xFFFF, 0xFFFF, 0xFFFF, 0x7FFF, 0x7FFF, 0x7FFF, 0x3FFF, 0x3FFF
        dw 0x1FFF, 0x1FFF, 0x0FFF, 0x07FF, 0x03FF, 0x00FF, 0x003F, 0x0007
lg_avatar_a1:
        dw 0xE000, 0xFC00, 0xFF00, 0xFFC0, 0xFFE0, 0xFFF0, 0xFFF8, 0xFFF8
        dw 0xFFFC, 0xFFFC, 0xFFFE, 0xFFFE, 0xFFFE, 0xFFFF, 0xFFFF, 0xFFFF
        dw 0xFFFF, 0xFFFF, 0xFFFF, 0xFFFE, 0xFFFE, 0xFFFE, 0xFFFC, 0xFFFC
        dw 0xFFF8, 0xFFF8, 0xFFF0, 0xFFE0, 0xFFC0, 0xFF00, 0xFC00, 0xE000

        section .bss
lg_focus            resb 1              ; the focused part (LG_PART_PASSWORD ... LG_PART_CONSOLE)
lg_pressed          resb 1              ; the part a button of the mouse went down on, or LG_PART_NONE
lg_session          resb 1              ; the session chosen (LG_SESSION_*)
lg_message          resw 1              ; the message shown under the session, or 0
lg_typed_length     resw 1
lg_typed            resb PW_PASS_MAX + 1    ; the password typed
lg_stars            resb PW_PASS_MAX + 1    ; and as it is shown
lg_name             resb PW_NAME_MAX + 1
lg_comment          resb LG_COMMENT_MAX + 1
lg_initial          resb 2              ; the name's first letter, in capitals
lg_ring_box         resb lg_box_t_size  ; a focus ring's box (lg_ring)

        section .text

; lg_draw_all: the whole screen: the dot grid, the card and its shadow, what never changes on it, then the parts.
;   in:  nothing
;   out: nothing
lg_draw_all:
        pusha
        call lg_ptr_hide
        mov si, lg_screen_box
        mov al, LG_C_BG
        call lg_fill
        mov si, lg_piece                ; the dots: one scan line in LG_GRID_STEP, a dot in each byte
        mov word [si + lg_box_t.x], 0
        mov word [si + lg_box_t.w], LG_WIDTH
        mov word [si + lg_box_t.h], 1
        xor bx, bx
.dots:  mov [si + lg_box_t.y], bx
        mov ax, (LG_GRID_DOT << 8) | LG_C_LINE
        call lg_fill_pattern
        add bx, LG_GRID_STEP
        cmp bx, LG_HEIGHT
        jb .dots
        mov si, lg_shadow_box
        mov al, LG_C_BG
        call lg_round_fill              ; the shadow: the dots gone under the card's lower right
        mov si, lg_card_box
        call lg_round_fill
        mov al, LG_C_LINE
        call lg_round_frame
        mov ax, LG_AVATAR_X
        mov bx, LG_AVATAR_Y
        mov si, lg_avatar
        call lg_art
        mov si, lg_initial
        mov ax, LG_INITIAL_X
        mov bx, LG_INITIAL_Y
        mov dl, LG_C_BG
        call lg_text
        mov si, lg_name
        mov bx, LG_NAME_Y
        mov dl, LG_C_BRIGHT
        call lg_centred
        mov si, lg_comment
        mov bx, LG_COMMENT_Y
        mov dl, LG_C_TEXT
        call lg_centred
        mov si, lg_session_label
        mov ax, LG_SESSION_LABEL_X
        mov bx, LG_SESSION_LABEL_Y
        call lg_text
        call lg_draw_parts
        popa
        ret

; lg_centred: a text centred on the screen's middle, on the byte nearest.
;   in:  SI = the text, BX = y, DL = the colour
;   out: nothing
lg_centred:
        push ax
        push cx
        call str_len                    ; CX = its length
        mov ax, LG_MIDDLE
        shl cx, 2
        sub ax, cx
        and ax, ~7
        call lg_text
        pop cx
        pop ax
        ret

; lg_draw_parts: the parts that change: the password field, the session's buttons, the message, "Log in" and
; "Console", each with its focus ring drawn or rubbed out.
;   in:  nothing
;   out: nothing
lg_draw_parts:
        pusha
        call lg_ptr_hide
        mov ah, LG_PART_PASSWORD        ; the field: an accent border when focused
        call lg_focus_colour            ; AL = bright when focused, else the background's
        cmp al, LG_C_BRIGHT
        mov al, LG_C_ACCENT
        je .field
        mov al, LG_C_LINE
.field: mov si, lg_field_box
        call lg_round_frame
        mov si, lg_field_inside
        mov al, LG_C_BG
        call lg_fill
        mov si, lg_placeholder
        mov dl, LG_C_LINE
        cmp word [lg_typed_length], 0
        jne .stars
        cmp byte [lg_focus], LG_PART_PASSWORD
        jne .text
.stars: mov si, lg_stars
        mov dl, LG_C_BRIGHT
.text:  mov ax, LG_FIELD_TEXT_X
        mov bx, LG_FIELD_TEXT_Y
        call lg_text
        cmp byte [lg_focus], LG_PART_PASSWORD
        jne .session
        mov ax, [lg_typed_length]
        shl ax, 3
        add ax, LG_FIELD_TEXT_X         ; the caret, after the last character
        mov cx, LG_CARET_W
        mov dx, LG_GLYPH_LINES
        mov bp, LG_C_ACCENT
        call lg_fill_at
.session:
        xor bx, bx                      ; BX = the session (its index, twice: the tables are of words)
.button:
        mov si, [lg_session_buttons + bx]
        mov al, LG_C_ACCENT             ; the chosen one: filled with the accent, its text dark,
        mov dl, LG_C_BG
        mov cx, bx
        shr cx, 1
        cmp cl, [lg_session]
        je .fill
        mov al, LG_C_BG                 ; the other: dark, a line border, its text plain
        mov dl, LG_C_TEXT
.fill:  call lg_round_fill
        cmp al, LG_C_BG
        jne .ring
        mov al, LG_C_LINE
        call lg_round_frame
.ring:  mov al, LG_C_BG                 ; a ring round the chosen one while the choice has the focus
        cmp cl, [lg_session]
        jne .no_ring
        mov ah, LG_PART_SESSION
        call lg_focus_colour
.no_ring:
        call lg_ring
        push si
        mov si, [lg_session_texts + bx]
        mov ax, [lg_session_text_x + bx]
        pop di
        push bx
        mov bx, [di + lg_box_t.y]
        add bx, (26 - LG_GLYPH_LINES) / 2
        call lg_text
        pop bx
        add bx, 2
        cmp bx, 4
        jb .button
        mov si, lg_message_box          ; the message
        mov al, LG_C_BG
        call lg_fill
        mov si, [lg_message]
        test si, si
        jz .login
        mov ax, LG_MESSAGE_X
        mov bx, LG_MESSAGE_Y
        mov dl, LG_C_ERROR
        call lg_text
.login: mov si, lg_login_box            ; "Log in": the accent (darker while held), its ring
        mov al, LG_C_ACCENT
        cmp byte [lg_pressed], LG_PART_LOGIN
        jne .up
        mov al, LG_C_PRESSED
.up:    call lg_round_fill
        mov ah, LG_PART_LOGIN
        call lg_focus_colour
        call lg_ring
        mov si, lg_login_text
        mov ax, 296
        mov bx, 316
        mov dl, LG_C_BG
        call lg_text
        mov si, lg_console_box          ; "Console": a quiet link, in the accent when focused
        mov al, LG_C_BG
        call lg_fill
        mov dl, LG_C_LINE
        cmp byte [lg_focus], LG_PART_CONSOLE
        jne .link
        mov dl, LG_C_ACCENT
.link:  mov si, lg_console_text
        mov ax, 292 & ~7
        mov bx, 350
        call lg_text
        popa
        ret

; lg_focus_colour: the colour of a part's focus ring: bright when it has the focus, else the background's.
;   in:  AH = the part
;   out: AL = the colour
lg_focus_colour:
        mov al, LG_C_BRIGHT
        cmp ah, [lg_focus]
        je .done
        mov al, LG_C_BG
.done:  ret

; lg_ring: a ring LG_RING pixels outside a box.
;   in:  SI = the box, AL = the colour
;   out: nothing
lg_ring:
        pusha
        mov di, lg_ring_box
        mov bx, [si + lg_box_t.x]
        sub bx, LG_RING
        mov [di + lg_box_t.x], bx
        mov bx, [si + lg_box_t.y]
        sub bx, LG_RING
        mov [di + lg_box_t.y], bx
        mov bx, [si + lg_box_t.w]
        add bx, 2 * LG_RING
        mov [di + lg_box_t.w], bx
        mov bx, [si + lg_box_t.h]
        add bx, 2 * LG_RING
        mov [di + lg_box_t.h], bx
        mov si, di
        call lg_round_frame
        popa
        ret

; lg_hit: the part under a point.
;   in:  AX = x, BX = y
;   out: CF clear and AL = the part (LG_PART_*); CF set when the point is on none
lg_hit:
        push cx
        push si
        push di
        xor di, di
.next:  mov si, [lg_hit_boxes + di]
        mov cx, ax
        sub cx, [si + lg_box_t.x]
        jb .miss
        cmp cx, [si + lg_box_t.w]
        jae .miss
        mov cx, bx
        sub cx, [si + lg_box_t.y]
        jb .miss
        cmp cx, [si + lg_box_t.h]
        jae .miss
        shr di, 1
        mov al, [lg_hits + di]
        clc
        jmp .done
.miss:  add di, 2
        cmp di, 2 * LG_HITS
        jb .next
        stc
.done:  pop di
        pop si
        pop cx
        ret
