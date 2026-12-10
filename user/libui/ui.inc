; user/libui/ui.inc: libui's entry points: a window with widgets, its event loop, focus and redrawing.
;
; Job: the widget library a graphical program builds its window with (docs/APPLICATIONS.md, "Writing a libui
; program"). The program describes its window as a WIDGET TABLE (user/libui/exports.inc: labels, buttons, toggles,
; fields, lists, meters, in boxes that lay them out) and gives the library a ui_t to keep the window's state in;
; then it loops on ui_next_event, which does everything a widget does by itself and comes back only when the
; program has something to do:
;       call ui_open                    ; BX = a ui_t, SI = the title, DI = the class, DX = the widget table
;   .loop: call ui_next_event           ; AL = UI_EV_*, SI = the widget
;       (UI_EV_ACTIVATE: a button was pressed; UI_EV_CHANGE: a toggle, a list's selection, a field's text;
;        UI_EV_TICK: the timer; UI_EV_CLOSE: leave ...)
; Inside, ui_next_event waits for the window's events (libwin) and turns them into the widgets' behaviour: an expose
; lays the widgets out for the window's size and draws them all; Tab and Shift+Tab move the FOCUS, the widget the
; keys go to, drawn with the accent colour; the arrows move it to the nearest widget in their direction, unless
; the focused widget uses them (a list's rows, a field's cursor); Enter or Space press a button or switch a toggle.
;
; Nothing is drawn twice: a change marks its widget (UI_DIRTY: all of it; UI_CHANGED: its content, not its frame),
; and ui_pending draws the marked widgets before the next wait, in libgfx batches, so a key costs the pixels of
; the one or two widgets it changed. A 286 with a slow VGA draws a full window in a noticeable time; a widget, not.
;
; Registers inside the library: BP = the ui_t, BX = a widget; every entry point takes the ui_t in BX and keeps every
; register it does not return. DS, ES and SS are the program's (DS = ES = SS, as a program starts), so the ui_t, the
; widgets and the stack are all reached through DS; the library's own tables are read through CS.

        section .text

; ui_open: open the window and show a widget table in it (drawn at the window's first expose).
;   in:  BX = a ui_t (zeroed, but for .handler if the program uses ui_run), SI = the title, DI = the class
;        (zero-terminated: docs/WINDOWS.md), DX = the widget table
;   out: CF clear; or CF set and AX = the errno (ENODEV: no window server runs)
ui_open:
        call win_open                   ; (the ui_t starts with its win_t)
        jc .done
        push ax
        push bx
        mov ax, [bx + ui_t.win + win_t.fd]
        lea bx, [bx + ui_t.gfx]
        call gfx_begin
        pop bx
        pop ax
        mov word [bx + ui_t.held], 0
        mov word [bx + ui_t.buttons], 0 ; (and .state)
        call ui_set
        clc
.done:  ret

; ui_close: close the window.
;   in:  BX = the ui_t
;   out: CF clear; or CF set and AX = the errno
ui_close:
        jmp win_close

; ui_timer: a UI_EV_TICK event every so many jiffies (100 a second), or none.
;   in:  BX = the ui_t, CX = the jiffies (0: no timer)
;   out: CF clear; or CF set and AX = the errno
ui_timer:
        jmp win_timer

; ui_set: show another widget table in the window: the window is cleared, laid out and drawn before the next
; event, the focus goes to the table's first widget that takes it, and a UI_EV_PAINT event follows.
;   in:  BX = the ui_t, DX = the widget table
;   out: nothing
ui_set:
        push ax
        push cx
        push si
        push bp
        mov bp, bx
        mov [bp + ui_t.widgets], dx
        mov si, dx
        xor cx, cx                      ; CX = how many boxes are open
.walk:  mov al, [si + ui_widget_t.kind]
        add si, ui_widget_t_size
        cmp al, UI_KIND_HBOX
        ja .leaf
        test al, al
        jz .close
        inc cx
        jmp .walk
.close: dec cx
        jg .walk
        jmp .end
.leaf:  test cx, cx
        jnz .walk
.end:   mov [bp + ui_t.end], si
        mov word [bp + ui_t.focus], 0
        mov word [bp + ui_t.held], 0
        or byte [bp + ui_t.state], UI_STATE_CLEAR
        mov al, 1
        call ui_focus_step              ; the first widget that takes the focus
        pop bp
        pop si
        pop cx
        pop ax
        ret

; ui_redraw: draw a widget again before the next event, after the program changed its text, value or items; with
; no widget, clear the window and draw everything.
;   in:  BX = the ui_t, SI = the widget, or 0 for the whole window
;   out: nothing
ui_redraw:
        test si, si
        jz .all
        or byte [si + ui_widget_t.flags], UI_CHANGED
        ret
.all:   or byte [bx + ui_t.state], UI_STATE_CLEAR
        ret

; ui_focus: give a widget the focus.
;   in:  BX = the ui_t, SI = the widget (0: none)
;   out: nothing
ui_focus:
        push bp
        push bx
        mov bp, bx
        mov bx, si
        call ui_focus_set
        pop bx
        pop bp
        ret

; ui_flush: draw now what is marked for drawing, and send it (and what the program drew through ui_t.gfx) to the
; window: for a program that works for a while between two events.
;   in:  BX = the ui_t
;   out: nothing
ui_flush:
        push bp
        mov bp, bx
        call ui_pending
        pop bp
        ret

; ui_next_event: wait for the next thing the program must know of; the widgets' own work (drawing, the focus,
; editing, scrolling) is done here on the way.
;   in:  BX = the ui_t
;   out: CF clear, AL = the event (UI_EV_*), SI = its widget (0: none), and for UI_EV_KEY CL = the character, CH =
;        the key code, AH = the modifiers; for UI_EV_TICK CX = the periods gone by; for UI_EV_POINTER CX, DX = the
;        place and AH = the buttons; or CF set and AX = the errno (EINTR: a signal came first)
ui_next_event:
        push bp
        push bx
        mov bp, bx
