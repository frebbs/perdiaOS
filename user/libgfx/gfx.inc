; user/libgfx/gfx.inc: libgfx, drawing in a graphical window: requests built, batched and sent.
;
; Job: the routines a graphical program draws with (docs/WINDOWS.md; docs/APPLICATIONS.md, "The libraries"). Each
; routine adds one drawing REQUEST (kernel/syscall/win_format.inc: a fill, a line, an ellipse, text, a clip) to a
; BATCH, and gfx_flush sends the batch to the window in one write(): a clock's second hand, erased and drawn again
; with the hands it crossed, is one system call, so the screen never shows a frame half drawn by a program that was
; interrupted between two. A batch that fills up is sent at once and a new one started.
;
; The batch lives in the CALLER's memory, a gfx_t the program provides (decided 2026-12-07: a shared library has no
; variables of its own, TD-130; every routine is given the gfx_t in BX). Coordinates are pixels of the window's
; inside, signed; colours are 0-15, or a role (WIN_COLOUR_BACKGROUND, _TEXT, _ACCENT, _BORDER) the window manager
; turns into the theme's colour. Text is the 8 x 16 font: gfx_text_width measures it (8 pixels a character),
; GFX_TEXT_HEIGHT is its height, and its x is rounded down to a multiple of 8.
;
; gfx_flush makes its one system call, write, through the C library (user/libgfx/imports.inc); gfx_send gives libwin
; the same request-building for a request it sends at once.
; Every routine keeps every register but those it returns, and gives CF set with AX = the errno when a batch it had
; to send could not be. gfx_t and the constants a program needs are in user/libgfx/exports.inc.

        section .text

; gfx_begin: start drawing into a window: an empty batch for its descriptor.
;   in:  BX = a gfx_t, AX = the window's descriptor (win_t.fd, user/libwin)
;   out: nothing
gfx_begin:
        mov [bx + gfx_t.fd], ax
        mov word [bx + gfx_t.used], 0
        ret

