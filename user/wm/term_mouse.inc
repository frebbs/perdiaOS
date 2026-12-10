; user/wm/term_mouse.inc: the mouse in a terminal window, reported to the program that asks, as xterm does.
;
; Job: a program in a terminal window (a text editor, the launcher) may want the mouse: it asks by writing one of
; xterm's DEC PRIVATE MODES, ESC [ ? n h to set mode n and ESC [ ? n l to reset it (user/wm/ansi.inc reads them and
; calls tm_modes). The modes known, kept in the terminal's vt_t.session:
;   1000  TERM_MOUSE  report the buttons pressed and released
;   1002  TERM_DRAG   also report the pointer's moves while a button is held (a drag), a cell at a time
;   1006  TERM_SGR    write the reports in xterm's SGR form: ESC [ < b ; x ; y M for a press (and a drag, and a
;                     turn of the wheel), ESC [ < b ; x ; y m for a release; x and y the cell, counted from 1; b the
;                     button: 0 left, 1 middle, 2 right, 32 added in a drag, 64 the wheel turned away from the user
;                     (up), 65 towards (down). libtui decodes it (user/libtui/keys.c).
; With 1000 (or 1002) and no 1006 only a press of the left button is reported, in the window server's own form: GS
; (1Dh), 33 + the column, 33 + the row (decided 2026-12-07: user/wm/pointer.inc says why; the launcher asks so).
; A press is reported when it is on one of the terminal's cells; from then until every button is released the
; terminal has the mouse's GRAB (ptr_grab, as a graphical window's program has it): releases and drags go to it
; wherever the pointer is, their cell held to the terminal's edges. The wheel over a terminal in SGR form is
; reported as one press of button 64 or 65 for each packet; a terminal that did not ask gets nothing for it.
; Nothing reports the pointer's moves with no button held (xterm's 1003): a 286 would write a report every step.
;
; THE MODES GO when they would otherwise outlive the program that set them: at a hard reset (ESC c, xterm's RIS:
; tm_reset, which ansi.inc calls), when the window's first process ends and the window holds, and when the
; terminal's FOREGROUND GROUP is no longer the one that was in front when a mode was set (tm_check, each time the
; server looks at its processes: user/wm/term_procs.inc). So a program that crashes, or is killed, before it can
; turn its modes off leaves no reports for the shell, which gets the terminal back: a report typed at a shell would
; be an Esc and a line of junk. Decided 2026-12-10 (step/term-mouse). The group is taken when the mode is set: a
; shell has handed the terminal to the program's group by then (it does so straight after fork, while the program
; is still being read from the disk).
;
; Every report goes to the program in one write, which the kernel takes whole or drops whole (kernel/fs/pty.inc):
; the server never waits for a program that does not read.

