; kernel/fs/win_desk.inc: what /dev/win adds for the desktop session: windows of a kind, and the list of windows.
;
; Job: the kernel's small part of the desktop session's protocol (docs/WINDOWS.md, "The desktop's protocol"; decided
; 2026-12-10, PLAN.md, "the desktop session is two programs"). /bin/desk, the taskbar and the desktop's icons, is a
; graphical program like any other; the window server, /bin/wm, gives it what a client cannot do alone. Most of that
; travels the ways that exist already (requests are records of a write, WIN_REQ_ACT, WIN_REQ_PLACE, WIN_REQ_ICON,
; checked by kernel/fs/win.inc as every record is; news are events, WIN_EV_LIST, WIN_EV_MENU, WIN_EV_DISMISS, put in a
; window's queue as every event is). Two things need the kernel:
;   - a window's KIND (WIN_KIND_DESKTOP, _DOCK, _POPUP) must be known when it opens, before the server places it:
;     ioctl(fd, WIN_CREATE_KIND, &win_create_kind_t) is WIN_CREATE with a third word, which goes to the server in
;     the WIN_MSG_CREATE message's flags (win_create_kind);
;   - the LIST of windows (their serials, titles, classes and states: win_list_t) is more than an event holds, so
;     the server tells the kernel the whole list whenever it changes (ioctl WIN_LIST_SET on its descriptor) and
;     sends WIN_EV_LIST; a program reads it with ioctl(fd, WIN_LIST_GET, buffer). The kernel only keeps the bytes,
;     as it keeps the theme's (kernel/fs/win_theme.inc), in its tables (KTAB_SEG): WIN_LIST_SIZE bytes.
; Dispatched from win_dev_ioctl (kernel/fs/win.inc). About 110 bytes of the kernel's code.

        section .bss
win_kind_arg        resw 1              ; the window's kind on its way to the server (win_create)

        section .ktab
win_list            resb WIN_LIST_SIZE  ; the list of windows the server last told

        section .text

; win_create_kind: WIN_CREATE_KIND: WIN_CREATE for a window of a kind: the kind is read and checked, then the window
; is made as WIN_CREATE makes one, the kind in its message to the server.
;   in:  BX = the open file, DX = the win_create_kind_t in the caller's segment
;   out: as win_create's; CF set and AX = EINVAL for a kind there is none of
win_create_kind:
        push cx
        push si
        push di
        mov si, dx
        add si, win_create_kind_t.kind
        mov di, win_kind_arg
        mov cx, 2
        call copy_from_user             ; (ES = the kernel's data)
        jnc .read
        mov word [win_kind_arg], WIN_KINDS      ; a bad pointer: refused below (the call gives -EFAULT)
.read:  pop di
        pop si
        pop cx
        cmp word [win_kind_arg], WIN_KINDS
        jae .invalid
        jmp win_create.kinded
.invalid:
        mov ax, EINVAL
        stc
        ret

; win_list_get: WIN_LIST_GET: the list of windows the server last told (a count of 0 before it has told one).
;   in:  DX = a buffer of WIN_LIST_SIZE bytes in the caller's segment
;   out: CF clear and AX = 0 (the buffer is filled; a bad pointer leaves it as it is)
win_list_get:
        push es
        push KTAB_SEG
        pop es
        mov si, win_list
        mov di, dx
        mov cx, WIN_LIST_SIZE
        call copy_to_user_es
        pop es
        xor ax, ax
        ret

; win_list_set: WIN_LIST_SET: the window server tells the list of windows.
;   in:  BX = the open file (the server's), DX = WIN_LIST_SIZE bytes in the caller's segment
;   out: CF clear and AX = 0; or CF set and AX = EINVAL when the caller is not the server's descriptor (or a bad
;        pointer: the list kept, the call gives -EFAULT)
win_list_set:
        cmp word [bx + file_t.cluster], WIN_SERVER_FILE
        jne win_dev_ioctl.invalid
        mov si, dx
        mov cx, WIN_LIST_SIZE
        call user_readable              ; asked first: a failed copy would empty the list the desktop shows
        jc .fault
        push es
        push KTAB_SEG
        pop es
        mov di, win_list
        call copy_from_user
        pop es
        jc .fault                       ; (never: the range was asked above)
        xor ax, ax
        ret
.fault: ret                             ; (CF set; the call gives -EFAULT)

; win_list_clear: no window is listed (a new server has started).
;   in:  nothing
;   out: nothing
win_list_clear:
        push es
        push KTAB_SEG
        pop es
        mov byte [es:win_list + win_list_t.count], 0
        mov byte [es:win_list + win_list_t.session], 0
        pop es
        ret
