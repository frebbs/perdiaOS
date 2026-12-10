; user/wm/desk_req.inc: the desktop's requests in a window's writes: acting on a window, placing one, icons.
;
; Job: the three request records of the desktop's protocol (kernel/syscall/win_format.inc; docs/WINDOWS.md, "The
; desktop's protocol"), which reach the server in a WIN_MSG_DRAW as every drawing record does (user/wm/request.inc
; calls these through its table):
;   WIN_REQ_ACT    colour = WIN_ACT_*, x = a window's serial: focus, minimise, restore, maximise or close that
;                  window (user/wm/desk.inc), or end the session (WIN_ACT_LOGOFF);
;   WIN_REQ_PLACE  x, y, w, h: the writer's own window goes there (a dock, a popup, a floating window);
;   WIN_REQ_ICON   x, y, then an icon's name (or, colour2 = WIN_ICON_DATA, a PIC1 picture): the icon drawn with its
;                  mask, as any drawing is, in the window's inside and under the floating windows above it.
; ACT and PLACE change the screen's windows, so they are done outside the window's drawing (occ_end first, as
; WIN_REQ_INVALIDATE does), and the rest of the write is drawn where the window is afterwards. They are done even
; when the writer's window is not on the screen (desk_draw_hidden): a request is not a picture to be drawn again.
;
; ICONS (docs/ICONS.md): PIC1, up to 32 x 32, 4 bits a pixel and a mask. A named icon is read from
; /usr/share/icons/NAME.icn once and kept (ICON_SLOTS of them, the oldest given up first), so a taskbar drawn again
; reads no disk. It is drawn a byte of 8 pixels at a time: the pixels turned into the four planes' bytes, then, with
; the VGA's bit mask register set to the mask's byte, each plane written once (write mode 0, after a read that loads
; the latches, so the masked pixels keep what is under them). Decided 2026-12-10: the server draws icons, not the
; desk with bitmaps: a 32 x 32 icon of 16 colours would be a bitmap request per colour, every one copied twice.

ICON_SLOTS          equ 8               ; icons kept
ICON_NAME_MAX       equ 16              ; a name, its zero included
ICON_MAX_SIDE       equ 32              ; the largest width and height
ICON_BYTES          equ 6 + ICON_MAX_SIDE * ICON_MAX_SIDE / 2 + ICON_MAX_SIDE * ICON_MAX_SIDE / 8     ; 646
ICON_HEADER         equ 6               ; "PIC1", the width, the height

        section .rodata
icon_dir            db "/usr/share/icons/", 0
icon_suffix         db ".icn", 0
icon_magic          db "PIC1"

        section .bss
icon_next           resb 1              ; the slot the next icon read takes
icon_names          resb ICON_SLOTS * ICON_NAME_MAX     ; each slot's name (empty: none)
icon_path           resb 48             ; a file's path
        alignb 2
icon_data           resb ICON_SLOTS * ICON_BYTES        ; each slot's picture
icon_x              resw 1              ; icon_draw: the picture's place on the screen,
icon_y              resw 1
icon_row_bytes      resw 1              ;   a row's bytes of mask (its width / 8),
icon_mask           resw 1              ;   where its mask is
icon_box            resb rect_t_size    ;   and its rectangle

        section .text

; win_req_act: WIN_REQ_ACT in a window's write (the file's header).
;   in:  SI = the record, BX = the window's record (win_rec_t), AL = its colour (the action)
;   out: nothing
win_req_act:
        call occ_end
        call draw_clip_screen           ; (the window's clip is not the screen's: what is drawn now is anywhere)
        call desk_act_record
        jmp desk_req_after

; win_req_place: WIN_REQ_PLACE in a window's write.
;   in:  SI = the record, BX = the window's record (win_rec_t)
;   out: nothing
win_req_place:
        call occ_end
        call draw_clip_screen
        call desk_place_record