; gfx_flush: send the batch to the window (one write), and start an empty one.
;   in:  BX = the gfx_t
;   out: CF clear; or CF set and AX = the errno (the batch is dropped either way)
gfx_flush:
        push bx
        push cx
        push dx
        push ax
        mov dx, [bx + gfx_t.used]
        test dx, dx
        jz .done                        ; (CF clear)
        mov word [bx + gfx_t.used], 0
        lea cx, [bx + gfx_t.batch]
        mov bx, [bx + gfx_t.fd]
        call write                      ; (libc's: AX = -errno with CF set when it fails)
        jnc .done
        neg ax
        add sp, 2                       ; AX: the errno
        stc
        jmp .failed
.done:  pop ax
        clc
.failed:
        pop dx
        pop cx
        pop bx
        ret

; gfx_reserve: room for a request at the batch's end (the batch is sent first when the request would not fit).
;   in:  BX = the gfx_t, AX = the request's size
;   out: CF clear and DI = where it goes (its bytes counted as used); or CF set and AX = the errno
gfx_reserve:
        push ax
        add ax, [bx + gfx_t.used]
        cmp ax, GFX_BATCH
        jbe .room
        call gfx_flush
        jc .failed
.room:  pop ax
        lea di, [bx + gfx_t.batch]
        add di, [bx + gfx_t.used]
        add [bx + gfx_t.used], ax
        clc
        ret
.failed:
        add sp, 2
        stc
        ret

; gfx_request: add a request of four numbers (fill, line, ellipse, clip) to the batch.
;   in:  BX = the gfx_t, AL = the operation (WIN_REQ_*), AH = the colour, CX, DX, SI, DI = the four numbers
;   out: CF clear; or CF set and AX = the errno
gfx_request:
        push bp
        push di
        mov bp, di                      ; BP = the fourth number (a register here)
        push ax
        mov ax, WIN_REQ_SIZE
        call gfx_reserve                ; DI = the request's place
        jc .failed
        pop ax
        mov [di + win_req_t.op], al
        mov byte [di + win_req_t.size], WIN_REQ_SIZE
        mov [di + win_req_t.colour], ah
        mov byte [di + win_req_t.colour2], 0
        mov [di + win_req_t.x], cx
        mov [di + win_req_t.y], dx
        mov [di + win_req_t.w], si
        mov [di + win_req_t.h], bp
        clc
        jmp .done
.failed:
        add sp, 2
        stc
.done:  pop di
        pop bp
        ret

; gfx_fill: a rectangle, filled.
;   in:  BX = the gfx_t, AL = the colour, CX = x, DX = y, SI = the width, DI = the height
;   out: CF clear; or CF set and AX = the errno
gfx_fill:
        push ax
        mov ah, al
        mov al, WIN_REQ_FILL
        jmp gfx_four

; gfx_line: a line from (x0, y0) to (x1, y1), both ends included.
;   in:  BX = the gfx_t, AL = the colour, CX = x0, DX = y0, SI = x1, DI = y1
;   out: CF clear; or CF set and AX = the errno
gfx_line:
        push ax
        mov ah, al
        mov al, WIN_REQ_LINE
        jmp gfx_four

; gfx_ellipse: an ellipse's outline round a centre (a circle when the radii are the same).
;   in:  BX = the gfx_t, AL = the colour, CX = the centre's x, DX = its y, SI = the horizontal radius, DI = the
;        vertical one (at most 255)
;   out: CF clear; or CF set and AX = the errno
gfx_ellipse:
        push ax
        mov ah, al
        mov al, WIN_REQ_ELLIPSE
        jmp gfx_four

; gfx_fill_ellipse: an ellipse, filled.
;   in:  BX = the gfx_t, AL = the colour, CX = the centre's x, DX = its y, SI, DI = the radii
;   out: CF clear; or CF set and AX = the errno
gfx_fill_ellipse:
        push ax
        mov ah, al
        mov al, WIN_REQ_FILL_ELLIPSE
        jmp gfx_four

; gfx_clip: from here to the end of the batch, draw only inside a rectangle of the window.
;   in:  BX = the gfx_t, CX = x, DX = y, SI = the width, DI = the height
;   out: CF clear; or CF set and AX = the errno
gfx_clip:
        push ax
        mov ax, WIN_REQ_CLIP
; gfx_four: the end of the routines above: their request, and AX back as it was unless an error replaces it.
;   in:  AL = the operation, AH = the colour, the caller's AX on the stack; the rest as gfx_request
;   out: CF clear; or CF set and AX = the errno
gfx_four:
        call gfx_request
        jc .failed
        pop ax
        ret
.failed:
        add sp, 2
        stc
        ret

; gfx_text: text in the font, its first cell's top-left corner at (x rounded down to a multiple of 8, y), in a colour
; on a background colour; past GFX_TEXT_MAX characters it is cut.
;   in:  BX = the gfx_t, AL = the colour, AH = the background's, CX = x, DX = y, SI = the text (zero-terminated)
;   out: CF clear; or CF set and AX = the errno
gfx_text:
        push cx
        push si
        push di
        push ax
        push cx
        call gfx_text_length            ; CX = the characters
        mov ax, cx
        add ax, WIN_REQ_TEXT
        call gfx_reserve                ; DI = the request's place
        jc .no_room
        mov ax, cx                      ; (AX = the characters, while CX is x again)
        pop cx
        mov [di + win_req_t.x], cx
        mov [di + win_req_t.y], dx
        mov cx, ax
        add al, WIN_REQ_TEXT
        mov [di + win_req_t.size], al
        mov byte [di + win_req_t.op], WIN_REQ_PRINT
        pop ax
        mov [di + win_req_t.colour], al
        mov [di + win_req_t.colour2], ah
        add di, WIN_REQ_TEXT
        rep movsb                       ; (ES = DS: the program's)
        clc
        jmp .done
.no_room:
        add sp, 4                       ; (x and AX: AX is the errno)
        stc
.done:  pop di
        pop si
        pop cx
        ret

; gfx_text_length: a text's length, cut to what one request carries.
;   in:  SI = the text
;   out: CX = its characters (at most GFX_TEXT_MAX)
gfx_text_length:
        push si
        xor cx, cx
.next:  cmp byte [si], 0
        je .done
        inc si
        inc cx
        cmp cx, GFX_TEXT_MAX
        jb .next
.done:  pop si
        ret

; gfx_text_width: how wide a text is drawn, in pixels (its height is GFX_TEXT_HEIGHT).
;   in:  SI = the text
;   out: AX = its width
gfx_text_width:
        push cx
        call gfx_text_length
        mov ax, cx
        mov cl, GFX_CHAR_SHIFT
        shl ax, cl
        pop cx
        ret

; gfx_send: one request of four numbers, built and written to a window at once, with no batch (libwin's
; win_invalidate: a program that has no gfx_t).
;   in:  BX = the window's descriptor, AL = the operation (WIN_REQ_*), AH = the colour, CX, DX, SI, DI = the four numbers
;   out: CF clear; or CF set and AX = the errno
gfx_send:
        push bx
        push cx
        push dx
        push bp
        push ax
        sub sp, WIN_REQ_SIZE
        mov bp, sp                      ; BP = the record, on the program's stack (SS = DS)
        mov [bp + win_req_t.op], al
        mov byte [bp + win_req_t.size], WIN_REQ_SIZE
        mov [bp + win_req_t.colour], ah
        mov byte [bp + win_req_t.colour2], 0
        mov [bp + win_req_t.x], cx
        mov [bp + win_req_t.y], dx
        mov [bp + win_req_t.w], si
        mov [bp + win_req_t.h], di
        mov cx, bp
        mov dx, WIN_REQ_SIZE
        call write                      ; (BX = the descriptor)
        lea sp, [bp + WIN_REQ_SIZE]     ; the record off the stack (LEA keeps the flags)
        jc .failed
        pop ax
        clc
        jmp .out
.failed:
        neg ax
        add sp, 2                       ; (the caller's AX: the errno replaces it)
        stc
.out:   pop bp
        pop dx
        pop cx
        pop bx
        ret
