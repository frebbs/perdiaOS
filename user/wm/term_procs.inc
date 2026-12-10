; user/wm/term_procs.inc: the terminal windows' processes: their ends, their holds, and the names in their titles.
;
; Job: the second half of the terminal windows' sessions (user/wm/term.inc opens them, reads and writes them). The
; server watches its children through /dev/procs (kernel/syscall/calls.inc's procinfo_t: every process, zombies
; included), which its loop reads when the processes have changed or a second has passed (user/bin/wm.asm, wm_pass):
;   THE END: term_reap looks at /dev/procs for the server's children that have ended (zombies): it collects each
;     (wait4) and closes its window, as a terminal's window closes with its shell, unless the window was opened for
;     a command and the process ended as ANOTHER program (a launcher typed in a shell became, by execve, the
;     application chosen), or was opened by a spawn request (user/wm/spawn.inc): it HOLDS, says "[press a key to
;     close]" and closes at the next key (term_key). Closing a window (term_close: Alt+Q, or the end) closes its
;     master: the terminal hangs up (SIGHUP and SIGCONT to its processes, which lose it) and its unit is free again.
;   THE MOUSE: term_title also lets each terminal's mouse modes go when the group that set them has left the
;     foreground (tm_check, user/wm/term_mouse.inc).
;   THE TITLE: term_title names the program in the foreground of the focused terminal (its foreground group,
;     TIOCGPGRP on the master; that group's leader in /dev/procs, or another member of it) for the bar.

TERM_PROCS_MAX      equ 24              ; /dev/procs records read (the kernel has 16 processes, and the idle record)

        section .rodata
term_procs_path     db "/dev/procs", 0

        section .bss
term_procs          resb TERM_PROCS_MAX * procinfo_t_size
term_procs_end:
term_procs_used     resw 1              ; the bytes of term_procs read last

        section .text

; term_procs_read: read /dev/procs into term_procs (every process, zombies included: kernel/syscall/calls.inc's
; procinfo_t).
;   in:  nothing
;   out: CF clear (term_procs_used = the bytes); or CF set when it cannot be read
term_procs_read:
        push ax
        push bx
        push cx
        push dx
        mov word [term_procs_used], 0
        mov bx, term_procs_path
        mov cx, O_RDONLY
        call open
        jc .done
        mov bx, ax
        mov cx, term_procs
        mov dx, term_procs_end - term_procs
        call read
        jc .close
        mov [term_procs_used], ax
.close: pushf
        call close
        popf
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; term_reap: collect the server's children that have ended and close (or hold) their windows (the file's header).
;   in:  nothing (term_procs, read just before)
;   out: nothing
term_reap:
        pusha
        mov si, term_procs
        mov di, si
        add di, [term_procs_used]       ; DI = the records' end
.next:  cmp si, di
        jae .done
        cmp byte [si + procinfo_t.state], 'Z'
        jne .skip
        mov ax, [si + procinfo_t.ppid]
        cmp ax, [wm_pid]
        jne .skip
        mov ax, [si + procinfo_t.pid]
        push si
        mov bx, ax
        mov cx, term_status
        mov dx, WNOHANG
        xor si, si
        call wait4                      ; collected
        pop si
        mov bx, vt_table
.find:  test byte [bx + vt_t.flags], VT_USED
        jz .other
        cmp [bx + vt_t.pid], ax
        je .found
.other: add bx, vt_t_size
        cmp bx, vt_table_end
        jb .find
        jmp .skip                       ; its window has gone already
.found: mov word [bx + vt_t.pid], 0
        call term_hold_check            ; CF set: the window holds
        jc .skip
        call wm_close_terminal
.skip:  add si, procinfo_t_size
        jmp .next
.done:  popa
        ret

; term_hold_check: a window's first process has ended: should the window hold? It does when the window was opened
; for a command and the process ended as another program (its name is not the command's first word's last name);
; the terminal then says so, and the bar names that program when the window has the focus.
;   in:  BX = the terminal, SI = the process's procinfo_t
;   out: CF set when it holds (TERM_HOLD set); CF clear when the window is to close
term_hold_check:
        pusha
        mov bp, si                      ; BP = the process's record (SS = DS in a program)
        mov si, [bx + vt_t.command]
        test si, si
        jz .close
        test byte [bx + vt_t.session], TERM_KEEP
        jnz .hold                       ; (opened by a spawn request: user/wm/spawn.inc)
        call str_skip_spaces
        mov dx, si                      ; DX = the first word's last name
.scan:  lodsb
        cmp al, '/'
        jne .end
        mov dx, si
.end:   cmp al, ' '
        je .compare
        test al, al
        jnz .scan
.compare:
        mov si, dx
        lea di, [bp + procinfo_t.name]
.same:  mov al, [di]
        test al, al
        jz .name_end
        cmp al, [si]
        jne .hold
        inc si
        inc di
        jmp .same
