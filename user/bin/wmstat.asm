; user/bin/wmstat.asm: /bin/wmstat: ask the measuring window server for its numbers, and the CPU's share of each process.
;
; Job: the machine's side of docs/SPEED.md's measurements, which tools/ps2_check.py --speed runs over the serial
; link. It is on the measuring floppy only (build/perdia_prof.img), with the measuring /bin/wm (user/wm/prof.inc):
;   wmstat              the server's counters, as a table: for each kind of work (user/wm/prof.inc, SPANS) how many
;                       times it was done, its total, mean and longest time in milliseconds, and the bytes of video
;                       memory written and read meanwhile; then the totals (cells drawn, rows scrolled, keys lost)
;   wmstat -w KIND N    the same, once the server has done N of that kind of work ("wmstat -w open 1": when the
;                       window opened has been drawn), asked again each half second, for at most WMSTAT_WANT_TIME
;                       seconds (then the table as it is, and the status 1). So the host waits for a workload with
;                       one program loaded from the disk, not one for each look
;   wmstat -r           every counter back to 0
;   wmstat -k A M ...   keys for the server to type, one at a time (A = key code * 256 + character, M = the
;                       modifiers: 1 Shift, 2 Ctrl, 4 Alt; in decimal)
;   wmstat -e COMMAND   a window opened for a command, as an "exec" bind does ("wmstat -e [float] calc")
;   wmstat -c SECONDS   no server needed: the CPU's use over that many seconds, from /dev/procs's ticks (docs/
;                       PROCESSES.md): a line for each process that ran, and the idle time's, with its share
; The commands go to the server as the text of a configuration request ("@stat /tmp/wmprof": ioctl VT_WMCONFIG on
; the terminal, which works from the console's tty1, where the serial link types); the counters come back in a file
; of /tmp that the server writes. Started with the normal server (not the measuring one), the request is taken for a
; configuration file it cannot read, and wmstat says that no answer came.

EXIT_FAILURE        equ 1
WMSTAT_WAITS        equ 50              ; tenths of a second to wait for the server's file
WMSTAT_WANT_TIME    equ 120             ; seconds -w waits for its count, at most
WMSTAT_WANT_LOOKS   equ WMSTAT_WANT_TIME * 2    ; (a look each half second)
WMSTAT_TEXT_MAX     equ 96              ; a request's text, its zero included (the kernel's FB_PATH_MAX)
WMSTAT_RECORDS_MAX  equ 32              ; /dev/procs's records read (more than the kernel's table holds)
WMSTAT_NAME_WIDTH   equ 16
WMSTAT_FIELD        equ 9               ; the table's number columns
WMSTAT_SHARE_SCALE  equ 1000            ; shares in tenths of a percent
HZ                  equ 100             ; the jiffies a second (kernel/drivers/pit.inc)

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, write, close, ioctl, nanosleep, puts, putchar, put_newline, put_udec32, complain, \
                    str_len, str_copy, str_parse_uint, math_div32, math_mul32, clock_gettime
%include "user/wm/prof.inc"             ; the file's layout (its macros are empty here)

        section .rodata
wmstat_name         db "wmstat", 0
wmstat_usage        db "usage: wmstat [-w KIND N | -r | -k A M ... | -e COMMAND | -c SECONDS]", 13, 10, 0
wmstat_bad_kind     db "wmstat: no such kind of work (key bind pointer flush open gopen move close anim bar wall gdraw pass)", 13, 10, 0
wmstat_path         db "/tmp/wmprof", 0
wmstat_req_stat     db "@stat /tmp/wmprof", 0
wmstat_req_reset    db "@reset", 0
wmstat_req_key      db "@key", 0
wmstat_req_exec     db "@exec", 0
wmstat_no_answer    db "wmstat: no answer from the window server (the measuring one is on build/perdia_prof.img)", 13, 10, 0
wmstat_too_long     db "wmstat: the request is longer than 95 characters", 13, 10, 0
wmstat_head         db "kind     count total ms  mean ms   max ms   vid writes  vid reads", 13, 10, 0
wmstat_cells        db "cells ", 0
wmstat_rows         db ", rows scrolled ", 0
wmstat_lost         db ", keys lost ", 0
wmstat_writes       db ", video bytes written ", 0
wmstat_reads        db ", read ", 0
wmstat_cpu_head     db "  PID NAME                TICKS  SHARE", 13, 10, 0
wmstat_idle         db "(idle)", 0
wmstat_procs_path   db "/dev/procs", 0
wmstat_tenth        dd 0, 100000000     ; a timespec: a tenth of a second
wmstat_half         dd 0, 500000000     ; and half of one
; The kinds' names, in the order of user/wm/prof.inc's PROF_* numbers: 8 characters each.
wmstat_kinds        db "key     bind    pointer flush   open    gopen   move    close   "
                    db "anim    bar     wall    gdraw   pass    "
