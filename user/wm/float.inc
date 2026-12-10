; user/wm/float.inc: floating windows: windows over the tiles, their order, their places, and what moves them.
;
; Job: Hyprland's FLOATING windows (docs/GUI.md, "Floating windows"). A window (wm_win_t, user/wm/wm.inc) with
; WM_WIN_FLOAT is not a leaf of its workspace's tree: the dwindle layout does not place it, and it lies OVER the
; tiles, in the middle of the screen unless it was moved, in the size its rule or manifest asked for (wm_open) or
; WM_FLOAT_W x WM_FLOAT_H. Its rectangle is kept in wm_float_rect (also while it is tiled for a time, so that a
; window made to float again goes back where it was); wm_layout copies it to the window's tile (float_layout).
;
; THE ORDER. The floating windows of every workspace are listed in wm_z from the lowest to the topmost. The one
; that gets the focus is raised to the top (float_focused), as windows that overlap ask for. Whoever draws a
; window leaves out the floating windows above it (user/wm/occlude.inc), so the order is all that painting needs.
;
; THE FOCUS. A workspace's focused window may be a tile or a floating window. wm_ws_tile remembers each
; workspace's TILE focused last: a new tile splits that one (not a floating launcher that happens to have the
; focus), and the focus goes back to it when a floating window closes. wm_detach and wm_attach take a window out of
; a workspace and put it on one, tile or not, and keep those three (the tree, the focus, the tile) right.
;
; ON WHOLE BYTES. A floating window's left edge and width are multiples of 8 pixels (float_fit), so that the cells
; and bitmaps of the windows under it are never cut from the side (user/wm/occlude.inc); it stays wholly on the
; screen, under the bar.
;
; WHAT GOES WHEN IT GOES. A floating window that closes, moves, is resized or tiled uncovers part of the screen:
; float_leaving notes its rectangle and its shadow's (float_gone) and float_gone_repair puts that back: from the
; save-under copy when the window has one (user/wm/saveunder.inc), else by drawing it again (wm_repair). float_change
; gives a window a new rectangle and repairs only the pieces the old one covered and the new one does not.
;
; The keys' dispatchers, and the routines a pointer will call to move, resize and raise a floating window, are in
; user/wm/float_keys.inc.

WM_FLOAT_W          equ 320             ; a floating window's size when nothing says another
WM_FLOAT_H          equ 240
WM_FLOAT_MIN_W      equ 96              ; the smallest it may be made
WM_FLOAT_MIN_H      equ 64
WM_FLOAT_PIECES     equ 4               ; a rectangle less another is at most four pieces

        section .data
wm_ws_tile          times WM_WORKSPACES db WM_NONE      ; each workspace's tile focused last

        section .bss
wm_z                resb WM_MAX_WINDOWS ; the floating windows, from the lowest to the topmost
wm_z_count          resb 1
float_gone_win      resb 1              ; float_leaving: the window,
        alignb 2
float_gone          resb rect_t_size    ;   and where it was on the screen, its shadow too (width 0: nowhere)
wm_float_rect       resb WM_MAX_WINDOWS * rect_t_size   ; each window's rectangle as a floating window (width 0: none yet)
wm_open             resb conf_rule_t_size   ; how the window being opened opens: its rule's flags and size
float_new           resb rect_t_size    ; float_change: the rectangle wanted
float_pieces        resb WM_FLOAT_PIECES * rect_t_size  ;   and the pieces to put back
float_piece_count   resw 1

        section .text

; float_rect_of: where a window's rectangle as a floating window is kept.
;   in:  AL = the window
;   out: DI = its rect_t in wm_float_rect
float_rect_of:
        push ax
        xor ah, ah
        shl ax, 3                       ; rect_t is 8 bytes
        add ax, wm_float_rect
        mov di, ax
        pop ax
        ret

