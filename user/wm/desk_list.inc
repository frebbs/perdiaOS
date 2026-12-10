; user/wm/desk_list.inc: the desktop session's list of windows, told to the kernel for /bin/desk to read.
;
; Job: the list the taskbar shows (docs/WINDOWS.md, "The desktop's protocol"): win_list_t, the session's normal
; windows (not the desk's own kinds) in the order they were opened, each with its serial, its state (focused,
; minimised, maximised, graphical), its workspace, its title as its title bar shows it and its class (a terminal's
; program). It is more than an event can hold, so the server tells the kernel the whole list (ioctl WIN_LIST_SET on
; its descriptor, kernel/fs/win_desk.inc) and sends the desk's windows WIN_EV_LIST; the desk reads it with
; WIN_LIST_GET. The list is built at the end of a pass of the server's loop when something it shows may have changed
; (desk_dirty: a window opened, closed, focused, minimised, maximised, its title changed), and told only when it differs
; from the one told last, so a second's look at the processes that changes no title sends nothing.

        section .bss
desk_list           resb WIN_LIST_SIZE  ; the list being built,
desk_told           resb WIN_LIST_SIZE  ;   and the one told last
desk_title          resb WM_BAR_TITLE_MAX + 1   ; a title on its way into the list

        section .text

; desk_publish: the server loop's look at the list: when something may have changed (desk_dirty), the list is built
; and, when it differs from the one told last, told to the kernel and announced to the desk (WIN_EV_LIST).
;   in:  nothing
;   out: nothing
desk_publish:
        cmp byte [desk_dirty], 0
        je .done
        mov byte [desk_dirty], 0
        cmp byte [wm_desk], 0
        je .done
        pusha
        call desk_area_check            ; (a dock that has gone or moved)
        call desk_list_build
        mov si, desk_list
        mov di, desk_told
        mov cx, WIN_LIST_SIZE
        repe cmpsb
        je .same
        mov si, desk_list
        mov di, desk_told
        mov cx, WIN_LIST_SIZE
        rep movsb
        mov bx, [wm_win_fd]
        mov cx, WIN_LIST_SET
        mov dx, desk_told
        call ioctl
        mov ah, WIN_EV_LIST
        call desk_tell
.same:  popa
.done:  ret

; desk_list_build: the list of the session's normal windows, in the order they were opened (their serials), into
; desk_list.
;   in:  nothing
;   out: nothing
desk_list_build:
        pusha
        mov di, desk_list
        mov cx, WIN_LIST_SIZE
        xor al, al
        rep stosb
        mov byte [desk_list + win_list_t.session], 1
        mov di, desk_list + win_list_t.entries
        xor dx, dx                      ; DX = the serial listed last
.pick:  cmp byte [desk_list + win_list_t.count], WIN_LIST_MAX
        jae .done
        mov bx, 0xFFFF                  ; BX = the smallest serial above DX, CL = its window
        mov cl, WM_NONE
        xor al, al
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_KIND
        jnz .next
        mov bp, [si + wm_win_t.serial]
        cmp bp, dx
        jbe .next
        cmp bp, bx
        jae .next
        mov bx, bp
        mov cl, al
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        cmp cl, WM_NONE
        je .done
        mov dx, bx
        mov al, cl
        call desk_entry
        add di, win_entry_t_size
        inc byte [desk_list + win_list_t.count]
        jmp .pick
.done:  popa
        ret

; desk_entry: one window's entry of the list.
;   in:  AL = the window, DI = its win_entry_t (zeroed)
;   out: nothing
desk_entry:
        pusha
        call wm_win
        mov bx, [si + wm_win_t.serial]
        mov [di + win_entry_t.serial], bx
        mov bl, [si + wm_win_t.ws]
        mov [di + win_entry_t.ws], bl
        mov ah, [si + wm_win_t.flags]
        xor bh, bh
        xor dl, dl                      ; DL = the entry's flags
        cmp [wm_ws_focus + bx], al
        jne .min
        cmp bl, [wm_ws]
        jne .min
        or dl, WIN_ENTRY_FOCUSED
.min:   test ah, WM_WIN_MIN
        jz .max
        or dl, WIN_ENTRY_MINIMISED
.max:   test ah, WM_WIN_MAXED
        jz .gfx
        or dl, WIN_ENTRY_MAXIMISED
.gfx:   test ah, WM_WIN_GFX
        jz .flags
        or dl, WIN_ENTRY_GRAPHICAL
.flags: mov [di + win_entry_t.flags], dl
        mov bx, [si + wm_win_t.vt]
        lea bp, [bx + vt_t.program]     ; BP = its class: a terminal's program,
        test ah, WM_WIN_GFX
        jz .class
        lea bp, [bx + win_rec_t.class]  ;   or a graphical window's own
.class: push di
        mov di, desk_title
        call wm_title_for
        pop di
        push di
        mov si, desk_title
        add di, win_entry_t.title
        mov cx, WIN_TITLE_SIZE - 1
        call str_copy
        pop di
        mov si, bp
        add di, win_entry_t.class
        mov cx, WIN_CLASS_SIZE - 1
        call str_copy
        popa
        ret
