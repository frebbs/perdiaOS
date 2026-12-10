; user/wm/shapes.inc: lines at any slope, and ellipses (circles), outlined or filled, clipped.
;
; Job: the drawing library's shapes beyond rectangles, for the graphical windows' requests (user/wm/request.inc),
; lifted from the kernel's former kernel/gfx/shapes.inc:
; a LINE between any two pixels and an ELLIPSE round a centre. Both are drawn as runs of pixels in a row or a column,
; each run one draw_fill (user/wm/draw.inc), so the clipping, the bit mask and the colour are draw_fill's.
;
; A LINE is Bresenham's (1965): the axis along which the line is longer is the MAJOR axis; the line takes one pixel
; per step along it, and an ERROR term, started at half the major distance, loses the minor distance at each step;
; when it falls below zero the line steps on the minor axis too and the error gains the major distance. Only
; additions and subtractions of whole numbers: what a 1965 plotter, and a 286, can do fast. The pixels between two
; minor steps lie in one row (or column), so they are filled as one run: a nearly horizontal line of 300 pixels is a
; few rectangles, not 300.
;
; An ELLIPSE with radii rx, ry is drawn a row at a time, its rows y = 0 to ry above and below the centre. Row y's
; half-width is rx * sqrt(ry^2 - y^2) / ry; the square root is taken of ry^2 - y^2 + ry, which rounds it as the
; midpoint circle algorithm does (the "+ ry" is the half pixel: (n + 1/2)^2 = n^2 + n + 1/4), and that fits in 16
; bits while ry is at most DRAW_MAX_RY (255: the screen is 480 pixels tall). A FILLED ellipse is each row's run
; across. An OUTLINE draws in each row only the pixels from the next row's half-width to this row's, so steep parts
; (near the sides) are runs down the rows and flat parts (top and bottom) runs along them, with no gaps.
; Every routine keeps every register.

DRAW_MAX_RY         equ 255             ; the tallest ellipse's vertical radius (row y's square stays in 16 bits)
DRAW_AXIS_Y         equ 2               ; in a point or a rect_t: x at 0, y at 2; the size 4 bytes after each

        section .bss
draw_seg_pos        resw 2              ; the line's pixel being reached (x, y)
draw_seg_step       resw 2              ; its steps: +1 or -1 on each axis
draw_seg_delta      resw 2              ; its distances along each axis
draw_seg_rect       resb rect_t_size    ; a run
draw_ell            resw 4              ; the ellipse: its centre x, y and its radii rx, ry
draw_ell_colour     resb 1
draw_ell_filled     resb 1

        section .text

; draw_segment: a line from one pixel to another, both included, one pixel wide, clipped (Bresenham's; the file's
; header).
;   in:  SI = four words: x0, y0, x1, y1; AL = the colour
;   out: nothing
draw_segment:
        pusha
        mov dl, al                      ; DL = the colour
        xor bx, bx                      ; each axis: BX = 0 for x, DRAW_AXIS_Y for y
.axis:  mov ax, [si + bx]
        mov [draw_seg_pos + bx], ax
        mov cx, [si + bx + 4]           ; the end on this axis
        sub cx, ax
        mov word [draw_seg_step + bx], 1
        jns .forward
        neg cx
        mov word [draw_seg_step + bx], -1
.forward:
        mov [draw_seg_delta + bx], cx
        add bx, DRAW_AXIS_Y
        cmp bx, 2 * DRAW_AXIS_Y
        jb .axis
        xor bx, bx                      ; BX = the major axis, DI = the minor one
        mov di, DRAW_AXIS_Y
        mov ax, [draw_seg_delta]
        cmp ax, [draw_seg_delta + DRAW_AXIS_Y]
        jae .major
        xchg bx, di
.major: mov cx, [draw_seg_delta + bx]   ; CX = the steps left
        mov bp, cx                      ; BP = the error (a register here, not an address)
        shr bp, 1
        mov si, [draw_seg_pos + bx]     ; SI = where the run started, on the major axis
.step:  jcxz .last
        sub bp, [draw_seg_delta + di]
        jns .along
        call .run                       ; the run ends: a step on the minor axis
        add bp, [draw_seg_delta + bx]
        mov ax, [draw_seg_step + di]
        add [draw_seg_pos + di], ax
        mov ax, [draw_seg_step + bx]
        add [draw_seg_pos + bx], ax
        mov si, [draw_seg_pos + bx]
        dec cx
        jmp .step
.along: mov ax, [draw_seg_step + bx]
        add [draw_seg_pos + bx], ax
        dec cx
        jmp .step
.last:  call .run
        popa
        ret
.run:                                   ; the run from SI to draw_seg_pos on the major axis BX, in colour DL
        push ax
        push si
        mov ax, [draw_seg_pos + bx]
        cmp ax, si
        jge .ordered
        xchg ax, si
