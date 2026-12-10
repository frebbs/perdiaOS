; user/wm/config_read.inc: reading a configuration file for the window server, a line at a time, and the files it sources.
;
; Job: the part of user/wm/config.inc that touches the file system. wm_config_read opens a file, hands each of its
; lines to lib/conf.inc (conf_feed) as it reads it, and closes it; a line that is "source = FILE" is read in its place,
; by wm_config_read again, up to WM_CONF_NEST_MAX files one inside another. A file is read WM_CONF_CHUNK bytes at a
; time into its record (a wm_src_t, config.inc), and cut into lines there: so the file may be of any length, and the
; server keeps no buffer for it but those few records and one line's. Each level has its own record, its own copy
; of the path "source" named (wm_conf_source), and a save area for the sections and the line number of the file it
; interrupts (lib/conf.inc, conf_enter and conf_leave); the variables go on from the first file to the next, as in
; Hyprland.

        section .text

; wm_config_read: read one file, a line at a time, through lib/conf.inc. The configuration itself (level 0) starts from
; the defaults; a file it "source"s (wm_config_source) is read in the place of that line, with the variables the
; first has set, and the first file's sections and line number come back after it.
;   in:  SI = the path (it must last until this returns), wm_conf_level
;   out: CF clear and AX = the mistakes so far; or CF set and AX = why the file cannot be opened (nothing changed)
wm_config_read:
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
        mov al, [wm_conf_level]
        mov cl, wm_src_t_size
        mul cl
        add ax, wm_conf_levels
        mov bx, ax                      ; BX = this level's record
        mov [bx + wm_src_t.fd], bp
        mov word [bx + wm_src_t.pos], 0
        mov word [bx + wm_src_t.len], 0
        push word [wm_conf_name]        ; the file that names this one: its messages come back after it
        mov [wm_conf_name], si
        cmp byte [wm_conf_level], 0
        jne .nested
        push bx
        call wm_config_defaults
        mov byte [wm_conf_had_bind], 0
        mov bx, wm_config_event
        call conf_begin
        pop bx
        jmp .line
.nested:
        lea di, [bx + wm_src_t.save]
        call conf_enter
.line:  call wm_src_line                ; wm_conf_line = the next line
        jc .eof
        mov si, wm_conf_line
        call conf_feed
        cmp byte [conf_wm_source], 0
        je .line
        call wm_config_source           ; "source = FILE": read now, in the line's place
        jmp .line
.eof:   push bx
        mov bx, [bx + wm_src_t.fd]
        call close
        pop bx
        cmp byte [wm_conf_level], 0
        jne .leave
        call conf_end                   ; AX = the mistakes
        jmp .ended
.leave: lea si, [bx + wm_src_t.save]
        call conf_leave
.ended: pop word [wm_conf_name]
        clc
        jmp .done
.failed:
        neg ax                          ; the errno, as the kernel's routines give it
        stc
.done:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; wm_src_line: the next line of a file, into wm_conf_line, without its line feed and a zero after it. A line past
; WM_CONF_LINE_MAX characters loses the rest (lib/conf.inc's own limit, CONF_LINE_MAX, is shorter: the line is
; reported as too long before that).
;   in:  BX = the file's record
;   out: CF clear, or CF set at the end of the file (no line)
wm_src_line:
        push ax
        push cx
        push di
        mov di, wm_conf_line
        xor cx, cx
.char:  call wm_src_getc
        jc .eof
        cmp al, CONF_LF
        je .done
        cmp cx, WM_CONF_LINE_MAX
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

; wm_src_getc: the next byte of a file, reading WM_CONF_CHUNK bytes of it when the last are used up.
;   in:  BX = the file's record
;   out: CF clear and AL = the byte; or CF set at the end of the file (or when it cannot be read)
wm_src_getc:
        push si
        mov si, [bx + wm_src_t.pos]
        cmp si, [bx + wm_src_t.len]
        jb .have
        push bx
        push cx
        push dx
        lea cx, [bx + wm_src_t.buf]
        mov dx, WM_CONF_CHUNK
        mov bx, [bx + wm_src_t.fd]
        call read
        pop dx
        pop cx
        pop bx
        jc .end
        test ax, ax
        jz .end
        mov [bx + wm_src_t.len], ax
        xor si, si
.have:  mov al, [bx + si + wm_src_t.buf]
        inc si
        mov [bx + wm_src_t.pos], si
        pop si
        clc
        ret
.end:   pop si
        stc
        ret

; wm_act_showconfig: "showconfig": open a window that runs "wmconf -e" on the configuration file read last, which prints
; the mistakes and warnings that file has, with their lines (the console shows the server's own, as it reads them;
; the bar's notice counts them). The window keeps its picture until a key closes it, as the launcher's applications do.
;   in:  wm_conf_path
;   out: nothing
wm_act_showconfig:
        pusha
        mov si, wm_conf_show_command
        mov di, spawn_text              ; (the spawn request's place: the command starts at once)
        mov cx, SPAWN_TEXT_MAX - 1
        call str_copy                   ; CX = the command's length
        add di, cx
        mov ax, SPAWN_TEXT_MAX - 1
        sub ax, cx
        mov cx, ax                      ; the room left for the path
        mov si, wm_conf_path
        call str_copy
        call wm_spawn_run
        popa
        ret

; wm_config_source: read the file that a "source = FILE" line named, in the line's place, as Hyprland does: its
; settings and binds come where the line is, so the lines after it win over it; the files it sources are read the same
; way, to WM_CONF_NEST_MAX files deep. It is how /etc/wm.conf chooses a theme (/etc/themes). A file that cannot be
; read is said so on the console and changes nothing.
;   in:  conf_wm_source (the name; empty: nothing to read), wm_conf_level
;   out: nothing; conf_wm_source empty
wm_config_source:
        pusha
        mov al, [wm_conf_level]
        cmp al, WM_CONF_NEST_MAX - 1
        jae .deep
        xor ah, ah
        shl ax, 6                       ; a name buffer of CONF_WM_PATH_SIZE (64) bytes for each level
        add ax, wm_conf_source
        mov bx, ax                      ; BX = the copy's place: the name's place is the key table's, and is cleared here
        mov di, ax
        mov si, conf_wm_source
        mov cx, CONF_WM_PATH_SIZE - 1
        call str_copy
        mov byte [conf_wm_source], 0
        mov si, bx
        inc byte [wm_conf_level]
        call wm_config_read
        dec byte [wm_conf_level]
        jnc .done
        mov si, bx                      ; "wm: /etc/themes/nope.conf: No such file or directory"
        mov di, wm_name
        call complain                   ; (AX = the errno)
        jmp .done
.deep:  mov byte [conf_wm_source], 0
        mov dx, [conf_line_no]
        mov si, wm_conf_msg_deep
        xor di, di
        inc word [conf_errors]
        call wm_config_error
.done:  popa
        ret
