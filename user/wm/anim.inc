; user/wm/anim.inc: the window manager's animations: outlines that grow, glide and slide, for as long as a clock says.
;
; Job: show WHERE windows go when the layout changes, within what a 286 with a slow VGA can draw (docs/GUI.md,
; "Animation within a 286's budget"). A frame of an animation is never a window's contents (a terminal's cells cost
; a glyph each): it is its OUTLINE, a frame ANIM_LINE pixels thick XORed into the picture that is on the screen.
; XORing it a second time takes it away exactly, so a frame costs two thin frames' bytes (a read and a write each,
; about a thousand for a large window), needs no repaint and leaves every pixel as it was: the save-under copy
; and the windows' pictures stay true. When the last frame is gone the screen is painted as it will stay
; (user/wm/paint.inc), each window once.
;
; TRACKS. An animation is a list of tracks (anim_tracks), each a rectangle that goes FROM one place and size TO
; another; every frame draws each track's rectangle where it is by then. wm_paint_all builds the list from what is
; about to change (anim_track_*) and runs it (anim_run) before it paints:
;   - a window that OPENS grows from the middle of the edge where its split is (a floating window: from its
;     centre) into its place: "windows"; the launcher, a floating window with no title bar, pops in the same way,
;     under its own name: "layers", as Hyprland calls what rofi is;
;   - a window that CLOSES shrinks into its centre: "windows";
;   - the windows that stay but get another place (the tiles closing up, a window made fullscreen) GLIDE from
;     where they are on the screen to where they go: "windowsMove".
; A workspace switch ("workspaces", wm_anim_slide) SLIDES: on a machine that is fast enough (below) the picture
; under the bar is pushed out sideways a few columns at a time (a copy through the latches, the wallpaper painted
; in what it leaves) before the new workspace is painted; else, or when a fullscreen window is in the way, only
; the outlines of the new workspace's windows come in from the side.
;
; BY THE CLOCK, NOT BY FRAMES. An animation has a DURATION in jiffies ("animation = NAME, ONOFF, SPEED": the
; speed in tenths of a second; 100 ms unless a configuration says otherwise). Each frame is drawn where the clock
; says the rectangle is by now, stays for a tick of the timer, and is taken away; the animation ends when the
; duration has passed. So a fast machine shows ten frames in 100 ms and a slow one two or three, and neither takes
; longer. The wait between frames is a poll on /dev/fb0: A KEY ENDS THE ANIMATION AT ONCE (anim_wait), so typing
; is never held up by it.
;
; THE SPEED IS MEASURED (anim_measure, once, when the server first has the screen): how many kilobytes a jiffy the
; machine copies through the latches, in video memory off the screen. The one costly animation, the pushed
; picture of a workspace switch (four copies of up to 36 KB), runs only when that is ANIM_FAST_KB or more; the
; outlines run on any machine.

ANIM_LINE           equ 2               ; an outline's thickness
ANIM_TRACKS         equ WM_MAX_WINDOWS + 1  ; every window, and one that closes
ANIM_DEFAULT_TICKS  equ CONF_WM_ANIM_DS ; an animation lasts a tenth of a second unless a configuration says
ANIM_PROBE_AT       equ SU_BASE         ; anim_measure copies ANIM_PROBE_BYTES from here to just after them, in the
ANIM_PROBE_BYTES    equ 4096            ;   save-under's room (empty at that time)
ANIM_PROBE_TICKS    equ 2               ; for so many jiffies
ANIM_FAST_KB        equ 16              ; kilobytes a jiffy from which the pushed picture is shown
ANIM_FAST_COPIES    equ ANIM_FAST_KB * ANIM_PROBE_TICKS * 1024 / ANIM_PROBE_BYTES

; One track: a rectangle on its way.
struc anim_track_t
    .from       resb rect_t_size
    .to         resb rect_t_size
endstruc

        section .bss
wm_anim_on          resb CONF_WM_ANIMS  ; each animation (CONF_WM_ANIM_*): 1 when it runs,
wm_anim_ticks       resb CONF_WM_ANIMS  ;   and how long it lasts, in jiffies
anim_fast           resb 1              ; 1 when the machine is fast enough for the pushed picture (anim_measure)
anim_measured       resb 1              ; 1 once it has been measured
anim_count          resb 1              ; the tracks in the list
anim_ticks          resb 1              ; how long the list's animation lasts: its longest track's kind
        alignb 2
