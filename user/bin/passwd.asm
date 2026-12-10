; user/bin/passwd.asm: /bin/passwd: set, change or remove the password of /etc/passwd's user.
;
; Job: as UNIX's passwd: ask for the password in use (when there is one), then the new one twice, without showing
; what is typed (the terminal's ECHO is turned off for the moment, with tcgetattr and tcsetattr: ioctl TCGETS and
; TCSETS), and write the new password's hash into /etc/passwd's password field (user/login/passwd.inc has the file's
; format and the hash). An empty new password removes it: the login screen then logs in with Enter alone. The rest of
; the file is written back as it was. Decided 2026-12-10: one user, so passwd takes no name; it changes the first
; user the file names.
;   passwd        "Current password:" (if any), "New password:", "Retype new password:"
; The salt is new each time, from the clock's seconds and the kernel's jiffies (times): enough to make two hashes of
; one password differ, which is all a salt is for.

EXIT_FAILURE        equ 1
STDIN_FILENO        equ 0
PD_LINE_MAX         equ 80              ; a line read from the terminal

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, time, puts, put_newline, complain
        cpu 8086
%include "user/login/passwd.inc"         ; /etc/passwd and the hash (shared by login and passwd)

        section .rodata
pd_name             db "passwd", 0
pd_ask_old          db "Current password: ", 0
pd_ask_new          db "New password: ", 0
pd_ask_again        db "Retype new password: ", 0
pd_said_wrong       db "passwd: that is not the password", 13, 10, 0
pd_said_differ      db "passwd: the two passwords differ; nothing changed", 13, 10, 0
pd_said_long        db "passwd: a password has at most 24 characters", 13, 10, 0
pd_said_nouser      db "passwd: /etc/passwd names no user", 13, 10, 0
pd_said_set         db "passwd: password changed for ", 0
pd_said_removed     db "passwd: no password now for ", 0
pd_crlf             db 13, 10, 0

        section .bss
pd_line             resw 1              ; the user's line in pw_text
pd_field            resw 1              ; its password field,
pd_field_length     resw 1              ;   and that field's length
pd_new_length       resw 1              ; the new field's length (0: no password)
pd_user             resb PW_NAME_MAX + 1
pd_old              resb PW_PASS_MAX + 1
pd_new              resb PW_PASS_MAX + 1
pd_again            resb PW_PASS_MAX + 1
pd_hash             resb PW_HASH_LENGTH + 1
pd_typed            resb PD_LINE_MAX
pd_modes            resb termios_t_size
pd_echo             resb 1              ; 1 when ECHO was on and is to be put back

        section .text

