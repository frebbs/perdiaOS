; user/bin/wm.asm: /bin/wm, the window server: the tiling window manager, its terminals and the graphical windows.
;
; Job: perdiaOS's graphical screen as a program (step 14; docs/GUI.md), as an X server or a Wayland compositor is one:
; it OWNS THE SCREEN through /dev/fb0 (kernel/fs/fb.inc: the VGA's planes and ports, the keys, taking turns with the
; console), draws everything itself, runs a TERMINAL EMULATOR on a pseudo-terminal for each terminal window
; (user/wm/term.inc), and draws the GRAPHICAL WINDOWS of other programs, whose requests and events the kernel relays
; through /dev/win (kernel/fs/win.inc; user/wm/window.inc, user/wm/request.inc). The window manager itself, Hyprland's
; dwindle tiling with its gaps, borders, rounded corners, bar, workspaces, animations, binds and rules, read from
; /etc/wm.conf in Hyprland's syntax, is the kernel's former one lifted whole (user/wm/wm.inc and the files beside it).
;
; THE KERNEL STARTS IT (kernel/fs/fb.inc, fb_start_server) the first time screen 7 is asked for (Alt+F7, chvt 7, the
; shell's "wm"), on tty1, where its messages go: "wm" or "wm FILE", FILE being the configuration to read in place of
; /etc/wm.conf ("wm FILE" in the shell); or the login screen (/bin/login) becomes it, as "wm -s SESSION [FILE]", the
; session chosen: "tiling", this one, or "desktop" (decided 2026-12-10, PLAN.md; 0.68.0: every window floats in the
; desktop session's look, and /bin/desk is its taskbar: user/wm/desk.inc, desk_look.inc, desk_req.inc; wm_session).
; The "exit" dispatcher (Alt+Shift+E) ends it
; with status 0: LOG OFF, after which the kernel shows the login screen again (kernel/fs/fb.inc). Started so, or typed, it:
;   1. opens /dev/fb0 and asks for the VGA (FBIOMAP: the planes' selector, and the ports) and for a second segment
;      (FBIOMEM), where the terminals' grids are (user/wm/vt.inc);
;   2. becomes the window server (ioctl WIN_SERVE on /dev/win);
;   3. reads its configuration, opens its first terminal window (a shell on a pseudo-terminal), and shows screen 7
;      (ioctl VT_ACTIVATE 7 on tty1): /dev/fb0 then sends FB_EV_ACQUIRE;
;   4. runs its LOOP for ever. It SLEEPS IN poll() (kernel/syscall/sys_poll.inc) on all its sources at once and is
;      woken the moment one has something: /dev/fb0's events (FB_EV_ACQUIRE: draw it all; FB_EV_RELEASE: stop
;      drawing and say so with FBIORELEASED; FB_EV_KEY: the binds, or the focused window), /dev/win's messages (a
;      window opened, drawn, closed; "wm FILE"; the launcher's spawn request), each terminal's output (its master),
;      the mouse's packets (/dev/mouse: the pointer, user/wm/pointer.inc),
;      and /dev/procs (a process ended, became another program, or a terminal's foreground changed: a window's first
;      process that has ended, the bar's title). The poll's timeout is the nearest thing due by the clock: the
;      cursor's next blink, a streaming terminal's flush (user/wm/term.inc), a window asked to close and not gone
;      (user/wm/window.inc), the bar's modules' look at the clock and the CPU's use (once a second). Each pass acts on what the poll found,
;      then makes the screen match the terminals that changed (term_flush). Nothing waits for a tick of the
;      kernel's timer: a key is on its way to its window, and a terminal's output on the screen, as soon as the
;      CPU is free.
; It ends by itself only to log off ("exit"); when it ends (logged off or killed), the kernel takes the screen back and
; the windows are gone.
;
; MEMORY. The server is a program of two segments (PROGRAM_SPLIT; docs/EXECUTABLE.md, "Two segments"): its code
; is one 64 KB segment, its constants, variables and stack another, so nothing it reads with DS or ES may be in
; .text. Seven terminal grids of 4800 bytes are in a third, the block FBIOMEM gives (wm_mem). The font is the kernel's
; (fonts/perdia8x16.txt through tools/mkfont.py), carried in the program (user/wm/vga.inc).
;
; MEASURING. Assembled with -DPERDIA_PROFILE (build/perdia_prof.img's /bin/wm), the server times each kind of its work
; and counts the video memory bytes it moves (user/wm/prof.inc; docs/SPEED.md); the PROF_ lines through the sources
; are its hooks, and assemble to nothing in the normal server.

EXIT_FAILURE        equ 1
SCREEN_WM           equ 7               ; the screen /dev/fb0's owner has (Linux's virtual terminal 7)
HZ                  equ 100             ; the kernel's jiffies a second (kernel/drivers/pit.inc)
WM_PROCS_TICKS      equ HZ              ; jiffies between two looks at /dev/procs when nothing said to look
WM_REST_TICKS       equ HZ              ; the longest sleep in poll
WM_MSEC_PER_JIFFY   equ 1000 / HZ
WM_POLL_FB          equ 0               ; the poll's table: /dev/fb0,
WM_POLL_WIN         equ 1               ;   /dev/win,
WM_POLL_PROCS       equ 2               ;   /dev/procs,
WM_POLL_MOUSE       equ 3               ;   /dev/mouse (a negative descriptor on a machine without one: passed by),
WM_POLL_TERMS       equ 4               ;   then each terminal's master (a negative descriptor: none)
WM_EVENTS_MAX       equ 16              ; /dev/fb0's events read at once (its queue's size)
WM_MESSAGES_SIZE    equ 1024            ; /dev/win's messages read at once (the kernel's ring)

%define PROGRAM_STACK 3072              ; (the drawing nests deeply: a repair inside a window's request, each fill
                                        ; cut round the floating windows above it)
%define PROGRAM_SPLIT                   ; code and data in two segments (the file's header, MEMORY)
%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, fork, execve, _exit, wait4, kill, nanosleep, time, getpid, \
                    puts, putchar, put_udec32, complain, str_len, str_skip_spaces, str_equal_nocase, str_copy, \
                    str_parse_uint, char_lower, math_div32, math_mul32, sysinfo
        cpu 286
%include "kernel/syscall/win_format.inc"    ; /dev/win's requests, records, events and messages
%include "lib/conf.inc"                 ; the reader of /etc/wm.conf (Hyprland's syntax), shared with /bin/wmconf
%include "lib/conf_wm.inc"              ; the window manager's settings and dispatchers
%include "user/wm/prof.inc"             ; the measuring server's hooks (empty unless -DPERDIA_PROFILE: docs/SPEED.md)

        section .rodata
wm_name             db "wm", 0
wm_path_fb          db "/dev/fb0", 0
wm_path_win         db "/dev/win", 0
wm_conf_etc         db "/etc/wm.conf", 0
wm_session_option   db "-s", 0
wm_session_tiling   db "tiling", 0
wm_session_desktop  db "desktop", 0
wm_session_note     db "wm: no session ", 0
wm_session_later    db ": tiling", 13, 10, 0

        section .data
wm_tick             dd 0, 0             ; a timespec of nothing: nanosleep sleeps to the timer's next tick

        section .bss
wm_fb               resw 1              ; /dev/fb0's descriptor
wm_win_fd           resw 1              ; the server's descriptor of /dev/win
wm_mem              resw 1              ; the second segment's selector (FBIOMEM)
wm_pid              resw 1              ; the server's own pid (its children's ppid)
wm_now              resw 1              ; the jiffies (low word) at this pass of the loop
wm_procs_at         resw 1              ; the jiffy of the last look at /dev/procs
wm_procs_fd         resw 1              ; /dev/procs, open for poll to say when the processes have changed
wm_focus_seen       resb 1              ; the focused window at the last look at /dev/procs (the bar's title is its)
wm_conf_arg         resw 1              ; the configuration file named by the argument, or 0
wm_events           resb WM_EVENTS_MAX * fb_event_t_size
wm_messages         resb WM_MESSAGES_SIZE + 1   ; (a text record's zero may go just past the last)

        section .text

; main: set up (the file's header) and serve for ever.
;   in:  CX = argc, SI = argv
;   out: AX = EXIT_FAILURE when the screen or the window device cannot be had
main:
        mov word [wm_conf_arg], 0
        call wm_session                 ; "-s SESSION" first, from the login screen
        cmp cx, 2
        jb .alone
        mov ax, [si + 2]
        mov [wm_conf_arg], ax
.alone: call getpid
        mov [wm_pid], ax
        mov si, wm_path_fb
        mov bx, si
        mov cx, O_RDWR
        call open
        jc .failed
        mov [wm_fb], ax
        mov bx, ax
        mov cx, FBIOMAP
        xor dx, dx
        call ioctl                      ; AX = the planes' selector
        jc .failed
        mov [vga_planes], ax
        mov cx, FBIOMEM
        mov dx, VT_SEGMENT_BYTES        ; just the grids (user/wm/vt.inc)
        call ioctl                      ; AX = the second segment's
        jc .failed
        mov [wm_mem], ax
        mov si, wm_path_win
        mov bx, si
        mov cx, O_RDWR
        call open
        jc .failed
        mov [wm_win_fd], ax
        mov bx, ax
        mov cx, WIN_SERVE
        call ioctl
        jc .failed
        mov bx, term_procs_path
        mov si, bx
        mov cx, O_RDONLY
        call open
        jc .failed
        mov [wm_procs_fd], ax
        call ptr_open                   ; the mouse, when there is one (user/wm/pointer.inc)
        call wm_jiffies
        call vt_init
        call wm_init
        call wm_config_start
        call desk_config                ; (the desktop session's binds, when no configuration was read)
        call wm_start_windows           ; the first windows: a shell, or the configuration's exec-once commands
        xor bx, bx                      ; standard input: tty1
        mov cx, VT_ACTIVATE
        mov dx, SCREEN_WM
        call ioctl
.loop:  call wm_pass
        jmp .loop
.failed:
        mov di, wm_name
        call complain                   ; "wm: /dev/fb0: Device or resource busy"
        mov ax, EXIT_FAILURE
        ret

; wm_session: the login screen's "-s SESSION", taken off the arguments: "tiling", or "desktop" (desk_session:
; user/wm/desk.inc); another is said so on the console, and the tiling session starts.
;   in:  CX = argc, SI = argv
;   out: CX, SI past "-s SESSION" when it is there
wm_session:
        cmp cx, 3
        jb .done
        push si
        push di
        mov si, [si + 2]
        mov di, wm_session_option
        call str_equal_nocase
        pop di
        pop si
        jc .done
        push si
        mov si, [si + 4]                ; SI = the session's name
        push di
        mov di, wm_session_tiling
        call str_equal_nocase
        jnc .known
        mov di, wm_session_desktop
        call str_equal_nocase
        jc .unknown
        call desk_session
.known: pop di
        jmp .tiling
.unknown:
        pop di
        push si
        mov si, wm_session_note         ; "wm: no session NAME: tiling"
        call puts
        pop si
        call puts
        mov si, wm_session_later
        call puts
.tiling:
        pop si
        add si, 4
        sub cx, 2
.done:  ret

; wm_act_exit: "exit": log off. The server ends with status 0; the kernel then takes the screen back, the windows'
; terminals hang up (their programs get SIGHUP), and the login screen is started again (kernel/fs/fb.inc, fb_step).
;   in:  nothing
;   out: does not return
wm_act_exit:
        xor bx, bx
        call _exit

; wm_config_start: the configuration the server starts with: the argument's file (a file that cannot be read is
; said so), else /etc/wm.conf (a missing one leaves the defaults, silently).
;   in:  wm_conf_arg
;   out: nothing
wm_config_start:
        push ax
        push si
        push di
        mov si, [wm_conf_arg]
        test si, si
        jz .etc
        cmp byte [si], 0
        je .etc                         ; (an empty argument: none)
        call wm_config_load
        jnc .done
        neg ax
        mov di, wm_name
        call complain
        jmp .done
.etc:   mov si, wm_conf_etc
        call wm_config_load
.done:  pop di
        pop si
        pop ax
        ret

; wm_pass: one pass of the server's loop (the file's header, 4): act on what the last poll found, then wait.
;   in:  nothing
;   out: nothing
wm_pass:
        pusha
        call ptr_outline_hide           ; (a dragged window's outline: out of the picture while this pass draws)
        call wm_jiffies
        PROF_PASS_BEGIN
        test word [wm_pollfds + WM_POLL_FB * pollfd_t_size + pollfd_t.revents], POLLIN
        jz .messages
        call wm_fb_events
.messages:
        test word [wm_pollfds + WM_POLL_WIN * pollfd_t_size + pollfd_t.revents], POLLIN
        jz .mouse
        call wm_messages_read
.mouse: test word [wm_pollfds + WM_POLL_MOUSE * pollfd_t_size + pollfd_t.revents], POLLIN
        jz .terminals
        PROF_BEGIN PROF_POINTER
        call ptr_read
        PROF_END PROF_POINTER
.terminals:
        call term_read
        test word [wm_pollfds + WM_POLL_PROCS * pollfd_t_size + pollfd_t.revents], POLLIN
        jnz .procs                      ; the processes have changed,
        call wm_focused
        jnc .focus
        mov al, WM_NONE
.focus: cmp al, [wm_focus_seen]
        jne .procs                      ; or another window has the focus (the bar names its program),
        cmp byte [wm_on], 0
        je .second
        mov ax, [wm_now]
        sub ax, [wm_clock_looked]
        cmp ax, WM_CLOCK_LOOK
        jae .procs                      ; or the bar's modules are due (the CPU's use is worked out from this reading),
.second:
        mov ax, [wm_now]
        sub ax, [wm_procs_at]
        cmp ax, WM_PROCS_TICKS
        jb .timers                      ; or a second has passed
.procs: call wm_focused
        jnc .seen
        mov al, WM_NONE
.seen:  mov [wm_focus_seen], al
        mov ax, [wm_now]
        mov [wm_procs_at], ax
        call term_procs_read
        jc .timers
        call term_reap
        call term_title
.timers:
        call win_kills
        cmp byte [wm_on], 0
        je .wait
        call vt_blink
        call wm_idle
        call term_flush
.wait:  call desk_publish               ; (the desktop session's list of windows, when it has changed)
        call ptr_outline_show
        call cur_show                   ; the pointer's arrow back, if drawing took it off (user/wm/cursor.inc)
        PROF_END PROF_PASS
        call wm_wait
        popa
        ret

; wm_wait: the server's rest: sleep in poll until one of its sources has something, or until the nearest thing due
; by the clock (the file's header, 4). The answers stay in wm_pollfds for the next pass.
;   in:  nothing
;   out: nothing
wm_wait:
        pusha
        mov di, wm_pollfds
        mov ax, [wm_fb]
        call .entry
        mov ax, [wm_win_fd]
        call .entry
        mov ax, [wm_procs_fd]
        call .entry
        mov ax, [ptr_fd]
        call .entry
        mov bx, vt_table
.term:  mov ax, -1                      ; (skipped by poll)
        test byte [bx + vt_t.flags], VT_USED
        jz .none
        mov ax, [bx + vt_t.master]
.none:  call .entry
        add bx, vt_t_size
        cmp bx, vt_table_end
        jb .term
        call wm_jiffies
        mov dx, WM_REST_TICKS           ; DX = the jiffies to sleep at most
        cmp byte [wm_on], 0
        je .kills
        mov ax, [wm_clock_looked]       ; the bar's modules' next look (user/wm/bar.inc, wm_idle)
        add ax, WM_CLOCK_LOOK
        sub ax, [wm_now]
        call .sooner
        cmp byte [vt_cursor_live], 0
        je .flush
        mov ax, [vt_blink_at]           ; the cursor's next blink
        add ax, VT_BLINK_TICKS
        sub ax, [wm_now]
        call .sooner
.flush: call term_flush_wait            ; a streaming terminal's flush
        call .sooner
.kills: call win_kill_wait              ; a window asked to close
        call .sooner
        PROF_SOONER                     ; (the measuring server: its next key to type)
        mov ax, WM_MSEC_PER_JIFFY
        mul dx
        mov dx, ax                      ; DX = the timeout, in milliseconds
        mov bx, wm_pollfds
        mov cx, WM_POLL_TERMS + VT_MAX
        mov ax, SYS_poll
        int SYSCALL_VECTOR
        popa
        ret
.entry:                                 ; the table's next entry: descriptor AX, to read
        mov [di + pollfd_t.fd], ax
        cwd
        mov [di + pollfd_t.fd + 2], dx
        mov word [di + pollfd_t.events], POLLIN
        add di, pollfd_t_size
        ret
.sooner:                                ; DX = the smaller of DX and AX, AX taken as 0 when the time has passed
        test ax, ax
        jns .due
        xor ax, ax
.due:   cmp ax, dx
        jae .later
        mov dx, ax
.later: ret

; wm_jiffies: the jiffies since the kernel started (times: its low word is enough for every interval timed here),
; into wm_now.
;   in:  nothing
;   out: nothing
wm_jiffies:
        push ax
        push bx
        push dx
        mov ax, SYS_times
        xor bx, bx
        int SYSCALL_VECTOR
        mov [wm_now], ax
        pop dx
        pop bx
        pop ax
        ret

; wm_sleep: wait a number of jiffies (an animation's frames), drawing nothing meanwhile.
;   in:  AX = the jiffies
;   out: nothing
wm_sleep:
        push ax
        push bx
        push cx
        push dx
        mov dx, ax
        call wm_jiffies
        add dx, [wm_now]                ; DX = the jiffy to wake at
.wait:  mov bx, wm_tick
        xor cx, cx
        call nanosleep
        call wm_jiffies
        mov ax, [wm_now]
        sub ax, dx
        js .wait
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; wm_fb_events: /dev/fb0's events waiting (the poll found some), each acted on: the screen given, the screen wanted
; back, a key.
;   in:  nothing
;   out: nothing
wm_fb_events:
        pusha
        mov bx, [wm_fb]
        mov cx, wm_events
        mov dx, WM_EVENTS_MAX * fb_event_t_size
        call read                       ; AX = the bytes
        jc .done
        mov si, wm_events
        mov di, si
        add di, ax
.next:  cmp si, di
        jae .done
        mov al, [si + fb_event_t.type]
        cmp al, FB_EV_ACQUIRE
        jne .not_acquire
        call wm_acquire
        jmp .skip
.not_acquire:
        cmp al, FB_EV_RELEASE
        jne .not_release
        call wm_release
        jmp .skip
.not_release:
        cmp al, FB_EV_KEY
        jne .skip
        cmp byte [wm_on], 0
        je .skip
        mov ax, [si + fb_event_t.a]
        mov bl, [si + fb_event_t.mods]
        PROF_KEY_ARRIVED
        call wm_key
.skip:  add si, fb_event_t_size
        jmp .next
.done:  popa
        ret

; wm_acquire: FB_EV_ACQUIRE: the screen is the server's: lay out the workspace shown and draw all of it.
;   in:  nothing
;   out: nothing
wm_acquire:
        push ax
        call gfx_rest                   ; (the VGA as the kernel left it, and the driver's cache with it)
        call vt_freeze
        mov byte [wm_on], 1
        mov al, 1
        call ptr_screen                 ; (a pointer from now on, when there is a mouse)
        call theme_load                 ; the server's colours (the kernel loads its own with the console)
        call anim_measure               ; (the first time: how fast this machine's video memory is: user/wm/anim.inc)
        call wm_bar_stale               ; and nothing of its bar is on the screen
        call wm_paint_forget            ; nothing of the server's is on the screen
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
        pop ax
        ret

; wm_release: FB_EV_RELEASE: the console is wanted: every terminal off the screen and the cursor gone, nothing drawn
; from here on, and the kernel told (FBIORELEASED), which then draws the console.
;   in:  nothing
;   out: nothing
wm_release:
        pusha
        call vt_freeze
        mov byte [wm_on], 0
        xor al, al
        call ptr_screen                 ; (no pointer while the console has the screen)
        call wm_relayout                ; (with wm_on 0: every terminal off the screen)
        call vt_thaw
        call gfx_rest
        mov bx, [wm_fb]
        mov cx, FBIORELEASED
        xor dx, dx
        call ioctl
        popa
        ret

; wm_messages_read: /dev/win's messages waiting (kernel/fs/win.inc), each acted on.
;   in:  nothing
;   out: nothing
wm_messages_read:
        pusha
        mov bx, [wm_win_fd]
        mov cx, wm_messages
        mov dx, WM_MESSAGES_SIZE
        call read                       ; AX = the bytes of whole messages (0: none)
        jc .done
        test ax, ax
        jz .done
        mov si, wm_messages
        mov di, si
        add di, ax
.next:  cmp si, di
        jae .done
        mov al, [si + win_msg_t.type]
        cmp al, WIN_MSG_CREATE
        jne .not_create
        call win_create
        jmp .skip
.not_create:
        cmp al, WIN_MSG_DRAW
        jne .not_draw
        call win_draw
        jmp .skip
.not_draw:
        cmp al, WIN_MSG_DESTROY
        jne .not_destroy
        mov ax, [si + win_msg_t.id]
        call win_destroyed
        jmp .skip
.not_destroy:
        cmp al, WIN_MSG_CONFIG
        jne .not_config
        call wm_config_message
        jmp .skip
.not_config:
        cmp al, WIN_MSG_WORKSPACE
        jne .not_workspace
        mov dx, [si + win_msg_t.id]
        mov cl, [si + win_msg_t.flags]
        call wm_tty_workspace
        jmp .skip
.not_workspace:
        cmp al, WIN_MSG_SPAWN
        jne .skip
        call wm_spawn_message
.skip:  mov ax, [si + win_msg_t.size]
        test ax, ax
        jz .done                        ; (never: a guard against a loop)
        add si, ax
        jmp .next
.done:  popa
        ret

; wm_config_message: WIN_MSG_CONFIG ("wm FILE" while the server runs): read that file; one that cannot be read is
; said so, and changes nothing.
;   in:  SI = the message (its path after the header)
;   out: nothing
wm_config_message:
        pusha
        add si, win_msg_t_size
        PROF_MESSAGE .done              ; (the measuring server's commands: user/wm/prof.inc)
        call wm_paint_forget            ; (borders, gaps and colours may all change: every window is drawn again)
        call wm_config_load
        jnc .done
        neg ax
        mov di, wm_name
        call complain
.done:  popa
        ret

%include "lib/palette.inc"              ; perdiaOS's 16 colours, shared with the kernel
%include "lib/time.inc"                 ; the date, for the bar
%include "lib/tz.inc"                   ; and the zone it is in
%include "user/wm/vga.inc"
%include "user/wm/theme.inc"
%include "user/wm/draw.inc"
%include "user/wm/region.inc"
%include "user/wm/shapes.inc"
%include "user/wm/wallpaper.inc"
%include "user/wm/vt.inc"
%include "user/wm/vt_draw.inc"
%include "user/wm/ansi.inc"
%include "user/wm/term.inc"
%include "user/wm/term_procs.inc"
%include "user/wm/wm.inc"
%include "user/wm/layout.inc"
%include "user/wm/paint.inc"
%include "user/wm/occlude.inc"
%include "user/wm/saveunder.inc"
%include "user/wm/shadow.inc"
%include "user/wm/float.inc"
%include "user/wm/float_keys.inc"
%include "user/wm/anim.inc"
%include "user/wm/cursor.inc"
%include "user/wm/pointer.inc"
%include "user/wm/term_mouse.inc"
%include "user/wm/bar.inc"
%include "user/wm/decor.inc"
%include "user/wm/modules.inc"
%include "user/wm/modules_dev.inc"
%include "user/wm/config.inc"
%include "user/wm/config_read.inc"
%include "user/wm/rules.inc"
%include "user/wm/spawn.inc"
%include "user/wm/window.inc"
%include "user/wm/request.inc"
%include "user/wm/desk.inc"
%include "user/wm/desk_list.inc"
%include "user/wm/desk_look.inc"
%include "user/wm/desk_req.inc"
%include "user/libc/libc_shared.inc"