anim_tracks         resb ANIM_TRACKS * anim_track_t_size
anim_shown          resb ANIM_TRACKS * rect_t_size  ; the frame on the screen: each track's rectangle
anim_gone           resb rect_t_size    ; a window that is closing: where it was (width 0: none)
anim_part           resb rect_t_size    ; a side of an outline
anim_clip           resb rect_t_size    ; the clip rectangle anim_run found
anim_start          resw 1              ; the jiffy an animation started at
anim_step           resw 1              ; anim_run: the jiffies gone by at this frame
anim_done           resw 1              ; wm_anim_slide: the bytes the picture has been pushed so far
anim_poll           resb pollfd_t_size  ; anim_wait's poll: /dev/fb0

        section .text

; anim_defaults: every animation runs, for ANIM_DEFAULT_TICKS jiffies (while animations:enabled says so).
;   in:  nothing
;   out: nothing
anim_defaults:
        push ax
        push cx
        push di
        mov di, wm_anim_on
        mov cx, CONF_WM_ANIMS
        mov al, 1
        rep stosb
        mov cx, CONF_WM_ANIMS           ; (wm_anim_ticks follows)
        mov al, ANIM_DEFAULT_TICKS
        rep stosb
        pop di
        pop cx
        pop ax
        ret

; anim_set: an animation line of the configuration ("animation = windows, 1, 1.5"), as lib/conf_wm_rules.inc read
; it.
;   in:  AL = the animation (CONF_WM_ANIM_*; CONF_WM_ANIMS: all of them), AH = 1 when it runs, CL = its duration in
;        jiffies
;   out: nothing
anim_set:
        push bx
        xor bx, bx
.next:  cmp al, CONF_WM_ANIMS
        je .this
        cmp al, bl
        jne .other
.this:  mov [wm_anim_on + bx], ah
        mov [wm_anim_ticks + bx], cl
.other: inc bx
        cmp bx, CONF_WM_ANIMS
        jb .next
        pop bx
        ret

; anim_kind: does an animation run, and for how long?
;   in:  BX = the animation (CONF_WM_ANIM_*)
;   out: CF clear and CL = its duration in jiffies when it runs; CF set when it does not (animations:enabled is
;        off, or its own line says so)
anim_kind:
        cmp byte [wm_animations], 0
        je .off
        cmp byte [wm_anim_on + bx], 0
        je .off
        mov cl, [wm_anim_ticks + bx]
        clc
        ret
.off:   stc
        ret

; anim_track: add a track to the list: a rectangle from one place to another.
;   in:  SI = where it is now (a rect_t), DI = where it goes, CL = how long its animation lasts
;   out: nothing
anim_track:
        push ax
        push cx
        push si
        push di
        mov al, [anim_count]
        cmp al, ANIM_TRACKS
        jae .done
        cmp cl, [anim_ticks]
        jbe .longest
        mov [anim_ticks], cl
.longest:
        inc byte [anim_count]
        xor ah, ah
        shl ax, 4                       ; anim_track_t is 16 bytes
        add ax, anim_tracks
        push di
        mov di, ax
        mov cx, rect_t_size / 2
        rep movsw                       ; .from,
        pop si
        mov cx, rect_t_size / 2
        rep movsw                       ; then .to
.done:  pop di
        pop si
        pop cx
        pop ax
        ret

; anim_track_move: a window that stays on the screen gets another place: it glides there ("windowsMove").
;   in:  AL = the window, DI = where it is on the screen (its rect_t in wm_painted)
;   out: nothing
anim_track_move:
        push bx
        push cx
        push si
        push di
        mov bx, CONF_WM_ANIM_MOVE
        call anim_kind
        jc .done
        call wm_win
        xchg si, di                     ; SI = from, DI = its record
        add di, wm_win_t.rect
        call anim_track
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; anim_track_open: a window opens: it grows into its place from the middle of the edge where its split is, or
; from its centre when it has no split (alone on its workspace, or floating): "windows"; "layers" for a floating
; window with no title bar, the launcher.
;   in:  AL = the window (laid out)
;   out: nothing
anim_track_open:
        pusha
        call wm_win
        mov bx, CONF_WM_ANIM_WINDOWS
        test byte [si + wm_win_t.flags], WM_WIN_BARE
        jz .kind
        mov bx, CONF_WM_ANIM_LAYERS
.kind:  call anim_kind                  ; CL
        jc .done
        mov ah, [si + wm_win_t.node]
        add si, wm_win_t.rect           ; SI = its place
        mov di, anim_part
        call anim_centre                ; the start: its centre...
        cmp ah, WM_NONE
        je .track
        push di
        mov al, ah
        call wm_node
        mov al, [di + wm_node_t.parent]
        cmp al, WM_NONE
        je .alone
        call wm_node                    ; DI = the split
        mov bx, rect_t.x                ; ...or the middle of the edge on the split's side: x for side by side,
        cmp byte [di + wm_node_t.kind], WM_SPLIT_H
        je .edge
        mov bx, rect_t.y                ; y for one above the other
