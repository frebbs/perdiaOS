; user/bin/badcalls.asm: /bin/badcalls: make system calls that must fail, and print what each returned.
;
; Job: test the kernel's errors from outside, as a program sees them. Each line names a call and shows its result:
; Linux's -errno for a call that fails (docs/CONVENTIONS.md, "System calls"), so the kernel.badcalls test can read
; that an unknown call number gives -38 (ENOSYS), a descriptor that is not open -9 (EBADF), and so on; after a
; -errno comes its message from the C library's put_strerror (user/libc/errors.inc), "(Bad file descriptor)". The
; calls are a table of (what it is, the routine that makes it). Last, the program runs /bin/hello in its own place with
; execve, which shows that a program (not only the shell) can execve, and that its arguments survive the old
; program's memory being overwritten. (8.3 names on the floppy: the name is short for "bad calls".)
; Bad pointers (REVIEW.md, F-01, F-02, F-11): a buffer that runs past the end of the program's segment must give
; -14 (EFAULT) and change nothing: a write to a file of /tmp leaves its size, stime and settimeofday leave the clock,
; TIOCSPGRP leaves the terminal's foreground group, nanosleep returns at once and execve starts nothing. Each of
; those is a pair of lines: the call's result, then whether what it might have changed is as it was (1: kept).

SYS_UNKNOWN         equ 999             ; no system call has this number
FD_NOT_OPEN         equ 7
ANY_CHILD           equ -1
NO_SUCH_PID         equ 999
BAD_PATH_LONG       equ 300             ; past NAME_MAX (255) and PATH_MAX (256)
BAD_POINTER         equ 0xFFFF          ; a buffer of 2 bytes or more there runs past the segment's 64 KB
BAD_COUNT           equ 16
TMP_BYTES           equ 3               ; what the /tmp file holds before the bad write
CLOCK_SLACK         equ 2               ; seconds the clock may move on by itself between two looks

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, write, open, close, getdents, settimeofday, getpid, execve, wait4, kill, signal, \
                    fstat, ioctl, nanosleep, stime, time, \
                    puts, putchar, put_newline, put_udec32, put_strerror

        section .rodata
; Pairs of (what the call is, the routine that makes it and returns AX); the list ends with 0.
bad_calls:
        dw text_unknown,  call_unknown
        dw text_write,    call_write
        dw text_read,     call_read
        dw text_close,    call_close
        dw text_open,     call_open
        dw text_notdir,   call_notdir
        dw text_rofs,     call_rofs
        dw text_isdir,    call_isdir
        dw text_getdents, call_getdents
        dw text_rtc,      call_rtc
        dw text_settime,  call_settime
        dw text_exec_txt, call_exec_txt
        dw text_exec_dir, call_exec_dir
        dw text_exec_none, call_exec_none
        dw text_wait,     call_wait
        dw text_kill,     call_kill
        dw text_signal,   call_signal
        dw text_long,     call_long
        dw text_long_path, call_long_path
        dw text_tmp_write, call_tmp_write
        dw text_tmp_size, call_tmp_size
        dw text_stime,    call_stime
        dw text_settime_bad, call_settime_bad
        dw text_clock,    call_clock
        dw text_spgrp,    call_spgrp
        dw text_pgrp,     call_pgrp
        dw text_sleep,    call_sleep
        dw text_exec_bad, call_exec_bad
        dw text_getpid,   call_getpid
        dw 0
