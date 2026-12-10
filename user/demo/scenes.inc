; user/demo/scenes.inc: /bin/demo's scenes: the narration, the programs each scene runs, and how long it waits.
;
; Job: the tour's script (user/bin/demo.asm says how a scene is played). Each scene is a record of the table
; "scenes", in the order played; a workspace of 0 ends it, and the_end then shows DEMO_END_WORKSPACE. The narration
; is printed as it is: ESC [ ... m sequences colour it (kernel/ansi.inc: 1;36 bright cyan, 1;33 yellow, 0 normal),
; and every line is at most 36 columns, the width of the tour's window beside an application (a half screen).
; A command is the program's path and its argv (COMMAND path, argv0, argv1 ...). Each paced command ends by itself
; (life after its generations at four a second, mandel some seconds after its drawing, snake -d and btop after their
; seconds); the scene's guard, in quarters of a second, is only the most the tour waits before it ends them. The
; _fast commands are -f's: a few seconds each, for the tests.

DEMO_END_WORKSPACE  equ 1               ; the tour ends where it began
DEMO_LIFE_GUARD     equ 240             ; quarters: 60 seconds (life 120 takes 30)
DEMO_MANDEL_GUARD   equ 960             ;   4 minutes: a 286 draws a picture in seconds to a minute
DEMO_SNAKE_GUARD    equ 160             ;   40 seconds (snake -d 25)
DEMO_TOGETHER_GUARD equ 480             ;   2 minutes (btop 60, the last to end)

        section .rodata
; The paths and arguments.
path_fetch          db "/apps/bin/fetch", 0
path_life           db "/apps/bin/life", 0
path_mandel         db "/apps/bin/mandel", 0
path_snake          db "/apps/bin/snake", 0
path_btop           db "/bin/btop", 0
arg_fetch           db "fetch", 0
arg_life            db "life", 0
arg_mandel          db "mandel", 0
arg_snake           db "snake", 0
arg_btop            db "btop", 0
arg_demo            db "-d", 0
arg_life_alone      db "120", 0         ; generations: 30 seconds
arg_life_together   db "160", 0         ;   40 seconds
arg_life_fast       db "8", 0           ;   2 seconds
arg_life_fast_2     db "16", 0          ;   4 seconds
arg_mandel_wait     db "4", 0           ; seconds after the drawing
arg_mandel_fast     db "1", 0
arg_snake_time      db "25", 0          ; seconds
arg_snake_fast      db "3", 0
arg_btop_time       db "60", 0          ; seconds: longer than life's 40 and mandel's drawing
arg_btop_fast       db "8", 0

cmd_fetch:          COMMAND path_fetch, arg_fetch
cmd_life:           COMMAND path_life, arg_life, arg_life_alone
cmd_life_fast:      COMMAND path_life, arg_life, arg_life_fast
cmd_life_2:         COMMAND path_life, arg_life, arg_life_together
cmd_life_fast_2:    COMMAND path_life, arg_life, arg_life_fast_2
cmd_mandel:         COMMAND path_mandel, arg_mandel, arg_mandel_wait
cmd_mandel_fast:    COMMAND path_mandel, arg_mandel, arg_mandel_fast
cmd_snake:          COMMAND path_snake, arg_snake, arg_demo, arg_snake_time
cmd_snake_fast:     COMMAND path_snake, arg_snake, arg_demo, arg_snake_fast
cmd_btop:           COMMAND path_btop, arg_btop, arg_btop_time
cmd_btop_fast:      COMMAND path_btop, arg_btop, arg_btop_fast

; The scenes' programs, each list ending with 0.
run_intro           dw cmd_fetch, 0
run_life            dw cmd_life, 0
run_life_fast       dw cmd_life_fast, 0
run_mandel          dw cmd_mandel, 0
run_mandel_fast     dw cmd_mandel_fast, 0
run_snake           dw cmd_snake, 0
run_snake_fast      dw cmd_snake_fast, 0
run_together        dw cmd_btop, cmd_life_2, cmd_mandel, 0
run_together_fast   dw cmd_btop_fast, cmd_life_fast_2, cmd_mandel_fast, 0

; The narration. A title, then lines of at most 36 columns.
text_intro          db ESC, "[1;36mperdiaOS tour", ESC, "[0m", 13, 10, 13, 10
                    db "perdiaOS is a small system for the", 13, 10
                    db "PCs of the 286's time. This tour", 13, 10
                    db "runs its programs, each in a window", 13, 10
                    db "of its own, and closes each when", 13, 10
                    db "its scene is over.", 13, 10, 13, 10
                    db ESC, "[1;33mFirst, the machine (/bin/fetch):", ESC, "[0m", 13, 10, 13, 10, 0
text_life           db ESC, "[1;36mScene 2: the Game of Life", ESC, "[0m", 13, 10, 13, 10
                    db "A cell lives on with two or three", 13, 10
                    db "live neighbours, and is born with", 13, 10
                    db "three. life draws only the", 13, 10
                    db "cells that change, so a 286 keeps", 13, 10
                    db "up: notice the glider gun at the", 13, 10
                    db "top left.", 13, 10, 0
text_mandel         db ESC, "[1;36mScene 3: the Mandelbrot set", ESC, "[0m", 13, 10, 13, 10
                    db "The 286 has no floating point, so", 13, 10
                    db "mandel counts in 1/8192ths:", 13, 10
                    db "every step is a 16-bit integer", 13, 10
                    db "multiply (IMUL). Coarse blocks come", 13, 10
                    db "first, then finer ones, so a slow", 13, 10
                    db "CPU shows a picture at once.", 13, 10, 0
text_snake          db ESC, "[1;36mScene 4: Snake", ESC, "[0m", 13, 10, 13, 10
                    db "The computer plays: it steers to", 13, 10
                    db "the food and away from the walls.", 13, 10
                    db "The window's timer paces the steps,", 13, 10
                    db "and the program sleeps in between.", 13, 10, 0
text_together       db ESC, "[1;36mScene 5: multitasking", ESC, "[0m", 13, 10, 13, 10
                    db "btop, life and mandel run at once.", 13, 10
                    db "The timer interrupts the CPU 100", 13, 10
                    db "times a second, and the kernel", 13, 10
                    db "gives it to the next process: btop", 13, 10
                    db "shows each one's share. Each ends", 13, 10
                    db "by itself, btop last.", 13, 10, 0
text_end            db ESC, "[1;36mThe end", ESC, "[0m", 13, 10, 13, 10
                    db "Each program had a block of memory", 13, 10
                    db "of its own, just its size, and gave", 13, 10
                    db "it back when it ended.", 13, 10, 0
text_end_more       db 13, 10, "Alt+R starts any of them again.", 13, 10, 0

; The scenes, in the order played.
scenes:
        istruc scene_t
            at scene_t.workspace, dw 2
            at scene_t.text,      dw text_intro
            at scene_t.commands,  dw run_intro
            at scene_t.fast,      dw run_intro
            at scene_t.guard,     dw DEMO_LIFE_GUARD
            at scene_t.read,      dw 12
            at scene_t.after,     dw 48
            at scene_t.memory,    dw 0
        iend
        istruc scene_t
            at scene_t.workspace, dw 3
            at scene_t.text,      dw text_life
            at scene_t.commands,  dw run_life
            at scene_t.fast,      dw run_life_fast
            at scene_t.guard,     dw DEMO_LIFE_GUARD
            at scene_t.read,      dw 16
            at scene_t.after,     dw 16
            at scene_t.memory,    dw 1
        iend
        istruc scene_t
            at scene_t.workspace, dw 4
            at scene_t.text,      dw text_mandel
            at scene_t.commands,  dw run_mandel
            at scene_t.fast,      dw run_mandel_fast
            at scene_t.guard,     dw DEMO_MANDEL_GUARD
            at scene_t.read,      dw 16
            at scene_t.after,     dw 16
            at scene_t.memory,    dw 1
        iend
        istruc scene_t
            at scene_t.workspace, dw 5
            at scene_t.text,      dw text_snake
            at scene_t.commands,  dw run_snake
            at scene_t.fast,      dw run_snake_fast
            at scene_t.guard,     dw DEMO_SNAKE_GUARD
            at scene_t.read,      dw 12
            at scene_t.after,     dw 16
            at scene_t.memory,    dw 1
        iend
        istruc scene_t
            at scene_t.workspace, dw 6
            at scene_t.text,      dw text_together
            at scene_t.commands,  dw run_together
            at scene_t.fast,      dw run_together_fast
            at scene_t.guard,     dw DEMO_TOGETHER_GUARD
            at scene_t.read,      dw 16
            at scene_t.after,     dw 16
            at scene_t.memory,    dw 1
        iend
        dw 0                            ; (the end of the table: a workspace of 0)
