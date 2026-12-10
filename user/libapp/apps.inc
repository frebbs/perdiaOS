; user/libapp/apps.inc: the installed applications: read the manifests in a directory into a list sorted by name.
;
; Job: the part of libapp (docs/APPLICATIONS.md, "The libraries") the launcher needs first. An application is
; installed by putting its program in /bin and its MANIFEST in /usr/share/apps: a file NAME.app written in the syntax
; of /etc/wm.conf (lib/conf.inc reads it; docs/APPLICATIONS.md, "Manifests"), as Linux's .desktop files are:
;   name = Date                     the name shown (required)
;   exec = date                     the command that runs it: the program (in /bin unless it has a "/") and its
;                                   arguments (required)
;   comment = Date and time (UTC)   a line saying what it does
;   category = Utility              a word to group it by: the launcher gives each category a colour
;   terminal = true                 a program for a terminal (false: a graphical program, which opens its own window)
;   workspace = 3                   the workspace its window opens on (1-9; the launcher says so in its request to
;                                   the window server: user/wm/spawn.inc)
;   float = true                    its window floats over the tiles (the launcher asks the window server so)
;   size = 320x240                  a floating window's size, in pixels
;   icon = folder                   its picture's name: /usr/share/icons/NAME.icn, and NAME16.icn for the small size
;                                   (docs/ICONS.md; kept, not used yet)
; apps_load reads every file of a directory whose name ends in ".app" (any case; hidden files passed by) and keeps
; each application in apps_table, with apps_sorted listing them in order of names (ignoring case). A manifest with a
; mistake (an unknown setting, a line that is not "name = value", a bind, a value too long, a boolean that is not
; one) is skipped, and so is one with no name or no command, a workspace not from 1 to 9, or a size that is not
; WxH: for each, a NOTE
; is added to apps_notes, a line each, "who: path:line: message: about" as /bin/wmconf prints its errors, or "who:
; path: message"; the caller shows them. A directory that cannot be read gives a note too, and an empty list.
;
; Until libraries are shared segments (docs/APPLICATIONS.md, "The order", 2), a program includes this file after
; lib/conf.inc, before user/libc/libc.inc.

APPS_MAX            equ 32              ; applications kept
APPS_NAME_SIZE      equ 24              ; the settings' buffers, their zero included
APPS_EXEC_SIZE      equ 64
APPS_COMMENT_SIZE   equ 48
APPS_CATEGORY_SIZE  equ 16
APPS_ICON_SIZE      equ 32
APPS_SIZE_SIZE      equ 12
APPS_COLOUR_NONE    equ 8               ; an application with no category: the dim colour
APPS_COLOUR_FIRST   equ 9               ; the categories' colours: the palette's bright six, 9-14
APPS_COLOURS        equ 6
APPS_FILE_MAX       equ 1024            ; the largest manifest
APPS_DIRENTS_SIZE   equ 512
APPS_PATH_MAX       equ 128             ; a manifest's path: the directory's (at most APPS_DIR_MAX), "/", its name
APPS_DIR_MAX        equ 64
APPS_NOTES_SIZE     equ 1024            ; the notes, all of them
APPS_SUFFIX_SIZE    equ 4               ; ".app"
APPS_LF             equ 10              ; a note ends with a newline
APPS_WORKSPACES     equ 9               ; a manifest's workspace: 1-9

; One application, as the list keeps it.
struc app_t
    .name       resb APPS_NAME_SIZE
    .exec       resb APPS_EXEC_SIZE
    .comment    resb APPS_COMMENT_SIZE
    .category   resb APPS_CATEGORY_SIZE ; "category = Utility": the word the launcher matches and colours by
    .workspace  resw 1                  ; 1-9, or 0 when the manifest names none
    .float      resb 1                  ; 1: its window floats over the tiles ("float = true")
    .colour     resb 1                  ; its category's colour, one of the palette's bright six (9-14); 8: none
    .w          resw 1                  ; "size = WxH": its floating window's size in pixels (0: the usual one)
    .h          resw 1
endstruc

; APPS_KEY name, type, size, store: one setting a manifest may have (a conf_key_t, lib/conf_values.inc).
%macro APPS_KEY 4
        dw %1
        db %2, %3
        dw %4
%endmacro

        section .rodata
