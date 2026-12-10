; user/crt/memmove.asm: memmove for C programs: copy bytes between places that may overlap, with REP MOVSB.
;
; Job: C's memmove(to, from, n), in the static helper library as an object of its own, so that only the programs that
; call it carry it (string.c's routines are one object). A text editor's buffer (user/libtext/) opens and closes a gap
; in its text by moving up to tens of kilobytes at a time, so this one is the 286's string move, not a loop in C: REP
; MOVSB moves a byte in 4 clocks. When the destination is above the source and they overlap, the bytes are moved from
; the last one down (the direction flag set for the move and cleared after: the convention keeps it clear), so none
; is overwritten before it is read. A program is one segment (docs/C.md): DS and ES are the same for the move.
; wcc's convention: the first three arguments in AX, DX and BX, the result in AX; BX and DX may be changed, every
; other register kept.

        cpu 286
        bits 16

        section _TEXT class=CODE public align=1 use16
        group DGROUP _TEXT

        global memmove_

        section _TEXT

; memmove_: memmove(to, from, n): copy N bytes from FROM to TO, which may overlap; gives TO.
;   in:  AX = to, DX = from, BX = n
;   out: AX = to
memmove_:
        push cx
        push si
        push di
        push es
        push ds
        pop es                          ; ES = DS: the program's one segment
        mov di, ax
        mov si, dx
        mov cx, bx
        cmp di, si
        jbe .up                         ; to below from (or the same): first byte first
        add si, cx                      ; to above from: last byte first
        dec si
        add di, cx
        dec di
        std
        rep movsb
        cld
        jmp .done
.up:    rep movsb
.done:  pop es
        pop di
        pop si
        pop cx
        ret
