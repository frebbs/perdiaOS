; user/bin/demo.asm: /apps/bin/demo, the tour: perdiaOS shows itself by running its programs, a scene at a time.
;
; Job: a terminal program that runs the other applications one scene after another, each scene on a workspace of
; its own, and closes each application when its scene is over, so its memory is given back. Its own window is the
; NARRATION: a coloured title and a few lines saying what is shown and what to notice, written for someone learning
; how a PC and an operating system work. The scenes (the table "scenes" below):
;   1. workspace 2: the title, and /bin/fetch run in the tour's own terminal (the machine at a glance);
;   2. workspace 3: /bin/life beside the narration, ending by itself ("life N": N generations);
;   3. workspace 4: /bin/mandel, integer arithmetic on a 286 ("mandel S": S seconds after the drawing is done);
;   4. workspace 5: /bin/snake playing by itself ("snake -d S");
;   5. workspace 6: btop, life and mandel at once: the CPU shared between three processes ("btop S" ends last);
;   6. workspace 1: the end, and the free memory at the start and at the end.
; Decided 2026-12-07: the first scene is on workspace 2, not 1: workspace 1 holds the console's shell window, which
; would halve the tour's window, and fetch's lines are 70 columns wide. The tour ends on workspace 1, where it began.
;
; HOW A SCENE RUNS. The tour moves its own window to the scene's workspace with ioctl(0, VT_WMWORKSPACE, n), not
; silent, so the screen follows (user/wm/rules.inc). That works only for a window opened for a command (the
; launcher's, from the manifest /usr/share/apps/tour.app, or an exec bind); typed in a shell's window the call fails
; (EINVAL) and the tour stays where it is. It clears the screen (ESC [ 2 J), prints the narration and the free memory
; (sysinfo: free memory below and above 1 MB, in KB), then starts the scene's programs as a shell does: fork, and
; execve in the child. A child is not its terminal's session leader, so a graphical program opens a NEW window beside
; the tour's (user/wm/window.inc, win_takeover) instead of taking the tour's window over: each scene is the
; narration and the applications, tiled side by side. The tour polls for their ends (wait4 with WNOHANG, every
; quarter of a second); a scene's GUARD is the most it waits: then every child still running is sent SIGTERM, and
; SIGKILL two seconds later. Once all have ended the free memory is printed again: each program's block is free
; again (docs/PROCESSES.md). The memory "while they run" is taken just after the last one started.
;
; CTRL+C. The children stay in the tour's process group, which is the terminal's foreground group, so Ctrl+C typed
; in the tour's window sends SIGINT to the tour and to every program of the scene: all end (SIGINT's default action),
; and the kernel closes their windows. The tour's window then holds until a key, as any window does whose program
; was not the command it was opened for (kernel/syscall/tty_session.inc).
;
; "demo -f" (fast) runs every scene in a few seconds (the arguments of the "_fast" commands, and short pauses), for
; the tests and for recording; plain "demo" is paced for a person, about three minutes on a 286 (mandel's scenes wait
; for mandel to finish its drawing, which takes as long as the CPU needs). The narration's lines are at most 36
; columns, so they fit the tour's window when an application takes half the screen.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC fork, execve, _exit, wait4, kill, ioctl, sysinfo, nanosleep, puts, put_udec32, complain, \
                    str_equal_nocase

        cpu 286

DEMO_CHILDREN       equ 4               ; programs running at once in a scene, at most
DEMO_NAP_NS         equ 250000000       ; the poll's nap: a quarter of a second, in nanoseconds
DEMO_GRACE          equ 8               ; quarters between SIGTERM and SIGKILL
DEMO_STAGGER        equ 4               ; quarters between two programs started (paced)
DEMO_FAST_STAGGER   equ 2               ;   (fast)
DEMO_FAST_READ      equ 4               ; quarters to read the narration before the programs start (fast)
DEMO_FAST_AFTER     equ 4               ; quarters after the programs have ended (fast)
DEMO_FAST_GUARD     equ 120             ; the most a scene waits for its programs (fast): 30 seconds
DEMO_MEMORY_WIDTH   equ 5               ; the KB's column
EXIT_CANNOT_RUN     equ 127             ; a child whose program could not be run (as the shell's)
EXIT_USAGE          equ 2
ESC                 equ 27

; A scene: where it is, what it says, what it runs, and how long it waits.
struc scene_t
    .workspace  resw 1                  ; 1-9
    .text       resw 1                  ; the narration (title included)
    .commands   resw 1                  ; the programs, paced: a list of command records, ending with 0
    .fast       resw 1                  ; the programs with -f
    .guard      resw 1                  ; quarters before the programs still running are sent SIGTERM (paced)
    .read       resw 1                  ; quarters before the programs start (paced)
    .after      resw 1                  ; quarters after they have ended (paced)
    .memory     resw 1                  ; 1: say the free memory before, during and after
endstruc

; A command record: the program's path, then its argv (the names of the strings), ending with 0.
%macro COMMAND 1-*
        dw %{1:-1}, 0
%endmacro

%include "user/demo/scenes.inc"         ; the narration, the commands and the scenes table

        section .rodata
demo_name           db "demo", 0
demo_usage          db "usage: demo [-f]", 13, 10, 0
demo_fast_flag      db "-f", 0
demo_clear          db ESC, "[2J", ESC, "[H", 0
demo_free_before    db 13, 10, "Free memory before: ", 0
demo_free_during    db 13, 10, "  while they run:   ", 0
demo_free_after     db 13, 10, "  after they end:   ", 0
demo_free_start     db 13, 10, "Free at the start:  ", 0
demo_free_end       db 13, 10, "Free at the end:    ", 0
demo_kb             db " KB", 0
demo_all_back       db 13, 10, 13, 10, "All of it was given back.", 13, 10, 0
demo_not_back       db 13, 10, 13, 10, "Not all of it came back.", 13, 10, 0
demo_nap            dd 0, DEMO_NAP_NS   ; a struct timespec

        section .bss
fast                resb 1              ; 1 with -f
children            resw DEMO_CHILDREN  ; the pids of the scene's programs still running (0: a free entry)
live                resw 1              ; how many
guard               resw 1              ; quarters left before the next signal
signals_sent        resw 1              ; 0, then 1 after SIGTERM, 2 after SIGKILL
wait_status         resw 2              ; wait4's int
info                resb sysinfo_t_size
free_start          resw 2              ; the free memory before the first scene, in KB
scene_free          resw 2              ; before this scene

        section .text

; main: read the argument, then play the scenes in order and end on the last.
;   in:  CX = argc, SI = argv
;   out: AX = 0; EXIT_USAGE for a wrong argument
main:
        cmp cx, 2
        jb .play
        ja .usage
        mov si, [si + 2]                ; argv[1]
        mov di, demo_fast_flag
        call str_equal_nocase
        jc .usage
        mov byte [fast], 1
.play:  call free_memory
        mov [free_start], ax
        mov [free_start + 2], dx
        mov bx, scenes
.scene: cmp word [bx + scene_t.workspace], 0
        je .end
        call run_scene
        add bx, scene_t_size
        jmp .scene
.end:   call the_end
        xor ax, ax
        ret
.usage: mov si, demo_usage
        call puts
        mov ax, EXIT_USAGE
        ret

; run_scene: one scene: its workspace, its narration, its programs started and waited for, the memory around them.
;   in:  BX = the scene (a scene_t)
;   out: nothing
run_scene:
        push ax
        push bx
        push cx
        push dx
        push si
        mov dx, [bx + scene_t.workspace]
        call go_to_workspace
        mov si, demo_clear
        call puts
        mov si, [bx + scene_t.text]
        call puts
        cmp word [bx + scene_t.memory], 0
        je .read
        call free_memory
        mov [scene_free], ax
        mov [scene_free + 2], dx
        mov si, demo_free_before
        call say_memory
.read:  mov cx, [bx + scene_t.read]
        mov si, [bx + scene_t.commands]
        mov ax, [bx + scene_t.guard]
        cmp byte [fast], 0
        je .paced
        mov cx, DEMO_FAST_READ
        mov si, [bx + scene_t.fast]
        mov ax, DEMO_FAST_GUARD
.paced: mov [guard], ax
        call pause
        call start_all                  ; (SI = the commands)
        cmp word [bx + scene_t.memory], 0
        je .wait
        call free_memory
        mov si, demo_free_during
        call say_memory
.wait:  call wait_all
        cmp word [bx + scene_t.memory], 0
        je .after
        call free_memory
        mov si, demo_free_after
        call say_memory
.after: mov cx, [bx + scene_t.after]
        cmp byte [fast], 0
        je .last
        mov cx, DEMO_FAST_AFTER
.last:  call pause
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; the_end: the last words: the free memory at the start and now, and whether all of it came back.
;   in:  nothing
;   out: nothing
the_end:
        push ax
        push bx
        push cx
        push dx
        push si
        mov dx, DEMO_END_WORKSPACE
        call go_to_workspace
        mov si, demo_clear
        call puts
        mov si, text_end
        call puts
        mov ax, [free_start]
        mov dx, [free_start + 2]
        mov si, demo_free_start
        call say_memory
        call free_memory
        mov si, demo_free_end
        call say_memory
        mov si, demo_all_back
        cmp ax, [free_start]
        jne .lost
        cmp dx, [free_start + 2]
        je .say
.lost:  mov si, demo_not_back
.say:   call puts
        mov si, text_end_more
        call puts
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; go_to_workspace: move the tour's window to a workspace, and show it (an error, in a shell's window, changes nothing).
;   in:  DX = the workspace (1-9)
;   out: nothing
go_to_workspace:
        push ax
        push bx
        push cx
        mov bx, STDIN
        mov cx, VT_WMWORKSPACE
        call ioctl
        pop cx
        pop bx
        pop ax
        ret

; start_all: start a scene's programs, a pause between two so their windows open in order.
;   in:  SI = the list of command records (ending with 0)
;   out: nothing
start_all:
        push bx
        push cx
        push si
.next:  mov bx, [si]
        test bx, bx
        jz .done
        call start
        add si, 2
        cmp word [si], 0
        je .done                        ; (no pause after the last)
        mov cx, DEMO_STAGGER
        cmp byte [fast], 0
        je .pause
        mov cx, DEMO_FAST_STAGGER
.pause: call pause
        jmp .next
.done:  pop si
        pop cx
        pop bx
        ret

; start: run one program in a child process (fork, then execve in the child), and note its pid.
;   in:  BX = its command record
;   out: nothing (a fork that fails is said so, and the scene goes on without it)
start:
        push ax
        push cx
        push dx
        push si
        push di
        call fork
        jc .failed
        test ax, ax
        jz .child
        mov si, children                ; the parent: keep the pid in a free entry
        mov cx, DEMO_CHILDREN
.find:  cmp word [si], 0
        je .keep
        add si, 2
        loop .find
        jmp .done                       ; (the table is full: not waited for by name; wait4 still collects it)
.keep:  mov [si], ax
        inc word [live]
        jmp .done
.failed:
        mov si, [bx + 2]                ; argv[0]
        mov di, demo_name
        call complain
.done:  pop di
        pop si
        pop dx
        pop cx
        pop ax
        ret
.child: mov cx, bx
        add cx, 2                       ; CX = argv
        mov bx, [bx]                    ; BX = the path
        mov dx, [environ]
        call execve                     ; back only when it failed
        mov si, bx
        mov di, demo_name
        call complain
        mov bx, EXIT_CANNOT_RUN
        call _exit

; wait_all: wait until the scene's programs have all ended; past the guard, send SIGTERM, and then SIGKILL.
;   in:  guard = quarters before the first signal
;   out: nothing
wait_all:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        mov word [signals_sent], 0
.poll:  cmp word [live], 0
        je .done
        mov bx, -1
        mov cx, wait_status
        mov dx, WNOHANG
        xor si, si
        call wait4
        jc .gone                        ; ECHILD: no child is left
        test ax, ax
        jz .running
        call forget
        jmp .poll
.running:
        dec word [guard]
        jnz .nap
        mov cx, SIGTERM
        cmp word [signals_sent], 0
        je .signal
        mov cx, SIGKILL
.signal:
        call signal_all
        inc word [signals_sent]
        mov word [guard], DEMO_GRACE
.nap:   mov cx, 1
        call pause
        jmp .poll
.gone:  mov word [live], 0              ; (the table forgets them all)
        mov di, children
        mov cx, DEMO_CHILDREN
        xor ax, ax
        rep stosw
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; forget: take an ended child out of the table.
;   in:  AX = its pid
;   out: nothing
forget:
        push cx
        push si
        mov si, children
        mov cx, DEMO_CHILDREN
.find:  cmp [si], ax
        je .found
        add si, 2
        loop .find
        jmp .done                       ; (one the table did not hold)
.found: mov word [si], 0
        dec word [live]
.done:  pop si
        pop cx
        ret

; signal_all: send a signal to every child still running.
;   in:  CX = the signal
;   out: nothing
signal_all:
        push ax
        push bx
        push dx
        push si
        mov si, children
        mov dx, DEMO_CHILDREN
.next:  mov bx, [si]
        test bx, bx
        jz .skip
        call kill
.skip:  add si, 2
        dec dx
        jnz .next
        pop si
        pop dx
        pop bx
        pop ax
        ret

; pause: sleep for a number of quarters of a second.
;   in:  CX = the quarters (0: none)
;   out: nothing
pause:
        jcxz .done
        push ax
        push bx
        push cx
.nap:   mov bx, demo_nap
        push cx
        xor cx, cx
        call nanosleep
        pop cx
        loop .nap
        pop cx
        pop bx
        pop ax
.done:  ret

; free_memory: the memory free now, below 1 MB and above it together.
;   in:  nothing
;   out: DX:AX = the KB free
free_memory:
        push bx
        mov bx, info
        call sysinfo
        mov ax, [info + sysinfo_t.freeram]
        mov dx, [info + sysinfo_t.freeram + 2]
        add ax, [info + sysinfo_t.freehigh]
        adc dx, [info + sysinfo_t.freehigh + 2]
        pop bx
        ret

; say_memory: a line of the memory: its label, the KB in a column, " KB".
;   in:  SI = the label (it starts with the new line), DX:AX = the KB
;   out: nothing
say_memory:
        push cx
        push si
        call puts
        mov cx, DEMO_MEMORY_WIDTH
        call put_udec32
        mov si, demo_kb
        call puts
        pop si
        pop cx
        ret

%include "user/libc/libc_shared.inc"