; The settings of a manifest, each stored where it says.
apps_keys:
        APPS_KEY apps_key_name, CONF_TEXT, APPS_NAME_SIZE, apps_manifest + app_t.name
        APPS_KEY apps_key_exec, CONF_TEXT, APPS_EXEC_SIZE, apps_manifest + app_t.exec
        APPS_KEY apps_key_comment, CONF_TEXT, APPS_COMMENT_SIZE, apps_manifest + app_t.comment
        APPS_KEY apps_key_category, CONF_TEXT, APPS_CATEGORY_SIZE, apps_manifest + app_t.category
        APPS_KEY apps_key_terminal, CONF_BOOL, 0, apps_terminal
        APPS_KEY apps_key_icon, CONF_TEXT, APPS_ICON_SIZE, apps_icon
        APPS_KEY apps_key_workspace, CONF_INT, 0, apps_manifest + app_t.workspace
        APPS_KEY apps_key_float, CONF_BOOL, 0, apps_manifest + app_t.float
        APPS_KEY apps_key_size, CONF_TEXT, APPS_SIZE_SIZE, apps_size
        dw 0
apps_key_name           db "name", 0
apps_key_exec           db "exec", 0
apps_key_comment        db "comment", 0
apps_key_category       db "category", 0
apps_key_terminal       db "terminal", 0
apps_key_icon           db "icon", 0
apps_key_workspace      db "workspace", 0
apps_key_float          db "float", 0
apps_key_size           db "size", 0
apps_suffix             db ".app", 0
apps_separator          db ": ", 0
apps_msg_too_long       db "file too long", 0
apps_msg_no_name        db "no name", 0
apps_msg_no_exec        db "no exec", 0
apps_msg_workspace      db "workspace must be 1-9", 0
apps_msg_size           db "size must be WxH", 0
apps_msg_too_many       db "too many applications", 0
apps_msg_bind           db "a manifest has no binds", 0

        section .bss
apps_manifest       resb app_t_size     ; the manifest being read: its settings, then the ones not kept
apps_terminal       resb 1
apps_icon           resb APPS_ICON_SIZE
apps_size           resb APPS_SIZE_SIZE ; "size" as written: "320x240"
apps_manifest_end:
apps_table          resb APPS_MAX * app_t_size
apps_count          resw 1
apps_sorted         resw APPS_MAX       ; the applications (app_t) in order of names
apps_notes          resb APPS_NOTES_SIZE + 1    ; what was skipped and why, a line each (zero-terminated)
apps_notes_len      resw 1
apps_who            resw 1              ; the program's name, first in each note
apps_dir            resw 1
apps_fd             resw 1
apps_path           resb APPS_PATH_MAX + 1
apps_dirents        resb APPS_DIRENTS_SIZE
apps_text           resb APPS_FILE_MAX + 1

        section .text

