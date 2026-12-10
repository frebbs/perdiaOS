; user/bin/wmconf.asm: /bin/wmconf: read a window manager configuration file and show what it says.
;
; Job: read a configuration file in Hyprland's style (default /etc/wm.conf; docs/CONFIG.md) with the reader in
; lib/conf.inc, and print each setting and each key binding in one plain form, one a line, in the file's order:
;   general:gaps_in = 4
;   general:col.active_border = rgb(22d3ee)
;   bind ALT+SHIFT+LEFT -> swapwindow l
; then each error with the file's name and the line's number, as a compiler prints them,
;   /etc/wm.conf:12: unknown key: NOPE
; and last a count: "/etc/wm.conf: 8 settings, 29 binds, 0 errors". The exit status is 0 when the file has no
; errors, 1 when it has some, and 2 when it cannot be read. So the program both checks a configuration before the
; window manager reads it and lets the short check test the reader from outside, as a person would at the machine.
;
; The settings and dispatchers it knows are the window manager's own: lib/conf_wm.inc, which the window server
; includes too (user/wm/config.inc), so both read the same words. Each setting is stored where that file's
; key table says and printed back from there, so what is printed is what the window manager would have read. A
; dispatcher it does not know, or an argument of the wrong kind (a direction, a workspace's number), is an error, as
; in Hyprland. A setting printed twice was set twice (the last one counts).
; A "source = FILE" line is printed and then followed, as the window server follows it (user/wm/config_read.inc): the
; file is read a line at a time through the same lib/conf.inc routines (conf_feed, with conf_enter and conf_leave
; around a file read in another's place), up to WMCONF_NEST_MAX files one inside another; what it holds is printed
; where the line was, its mistakes carry its own name and line numbers, and the counts are of all the files together.
; A file that cannot be read is an error of the line that names it.

WMCONF_CHUNK        equ 128             ; the bytes of a file read at once
WMCONF_LINE_MAX     equ 255             ; the longest line kept (the rest of a longer one is dropped)
WMCONF_NEST_MAX     equ 3               ; files open one in another's place: the configuration, a file it sources, and one that names
EXIT_ERRORS         equ 1
EXIT_UNREADABLE     equ 2
HEX_DIGIT_MASK      equ 0x0F

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, close, str_skip_spaces, puts, putchar, put_newline, put_udec32, complain, \
                    str_len, str_equal_nocase, str_copy, str_parse_uint, char_lower
%include "lib/conf.inc"
%include "lib/conf_wm.inc"             ; the window manager's settings and dispatchers

; One file being read: its descriptor, the bytes of it read and not yet used, and the first file's state while this one
; is read in its place (lib/conf.inc, conf_enter).
struc wmconf_src_t
    .fd         resw 1
    .pos        resw 1                  ; the next byte of .buf to give
    .len        resw 1                  ; the bytes in .buf
    .save       resb CONF_SAVE_SIZE
    .buf        resb WMCONF_CHUNK
endstruc

        section .rodata
; How each type of setting is printed, in the order of the CONF_* types.
wmconf_printers     dw put_int_setting, put_bool_setting, put_colour_setting, put_text_setting
; The modifiers in the order they are printed.
wmconf_mod_order    db CONF_MOD_CTRL, CONF_MOD_ALT, CONF_MOD_SHIFT
wmconf_mod_order_end:

program_name        db "wmconf", 0
default_path        db "/etc/wm.conf", 0
text_equals         db " = ", 0
text_bind           db "bind ", 0
text_class          db ", class:", 0
text_title          db ", title:", 0
text_arrow          db " -> ", 0
text_separator      db ": ", 0
text_settings       db " settings, ", 0
text_binds          db " binds, ", 0
text_errors         db " errors", 0
text_warnings       db " warnings", 0
text_warning        db "warning: ", 0
text_option_e       db "-e", 0
text_true           db "true", 0
text_false          db "false", 0
text_rgb            db "rgb(", 0
text_deep           db "sourced files nested too deep", 0
text_unreadable     db "cannot read the file", 0
hex_digits          db "0123456789abcdef"

        section .bss
setting_count       resw 1
bind_count          resw 1
warning_count       resw 1              ; what was held, ignored or dropped on the way in (not errors)
event_line          resw 1              ; the line the callback was last called for
is_warning          resb 1              ; wmconf_error is printing a warning
quiet               resb 1              ; "-e": print only the errors and warnings, and the count
file_path           resw 1
rule_text           resb CONF_WM_RULE_TEXT_SIZE     ; a window rule, as it was understood
src_level           resb 1              ; how many files are open one in another's place (0: the first)
src_levels          resb WMCONF_NEST_MAX * wmconf_src_t_size
src_names           resb CONF_WM_PATH_SIZE * (WMCONF_NEST_MAX - 1)  ; the files "source" names, one for each level
src_line            resb WMCONF_LINE_MAX + 1    ; the line being read

        section .text

; main: read the file named by the argument (or /etc/wm.conf), parse it, print the count.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, EXIT_ERRORS or EXIT_UNREADABLE
main:
        mov byte [quiet], 0
        cmp cx, 2
        jb .default
        push si
        mov si, [si + 2]                ; argv[1]: "-e"?
        mov di, text_option_e
        call str_equal_nocase
        pop si
        jc .not_e
        mov byte [quiet], 1
        add si, 2                       ; the file is argv[2]
        dec cx
.not_e: mov ax, default_path
        cmp cx, 2
        jb .path
        mov ax, [si + 2]
        jmp .path
.default:
        mov ax, default_path
.path:  mov [file_path], ax
        mov si, ax
        mov byte [src_level], 0
        call wmconf_read                ; AX = the errors
        jc .unreadable
        mov si, [file_path]
        call puts
        mov si, text_separator
        call puts
        push ax
        mov ax, [setting_count]
        call put_number
        mov si, text_settings
        call puts
        mov ax, [bind_count]
        call put_number
        mov si, text_binds
        call puts
        pop ax
        call put_number
        mov si, text_errors
        call puts
        call put_newline
        push ax
        cmp word [warning_count], 0
        je .exit
        mov si, [file_path]             ; "/etc/wm.conf: 3 warnings", after the count of errors: only when there are some
        call puts
        mov si, text_separator
        call puts
        mov ax, [warning_count]
        call put_number
        mov si, text_warnings
        call puts
        call put_newline
.exit:  pop ax
        test ax, ax
        jz .done
        mov ax, EXIT_ERRORS
.done:  ret
.unreadable:
        mov ax, EXIT_UNREADABLE
        ret

; wmconf_read: read one file, a line at a time, through lib/conf.inc; the first file (level 0) starts the reading, a file
; it sources is read in the place of its line. Complains when the first file cannot be opened.
;   in:  SI = the path (it must last until this returns), src_level
;   out: CF clear and AX = the errors so far; or CF set (a message has been printed) when the first file cannot be read
wmconf_read:
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        mov bx, si
        mov cx, O_RDONLY
        call open
        jc .failed
        mov bp, ax                      ; BP = the descriptor
        mov al, [src_level]
        mov cl, wmconf_src_t_size
        mul cl
        add ax, src_levels
        mov bx, ax                      ; BX = this level's record
        mov [bx + wmconf_src_t.fd], bp
        mov word [bx + wmconf_src_t.pos], 0
        mov word [bx + wmconf_src_t.len], 0
        push word [file_path]           ; the file that names this one: its messages come back after it
        mov [file_path], si
        cmp byte [src_level], 0
        jne .nested
        push bx
        mov bx, wmconf_event
        call conf_begin
        pop bx
        jmp .line
.nested:
        lea di, [bx + wmconf_src_t.save]
        call conf_enter
.line:  call wmconf_src_line            ; src_line = the next line
        jc .eof
        mov si, src_line
        call conf_feed
        cmp byte [conf_wm_source], 0
        je .line
        call wmconf_source              ; "source = FILE": read now, in the line's place
        jmp .line
.eof:   push bx
        mov bx, [bx + wmconf_src_t.fd]
        call close
        pop bx
        cmp byte [src_level], 0
        jne .leave
        call conf_end                   ; AX = the mistakes
        jmp .ended
.leave: lea si, [bx + wmconf_src_t.save]
        call conf_leave
.ended: pop word [file_path]
        clc
        jmp .done
.failed:
        cmp byte [src_level], 0
        jne .quiet
        mov di, program_name
        mov si, [file_path]
        call complain                   ; (a sourced file's failure is the caller's to report)
.quiet: stc
.done:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; wmconf_source: read the file a "source = FILE" line named, in the line's place. A file that cannot be read, or one
; nested too deep, is an error of that line.
;   in:  conf_wm_source (the name)
;   out: nothing; conf_wm_source empty
wmconf_source:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov al, [src_level]
        cmp al, WMCONF_NEST_MAX - 1
        jae .deep
        xor ah, ah
        mov cl, 6
        shl ax, cl                      ; a name buffer of CONF_WM_PATH_SIZE (64) bytes for each level
        add ax, src_names
        mov bx, ax                      ; BX = the copy's place: the name's place is the key table's, and is cleared here
        mov di, ax
        mov si, conf_wm_source
        mov cx, CONF_WM_PATH_SIZE - 1
        call str_copy
        mov byte [conf_wm_source], 0
        mov si, bx
        inc byte [src_level]
        call wmconf_read
        dec byte [src_level]
        jnc .done
        mov si, text_unreadable         ; "/etc/wm.conf:3: cannot read the file: /etc/themes/nope.conf"
        mov di, bx
        jmp .error
.deep:  mov byte [conf_wm_source], 0
        mov si, text_deep
        xor di, di
.error: mov dx, [conf_line_no]
        inc word [conf_errors]
        call wmconf_error
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; wmconf_src_line: the next line of a file, into src_line, without its line feed and a zero after it. A line past
; WMCONF_LINE_MAX characters loses the rest.
;   in:  BX = the file's record
;   out: CF clear, or CF set at the end of the file (no line)
wmconf_src_line:
        push ax
        push cx
        push di
        mov di, src_line
        xor cx, cx
.char:  call wmconf_src_getc
        jc .eof
        cmp al, CONF_LF
        je .done
        cmp cx, WMCONF_LINE_MAX
        jae .char
        stosb
        inc cx
        jmp .char
.eof:   jcxz .none                      ; the last line may end with no line feed
.done:  mov byte [di], 0
        clc
.none:  pop di
        pop cx
        pop ax
        ret                             ; (CF is set when jcxz jumped: the compare above set it)

; wmconf_src_getc: the next byte of a file, reading WMCONF_CHUNK bytes of it when the last are used up.
;   in:  BX = the file's record
;   out: CF clear and AL = the byte; or CF set at the end of the file (or when it cannot be read)
wmconf_src_getc:
        push si
        mov si, [bx + wmconf_src_t.pos]
        cmp si, [bx + wmconf_src_t.len]
        jb .have
        push bx
        push cx
        push dx
        lea cx, [bx + wmconf_src_t.buf]
        mov dx, WMCONF_CHUNK
        mov bx, [bx + wmconf_src_t.fd]
        call read
        pop dx
        pop cx
        pop bx
        jc .end
        test ax, ax
        jz .end
        mov [bx + wmconf_src_t.len], ax
        xor si, si
.have:  mov al, [bx + si + wmconf_src_t.buf]
        inc si
        mov [bx + wmconf_src_t.pos], si
        pop si
        clc
        ret
.end:   pop si
        stc
        ret

; wmconf_event: the callback lib/conf.inc calls for each setting, binding and error it finds.
;   in:  AL = CONF_SETTING, CONF_BIND or CONF_ERROR; DX = the line's number; SI, DI as lib/conf.inc says
;   out: CF clear to accept; CF set with SI = a message and DI = what it is about to reject; AX, BX, CX, DX changed
wmconf_event:
        mov [event_line], dx
        cmp al, CONF_SETTING
        je wmconf_setting
        cmp al, CONF_BIND
        je wmconf_bind
        jmp wmconf_error

; wmconf_setting: store a setting through the key table and print it from where it was stored.
;   in:  SI = the full name, DI = the value
;   out: CF clear when it is known and its value right; CF set with SI = a message and DI = what it is about;
;        AX, BX, CX, DX changed
wmconf_setting:
        push di
        mov di, conf_wm_once_word
        call str_equal_nocase           ; a command run at the start?
        pop di
        jnc wmconf_once
        push di
        mov di, conf_wm_rule_word
        call str_equal_nocase           ; a window rule?
        pop di
        jnc wmconf_rule
        push di
        mov di, conf_wm_anim_word
        call str_equal_nocase           ; an animation line?
        pop di
        jnc wmconf_animation
        call conf_wm_set                ; BX = the setting's record
        jc .done
        cmp byte [quiet], 0
        jne .counted
        call puts
        push si
        mov si, text_equals
        call puts
        mov al, [bx + conf_key_t.type]
        xor ah, ah
        shl ax, 1
        mov si, ax
        mov si, [wmconf_printers + si]
        call si
        pop si
        call put_newline
.counted:
        inc word [setting_count]
        call conf_wm_warning            ; held to a range, or not used?
        jnc .ok
        mov di, [bx + conf_key_t.name]
        call wmconf_warning
.ok:    clc
.done:  ret

; wmconf_once: check an exec-once line ("exec-once = [workspace 2] clock": a rule, then a command) and print it as it was
; written.
;   in:  SI = the setting's name ("exec-once"), DI = its value
;   out: CF clear when the window manager would take it; CF set with SI = a message and DI = what it is about;
;        AX, BX, CX, DX changed
wmconf_once:
        mov bx, si
        mov dx, di
        mov si, di
        call conf_wm_exec_rule          ; the rule only: the command is as written
        jc .done
        cmp byte [quiet], 0
        jne .counted
        mov si, bx
        call puts
        mov si, text_equals
        call puts
        mov si, dx
        call puts
        call put_newline
.counted:
        inc word [setting_count]
        clc
.done:  ret

; wmconf_animation: check an animation line ("animation = NAME, ONOFF, SPEED") and print it as it was written.
;   in:  SI = the setting's name ("animations:animation"), DI = its value
;   out: CF clear when the window manager would take it; CF set with SI = a message and DI = what it is about;
;        AX, BX, CX, DX changed
wmconf_animation:
        mov bx, si
        mov dx, di
        mov si, di
        call conf_wm_anim_check
        jc .done
        cmp byte [quiet], 0
        jne .counted
        mov si, bx
        call puts
        mov si, text_equals
        call puts
        mov si, dx
        call puts
        call put_newline
.counted:
        inc word [setting_count]
        clc
.done:  ret

; wmconf_rule: check a window rule and print it in one form: "windowrule = workspace 3 silent, class:clock".
;   in:  SI = the setting's name ("windowrule"), DI = its value
;   out: CF clear when the window manager would take it; CF set with SI = a message and DI = what it is about;
;        AX, BX, CX, DX changed
wmconf_rule:
        mov bx, si
        mov si, di
        call conf_wm_rule_check         ; conf_wm_rule = the rule, SI = the class
        jc .done
        cmp byte [quiet], 0
        jne .counted
        mov dx, si
        mov si, bx
        call puts
        mov si, text_equals
        call puts
        mov di, rule_text
        call conf_wm_rule_text          ; the rule as it was understood
        mov si, di
        call puts
        mov si, text_class
        cmp byte [conf_wm_rule + conf_rule_t.match], CONF_MATCH_CLASS
        je .which
        mov si, text_title
.which: call puts
        mov si, dx
        call puts
        call put_newline
.counted:
        inc word [setting_count]
        clc
.done:  ret

; wmconf_bind: check a binding's dispatcher and argument and print the binding: "bind ALT+SHIFT+LEFT -> swapwindow l".
;   in:  SI = the binding (conf_bind_t)
;   out: CF clear when the window manager would take it; CF set with SI = a message and DI = what it is about;
;        AX, BX, CX, DX changed
wmconf_bind:
        push si
        mov bx, si                      ; BX = the binding
        call conf_wm_bind_check
        jc .rejected
        cmp byte [quiet], 0
        jne .counted
        mov si, text_bind
        call puts
        mov dl, [bx + conf_bind_t.mods]
        mov di, wmconf_mod_order
.mod:   cmp di, wmconf_mod_order_end
        jae .key
        mov al, [di]
        inc di
        test dl, al
        jz .mod
        push bx
        mov bx, conf_mod_names
        call conf_lookup_name           ; SI = the modifier's name
        pop bx
        call puts
        mov al, '+'
        call putchar
        jmp .mod
.key:   mov al, [bx + conf_bind_t.key]
        push bx
        mov bx, conf_key_names
        call conf_lookup_name           ; SI = the key's name
        pop bx
        call puts
        mov si, text_arrow
        call puts
        mov si, [bx + conf_bind_t.dispatcher]
        call puts
        mov si, [bx + conf_bind_t.argument]
        cmp byte [si], 0
        je .line
        mov al, ' '
        call putchar
        call puts
.line:  call put_newline
.counted:
        inc word [bind_count]
        pop si
        clc
        ret
.rejected:
        add sp, 2                       ; (the binding: SI is the message now)
        stc
        ret

; wmconf_warning: print a warning for the line last read, as an error is printed, with "warning: " before its message.
;   in:  SI = the message, DI = what it is about, or 0
;   out: CF clear; AX, DX changed
wmconf_warning:
        inc word [warning_count]
        mov byte [is_warning], 1
        mov dx, [event_line]
        call wmconf_error
        mov byte [is_warning], 0
        ret

; wmconf_error: print an error: "path:line: message: what it is about".
;   in:  DX = the line's number, SI = the message, DI = what it is about, or 0
;   out: CF clear; AX changed
wmconf_error:
        push si
        mov si, [file_path]
        call puts
        mov al, ':'
        call putchar
        mov ax, dx
        call put_number
        mov si, text_separator
        call puts
        cmp byte [is_warning], 0
        je .message
        mov si, text_warning
        call puts
.message:
        pop si
        call puts
        test di, di
        jz .line
        push si
        mov si, text_separator
        call puts
        mov si, di
        call puts
        pop si
.line:  call put_newline
        clc
        ret

; put_int_setting: an integer setting's value, as a signed decimal number.
;   in:  BX = the setting's record
;   out: nothing; AX, SI changed
put_int_setting:
        mov si, [bx + conf_key_t.store]
        mov ax, [si]
        test ax, ax
        jns .digits
        push ax
        mov al, '-'
        call putchar
        pop ax
        neg ax
.digits:
        jmp put_number

; put_bool_setting: a boolean setting's value, "true" or "false".
;   in:  BX = the setting's record
;   out: nothing; SI changed
put_bool_setting:
        mov si, [bx + conf_key_t.store]
        cmp byte [si], 0
        mov si, text_true
        je .false
        jmp puts
.false: mov si, text_false
        jmp puts

; put_colour_setting: a colour setting's value, "rgb(rrggbb)". The stored dword's top byte is 0 (no alpha); were it
; not, it is printed in front of the red, so that the mistake shows.
;   in:  BX = the setting's record
;   out: nothing; AX, SI changed
put_colour_setting:
        mov si, text_rgb
        call puts
        mov si, [bx + conf_key_t.store]
        mov al, [si + 3]                ; 0
        test al, al
        jz .red
        call put_hex_byte
.red:   mov al, [si + 2]                ; red
        call put_hex_byte
        mov al, [si + 1]                ; green
        call put_hex_byte
        mov al, [si]                    ; blue
        call put_hex_byte
        mov al, ')'
        jmp putchar

; put_text_setting: a text setting's value, as it was written.
;   in:  BX = the setting's record
;   out: nothing; SI changed
put_text_setting:
        mov si, [bx + conf_key_t.store]
        jmp puts

; put_hex_byte: a byte as two lower-case hexadecimal digits.
;   in:  AL = the byte
;   out: nothing
put_hex_byte:
        push ax
        push bx
        push cx
        mov bx, hex_digits
        mov ah, al
        mov cl, CONF_HEX_DIGIT_BITS
        shr al, cl
        xlatb
        call putchar
        mov al, ah
        and al, HEX_DIGIT_MASK
        xlatb
        call putchar
        pop cx
        pop bx
        pop ax
        ret

; put_number: an unsigned 16-bit number in decimal.
;   in:  AX = the number
;   out: nothing
put_number:
        push cx
        push dx
        xor cx, cx
        xor dx, dx
        call put_udec32
        pop dx
        pop cx
        ret

%include "user/libc/libc_shared.inc"
