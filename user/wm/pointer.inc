; user/wm/pointer.inc: the mouse in the window server: the pointer's moves, and what its buttons and wheel do.
;
; Job: turn the packets of /dev/mouse (docs/MOUSE.md: the buttons held, the movement since the last read, the wheel)
; into a pointer on the screen (user/wm/cursor.inc draws it) and into what a mouse does in a window manager. The
; device is one more source of the server's poll (user/bin/wm.asm); a machine without a mouse has none (the open
; fails), no pointer is drawn and nothing else changes. The pointer appears, in the middle of the screen, at the
; mouse's first movement or click: a mouse that is never touched leaves the picture as it is.
;
; MOVING. The pointer moves by each packet's dx and dy, held to the screen. A fast movement goes further
; ("input:accel_profile = adaptive", the default): 6 counts or more in a packet are doubled, 16 or more tripled;
; "flat" moves it count for pixel. With "input:follow_mouse" set, the window under the pointer gets the focus as
; the pointer comes over it (off unless a configuration says so).
;
; A BUTTON PRESSED:
;   - over the bar, the left button on a workspace's number shows that workspace;
;   - with a "bindm" bind's modifiers held (the defaults, Hyprland's: Alt and the left button "movewindow", Alt and
;     the right one "resizewindow"), over a floating window: a drag that moves or resizes it;
;   - else the window under the pointer gets the focus (a floating window is raised), and with the left button: on
;     a floating window's title bar a drag moves it, on its close mark it closes (as killactive), on its border
;     within PTR_CORNER pixels of the bottom-right corner a drag resizes it;
;   - in a graphical window's inside the press is the program's: WIN_EV_POINTER (below);
;   - in a terminal whose program asked for the mouse (xterm's modes 1000, 1002, 1006: user/wm/term_mouse.inc), the
;     press is reported to it: in xterm's SGR form when it asked for that, else (the launcher) a left click as three
;     characters: GS (1Dh), 33 + the column, 33 + the row. Decided 2026-12-07: not xterm's first report (ESC [ M and
;     three bytes): a terminal's input here is KEYS, which the kernel makes of what a master writes
;     (kernel/fs/pty.inc), and an ESC that starts no key's sequence is the Esc key, which would close the launcher,
;     whose reads take no account of what follows an Esc. (The SGR form is read by libtui, which does: 2026-12-10.)
;     In the SGR form the terminal then has the GRAB, as a graphical window's program has it (below).
;
; A DRAG is shown as the window's OUTLINE, XORed into the picture (anim_outline) and following the pointer; the
; window itself moves once, when the button is released (wm_float_move, wm_float_resize): a window drawn again at
; every step of the mouse would cost a 286 the drag. The outline is taken off at the start of each pass of the
; server's loop and put back at its end, so nothing the pass draws goes under it.
;
; POINTER EVENTS (docs/MOUSE.md): a graphical window's program is sent WIN_EV_POINTER (the pointer's place in the
; window's inside, the buttons held) when the pointer moves over its inside, when a button is pressed there, and
; from a press there until every button is released, wherever the pointer goes meanwhile (a GRAB: a button's
; release reaches the program that saw its press). The kernel merges unread movements.
;
; THE WHEEL over the bar shows the next workspace (towards the user) or the one before; over a graphical window it
; is sent to the program as the keys Down or Up, which scroll a list; over a terminal whose program asked for the
; mouse in the SGR form, it is reported (user/wm/term_mouse.inc).

PTR_ACCEL_TWICE     equ 6               ; a packet's counts from which a movement is doubled,
PTR_ACCEL_THRICE    equ 16              ;   and tripled
PTR_CORNER          equ 16              ; pixels from a floating window's bottom-right corner where its border resizes
PTR_DRAG_MOVE       equ 1               ; ptr_drag: the window is being moved,
PTR_DRAG_SIZE       equ 2               ;   or resized,
PTR_DRAG_EDGES      equ 3               ;   or resized by the edges desk_drag_edges names (user/wm/desk_look.inc)
PTR_PACKET          equ 4               ; a packet's bytes: the buttons, dx, dy (up), the wheel
PTR_BUTTONS         equ 0x07            ; a packet's first byte: the buttons held (left 1, right 2, middle 4)
PTR_WHEEL_MOST      equ 3               ; keys sent for one packet's wheel at most

        section .rodata