.name_end:
        mov al, [si]
        cmp al, ' '
        je .close
        test al, al
        jz .close                       ; the same program: no hold
.hold:  call term_read_one                ; what the program wrote before it ended comes first (the poll that
        jc .said_before                 ; found its end may not have seen its last output)
        test ax, ax
        jnz .hold
.said_before:
        or byte [bx + vt_t.session], TERM_HOLD
        and byte [bx + vt_t.session], ~TERM_MODES & 0xFF        ; (no program reads the reports now)
        lea si, [bp + procinfo_t.name]
        call term_set_program           ; the program the window holds the output of
        call vt_select
        mov si, term_hold_text
.text:  lodsb
        test al, al
        jz .said
        call ansi_putc
        jmp .text
.said:  call vt_select
        popa
        stc
        ret
.close: popa
        clc
        ret

; term_title: name the program in the foreground of each terminal window (vt_t.program, for its title in the bar and on
; its title bar): the leader of the terminal's foreground group (TIOCGPGRP on its master), or another process of the group once
; the leader has ended. It is called when /dev/procs has changed (term_procs, read just before).
;   in:  nothing
;   out: nothing
term_title:
        pusha
        xor al, al                      ; AL = each window in turn
.window:
        call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        mov bx, [si + wm_win_t.vt]
        call tm_check                   ; its mouse's modes, when the program that set them has gone
        push ax
        call term_foreground            ; SI = the name of its foreground program
        jc .skip
        call term_set_program
.skip:  pop ax
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .window
        popa
        ret

; term_foreground: the program in the foreground of a terminal: the leader of its foreground group, or another process
; of the group once the leader has ended.
;   in:  BX = the terminal, term_procs (read just before)
;   out: CF clear and SI = the program's name (in term_procs); CF set when it has none yet (the first process has not
;        made a group)
term_foreground:
        push ax
        push bx
        push cx
        push dx
        push di
        mov bx, [bx + vt_t.master]
        mov cx, TIOCGPGRP
        mov dx, term_int
        call ioctl
        jc .none
        mov ax, [term_int]              ; AX = the group
        test ax, ax
        jle .none                       ; (none yet: the first process has not made one)
        mov si, term_procs
        mov di, si
        add di, [term_procs_used]
        xor bx, bx                      ; BX = a member, if the leader is not found
.next:  cmp si, di
        jae .member
        cmp byte [si + procinfo_t.state], 'Z'
        je .skip
        cmp [si + procinfo_t.pgid], ax
        jne .skip
        mov bx, si
        cmp [si + procinfo_t.pid], ax
        je .found
.skip:  add si, procinfo_t_size
        jmp .next
.member:
        mov si, bx
        test si, si
        jz .none
.found: add si, procinfo_t.name
        clc
        jmp .done
.none:  stc
.done:  pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; term_set_program: keep the name of the program in a terminal's foreground, and have its title drawn again when it
; has changed.
;   in:  BX = the terminal, SI = the name (zero-terminated, PROC_NAME_MAX bytes at most with the zero)
;   out: nothing
term_set_program:
        pusha
        lea di, [bx + vt_t.program]
        push si
        push di
.same:  mov al, [si]
        cmp al, [di]
        jne .changed
        inc si
        inc di
        test al, al
        jnz .same
        pop di                          ; as before: nothing to draw
        pop si
        jmp .done
.changed:
        pop di
        pop si
        mov cx, PROC_NAME_MAX - 1
        call str_copy
        xor al, al
.find:  call wm_win                     ; the window of this terminal
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        cmp [si + wm_win_t.vt], bx
        jne .next
        call wm_title_changed
        jmp .done
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .find
.done:  popa
        ret

; term_name_of: the name of the program a window is opened for: the last part of its command's first word ("launch
; /etc/apps" is launch, "/bin/ls" is ls), or "sh" for a shell's window.
;   in:  DI = the command, or 0
;   out: SI = the name, a copy (PROC_NAME_MAX bytes at most, zero-terminated) in term_name
term_name_of:
        push ax
        push bx
        push cx
        push di
        mov si, term_sh_arg
        test di, di
        jz .copy_sh
        mov si, di                      ; the first word's last part, after any "/"
        mov bx, di
.scan:  mov al, [bx]
        test al, al
        jz .copy
        cmp al, ' '
        je .copy
        inc bx
        cmp al, '/'
        jne .scan
        mov si, bx
        jmp .scan
.copy:  mov cx, bx
        sub cx, si                      ; the name's length
        cmp cx, PROC_NAME_MAX - 1
        jbe .len
        mov cx, PROC_NAME_MAX - 1
.len:   mov di, term_name
        rep movsb
        mov byte [di], 0
        jmp .done
.copy_sh:
        mov di, term_name
        mov cx, 3
        rep movsb                       ; "sh" and its zero
.done:  mov si, term_name
        pop di
        pop cx
        pop bx
        pop ax
        ret