text_unknown        db "syscall 999 = ", 0
text_write          db "write(7) = ", 0
text_read           db "read(7) = ", 0
text_close          db "close(7) = ", 0
text_open           db "open(/nope) = ", 0
text_notdir         db "open(/readme.txt/x) = ", 0
text_rofs           db "open(/readme.txt, O_WRONLY) = ", 0
text_isdir          db "read(/etc) = ", 0
text_getdents       db "getdents(1) = ", 0
text_rtc            db "open(/dev/rtc, O_WRONLY) = ", 0
text_settime        db "settimeofday(1000000 us) = ", 0
path_rtc            db "/dev/rtc", 0
text_exec_txt       db "execve(/etc/motd) = ", 0
text_exec_dir       db "execve(/bin) = ", 0
text_exec_none      db "execve(/bin/nope) = ", 0
text_wait           db "wait4(-1) = ", 0
text_kill           db "kill(999) = ", 0
text_signal         db "signal(SIGKILL, SIG_IGN) = ", 0
text_long           db "open(300 characters) = ", 0
text_long_path      db "open(/a/a/... 300 characters) = ", 0
text_getpid         db "getpid() = ", 0
text_tmp_write      db "write(/tmp file, bad pointer) = ", 0
text_tmp_size       db "its size after = ", 0
text_stime          db "stime(bad pointer) = ", 0
text_settime_bad    db "settimeofday(bad pointer) = ", 0
text_clock          db "clock kept = ", 0
text_spgrp          db "ioctl(TIOCSPGRP, bad pointer) = ", 0
text_pgrp           db "pgrp kept = ", 0
text_sleep          db "nanosleep(bad pointer) = ", 0
text_exec_bad       db "execve(argv past the segment) = ", 0
path_tmp            db "/tmp/badcalls", 0
tmp_bytes           db "abc"
path_long           times BAD_PATH_LONG db 'a'  ; a name longer than NAME_MAX, a path longer than PATH_MAX
                    db 0
path_long_short     times BAD_PATH_LONG / 2 db "/a"     ; short names, but a path longer than PATH_MAX
                    db 0
path_nope           db "/nope", 0
path_notdir         db "/readme.txt/x", 0
path_readme         db "/readme.txt", 0
path_etc            db "/etc", 0
path_motd           db "/etc/motd", 0
path_bin            db "/bin", 0
path_bin_nope       db "/bin/nope", 0
path_hello          db "/bin/hello", 0
arg_hello           db "hello", 0
arg_from            db "from-badcalls", 0
text_exec_failed    db "execve(/bin/hello) failed", 0
text_open_bracket   db " (", 0
text_close_bracket  db ")", 0

        section .data
hello_argv          dw arg_hello, arg_from, 0
no_strings          dw 0
bad_timeval         dd 0, USEC_PER_SEC  ; a microsecond count that is a whole second

        section .bss
scratch             resb 64             ; (a struct stat fits: 64 bytes)
tmp_fd              resw 1
clock_before        resd 1
pgrp_before         resd 1
pgrp_after          resd 1

        section .text

; main: make each call in the table and print its result; then become /bin/hello.
;   in:  nothing used
;   out: AX = 1 (only when the last execve failed)
main:
        mov bx, bad_calls
.next:  mov si, [bx]
        test si, si
        jz .hello
        call puts
        push bx
        call [bx + 2]                   ; AX = the result
        pop bx
        call put_signed
        test ax, ax
        jns .line
        call put_message
.line:  call put_newline
        add bx, 4
        jmp .next
.hello: mov bx, path_hello
        mov cx, hello_argv
        mov dx, no_strings
        call execve
        mov si, text_exec_failed
        call puts
        call put_newline
        mov ax, 1
        ret

; put_message: an error's message in brackets, after a space: " (No such file or directory)".
;   in:  AX = -errno
;   out: nothing
put_message:
        push si
        mov si, text_open_bracket
        call puts
        call put_strerror
        mov si, text_close_bracket
        call puts
        pop si
        ret

; put_signed: a signed 16-bit number in decimal.
;   in:  AX = the number
;   out: nothing
put_signed:
        push ax
        push cx
        push dx
        test ax, ax
        jns .digits
        push ax
        mov al, '-'
        call putchar
        pop ax
        neg ax
.digits:
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop dx
        pop cx
        pop ax
        ret

; call_unknown: a system call number nobody has.
;   in:  nothing
;   out: AX = what came back (-ENOSYS)
call_unknown:
        mov ax, SYS_UNKNOWN
        int SYSCALL_VECTOR
        ret