.edge:  mov dx, [si + bx]               ; the second half grows from its start,
        cmp [di + wm_node_t.b], ah
        je .from
        add dx, [si + bx + rect_t.w - rect_t.x]     ; the first from its end
.from:  pop di
        mov [di + bx], dx
        jmp .track
.alone: pop di
.track: xchg si, di                     ; from the point, to its place
        call anim_track
.done:  popa
        ret

; anim_centre: a rectangle's centre, as a rectangle of no size.
;   in:  SI = the rect_t, DI = a rect_t for the point
;   out: nothing
anim_centre:
        push ax
        mov ax, [si + rect_t.w]
        sar ax, 1
        add ax, [si + rect_t.x]
        mov [di + rect_t.x], ax
        mov ax, [si + rect_t.h]
        sar ax, 1
        add ax, [si + rect_t.y]
        mov [di + rect_t.y], ax
        mov word [di + rect_t.w], 0
        mov word [di + rect_t.h], 0
        pop ax
        ret

; anim_closing: a window is about to close: when it is on the screen, note where, so that the next painting shows
; it shrinking away (anim_track_close).
;   in:  AL = the window
;   out: nothing
anim_closing:
        push si
        push di
        mov word [anim_gone + rect_t.w], 0
        call wm_visible
        jc .done
        call wm_win
        add si, wm_win_t.rect
        mov di, anim_gone
        call wm_rect_copy
.done:  pop di
        pop si
        ret

; anim_track_close: the window anim_closing noted shrinks into its centre ("windows").
;   in:  anim_gone
;   out: nothing
anim_track_close:
        cmp word [anim_gone + rect_t.w], 0
        je .none
        push bx
        push cx
        push si
        push di
        mov bx, CONF_WM_ANIM_WINDOWS
        call anim_kind
        jc .done
        mov si, anim_gone
        mov di, anim_part
        call anim_centre
        call anim_track
.done:  mov word [anim_gone + rect_t.w], 0
        pop di
        pop si
        pop cx
        pop bx
.none:  ret

; anim_open: show a window growing into its place now (a floating window opening over a workspace that stays as
; it is: nothing else moves).
;   in:  AL = the window
;   out: nothing
anim_open:
        call anim_track_open
