; user/wm/saveunder.inc: save-under: what the topmost floating window covers, kept in video memory off the screen.
;
; Job: put back at once what a floating window covered when it goes, when nothing under it has changed meanwhile.
; The window server keeps no window's pixels: what a closed or moved floating window uncovers is normally DRAWN
; AGAIN (wm_repair: the wallpaper, the borders, the terminals' cells; a graphical window's program is sent an
; expose and draws its part). For the launcher, which pops up over the windows for a few seconds and goes, that is
; wasted work, and a program under it (a clock, a picture half drawn) would have to draw again for nothing. So, as
; X11's servers did for menus ("save-under"), the pixels a floating window is about to cover are COPIED to the part
; of video memory that is never shown (docs/GUI.md, "Off-screen video memory") and copied back when it goes:
; write mode 1, a read and a write a byte, all four planes at once through the latches (user/wm/vga.inc).
;
; THE COPY is the window's rectangle and its shadow's, widened to whole bytes: rows of su_bytes bytes, one after
; the other from SU_BASE. It is taken (su_take) only for the TOPMOST floating window, when it opens, and only when
; it fits SU_BYTES: 14 592 bytes a plane (C600h-FEFFh) hold about 116 000 pixels, a window of 336 x 320 with its
; shadow; the 256 bytes after it (FF00h-FFFFh) are left to the pointer's own save-under. A larger window is
; repaired instead.
;
; WHEN IT IS NO LONGER TRUE. The copy is what is under the window only while nothing there changes. Everything a
; lower window draws is noted (occ_note, user/wm/occlude.inc); su_note drops the copy (su_drop) the moment a
; rectangle drawn while the window is an occluder touches the copy's rectangle, whether the drawing was in sight or
; hidden under the window. It is dropped too when another floating window is raised or opened above its owner,
; when the workspace changes, when the screen went to the console (which scrolls through all of video memory), and
; when the window moves or is resized: su_restore_part then puts back the pieces the window uncovers, and the rest
; of the copy, still under the window's new place, is of no use.

SU_BASE             equ 0xC600          ; the copy's first byte in each plane
SU_BYTES            equ 0xFF00 - SU_BASE    ; its room: 14 592 bytes a plane

        section .data
su_owner            db WM_NONE          ; the floating window whose covered pixels the copy holds, or WM_NONE

        section .bss
su_watch            resb 1              ; 1 while the owner is an occluder of what is drawn (occ_begin to occ_end)
su_new              resb 1              ; su_take: the window
        alignb 2
su_rect             resb occ_t_size     ; the copy's rectangle on the screen (its x edges on whole bytes)
su_bytes            resw 1              ; a row's bytes

        section .text

; su_drop: the copy is no longer what is under its window: forget it.
;   in:  nothing
;   out: nothing
su_drop:
        mov byte [su_owner], WM_NONE
        mov byte [su_watch], 0
        ret