TERM_DRAG           equ 0x08            ; vt_t.session: mode 1002, the drags reported (TERM_MOUSE is 1000, 0x04)
TERM_SGR            equ 0x10            ;   mode 1006, the reports in xterm's SGR form
TERM_MICE           equ TERM_MOUSE | TERM_DRAG          ; the modes that ask for reports
TERM_MODES          equ TERM_MICE | TERM_SGR            ; all three
TM_MODE_MOUSE       equ 1000 & 0xFF     ; the modes' numbers as ansi.inc keeps a number (its low byte)
TM_MODE_DRAG        equ 1002 & 0xFF
TM_MODE_SGR         equ 1006 & 0xFF
TM_REPORT_MAX       equ 16              ; ESC [ < 65 ; 80 ; 30 M is 14 bytes
TM_GS               equ 0x1D            ; the window server's own form: GS, 33 + the column, 33 + the row
TM_GS_FIRST         equ 33
TM_DRAG_BIT         equ 32              ; b: in a drag
TM_WHEEL_UP         equ 64              ; b: the wheel turned away from the user,
TM_WHEEL_DOWN       equ 65              ;   and towards

        section .bss
tm_report           resb TM_REPORT_MAX  ; a report being written
tm_cells            resb rect_t_size    ; the terminal's cells on the screen
tm_last             resw 1              ; the cell last reported in a grab (column, row): a drag reports a new one

        section .text

; tm_modes: ESC [ ? n ; ... h or l has been read: set (h) or reset (l) the modes named, and when a mode that asks for
; reports is set, keep the terminal's foreground group (the file's header).
;   in:  DI = the terminal (vt_this), AL = the final letter; its ansi_params and ansi_count
;   out: nothing
tm_modes:
        push ax
        push bx
        push cx
        xor bx, bx                      ; BX = each number in turn
        xor ah, ah                      ; AH = the modes named
.next:  mov cl, [bx + di + vt_t.ansi_params]
        mov ch, TERM_MOUSE
        cmp cl, TM_MODE_MOUSE
        je .named
        mov ch, TERM_DRAG
        cmp cl, TM_MODE_DRAG
        je .named
        mov ch, TERM_SGR
        cmp cl, TM_MODE_SGR
        jne .other
.named: or ah, ch
.other: inc bx
        cmp bl, [di + vt_t.ansi_count]
        jb .next
        cmp al, 'h'
        je .set
        cmp al, 'l'
        jne .done
        not ah
        and [di + vt_t.session], ah
        jmp .done
.set:   or [di + vt_t.session], ah
        test ah, TERM_MICE
        jz .done
        push dx
        mov bx, [di + vt_t.master]
        mov cx, TIOCGPGRP
        mov dx, term_int
        call ioctl
        pop dx
        mov ax, 0
        jc .group
        mov ax, [term_int]
.group: mov [di + vt_t.mouse_group], ax
.done:  pop cx
        pop bx
        pop ax
        ret

; tm_reset: ESC c (xterm's RIS, a hard reset): the screen cleared, the cursor top left, the colours normal, the mouse's
; modes off.
;   in:  DI = the terminal (vt_this)
;   out: nothing
tm_reset:
        and byte [di + vt_t.session], ~TERM_MODES & 0xFF
        mov byte [di + vt_t.attr], ATTR_NORMAL
        jmp vt_clear

; tm_check: a terminal's mouse modes go when its foreground group is no longer the one in front when they were set
; (the file's header). Called when the server has looked at its processes.
;   in:  BX = the terminal
;   out: nothing
tm_check:
        test byte [bx + vt_t.session], TERM_MICE
        jz .none
        pusha
        mov si, bx
        mov bx, [si + vt_t.master]
        mov cx, TIOCGPGRP
        mov dx, term_int
        call ioctl
        jc .off
        mov ax, [term_int]
        cmp ax, [si + vt_t.mouse_group]
        je .kept
.off:   and byte [si + vt_t.session], ~TERM_MODES & 0xFF
.kept:  popa
.none:  ret

; tm_cell: the cell of a terminal under the pointer, held to its edges.
;   in:  BX = the terminal, cur_x, cur_y
;   out: AL = the column, DL = the row (from 0); CF set when the pointer is outside the cells (AL, DL held)
tm_cell:
        push bx
        push cx
        push di
        xor cx, cx                      ; CL = 1 once a coordinate was held
        mov di, tm_cells
        call vt_rect
        mov ax, [cur_x]
        sub ax, [di + rect_t.x]
        jge .x
        xor ax, ax
        mov cl, 1
.x:     shr ax, DRAW_BYTE_SHIFT         ; (under 80: the pointer is on the screen)
        cmp al, [bx + vt_t.cols]
        jb .x_ok
        mov al, [bx + vt_t.cols]
        dec al
        mov cl, 1
.x_ok:  mov dx, [cur_y]
        sub dx, [di + rect_t.y]
        jge .y
        xor dx, dx
        mov cl, 1
.y:     shr dx, 4                       ; (a cell is 16 scan lines)
        cmp dl, [bx + vt_t.rows]
        jb .y_ok
        mov dl, [bx + vt_t.rows]
        dec dl
        mov cl, 1
.y_ok:  shr cl, 1                       ; CF = held
        pop di
        pop cx
        pop bx
        ret

; tm_press: buttons pressed in a terminal window's inside: reported when its program asked and the press is on a cell
; (the file's header); in the SGR form the terminal then has the grab.
;   in:  AL = the window (a terminal's), CL = the buttons newly pressed (WIN_BUTTON_*), cur_x, cur_y
;   out: nothing
tm_press:
        pusha
        mov si, ax                      ; SI = the window (its low byte)
        call wm_vt_of                   ; BX = its terminal
        test bx, bx
        jz .done
        test byte [bx + vt_t.session], TERM_MICE
        jz .done
        call tm_cell                    ; AL = the column, DL = the row
        jc .done
        test byte [bx + vt_t.session], TERM_SGR
        jnz .sgr
        test cl, WIN_BUTTON_LEFT        ; the server's own form: the left button's press only
        jz .done
        mov di, tm_report
        mov byte [di], TM_GS
        add al, TM_GS_FIRST
        mov [di + 1], al
        add dl, TM_GS_FIRST
        mov [di + 2], dl
        add di, 3
        call tm_write
        jmp .done
.sgr:   xchg ax, si
        mov [ptr_grab], al              ; the releases and drags are this terminal's from now
        xchg ax, si
        mov ah, dl
        mov [tm_last], ax
        mov ch, 'M'
        call tm_buttons
.done:  popa
        ret

; tm_change: the buttons held have changed while a terminal has the grab: the releases and the new presses reported.
;   in:  AL = the window that has the grab, AH = the buttons held before, CL = those held now
;   out: nothing
tm_change:
        pusha
        call wm_vt_of
        test bx, bx
        jz .done
        test byte [bx + vt_t.session], TERM_SGR
        jz .done
        test byte [bx + vt_t.session], TERM_MICE
        jz .done
        mov ch, cl
        not ch
        and ch, ah                      ; CH = the buttons released
        not ah
        and cl, ah                      ; CL = the buttons newly pressed
        mov si, cx
        call tm_cell                    ; AL, DL: the cell (held to the edges)
        mov cl, ch
        mov ch, 'm'
        call tm_buttons
        mov cx, si
        mov ch, 'M'
        call tm_buttons
.done:  popa
        ret

; tm_drag: the pointer has moved while a terminal in mode 1002 has the grab: a drag to another cell is reported, as
; the lowest button held with 32 added.
;   in:  AL = the window the pointer's move concerns (ptr_moved's), cur_x, cur_y, ptr_buttons
;   out: nothing
tm_drag:
        cmp al, [ptr_grab]
        jne .none
        pusha
        call wm_vt_of
        test bx, bx
        jz .done
        mov ah, [bx + vt_t.session]
        and ah, TERM_DRAG | TERM_SGR
        cmp ah, TERM_DRAG | TERM_SGR
        jne .done
        call tm_cell
        mov ah, dl
        cmp ax, [tm_last]
        je .done                        ; the same cell: nothing new
        mov [tm_last], ax
        mov cl, [ptr_buttons]
        call tm_lowest                  ; CL = the button's number
        jc .done
        add cl, TM_DRAG_BIT
        mov ch, 'M'
        call tm_one
.done:  popa
.none:  ret

; tm_wheel: the wheel has turned over a terminal window's inside: one report of button 64 or 65 when its program
; asked in the SGR form and the pointer is on a cell.
;   in:  AL = the window, DL = the wheel's counts (signed: positive towards the user)
;   out: nothing
tm_wheel:
        pusha
        mov cl, TM_WHEEL_DOWN
        test dl, dl
        jns .which
        dec cl                          ; TM_WHEEL_UP
.which: call wm_vt_of
        test bx, bx
        jz .done
        test byte [bx + vt_t.session], TERM_SGR
        jz .done
        test byte [bx + vt_t.session], TERM_MICE
        jz .done
        call tm_cell
        jc .done
        mov ch, 'M'
        call tm_one
.done:  popa
        ret

; tm_buttons: an SGR report for each button in CL (left, middle, right: xterm's 0, 1, 2).
;   in:  BX = the terminal, CL = the buttons (WIN_BUTTON_*), CH = 'M' or 'm', AL = the column, DL = the row
;   out: nothing
tm_buttons:
        push cx
        push si
        mov si, tm_order
.next:  test cl, [si]
        jz .skip
        push cx
        mov cl, [si + 1]
        call tm_one
        pop cx
.skip:  add si, 2
        cmp si, tm_order_end
        jb .next
        pop si
        pop cx
        ret

; tm_lowest: xterm's number of the first button held (left, middle, right).
;   in:  CL = the buttons (WIN_BUTTON_*)
;   out: CF clear and CL = 0, 1 or 2; CF set when none is held
tm_lowest:
        push si
        mov si, tm_order
.next:  test cl, [si]
        jnz .found
        add si, 2
        cmp si, tm_order_end
        jb .next
        stc
        jmp .done
.found: mov cl, [si + 1]
        clc
.done:  pop si
        ret

; tm_one: write one SGR report, ESC [ < b ; x ; y M (or m), to the terminal's program.
;   in:  BX = the terminal, CL = b, CH = the final letter, AL = the column, DL = the row (from 0)
;   out: nothing
tm_one:
        pusha
        mov di, tm_report
        mov word [di], ESC | ('[' << 8)
        mov byte [di + 2], '<'
        add di, 3
        mov ah, al                      ; AH = the column
        mov al, cl
        call tm_number
        mov al, ah
        inc al
        call tm_number
        mov al, dl
        inc al
        call tm_number
        mov [di - 1], ch                ; (over the last ";")
        call tm_write
        popa
        ret

; tm_number: a number (0-99) in decimal, and a ";".
;   in:  AL = the number, DI = where
;   out: DI after the ";"
tm_number:
        push ax
        aam                             ; AH = the tens, AL = the units
        test ah, ah
        jz .units
        add ah, '0'
        mov [di], ah
        inc di
.units: add al, '0'
        mov ah, ';'
        mov [di], ax
        add di, 2
        pop ax
        ret

; tm_write: write the report at tm_report, up to DI, to the terminal's program, in one write.
;   in:  BX = the terminal, DI = the report's end
;   out: nothing
tm_write:
        pusha
        mov dx, di
        sub dx, tm_report
        mov bx, [bx + vt_t.master]
        mov cx, tm_report
        call write
        popa
        ret

        section .rodata
tm_order            db WIN_BUTTON_LEFT, 0, WIN_BUTTON_MIDDLE, 1, WIN_BUTTON_RIGHT, 2    ; a button's bit, xterm's number
tm_order_end:

        section .text
