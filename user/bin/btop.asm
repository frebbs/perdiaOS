; user/bin/btop.asm: /bin/btop, a system monitor in the look of btop: the CPU's use, the memory, the processes.
;
; Job: show what the machine is doing, live, in a graphical window (docs/WINDOWS.md), drawn as btop draws it: three
; BOXES with rounded corners whose titles sit in their top border,
;   - cpu: a HISTORY GRAPH of the total CPU use, one bar a second, scrolling to the left, the bars green at the
;     foot, yellow in the middle and red at the top (btop's gradient); the use now in the bottom border ("CPU  37%");
;     the time of day (UTC) and the uptime in the top border;
;   - mem: meters for the memory used and free and for the shared libraries' blocks (sysinfo's sharedram), with the
;     total;
;   - proc: the processes, the busiest first: pid, name, state, terminal, CPU % and memory (each process's block in
;     KB, /dev/procs' mem: docs/PROCESSES.md). Up and Down select one, k (or Delete) sends it SIGTERM; it leaves the list once gone.
; q, Esc or the window's close (Alt+Q) end btop; "btop N" ends by itself after N seconds (for a tour).
;
; Where the numbers come from: /dev/procs (docs/PROCESSES.md) gives a record per process with the CPU time it has
; had, in ticks of the timer (100 a second), and first an idle record (pid 0) with the ticks the CPU rested. Once a
; second (a WIN_EV_TIMER event) btop reads them all again and takes the DIFFERENCES from the last reading, as top
; and btop do with Linux's /proc: a process's share is its ticks over the ticks of all (the idle ones included), and
; the total use is 100 % less the idle share. Only the low word of each count is used: a difference of 16 bits is
; right as long as a second is under 655 seconds. sysinfo gives the memory and the uptime, time the clock.
;
; Drawing stays cheap on a 286 (user/btop/draw.inc, user/btop/rows.inc): an expose draws everything; each second
; then draws only what changed: the graph's bars whose height changed (a bar that grows gets its new part, one that
; shrinks has its top rubbed out), the meters whose value changed, the list's rows whose text changed (each row's
; last text is kept), and the two texts of the border; all in batches of libgfx, sent at the end.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, read, close, kill, sysinfo, time, complain, str_parse_uint, math_div32
%include "user/libgfx/exports.inc"
        IMPORT_FROM LIBGFX_NAME, gfx_begin, gfx_flush, gfx_fill, gfx_line, gfx_text
%include "user/libwin/exports.inc"
        IMPORT_FROM LIBWIN_NAME, win_open, win_close, win_timer, win_next_event

