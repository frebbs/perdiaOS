; user/files/open.inc: /bin/files' way with a file: start a program, or show a text in the viewer.
;
; Job: what Enter on a file does (user/bin/files.asm includes this file; docs/PROGRAMS.md, "files"). The file's
; first bytes are read into the viewer's buffer and looked at: the executable format's magic (docs/EXECUTABLE.md)
; marks a program, which is started in a child process as a shell starts one (fork, then execve in the child: the
; child is a copy of this program until execve replaces it), or a shared library, which is only named; bytes that
; are no text (control characters other than tabs and the ends of lines) are said to be none; anything else is a
; text, made into rows (wrapped at the list's width) and shown by the viewer's list, which takes a table of pointers to
; its rows. The file is read a window of FILES_VIEW_SIZE bytes at a time: at the window's last row a key that goes
; further (UI_EV_EDGE) reads the next window, at its first row the one before (it seeks with lseek); the starts of the windows already seen are kept.
; A started program's child closes Files' own descriptors first (3 and up: its window's): fork shares open files
; (kernel/fs/files.inc), and Files' window would otherwise stay open as long as the program runs.

FILES_OWN_FIRST     equ 3               ; Files' descriptors after standard input, output and error,
FILES_OWN_END       equ 16              ;   to the kernel's FILES_MAX

        section .text

; files_open: look at a file: a program is started, a text is shown in the viewer, anything else is said.
;   in:  SI = its name
;   out: nothing; AX, BX, CX, DX, SI, DI changed
files_open:
        mov bx, si
        mov cx, O_RDONLY
        call open
        mov dx, txt_cannot_open
        jc .say_error
        mov bx, ax
        mov cx, view_text
        mov dx, FILES_VIEW_SIZE
        call read                       ; AX = the bytes read
        pushf
        push ax
        call close
        pop ax
        popf
        mov dx, txt_cannot_open
        jc .say_error
        mov cx, ax                      ; CX = the bytes
        cmp cx, FILES_HEAD
        jb .text
        cmp word [view_text], PEX_MAGIC & 0xFFFF
        jne .text
        cmp word [view_text + 2], PEX_MAGIC >> 16
        jne .text
        mov dx, txt_library
        test byte [view_text + pex_header_t.flags], PEX_FLAG_LIBRARY
        jnz .say_error
        jmp files_run
.text:  mov bx, view_text               ; text? No control characters but tabs and the ends of lines
        mov dx, cx
        jcxz .lines
.check: mov al, [bx]
        cmp al, ASCII_DEL
        je .binary
        cmp al, ' '
        jae .fine
        cmp al, ASCII_TAB
        jb .binary
        cmp al, ASCII_CR
        ja .binary
.fine:  inc bx
        loop .check
.lines: mov cx, dx
        call files_view
        ret
.binary:
        mov dx, txt_binary
.say_error:
        mov al, UI_ERROR
        jmp files_say

; files_run: start a program in a child process, as a shell does: fork, then execve in the child.
;   in:  SI = its name (in the current directory)
;   out: nothing; AX, BX, CX, DX, DI changed
files_run:
        call files_make_argv
        call fork
        jnc .forked
        mov dx, txt_no_start
        mov al, UI_ERROR
        jmp files_say
.forked:
        test ax, ax
        jnz .parent
        mov bx, FILES_OWN_FIRST         ; the child: Files' own descriptors (its window's) are not the program's:
.close: call close                      ; open files are shared, and the window would stay while the program runs
        inc bx
        cmp bx, FILES_OWN_END
        jb .close
        mov bx, si                      ; then become the program
        mov cx, files_argv
        mov dx, [environ]
        call execve                     ; back only when it failed
        mov bx, FILES_EXIT_NO_EXEC
        call _exit
.parent:
        mov dx, txt_started
        mov al, UI_GOOD
        jmp files_say

; files_make_argv: the arguments of a program to start: its name, then, when the Arguments field is shown, the words in
; it (cut at spaces in a copy of its text), at most FILES_ARGV_MAX in all.
;   in:  SI = the program's name
;   out: files_argv; SI = the name; AX, BX, CX, DI changed
files_make_argv:
        push dx
        mov [files_argv], si
        mov bx, files_argv + 2          ; BX = where the next word's pointer goes
        mov cx, FILES_ARGV_MAX - 1      ; CX = the words still allowed
        test byte [field_args + ui_widget_t.flags], UI_HIDDEN
        jnz .end
        push si
        mov si, files_args
        mov di, files_args_text
        mov dx, FILES_ARGS_SIZE
        call str_copy_all
        mov si, files_args_text
.word:  cmp byte [si], ' '
        jne .start
        inc si
        jmp .word
.start: cmp byte [si], 0
        je .done
        jcxz .done
        mov [bx], si
        add bx, 2
        dec cx
.scan:  mov al, [si]
        test al, al
        jz .done
        cmp al, ' '
        je .cut
        inc si
        jmp .scan
.cut:   mov byte [si], 0
        inc si
        jmp .word
.done:  pop si
.end:   mov word [bx], 0
        pop dx
        ret

; str_copy_all: copy a text and its zero (at most DX bytes).
;   in:  SI = from, DI = to, DX = the most bytes
;   out: nothing
str_copy_all:
        push ax
        push cx
        push si
        push di
        mov cx, dx
.next:  lodsb
        stosb
        test al, al
        jz .done
        loop .next
        mov byte [di - 1], 0
.done:  pop di
        pop si
        pop cx
        pop ax
        ret

; files_view: show a file's first window in the viewer: its first bytes are in view_text (CX of them): they are made
; into rows (files_view_build) and the widgets change to the viewer's.
;   in:  SI = the file's name, CX = the bytes in view_text (the file's first FILES_VIEW_SIZE at most)
;   out: nothing; AX, BX, CX, DX, SI, DI changed
files_view:
        mov di, files_viewed
        call files_add_text
        mov [view_read], cx
        mov word [view_base], 0
        mov word [view_base + 2], 0
        mov byte [view_depth], 0
        mov byte [files_viewing], 1
        mov bx, ui
        mov dx, viewer
        call ui_set                     ; (the list has its width now, or at the paint: files_event builds the rows then)
        mov word [view_cols], 0         ; (none built yet: the paint event builds them for the width the window has)
        mov word [list_lines + ui_widget_t.max], 0
        mov word [list_lines + ui_widget_t.value], 0
        mov word [list_lines + ui_widget_t.top], 0
        ret

