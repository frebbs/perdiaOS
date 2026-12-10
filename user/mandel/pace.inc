; user/mandel/pace.inc: /bin/mandel's pacing: the work between two looks at the window's events.
;
; Job: let /bin/mandel (user/bin/mandel.asm) draw with all the CPU the machine gives it and still answer its keys.
; The drawing is cut into SLICES: a slice computes points until a count of steps of z is reached (in the middle of
; a row if need be: mandel_row_points keeps its place), sends what it drew and returns. The program's loop then
; LOOKS whether an event waits (mandel_pending: the system call poll with a timeout of 0, which never sleeps) and
; either reads it or does the next slice at once. So slices follow each other with no wait between them: a fast
; machine draws as fast as it computes, and on any machine a key waits for one slice at most.
;
; Decided 2026-12-07: no timer event starts a slice. The first version did one slice for each timer event, one a
; jiffy: right on a 286, where a slice lasts longer than a jiffy, but a machine that finished its slice in a
; millisecond then slept until the next tick, 99 % of the time, and drew a hundred slices a second whatever its speed.
;
; HOW LONG A SLICE IS. Fixed point: MANDEL_SLICE steps, a count tuned to a 286 (about 70 000 steps a second: a
; fifth of a second). On the FPU one count cannot do: a step costs a 287 several times what it costs a 287XL or a
; 486's own FPU. So an FPU slice is MEASURED: the kernel's count of jiffies is read before and after it (the system
; call times), and the budget of steps for the next slice (fpu_budget) is halved when the slice took more than
; MANDEL_FPU_SLOW jiffies and doubled when it took fewer than MANDEL_FPU_QUICK, between MANDEL_FPU_BUDGET_MIN and
; MANDEL_FPU_BUDGET_MAX: after a few slices one lasts 50 to 200 ms on any machine. The time is the wall's: when
; other programs share the CPU a slice takes longer and the budget shrinks, which keeps the keys answered as fast.
; A machine too fast to measure (a slice of MANDEL_FPU_BUDGET_MAX steps within a jiffy) stays at the largest
; budget: its keys wait a few milliseconds.

MANDEL_FPU_QUICK    equ 5               ; a slice shorter than this many jiffies: twice the steps next time
MANDEL_FPU_SLOW     equ 20              ; a slice longer than this: half the steps
MANDEL_FPU_BUDGET   equ 1024            ; the steps of the first FPU slice (a 287: about a tenth of a second),
MANDEL_FPU_BUDGET_MIN equ 128           ;   the fewest,
MANDEL_FPU_BUDGET_MAX equ 0x8000        ;   and the most (the work counter is 16 bits)

        section .bss
slice_limit         resw 1              ; the steps this slice may take
slice_start         resw 1              ; the jiffy an FPU slice started at (the count's low word)
fpu_budget          resw 1              ; the steps an FPU slice may take (mandel_fpu_pace)
pace_poll           resb pollfd_t_size  ; poll's table: the window's descriptor

        section .text

; mandel_pending: does an event wait for the window? Looks without waiting.
;   in:  nothing
;   out: CF set when an event waits (or the window is gone, or the look failed: the read that follows says which)
mandel_pending:
        pusha
        mov ax, [window + win_t.fd]
        mov [pace_poll + pollfd_t.fd], ax
        mov word [pace_poll + pollfd_t.fd + 2], 0
        mov word [pace_poll + pollfd_t.events], POLLIN
        mov bx, pace_poll
        mov cx, 1                       ; one entry,
        xor dx, dx                      ; and no wait: only look
        call poll                       ; AX = 0: nothing; 1: something; CF set: an error
        jc .done
        neg ax                          ; CF set unless AX was 0
.done:  popa
        ret

; mandel_jiffies: the time now, in jiffies.
;   in:  nothing
;   out: AX = the low word of the kernel's count of jiffies since it started (HZ, 100, a second)
mandel_jiffies:
        push bx
        push dx
        xor bx, bx                      ; (no struct tms: the count is the call's result, in DX:AX)
        call $times
        pop dx
        pop bx
        ret

; mandel_slice: a slice of the drawing: points, row after row, until the slice's steps are done or the last pass
; ends; what was drawn is sent. After the last pass: the status text, and the timer for the program's end.
;   in:  pass (not 0), row; row_begun and col when the slice before stopped inside a row
;   out: CF set when the program must end (the drawing is finished and the argument was 0 seconds); AX, BX, CX, DX,
;        SI, DI changed
mandel_slice:
        mov word [work], 0
        mov ax, MANDEL_SLICE
        cmp byte [use_fpu], 0
        je .limit
        call mandel_jiffies
        mov [slice_start], ax
        mov ax, [fpu_budget]
.limit: mov [slice_limit], ax
.row:   cmp byte [row_begun], 0
        jne .points
        call mandel_row                 ; a new row: its imaginary part, its first point
        mov byte [row_begun], 1
.points:
        call mandel_row_points
        jc .out                         ; the steps ran out inside the row: it goes on in the next slice
        mov byte [row_begun], 0
        mov ax, [pass]
        add [row], ax
        mov ax, [row]
        cmp ax, [draw_h]
        jb .more
        mov word [row], 0               ; the pass is over: the next, with blocks half as large
        shr word [pass], 1
        jz mandel_finished              ; (a part of a slice: not measured)
.more:  mov ax, [work]
        cmp ax, [slice_limit]
        jb .row
.out:   cmp byte [use_fpu], 0
        je .send
        call mandel_fpu_pace
.send:  mov bx, batch
        call gfx_flush
        clc
        ret

; mandel_fpu_pace: an FPU slice has used its steps: from the time it took, the steps the next one may take (see
; the file's comment).
;   in:  slice_start
;   out: fpu_budget; AX, CX changed
mandel_fpu_pace:
        call mandel_jiffies
        sub ax, [slice_start]
        mov cx, ax                      ; CX = the jiffies the slice took
        mov ax, [fpu_budget]
        cmp cx, MANDEL_FPU_SLOW
        jbe .quick
        shr ax, 1
        cmp ax, MANDEL_FPU_BUDGET_MIN
        jae .set
        mov ax, MANDEL_FPU_BUDGET_MIN
        jmp .set
.quick: cmp cx, MANDEL_FPU_QUICK
        jae .set
        cmp ax, MANDEL_FPU_BUDGET_MAX / 2   ; (tested before the shift: twice the largest budget does not fit a
        jae .top                            ; word, and would come out as 0)
        shl ax, 1
        jmp .set
.top:   mov ax, MANDEL_FPU_BUDGET_MAX
.set:   mov [fpu_budget], ax
        ret