; anim_run: play the tracks gathered (the file's header, BY THE CLOCK), and empty the list.
;   in:  anim_tracks, anim_count, anim_ticks; the cursor held off (vt_freeze)
;   out: nothing
anim_run:
        cmp byte [anim_count], 0
        je .none
        pusha
        mov si, draw_clip
        mov di, anim_clip
        mov cx, rect_t_size / 2
        rep movsw
        call draw_clip_screen
        call wm_jiffies
        mov ax, [wm_now]
        dec ax                          ; (as if a jiffy had passed: the first frame is a step on its way, not
        mov [anim_start], ax            ; the rectangle where it is, where it would only rub its border out)
.frame: call wm_jiffies
        mov ax, [wm_now]
        sub ax, [anim_start]
        mov bl, [anim_ticks]
        xor bh, bh
        cmp ax, bx
        jae .end                        ; its time is up
        mov [anim_step], ax
        call .place
        call .draw
        call anim_wait
        pushf
        call .draw                      ; (the same rectangles again: gone)
        popf
        jnc .frame
.end:   mov byte [anim_count], 0
        mov byte [anim_ticks], 0
        mov si, anim_clip
        call draw_set_clip
        popa
.none:  ret
.place:                                 ; anim_shown = each track's rectangle anim_step jiffies of BX on its way
        mov cl, [anim_count]
        xor ch, ch
        mov si, anim_tracks
        mov di, anim_shown
.track: push cx
        mov cx, rect_t_size / 2
.field: mov ax, [si + anim_track_t.to]
        sub ax, [si + anim_track_t.from]
        imul word [anim_step]
        idiv bx                         ; (to - from) * step / ticks: a difference of at most 640 times 50
        add ax, [si + anim_track_t.from]
        stosw
        add si, 2
        loop .field
        add si, anim_track_t_size - rect_t_size
        pop cx
        loop .track
        ret
.draw:  PROF_BEGIN PROF_ANIM
        mov cl, [anim_count]
        xor ch, ch
        mov si, anim_shown
.each:  call anim_outline
        add si, rect_t_size
        loop .each
        PROF_END PROF_ANIM
        ret

; anim_wait: a frame's time: until the timer's next tick, or until something waits at /dev/fb0 (a key, the screen
; wanted back), which ends the animation.
;   in:  nothing
;   out: CF set when the animation is to end now; CF clear to go on
anim_wait:
        push ax
        push bx
        push cx
        push dx
        mov ax, [wm_fb]
        mov [anim_poll + pollfd_t.fd], ax
        mov word [anim_poll + pollfd_t.fd + 2], 0
        mov word [anim_poll + pollfd_t.events], POLLIN
        mov word [anim_poll + pollfd_t.revents], 0
        mov bx, anim_poll
        mov cx, 1
        mov dx, WM_MSEC_PER_JIFFY
        mov ax, SYS_poll
        int SYSCALL_VECTOR
        test word [anim_poll + pollfd_t.revents], POLLIN
        pop dx
        pop cx
        pop bx
        pop ax
        jz .on                          ; (TEST clears CF)
        stc
.on:    ret

; anim_outline: XOR a rectangle's outline into the picture, ANIM_LINE pixels thick, clipped to the screen: drawn
; once it shows, drawn again it is gone. The colour XORed is the accent's, so over the windows' black it is the
; accent itself.
;   in:  SI = a rect_t (one too small to have an inside draws nothing)
;   out: nothing
anim_outline:
        pusha
        cmp word [si + rect_t.w], ANIM_LINE * 2
        jle .done
        cmp word [si + rect_t.h], ANIM_LINE * 2
        jle .done
        mov dx, VGA_GC_INDEX
        mov ax, (GC_FUNCTION_XOR << 8) | GC_FUNCTION
        out dx, ax
        mov word [shade_masks], 0xFFFF  ; every pixel, on every scan line
        mov di, anim_part
        mov ax, [si + rect_t.x]         ; the top: x, y, w, the line's thickness
        mov [di + rect_t.x], ax
        mov bx, [si + rect_t.y]
        mov [di + rect_t.y], bx
        mov ax, [si + rect_t.w]
        mov [di + rect_t.w], ax
        mov word [di + rect_t.h], ANIM_LINE
        call .side
        mov ax, bx                      ; the bottom
        add ax, [si + rect_t.h]
        sub ax, ANIM_LINE
        mov [di + rect_t.y], ax
        call .side
        add bx, ANIM_LINE               ; the left side, between the two
        mov [di + rect_t.y], bx
        mov word [di + rect_t.w], ANIM_LINE
        mov ax, [si + rect_t.h]
        sub ax, ANIM_LINE * 2
        mov [di + rect_t.h], ax
        call .side
        mov ax, [si + rect_t.x]         ; the right side
        add ax, [si + rect_t.w]
        sub ax, ANIM_LINE
        mov [di + rect_t.x], ax
        call .side
        mov dx, VGA_GC_INDEX
        mov ax, GC_FUNCTION             ; (AH = 0: replace again)
        out dx, ax
.done:  popa
        ret
.side:  push si
        mov si, di
        call draw_clipped
        jc .out
        mov ah, [wm_col_active]
        call shade_box
.out:   pop si
        ret

; wm_anim_slide: a workspace switch's animation (the file's header): the picture under the bar pushed out
; sideways, or the new workspace's windows' outlines coming in. To a higher number everything moves left.
;   in:  DL = the old workspace, DH = the new one (laid out; the screen still shows the old one)
;   out: nothing
wm_anim_slide:
        pusha
        mov bx, CONF_WM_ANIM_WORKSPACES
        call anim_kind                  ; CL = its duration
        jc .done
        cmp byte [anim_fast], 0
        je .outlines
        xor bh, bh
        mov bl, dl
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .outlines                   ; (a fullscreen window covers the bar: no picture under it to push)
        mov bl, dh
        cmp byte [wm_ws_full + bx], WM_NONE
        jne .outlines
        call anim_push
        jmp .done
.outlines:
        xor al, al                      ; each window of the new workspace: from a screen's width to the side
.win:   call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        cmp [si + wm_win_t.ws], dh
        jne .next
        call wm_visible
        jc .next
        add si, wm_win_t.rect
        mov di, anim_part
        call wm_rect_copy
        mov bx, GFX_WIDTH
        cmp dh, dl
        ja .side
        neg bx
.side:  add [di + rect_t.x], bx
        xchg si, di
        call anim_track
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .win
        call anim_run
.done:  popa
        ret

