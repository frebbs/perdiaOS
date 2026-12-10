; user/wm/wm.inc: the window manager: windows, workspaces, focus, and what its keys do.
;
; Job: perdiaOS's graphical screen, a keyboard-driven DYNAMIC TILING window manager modelled on Hyprland (PLAN.md,
; "The graphical system"; docs/GUI.md), in the window server /bin/wm. It acts only while the server has the screen
; (wm_on: between /dev/fb0's FB_EV_ACQUIRE and FB_EV_RELEASE); the rest of the time it keeps its state and draws
; nothing. Lifted from the kernel's former kernel/wm/wm.inc (step 14): the same dispatchers, the same layout and drawing.
;
; WINDOWS AND WORKSPACES. A window (wm_win_t) is on one of nine WORKSPACES, with a TILE (its rectangle, border
; included) worked out by the dwindle layout (user/wm/layout.inc). A TERMINAL window is a terminal of the server's
; (user/wm/vt.inc) on a pseudo-terminal, ttyN, with a shell or a command on it (user/wm/term.inc): Alt+Enter
; ("exec") opens one with a shell, Alt+R ("exec, launch") one running the application launcher, /bin/launch. A
; GRAPHICAL window is a program's, through /dev/win (user/wm/window.inc). Alt+Q ("killactive") closes the focused
; window: a terminal's master is closed, so its terminal hangs up and its processes get SIGHUP; a graphical one's
; program is asked to close. When a window's shell ends, its window closes (wm_close_terminal), as a Wayland
; terminal's window closes with its shell. Each workspace remembers its focused window and its fullscreen one; only
; the workspace shown is drawn.
;
; KEYS. While the server has the screen, every key comes to it as an event of /dev/fb0 (FB_EV_KEY), but the keys that
; switch screens (Alt+F1 and the others), which the kernel keeps. wm_key looks for it in the binds table
; (user/wm/config.inc; Alt is the mod key) and runs its dispatcher, one of the wm_act_* routines below; any other
; key goes to the focused window: a terminal's master (term_key), or a graphical window's program (win_key).
;
; The drawing is user/wm/paint.inc's (windows, animations) and user/wm/bar.inc's (the top bar).

WM_MAX_WINDOWS      equ 16              ; terminal windows (VT_MAX) and graphical ones (WIN_MAX) share them (a power of 2)
WM_WORKSPACES       equ CONF_WM_WORKSPACES  ; 9 (lib/conf_wm.inc)
WM_NONE             equ 0xFF            ; no window, no node
WM_WIN_USED         equ 0x01            ; wm_win_t.flags
WM_WIN_GFX          equ 0x02            ;   a graphical window: its .vt is its win_rec_t (user/wm/window.inc)
WM_WIN_FLOAT        equ 0x04            ;   a floating window: over the tiles, in no tree (user/wm/float.inc)
WM_WIN_BARE         equ 0x08            ;   a floating window with no title bar (the launcher)
WM_WIN_MIN          equ 0x10            ;   the desktop session's: minimised (hidden, in no order: user/wm/desk.inc)
WM_WIN_MAXED        equ 0x20            ;   maximised (filling the work area)
WM_WIN_KIND         equ 0xC0            ;   the desk's kinds (WIN_KIND_* in the top two bits; 0: a normal window):
WM_WIN_DESKTOP      equ WIN_KIND_DESKTOP << 6   ; the desktop's window,
WM_WIN_DOCK         equ WIN_KIND_DOCK << 6      ; a dock,
WM_WIN_POPUP        equ WIN_KIND_POPUP << 6     ; a popup
WM_WIN_SHIFT        equ 4               ; a window record is 16 bytes
WM_BAR_HEIGHT       equ 20              ; the top bar's scan lines

; One window.
struc wm_win_t
    .flags      resb 1                  ; WM_WIN_USED
    .ws         resb 1                  ; its workspace, 0-8
    .node       resb 1                  ; its leaf in the workspace's tree (WM_NONE: a floating window has none)
    .number     resb 1                  ; n of its name, "ttyn" (0 for a graphical window)
    .vt         resw 1                  ; its terminal (a vt_t); a graphical window's record (a win_rec_t)
    .rect       resb rect_t_size        ; its tile, at the last layout
    .serial     resw 1                  ; its serial: given at its opening, never 0 (the desktop's list names it so)
endstruc

        section .rodata
; The dispatchers' routines, in WM_ACT_* order (user/wm/config.inc).
wm_actions          dw wm_act_exec, wm_act_killactive, wm_act_movefocus, wm_act_swapwindow
                    dw wm_act_workspace, wm_act_movetows, wm_act_fullscreen
                    dw wm_act_togglefloating, wm_act_centerwindow, wm_act_moveactive, wm_act_resizeactive
                    dw wm_act_cyclenext, wm_act_none, wm_act_none   ; (movewindow, resizewindow: a mouse's)
                    dw wm_act_showconfig, wm_act_exit, desk_act_menu

        section .data
wm_ws_root          times WM_WORKSPACES db WM_NONE      ; each workspace's tree (its root node)
wm_ws_focus         times WM_WORKSPACES db WM_NONE      ; each workspace's focused window
wm_ws_full          times WM_WORKSPACES db WM_NONE      ; each workspace's fullscreen window

        section .bss
wm_wins             resb WM_MAX_WINDOWS * wm_win_t_size
wm_ws               resb 1              ; the workspace shown, 0-8
wm_on               resb 1              ; 1 while the server has the screen (between acquire and release)
        alignb 2
wm_title_now        resw 1              ; wm_place_terminal: the window's title bar's height

        section .text

; wm_init: the window manager's first state: the settings' and binds' defaults, no window yet.
;   in:  nothing
;   out: nothing
wm_init:
        jmp wm_config_defaults

; wm_win: a window's record.
;   in:  AL = the window's number
;   out: SI = its wm_win_t
wm_win:
        push ax
        push cx
        xor ah, ah
        mov cl, WM_WIN_SHIFT
        shl ax, cl
        add ax, wm_wins
        mov si, ax
        pop cx
        pop ax
        ret

; wm_focused: the focused window of the workspace shown.
;   in:  nothing
;   out: CF clear and AL = the window; or CF set when the workspace has none
wm_focused:
        push bx
        mov bl, [wm_ws]
        xor bh, bh
        mov al, [wm_ws_focus + bx]
        pop bx
        cmp al, WM_NONE
        je .none
        clc
        ret
.none:  stc
        ret

; wm_key: a key from /dev/fb0 (FB_EV_KEY): run its bind, or send it on to the focused window: a graphical window's
; program (win_key), or a terminal's master (term_key).
;   in:  AL = the character, AH = the key code, BL = the modifiers (WM_MOD_*)
;   out: nothing
wm_key:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        and bl, WM_MODS
        mov cl, [wm_bind_count]
        xor ch, ch
        jcxz .unbound
        mov si, wm_binds
.bind:  cmp [si + wm_bind_t.key], ah
        jne .next
        cmp [si + wm_bind_t.mods], bl
        jne .next
        mov al, [si + wm_bind_t.arg]
        mov bl, [si + wm_bind_t.action]
        xor bh, bh
        shl bx, 1
        PROF_CANCEL PROF_KEY            ; (a bind's key is measured as the bind: user/wm/prof.inc)
        PROF_BEGIN PROF_BIND
        call [wm_actions + bx]
        PROF_END PROF_BIND
        jmp .taken
.next:  add si, wm_bind_t_size
        loop .bind
.unbound:
        call win_key                    ; to a graphical window's program (CF set),
        jc .done
        call term_key                   ; or to the focused terminal (none on an empty workspace)
        jmp .done
.taken: stc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; wm_act_exec: "exec": open a terminal window and focus it: a pseudo-terminal, ttyN, with its first process (a
; shell, or the bind's command: "exec, launch") started on it (user/wm/term.inc). It splits the tile focused last
; on the workspace shown, or opens as the bind's rule says ("exec, [workspace 3] clock", "[float] launch":
; user/wm/rules.inc): on that workspace, switching to it unless "silent"; floating.
;   in:  AL = the bind's command: 0 for a shell, else its place in wm_exec_text in units of 4 bytes (its rule is just
;        before it)
;   out: nothing
wm_act_exec:
        push ax
        push bx
        push dx
        push di
        mov dl, [wm_ws]                 ; DL = the workspace, DH = 1 for "silent"
        xor dh, dh
        xor di, di                      ; DI = the command's text, or 0 for a shell
        call wm_open_clear              ; (tiled, unless the command's rule says "float": wm_exec_rule)
        test al, al
        jz .shell
        xor ah, ah
        mov di, ax
        shl di, WM_EXEC_UNIT_SHIFT      ; (a place is in units of 4 bytes)
        add di, wm_exec_text
        call wm_exec_rule               ; DL, DH and wm_open from the rule
        cmp byte [di], 0
        jne .shell
        xor di, di                      ; "[rule] terminal": a shell
.shell: call wm_exec_window
        pop di
        pop dx
        pop bx
        pop ax
        ret

; wm_exec_window: open a terminal window for a command (or a shell) and put it on a workspace: the work of "exec"
; and of the launcher's spawn request (user/wm/spawn.inc).
;   in:  DI = the command (zero-terminated; it must last as long as the window), or 0 for a shell; DL = the
;        workspace, DH = 1 for "silent", wm_open = how it opens (used up)
;   out: CF clear and BX = its terminal; or CF set when there is no room (no window, no terminal, no process)
wm_exec_window:
        PROF_OPEN_BEGIN
        push ax
        push cx
        push si
        xor al, al                      ; a free window record
.free:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .found
        inc al
        cmp al, WM_MAX_WINDOWS
        jb .free
        stc
        jmp .done                       ; all in use: nothing happens
.found: call term_open                  ; BX = the terminal (DI: the command)
        jc .done
        mov byte [si + wm_win_t.flags], WM_WIN_USED
        mov cl, [bx + vt_t.number]
        mov [si + wm_win_t.number], cl
        mov [si + wm_win_t.vt], bx
        push si
        call term_name_of               ; SI = the program's name, for its title
        push di
        lea di, [bx + vt_t.program]
        mov cx, PROC_NAME_MAX - 1
        call str_copy
        pop di
        pop si
        call wm_term_rules              ; the window rules for its program (user/wm/rules.inc)
        call wm_open_on
        PROF_OPENED
        clc
.done:  pop si
        pop cx
        pop ax
        ret

; wm_act_killactive: "killactive": close the focused window: a terminal's hangs up (wm_close); a graphical window's
; program is asked to close (win_close_request).
;   in:  nothing used
;   out: nothing
wm_act_killactive:
        push ax
        call wm_focused
        jc .done
        call wm_kill
.done:  pop ax
        ret

; wm_act_none: a dispatcher that is a mouse button's ("movewindow", "resizewindow": user/wm/pointer.inc), should a
; key be bound to it: nothing.
;   in:  nothing used
;   out: nothing
wm_act_none:
        ret

; wm_kill: close a window as "killactive" does the focused one (a pointer's click on a close mark does it to any).
;   in:  AL = the window
;   out: nothing
wm_kill:
        push si
        call win_record_of
        jnc .ask
        call wm_close
        jmp .done
.ask:   call win_close_request
.done:  pop si
        ret

; wm_close_terminal: a terminal's first process has ended (user/wm/term.inc): close its window, wherever it is; with
; no window (a graphical program took its place: user/wm/window.inc), the terminal alone is closed.
;   in:  BX = the terminal (a vt_t)
;   out: nothing
wm_close_terminal:
        push ax
        push si
        xor al, al
.find:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        cmp [si + wm_win_t.vt], bx
        jne .next
        call wm_close
        jmp .done
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .find
        call term_close
.done:  pop si
        pop ax
        ret

; wm_close: close a window: out of its workspace (wm_detach: the focus there, if it had it, goes to the tile beside
; it or the one focused last); a terminal's is hung up and closed (term_close), a graphical window's record freed;
; its workspace is drawn again when it is shown: laid out again for a tile; for a floating window only what it
; covered (float_gone_repair).
;   in:  AL = the window
;   out: nothing
wm_close:
        PROF_BEGIN PROF_CLOSE
        push ax
        push bx
        push dx
        push si
        call desk_closed                ; (the desktop's list; the pointer over its dots: user/wm/desk.inc)
        call wm_win
        mov dl, [si + wm_win_t.ws]      ; DL = its workspace
        call float_leaving              ; (a floating window in sight: what it uncovers)
        call anim_closing               ; (on the screen: its outline shrinks away at the next painting)
        call ptr_window_gone            ; (a pointer's drag of it, or its grab of the pointer, is over)
        call wm_z_remove
        call wm_detach
        mov bx, [si + wm_win_t.vt]
        call vt_freeze
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        mov byte [si + wm_win_t.flags], 0
        jz .terminal
        mov byte [bx + win_rec_t.flags], 0      ; a graphical window: its record is free
        jmp .drawn
.terminal:
        xor al, al
        call vt_show
        call term_close
.drawn: cmp byte [wm_on], 0
        je .thaw
        cmp dl, [wm_ws]
        jne .bar
        call float_gone_repair
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        jmp .thaw
.bar:   call wm_bar_paint               ; another workspace: only its mark in the bar may change
.thaw:  call vt_thaw
        mov word [anim_gone + rect_t.w], 0
        pop si
        pop dx
        pop bx
        pop ax
        PROF_END PROF_CLOSE
        jmp wm_spawn_closed             ; (a command that waited for this window to go: user/wm/spawn.inc)

; wm_act_movefocus: "movefocus": focus the window beside the focused one in a direction (not while one is
; fullscreen).
;   in:  AL = the direction (WM_DIR_*)
;   out: nothing
wm_act_movefocus:
        push ax
        push dx
        call wm_neighbour_of_focus
        jc .done
        call wm_focus
.done:  pop dx
        pop ax
        ret

; wm_act_swapwindow: "swapwindow": swap the focused window with the one beside it in a direction; it keeps the focus.
;   in:  AL = the direction (WM_DIR_*)
;   out: nothing
wm_act_swapwindow:
        push ax
        push dx
        call wm_neighbour_of_focus
        jc .done
        mov ah, al
        call wm_focused
        call wm_tiles                   ; (a floating window has no place in the tree to swap)
        jc .done
        PROF_BEGIN PROF_MOVE
        call wm_swap
        call vt_freeze
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
        PROF_END PROF_MOVE
.done:  pop dx
        pop ax
        ret

; wm_tiles: are two windows both tiles?
;   in:  AL, AH = the windows
;   out: CF clear when both are; CF set when one floats
wm_tiles:
        push si
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .no
        xchg al, ah
        call wm_win
        xchg al, ah
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jnz .no
        pop si
        clc
        ret
.no:    pop si
        stc
        ret

; wm_neighbour_of_focus: the window beside the focused one, in a direction.
;   in:  AL = the direction
;   out: CF clear and AL = that window; or CF set when there is none, no focus, or a fullscreen window
wm_neighbour_of_focus:
        push bx
        push dx
        mov dl, al
        xor bh, bh
        mov bl, [wm_ws]
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .none
        call wm_focused
        jc .done
        call wm_neighbour
        jmp .done
.none:  stc
.done:  pop dx
        pop bx
        ret

; wm_focus: give the focus to a window of the workspace shown: its border and the old one's are drawn again, its
; terminal gets the cursor, and the bar shows its title. A floating window is raised over the others.
;   in:  AL = the window
;   out: nothing
wm_focus:
        push ax
        push bx
        push si
        call desk_focusable             ; (a dock never has the keyboard: user/wm/desk.inc)
        jc .done
        mov byte [desk_dirty], 1
        xor bh, bh
        mov bl, [wm_ws]
        mov ah, [wm_ws_focus + bx]
        cmp ah, al
        je .done
        mov [wm_ws_focus + bx], al
        call vt_freeze
        call float_focused              ; (a tile: remembered; a floating window: raised)
        jc .raised
        call wm_paint_border
        jmp .old
.raised:
        call wm_paint_window            ; it was under another: all of it is in sight now
.old:   cmp ah, WM_NONE
        je .new
        xchg al, ah
        call wm_paint_border
        push ax
        mov ah, WIN_EV_FOCUS_OUT
        call win_signal                 ; (a graphical window's program is told)
        pop ax
        xchg al, ah
.new:   push ax
        mov ah, WIN_EV_FOCUS_IN
        call win_signal
        pop ax
        call wm_vt_of
        call vt_set_focus
        call wm_bar_paint
        call vt_thaw
.done:  pop si
        pop bx
        pop ax
        ret

; wm_act_workspace: "workspace": show another workspace (sliding, when animations are on).
;   in:  AL = its number, 1-9
;   out: nothing
wm_act_workspace:
        push ax
        push dx
        dec al
        cmp al, [wm_ws]
        je .done
        mov dl, [wm_ws]                 ; DL = the old one, DH = the new one
        mov dh, al
        mov [wm_ws], al
        call desk_follow                ; (the desktop's own windows are on every workspace)
        call vt_freeze
        call wm_relayout
        call wm_bar_paint
        call wm_anim_slide
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
.done:  pop dx
        pop ax
        ret

; wm_act_movetows: "movetoworkspace": move the focused window to another workspace (splitting the focused window
; there) and show that workspace, as Hyprland does.
;   in:  AL = the workspace's number, 1-9
;   out: nothing
wm_act_movetows:
        push ax
        push dx
        mov dl, al
        dec dl                          ; DL = the workspace
        xor dh, dh                      ; not silent
        call wm_focused
        jc .done
        call wm_move_window
.done:  pop dx
        pop ax
        ret

; wm_act_fullscreen: "fullscreen": the focused window covers the whole screen, bar included, or stops doing so.
;   in:  nothing used
;   out: nothing
wm_act_fullscreen:
        push ax
        push bx
        call wm_focused
        jc .done
        xor bh, bh
        mov bl, [wm_ws]
        cmp [wm_ws_full + bx], al
        jne .set
        mov al, WM_NONE
.set:   mov [wm_ws_full + bx], al
        call wm_bar_stale               ; the bar is covered, or uncovered: all of it is drawn next time
        call vt_freeze
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
.done:  pop bx
        pop ax
        ret

; wm_relayout: lay out the workspace shown and give every window's terminal its place: the windows shown get their
; tile's size in cells, the others are taken off the
; screen; the focused window's terminal gets the cursor. Nothing is drawn (the caller holds a vt_freeze, and paints).
;   in:  nothing
;   out: nothing
wm_relayout:
        push ax
        push bx
        push dx
        push si
        mov dl, [wm_ws]
        call wm_layout
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next                       ; a graphical window has no terminal to place (it is exposed when drawn)
        mov bx, [si + wm_win_t.vt]
        push ax
        xor al, al
        call vt_show                    ; off while it changes
        pop ax
        call wm_visible
        jc .next
        call wm_place_terminal
        push ax
        mov al, 1
        call vt_show
        pop ax
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        xor bx, bx
        call wm_focused
        jc .focus
        call wm_vt_of
.focus: call vt_set_focus
        pop si
        pop dx
        pop bx
        pop ax
        ret

; wm_vt_of: the terminal that gets a window's keyboard focus.
;   in:  AL = the window (in use)
;   out: BX = its terminal; 0 for a graphical window (its keys go to its program: win_key)
wm_vt_of:
        push si
        call wm_win
        mov bx, [si + wm_win_t.vt]
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jz .done
        xor bx, bx
.done:  pop si
        ret

; wm_visible: is a window on the screen: the window manager shown, the window on the workspace shown, and no other
; window fullscreen there?
;   in:  AL = the window (in use)
;   out: CF clear when it is; CF set when not
wm_visible:
        push bx
        push si
        cmp byte [wm_on], 0
        je .no
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MIN
        jnz .no                         ; (minimised: user/wm/desk.inc)
        mov bl, [si + wm_win_t.ws]
        cmp bl, [wm_ws]
        jne .no
        xor bh, bh
        cmp byte [wm_ws_full + bx], WM_NONE
        je .yes
        cmp [wm_ws_full + bx], al
        jne .no
.yes:   clc
        jmp .done
.no:    stc
.done:  pop si
        pop bx
        ret

; wm_border_of: a window's border thickness: border_size, or none for a fullscreen window.
;   in:  AL = the window
;   out: CL = the thickness
wm_border_of:
        push bx
        push si
        call wm_win
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        call desk_border                ; CL = border_size, or the desktop session's
        cmp [wm_ws_full + bx], al
        jne .done
        xor cl, cl
.done:  pop si
        pop bx
        ret

; wm_place_terminal: size a window's terminal to its tile: the cells that fit inside the border, the first column
; on a byte (a multiple of 8 pixels). Its grid keeps the text that still fits (vt_place), and its pseudo-terminal is
; told the size (term_size: TIOCSWINSZ).
;   in:  AL = the window
;   out: nothing
wm_place_terminal:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        call wm_title_of
        mov [wm_title_now], dx          ; the title bar's height, when it has one (user/wm/decor.inc)
        call wm_border_of
        xor ch, ch                      ; CX = the border
        call wm_win
        mov bx, [si + wm_win_t.rect + rect_t.x]
        add bx, cx                      ; BX = the inside's left edge
        add bx, GFX_GLYPH_WIDTH - 1
        and bx, ~(GFX_GLYPH_WIDTH - 1)  ; up to a byte
        mov ax, [si + wm_win_t.rect + rect_t.x]
        add ax, [si + wm_win_t.rect + rect_t.w]
        sub ax, cx                      ; the inside's right edge
        sub ax, bx
        sar ax, 1
        sar ax, 1
        sar ax, 1                       ; AX = the columns
        mov dl, VT_COLS
        call .clamp
        mov dh, al                      ; DH = the columns
        mov ax, [si + wm_win_t.rect + rect_t.h]
        sub ax, cx
        sub ax, cx
        sub ax, [wm_title_now]          ; (less a floating window's title bar)
        mov cl, 4
        sar ax, cl                      ; AX = the rows (16 scan lines each)
        mov dl, VT_ROWS
        call .clamp
        mov ch, al                      ; CH = the rows
        mov cl, dh                      ; CL = the columns
        push cx
        call wm_border_of
        xor ch, ch
        mov ax, [si + wm_win_t.rect + rect_t.y]
        add ax, cx
        add ax, [wm_title_now]          ; the first scan line inside
        mov dx, GFX_LINE_BYTES
        mul dx
        mov cl, DRAW_BYTE_SHIFT
        shr bx, cl
        add ax, bx
        mov di, ax                      ; DI = the top-left cell's first byte
        pop cx
        mov bx, [si + wm_win_t.vt]
        xor al, al
        call vt_place
        call term_size
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
.clamp:                                 ; AX = AX within 1 to DL
        cmp ax, 1
        jge .low
        mov ax, 1
.low:   cmp al, dl
        jbe .high
        mov al, dl
.high:  ret

