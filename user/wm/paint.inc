; user/wm/paint.inc: drawing the window manager's screen: windows, their borders, and the animations.
;
; Job: put the workspace shown on the screen with the drawing library (user/wm/draw.inc). The screen is the
; WALLPAPER under the bar (wm_background: a colour, or DRAW_WALLPAPER, which draw_fill and draw_corners paint as
; the dithered gradient of user/wm/wallpaper.inc; wallpaper_paint paints it in a rectangle, and fits what is round
; it wherever the rectangle is); every window shown is its tile: a BORDER of border_size pixels, the accent on the
; focused window (col.active_border: cyan) and the line colour on the others (col.inactive_border), rounded at the
; corners (rounding: the corners' pixels show the wallpaper), round the window's INSIDE: a terminal's cells drawn
; from its grid, or a graphical window's picture, drawn by its program.
; A fullscreen window has neither border nor rounding.
;
; NO FLICKER (decided 2026-12-07; docs/GUI.md, "Painting without flicker"). Nothing is painted twice, and nothing
; that is right already is painted at all:
;   - The server remembers each window's tile AS IT IS ON THE SCREEN (wm_painted). wm_paint_all, called after every
;     change of layout, draws a window whole only when its tile is not the one on the screen (it is new, moved,
;     resized, or was hidden); a window where it was keeps its pixels, and only its border is drawn again (the focus
;     may have moved). Opening a third window so leaves the first untouched.
;   - The wallpaper is painted only in the GAPS: the area under the bar less the windows' tiles (a region:
;     user/wm/region.inc), never under a window that is about to be drawn over it. It is anchored to the screen,
;     so each piece fits the pattern round it.
;   - A terminal's inside is not cleared: its cells are drawn opaque (user/wm/vga.inc), and only the SLACK round
;     them (the inside less the cells: a few pixels left, right and below) is filled. A graphical window's inside is
;     cleared once, when the window is drawn whole, and its program told to draw (WIN_EV_EXPOSE).
;   - wm_repair draws again ONE DAMAGED RECTANGLE of the screen: the background's part of it, the borders in it,
;     the terminals' cells in it, and for a graphical window that part cleared and an expose that names it. It is
;     what a program's WIN_REQ_INVALIDATE asks for its own window (user/wm/request.inc), and what whatever may
;     cover part of the screen for a while (a floating window, a pointer) calls when it goes.
; wm_paint_forget says that nothing on the screen is the server's any more (the console had it; an animation or a
; new configuration went over everything).
;
; ANIMATIONS (user/wm/anim.inc) show where windows go before they are painted there: wm_paint_all gathers what
; is about to change (a window opening, one closing, the windows that get another place) and plays their outlines,
; XORed into the picture that is still on the screen, for a tenth of a second; then it paints.
;
; Whoever calls these holds the cursor off with vt_freeze (they draw where it may be).

WM_WINDOW_BG        equ 0               ; the inside of a window: the terminal's black

        section .rodata
wm_screen           dw 0, 0, GFX_WIDTH, GFX_HEIGHT

        section .data
wm_desktop          dw 0, WM_BAR_HEIGHT, GFX_WIDTH, GFX_HEIGHT - WM_BAR_HEIGHT     ; the area under the bar,
wm_bar_area         dw 0, 0, GFX_WIDTH, WM_BAR_HEIGHT   ; and the bar (the desktop session has none: desk_session)

        section .bss
wm_painted          resb WM_MAX_WINDOWS * rect_t_size   ; each window's tile as it is on the screen (width 0: it is not)
wm_inside           resb rect_t_size    ; a window's inside: its tile less its border (wm_inside_of)
wm_cells            resb rect_t_size    ; a terminal's cells on the screen
wm_damage           resb rect_t_size    ; wm_repair's rectangle

        section .text

; wm_paint_forget: nothing on the screen is known to be a window's any more: the next wm_paint_all draws them all.
;   in:  nothing
;   out: nothing
wm_paint_forget:
        push ax
        push cx
        push di
        call su_drop                    ; (nor is the save-under copy what is under its window)
        mov di, wm_painted
        mov cx, WM_MAX_WINDOWS * rect_t_size / 2
        xor ax, ax
        rep stosw
        pop di
        pop cx
        pop ax
        ret

; wm_painted_of: where a window's tile on the screen is remembered.
;   in:  AL = the window
;   out: DI = its rect_t in wm_painted
wm_painted_of:
        push ax
        xor ah, ah
        shl ax, 3                       ; rect_t is 8 bytes
        add ax, wm_painted
        mov di, ax
        pop ax
        ret

; wm_paint_all: make the screen show the workspace: the bar, the background in the gaps, and every window shown
; but one; a window that is on the screen where it should be keeps its pixels (the file's header, NO FLICKER).
;   in:  AL = the window to leave out (it is opening: its outline grows into its place here, and the caller draws
;        it; its tile is painted as background), or WM_NONE
;   out: nothing
wm_paint_all:
        cmp byte [wm_on], 0
        je .off                         ; (the console has the screen)
        push ax
        push bx
        push cx
        push si
        push di
        call draw_clip_screen
        mov ah, al                      ; AH = the one left out
        xor al, al
.check: call wm_painted_of              ; is each window on the screen where it should be?
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .gone
        cmp al, ah
        je .gone
        call wm_visible
        jc .gone
        push si
        push di
        add si, wm_win_t.rect
        mov cx, rect_t_size / 2
        repe cmpsw
        pop di
        pop si
        je .kept
        cmp word [di + rect_t.w], 0
        je .gone
        call anim_track_move            ; on the screen, elsewhere: its outline glides to its new place
.gone:  mov word [di + rect_t.w], 0
.kept:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .check
        cmp ah, WM_NONE
        je .closing
        mov al, ah
        call anim_track_open            ; the one left out is opening: its outline grows into its place
.closing:
        call anim_track_close           ; one that has just closed shrinks away
        call anim_run                   ; (user/wm/anim.inc: nothing when nothing moves, or animations are off)
        xor bh, bh
        mov bl, [wm_ws]
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .windows                    ; a fullscreen window covers everything
        call wm_bar_paint
        mov si, wm_desktop
        call wm_paint_gaps
.windows:
        xor al, al
.win:   cmp al, ah
        je .next
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        call wm_visible
        jc .next
        call wm_painted_of
        cmp word [di + rect_t.w], 0
        je .whole
        call wm_paint_border            ; where it was: its pixels stay, its border may change colour
        jmp .next
.whole: call wm_paint_window
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        pop di
        pop si
        pop cx
        pop bx
        pop ax
.off:   ret

; wm_paint_gaps: paint the background in the part of a rectangle that no window shown covers, nor the bar. The
; tiles are taken out of the rectangle as a region; the floating windows are left out as they are for all that is
; drawn under them (user/wm/occlude.inc), which also lays their shadows again over the wallpaper painted.
;   in:  SI = the rectangle, AH = a window to count as not there (its tile is painted too), or WM_NONE
;   out: nothing
wm_paint_gaps:
        push ax
        push cx
        push si
        mov al, WM_NONE
        call occ_begin
        call rgn_set
        mov si, wm_bar_area
        call rgn_subtract
        xor al, al
.win:   cmp al, ah
        je .next
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .next
        call wm_visible
        jc .next
        add si, wm_win_t.rect
        call rgn_subtract
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        pop si
        cmp byte [rgn_overflow], 0
        je .pieces
        call wallpaper_paint            ; (too many pieces: all of it, and every window over it again)
        call wm_paint_forget
        jmp .done
.pieces:
        push si
        mov cx, [rgn_count]
        mov si, rgn_list
.piece: jcxz .painted
        call wallpaper_paint            ; (an empty piece draws nothing)
        add si, rect_t_size
        dec cx
        jmp .piece
.painted:
        pop si
.done:  call occ_end
        pop cx
        pop ax
        ret

; wm_inside_of: a window's inside, in wm_inside: its tile less its border.
;   in:  AL = the window
;   out: nothing (wm_inside)
wm_inside_of:
        push ax
        push cx
        push si
        call wm_border_of
        xor ch, ch                      ; CX = the border
        call wm_win
        mov ax, [si + wm_win_t.rect + rect_t.x]
        add ax, cx
        mov [wm_inside + rect_t.x], ax
        mov ax, [si + wm_win_t.rect + rect_t.y]
        add ax, cx
        mov [wm_inside + rect_t.y], ax
        shl cx, 1
        mov ax, [si + wm_win_t.rect + rect_t.w]
        sub ax, cx
        mov [wm_inside + rect_t.w], ax
        mov ax, [si + wm_win_t.rect + rect_t.h]
        sub ax, cx
        mov [wm_inside + rect_t.h], ax
        pop si
        pop cx
        pop ax
        push dx
        call wm_title_of                ; a floating window's title bar is not its inside (user/wm/decor.inc)
        add [wm_inside + rect_t.y], dx
        sub [wm_inside + rect_t.h], dx
        pop dx
        ret

; wm_paint_inside: paint what of a window's inside the server itself owns, clipped: a graphical window's whole
; inside (its program draws over it), a terminal's slack: the inside less its cells (the cells are drawn opaque).
;   in:  AL = the window
;   out: nothing
wm_paint_inside:
        push ax
        push dx
        push bx
        push cx
        push si
        push di
        call occ_begin
        call wm_inside_of
        call wm_win
        mov bx, [si + wm_win_t.vt]
        mov dl, WM_WINDOW_BG
        call desk_inside_colour         ; (the desktop's window: the wallpaper, user/wm/desk.inc)
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        mov si, wm_inside
        mov al, dl
        jz .terminal
        call draw_fill
        jmp .done
.terminal:
        call rgn_set
        mov di, wm_cells
        call vt_rect
        mov si, di
        call rgn_subtract
        mov cx, [rgn_count]
        mov si, rgn_list
.piece: jcxz .done
        call draw_fill
        add si, rect_t_size
        dec cx
        jmp .piece
.done:  call occ_end
        pop di
        pop si
        pop cx
        pop bx
        pop dx
        pop ax
        ret

; wm_paint_window: draw a window whole: its border, its corners, its inside (a terminal's cells from its grid; a
; graphical window's cleared, and its program told to draw it), a floating window's shadow, and remember where it
; is on the screen.
;   in:  AL = the window
;   out: nothing
wm_paint_window:
        push ax
        push bx
        push cx
        push si
        push di
        call occ_begin                  ; (less the floating windows above it)
        call wm_paint_border
        call wm_paint_inside
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .graphical
        mov bx, [si + wm_win_t.vt]
        call vt_repaint
        jmp .done
.graphical:
        call win_expose                 ; its program draws it (user/wm/window.inc)
.done:  call shadow_paint               ; a floating window's shadow (user/wm/shadow.inc)
        call occ_end
        call wm_painted_of
        add si, wm_win_t.rect
        mov cx, rect_t_size / 2
        rep movsw
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_repair: draw one damaged rectangle of the screen again (the file's header): what was there is lost, what is
; outside it is not touched.
;   in:  SI = the rectangle (a rect_t, in screen pixels)
;   out: nothing
wm_repair:
        cmp byte [wm_on], 0
        je .off
        pusha
        call vt_freeze
        mov di, wm_damage
        mov cx, rect_t_size / 2
        rep movsw
        mov si, wm_damage
        call draw_set_clip              ; nothing is drawn outside it
        xor bh, bh
        mov bl, [wm_ws]
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .windows
        cmp word [wm_damage + rect_t.y], WM_BAR_HEIGHT
        jge .gaps
        call draw_clip_screen           ; the bar is drawn whole: its text is drawn in whole cells, and a cell cut
        call wm_bar_stale               ; by the rectangle's edge would be left out
        call wm_bar_paint
        call draw_set_clip
.gaps:  mov ah, WM_NONE
        call wm_paint_gaps
.windows:
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        call wm_visible
        jc .next
        push si
        add si, wm_win_t.rect
        call draw_clipped               ; does its tile touch the rectangle?
        pop si
        jc .next
        call wm_paint_border
        call wm_paint_inside
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .graphical
        mov bx, [si + wm_win_t.vt]
        call wm_repair_cells
        jmp .next
.graphical:
        call win_expose_part            ; its program draws that part again
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        call draw_clip_screen
        call vt_thaw
        popa
.off:   ret

; wm_repair_cells: draw again the cells of a terminal that lie in the damaged rectangle.
;   in:  BX = the terminal (on the screen), wm_damage
;   out: nothing
wm_repair_cells:
        pusha
        mov di, wm_cells
        call vt_rect
        mov si, di
        call draw_clipped               ; draw_x0 ... draw_y1 = the damage inside the cells
        jc .done
        mov ax, [draw_x0]
        sub ax, [wm_cells + rect_t.x]
        shr ax, 3
        mov dl, al                      ; DL = the first column
        mov ax, [draw_x1]
        sub ax, [wm_cells + rect_t.x]
        add ax, GFX_GLYPH_WIDTH - 1
        shr ax, 3
        mov cl, al                      ; CL = the column after the last
        mov ax, [draw_y0]
        sub ax, [wm_cells + rect_t.y]
        shr ax, 4
        mov dh, al                      ; DH = the first row
        mov ax, [draw_y1]
        sub ax, [wm_cells + rect_t.y]
        add ax, GFX_GLYPH_LINES - 1
        shr ax, 4
        mov ch, al                      ; CH = the row after the last
        call vt_touch
        call vt_flush
.done:  popa
        ret

; wm_paint_border: draw a window's border (in the focused or the unfocused colour) and round its corners: a tile's
; corner pixels show the wallpaper; a floating window's are painted in the windows' background colour, as what is
; under a floating window is never drawn through it. A floating window's title bar is drawn with it.
;   in:  AL = the window
;   out: nothing
wm_paint_border:
        push ax
        push bx
        push cx
        push si
        call wm_border_of               ; CL
        test cl, cl
        jz .done                        ; fullscreen: no border, no rounding
        call occ_begin
        mov ah, [wm_col_inactive]
        mov bl, [wm_ws]
        xor bh, bh
        cmp [wm_ws_focus + bx], al
        jne .colour
        mov ah, [wm_col_active]
.colour:
        call wm_win
        mov bl, [wm_background]
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .frame
        mov bl, WM_WINDOW_BG
        cmp byte [wm_desk], 0
        je .frame
        mov bl, DRAW_WALLPAPER          ; (the desktop session: the corners show the wallpaper)
.frame: add si, wm_win_t.rect
        push ax
        mov al, ah
        call draw_frame
        mov cl, [wm_rounding]
        mov al, bl
        call draw_corners
        pop ax
        call float_title_paint          ; a floating window's title bar, in the focus's colours (user/wm/decor.inc)
        call occ_end
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret
