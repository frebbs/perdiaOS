; user/wm/float_keys.inc: moving, resizing and choosing floating windows: the keys' dispatchers.
;
; Job: what a person does to floating windows (user/wm/float.inc keeps them), as Hyprland names its dispatchers:
;       togglefloating      Alt+V               the focused window floats over the tiles, or is tiled again
;       centerwindow        Alt+C               a floating window to the middle of the screen
;       moveactive DX DY    Alt+Ctrl+arrows     move it by so many pixels (the default binds: 16)
;       resizeactive DX DY  Alt+Ctrl+Shift+arrows   make it wider and taller by so many (its top-left corner stays)
;       cyclenext           Alt+N               the focus to the next window of the workspace, floating ones too
; A "moveactive" or "resizeactive" bind's argument is two numbers; a bind's record has one byte for its argument
; (user/wm/config.inc), so the two are kept in wm_pairs and the byte is their number there.
; wm_float_move and wm_float_resize take a window and a distance: they are what a POINTER dragging a title bar or
; a border calls too (user/wm/pointer.inc).

WM_PAIRS_MAX        equ 16              ; moves ("moveactive", "resizeactive") the binds may name
WM_PAIR_SHIFT       equ 2               ; a move is two words: dx, dy

        section .bss
wm_pair_count       resb 1              ; the moves the binds name: how many,
        alignb 2
wm_pairs            resw WM_PAIRS_MAX * 2   ;   and each one's dx, dy

        section .text

; wm_float_move: move a floating window by a number of pixels (the keys' "moveactive"; a pointer's drag).
;   in:  AL = the window, CX = dx, DX = dy
;   out: nothing
wm_float_move:
        push si
        push di
        call float_new_from
        add [float_new + rect_t.x], cx
        add [float_new + rect_t.y], dx
        call float_change
        pop di
        pop si
        ret

; wm_float_resize: make a floating window wider and taller by a number of pixels (the keys' "resizeactive"; a
; pointer's drag of its border). Its top-left corner stays.
;   in:  AL = the window, CX = dx, DX = dy
;   out: nothing
wm_float_resize:
        push si
        push di
        call float_new_from
        add [float_new + rect_t.w], cx
        add [float_new + rect_t.h], dx
        call float_change
        pop di
        pop si
        ret

; float_new_from: float_new = a window's rectangle as a floating window now.
;   in:  AL = the window
;   out: nothing; SI, DI changed
float_new_from:
        push cx
        call float_rect_of
        mov si, di
        mov di, float_new
        mov cx, rect_t_size / 2
        rep movsw
        pop cx
        ret

; wm_act_togglefloating: "togglefloating": the focused window floats over the tiles (where it floated last, or in
; the middle), or is tiled again (it splits the tile focused last). Nothing in the desktop session.
;   in:  nothing used
;   out: nothing
wm_act_togglefloating:
        pusha
        cmp byte [wm_desk], 0
        jne .done                       ; (the desktop session: every window floats)
        call wm_focused
        jc .done
        call wm_win
        mov dl, [si + wm_win_t.ws]
        xor bh, bh
        mov bl, dl
        cmp [wm_ws_full + bx], al
        je .done                        ; (a fullscreen window stays as it is)
        call vt_freeze
        call su_drop
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .tile
        call float_untile
        call float_rect_of
        cmp word [di + rect_t.w], 0
        jne .paint                      ; where it floated last
        call wm_open_clear
        call float_default
        jmp .paint
.tile:  call float_leaving
        call wm_z_remove
        and byte [si + wm_win_t.flags], ~(WM_WIN_FLOAT | WM_WIN_BARE) & 0xFF
        call wm_tree_insert
        mov [wm_ws_tile + bx], al
        call float_gone_forget
.paint: call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
.done:  popa
        ret

; wm_act_centerwindow: "centerwindow": the focused window, when it floats, goes to the middle of the screen.
;   in:  nothing used
;   out: nothing
wm_act_centerwindow:
        push ax
        push si
        push di
        call wm_focused
        jc .done
        call float_new_from
        mov di, float_new
        call float_centre
        call float_change
.done:  pop di
        pop si
        pop ax
        ret

; wm_act_moveactive: "moveactive": move the focused window, when it floats, by the bind's dx, dy.
;   in:  AL = the move's number in wm_pairs
;   out: nothing
wm_act_moveactive:
        push ax
        push cx
        push dx
        call float_pair                 ; CX, DX
        call wm_focused
        jc .done
        call wm_float_move
.done:  pop dx
        pop cx
        pop ax
        ret

; wm_act_resizeactive: "resizeactive": make the focused window, when it floats, wider and taller by the bind's dx,
; dy.
;   in:  AL = the move's number in wm_pairs
;   out: nothing
wm_act_resizeactive:
        push ax
        push cx
        push dx
        call float_pair
        call wm_focused
        jc .done
        call wm_float_resize
.done:  pop dx
        pop cx
        pop ax
        ret

; float_pair: a bind's move.
;   in:  AL = its number in wm_pairs
;   out: CX = dx, DX = dy
float_pair:
        push bx
        mov bl, al
        xor bh, bh
        shl bx, WM_PAIR_SHIFT
        mov cx, [wm_pairs + bx]
        mov dx, [wm_pairs + bx + 2]
        pop bx
        ret

; wm_pair_add: keep a move for a bind (user/wm/config.inc).
;   in:  conf_wm_pair = dx, dy
;   out: CF clear and AH = its number in wm_pairs (one that holds the same move already, or a new one); or CF set
;        when the table is full
wm_pair_add:
        push bx
        push cx
        push dx
        mov cx, [conf_wm_pair]
        mov dx, [conf_wm_pair + 2]
        xor bx, bx
        xor ah, ah
.find:  cmp ah, [wm_pair_count]
        jae .new
        cmp [wm_pairs + bx], cx
        jne .other
        cmp [wm_pairs + bx + 2], dx
        je .done                        ; (CF clear)
.other: add bx, 1 << WM_PAIR_SHIFT
        inc ah
        jmp .find
.new:   cmp ah, WM_PAIRS_MAX
        cmc
        jc .done
        mov [wm_pairs + bx], cx
        mov [wm_pairs + bx + 2], dx
        inc byte [wm_pair_count]
        clc
.done:  pop dx
        pop cx
        pop bx
        ret

; wm_act_cyclenext: "cyclenext": the focus goes to the next window of the workspace shown, tiles and floating
; windows alike, in the order they were opened (not while one is fullscreen); in the desktop session (Alt+Tab too)
; the desk's own windows are passed by and a minimised window is shown again.
;   in:  nothing used
;   out: nothing
wm_act_cyclenext:
        push ax
        push bx
        push cx
        push si
        xor bh, bh
        mov bl, [wm_ws]
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .done
        mov cx, WM_MAX_WINDOWS - 1      ; CX = the windows after the focused one
        call wm_focused
        jnc .next
        mov al, WM_MAX_WINDOWS - 1      ; (no focus: a minimised window may be the only one: all, from the first)
        inc cx
.next:  inc al
        and al, WM_MAX_WINDOWS - 1
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .skip
        cmp [si + wm_win_t.ws], bl
        jne .skip
        call desk_cycle_take            ; (not the desk's windows; a minimised one shown again: user/wm/desk.inc)
        jc .skip
        call wm_focus
        jmp .done
.skip:  loop .next
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret
