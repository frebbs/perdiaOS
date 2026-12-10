; user/wm/request.inc: drawing a graphical window's requests: the records a program writes to /dev/win.
;
; Job: turn the drawing records of kernel/syscall/win_format.inc into pixels, inside one window. A program's write to
; /dev/win reaches the server as WIN_MSG_DRAW messages of whole records, which the kernel has checked already (a known
; operation, a size that fits it: kernel/fs/win.inc); win_draw goes through them: each record's coordinates are moved
; from the window's inside to the screen, its colour turned from a role into a palette colour, and it is drawn by the
; drawing library (user/wm/draw.inc, user/wm/shapes.inc) with the clip rectangle set to the window's inside, or to
; the part of it a WIN_REQ_CLIP record names, until the write's end (a write's first message carries
; WIN_MSG_FIRST: the clip starts again from the inside). So nothing a program sends can draw outside its window.
; Lifted from the kernel's former kernel/wm/request.inc. WIN_REQ_BITMAP's picture is drawn as text is, opaque, by the
; driver (gfx_draw_bitmap).
;
; WIN_REQ_INVALIDATE is the one request that draws nothing itself: the program says that a rectangle of its window
; is to be drawn again, as Windows' InvalidateRect or X11's XClearArea do; the server clears it and sends an expose
; that names it (wm_repair, user/wm/paint.inc), so a program has one place where it draws: its expose handler.
;
; A window that is not on the screen (another workspace shown, a fullscreen window over it, the console shown) has
; its records dropped: the window manager sends an expose when it shows the window again (user/wm/window.inc).
;
; The ROLES (decided 2026-12-07): background is the inside of every window (WM_WINDOW_BG, the terminals' black),
; text the terminals' grey, accent general:col.active_border, border general:col.inactive_border, so a program
; drawn with roles matches /etc/wm.conf's theme.

WIN_TEXT_COLOUR     equ 7               ; the text role: the terminals' grey

        section .rodata
; Each operation's routine and its shortest record, in WIN_REQ_* order from 1.
win_req_routines    dw win_req_fill, win_req_line, win_req_ellipse, win_req_ellipse, win_req_print, win_req_clip
                    dw win_req_invalidate, win_req_bitmap
                    dw win_req_act, win_req_place, win_req_icon     ; (the desktop's: user/wm/desk_req.inc)

        section .bss
win_req_rect        resb rect_t_size    ; win_req_invalidate's rectangle, on the screen

        section .text

; win_draw: a WIN_MSG_DRAW message: draw its records in their window, when the window is on the screen.
;   in:  SI = the message (win_msg_t, then the records)
;   out: nothing
win_draw:
        PROF_BEGIN PROF_GDRAW
        pusha
        mov bp, si
        add bp, [si + win_msg_t.size]   ; BP = the records' end
        test byte [si + win_msg_t.flags], WIN_MSG_FIRST
        pushf
        mov ax, [si + win_msg_t.id]
        lea dx, [si + win_msg_t_size]   ; DX = the first record
        call win_find                   ; SI = the window's record
        jc .gone
        mov al, [si + win_rec_t.wm]
        call win_inner_of
        popf
        jz .clip
        push si
        mov di, si
        add di, win_rec_t.clip
        mov si, win_inner
        mov cx, rect_t_size
        rep movsb                       ; a new write: its clip is the whole inside again
        pop si
.clip:  call wm_visible
        jc .hidden
        call occ_begin                  ; (what floating windows above it cover is not drawn: user/wm/occlude.inc)
        mov bx, si                      ; BX = the window's record
        lea si, [bx + win_rec_t.clip]   ; (the cursor stays: it is in a terminal's cells, never in this window)
        call draw_set_clip
        mov si, dx
.next:  cmp si, bp
        jae .drawn
        mov al, [si + win_req_t.size]
        xor ah, ah
        test ax, ax
        jz .drawn                       ; (the kernel never passes one: a guard against a loop)
        push ax
        mov dl, [si + win_req_t.op]
        dec dl
        cmp dl, WIN_REQ_OPS
        jae .skip
        xor dh, dh
        mov di, dx
        shl di, 1
        mov al, [si + win_req_t.colour]
        call win_colour
        call [win_req_routines + di]    ; (BX: the window's record, for a clip)
.skip:  pop ax
        add si, ax
        jmp .next
.drawn: call draw_clip_screen
        call occ_end
        jmp .done
.hidden:
        call desk_draw_hidden           ; (its drawing dropped; the desktop's requests are done all the same)
        jmp .done
.gone:  popf
.done:  popa
        PROF_END PROF_GDRAW
        PROF_END PROF_KEY               ; (a key to a graphical window is seen when its program has drawn)
        ret

; win_colour: a request's colour as one of the palette's: 0-15 as they are, a role (WIN_COLOUR_*) as the theme says.
;   in:  AL = the colour
;   out: AL = the palette's colour (0-15)
win_colour:
        cmp al, WIN_COLOUR_BACKGROUND
        jb .done
        cmp al, WIN_COLOUR_TEXT
        jb .background
        je .text
        cmp al, WIN_COLOUR_BORDER
        ja .other
        je .border
        mov al, [wm_col_active]
        ret
.border:
        mov al, [wm_col_inactive]
        ret
.background:
        mov al, WM_WINDOW_BG
        ret
.text:  mov al, WIN_TEXT_COLOUR
        ret
.other: and al, GFX_PALETTE_SIZE - 1
.done:  ret

; win_req_move: move a record's point (x, y at an offset in it) from the window's inside to the screen.
;   in:  SI = the record, BX = the point's offset in it
;   out: nothing
win_req_move:
        push ax
        mov ax, [win_inner + rect_t.x]
        add [si + bx], ax
        mov ax, [win_inner + rect_t.y]
        add [si + bx + 2], ax
        pop ax
        ret

; win_req_fill: WIN_REQ_FILL, a filled rectangle.
;   in:  SI = the record, AL = the colour
;   out: nothing
win_req_fill:
        push bx
        push si
        mov bx, win_req_t.x
        call win_req_move
        add si, bx
        call draw_fill
        pop si
        pop bx
        ret

; win_req_line: WIN_REQ_LINE, a line from (x, y) to (w, h).
;   in:  SI = the record, AL = the colour
;   out: nothing
win_req_line:
        push bx
        push si
        mov bx, win_req_t.w
        call win_req_move
        mov bx, win_req_t.x
        call win_req_move
        add si, bx
        call draw_segment
        pop si
        pop bx
        ret

; win_req_ellipse: WIN_REQ_ELLIPSE and WIN_REQ_FILL_ELLIPSE: an ellipse's outline, or filled.
;   in:  SI = the record, AL = the colour
;   out: nothing
win_req_ellipse:
        push ax
        push bx
        push si
        xor ah, ah
        cmp byte [si + win_req_t.op], WIN_REQ_FILL_ELLIPSE
        jne .outline
        inc ah
.outline:
        mov bx, win_req_t.x
        call win_req_move
        add si, bx
        call draw_ellipse
        pop si
        pop bx
        pop ax
        ret

; win_req_print: WIN_REQ_PRINT, text in the font: its cells from (x rounded down to a multiple of 8, y), in the
; colour on colour2; the record's bytes after its header are the characters.
;   in:  SI = the record, AL = the colour
;   out: nothing
win_req_print:
        pusha
        mov dl, al                      ; DL = the attribute: the colour, and colour2 as the background
        mov al, [si + win_req_t.colour2]
        call win_colour
        mov cl, ATTR_BG_SHIFT
        shl al, cl
        or dl, al
        mov bx, win_req_t.x
        call win_req_move
        mov ax, [si + win_req_t.x]
        and ax, ~(GFX_GLYPH_WIDTH - 1)
        mov bx, [si + win_req_t.y]
        mov cl, [si + win_req_t.size]
        xor ch, ch
        mov di, si
        add di, cx                      ; DI = just past the text, where its zero goes for a moment
        mov cl, [di]
        mov byte [di], 0
        add si, WIN_REQ_TEXT
        call draw_text
        mov [di], cl
        popa
        ret

; win_req_invalidate: WIN_REQ_INVALIDATE: this rectangle of the window (cut to its inside and to the write's clip
; rectangle) is damaged: clear it and send the program an expose that names it.
;   in:  SI = the record, BX = the window's record (win_rec_t)
;   out: nothing
win_req_invalidate:
        push ax
        push bx
        push si
        push di
        mov di, bx                      ; DI = the window's record
        mov bx, win_req_t.x
        call win_req_move
        add si, bx
        call draw_clipped               ; draw_x0 ... draw_y1: the rectangle cut to what the write may draw on
        jc .done
        mov si, win_req_rect
        mov ax, [draw_x0]
        mov [si + rect_t.x], ax
        neg ax
        add ax, [draw_x1]
        mov [si + rect_t.w], ax
        mov ax, [draw_y0]
        mov [si + rect_t.y], ax
        neg ax
        add ax, [draw_y1]
        mov [si + rect_t.h], ax
        call occ_end                    ; (wm_repair draws every window in the rectangle, each under its own
        call wm_repair                  ; floating windows; then this window's again)
        mov al, [di + win_rec_t.wm]
        call occ_begin
        lea si, [di + win_rec_t.clip]
        call draw_set_clip              ; (wm_repair draws with its own clip rectangle)
.done:  pop di
        pop si
        pop bx
        pop ax
        ret

; win_req_bitmap: WIN_REQ_BITMAP: a picture of one bit a pixel, from (x rounded down to a multiple of 8, y), w pixels
; wide (rounded up to whole bytes) and h rows high, its rows after the header: the 1s in the colour, the 0s in
; colour2. Like text's cells, it is drawn only when all of it is inside the clip rectangle, and not at all when
; the record does not hold all its rows.
;   in:  SI = the record, AL = the colour
;   out: nothing
win_req_bitmap:
        pusha
        mov bh, al                      ; BH = the attribute: the colour, and colour2 as the 0s'
        mov al, [si + win_req_t.colour2]
        call win_colour
        shl al, ATTR_BG_SHIFT
        or bh, al
        mov cx, [si + win_req_t.w]
        add cx, GFX_GLYPH_WIDTH - 1
        shr cx, DRAW_BYTE_SHIFT         ; CX = a row's bytes
        jz .done
        mov dx, [si + win_req_t.h]      ; DX = the rows
        test dx, dx
        jle .done
        cmp cx, WIN_REQ_MAX
        ja .done
        cmp dx, WIN_REQ_MAX
        ja .done
        mov ax, cx
        mul dl                          ; AX = the bytes of the picture (both at most 255)
        add ax, WIN_REQ_SIZE
        mov dl, [si + win_req_t.size]
        xor dh, dh
        cmp ax, dx
        ja .done                        ; the record is too short for its picture
        mov dx, [si + win_req_t.h]
        push bx
        mov bx, win_req_t.x
        call win_req_move
        pop bx
        and word [si + win_req_t.x], ~(GFX_GLYPH_WIDTH - 1)
        mov ax, [si + win_req_t.x]      ; wholly inside the clip rectangle?
        cmp ax, [draw_clip + rect_t.x]
        jl .done
        mov di, cx
        shl di, DRAW_BYTE_SHIFT
        add di, ax                      ; DI = its right edge
        mov ax, [draw_clip + rect_t.x]
        add ax, [draw_clip + rect_t.w]
        cmp di, ax
        jg .done
        mov ax, [si + win_req_t.y]
        cmp ax, [draw_clip + rect_t.y]
        jl .done
        mov di, ax
        add di, dx                      ; DI = its bottom edge
        mov ax, [draw_clip + rect_t.y]
        add ax, [draw_clip + rect_t.h]
        cmp di, ax
        jg .done
        push dx
        mov ax, GFX_LINE_BYTES
        mul word [si + win_req_t.y]
        pop dx
        mov di, [si + win_req_t.x]
        shr di, DRAW_BYTE_SHIFT
        add di, ax                      ; DI = its top-left byte in the planes
        add si, WIN_REQ_SIZE
        call occ_draw_bitmap            ; (gfx_draw_bitmap, less what floating windows above cover)
.done:  popa
        ret

; win_req_clip: WIN_REQ_CLIP: from here to the end of the write, draw only in this rectangle of the window (cut to
; its inside; an empty one draws nothing). It is kept in the window's record (.clip), as a write may come in several
; messages.
;   in:  SI = the record, BX = the window's record (win_rec_t)
;   out: nothing
win_req_clip:
        push ax
        push bx
        push si
        push di
        lea di, [bx + win_rec_t.clip]
        mov bx, win_req_t.x
        call win_req_move
        push si
        mov si, win_inner
        call draw_set_clip
        pop si
        add si, bx
        call draw_clipped               ; draw_x0 ... draw_y1: the rectangle cut to the inside
        jc .empty
        mov ax, [draw_x0]
        mov [di + rect_t.x], ax
        neg ax
        add ax, [draw_x1]
        mov [di + rect_t.w], ax
        mov ax, [draw_y0]
        mov [di + rect_t.y], ax
        neg ax
        add ax, [draw_y1]
        mov [di + rect_t.h], ax
        jmp .set
.empty: mov word [di + rect_t.w], 0
        mov word [di + rect_t.h], 0
.set:   mov si, di
        call draw_set_clip
        pop di
        pop si
        pop bx
        pop ax
        ret