; anim_push: push the picture under the bar out sideways, a few columns of bytes at a time, as far as the clock
; says each time, and paint the wallpaper in what it leaves; nothing on the screen is a window's any more after it.
;   in:  DL = the old workspace, DH = the new one, CL = the duration in jiffies
;   out: nothing
anim_push:
        pusha
        call cur_hide                   ; (the pointer's arrow is not pushed along)
        call wm_paint_forget
        xor ch, ch
        mov bp, cx                      ; BP = the duration
        mov word [anim_done], 0
        call wm_jiffies
        mov ax, [wm_now]
        mov [anim_start], ax
.step:  call anim_wait
        jc .done
        call wm_jiffies
        mov ax, [wm_now]
        sub ax, [anim_start]
        cmp ax, bp
        jae .done
        mov cx, GFX_LINE_BYTES
        push dx
        mul cx
        div bp                          ; AX = the bytes it should have gone by now
        pop dx
        mov cx, ax
        sub cx, [anim_done]             ; CX = the bytes to push it now
        jle .step
        PROF_BEGIN PROF_ANIM
        mov [anim_done], ax
        mov word [anim_part + rect_t.y], WM_BAR_HEIGHT
        mov word [anim_part + rect_t.h], GFX_HEIGHT - WM_BAR_HEIGHT
        mov ax, cx
        shl ax, DRAW_BYTE_SHIFT
        mov [anim_part + rect_t.w], ax  ; what it leaves: so many pixels wide,
        mov bx, GFX_LINE_BYTES
        sub bx, cx                      ; BX = the bytes of each line that stay on the screen
        cmp dh, dl
        ja .left
        mov word [anim_part + rect_t.x], 0      ; at the left when the picture goes right
        mov si, WM_BAR_HEIGHT * GFX_LINE_BYTES + GFX_LINE_BYTES - 1
        mov di, si
        sub si, cx
        mov cx, bx
        call anim_copy_back
        jmp .paint
.left:  mov ax, bx
        shl ax, DRAW_BYTE_SHIFT
        mov [anim_part + rect_t.x], ax          ; at the right when it goes left
        mov di, WM_BAR_HEIGHT * GFX_LINE_BYTES
        mov si, di
        add si, cx
        mov cx, bx
        push dx
        mov dx, GFX_HEIGHT - WM_BAR_HEIGHT
        call gfx_copy_box
        pop dx
.paint: mov si, anim_part
        call wallpaper_paint
        PROF_END PROF_ANIM
        jmp .step
.done:  popa
        ret

; anim_copy_back: move the lines under the bar to the right: each line's bytes copied from its end backwards
; through the latches (write mode 1), as the source and the destination overlap that way round.
;   in:  SI = the last byte to copy of the first line, DI = where it goes, CX = the bytes a line
;   out: nothing
anim_copy_back:
        PROF_VIDEO PROF_COPIES, cx, GFX_HEIGHT - WM_BAR_HEIGHT
        pusha
        push ds
        push es
        mov ah, GC_MODE_WRITE1
        call gfx_set_mode
        mov es, [vga_planes]
        mov ax, es
        mov ds, ax
        mov dx, GFX_HEIGHT - WM_BAR_HEIGHT
        mov bx, cx
        std
.line:  mov cx, bx
        rep movsb
        add si, bx
        add di, bx
        add si, GFX_LINE_BYTES
        add di, GFX_LINE_BYTES
        dec dx
        jnz .line
        cld
        pop es
        pop ds
        popa
        ret

; anim_measure: how fast is this machine's video memory (the file's header, THE SPEED IS MEASURED)? Copies of
; ANIM_PROBE_BYTES through the latches, off the screen, counted for ANIM_PROBE_TICKS jiffies from a tick's start.
;   in:  nothing (the server has the screen; the save-under's room holds nothing)
;   out: nothing (anim_fast)
anim_measure:
        cmp byte [anim_measured], 0
        jne .known
        pusha
        mov byte [anim_measured], 1
        call su_drop
        call wm_jiffies
        mov bx, [wm_now]
.edge:  call wm_jiffies                 ; to the start of a tick
        cmp bx, [wm_now]
        je .edge
        mov bx, [wm_now]
        xor bp, bp                      ; BP = the copies made
.copy:  mov si, ANIM_PROBE_AT
        mov di, ANIM_PROBE_AT + ANIM_PROBE_BYTES
        mov cx, GFX_LINE_BYTES
        mov dx, ANIM_PROBE_BYTES / GFX_LINE_BYTES
        call gfx_copy_box
        inc bp
        cmp bp, ANIM_FAST_COPIES
        jae .fast                       ; fast enough already
        call wm_jiffies
        mov ax, [wm_now]
        sub ax, bx
        cmp ax, ANIM_PROBE_TICKS
        jb .copy
        jmp .done
.fast:  mov byte [anim_fast], 1
.done:  popa
.known: ret