; call_write: write to a descriptor that is not open.
;   in:  nothing
;   out: AX = what came back (-EBADF)
call_write:
        mov bx, FD_NOT_OPEN
        mov cx, scratch
        mov dx, 1
        jmp write

; call_read: read from a descriptor that is not open.
;   in:  nothing
;   out: AX = what came back (-EBADF)
call_read:
        mov bx, FD_NOT_OPEN
        mov cx, scratch
        mov dx, 1
        jmp read

; call_close: close a descriptor that is not open.
;   in:  nothing
;   out: AX = what came back (-EBADF)
call_close:
        mov bx, FD_NOT_OPEN
        jmp close

; call_open: open a file that does not exist.
;   in:  nothing
;   out: AX = what came back (-ENOENT)
call_open:
        mov bx, path_nope
        xor cx, cx
        jmp open

; call_notdir: open a path that goes through a file as if it were a directory.
;   in:  nothing
;   out: AX = what came back (-ENOTDIR)
call_notdir:
        mov bx, path_notdir
        xor cx, cx
        jmp open

; call_rofs: open a file on the floppy for writing.
;   in:  nothing
;   out: AX = what came back (-EROFS)
call_rofs:
        mov bx, path_readme
        mov cx, O_WRONLY
        jmp open

; call_isdir: read a directory as if it were a file.
;   in:  nothing
;   out: AX = what came back (-EISDIR)
call_isdir:
        mov bx, path_etc
        xor cx, cx
        call open
        jc .done
        push ax
        mov bx, ax
        mov cx, scratch
        mov dx, 1
        call read
        pop bx
        push ax
        call close
        pop ax
.done:  ret

; call_getdents: list the terminal as if it were a directory.
;   in:  nothing
;   out: AX = what came back (-ENOTDIR)
call_getdents:
        mov bx, STDOUT
        mov cx, scratch
        mov dx, 64
        jmp getdents

; call_rtc: open the clock's device for writing (the clock is set with stime, not written as a file).
;   in:  nothing
;   out: AX = what came back (-EACCES)
call_rtc:
        mov bx, path_rtc
        mov cx, O_WRONLY
        jmp open

; call_settime: set the clock with a time whose microseconds are not below a million.
;   in:  nothing
;   out: AX = what came back (-EINVAL)
call_settime:
        mov bx, bad_timeval
        xor cx, cx
        jmp settimeofday

; call_exec_txt: run a text file.
;   in:  nothing
;   out: AX = what came back (-ENOEXEC)
call_exec_txt:
        mov bx, path_motd
        jmp exec_no_args

; call_exec_dir: run a directory.
;   in:  nothing
;   out: AX = what came back (-EACCES)
call_exec_dir:
        mov bx, path_bin
        jmp exec_no_args

; call_exec_none: run a program that does not exist.
;   in:  nothing
;   out: AX = what came back (-ENOENT)
call_exec_none:
        mov bx, path_bin_nope
        jmp exec_no_args

; exec_no_args: execve a path with empty argv and envp.
;   in:  BX = the path
;   out: AX = what came back (when it comes back)
exec_no_args:
        mov cx, no_strings
        mov dx, no_strings
        jmp execve

; call_wait: wait for a child when there is none.
;   in:  nothing
;   out: AX = what came back (-ECHILD)
call_wait:
        mov bx, ANY_CHILD
        xor cx, cx
        xor dx, dx
        xor si, si
        jmp wait4

; call_kill: send SIGTERM to a process that does not exist.
;   in:  nothing
;   out: AX = what came back (-ESRCH)
call_kill:
        mov bx, NO_SUCH_PID
        mov cx, SIGTERM
        jmp kill

; call_signal: ignore SIGKILL, which cannot be ignored.
;   in:  nothing
;   out: AX = what came back (-EINVAL)
call_signal:
        mov bx, SIGKILL
        mov cx, SIG_IGN
        jmp signal

; call_long: open a path of 300 characters.
;   in:  nothing
;   out: AX = what came back (-ENAMETOOLONG)
call_long:
        mov bx, path_long
        xor cx, cx
        jmp open

