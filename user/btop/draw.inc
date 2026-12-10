; user/btop/draw.inc: /bin/btop's drawing: the layout, the boxes with rounded corners, the CPU graph and the meters.
;
; Job: everything /bin/btop (user/bin/btop.asm) draws but the process list (user/btop/rows.inc). btop_layout sizes
; the three boxes from the window's inside, so btop fills a tile of any size: the cpu box a quarter of the height
; (40 to 200 pixels), the mem box (three meters) only when the window is tall enough, the proc box the rest, each
; box the window's width. A box's border is a line with its title drawn over it (text 16 pixels tall, centred on
; the line), so boxes are BOX_GAP apart and their insides start BOX_PAD below the line.
;
; A ROUNDED CORNER with lines only: the sides stop 4 pixels short of the corner, and two short lines close the gap,
; one pixel in from each side (box_lines: the 12 lines of a box, each end given from the near or the far edge).
; libgfx has no arcs smaller than an ellipse; at this size four pixels round off the corner as btop's
; box-drawing characters do.
;
; THE GRAPH keeps, for each bar, the height drawn last (shown_h): a new sample draws only the bars whose height
; changed, and only the difference: a bar that grows gets the new part in the colours of the zones it reaches
; (green to a third of the height, yellow to two thirds, red above: btop's gradient), one that shrinks has the part
; above its new top filled with the background. On an expose the whole window is drawn and shown_h set to 0.

BOX_TOP             equ 8               ; the cpu box's top border: its title's text starts at the window's top
BOX_GAP             equ 18              ; from one box's bottom border to the next one's top
BOX_PAD             equ 9               ; from a border to the inside (below or above the border's text)
BOX_FAR             equ 0x80            ; box_lines: an end given from the far edge (right, bottom)
BOX_OFFSET          equ 0x7F
BOX_LINES           equ 12
TITLE_X             equ 16              ; a title's place in its border
TITLE_END           equ TITLE_X + 6 * 8 ; past the longest title, " proc "
TEXT_X              equ 8               ; the inside's text
TEXT_HEIGHT         equ 16
CHAR_SHIFT          equ 3
CPU_MIN             equ 40
CPU_MAX             equ 200             ; (the graph stays under 256 pixels: shown_h is bytes)
MEM_H               equ BOX_PAD * 2 + 3 * TEXT_HEIGHT
MEM_NEEDED          equ 260             ; a window less tall has no mem box
PROC_MIN            equ BOX_PAD * 2 + TEXT_HEIGHT * 2
GRAPH_X             equ 6
COL_STEP            equ 3               ; a bar every 3 pixels, 2 wide
COL_W               equ 2
CLOCK_LEN           equ 10              ; " hh:mm:ss "
LABEL_CHARS         equ 5               ; "Used "
VALUE_CHARS         equ 6               ; " 448K"
METER_DY            equ 4               ; a meter in its line of text
METER_H             equ 8
MEM_ROWS            equ 3
SECONDS_HOUR        equ 3600
SIXTY               equ 60
HOURS_DAY           equ 24
COLOUR_GREEN        equ 10              ; btop's gradient: lime, yellow, rose (lib/palette.inc)
COLOUR_YELLOW       equ 11
COLOUR_RED          equ 9
COLOUR_EMPTY        equ 8               ; a meter's empty part
COLOUR_LIBS         equ 13
COLOUR_CPU_BOX      equ 2               ; the boxes' borders, as btop's default theme has them
COLOUR_MEM_BOX      equ 3               ; (green, amber, red)
COLOUR_PROC_BOX     equ 1
USED_YELLOW         equ 50              ; the used meter turns yellow from this %, red from the next
USED_RED            equ 80

        section .rodata
title_cpu           db " cpu ", 0
title_mem           db " mem ", 0
title_proc          db " proc ", 0
text_total          db "K total ", 0
text_cpu            db " CPU ", 0
text_up             db " up ", 0
mem_labels          db "Used ", 0, "Free ", 0, "Libs ", 0
mem_colours         db 0, COLOUR_GREEN, COLOUR_LIBS ; (the used meter's colour depends on its share)
%define N(v) (v)
%define F(v) (BOX_FAR + (v))
; The lines of a box with rounded corners: x0, y0, x1, y1, each from the near edge (x, y) or the far one.
box_lines           db N(4), N(0), F(4), N(0),  N(4), F(0), F(4), F(0)         ; top, bottom
                    db N(0), N(4), N(0), F(4),  F(0), N(4), F(0), F(4)         ; left, right
                    db N(1), N(2), N(1), N(3),  N(2), N(1), N(3), N(1)         ; the corners: top left,
                    db F(1), N(2), F(1), N(3),  F(3), N(1), F(2), N(1)         ;   top right,
                    db N(1), F(3), N(1), F(2),  N(2), F(1), N(3), F(1)         ;   bottom left,
                    db F(1), F(3), F(1), F(2),  F(3), F(1), F(2), F(1)         ;   bottom right

        section .bss
        alignb 2
cols                resw 1              ; characters across a box's inside
cpu_bottom          resw 1              ; the borders' lines
mem_top             resw 1
mem_bottom          resw 1
proc_top            resw 1
proc_bottom         resw 1
show_mem            resw 1              ; 1 when there is room for the box
show_proc           resw 1
proc_rows           resw 1              ; the processes' rows the box holds (below its header)
graph_y             resw 1
graph_h             resw 1
graph_cols          resw 1
zone1               resw 1              ; the graph's colours change at these heights
zone2               resw 1
clock_x             resw 1              ; where the time goes in the top border (0: no room)
meter_x             resw 1
meter_w             resw 1              ; (0: no room for a meter)
value_x             resw 1
mem_total           resw 1              ; KB
mem_shown           resw MEM_ROWS       ; the meters' values drawn last (FFFFh: none)
box_colour          resb 1
        alignb 2
box_edges           resw 4              ; the box being drawn: x, y, then the far x and y
col_x               resw 1              ; the bar being drawn: its x, and the part from height lo to hi
col_lo              resw 1
col_hi              resw 1
shown_h             resb BTOP_HIST      ; each bar's height drawn last

        section .text

; btop_layout: the boxes' places and sizes for the window's inside (the file's header).
;   in:  window's w and h
;   out: the layout's variables; AX, BX, CX, DX changed
btop_layout:
        mov ax, [window + win_t.w]
        sub ax, TEXT_X * 2
        jns .cols
        xor ax, ax
.cols:  mov cl, CHAR_SHIFT
        shr ax, cl
        cmp ax, ROW_CHARS
        jbe .cols_ok
        mov ax, ROW_CHARS
.cols_ok:
        mov [cols], ax
        mov ax, [window + win_t.h]      ; the cpu box: a quarter of the height
        shr ax, 1
        shr ax, 1
        cmp ax, CPU_MIN
        jge .cpu_max
        mov ax, CPU_MIN
.cpu_max:
        cmp ax, CPU_MAX
        jle .cpu
        mov ax, CPU_MAX
.cpu:   add ax, BOX_TOP
        mov [cpu_bottom], ax
        mov word [graph_y], BOX_TOP + BOX_PAD
        sub ax, BOX_TOP + BOX_PAD * 2 - 1
        mov [graph_h], ax
        xor dx, dx
        mov bx, 3
        div bx
        mov [zone1], ax
        shl ax, 1
        mov [zone2], ax
        mov ax, [window + win_t.w]
        sub ax, GRAPH_X * 2
        jns .bars
        xor ax, ax
.bars:  xor dx, dx
        mov bx, COL_STEP
        div bx
        cmp ax, BTOP_HIST
        jbe .bars_ok
        mov ax, BTOP_HIST
.bars_ok:
        mov [graph_cols], ax
        mov ax, [cpu_bottom]            ; the mem box, when the window is tall enough
        add ax, BOX_GAP
        mov word [show_mem], 0
        cmp word [window + win_t.h], MEM_NEEDED
        jl .proc
        mov word [show_mem], 1
        mov [mem_top], ax
        add ax, MEM_H
        mov [mem_bottom], ax
        add ax, BOX_GAP
.proc:  mov [proc_top], ax              ; the proc box: the rest
        mov bx, [window + win_t.h]
        sub bx, BOX_PAD
        mov [proc_bottom], bx
        sub bx, ax
        mov word [show_proc], 0
        mov word [proc_rows], 0
        cmp bx, PROC_MIN
        jl .clock
        mov word [show_proc], 1
        mov ax, bx                      ; rows: the inside, less the header
        sub ax, BOX_PAD * 2 - 1 + TEXT_HEIGHT
        mov cl, 4
        shr ax, cl
        cmp ax, ROWS_MAX
        jbe .rows
        mov ax, ROWS_MAX
.rows:  mov [proc_rows], ax
.clock: mov ax, [window + win_t.w]      ; the time: centred in the top border, when it clears the title
        sub ax, CLOCK_LEN * 8
        sar ax, 1
        and ax, ~7
        cmp ax, TITLE_END
        jge .clock_ok
        xor ax, ax
.clock_ok:
        mov [clock_x], ax
        mov ax, [cols]                  ; a meter: between its label and its value
        sub ax, VALUE_CHARS
        jns .value
        xor ax, ax
.value: mov cl, CHAR_SHIFT
        shl ax, cl
        add ax, TEXT_X
        mov [value_x], ax
        mov word [meter_x], TEXT_X + LABEL_CHARS * 8
        sub ax, TEXT_X + LABEL_CHARS * 8 + 8
        cmp ax, 8
        jge .meter
        xor ax, ax
.meter: mov [meter_w], ax
        ret

; btop_paint: draw the whole window (an expose): the background, the boxes and their fixed texts, then everything
; that changes, as if nothing had been drawn yet.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI, BP changed
btop_paint:
        call btop_layout
        mov bx, batch
        mov al, WIN_COLOUR_BACKGROUND
        xor cx, cx
        xor dx, dx
        mov si, [window + win_t.w]
        mov di, [window + win_t.h]
        call gfx_fill
        mov al, COLOUR_CPU_BOX
        mov dx, BOX_TOP
        mov bp, [cpu_bottom]
        mov si, title_cpu
        call btop_box
        cmp word [show_mem], 0
        je .proc
        mov al, COLOUR_MEM_BOX
        mov dx, [mem_top]
        mov bp, [mem_bottom]
        mov si, title_mem
        call btop_box
        mov ax, [sinfo + sysinfo_t.totalram]    ; the total, right in the border: " 639K total "
        add ax, [sinfo + sysinfo_t.totalhigh]
        mov [mem_total], ax
        mov di, line
        mov byte [di], ' '
        inc di
        xor cx, cx
        call btop_udec
        mov si, text_total
        call btop_append
        mov dx, [mem_top]
        call btop_border_right
.proc:  cmp word [show_proc], 0
        je .changing
        mov al, COLOUR_PROC_BOX
        mov dx, [proc_top]
        mov bp, [proc_bottom]
        mov si, title_proc
        call btop_box
        call btop_proc_frame
.changing:
        mov di, shown_h                 ; nothing that changes is drawn yet
        mov cx, BTOP_HIST
        xor al, al
        rep stosb
        mov di, mem_shown
        mov cx, MEM_ROWS
        mov ax, 0xFFFF
        rep stosw
        call btop_rows_forget
; btop_draw: draw what changed since the last drawing: the graph, the CPU's use, the time and the uptime, the
; meters, the process list; and send it all.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI, BP changed
btop_draw:
        call btop_graph
        call btop_cpu_text
        call btop_times
        cmp word [show_mem], 0
        je .proc
        call btop_mem
.proc:  cmp word [show_proc], 0
        je .send
        call btop_rows
.send:  mov bx, batch
        jmp gfx_flush

; btop_box: a box the window's width with rounded corners, and its title in its top border.
;   in:  AL = the colour, DX = the top border's y, BP = the bottom border's y, SI = the title
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_box:
        mov [box_colour], al
        mov word [box_edges], 0
        mov [box_edges + 2], dx
        mov ax, [window + win_t.w]
        dec ax
        mov [box_edges + 4], ax
        mov [box_edges + 6], bp
        push si
        mov si, box_lines
        mov bx, batch
.line:  lodsb
        xor di, di
        call btop_box_end               ; AX = x0
        mov cx, ax
        lodsb
        mov di, 2
        call btop_box_end
        mov dx, ax                      ; y0
        lodsb
        xor di, di
        call btop_box_end
        push ax                         ; x1
        lodsb
        mov di, 2
        call btop_box_end
        mov di, ax                      ; y1
        pop ax
        push si
        mov si, ax
        mov al, [box_colour]
        call gfx_line
        pop si
        cmp si, box_lines + BOX_LINES * 4
        jb .line
        pop si                          ; the title, over the top border
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        mov cx, TITLE_X
        mov dx, [box_edges + 2]
        sub dx, TEXT_HEIGHT / 2
        jmp gfx_text

; btop_box_end: one end's coordinate from box_lines.
;   in:  AL = its byte (BOX_FAR and an offset), DI = 0 for an x, 2 for a y
;   out: AX = the coordinate
btop_box_end:
        test al, BOX_FAR
        jnz .far
        cbw
        add ax, [box_edges + di]
        ret
.far:   and ax, BOX_OFFSET
        neg ax
        add ax, [box_edges + 4 + di]
        ret

; btop_border_right: text at the right end of a top border, past its title (the mem box's total, the count).
;   in:  line = the text, DI = its end, DX = the border's y
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_border_right:
        mov ax, TITLE_END
; btop_border_clear: text at the right end of a top border, when it starts at or past a given x (the uptime: past
; the time).
;   in:  line = the text, DI = its end, DX = the border's y, AX = the x it must clear
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_border_clear:
        mov byte [di], 0
        sub di, line                    ; DI = its characters
        mov cl, CHAR_SHIFT
        shl di, cl
        mov cx, [window + win_t.w]
        sub cx, TEXT_X
        sub cx, di
        and cx, ~7
        cmp cx, ax
        jl .done
        mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        sub dx, TEXT_HEIGHT / 2
        mov si, line
        call gfx_text
.done:  ret

; btop_graph: the CPU's history as bars, the newest on the right; only the bars whose height changed are drawn.
;   in:  hist, shown_h
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_graph:
        mov cx, [graph_cols]
        jcxz .done
        mov si, hist + BTOP_HIST
        sub si, cx                      ; SI = the sample of the leftmost bar
        xor di, di                      ; DI = the bar
.bar:   mov al, [si]
        xor ah, ah
        mul word [graph_h]
        mov bx, PERCENT
        div bx                          ; AX = its height
        call btop_bar
        inc si
        inc di
        loop .bar
.done:  ret

; btop_bar: draw one bar at a new height: only the part that changed (the file's header).
;   in:  DI = the bar, AX = its height
;   out: nothing; AX, BX, DX changed
btop_bar:
        mov bl, [shown_h + di]
        xor bh, bh                      ; BX = the height drawn
        cmp ax, bx
        je .done
        mov [shown_h + di], al
        mov dx, di                      ; its x: GRAPH_X + bar * 3
        shl dx, 1
        add dx, di
        add dx, GRAPH_X
        mov [col_x], dx
        cmp ax, bx
        ja .grow
        mov [col_lo], ax                ; shrinking: the background from the new top to the old
        mov [col_hi], bx
        mov al, WIN_COLOUR_BACKGROUND
        jmp btop_bar_part
.done:  ret
.grow:  mov [col_lo], bx                ; growing: the new part, zone by zone
        mov [col_hi], ax
        xor dx, dx
        mov bx, [zone1]
        mov al, COLOUR_GREEN
        call btop_bar_zone
        mov dx, bx
        mov bx, [zone2]
        mov al, COLOUR_YELLOW
        call btop_bar_zone
        mov dx, bx
        mov bx, [graph_h]
        mov al, COLOUR_RED
; btop_bar_zone: the part of the bar between col_lo and col_hi that lies in a zone of the graph, in its colour.
;   in:  AL = the zone's colour, DX = its foot, BX = its top (heights)
;   out: nothing
btop_bar_zone:
        push ax
        push dx
        push bx
        cmp dx, [col_lo]
        jge .foot
        mov dx, [col_lo]
.foot:  cmp bx, [col_hi]
        jle .top
        mov bx, [col_hi]
.top:   cmp bx, dx
        jle .none
        push word [col_lo]
        push word [col_hi]
        mov [col_lo], dx
        mov [col_hi], bx
        call btop_bar_part
        pop word [col_hi]
        pop word [col_lo]
.none:  pop bx
        pop dx
        pop ax
        ret

; btop_bar_part: fill the bar from height col_lo to col_hi (bottom up) in a colour.
;   in:  AL = the colour, col_x, col_lo, col_hi
;   out: nothing
btop_bar_part:
        push bx
        push cx
        push dx
        push si
        push di
        mov cx, [col_x]
        mov dx, [graph_y]
        add dx, [graph_h]
        sub dx, [col_hi]                ; y = the graph's foot less the top's height
        mov si, COL_W
        mov di, [col_hi]
        sub di, [col_lo]
        mov bx, batch
        call gfx_fill
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; btop_cpu_text: the CPU's use in the cpu box's bottom border: " CPU  37% ".
;   in:  cpu_pct
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_cpu_text:
        mov di, line
        mov si, text_cpu
        call btop_append
        mov ax, [cpu_pct]
        mov cx, 3
        call btop_udec
        mov ax, '% '
        stosw
        mov byte [di], 0
        mov dx, [cpu_bottom]
        mov cx, TITLE_X
        jmp btop_border_text

; btop_times: the time of day (UTC) centred in the top border, " 10:15:42 ", and the uptime at its right end,
; " up 0:01:23 ".
;   in:  now, sinfo
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_times:
        cmp word [clock_x], 0
        je .uptime
        mov ax, [now]
        mov dx, [now + 2]
        mov bx, SIXTY
        call math_div32                 ; CX = the second, DX:AX = minutes
        push cx
        call math_div32                 ; CX = the minute, DX:AX = hours
        push cx
        mov bx, HOURS_DAY
        call math_div32                 ; CX = the hour
        mov di, line
        mov byte [di], ' '
        inc di
        mov ax, cx
        call btop_two
        pop ax
        call btop_colon_two
        pop ax
        call btop_colon_two
        mov ax, ' '
        stosw                           ; (a space and the zero)
        mov cx, [clock_x]
        mov dx, BOX_TOP
        call btop_border_text
.uptime:
        mov ax, [sinfo + sysinfo_t.uptime]
        mov dx, [sinfo + sysinfo_t.uptime + 2]
        mov bx, SECONDS_HOUR
        call math_div32                 ; AX = the hours, CX = the seconds in the hour
        mov di, line
        mov si, text_up
        call btop_append
        push cx
        xor cx, cx
        call btop_udec
        pop ax
        mov bl, SIXTY
        div bl                          ; AL = the minutes, AH = the seconds
        push ax
        xor ah, ah
        call btop_colon_two
        pop ax
        mov al, ah
        xor ah, ah
        call btop_colon_two
        mov byte [di], ' '
        inc di
        mov ax, [clock_x]               ; it must clear the time (or the title)
        test ax, ax
        jz .title
        add ax, CLOCK_LEN * 8
        jmp .place
.title: mov ax, TITLE_END
.place: mov dx, BOX_TOP
        jmp btop_border_clear

; btop_border_text: text over a border line (centred on it), in the text's colour on the background.
;   in:  line = the text, CX = its x, DX = the border's y
;   out: nothing; AX, BX, DX, SI changed
btop_border_text:
        mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        sub dx, TEXT_HEIGHT / 2
        mov si, line
        jmp gfx_text

; btop_mem: the three meters, used, free and the shared libraries' memory, those whose value changed.
;   in:  sinfo, mem_total
;   out: nothing; AX, BX, CX, DX, SI, DI changed
btop_mem:
        mov ax, [sinfo + sysinfo_t.freeram]
        add ax, [sinfo + sysinfo_t.freehigh]
        push ax
        neg ax
        add ax, [mem_total]             ; used = total - free
        xor bx, bx
        call btop_meter
        pop ax
        inc bx
        call btop_meter
        mov ax, [sinfo + sysinfo_t.sharedram]   ; the shared libraries' blocks (docs/LIBRARIES.md)
        inc bx
; btop_meter: a meter's line when its value changed: "Used ", the bar (its share of the total), the value in KB.
;   in:  AX = the value (KB), BX = the meter (0 used, 1 free, 2 the libraries)
;   out: nothing; AX, CX, DX, SI, DI changed
btop_meter:
        mov di, bx
        shl di, 1
        cmp [mem_shown + di], ax
        je .done
        mov [mem_shown + di], ax
        push bx
        push ax
        mov dx, bx                      ; DX = the line's y
        mov cl, 4
        shl dx, cl
        add dx, [mem_top]
        add dx, BOX_PAD
        mov si, bx                      ; the label
        shl si, 1
        add si, bx
        shl si, 1
        add si, mem_labels
        mov bx, batch
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        mov cx, TEXT_X
        call gfx_text
        pop ax                          ; the value: " 448K"
        push ax
        mov di, line
        mov cx, VALUE_CHARS - 1
        call btop_udec
        mov ax, 'K'
        stosw
        mov si, line
        mov cx, [value_x]
        mov al, WIN_COLOUR_TEXT
        mov ah, WIN_COLOUR_BACKGROUND
        call gfx_text
        pop ax
        pop bx
        mov cx, [meter_w]
        jcxz .done
        push bx
        call btop_meter_colour          ; BL = the colour
        push dx
        mov si, [meter_w]               ; the filled part: value * width / total
        mul si
        mov cx, [mem_total]
        jcxz .bar
        div cx
.bar:   pop dx
        cmp ax, si
        jbe .fill
        mov ax, si
.fill:  mov si, ax
        add dx, METER_DY
        mov cx, [meter_x]
        mov di, METER_H
        mov al, bl
        mov bx, batch
        test si, si
        jz .empty
        call gfx_fill
.empty: add cx, si                      ; the rest, empty
        neg si
        add si, [meter_w]
        jz .filled
        mov al, COLOUR_EMPTY
        call gfx_fill
.filled:
        pop bx
.done:  ret

; btop_meter_colour: a meter's colour: the used one's by its share (green, yellow from USED_YELLOW %, red from
; USED_RED %), the others' their own.
;   in:  AX = the value, BX = the meter
;   out: BL = the colour
btop_meter_colour:
        mov bl, [mem_colours + bx]
        test bl, bl
        jnz .done
        push ax
        push cx
        push dx
        mov cx, PERCENT
        mul cx
        mov cx, [mem_total]
        mov bl, COLOUR_GREEN
        jcxz .pop
        div cx
        cmp ax, USED_YELLOW
        jb .pop
        mov bl, COLOUR_YELLOW
        cmp ax, USED_RED
        jb .pop
        mov bl, COLOUR_RED
.pop:   pop dx
        pop cx
        pop ax
.done:  ret
