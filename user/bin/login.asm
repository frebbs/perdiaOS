; user/bin/login.asm: /bin/login, the login screen: the user's password and the session to start, then that session.
;
; Job: the graphical login of a display manager (X's xdm, LightDM), sized for perdiaOS (decided 2026-12-10, PLAN.md,
; "a login screen"). THE KERNEL STARTS IT (kernel/fs/fb.inc, fb_start_server) the first time screen 7 is asked for
; (Alt+F7, Ctrl+Alt+F7, chvt 7) while no one owns /dev/fb0, on tty1 (its messages go to the console), as "login" or
; "login FILE" when "wm FILE" named a configuration first. It:
;   1. reads /etc/passwd (user/login/passwd.inc): the user (one, for now), the password's hash, the session offered;
;   2. opens /dev/fb0 (the screen, the keys) and /dev/mouse (when there is one), and shows screen 7 (ioctl
;      VT_ACTIVATE 7); the kernel then sends FB_EV_ACQUIRE and the screen is drawn (user/login/screen.inc);
;   3. waits in poll for keys and the mouse. Tab moves the focus (the password, the session, "Log in", "Console");
;      Up and Down (Left and Right on the session) choose the session; Enter logs in ("Console": shows the console);
;      Escape clears the password; a click on a part focuses or presses it;
;   4. on "Log in": the password is checked against the hash (an empty field in /etc/passwd takes any, so a user
;      with no password logs in with Enter or a click). A wrong one is said on the screen and the field emptied; on
;      a right one the process BECOMES the session (nothing is written on the console, whose prompt waits there): execve("/bin/wm", "wm -s SESSION [FILE]"). It keeps /dev/fb0 open across the
;      execve, so the screen stays 7 and the console is never drawn between the two: /bin/wm's own open of
;      /dev/fb0 is then the same process's second, and the kernel tells it to draw (FB_EV_ACQUIRE, kernel/fs/fb.inc,
;      fb_open). /dev/mouse is opened close-on-exec, for /bin/wm to open in its turn. The pid stays the one the
;      kernel started, its child (ps shows "wm").
; LOG OFF is the session's: /bin/wm's "exit" dispatcher ends it with status 0, and the kernel, collecting the server
; it started, starts this program again (fb_step), which shows the login screen. Any other end (a kill, a failure)
; leaves the console, so a broken session cannot start itself over and over. This program never ends with status 0.
; The console's "wm" (the shell's built-in: ioctl VT_WMSTART) starts /bin/wm with no login screen, as startx does:
; the console is logged in already.

EXIT_FAILURE        equ 1
STDIN_FILENO        equ 0
SCREEN_LOGIN        equ 7               ; /dev/fb0's owner's screen
SCREEN_CONSOLE      equ 1
LG_POLL_FB          equ 0               ; the poll's table: /dev/fb0,
LG_POLL_MOUSE       equ 1               ;   /dev/mouse (a negative descriptor without one: passed by)
LG_POLLS            equ 2
LG_NO_TIMEOUT       equ -1
LG_EVENTS_MAX       equ 16              ; /dev/fb0's events read at once (its queue's size)
LG_MOUSE_PACKET     equ 4               ; /dev/mouse's packets (kernel/fs/mouse.inc): the buttons, dx, dy (up), wheel
LG_MOUSE_LEFT       equ 0x01
LG_KEY_ESC          equ 0x01            ; the keyboard driver's key codes (kernel/drivers/kbd.inc, KBD_KEY_*)
LG_KEY_BACKSPACE    equ 0x0E
LG_KEY_TAB          equ 0x0F
LG_KEY_ENTER        equ 0x1C
LG_KEY_SPACE        equ 0x39
LG_KEY_UP           equ 0x48
LG_KEY_LEFT         equ 0x4B
LG_KEY_RIGHT        equ 0x4D
LG_KEY_DOWN         equ 0x50
LG_MOD_SHIFT        equ 0x01            ; KBD_MOD_SHIFT
LG_POINTER_Y        equ 420             ; the pointer starts below the card, in the screen's middle
LG_FIRST_PRINTABLE  equ ' '
LG_LAST_PRINTABLE   equ '~'

%define PROGRAM_STACK 2048
%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, execve, poll, time, puts, complain, str_len, \
                    str_equal_nocase, char_upper
        cpu 286
%include "user/login/passwd.inc"         ; /etc/passwd and the hash (shared by login and passwd)

        section .rodata
lg_program          db "login", 0
lg_path_fb          db "/dev/fb0", 0
lg_path_mouse       db "/dev/mouse", 0
lg_path_wm          db "/bin/wm", 0
lg_wm_arg0          db "wm", 0
lg_wm_option        db "-s", 0
lg_said_nouser      db "login: /etc/passwd names no user", 13, 10, 0
lg_msg_wrong        db "Wrong password. Try again.", 0
lg_msg_nowm         db "The session could not start.", 0
lg_envp             dw 0

        section .data
