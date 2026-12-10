; kernel/fs/fb.inc: /dev/fb0, the screen given to a program: the VGA's planes and ports, its keys, and taking turns.
;
; Job: let ONE program own the graphical screen, as an X server or a Wayland compositor owns a PC's display: the
; window server (step 14) draws everything itself, reads the keyboard's keys itself, and hands the screen back to the
; console when asked. Decided 2026-12-07 (PLAN.md, "The applications"): the window server OWNS THE HARDWARE, as an X
; server did with iopl(): it draws in the planes and programs the VGA's registers itself, and the kernel's drawing
; code stays only for the console.
;
;   OPEN: one process at a time owns /dev/fb0 (fb_owner; another's open gives EBUSY), as /dev/ttyS0 is owned.
;   FBIOMAP (ioctl, 46F0h, perdiaOS's own): the kernel writes a descriptor for the planes (A0000h, 64 KB, DPL 3) into
;     the caller's LDT, at entry LDT_FB (kernel/pm/gdt.inc), and returns its selector, SEL_FB3 (37h); and it sets
;     IOPL 3 in the caller's flags (in the frame its IRET will pop), so that IN and OUT, CLI and STI work in the
;     program. The 286 has no I/O permission bitmap (the 386's), so IOPL is the whole of it: every port. A child made
;     by fork keeps the flags but not the descriptor (proc_set_memory writes a null one); execve takes both away.
;   THE SCREEN TAKES TURNS between two SCREENS, numbered as Linux's virtual consoles are (screen_activate): SCREEN 1
;     is the console, tty1 drawn full screen in the CRTC's ring; SCREEN 7 is /dev/fb0's owner's. Showing screen 7
;     (Alt+F7, Alt+Shift+F7, Ctrl+Alt+F7, or ioctl VT_ACTIVATE 7, which the owner makes itself to start, as Linux's
;     chvt does: kernel/syscall/sys_ioctl.inc) takes the console off the screen (its output goes on into tty1's grid)
;     and sends FB_EV_ACQUIRE: draw everything. Asking for the
;     console (Alt+F1 ...) sends FB_EV_RELEASE: the owner stops drawing and says so with FBIORELEASED, and only then
;     does the kernel put the VGA's registers and palette back and draw the console (Linux's VT_PROCESS mode and
;     VT_RELDISP). An owner that has not answered after FB_RELEASE_TICKS (a second) loses the screen anyway; one that
;     ends, or closes /dev/fb0, gives it back at once.
;   KEYS: the screens' key hook (screen_key, the console's key hook: kernel/console.inc) sees every key first, from
;     the kernel's step: the screen-switching keys are taken on either screen; while screen 7 is the owner's, every
;     other key becomes an FB_EV_KEY event (the character, the key code, the modifiers), in a queue of FB_QUEUE_SIZE,
;     and no terminal sees it; on the console every other key goes on to tty1.
;   READ gives whole events (fb_event_t, 8 bytes), waiting for the first; FIONREAD says how many bytes wait, so the
;     owner can look without waiting; poll (kernel/syscall/sys_poll.inc) waits for these and its other descriptors.
;   FBIOMEM (ioctl, 46F2h, perdiaOS's own): a second segment of memory for the owner, of the size its argument asks
;     (DX bytes; 0: 64 KB), a memory block of the owner's (kernel/proc/mem.inc) zeroed and described at LDT entry
;     LDT_FBMEM, selector SEL_FBMEM3 (9Fh), which it returns: the window server's terminal grids do not fit beside
;     its code in one segment. Decided 2026-12-07: the owner of the screen is the one program given a second segment,
;     until programs have more than one; decided 2026-12-10: the segment is the size asked (the server's grids take
;     33 664 bytes, not a 64 KB slot). The block is freed when the owner closes /dev/fb0 or ends. A second FBIOMEM
;     gives the same block again.
;   THE LOGIN SCREEN AND THE WINDOW SERVER are started by the kernel (fb_start_server) the first time screen 7 is asked
;     for while no one owns /dev/fb0: /bin/login (decided 2026-12-10: the login screen, PLAN.md), as a process of its
;     own on tty1 (its messages go to the console; proc_spawn), the kernel its parent, which collects it when it ends
;     (fb_step); it opens /dev/fb0, shows screen 7 itself, and once the password is right BECOMES /bin/wm by execve,
;     the same process, its /dev/fb0 still open. /bin/wm's own open of /dev/fb0 is then its owner's second: while
;     the screen is shown that open sends FB_EV_ACQUIRE (fb_open), for nothing of the new program is drawn yet, and
;     the console is never drawn between the two. The console's "wm" (VT_WMSTART, fb_start_session) starts /bin/wm
;     itself, with no login screen. LOG OFF: a server the kernel started that ends with status 0 (/bin/wm's "exit"
;     dispatcher) is followed by the login screen again; any other end (a kill, a failure) leaves the console. "wm
;     FILE" (VT_WMCONFIG) names the configuration /bin/wm reads: given as the argument of what the kernel starts
;     (/bin/login passes it on), sent to the server when it runs (fb_config).

FB_QUEUE_SIZE       equ 16              ; events waiting (a power of two)
FB_RELEASE_TICKS    equ 100             ; jiffies the owner has to answer FB_EV_RELEASE (a second)
FB_INT_SIZE         equ 4
FLAGS_IOPL3         equ 0x3000          ; FLAGS bits 12-13: the I/O privilege level, 3 = every ring may use the ports
FB0_RDEV            equ 0x1D00          ; Linux's number for fb0: major 29, minor 0
FB_PATH_MAX         equ 96              ; a configuration file's path for the window server, its zero included
VGA_PLANES_PARAGRAPH_HIGH equ 0x0A      ; the planes' base, A0000h, as gdt_write_descriptor takes it: DL:AX
VGA_PLANES_LIMIT    equ 0xFFFF

SCREEN_CONSOLE      equ 1               ; the console: Alt+F1 (Ctrl+Alt+F1)
SCREEN_FB           equ 7               ; /dev/fb0's owner's, the window server's: Alt+F7 (Ctrl+Alt+F7)

        section .rodata
fb_server_path      db "/bin/wm", 0
fb_server_arg0      db "wm", 0
fb_login_path       db "/bin/login", 0
fb_login_arg0       db "login", 0

        section .data
fb_server_argv      dw fb_login_arg0, 0, 0      ; "login" (or "wm"), then the configuration file "wm FILE" named

        section .bss
        alignb 2
fb_owner            resw 1              ; the pid owning /dev/fb0, while fb_opens is not 0
fb_server           resw 1              ; the pid of the window server the kernel started, or 0
fb_mem_unit         resw 1              ; the owner's second segment's block (FBIOMEM), or MEM_NONE
fb_mem_bytes        resw 1              ; its size in bytes (0: 64 KB)
fb_opens            resw 1              ; the owner's open descriptors of it
fb_release_start    resw 1              ; the jiffy (low word) FB_EV_RELEASE was sent
fb_shown            resb 1              ; 1 while screen 7 is the owner's and shown
fb_releasing        resb 1              ; 1 while FB_EV_RELEASE waits for its answer
fb_direct           resb 1              ; 1 during VT_WMSTART: fb_start_server starts /bin/wm, not /bin/login
fb_head             resb 1              ; the event queue: the next to read,
fb_tail             resb 1              ;   and where the next goes
fb_queue            resb FB_QUEUE_SIZE * fb_event_t_size
fb_server_config    resb FB_PATH_MAX    ; the window server's argument (fb_config)

        section .text

; fb_open: the running process opens /dev/fb0: it becomes the owner, unless another process is; the owner's second
; open while its screen is shown sends it FB_EV_ACQUIRE (the file's header, "THE LOGIN SCREEN").
;   in:  nothing
;   out: CF clear; or CF set and AX = EBUSY
fb_open:
        push bx
        mov bx, [proc_current]
        mov bx, [bx + proc_t.pid]
        cmp word [fb_opens], 0
        je .take
        cmp bx, [fb_owner]
        jne .busy
        inc word [fb_opens]
        cmp byte [fb_shown], 0          ; the owner opens it again while its screen is shown: the program it became
        je .ok                          ; by execve (/bin/login's /bin/wm), which has drawn nothing yet: told to draw
        cmp byte [fb_releasing], 0      ; (unless the console is wanted: that answer comes first)
        jne .ok
        push ax
        push cx
        mov al, FB_EV_ACQUIRE
        xor bl, bl
        xor cx, cx
        call fb_put
        pop cx
        pop ax
        jmp .ok
.take:  mov [fb_owner], bx
        mov word [fb_opens], 1
        mov [fb_head], bh               ; (any equal pair: an empty queue)
        mov [fb_tail], bh
.ok:    clc
        pop bx
        ret
.busy:  mov ax, EBUSY
        stc
        pop bx
        ret

; fb_close: an open file of /dev/fb0 is closed for the last time (the close hook, kernel/fs/files.inc; fb_opens
; counts the owner's open files of it). The last one gives everything back: the owner's selectors and ports (the
; running process's, unless a copy given by fork was closed last: then the owner's, if it has not gone), the second
; segment, and the screen, if it was shown.
;   in:  nothing
;   out: nothing
fb_close:
        push ax
        push bx
        push cx
        push di
        push es
        cmp word [fb_opens], 0
        je .done
        dec word [fb_opens]
        jnz .done
        xor ax, ax
        xchg ax, [fb_owner]
        call proc_find                  ; BX = the owner's entry
        jc .slot
        mov ax, SEL_PROC
        mov es, ax
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT + LDT_FB * 8
        xor ax, ax
        mov cx, 8
        rep stosw                       ; the planes' descriptor and the second segment's: null
        mov di, [bx + proc_t.kstack_top]
        and word [es:di - user_frame_t_size + user_frame_t.flags], ~FLAGS_IOPL3 & 0xFFFF
.slot:  mov ax, MEM_NONE
        xchg ax, [fb_mem_unit]
        call mem_free                   ; the second segment's block (MEM_NONE is ignored)
        cmp byte [fb_shown], 0
        je .done
        call fb_hand_back
.done:  pop es
        pop di
        pop cx
        pop bx
        pop ax
        ret

; fb_map: FBIOMAP: the planes' descriptor in the caller's LDT, and IOPL 3 in the flags its system call returns with.
;   in:  nothing
;   out: AX = the selector (SEL_FB3), CF clear
fb_map:
        push bx
        push cx
        push dx
        push di
        push es
        mov bx, [proc_current]
        mov ax, SEL_PROC
        mov es, ax
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT + LDT_FB * 8
        mov dl, VGA_PLANES_PARAGRAPH_HIGH
        xor ax, ax                      ; DL:AX = A0000h
        mov cx, VGA_PLANES_LIMIT
        push bx
        mov bl, ACC_UDATA
        call gdt_write_descriptor
        pop bx
        mov di, [bx + proc_t.kstack_top]
        or word [es:di - user_frame_t_size + user_frame_t.flags], FLAGS_IOPL3
        mov ax, SEL_FB3
        clc
        pop es
        pop di
        pop dx
        pop cx
        pop bx
        ret

; fb_mem: FBIOMEM: the owner's second segment: a block of the size asked, zeroed the first time, described in the
; caller's LDT.
;   in:  DX = its size in bytes (0: 64 KB)
;   out: CF clear and AX = the selector (SEL_FBMEM3); or CF set and AX = ENOMEM
fb_mem:
        push bx
        push cx
        push dx
        push di
        push es
        mov ax, [fb_mem_unit]
        test ax, ax
        jnz .have
        mov [fb_mem_bytes], dx
        mov cx, MEM_SEGMENT_UNITS       ; 0: 64 KB
        test dx, dx
        jz .units
        xor ax, ax
        call mem_units                  ; CX = units
.units:
        mov bx, [proc_current]
        mov dx, [bx + proc_t.pid]       ; the owner's memory: freed with it
        call mem_alloc                  ; AX = the block
        jc .done
        mov [fb_mem_unit], ax
        call mem_window
        mov di, SEL_SLOT
        mov es, di
        xor di, di
        shl cx, MEM_UNIT_SHIFT - 1      ; its words (a block of 256 units: 8000h)
        xor ax, ax
        rep stosw                       ; (nothing of another process's is left in it)
        mov ax, [fb_mem_unit]
.have:  mov bx, [proc_current]
        mov cx, SEL_PROC
        mov es, cx
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT + LDT_FBMEM * 8
        call mem_unit_base              ; DL:AX
        mov cx, [fb_mem_bytes]
        dec cx                          ; the limit (0: FFFFh)
        mov bl, ACC_UDATA
        call gdt_write_descriptor
        mov ax, SEL_FBMEM3
        clc
.done:  pop es
        pop di
        pop dx
        pop cx
        pop bx
        ret

; fb_ioctl: /dev/fb0's requests: FBIOMAP, FBIOMEM, FBIORELEASED, FBIOGMODS, FIONREAD. Only the owner may make them.
;   in:  BX = the open file, CX = the request, DX = the argument
;   out: CF clear and AX = 0 (FBIOMAP, FBIOMEM: the selector; FBIOGMODS: the modifiers held, KBD_MOD_*); or CF set
;        and AX = EPERM, EINVAL or ENOMEM
fb_ioctl:
        mov bx, [proc_current]
        mov ax, [bx + proc_t.pid]
        cmp ax, [fb_owner]
        jne .perm
        cmp cx, FBIOMAP
        je fb_map
        cmp cx, FBIOMEM
        je fb_mem
        cmp cx, FBIORELEASED
        jne .count
        cmp byte [fb_releasing], 0
        je .ok
        call fb_hand_back
.ok:    xor ax, ax
        clc
        ret
.count: cmp cx, FBIOGMODS
        jne .events
        call kbd_modifiers              ; the modifiers held now: for a click, which no key's event comes with
        xor ax, ax
        mov al, bl
        ret                             ; (CF clear from the XOR)
.events:
        cmp cx, FIONREAD
        jne .invalid
        mov al, [fb_tail]
        sub al, [fb_head]
        and ax, FB_QUEUE_SIZE - 1
        mov cl, 3
        shl ax, cl                      ; events of 8 bytes
        mov [tty_pgrp], ax              ; (tty_ioctl's int, free between calls)
        mov word [tty_pgrp + 2], 0
        mov si, tty_pgrp
        mov di, dx
        mov cx, FB_INT_SIZE
        call copy_to_user
        jmp .ok
.perm:  mov ax, EPERM
        stc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret

; fb_read: read(fd, buffer, count) on /dev/fb0: whole events, as many as fit, waiting for the first.
;   in:  BX = the open file, CX = the buffer, DX = count
;   out: CF clear and AX = the bytes read; or CF set and AX = EINVAL (room for no event) or EINTR
fb_read:
        cmp dx, fb_event_t_size
        jb .invalid
        mov di, cx
        cli
.look:  mov al, [fb_head]
        cmp al, [fb_tail]
        jne .some
        call proc_signalled
        jc .signalled
        mov ax, CHAN_TTY
        call proc_sleep
        jmp .look
.some:  sti
        xor bp, bp                      ; BP = the bytes given
.event: mov al, [fb_head]
        cmp al, [fb_tail]
        je .given
        cmp dx, fb_event_t_size
        jb .given
        xor ah, ah
        mov cl, 3
        shl ax, cl
        add ax, fb_queue
        mov si, ax
        mov cx, fb_event_t_size
        call copy_to_user
        add di, cx
        add bp, cx
        sub dx, cx
        mov al, [fb_head]
        inc ax
        and al, FB_QUEUE_SIZE - 1
        mov [fb_head], al
        jmp .event
.given: mov ax, bp
        clc
        ret
.invalid:
        mov ax, EINVAL
        stc
        ret
.signalled:
        sti
        mov ax, EINTR
        stc
        ret

; fb_put: queue an event for the owner and wake it (its read, or its poll), and let it run next (sched_hand_to), so
; a key reaches the window server at once even while programs keep the CPU busy; dropped when the queue is full.
;   in:  AL = the type, BL = the modifiers, CX = a
;   out: nothing
fb_put:
        push ax
        push dx
        push si
        mov dl, [fb_tail]
        mov dh, dl
        inc dh
        and dh, FB_QUEUE_SIZE - 1
        cmp dh, [fb_head]
        je .full
        push ax
        mov al, dl
        xor ah, ah
        shl ax, 3                       ; (8 bytes an event)
        add ax, fb_queue
        mov si, ax
        pop ax
        mov [si + fb_event_t.type], al
        mov [si + fb_event_t.mods], bl
        mov [si + fb_event_t.a], cx
        mov word [si + fb_event_t.b], 0
        mov word [si + fb_event_t.c], 0
        mov [fb_tail], dh
        pushf
        cli
        mov ax, CHAN_TTY
        call proc_wakeup
        mov ax, CHAN_POLL
        call proc_wakeup
        push bx
        mov ax, [fb_owner]
        call proc_find                  ; BX = the owner's entry
        jc .gone
        call sched_hand_to
.gone:  pop bx
        popf
.full:  pop si
        pop dx
        pop ax
        ret

; fb_key: the screens' key hook, while screen 7 is the owner's: the key becomes an event.
;   in:  AL = the character, AH = the key code, BL = the modifiers
;   out: CF set (the key is taken)
fb_key:
        push ax
        push cx
        mov cx, ax
        mov al, FB_EV_KEY
        call fb_put
        pop cx
        pop ax
        stc
        ret

; fb_activate: show screen 7 as the owner's (screen_activate, with /dev/fb0 owned): the console leaves the screen,
; which is shown from video memory's start, and the owner is told to draw.
;   in:  nothing
;   out: nothing
fb_activate:
        push ax
        push bx
        cmp byte [fb_shown], 0
        jne .done
        call vt_freeze
        mov bx, vt_tty1
        xor al, al
        call vt_show                    ; tty1 is no longer drawn: its output stays in its grid
        xor ax, ax
        call gfx_show
        call gfx_rest
        mov byte [fb_shown], 1
        mov byte [fb_releasing], 0
        mov al, FB_EV_ACQUIRE
        xor bl, bl
        push cx
        xor cx, cx
        call fb_put
        pop cx
        call vt_thaw
.done:  pop bx
        pop ax
        ret

; fb_ask_release: the console is wanted while screen 7 is the owner's: tell the owner, and wait for its answer
; (FBIORELEASED) or FB_RELEASE_TICKS (fb_step).
;   in:  nothing
;   out: nothing
fb_ask_release:
        push ax
        push bx
        push cx
        cmp byte [fb_releasing], 0
        jne .done
        mov byte [fb_releasing], 1
        call pit_jiffies
        mov [fb_release_start], ax
        mov al, FB_EV_RELEASE
        xor bl, bl
        xor cx, cx
        call fb_put
.done:  pop cx
        pop bx
        pop ax
        ret

; fb_hand_back: the owner has stopped drawing (or ended, or did not answer in time): the VGA's registers and palette
; as the kernel keeps them, and the console drawn again.
;   in:  nothing
;   out: nothing
fb_hand_back:
        mov byte [fb_releasing], 0
        mov byte [fb_shown], 0
        call gfx_rest
        call gfx_load_palette
        jmp screen_show_console

; fb_step: part of the kernel's step: an owner that has not answered FB_EV_RELEASE in time loses the screen; a window
; server the kernel started that has ended is collected (its parent is the kernel), and one that ended with status 0
; (logged off) is followed by the login screen.
;   in:  nothing
;   out: nothing
fb_step:
        push ax
        push bx
        push dx
        cmp byte [fb_releasing], 0
        je .server
        call pit_jiffies
        sub ax, [fb_release_start]
        cmp ax, FB_RELEASE_TICKS
        jb .server
        call fb_hand_back
.server:
        mov ax, [fb_server]
        test ax, ax
        jz .done
        call proc_find                  ; BX = its entry
        jc .gone
        cmp byte [bx + proc_t.state], PROC_ZOMBIE
        jne .done
        cmp bx, [proc_current]
        je .done                        ; its kernel stack is the one in use (the idle loop): at the next step
        mov byte [bx + proc_t.state], PROC_FREE
        mov word [fb_server], 0
        cmp word [bx + proc_t.status], 0
        jne .done                       ; killed, or failed: the console stays
        call fb_start_server            ; logged off: the login screen again (no room for it: the console stays)
        jmp .done
.gone:  mov word [fb_server], 0
.done:  pop dx
        pop bx
        pop ax
        ret

; fb_start_server: screen 7 is asked for and no one owns /dev/fb0: start the login screen, /bin/login (during
; VT_WMSTART: the window server, /bin/wm), unless one runs already (it then shows screen 7 itself once it owns
; /dev/fb0), with the configuration file "wm FILE" named, if any, as its argument.
;   in:  fb_direct
;   out: CF clear; or CF set and AX = EAGAIN or ENOMEM (no room for it)
fb_start_server:
        push bx
        push cx
        mov ax, [fb_server]
        test ax, ax
        jnz .running
        mov bx, fb_login_path
        mov word [fb_server_argv], fb_login_arg0
        cmp byte [fb_direct], 0
        je .spawn
        mov bx, fb_server_path
        mov word [fb_server_argv], fb_server_arg0
.spawn: xor al, al                      ; on tty1
        mov cx, fb_server_argv
        call proc_spawn                 ; AX = its pid (kernel/proc/proc.inc)
        jc .done
        mov [fb_server], ax
.running:
        clc
.done:  pop cx
        pop bx
        ret

; fb_start_session: VT_WMSTART: show screen 7; when nothing owns /dev/fb0, /bin/wm is started with no login screen
; (the console's "wm": the console is logged in already, as startx is to a display manager).
;   in:  nothing
;   out: CF clear; or CF set and AX as screen_activate returns them
fb_start_session:
        mov byte [fb_direct], 1
        mov al, SCREEN_FB
        call screen_activate
        mov byte [fb_direct], 0         ; (MOV keeps CF)
        ret

; fb_config: VT_WMCONFIG: the window server is to read another configuration file: sent to it when it runs, else
; kept as its argument for when the kernel starts it. VT_WMSPAWN: the server is to start a command in a window of
; its own (the launcher's request): sent to it the same way, with the caller's terminal, whose window asks; with no
; server it is refused, and so is a command from the console's terminal unless the window server is its parent.
;   in:  AL = the message (WIN_MSG_CONFIG, WIN_MSG_SPAWN), DX = the path or the command, in the caller's segment
;   out: CF clear; or CF set and AX = ENAMETOOLONG, EFAULT, EINTR, EIO, or EINVAL (a command, and no server)
fb_config:
        push bx
        push cx
        push si
        push di
        mov bx, [proc_current]
        mov bh, [bx + proc_t.tty]       ; BH = the caller's terminal's unit (0: the console's, tty1),
        mov bl, al                      ; BL = the message
        mov si, dx
        call win_server_alive
        jc .keep
        cmp bx, WIN_MSG_SPAWN           ; a command from the console's terminal (unit 0): refused, as with no
        jne .send                       ; server: its program belongs on the console, not in a window unseen;
        mov di, [proc_current]          ; but the server's own children are on tty1 too (/bin/desk, the desktop
        mov ax, [di + proc_t.ppid]      ; session's taskbar and menu, decided 2026-12-10, step/desk): theirs is
        cmp ax, [win_server]            ; taken
        jne .refused
.send:  mov cx, FB_PATH_MAX
        call win_room                   ; room first: win_buffer is shared until sent (kernel/fs/win.inc)
        jc .done
        mov di, win_buffer
        mov cx, FB_PATH_MAX
        call copy_string_from_user
        jc .done
        mov si, win_buffer
        call str_len                    ; CX = its length
        inc cx
        mov ax, bx                      ; (the flags: the terminal's unit, as win_workspace gives it)
        call win_send
        jmp .done
.keep:  cmp bl, WIN_MSG_CONFIG
        je .argv
.refused:
        mov ax, EINVAL                  ; (a command needs the server)
        stc
        jmp .done
.argv:
        mov di, fb_server_config
        mov cx, FB_PATH_MAX
        call copy_string_from_user
        jc .done
        xor ax, ax                      ; argv[1]: none for an empty path,
        cmp [fb_server_config], al
        je .argument
        mov ax, fb_server_config        ; else the path
.argument:
        mov [fb_server_argv + 2], ax
        clc
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; screen_init: the screens' start: the console is shown, and the console's key hook is the screens' (screen_key).
;   in:  nothing
;   out: nothing
screen_init:
        push bx
        mov bx, screen_key
        call console_set_key_hook
        pop bx
        ret

; screen_key: the console's key hook (the kernel's step): the screen-switching keys on either screen; on screen 7,
; while it is the owner's, every other key is the owner's (fb_key).
;   in:  AL = the character, AH = the key code, BL = the modifiers
;   out: CF set when the key was taken; CF clear to pass it on to tty1
screen_key:
        cmp ah, KBD_KEY_VT1 + SCREEN_CONSOLE - 1
        je .switch
        cmp ah, KBD_KEY_VT1 + SCREEN_FB - 1
        je .switch
        cmp byte [fb_shown], 0
        jne fb_key
        clc
        ret
.switch:
        push ax
        mov al, ah
        sub al, KBD_KEY_VT1 - 1         ; AL = the screen's number
        call screen_activate
        pop ax
        stc
        ret

; screen_activate: show a screen (nothing happens when it is shown already). The console is given back once
; /dev/fb0's owner has answered (fb_ask_release); screen 7 is the owner's, and the first request for it while no one
; owns /dev/fb0 starts the window server.
;   in:  AL = SCREEN_CONSOLE or SCREEN_FB
;   out: CF clear; or CF set and AX = EINVAL for any other number, or as fb_start_server returns them
screen_activate:
        cmp al, SCREEN_CONSOLE
        je .console
        cmp al, SCREEN_FB
        je .fb
        mov ax, EINVAL
        stc
        ret
.console:
        cmp byte [fb_shown], 0
        je .done
        call fb_ask_release             ; the owner of /dev/fb0 is asked first
        jmp .done
.fb:    cmp word [fb_opens], 0
        je fb_start_server              ; (CF and AX as it returns them)
        call fb_activate
.done:  clc
        ret

; screen_show_console: hand the screen to the console: tty1 is drawn full screen, 80 x 30, from its grid, from the
; ring's row 0 (vt_repaint shows the screen from video memory's start again).
;   in:  nothing
;   out: nothing
screen_show_console:
        push ax
        push bx
        call vt_freeze
        mov bx, vt_tty1
        mov al, 1
        call vt_show
        call vt_repaint
        call vt_thaw
        pop bx
        pop ax
        ret
