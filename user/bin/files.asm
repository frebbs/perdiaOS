; user/bin/files.asm: /bin/files, a file manager: walk the directories, read a text file, start a program.
;
; Job: show the file system as a list one walks with the keyboard (docs/PROGRAMS.md, "files"), written with the
; widget library (docs/APPLICATIONS.md, "Writing a libui program"). The window has two faces, each a widget table,
; and ui_set changes between them:
;   - the BROWSER: the current directory's path, in a field (Tab reaches it: a path typed there and Enter go to
;     that directory), then a list of what is in it, directories first (in the second
;     accent colour, with a "/"), then files by name, each with its size in bytes and the day it was last written
;     (stat's st_size and st_mtime); devices in the third accent. Enter on a directory goes into it (chdir, so
;     the program's own current directory is always the one shown, and names need no path); Backspace goes up;
;     Enter on a file looks at its first bytes: a program (the executable format's magic, docs/EXECUTABLE.md) is
;     STARTED, in a child process as a shell starts it (fork, execve), and the browser stays; a text file is shown
;     in the viewer; anything else is said to be no text. Typing letters selects the first entry whose name
;     starts with them ("Find: clo" in the status line; the letters are forgotten after two seconds). Esc leaves;
;   - the VIEWER: a text file's lines in a scrolling list (Up, Down, Page Up, Page Down, Home, End); Esc, q or
;     Backspace go back to the browser. The file is read once into a buffer (its first FILES_VIEW_SIZE bytes, TD-203)
;     and cut into lines where its line feeds are; a line longer than the window is cut by it.
; Enter on a file is user/files/open.inc. A program started from here writes on the terminal this program was started from; a graphical one opens its own
; window beside this one. Ended children are collected on a timer tick (wait4 with WNOHANG), so none stays a zombie.
;
; The list's rows are built once per directory: a row is FILES_ROW bytes: its colour (libui's UI_COLOURED lists
; take an item's first byte as its colour), its text as shown (the name cut to the room there is, the size, the
; date), and the file's whole name for chdir, open, execve and the search. The name's room follows the window's width, so the
; directory is first read at the window's first paint, and read again when an expose brings another width.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, getdents, stat, chdir, getcwd, fork, execve, _exit, wait4, complain, \
                    math_div32, math_mul32, char_lower
%include "user/libgfx/exports.inc"
%include "user/libwin/exports.inc"
%include "user/libui/exports.inc"
        IMPORT_FROM LIBUI_NAME, ui_open, ui_close, ui_next_event, ui_redraw, ui_set, ui_focus, ui_timer, ui_number
%include "lib/time.inc"
%include "lib/tz.inc"                   ; the dates are the zone's (/etc/TZ)

FILES_MAX           equ 160             ; entries of a directory shown
FILES_ROW           equ 128             ; a row: the colour, the text shown and its zero, then the whole name
FILES_ROW_NAME      equ 64              ; where the whole name starts in a row
FILES_NAME_MAX      equ 63              ; its characters
FILES_NAME_MIN      equ 8               ; the room for a name in a row's text, at least and at most
FILES_NAME_WIDE     equ 40
FILES_SIZE_CELLS    equ 7               ; the size's room, right-aligned
FILES_AFTER_NAME    equ 20              ; a space, the size, a space, the date "2026-12-07" and one cell to spare
FILES_PATH_SIZE     equ 64              ; the current directory's path, as shown
FILES_DIRENTS       equ 512             ; bytes of directory records read at a time
FILES_VIEW_SIZE     equ 8192            ; the bytes of a text file read at a time: a window of it
FILES_VIEW_LINES    equ 384             ; the rows of a window, at most
FILES_WRAP_SIZE     equ 12288           ; the characters of those rows (each ended by a zero)
FILES_WRAP_MIN      equ 8               ; the rows' width in characters: from the list's, between these
FILES_WRAP_MAX      equ 79
FILES_VIEW_DEPTH    equ 32              ; the windows of the file remembered, to go back through
FILES_HEAD          equ 6               ; the bytes that tell a program: the magic, the version, the flags
FILES_STATUS        equ 64              ; the status line and its zero
FILES_SAID_MAX      equ 24              ; the longest message after a name in it
FILES_TICKS         equ 100             ; jiffies between two looks for ended children
FILES_TYPED_MAX     equ 15              ; the letters typed to find a name
FILES_TYPED_TICKS   equ 2               ; timer ticks without a letter after which they are forgotten
FILES_KEY_FIRST     equ '!'             ; the characters that can start a name
FILES_KEY_LAST      equ '~'
FILES_ARGS_SIZE     equ 64              ; the Arguments field's text and its zero
FILES_ARGV_MAX      equ 8               ; a program's name and arguments: at most this many words
KEY_F2              equ 0x3C            ; the key code that shows or hides the Arguments field
FILES_EXIT_NO_EXEC  equ 126             ; a child whose execve failed ends with this, as a shell's does
COLOUR_DIR          equ UI_ACCENT2
COLOUR_DEVICE       equ UI_ACCENT3
COLOUR_FILE         equ UI_TEXT
ASCII_TAB           equ 9
ASCII_LF            equ 10
ASCII_FF            equ 12
ASCII_CR            equ 13
ASCII_DEL           equ 127

        section .rodata
files_title         db "Files", 0
files_class         db "files", 0
files_device        db "/dev/win", 0
files_name          db "files", 0
files_here          db ".", 0
files_up            db "..", 0
txt_find            db "Find: ", 0
txt_items           db " items", 0
txt_more            db " items (more not shown)", 0
txt_no_dir          db "Cannot read this directory", 0
txt_cannot_open     db ": cannot be opened", 0
txt_device          db ": a device", 0
txt_library         db ": a shared library", 0
txt_binary          db ": not a text file", 0
txt_started         db ": started", 0
txt_no_start        db ": cannot be started", 0
txt_lines           db " lines at byte ", 0
txt_goes_on         db " (more)", 0

        section .data
browser:            UI_VBOX 8, 4
field_path:         UI_FIELD files_path, FILES_PATH_SIZE - 1, files_go
                    UI_RULE
list_files:         UI_LIST files_rows, FILES_ROW, 0, files_chosen, 0, UI_COLOURED
field_args:         UI_FIELD files_args, FILES_ARGS_SIZE - 1, files_args_go    ; (hidden until F2: main)
                    UI_RULE
label_status:       UI_LABEL files_status, UI_TEXT
                    UI_END
viewer:             UI_VBOX 8, 4
label_viewed:       UI_LABEL files_viewed, UI_BRIGHT
                    UI_RULE
list_lines:         UI_LIST view_lines, 0, 0, files_scrolled
                    UI_RULE
label_lines:        UI_LABEL files_status, UI_TEXT
                    UI_END
files_argv          times FILES_ARGV_MAX + 1 dw 0   ; a started program's arguments: its name, the words of the Arguments
                                        ; field, and the list's end
files_name_cells    dw 0                ; the room for a name in the rows as they are built (0: none built yet)

        section .bss
ui                  resb ui_t_size
files_viewing       resb 1              ; 1 while the viewer is shown
files_more          resb 1              ; 1 when the directory has more entries than FILES_MAX
files_typed_len     resb 1              ; the letters typed so far to find a name
files_idle          resb 1              ; timer ticks since the last of them
files_typed         resb FILES_TYPED_MAX + 1
files_count         resw 1
files_fd            resw 1
files_path          resb FILES_PATH_SIZE
files_viewed        resb FILES_NAME_MAX + 1
files_status        resb FILES_STATUS
files_stat          resb stat_t_size
files_tm            resb tm_t_size
files_number        resb UI_NUMBER_SIZE
files_dirents       resb FILES_DIRENTS
files_swap          resb FILES_ROW
files_args          resb FILES_ARGS_SIZE    ; the Arguments field's text
files_args_text     resb FILES_ARGS_SIZE    ; ... and its copy, cut into words for argv
files_rows          resb FILES_MAX * FILES_ROW
view_lines          resw FILES_VIEW_LINES
view_text           resb FILES_VIEW_SIZE + 2
view_wrap           resb FILES_WRAP_SIZE
view_base           resd 1              ; where in the file view_text starts
view_read           resw 1              ; the bytes read into it
view_used           resw 1              ; ... and the bytes of them made into rows
view_cols           resw 1              ; the rows' width in characters (0: none made yet)
view_more           resb 1              ; 1 when the file goes on after the rows
view_depth          resb 1              ; the starts of earlier windows kept
view_stack          resd FILES_VIEW_DEPTH

        section .text

; main: go to the directory named (if one is), read it, open the window and serve it.
;   in:  CX = argc, SI = argv
;   out: AX = 0, or 1 when the window cannot be opened
main:
        call tz_load
        cmp cx, 2
        jb .here
        mov bx, [si + 2]
        call chdir                      ; (a directory that cannot be entered: the current one is shown)
.here:  or byte [field_args + ui_widget_t.flags], UI_HIDDEN
        mov bx, ui                      ; (the directory is read at the first paint, when the width is known)
        mov word [bx + ui_t.handler], files_event
        mov si, files_title
        mov di, files_class
        mov dx, browser
        call ui_open
        jnc .opened_window
        mov si, files_device
        mov di, files_name
        call complain
        mov ax, 1
        ret
.opened_window:
        mov si, list_files              ; the keys go to the list first, not to the path
        call ui_focus
        mov cx, FILES_TICKS
        call ui_timer
        call ui_run
        mov bx, ui
        call ui_close
        xor ax, ax
        ret

; files_event: the handler of the events of no widget: the keys of each face, the paint (another width: the rows
; are built again), the timer (ended children are collected).
;   in:  BX = the ui_t, AL = the event, CL = a key's character
;   out: CF set to end the loop
files_event:
        cmp al, UI_EV_TICK
        jne .not_tick
        cmp byte [files_typed_len], 0   ; the letters typed are forgotten after a while
        je .reap
        inc byte [files_idle]
        cmp byte [files_idle], FILES_TYPED_TICKS
        jb .reap
        mov byte [files_typed_len], 0
        cmp byte [files_viewing], 0
        jne .reap
        call files_count_status
.reap:  mov bx, -1                      ; any child that has ended, without waiting
        xor cx, cx
        mov dx, WNOHANG
        xor si, si
        call wait4
        jc .go_on
        test ax, ax
        jg .reap
        jmp .go_on
.not_tick:
        cmp al, UI_EV_PAINT
        jne .not_paint
        cmp byte [files_viewing], 0
        je .browser_paint
        call files_view_fit             ; the viewer: rows for the width it has
        jmp .go_on
.browser_paint:
        call files_room
        cmp ax, [files_name_cells]
        je .go_on
        mov [files_name_cells], ax
        push word [list_files + ui_widget_t.value]
        call files_load
        pop word [list_files + ui_widget_t.value]
        jmp .go_on
.not_paint:
        cmp al, UI_EV_KEY
        jne .go_on
        test cl, cl
        jnz .character
        cmp byte [files_viewing], 0
        jne .go_on
        cmp ch, KEY_F2                  ; F2: the Arguments field is shown, or hidden again
        jne .not_f2
        call files_toggle_args
        jmp .go_on
.not_f2:
        call files_file_key             ; F5 copy, Delete, F6 rename (user/files/ops.inc)
        jmp .go_on
.character:
        cmp cl, UI_KEY_ESC
        je .back
        cmp byte [files_viewing], 0
        je .browsing
        cmp cl, 'q'
        je .back
        cmp cl, UI_KEY_BACKSPACE
        je .back
        jmp .go_on
.browsing:
        cmp cl, UI_KEY_BACKSPACE
        jne .not_up
        mov bx, files_up
        call chdir
        call files_load
        jmp .go_on
.not_up:
        cmp cl, FILES_KEY_FIRST
        jb .go_on
        cmp cl, FILES_KEY_LAST
        ja .go_on
        call files_find
.go_on: clc
        ret
.back:  cmp byte [files_viewing], 0
        je .leave
        mov byte [files_viewing], 0     ; the viewer: back to the browser
        call files_count_status
        mov bx, ui
        mov dx, browser
        call ui_set
        mov si, list_files
        call ui_focus
        clc
        ret
.leave: stc
        ret

; files_view_fit: the viewer's rows are made for the list's width: made again (from the window's first row) when the
; width has changed, or at the first paint.
;   in:  nothing
;   out: nothing; every register but the segment's changed
files_view_fit:
        mov ax, [list_lines + ui_widget_t.w]
        mov cl, 3
        shr ax, cl
        sub ax, 2
        cmp ax, FILES_WRAP_MIN
        jge .least
        mov ax, FILES_WRAP_MIN
.least: cmp ax, FILES_WRAP_MAX
        jle .width
        mov ax, FILES_WRAP_MAX
.width: cmp ax, [view_cols]
        je .done
        call files_view_build
        clc
        call files_view_show
.done:  ret

; files_toggle_args: show the Arguments field (under the list, with the keys going to it: what is typed there is given to
; the next program Enter starts, as its arguments) or hide it again (no arguments), and give the keys back to the list.
;   in:  nothing
;   out: nothing; every register but the segment's changed
files_toggle_args:
        xor byte [field_args + ui_widget_t.flags], UI_HIDDEN
        mov bx, ui
        xor si, si
        call ui_redraw                  ; (the whole window: the list gives or takes the field's room)
        mov si, list_files
        test byte [field_args + ui_widget_t.flags], UI_HIDDEN
        jnz .focus
        mov si, field_args
.focus: call ui_focus
        ret

; files_args_go: the Arguments field's handler: Enter gives the keys back to the list.
;   in:  AL = the event
;   out: CF clear
files_args_go:
        cmp al, UI_EV_ACTIVATE
        jne .done
        mov bx, ui
        mov si, list_files
        call ui_focus
.done:  clc
        ret

; files_find: a letter typed in the browser: with those typed just before, the start of a name: the first entry
; whose name starts so (capitals as small letters) is selected; a letter that fits no name is not taken.
;   in:  CL = the letter
;   out: nothing; AX, BX, CX, DX, SI, DI changed
files_find:
        mov bl, [files_typed_len]
        xor bh, bh
        cmp bl, FILES_TYPED_MAX
        jae .done
        mov al, cl
        call char_lower
        mov [files_typed + bx], al
        mov byte [files_typed + bx + 1], 0
        mov si, files_rows + FILES_ROW_NAME     ; SI = an entry's name, DX = its number
        xor dx, dx
.entry: cmp dx, [files_count]
        jae .none
        push si
        mov di, files_typed
.char:  mov ah, [di]
        test ah, ah
        jz .found
        mov al, [si]
        call char_lower
        inc si
        inc di
        cmp al, ah
        je .char
        pop si
        add si, FILES_ROW
        inc dx
        jmp .entry
.found: pop si
        inc bl
        mov [files_typed_len], bl
        mov byte [files_idle], 0
        mov [list_files + ui_widget_t.value], dx
        mov bx, ui
        mov si, list_files
        call ui_redraw
        mov di, files_status
        mov si, txt_find
        call files_add_text
        mov si, files_typed
        call files_add_text
        mov al, UI_TEXT
        jmp files_show_status
.none:  mov byte [files_typed + bx], 0  ; no name starts so: the letter is dropped
.done:  ret

; files_room: the room for a name in a row, from the list's width: what the size and the date leave.
;   in:  nothing
;   out: AX = cells, between FILES_NAME_MIN and FILES_NAME_WIDE
files_room:
        mov ax, [list_files + ui_widget_t.w]
        shr ax, 1
        shr ax, 1
        shr ax, 1
        sub ax, FILES_AFTER_NAME + 2    ; (and the list's own two cells: its margin and its scroll bar)
        cmp ax, FILES_NAME_MIN
        jge .most
        mov ax, FILES_NAME_MIN
.most:  cmp ax, FILES_NAME_WIDE
        jle .done
        mov ax, FILES_NAME_WIDE
.done:  ret

; files_load: read the current directory: its path for the heading, its entries as rows, sorted; the list starts
; at its first row again, and the status line counts the entries.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
files_load:
        mov byte [files_typed_len], 0
        mov word [files_count], 0
        mov byte [files_more], 0
        mov bx, files_path
        mov cx, FILES_PATH_SIZE
        call getcwd
        jnc .path
        mov word [files_path], '?'
.path:  mov bx, files_here
        mov cx, O_RDONLY
        call open
        jc .listed
        mov [files_fd], ax
.batch: mov bx, [files_fd]
        mov cx, files_dirents
        mov dx, FILES_DIRENTS
        call getdents                   ; AX = the bytes of records
        jc .close
        test ax, ax
        jz .close
        mov bx, files_dirents
        add ax, bx
        mov dx, ax                      ; DX = the end of the records
.record:
        cmp bx, dx
        jae .batch
        lea si, [bx + dirent_t.name]
        cmp word [si], '.'              ; "." itself is not shown (".." is: the way up)
        je .skip
        cmp word [files_count], FILES_MAX
        jb .add
        mov byte [files_more], 1
        jmp .close
.add:   call files_add
.skip:  add bx, [bx + dirent_t.reclen]
        jmp .record
.close: mov bx, [files_fd]
        call close
        call files_sort
.listed:
        mov ax, [files_count]
        mov [list_files + ui_widget_t.max], ax
        xor ax, ax
        mov [list_files + ui_widget_t.value], ax
        mov [list_files + ui_widget_t.top], ax
        call files_count_status
        mov bx, ui
        mov si, list_files
        call ui_redraw
        mov si, files_path              ; the path's field: its cursor at the end
        xor ax, ax
.end:   cmp byte [si], 0
        je .field
        inc si
        inc ax
        jmp .end
.field: mov [field_path + ui_widget_t.value], ax
        mov word [field_path + ui_widget_t.top], 0
        mov si, field_path
        call ui_redraw
        ret

; files_count_status: the status line of the browser: how many entries the directory has.
;   in:  nothing
;   out: nothing; AX, BX, DX, SI, DI changed
files_count_status:
        mov di, files_status
        mov ax, [files_count]
        xor dx, dx
        call ui_number
        mov si, txt_items
        cmp byte [files_more], 0
        je .text
        mov si, txt_more
.text:  call files_add_text
        mov al, UI_TEXT
                                        ; (and on into files_show_status)
; files_show_status: draw the status line again, in a colour.
;   in:  AL = the colour (files_status holds the text)
;   out: nothing; BX, SI changed
files_show_status:
        mov [label_status + ui_widget_t.colour], al
        mov [label_lines + ui_widget_t.colour], al
        mov bx, ui
        mov si, label_status
        call ui_redraw
        mov si, label_lines
        call ui_redraw
        ret

; files_say: the status line: a file's name and what is said of it.
;   in:  SI = the name, DX = the message (it starts with ": "), AL = the colour
;   out: nothing; BX, SI, DI changed
files_say:
        push cx
        mov di, files_status
        mov cx, FILES_STATUS - FILES_SAID_MAX - 1       ; the name, cut to leave room for the message
.name:  mov ah, [si]
        test ah, ah
        jz .said
        mov [di], ah
        inc si
        inc di
        loop .name
.said:  pop cx
        mov si, dx
        call files_add_text
        jmp files_show_status

; files_add_text: add a text to a text being built.
;   in:  SI = the text, DI = where it goes
;   out: DI = the end (its zero)
files_add_text:
        push ax
.next:  mov al, [si]
        mov [di], al
        test al, al
        jz .done
        inc si
        inc di
        jmp .next
.done:  pop ax
        ret

; files_add: add a directory entry to the rows: its kind, size and date from stat, its text and its whole name.
; An entry stat cannot find is left out.
;   in:  SI = the entry's name
;   out: nothing; AX, CX, DI changed
files_add:
        push bx
        push dx
        push si
        mov bx, si
        mov cx, files_stat
        call stat
        jc .done
        mov ax, [files_count]
        mov cx, FILES_ROW
        mul cx
        mov di, ax
        add di, files_rows              ; DI = the row
        inc word [files_count]
        mov ax, [files_stat + stat_t.mode]
        and ax, S_IFMT
        mov cl, COLOUR_DIR
        cmp ax, S_IFDIR
        je .kind
        mov cl, COLOUR_DEVICE
        cmp ax, S_IFCHR
        je .kind
        cmp ax, S_IFBLK
        je .kind
        mov cl, COLOUR_FILE
.kind:  mov [di], cl
        push di
        push cx
        mov cx, FILES_ROW_NAME - 2      ; the text: blanks to write the parts into
        inc di
.blank: mov byte [di], ' '
        inc di
        loop .blank
        pop cx
        pop di
        push si
        lea bx, [di + FILES_ROW_NAME]   ; the whole name (cut at FILES_NAME_MAX: such a file cannot be opened here)
        mov ch, FILES_NAME_MAX
.whole: mov al, [si]
        mov [bx], al
        test al, al
        jz .named
        inc si
        inc bx
        dec ch
        jnz .whole
        mov byte [bx], 0
.named: pop si
        lea bx, [di + 1]                ; the name shown: as much as there is room for, a directory's with "/"
        mov dx, [files_name_cells]
.shown: mov al, [si]
        test al, al
        jz .slash
        mov [bx], al
        inc si
        inc bx
        dec dx
        jnz .shown
        jmp .size
.slash: cmp cl, COLOUR_DIR
        jne .size
        mov byte [bx], '/'
.size:  lea bx, [di + 2]
        add bx, [files_name_cells]      ; BX = where the size's room starts
        cmp cl, COLOUR_FILE
        jne .date
        push di
        mov ax, [files_stat + stat_t.size]
        mov dx, [files_stat + stat_t.size + 2]
        mov di, files_number
        call ui_number
        mov ax, di
        sub ax, files_number            ; AX = its digits: it ends where its room ends
        mov si, files_number
        add bx, FILES_SIZE_CELLS
        sub bx, ax
        mov di, bx
        mov cx, ax
        rep movsb
        mov bx, di
        pop di
        jmp .dated
.date:  add bx, FILES_SIZE_CELLS
.dated: inc bx                          ; BX = where the date goes
        mov byte [bx], 0
        mov ax, [files_stat + stat_t.mtime]
        mov dx, [files_stat + stat_t.mtime + 2]
        mov cx, ax
        or cx, dx
        jz .done                        ; no time kept (a file of /tmp, a device)
        call tz_local
        push bx
        mov bx, files_tm
        call time_to_civil
        pop di
        mov ax, [files_tm + tm_t.year]
        xor dx, dx
        call ui_number
        mov al, [files_tm + tm_t.month]
        call files_two
        mov al, [files_tm + tm_t.day]
        call files_two
.done:  pop si
        pop dx
        pop bx
        ret

; files_two: add "-07" to a date being written: a dash and a number as two digits.
;   in:  AL = the number (0-99), DI = where it goes
;   out: DI = the end (its zero)
files_two:
        mov byte [di], '-'
        aam                             ; AH = the tens, AL = the units
        add ax, '00'
        mov [di + 1], ah
        mov [di + 2], al
        add di, 3
        mov byte [di], 0
        ret

; files_before: does one row come before another? Directories come before everything else, then names in the
; alphabet's order, capitals as small letters.
;   in:  SI = a row, DI = another
;   out: CF set when the first comes before the second
files_before:
        push ax
        push si
        push di
        mov al, [si]
        mov ah, [di]
        cmp al, ah
        je .names
        cmp al, COLOUR_DIR
        je .first
        cmp ah, COLOUR_DIR
        je .second
.names: add si, FILES_ROW_NAME
        add di, FILES_ROW_NAME
.next:  mov al, [di]
        call char_lower
        mov ah, al
        mov al, [si]
        call char_lower
        cmp al, ah
        jb .first
        ja .second
        inc si
        inc di
        test al, al
        jnz .next
.second:
        clc
        jmp .done
.first: stc
.done:  pop di
        pop si
        pop ax
        ret

; files_sort: put the rows in order (files_before), by selection: for each place in turn, the row that comes
; first of those from there on is found and swapped into it. Slow for long lists, and short to write; a
; directory here has at most FILES_MAX entries.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
files_sort:
        mov bx, files_rows              ; BX = the place being filled
        mov ax, [files_count]
        mov cx, FILES_ROW
        mul cx
        add ax, files_rows
        mov dx, ax                      ; DX = the rows' end
.place: mov si, bx                      ; SI = the first row found so far
        lea di, [bx + FILES_ROW]
        cmp di, dx
        jae .done
.look:  xchg si, di
        call files_before               ; (is the row looked at before the first so far?)
        xchg si, di
        jnc .later
        mov si, di
.later: add di, FILES_ROW
        cmp di, dx
        jb .look
        cmp si, bx
        je .placed
        push si                         ; swap the two rows, through files_swap
        mov di, files_swap
        mov cx, FILES_ROW
        rep movsb
        pop di
        push bx
        mov si, bx
        mov cx, FILES_ROW
        rep movsb
        pop di
        mov si, files_swap
        mov cx, FILES_ROW
        rep movsb
.placed:
        add bx, FILES_ROW
        jmp .place
.done:  ret

; files_go: the path field's handler: Enter goes to the directory typed (one that cannot be entered is said so, and
; the directory shown stays); the keys are the list's again.
;   in:  AL = the event, BX = the ui_t
;   out: CF clear
files_go:
        cmp al, UI_EV_ACTIVATE
        jne .done
        mov bx, files_path
        call chdir
        jc .failed
        call files_load
        mov bx, ui
        mov si, list_files
        call ui_focus
        jmp .done
.failed:
        mov si, files_path
        mov dx, txt_cannot_open
        mov al, UI_ERROR
        call files_say
.done:  clc
        ret

; files_chosen: the list's handler: Enter on a row: go into a directory, or look at a file and start or show it.
;   in:  AL = the event, SI = the list
;   out: CF clear
files_chosen:
        cmp al, UI_EV_ACTIVATE
        jne .done
        mov byte [files_typed_len], 0   ; (a name found and chosen: the next letters start another)
        mov ax, [list_files + ui_widget_t.value]
        mov cx, FILES_ROW
        mul cx
        mov si, ax
        add si, files_rows
        mov cl, [si]                    ; CL = its kind, SI = its whole name
        add si, FILES_ROW_NAME
        cmp cl, COLOUR_DIR
        jne .not_dir
        mov bx, si
        call chdir
        mov dx, txt_cannot_open
        jc .failed
        call files_load
        jmp .done
.not_dir:
        mov dx, txt_device
        cmp cl, COLOUR_DEVICE
        je .failed                      ; (a device may never answer a read: it is not opened)
        call files_open
        jmp .done
.failed:
        mov al, UI_ERROR
        call files_say
.done:  clc
        ret

%include "user/files/open.inc"
%include "user/files/ops.inc"
%include "user/libui/run.inc"
%include "user/libc/libc_shared.inc"
