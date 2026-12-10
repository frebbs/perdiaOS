; user/libwin/win.inc: libwin, a graphical program's window: opening it, closing it, and its event loop.
;
; Job: the routines that give a program its window and its events (docs/WINDOWS.md; docs/APPLICATIONS.md, "The
; libraries"), over the window device /dev/win (kernel/fs/win.inc): win_open opens the device and the window, with a
; title (shown in the bar) and a class (what the configuration's windowrule lines match); win_next_event waits for
; the next event and decodes it; win_timer asks for a timer event every n jiffies, so a program that animates or
; keeps time waits in win_next_event and costs nothing between its events; win_invalidate asks for a part of the
; window to be exposed again; win_close closes the window. The desktop session's requests (a window of a kind, the
; list of windows, acting on another window, placing one's own, icons) are user/libwin/desk.inc's.
;
; The program's loop is the usual one:
;       call win_open                   ; BX = a win_t
;   .loop: call win_next_event          ; AL = what happened
;       (WIN_EV_EXPOSE: draw everything for the size in win_t.w and .h, or only the part win_t.ex, .ey, .ew, .eh;
;        WIN_EV_KEY: CL = the character ...;
;        WIN_EV_CLOSE: leave)
; The window's state lives in the CALLER's win_t (a shared library has no variables of its own, TD-130): its
; descriptor, the inside's size as the last resize gave it, the part the last expose named, and the last event.
; libwin makes its system calls (open, ioctl, read, close) through the C library, and sends win_invalidate's
; request through libgfx (user/libwin/imports.inc). Every routine keeps every register but those it returns.

WIN_PATH_SIZE       equ 10              ; "/dev/win" and its zero, rounded up to even

        section .rodata
win_path            db "/dev/win", 0
                    times WIN_PATH_SIZE - ($ - win_path) db 0

        section .text

; win_errno: libc's result as this library gives it: the errno positive.
;   in:  AX and CF as libc's wrappers return them (AX = -errno with CF set)
;   out: CF clear and AX = the result; or CF set and AX = the errno
win_errno:
        jnc .done
        neg ax
        stc
.done:  ret

; win_open: open a window: /dev/win, then the window itself (the window manager places it; an expose with its size
; is its first event).
;   in:  BX = a win_t, SI = the title, DI = the class (zero-terminated; cut to WIN_TITLE_SIZE and WIN_CLASS_SIZE)
;   out: CF clear (win_t.fd is the window's descriptor); or CF set and AX = the errno
win_open:
        push ax
        xor ax, ax                      ; WIN_KIND_NORMAL
        call win_open_kind
        jnc .opened
        add sp, 2                       ; (the caller's AX: the errno replaces it)
        stc
        ret
.opened:
        pop ax
        ret

; win_open_kind: open a window of a kind (the desktop session's: docs/WINDOWS.md, "The desktop's protocol"): the
; desktop below every window, a dock above them (a taskbar), a popup above everything (a menu); WIN_KIND_NORMAL is
; win_open's window. The tiling session opens every kind as a normal window.
;   in:  BX = a win_t, SI = the title, DI = the class, AX = the kind (WIN_KIND_*)
;   out: CF clear (win_t.fd is the window's descriptor); or CF set and AX = the errno
win_open_kind:
        push bx
        push cx
        push dx
        push si
        push di
        push ax                         ; a win_create_kind_t on the stack: the kind,
        push di                         ; the class,
        push si                         ; then the title (the lower address)
        mov dx, sp                      ; DX = the win_create_kind_t
        sub sp, WIN_PATH_SIZE           ; the path, copied onto the stack: open reads it from the caller's segment,
        mov di, sp                      ; and the library's constants are in its own (CS). DS = SS: the program's
        mov si, win_path
        mov cx, WIN_PATH_SIZE
.copy:  mov al, [cs:si]
        mov [di], al
        inc si
        inc di
        loop .copy
        push bx                         ; the win_t
        mov bx, sp
        add bx, 2                       ; BX = the path
        mov cx, O_RDWR
        call open
        call win_errno                ; AX = the descriptor
        pop bx
        jc .done
        mov [bx + win_t.fd], ax
        mov word [bx + win_t.w], 0
        mov word [bx + win_t.h], 0
        mov bx, ax
        mov cx, WIN_CREATE_KIND
        call ioctl
        call win_errno
        jnc .done
        push ax
        call close
        call win_errno                ; (BX = the descriptor)
        pop ax
        stc
.done:  pushf                           ; the path and the win_create_t off the stack, CF kept
        pop cx
        add sp, WIN_PATH_SIZE + win_create_kind_t_size
        push cx
        popf
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; win_close: close the window and its descriptor.
;   in:  BX = the win_t
;   out: CF clear; or CF set and AX = the errno
win_close:
        push bx
        push cx
        push ax
        mov bx, [bx + win_t.fd]
        mov cx, WIN_DESTROY
        call ioctl
        call win_errno
        call close
        call win_errno
        jmp win_result

; win_timer: a WIN_EV_TIMER event every so many jiffies (HZ, 100, a second), or none.
;   in:  BX = the win_t, CX = the jiffies (0: no timer)
;   out: CF clear; or CF set and AX = the errno
win_timer:
        push bx
        push cx
        push ax
        push dx
        mov dx, cx
        mov bx, [bx + win_t.fd]
        mov cx, WIN_TIMER
        call ioctl
        call win_errno
        pop dx
; win_result: the end of win_close and win_timer: AX back as it was unless an errno replaces it.
;   in:  CF and AX from the call; the caller's AX, CX, BX on the stack
;   out: CF clear; or CF set and AX = the errno
win_result:
        jc .failed
        pop ax
        pop cx
        pop bx
        ret
.failed:
        pop cx                          ; (the caller's AX: dropped)
        pop cx
        pop bx
        ret

; win_next_event: wait for the window's next event and decode it. A resize updates win_t.w and .h; an expose says
; what to draw again in win_t.ex, .ey, .ew and .eh (the whole inside, or the damaged part: a program that draws
; everything at each expose need not look). When the window is gone (read gives 0) the event is WIN_EV_CLOSE.
;   in:  BX = the win_t
;   out: CF clear, AL = the event's type (WIN_EV_*), AH = a key's modifiers, CX = its first number (a key: the
;        character in CL, the key code in CH; a resize or an expose: the inside's width; a timer: its ticks; the
;        pointer, WIN_EV_POINTER: its x), DX = its second (a resize or an expose: the inside's height; the pointer:
;        its y, and the buttons held are win_t.event's c); win_t.event = the whole event; or CF set and AX = the
;        errno (EINTR: a signal came first)
win_next_event:
        push bx
        mov cx, bx
        add cx, win_t.event
        push bx
        mov bx, [bx + win_t.fd]
        mov dx, win_event_t_size
        call read
        call win_errno
        pop bx
        jc .done
        test ax, ax
        jnz .event
        mov byte [bx + win_t.event + win_event_t.type], WIN_EV_CLOSE
.event: mov cx, [bx + win_t.event + win_event_t.a]
        mov dx, [bx + win_t.event + win_event_t.b]
        mov ax, [bx + win_t.event + win_event_t.type]   ; AL = the type, AH = the modifiers
        cmp al, WIN_EV_RESIZE
        jne .not_size
        mov [bx + win_t.w], cx
        mov [bx + win_t.h], dx
.not_size:
        cmp al, WIN_EV_EXPOSE
        jne .ok
        mov [bx + win_t.ex], cx         ; the part: its corner,
        mov [bx + win_t.ey], dx
        xor ch, ch
        mov cl, [bx + win_t.event + win_event_t.c]
        shl cx, 1                       ; (three shifts by one: the libraries are 8086 code)
        shl cx, 1
        shl cx, 1
        mov [bx + win_t.ew], cx         ; and its size, kept in units of 8 pixels
        xor dh, dh
        mov dl, [bx + win_t.event + win_event_t.c + 1]
        shl dx, 1
        shl dx, 1
        shl dx, 1
        mov [bx + win_t.eh], dx
        mov cx, [bx + win_t.w]          ; (CX, DX: the inside's size, as a resize's)
        mov dx, [bx + win_t.h]
        cmp word [bx + win_t.event + win_event_t.c], 0
        jne .ok
        mov [bx + win_t.ew], cx         ; c = 0: everything
        mov [bx + win_t.eh], dx
.ok:    clc
.done:  pop bx
        ret

; win_invalidate: ask for a rectangle of the window to be drawn again: the window server clears it and sends a
; WIN_EV_EXPOSE that names it (WIN_REQ_INVALIDATE), so the program draws in one place, its expose handler.
;   in:  BX = the win_t, CX = x, DX = y, SI = the width, DI = the height (pixels of the inside)
;   out: CF clear; or CF set and AX = the errno
win_invalidate:
        push bx
        push ax
        mov bx, [bx + win_t.fd]
        mov ax, WIN_REQ_INVALIDATE      ; (AH = no colour)
        call gfx_send                   ; libgfx's: the request built and written at once
        jc .failed
        pop ax
        pop bx
        ret
.failed:
        add sp, 2                       ; (the caller's AX: the errno replaces it)
        pop bx
        stc
        ret

; win_theme: the theme's sixteen colours: what the window server has loaded into the VGA's DAC (docs/GUI.md, "Themes"),
; so a program that draws with the colours' numbers can know what shade each is: red, green and blue of colours 0 to 15,
; each 0 to 63 (the DAC's 6 bits), WIN_THEME_SIZE (48) bytes. The server tells the kernel whenever it loads a theme
; (WIN_THEME_SET) and the window's descriptor asks for them (WIN_THEME_GET).
;   in:  BX = the win_t, DI = a buffer of WIN_THEME_SIZE bytes
;   out: CF clear and the buffer filled; or CF set and AX = the errno
win_theme:
        push bx
        push cx
        push ax
        push dx
        mov dx, di
        mov bx, [bx + win_t.fd]
        mov cx, WIN_THEME_GET
        call ioctl
        call win_errno
        pop dx
        jmp win_result
