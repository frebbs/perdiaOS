; kernel/fs/win.inc: /dev/win, the window device: a relay between graphical programs and the window server.
;
; Job: the system calls' side of the graphical windows (docs/WINDOWS.md). Since 0.35.0 the windows are drawn by the
; WINDOW SERVER, /bin/wm, a program (user/wm/); the kernel only carries what programs and the server say to each other,
; as a pipe would, keeping for each window a small record: who owns it, its size, its timer and a queue of events.
; Decided 2026-12-07 (PLAN.md, "Step 14's shape"): /dev/win keeps its requests and events, so libgfx, libwin and every
; graphical program are unchanged; only the side that draws moved out of the kernel.
;
; A PROGRAM opens /dev/win (a character device, major 10 minor 241 as a misc device of perdiaOS's own) and then:
;   ioctl(fd, WIN_CREATE, &win_create_t)  opens its window (title and class); the descriptor then names it (its number
;                                         is kept in file_t.cluster); ENODEV when no window server runs
;   write(fd, records, n)                 drawing requests; each whole record is checked (a known operation, a size
;                                         that fits it: else -EINVAL), and the records are passed on to the server
;   read(fd, event, n)                    one event (n at least 8), waiting for one; -EINTR when a signal comes first;
;                                         0 once the window is gone
;   ioctl(fd, WIN_TIMER, jiffies)         a WIN_EV_TIMER event every that many jiffies (0: none), made here
;   ioctl(fd, WIN_THEME_GET, buffer)      the theme's 16 colours (the server tells them: kernel/fs/win_theme.inc)
;   ioctl(fd, WIN_SIZE, &win_size_t)      the inside's size, as the server's last expose or resize said
;   ioctl(fd, WIN_CREATE_KIND, &win_create_kind_t), ioctl(fd, WIN_LIST_GET, buffer)    the desktop session's: a window
;                                         of a kind (a taskbar, the desktop), and the list of windows the server keeps
;                                         here (kernel/fs/win_desk.inc)
;   ioctl(fd, WIN_DESTROY)                closes the window; so does the last close of its open file (a child given
;                                         the descriptor by fork keeps it open: kernel/fs/win_queue.inc, win_close)
; THE SERVER makes ioctl(fd, WIN_SERVE) on a descriptor of /dev/win (one server at a time: EBUSY), and then:
;   poll(...)             its rest when it has nothing to do (kernel/syscall/sys_poll.inc): the descriptor is
;                         readable while a message waits; a program's message wakes the server and also hands it
;                         the CPU at once (sched_hand_to), so drawing is not held back by programs that keep the
;                         CPU busy
;   read(fd, buffer, n)   the MESSAGES waiting, whole (win_msg_t and what follows it), as many as fit; 0 when none
;                         wait (it never waits: the server waits in poll, for all its descriptors at once):
;                         WIN_MSG_CREATE (a window opened: its owner, title and class), WIN_MSG_DRAW (records),
;                         WIN_MSG_DESTROY (closed, or its owner ended), WIN_MSG_CONFIG (the shell's "wm FILE"),
;                         WIN_MSG_WORKSPACE (the launcher's VT_WMWORKSPACE)
;   write(fd, posts, n)   EVENTS for the windows, win_post_t records (a window's number and an event), put in that
;                         window's queue (an expose, a resize or a timer
;                         replaces an unread one of its kind); a resize also sets the size WIN_SIZE gives;
;                         WIN_EV_GONE closes the window (the server had no room for it, or closed it)
; The messages wait in a RING of WIN_RING_SIZE bytes in the kernel's tables (KTAB_SEG); a writer that finds no room
; sleeps until the server has read. When the server ends, every window is gone.
;
; WAITING. A reader with no event sleeps on ITS WINDOW'S CHANNEL (the address of the window's record, as a process's
; entry is wait4's channel: kernel/proc/sched.inc), which win_post wakes when the server sends the window an event;
; a window with a timer sleeps a timed sleep that ends at the timer's next tick (proc_sleep_timed). So a program
; costs nothing between its events (before, it woke at every tick of the kernel's timer to look). A writer that
; finds the ring full sleeps on WIN_CHAN_ROOM, which the server's read wakes. The text-mode kernel has no window
; server: there every call but open and close gives ENODEV.

WIN_RDEV            equ 0x0AF1          ; perdiaOS's own misc device: major 10, minor 241
WIN_MAX             equ 8               ; graphical windows at once (the desktop's /bin/desk has two or three)
WIN_QUEUE           equ 8               ; events a window's queue holds (a power of two)
WIN_USED            equ 0x01            ; win_rec_t.flags
WIN_CLOSED          equ 0x02            ;   its open file is closed: win_step closes the window
WIN_MOVED           equ 0x80            ; win_rec_t.pointer: the last pointer event queued was a movement only
WIN_SERVER_FILE     equ 0xFFFF          ; file_t.cluster of the server's descriptor (no window has this number)
WIN_RING_SIZE       equ 1024            ; the messages to the server (a power of two)
WIN_RING_MASK       equ WIN_RING_SIZE - 1
WIN_BUFFER_SIZE     equ 256             ; bytes brought in from a program at a time (a record is at most 255)
WIN_CHAN_ROOM       equ win_ring_head   ; the channel of the writers waiting for room in the ring

; A graphical window's record: what the kernel keeps of it.
struc win_rec_t
    .flags      resb 1                  ; WIN_USED
    .head       resb 1                  ; its queue: the next event to read,
    .tail       resb 1                  ; and where the next one goes
    .pointer    resb 1                  ; the buttons of the last pointer event queued, and WIN_MOVED (win_put)
    .id         resw 1                  ; its number in the descriptors that name it (never 0, never WIN_SERVER_FILE)
    .owner      resw 1                  ; the pid of the process that opened it
    .w          resw 1                  ; the inside's size, as the server last said
    .h          resw 1
    .period     resw 1                  ; jiffies between timer events (0: no timer)
    .next       resw 1                  ; the jiffy (low word) of the next one
    .queue      resb WIN_QUEUE * win_event_t_size
endstruc

        section .bss
        alignb 2
win_recs            resb WIN_MAX * win_rec_t_size
win_recs_end:
win_last_id         resw 1              ; the last window number given
win_server          resw 1              ; the server's pid, or 0
win_ring_head       resw 1              ; the ring: the next byte the server reads,
win_ring_tail       resw 1              ;   and where the next message goes
win_msg             resb win_msg_t_size ; a message's header on its way into the ring
win_event           resb win_event_t_size   ; an event on its way into a queue
win_buffer          resb WIN_BUFFER_SIZE    ; records from a program, posts from the server, a path or a title

        section .ktab
win_ring            resb WIN_RING_SIZE

        section .text

%ifdef PERDIA_TEXT_CONSOLE
; win_dev_read: read on /dev/win, in the text-mode kernel: there is no window.
;   in:  BX = the open file
;   out: CF set and AX = ENODEV
win_dev_read:
; win_dev_write: write on /dev/win, in the text-mode kernel.
;   in:  BX = the open file
;   out: CF set and AX = ENODEV
win_dev_write:
; win_dev_ioctl: ioctl on /dev/win, in the text-mode kernel.
;   in:  BX = the open file
;   out: CF set and AX = ENODEV
win_dev_ioctl:
        mov ax, ENODEV
        stc
        ret

; win_close: the last descriptor of an open /dev/win is closed, in the text-mode kernel: there is no window to close.
;   in:  BX = the open file
;   out: nothing
win_close:
        ret
%else

; win_find: the graphical window a descriptor names.
;   in:  AX = its number (win_rec_t.id)
;   out: CF clear and SI = its record; or CF set when no window has that number (0 never has)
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

; win_dev_window: the window an open /dev/win names.
;   in:  BX = the open file
;   out: CF clear and SI = its record; or CF set and AX = EINVAL when it names none (not created, or gone)
win_dev_window:
        mov ax, [bx + file_t.cluster]
        call win_find
        jnc .done
        mov ax, EINVAL
.done:  ret

; win_dev_write: write(fd, records, count): a program's drawing records, checked and passed on to the server in
; pieces of whole records; or, on the server's descriptor, its events (win_server_write).
;   in:  BX = the open file, CX = the records in the caller's segment, DX = count
;   out: CF clear and AX = count (or the bytes passed on before a bad pointer); or CF set and AX = EINVAL (no window, a
;        bad record, or one cut by the count's end), EINTR, EIO or EFAULT
win_dev_write:
        cmp word [bx + file_t.cluster], WIN_SERVER_FILE
        jne .client
        jmp win_server_write
.client:
        call win_dev_window
        jc .done
        mov si, cx                      ; SI = where the next records are, DI = count, BP = how many done
        mov di, dx
        xor bp, bp
.piece: test di, di
        jz .written
        mov cx, di
        cmp cx, WIN_BUFFER_SIZE
        jbe .sized
        mov cx, WIN_BUFFER_SIZE
.sized: call win_room                   ; room first: win_buffer and win_msg are shared until sent
        jc .done
        push di
        mov di, win_buffer
        call copy_from_user
        pop di
        jc .fault                       ; a bad pointer: nothing more is drawn
        call win_check_records          ; CX = the bytes of whole records
        jc .done
        jcxz .invalid                   ; not even one whole record
        mov ax, [bx + file_t.cluster]
        mov [win_msg + win_msg_t.id], ax
        mov ax, WIN_MSG_DRAW            ; (AH = 0: a later piece)
        test bp, bp
        jnz .send
        mov ah, WIN_MSG_FIRST
.send:  push si
        mov si, win_buffer
        call win_send                   ; (waits for room)
        pop si
        jc .done
        add si, cx
        add bp, cx
        sub di, cx
        jmp .piece
.invalid:
        mov ax, EINVAL
        stc
        ret
.written:
        mov ax, bp
        clc
.done:  ret
.fault: mov ax, bp
        jmp user_fault_after            ; the bytes passed on before it, or EFAULT

; win_check_records: the whole records at the start of win_buffer: each of a known operation and at least as long as
; its operation needs (kernel/syscall/win_format.inc); a record cut by the end waits for the next piece.
;   in:  CX = the bytes in win_buffer
;   out: CF clear and CX = the bytes of whole records; or CF set and AX = EINVAL for a bad record; AX changed
win_check_records:
        push bx
        push dx
        push si
        mov si, win_buffer
        mov dx, si
        add dx, cx                      ; DX = the end of the bytes
.next:  mov cx, dx
        sub cx, si                      ; CX = the bytes left
        cmp cx, 2
        jb .done                        ; not even a record's op and size
        mov bl, [si + win_req_t.op]
        dec bl
        cmp bl, WIN_REQ_OPS
        jae .invalid
        mov al, WIN_REQ_TEXT            ; a text and an icon: the header's 8 bytes and what follows
        cmp bl, WIN_REQ_PRINT - 1
        je .min
        cmp bl, WIN_REQ_ICON - 1
        je .min
        mov al, WIN_REQ_SIZE
.min:   cmp [si + win_req_t.size], al
        jb .invalid
        mov al, [si + win_req_t.size]
        xor ah, ah
        cmp ax, cx
        ja .done                        ; cut by the buffer's end
        add si, ax
        jmp .next
.done:  mov cx, si
        sub cx, win_buffer
        clc
        jmp .out
.invalid:
        mov ax, EINVAL
        stc
.out:   pop si
        pop dx
        pop bx
        ret

; win_dev_read: read(fd, buffer, count): the window's next event, waiting for one (see the file's header); on the
; server's descriptor, the messages waiting (win_server_read).
;   in:  BX = the open file, CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = 8 (an event), or 0 when the window is gone; or CF set and AX = EINVAL (count below 8, no
;        window) or EINTR
win_dev_read:
        cmp word [bx + file_t.cluster], WIN_SERVER_FILE
        jne .client
        jmp win_server_read
.client:
        cmp dx, win_event_t_size
        jb .invalid
        call win_dev_window
        jc .done
        mov di, cx                      ; DI = the caller's buffer
        cli                             ; from each look to the sleep: no tick missed
.look:  mov ax, [bx + file_t.cluster]
        call win_find
        jc .gone
        push di
        mov di, win_event
        call win_take
        pop di
        jnc .got
        call proc_signalled
        jc .interrupted
        mov ax, si                      ; the window's channel: win_post wakes it
        cmp word [si + win_rec_t.period], 0
        je .untimed
        mov dx, [si + win_rec_t.next]
        sub dx, [pit_jiffy_count]       ; the jiffies to its timer's next tick (1 or more: win_take has looked)
        call proc_sleep_timed
        jmp .look
.untimed:
        call proc_sleep
        jmp .look
.got:   sti
        mov si, win_event
        mov cx, win_event_t_size
        call copy_to_user
        mov ax, win_event_t_size
        clc
        ret
.gone:  sti
        xor ax, ax
        clc
        ret
.interrupted:
        sti
        mov ax, EINTR
        stc
        ret
.invalid:
        mov ax, EINVAL
        stc
.done:  ret

; win_dev_ioctl: ioctl(fd, request, argument) on /dev/win (see the file's header).
;   in:  BX = the open file, CX = the request, DX = the argument
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (an unknown request, no window, a window already made),
;        EFAULT, ENODEV (no server), EBUSY (a server already), ENOMEM (no window free), EINTR or EIO
win_dev_ioctl:
        cmp cx, WIN_SERVE
        je win_serve
        cmp cx, WIN_CREATE
        je win_create
        cmp cx, WIN_CREATE_KIND
        je win_create_kind
        cmp cx, WIN_LIST_GET
        je win_list_get
        cmp cx, WIN_LIST_SET
        je win_list_set
        cmp cx, WIN_THEME_GET
        je win_theme_get
        cmp cx, WIN_THEME_SET
        je win_theme_set
        call win_dev_window             ; SI = the window's record
        jc .done
        cmp cx, WIN_DESTROY
        je .destroy
        cmp cx, WIN_TIMER
        je .timer
        cmp cx, WIN_SIZE
        jne .invalid
        add si, win_rec_t.w             ; (w and h, as win_size_t)
        mov di, dx
        mov cx, win_size_t_size
        call copy_to_user
        jmp .ok
.timer: mov [si + win_rec_t.period], dx
        call pit_jiffies
        add ax, [si + win_rec_t.period]
        mov [si + win_rec_t.next], ax
        jmp .ok
.destroy:
        call win_destroy
        jc .done
        mov word [bx + file_t.cluster], 0
.ok:    xor ax, ax
        clc
.done:  ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; win_serve: WIN_SERVE: the caller becomes the window server, this descriptor its own (see the file's header); any
; window left from an earlier server is gone.
;   in:  BX = the open file
;   out: CF clear and AX = 0; or CF set and AX = EBUSY when another process serves
win_serve:
        call win_server_alive
        jnc .busy
        mov si, [proc_current]
        mov ax, [si + proc_t.pid]
        mov [win_server], ax
        mov word [bx + file_t.cluster], WIN_SERVER_FILE
        mov di, win_recs                ; the windows of a server before it are gone
        mov cx, win_recs_end - win_recs
        xor al, al
        rep stosb
        xor ax, ax
        mov [win_ring_head], ax
        mov [win_ring_tail], ax
        call win_list_clear             ; (and the list of an earlier server's windows: kernel/fs/win_desk.inc)
        clc
        ret
.busy:  mov ax, EBUSY
        stc
        ret

; win_server_alive: is there a window server (registered, and not ended)?
;   in:  nothing
;   out: CF clear when there is; CF set when not
win_server_alive:
        push ax
        push bx
        mov ax, [win_server]
        test ax, ax
        jz .no
        call proc_find
        jc .no
        cmp byte [bx + proc_t.state], PROC_ZOMBIE
        je .no
        clc
        jmp .done
.no:    stc
.done:  pop bx
        pop ax
        ret

; win_create: WIN_CREATE: open a window for the running process: a record, and a WIN_MSG_CREATE to the server with
; its owner, title and class; the server places it and sends an expose.
;   in:  BX = the open file, DX = the win_create_t in the caller's segment (win_create_kind: win_kind_arg set)
;   out: CF clear and AX = 0; or CF set and AX = EINVAL (one already), ENODEV, ENOMEM, EFAULT, EINTR or EIO
win_create:
        mov word [win_kind_arg], WIN_KIND_NORMAL
.kinded:
        mov ax, [bx + file_t.cluster]
        call win_find
        mov ax, EINVAL
        jnc .error                      ; one window a descriptor
        mov ax, ENODEV
        call win_server_alive
        jc .error
        mov si, win_recs                ; SI = a free record
.free:  test byte [si + win_rec_t.flags], WIN_USED
        jz .record
        add si, win_rec_t_size
        cmp si, win_recs_end
        jb .free
        mov ax, ENOMEM
.error: stc
        ret
.record:
        push cx
        mov cx, WIN_TITLE_SIZE + WIN_CLASS_SIZE
        call win_room                   ; room first: win_buffer and win_msg are shared until sent
        pop cx
        jc .error
        push si
        mov si, dx
        mov di, win_msg                 ; (win_create_t, read into the message's header for a moment)
        mov cx, win_create_t_size
        call copy_from_user
        jc .bad                         ; a bad pointer: no window (the call gives -EFAULT)
        mov si, [win_msg + win_create_t.title]
        mov di, win_buffer
        mov cx, WIN_TITLE_SIZE
        call win_string
        jc .bad
        mov si, [win_msg + win_create_t.class]
        mov di, win_buffer + WIN_TITLE_SIZE
        mov cx, WIN_CLASS_SIZE
        call win_string
.bad:   pop si
        jc .done
        mov di, si
        mov cx, win_rec_t_size
        xor al, al
        rep stosb
.number:
        inc word [win_last_id]
        mov ax, [win_last_id]
        test ax, ax
        jz .number                      ; (0 names no window,
        cmp ax, WIN_SERVER_FILE
        je .number                      ;  nor does the server's number)
        mov [si + win_rec_t.id], ax
        mov [win_msg + win_msg_t.id], ax
        mov di, [proc_current]
        mov ax, [di + proc_t.pid]
        mov [si + win_rec_t.owner], ax
        mov [win_msg + win_msg_t.pid], ax
        mov byte [si + win_rec_t.flags], WIN_USED
        push si
        mov si, win_buffer
        mov cx, WIN_TITLE_SIZE + WIN_CLASS_SIZE
        mov al, WIN_MSG_CREATE
        mov ah, [win_kind_arg]          ; (the flags: the window's kind)
        call win_send
        pop si
        jc .lost
        mov ax, [si + win_rec_t.id]
        mov [bx + file_t.cluster], ax
        xor ax, ax
        clc
.done:  ret
.lost:  mov byte [si + win_rec_t.flags], 0
        ret

; win_string: a string from the caller into a buffer of the kernel's, cut to the buffer (the rest of it zeros).
;   in:  SI = the string in the caller's segment, DI = the buffer, CX = its size
;   out: CF clear; or CF set and AX = EFAULT
win_string:
        push cx
        push di
        xor al, al
        rep stosb
        pop di
        pop cx
        call copy_string_from_user
        jnc .done
        cmp ax, ENAMETOOLONG
        stc
        jne .done
        clc
.done:  ret

; win_destroy: close a window: its record is free, and the server is told (WIN_MSG_DESTROY).
;   in:  SI = its record
;   out: CF clear; or CF set and AX = EINTR (the record is then kept)
win_destroy:
        push cx
        xor cx, cx
        call win_room                   ; room first: win_msg is shared until sent
        jc .done
        mov ax, [si + win_rec_t.id]
        mov [win_msg + win_msg_t.id], ax
        xor cx, cx
        mov ax, WIN_MSG_DESTROY
        call win_send
        jc .done
        mov byte [si + win_rec_t.flags], 0
.done:  pop cx
        ret

; win_send: put a message for the server into the ring: the header win_msg (its id and pid set by the caller), then
; CX bytes. The caller has made sure of the room with win_room before filling win_msg and win_buffer; the wait here
; is only a guard and must not happen.
;   in:  AL = the message's type, AH = its flags, SI = the bytes after the header (in the kernel's data), CX = how many
;   out: CF clear; or CF set and AX = EINTR (a signal came while it waited) or EIO (no server, or it has ended)
win_send:
        push bx
        push cx
        mov [win_msg + win_msg_t.type], ax      ; (and .flags)
        mov ax, cx
        add ax, win_msg_t_size
        mov [win_msg + win_msg_t.size], ax
        mov bx, ax                      ; BX = the room needed
        cli
.look:  call win_server_alive
        jc .gone
        mov ax, [win_ring_head]
        sub ax, [win_ring_tail]
        dec ax
        and ax, WIN_RING_MASK           ; AX = the room
        cmp ax, bx
        jae .room
        call proc_signalled
        jc .interrupted
        mov ax, WIN_CHAN_ROOM
        call proc_sleep
        jmp .look
.room:  sti
        push si
        push cx
        mov si, win_msg
        mov cx, win_msg_t_size
        call win_ring_put
        pop cx
        pop si
        call win_ring_put
        call win_hand_to_server
        clc
        jmp .done
.gone:  sti
        mov ax, EIO
        stc
        jmp .done
.interrupted:
        sti
        mov ax, EINTR
        stc
.done:  pop cx
        pop bx
        ret

; win_workspace: VT_WMWORKSPACE on a terminal: ask the window server to move the caller's command window (the window
; of its controlling terminal, when that was opened for a command) to a workspace; the launcher asks it for an
; application whose manifest names a workspace. The server decides; nothing comes back.
;   in:  DX = the workspace's number (1-9), 100h added for "silent"
;   out: CF clear; or CF set and AX = EINVAL (no window server), EINTR or EIO
win_workspace:
        call win_server_alive
        jc .none
        xor cx, cx
        call win_room                   ; room first: win_msg is shared until sent
        jc .failed
        mov [win_msg + win_msg_t.id], dx
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        mov [win_msg + win_msg_t.pid], ax
        mov ah, [bx + proc_t.tty]
        mov al, WIN_MSG_WORKSPACE
        xor cx, cx
        jmp win_send
.none:  mov ax, EINVAL
        stc
.failed:
        ret

; win_room: wait until the ring has room for a message of CX bytes after its header. Every sender calls it BEFORE it
; fills win_msg and win_buffer, which all senders share: a sender that slept with its message half made there would
; find it overwritten by another's when it woke, and the ring's messages would no longer follow each other (on a slow
; CPU, with several programs drawing, the ring fills and this happened). Between win_room and win_send nothing sleeps,
; and the kernel is not preempted, so the room is still there when win_send puts the message in.
;   in:  CX = the bytes after the header
;   out: CF clear; or CF set and AX = EINTR (a signal came while it waited) or EIO (no server, or it has ended)
win_room:
        push bx
        mov bx, cx
        add bx, win_msg_t_size          ; BX = the room needed
        cli
.look:  call win_server_alive
        jc .gone
        mov ax, [win_ring_head]
        sub ax, [win_ring_tail]
        dec ax
        and ax, WIN_RING_MASK           ; AX = the room
        cmp ax, bx
        jae .room
        call proc_signalled
        jc .interrupted
        mov ax, WIN_CHAN_ROOM
        call proc_sleep
        jmp .look
.room:  sti
        clc
        pop bx
        ret
.gone:  sti
        mov ax, EIO
        stc
        pop bx
        ret
.interrupted:
        sti
        mov ax, EINTR
        stc
        pop bx
        ret

; win_hand_to_server: a message is waiting: the server is woken from its poll (CHAN_POLL), and runs next
; (sched_hand_to), so a program's drawing is done at once even while other programs keep the CPU busy.
;   in:  nothing
;   out: nothing
win_hand_to_server:
        push ax
        push bx
        pushf
        mov ax, [win_server]
        call proc_find                  ; BX = its entry (alive: win_send has looked)
        jc .done
        mov ax, CHAN_POLL
        call proc_wakeup
        call sched_hand_to
.done:  popf
        pop bx
        pop ax
        ret

; win_server_read: read on the server's descriptor: the whole messages waiting that fit, never waiting.
;   in:  CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = the bytes given (0: none waits)
win_server_read:
        push es
        push KTAB_SEG
        pop es
        mov di, cx                      ; DI = the caller's buffer
        mov si, [win_ring_head]         ; SI = the end of the messages given
        xor bp, bp                      ; BP = their bytes
.next:  cmp si, [win_ring_tail]
        je .given
        mov bx, si
        add bx, win_msg_t.size
        and bx, WIN_RING_MASK
        mov al, [es:win_ring + bx]
        inc bx
        and bx, WIN_RING_MASK
        mov ah, [es:win_ring + bx]      ; AX = this message's size
        mov bx, bp
        add bx, ax
        cmp bx, dx
        ja .given
        mov bp, bx
        add si, ax
        and si, WIN_RING_MASK
        jmp .next
.given: test bp, bp
        jz .moved
        mov si, [win_ring_head]
        mov cx, WIN_RING_SIZE
        sub cx, si                      ; to the ring's end at most
        cmp cx, bp
        jbe .first
        mov cx, bp
.first: push si
        add si, win_ring
        call copy_to_user_es
        pop si
        add di, cx
        mov ax, bp
        sub ax, cx
        jz .moved
        xchg ax, cx                     ; the rest, from the ring's start
        mov si, win_ring
        call copy_to_user_es
.moved: mov ax, [win_ring_head]
        add ax, bp
        and ax, WIN_RING_MASK
        mov [win_ring_head], ax
        test bp, bp
        jz .none
        mov ax, WIN_CHAN_ROOM           ; the writers waiting for room look again
        call proc_wakeup
.none:  mov ax, bp
        pop es
        clc
        ret

; win_server_write: write on the server's descriptor: win_post_t records, each an event for a window's queue (see the
; file's header). Posts for windows that are gone are dropped.
;   in:  CX = the posts in the caller's segment, DX = count
;   out: CF clear and AX = count (or the bytes posted before a bad pointer); or CF set and AX = EFAULT
win_server_write:
        mov si, cx
        mov bp, dx                      ; BP = what is left
.piece: cmp bp, win_post_t_size
        jb .done
        mov cx, bp
        cmp cx, WIN_BUFFER_SIZE - WIN_BUFFER_SIZE % win_post_t_size
        jbe .sized
        mov cx, WIN_BUFFER_SIZE - WIN_BUFFER_SIZE % win_post_t_size
.sized: push dx
        mov ax, cx
        xor dx, dx
        mov bx, win_post_t_size
        div bx                          ; AX = the whole posts
        mul bx
        pop dx
        mov cx, ax
        mov di, win_buffer
        call copy_from_user
        jc .fault                       ; a bad pointer: nothing more is posted
        add si, cx
        sub bp, cx
        mov di, win_buffer
.post:  call win_post
        add di, win_post_t_size
        sub cx, win_post_t_size
        jnz .post
        jmp .piece
.done:  mov ax, dx
        clc
        ret
.fault: mov ax, dx
        sub ax, bp                      ; the bytes posted before it, or EFAULT
        jmp user_fault_after

; win_post: one of the server's posts: an event into its window's queue, or the window closed (WIN_EV_GONE); the
; window's reader, and whoever polls, are woken.
;   in:  DI = the post (in win_buffer)
;   out: nothing
win_post:
        push ax
        push cx
        push si
        push di
        mov ax, [di + win_post_t.id]
        call win_find
        jc .done
        mov al, [di + win_post_t.event + win_event_t.type]
        cmp al, WIN_EV_GONE
        jne .event
        mov byte [si + win_rec_t.flags], 0
        jmp .wake
.event: cmp al, WIN_EV_RESIZE
        jne .queue
        mov cx, [di + win_post_t.event + win_event_t.a]     ; a resize: the size WIN_SIZE gives
        mov [si + win_rec_t.w], cx
        mov cx, [di + win_post_t.event + win_event_t.b]
        mov [si + win_rec_t.h], cx
.queue: push si
        lea si, [di + win_post_t.event]
        mov di, win_event
        mov cx, win_event_t_size
        rep movsb
        pop si
        call win_put
.wake:  mov ax, si                      ; the window's reader (win_dev_read),
        call proc_wakeup
        mov ax, CHAN_POLL               ; and a program that polls its window
        call proc_wakeup
.done:  pop di
        pop si
        pop cx
        pop ax
        ret

%include "kernel/fs/win_queue.inc"
%include "kernel/fs/win_theme.inc"
%include "kernel/fs/win_desk.inc"
%endif
