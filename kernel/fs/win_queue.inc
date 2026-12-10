; kernel/fs/win_queue.inc: a graphical window's event queue in the kernel, its timer, and the windows' ends.
;
; Job: the part of /dev/win (kernel/fs/win.inc) that keeps each window's EVENTS until its program reads them. Events
; that only say "the state is now this" (an expose, a resize, the timer's ticks, the desktop's "the list of windows
; has changed": WIN_EV_LIST) replace an unread one of their kind,
; so a program that falls behind finds one expose with the latest size, not a queue full of old ones; keys and the
; others are queued in order, and dropped when the queue is full, as a terminal's queue drops them. THE POINTER's
; events (WIN_EV_POINTER) are both: one that only MOVES the pointer (the same buttons as the pointer event before
; it) replaces that event's place when it is still unread, is the newest in the queue, and was itself only a
; movement, so a slow program finds where the pointer is now and is never flooded; one that CHANGES the buttons is
; always queued, and the first movement after it too, so a press and a release each reach the program in order and
; at the place they happened. The TIMER
; (ioctl WIN_TIMER) is kept here, not by the window server: its ticks are added when the program looks at its queue.
; win_step, part of the kernel's step (kernel/syscall/tty_session.inc), closes the windows whose open files have been
; closed for the last time (win_close: a program's close, or its end, however it ended), and tells the server; when
; the server itself has ended, every window is gone. win_ring_put, at the end, puts a program's message into the
; server's ring.

        section .text

; win_put: add win_event to a window's queue. An expose, a resize, a timer's tick or a list event replaces an unread one of its
; kind (the timer's counts add up); a pointer's movement replaces the movement queued last (the file's header);
; other events are added at the end, or dropped when the queue is full.
;   in:  SI = the window's record, win_event = the event
;   out: nothing
win_put:
        push ax
        push bx
        push cx
        push di
        mov al, [win_event + win_event_t.type]
        cmp al, WIN_EV_POINTER
        jne .kinds
        mov ah, [win_event + win_event_t.c]
        or ah, WIN_MOVED                ; AH = what a movement with these buttons leaves in the record
        mov cl, [si + win_rec_t.pointer]
        mov [si + win_rec_t.pointer], ah
        cmp cl, ah
        je .moved                       ; a second movement with the same buttons
        or cl, WIN_MOVED
        cmp cl, ah
        je .add                         ; the first after a change of buttons: queued, the change kept as it was
        and byte [si + win_rec_t.pointer], ~WIN_MOVED & 0xFF    ; the buttons changed: queued, never replaced
        jmp .add
.moved: mov bl, [si + win_rec_t.tail]
        cmp bl, [si + win_rec_t.head]
        je .add                         ; the one before has been read
        dec bl
        and bl, WIN_QUEUE - 1
        call .slot                      ; DI = the newest event queued
        cmp [di + win_event_t.type], al
        je .replace                     ; (its c is the same: the buttons)
        jmp .add
.kinds: cmp al, WIN_EV_EXPOSE
        je .state
        cmp al, WIN_EV_RESIZE
        je .state
        cmp al, WIN_EV_LIST
        je .state
        cmp al, WIN_EV_TIMER
        jne .add
.state: mov bl, [si + win_rec_t.head]   ; one of a state's kind: find an unread one
.look:  cmp bl, [si + win_rec_t.tail]
        je .add
        call .slot                      ; DI = that event
        cmp [di + win_event_t.type], al
        je .replace
        inc bl
        and bl, WIN_QUEUE - 1
        jmp .look
.replace:
        mov cx, [win_event + win_event_t.a]
        cmp al, WIN_EV_TIMER
        jne .set
        add cx, [di + win_event_t.a]
.set:   mov [di + win_event_t.a], cx
        mov cx, [win_event + win_event_t.b]
        mov [di + win_event_t.b], cx
        cmp al, WIN_EV_POINTER
        je .done
        mov word [di + win_event_t.c], 0        ; two exposes unread: their parts become "everything" (c = 0)
        jmp .done
.add:   mov bl, [si + win_rec_t.tail]
        mov bh, bl
        inc bh
        and bh, WIN_QUEUE - 1
        cmp bh, [si + win_rec_t.head]
        je .done                        ; full: dropped
        call .slot
        push si
        mov si, win_event
        mov cx, win_event_t_size
        rep movsb                       ; (ES = DS: the kernel's data)
        pop si
        mov [si + win_rec_t.tail], bh
.done:  pop di
        pop cx
        pop bx
        pop ax
        ret
.slot:                                  ; DI = the event at place BL of SI's queue
        push ax
        mov al, bl
        xor ah, ah
        shl ax, 3                       ; 8 bytes an event
        lea di, [si + win_rec_t.queue]
        add di, ax
        pop ax
        ret

; win_take: take the next event from a window's queue, after adding the timer's ticks that are due; never waits.
;   in:  SI = the window's record, DI = where the event goes (in the kernel's data)
;   out: CF clear when an event was taken; CF set when the queue is empty
win_take:
        push ax
        push bx
        push cx
        push si
        push di
        call win_tick
        mov bl, [si + win_rec_t.head]
        cmp bl, [si + win_rec_t.tail]
        je .none
        push di
        call win_put.slot               ; DI = the event
        mov ax, di
        pop di
        push si
        mov si, ax
        mov cx, win_event_t_size
        rep movsb
        pop si
        inc bl
        and bl, WIN_QUEUE - 1
        mov [si + win_rec_t.head], bl
        clc
        jmp .done
.none:  stc
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; win_tick: queue the timer's ticks that are due (one event, counting them), and set the time of the next.
;   in:  SI = the window's record
;   out: nothing
win_tick:
        push ax
        push bx
        push cx
        push dx
        mov cx, [si + win_rec_t.period]
        jcxz .done
        call pit_jiffies
        sub ax, [si + win_rec_t.next]   ; jiffies past the time due (a wrap of the low word is harmless)
        js .done
        xor dx, dx
        div cx                          ; AX = whole periods past it
        inc ax                          ; and the one due
        mov bx, ax
        mul cx
        add [si + win_rec_t.next], ax
        mov word [win_event + win_event_t.type], WIN_EV_TIMER
        mov [win_event + win_event_t.a], bx
        mov word [win_event + win_event_t.b], 0
        call win_put
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; win_close: the last descriptor of an open /dev/win is gone (the close hook, kernel/fs/dev.inc): its window, if it
; has one, is closed at the kernel's next step (win_step), which tells the server when the ring has room.
;   in:  BX = the open file
;   out: nothing; AX changed
win_close:
        push si
        mov ax, [bx + file_t.cluster]
        call win_find                   ; SI = its window (the server's descriptor names none)
        jc .done
        or byte [si + win_rec_t.flags], WIN_CLOSED
.done:  pop si
        ret

; win_step: the kernel's step's look at the graphical windows: a window whose open file is closed (WIN_CLOSED) goes and the
; server told (when the ring has room: the step cannot wait; else at a later step); with no server, every window is
; gone.
;   in:  nothing
;   out: nothing; every register kept
win_step:
        pusha
        mov si, win_recs
        call win_server_alive
        jnc .next
        cmp word [win_server], 0
        je .done                        ; (seen at an earlier step)
        mov word [win_server], 0
.clear: mov byte [si + win_rec_t.flags], 0
        mov ax, si
        call proc_wakeup                ; its reader: the window is gone
        add si, win_rec_t_size
        cmp si, win_recs_end
        jb .clear
        mov ax, WIN_CHAN_ROOM
        call proc_wakeup                ; and the writers waiting for the server to read
        jmp .done
.next:  test byte [si + win_rec_t.flags], WIN_CLOSED
        jz .skip                        ; (a free record's flags are 0)
        mov ax, [win_ring_head]
        sub ax, [win_ring_tail]
        dec ax
        and ax, WIN_RING_MASK
        cmp ax, win_msg_t_size
        jb .skip                        ; no room for the message now
        call win_destroy                ; (it does not wait: there is room)
.skip:  add si, win_rec_t_size
        cmp si, win_recs_end
        jb .next
.done:  popa
        ret

; win_ring_put: bytes of the kernel's data to the ring's tail (the caller has seen that they fit): one block copy, or
; two when they pass the ring's end.
;   in:  SI = the bytes, CX = how many
;   out: nothing
win_ring_put:
        jcxz .done
        push ax
        push cx
        push si
        push di
        push es
        push KTAB_SEG
        pop es
        mov di, [win_ring_tail]
        mov ax, WIN_RING_SIZE
        sub ax, di                      ; AX = the bytes to the ring's end
        cmp cx, ax
        jbe .last
        xchg ax, cx                     ; first as far as the end,
        sub ax, cx                      ; (AX = the rest)
        add di, win_ring
        rep movsb
        xor di, di                      ; then on from the ring's start
        mov cx, ax
.last:  add di, win_ring
        rep movsb
        sub di, win_ring
        and di, WIN_RING_MASK
        mov [win_ring_tail], di
        pop es
        pop di
        pop si
        pop cx
        pop ax
.done:  ret
