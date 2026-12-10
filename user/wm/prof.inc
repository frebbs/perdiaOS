; user/wm/prof.inc: the measuring window server: where its time goes, and how many bytes of video memory it moves.
;
; Job: phase 0 of PLAN.md's "Speed, memory and the hard disk": numbers from the PS/2 itself, not from QEMU's
; instruction counts (docs/SPEED.md). Built only into the MEASURING server, /bin/wm of build/perdia_prof.img, which
; is assembled with -DPERDIA_PROFILE; the normal server carries none of it: every PROF_ macro below is empty there.
;
; SPANS. A span is a piece of the server's work between a PROF_BEGIN and a PROF_END of its KIND; for each kind the
; server counts the spans, their total and longest time in microseconds (the fine clock: lib/usec.inc), and the
; bytes of video memory read and written while they ran. The kinds (prof_names in /bin/wmstat, in this order):
;   key      a key, from its arrival (from the keyboard, or typed by "@key" below) to the end of the first terminal
;            flush that draws, or graphical window's drawing, after it: the time to see it. A key taken by a bind
;            is not a "key" but a "bind"; one with nothing drawn within PROF_KEY_LOST jiffies is dropped and counted
;            as lost
;   bind     a bind's action (Alt+Enter, Alt+Q, Alt+Shift+Left...), with its drawing
;   pointer  a pass's reading of the mouse and all that follows from it (user/wm/pointer.inc, ptr_read)
;   flush    a terminal's flush (term_flush, vt_flush); the cells drawn and the rows scrolled are counted apart
;   open     a window opened for a command: from the exec (a bind, the launcher's request, "@exec") to the end of the
;            first flush of its terminal that draws (a shell's prompt, the launcher's list), or of a graphical
;            window's creation: the time until it can be used, the floppy's reading included
;   gopen    a graphical window's creation alone (win_create: the request to drawn)
;   move     a window moved: a floating one (float_change: keys, a drag, centring) or two tiles swapped
;   close    a window closed (wm_close)
;   anim     an animation's step: one drawing of its outlines (a frame draws them twice: shown, then gone), or one
;            push of a workspace's slide
;   bar      the bar drawn (wm_bar_paint, and its modules' look once a second)
;   wall     the wallpaper painted (wallpaper_paint)
;   gdraw    a graphical window's drawing requests (win_draw)
;   pass     a whole pass of the server's loop, all but its sleep in poll: the server's busy time
; Spans nest (a pass holds the others); a kind inside itself counts once, from its outer begin to its outer end.
; Each measurement costs two calls of the fine clock (/bin/clocktest prints a call's cost): small beside what is
; measured, but the "pass" and "key" times hold a few of them.
;
; VIDEO BYTES. The drawing routines that touch video memory (user/wm/vga.inc, and the wallpaper, the shadows, the
; pointer's arrow, the save-under copies and the slide's copies) add what they read and write to two counters, by
; their arguments: a cell is 16 bytes written (32 for an attribute drawn in two passes), a fill a byte a pixel row's
; byte, a copy through the latches a byte read and a byte written. Read-before-write (the latches loaded to keep a
; byte's other pixels) counts as a read. The one-time speed probe at the start (anim_measure) is not counted.
;
; COMMANDS. The numbers leave by a file, as nothing else reaches a program from the server: a command is the text of
; a WIN_MSG_CONFIG message that starts with "@" (ioctl VT_WMCONFIG on a terminal, which the kernel passes on even
; from the console's tty1, the serial link's; /bin/wmstat sends them):
;   @stat PATH       write the counters to PATH (/tmp): "WMPF", a version word, the kinds' count, then a record a
;                    kind (prof_rec_t), then the totals (prof_tail_t); /bin/wmstat prints them as a table
;   @reset           every counter to 0
;   @key A M ...     keys to type, as the keyboard's events give them: A = the character and the key code (code *
;                    256 + character), M = the modifiers (KBD_MOD_*: 1 Shift, 2 Ctrl, 4 Alt), in decimal. They are
;                    queued (PROF_KEYS_MAX) and typed one at a time: the next when the last one's key span is over
;                    and PROF_KEY_GAP jiffies have passed, so each is measured alone, as a person types
;   @exec COMMAND    open a window for a command as an "exec" bind does ("[float] calc", "snake"; empty: a shell)
; The normal server reads such a text as a configuration file's name, and says that it cannot be read.

PROF_KEY            equ 0
PROF_BIND           equ 1
PROF_POINTER        equ 2
PROF_FLUSH          equ 3
PROF_OPEN           equ 4
PROF_GOPEN          equ 5
PROF_MOVE           equ 6
PROF_CLOSE          equ 7
PROF_ANIM           equ 8
PROF_BAR            equ 9
PROF_WALL           equ 10
PROF_GDRAW          equ 11
PROF_PASS           equ 12
PROF_KINDS          equ 13
PROF_READS          equ 1               ; PROF_VIDEO's first argument: the bytes are read,
PROF_WRITES         equ 2               ;   written,
PROF_COPIES         equ PROF_READS | PROF_WRITES    ;   or both (a copy through the latches)
PROF_MAGIC          equ "WMPF"          ; the file "@stat" writes starts so, then a word each: the version, the kinds
PROF_VERSION        equ 1

; One kind's counters, as written to the file: the first five fields; the rest is the span under way.
struc prof_rec_t
    .count      resd 1                  ; spans ended
    .total      resd 1                  ; their time, microseconds
    .max        resd 1                  ; the longest, microseconds
    .writes     resd 1                  ; video memory bytes written during them
    .reads      resd 1                  ;   and read
    .start      resd 1                  ; the span under way: its start (microseconds),
    .writes0    resd 1                  ;   the counters then
    .reads0     resd 1
    .depth      resw 1                  ;   and how deep it is nested in itself (0: none under way)
endstruc
; After the records: the totals.
struc prof_tail_t
    .writes     resd 1                  ; video memory bytes written since the last reset
    .reads      resd 1                  ;   and read
    .cells      resd 1                  ; terminal cells drawn by flushes
    .rows       resd 1                  ; rows scrolled by moving pixels
    .lost       resd 1                  ; keys dropped (nothing drawn after them in time)
endstruc
PROF_FILE_SIZE      equ 8 + PROF_KINDS * prof_rec_t_size + prof_tail_t_size

%ifdef PERDIA_PROFILE

; PROF_BEGIN kind / PROF_END kind: a span of that kind starts or ends here. Every register and flag is kept.
%macro PROF_BEGIN 1
        push ax
        mov al, %1
        call prof_begin
        pop ax
%endmacro
%macro PROF_END 1
        push ax
        mov al, %1
        call prof_end
        pop ax
%endmacro
; PROF_CANCEL kind: the span under way is not counted.
%macro PROF_CANCEL 1
        push ax
        mov al, %1
        call prof_cancel
        pop ax
%endmacro
; PROF_VIDEO how, a, b: a x b bytes of video memory read, written, or both (PROF_READS...); a and b are 16-bit
; registers, numbers or "word [memory]". Every register and flag is kept.
%macro PROF_VIDEO 3
        pushf
        pusha
        push %3
        push %2
        pop ax
        pop dx
        mul dx
        mov bl, %1
        call prof_video
        popa
        popf
%endmacro
; PROF_COUNT counter, word: add a 16-bit register or number to a 32-bit counter. Flags kept.
%macro PROF_COUNT 2
        pushf
        add word [%1], %2
        adc word [%1 + 2], 0
        popf
%endmacro
; The hooks with work of their own (the routines below say what each does).
%macro PROF_KEY_ARRIVED 0
        call prof_key_arrived
%endmacro
%macro PROF_PASS_BEGIN 0
        call prof_pass_begin
%endmacro
%macro PROF_FLUSH_BEGIN 0
        call prof_flush_begin
%endmacro
%macro PROF_FLUSH_END 0
        call prof_flush_end
%endmacro
%macro PROF_OPEN_BEGIN 0
        call prof_open_begin
%endmacro
%macro PROF_OPENED 0
        mov [prof_open_vt], bx
%endmacro
; PROF_OUTPUT: a terminal's program has written (BX = the terminal): an opened window waits for that to be drawn.
%macro PROF_OUTPUT 0
        cmp bx, [prof_open_vt]
        jne %%other
        mov byte [prof_open_ready], 1
%%other:
%endmacro
; PROF_ROWS: the rows a terminal's flush moves up (BX = the terminal).
%macro PROF_ROWS 0
        pushf
        push ax
        mov al, [bx + vt_t.scroll]
        xor ah, ah
        add [prof_tail + prof_tail_t.rows], ax
        adc word [prof_tail + prof_tail_t.rows + 2], 0
        pop ax
        popf
%endmacro
; PROF_SOONER (in wm_wait, with its .sooner): wake for the next key to type.
%macro PROF_SOONER 0
        call prof_key_due
        call .sooner
%endmacro
; PROF_MESSAGE label: a WIN_MSG_CONFIG text that is a command (SI) is done here, and the code goes on at label.
%macro PROF_MESSAGE 1
        call prof_message
        jnc %1
%endmacro

%else                                   ; the normal server: none of it

%macro PROF_BEGIN 1
%endmacro
%macro PROF_END 1
%endmacro
%macro PROF_CANCEL 1
%endmacro
%macro PROF_VIDEO 3
%endmacro
%macro PROF_COUNT 2
%endmacro
%macro PROF_KEY_ARRIVED 0
%endmacro
%macro PROF_PASS_BEGIN 0
%endmacro
%macro PROF_FLUSH_BEGIN 0
%endmacro
%macro PROF_FLUSH_END 0
%endmacro
%macro PROF_OPEN_BEGIN 0
%endmacro
%macro PROF_OPENED 0
%endmacro
%macro PROF_OUTPUT 0
%endmacro
%macro PROF_ROWS 0
%endmacro
%macro PROF_SOONER 0
%endmacro
%macro PROF_MESSAGE 1
%endmacro

%endif

%ifdef PERDIA_PROFILE

PROF_KEYS_MAX       equ 32              ; keys queued by "@key"
PROF_KEY_GAP        equ 20              ; jiffies from one typed key to the next, at least (200 ms)
PROF_KEY_LOST       equ 300             ; jiffies a key may wait to be seen before it is dropped (3 s)
PROF_NEVER          equ 0x7FFF          ; jiffies: no key to type
PROF_OPEN_FLAGS     equ O_WRONLY | O_CREAT | O_TRUNC

        section .rodata
prof_cmd_stat       db "stat", 0
prof_cmd_reset      db "reset", 0
prof_cmd_key        db "key", 0
prof_cmd_exec       db "exec", 0

        section .data
prof_file:                              ; what "@stat" writes, as it is in memory
                    dd PROF_MAGIC
                    dw PROF_VERSION, PROF_KINDS
prof_table:         times PROF_KINDS * prof_rec_t_size db 0
prof_tail:          times prof_tail_t_size db 0
prof_file_end:

        section .bss
prof_keys           resw PROF_KEYS_MAX * 2  ; the keys to type: (A, M) pairs
prof_keys_head      resw 1              ; the next to type (an index of pairs)
prof_keys_tail      resw 1              ; the next free
prof_key_at         resw 1              ; the jiffy (low word) the last one was typed or arrived
prof_cells_before   resd 1              ; the cells drawn before the flush under way
prof_open_vt        resw 1              ; the terminal whose window an "open" span waits to see drawn
prof_open_ready     resb 1              ; 1 once its program has written something (a flush then shows it)

        section .text

; clock_gettime: the system call, made here: the server does not import it, so the normal server's import table
; stays as it is (lib/usec.inc calls it).
;   in:  BX = the clock, CX = a struct timespec
;   out: AX = 0, or -errno with CF set
clock_gettime:
        mov ax, SYS_clock_gettime
        int SYSCALL_VECTOR
        test ax, ax
        stc
        js .done
        clc
.done:  ret

; prof_slot: a kind's record.
;   in:  AL = the kind
;   out: BX = its prof_rec_t
prof_slot:
        push ax
        xor ah, ah
        mov bl, prof_rec_t_size
        mul bl
        add ax, prof_table
        mov bx, ax
        pop ax
        ret

; prof_begin: a span of a kind starts (the file's header, SPANS).
;   in:  AL = the kind
;   out: nothing; every register and flag kept
prof_begin:
        pushf
        pusha
        call prof_slot
        inc word [bx + prof_rec_t.depth]
        cmp word [bx + prof_rec_t.depth], 1
        jne .done
        call usec_now
        mov [bx + prof_rec_t.start], ax
        mov [bx + prof_rec_t.start + 2], dx
        mov ax, [prof_tail + prof_tail_t.writes]    ; (by MOV, not MOVSW: ES may be the planes' here)
        mov [bx + prof_rec_t.writes0], ax
        mov ax, [prof_tail + prof_tail_t.writes + 2]
        mov [bx + prof_rec_t.writes0 + 2], ax
        mov ax, [prof_tail + prof_tail_t.reads]
        mov [bx + prof_rec_t.reads0], ax
        mov ax, [prof_tail + prof_tail_t.reads + 2]
        mov [bx + prof_rec_t.reads0 + 2], ax
.done:  popa
        popf
        ret

; prof_end: a span of a kind ends: counted when it is the outermost of its kind (one never begun is ignored).
;   in:  AL = the kind
;   out: nothing; every register and flag kept
prof_end:
        pushf
        pusha
        call prof_slot
        cmp word [bx + prof_rec_t.depth], 0
        je .done
        dec word [bx + prof_rec_t.depth]
        jnz .done
        call usec_now
        sub ax, [bx + prof_rec_t.start]
        sbb dx, [bx + prof_rec_t.start + 2]     ; DX:AX = its microseconds
        add word [bx + prof_rec_t.count], 1
        adc word [bx + prof_rec_t.count + 2], 0
        add [bx + prof_rec_t.total], ax
        adc [bx + prof_rec_t.total + 2], dx
        cmp dx, [bx + prof_rec_t.max + 2]
        jne .compared
        cmp ax, [bx + prof_rec_t.max]
.compared:
        jbe .video
        mov [bx + prof_rec_t.max], ax
        mov [bx + prof_rec_t.max + 2], dx
.video: mov ax, [prof_tail + prof_tail_t.writes]
        mov dx, [prof_tail + prof_tail_t.writes + 2]
        sub ax, [bx + prof_rec_t.writes0]
        sbb dx, [bx + prof_rec_t.writes0 + 2]
        add [bx + prof_rec_t.writes], ax
        adc [bx + prof_rec_t.writes + 2], dx
        mov ax, [prof_tail + prof_tail_t.reads]
        mov dx, [prof_tail + prof_tail_t.reads + 2]
        sub ax, [bx + prof_rec_t.reads0]
        sbb dx, [bx + prof_rec_t.reads0 + 2]
        add [bx + prof_rec_t.reads], ax
        adc [bx + prof_rec_t.reads + 2], dx
.done:  popa
        popf
        ret

; prof_cancel: the span of a kind under way is dropped, not counted.
;   in:  AL = the kind
;   out: nothing; every register and flag kept
prof_cancel:
        pushf
        push bx
        call prof_slot
        mov word [bx + prof_rec_t.depth], 0
        pop bx
        popf
        ret

; prof_video: bytes of video memory read or written (PROF_VIDEO).
;   in:  DX:AX = the bytes, BL = PROF_READS, PROF_WRITES or both
;   out: nothing
prof_video:
        test bl, PROF_READS
        jz .writes
        add [prof_tail + prof_tail_t.reads], ax
        adc [prof_tail + prof_tail_t.reads + 2], dx
.writes:
        test bl, PROF_WRITES
        jz .done
        add [prof_tail + prof_tail_t.writes], ax
        adc [prof_tail + prof_tail_t.writes + 2], dx
.done:  ret

; prof_key_arrived: a key has come (from /dev/fb0, or typed by "@key"): its span starts, unless one is under way
; (the first key not yet seen keeps its time).
;   in:  nothing
;   out: nothing; every register and flag kept
prof_key_arrived:
        pushf
        push ax
        push bx
        mov al, PROF_KEY
        call prof_slot
        cmp word [bx + prof_rec_t.depth], 0
        jne .done
        call prof_begin
        mov ax, [wm_now]
        mov [prof_key_at], ax
.done:  pop bx
        pop ax
        popf
        ret

; prof_pass_begin: a pass of the loop starts: its span; a key not seen in PROF_KEY_LOST jiffies dropped; and the
; next key queued by "@key" typed, when its time has come (the file's header, COMMANDS).
;   in:  wm_now
;   out: nothing; every register kept
prof_pass_begin:
        pusha
        mov al, PROF_PASS
        call prof_begin
        mov al, PROF_KEY
        call prof_slot
        mov dx, [wm_now]
        sub dx, [prof_key_at]           ; DX = the jiffies since the last key
        cmp word [bx + prof_rec_t.depth], 0
        je .free
        cmp dx, PROF_KEY_LOST
        jb .done                        ; the last key is still on its way to the screen
        call prof_cancel
        add word [prof_tail + prof_tail_t.lost], 1
        adc word [prof_tail + prof_tail_t.lost + 2], 0
.free:  cmp byte [wm_on], 0
        je .done
        mov si, [prof_keys_head]
        cmp si, [prof_keys_tail]
        je .done                        ; none queued
        cmp dx, PROF_KEY_GAP
        jb .done
        inc word [prof_keys_head]
        shl si, 2
        mov ax, [prof_keys + si]
        mov bl, [prof_keys + si + 2]
        call prof_key_arrived
        call wm_key
.done:  popa
        ret

; prof_key_due: the jiffies until the next queued key may be typed, for the poll's timeout.
;   in:  wm_now
;   out: AX = the jiffies (PROF_NEVER when none is queued)
prof_key_due:
        mov ax, PROF_NEVER
        push bx
        mov bx, [prof_keys_head]
        cmp bx, [prof_keys_tail]
        pop bx
        je .done
        mov ax, [prof_key_at]
        add ax, PROF_KEY_GAP
        sub ax, [wm_now]
.done:  ret

; prof_flush_begin: a terminal's flush starts.
;   in:  nothing
;   out: nothing; every register and flag kept
prof_flush_begin:
        push ax
        mov al, PROF_FLUSH
        call prof_begin
        mov ax, [prof_tail + prof_tail_t.cells]
        mov [prof_cells_before], ax
        mov ax, [prof_tail + prof_tail_t.cells + 2]
        mov [prof_cells_before + 2], ax
        pop ax
        ret

; prof_flush_end: a terminal's flush has ended. When it drew cells, what waited to be seen is: the last key, and an
; opened window's first picture when it is this terminal's and its program has written (PROF_OUTPUT).
;   in:  BX = the terminal
;   out: nothing; every register and flag kept
prof_flush_end:
        pushf
        push ax
        mov al, PROF_FLUSH
        call prof_end
        mov ax, [prof_tail + prof_tail_t.cells]
        cmp ax, [prof_cells_before]
        jne .drew
        mov ax, [prof_tail + prof_tail_t.cells + 2]
        cmp ax, [prof_cells_before + 2]
        je .done
.drew:  mov al, PROF_KEY
        call prof_end
        cmp bx, [prof_open_vt]
        jne .done
        cmp byte [prof_open_ready], 0
        je .done                        ; (its empty grid drawn: not yet what it will show)
        mov al, PROF_OPEN
        call prof_end
.done:  pop ax
        popf
        ret

; prof_open_begin: a window is to be opened for a command (wm_exec_window): its "open" span starts (one still
; waiting is dropped: the span is the newest window's); its terminal is noted when it has one (PROF_OPENED).
;   in:  nothing
;   out: nothing; every register and flag kept
prof_open_begin:
        push ax
        mov al, PROF_OPEN
        call prof_cancel
        call prof_begin
        mov word [prof_open_vt], 0
        mov byte [prof_open_ready], 0
        pop ax
        ret

; prof_message: a WIN_MSG_CONFIG text: a command when it starts with "@" (the file's header, COMMANDS), done here.
;   in:  SI = the text
;   out: CF clear when it was a command; CF set when it is a configuration file's name
prof_message:
        cmp byte [si], '@'
        je .command
        stc
        ret
.command:
        pusha
        push es
        push ds
        pop es                          ; (ES: the server's data, for the copies below)
        inc si
        mov di, prof_cmd_stat
        call prof_word
        jc .not_stat
        call prof_stat
        jmp .done
.not_stat:
        mov di, prof_cmd_reset
        call prof_word
        jc .not_reset
        mov di, prof_table
        mov cx, prof_file_end - prof_table
        xor al, al
        rep stosb
        jmp .done
.not_reset:
        mov di, prof_cmd_key
        call prof_word
        jc .not_key
        call prof_queue
        jmp .done
.not_key:
        mov di, prof_cmd_exec
        call prof_word
        jc .done                        ; (an unknown command: nothing)
        mov di, spawn_text
        mov cx, SPAWN_TEXT_MAX - 1
        call str_copy
        call wm_spawn_run               ; (user/wm/spawn.inc: the rule, the window, the terminal's command kept)
.done:  pop es
        popa
        clc
        ret

; prof_word: does the text start with a word (then a space or its end)?
;   in:  SI = the text, DI = the word
;   out: CF clear and SI past it and the spaces after it; or CF set and SI unchanged
prof_word:
        push ax
        push si
        push di
.next:  mov al, [di]
        test al, al
        jz .end
        cmp al, [si]
        jne .no
        inc si
        inc di
        jmp .next
.end:   mov al, [si]
        test al, al
        jz .yes
        cmp al, ' '
        jne .no
.yes:   call str_skip_spaces
        pop di
        add sp, 2
        pop ax
        clc
        ret
.no:    pop di
        pop si
        pop ax
        stc
        ret

; prof_queue: "@key": the (A, M) pairs of the text added to the keys to type; a pair that is not two numbers ends it.
;   in:  SI = the numbers
;   out: nothing
prof_queue:
        mov ax, [prof_keys_head]        ; all typed: the queue starts again at its beginning
        cmp ax, [prof_keys_tail]
        jne .pair
        mov word [prof_keys_head], 0
        mov word [prof_keys_tail], 0
.pair:  mov di, [prof_keys_tail]
        cmp di, PROF_KEYS_MAX
        jae .done
        call str_parse_uint             ; AX = A
        jc .done
        mov bx, ax
        call str_skip_spaces
        call str_parse_uint             ; AX = M
        jc .done
        call str_skip_spaces
        shl di, 2
        mov [prof_keys + di], bx
        mov [prof_keys + di + 2], ax
        inc word [prof_keys_tail]
        jmp .pair
.done:  ret

; prof_stat: "@stat PATH": the counters written to a file.
;   in:  SI = the path
;   out: nothing (a file that cannot be written is said so on tty1)
prof_stat:
        mov bx, si
        mov cx, PROF_OPEN_FLAGS
        call open
        jc .failed
        mov bx, ax
        mov cx, prof_file
        mov dx, prof_file_end - prof_file
        call write
        call close
        ret
.failed:
        neg ax
        mov di, wm_name
        jmp complain

%include "lib/usec.inc"             ; the fine clock in microseconds

%endif
