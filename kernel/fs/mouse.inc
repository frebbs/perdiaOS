; kernel/fs/mouse.inc: /dev/mouse, the mouse as a file of movement packets.
;
; Job: give ONE program (the window server; /bin/mousetest) the mouse's movements and buttons, in the form of
; Linux's /dev/input/mice: each read gives one packet of MOUSE_PACKET (4) bytes, the PS/2 mouse's own with the
; IntelliMouse's wheel byte (kernel/drivers/mouse.inc), whatever mouse is fitted:
;   byte 0   bit 0 the left button, bit 1 the right, bit 2 the middle (1: held); bit 3 always 1; bit 4 set when dx
;            is negative, bit 5 when dy is
;   byte 1   dx, the movement to the right, a signed byte (-127 to 127)
;   byte 2   dy, the movement UP (the mouse's own direction: a pointer on the screen subtracts it), a signed byte
;   byte 3   the wheel, a signed byte: positive when it turns towards the user (0 from a mouse without a wheel)
; Decided 2026-12-07: it is named /dev/mouse, with Linux's number for /dev/input/mice (major 13, minor 63): /dev has
; no subdirectories, and one would cost more of the kernel than the device itself. docs/MOUSE.md has the rest.
;
; MOVEMENT ADDS UP between reads: the mouse sends up to 60 packets a second, and a reader that comes back late
; (the window server on a 286, busy drawing) finds ONE packet with the sum, never a backlog to work through. A sum
; too large for a byte is given over several reads. BUTTONS ARE NEVER MERGED: when the buttons change, a new packet
; is started behind the one being added to, in a ring of MOUSE_RING packets, so a press and its release between two
; reads are both read, each with the movement that came with and after it, in order. Only when the ring is full
; (seven changes unread) does the newest packet take the buttons, and a change is lost.
;
; read sleeps until there is something (or a signal: -EINTR); poll (kernel/syscall/sys_poll.inc) says when there
; is. The mouse's interrupt wakes the reader and whoever polls, and lets the device's owner run next
; (sched_hand_to), at once when it interrupted a program (kbc_irq), so the pointer does not wait for a tick; it does
; so only when the reader had read everything, not for every packet that adds to what is waiting. With no mouse an
; open gives -ENODEV; while a process has the device open, another's open gives -EBUSY (a child given the descriptor
; by fork may read, but its closing does not count). While nobody has it open the driver drops its packets.

NODE_MOUSE          equ 22              ; the kind of node (kernel/fs/vfs.inc)
MOUSE_RDEV          equ 0x0D3F          ; Linux's number for /dev/input/mice: major 13, minor 63
MOUSE_PACKET        equ 4               ; bytes a read gives
MOUSE_RING          equ 8               ; packets kept apart by a change of buttons
MOUSE_STEP_MAX      equ 127             ; the most a packet's byte carries of a movement

; A packet being made.
struc mouse_pkt_t
    .buttons    resb 1                  ; bit 0 left, bit 1 right, bit 2 middle
    .dz         resb 1                  ; the wheel's movement,
    .dx         resw 1                  ; and the pointer's, added up
    .dy         resw 1
endstruc
MOUSE_RING_BYTES    equ MOUSE_RING * mouse_pkt_t_size