lg_argv             dw lg_wm_arg0, lg_wm_option, 0, 0, 0    ; "wm -s SESSION [FILE]"

        section .bss
lg_fb               resw 1              ; /dev/fb0's descriptor
lg_mouse            resw 1              ; /dev/mouse's, or -1
lg_on               resb 1              ; 1 while screen 7 is shown and drawn
lg_buttons          resb 1              ; the mouse's buttons at the last packet
lg_pw_field         resw 1              ; the user's password field in pw_text,
lg_pw_length        resw 1              ;   and its length (0: no password)
lg_pollfds          resb LG_POLLS * pollfd_t_size
lg_events           resb LG_EVENTS_MAX * fb_event_t_size
lg_packet           resb LG_MOUSE_PACKET
lg_session_word     resb PW_NAME_MAX + 1    ; /etc/passwd's session field

        section .text

; main: set up (the file's header, 1-2) and wait for events for ever.
;   in:  CX = argc, SI = argv
;   out: AX = EXIT_FAILURE when /etc/passwd, the screen or the user cannot be had
main:
        cmp cx, 2
        jb .alone
        mov ax, [si + 2]
        mov [lg_argv + 6], ax           ; FILE, passed on to /bin/wm
.alone: call lg_user
        jc .no_user
        mov si, lg_path_fb
        mov bx, si
        mov cx, O_RDWR
        call open
        jc .failed
        mov [lg_fb], ax
        mov bx, ax
        mov cx, FBIOMAP
        xor dx, dx
        call ioctl                      ; AX = the planes' selector
        jc .failed
        mov [lg_planes], ax
        mov bx, lg_path_mouse
        mov cx, O_RDONLY | O_CLOEXEC
        call open
        jnc .mouse
        mov ax, -1                      ; (no mouse: the keys alone)
.mouse: mov [lg_mouse], ax
        mov word [lg_ptr_x], LG_WIDTH / 2
        mov word [lg_ptr_y], LG_POINTER_Y
        mov byte [lg_pressed], LG_PART_NONE
        mov bx, STDIN_FILENO            ; tty1
        mov cx, VT_ACTIVATE
        mov dx, SCREEN_LOGIN
        call ioctl
.loop:  call lg_pass
        jmp .loop
.no_user:
        mov si, pw_path
        test ax, ax
        jnz .failed                     ; (the file could not be read)
        mov si, lg_said_nouser
        call puts
        mov ax, EXIT_FAILURE
        ret
.failed:
        mov di, lg_program
        call complain                   ; "login: /dev/fb0: Device or resource busy"
        mov ax, EXIT_FAILURE
        ret

; lg_user: read /etc/passwd: the user's name and comment, the password's field, the session offered.
;   in:  nothing
;   out: CF clear; or CF set and AX = the errno when the file cannot be read, 0 when it names no user
lg_user:
        pusha
        call pw_load
        jnc .read
        mov bp, sp
        mov [bp + 14], ax               ; (AX in pusha's frame)
        popa
        stc
        ret
.read:  call pw_user                    ; SI = the line
        jc .none
        mov al, PW_FIELD_NAME
        mov di, lg_name
        mov dx, PW_NAME_MAX
        call pw_copy_field
        mov al, [lg_name]
        call char_upper
        mov [lg_initial], al
        mov al, PW_FIELD_COMMENT
        mov di, lg_comment
        mov dx, LG_COMMENT_MAX
        call pw_copy_field
        mov al, PW_FIELD_SESSION
        mov di, lg_session_word
        mov dx, PW_NAME_MAX
        call pw_copy_field
        push si
        mov si, lg_session_word
        mov di, lg_session_desktop
        call str_equal_nocase
        pop si
        jc .tiling
        mov byte [lg_session], LG_SESSION_DESKTOP
.tiling:
        mov al, PW_FIELD_PASSWORD
        call pw_field
        mov [lg_pw_field], si
        mov [lg_pw_length], cx
        popa
        clc
        ret
.none:  popa
        xor ax, ax
        stc
        ret

; lg_pass: one pass of the loop: wait in poll for /dev/fb0 and the mouse, act on what came, show the pointer again.
;   in:  nothing
;   out: nothing
lg_pass:
        pusha
        mov di, lg_pollfds
        mov ax, [lg_fb]
        call .entry
        mov ax, [lg_mouse]
        call .entry
        mov bx, lg_pollfds
        mov cx, LG_POLLS
        mov dx, LG_NO_TIMEOUT
        call poll
        jc .done
        test word [lg_pollfds + LG_POLL_FB * pollfd_t_size + pollfd_t.revents], POLLIN
        jz .mouse
        call lg_fb_events
.mouse: test word [lg_pollfds + LG_POLL_MOUSE * pollfd_t_size + pollfd_t.revents], POLLIN
        jz .done
        call lg_mouse_read
.done:  cmp byte [lg_on], 0
        je .out
        cmp word [lg_mouse], 0
        jl .out
        call lg_ptr_show
.out:   popa
        ret
.entry:                                 ; the table's next entry: descriptor AX, to read
        mov [di + pollfd_t.fd], ax
        cwd
        mov [di + pollfd_t.fd + 2], dx
        mov word [di + pollfd_t.events], POLLIN
        mov word [di + pollfd_t.revents], 0
        add di, pollfd_t_size
        ret

; lg_fb_events: /dev/fb0's events waiting, each acted on: the screen given, the screen wanted back, a key.
;   in:  nothing
;   out: nothing
lg_fb_events:
        pusha
        mov bx, [lg_fb]
        mov cx, lg_events
        mov dx, LG_EVENTS_MAX * fb_event_t_size
        call read                       ; AX = the bytes
        jc .done
        mov si, lg_events
        mov di, si
        add di, ax
.next:  cmp si, di
        jae .done
        mov al, [si + fb_event_t.type]
        cmp al, FB_EV_ACQUIRE
        jne .not_acquire
        mov byte [lg_on], 1
        mov byte [lg_ptr_shown], 0      ; (nothing of it is on the screen)
        call lg_vga_rest
        call lg_draw_all
        jmp .skip
.not_acquire:
        cmp al, FB_EV_RELEASE
        jne .not_release
        mov byte [lg_on], 0             ; the console is wanted: stop drawing, and say so
        mov byte [lg_ptr_shown], 0
        push si
        push di
        mov bx, [lg_fb]
        mov cx, FBIORELEASED
        xor dx, dx
        call ioctl
        pop di
        pop si
        jmp .skip
.not_release:
        cmp al, FB_EV_KEY
        jne .skip
        cmp byte [lg_on], 0
        je .skip
        mov ax, [si + fb_event_t.a]
        mov bl, [si + fb_event_t.mods]
        call lg_key
.skip:  add si, fb_event_t_size
        jmp .next
.done:  popa
        ret

; lg_key: a key (the file's header, 3).
;   in:  AL = the character, AH = the key code, BL = the modifiers
;   out: nothing
lg_key:
        pusha
        mov cl, [lg_focus]
        cmp ah, LG_KEY_ENTER
        jne .not_enter
        cmp cl, LG_PART_CONSOLE
        je .console
        call lg_login
        jmp .done
.console:
        call lg_console
        jmp .done
.not_enter:
        cmp ah, LG_KEY_ESC
        jne .not_esc
        call lg_clear
        jmp .draw
.not_esc:
        cmp ah, LG_KEY_TAB
        jne .not_tab
        inc cl                          ; the next part,
        test bl, LG_MOD_SHIFT
        jz .wrap
        sub cl, 2                       ;   or the one before
        jns .wrap
        add cl, LG_FOCUS_PARTS
.wrap:  cmp cl, LG_FOCUS_PARTS
        jb .focus
        sub cl, LG_FOCUS_PARTS
.focus: mov [lg_focus], cl
        jmp .draw
.not_tab:
        mov dl, LG_SESSION_TILING
        cmp ah, LG_KEY_UP
        je .session
        mov dl, LG_SESSION_DESKTOP
        cmp ah, LG_KEY_DOWN
        je .session
        cmp cl, LG_PART_SESSION
        jne .not_arrow
        cmp ah, LG_KEY_RIGHT
        je .session
        mov dl, LG_SESSION_TILING
        cmp ah, LG_KEY_LEFT
        je .session
        cmp ah, LG_KEY_SPACE
        jne .done
        mov dl, [lg_session]
        xor dl, 1                       ; Space: the other one
.session:
        mov [lg_session], dl
        jmp .draw
.not_arrow:
        cmp cl, LG_PART_PASSWORD
        je .typing
        cmp ah, LG_KEY_SPACE            ; Space on "Log in" or "Console": pressed
        jne .done
        cmp cl, LG_PART_LOGIN
        jne .console
        call lg_login
        jmp .done
.typing:
        cmp ah, LG_KEY_BACKSPACE
        jne .char
        mov bx, [lg_typed_length]
        test bx, bx
        jz .done
        dec bx
        jmp .length
.char:  cmp al, LG_FIRST_PRINTABLE
        jb .done
        cmp al, LG_LAST_PRINTABLE
        ja .done
        mov bx, [lg_typed_length]
        cmp bx, PW_PASS_MAX
        jae .done
        mov [lg_typed + bx], al
        mov byte [lg_stars + bx], '*'
        inc bx
.length:
        mov [lg_typed_length], bx
        mov byte [lg_typed + bx], 0
        mov byte [lg_stars + bx], 0
        mov word [lg_message], 0
.draw:  call lg_draw_parts
.done:  popa
        ret

; lg_clear: the password typed forgotten, and the message.
;   in:  nothing
;   out: nothing
lg_clear:
        mov word [lg_typed_length], 0
        mov byte [lg_typed], 0
        mov byte [lg_stars], 0
        mov word [lg_message], 0
        ret

; lg_mouse_read: a packet of the mouse: the pointer moved (kept on the screen), a press focuses or holds a part, a
; release over the part held presses it.
;   in:  nothing
;   out: nothing
lg_mouse_read:
        pusha
        mov bx, [lg_mouse]
        mov cx, lg_packet
        mov dx, LG_MOUSE_PACKET
        call read
        jc .done
        cmp ax, LG_MOUSE_PACKET
        jne .done
        cmp byte [lg_on], 0
        je .buttons
        call lg_ptr_hide
        mov al, [lg_packet + 1]
        cbw
        add ax, [lg_ptr_x]
        mov cx, LG_WIDTH - 1
        call .clamp
        mov [lg_ptr_x], ax
        mov al, [lg_packet + 2]
        cbw
        neg ax                          ; (the mouse's dy is up; the screen's y grows down)
        add ax, [lg_ptr_y]
        mov cx, LG_HEIGHT - 1
        call .clamp
        mov [lg_ptr_y], ax
.buttons:
        mov al, [lg_packet]
        and al, LG_MOUSE_LEFT
        mov ah, [lg_buttons]
        mov [lg_buttons], al
        cmp byte [lg_on], 0
        je .done
        cmp al, ah
        je .done
        mov ax, [lg_ptr_x]
        mov bx, [lg_ptr_y]
        test byte [lg_buttons], LG_MOUSE_LEFT
        jz .release
        call lg_hit                     ; AL = the part
        jc .done
        cmp al, LG_PART_TILING
        jb .press
        sub al, LG_PART_TILING          ; a session's button: chosen, and the choice focused
        mov [lg_session], al
        mov al, LG_PART_SESSION
.press: mov [lg_focus], al
        cmp al, LG_PART_LOGIN
        jb .draw
        mov [lg_pressed], al            ; "Log in" or "Console": held until the release
        jmp .draw
.release:
        mov cl, LG_PART_NONE
        xchg cl, [lg_pressed]
        cmp cl, LG_PART_NONE
        je .done
        call lg_hit
        jc .draw
        cmp al, cl
        jne .draw
        call lg_draw_parts
        cmp al, LG_PART_CONSOLE
        je .console
        call lg_login
        jmp .done
.console:
        call lg_console
        jmp .done
.draw:  call lg_draw_parts
.done:  popa
        ret
.clamp:                                 ; AX kept within 0 and CX
        test ax, ax
        jns .low
        xor ax, ax
.low:   cmp ax, cx
        jle .high
        mov ax, cx
.high:  ret

; lg_login: "Log in": check the password; a right one starts the session (the file's header, 4), a wrong one is said.
;   in:  nothing
;   out: nothing (only when the session did not start)
lg_login:
        pusha
        mov si, [lg_pw_field]
        mov cx, [lg_pw_length]
        mov di, lg_typed
        call pw_check
        jc .wrong
        mov bl, [lg_session]
        xor bh, bh
        shl bx, 1
        mov si, [lg_sessions + bx]
        mov [lg_argv + 4], si           ; "wm -s SESSION"
        mov bx, lg_path_wm
        mov cx, lg_argv
        mov dx, lg_envp
        call execve                     ; (returns only when it failed)
        neg ax
        mov si, lg_path_wm
        mov di, lg_program
        call complain
        mov word [lg_message], lg_msg_nowm
        jmp .draw
.wrong: call lg_clear
        mov word [lg_message], lg_msg_wrong
        mov byte [lg_focus], LG_PART_PASSWORD
.draw:  call lg_draw_parts
        popa
        ret

; lg_console: "Console": the password forgotten, and the console shown (ioctl VT_ACTIVATE 1: the kernel asks for the
; screen back with FB_EV_RELEASE). Alt+F7 shows this screen again.
;   in:  nothing
;   out: nothing
lg_console:
        pusha
        call lg_clear
        mov byte [lg_focus], LG_PART_PASSWORD
        call lg_draw_parts
        mov bx, STDIN_FILENO
        mov cx, VT_ACTIVATE
        mov dx, SCREEN_CONSOLE
        call ioctl
        popa
        ret

%include "user/login/draw.inc"
%include "user/login/screen.inc"
%include "user/libc/libc_shared.inc"