; apps_load: read every manifest of a directory into apps_table and apps_sorted (the file's header); note what is
; skipped and why.
;   in:  SI = the directory, DI = the program's name (the notes start with it)
;   out: apps_count, apps_table, apps_sorted, apps_notes; AX, BX, CX, DX changed
apps_load:
        mov [apps_dir], si
        mov [apps_who], di
        push si
        push di
        call .read
        pop di
        pop si
        ret
.read:  mov bx, [apps_dir]
        mov cx, O_RDONLY
        call open
        jnc .opened
        mov si, [apps_dir]
        jmp apps_note_error
.opened:
        mov [apps_fd], ax
.batch: mov bx, [apps_fd]
        mov cx, apps_dirents
        mov dx, APPS_DIRENTS_SIZE
        call getdents                   ; AX = the bytes of records
        jc .close
        test ax, ax
        jz .close
        mov bx, apps_dirents
        add ax, bx
        mov dx, ax                      ; DX = the end of the records
.record:
        cmp bx, dx
        jae .batch
        lea si, [bx + dirent_t.name]
        call apps_is_manifest
        jc .next
        push bx
        push dx
        call apps_load_one
        pop dx
        pop bx
.next:  add bx, [bx + dirent_t.reclen]
        jmp .record
.close: mov bx, [apps_fd]
        jmp close

; apps_is_manifest: is a directory entry's name a manifest's: not hidden, and ending in ".app" (any case)?
;   in:  SI = the name
;   out: CF clear when it is; CF set when not
apps_is_manifest:
        push cx
        push si
        push di
        cmp byte [si], '.'
        je .no
        call str_len
        cmp cx, APPS_SUFFIX_SIZE
        jbe .no
        add si, cx
        sub si, APPS_SUFFIX_SIZE
        mov di, apps_suffix
        call str_equal_nocase           ; CF as the answer
        jmp .done
.no:    stc
.done:  pop di
        pop si
        pop cx
        ret

; apps_load_one: read one manifest and add its application to the list, or say why it is skipped.
;   in:  SI = its name in the directory
;   out: nothing; AX, BX, CX, DX, SI, DI changed
apps_load_one:
        mov di, apps_path               ; path = the directory / the name
        push si
        mov si, [apps_dir]
        mov cx, APPS_DIR_MAX
        call str_copy
        add di, cx
        mov byte [di], '/'
        inc di
        pop si
        mov cx, APPS_PATH_MAX - APPS_DIR_MAX - 1
        call str_copy
        call apps_read_file
        jc .done
        mov di, apps_manifest           ; every setting starts empty
        mov cx, apps_manifest_end - apps_manifest
        xor al, al
        rep stosb
        mov si, apps_text
        mov bx, apps_event
        call conf_parse                 ; AX = the mistakes (each noted)
        jc .done
        mov si, apps_msg_no_name
        cmp byte [apps_manifest + app_t.name], 0
        je .skip
        mov si, apps_msg_no_exec
        cmp byte [apps_manifest + app_t.exec], 0
        je .skip
        mov si, apps_msg_workspace
        cmp word [apps_manifest + app_t.workspace], APPS_WORKSPACES
        ja .skip                        ; (unsigned: a negative number too)
        mov si, apps_msg_size
        call apps_size_read
        jc .skip
        call apps_colour
        mov si, apps_msg_too_many
        cmp word [apps_count], APPS_MAX
        jae .skip
        jmp apps_add
.skip:  mov di, si
        mov si, apps_path
        jmp apps_note_about
.done:  ret

; apps_size_read: a manifest's "size = WxH" (its floating window's size, in pixels) into the manifest's .w and .h.
;   in:  apps_size (empty: the manifest names none)
;   out: CF clear; or CF set when the text is not two numbers with an "x" between them; AX changed
apps_size_read:
        push si
        mov si, apps_size
        cmp byte [si], 0
        je .done                        ; (CF clear)
        call str_parse_uint
        jc .done
        mov [apps_manifest + app_t.w], ax
        mov al, [si]
        call char_lower
        cmp al, 'x'
        jne .bad
        inc si
        call str_parse_uint
        jc .done
        mov [apps_manifest + app_t.h], ax
        cmp byte [si], 0
        je .done
.bad:   stc
.done:  pop si
        ret

