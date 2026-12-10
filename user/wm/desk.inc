; user/wm/desk.inc: the desktop session: its windows' kinds, the work area, minimising and maximising, the list.
;
; Job: the window server's half of the DESKTOP SESSION (decided 2026-12-10, PLAN.md, "the desktop session is two
; programs"; docs/GUI.md, "The desktop session"; docs/WINDOWS.md, "The desktop's protocol"). The login screen starts
; "wm -s desktop" (wm_session, user/bin/wm.asm); then every window FLOATS (the floating windows' machinery:
; user/wm/float.inc, occlude.inc, shadow.inc, saveunder.inc), there is no bar, and the server starts /bin/desk, the
; taskbar, the launcher menu and the desktop's icons, a C program drawing through libwin as any program does (or,
; without it, a terminal window, so that the session is usable alone). What the desk cannot do alone is here:
;   - KINDS of window (WIN_CREATE_KIND): the DESKTOP (the whole screen, below every other window: the wallpaper is
;     the server's, drawn as its "background", so the desk draws only its icons; decided 2026-12-10: a request is
;     copied twice, from the program to the kernel's ring and from there to the server, so the wallpaper's 38 400
;     bytes a plane are not sent as requests on a PS/2), a DOCK (above every normal window, never covered, never
;     given the keyboard; its strip, from its top to the screen's bottom, is kept out of the WORK AREA), a POPUP
;     (above everything, given the keyboard; a click outside it or Esc sends it WIN_EV_DISMISS). The order of the
;     floating windows (wm_z) keeps four BANDS, desktop, normal windows, docks, popups: a window raised goes to the
;     top of its own band (wm_z_push). A kind's window follows the workspace shown (desk_follow).
;   - MINIMISE (WM_WIN_MIN: hidden, out of the order, kept in the list), MAXIMISE (WM_WIN_MAXED: the work area; its
;     rectangle before is kept in desk_saved), RESTORE, FOCUS and CLOSE, asked by the pointer on a title bar's dots
;     (user/wm/desk_look.inc) or by the desk's WIN_REQ_ACT naming a window's SERIAL (wm_win_t.serial: a number given
;     at opening, never 0, never given again while the server runs, unlike the window's place in wm_wins).
;   - the LIST of windows (win_list_t: user/wm/desk_list.inc), built again when something it shows may have changed
;     (desk_dirty, set here and by the window manager's routines that open, close, focus and retitle windows).
;   - the "menu" dispatcher (Alt+Space in this session: desk_config): WIN_EV_MENU to the desk.
; In the tiling session none of this acts: a kind's window is a normal one, and nothing is published.

DESK_BORDER         equ 1               ; a window's border in this session: one line
DESK_DOCK_W         equ 624             ; a dock's place until the desk says another (WIN_REQ_PLACE): a bar 32 pixels
DESK_DOCK_H         equ 32              ;   tall, 8 from the sides and 4 above the bottom edge,
DESK_DOCK_X         equ 8
DESK_DOCK_Y         equ GFX_HEIGHT - 4 - DESK_DOCK_H
DESK_DOCK_GAP       equ 4               ; between the work area and a dock's top
DESK_POPUP_W        equ 256             ; a popup's place until the desk says another: over the dock, at the left
DESK_POPUP_H        equ 320
DESK_POPUP_X        equ DESK_DOCK_X
DESK_POPUP_Y        equ DESK_DOCK_Y - DESK_DOCK_GAP - DESK_POPUP_H
DESK_KIND_MIN       equ 8               ; a kind's window may be this small (a floating window's least is larger)
DESK_KEY_ESC        equ 0x01            ; the keyboard driver's key codes (kernel/drivers/kbd.inc, KBD_KEY_*)
DESK_KEY_TAB        equ 0x0F
DESK_KEY_SPACE      equ 0x39

        section .rodata
desk_path           db "/bin/desk", 0
desk_arg0           db "desk", 0
desk_argv           dw desk_arg0, 0
desk_envp           dw 0
; The session's binds, added after the configuration is read when their keys are free (desk_config).
desk_binds          db WM_MOD_ALT, DESK_KEY_SPACE, WM_ACT_MENU, 0
                    db WM_MOD_ALT, DESK_KEY_TAB, WM_ACT_CYCLE, 0
desk_binds_end:
; The kinds' first places (desk_open_kind): the desktop's window, a dock, a popup.
desk_places         dw 0, 0, GFX_WIDTH, GFX_HEIGHT
                    dw DESK_DOCK_X, DESK_DOCK_Y, DESK_DOCK_W, DESK_DOCK_H
                    dw DESK_POPUP_X, DESK_POPUP_Y, DESK_POPUP_W, DESK_POPUP_H

        section .data
wm_top              dw WM_BAR_HEIGHT    ; the work area's top: under the bar; 0 in this session (float_fit)
desk_bottom         dw GFX_HEIGHT       ; the work area's bottom: above the docks (desk_area)
float_min_w         dw WM_FLOAT_MIN_W   ; the least a floating window may be (float_fit; less for a kind's window)
float_min_h         dw WM_FLOAT_MIN_H

        section .bss
wm_desk             resb 1              ; 1 in the desktop session
desk_dirty          resb 1              ; 1 when the list may have changed (desk_publish)
desk_kind_new       resb 1              ; the kind of the window being opened (win_create), WM_WIN_* bits
        alignb 2
desk_serial         resw 1              ; the last serial given
desk_saved          resb WM_MAX_WINDOWS * rect_t_size   ; each window's rectangle before it was maximised
desk_area           resb rect_t_size    ; the work area (desk_area_of)

        section .text

; desk_session: "-s desktop": this server is the desktop session's (the file's header): no bar, the work area from
; the screen's top.
;   in:  nothing
;   out: nothing
desk_session:
        mov byte [wm_desk], 1
        mov word [wm_top], 0
        mov word [wm_desktop + rect_t.y], 0             ; (the area the wallpaper fills: all of the screen,
        mov word [wm_desktop + rect_t.h], GFX_HEIGHT    ;  and no bar to leave out: user/wm/paint.inc)
        mov word [wm_bar_area + rect_t.h], 0
        mov word [wm_bar_area + rect_t.w], 0
        ret

; desk_start: the session's first program: /bin/desk, started as a process of the server's (its children are
; collected by term_reap), on the server's own terminal (tty1), with none of the server's other descriptors.
;   in:  nothing
;   out: CF clear when it was started; CF set in the tiling session, or when there is no /bin/desk or no room
desk_start:
        cmp byte [wm_desk], 0
        je .no
        pusha
        mov bx, desk_path
        mov cx, O_RDONLY
        call open                       ; is it there?
        jc .none
        mov bx, ax
        call close
        call fork
        jc .none
        test ax, ax
        jnz .started
        mov bx, 3                       ; the child: the server's descriptors closed (0-2 stay: tty1)
.close: call close
        inc bx
        cmp bx, TERM_FILES_MAX
        jb .close
        mov bx, desk_path
        mov cx, desk_argv
        mov dx, desk_envp
        call execve
        mov bx, TERM_NO_PROGRAM
        call _exit
.started:
        popa
        clc
        ret
.none:  popa
.no:    stc
        ret

; desk_config: a configuration has been read: in this session the binds it lacks of the session's own (Alt+Space
; the launcher menu, Alt+Tab the next window) are added.
;   in:  nothing
;   out: nothing
desk_config:
        cmp byte [wm_desk], 0
        je .done
        pusha
        mov si, desk_binds
.bind:  mov bl, [si]                    ; BL = the modifiers, BH = the key
        mov bh, [si + 1]
        mov di, wm_binds
        mov cl, [wm_bind_count]
        xor ch, ch
        jcxz .add
.look:  cmp [di + wm_bind_t.key], bh
        jne .other
        cmp [di + wm_bind_t.mods], bl
        je .next                        ; bound already: the configuration's stays
.other: add di, wm_bind_t_size
        loop .look
.add:   mov al, [si + 2]
        mov ah, [si + 3]
        call wm_bind_add
.next:  add si, 4
        cmp si, desk_binds_end
        jb .bind
        popa
.done:  ret

; desk_kind_of: a window's kind.
;   in:  AL = the window
;   out: AH = its kind bits (WM_WIN_KIND of its flags: 0 for a normal window); ZF set when it is a normal one
desk_kind_of:
        push si
        call wm_win
        mov ah, [si + wm_win_t.flags]
        and ah, WM_WIN_KIND
        pop si
        ret

; desk_band: a window's band in the order of floating windows (the file's header): the desktop 0, normal windows 1,
; docks 2, popups 3.
;   in:  AL = the window
;   out: DL = its band
desk_band:
        push ax
        call desk_kind_of
        mov dl, 1
        jz .done
        mov dl, 0
        cmp ah, WM_WIN_DESKTOP
        je .done
        mov dl, 2
        cmp ah, WM_WIN_DOCK
        je .done
        mov dl, 3