; files_view_build: make rows of the window of the file in view_text, wrapped at the list's width: each row is a
; copy of up to view_cols characters in view_wrap, ended by a zero, and view_lines points at them. A line feed ends a
; row (a carriage return before it goes), a line longer than a row goes on in the next, a tab or a form feed is a
; space. It stops when the pointers or view_wrap are full, and view_used is the bytes that made the rows: the next
; window of the file starts there.
;   in:  view_read, view_text (the window), the list's width
;   out: list_lines' rows (max), view_used, view_more; AX, BX, CX, DX, SI, DI changed
files_view_build:
        push bp
        mov ax, [list_lines + ui_widget_t.w]
        mov cl, 3
        shr ax, cl
        sub ax, 2                       ; (the list's own margin and its scroll bar)
        cmp ax, FILES_WRAP_MIN
        jge .least
        mov ax, FILES_WRAP_MIN
.least: cmp ax, FILES_WRAP_MAX
        jle .width
        mov ax, FILES_WRAP_MAX
.width: mov [view_cols], ax
        mov si, view_text
        mov cx, si
        add cx, [view_read]             ; CX = the end of the window
        mov bx, cx
        mov byte [bx], 0
        mov byte [bx + 1], 0
        mov di, view_wrap
        xor dx, dx                      ; DX = the rows made
.line:  cmp si, cx
        jae .counted
        call files_row_begin
        jc .counted
        xor bp, bp                      ; BP = the characters in the row
.char:  cmp si, cx
        jae .close
        mov al, [si]
        cmp al, ASCII_LF
        je .lf
        cmp al, ASCII_CR
        jne .tab
        cmp byte [si + 1], ASCII_LF
        jne .blank
        inc si                          ; CR LF: the CR goes
        jmp .char
.tab:   cmp al, ASCII_TAB
        je .blank
        cmp al, ASCII_FF
        jne .store
.blank: mov al, ' '
.store: cmp bp, [view_cols]
        jb .put
        mov byte [di], 0                ; the row is full: this character starts the next
        inc di
        call files_row_begin
        jc .counted
        xor bp, bp
.put:   mov [di], al
        inc di
        inc bp
        inc si
        jmp .char
.lf:    inc si
        mov byte [di], 0
        inc di
        jmp .line
.close: mov byte [di], 0
.counted:
        mov [list_lines + ui_widget_t.max], dx
        sub si, view_text
        mov [view_used], si
        mov byte [view_more], 1         ; the file goes on when the window was full, or was not all made into rows
        cmp si, [view_read]
        jb .done
        cmp word [view_read], FILES_VIEW_SIZE
        je .done
        mov byte [view_more], 0
.done:  pop bp
        ret

; files_row_begin: start a row: its pointer is kept, when the table and view_wrap have room for it.
;   in:  DI = where its text goes, DX = the rows so far
;   out: CF clear and DX one more; or CF set when there is no room (DX and DI as they were)
files_row_begin:
        push ax
        push bx
        cmp dx, FILES_VIEW_LINES
        jae .full
        mov ax, di
        add ax, [view_cols]
        inc ax                          ; (its zero)
        cmp ax, view_wrap + FILES_WRAP_SIZE
        ja .full
        mov bx, dx
        shl bx, 1
        mov [view_lines + bx], di
        inc dx
        clc
        jmp .done
.full:  stc
.done:  pop bx
        pop ax
        ret

; files_view_status: the viewer's status line: the rows, where the window starts in the file, and whether the file
; goes on.
;   in:  the rows built
;   out: nothing; AX, BX, DX, SI, DI changed
files_view_status:
        mov di, files_status
        mov ax, [list_lines + ui_widget_t.max]
        xor dx, dx
        call ui_number
        mov si, txt_lines
        call files_add_text
        mov ax, [view_base]
        mov dx, [view_base + 2]
        call ui_number
        mov byte [di], 0
        cmp byte [view_more], 0
        je .end
        mov si, txt_goes_on
        call files_add_text
.end:
        mov byte [label_lines + ui_widget_t.colour], UI_TEXT
        mov bx, ui
        mov si, label_lines
        call ui_redraw
        ret

; files_view_show: the rows have been made: show them from the first (or the last), with the status line.
;   in:  CF set: the last row selected; clear: the first
;   out: nothing; AX, BX, DX, SI, DI changed
files_view_show:
        mov ax, [list_lines + ui_widget_t.max]
        jnc .first
        sub ax, 1
        adc ax, 0                       ; (an empty list: row 0)
        jmp .set
.first: xor ax, ax
.set:   mov [list_lines + ui_widget_t.value], ax
        mov word [list_lines + ui_widget_t.top], 0
        call files_view_status
        mov bx, ui
        mov si, list_lines
        call ui_redraw
        ret

; files_view_load: read the window of the file that starts at view_base: the file is opened again, lseek goes to the
; window, then FILES_VIEW_SIZE bytes are read.
;   in:  view_base
;   out: CF clear and view_read, view_text; or CF set (the file cannot be read: the rows shown are as they were)
files_view_load:
        push ax
        push bx
        push cx
        push dx
        push si
        mov bx, files_viewed
        mov cx, O_RDONLY
        call open
        jc .out
        mov [files_fd], ax
        mov bx, ax                      ; seek to the window: offset DX:CX, whence SI, from the start
        mov dx, [view_base + 2]
        mov cx, [view_base]
        mov si, SEEK_SET
        mov ax, SYS_lseek
        int SYSCALL_VECTOR
        cmp dx, -1
        je .close_failed                ; (an error leaves DX = -1; otherwise DX:AX is the position)
.read:  xor di, di                      ; DI = the bytes read
.more:  mov cx, view_text
        add cx, di
        mov dx, FILES_VIEW_SIZE
        sub dx, di
        jz .full
        mov bx, [files_fd]
        call read
        jc .close_failed
        add di, ax
        test ax, ax
        jnz .more
.full:  mov [view_read], di
        mov bx, [files_fd]
        call close
        clc
        jmp .out
.close_failed:
        mov bx, [files_fd]
        call close
        stc
.out:   pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; files_view_forward: the selection is at the last row and the file goes on: the next window.
;   in:  nothing
;   out: nothing; every register but the segment's changed
files_view_forward:
        mov ax, [view_base]
        mov dx, [view_base + 2]
        push ax                         ; (to come back to when the file cannot be read)
        push dx
        mov bl, [view_depth]
        cmp bl, FILES_VIEW_DEPTH
        jb .push
        mov si, view_stack + 4          ; (full: the oldest goes)
        mov di, view_stack
        mov cx, (FILES_VIEW_DEPTH - 1) * 2
        rep movsw
        dec bl
        dec byte [view_depth]
.push:  xor bh, bh
        shl bx, 1
        shl bx, 1
        mov [view_stack + bx], ax
        mov [view_stack + bx + 2], dx
        inc byte [view_depth]
        add ax, [view_used]
        adc dx, 0
        mov [view_base], ax
        mov [view_base + 2], dx
        call files_view_load
        pop dx
        pop ax
        jc .failed
        cmp word [view_read], 0
        je .nothing                     ; the file ended where the window did: no more
        call files_view_build
        clc
        jmp files_view_show
.nothing:
        mov byte [view_more], 0
        call .restore
        call files_view_load            ; (the window that is shown again, as it was: a resize makes rows from it)
        jmp files_view_status
.restore:
        mov [view_base], ax
        mov [view_base + 2], dx
        dec byte [view_depth]
        ret
.failed:
        call .restore
        mov dx, txt_cannot_open
        mov si, files_viewed
        mov al, UI_ERROR
        jmp files_say

; files_view_back: the selection is at the first row and a window came before: that one, from its last row.
;   in:  nothing
;   out: nothing; every register but the segment's changed
files_view_back:
        mov ax, [view_base]
        mov dx, [view_base + 2]
        push ax
        push dx
        dec byte [view_depth]
        mov bl, [view_depth]
        xor bh, bh
        shl bx, 1
        shl bx, 1
        mov ax, [view_stack + bx]
        mov dx, [view_stack + bx + 2]
        mov [view_base], ax
        mov [view_base + 2], dx
        call files_view_load
        pop dx
        pop ax
        jc .failed
        call files_view_build
        stc
        jmp files_view_show
.failed:
        mov [view_base], ax
        mov [view_base + 2], dx
        inc byte [view_depth]
        mov dx, txt_cannot_open
        mov si, files_viewed
        mov al, UI_ERROR
        jmp files_say

; files_scrolled: the viewer's list's handler: a key that moved no further (UI_EV_EDGE) at the last row goes on in
; the file, at the first goes back.
;   in:  AL = the event, SI = the list
;   out: CF clear
files_scrolled:
        cmp al, UI_EV_EDGE
        jne .done
        mov ax, [list_lines + ui_widget_t.value]
        inc ax
        cmp ax, [list_lines + ui_widget_t.max]
        jb .not_last
        cmp byte [view_more], 0
        je .done
        call files_view_forward
        jmp .done
.not_last:
        cmp word [list_lines + ui_widget_t.value], 0
        jne .done
        cmp byte [view_depth], 0
        je .done
        call files_view_back
.done:  clc
        ret