; call_tmp_write: make a file of /tmp holding TMP_BYTES bytes, then write to it from a bad pointer (the file stays
; open for call_tmp_size).
;   in:  nothing
;   out: AX = what the bad write gave (-EFAULT)
call_tmp_write:
        mov bx, path_tmp
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        jc .done
        mov [tmp_fd], ax
        mov bx, ax
        mov cx, tmp_bytes
        mov dx, TMP_BYTES
        call write
        mov bx, [tmp_fd]
        mov cx, BAD_POINTER
        mov dx, BAD_COUNT
        call write
.done:  ret

; call_tmp_size: the size of call_tmp_write's file, which it then closes.
;   in:  nothing
;   out: AX = the size (TMP_BYTES: the bad write added nothing), or -errno
call_tmp_size:
        mov bx, [tmp_fd]
        mov cx, scratch
        call fstat
        jc .done
        mov bx, [tmp_fd]
        call close
        mov ax, [scratch + stat_t.size]
.done:  ret

; call_stime: note the time, then set the clock from a bad pointer.
;   in:  nothing
;   out: AX = what came back (-EFAULT)
call_stime:
        xor bx, bx
        call time
        mov [clock_before], ax
        mov [clock_before + 2], dx
        mov bx, BAD_POINTER
        jmp stime

; call_settime_bad: set the clock from a bad struct timeval pointer.
;   in:  nothing
;   out: AX = what came back (-EFAULT)
call_settime_bad:
        mov bx, BAD_POINTER
        xor cx, cx
        jmp settimeofday

; call_clock: is the clock where call_stime found it (at most CLOCK_SLACK seconds on)?
;   in:  nothing
;   out: AX = 1 when it is, 0 when one of the bad calls moved it
call_clock:
        xor bx, bx
        call time
        sub ax, [clock_before]
        sbb dx, [clock_before + 2]      ; DX:AX = the seconds since
        jnz .moved                      ; backwards, or far on
        cmp ax, CLOCK_SLACK
        ja .moved
        mov ax, 1
        ret
.moved: xor ax, ax
        ret

; call_spgrp: note the terminal's foreground group, then set it from a bad pointer.
;   in:  nothing
;   out: AX = what came back (-EFAULT)
call_spgrp:
        mov bx, STDIN
        mov cx, TIOCGPGRP
        mov dx, pgrp_before
        call ioctl
        mov bx, STDIN
        mov cx, TIOCSPGRP
        mov dx, BAD_POINTER
        jmp ioctl

; call_pgrp: is the foreground group still the one call_spgrp found?
;   in:  nothing
;   out: AX = 1 when it is, 0 when not, or -errno
call_pgrp:
        mov bx, STDIN
        mov cx, TIOCGPGRP
        mov dx, pgrp_after
        call ioctl
        jc .done
        mov ax, [pgrp_after]
        cmp ax, [pgrp_before]
        mov ax, 1                       ; (MOV keeps the flags)
        je .done
        xor ax, ax
.done:  ret

; call_sleep: sleep for the time at a bad pointer: it must fail at once, not sleep.
;   in:  nothing
;   out: AX = what came back (-EFAULT)
call_sleep:
        mov bx, BAD_POINTER
        xor cx, cx
        jmp nanosleep

; call_exec_bad: run /bin/hello with an argv that runs past the segment: it must fail, not start hello.
;   in:  nothing
;   out: AX = what came back (-EFAULT)
call_exec_bad:
        mov bx, path_hello
        mov cx, BAD_POINTER
        mov dx, no_strings
        jmp execve

; call_long_path: open a path of 300 characters made of short names.
;   in:  nothing
;   out: AX = what came back (-ENAMETOOLONG)
call_long_path:
        mov bx, path_long_short
        xor cx, cx
        jmp open

; call_getpid: this program's process number (it succeeds: a positive number).
;   in:  nothing
;   out: AX = the pid
call_getpid:
        jmp getpid

%include "user/libc/libc_shared.inc"
