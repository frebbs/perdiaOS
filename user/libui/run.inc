; user/libui/run.inc: a libui program's event loop, with a routine of the program's per widget: ui_run.
;
; Job: the few lines every program with widgets would otherwise write itself (docs/APPLICATIONS.md, "Writing a libui
; program"). A program includes this file in its own text (it is not in /lib/libui.so: the library cannot call
; back into a program, whose code is another segment) and, after ui_open, calls ui_run, which waits for events
; (ui_next_event) and calls the program's HANDLERS:
;   - an event of a widget (UI_EV_ACTIVATE, UI_EV_CHANGE) goes to the widget's .handler, when it has one;
;   - every other event (a key no widget took, the timer, the paint, the pointer, the close) goes to the ui_t's
;     .handler, when the program set one.
; A handler is called with BX = the ui_t, AL = the event, SI = the widget (or 0) and the event's numbers (AH, CX,
; DX) as ui_next_event gives them; it may change every register, and answers CF set to end the loop. The loop
; also ends when the window is closed (UI_EV_CLOSE, after the program's handler saw it) and, in a program with no
; handler of its own for the other events, on Esc.

        section .text

; ui_run: the event loop: wait, call the program's handlers, until one ends it or the window is closed.
;   in:  BX = the ui_t (its window open)
;   out: nothing; AX, CX, DX, SI, DI changed
ui_run:
.next:  call ui_next_event
        jc .done                        ; the window's descriptor is gone, or a signal
        push bx
        push ax
        mov di, [bx + ui_t.handler]
        test si, si
        jz .call
        mov di, [si + ui_widget_t.handler]
.call:  test di, di
        jz .default
        push cx
        call di
        pop cx
        pop ax
        pop bx
        jc .done
        jmp .close
.default:
        pop ax
        pop bx
        test si, si
        jnz .close
        cmp al, UI_EV_KEY
        jne .close
        cmp cl, UI_KEY_ESC
        je .done
.close: cmp al, UI_EV_CLOSE
        jne .next
.done:  ret
