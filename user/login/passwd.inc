; user/login/passwd.inc: /etc/passwd, its user and the password's hash; shared by /bin/login and /bin/passwd.
;
; Job: read the file of users, find the user in it, cut a line into its fields, and make and check the hash a
; password is kept as. /bin/login (user/bin/login.asm) reads it to know whom to log in and how; /bin/passwd
; (user/bin/passwd.asm) writes a new hash into it. One copy of the format, so the two cannot disagree (as
; user/ymodem is shared by rx and tx).
;
; THE FILE (decided 2026-12-10). One line a user, its fields split by colons, after UNIX's seven
; (name:password:uid:gid:comment:home:shell) less the two numbers, since perdiaOS has no user ids or permissions:
;     perdia::perdiaOS user:/:tiling
;   name      the user's name, shown on the login screen
;   password  empty: none (the login screen logs in with Enter or a click); else the hash below
;   comment   who the user is (UNIX's "GECOS" field)
;   home      the user's directory (kept for later; nothing reads it yet)
;   session   the session the login screen offers first: "tiling" or "desktop"
; Empty lines and lines that start with "#" are passed by. There is one user for now: the first line that names one.
; A missing file is read as the line above (pw_default), so a disk without it still logs in.
;
; THE HASH. A password is never kept as typed: the file holds "$f$ssss$hhhhhhhh", where ssss is a SALT (a 16-bit
; number in hex, new each time the password is set, so two users with one password get two hashes) and hhhhhhhh is
; FNV-1a, 32 bits, of the salt's four characters followed by the password. FNV-1a (Fowler, Noll and Vo) is the
; simplest good hash there is: start from the "offset basis" 811C9DC5h; for each byte, XOR it into the low byte, then
; multiply by the "FNV prime" 01000193h = 2^24 + 403, keeping 32 bits. On a 286 the multiply is two MULs of 16 bits
; and one ADD (pw_fnv_byte), about 60 clocks a character: a password is checked in well under a millisecond.
; It is NOT a password hash in the modern sense: 32 bits and one round can be searched by any PC in seconds. Its job
; here is to keep the password from being read off the disk at a glance; perdiaOS has no permissions to protect
; the file, and makes no claim of security (PLAN.md, "a login screen").

PW_TEXT_MAX         equ 1024            ; the largest /etc/passwd read
PW_PASS_MAX         equ 24              ; the longest password (what the login screen's field shows)
PW_NAME_MAX         equ 23              ; the longest name shown
PW_FIELD_NAME       equ 0               ; the fields, in order
PW_FIELD_PASSWORD   equ 1
PW_FIELD_COMMENT    equ 2
PW_FIELD_HOME       equ 3
PW_FIELD_SESSION    equ 4
PW_HASH_LENGTH      equ 16              ; "$f$ssss$hhhhhhhh"
PW_SALT_AT          equ 3               ; where the salt's four digits are in it,
PW_SALT_DIGITS      equ 4
PW_SUM_AT           equ 8               ;   and the hash's eight
PW_SUM_DIGITS       equ 8
PW_FNV_BASIS_HIGH   equ 0x811C          ; FNV-1a's offset basis, 811C9DC5h
PW_FNV_BASIS_LOW    equ 0x9DC5
PW_FNV_PRIME_LOW    equ 403             ; its prime, 2^24 + 403 (01000193h)

        section .rodata
pw_path             db "/etc/passwd", 0
pw_default          db "perdia::perdiaOS user:/:tiling", 10, 0
pw_default_end:
pw_hex_digits       db "0123456789abcdef"

        section .bss
pw_text             resb PW_TEXT_MAX + 1    ; the file, a zero after it
pw_text_length      resw 1
pw_sum              resb PW_SUM_DIGITS      ; a hash worked out, as text (pw_check)

        section .text

; pw_load: read /etc/passwd into pw_text (a zero after it); a missing file is read as pw_default.
;   in:  nothing
;   out: CF clear, CX = the length; or CF set and AX = the errno (EFBIG: longer than PW_TEXT_MAX)
pw_load:
        push bx
        push dx
        push si
        push di
        mov bx, pw_path
        mov cx, O_RDONLY
        call open
        jnc .opened
        neg ax
        cmp ax, ENOENT
        jne .failed
        mov si, pw_default              ; no file: the default user
        mov di, pw_text
        mov cx, pw_default_end - pw_default
        rep movsb
        mov cx, pw_default_end - pw_default - 1
        jmp .done
.opened:
        mov bx, ax
        xor si, si                      ; SI = the bytes read so far
.more:  mov cx, pw_text
        add cx, si
        mov dx, PW_TEXT_MAX + 1
        sub dx, si                      ; (one byte more than room: a longer file is found out)
        call read
        jc .read_failed
        test ax, ax
        jz .end
        add si, ax
        cmp si, PW_TEXT_MAX
        jbe .more
        mov ax, -EFBIG
.read_failed:
        push ax
        call close
        pop ax
        neg ax
        jmp .failed
.end:   call close
        mov byte [pw_text + si], 0
        mov cx, si
.done:  mov [pw_text_length], cx
        clc
        jmp .out
.failed:
        stc
.out:   pop di
        pop si
        pop dx
        pop bx
        ret

; pw_user: the user's line in pw_text: the first that is neither empty nor a comment.
;   in:  nothing
;   out: CF clear and SI = the line; or CF set when the file names no user
pw_user:
        push ax
        mov si, pw_text
.line:  mov al, [si]
        test al, al
        jz .none
        cmp al, '#'
        je .skip
        cmp al, 10
        je .skip
        cmp al, 13
        je .skip
        cmp al, ':'
        je .skip                        ; (a line with an empty name names no one)
        pop ax
        clc
        ret
.skip:  call pw_line_end
        jmp .line
.none:  pop ax
        stc
        ret

; pw_line_end: past the end of a line (its LF), or to the text's zero.
;   in:  SI = somewhere in a line
;   out: SI = the next line's start (or the zero)
pw_line_end:
        push ax
.next:  lodsb
        test al, al
        jz .zero
        cmp al, 10
        jne .next
        pop ax
        ret
.zero:  dec si
        pop ax
        ret

; pw_field: one field of a line.
;   in:  SI = the line, AL = the field's number (PW_FIELD_*)
;   out: SI = the field's first character, CX = its length (it ends at a colon, CR, LF or the zero); CF set when the
;        line has fewer fields (CX = 0 then)
pw_field:
        push ax
        mov ah, al                      ; AH = colons still to pass
.find:  test ah, ah
        jz .found
.skip:  mov al, [si]
        call pw_ends_line
        je .short
        inc si
        cmp al, ':'
        jne .skip
        dec ah
        jmp .find
.found: xor cx, cx
.count: push si
        add si, cx
        mov al, [si]
        pop si
        call pw_ends_line
        je .ok
        cmp al, ':'
        je .ok
        inc cx
        jmp .count
.ok:    pop ax
        clc
        ret
.short: xor cx, cx
        pop ax
        stc
        ret

; pw_ends_line: is a character the end of a line (zero, LF, CR)?
;   in:  AL = the character
;   out: ZF set when it is
pw_ends_line:
        test al, al
        jz .done
        cmp al, 10
        je .done
        cmp al, 13
.done:  ret

; pw_copy_field: a field copied as a zero-terminated string, cut to a length.
;   in:  SI = the line, AL = the field's number, DI = the buffer, DX = the most characters to copy (the buffer has
;        one byte more, for the zero)
;   out: CX = the characters copied (0 when the line has no such field)
pw_copy_field:
        push si
        push di
        call pw_field                   ; SI, CX (0 when it is not there)
        cmp cx, dx
        jbe .copy
        mov cx, dx
.copy:  push cx
        rep movsb
        mov byte [di], 0
        pop cx
        pop di
        pop si
        ret

; pw_fnv_byte: one step of FNV-1a: XOR a byte into the hash, then multiply by 2^24 + 403, keeping 32 bits.
; (H * 65536 + L) * (2^24 + 403) mod 2^32 = L * 403 + ((H * 403) mod 65536) * 65536 + (L mod 256) * 2^24.
;   in:  DX:AX = the hash, BL = the byte
;   out: DX:AX = the hash after it
pw_fnv_byte:
        push bx
        push cx
        xor al, bl
        mov bx, dx                      ; BX = the high word,
        mov cl, al                      ; CL = the low byte, for the 2^24 part
        mov dx, PW_FNV_PRIME_LOW
        mul dx                          ; DX:AX = the low word * 403
        push ax
        push dx
        mov ax, PW_FNV_PRIME_LOW
        mul bx                          ; AX = the high word * 403, mod 65536 (DX is beyond 32 bits)
        pop dx
        add dx, ax
        pop ax
        add dh, cl                      ; + the low byte * 2^24: it lands in the top byte
        pop cx
        pop bx
        ret

; pw_hash: FNV-1a of a salt's four characters followed by a password.
;   in:  SI = the salt's four characters, DI = the password (zero-terminated)
;   out: DX:AX = the hash
pw_hash:
        push bx
        push cx
        push si
        mov dx, PW_FNV_BASIS_HIGH
        mov ax, PW_FNV_BASIS_LOW
        mov cx, PW_SALT_DIGITS
.salt:  mov bl, [si]
        inc si
        call pw_fnv_byte
        loop .salt
        mov si, di
.pass:  mov bl, [si]
        test bl, bl
        jz .done
        inc si
        call pw_fnv_byte
        jmp .pass
.done:  pop si
        pop cx
        pop bx
        ret

; pw_hex_word: a word as four lowercase hex digits.
;   in:  AX = the word, DI = where the digits go
;   out: DI = past them
pw_hex_word:
        push bx
        push cx
        push dx
        mov dx, ax
        mov cx, 4
.digit: push cx
        mov cl, 4
        rol dx, cl                      ; the next digit to DL's low four bits
        pop cx
        mov bx, dx
        and bx, 0x0F
        mov al, [pw_hex_digits + bx]
        stosb
        loop .digit
        pop dx
        pop cx
        pop bx
        ret

; pw_make: the text a password is kept as, "$f$ssss$hhhhhhhh" (the file's header, "THE HASH").
;   in:  AX = the salt, SI = the password (zero-terminated), DI = a buffer of PW_HASH_LENGTH + 1 bytes
;   out: the buffer filled, a zero after the text
pw_make:
        push ax
        push dx
        push si
        push di
        mov byte [di], '$'
        mov byte [di + 1], 'f'
        mov byte [di + 2], '$'
        add di, PW_SALT_AT
        call pw_hex_word                ; the salt's digits
        mov byte [di], '$'
        pop di
        push di
        push di
        lea ax, [di + PW_SALT_AT]
        mov di, si
        mov si, ax
        call pw_hash                    ; DX:AX
        pop di
        add di, PW_SUM_AT
        push ax
        mov ax, dx
        call pw_hex_word
        pop ax
        call pw_hex_word
        mov byte [di], 0
        pop di
        pop si
        pop dx
        pop ax
        ret

; pw_check: is a password the one a password field keeps? An empty field takes any (a user with no password).
;   in:  SI = the field, CX = its length, DI = the password typed (zero-terminated)
;   out: CF clear when it is right; CF set when not (or the field is not a hash this file makes)
pw_check:
        push ax
        push cx
        push dx
        push si
        push di
        jcxz .right
        cmp cx, PW_HASH_LENGTH
        jne .wrong
        cmp word [si], '$f'
        jne .wrong
        cmp byte [si + 2], '$'
        jne .wrong
        cmp byte [si + PW_SUM_AT - 1], '$'
        jne .wrong
        push si
        add si, PW_SALT_AT
        call pw_hash                    ; DX:AX
        mov di, pw_sum
        push ax
        mov ax, dx
        call pw_hex_word
        pop ax
        call pw_hex_word
        pop si
        add si, PW_SUM_AT
        mov di, pw_sum
        mov cx, PW_SUM_DIGITS
        repe cmpsb
        jne .wrong
.right: clc
        jmp .done
.wrong: stc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop ax
        ret