ptr_path            db "/dev/mouse", 0

        section .data
ptr_fd              dw -1               ; /dev/mouse, or -1 on a machine without a mouse (poll passes it by)
ptr_grab            db WM_NONE          ; the window a button was pressed in (graphical, or a terminal reporting
                                        ;   in the SGR form), until all are released

        section .bss
ptr_buttons         resb 1              ; the buttons held
ptr_drag            resb 1              ; PTR_DRAG_*, or 0: no window is being dragged
ptr_drag_win        resb 1              ; the window dragged,
ptr_drag_button     resb 1              ;   the button that holds it,
ptr_shown           resb 1              ;   and 1 while its outline is in the picture
ptr_flat            resb 1              ; 1: "input:accel_profile = flat"
ptr_seen            resb 1              ; 1 once the mouse has sent a packet: until then no pointer is drawn
ptr_packet          resb PTR_PACKET
        alignb 2
ptr_from            resw 2              ; where the pointer was when the drag began (x, y)
ptr_outline         resb rect_t_size    ; the dragged window's outline now

        section .text

; ptr_open: open the mouse, when the machine has one.
;   in:  nothing
;   out: nothing (ptr_fd)
ptr_open:
        push ax
        push bx
        push cx
        mov bx, ptr_path
        mov cx, O_RDONLY
        call open
        jc .none                        ; no mouse (ENODEV), or someone else has it: no pointer
        mov [ptr_fd], ax
.none:  pop cx
        pop bx
        pop ax
        ret

; ptr_screen: the screen has come to the server, or is leaving it: the pointer is shown from now on (once the
; mouse has been used), or no longer; whatever happened, nothing of it is on the screen at this moment.
;   in:  AL = 1 when the screen is the server's, 0 when it is leaving
;   out: nothing
ptr_screen:
        mov byte [cur_drawn], 0
        mov byte [ptr_shown], 0
        mov byte [ptr_drag], 0
        mov byte [ptr_grab], WM_NONE
        and al, [ptr_seen]              ; (no arrow before the mouse has first moved or clicked)
        mov [cur_on], al
        ret

