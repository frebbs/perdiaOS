; user/bin/stat.asm: /bin/stat: show what the kernel knows of a file: its inode's fields, as GNU stat shows them.
;
; Job: print, for each path given, the whole of struct stat (kernel/syscall/calls.inc): the kind of file and its
; permissions, its size and the 512-byte blocks it holds, the device it is on and its inode's number, its links (the
; names it has: a hard link adds one), its owner, and its three times, in the zone of /etc/TZ (UTC when there is none):
;     File: /mnt/hello.txt
;     Size: 35          Blocks: 2          IO Block: 1024   regular file
;   Device: 2,1         Inode: 7           Links: 2
;   Access: (0644/-rw-r--r--)  Uid: 0  Gid: 0
;   Access: 2026-11-30 08:30:00
;   Modify: 2026-11-30 08:30:00
;   Change: 2026-12-07 10:01:23
; As GNU stat does, a symbolic link is shown as itself (lstat), its target after its name ("File: deep ->
; docs/notes/deep"); with -L it is followed (stat). A device file also shows the device it stands for ("Device
; type: 4,0"). The exit status is 1 when a path could not be stat'ed ("stat: /nope: No such file or directory").

FIELD_WIDTH         equ 12              ; "Size: 35" and the like are padded to line up
OCTAL_DIGITS        equ 4               ; the permissions, as "0644"
PERM_BITS           equ 9               ; rwx for the owner, the group and the others
LINK_MAX            equ 256
EXIT_FAILURE        equ 1

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC stat, lstat, readlink, puts, putchar, put_newline, put_udec32, complain, str_len, \
                    str_equal_nocase, math_div32, math_mul32, open, read, close
%include "lib/time.inc"                 ; first: its tm_t sizes the buffer below
%include "lib/tz.inc"                   ; the zone of /etc/TZ: the times are shown in it

        section .rodata
stat_name           db "stat", 0
stat_opt_follow     db "-L", 0
stat_usage          db "stat: usage: stat [-L] <file> ...", 13, 10, 0
text_file           db "  File: ", 0
text_arrow          db " -> ", 0
text_size           db "  Size: ", 0
text_blocks         db "Blocks: ", 0
text_io_block       db "IO Block: ", 0
text_device         db "Device: ", 0
text_inode          db "Inode: ", 0
text_links          db "Links: ", 0
text_device_type    db "  Device type: ", 0
text_access_mode    db "Access: (", 0
text_uid            db ")  Uid: ", 0
text_gid            db "  Gid: ", 0
text_access         db "Access: ", 0
text_modify         db "Modify: ", 0
text_change         db "Change: ", 0
mode_letters        db "rwxrwxrwx"
; Each kind of file: its S_IFMT bits, its letter in the mode, and its name.
stat_kinds          dw S_IFREG, '-', kind_file
                    dw S_IFDIR, 'd', kind_dir
                    dw S_IFLNK, 'l', kind_link
                    dw S_IFCHR, 'c', kind_chr
                    dw S_IFBLK, 'b', kind_blk
                    dw S_IFIFO, 'p', kind_fifo
                    dw S_IFSOCK, 's', kind_sock
stat_kinds_end:
kind_file           db "regular file", 0
kind_dir            db "directory", 0
kind_link           db "symbolic link", 0
kind_chr            db "character special file", 0
kind_blk            db "block special file", 0
kind_fifo           db "fifo", 0
kind_sock           db "socket", 0
kind_unknown        db "unknown", 0
; The three times: their offset in struct stat and their label.
stat_times          dw stat_t.atime, text_access
                    dw stat_t.mtime, text_modify
                    dw stat_t.ctime, text_change
stat_times_end:

        section .bss
stat_follow         resb 1
stat_status         resw 1
stat_buf            resb stat_t_size
stat_link           resb LINK_MAX + 1
stat_tm             resb tm_t_size

        section .text

; main: stat each path given; -L first follows symbolic links.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1 when a path could not be stat'ed (or no path was given)
main:
        call tz_load
        mov word [stat_status], 0
        add si, 2                       ; past argv[0]
        mov di, [si]
        test di, di
        jz .usage
        push si
        mov si, di
        mov di, stat_opt_follow
        call str_equal_nocase
        pop si
        jc .paths
        mov byte [stat_follow], 1
        add si, 2
.paths: cmp word [si], 0
        je .usage
.next:  mov bx, [si]
        test bx, bx
        jz .done
        call stat_show
        jnc .shown
        mov word [stat_status], EXIT_FAILURE
.shown: add si, 2
        jmp .next
.done:  mov ax, [stat_status]
        ret
.usage: mov si, stat_usage
        call puts
        mov ax, EXIT_FAILURE
        ret

; stat_show: stat one path and print what came back; or say why it could not be stat'ed.
;   in:  BX = the path
;   out: CF clear; or CF set when the path could not be stat'ed
stat_show:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov cx, stat_buf
        cmp byte [stat_follow], 0
        jne .follow
        call lstat
        jmp .got
.follow:
        call stat
.got:   jnc .ok
        mov si, bx
        mov di, stat_name
        call complain
        stc
        jmp .done
.ok:    mov si, text_file               ; File: <path> [-> <target>]
        call puts
        mov si, bx
        call puts
        call stat_kind                  ; DI = its row of stat_kinds (0: none)
        mov ax, [stat_buf + stat_t.mode]
        and ax, S_IFMT
        cmp ax, S_IFLNK
        jne .line1
        mov cx, stat_link
        mov dx, LINK_MAX
        call readlink                   ; AX = the target's length
        jc .line1
        mov si, ax
        mov byte [stat_link + si], 0
        mov si, text_arrow
        call puts
        mov si, stat_link
        call puts
.line1: call put_newline
        mov si, text_size               ; Size, Blocks, IO Block, the kind
        mov bx, stat_t.size
        call stat_field
        mov si, text_blocks
        mov bx, stat_t.blocks
        call stat_field
        mov si, text_io_block
        mov bx, stat_t.blksize
        call stat_field
        mov si, kind_unknown
        test di, di
        jz .kind
        mov si, [di + 4]
.kind:  call puts
        call put_newline
        mov si, text_device             ; Device, Inode, Links
        call puts
        mov ax, [stat_buf + stat_t.dev]
        call stat_device
        mov si, text_inode
        mov bx, stat_t.ino
        call stat_field
        mov si, text_links
        call puts
        mov ax, [stat_buf + stat_t.nlink]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov ax, [stat_buf + stat_t.mode] ; a device file: the device it stands for
        and ax, S_IFMT
        cmp ax, S_IFCHR
        je .rdev
        cmp ax, S_IFBLK
        jne .line3
.rdev:  mov si, text_device_type
        call puts
        mov ax, [stat_buf + stat_t.rdev]
        call stat_device
.line3: call put_newline
        mov si, text_access_mode        ; Access: (0644/-rw-r--r--)  Uid  Gid
        call puts
        call stat_mode
        mov si, text_uid
        call puts
        mov ax, [stat_buf + stat_t.uid]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, text_gid
        call puts
        mov ax, [stat_buf + stat_t.gid]
        call put_udec32
        call put_newline
        mov di, stat_times              ; the three times
.time:  mov si, [di + 2]
        call puts
        mov bx, [di]
        call stat_time
        call put_newline
        add di, 4
        cmp di, stat_times_end
        jb .time
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; stat_kind: the row of stat_kinds for stat_buf's kind of file.
;   in:  nothing
;   out: DI = the row, or 0 for a kind it does not list
stat_kind:
        push ax
        mov ax, [stat_buf + stat_t.mode]
        and ax, S_IFMT
        mov di, stat_kinds
.next:  cmp ax, [di]
        je .done
        add di, 6
        cmp di, stat_kinds_end
        jb .next
        xor di, di
.done:  pop ax
        ret

; stat_field: a label and a 32-bit field of stat_buf, the label and number padded to FIELD_WIDTH and more.
;   in:  SI = the label, BX = the field's offset in struct stat
;   out: nothing
stat_field:
        push ax
        push cx
        push dx
        push si
        call puts
        call str_len                    ; CX = the label's length
        mov ax, [stat_buf + bx]
        mov dx, [stat_buf + bx + 2]
        push cx
        xor cx, cx
        call put_udec32
        pop cx
        call stat_digits                ; CX += the number's digits
        mov al, ' '
.pad:   call putchar
        inc cx
        cmp cx, FIELD_WIDTH + 7
        jb .pad
        pop si
        pop dx
        pop cx
        pop ax
        ret

; stat_digits: add a number's count of decimal digits to a count.
;   in:  DX:AX = the number, CX = the count
;   out: CX = the count plus the digits
stat_digits:
        push ax
        push bx
        push dx
        push si
        mov si, cx
        mov bx, 10
.digit: inc si
        call math_div32                 ; (CX = the remainder)
        mov cx, ax
        or cx, dx
        jnz .digit
        mov cx, si
        pop si
        pop dx
        pop bx
        pop ax
        ret

; stat_device: a device number as "major,minor" and some spaces.
;   in:  AX = the number (major * 256 + minor)
;   out: nothing
stat_device:
        push ax
        push bx
        push cx
        push dx
        mov bx, ax
        mov al, bh
        xor ah, ah
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov al, ','
        call putchar
        mov al, bl
        xor ah, ah
        call put_udec32
        mov cx, 4
        mov al, ' '
.pad:   call putchar
        loop .pad
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; stat_mode: the permissions as four octal digits, a slash, and ls's ten characters: "0644/-rw-r--r--".
;   in:  nothing
;   out: nothing
stat_mode:
        push ax
        push bx
        push cx
        push dx
        mov dx, [stat_buf + stat_t.mode]
        mov cl, 3 * (OCTAL_DIGITS - 1)  ; the digits from the highest: set-uid/set-gid/sticky, owner, group, others
.octal: mov ax, dx
        shr ax, cl
        and al, 7
        add al, '0'
        call putchar
        sub cl, 3
        jnc .octal
        mov al, '/'
        call putchar
        call stat_kind
        mov al, '?'
        test di, di
        jz .letter
        mov al, [di + 2]
.letter:
        call putchar
        mov bx, mode_letters            ; nine permission bits, from bit 8 down
        mov cx, PERM_BITS
.bit:   mov al, '-'
        test dx, 0o400
        jz .put
        mov al, [bx]
.put:   call putchar
        shl dx, 1
        inc bx
        loop .bit
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; stat_time: a time field of stat_buf as "2026-11-30 08:30:00" (the zone's time).
;   in:  BX = the field's offset in struct stat
;   out: nothing
stat_time:
        push ax
        push bx
        push cx
        push dx
        mov ax, [stat_buf + bx]
        mov dx, [stat_buf + bx + 2]
        mov cx, ax
        or cx, dx
        jz .raw                         ; no time kept (a file of /tmp, a device): shown as it is
        call tz_local
.raw:   mov bx, stat_tm
        call time_to_civil
        mov ax, [stat_tm + tm_t.year]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov al, '-'
        call putchar
        mov al, [stat_tm + tm_t.month]
        call stat_two
        mov al, '-'
        call putchar
        mov al, [stat_tm + tm_t.day]
        call stat_two
        mov al, ' '
        call putchar
        mov al, [stat_tm + tm_t.hour]
        call stat_two
        mov al, ':'
        call putchar
        mov al, [stat_tm + tm_t.minute]
        call stat_two
        mov al, ':'
        call putchar
        mov al, [stat_tm + tm_t.second]
        call stat_two
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; stat_two: a number below 100 as two digits ("07").
;   in:  AL = the number
;   out: nothing
stat_two:
        push ax
        aam                             ; AH = the tens, AL = the units
        add ax, '0' << 8 | '0'
        xchg al, ah
        call putchar
        mov al, ah
        call putchar
        pop ax
        ret

%include "user/libc/libc_shared.inc"
