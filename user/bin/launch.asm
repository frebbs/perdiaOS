; user/bin/launch.asm: /bin/launch: the application launcher: list the installed applications, filter, run one.
;
; Job: perdiaOS's launcher (docs/APPLICATIONS.md), which Alt+R opens as a small FLOATING WINDOW in the middle of the
; screen (the window manager's "exec, [float; size 336 324; notitle] launch" bind), or typed in a shell. It reads
; every MANIFEST in /usr/share/apps and in /apps/share/apps when the applications disk is mounted (or the directory
; given as its argument, which is read alone): a file NAME.app in the syntax of
; /etc/wm.conf (lib/conf.inc; docs/APPLICATIONS.md, "Manifests"), one per application, saying its name, the command
; that runs it, a comment, its category, and how its window opens. It shows a search field ("Run: "), then the
; applications sorted by name, a line each: a dot in its category's colour, the name, the comment; the chosen line
; is a pill in the accent colour. Typing filters the list (the letters typed must be in the name, the comment or the category, in any case), Up
; and Down move the pill, Backspace takes a letter back and Ctrl+U all of them, Enter runs the chosen application
; and Esc leaves. A CLICK of the mouse on a line runs that application: the launcher asks its terminal to report
; clicks (ESC [ ? 1000 h, as xterm's programs do) and reads each as three characters: GS, the column, the row.
;
; RUNNING. Decided 2026-12-07: the launcher ASKS THE WINDOW SERVER to start the application
; (ioctl(0, VT_WMSPAWN, command): user/wm/spawn.inc) and ends: its floating window closes at once and the
; application opens as a window of its own, tiled like any other, or as its manifest says: "workspace = n" (on
; that workspace, which is shown), "float = true" and "size = WxH" (floating, in that size). The command sent is
; an "exec" bind's argument: the manifest's rule in brackets, then its exec line ("[workspace 3;float;size 320
; 240] calc"). Where no window server can take the request (the launcher typed in the console's shell, tty1), the
; launcher becomes the application in its own process (execve), as a shell's "exec" does: the application takes
; over the terminal. The command is split at spaces; its first word is the program, looked for in /bin unless it
; has a "/" ("date" is /bin/date; a program not there is looked for in /apps/bin), as the shell finds one.
;
; THE TERMINAL. The launcher needs each key as it is typed, not whole lines: it turns the terminal's canonical mode
; off (tcsetattr, ICANON and ECHO off: kernel/syscall/sys_tty.inc) and puts it back before it leaves or runs an
; application. Up and Down then come as ESC [ A and ESC [ B, Esc as a lone 1Bh, Enter as CR. It ignores SIGINT, so
; Ctrl+C makes its read fail (-EINTR) and it leaves as for Esc, with the terminal put back; an application it
; becomes gets SIGINT's default action back first. The screen is drawn again after each key with ANSI escapes
; (ESC [ 2 J, ESC [ H, colours: user/wm/ansi.inc), all of it in one write. Its size is the terminal's (TIOCGWINSZ):
; the list takes the rows the window has, and at most LAUNCH_COLS_MAX columns.
;
; MISTAKES. A manifest with a mistake is skipped, and the launcher says why under its list, with the file and the
; line, as /bin/wmconf does: "launch: /usr/share/apps/x.app:3: no such setting: nmae". So is one with no name or no
; command, a workspace not from 1 to 9, or a size that is not WxH. A directory that cannot be read is said so too
; ("launch: /nope: No such file or directory"), and the list is empty; Esc still leaves.
;
; The manifests are read by user/libapp/apps.inc, which says what each may hold. Limits: APPS_MAX applications,
; LAUNCH_ROWS_MAX of them shown at once (the list scrolls with the pill).

LAUNCH_FILTER_MAX   equ 20              ; letters typed
LAUNCH_ROWS_MAX     equ 16              ; applications shown at once, at most
LAUNCH_ROWS_AROUND  equ 6               ; the lines that are not the list: a margin, the field, a rule, a blank, the help, a note
LAUNCH_ROWS_DEFAULT equ 24              ; a terminal that cannot say its size: 24 rows of 40 columns
LAUNCH_COLS_MAX     equ 40              ; the widest the list is drawn (the launcher's own window has 40 columns)
LAUNCH_COLS_MIN     equ 28
LAUNCH_NAME_COLS    equ 12              ; a line: a margin, the pill's end, the dot, a space, the name, a space, the
LAUNCH_AROUND_COLS  equ 19              ;   comment, the pill's end, a margin: 19 columns that are not the comment
LAUNCH_FIELD_COL    equ 8               ; the field's first column, counted from 1: after the margin and "Run: "
LAUNCH_BIN_DIR_SIZE equ 5               ; "/bin/"
LAUNCH_APPS_DIR_SIZE equ 10             ; "/apps/bin/"
LAUNCH_OUT_SIZE     equ 3072            ; a whole screen, written at once
LAUNCH_ELLIPSIS_LEN equ 3               ; "..." closes a text cut to its column
LAUNCH_ARGS_MAX     equ 8
LAUNCH_KEY_SIZE     equ 8               ; one read: a key, or its escape sequence
LAUNCH_CLICK_SIZE   equ 3               ; a click as the terminal reports it: KEY_CLICK, the column, the row
LAUNCH_CLICK_FIRST  equ 33              ; its first column and row
LAUNCH_LIST_ROW     equ 3               ; the list's first row on the screen: under the margin, the field and the rule
LAUNCH_SPAWN_SIZE   equ 96              ; a spawn request's text, its zero included (the kernel takes no more)
KEY_BACKSPACE       equ 0x08
KEY_LF              equ 0x0A
KEY_CR              equ 0x0D
KEY_CTRL_U          equ 0x15
KEY_ESC             equ 0x1B
KEY_CLICK           equ 0x1D            ; GS: a click of the mouse follows (user/wm/pointer.inc)
KEY_DELETE          equ 0x7F
KEY_FIRST_PRINTABLE equ ' '
KEY_LAST_PRINTABLE  equ '~'
GLYPH_RULE          equ 0xC4            ; the font's (fonts/perdia8x16.txt): a horizontal line,
GLYPH_PILL_LEFT     equ 0x88            ;   a pill's two ends,
GLYPH_PILL_RIGHT    equ 0x89
GLYPH_DOT           equ 0x8A            ;   a dot

%include "user/libc/crt0.inc"
%include "lib/conf.inc"                 ; the reader of the manifests' syntax
%include "user/libapp/apps.inc"         ; the manifests, read into a list

        section .rodata
program_name        db "launch", 0
default_dir         db "/usr/share/apps", 0
apps_disk_dir       db "/apps/share/apps", 0       ; the applications disk's manifests, read after the system's
bin_dir             db "/bin/", 0
apps_bin_dir        db "/apps/bin/", 0             ; and its programs, looked for when a command is not in /bin
text_title          db "Run: ", 0
text_cursor         db "_", 0
text_nothing        db "  (no applications)", 10, 0
text_no_match       db "  (none matches)", 10, 0
text_help           db "Enter run   Esc leave", 0
text_workspace      db "workspace ", 0
text_float          db "float", 0
text_size           db ";size ", 0
ansi_clear          db KEY_ESC, "[2J", KEY_ESC, "[H", 0
ansi_chosen         db KEY_ESC, "[0;30;106m", 0      ; the chosen line: the background's colour on the accent (cyan)
ansi_accent         db KEY_ESC, "[0;96m", 0         ; the pill's ends: the accent on the background
ansi_prompt         db KEY_ESC, "[1;36m", 0         ; the prompt: the accent
ansi_bright         db KEY_ESC, "[0;97m", 0         ; what is typed, and the names: bright text
ansi_dim            db KEY_ESC, "[90m", 0           ; the rule and the help: the line colour
ansi_colour         db KEY_ESC, "[9", 0             ; a category's colour: ESC [ 9 n m, n from 1 to 6
ansi_normal         db KEY_ESC, "[0m", 0
ansi_field          db KEY_ESC, "[2;", 0
ansi_mouse_on       db KEY_ESC, "[?1000h", 0        ; "report the mouse's clicks" (xterm's; user/wm/ansi.inc)
ansi_mouse_off      db KEY_ESC, "[?1000l", 0

        section .bss
shown               resw APPS_MAX       ; the applications the filter lets through, by name
shown_count         resw 1
chosen              resw 1              ; the marked one, an index in shown
list_rows           resw 1              ; the applications shown at once
list_cols           resw 1              ; the columns the list is drawn in
list_first          resw 1              ; the first application shown (the list scrolls)
click_left          resb 1              ; the characters of a click still to come
filter              resb LAUNCH_FILTER_MAX + 1
filter_len          resw 1
out_buffer          resb LAUNCH_OUT_SIZE
out_len             resw 1
key                 resb LAUNCH_KEY_SIZE
saved_modes         resb termios_t_size ; the terminal's modes as they were
key_modes           resb termios_t_size ; the same, canonical mode off
have_modes          resb 1              ; 1 when standard input is a terminal (its modes were read)
window_size         resb winsize_t_size ; the terminal's size in cells
run_line            resb APPS_EXEC_SIZE
run_path            resb LAUNCH_BIN_DIR_SIZE + APPS_EXEC_SIZE       ; "/bin/" and a name
run_apps_path       resb LAUNCH_APPS_DIR_SIZE + APPS_EXEC_SIZE      ; "/apps/bin/" and a name
more_apps           resb 1              ; 1: the applications disk's manifests are read too (no directory was named)
run_argv            resw LAUNCH_ARGS_MAX + 1
run_workspace       resw 1              ; the application's workspace (its manifest's), or 0
spawn_line          resb LAUNCH_SPAWN_SIZE + 16     ; the request: the manifest's rule, then its command

        section .text

; main: read the manifests, then show the list and act on each key until Enter runs an application or Esc leaves.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0
main:
        mov ax, default_dir
        mov byte [more_apps], 1
        cmp cx, 2
        jb .dir
        mov ax, [si + 2]                ; argv[1]
        mov byte [more_apps], 0         ; (a directory was named: that one alone)
.dir:   mov si, ax                      ; SI = the directory
        mov bx, SIGINT
        mov cx, SIG_IGN
        call signal                     ; Ctrl+C: the read fails, and the launcher leaves tidily
        mov di, program_name
        call apps_load                  ; (user/libapp/apps.inc)
        cmp byte [more_apps], 0
        je .loaded
        mov bx, apps_disk_dir           ; the applications disk, when it is mounted: its manifests join the list
        mov cx, O_RDONLY
        call open
        jc .loaded                      ; (no disk in drive B:: nothing to add, and nothing said)
        mov bx, ax
        call close
        mov si, apps_disk_dir
        mov di, program_name
        call apps_load
.loaded:
        call apply_filter
        call keys_mode
        call measure
        mov si, ansi_mouse_on
        call out_str                    ; (sent with the first screen)
.loop:  call draw
        jc .leave                       ; Ctrl+C stopped the drawing
        mov bx, STDIN
        mov cx, key
        mov dx, LAUNCH_KEY_SIZE
        call read                       ; AX = the bytes of one key
        jc .leave                       ; Ctrl+C (-EINTR), or the window closed (-EIO)
        test ax, ax
        jz .leave
        call do_key
        jnc .loop
.leave: call lines_mode
        mov si, ansi_mouse_off
        call out_str
        mov si, ansi_clear
        call out_str
        call out_flush
        xor ax, ax
        ret

; measure: how much of the terminal the list takes: its rows less the lines round the list (at most
; LAUNCH_ROWS_MAX), and its columns up to LAUNCH_COLS_MAX. A terminal that cannot say its size counts as 24 x 40.
;   in:  nothing
;   out: nothing (list_rows, list_cols)
measure:
        push ax
        push bx
        push cx
        push dx
        mov word [window_size + winsize_t.row], LAUNCH_ROWS_DEFAULT
        mov word [window_size + winsize_t.col], LAUNCH_COLS_MAX
        mov bx, STDOUT
        mov cx, TIOCGWINSZ
        mov dx, window_size
        call ioctl                      ; (an error leaves the size as set above)
        mov ax, [window_size + winsize_t.row]
        sub ax, LAUNCH_ROWS_AROUND
        cmp ax, 1
        jge .least
        mov ax, 1
.least: cmp ax, LAUNCH_ROWS_MAX
        jle .rows
        mov ax, LAUNCH_ROWS_MAX
.rows:  mov [list_rows], ax
        mov ax, [window_size + winsize_t.col]
        cmp ax, LAUNCH_COLS_MIN
        jge .narrow
        mov ax, LAUNCH_COLS_MIN
.narrow:
        cmp ax, LAUNCH_COLS_MAX
        jle .cols
        mov ax, LAUNCH_COLS_MAX
.cols:  mov [list_cols], ax
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; do_key: act on one key read: a character, or an escape sequence (Up, Down).
;   in:  AX = its bytes, in key
;   out: CF set when the launcher is to leave (Esc, or an application was asked for); else CF clear
do_key:
        mov bl, [key]
        cmp ax, 3
        jb .one
        cmp bl, KEY_ESC
        jne .done
        mov al, [key + 2]               ; ESC [ A or ESC [ B
        cmp al, 'A'
        je .up
        cmp al, 'B'
        je .down
        jmp .done
.one:   cmp byte [click_left], 0
        je .key
        dec byte [click_left]           ; a click's column (not used: a line is chosen whole), then its row
        jnz .done
        mov al, bl
        sub al, LAUNCH_CLICK_FIRST + LAUNCH_LIST_ROW
        jb .done                        ; above the list
        xor ah, ah
        cmp ax, [list_rows]
        jae .done
        add ax, [list_first]
        cmp ax, [shown_count]
        jae .done                       ; under its last line
        mov [chosen], ax
        jmp .run
.key:   cmp bl, KEY_CLICK
        jne .typed
        mov byte [click_left], LAUNCH_CLICK_SIZE - 1    ; a click of the mouse: two more characters follow
        jmp .done
.typed:   cmp bl, KEY_ESC
        je .leave
        cmp bl, KEY_CR
        je .run
        cmp bl, KEY_LF
        je .run
        cmp bl, KEY_BACKSPACE
        je .back
        cmp bl, KEY_DELETE
        je .back
        cmp bl, KEY_CTRL_U
        je .clear
        cmp bl, KEY_FIRST_PRINTABLE
        jb .done
        cmp bl, KEY_LAST_PRINTABLE
        ja .done
        mov di, [filter_len]            ; a letter: to the filter
        cmp di, LAUNCH_FILTER_MAX
        jae .done
        mov [filter + di], bl
        inc word [filter_len]
        jmp .filtered
.back:  cmp word [filter_len], 0
        je .done
        dec word [filter_len]
        jmp .filtered
.clear: mov word [filter_len], 0
.filtered:
        call apply_filter
        jmp .done
.up:    cmp word [chosen], 0
        je .done
        dec word [chosen]
        jmp .done
.down:  mov ax, [chosen]
        inc ax
        cmp ax, [shown_count]
        jae .done
        mov [chosen], ax
        jmp .done
.run:   cmp word [shown_count], 0
        je .done
        mov bx, [chosen]
        shl bx, 1
        mov bx, [shown + bx]
        jmp run_app                     ; (CF as it returns it)
.done:  clc
        ret
.leave: stc
        ret

; keys_mode: the terminal gives each key as it is typed, not echoed (canonical mode, echo and ICRNL off); its modes
; before are kept.
;   in:  nothing
;   out: nothing
keys_mode:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov bx, STDIN
        mov cx, saved_modes
        call tcgetattr
        jc .done                        ; not a terminal: lines it is
        mov byte [have_modes], 1
        mov si, saved_modes
        mov di, key_modes
        mov cx, termios_t_size
        rep movsb
        and byte [key_modes + termios_t.lflag], ~(ICANON | ECHO) & 0xFF
        and word [key_modes + termios_t.iflag], ~ICRNL & 0xFFFF ; Enter reads as CR, as a raw terminal's
        mov dx, key_modes
        call set_modes
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; lines_mode: the terminal's modes back as they were before keys_mode.
;   in:  nothing
;   out: nothing
lines_mode:
        push dx
        mov dx, saved_modes
        call set_modes
        pop dx
        ret

; set_modes: set the terminal's modes, when it is one.
;   in:  DX = a termios_t
;   out: nothing
set_modes:
        cmp byte [have_modes], 0
        je .done
        push ax
        push bx
        push cx
        mov bx, STDIN
        mov cx, TCSANOW
        call tcsetattr
        pop cx
        pop bx
        pop ax
.done:  ret

; run_app: run an application: ask the window server to start it in a window of its own (the file's header,
; RUNNING); where none can be asked, become it in this process (execve), and come back only when it cannot be run,
; with a note saying why.
;   in:  BX = the application (an app_t)
;   out: CF set when the server was asked (the launcher leaves); CF clear when the program could not be run; AX,
;        BX, CX, DX, SI, DI changed
run_app:
        mov ax, [bx + app_t.workspace]
        mov [run_workspace], ax
        call spawn_build                ; spawn_line
        call lines_mode                 ; the terminal as it was, for whoever has it next
        push bx
        mov bx, STDIN
        mov cx, VT_WMSPAWN
        mov dx, spawn_line
        call ioctl
        pop bx
        jc .become                      ; no window server, or the console's terminal: as a shell's "exec"
        stc
        ret
.become:
        lea si, [bx + app_t.exec]
        mov di, run_line
        mov cx, APPS_EXEC_SIZE - 1
        call str_copy
        mov si, di
        mov di, run_argv                ; the words: argv
        mov cx, LAUNCH_ARGS_MAX
.word:  call str_skip_spaces
        cmp byte [si], 0
        je .end
        mov [di], si
        inc di
        inc di
.char:  lodsb
        cmp al, ' '
        je .cut
        test al, al
        jnz .char
        jmp .end
.cut:   mov byte [si - 1], 0
        loop .word
.end:   mov word [di], 0
        mov si, [run_argv]
        test si, si
        jz .failed_quiet                ; (a command of spaces only: a manifest with no exec is not listed)
        call program_path               ; SI = the path
        mov bx, SIGINT
        mov cx, SIG_DFL
        call signal                     ; the application's Ctrl+C ends it
        push si
        mov si, ansi_mouse_off
        call out_str
        mov si, ansi_clear
        call out_str
        call out_flush
        call move_window
        pop bx                          ; BX = the path
        mov cx, run_argv
        mov dx, [environ]
        call execve                     ; AX = -errno: it could not be run
        cmp ax, -ENOENT
        jne .not_run
        cmp byte [run_path], 0
        je .not_run                     ; (a path as given: nothing more to try)
        mov si, apps_bin_dir            ; not in /bin: on the applications disk, if it is there
        mov di, run_apps_path
        mov cx, LAUNCH_APPS_DIR_SIZE
        call str_copy
        add di, cx
        mov si, [run_argv]
        mov cx, APPS_EXEC_SIZE - 1
        call str_copy
        mov bx, run_apps_path
        mov cx, run_argv
        mov dx, [environ]
        call execve
.not_run:
        push ax
        mov bx, SIGINT
        mov cx, SIG_IGN
        call signal
        pop ax
        mov si, run_path
        cmp byte [run_path], 0
        jne .say
        mov si, [run_argv]
.say:   call apps_note_error
.failed_quiet:
        call keys_mode
        clc
        ret

; spawn_build: an application's spawn request: its manifest's rule in brackets (when it names a workspace, or
; floats), then its command: "[workspace 3;float;size 320 240] calc", "date".
;   in:  BX = the application (an app_t)
;   out: nothing (spawn_line); AX, CX, SI, DI changed
spawn_build:
        mov di, spawn_line
        mov ax, [bx + app_t.workspace]
        or al, [bx + app_t.float]
        jz .command                     ; no rule
        mov al, '['
        stosb
        cmp word [bx + app_t.workspace], 0
        je .float
        mov si, text_workspace
        call .text
        mov ax, [bx + app_t.workspace]
        call .number
        cmp byte [bx + app_t.float], 0
        je .close
        mov al, ';'
        stosb
.float: cmp byte [bx + app_t.float], 0
        je .close
        mov si, text_float
        call .text
        cmp word [bx + app_t.w], 0
        je .close
        mov si, text_size
        call .text
        mov ax, [bx + app_t.w]
        call .number
        mov al, ' '
        stosb
        mov ax, [bx + app_t.h]
        call .number
.close: mov ax, '] '
        stosw
.command:
        lea si, [bx + app_t.exec]
        mov cx, APPS_EXEC_SIZE - 1
        jmp str_copy
.text:  lodsb                           ; the string at SI to DI
        test al, al
        jz .copied
        stosb
        jmp .text
.copied:
        ret
.number:                                ; AX in decimal at DI
        push bx
        push dx
        xor cx, cx
        mov bx, 10
.digit: xor dx, dx
        div bx
        push dx
        inc cx
        test ax, ax
        jnz .digit
.put:   pop ax
        add al, '0'
        stosb
        loop .put
        pop dx
        pop bx
        ret

; move_window: move the launcher's window to the application's workspace, when its manifest names one; a launcher
; with no window of its own (typed in the console's shell) is refused, and its application opens where windows open.
;   in:  run_workspace
;   out: nothing
move_window:
        push ax
        push bx
        push cx
        push dx
        mov dx, [run_workspace]
        test dx, dx
        jz .done
        mov bx, STDIN
        mov cx, VT_WMWORKSPACE
        call ioctl                      ; (an error changes nothing)
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; program_path: the path of a command's program: the word itself when it has a "/", else "/bin/" and the word.
;   in:  SI = the word (zero-terminated)
;   out: SI = the path; run_path holds it when it was made here, else run_path is empty
program_path:
        push ax
        push cx
        push di
        mov byte [run_path], 0
        push si
.look:  lodsb
        cmp al, '/'
        je .as_is
        test al, al
        jnz .look
        pop si
        push si
        mov di, run_path
        mov si, bin_dir
        mov cx, LAUNCH_BIN_DIR_SIZE
        call str_copy
        add di, cx
        pop si
        mov cx, APPS_EXEC_SIZE - 1
        call str_copy
        mov si, run_path
        jmp .done
.as_is: pop si
.done:  pop di
        pop cx
        pop ax
        ret

; apply_filter: make the list shown: the applications whose name, comment or category holds the filter's letters, in
; any case; the mark goes to the first.
;   in:  nothing
;   out: nothing
apply_filter:
        push bx
        push cx
        push si
        push di
        mov bx, [filter_len]
        mov byte [filter + bx], 0
        xor bx, bx                      ; BX = the place in sorted
        xor di, di                      ; DI = the place in shown
        mov cx, [apps_count]
        jcxz .done
.next:  mov si, [apps_sorted + bx]
        call app_matches
        jc .skip
        mov [shown + di], si
        inc di
        inc di
.skip:  inc bx
        inc bx
        loop .next
.done:  shr di, 1
        mov [shown_count], di
        mov word [chosen], 0
        pop di
        pop si
        pop cx
        pop bx
        ret

; app_matches: is the filter somewhere in an application's name, comment or category, ignoring case?
;   in:  SI = the application (an app_t)
;   out: CF clear when it is (or the filter is empty); CF set when not
app_matches:
        push si
        add si, app_t.name
        call text_matches
        jnc .done
        pop si
        push si
        add si, app_t.comment
        call text_matches
        jnc .done
        pop si
        push si
        add si, app_t.category
        call text_matches
.done:  pop si
        ret

; text_matches: is the filter somewhere in a text, ignoring case?
;   in:  SI = the text (zero-terminated)
;   out: CF clear when it is (or the filter is empty); CF set when not
text_matches:
        push ax
        push si
        push di
.start: mov di, filter
        push si
.char:  mov al, [di]
        test al, al
        jz .found
        call char_lower
        mov ah, al
        mov al, [si]
        call char_lower
        cmp al, ah
        jne .no
        inc si
        inc di
        jmp .char
.no:    pop si
        cmp byte [si], 0
        je .none
        inc si
        jmp .start
.found: pop si
        clc
        jmp .done
.none:  stc
.done:  pop di
        pop si
        pop ax
        ret

%include "user/launch/screen.inc"       ; drawing the screen: the field, the list, the notes
%include "user/libc/libc.inc"