; ptr_read: a packet waits at /dev/mouse (the poll found it): the pointer moves, and its buttons and wheel act (the
; file's header).
;   in:  nothing
;   out: nothing
ptr_read:
        pusha
        mov bx, [ptr_fd]
        mov cx, ptr_packet
        mov dx, PTR_PACKET
        call read
        jc .done
        cmp ax, PTR_PACKET
        jne .done
        cmp byte [wm_on], 0
        je .done                        ; (the console has the screen: the movement is dropped)
        mov byte [ptr_seen], 1          ; the mouse is in use: its pointer is shown from now on
        mov byte [cur_on], 1
        mov al, [ptr_packet + 1]
        cbw
        call .faster
        mov cx, ax                      ; CX = dx
        mov al, [ptr_packet + 2]
        cbw
        neg ax                          ; (the mouse counts up as positive)
        call .faster
        mov dx, ax                      ; DX = dy, down the screen
        mov ax, cx
        or ax, dx
        jz .still
        call cur_hide
        mov ax, [cur_x]
        add ax, cx
        mov bx, GFX_WIDTH - 1
        call .held
        mov [cur_x], ax
        mov ax, [cur_y]
        add ax, dx
        mov bx, GFX_HEIGHT - 1
        call .held
        mov [cur_y], ax
        call ptr_moved
.still: mov al, [ptr_packet]
        and al, PTR_BUTTONS
        mov ah, [ptr_buttons]
        cmp al, ah
        je .wheel
        mov [ptr_buttons], al
        call ptr_pressed
.wheel: mov al, [ptr_packet + 3]
        test al, al
        jz .done
        call ptr_wheel
.done:  popa
        ret
.faster:                                ; AX = a movement, made longer when it is fast (the file's header)
        cmp byte [ptr_flat], 0
        jne .as_is
        push bx
        mov bx, ax
        test bx, bx
        jns .size
        neg bx                          ; BX = its size
.size:  cmp bx, PTR_ACCEL_TWICE
        jb .slow
        cmp bx, PTR_ACCEL_THRICE
        jb .twice
        mov bx, ax
        shl ax, 1
        add ax, bx                      ; three times
        jmp .slow
.twice: shl ax, 1
.slow:  pop bx
.as_is: ret
.held:                                  ; AX held between 0 and BX
        test ax, ax
        jns .low
        xor ax, ax
.low:   cmp ax, bx
        jle .high
        mov ax, bx
.high:  ret

; ptr_moved: the pointer is somewhere else: a drag's outline follows it; a grab's program is told; else the window
; under it gets the focus when the focus follows the mouse, and a graphical window's program is told where the
; pointer is over its inside.
;   in:  cur_x, cur_y
;   out: nothing
ptr_moved:
        pusha
        cmp byte [ptr_drag], 0
        je .free
        call ptr_drag_rect
        jmp .done
.free:  call desk_hover                 ; (the desktop session's dots: user/wm/desk_look.inc)
        mov al, [ptr_grab]
        cmp al, WM_NONE
        jne .tell
        mov ax, [cur_x]
        mov bx, [cur_y]
        call wm_hit                     ; AL = the window, AH = the part
        cmp al, WM_NONE
        je .done
        cmp byte [wm_follow_mouse], 0
        je .over
        push ax
        call wm_focus                   ; (nothing when it has the focus already)
        pop ax
.over:  cmp ah, WM_HIT_INSIDE
        jne .done
.tell:  call ptr_send
        call tm_drag                    ; (a terminal with the grab, in mode 1002)
.done:  popa
        ret

; ptr_send: send a graphical window's program a pointer event: where the pointer is in its inside, and the buttons
; held. Nothing for a terminal's window.
;   in:  AL = the window
;   out: nothing
ptr_send:
        push ax
        push si
        call win_inner_of
        call win_record_of
        jc .done
        mov word [win_post + win_post_t.event + win_event_t.type], WIN_EV_POINTER   ; (and no modifiers)
        mov ax, [cur_x]
        sub ax, [win_inner + rect_t.x]
        mov [win_post + win_post_t.event + win_event_t.a], ax
        mov ax, [cur_y]
        sub ax, [win_inner + rect_t.y]
        mov [win_post + win_post_t.event + win_event_t.b], ax
        xor ah, ah
        mov al, [ptr_buttons]
        mov [win_post + win_post_t.event + win_event_t.c], ax
        call win_send
.done:  pop si
        pop ax
        ret

; ptr_pressed: the buttons held have changed: a drag ends with its button's release; a grab's program is told, and
; the grab ends when no button is held; else a button newly pressed acts on what is under the pointer (the file's
; header, A BUTTON PRESSED).
;   in:  AL = the buttons held now, AH = those held before
;   out: nothing
ptr_pressed:
        pusha
        cmp byte [ptr_drag], 0
        je .no_drag
        test al, [ptr_drag_button]
        jnz .done
        call ptr_drag_end
        jmp .done
.no_drag:
        mov cl, al                      ; CL = now
        mov al, [ptr_grab]
        cmp al, WM_NONE
        je .press
        call ptr_send
        call tm_change                  ; (a terminal with the grab: its releases and presses)
        test cl, cl
        jnz .done
        mov byte [ptr_grab], WM_NONE
        jmp .done
.press: not ah
        and cl, ah                      ; CL = the buttons newly pressed
        jz .done                        ; (a release that nothing was waiting for)
        cmp byte [wm_desk], 0
        je .tiling
        call desk_pressed               ; the desktop session's (user/wm/desk_look.inc): CF clear, a window's inside
        jc .done
        jmp .inside
.tiling:
        mov ax, [cur_x]
        mov bx, [cur_y]
        cmp bx, WM_BAR_HEIGHT
        jae .window
        call ptr_bar                    ; over the bar (unless a fullscreen window covers it)
        jnc .done
.window:
        call wm_hit                     ; AL = the window, AH = the part
        cmp al, WM_NONE
        je .done
        mov dl, al                      ; DL = the window, DH = the part
        mov dh, ah
        call ptr_bind                   ; CH = a "bindm" bind's dispatcher for this button and the modifiers held
        jc .plain
        mov al, dl
        mov ah, PTR_DRAG_MOVE
        cmp ch, WM_ACT_MOVEWIN
        je .drag
        mov ah, PTR_DRAG_SIZE
.drag:  call ptr_drag_begin
        jnc .done                       ; (CF set: it does not float: the press is an ordinary one)
.plain: mov al, dl
        call wm_focus                   ; (a floating window is raised; nothing when it has the focus)
        test cl, WIN_BUTTON_LEFT
        jz .inside
        cmp dh, WM_HIT_TITLE
        jne .not_title
        mov ah, PTR_DRAG_MOVE
        call ptr_drag_begin
        jmp .done
.not_title:
        cmp dh, WM_HIT_CLOSE
        jne .not_close
        call wm_kill
        jmp .done
.not_close:
        cmp dh, WM_HIT_BORDER
        jne .inside
        call ptr_corner
        jc .done
        mov ah, PTR_DRAG_SIZE
        call ptr_drag_begin
        jmp .done
.inside:
        cmp dh, WM_HIT_INSIDE
        jne .done
        call win_record_of
        jc .terminal
        mov [ptr_grab], al              ; a graphical window: its program's, until the buttons are released
        call ptr_send
        jmp .done
.terminal:
        call tm_press                   ; reported, when its program asked (user/wm/term_mouse.inc)
.done:  popa
        ret

; ptr_bind: is there a mouse bind ("bindm") for a button with the modifiers held now?
;   in:  CL = the button pressed (WIN_BUTTON_*; the lowest when several)
;   out: CF clear and CH = its dispatcher (WM_ACT_MOVEWIN, WM_ACT_SIZEWIN); or CF set when there is none
ptr_bind:
        push ax
        push bx
        push dx
        push si
        push cx
        mov bx, [wm_fb]
        mov cx, FBIOGMODS
        xor dx, dx
        call ioctl                      ; AX = the modifiers held (the keyboard driver's bits)
        pop cx
        jc .none
        and al, WM_MODS
        mov ah, CONF_MOUSE_LEFT         ; AH = the button's "key" (lib/conf_keys.inc)
        test cl, WIN_BUTTON_LEFT
        jnz .find
        inc ah
        test cl, WIN_BUTTON_RIGHT
        jnz .find
        inc ah
.find:  mov bl, [wm_bind_count]
        xor bh, bh
        mov si, wm_binds
.next:  test bx, bx
        jz .none
        cmp [si + wm_bind_t.key], ah
        jne .other
        cmp [si + wm_bind_t.mods], al
        jne .other
        mov ch, [si + wm_bind_t.action]
        clc
        jmp .done
.other: add si, wm_bind_t_size
        dec bx
        jmp .next
.none:  stc
.done:  pop si
        pop dx
        pop bx
        pop ax
        ret

; ptr_corner: is the pointer near a floating window's bottom-right corner (where its border resizes it)?
;   in:  AL = the window, cur_x, cur_y
;   out: CF clear when it is; CF set when not, or the window is a tile
ptr_corner:
        push bx
        push si
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .no
        mov bx, [si + wm_win_t.rect + rect_t.x]
        add bx, [si + wm_win_t.rect + rect_t.w]
        sub bx, PTR_CORNER
        cmp [cur_x], bx
        jl .no
        mov bx, [si + wm_win_t.rect + rect_t.y]
        add bx, [si + wm_win_t.rect + rect_t.h]
        sub bx, PTR_CORNER
        cmp [cur_y], bx
        jl .no
        clc
        jmp .done
.no:    stc
.done:  pop si
        pop bx
        ret

; ptr_drag_begin: a drag of a floating window begins: from here its outline follows the pointer (the file's
; header, A DRAG) until the button is released.
;   in:  AL = the window, AH = PTR_DRAG_MOVE or PTR_DRAG_SIZE, CL = the button that holds it
;   out: CF clear; or CF set when the window does not float, or is fullscreen (no drag)
ptr_drag_begin:
        push bx
        push si
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .no
        mov bl, [si + wm_win_t.ws]
        xor bh, bh
        cmp [wm_ws_full + bx], al
        je .no
        mov [ptr_drag_win], al
        mov [ptr_drag], ah
        mov [ptr_drag_button], cl
        mov bx, [cur_x]
        mov [ptr_from], bx
        mov bx, [cur_y]
        mov [ptr_from + 2], bx
        call ptr_drag_rect
        clc
        jmp .done
.no:    stc
.done:  pop si
        pop bx
        ret

; ptr_drag_rect: where the dragged window's outline is now: its rectangle moved, or made larger, by as far as the
; pointer has gone since the drag began.
;   in:  ptr_drag, ptr_drag_win, ptr_from, cur_x, cur_y
;   out: nothing (ptr_outline)
ptr_drag_rect:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov al, [ptr_drag_win]
        call wm_win
        add si, wm_win_t.rect
        mov di, ptr_outline
        call wm_rect_copy
        call ptr_drag_far               ; CX, DX
        cmp byte [ptr_drag], PTR_DRAG_EDGES
        jne .moving
        call desk_drag_rect
        jmp .done
.moving:
        cmp byte [ptr_drag], PTR_DRAG_SIZE
        je .size
        add [di + rect_t.x], cx
        add [di + rect_t.y], dx
        jmp .done
.size:  add cx, [di + rect_t.w]
        cmp cx, WM_FLOAT_MIN_W
        jge .wide
        mov cx, WM_FLOAT_MIN_W
.wide:  mov [di + rect_t.w], cx
        add dx, [di + rect_t.h]
        cmp dx, WM_FLOAT_MIN_H
        jge .tall
        mov dx, WM_FLOAT_MIN_H
.tall:  mov [di + rect_t.h], dx
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ptr_drag_far: how far the pointer has gone since the drag began.
;   in:  ptr_from, cur_x, cur_y
;   out: CX = dx, DX = dy
ptr_drag_far:
        mov cx, [cur_x]
        sub cx, [ptr_from]
        mov dx, [cur_y]
        sub dx, [ptr_from + 2]
        ret

; ptr_drag_end: the drag's button is released: the window goes where its outline was (held to what a floating
; window may have: on whole bytes, on the screen).
;   in:  ptr_drag, ptr_drag_win
;   out: nothing
ptr_drag_end:
        push ax
        push cx
        push dx
        call ptr_outline_hide
        mov ah, [ptr_drag]
        mov byte [ptr_drag], 0
        mov al, [ptr_drag_win]
        call ptr_drag_far
        cmp ah, PTR_DRAG_EDGES
        je .done
        cmp ah, PTR_DRAG_SIZE
        je .size
        call wm_float_move
        jmp .done
.size:  call wm_float_resize
.done:  call desk_dragged               ; (the edges' drag; a maximised window no longer: user/wm/desk_look.inc)
        pop dx
        pop cx
        pop ax
        ret

; ptr_outline_show: put the dragged window's outline into the picture, when a drag is on and it is not there.
;   in:  nothing
;   out: nothing
ptr_outline_show:
        cmp byte [ptr_drag], 0
        je .none
        cmp byte [ptr_shown], 0
        jne .none
        mov byte [ptr_shown], 1
        push si
        mov si, ptr_outline
        call anim_outline
        pop si
.none:  ret

; ptr_outline_hide: take the outline out of the picture, when it is in it (drawn again, it is gone): before
; anything else is drawn.
;   in:  nothing
;   out: nothing
ptr_outline_hide:
        cmp byte [ptr_shown], 0
        je .none
        mov byte [ptr_shown], 0
        push si
        mov si, ptr_outline
        call anim_outline
        pop si
.none:  ret

; ptr_window_gone: a window has closed: a drag of it, or a grab by it, is over.
;   in:  AL = the window
;   out: nothing
ptr_window_gone:
        cmp al, [ptr_grab]
        jne .drag
        mov byte [ptr_grab], WM_NONE
.drag:  cmp al, [ptr_drag_win]
        jne .done
        cmp byte [ptr_drag], 0
        je .done
        call ptr_outline_hide
        mov byte [ptr_drag], 0
.done:  ret

; ptr_bar: a press over the bar: the left button on a workspace's number shows that workspace.
;   in:  AX = x, BX = y (under WM_BAR_HEIGHT), CL = the buttons newly pressed
;   out: CF clear when the press was the bar's; CF set when a fullscreen window covers the bar (the press is that
;        window's)
ptr_bar:
        push ax
        push bx
        mov bl, [wm_ws]
        xor bh, bh
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .covered
        test cl, WIN_BUTTON_LEFT
        jz .done
        call bar_ws_at                  ; AL = the workspace's number (1-9) under the pointer
        jc .done
        call wm_act_workspace
.done:  clc
        pop bx
        pop ax
        ret
.covered:
        stc
        pop bx
        pop ax
        ret

; ptr_wheel: the wheel has turned: over the bar, the next workspace (towards the user) or the one before; over a
; graphical window's inside, the keys Down or Up for its program.
;   in:  AL = the wheel's counts (signed: positive towards the user)
;   out: nothing
ptr_wheel:
        pusha
        mov dl, al                      ; DL = the counts
        mov ax, [cur_x]
        mov bx, [cur_y]
        cmp bx, [wm_top]                ; (over the bar: none in the desktop session)
        jae .window
        mov bl, [wm_ws]
        xor bh, bh
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .window
        mov al, bl
        inc al                          ; the workspace after the one shown,
        test dl, dl
        jns .wrap
        add al, WM_WORKSPACES - 2       ; or the one before
.wrap:  xor ah, ah
        mov bl, WM_WORKSPACES
        div bl
        mov al, ah
        inc al
        call wm_act_workspace
        jmp .done
.window:
        mov ax, [cur_x]
        mov bx, [cur_y]
        call wm_hit
        cmp ah, WM_HIT_INSIDE
        jne .done
        call win_record_of              ; SI = its record
        jnc .graphical
        call tm_wheel                   ; a terminal's: reported, when its program asked
        jmp .done
.graphical:
        mov ah, WM_KEY_DOWN
        test dl, dl
        jns .keys
        mov ah, WM_KEY_UP
        neg dl
.keys:  cmp dl, PTR_WHEEL_MOST
        jbe .key
        mov dl, PTR_WHEEL_MOST
.key:   mov word [win_post + win_post_t.event + win_event_t.type], WIN_EV_KEY   ; (and no modifiers)
        mov byte [win_post + win_post_t.event + win_event_t.a], 0               ; no character,
        mov [win_post + win_post_t.event + win_event_t.a + 1], ah               ; the key's code
        mov word [win_post + win_post_t.event + win_event_t.b], 0
        mov word [win_post + win_post_t.event + win_event_t.c], 0
        call win_send
        dec dl
        jnz .key
.done:  popa
        ret