; desk_req_after: the rest of a write is drawn where the window is now: its inside again, all of it the clip (as at
; a write's start), under the floating windows above it; nowhere when it is no longer in sight.
;   in:  BX = the window's record
;   out: nothing
desk_req_after:
        push ax
        push cx
        push si
        push di
        mov al, [bx + win_rec_t.wm]
        call win_inner_of
        lea di, [bx + win_rec_t.clip]
        mov si, win_inner
        mov cx, rect_t_size / 2
        rep movsw
        call wm_visible
        jnc .seen
        mov word [bx + win_rec_t.clip + rect_t.w], 0    ; (out of sight: what follows draws nothing)
.seen:  call occ_begin
        lea si, [bx + win_rec_t.clip]
        call draw_set_clip
        pop di
        pop si
        pop cx
        pop ax
        ret

; desk_draw_hidden: a write of a window not on the screen: its drawing is dropped, its ACT and PLACE requests done.
;   in:  SI = the window's record (win_rec_t), DX = the first record, BP = the records' end
;   out: nothing
desk_draw_hidden:
        pusha
        mov bx, si
        mov si, dx
.next:  cmp si, bp
        jae .done
        mov al, [si + win_req_t.op]
        cmp al, WIN_REQ_ACT
        jne .place
        call desk_act_record
        jmp .skip
.place: cmp al, WIN_REQ_PLACE
        jne .skip
        call desk_place_record
.skip:  mov al, [si + win_req_t.size]
        xor ah, ah
        test ax, ax
        jz .done
        add si, ax
        jmp .next
.done:  popa
        ret

; desk_act_record: do what a WIN_REQ_ACT record asks (in the desktop session; nothing in the tiling one).
;   in:  SI = the record
;   out: nothing
desk_act_record:
        cmp byte [wm_desk], 0
        je .none
        pusha
        mov ah, [si + win_req_t.colour]
        cmp ah, WIN_ACT_LOGOFF
        jne .window
        call wm_act_exit                ; (does not return)
.window:
        mov cx, [si + win_req_t.x]
        call desk_find                  ; AL = the window
        jc .done
        call desk_act
.done:  popa
.none:  ret

; desk_place_record: put the writer's window where a WIN_REQ_PLACE record says (it must float; a kind's window may
; be as small as DESK_KIND_MIN). A dock's place changes the work area.
;   in:  SI = the record, BX = the window's record (win_rec_t)
;   out: nothing
desk_place_record:
        pusha
        mov al, [bx + win_rec_t.wm]
        lea si, [si + win_req_t.x]
        mov di, float_new
        call wm_rect_copy
        call desk_kind_of
        jz .place
        mov word [float_min_w], DESK_KIND_MIN
        mov word [float_min_h], DESK_KIND_MIN
.place: call float_change
        mov word [float_min_w], WM_FLOAT_MIN_W
        mov word [float_min_h], WM_FLOAT_MIN_H
        call wm_win
        and byte [si + wm_win_t.flags], ~WM_WIN_MAXED & 0xFF
        call desk_area_check
        popa
        ret

; win_req_icon: WIN_REQ_ICON: an icon, by its name or as the record's own picture, at (x rounded down to a
; multiple of 8, y) of the inside; nothing when it cannot be had.
;   in:  SI = the record, BX = the window's record
;   out: nothing
win_req_icon:
        pusha
        mov dx, si                      ; DX = the record
        mov bx, win_req_t.x
        call win_req_move               ; (to the screen)
        mov ax, [si + win_req_t.x]
        mov [icon_x], ax
        mov ax, [si + win_req_t.y]
        mov [icon_y], ax
        mov cl, [si + win_req_t.size]
        xor ch, ch
        sub cx, WIN_REQ_TEXT            ; CX = the bytes after the header's first 8
        add si, WIN_REQ_TEXT            ; SI = the name, or the picture
        mov bx, dx
        cmp byte [bx + win_req_t.colour2], WIN_ICON_DATA
        je .data
        call icon_named                 ; SI = the picture
        jc .done
        jmp .draw
.data:  call icon_check
        jc .done
.draw:  call icon_draw
.done:  popa
        ret

; icon_check: is this a PIC1 picture the server draws: "PIC1", a width and a height that are multiples of 8 and at
; most ICON_MAX_SIDE, and all of its bytes there?
;   in:  SI = the bytes, CX = how many there are
;   out: CF clear when it is; CF set when not
icon_check:
        pusha
        mov di, icon_magic
        mov bx, 4
.magic: mov al, [si + bx - 1]
        cmp al, [di + bx - 1]
        jne .no
        dec bx
        jnz .magic
        mov al, [si + 4]
        mov ah, [si + 5]
        test ax, (7 << 8) | 7
        jnz .no
        test al, al
        jz .no
        test ah, ah
        jz .no
        cmp al, ICON_MAX_SIDE
        ja .no
        cmp ah, ICON_MAX_SIDE
        ja .no
        mov dl, al
        shr dl, 3                       ; DL = a mask row's bytes
        mov al, dl
        mul ah                          ; AX = the mask's bytes
        mov dx, ax
        shl ax, 2                       ; the pixels': four times as many
        add ax, dx
        add ax, ICON_HEADER
        cmp ax, cx
        ja .no
        popa
        clc
        ret