; apps_colour: the colour the launcher marks a manifest's application with: one of six, chosen by its category's
; letters, so every application of a category has the same one; the dim colour with no category.
;   in:  the manifest's .category
;   out: nothing (the manifest's .colour); AX changed
apps_colour:
        push si
        mov si, apps_manifest + app_t.category
        xor ah, ah                      ; AH = the letters' sum
.next:  lodsb
        test al, al
        jz .end
        call char_lower
        add ah, al
        jmp .next
.end:   mov al, APPS_COLOUR_NONE
        cmp si, apps_manifest + app_t.category + 1
        je .set                         ; no category
        mov al, ah
        xor ah, ah
        mov si, APPS_COLOURS
        push dx
        xor dx, dx
        div si
        mov al, dl
        pop dx
        add al, APPS_COLOUR_FIRST
.set:   mov [apps_manifest + app_t.colour], al
        pop si
        ret

; apps_read_file: read the file at apps_path into apps_text and end it with a zero; say why when it cannot be.
;   in:  apps_path = the file
;   out: CF clear when it was read; CF set when not (a note says why)
apps_read_file:
        mov bx, apps_path
        mov cx, O_RDONLY
        call open
        jc .failed
        mov bx, ax                      ; BX = the descriptor
        mov cx, apps_text               ; CX = where the next bytes go
.more:  mov dx, apps_text + APPS_FILE_MAX + 1
        sub dx, cx                      ; room for one byte more than the largest file: a sign it is too long
        call read
        jc .read_failed
        test ax, ax
        jz .end
        add cx, ax
        cmp cx, apps_text + APPS_FILE_MAX
        jbe .more
        call close
        mov si, apps_path
        mov di, apps_msg_too_long
        call apps_note_about
        stc
        ret
.end:   mov di, cx
        mov byte [di], 0
        jmp close                       ; (CF clear)
.read_failed:
        push ax
        call close
        pop ax
.failed:
        mov si, apps_path
        call apps_note_error
        stc
        ret

; apps_event: lib/conf.inc's callback for a manifest: store a setting, refuse a bind, note a mistake.
;   in:  AL = CONF_SETTING, CONF_BIND or CONF_ERROR; DX = the line's number; SI, DI as lib/conf.inc says
;   out: CF clear to accept; CF set with SI = a message and DI = what it is about to reject; AX, BX, CX, DX changed
apps_event:
        cmp al, CONF_SETTING
        je .setting
        cmp al, CONF_BIND
        je .bind
        push si                         ; a mistake: "who: path:line: message: about"
        push di
        push si
        mov si, [apps_who]
        call apps_note_str
        mov si, apps_separator
        call apps_note_str
        mov si, apps_path
        call apps_note_str
        mov al, ':'
        call apps_note_char
        mov ax, dx
        call apps_note_number
        mov si, apps_separator
        call apps_note_str
        pop si
        call apps_note_str
        test di, di
        jz .line
        mov si, apps_separator
        call apps_note_str
        mov si, di
        call apps_note_str
.line:  mov al, APPS_LF
        call apps_note_char
        pop di
        pop si
        clc
        ret
.setting:
        mov bx, apps_keys
        jmp conf_table_set              ; CF, SI, DI as it returns them
.bind:  mov si, apps_msg_bind
        xor di, di
        stc
        ret

; apps_add: add the manifest just read to apps_table, and to apps_sorted in its place by name (ignoring case).
;   in:  nothing
;   out: nothing; AX, BX, CX, SI, DI changed
apps_add:
        mov ax, [apps_count]
        mov cx, app_t_size
        mul cx
        add ax, apps_table
        mov di, ax                      ; DI = its record
        mov bx, ax
        mov si, apps_manifest
        mov cx, app_t_size
        rep movsb
        mov cx, [apps_count]            ; CX = the records before it in sorted; find its place from the end
        mov di, cx
        shl di, 1
        add di, apps_sorted             ; DI = the place after the last
.place: jcxz .put
        mov si, [di - 2]
        call apps_name_after            ; is the one before it after it?
        jnc .put
        mov ax, [di - 2]
        mov [di], ax                    ; moves up one
        dec di
        dec di
        dec cx
        jmp .place
.put:   mov [di], bx
        inc word [apps_count]
        ret

; apps_name_after: does one application's name sort after another's, ignoring case?
;   in:  SI = one (an app_t), BX = the other
;   out: CF set when SI's name sorts after BX's; else CF clear
apps_name_after:
        push ax
        push bx
        push si
.next:  mov al, [bx]
        call char_lower
        mov ah, al
        lodsb
        call char_lower
        inc bx
        cmp ah, al                      ; CF set when BX's character is below SI's
        jne .done
        test al, al
        jnz .next
        clc                             ; the same name
.done:  pop si
        pop bx
        pop ax
        ret

; apps_note_error: a note "who: what: the error's message", as UNIX programs report a failure.
;   in:  SI = what failed (a path), AX = the errno
;   out: nothing
apps_note_error:
        push di
        push si
        call strerror
        mov di, si                      ; DI = the message
        pop si
        call apps_note_about
        pop di
        ret

; apps_note_about: a note "who: what: message".
;   in:  SI = what it is about, DI = the message
;   out: nothing
apps_note_about:
        push ax
        push si
        push si
        mov si, [apps_who]
        call apps_note_str
        mov si, apps_separator
        call apps_note_str
        pop si
        call apps_note_str
        mov si, apps_separator
        call apps_note_str
        mov si, di
        call apps_note_str
        mov al, APPS_LF
        call apps_note_char
        pop si
        pop ax
        ret

; apps_note_str: add a string to the notes.
;   in:  SI = the string
;   out: nothing
apps_note_str:
        push ax
        push si
.next:  lodsb
        test al, al
        jz .done
        call apps_note_char
        jmp .next
.done:  pop si
        pop ax
        ret

; apps_note_char: add a character to the notes (dropped when they are full).
;   in:  AL = the character
;   out: nothing
apps_note_char:
        push bx
        mov bx, [apps_notes_len]
        cmp bx, APPS_NOTES_SIZE
        jae .full
        mov [apps_notes + bx], al
        inc word [apps_notes_len]
.full:  pop bx
        ret

; apps_note_number: add an unsigned number to the notes, in decimal.
;   in:  AX = the number
;   out: nothing
apps_note_number:
        push ax
        push bx
        push cx
        push dx
        mov bx, 10
        xor cx, cx
.divide:
        xor dx, dx
        div bx
        push dx
        inc cx
        test ax, ax
        jnz .divide
.digit: pop ax
        add al, '0'
        call apps_note_char
        loop .digit
        pop dx
        pop cx
        pop bx
        pop ax
        ret

