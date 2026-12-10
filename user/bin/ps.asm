; user/bin/ps.asm: /bin/ps: list the processes: their pid, their parent's, their state, their terminal and name.
;
; Job: as UNIX's ps, show what runs. The kernel gives its process table as /dev/procs, one procinfo_t record per
; process (kernel/syscall/calls.inc; kernel/fs/dev.inc); ps reads them all and prints a line for each:
;     PID  PPID STAT TTY  NAME
;       1     0 S    tty1 sh
;       2     1 R    tty1 spin
;       3     0 S    tty2 sh
;       4     1 R    tty1 ps
; STAT is R (running, or ready to run), S (sleeping: waiting for a key, a tick, a child), T (stopped: Ctrl+Z, SIGSTOP)
; or Z (ended, its status not yet collected by its parent). TTY is its controlling terminal: tty1 the console's,
; tty2-tty8 the windows', "?" for none (a process that has left its session: setsid). The
; first record, pid 0, is the idle time's (/bin/btop reads it), not a process: ps leaves it out.

PS_RECORDS_MAX      equ 32              ; more than the kernel's table holds
PS_WIDTH            equ 5               ; the numbers' columns
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, open, close, puts, putchar, put_newline, put_udec32, complain

        section .rodata
ps_name             db "ps", 0
ps_path             db "/dev/procs", 0
ps_header           db "  PID  PPID STAT TTY  NAME", 13, 10, 0
ps_state_gap        db "    tty", 0
ps_no_tty           db "    ?   ", 0

        section .bss
ps_records          resb PS_RECORDS_MAX * procinfo_t_size
ps_line_end         resw 1

        section .text

; main: read /dev/procs whole, then print the header and a line per record.
;   in:  nothing used
;   out: AX = 0, or EXIT_FAILURE when /dev/procs could not be read
main:
        mov bx, ps_path
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
        mov bx, ax
        mov cx, ps_records
        mov dx, PS_RECORDS_MAX * procinfo_t_size
.read:  call read
        jc .failed
        add cx, ax
        sub dx, ax
        test ax, ax
        jz .close
        test dx, dx
        jnz .read
.close: mov [ps_line_end], cx
        call close
        mov si, ps_header
        call puts
        mov bx, ps_records
.line:  cmp bx, [ps_line_end]
        jae .done
        cmp word [bx + procinfo_t.pid], PROC_IDLE_PID
        je .idle                        ; (the idle record: not a process)
        call ps_print
.idle:  add bx, procinfo_t_size
        jmp .line
.done:  xor ax, ax
        ret
.failed:
        mov si, ps_path
        mov di, ps_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; ps_print: one process's line: "    2     1 R    tty1 spin".
;   in:  BX = its record
;   out: nothing
ps_print:
        push ax
        push cx
        push dx
        push si
        mov cx, PS_WIDTH
        xor dx, dx
        mov ax, [bx + procinfo_t.pid]
        call put_udec32
        mov al, ' '
        call putchar
        mov ax, [bx + procinfo_t.ppid]
        call put_udec32
        mov al, ' '
        call putchar
        mov al, [bx + procinfo_t.state]
        call putchar
        mov al, [bx + procinfo_t.tty]
        test al, al
        jnz .tty
        mov si, ps_no_tty               ; no controlling terminal (setsid): "?"
        call puts
        jmp .name
.tty:   mov si, ps_state_gap
        call puts
        add al, '0'
        call putchar
.name:  mov al, ' '
        call putchar
        lea si, [bx + procinfo_t.name]
        call puts
        call put_newline
        pop si
        pop dx
        pop cx
        pop ax
        ret

%include "user/libc/libc_shared.inc"