; su_take: copy what a floating window is about to cover (the file's header). Nothing is kept when the window is
; not the topmost one, or when its rectangle and shadow do not fit the room.
;   in:  AL = the window (floating, on the screen, laid out, not drawn yet)
;   out: nothing
su_take:
        pusha
        call cur_hide                   ; (the pointer's arrow is not part of what the window covers)
        call su_drop
        mov [su_new], al
        mov bl, [wm_z_count]
        xor bh, bh
        test bx, bx
        jz .done
        cmp [wm_z + bx - 1], al
        jne .done                       ; not the topmost
        call wm_win
        mov ax, [si + wm_win_t.rect + rect_t.x]
        and ax, ~(GFX_GLYPH_WIDTH - 1)
        mov [su_rect + occ_t.x0], ax    ; (a floating window is never off the screen: float_fit)
        mov cx, [si + wm_win_t.rect + rect_t.x]
        add cx, [si + wm_win_t.rect + rect_t.w]
        add cx, [wm_shadow_now]
        add cx, GFX_GLYPH_WIDTH - 1
        and cx, ~(GFX_GLYPH_WIDTH - 1)
        cmp cx, GFX_WIDTH
        jle .right
        mov cx, GFX_WIDTH
.right: mov [su_rect + occ_t.x1], cx
        sub cx, ax
        shr cx, DRAW_BYTE_SHIFT         ; CX = a row's bytes
        mov bx, [si + wm_win_t.rect + rect_t.y]
        mov [su_rect + occ_t.y0], bx
        mov dx, bx
        add dx, [si + wm_win_t.rect + rect_t.h]
        add dx, [wm_shadow_now]
        cmp dx, GFX_HEIGHT
        jle .bottom
        mov dx, GFX_HEIGHT
.bottom:
        mov [su_rect + occ_t.y1], dx
        sub dx, bx
        mov bp, dx                      ; BP = the rows
        mov ax, cx
        mul dx                          ; AX = the bytes (at most 80 x 480: 16 bits hold them)
        cmp ax, SU_BYTES
        ja .done
        mov [su_bytes], cx
        call su_screen_at               ; SI = the rectangle's first byte on the screen
        mov di, SU_BASE
        mov dx, bp
        mov ax, GFX_LINE_BYTES
        mov bx, cx
        call su_copy
        mov al, [su_new]
        mov [su_owner], al
.done:  popa
        ret

; su_screen_at: where the copy's rectangle starts on the screen.
;   in:  su_rect
;   out: SI = the offset in the planes of its top-left byte
su_screen_at:
        push ax
        push dx
        mov ax, GFX_LINE_BYTES
        mul word [su_rect + occ_t.y0]
        mov si, [su_rect + occ_t.x0]
        shr si, DRAW_BYTE_SHIFT
        add si, ax
        pop dx
        pop ax
        ret

; su_restore: put back all of what a floating window covered, when the copy is its own; the copy is then forgotten.
;   in:  AL = the window
;   out: CF clear when the pixels were put back; CF set when there is no copy for it (the caller repairs)
su_restore:
        cmp al, [su_owner]
        jne .none
        pusha
        call cur_hide
        call su_screen_at
        mov di, si
        mov si, SU_BASE
        mov cx, [su_bytes]
        mov dx, [su_rect + occ_t.y1]
        sub dx, [su_rect + occ_t.y0]
        mov ax, cx
        mov bx, GFX_LINE_BYTES
        call su_copy
        popa
        call su_drop
        clc
        ret
.none:  stc
        ret

; su_restore_part: put back one piece of what a floating window covered (it has moved and uncovers the piece).
;   in:  AL = the window, SI = the piece (a rect_t inside the copy's rectangle, its x and width in whole bytes)
;   out: CF clear when the pixels were put back; CF set when there is no copy for the window
su_restore_part:
        cmp al, [su_owner]
        jne .none
        pusha
        call cur_hide
        mov ax, [si + rect_t.y]
        sub ax, [su_rect + occ_t.y0]
        mul word [su_bytes]             ; AX = the piece's first row in the copy
        mov bx, [si + rect_t.x]
        sub bx, [su_rect + occ_t.x0]
        shr bx, DRAW_BYTE_SHIFT
        add bx, ax
        add bx, SU_BASE                 ; BX = its first byte there
        mov ax, GFX_LINE_BYTES
        mul word [si + rect_t.y]
        mov di, [si + rect_t.x]
        shr di, DRAW_BYTE_SHIFT
        add di, ax                      ; DI = its first byte on the screen
        mov cx, [si + rect_t.w]
        add cx, GFX_GLYPH_WIDTH - 1
        shr cx, DRAW_BYTE_SHIFT
        mov dx, [si + rect_t.h]
        mov si, bx
        mov ax, [su_bytes]
        mov bx, GFX_LINE_BYTES
        call su_copy
        popa
        clc
        ret
.none:  stc
        ret

; su_watching: at occ_begin: is the copy's owner one of the occluders of what is about to be drawn? If so, what is
; drawn is under it, and su_note looks at each rectangle.
;   in:  occ_wins, occ_count
;   out: nothing
su_watching:
        mov byte [su_watch], 0
        cmp byte [su_owner], WM_NONE
        je .done
        push ax
        push cx
        push di
        mov al, [su_owner]
        mov di, occ_wins
        mov cl, [occ_count]
        xor ch, ch
        jcxz .none
        repne scasb
        jne .none
        mov byte [su_watch], 1
.none:  pop di
        pop cx
        pop ax
.done:  ret

; su_note: a rectangle is being drawn in under the copy's owner: when it touches the copy's rectangle, the copy is
; no longer true.
;   in:  AX = x0, BX = y0, CX = x1, DX = y1
;   out: nothing
su_note:
        cmp byte [su_watch], 0
        je .done
        cmp ax, [su_rect + occ_t.x1]
        jge .done
        cmp cx, [su_rect + occ_t.x0]
        jle .done
        cmp bx, [su_rect + occ_t.y1]
        jge .done
        cmp dx, [su_rect + occ_t.y0]
        jle .done
        call su_drop
.done:  ret

; su_copy: copy rows of bytes from one place of the planes to another, all four planes at once through the latches
; (write mode 1: user/wm/vga.inc), each place with its own distance from one row to the next: the screen's rows
; are 80 bytes apart, the copy's as many as a row has.
;   in:  SI = the source's first byte, DI = the destination's, CX = a row's bytes (1 or more), DX = the rows (1 or
;        more), AX = from one source row's start to the next, BX = the same for the destination
;   out: nothing
su_copy:
        PROF_VIDEO PROF_COPIES, cx, dx
        pusha
        push ds
        push es
        push ax
        push dx
        mov ah, GC_MODE_WRITE1
        call gfx_set_mode
        pop dx
        pop ax
        sub ax, cx
        sub bx, cx
        mov es, [vga_planes]
        mov bp, es
        mov ds, bp
        mov bp, cx
.row:   mov cx, bp
        rep movsb                       ; latches in, latches out
        add si, ax
        add di, bx
        dec dx
        jnz .row
        pop es
        pop ds
        popa
        ret