; MOUSE_NODE kind, routine: jump to a routine when a node's kind is the mouse's (the VFS's read).
%macro MOUSE_NODE 2
        cmp %1, NODE_MOUSE
        jne %%other
        jmp %2
%%other:
%endmacro

        section .bss
        alignb 2
mouse_owner         resw 1              ; the pid that has the device open, or 0; its address is the reader's channel
mouse_state:                            ; (emptied at each open, from here to mouse_state_end)
mouse_head          resb 1              ; the ring: the offset of the oldest packet, the next read's,
mouse_tail          resb 1              ;   and of the newest, the one movement is added to
mouse_ready         resb 1              ; 1 while there is something to read
mouse_ring          resb MOUSE_RING_BYTES
mouse_state_end:
mouse_out           resb MOUSE_PACKET   ; a packet on its way to the reader

        section .text

; mouse_open: the running process opens /dev/mouse: it becomes the owner, and the driver's packets come here.
;   in:  nothing
;   out: CF clear; or CF set and AX = ENODEV (no mouse) or EBUSY (another process has it)
mouse_open:
        mov ax, ENODEV
        cmp byte [mouse_size], 1
        jb .done                        ; (CF set: no mouse)
        mov ax, EBUSY
        cmp word [mouse_owner], 0
        stc
        jne .done
        push cx
        push di
        mov di, [proc_current]
        mov di, [di + proc_t.pid]
        mov [mouse_owner], di
        mov di, mouse_state
        mov cx, mouse_state_end - mouse_state
        xor al, al
        rep stosb                       ; nothing waits: one packet, empty, no button held
        mov word [mouse_notify], mouse_put
        pop di
        pop cx
        clc
.done:  ret

; mouse_close: the open file of /dev/mouse is closed for the last time (the close hook, kernel/fs/files.inc): the
; device is free again, and packets are dropped again.
;   in:  nothing
;   out: nothing
mouse_close:
        push bx
        xor bx, bx
        mov [mouse_notify], bx
        mov [mouse_owner], bx
        pop bx
        ret

; mouse_put: a packet from the mouse (the driver's mouse_notify, inside its interrupt): its movement is added to the
; newest packet waiting; changed buttons start a new one first (the file's header). When the reader had nothing
; left to read, it is woken and handed the CPU.
;   in:  AL = the buttons, AH = the wheel's movement, CX = X's, DX = Y's (interrupts off)
;   out: CF set when the owner should run at once; AX, BX, SI changed
mouse_put:
        mov bl, [mouse_tail]
        xor bh, bh
        cmp al, [mouse_ring + bx + mouse_pkt_t.buttons]
        je .add
        cmp [mouse_ready], bh
        je .add                         ; the newest packet was read whole: it takes the new buttons
        mov si, bx
        add bl, mouse_pkt_t_size
        cmp bl, MOUSE_RING_BYTES
        jb .room
        xor bl, bl
.room:  cmp bl, [mouse_head]
        jne .new
        mov bx, si                      ; the ring is full: the newest takes the buttons, and a change is lost
        jmp .add
.new:   mov [mouse_tail], bl
        xor si, si
        mov [mouse_ring + bx + mouse_pkt_t.buttons], si     ; (and the wheel)
        mov [mouse_ring + bx + mouse_pkt_t.dx], si
        mov [mouse_ring + bx + mouse_pkt_t.dy], si
.add:   mov [mouse_ring + bx + mouse_pkt_t.buttons], al
        add [mouse_ring + bx + mouse_pkt_t.dz], ah
        add [mouse_ring + bx + mouse_pkt_t.dx], cx
        add [mouse_ring + bx + mouse_pkt_t.dy], dx
        cmp byte [mouse_ready], 0
        jne .told                       ; the reader has been woken for what waits already
        inc byte [mouse_ready]
        mov ax, mouse_owner             ; the reader asleep in read,
        call proc_wakeup
        mov ax, CHAN_POLL               ; or in poll
        call proc_wakeup
        mov ax, [mouse_owner]
        call proc_find                  ; BX = its entry
        jc .told
        call sched_hand_to
        stc
        ret
.told:  clc
        ret

; mouse_read: read(fd, buffer, count) on /dev/mouse: one packet (the file's header), waiting until there is one.
;   in:  CX = the buffer in the caller's segment, DX = count
;   out: CF clear and AX = MOUSE_PACKET; or CF set and AX = EINVAL (count below MOUSE_PACKET) or EINTR
mouse_read:
        cmp dx, MOUSE_PACKET
        jb .invalid
        mov di, cx
        cli                             ; from the look to the sleep: the interrupt's wakeup is not missed
.look:  cmp byte [mouse_ready], 0
        jne .some
        call proc_signalled
        jc .interrupted
        mov ax, mouse_owner
        call proc_sleep
        jmp .look
.some:  mov bl, [mouse_head]
        xor bh, bh
        add bx, mouse_ring              ; BX = the oldest packet
        mov cl, [bx + mouse_pkt_t.buttons]
        or cl, MOUSE_SYNC
        lea si, [bx + mouse_pkt_t.dx]
        mov dl, MOUSE_X_SIGN
        call mouse_take
        mov [mouse_out + 1], al
        lea si, [bx + mouse_pkt_t.dy]
        mov dl, MOUSE_Y_SIGN
        call mouse_take
        mov [mouse_out + 2], al
        mov [mouse_out], cl
        xor al, al
        xchg al, [bx + mouse_pkt_t.dz]
        mov [mouse_out + 3], al
        mov ax, [bx + mouse_pkt_t.dx]
        or ax, [bx + mouse_pkt_t.dy]
        jnz .more                       ; the rest of a long movement: the next read's
        mov al, [mouse_head]
        cmp al, [mouse_tail]
        je .empty
        add al, mouse_pkt_t_size        ; on to the packet the next change of buttons started
        cmp al, MOUSE_RING_BYTES
        jb .head
        xor al, al
.head:  mov [mouse_head], al
        jmp .more
.empty: mov byte [mouse_ready], 0
.more:  sti
        mov si, mouse_out
        mov cx, MOUSE_PACKET
        call copy_to_user
        mov ax, cx
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret
.interrupted:
        sti
        mov ax, EINTR
        stc
        ret

; mouse_take: take from a movement what one byte of a packet carries.
;   in:  SI = the movement added up (a word), DL = its sign's bit in the packet's first byte, CL = that byte
;   out: AL = the part taken (-MOUSE_STEP_MAX to MOUSE_STEP_MAX), CL with the bit set when it is negative; AH changed
mouse_take:
        mov ax, [si]
        cmp ax, MOUSE_STEP_MAX
        jle .low
        mov ax, MOUSE_STEP_MAX
.low:   cmp ax, -MOUSE_STEP_MAX
        jge .take
        mov ax, -MOUSE_STEP_MAX
.take:  sub [si], ax
        test ax, ax
        jns .done
        or cl, dl
.done:  ret
