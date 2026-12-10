; user/wm/spawn.inc: the spawn request: a program asks the window server to start a command in a window of its own.
;
; Job: what the launcher needs to be a launcher (docs/APPLICATIONS.md, "The launcher"): it chooses an application
; and the application opens AS ITS OWN WINDOW, tiled or floating as its manifest says, while the launcher's
; floating window goes. Until this request the launcher became the application (execve) in the launcher's window.
; The launcher makes ioctl(0, VT_WMSPAWN, command) on its terminal; the kernel passes the text on as a WIN_MSG_SPAWN
; message with the caller's terminal (kernel/fs/fb.inc), and the launcher ends.
;
; THE COMMAND is what an "exec" bind's argument is (lib/conf_wm_rules.inc reads both): a rule in brackets or none,
; then the program and its arguments: "date", "[float; size 320 240] calc", "[workspace 3] clock".
;
; WHEN. Decided when memory came in 64 KB slots and a machine of 1 MB had one left when the launcher ran beside a
; shell: the application could not start while the launcher lived (memory is given by size since 2026-12-10, and
; the order still keeps the two from holding memory together). So when the caller is the first process of a window opened
; for a command (the launcher's window), the command WAITS until that window has closed (wm_spawn_closed, called by
; wm_close), which is at once: the launcher ends after asking. From any other caller (a launcher typed in a
; shell) it starts at once.
;
; THE WINDOW is a terminal window like an "exec" bind's (wm_exec_window): a graphical program takes it over when
; it opens its own window (user/wm/window.inc). Its command's text is kept for as long as the window lives
; (spawn_texts: a slot a terminal). It KEEPS its last picture when the program ends, whatever the program
; (TERM_KEEP: "[press a key to close]"), so that the output of "date" can be read, as it could when the launcher
; became the program.

SPAWN_TEXT_MAX      equ 96              ; a request's text, its zero included (the kernel's FB_PATH_MAX)
SPAWN_SLOT_SHIFT    equ 6               ; a window's command: 64 bytes (a manifest's exec is at most 63 characters)
SPAWN_SLOT_SIZE     equ 1 << SPAWN_SLOT_SHIFT

        section .data
spawn_after         db WM_NONE          ; the window whose closing the command waits for

        section .bss
spawn_text          resb SPAWN_TEXT_MAX ; the request waiting, as it came
spawn_texts         resb VT_MAX * SPAWN_SLOT_SIZE   ; each terminal's command, when its window was opened by a request

        section .text

; wm_spawn_message: a WIN_MSG_SPAWN message: keep the command; start it now, or when the caller's window has closed
; (the file's header, WHEN).
;   in:  SI = the message (its text after the header; its flags: the caller's terminal's unit, n of ttyn less one)
;   out: nothing
wm_spawn_message:
        pusha
        mov cl, [si + win_msg_t.flags]
        inc cl                          ; CL = n of ttyn
        add si, win_msg_t_size
        mov di, spawn_text
        push cx
        mov cx, SPAWN_TEXT_MAX - 1
        call str_copy
        pop cx
        xor al, al
.find:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        cmp [si + wm_win_t.number], cl
        jne .next
        mov bx, [si + wm_win_t.vt]
        cmp word [bx + vt_t.command], 0
        je .now                         ; a shell's window: it stays, and the command starts beside it
        mov [spawn_after], al
        jmp .done
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .find
.now:   call wm_spawn_run
.done:  popa
        ret

; wm_spawn_closed: a window has closed: when a command waited for that, it starts.
;   in:  AL = the window that closed
;   out: nothing
wm_spawn_closed:
        cmp al, [spawn_after]
        jne .done
        mov byte [spawn_after], WM_NONE
        call wm_spawn_run
.done:  ret

; wm_spawn_run: start the command kept: its rule read, a window opened for it as for an "exec" bind, its text
; kept with the window's terminal. A rule that cannot be read, or no room for a window, and nothing happens.
;   in:  spawn_text
;   out: nothing
wm_spawn_run:
        pusha
        mov si, spawn_text
        call conf_wm_exec_rule          ; conf_wm_rule = its rule, SI = the command
        jc .done
        mov di, wm_exec_terminal
        call str_equal_nocase
        jc .command
        mov si, wm_exec_terminal + WM_EXEC_TERMINAL_SIZE - 1    ; "terminal": an empty command, a shell
.command:
        mov bp, si                      ; BP = the command
        mov si, conf_wm_rule
        mov di, wm_open
        mov cx, conf_rule_t_size
        rep movsb
        mov dl, [wm_ws]
        xor dh, dh
        call wm_open_place              ; DL, DH = where its rule says
        mov di, bp
        cmp byte [di], 0
        jne .open
        xor di, di
.open:  call wm_exec_window             ; BX = its terminal
        jc .done
        test di, di
        jz .done                        ; a shell: nothing to keep
        mov ax, bx
        sub ax, vt_table
        mov cl, vt_t_size
        div cl                          ; AL = the terminal's number in the table
        xor ah, ah
        shl ax, SPAWN_SLOT_SHIFT
        add ax, spawn_texts
        mov si, bp
        mov di, ax
        mov cx, SPAWN_SLOT_SIZE - 1
        call str_copy
        mov [bx + vt_t.command], di     ; (the request's own text is used again by the next one)
        or byte [bx + vt_t.session], TERM_KEEP
.done:  popa
        ret