BTOP_TICKS          equ 100             ; jiffies between two samples: a second (HZ)
BTOP_RECORDS        equ 24              ; room for /dev/procs's records (the idle one and 16 processes)
BTOP_HIST           equ 208             ; samples kept for the graph: enough for the widest window
PERCENT             equ 100
EXIT_FAILURE        equ 1
KEY_ESC             equ 27
KEY_DEL_CHAR        equ 127             ; (the characters below a space, and this one, come with keys that have no
KEY_UP              equ 0x48            ;  letter; the codes are kernel/drivers/kbd.inc's KBD_KEY_*)
KEY_DOWN            equ 0x50
KEY_DELETE          equ 0x53

        section .rodata
btop_title          db "btop", 0
btop_class          db "btop", 0
btop_name           db "btop", 0
btop_win_path       db "/dev/win", 0
btop_procs_path     db "/dev/procs", 0

        section .bss
window              resb win_t_size
batch               resb gfx_t_size
sinfo               resb sysinfo_t_size
records             resb BTOP_RECORDS * procinfo_t_size
rec_count           resw 1              ; records read
rec_delta           resw BTOP_RECORDS   ; each record's ticks since the last sample
prev_pid            resw BTOP_RECORDS   ; the last sample: pids and their ticks (low words)
prev_ticks          resw BTOP_RECORDS
prev_count          resw 1
sampled             resb 1              ; 1 once a sample has been taken (the next has differences)
        alignb 2
total_delta         resw 1              ; the ticks of all records since the last sample
cpu_pct             resw 1              ; the CPU's use in the last second, in %
list_rec            resw BTOP_RECORDS   ; the processes shown, busiest first: their records,
list_delta          resw BTOP_RECORDS   ;   and their ticks since the last sample
list_count          resw 1
sel_index           resw 1              ; the selected process: its place in the list,
sel_pid             resw 1              ;   and its pid (followed when the order changes)
time_left           resw 1              ; seconds until btop ends by itself (0: never)
now                 resw 2              ; the time, from time()
hist                resb BTOP_HIST      ; the CPU's use, a sample a byte, the newest last

        section .text

; main: open the window and run its event loop until it is closed.
;   in:  CX = argc, SI = argv ("btop [seconds]")
;   out: AX = 0, or EXIT_FAILURE when the window cannot be opened
main:
        cmp cx, 2
        jb .open
        mov si, [si + 2]
        call str_parse_uint             ; AX = the seconds (not a number: btop runs until it is ended)
        jc .open
        mov [time_left], ax
.open:  call btop_sample                ; the first reading: the next one has differences to show
        mov bx, window
        mov si, btop_title
        mov di, btop_class
        call win_open
        jnc .opened
        mov si, btop_win_path
        mov di, btop_name
        call complain
        mov ax, EXIT_FAILURE
        ret
.opened:
        mov ax, [window + win_t.fd]
        mov bx, batch
        call gfx_begin
        mov bx, window
        mov cx, BTOP_TICKS
        call win_timer
.loop:  mov bx, window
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
        call btop_key
        jc .quit
        jmp .loop
.expose:
        call btop_paint
        jmp .loop
.tick:  cmp word [time_left], 0
        je .sample
        sub [time_left], cx             ; (CX = the seconds gone by)
        jbe .quit
.sample:
        call btop_sample
        call btop_draw
        jmp .loop
.quit:  mov bx, window
        call win_close
        xor ax, ax
        ret

; btop_key: act on a key: q or Esc end btop, Up and Down move the selection, k or Delete send SIGTERM to the
; selected process.
;   in:  CL = the character, CH = the key code
;   out: CF set when btop must end; AX, BX, CX, DX, SI, DI changed
btop_key:
        cmp cl, 'q'
        je .end
        cmp cl, 'Q'
        je .end
        cmp cl, KEY_ESC
        je .end
        cmp cl, 'k'
        je .kill
        cmp cl, 'K'
        je .kill
        cmp cl, ' '                     ; the keys with no letter: by their code
        jb .code
        cmp cl, KEY_DEL_CHAR
        jne .none
.code:  cmp ch, KEY_UP
        je .up
        cmp ch, KEY_DOWN
        je .down
        cmp ch, KEY_DELETE
        je .kill
.none:  clc
        ret
.end:   stc
        ret
.up:    cmp word [sel_index], 0
        je .none
        dec word [sel_index]
        jmp .moved
.down:  mov ax, [sel_index]
        inc ax
        cmp ax, [list_count]
        jae .none
        mov [sel_index], ax
.moved: call btop_sel_pid
        call btop_rows
        mov bx, batch
        call gfx_flush
        clc
        ret
.kill:  cmp word [list_count], 0
        je .none
        mov bx, [sel_pid]
        mov cx, SIGTERM
        call kill                       ; (a process gone already: ESRCH, nothing to do)
        clc
        ret

; btop_sample: read the processes, the memory and the time again, and work out the differences since the last
; sample: each process's ticks, the total, the CPU's use (pushed onto the graph's history) and the list, sorted.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI, BP changed
btop_sample:
        call btop_read_procs
        mov bx, sinfo
        call sysinfo
        xor bx, bx
        call time                       ; DX:AX = the seconds since 1970
        mov [now], ax
        mov [now + 2], dx
        xor bp, bp                      ; BP = the total of the differences
        mov bx, records
        xor si, si                      ; SI = the record's number * 2
        mov cx, [rec_count]
        jcxz .saved
.delta: mov ax, [bx + procinfo_t.pid]
        call btop_prev_ticks            ; DX = its ticks at the last sample
        mov ax, [bx + procinfo_t.ticks]
        jc .new
        sub ax, dx
        jmp .got
.new:   cmp byte [sampled], 0           ; a process new since the last sample: all its ticks are recent
        jne .got
        xor ax, ax                      ; (the first sample: nothing to compare with)
.got:   mov [rec_delta + si], ax
        add bp, ax
        add bx, procinfo_t_size
        add si, 2
        loop .delta
        mov [total_delta], bp
        mov bx, records                 ; this sample becomes the last one
        xor si, si
        mov cx, [rec_count]
        mov [prev_count], cx
.save:  mov ax, [bx + procinfo_t.pid]
        mov [prev_pid + si], ax
        mov ax, [bx + procinfo_t.ticks]
        mov [prev_ticks + si], ax
        add bx, procinfo_t_size
        add si, 2
        loop .save
.saved: mov byte [sampled], 1
        call btop_cpu_use
        mov si, hist + 1                ; the history moves one to the left, the new sample last
        mov di, hist
        mov cx, BTOP_HIST - 1
        rep movsb
        mov al, [cpu_pct]
        mov [di], al
        call btop_list
        jmp btop_sel_index

; btop_read_procs: read /dev/procs whole into records.
;   in:  nothing
;   out: rec_count = the records read (0 when the device could not be read); AX, BX, CX, DX changed
btop_read_procs:
        mov word [rec_count], 0
        mov bx, btop_procs_path
        mov cx, O_RDONLY
        call open
        jc .done
        mov bx, ax
        mov cx, records
        mov dx, BTOP_RECORDS * procinfo_t_size
.read:  call read
        jc .close
        add cx, ax
        sub dx, ax
        test ax, ax
        jz .close
        test dx, dx
        jnz .read
.close: call close
        mov ax, cx
        sub ax, records
        xor dx, dx
        mov bx, procinfo_t_size
        div bx
        mov [rec_count], ax
.done:  ret

; btop_prev_ticks: a process's ticks at the last sample.
;   in:  AX = its pid
;   out: CF clear and DX = the ticks (low word); or CF set when it was not there
btop_prev_ticks:
        push cx
        push si
        mov cx, [prev_count]
        xor si, si
        jcxz .none
.look:  cmp [prev_pid + si], ax
        je .found
        add si, 2
        loop .look
.none:  pop si
        pop cx
        stc
        ret
.found: mov dx, [prev_ticks + si]
        pop si
        pop cx
        clc
        ret

; btop_cpu_use: the CPU's use since the last sample: 100 % less the idle record's share of the ticks.
;   in:  records, rec_delta, total_delta
;   out: cpu_pct; AX, BX, CX, DX, SI changed
btop_cpu_use:
        xor ax, ax
        mov cx, [total_delta]
        jcxz .done
        mov bx, records
        xor si, si
        mov dx, [rec_count]
.look:  test dx, dx
        jz .idle
        cmp word [bx + procinfo_t.pid], PROC_IDLE_PID
        je .found
        add bx, procinfo_t_size
        add si, 2
        dec dx
        jmp .look
.found: mov ax, [rec_delta + si]        ; AX = the idle ticks
.idle:  neg ax
        add ax, cx                      ; the busy ticks
        mov bx, PERCENT
        mul bx
        div cx
.done:  mov [cpu_pct], ax
        ret

; btop_list: the processes to show (every record but the idle one and the zombies, which have ended and hold no
; memory), sorted by their ticks since the last sample, the most first (the same: the lower pid first).
;   in:  records, rec_delta
;   out: list_rec, list_delta, list_count; AX, BX, CX, DX, SI, DI, BP changed
btop_list:
        xor di, di                      ; DI = the list's length * 2
        mov bx, records
        xor si, si
        mov cx, [rec_count]
        jcxz .sort
.take:  cmp word [bx + procinfo_t.pid], PROC_IDLE_PID
        je .skip
        cmp byte [bx + procinfo_t.state], 'Z'
        je .skip
        mov [list_rec + di], bx
        mov ax, [rec_delta + si]
        mov [list_delta + di], ax
        add di, 2
.skip:  add bx, procinfo_t_size
        add si, 2
        loop .take
.sort:  mov ax, di
        shr ax, 1
        mov [list_count], ax
        mov si, 2                       ; insertion sort: SI = the entry to place (* 2), DI = the length (* 2)
.next:  cmp si, di
        jae .done
        mov bx, [list_rec + si]         ; BX, DX = the entry
        mov dx, [list_delta + si]
        mov bp, si                      ; BP = where it may go
.move:  test bp, bp
        jz .put
        cmp dx, [list_delta + bp - 2]
        jb .put                         ; fewer ticks than the one before: it stays after it
        ja .shift
        mov ax, [bx + procinfo_t.pid]   ; as many: the lower pid first
        push bx
        mov bx, [list_rec + bp - 2]
        cmp ax, [bx + procinfo_t.pid]
        pop bx
        jae .put
.shift: mov ax, [list_rec + bp - 2]
        mov [list_rec + bp], ax
        mov ax, [list_delta + bp - 2]
        mov [list_delta + bp], ax
        sub bp, 2
        jmp .move
.put:   mov [list_rec + bp], bx
        mov [list_delta + bp], dx
        add si, 2
        jmp .next
.done:  ret

; btop_sel_index: find the selected process in the new list again (by its pid); when it is gone, the one now at
; its place (or the last) is selected. At first none is (pid 0), and the first row is shown selected: the first
; sample with differences selects the busiest process.
;   in:  list_rec, list_count, sel_pid, sel_index
;   out: sel_index, sel_pid; AX, BX, CX, SI changed
btop_sel_index:
        mov cx, [list_count]
        jcxz .empty
        xor si, si
        mov ax, [sel_pid]
.look:  mov bx, [list_rec + si]
        cmp [bx + procinfo_t.pid], ax
        je .found
        add si, 2
        loop .look
        cmp word [total_delta], 0       ; (no ticks measured yet: the busiest is not known, select later)
        je .done
        mov ax, [list_count]            ; gone: the same place, or the last
        dec ax
        cmp [sel_index], ax
        jbe btop_sel_pid
        mov [sel_index], ax
        jmp btop_sel_pid
.found: shr si, 1
        mov [sel_index], si
.done:  ret
.empty: mov word [sel_index], 0
        mov word [sel_pid], 0
        ret

; btop_sel_pid: the selected place's pid, kept so that the selection follows its process.
;   in:  sel_index (in the list)
;   out: sel_pid; AX, BX changed
btop_sel_pid:
        mov bx, [sel_index]
        shl bx, 1
        mov bx, [list_rec + bx]
        mov ax, [bx + procinfo_t.pid]
        mov [sel_pid], ax
        ret

%include "user/btop/draw.inc"
%include "user/btop/rows.inc"
%include "user/libc/libc_shared.inc"