.done:  pop ax
        ret

; wm_z_top: is a floating window the topmost of its band (nothing of its band or lower above it)?
;   in:  AL = the window
;   out: CF clear when it is; CF set when not
wm_z_top:
        push bx
        push dx
        call desk_band
        mov dh, dl                      ; DH = its band
        mov bl, [wm_z_count]
        xor bh, bh
.down:  test bx, bx
        jz .no
        push ax
        mov al, [wm_z + bx - 1]
        call desk_band
        cmp dl, dh
        mov dl, al
        pop ax
        ja .past                        ; a higher band's: passed by
        cmp dl, al
        je .yes
        jmp .no
.past:  dec bx
        jmp .down
.yes:   clc
        jmp .done
.no:    stc
.done:  pop dx
        pop bx
        ret

; desk_focusable: may a window be given the keyboard? A dock never is.
;   in:  AL = the window
;   out: CF set when it may not
desk_focusable:
        push ax
        call desk_kind_of
        cmp ah, WM_WIN_DOCK
        pop ax
        je .no
        clc
        ret
.no:    stc
        ret

; desk_border: a window's border in the session: border_size in the tiling one; in the desktop one a line, and none
; for the desk's own windows: their inside is all of them, from a whole byte, and the desk draws their look (a
; dock's rounded bar) itself.
;   in:  AL = the window
;   out: CL = the thickness
desk_border:
        mov cl, [wm_border_size]
        cmp byte [wm_desk], 0
        je .done
        push ax
        call desk_kind_of
        mov cl, DESK_BORDER
        jz .kept
        xor cl, cl