.again: call ui_pending
        jc .painted                     ; the window was cleared and drawn whole
        mov bx, bp
        call win_next_event             ; AL = the type, AH = the modifiers, CX, DX = its numbers
        jc .done
        xor si, si
        cmp al, WIN_EV_EXPOSE
        je .expose
        cmp al, WIN_EV_KEY
        je .key
        cmp al, UI_WIN_EV_POINTER
        je .pointer
        cmp al, WIN_EV_TIMER
        mov bl, UI_EV_TICK
        je .plain
        cmp al, WIN_EV_CLOSE
        mov bl, UI_EV_CLOSE
        jne .again
.plain: mov al, bl
        jmp .ok
.expose:
        mov ax, [bp + ui_t.win + win_t.ew]      ; all of the window, or a part of it (libwin's win_t.ex ...)?
        cmp ax, [bp + ui_t.win + win_t.w]
        jne .part
        mov ax, [bp + ui_t.win + win_t.eh]
        cmp ax, [bp + ui_t.win + win_t.h]
        jne .part
        and byte [bp + ui_t.state], ~UI_STATE_CLEAR     ; (the window server has cleared the inside)
        call ui_layout
        call ui_mark_all
        call ui_pending
        jmp .painted
.part:  call ui_mark_part               ; the server cleared that part alone: only the widgets in it are drawn
        call ui_pending
.painted:
        mov al, UI_EV_PAINT
        xor si, si
        jmp .ok
.key:   call ui_key                     ; AL = the event (0: none), SI = its widget
        jmp .test
.pointer:
        mov al, [bp + ui_t.win + win_t.event + win_event_t.c]
        call ui_pointer_at
.test:  test al, al
        jz .again
.ok:    clc
.done:  pop bx
        pop bp
        ret

; ui_pending: draw the widgets marked for drawing and send the batch; first, when the whole window is due (a new
; table, ui_redraw of everything), clear it, lay it out and mark them all.
;   in:  BP = the ui_t
;   out: CF set when the whole window was drawn (the program's UI_EV_PAINT is due); else clear
ui_pending:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        xor ax, ax                      ; AH = 1 once the whole window was drawn
        cmp word [bp + ui_t.win + win_t.w], 0
        je .done                        ; no size yet: the first expose draws
        test byte [bp + ui_t.state], UI_STATE_CLEAR
        jz .draw
        and byte [bp + ui_t.state], ~UI_STATE_CLEAR
        mov al, UI_BACK
        xor cx, cx
        xor dx, dx
        mov si, [bp + ui_t.win + win_t.w]
        mov di, [bp + ui_t.win + win_t.h]
        call ui_g_fill
        call ui_layout
        call ui_mark_all
        mov ah, 1
.draw:  push ax
        mov bx, [bp + ui_t.widgets]
.next:  cmp bx, [bp + ui_t.end]
        jae .sent
        test byte [bx + ui_widget_t.flags], UI_DIRTY | UI_CHANGED
        jz .step
        call ui_paint
.step:  add bx, ui_widget_t_size
        jmp .next
.sent:  lea bx, [bp + ui_t.gfx]
        call gfx_flush
        pop ax
.done:  shr ah, 1                       ; CF = the whole window was drawn
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ui_mark_all: mark every widget for drawing.
;   in:  BP = the ui_t
;   out: nothing
ui_mark_all:
        push bx
        mov bx, [bp + ui_t.widgets]
.next:  cmp bx, [bp + ui_t.end]
        jae .done
        or byte [bx + ui_widget_t.flags], UI_DIRTY
        add bx, ui_widget_t_size
        jmp .next
.done:  pop bx
        ret

; ui_mark_part: mark for drawing the widgets that lie, wholly or partly, in the part of the window the last expose
; named (win_t.ex, .ey, .ew, .eh: docs/WINDOWS.md, "Events"); the others' pixels are still on the screen.
;   in:  BP = the ui_t
;   out: nothing
ui_mark_part:
        push ax
        push bx
        mov bx, [bp + ui_t.widgets]
.next:  cmp bx, [bp + ui_t.end]
        jae .done
        mov ax, [bp + ui_t.win + win_t.ex]
        add ax, [bp + ui_t.win + win_t.ew]
        cmp [bx + ui_widget_t.x], ax
        jge .step                       ; right of the part
        mov ax, [bp + ui_t.win + win_t.ey]
        add ax, [bp + ui_t.win + win_t.eh]
        cmp [bx + ui_widget_t.y], ax
        jge .step                       ; below it
        mov ax, [bx + ui_widget_t.x]
        add ax, [bx + ui_widget_t.w]
        cmp ax, [bp + ui_t.win + win_t.ex]
        jle .step                       ; left of it
        mov ax, [bx + ui_widget_t.y]
        add ax, [bx + ui_widget_t.h]
        cmp ax, [bp + ui_t.win + win_t.ey]
        jle .step                       ; above it
        or byte [bx + ui_widget_t.flags], UI_DIRTY
.step:  add bx, ui_widget_t_size
        jmp .next
.done:  pop bx
        pop ax
        ret

; ui_takes_focus: can a widget have the focus? (A button, a toggle, a field or a list that is not disabled.)
;   in:  BX = the widget
;   out: CF clear when it can; CF set when not
ui_takes_focus:
        cmp byte [bx + ui_widget_t.kind], UI_KIND_BUTTON
        jb .no
        cmp byte [bx + ui_widget_t.kind], UI_KIND_LIST
        ja .no
        test byte [bx + ui_widget_t.flags], UI_DISABLED | UI_HIDDEN
        jnz .no
        clc
        ret
.no:    stc
        ret

; ui_focus_set: move the focus to a widget; the one that had it and the one that gets it are drawn again.
;   in:  BP = the ui_t, BX = the widget (0: none)
;   out: nothing
ui_focus_set:
        push si
        mov si, [bp + ui_t.focus]
        cmp si, bx
        je .done
        mov [bp + ui_t.focus], bx
        test si, si
        jz .new
        or byte [si + ui_widget_t.flags], UI_DIRTY
.new:   test bx, bx
        jz .done
        or byte [bx + ui_widget_t.flags], UI_DIRTY
.done:  pop si
        ret

; ui_focus_step: move the focus to the next widget that takes it, or the one before (Tab, Shift+Tab), going round
; at the table's ends.
;   in:  BP = the ui_t, AL = 1 for the next, -1 for the one before
;   out: nothing
ui_focus_step:
        push ax
        push bx
        push cx
        push dx
        cbw
        mov dx, ui_widget_t_size
        imul dx                         ; AX = the step: a widget's size, forwards or backwards
        mov dx, ax
        mov ax, [bp + ui_t.end]
        sub ax, [bp + ui_t.widgets]
        mov cl, ui_widget_t_size
        div cl
        mov cx, ax                      ; CX = the widgets: at most that many steps
        xor ch, ch
        jcxz .done
        mov bx, [bp + ui_t.focus]
        test bx, bx
        jnz .step
        mov bx, [bp + ui_t.widgets]     ; no focus yet: start so that the first step lands on the table's first
        test dx, dx
        js .last
        sub bx, dx
        jmp .step
.last:  mov bx, [bp + ui_t.end]
.step:  add bx, dx
        cmp bx, [bp + ui_t.end]
        jb .low
        mov bx, [bp + ui_t.widgets]     ; past the end: the first
.low:   cmp bx, [bp + ui_t.widgets]
        jae .look
        mov bx, [bp + ui_t.end]         ; before the start: the last
        sub bx, ui_widget_t_size
.look:  call ui_takes_focus
        jnc .found
        loop .step
        jmp .done
.found: call ui_focus_set
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; ui_focus_towards: move the focus to the nearest widget in an arrow's direction: of the widgets whose centre lies
; that way, the one with the smallest distance, a step sideways counting double (so a row's neighbour wins over a
; widget of another row).
;   in:  BP = the ui_t, CH = the arrow's key code (UI_CODE_UP, _DOWN, _LEFT, _RIGHT)
;   out: nothing
ui_focus_towards:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov si, [bp + ui_t.focus]
        test si, si
        jnz .from
        mov al, 1
        call ui_focus_step
        jmp .done
.from:  xor di, di                      ; DI = the best widget so far, its cost on the stack
        mov ax, 0xFFFF
        push ax
        mov bx, [bp + ui_t.widgets]
.next:  cmp bx, [bp + ui_t.end]
        jae .chosen
        cmp bx, si
        je .step
        call ui_takes_focus
        jc .step
        mov ax, [bx + ui_widget_t.w]    ; AX = the centres' distance across, DX = down
        sub ax, [si + ui_widget_t.w]
        sar ax, 1
        add ax, [bx + ui_widget_t.x]
        sub ax, [si + ui_widget_t.x]
        mov dx, [bx + ui_widget_t.h]
        sub dx, [si + ui_widget_t.h]
        sar dx, 1
        add dx, [bx + ui_widget_t.y]
        sub dx, [si + ui_widget_t.y]
        cmp ch, UI_CODE_RIGHT
        je .along
        cmp ch, UI_CODE_LEFT
        jne .vertical
        neg ax
        jmp .along
.vertical:
        xchg ax, dx                     ; AX = along the arrow, DX = sideways
        cmp ch, UI_CODE_DOWN
        je .along
        neg ax
.along: test ax, ax
        jle .step                       ; not that way
        test dx, dx
        jns .cost
        neg dx
.cost:  shl dx, 1
        add ax, dx
        pop dx                          ; the best cost so far
        cmp ax, dx
        jae .keep
        mov dx, ax
        mov di, bx
.keep:  push dx
.step:  add bx, ui_widget_t_size
        jmp .next
.chosen:
        pop ax
        test di, di
        jz .done
        mov bx, di
        call ui_focus_set
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; ui_number: an unsigned 32-bit number as decimal text, for a label.
;   in:  DX:AX = the number, DI = a buffer (UI_NUMBER_SIZE bytes are enough)
;   out: DI = the text's end (its zero)
ui_number:
        push ax
        push bx
        push cx
        push dx
        push si
        mov bx, 10
        xor si, si                      ; SI = the digits, pushed last first
.digit: call math_div32                 ; DX:AX = the rest, CX = a digit
        push cx
        inc si
        mov cx, ax
        or cx, dx
        jnz .digit
.store: pop ax
        add al, '0'
        mov [di], al
        inc di
        dec si
        jnz .store
        mov byte [di], 0
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
