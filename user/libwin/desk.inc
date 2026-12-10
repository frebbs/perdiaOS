; user/libwin/desk.inc: libwin's part for the desktop session: the list of windows, acting on one, placing, icons.
;
; Job: what /bin/desk (the taskbar, the launcher menu and the desktop's icons, a C program: user/include/win.h) asks
; of the window server beyond drawing (docs/WINDOWS.md, "The desktop's protocol"). Each is a request record written
; to the caller's own window (kernel/syscall/win_format.inc: WIN_REQ_ACT, WIN_REQ_PLACE, WIN_REQ_ICON) or an ioctl on
; its descriptor (WIN_LIST_GET); win_open_kind, which opens the desk's windows, is in user/libwin/win.inc. The news
; come as events, read with win_next_event as any: WIN_EV_LIST (the list changed: win_list again), WIN_EV_MENU (open
; the launcher menu), WIN_EV_DISMISS (close the popup). Every routine keeps every register but those it returns.

WIN_ICON_NAME_MAX   equ 16              ; an icon's name: "terminal16", its zero included at most

        section .text

; win_list: the list of windows the server keeps (win_list_t: their serials, titles, classes and states).
;   in:  BX = the win_t, DI = a buffer of WIN_LIST_SIZE bytes
;   out: CF clear and the buffer filled; or CF set and AX = the errno
win_list:
        push bx
        push cx
        push ax
        push dx
        mov dx, di
        mov bx, [bx + win_t.fd]
        mov cx, WIN_LIST_GET
        call ioctl
        call win_errno
        pop dx
        jmp win_result

; win_act: ask the server to act on a window of the list: focus it, minimise it, restore it, maximise it, close it
; (WIN_ACT_*), or end the session (WIN_ACT_LOGOFF).
;   in:  BX = the win_t, AL = the action, CX = the window's serial (win_entry_t.serial)
;   out: CF clear; or CF set and AX = the errno
win_act:
        push ax
        push dx
        push si
        push di
        mov ah, al                      ; (the action in the record's colour)
        mov al, WIN_REQ_ACT
        xor dx, dx
        xor si, si
        xor di, di
        jmp win_send4

; win_place: put the caller's window at a place on the screen, in screen pixels and its border included: a dock
; (the taskbar) or a popup (a menu) where it belongs, a floating window anywhere. x and the width are made multiples
; of 8.
;   in:  BX = the win_t, CX = x, DX = y, SI = the width, DI = the height
;   out: CF clear; or CF set and AX = the errno
win_place:
        push ax
        push dx
        push si
        push di
        mov ax, WIN_REQ_PLACE           ; (AH = no colour)
; win_send4: the end of win_act and win_place: one request of four numbers written at once (libgfx's gfx_send).
;   in:  BX = the win_t, AX, CX, DX, SI, DI as gfx_send takes them; the caller's AX, DX, SI, DI on the stack
;   out: CF clear; or CF set and AX = the errno
win_send4:
        push bx
        mov bx, [bx + win_t.fd]
        call gfx_send
        pop bx
        pop di
        pop si
        pop dx
        jc .failed
        pop ax
        ret
.failed:
        add sp, 2                       ; (the caller's AX: the errno replaces it)
        stc
        ret

; win_icon: draw an icon of /usr/share/icons (docs/ICONS.md) in the window: the server reads it, keeps it for the
; next time, and draws it with its mask (what is under its transparent pixels stays).
;   in:  BX = the win_t, CX = x (rounded down to a multiple of 8), DX = y, SI = its name ("folder", "terminal16")
;   out: CF clear; or CF set and AX = the errno (EINVAL: a name longer than WIN_ICON_NAME_MAX - 1)
win_icon:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ax
        sub sp, WIN_REQ_TEXT + WIN_ICON_NAME_MAX    ; the record on the stack (SS = DS, the program's)
        mov bp, sp
        mov di, bp
        add di, WIN_REQ_TEXT
        mov ax, WIN_ICON_NAME_MAX
.copy:  dec ax
        js .long
        mov ah, [si]
        mov [di], ah
        inc si
        inc di
        test ah, ah
        mov ah, 0
        jnz .copy
        mov ax, di
        sub ax, bp                      ; AX = the record's bytes, the name's zero included
        mov ah, al
        mov al, WIN_REQ_ICON
        mov [bp + win_req_t.op], ax     ; (and .size)
        mov word [bp + win_req_t.colour], 0     ; (and .colour2: a name)
        mov si, WIN_REQ_TEXT + WIN_ICON_NAME_MAX
        jmp win_icon_write
.long:  mov ax, EINVAL
        mov si, WIN_REQ_TEXT + WIN_ICON_NAME_MAX
        stc
        jmp win_icon_write.out

; win_icon_data: draw a PIC1 picture the program holds (docs/ICONS.md), with its mask, as win_icon draws a named one:
; one that fits a request record (16 x 16: 166 bytes).
;   in:  BX = the win_t, CX = x (rounded down to a multiple of 8), DX = y, SI = the picture ("PIC1", its size, its
;        pixels and its mask)
;   out: CF clear; or CF set and AX = the errno (EINVAL: too large for a record)
win_icon_data:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        push ax
        sub sp, WIN_REQ_MAX + 1         ; the record on the stack
        mov bp, sp
        push cx
        push dx
        mov al, [si + 4]
        mov ah, [si + 5]                ; AL, AH = the width and the height
        mov cl, 3
        shr al, cl                      ; AL = the bytes of a mask row
        mul ah                          ; AX = the mask's bytes
        mov cx, ax
        shl ax, 1
        shl ax, 1                       ; AX = the pixels' (4 times the mask's)
        add cx, ax
        add cx, 6                       ; CX = the picture's bytes
        pop dx
        cmp cx, WIN_REQ_MAX - WIN_REQ_TEXT
        ja .large
        mov di, bp
        add di, WIN_REQ_TEXT
        mov ax, cx
        rep movsb
        pop cx
        add ax, WIN_REQ_TEXT
        mov ah, al
        mov al, WIN_REQ_ICON
        mov [bp + win_req_t.op], ax     ; (and .size)
        mov word [bp + win_req_t.colour], WIN_ICON_DATA << 8    ; (.colour2: the picture itself)
        mov si, WIN_REQ_MAX + 1
        jmp win_icon_write
.large: pop cx
        mov ax, EINVAL
        mov si, WIN_REQ_MAX + 1
        stc
        jmp win_icon_write.out

; win_icon_write: the end of win_icon and win_icon_data: the record's place, written to the window.
;   in:  BP = the record (its op and size set), SI = its room's bytes (from BP to the routine's pushes), BX = the
;        win_t, CX = x, DX = y; win_icon's frame on the stack (its pushes, as win_icon_data's)
;   out: CF and AX as the write leaves them; the frame dropped, the caller's registers back
win_icon_write:
        mov [bp + win_req_t.x], cx
        mov [bp + win_req_t.y], dx
        mov bx, [bx + win_t.fd]
        mov cx, bp
        mov dl, [bp + win_req_t.size]
        xor dh, dh
        call write
        call win_errno
.out:   lea sp, [bp + si]               ; the record's room off the stack (LEA keeps CF)
        jc .failed
        pop ax
        jmp .back
.failed:
        add sp, 2                       ; (the caller's AX: the errno replaces it)
        stc
.back:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