; main: change the password (the file's header).
;   in:  CX = argc, SI = argv
;   out: AX = 0, or EXIT_FAILURE
main:
        call pw_load
        jc .failed
        call pw_user
        jc .nouser
        mov [pd_line], si
        mov al, PW_FIELD_NAME
        mov di, pd_user
        mov dx, PW_NAME_MAX
        call pw_copy_field
        mov al, PW_FIELD_PASSWORD
        call pw_field                   ; SI, CX
        mov [pd_field], si
        mov [pd_field_length], cx
        jcxz .new                       ; no password yet: nothing to ask first
        mov si, pd_ask_old
        mov di, pd_old
        call pd_read
        jc .stop
        mov si, [pd_field]
        mov cx, [pd_field_length]
        mov di, pd_old
        call pw_check
        jc .wrong
.new:   mov si, pd_ask_new
        mov di, pd_new
        call pd_read
        jc .stop
        mov si, pd_ask_again
        mov di, pd_again
        call pd_read
        jc .stop
        mov si, pd_new
        mov di, pd_again
        call pd_same
        jc .differ
        xor cx, cx
        cmp byte [pd_new], 0
        je .write                       ; empty: no password
        xor bx, bx
        call time                       ; DX:AX = the seconds
        push ax
        mov ax, SYS_times
        xor bx, bx
        int SYSCALL_VECTOR              ; DX:AX = the jiffies
        pop bx
        xor ax, bx                      ; AX = the salt
        mov si, pd_new
        mov di, pd_hash
        call pw_make
        mov cx, PW_HASH_LENGTH
.write: mov [pd_new_length], cx
        call pd_write
        jc .failed
        mov si, pd_said_set
        cmp word [pd_new_length], 0
        jne .said
        mov si, pd_said_removed
.said:  call puts
        mov si, pd_user
        call puts
        mov si, pd_crlf
        call puts
        xor ax, ax
        ret
.failed:
        mov si, pw_path
        mov di, pd_name
        call complain                   ; "passwd: /etc/passwd: ..."
        mov ax, EXIT_FAILURE
        ret
.nouser:
        mov si, pd_said_nouser
        jmp .say
.wrong: mov si, pd_said_wrong
        jmp .say
.differ:
        mov si, pd_said_differ
.say:   call puts
.stop:  mov ax, EXIT_FAILURE
        ret

; pd_read: ask for a password and read it without showing it: ECHO off for the read, then back as it was.
;   in:  SI = the question, DI = the buffer (PW_PASS_MAX + 1 bytes)
;   out: CF clear and the buffer filled (zero-terminated, the newline taken off); or CF set when the read failed or
;        the password is too long (said)
pd_read:
        push ax
        push bx
        push cx
        push dx
        push si
        call puts
        mov byte [pd_echo], 0
        mov bx, STDIN_FILENO
        mov cx, TCGETS
        mov dx, pd_modes
        call ioctl
        jc .read                        ; (not a terminal: read as it comes)
        test byte [pd_modes + termios_t.lflag], ECHO
        jz .read
        mov byte [pd_echo], 1
        and byte [pd_modes + termios_t.lflag], ~ECHO & 0xFF
        mov cx, TCSETS
        call ioctl
.read:  mov bx, STDIN_FILENO
        mov cx, pd_typed
        mov dx, PD_LINE_MAX
        call read                       ; AX = the bytes (one line: the terminal is canonical)
        pushf
        push ax
        cmp byte [pd_echo], 0
        je .shown
        or byte [pd_modes + termios_t.lflag], ECHO
        mov bx, STDIN_FILENO
        mov cx, TCSETS
        mov dx, pd_modes
        call ioctl
        call put_newline                ; (the Enter typed was not shown)
.shown: pop ax
        popf
        jc .failed
        mov si, pd_typed
        mov cx, ax
        xor bx, bx                      ; BX = the characters before the newline
.count: cmp bx, cx
        je .counted
        mov al, [si + bx]
        cmp al, 10
        je .counted
        cmp al, 13
        je .counted
        inc bx
        jmp .count
.counted:
        cmp bx, PW_PASS_MAX
        ja .long
        mov cx, bx
        rep movsb
        mov byte [di], 0
        clc
        jmp .done
.long:  mov si, pd_said_long
        call puts
.failed:
        stc
.done:  pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; pd_same: are two strings the same?
;   in:  SI, DI = the strings
;   out: CF clear when they are
pd_same:
        push ax
        push si
        push di
.next:  lodsb
        cmp al, [di]
        jne .differ
        inc di
        test al, al
        jnz .next
        clc
        jmp .done
.differ:
        stc
.done:  pop di
        pop si
        pop ax
        ret

; pd_write: write /etc/passwd again: the text before the user's password field, the new field (pd_hash, or nothing),
; and the text after the old field.
;   in:  pd_field, pd_field_length, pd_new_length, pw_text, pw_text_length
;   out: CF clear; or CF set and AX = the errno
pd_write:
        push bx
        push cx
        push dx
        mov bx, pw_path
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        jc .failed
        mov bx, ax
        mov cx, pw_text
        mov dx, [pd_field]
        sub dx, cx
        call pd_put
        jc .close
        mov cx, pd_hash
        mov dx, [pd_new_length]
        call pd_put
        jc .close
        mov cx, [pd_field]
        add cx, [pd_field_length]
        mov dx, pw_text
        add dx, [pw_text_length]
        sub dx, cx
        call pd_put
.close: pushf
        push ax
        call close
        pop ax
        popf
        jnc .done
.failed:
        neg ax
        stc
.done:  pop dx
        pop cx
        pop bx
        ret

; pd_put: write all of a buffer (nothing for a length of 0).
;   in:  BX = the descriptor, CX = the buffer, DX = its length
;   out: CF clear; or CF set and AX = -errno
pd_put:
        test dx, dx
        jz .done                        ; (CF clear)
        call write
        jc .done
        cmp ax, dx
        je .done
        mov ax, -EIO
        stc
.done:  ret

%include "user/libc/libc_shared.inc"