.no:    popa
        stc
        ret

; icon_named: a named icon's picture: from its slot when it has been read, else read from /usr/share/icons into the
; next slot (a name of other characters than letters, digits, "-" and "_" is refused).
;   in:  SI = the name (zero-terminated within CX bytes)
;   out: CF clear and SI = the picture; or CF set (no such icon, or not one the server draws)
icon_named:
        push ax
        push bx
        push cx
        push dx
        push di
        xor bx, bx                      ; BX = each slot
.slot:  mov di, bx
        shl di, 4                       ; (ICON_NAME_MAX bytes a name)
        add di, icon_names
        cmp byte [di], 0
        je .other
        push si
        call str_equal_nocase
        pop si
        jnc .found
.other: inc bx
        cmp bx, ICON_SLOTS
        jb .slot
        mov di, icon_path               ; not kept: its path,
        push si
        mov si, icon_dir
        mov cx, 20
        call str_copy
        add di, cx
        pop si
        mov dx, si                      ; DX = the name
        mov cx, ICON_NAME_MAX - 1
.name:  lodsb
        test al, al
        jz .named
        call icon_name_char
        jc .fail
        stosb
        loop .name
        jmp .fail                       ; (too long)
.named: mov si, icon_suffix
        mov cx, 4
        call str_copy
        mov bl, [icon_next]
        xor bh, bh
        push dx
        mov ax, ICON_BYTES
        mul bx
        pop dx
        add ax, icon_data
        mov di, ax                      ; DI = the slot's picture
        push di
        mov di, bx
        shl di, 4
        mov byte [icon_names + di], 0   ; (the slot's old icon is gone, whatever happens)
        pop di
        push bx
        mov bx, icon_path
        mov cx, O_RDONLY
        call open
        pop bx
        jc .fail
        push bx
        mov bx, ax
        mov cx, di
        mov dx, ICON_BYTES
        call read                       ; AX = the bytes
        pushf
        push ax
        call close
        pop ax
        popf
        pop bx
        jc .fail
        mov si, di
        mov cx, ax
        call icon_check
        jc .fail
        mov di, bx
        shl di, 4
        add di, icon_names
        push si
        mov si, dx
        mov cx, ICON_NAME_MAX - 1
        call str_copy                   ; the slot is this icon's
        pop si
        inc bl
        cmp bl, ICON_SLOTS
        jb .next
        xor bl, bl
.next:  mov [icon_next], bl
        clc
        jmp .done
.found: mov ax, ICON_BYTES
        mul bx                          ; (DX is pushed)
        add ax, icon_data
        mov si, ax
        clc
        jmp .done
.fail:  stc
.done:  pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; icon_name_char: may a character be in an icon's name?
;   in:  AL = the character
;   out: CF clear when it may; CF set when not
icon_name_char:
        cmp al, '-'
        je .yes
        cmp al, '_'
        je .yes
        cmp al, '0'
        jb .no
        cmp al, '9'
        jbe .yes
        or al, 0x20
        cmp al, 'a'
        jb .no
        cmp al, 'z'
        ja .no
.yes:   clc
        ret
.no:    stc
        ret

; icon_draw: draw a PIC1 picture with its mask at icon_x (rounded down to a multiple of 8), icon_y: the bytes of 8
; pixels wholly inside the clip rectangle and in sight (under the floating windows above: occ_point) are drawn.
;   in:  SI = the picture (checked)
;   out: nothing
icon_draw:
        pusha
        push es
        and word [icon_x], ~(GFX_GLYPH_WIDTH - 1) & 0xFFFF
        mov ax, [icon_x]
        mov [icon_box + rect_t.x], ax
        mov ax, [icon_y]
        mov [icon_box + rect_t.y], ax
        mov al, [si + 4]
        xor ah, ah
        mov [icon_box + rect_t.w], ax
        shr ax, 3
        mov [icon_row_bytes], ax
        mov al, [si + 5]
        mov [icon_box + rect_t.h], ax
        mul byte [icon_row_bytes]       ; AX = the mask's bytes
        mov cx, ax
        shl ax, 2
        add ax, si
        add ax, ICON_HEADER
        mov [icon_mask], ax
        push si
        mov si, icon_box
        call draw_clipped               ; draw_x0 ... draw_y1: what may be drawn
        pop si
        jc .out
        cmp byte [occ_count], 0
        je .guard
        push cx
        mov ax, [draw_x0]
        mov bx, [draw_y0]
        mov cx, [draw_x1]
        mov dx, [draw_y1]
        call occ_note
        pop cx
.guard: mov ax, [icon_y]
        mov dx, GFX_LINE_BYTES
        mul dx
        mov di, [icon_x]
        shr di, 3
        add di, ax                      ; DI = the picture's first byte on the screen
        mov cx, [icon_row_bytes]
        mov dx, [icon_box + rect_t.h]
        call cur_guard_box              ; (the pointer's arrow off it first)
        mov ah, GC_MODE_WRITE0
        call gfx_set_mode
        xor ah, ah
        call gfx_set_enable
        mov es, [vga_planes]
        add si, ICON_HEADER             ; SI = the pixels
        mov bp, [icon_mask]             ; BP = the mask
        mov bx, [icon_y]                ; BX = the row's scan line
.row:   cmp bx, [draw_y0]
        jl .skip_row
        cmp bx, [draw_y1]
        jge .skip_row
        push di
        push si
        push bp
        mov ax, [icon_x]                ; AX = the byte's first pixel
        mov cx, [icon_row_bytes]
.byte:  push ax
        push cx
        cmp ax, [draw_x0]
        jl .skip
        add ax, GFX_GLYPH_WIDTH
        cmp ax, [draw_x1]
        jg .skip
        sub ax, GFX_GLYPH_WIDTH
        cmp byte [occ_count], 0
        je .draw
        mov dx, bx
        call occ_point
        jc .skip
.draw:  mov ah, [ds:bp]                 ; AH = the mask's byte
        test ah, ah
        jz .skip
        call icon_byte
.skip:  pop cx
        pop ax
        add ax, GFX_GLYPH_WIDTH
        add si, 4                       ; (8 pixels: 4 bytes)
        inc bp
        inc di
        loop .byte
        pop bp
        pop si
        pop di
.skip_row:
        mov ax, [icon_row_bytes]
        add bp, ax
        shl ax, 2
        add si, ax
        add di, GFX_LINE_BYTES
        inc bx
        mov ax, [icon_box + rect_t.y]
        add ax, [icon_box + rect_t.h]
        cmp bx, ax
        jl .row
        mov dx, VGA_GC_INDEX            ; the registers as they rest: every pixel, every plane
        mov ax, (0xFF << 8) | GC_BIT_MASK
        out dx, ax
        mov dx, VGA_SEQ_INDEX
        mov ax, (ALL_PLANES << 8) | SEQ_MAP_MASK
        out dx, ax
.out:   pop es
        popa
        ret

; icon_byte: draw 8 pixels of an icon at a byte of the planes: its four bytes of pixels (two a byte, the left in the
; high half) turned into one byte a plane, and written through the bit mask of its mask.
;   in:  SI = the pixels, AH = the mask's byte, ES:DI = the byte on the screen; write mode 0, no set/reset
;   out: nothing
icon_byte:
        pusha
        mov dx, VGA_GC_INDEX
        mov al, GC_BIT_MASK
        out dx, ax                      ; only the mask's pixels change
        xor bx, bx                      ; BL, BH, CL, CH = planes 0, 1, 2, 3
        xor cx, cx
        mov dx, 4
.two:   lodsb
        push ax
        shr al, 4
        call .pixel                     ; the left pixel,
        pop ax
        and al, 0x0F
        call .pixel                     ; then the right
        dec dx
        jnz .two
        mov al, [es:di]                 ; the latches: what is there now
        mov dx, VGA_SEQ_INDEX
        mov ax, 0x0100 | SEQ_MAP_MASK
        out dx, ax
        mov [es:di], bl
        mov ah, 0x02
        out dx, ax
        mov [es:di], bh
        mov ah, 0x04
        out dx, ax
        mov [es:di], cl
        mov ah, 0x08
        out dx, ax
        mov [es:di], ch
        popa
        ret
.pixel:                                 ; AL = a pixel's colour: its four bits shifted into the planes' bytes
        shr al, 1
        rcl bl, 1
        shr al, 1
        rcl bh, 1
        shr al, 1
        rcl cl, 1
        shr al, 1
        rcl ch, 1
        ret