WMSTAT_KIND_WIDTH   equ 8

        section .bss
wmstat_text         resb WMSTAT_TEXT_MAX
wmstat_file         resb PROF_FILE_SIZE + 2
wmstat_before       resb WMSTAT_RECORDS_MAX * procinfo_t_size
wmstat_after        resb WMSTAT_RECORDS_MAX * procinfo_t_size
wmstat_before_end   resw 1
wmstat_after_end    resw 1
wmstat_total        resd 1              ; -c: all the ticks between the two looks
wmstat_sleep        resb timespec_t_size
wmstat_want         resw 1              ; -w: the kind's record in wmstat_file,
wmstat_want_count   resw 1              ;   and the count wanted (0: none)
wmstat_looks        resw 1

        section .text

; main: the option (the file's header).
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        mov word [wmstat_want_count], 0
        cmp cx, 2
        jb wmstat_stat
        mov bx, [si + 2]                ; argv[1]
        add si, 4                       ; SI = the arguments after it
        cmp byte [bx], '-'
        jne .usage
        cmp byte [bx + 2], 0
        jne .usage
        mov al, [bx + 1]
        cmp al, 'w'
        je .want
        cmp al, 'r'
        jne .not_reset
        mov si, wmstat_req_reset
        jmp wmstat_send
.not_reset:
        mov di, wmstat_req_key
        cmp al, 'k'
        je wmstat_join
        mov di, wmstat_req_exec
        cmp al, 'e'
        je wmstat_join
        cmp al, 'c'
        jne .usage
        mov si, [si]
        test si, si
        jz .usage
        call str_parse_uint
        jc .usage
        jmp wmstat_cpu
.want:  call wmstat_kind                 ; -w KIND N
        jc .bad_kind
        mov si, [si + 2]
        test si, si
        jz .usage
        call str_parse_uint
        jc .usage
        mov [wmstat_want_count], ax
        jmp wmstat_stat
.bad_kind:
        mov si, wmstat_bad_kind
        call puts
        mov ax, EXIT_FAILURE
        ret
.usage: mov si, wmstat_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; wmstat_kind: a kind of work named on the command line (wmstat_kinds' names).
;   in:  SI = the arguments (its name the first)
;   out: CF clear and wmstat_want = its record's offset in wmstat_file; or CF set when there is no such kind
wmstat_kind:
        push si
        mov si, [si]
        test si, si
        jz .none
        mov dx, wmstat_kinds            ; DX = each name
        mov bx, wmstat_file + 8         ; BX = its record
.kind:  push si
        mov di, dx
        mov cx, WMSTAT_KIND_WIDTH
.char:  lodsb
        test al, al
        jz .end
        cmp al, [di]
        jne .other
        inc di
        loop .char
        lodsb                           ; (a name as long as the field: the argument must end there too)
        test al, al
        jnz .other
        jmp .found
.end:   cmp byte [di], ' '              ; the argument ended: so must the name
        je .found
.other: pop si
        add dx, WMSTAT_KIND_WIDTH
        add bx, prof_rec_t_size
        cmp dx, wmstat_kinds + PROF_KINDS * WMSTAT_KIND_WIDTH
        jb .kind
.none:  pop si
        stc
        ret
.found: pop si
        mov [wmstat_want], bx
        pop si
        clc
        ret

; wmstat_join: a request made of a word and the arguments after it, separated by spaces, sent.
;   in:  DI = the word ("@key"), SI = the arguments (a list of string offsets ending with 0)
;   out: AX = 0, or EXIT_FAILURE
wmstat_join:
        mov bx, si
        mov si, di
        mov di, wmstat_text
        mov cx, WMSTAT_TEXT_MAX - 1
        call str_copy
        add di, cx
        mov dx, WMSTAT_TEXT_MAX - 1
        sub dx, cx                      ; DX = the room left
.next:  mov si, [bx]
        test si, si
        jz .whole
        call str_len
        inc cx                          ; (and its space)
        cmp cx, dx
        ja .long
        sub dx, cx
        mov byte [di], ' '
        inc di
        dec cx
        call str_copy
        add di, cx
        add bx, 2
        jmp .next
.whole: mov si, wmstat_text
        jmp wmstat_send
.long:  mov si, wmstat_too_long
        call puts
        mov ax, EXIT_FAILURE
        ret

; wmstat_send: a request to the window server.
;   in:  SI = its text
;   out: AX = 0, or EXIT_FAILURE (said why)
wmstat_send:
        xor bx, bx                      ; standard input: the terminal
        mov cx, VT_WMCONFIG
        mov dx, si
        call ioctl
        jc .failed
        xor ax, ax
        ret
.failed:
        mov di, wmstat_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; wmstat_stat: the server's counters: its file emptied, "@stat" asked, the file waited for and printed; with -w,
; asked again each half second until the count wanted is there.
;   in:  wmstat_want, wmstat_want_count
;   out: AX = 0, or EXIT_FAILURE
wmstat_stat:
        mov word [wmstat_looks], WMSTAT_WANT_LOOKS
.look:  call wmstat_ask
        test ax, ax
        jnz .done
        mov cx, [wmstat_want_count]
        jcxz .print
        mov bx, [wmstat_want]
        cmp word [bx + prof_rec_t.count + 2], 0
        jne .print
        cmp [bx + prof_rec_t.count], cx
        jae .print
        dec word [wmstat_looks]
        jz .late
        mov bx, wmstat_half
        xor cx, cx
        call nanosleep
        jmp .look
.print: call wmstat_table
        xor ax, ax
.done:  ret
.late:  call wmstat_table
        mov ax, EXIT_FAILURE
        ret

; wmstat_ask: the server's counters into wmstat_file: the file emptied, "@stat" asked, the file waited for.
;   in:  nothing
;   out: AX = 0, or EXIT_FAILURE (said why)
wmstat_ask:
        mov bx, wmstat_path
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        jc .failed
        mov bx, ax
        call close
        mov si, wmstat_req_stat
        call wmstat_send
        test ax, ax
        jnz .done
        mov bp, WMSTAT_WAITS
.wait:  mov bx, wmstat_path
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
        mov bx, ax
        mov cx, wmstat_file
        mov dx, PROF_FILE_SIZE + 2      ; (a longer file is another's: refused below)
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .failed
        cmp ax, PROF_FILE_SIZE
        jne .later
        cmp word [wmstat_file], PROF_MAGIC & 0xFFFF
        jne .later
        cmp word [wmstat_file + 2], PROF_MAGIC >> 16
        jne .later
        cmp word [wmstat_file + 6], PROF_KINDS
        jne .later
        xor ax, ax
        ret
.later: mov bx, wmstat_tenth
        xor cx, cx
        call nanosleep
        dec bp
        jnz .wait
        mov si, wmstat_no_answer
        call puts
        mov ax, EXIT_FAILURE
.done:  ret
.failed:
        mov si, wmstat_path
        mov di, wmstat_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; wmstat_table: the counters read, printed: a line a kind, then the totals.
;   in:  wmstat_file
;   out: nothing
wmstat_table:
        mov si, wmstat_head
        call puts
        mov bx, wmstat_file + 8         ; BX = each kind's record
        mov di, wmstat_kinds
        mov bp, PROF_KINDS
.kind:  mov cx, WMSTAT_KIND_WIDTH
.name:  mov al, [di]
        call putchar
        inc di
        loop .name
        mov ax, [bx + prof_rec_t.count]
        mov dx, [bx + prof_rec_t.count + 2]
        mov cx, WMSTAT_FIELD - 3
        call put_udec32
        mov ax, [bx + prof_rec_t.total]
        mov dx, [bx + prof_rec_t.total + 2]
        mov cx, WMSTAT_FIELD - 4
        call usec_put_ms
        call wmstat_mean                ; DX:AX = the mean, microseconds
        mov cx, WMSTAT_FIELD - 4
        call usec_put_ms
        mov ax, [bx + prof_rec_t.max]
        mov dx, [bx + prof_rec_t.max + 2]
        mov cx, WMSTAT_FIELD - 4
        call usec_put_ms
        mov ax, [bx + prof_rec_t.writes]
        mov dx, [bx + prof_rec_t.writes + 2]
        mov cx, WMSTAT_FIELD + 4
        call put_udec32
        mov ax, [bx + prof_rec_t.reads]
        mov dx, [bx + prof_rec_t.reads + 2]
        mov cx, WMSTAT_FIELD + 2
        call put_udec32
        call put_newline
        add bx, prof_rec_t_size
        dec bp
        jnz .kind
        mov si, wmstat_cells            ; BX = the tail
        mov di, prof_tail_t.cells
        call .total
        mov si, wmstat_rows
        mov di, prof_tail_t.rows
        call .total
        mov si, wmstat_lost
        mov di, prof_tail_t.lost
        call .total
        mov si, wmstat_writes
        mov di, prof_tail_t.writes
        call .total
        mov si, wmstat_reads
        mov di, prof_tail_t.reads
        call .total
        jmp put_newline
.total:                                 ; SI = its words, DI = its place in the tail
        call puts
        mov ax, [bx + di]
        mov dx, [bx + di + 2]
        xor cx, cx
        jmp put_udec32

; wmstat_mean: a kind's mean time: its total over its count (both made small enough for a 16-bit divisor).
;   in:  BX = its record
;   out: DX:AX = the microseconds (0 when it was never done)
wmstat_mean:
        push bx
        push cx
        mov ax, [bx + prof_rec_t.total]
        mov dx, [bx + prof_rec_t.total + 2]
        mov cx, [bx + prof_rec_t.count]
        mov bx, [bx + prof_rec_t.count + 2]
.fit:   test bx, bx
        jz .divide
        shr bx, 1                       ; count and total halved together: the mean stays
        rcr cx, 1
        shr dx, 1
        rcr ax, 1
        jmp .fit
.divide:
        jcxz .none
        mov bx, cx
        call math_div32
        jmp .done
.none:  xor ax, ax
        xor dx, dx
.done:  pop cx
        pop bx
        ret

; wmstat_cpu: "-c SECONDS": /dev/procs read, then again after that many seconds; each process's ticks between the
; two, and the idle time's, with their shares of all of them.
;   in:  AX = the seconds
;   out: AX = 0, or EXIT_FAILURE
wmstat_cpu:
        mov [wmstat_sleep + timespec_t.tv_sec], ax
        mov word [wmstat_sleep + timespec_t.tv_sec + 2], 0
        mov word [wmstat_sleep + timespec_t.tv_nsec], 0
        mov word [wmstat_sleep + timespec_t.tv_nsec + 2], 0
        mov di, wmstat_before
        call wmstat_procs
        jc .failed
        mov [wmstat_before_end], di
        mov bx, wmstat_sleep
        xor cx, cx
        call nanosleep
        mov di, wmstat_after
        call wmstat_procs
        jc .failed
        mov [wmstat_after_end], di
        mov word [wmstat_total], 0      ; all the ticks: the sum of the differences
        mov word [wmstat_total + 2], 0
        mov bx, wmstat_after
.sum:   cmp bx, [wmstat_after_end]
        jae .summed
        call wmstat_ticks
        add [wmstat_total], ax
        adc [wmstat_total + 2], dx
        add bx, procinfo_t_size
        jmp .sum
.summed:
        mov si, wmstat_cpu_head
        call puts
        mov bx, wmstat_after
.line:  cmp bx, [wmstat_after_end]
        jae .done
        call wmstat_ticks
        mov cx, ax
        or cx, dx
        jz .next                        ; (it did not run)
        call wmstat_cpu_line
.next:  add bx, procinfo_t_size
        jmp .line
.done:  xor ax, ax
        ret
.failed:
        mov si, wmstat_procs_path
        mov di, wmstat_name
        call complain
        mov ax, EXIT_FAILURE
        ret

; wmstat_procs: /dev/procs read whole.
;   in:  DI = where (room for WMSTAT_RECORDS_MAX records)
;   out: CF clear and DI = the end of what was read; or CF set and AX = the errno
wmstat_procs:
        mov bx, wmstat_procs_path
        xor cx, cx                      ; O_RDONLY
        call open
        jc .done
        mov bx, ax
        mov cx, di
        mov dx, WMSTAT_RECORDS_MAX * procinfo_t_size
.read:  call read
        jc .close
        add cx, ax
        sub dx, ax
        test ax, ax
        jz .close
        test dx, dx
        jnz .read
.close: pushf
        mov di, cx
        call close
        popf
.done:  ret

; wmstat_ticks: a process's ticks between the two looks (all of them when it was not there at the first).
;   in:  BX = its record in wmstat_after
;   out: DX:AX = the ticks
wmstat_ticks:
        push si
        mov ax, [bx + procinfo_t.ticks]
        mov dx, [bx + procinfo_t.ticks + 2]
        mov si, wmstat_before
.find:  cmp si, [wmstat_before_end]
        jae .done
        push ax
        mov ax, [si + procinfo_t.pid]
        cmp ax, [bx + procinfo_t.pid]
        pop ax
        jne .next
        sub ax, [si + procinfo_t.ticks]
        sbb dx, [si + procinfo_t.ticks + 2]
        jmp .done
.next:  add si, procinfo_t_size
        jmp .find
.done:  pop si
        ret

; wmstat_cpu_line: "    5 wm                     15    3.0%".
;   in:  BX = the process's record, DX:AX = its ticks
;   out: nothing
wmstat_cpu_line:
        push bx
        push ax
        push dx
        push ax
        push dx
        mov ax, [bx + procinfo_t.pid]
        xor dx, dx
        mov cx, 5
        call put_udec32
        mov al, ' '
        call putchar
        lea si, [bx + procinfo_t.name]
        cmp word [bx + procinfo_t.pid], PROC_IDLE_PID
        jne .named
        mov si, wmstat_idle
.named: call puts
        call str_len
        neg cx
        add cx, WMSTAT_NAME_WIDTH
.pad:   mov al, ' '
        call putchar
        loop .pad
        pop dx
        pop ax
        mov cx, WMSTAT_FIELD - 4
        call put_udec32
        pop dx
        pop ax
        mov bx, WMSTAT_SHARE_SCALE
        call math_mul32                 ; ticks x 1000 (a share in tenths of a percent)
        mov bx, [wmstat_total]
        test bx, bx
        jz .zero
        cmp word [wmstat_total + 2], 0
        jne .zero                       ; (never: 655 s of ticks between two looks)
        call math_div32
        jmp .share
.zero:  xor ax, ax
        xor dx, dx
.share: mov bx, 10
        call math_div32                 ; DX:AX = whole percent, CX = the tenth
        push cx
        mov cx, 5
        call put_udec32
        mov al, '.'
        call putchar
        pop ax
        add al, '0'
        call putchar
        mov al, '%'
        call putchar
        call put_newline
        pop bx
        ret

%include "lib/usec.inc"
%include "user/libc/libc_shared.inc"