; float_fit: hold a floating window's rectangle to what one may be (the file's header, ON WHOLE BYTES): its width
; and left edge multiples of 8, its size between the least and the area under the bar, all of it on the screen.
;   in:  DI = the rect_t
;   out: nothing (the rectangle changed)
float_fit:
        push ax
        push bx
        mov ax, [di + rect_t.w]
        and ax, ~(GFX_GLYPH_WIDTH - 1)
        mov bx, [float_min_w]           ; (WM_FLOAT_MIN_W; less for the desk's windows: user/wm/desk.inc)
        call .least
        mov bx, GFX_WIDTH
        call .most
        mov [di + rect_t.w], ax
        mov ax, [di + rect_t.h]
        mov bx, [float_min_h]
        call .least
        mov bx, GFX_HEIGHT
        sub bx, [wm_top]                ; (under the bar; the whole screen in the desktop session)
        call .most
        mov [di + rect_t.h], ax
        mov ax, [di + rect_t.x]
        and ax, ~(GFX_GLYPH_WIDTH - 1)
        xor bx, bx
        call .least
        mov bx, GFX_WIDTH
        sub bx, [di + rect_t.w]
        call .most
        mov [di + rect_t.x], ax
        mov ax, [di + rect_t.y]
        mov bx, [wm_top]
        call .least
        mov bx, GFX_HEIGHT
        sub bx, [di + rect_t.h]
        call .most
        mov [di + rect_t.y], ax
        pop bx
        pop ax
        ret
.least: cmp ax, bx                      ; AX = the larger of AX and BX (signed)
        jge .held
        mov ax, bx
.held:  ret
.most:  cmp ax, bx                      ; AX = the smaller of the two
        jle .kept
        mov ax, bx
.kept:  ret

; float_centre: put a rectangle in the middle of the work area: the screen under the bar (in the desktop session,
; above its docks: user/wm/desk.inc).
;   in:  DI = the rect_t (its size set)
;   out: nothing (its x and y changed)
float_centre:
        push ax
        mov ax, GFX_WIDTH
        sub ax, [di + rect_t.w]
        sar ax, 1
        and ax, ~(GFX_GLYPH_WIDTH - 1)
        mov [di + rect_t.x], ax
        mov ax, [desk_bottom]
        sub ax, [wm_top]
        sub ax, [di + rect_t.h]
        sar ax, 1
        jns .below
        xor ax, ax                      ; (taller than the work area: from its top)
.below: add ax, [wm_top]
        mov [di + rect_t.y], ax
        pop ax
        ret

; float_default: give a window its first rectangle as a floating window: the size wm_open names, or the default
; one, in the middle.
;   in:  AL = the window, wm_open
;   out: nothing
float_default:
        push bx
        push di
        call float_rect_of
        mov word [di + rect_t.w], WM_FLOAT_W
        mov word [di + rect_t.h], WM_FLOAT_H
        test byte [wm_open + conf_rule_t.flags], CONF_RULE_SIZE
        jz .sized
        mov bx, [wm_open + conf_rule_t.w]
        mov [di + rect_t.w], bx
        mov bx, [wm_open + conf_rule_t.h]
        mov [di + rect_t.h], bx
.sized: call float_fit
        call float_centre
        pop di
        pop bx
        ret

; float_open_rule: a new window takes what its rule says of floating (wm_open: "float", "size", "notitle"), and the
; rule is used up; in the desktop session every window floats. The window is not in the order yet (wm_z_push).
;   in:  AL = the window, SI = its record
;   out: nothing
float_open_rule:
        cmp byte [wm_desk], 0
        je .rule
        or byte [wm_open + conf_rule_t.flags], CONF_RULE_FLOAT
.rule:  test byte [wm_open + conf_rule_t.flags], CONF_RULE_FLOAT
        jz .clear
        or byte [si + wm_win_t.flags], WM_WIN_FLOAT
        mov byte [si + wm_win_t.node], WM_NONE
        test byte [wm_open + conf_rule_t.flags], CONF_RULE_NOTITLE
        jz .titled
        or byte [si + wm_win_t.flags], WM_WIN_BARE
.titled:
        call float_default
.clear: jmp wm_open_clear

; wm_open_clear: the next window opens as windows do: tiled, where the focus is.
;   in:  nothing
;   out: nothing
wm_open_clear:
        push ax
        push cx
        push di
        mov di, wm_open
        mov cx, conf_rule_t_size
        xor al, al
        rep stosb
        pop di
        pop cx
        pop ax
        ret

; float_layout: give every floating window of a workspace its rectangle (wm_layout's part for them).
;   in:  DL = the workspace
;   out: nothing
float_layout:
        push ax
        push cx
        push si
        push di
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .next
        cmp [si + wm_win_t.ws], dl
        jne .next
        call float_rect_of
        xchg si, di
        add di, wm_win_t.rect
        mov cx, rect_t_size / 2
        rep movsw
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        pop di
        pop si
        pop cx
        pop ax
        ret

; wm_z_push: put a floating window on top of the order (taken out of its old place first): on top of its BAND,
; under the windows of the bands above (the desktop session's docks and popups: user/wm/desk.inc, desk_band).
;   in:  AL = the window
;   out: nothing
wm_z_push:
        push bx
        push cx
        push dx
        call wm_z_remove
        call desk_band
        mov dh, dl                      ; DH = its band
        mov bl, [wm_z_count]
        xor bh, bh                      ; BX = its place, from the top down
.down:  test bx, bx
        jz .put
        mov cl, [wm_z + bx - 1]
        push ax
        mov al, cl
        call desk_band
        pop ax
        cmp dl, dh
        jbe .put
        mov [wm_z + bx], cl             ; one of a higher band: up a place
        dec bx
        jmp .down
.put:   mov [wm_z + bx], al
        inc byte [wm_z_count]
        pop dx
        pop cx
        pop bx
        ret

; wm_z_remove: take a window out of the order, when it is in it.
;   in:  AL = the window
;   out: nothing
wm_z_remove:
        push bx
        push cx
        mov cl, [wm_z_count]
        xor ch, ch
        xor bx, bx
.find:  cmp bx, cx
        jae .done
        cmp [wm_z + bx], al
        je .found
        inc bx
        jmp .find
.found: dec cx
        mov [wm_z_count], cl
.close: cmp bx, cx
        jae .done
        mov ch, [wm_z + bx + 1]         ; those above it come down a place
        mov [wm_z + bx], ch
        xor ch, ch
        inc bx
        jmp .close
.done:  pop cx
        pop bx
        ret

; float_top_on: the topmost floating window of a workspace.
;   in:  DL = the workspace, AH = a window to pass by (WM_NONE: none)
;   out: AL = the window, or WM_NONE when the workspace has no (other) floating window
float_top_on:
        push bx
        push si
        mov bl, [wm_z_count]
        xor bh, bh
.next:  test bx, bx
        jz .none
        dec bx
        mov al, [wm_z + bx]
        cmp al, ah
        je .next
        call wm_win
        cmp [si + wm_win_t.ws], dl
        jne .next
        call desk_focusable             ; (never a dock,
        jc .next
        test byte [si + wm_win_t.flags], WM_WIN_DESKTOP
        jnz .next                       ;  a popup or the desktop's window: the bit both have)
        jmp .done
.none:  mov al, WM_NONE
.done:  pop si
        pop bx
        ret

; float_focused: a window of the workspace shown has just been given the focus: a tile is remembered as its
; workspace's (wm_ws_tile); a floating window is raised to the top of the order.
;   in:  AL = the window
;   out: CF set when the order changed (the window was under another: it must be drawn whole); else CF clear
float_focused:
        push bx
        push si
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .float
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        mov [wm_ws_tile + bx], al
        jmp .same
.float: call wm_z_top
        jnc .same                       ; the topmost of its band already (user/wm/desk.inc)
        call wm_z_push
        call su_drop                    ; (another window's copy is no longer of what is under the topmost)
        stc
        jmp .done
.same:  clc
.done:  pop si
        pop bx
        ret

; wm_detach: take a window out of its workspace: a tile out of the tree; when it had the focus, that goes to the
; tile focused last (a tile's: the one beside where it was), or with no tile to the topmost floating window.
;   in:  AL = the window
;   out: nothing (the window's record is as it was: its workspace's root, focus, tile and fullscreen changed)
wm_detach:
        push ax
        push bx
        push dx
        push si
        call wm_win
        mov dl, [si + wm_win_t.ws]
        xor bh, bh
        mov bl, dl
        cmp [wm_ws_full + bx], al
        jne .placed
        mov byte [wm_ws_full + bx], WM_NONE
.placed:
        mov ah, al                      ; AH = the window
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .focus
        call wm_tree_remove             ; AL = a tile beside where it was, or WM_NONE
        cmp [wm_ws_tile + bx], ah
        jne .focus
        mov [wm_ws_tile + bx], al
.focus: cmp [wm_ws_focus + bx], ah
        jne .done
        mov al, [wm_ws_tile + bx]
        cmp al, WM_NONE
        jne .given
        call float_top_on
.given: mov [wm_ws_focus + bx], al
.done:  pop si
        pop dx
        pop bx
        pop ax
        ret

; wm_attach: put a window on a workspace, focused there: a tile splits the tile focused last there; no window is
; fullscreen there any more, as in Hyprland.
;   in:  AL = the window (in no tree), DL = the workspace
;   out: nothing
wm_attach:
        push bx
        push si
        call wm_win
        mov [si + wm_win_t.ws], dl
        xor bh, bh
        mov bl, dl
        mov byte [wm_ws_full + bx], WM_NONE
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .focus
        call wm_tree_insert
        mov [wm_ws_tile + bx], al
.focus: mov [wm_ws_focus + bx], al
        pop si
        pop bx
        ret

; float_leaving: a window is about to leave its place on the screen: note what it will uncover, when it is a
; floating window in sight (the file's header, WHAT GOES WHEN IT GOES).
;   in:  AL = the window (still in its place)
;   out: nothing (float_gone: its rectangle and its shadow's, or width 0; float_gone_win)
float_leaving:
        push bx
        push si
        mov word [float_gone + rect_t.w], 0
        mov [float_gone_win], al
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .done
        call wm_visible
        jc .done
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        cmp [wm_ws_full + bx], al
        je .done                        ; (fullscreen: everything is drawn again when it goes)
        mov bx, [si + wm_win_t.rect + rect_t.x]
        mov [float_gone + rect_t.x], bx
        mov bx, [si + wm_win_t.rect + rect_t.y]
        mov [float_gone + rect_t.y], bx
        mov bx, [si + wm_win_t.rect + rect_t.w]
        add bx, [wm_shadow_now]
        mov [float_gone + rect_t.w], bx
        mov bx, [si + wm_win_t.rect + rect_t.h]
        add bx, [wm_shadow_now]
        mov [float_gone + rect_t.h], bx
.done:  pop si
        pop bx
        ret

; float_gone_repair: put back what the window float_leaving noted has uncovered: its save-under copy, or the
; screen drawn again there. The windows under it must be laid out as they are on the screen.
;   in:  float_gone, float_gone_win
;   out: nothing
float_gone_repair:
        cmp word [float_gone + rect_t.w], 0
        je .done
        push ax
        push si
        mov al, [float_gone_win]
        call su_restore
        jnc .back
        mov si, float_gone
        call wm_repair
.back:  mov word [float_gone + rect_t.w], 0
        pop si
        pop ax
.done:  ret

; float_gone_forget: the windows drawn where float_leaving's window was are no longer right on the screen: the next
; wm_paint_all draws them whole (for when the layout changes at the same time, and repairing would draw twice).
;   in:  float_gone
;   out: nothing
float_gone_forget:
        cmp word [float_gone + rect_t.w], 0
        je .done
        push ax
        push si
        push di
        mov si, float_gone
        xor al, al
.win:   call wm_painted_of              ; DI
        cmp word [di + rect_t.w], 0
        je .next
        call rect_apart
        jc .next
        mov word [di + rect_t.w], 0
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        mov word [float_gone + rect_t.w], 0
        pop di
        pop si
        pop ax
.done:  ret

; rect_apart: do two rectangles have no pixel in common?
;   in:  SI, DI = the two (rect_t)
;   out: CF set when they are apart; CF clear when they overlap
rect_apart:
        push ax
        mov ax, [si + rect_t.x]
        add ax, [si + rect_t.w]
        cmp ax, [di + rect_t.x]
        jle .apart
        mov ax, [di + rect_t.x]
        add ax, [di + rect_t.w]
        cmp ax, [si + rect_t.x]
        jle .apart
        mov ax, [si + rect_t.y]
        add ax, [si + rect_t.h]
        cmp ax, [di + rect_t.y]
        jle .apart
        mov ax, [di + rect_t.y]
        add ax, [di + rect_t.h]
        cmp ax, [si + rect_t.y]
        jle .apart
        pop ax
        clc
        ret
.apart: pop ax
        stc
        ret

; float_change: give a floating window another rectangle (moved, resized, centred): float_new, held to what a
; floating window may have. On the screen, the pieces it no longer covers are put back and the window is drawn in
; its new place.
;   in:  AL = the window, float_new = the rectangle wanted
;   out: nothing
float_change:
        pusha
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .done
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        cmp [wm_ws_full + bx], al
        je .done                        ; a fullscreen window stays so
        mov di, float_new
        call float_fit
        call float_rect_of              ; DI = where it is kept
        push di
        mov si, float_new
        mov cx, rect_t_size / 2
        repe cmpsw
        pop di
        je .done                        ; as it is
        PROF_BEGIN PROF_MOVE
        call float_leaving              ; float_gone: what it covers now
        mov si, float_new
        mov cx, rect_t_size / 2
        rep movsw
        cmp word [float_gone + rect_t.w], 0
        je .done                        ; not on the screen: it is drawn there when it is shown
        call vt_freeze
        call wm_relayout
        cmp al, [su_owner]
        jne .pieces
        mov bx, [su_rect + occ_t.x0]    ; its copy holds whole bytes round it: those are what is put back
        mov [float_gone + rect_t.x], bx
        neg bx
        add bx, [su_rect + occ_t.x1]
        mov [float_gone + rect_t.w], bx
        mov bx, [su_rect + occ_t.y0]
        mov [float_gone + rect_t.y], bx
        neg bx
        add bx, [su_rect + occ_t.y1]
        mov [float_gone + rect_t.h], bx
.pieces:
        mov si, float_gone              ; the old place less the new one: at most four pieces (the region's list
        call rgn_set                    ; is used again by the repairs, so they are copied out first)
        call wm_win
        add si, wm_win_t.rect
        call rgn_subtract
        mov word [float_piece_count], 0
        mov si, rgn_list
        mov di, float_pieces
        mov dx, [rgn_count]
.piece: test dx, dx
        jz .copied
        cmp word [si + rect_t.w], 0
        je .skip
        cmp word [float_piece_count], WM_FLOAT_PIECES
        jae .skip
        mov cx, rect_t_size / 2
        rep movsw
        inc word [float_piece_count]
        sub si, rect_t_size
.skip:  add si, rect_t_size
        dec dx
        jmp .piece
.copied:
        mov si, float_pieces
        mov cx, [float_piece_count]
.put:   jcxz .put_back
        call su_restore_part
        jnc .next
        call wm_repair
.next:  add si, rect_t_size
        dec cx
        jmp .put
.put_back:
        mov word [float_gone + rect_t.w], 0
        call su_drop
        call wm_paint_window
        call vt_thaw
.done:  PROF_END PROF_MOVE              ; (none begun on the ways that change nothing: ignored)
        popa
        ret

; float_untile: a tile becomes a floating window: out of its workspace's tree (the tile beside it is the
; workspace's tile focused last now, when it was that), on top of the order. Its rectangle and the screen are the
; caller's to see to.
;   in:  AL = the window (a tile)
;   out: nothing
float_untile:
        push ax
        push bx
        push si
        call wm_win
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        mov ah, al
        call wm_tree_remove             ; AL = a tile beside where it was
        cmp [wm_ws_tile + bx], ah
        jne .out
        mov [wm_ws_tile + bx], al
.out:   mov al, ah
        or byte [si + wm_win_t.flags], WM_WIN_FLOAT
        mov byte [si + wm_win_t.node], WM_NONE
        call wm_z_push
        call su_drop
        pop si
        pop bx
        pop ax
        ret

; float_rule_now: a window that is open already (a terminal window its graphical program has just taken over) is
; found to have a rule: when the rule says "float" and the window is a tile, it floats from now, in the rule's
; size. The rule is used up; the screen is the caller's to draw again.
;   in:  AL = the window, wm_open = its rule
;   out: CF set when the window was made to float; else CF clear
float_rule_now:
        push si
        test byte [wm_open + conf_rule_t.flags], CONF_RULE_FLOAT
        jz .no
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .no
        call float_untile
        test byte [wm_open + conf_rule_t.flags], CONF_RULE_NOTITLE
        jz .titled
        or byte [si + wm_win_t.flags], WM_WIN_BARE
.titled:
        call float_default
        call wm_open_clear
        pop si
        stc
        ret
.no:    call wm_open_clear
        pop si
        clc
        ret