.kept:  pop ax
.done:  ret

; desk_inside_colour: what a graphical window's inside is cleared to: the windows' background, or the wallpaper for
; the desktop's window (the file's header) and for a dock (decided 2026-12-10, step/desk: the desk draws its taskbar as
; a rounded bar, and the corners outside the rounding show the wallpaper, as a window's rounded corners do; a dock's
; strip is out of the work area, so what is under those corners is the wallpaper but for a window dragged there).
;   in:  AL = the window, DL = the background's colour
;   out: DL = the colour (DRAW_WALLPAPER for the desktop's window and a dock)
desk_inside_colour:
        push ax
        call desk_kind_of
        cmp ah, WM_WIN_DESKTOP
        je .wallpaper
        cmp ah, WM_WIN_DOCK
        jne .done
.wallpaper:
        mov dl, DRAW_WALLPAPER
.done:  pop ax
        ret

; desk_opened: a window has just been given a record: its serial, and the list to be told again.
;   in:  SI = its wm_win_t
;   out: nothing
desk_opened:
        push ax
.again: inc word [desk_serial]
        mov ax, [desk_serial]
        test ax, ax
        jz .again                       ; (0 names no window)
        mov [si + wm_win_t.serial], ax
        mov byte [desk_dirty], 1
        pop ax
        ret

; desk_closed: a window is closing: the pointer's look at its dots is over, and a dock's strip returns to the work
; area (after it has gone: desk_area is called by wm_close's painting through desk_dirty's publish).
;   in:  AL = the window
;   out: nothing
desk_closed:
        mov byte [desk_dirty], 1
        cmp al, [desk_hover_win]
        jne .done
        mov byte [desk_hover_win], WM_NONE
.done:  ret

; desk_follow: another workspace is shown: the desk's windows go with it, and are drawn whole there.
;   in:  AL = the workspace (0-8)
;   out: nothing
desk_follow:
        push ax
        push bx
        push si
        push di
        mov bl, al
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_KIND
        jz .next
        mov [si + wm_win_t.ws], bl
        call wm_painted_of
        mov word [di + rect_t.w], 0
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        pop di
        pop si
        pop bx
        pop ax
        ret

; desk_open_kind: a window of the desk's kinds is opening (win_create): it floats in its band, at its first place
; (the desktop's window: the screen; a dock: a bar at the bottom; a popup: over the dock), on the workspace shown;
; a popup gets the keyboard, the others never take it; a dock makes the work area smaller.
;   in:  AL = the window (its record WM_WIN_USED | WM_WIN_GFX), SI = its wm_win_t, desk_kind_new
;   out: nothing
desk_open_kind:
        pusha
        mov ah, [desk_kind_new]
        or ah, WM_WIN_FLOAT
        or [si + wm_win_t.flags], ah
        mov byte [si + wm_win_t.node], WM_NONE
        mov dl, [wm_ws]
        mov [si + wm_win_t.ws], dl
        call desk_opened
        call float_rect_of              ; DI = its rectangle as a floating window
        mov bx, desk_places
        and ah, WM_WIN_KIND
        cmp ah, WM_WIN_DESKTOP
        je .place
        add bx, rect_t_size
        cmp ah, WM_WIN_DOCK
        je .place
        add bx, rect_t_size
.place: push si
        mov si, bx
        mov cx, rect_t_size / 2
        rep movsw
        pop si
        call wm_z_push
        cmp byte [wm_on], 0
        je .done
        call vt_freeze
        call su_drop
        call wm_relayout                ; (its rectangle: float_layout)
        call wm_paint_window
        call desk_area_check            ; (a dock: the maximised windows fit the smaller work area)
        call desk_kind_of
        cmp ah, WM_WIN_POPUP
        jne .shown
        call wm_focus
.shown: call vt_thaw
.done:  popa
        ret

; desk_area_of: the work area (desk_area): the screen under wm_top and above the top of every dock in sight, less
; DESK_DOCK_GAP.
;   in:  nothing
;   out: AX = its bottom (desk_area set)
desk_area_of:
        push si
        push dx
        mov dx, GFX_HEIGHT
        xor al, al
.win:   push ax
        call wm_win
        call desk_kind_of
        cmp ah, WM_WIN_DOCK
        jne .next
        call wm_visible
        jc .next
        mov ax, [si + wm_win_t.rect + rect_t.y]
        sub ax, DESK_DOCK_GAP
        cmp ax, dx
        jge .next
        mov dx, ax
.next:  pop ax
        inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        mov word [desk_area + rect_t.x], 0
        mov word [desk_area + rect_t.w], GFX_WIDTH
        mov ax, [wm_top]
        mov [desk_area + rect_t.y], ax
        neg ax
        add ax, dx
        mov [desk_area + rect_t.h], ax
        mov ax, dx
        pop dx
        pop si
        ret

; desk_area_check: the docks may have moved, come or gone: when the work area's bottom is another, each maximised
; window is made to fill the new one.
;   in:  nothing
;   out: nothing
desk_area_check:
        cmp byte [wm_desk], 0
        je .done
        pusha
        call desk_area_of
        cmp ax, [desk_bottom]
        je .same
        mov [desk_bottom], ax
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MAXED
        jz .next
        call desk_fill_area
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
.same:  popa
.done:  ret

; desk_fill_area: give a window the work area as its rectangle.
;   in:  AL = the window
;   out: nothing
desk_fill_area:
        push cx
        push si
        push di
        mov si, desk_area
        mov di, float_new
        mov cx, rect_t_size / 2
        rep movsw
        call float_change
        pop di
        pop si
        pop cx
        ret

; desk_find: the window a serial names: a normal window of the session.
;   in:  CX = the serial
;   out: CF clear and AL = the window; or CF set when none has it
desk_find:
        push si
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_KIND
        jnz .next
        cmp [si + wm_win_t.serial], cx
        je .found
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        stc
        jmp .done
.found: clc
.done:  pop si
        ret

; desk_minimise: hide a normal window, keeping it in the list (the amber dot, WIN_ACT_MINIMISE): what it covered
; is put back, and the keyboard goes to the topmost window left.
;   in:  AL = the window
;   out: nothing
desk_minimise:
        pusha
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MIN | WM_WIN_KIND
        jnz .done
        mov byte [desk_dirty], 1
        call vt_freeze
        call float_leaving              ; (what it covers, when it is in sight)
        or byte [si + wm_win_t.flags], WM_WIN_MIN
        call wm_z_remove
        mov dl, [si + wm_win_t.ws]
        mov bl, dl
        xor bh, bh
        mov cl, WM_NONE                 ; CL = the window to focus after
        cmp [wm_ws_focus + bx], al
        jne .hidden
        mov byte [wm_ws_focus + bx], WM_NONE
        push ax
        mov ah, WIN_EV_FOCUS_OUT
        call win_signal
        mov ah, al
        call float_top_on               ; AL = the topmost window left there
        mov cl, al
        pop ax
.hidden:
        call wm_relayout                ; (a terminal's window off the screen)
        call float_gone_repair
        mov al, cl
        cmp al, WM_NONE
        je .thaw
        call wm_focus
.thaw:  call vt_thaw
.done:  popa
        ret

; desk_unminimise: show a minimised window again, on top of its band and focused (WIN_ACT_RESTORE, WIN_ACT_FOCUS,
; Alt+Tab coming to it).
;   in:  AL = the window
;   out: CF clear when it was minimised; CF set when not (nothing done)
desk_unminimise:
        push si
        push di
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MIN
        jz .not
        mov byte [desk_dirty], 1
        and byte [si + wm_win_t.flags], ~WM_WIN_MIN & 0xFF
        call wm_z_push
        call su_drop
        call wm_painted_of
        mov word [di + rect_t.w], 0
        call wm_visible
        jc .shown
        call vt_freeze
        call wm_relayout
        call wm_focus
        call wm_paint_window
        call vt_thaw
.shown: clc
        jmp .done
.not:   stc
.done:  pop di
        pop si
        ret

; desk_maximise: make a normal window fill the work area, its rectangle kept for its restoring (the green dot,
; WIN_ACT_MAXIMISE, a double click on its title bar).
;   in:  AL = the window
;   out: nothing
desk_maximise:
        pusha
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MAXED | WM_WIN_KIND
        jnz .done
        mov byte [desk_dirty], 1
        call float_rect_of
        mov si, di
        xor ah, ah
        mov di, ax
        shl di, 3                       ; (a rect_t is 8 bytes)
        add di, desk_saved
        mov cx, rect_t_size / 2
        rep movsw
        call wm_win
        or byte [si + wm_win_t.flags], WM_WIN_MAXED
        push ax
        call desk_area_of               ; (AX: the area's bottom)
        pop ax
        call desk_fill_area
.done:  popa
        ret

; desk_unmaximise: a maximised window back to the rectangle it had before.
;   in:  AL = the window
;   out: CF clear when it was maximised; CF set when not
desk_unmaximise:
        pusha
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_MAXED
        jz .not
        mov byte [desk_dirty], 1
        and byte [si + wm_win_t.flags], ~WM_WIN_MAXED & 0xFF
        xor ah, ah
        mov si, ax
        shl si, 3
        add si, desk_saved
        mov di, float_new
        mov cx, rect_t_size / 2
        rep movsw
        call float_change
        popa
        clc
        ret
.not:   popa
        stc
        ret

; desk_toggle_max: maximise a window, or restore a maximised one (the green dot, a double click).
;   in:  AL = the window
;   out: nothing
desk_toggle_max:
        call desk_unmaximise
        jnc .done
        call desk_maximise
.done:  ret

; desk_act: an action on a window (WIN_REQ_ACT, the dots): focus, minimise, restore, maximise, close.
;   in:  AL = the window, AH = the action (WIN_ACT_*)
;   out: nothing
desk_act:
        push ax
        push si
        call wm_win
        cmp ah, WIN_ACT_FOCUS
        jne .minimise
        mov ah, [si + wm_win_t.ws]
        cmp ah, [wm_ws]
        je .here
        push ax
        mov al, ah
        inc al
        call wm_act_workspace           ; (its workspace shown first)
        pop ax
.here:  call desk_unminimise
        jnc .done
        call wm_focus
        jmp .done
.minimise:
        cmp ah, WIN_ACT_MINIMISE
        jne .restore
        call desk_minimise
        jmp .done
.restore:
        cmp ah, WIN_ACT_RESTORE
        jne .maximise
        call desk_unminimise
        jnc .done
        call desk_unmaximise
        jmp .done
.maximise:
        cmp ah, WIN_ACT_MAXIMISE
        jne .close
        call desk_maximise
        jmp .done
.close: cmp ah, WIN_ACT_CLOSE
        jne .done
        call wm_kill
.done:  pop si
        pop ax
        ret

; desk_cycle_take: may "cyclenext" (Alt+N, Alt+Tab) give a window the focus? Not the desk's own; a minimised one is
; shown again first.
;   in:  AL = the window (in use, on the workspace shown)
;   out: CF set when it is to be passed by
desk_cycle_take:
        push ax
        call desk_kind_of
        pop ax
        jnz .pass
        call desk_unminimise            ; (nothing when it is not minimised)
        clc
        ret
.pass:  stc
        ret

; desk_act_menu: the "menu" dispatcher (Alt+Space): the desk is told to open its launcher menu (WIN_EV_MENU).
;   in:  nothing used
;   out: nothing
desk_act_menu:
        push ax
        mov ah, WIN_EV_MENU
        call desk_tell
        pop ax
        ret

; desk_tell: send an event of no fields to the desk's windows: every dock, and the desktop's window.
;   in:  AH = the event's type
;   out: nothing
desk_tell:
        push ax
        push bx
        xor al, al
.win:   mov bh, ah
        call desk_kind_of
        cmp ah, WM_WIN_DOCK
        je .tell
        cmp ah, WM_WIN_DESKTOP
        jne .next
.tell:  mov ah, bh
        call win_signal
.next:  mov ah, bh
        inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        pop bx
        pop ax
        ret

; desk_key_popup: a key for a graphical window: Esc to a popup is WIN_EV_DISMISS instead.
;   in:  AL = the focused window (graphical), the key's code in DH
;   out: CF set when the key was taken
desk_key_popup:
        push ax
        cmp dh, DESK_KEY_ESC
        jne .no
        call desk_kind_of
        cmp ah, WM_WIN_POPUP
        jne .no
        mov ah, WIN_EV_DISMISS
        call win_signal
        pop ax
        stc
        ret
.no:    pop ax
        clc
        ret