.ordered:
        sub ax, si
        inc ax
        mov [draw_seg_rect + bx], si
        mov [draw_seg_rect + bx + 4], ax
        mov ax, [draw_seg_pos + di]
        mov [draw_seg_rect + di], ax
        mov word [draw_seg_rect + di + 4], 1
        mov si, draw_seg_rect
        mov al, dl
        call draw_fill
        pop si
        pop ax
        ret

; draw_ellipse: an ellipse round a centre, its outline or filled, clipped (the file's header). A negative radius
; draws nothing; a vertical radius over DRAW_MAX_RY counts as DRAW_MAX_RY.
;   in:  SI = four words: the centre's x and y, the radii rx and ry; AL = the colour; AH = 1 to fill it, 0 for the
;        outline
;   out: nothing
draw_ellipse:
        pusha
        mov [draw_ell_colour], ax       ; (and draw_ell_filled from AH)
        mov di, draw_ell
        mov cx, 4
        rep movsw
        cmp word [draw_ell + 4], 0
        jl .done
        mov ax, [draw_ell + 6]
        test ax, ax
        jl .done
        cmp ax, DRAW_MAX_RY
        jbe .ry
        mov word [draw_ell + 6], DRAW_MAX_RY
.ry:    xor cx, cx                      ; CX = the row, from the centre's
.row:   call .width
        mov di, ax                      ; DI = this row's half-width
        mov dx, ax                      ; the run: from -BX to DX, and on the left from -DX to BX
        xor bx, bx
        cmp byte [draw_ell_filled], 0
        jne .left_too
        inc cx
        call .width                     ; the next row's (-1 past the last)
        dec cx
        inc ax
        cmp ax, di
        jle .from
        mov ax, di
.from:  mov bx, ax                      ; the right side's run: BX to DX
        call .runs
        jmp .next
.left_too:
        mov bx, dx
        neg bx                          ; filled: one run, -DX to DX
        call .span
        jmp .next
.next:  inc cx
        cmp cx, [draw_ell + 6]
        jbe .row
.done:  popa
        ret
.runs:                                  ; the outline's two runs of row CX: BX to DX and -DX to -BX
        call .span
        push bx
        push dx
        neg bx
        neg dx
        xchg bx, dx
        call .span
        pop dx
        pop bx
        ret
.span:                                  ; centre x + BX to centre x + DX, on rows centre y + CX and centre y - CX
        push ax
        push si
        mov si, draw_seg_rect
        mov ax, [draw_ell]
        add ax, bx
        mov [si + rect_t.x], ax
        mov ax, dx
        sub ax, bx
        inc ax
        mov [si + rect_t.w], ax
        mov word [si + rect_t.h], 1
        mov ax, [draw_ell + 2]
        add ax, cx
        mov [si + rect_t.y], ax
        mov al, [draw_ell_colour]
        call draw_fill
        jcxz .once
        mov ax, [draw_ell + 2]
        sub ax, cx
        mov [si + rect_t.y], ax
        mov al, [draw_ell_colour]
        call draw_fill
.once:  pop si
        pop ax
        ret
.width:                                 ; AX = row CX's half-width: rx * isqrt(ry^2 - y^2 + ry) / ry; -1 past ry
        push bx
        push dx
        mov ax, -1
        mov bx, [draw_ell + 6]          ; BX = ry
        cmp cx, bx
        ja .width_done
        mov ax, [draw_ell + 4]
        test bx, bx
        jz .width_done                  ; a flat ellipse: one row, rx wide each side
        mov ax, bx
        mul bx                          ; ry^2 (at most 65025)
        add ax, bx                      ; + ry (at most 65280)
        push ax
        mov ax, cx
        mul cx
        mov dx, ax
        pop ax
        sub ax, dx                      ; - y^2
        call draw_isqrt                 ; at most ry: (ry + 1)^2 > ry^2 + ry
        mul word [draw_ell + 4]         ; DX:AX = that times rx
        div bx                          ; / ry: at most rx, so no overflow
.width_done:
        pop dx
        pop bx
        ret

; draw_isqrt: the integer square root of a 16-bit number (the largest r with r * r <= n), digit by digit in base 4.
;   in:  AX = n
;   out: AX = r
draw_isqrt:
        push bx
        push cx
        push dx
        xor bx, bx                      ; BX = the root so far
        mov cx, 0x4000                  ; CX = the highest power of 4 that is not above n
.top:   cmp cx, ax
        jbe .digit
        shr cx, 1
        shr cx, 1
        jnz .top
        jmp .done
.digit: mov dx, bx
        add dx, cx
        cmp ax, dx
        jb .smaller
        sub ax, dx
        shr bx, 1
        add bx, cx
        jmp .on
.smaller:
        shr bx, 1
.on:    shr cx, 1
        shr cx, 1
        jnz .digit
.done:  mov ax, bx
        pop dx
        pop cx
        pop bx
        ret
