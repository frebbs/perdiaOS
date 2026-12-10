; user/wm/region.inc: a region of the screen as a list of rectangles, and taking a rectangle out of it.
;
; Job: answer "which pixels of this rectangle are NOT covered by those windows?" for the window server's painting
; (user/wm/paint.inc). To draw without flicker, nothing may be painted twice: the background is painted only where no
; window is (the gaps), and a terminal window's inside only where its cells are not (the slack round them). Both are
; "a rectangle less some rectangles": a REGION, kept here as a list of rectangles that do not overlap (rgn_list).
;   rgn_set       the region is one rectangle
;   rgn_subtract  take a rectangle out of it: every piece that touches it is cut into the (at most four) pieces left
;                 round it: the strip above, the strip below, and between those the parts left and right of it
; The painter then goes through rgn_list (rgn_count rectangles). The list holds RGN_MAX rectangles: tiled windows
; leave few pieces (each window adds at most three), and should the list ever fill, rgn_overflow is set and the
; painter falls back on painting the whole rectangle and everything over it.
; Every routine keeps every register.

RGN_MAX             equ 48

        section .bss
        alignb 2
rgn_list            resb RGN_MAX * rect_t_size
rgn_count           resw 1              ; the rectangles in rgn_list
rgn_overflow        resb 1              ; 1 when a piece did not fit: the list is not the whole region
        alignb 2
rgn_cut             resw 4              ; rgn_subtract: the rectangle taken out, as x0, y0, x1, y1
rgn_piece           resw 4              ; and the piece being cut, the same way

        section .text

; rgn_set: make the region one rectangle (an empty one: no rectangle).
;   in:  SI = a rect_t
;   out: nothing
rgn_set:
        push ax
        push cx
        push si
        push di
        mov word [rgn_count], 0
        mov byte [rgn_overflow], 0
        cmp word [si + rect_t.w], 0
        jle .done
        cmp word [si + rect_t.h], 0
        jle .done
        mov di, rgn_list
        mov cx, rect_t_size / 2
        rep movsw
        inc word [rgn_count]
.done:  pop di
        pop si
        pop cx
        pop ax
        ret

; rgn_subtract: take a rectangle out of the region (the file's header).
;   in:  SI = a rect_t
;   out: nothing
rgn_subtract:
        pusha
        mov ax, [si + rect_t.x]         ; the cut, as edges
        mov [rgn_cut], ax
        add ax, [si + rect_t.w]
        mov [rgn_cut + 4], ax
        mov ax, [si + rect_t.y]
        mov [rgn_cut + 2], ax
        add ax, [si + rect_t.h]
        mov [rgn_cut + 6], ax
        mov cx, [rgn_count]             ; only the pieces there now: those added here lie outside the cut
        mov si, rgn_list
.piece: test cx, cx
        jnz .cut
        jmp .done
.cut:   mov ax, [si + rect_t.x]         ; this piece, as edges
        mov [rgn_piece], ax
        add ax, [si + rect_t.w]
        mov [rgn_piece + 4], ax
        mov ax, [si + rect_t.y]
        mov [rgn_piece + 2], ax
        add ax, [si + rect_t.h]
        mov [rgn_piece + 6], ax
        mov ax, [rgn_cut]               ; do they overlap at all?
        cmp ax, [rgn_piece + 4]
        jge .next
        mov ax, [rgn_cut + 4]
        cmp ax, [rgn_piece]
        jle .next
        mov ax, [rgn_cut + 2]
        cmp ax, [rgn_piece + 6]
        jge .next
        mov ax, [rgn_cut + 6]
        cmp ax, [rgn_piece + 2]
        jle .next
        mov word [si + rect_t.w], 0     ; the piece itself goes (an empty rectangle: painters skip it)...
        mov ax, [rgn_piece]             ; ...and what is left of it round the cut is added:
        mov bx, [rgn_piece + 2]
        mov dx, [rgn_piece + 4]
        mov di, [rgn_cut + 2]           ; the strip above the cut,
        call .add                       ; (x0 AX, y0 BX, x1 DX, y1 DI)
        mov bx, [rgn_cut + 6]           ; the strip below it,
        mov di, [rgn_piece + 6]
        call .add
        mov bx, [rgn_cut + 2]           ; and, on the cut's own lines (held to the piece's),
        cmp bx, [rgn_piece + 2]
        jge .top
        mov bx, [rgn_piece + 2]
.top:   mov di, [rgn_cut + 6]
        cmp di, [rgn_piece + 6]
        jle .bottom
        mov di, [rgn_piece + 6]
.bottom:
        mov dx, [rgn_cut]               ; the part left of it
        call .add
        mov ax, [rgn_cut + 4]           ; and the part right of it
        mov dx, [rgn_piece + 4]
        call .add
.next:  add si, rect_t_size
        dec cx
        jmp .piece
.done:  popa
        ret
.add:                                   ; add the rectangle x0 AX, y0 BX, x1 DX, y1 DI when it is not empty
        cmp ax, dx
        jge .empty
        cmp bx, di
        jge .empty
        push si
        mov si, [rgn_count]
        cmp si, RGN_MAX
        jae .full
        inc word [rgn_count]
        shl si, 3                       ; rect_t is 8 bytes
        add si, rgn_list
        mov [si + rect_t.x], ax
        mov [si + rect_t.y], bx
        push dx
        sub dx, ax
        mov [si + rect_t.w], dx
        pop dx
        push di
        sub di, bx
        mov [si + rect_t.h], di
        pop di
        pop si
.empty: ret
.full:  mov byte [rgn_overflow], 1
        pop si
        ret
