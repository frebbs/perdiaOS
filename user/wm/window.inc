; user/wm/window.inc: graphical windows on the server's side: their records, opening, exposing, keys, closing.
;
; Job: the window manager's second kind of window (docs/WINDOWS.md). A terminal window shows a terminal's grid; a
; GRAPHICAL window's inside is drawn by a program, through /dev/win: the program's requests and events pass through
; the kernel (kernel/fs/win.inc), which hands the server MESSAGES (a window opened, records to draw, a window closed)
; and takes the server's events into each window's queue. Its place on the screen is the window manager's, as any
; window's: it is a leaf of its workspace's tree, tiled, bordered, focused and moved by the same keys. Its wm_win_t
; has WM_WIN_GFX in its flags, and its .vt names its record here (a win_rec_t) instead of a terminal.
;
; A RECORD holds the window's number (the kernel's, which names it in both directions), who owns it (the process that
; opened it: the kernel says when it ends), its title (shown in the bar) and its class (what a windowrule matches,
; user/wm/rules.inc), the size of its inside at the last expose, and the clip rectangle of the write being drawn
; (user/wm/request.inc).
;
; EXPOSE. The window manager never keeps a graphical window's pixels. When it draws a window whole (the window is
; new, moved, resized, or shown again: user/wm/paint.inc), it clears the inside, draws the border, and sends
; WIN_EV_EXPOSE for everything (WIN_EV_RESIZE with the inside's size first, when that changed); the program draws
; everything again, as an X11 client does after an Expose. A window that stays where it is when the layout changes
; keeps its pixels and gets no expose. When only a PART of it is damaged (wm_repair: the program's own
; WIN_REQ_INVALIDATE, or something that covered it for a while), only that part is cleared and the expose names it:
; a = x, b = y of the part in the inside, c = its width and height in units of 8 pixels, rounded up (low byte, high
; byte; c = 0 means everything). A program may always draw more than the part. Drawing requests are dropped while the
; window is not on the screen, which costs nothing and loses nothing: an expose follows when it is shown again.
;
; CLOSING. Alt+Q (killactive) on a graphical window sends WIN_EV_CLOSE, as Wayland's xdg_toplevel.close or X11's
; WM_DELETE_WINDOW do; a program that has not ended WIN_CLOSE_GRACE jiffies later (two seconds) is sent SIGKILL by
; the server (win_kills); its window goes when the kernel says the program has ended (WIN_MSG_DESTROY).
;
; TAKING A TERMINAL WINDOW'S PLACE. Decided 2026-12-07: a graphical program started in a window that was opened for a
; command (an "exec" bind, or the launcher it replaced by execve) takes that window over when it opens its own: the
; same leaf, workspace and focus, now graphical; the terminal stays open, unseen, until the program ends (its output
; is kept in the grid), and the window does not "hold" then. The server knows that window by its first process: the
; window's owner is that process (user/wm/term.inc keeps its pid).

WIN_MAX             equ 8               ; graphical windows at once (as the kernel's records)
WIN_USED            equ 0x01            ; win_rec_t.flags
WIN_CLOSING         equ 0x02            ;   asked to close: killed at .kill_at

; A graphical window's record.
struc win_rec_t
    .flags      resb 1                  ; WIN_USED, WIN_CLOSING
    .wm         resb 1                  ; its window manager's window (wm_win_t)
    .id         resw 1                  ; its number (the kernel's)
    .owner      resw 1                  ; the pid of the process that opened it
    .w          resw 1                  ; the inside's size at the last expose
    .h          resw 1
    .kill_at    resw 1                  ; the jiffy (low word) at which a closing window's owner is killed
    .clip       resb rect_t_size        ; where the write being drawn may draw (user/wm/request.inc)
    .title      resb WIN_TITLE_SIZE
    .class      resb WIN_CLASS_SIZE
endstruc

        section .bss
        alignb 2
win_recs            resb WIN_MAX * win_rec_t_size
win_recs_end:
win_inner           resb rect_t_size    ; a window's inside (win_inner_of)
win_post            resb win_post_t_size    ; an event on its way to the kernel

        section .text

; win_find: the graphical window the kernel's number names.
;   in:  AX = its number
;   out: CF clear and SI = its record; or CF set when no window has that number
win_find:
        mov si, win_recs
.next:  test byte [si + win_rec_t.flags], WIN_USED
        jz .skip
        cmp [si + win_rec_t.id], ax
        je .found
.skip:  add si, win_rec_t_size
        cmp si, win_recs_end
        jb .next
        stc
        ret
.found: clc
        ret

; win_create: WIN_MSG_CREATE: a program has opened a window: take the place of its command window when it may (the
; file's header), else open a new window, on the workspace a windowrule names for its class or on the one shown. With
; no room, the kernel is told the window is gone (WIN_EV_GONE).
;   in:  SI = the message (win_msg_t, then the title and the class)
;   out: nothing
win_create:
        PROF_BEGIN PROF_GOPEN
        pusha
        mov byte [desk_dirty], 1        ; (a title: the desktop's list)
        mov al, [si + win_msg_t.flags]  ; its kind (WIN_KIND_*), in the desktop session; else a normal window
        and al, WIN_KINDS - 1
        cmp byte [wm_desk], 0
        jne .kind
        xor al, al
.kind:  shl al, 6
        mov [desk_kind_new], al         ; (as WM_WIN_KIND's bits: user/wm/desk.inc)
        mov bx, win_recs                ; BX = a free record
.free:  test byte [bx + win_rec_t.flags], WIN_USED
        jz .record
        add bx, win_rec_t_size
        cmp bx, win_recs_end
        jb .free
        mov ax, [si + win_msg_t.id]
        jmp .gone                       ; (no record to free)
.record:
        mov di, bx
        mov cx, win_rec_t_size
        xor al, al
        rep stosb
        mov ax, [si + win_msg_t.id]
        mov [bx + win_rec_t.id], ax
        mov ax, [si + win_msg_t.pid]
        mov [bx + win_rec_t.owner], ax
        add si, win_msg_t_size
        lea di, [bx + win_rec_t.title]
        mov cx, WIN_TITLE_SIZE - 1
        call str_copy
        add si, WIN_TITLE_SIZE
        lea di, [bx + win_rec_t.class]
        mov cx, WIN_CLASS_SIZE - 1
        call str_copy
        cmp byte [desk_kind_new], 0
        jne .own                        ; (the desk's windows never take a terminal's place)
        call win_takeover               ; AL = the window, when it took a terminal's place
        jnc .taken
.own:   xor al, al                      ; else a free window of the window manager's
.slot:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .new
        inc al
        cmp al, WM_MAX_WINDOWS
        jb .slot
        mov ax, [bx + win_rec_t.id]
        jmp .no_room
.new:   mov byte [si + wm_win_t.flags], WM_WIN_USED | WM_WIN_GFX
        mov byte [si + wm_win_t.number], 0
        mov [si + wm_win_t.vt], bx
        mov [bx + win_rec_t.wm], al
        mov byte [bx + win_rec_t.flags], WIN_USED
        cmp byte [desk_kind_new], 0
        je .normal
        call desk_open_kind             ; a desk's window: its own place (user/wm/desk.inc)
        jmp .done
.normal:
        mov dl, [wm_ws]                 ; where: the workspace shown, or a windowrule's
        xor dh, dh
        call .rule
        call wm_open_on
        jmp .done
.taken: mov [bx + win_rec_t.wm], al
        mov byte [bx + win_rec_t.flags], WIN_USED
        call wm_win
        mov dl, [si + wm_win_t.ws]
        xor dh, dh
        call .rule
        call float_rule_now             ; a rule for its class says "float": it floats from now
        jc .floated
        cmp dl, [si + wm_win_t.ws]
        je .in_place
.move:  call wm_move_window
        jmp .done
.floated:
        cmp dl, [si + wm_win_t.ws]
        jne .move                       ; (which draws its new workspace)
        call wm_visible
        jc .done
        call vt_freeze                  ; the tiles close up, and it is drawn over them
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
        jmp .done
.in_place:
        call wm_visible
        jc .done
        call vt_freeze
        call wm_paint_window            ; (its expose)
        call wm_bar_paint
        call vt_thaw
        jmp .done
.no_room:
        mov byte [bx + win_rec_t.flags], 0
.gone:  mov byte [win_post + win_post_t.event + win_event_t.type], WIN_EV_GONE
        call win_send_post
.done:  popa
        PROF_END PROF_GOPEN
        PROF_END PROF_OPEN              ; (a window opened for a command: a graphical program's is seen now)
        ret
.rule:                                  ; the window rules for its class: wm_open (floating, a size), and DL,
        push si                         ; DH = the workspace and "silent" when they name one
        lea si, [bx + win_rec_t.class]
        call wm_rule_find
        jc .no_rule
        call wm_open_place
.no_rule:
        pop si
        ret

; win_takeover: may a new graphical window take its owner's terminal window's place? It may when the owner is the
; first process of a terminal window opened for a command (not a shell's). If so the window becomes graphical (its
; .vt the record), the terminal leaves the screen and loses the keyboard, and its window will not hold when the
; process ends.
;   in:  BX = the new window's record
;   out: CF clear and AL = the window taken; or CF set when there is none to take
win_takeover:
        push bx
        push cx
        push dx
        push si
        push di
        mov dx, bx                      ; DX = the record
        mov cx, [bx + win_rec_t.owner]
        xor al, al
.find:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        mov bx, [si + wm_win_t.vt]
        cmp [bx + vt_t.pid], cx
        jne .next
        cmp word [bx + vt_t.command], 0
        jne .found                      ; (a shell's window: the program opens one of its own)
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .find
        stc
        jmp .done
.found: or byte [si + wm_win_t.flags], WM_WIN_GFX
        mov [si + wm_win_t.vt], dx
        mov word [bx + vt_t.command], 0 ; a shell's from now on: no hold when it ends
        and byte [bx + vt_t.session], ~TERM_KEEP & 0xFF
        mov ah, al
        xor al, al
        call vt_show                    ; the terminal off the screen,
        cmp bx, [vt_focus]
        jne .unfocused
        push bx
        xor bx, bx
        call vt_set_focus               ; and its cursor gone
        pop bx
.unfocused:
        mov al, ah
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; win_destroyed: WIN_MSG_DESTROY: a window is closed, or its program has ended: its window goes.
;   in:  AX = its number
;   out: nothing
win_destroyed:
        push ax
        push si
        call win_find
        jc .done
        mov al, [si + win_rec_t.wm]
        call wm_close                   ; (frees the record)
.done:  pop si
        pop ax
        ret

; win_record_of: a window's graphical record.
;   in:  AL = the window (in use)
;   out: CF clear and SI = its win_rec_t when it is graphical; CF set when it is a terminal's
win_record_of:
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jz .terminal
        mov si, [si + wm_win_t.vt]
        clc
        ret
.terminal:
        stc
        ret

; win_inner_of: a window's inside, in win_inner: its tile less the border, the left edge moved right to a whole byte
; (so text, drawn in whole bytes, lands on its cells: as a terminal's first column).
;   in:  AL = the window
;   out: nothing (win_inner)
win_inner_of:
        push ax
        push cx
        push dx
        push si
        call wm_border_of
        xor ch, ch                      ; CX = the border
        call wm_win
        mov ax, [si + wm_win_t.rect + rect_t.x]
        add ax, cx
        add ax, GFX_GLYPH_WIDTH - 1
        and ax, ~(GFX_GLYPH_WIDTH - 1)
        mov [win_inner + rect_t.x], ax
        mov dx, [si + wm_win_t.rect + rect_t.x]
        add dx, [si + wm_win_t.rect + rect_t.w]
        sub dx, cx
        sub dx, ax
        mov [win_inner + rect_t.w], dx
        mov ax, [si + wm_win_t.rect + rect_t.y]
        add ax, cx
        mov [win_inner + rect_t.y], ax
        mov ax, [si + wm_win_t.rect + rect_t.h]
        sub ax, cx
        sub ax, cx
        mov [win_inner + rect_t.h], ax
        pop si
        pop dx
        pop cx
        pop ax
        push dx
        call wm_title_of                ; (under a floating window's title bar: user/wm/decor.inc)
        add [win_inner + rect_t.y], dx
        sub [win_inner + rect_t.h], dx
        pop dx
        ret

; win_expose: a graphical window has just been drawn empty by the window manager: tell its program its size (a
; resize, when it changed) and to draw all of it again.
;   in:  AL = the window
;   out: nothing
win_expose:
        push ax
        push bx
        push cx
        push si
        call win_inner_of
        call win_record_of
        jc .done
        call win_resized
        xor ax, ax                      ; a = b = c = 0: everything
        xor bx, bx
        xor cx, cx
        call win_expose_send
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret

; win_expose_part: a part of a graphical window has just been cleared by the window manager (wm_repair): tell its
; program to draw that part again (the file's header, EXPOSE).
;   in:  AL = the window; the drawing library's clip rectangle = the damaged rectangle
;   out: nothing
win_expose_part:
        push ax
        push bx
        push cx
        push si
        call win_inner_of
        call win_record_of
        jc .done
        call win_resized                ; (a new size: everything, below)
        mov ax, 0                       ; (the flags kept)
        mov bx, ax
        mov cx, ax
        jc .send
        push si
        mov si, win_inner
        call draw_clipped               ; draw_x0 ... draw_y1 = the damage inside the inside
        pop si
        jc .done
        mov cx, [draw_y1]
        sub cx, [draw_y0]
        add cx, 7
        shr cx, 3
        mov ch, cl                      ; CH = the part's height, CL = its width, in units of 8 pixels
        mov ax, [draw_x1]
        sub ax, [draw_x0]
        add ax, 7
        shr ax, 3
        mov cl, al
        mov ax, [draw_x0]
        sub ax, [win_inner + rect_t.x]
        mov bx, [draw_y0]
        sub bx, [win_inner + rect_t.y]
.send:  call win_expose_send
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret

; win_resized: send WIN_EV_RESIZE when a window's inside is not the size its program was last told.
;   in:  SI = the window's record, win_inner = its inside
;   out: CF set when it was sent
win_resized:
        push ax
        push bx
        mov ax, [win_inner + rect_t.w]
        mov bx, [win_inner + rect_t.h]
        cmp ax, [si + win_rec_t.w]
        jne .resized
        cmp bx, [si + win_rec_t.h]
        jne .resized
        clc
        jmp .done
.resized:
        mov [si + win_rec_t.w], ax
        mov [si + win_rec_t.h], bx
        mov word [win_post + win_post_t.event + win_event_t.type], WIN_EV_RESIZE
        mov [win_post + win_post_t.event + win_event_t.a], ax
        mov [win_post + win_post_t.event + win_event_t.b], bx
        mov word [win_post + win_post_t.event + win_event_t.c], 0
        call win_send
        stc
.done:  pop bx
        pop ax
        ret

; win_expose_send: send WIN_EV_EXPOSE.
;   in:  SI = the window's record, AX = a, BX = b, CX = c (the part: the file's header; 0: everything)
;   out: nothing
win_expose_send:
        mov word [win_post + win_post_t.event + win_event_t.type], WIN_EV_EXPOSE
        mov [win_post + win_post_t.event + win_event_t.a], ax
        mov [win_post + win_post_t.event + win_event_t.b], bx
        mov [win_post + win_post_t.event + win_event_t.c], cx
        jmp win_send

; win_signal: send a bare event (no fields) to a graphical window's program: focus in or out, close.
;   in:  AL = the window, AH = the event's type
;   out: nothing
win_signal:
        push ax
        push si
        call win_record_of
        jc .done
        mov al, ah
        xor ah, ah
        mov [win_post + win_post_t.event + win_event_t.type], ax
        xor ax, ax
        mov [win_post + win_post_t.event + win_event_t.a], ax
        mov [win_post + win_post_t.event + win_event_t.b], ax
        mov [win_post + win_post_t.event + win_event_t.c], ax
        call win_send
.done:  pop si
        pop ax
        ret

; win_key: a key not taken by a bind: to the focused window's program when that window is graphical.
;   in:  AL = the character, AH = the key code, BL = the modifiers
;   out: CF set when the key was taken (sent as WIN_EV_KEY); CF clear when the focused window is not graphical
win_key:
        push ax
        push si
        push ax
        call wm_focused
        jc .not_mine
        call win_record_of
        jc .not_mine
        pop ax
        push dx
        mov dh, ah
        push ax
        call wm_focused
        call desk_key_popup             ; (Esc to a popup dismisses it: user/wm/desk.inc)
        pop ax
        pop dx
        jc .taken
        mov byte [win_post + win_post_t.event + win_event_t.type], WIN_EV_KEY
        mov [win_post + win_post_t.event + win_event_t.mods], bl
        mov [win_post + win_post_t.event + win_event_t.a], ax
        mov word [win_post + win_post_t.event + win_event_t.b], 0
        mov word [win_post + win_post_t.event + win_event_t.c], 0
        call win_send
.taken: stc
        jmp .done
.not_mine:
        pop ax
        clc
.done:  pop si
        pop ax
        ret

; win_close_request: Alt+Q on a graphical window: ask its program to close (WIN_EV_CLOSE), and give it
; WIN_CLOSE_GRACE jiffies before it is killed (win_kills). Asking again does not give it more time.
;   in:  AL = the window
;   out: nothing
win_close_request:
        push ax
        push si
        mov ah, WIN_EV_CLOSE
        call win_signal
        call win_record_of
        jc .done
        test byte [si + win_rec_t.flags], WIN_CLOSING
        jnz .done
        or byte [si + win_rec_t.flags], WIN_CLOSING
        mov ax, [wm_now]
        add ax, WIN_CLOSE_GRACE
        mov [si + win_rec_t.kill_at], ax
.done:  pop si
        pop ax
        ret

; win_kills: the server loop's look at the windows asked to close: the program of one asked too long ago is killed
; (its window goes when the kernel says it has ended).
;   in:  nothing
;   out: nothing
win_kills:
        pusha
        mov si, win_recs
.next:  test byte [si + win_rec_t.flags], WIN_CLOSING
        jz .skip
        mov ax, [wm_now]
        sub ax, [si + win_rec_t.kill_at]
        js .skip
        and byte [si + win_rec_t.flags], ~WIN_CLOSING & 0xFF
        mov bx, [si + win_rec_t.owner]
        mov cx, SIGKILL
        call kill
.skip:  add si, win_rec_t_size
        cmp si, win_recs_end
        jb .next
        popa
        ret

; win_kill_wait: how long until the nearest window asked to close is due to be killed (the server's poll wakes then).
;   in:  wm_now
;   out: AX = the jiffies (0 or less: due), or 7FFFh when no window is closing
win_kill_wait:
        push dx
        push si
        mov ax, 0x7FFF
        mov si, win_recs
.next:  test byte [si + win_rec_t.flags], WIN_CLOSING
        jz .skip
        mov dx, [si + win_rec_t.kill_at]
        sub dx, [wm_now]
        cmp dx, ax
        jge .skip
        mov ax, dx
.skip:  add si, win_rec_t_size
        cmp si, win_recs_end
        jb .next
        pop si
        pop dx
        ret

; win_send: send win_post's event to a window's program (its number from the record), through the kernel.
;   in:  SI = the window's record, win_post's event filled in
;   out: nothing
win_send:
        push ax
        mov ax, [si + win_rec_t.id]
        call win_send_post
        pop ax
        ret

; win_send_post: write win_post, its event for window AX, on the server's descriptor of /dev/win.
;   in:  AX = the window's number, win_post's event filled in
;   out: nothing
win_send_post:
        push ax
        push bx
        push cx
        push dx
        mov [win_post + win_post_t.id], ax
        mov bx, [wm_win_fd]
        mov cx, win_post
        mov dx, win_post_t_size
        call write
        pop dx
        pop cx
        pop bx
        pop ax
        ret
