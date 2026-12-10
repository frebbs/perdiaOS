; user/sh/files.inc: the shell's commands for files: ls and cat.
;
; Job: list directories and show files, through open, getdents, stat, read and close, as the UNIX programs of the
; same names do. ls shows directories in bold blue and devices in bold yellow (ANSI colours, Linux's defaults);
; ls -l adds the kind and permissions (from st_mode: "d", "c", "b", "l" or "-"), the size, and the time the file was last written (from
; st_mtime, as "Dec  7 00:00"; for a time more than six months ago, or in the future, the year in place of the time
; of day, "Dec  7  2026", as GNU ls does). Names starting with "." are not listed. A name longer than a column takes as many
; columns as it needs.
; These become programs of their own (/bin/ls, /bin/cat) at step 6.

LS_COLUMN           equ 16              ; ls without -l: names in columns of 16 characters, 5 to a row
LS_PER_ROW          equ 5
LS_SIZE_WIDTH       equ 8
LS_DAY_WIDTH        equ 2               ; " 7": the day of the month, right-aligned
LS_MONTH_LEN        equ 3               ; "Dec"
FILE_BUFFER         equ 512
LS_HALF_YEAR        equ 15778476        ; six months, as GNU ls counts them: half of 365.2425 days, in seconds
LS_YEAR_WIDTH       equ 6               ; "  2026": the year in place of " 10:15"

        COMMAND "ls",  sh_ls,  "list a directory: ls [-l] [path]"
        COMMAND "cat", sh_cat, "show files: cat <file> ..."

        section .rodata
ls_name             db "ls", 0
cat_name            db "cat", 0
ls_here             db ".", 0
colour_dir          db ASCII_ESC, "[1;34m", 0
colour_dev          db ASCII_ESC, "[1;33m", 0
colour_link         db ASCII_ESC, "[1;36m", 0
ls_arrow            db " -> ", 0
; The letter ls -l shows for each kind of file (st_mode's S_IFMT bits), and the colour of its name (0: none); any
; other kind is "-", uncoloured.
ls_kinds            dw S_IFDIR, 'd', colour_dir
                    dw S_IFCHR, 'c', colour_dev
                    dw S_IFBLK, 'b', colour_dev
                    dw S_IFLNK, 'l', colour_link
                    dw S_IFREG, '-', 0
ls_kinds_end:
colour_off          db ASCII_ESC, "[0m", 0
mode_letters        db "rwxrwxrwx"
ls_months           db "JanFebMarAprMayJunJulAugSepOctNovDec"

        section .bss
ls_long             resb 1
ls_count            resb 1              ; columns used in the row so far
ls_fd               resw 1
ls_entry_path       resw 1              ; the path ls_stat was taken from (for readlink)
ls_link             resb PATH_MAX + 1   ; a symbolic link's target
ls_path             resb SH_LINE_MAX + 1
ls_full             resb SH_LINE_MAX + NAME_MAX + 2 ; the path, a "/", and a name
ls_stat             resb stat_t_size
ls_time             resb tm_t_size      ; st_mtime as a date
ls_now              resd 1              ; the time when ls started (seconds since 1970)
ls_dirents          resb FILE_BUFFER
file_buffer         resb FILE_BUFFER

        section .text

; sh_ls: ls [-l] [path]: list a directory (the current one when no path is given), or show one file.
;   in:  SI = the arguments
;   out: nothing
sh_ls:
        xor bx, bx
        call time                       ; DX:AX = now, for ls -l's dates
        mov [ls_now], ax
        mov [ls_now + 2], dx
        call tz_load                    ; the dates are the zone's (/etc/TZ)
        mov byte [ls_long], 0
        cmp word [si], '-' | 'l' << 8   ; "-l" as one word: '-' in the low byte
        jne .path
        cmp byte [si + 2], ' '
        je .long
        cmp byte [si + 2], 0
        jne .path
.long:  mov byte [ls_long], 1
        add si, 2
        call str_skip_spaces
.path:  mov di, ls_path                 ; the path: the next word, or "."
        cmp byte [si], 0
        jne .copy
        mov si, ls_here
.copy:  lodsb
        cmp al, ' '
        je .copied
        stosb
        test al, al
        jnz .copy
.copied:
        mov byte [di], 0
        mov bx, ls_path
        mov cx, ls_stat
        call stat
        jc .failed
        mov ax, [ls_stat + stat_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFDIR
        je .directory
        mov si, ls_path                 ; one file: show it under the name it was given
        mov [ls_entry_path], si
        call ls_entry
        jmp ls_end_row
.directory:
        mov bx, ls_path
        xor cx, cx                      ; O_RDONLY
        call open
        jc .failed
        mov [ls_fd], ax
        mov byte [ls_count], 0
.batch: mov bx, [ls_fd]
        mov cx, ls_dirents
        mov dx, FILE_BUFFER
        call getdents                   ; AX = the bytes of records
        jc .close
        test ax, ax
        jz .close
        mov bx, ls_dirents
        add ax, bx
        mov dx, ax                      ; DX = the end of the records
.record:
        cmp bx, dx
        jae .batch
        lea si, [bx + dirent_t.name]
        cmp byte [si], '.'
        je .skip                        ; hidden
        call ls_join                    ; ls_full = the directory's path / the name
        push si
        mov si, ls_full
        mov [ls_entry_path], si
        push bx
        mov bx, si
        mov cx, ls_stat
        call lstat                      ; a symbolic link is shown as itself
        pop bx
        pop si
        jc .skip
        call ls_entry
        call ferror_stdout
        jc .close                       ; stopped by Ctrl+C
.skip:  add bx, [bx + dirent_t.reclen]
        jmp .record
.close: mov bx, [ls_fd]
        call close
        jmp ls_end_row
.failed:
        mov di, ls_name
        mov si, ls_path
        call complain
        ret

; ls_end_row: finish a row of names that ls left part-filled.
;   in:  nothing
;   out: nothing
ls_end_row:
        cmp byte [ls_long], 0
        jne .done
        cmp byte [ls_count], 0
        je .done
        call put_newline
.done:  ret

; ls_join: ls_full = ls_path, a "/" (unless the path ends in one), and a name; or the name alone when ls_path is
; ".", so that a name as long as a name can be (255 bytes) is still a path that can be stat'ed.
;   in:  SI = the name
;   out: nothing
ls_join:
        push ax
        push si
        push di
        push si
        mov si, ls_path
        mov di, ls_full
        cmp word [si], '.'              ; "." and its zero
        je .name
.path:  lodsb
        test al, al
        jz .slash
        stosb
        jmp .path
.slash: cmp byte [di - 1], '/'
        je .name
        mov al, '/'
        stosb
.name:  pop si
.copy:  lodsb
        stosb
        test al, al
        jnz .copy
        pop di
        pop si
        pop ax
        ret

; ls_entry: one name, as ls shows it: in colour, in columns or (with -l) with its mode and size.
;   in:  SI = the name, ls_stat = its stat
;   out: nothing
ls_entry:
        push ax
        push cx
        push dx
        push bx
        cmp byte [ls_long], 0
        je .short
        call ls_put_mode
        mov ax, [ls_stat + stat_t.size]
        mov dx, [ls_stat + stat_t.size + 2]
        mov cx, LS_SIZE_WIDTH
        call put_udec32
        mov al, ' '
        call putchar
        call ls_put_date
        call ls_put_name
        call ls_put_link
        call put_newline
        jmp .done
.short: call str_len                    ; CX = the name's length
        mov ax, cx                      ; the columns it takes: length / 16 + 1, so a space always follows
        xor dx, dx
        mov bx, LS_COLUMN
        div bx
        inc ax
        mov dl, [ls_count]
        xor dh, dh
        add dx, ax                      ; DX = the columns used once it is shown
        cmp dx, LS_PER_ROW
        jbe .fits
        cmp byte [ls_count], 0
        je .fits                        ; wider than a row: it has a row of its own
        call put_newline                ; it does not fit in this row: start the next
        mov dx, ax
.fits:  call ls_put_name
        mov [ls_count], dl
        cmp dx, LS_PER_ROW
        jb .pad
        mov byte [ls_count], 0
        call put_newline
        jmp .done
.pad:   mul bx                          ; pad to the end of its columns: columns * 16 - length
        sub ax, cx
        mov cx, ax
        mov al, ' '
.space: call putchar
        loop .space
.done:  pop bx
        pop dx
        pop cx
        pop ax
        ret

; ls_put_date: the time a file was last written, as ls shows it: "Dec  7 00:00 " (month, day, hours and minutes,
; then a space), from ls_stat's st_mtime; or "Dec  7  2026 " (the year in place of the time of day) when that time
; is not within the six months up to now (ls_now), as GNU ls shows old files and files from the future.
;   in:  nothing
;   out: nothing
ls_put_date:
        push ax
        push bx
        push cx
        push dx
        push si
        mov ax, [ls_stat + stat_t.mtime]
        mov dx, [ls_stat + stat_t.mtime + 2]
        call tz_local                   ; (the age below is a difference of UTC times)
        mov bx, ls_time
        call time_to_civil
        mov al, [ls_time + tm_t.month]  ; the month's three letters
        dec al
        mov cl, LS_MONTH_LEN
        mul cl
        mov si, ax
        add si, ls_months
        mov cx, LS_MONTH_LEN
.month: lodsb
        call putchar
        loop .month
        mov al, ' '
        call putchar
        mov al, [ls_time + tm_t.day]
        xor ah, ah
        xor dx, dx
        mov cx, LS_DAY_WIDTH
        call put_udec32
        mov ax, [ls_now]                ; now - mtime: the file's age
        mov dx, [ls_now + 2]
        sub ax, [ls_stat + stat_t.mtime]
        sbb dx, [ls_stat + stat_t.mtime + 2]
        jb .year                        ; written in the future
        cmp dx, LS_HALF_YEAR >> 16
        ja .year
        jb .time
        cmp ax, LS_HALF_YEAR & 0xFFFF
        jae .year
.time:  mov al, ' '
        call putchar
        mov al, [ls_time + tm_t.hour]
        call ls_put_two
        mov al, ':'
        call putchar
        mov al, [ls_time + tm_t.minute]
        call ls_put_two
        jmp .end
.year:  mov ax, [ls_time + tm_t.year]
        xor dx, dx
        mov cx, LS_YEAR_WIDTH
        call put_udec32
.end:   mov al, ' '
        call putchar
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ls_put_two: a number below 100 as two digits ("07").
;   in:  AL = the number
;   out: nothing
ls_put_two:
        push ax
        aam                             ; AH = AL / 10, AL = AL mod 10
        add ax, '0' << 8 | '0'
        xchg al, ah
        call putchar                    ; the tens
        mov al, ah
        call putchar                    ; the units
        pop ax
        ret

; ls_put_name: the name, coloured by its kind (ls_stat; ls_kinds): bold blue for a directory, bold yellow for a
; device, bold cyan for a symbolic link.
;   in:  SI = the name
;   out: nothing
ls_put_name:
        push bx
        push si
        call ls_kind                    ; BX = its row of ls_kinds (0: none)
        test bx, bx
        jz .plain
        mov si, [bx + 4]
        test si, si
        jz .plain
        call puts
        pop si
        push si
        call puts
        mov si, colour_off
        call puts
        jmp .done
.plain: pop si
        push si
        call puts
.done:  pop si
        pop bx
        ret

; ls_kind: the row of ls_kinds for ls_stat's kind of file.
;   in:  nothing
;   out: BX = the row, or 0 for a kind it does not list
ls_kind:
        push ax
        mov ax, [ls_stat + stat_t.mode]
        and ax, S_IFMT
        mov bx, ls_kinds
.next:  cmp ax, [bx]
        je .done
        add bx, 6
        cmp bx, ls_kinds_end
        jb .next
        xor bx, bx
.done:  pop ax
        ret

; ls_put_link: for a symbolic link (ls -l), " -> " and its target, read with readlink from ls_entry_path.
;   in:  nothing
;   out: nothing
ls_put_link:
        push ax
        push bx
        push cx
        push dx
        push si
        mov ax, [ls_stat + stat_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFLNK
        jne .done
        mov bx, [ls_entry_path]
        mov cx, ls_link
        mov dx, PATH_MAX
        call readlink                   ; AX = the target's length
        jc .done
        mov bx, ax
        mov byte [ls_link + bx], 0
        mov si, ls_arrow
        call puts
        mov si, ls_link
        call puts
.done:  pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ls_put_mode: the kind and permissions, as "drwxr-xr-x ", from ls_stat's st_mode.
;   in:  nothing
;   out: nothing
ls_put_mode:
        push ax
        push bx
        push cx
        push dx
        mov dx, [ls_stat + stat_t.mode]
        mov bx, dx
        call ls_kind                    ; BX = its row of ls_kinds
        mov al, '-'
        test bx, bx
        jz .kind
        mov al, [bx + 2]
.kind:  call putchar
        mov bx, mode_letters            ; nine permission bits, from bit 8 down
        mov cx, 9
.bit:   mov al, '-'
        test dx, 0o400
        jz .put
        mov al, [bx]
.put:   call putchar
        shl dx, 1
        inc bx
        loop .bit
        mov al, ' '
        call putchar
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; sh_cat: cat <file> ...: show each file in turn; report the ones that cannot be shown. With no file, standard input
; is shown, to its end: a pipe's ("ls | cat") or a redirection's ("cat < /etc/motd").
;   in:  SI = the arguments (file names separated by spaces)
;   out: nothing
sh_cat:
        call str_skip_spaces
        cmp byte [si], 0
        jne .next
        xor di, di                      ; (STDIN)
        jmp cat_copy
.next:  call str_skip_spaces
        cmp byte [si], 0
        je .done
        mov di, ls_path                 ; the next name
.copy:  lodsb
        cmp al, ' '
        je .end
        test al, al
        jz .last
        stosb
        jmp .copy
.last:  dec si
.end:   mov byte [di], 0
        push si
        mov si, ls_path
        call cat_file
        jnc .shown
        cmp ax, -EINTR
        je .stopped                     ; Ctrl+C: no more files, and nothing to say
        mov di, cat_name
        call complain
.shown: pop si
        jmp .next
.stopped:
        pop si
.done:  ret

; cat_quiet: show a file if it can be shown, and say nothing if not (for the message of the day).
;   in:  SI = the path
;   out: nothing
cat_quiet:
        push ax
        call cat_file
        pop ax
        ret

; cat_file: copy a file to standard output; stop when a read or a write fails (-EINTR: Ctrl+C was typed).
;   in:  SI = the path
;   out: CF clear; or CF set and AX = -errno
cat_file:
        push bx
        push cx
        push dx
        push di
        mov bx, si
        xor cx, cx                      ; O_RDONLY
        call open
        jc .done
        mov di, ax                      ; DI = the descriptor
        call cat_copy
        pushf
        push ax
        mov bx, di
        call close
        pop ax
        popf
.done:  pop di
        pop dx
        pop cx
        pop bx
        ret

; cat_copy: copy what a descriptor gives to standard output, to its end; stop when a read or a write fails.
;   in:  DI = the descriptor
;   out: CF clear; or CF set and AX = -errno; BX, CX, DX changed
cat_copy:
.chunk: mov bx, di
        mov cx, file_buffer
        mov dx, FILE_BUFFER
        call read
        jc .done
        test ax, ax
        jz .done                        ; (CF clear) the end
        mov dx, ax                      ; DX = the bytes still to write, CX = where they start
.write: mov bx, STDOUT
        call write
        jc .done
        add cx, ax                      ; written in part (Ctrl+C): the rest, whose write then fails
        sub dx, ax
        jnz .write
        jmp .chunk
.done:  ret
