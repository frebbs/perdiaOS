; user/files/ops.inc: /bin/files' operations on a file: copy it, delete it, rename it.
;
; Job: what F5, Delete and F6 do in the browser (user/bin/files.asm includes this file after open.inc): the
; selected entry is copied into /tmp under its own name (open, read and write: only /tmp can be written), deleted
; (unlink) or renamed to the name typed in the Arguments field (rename; F2 shows the field). A directory is never
; copied or deleted (no rmdir yet, and no mkdir: TD-203). Each says what happened in the status line, and the
; directory is read again. The calls unlink (10) and rename (38) are made with int 80h here: libc has no wrapper.

FILES_DEST_SIZE     equ FILES_NAME_MAX + 6  ; "/tmp/" and a name, with the zero
KEY_F5              equ 0x3F
KEY_F6              equ 0x40
KEY_DELETE          equ 0x53

        section .rodata
txt_tmp_dir         db "/tmp/", 0
txt_copied          db ": copied to /tmp", 0
txt_deleted         db ": deleted", 0
txt_renamed         db ": renamed", 0
txt_no_copy         db ": cannot be copied", 0
txt_no_delete       db ": cannot be deleted", 0
txt_no_rename       db ": cannot be renamed", 0
txt_need_name       db ": F2, type a new name, F6", 0
txt_is_dir          db ": a directory", 0

        section .bss
files_dest          resb FILES_DEST_SIZE
files_key           resb 1              ; the key being handled

        section .text

; files_selected: the selected entry.
;   in:  nothing
;   out: SI = its whole name, CL = its colour (its kind); CF set when the list is empty
files_selected:
        mov ax, [list_files + ui_widget_t.value]
        cmp ax, [files_count]
        jae .none
        mov cx, FILES_ROW
        mul cx
        mov si, ax
        add si, files_rows
        mov cl, [si]
        add si, FILES_ROW_NAME
        clc
        ret
.none:  stc
        ret

; files_file_key: F5, Delete or F6 in the browser.
;   in:  CH = the key code
;   out: nothing; every register changed
files_file_key:
        mov [files_key], ch             ; (files_selected changes CX)
        call files_selected
        jc .done
        push si                         ; the name, kept for the message (the directory is read again)
        push cx
        mov di, files_viewed
        call files_add_text
        pop cx
        pop si
        mov ch, [files_key]
        cmp cl, COLOUR_FILE
        je .file
        mov dx, txt_is_dir              ; (a device too: not touched)
        mov al, UI_ERROR
        jmp files_say
.file:  cmp ch, KEY_F5
        je files_copy
        cmp ch, KEY_DELETE
        je files_delete
        jmp files_rename
.done:  ret

; files_delete: unlink the selected file.
;   in:  SI = its name
;   out: nothing; every register changed
files_delete:
        push si
        mov bx, si
        mov ax, SYS_unlink
        int SYSCALL_VECTOR
        pop si
        test ax, ax
        mov dx, txt_no_delete
        js files_failed
        mov dx, txt_deleted
        jmp files_reloaded

; files_rename: rename the selected file to the name in the Arguments field (shown, not empty).
;   in:  SI = its name
;   out: nothing; every register changed
files_rename:
        mov dx, txt_need_name
        test byte [field_args + ui_widget_t.flags], UI_HIDDEN
        jnz files_failed
        cmp byte [files_args], 0
        je files_failed
        push si
        mov bx, si
        mov cx, files_args
        mov ax, SYS_rename
        int SYSCALL_VECTOR
        pop si
        test ax, ax
        mov dx, txt_no_rename
        js files_failed
        mov dx, txt_renamed
        jmp files_reloaded

; files_copy: copy the selected file to /tmp under its name.
;   in:  SI = its name
;   out: nothing; every register changed
files_copy:
        push si
        mov di, files_dest
        mov si, txt_tmp_dir
        call files_add_text
        pop si
        push si
        call files_add_text             ; (DI is at the zero: the name follows)
        pop si
        mov bx, si
        mov cx, O_RDONLY
        call open
        mov dx, txt_no_copy
        jc files_failed
        mov [files_fd], ax
        mov bx, files_dest
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        jc .close_source
        mov di, ax                      ; DI = the copy's descriptor
.chunk: mov bx, [files_fd]
        mov cx, view_text
        mov dx, FILES_VIEW_SIZE
        call read
        jc .close_both
        test ax, ax
        jz .done
        mov dx, ax
        mov bx, di
        mov cx, view_text
        call write
        jc .close_both
        cmp ax, dx
        je .chunk
.close_both:
        mov bx, di
        call close
        mov bx, [files_fd]
        call close
        mov dx, txt_no_copy
        jmp files_failed
.done:  mov bx, di
        call close
        mov bx, [files_fd]
        call close
        mov dx, txt_copied
        jmp files_reloaded
.close_source:
        mov bx, [files_fd]
        call close
        mov dx, txt_no_copy
        jmp files_failed

; files_failed: say in red what went wrong with the file (its name is in files_viewed).
;   in:  DX = the message
;   out: nothing; every register changed
files_failed:
        mov al, UI_ERROR
        jmp files_say_selected

; files_reloaded: read the directory again and say in green what was done.
;   in:  DX = the message
;   out: nothing; every register changed
files_reloaded:
        push dx
        push word [list_files + ui_widget_t.value]
        call files_load
        pop word [list_files + ui_widget_t.value]
        pop dx
        mov al, UI_GOOD

; files_say_selected: the status line: the file's name and a message.
;   in:  AL = the colour, DX = the message
;   out: nothing; every register changed
files_say_selected:
        mov si, files_viewed
        jmp files_say
