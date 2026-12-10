; user/bin/mandel.asm: /apps/bin/mandel, the Mandelbrot set in a graphical window, drawn with integers, or on the FPU.
;
; Job: draw the MANDELBROT SET in a window of its own (docs/WINDOWS.md), as the fractal programs of the late 1980s
; did: a coarse picture at once, made finer pass by pass. For each point c of the plane (a pixel), the program
; repeats z = z * z + c from z = 0 and counts the steps until z leaves the circle of radius 2 (it then flies off for
; ever); the points whose z never leaves, within the step limit, are the set, drawn black. The others are coloured by
; their ESCAPE COUNT, in bands of the 16-colour palette (mandel_bands), so the bands outline the set.
;
; FIXED POINT. The 286 multiplies only integers: 16 bits by 16 bits into 32 (IMUL: DX:AX), and a floating-point
; unit is a second chip (a 287) that a machine may not have, and that is slower at this than IMUL where it is
; there. So a real number is held as a 16-bit integer
; counting 1/8192ths, a FIXED-POINT number of format 3.13: 3 bits (with the sign) before the binary point, 13 after.
; 1.0 is 8192 (2000h), -0.75 is -6144, and the range is -4.0 to just under 4.0, enough because a point whose z goes
; past 2 has escaped. The product of two 3.13 numbers is a 32-bit number of format 6.26 in DX:AX; shifting it left by
; 3 bits leaves the 3.13 result in DX (the top word), and left by 4 gives twice the product, which z * z needs:
;     z * z + c = (x * x - y * y + cr) + i (2 * x * y + ci)
; An overflow is never wrong here: x * x is tested against 4.0 before it is shifted (DX at least 1000h), the sum of
; the squares against 4.0 (8000h, unsigned), and an addition that overflows (JO) means a part of z of 4 or more,
; which has escaped too. Such a z is counted as escaping at the next step, where a test with no overflow (the
; FPU's) sees it, so that both ways of computing give a point the same escape count and the same band. The 13 bits limit the zoom: one pixel is at least 1/8192, so a window 600 pixels wide shows
; at least 0.07 of the plane, and without an FPU zooming stops there.
;
; THE FPU. With a floating-point unit (the kernel says: sysinfo) a zoom past that limit is drawn with real numbers
; on the FPU instead (user/mandel/fpu.inc), down to x2^40; f draws on the FPU at every zoom. The view's centre is
; then kept as real numbers, and each drawing chooses its arithmetic (mandel_fpu_view): mandel_row and mandel_point
; hand over to their FPU halves when use_fpu is set. The status text names the one in use: "fixed" or "FPU".
;
; PROGRESSIVE DRAWING. A pass computes the points on a grid of blocks, 8 x 8 pixels first, then 4, 2 and 1, and fills
; each block with its point's colour, so a rough picture comes at once and sharpens. A pass after the first skips the
; points the passes before it computed: their colours are kept in a grid of nibbles (one point in four, 38 KB at
; most), read back for the rows that hold them. Along a row, blocks of one colour are sent as one rectangle (a RUN),
; so a large black or blue area costs one request; requests are batched by libgfx.
; The 286 at 8-10 MHz does about 70 000 steps of z a second, so a picture takes from seconds to a minute, and the
; program must answer its keys meanwhile: it draws in SLICES of work (points until MANDEL_SLICE steps have been
; done, or the FPU's measured budget: user/mandel/pace.inc) and between two slices looks whether an event waits,
; without sleeping: the slices follow each other, so the drawing takes all the CPU the machine gives. A key that
; changes the view starts the drawing again; an expose (a resize, a workspace shown again) does too.
;
; Keys: the arrows move the view by a quarter of the window, + (or = or z) zooms in by 2, - (or x) out, i gives 32
; more steps (to 1024), f chooses the FPU for every zoom (and back), r resets the view, q or Esc ends it, as WIN_EV_CLOSE (Alt+Q) and SIGTERM do. When the drawing
; is finished, the zoom, the steps and the arithmetic are written at the bottom left ("Zoom x2  Iter 64  fixed").
; "mandel SECONDS" ends the program that many seconds after the drawing is finished (for a tour of the programs).

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC puts, put_newline, complain, str_parse_uint, sysinfo, poll, $times
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill, gfx_text
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_close, win_timer, win_next_event

        cpu 286                         ; (IMUL, shifts by more than 1, SAR by 15: the 286's)

FIX_ONE             equ 8192            ; 1.0 in the 3.13 format
MANDEL_CENTRE_X     equ -6144           ; the view at the start: centred on -0.75 + 0i,
MANDEL_SPAN_X       equ 28672           ;   showing at least 3.5 across (-2.5 to 1.0)
MANDEL_SPAN_Y       equ 20480           ;   and 2.5 down
MANDEL_CENTRE_LIMIT equ 2 * FIX_ONE     ; the view's centre stays within 2.0 of 0 (both ways)
MANDEL_SQUARE_LIMIT equ 0x1000          ; a square of 4.0 or more: its 6.26 product's top word is this or more
MANDEL_FOUR         equ 0x8000          ; 4.0 in 3.13, taken as unsigned (the sum of two squares)
MANDEL_FIRST        equ 8               ; the first pass's blocks: 8 x 8 pixels; then 4, 2, 1
MANDEL_ITER_START   equ 64              ; steps of z at most, at the start
MANDEL_ITER_STEP    equ 32              ; i adds this many
MANDEL_ITER_MAX     equ 1024
MANDEL_SLICE        equ 16000           ; steps of z (and MANDEL_POINT_COST a point) between two looks at the events,
                                        ;   in fixed point (the FPU's count is measured: user/mandel/pace.inc)
MANDEL_POINT_COST   equ 4               ; a point's own cost, counted as steps
MANDEL_WORK_FULL    equ 0xFFFF
MANDEL_SECOND_TICKS equ 100             ; the timer when counting the seconds to the end: one event a second (HZ)
MANDEL_NO_AUTO      equ 0xFFFF          ; auto_secs: no argument, never end by itself
MANDEL_MAX_W        equ 640             ; the largest inside drawn (the screen's)
MANDEL_MAX_H        equ 480
MANDEL_GRID_W       equ MANDEL_MAX_W / 2    ; the grid keeps every other point of every other row
MANDEL_GRID_H       equ MANDEL_MAX_H / 2
MANDEL_GRID_SIZE    equ MANDEL_GRID_W * MANDEL_GRID_H / 2   ; two points a byte
MANDEL_NONE         equ 0xFF            ; run_colour: no run yet
MANDEL_BANDS        equ 16              ; colours in mandel_bands (a power of two)
MANDEL_STATUS_SIZE  equ 32
COLOUR_SET          equ 0               ; the set: black
COLOUR_STATUS       equ 15              ; the status text: white on black
COLOUR_STATUS_BG    equ 0
KEY_ESC             equ 27
KEY_UP              equ 0x48            ; key codes (kernel/drivers/kbd.inc: the set-1 make codes)
KEY_LEFT            equ 0x4B
KEY_RIGHT           equ 0x4D
KEY_DOWN            equ 0x50

        section .rodata
mandel_title        db "Mandelbrot", 0
mandel_class        db "mandel", 0
mandel_device       db "/dev/win", 0
mandel_name         db "mandel", 0
msg_usage           db "usage: mandel [SECONDS]  (end SECONDS after the drawing is finished)", 0
msg_zoom            db "Zoom x", 0
msg_iter            db "  Iter ", 0
msg_power           db "2^", 0
msg_fixed           db "  fixed", 0
msg_fpu             db "  FPU", 0
; The colour of an escape count n: mandel_bands[n mod 16]. The points that escape at once (n 1, far outside) are
; indigo; the counts then climb through violet, teal, cyan, green, lime, yellow, amber, rose, red, magenta and pink to
; the text's greys, round again (the palette's numbers: lib/palette.inc).
mandel_bands        db 4, 4, 12, 6, 14, 2, 10, 11, 3, 9, 1, 5, 13, 15, 7, 8

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
centre_x            resw 1              ; the view: its centre (3.13),
centre_y            resw 1
iters               resw 1              ;   the steps of z at most,
level               resw 1              ;   the zoom: the base step halved this many times
base_step           resw 1              ; the plane between two pixels at zoom 1 (3.13), for this size
step                resw 1              ; ... at this zoom (at least 1)
draw_w              resw 1              ; the inside's size drawn (at most MANDEL_MAX_W x MANDEL_MAX_H)
draw_h              resw 1
half_w              resw 1              ; the centre's pixel
half_h              resw 1
grid_w              resw 1              ; the grid's points a row: (draw_w + 1) / 2
pass                resw 1              ; the pass: its block size (8, 4, 2, 1); 0: the drawing is finished
row                 resw 1              ; the row the pass is at (a pixel's y),
col                 resw 1              ;   and the next point of it to work out (a pixel's x), once it is begun
ci                  resw 1              ; that row's imaginary part (3.13)
work                resw 1              ; steps done in this slice
run_x               resw 1              ; the run of blocks of one colour not yet sent: where it starts,
run_colour          resb 1              ;   its colour (MANDEL_NONE: none)
row_out             resb 1              ; 1: the row is outside -4 to 4 (every point escapes)
row_known           resb 1              ; 1: every other point of the row is in the grid already
row_begun           resb 1              ; 1: a slice ended inside the row: the next goes on from col
auto_secs           resw 1              ; the argument: seconds to the end (MANDEL_NO_AUTO: none)
auto_left           resw 1              ; jiffies of them still to go, counted in MANDEL_SECOND_TICKS
status_line         resb MANDEL_STATUS_SIZE
grid                resb MANDEL_GRID_SIZE

        section .text

; main: read the argument, open the window and run its event loop until it is closed: while a drawing is under way
; the loop does a slice of it whenever no event waits; else it sleeps until the next event.
;   in:  CX = argc, SI = argv
;   out: AX = 0; 1 when the window cannot be opened; 2 for a bad argument
main:
        mov word [auto_secs], MANDEL_NO_AUTO
        cmp cx, 2
        jb .open
        ja .usage
        mov si, [si + 2]                ; argv[1]: the seconds
        call str_parse_uint             ; AX = the number, SI past it
        jc .usage
        cmp byte [si], 0
        jne .usage
        cmp ax, MANDEL_NO_AUTO
        je .usage
        mov [auto_secs], ax
.open:  call mandel_fpu_detect          ; (user/mandel/fpu.inc)
        call mandel_reset
        mov bx, window
        mov si, mandel_title
        mov di, mandel_class
        call win_open
        jnc .opened
        mov si, mandel_device
        mov di, mandel_name
        call complain
        mov ax, 1
        ret
.opened:
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
.loop:  cmp word [pass], 0
        je .wait                        ; nothing to draw: sleep until the next event
        call mandel_pending             ; (user/mandel/pace.inc) CF set: an event waits
        jc .wait
        call mandel_slice
        jc .quit
        jmp .loop
.wait:  mov bx, window
        call win_next_event             ; AL = what happened
        jc .quit
        cmp al, WIN_EV_EXPOSE
        je .expose
        cmp al, WIN_EV_TIMER
        je .tick
        cmp al, WIN_EV_CLOSE
        je .quit
        cmp al, WIN_EV_KEY
        jne .loop
        call mandel_key
        jc .quit
        jmp .loop
.expose:
        call mandel_start               ; (a resize is followed by an expose: the new size is drawn then)
        jmp .loop
.tick:  call mandel_tick
        jnc .loop
.quit:  mov bx, window
        call win_close
        xor ax, ax
        ret
.usage: mov si, msg_usage
        call puts
        call put_newline
        mov ax, 2
        ret

; mandel_reset: the view at the start: the whole set, MANDEL_ITER_START steps.
;   in:  nothing
;   out: nothing
mandel_reset:
        mov word [centre_x], MANDEL_CENTRE_X
        mov word [centre_y], 0
        mov word [level], 0
        mov word [iters], MANDEL_ITER_START
        jmp mandel_fpu_reset            ; the centre as real numbers, with an FPU

; mandel_start: start the drawing again from its first pass, for the window's size and the view; main's loop then
; does the work, a slice at a time (mandel_slice). No timer event is wanted while drawing.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX changed
mandel_start:
        mov word [pass], 0
        mov byte [row_begun], 0
        mov ax, [window + win_t.w]
        cmp ax, MANDEL_MAX_W
        jbe .w
        mov ax, MANDEL_MAX_W
.w:     mov [draw_w], ax
        mov bx, ax
        shr bx, 1
        mov [half_w], bx
        inc ax
        shr ax, 1
        mov [grid_w], ax
        mov ax, [window + win_t.h]
        cmp ax, MANDEL_MAX_H
        jbe .h
        mov ax, MANDEL_MAX_H
.h:     mov [draw_h], ax
        mov bx, ax
        shr bx, 1
        mov [half_h], bx
        cmp word [draw_w], 0
        je .none
        test ax, ax
        jz .none
        mov ax, MANDEL_SPAN_X           ; the base step: the larger of the spans over the sizes, rounded up,
        call mandel_ceil_div_w
        mov bx, ax
        mov ax, MANDEL_SPAN_Y
        xor dx, dx
        div word [draw_h]
        add dx, 0xFFFF                  ; (CF: a remainder)
        adc ax, 0
        cmp ax, bx
        jbe .base
        mov bx, ax
.base:  mov [base_step], bx
        mov cl, [level]                 ; halved for each zoom
        shr bx, cl
        jnz .step
        inc bx
.step:  mov [step], bx
        call mandel_fpu_view            ; with an FPU: which arithmetic draws this, and its step
        mov word [pass], MANDEL_FIRST
        mov word [row], 0
.none:  xor cx, cx                      ; (no inside: pass is 0, nothing to draw)
        mov bx, window
        call win_timer
        ret

; mandel_ceil_div_w: a number divided by the width drawn, rounded up.
;   in:  AX = the number; draw_w not 0
;   out: AX = the quotient, rounded up; DX changed
mandel_ceil_div_w:
        xor dx, dx
        div word [draw_w]
        add dx, 0xFFFF                  ; CF set when there was a remainder
        adc ax, 0
        ret

; mandel_key: answer a key.
;   in:  CL = its character, CH = its key code
;   out: CF set when the program must end (q, Q, Esc); AX, BX, CX, DX changed
mandel_key:
        cmp cl, 'q'
        je .quit
        cmp cl, 'Q'
        je .quit
        cmp cl, KEY_ESC
        je .quit
        cmp cl, '+'
        je .in
        cmp cl, '='
        je .in
        cmp cl, 'z'
        je .in
        cmp cl, '-'
        je .out
        cmp cl, 'x'
        je .out
        cmp cl, 'i'
        je .iter
        cmp cl, 'r'
        je .reset
        cmp cl, 'f'
        je .fpu
        mov bx, centre_x
        mov ax, [draw_w]
        cmp ch, KEY_RIGHT
        je .pan
        cmp ch, KEY_LEFT
        je .back
        mov bx, centre_y
        mov ax, [draw_h]
        cmp ch, KEY_DOWN
        je .pan
        cmp ch, KEY_UP
        jne .ignore
.back:  neg ax
.pan:   sar ax, 2                       ; a quarter of the window
        call mandel_pan
        jmp .again
.fpu:   cmp byte [has_fpu], 0           ; f: every drawing on the FPU, or only those fixed point cannot do
        je .ignore
        xor byte [force_fpu], 1
        jmp .again
.in:    cmp byte [has_fpu], 0
        je .in_fixed
        cmp word [level], MANDEL_FPU_LEVELS     ; with an FPU: as deep as a double tells pixels apart
        jae .ignore
        inc word [level]
        jmp .again
.in_fixed:
        mov cl, [level]                 ; zoom in, while a pixel is still at least one unit of 3.13
        inc cl
        mov ax, [base_step]
        shr ax, cl
        jz .ignore
        inc word [level]
        jmp .again
.out:   cmp word [level], 0
        je .ignore
        dec word [level]
        jmp .again
.iter:  cmp word [iters], MANDEL_ITER_MAX
        jae .ignore
        add word [iters], MANDEL_ITER_STEP
        jmp .again
.reset: call mandel_reset
.again: call mandel_start
.ignore:
        clc
        ret
.quit:  stc
        ret

; mandel_pan: move the view's centre by some pixels, keeping it within MANDEL_CENTRE_LIMIT of 0.
;   in:  BX = centre_x or centre_y, AX = the pixels (signed)
;   out: nothing; AX, CX, DX changed
mandel_pan:
        cmp byte [has_fpu], 0
        jne mandel_fpu_pan              ; (the centre is kept as real numbers)
        imul word [step]                ; DX:AX = the distance on the plane
        mov cx, dx
        xchg ax, [bx]                   ; AX = the centre; the distance's low word parked in its place
        cwd
        add ax, [bx]
        adc dx, cx                      ; DX:AX = the new centre, 32 bits
        test dx, dx
        js .low
        jnz .high
        cmp ax, MANDEL_CENTRE_LIMIT
        jbe .store
.high:  mov ax, MANDEL_CENTRE_LIMIT
        jmp .store
.low:   cmp dx, 0xFFFF
        jne .lowest
        cmp ax, -MANDEL_CENTRE_LIMIT & 0xFFFF
        jae .store
.lowest:
        mov ax, -MANDEL_CENTRE_LIMIT
.store: mov [bx], ax
        ret

; mandel_tick: the timer's event: the countdown to the program's end, once the drawing is finished (one that was
; on its way when a drawing started again is ignored).
;   in:  CX = the timer's periods gone by
;   out: CF set when the program must end (the argument's seconds are over)
mandel_tick:
        cmp word [pass], 0
        jne .stay
        cmp word [auto_secs], MANDEL_NO_AUTO
        je .stay
        cmp [auto_left], cx
        jbe .end
        sub [auto_left], cx
.stay:  clc
        ret
.end:   stc
        ret

; mandel_finished: the last pass has ended (mandel_slice): the status text, and with an argument the timer that
; counts the seconds to the end.
;   in:  nothing
;   out: CF set when the program must end at once (the argument was 0); AX, BX, CX, DX, SI, DI changed
mandel_finished:
        call mandel_status
        mov ax, [auto_secs]
        cmp ax, MANDEL_NO_AUTO
        je .stay                        ; no argument: no timer events, the program waits for keys
        test ax, ax
        jz .end
        mov [auto_left], ax
        mov cx, MANDEL_SECOND_TICKS     ; a timer event a second, counted down
        mov bx, window
        call win_timer
.stay:  clc
        ret
.end:   stc
        ret

; mandel_row: begin a row of the pass: its imaginary part, whether the grid knows half of its points, no run yet.
;   in:  pass, row
;   out: col = 0 (the first point); AX, BX changed
mandel_row:
        mov byte [row_out], 0
        cmp byte [use_fpu], 0
        je .fixed
        call mandel_fpu_row
        jmp .inside
.fixed: mov ax, [row]
        sub ax, [half_h]
        mov bx, [centre_y]
        call mandel_coord               ; AX = the row's imaginary part
        mov [ci], ax
        jnc .inside
        mov byte [row_out], 1
.inside:
        mov byte [row_known], 0
        mov ax, [pass]
        cmp ax, MANDEL_FIRST
        jae .scan                       ; the first pass knows nothing yet
        shl ax, 1
        dec ax
        test [row], ax
        jnz .scan
        mov byte [row_known], 1         ; a row of the pass before (a multiple of twice the block size)
.scan:  mov byte [run_colour], MANDEL_NONE
        mov word [run_x], 0
        mov word [col], 0
        ret

; mandel_row_points: the points of the row from col on, computed (or read from the grid), the blocks sent as runs,
; until the row ends or the slice's steps are done. A run not yet ended waits in run_x and run_colour.
;   in:  pass, row, col (mandel_row has begun the row); work, slice_limit
;   out: CF clear: the row is finished; CF set: the slice is over first, col = the next point; AX, BX, CX, DX, SI,
;        DI changed
mandel_row_points:
        mov di, [col]                   ; DI = the point's x
.point: cmp byte [row_known], 0
        je .compute
        test di, [pass]
        jnz .compute
        call mandel_grid_get            ; a point of a pass before: AL = its colour
        jmp .have
.compute:
        call mandel_point               ; AL = the colour
        cmp word [pass], 2
        jb .have                        ; (the last pass's points: never read again)
        call mandel_grid_set
.have:  cmp al, [run_colour]
        je .next
        call mandel_run_end             ; another colour: the run so far is sent, a new one starts
        mov [run_colour], al
        mov [run_x], di
.next:  add di, [pass]
        cmp di, [draw_w]
        jae .end
        mov ax, [work]
        cmp ax, [slice_limit]
        jb .point
        mov [col], di                   ; the slice's steps are done: the row goes on from here
        stc
        ret
.end:   call mandel_run_end
        clc
        ret

; mandel_run_end: send the run of blocks of one colour, from run_x to here, one block tall.
;   in:  DI = the x where it ends (excluded)
;   out: nothing
mandel_run_end:
        cmp byte [run_colour], MANDEL_NONE
        je .done
        pusha
        mov al, [run_colour]
        mov cx, [run_x]
        mov si, di
        sub si, cx
        mov dx, [row]
        mov di, [pass]
        mov bx, batch
        call gfx_fill
        popa
.done:  ret

; mandel_coord: a pixel's place on the plane, along one axis: the centre plus the pixels times the step.
;   in:  AX = the pixel's distance from the window's centre (signed), BX = the view's centre on that axis (3.13)
;   out: AX = the coordinate (3.13); CF set when it is outside -4 to 4 (it does not fit: the point escapes)
mandel_coord:
        push bx
        push cx
        push dx
        imul word [step]                ; DX:AX = the distance on the plane
        mov cx, dx
        xchg ax, bx                     ; AX = the centre, BX = the distance's low word
        cwd
        add ax, bx
        adc dx, cx                      ; DX:AX = the coordinate, 32 bits
        mov bx, ax
        sar bx, 15                      ; what DX is when the coordinate fits in 16 bits: 0 or -1
        cmp bx, dx
        je .done                        ; (CF clear)
        stc
.done:  pop dx
        pop cx
        pop bx
        ret

; mandel_point: a point's colour: z = z * z + c repeated from z = 0 until it escapes or the steps run out.
;   in:  DI = the point's x; ci, row_out for its row
;   out: AL = its colour (COLOUR_SET in the set, else its band); work counts the steps
mandel_point:
        cmp byte [use_fpu], 0
        jne mandel_fpu_point
        push bx
        push cx
        push dx
        push si
        push di
        push bp
        cmp byte [row_out], 0
        jne .far
        mov ax, di
        sub ax, [half_w]
        mov bx, [centre_x]
        call mandel_coord               ; AX = cr
        jc .far
        mov bp, ax                      ; BP = cr
        xor si, si                      ; SI = x, DI = y: z = 0
        xor di, di
        mov cx, [iters]
.step:  mov ax, si
        imul si                         ; DX:AX = x * x (6.26)
        cmp dx, MANDEL_SQUARE_LIMIT
        jae .out
        shl ax, 1                       ; three bits left: DX = x * x (3.13)
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        mov bx, dx                      ; BX = x * x
        mov ax, di
        imul di                         ; DX:AX = y * y
        cmp dx, MANDEL_SQUARE_LIMIT
        jae .out
        shl ax, 1
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        shl ax, 1
        rcl dx, 1                       ; DX = y * y
        mov ax, bx
        add ax, dx
        cmp ax, MANDEL_FOUR
        jae .out                        ; |z| at least 2: escaped
        sub bx, dx
        add bx, bp                      ; BX = x * x - y * y + cr: the new x
        jo .over
        mov ax, si
        imul di                         ; DX:AX = x * y
        shl ax, 1                       ; four bits left: DX = 2 * x * y (3.13)
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        shl ax, 1
        rcl dx, 1
        add dx, [ci]                    ; the new y
        jo .over
        mov si, bx
        mov di, dx
        loop .step
        jmp .set
.far:   mov cx, [iters]                 ; outside the numbers' range: c is z after the first step
.over:  loop .out                       ; the new z is past 4: it escapes at the next step's test, counted as the FPU
                                        ; counts it (and with no step left, it is in the set, as there)
.set:   mov ax, [iters]                 ; never escaped: in the set
        call mandel_work
        mov al, COLOUR_SET
        jmp .done
.out:   mov ax, [iters]
        sub ax, cx                      ; AX = the escape count
        call mandel_work
        mov bx, ax
        and bx, MANDEL_BANDS - 1
        mov al, [mandel_bands + bx]
.done:  pop bp
        pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; mandel_work: count a point's steps (and its own cost) in the slice's work, stopping at the top.
;   in:  AX = its steps
;   out: nothing
mandel_work:
        push ax
        add ax, MANDEL_POINT_COST
        add [work], ax
        jnc .done
        mov word [work], MANDEL_WORK_FULL
.done:  pop ax
        ret

; mandel_grid_place: where a point of an even row and an even x is kept in the grid: its byte and nibble.
;   in:  DI = the point's x, row = its y
;   out: BX = its byte in grid, CL = the shift of its nibble (0: the low one, 4: the high one)
mandel_grid_place:
        push ax
        push dx
        mov ax, [row]
        shr ax, 1
        mul word [grid_w]               ; DX:AX = the grid's row times its width (above 65535 in a large window)
        mov bx, di
        shr bx, 1
        add ax, bx
        adc dx, 0                       ; DX:AX = the point's number in the grid
        shr dx, 1
        rcr ax, 1                       ; AX = its byte, CF = its nibble
        mov bx, ax
        mov cl, 0
        jnc .done
        mov cl, 4
.done:  pop dx
        pop ax
        ret

; mandel_grid_get: a point's colour, kept by an earlier pass.
;   in:  DI = the point's x (even), row = its y (even)
;   out: AL = its colour
mandel_grid_get:
        push bx
        push cx
        call mandel_grid_place
        mov al, [grid + bx]
        shr al, cl
        and al, 0x0F
        pop cx
        pop bx
        ret

; mandel_grid_set: keep a point's colour for the passes after this one.
;   in:  DI = the point's x (even), row = its y (even), AL = its colour
;   out: nothing
mandel_grid_set:
        push ax
        push bx
        push cx
        push dx
        call mandel_grid_place
        mov dl, 0x0F                    ; the mask of the other nibble: kept
        shl dl, cl
        not dl
        and al, 0x0F
        shl al, cl
        and [grid + bx], dl
        or [grid + bx], al
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; mandel_status: the zoom, the steps and the arithmetic, "Zoom x2  Iter 64  fixed", at the bottom left, sent.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
mandel_status:
        mov di, status_line
        mov si, msg_zoom
        call mandel_append
        mov ax, 1
        mov cl, [level]
        cmp cl, MANDEL_FIXED_LEVELS
        jb .zoom
        mov si, msg_power               ; too large for 16 bits: "x2^17"
        call mandel_append
        mov ax, [level]
        jmp .level
.zoom:  shl ax, cl
.level: call mandel_append_number
        mov si, msg_iter
        call mandel_append
        mov ax, [iters]
        call mandel_append_number
        mov si, msg_fixed
        cmp byte [use_fpu], 0
        je .path
        mov si, msg_fpu
.path:  call mandel_append
        mov byte [di], 0
        mov bx, batch
        mov al, COLOUR_STATUS
        mov ah, COLOUR_STATUS_BG
        xor cx, cx
        mov dx, [draw_h]
        sub dx, GFX_TEXT_HEIGHT
        mov si, status_line
        call gfx_text
        call gfx_flush
        ret

; mandel_append: copy a string, without its zero.
;   in:  SI = the string, DI = where it goes
;   out: DI = past it; AL, SI changed
mandel_append:
        lodsb
        test al, al
        jz .done
        stosb
        jmp mandel_append
.done:  ret

; mandel_append_number: a number in decimal.
;   in:  AX = the number, DI = where it goes
;   out: DI = past it; AX, CX, DX changed
mandel_append_number:
        push bx
        mov bx, 10
        xor cx, cx
.split: xor dx, dx
        div bx                          ; DX = the last digit
        push dx
        inc cx
        test ax, ax
        jnz .split
.put:   pop ax
        add al, '0'
        stosb
        loop .put
        pop bx
        ret

%include "user/libm/math.inc"           ; fp_has_fpu, fp_flags
%include "user/mandel/fpu.inc"          ; the FPU's way of computing a point
%include "user/mandel/pace.inc"         ; slices of work, and the look at the events between them

%include "user/libc/libc_shared.inc"
