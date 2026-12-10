; user/wm/bar.inc: the window manager's top bar, in the manner of Waybar: pills floating on the wallpaper.
;
; Job: draw the bar across the top of the window manager's screen, WM_BAR_HEIGHT scan lines of wallpaper with PILLS
; on it: rounded islands in the theme's background colour, 16 scan lines tall (a line of text), 2 from the top. On
; the left the nine WORKSPACES in one pill: the one shown on a pill of its own in col.active_border (the accent),
; the others bright when they hold a window and dim when empty. In the middle the focused window's TITLE: a
; terminal's name and the program in its foreground ("tty2 - sh", "tty3 - ls": user/wm/term.inc finds it for each
; terminal, vt_t.program), or a graphical window's own title. On the right the MODULES, each a pill with an icon
; (user/wm/modules.inc: the CPU's use, the memory used, the date, the time; "bar:modules" lists them). A
; fullscreen window covers the bar, which is then not drawn.
;
; A PILL is a rectangle of whole cells whose two ends are half circles of radius 8: one cell each, in which each of
; the 16 rows loses some pixels at its end (wm_bar_runs: 5, 3, 2, 1, 1, then none). Text is drawn in the cells
; between the ends, opaque, on the pill's colour, so text can be drawn again over itself with nothing rubbed out
; first. A module's icon sits in the left end's cell: the cell is drawn like any other and its corner pixels are
; then given back to the wallpaper (bar_cut_left).
;
; ONLY WHAT CHANGED IS DRAWN. The bar remembers what it shows (each workspace's state, the title and its pill, each
; module's text: wm_bar_valid says whether those memories are true). wm_bar_paint, called after every change of
; windows, focus or workspace, draws the workspaces whose state changed and the title when it changed, and nothing
; else; the modules are looked at once a second (wm_idle) and only a text that changed is drawn. When the screen has
; been given back, covered or configured again (wm_bar_stale), the next wm_bar_paint draws the whole bar.
;
; The title is centred on the screen when it fits there between the workspaces and the modules, and as near to
; that as it fits when not; one too long for the space is cut.

WM_BAR_PILL_Y       equ 2               ; a pill's first scan line (and its text's)
WM_BAR_TEXT_Y       equ WM_BAR_PILL_Y
WM_BAR_PILL_H       equ GFX_GLYPH_LINES ; a pill is a line of text tall
WM_BAR_CAP          equ GFX_GLYPH_WIDTH ; a pill's round end: one cell
WM_BAR_EDGE         equ 8               ; from the screen's edges to the first and the last pill
WM_BAR_GAP          equ 8               ; between two pills
WM_BAR_WS_X         equ WM_BAR_EDGE     ; the workspaces' pill
WM_BAR_WS_WIDTH     equ 24              ; a workspace takes three cells: its number between two ends
WM_BAR_FREE_LEFT    equ WM_BAR_WS_X + WM_WORKSPACES * WM_BAR_WS_WIDTH + WM_BAR_GAP  ; where the title may start (all nine shown)
WM_BAR_FREE_MIN     equ WM_BAR_WS_X + WM_BAR_WS_WIDTH + WM_BAR_GAP  ; ...and with one workspace shown
WM_BAR_ALL_MASK     equ (1 << WM_WORKSPACES) - 1    ; the workspaces shown when the bar has room for all nine
WM_BAR_TITLE_MIN    equ 9               ; characters of title (a shell's "tty2 - sh") the bar wants room for before it shows only the used workspaces
WM_BAR_TITLE_ROOM   equ (WM_BAR_TITLE_MIN + 2) << DRAW_BYTE_SHIFT  ; ...as pixels of pill: the characters and two ends
WM_BAR_ELLIPSIS     equ 3               ; dots that end a title cut short (and it must keep one character before them)
WM_BAR_PILL         equ 0               ; a pill's colour: the theme's background
WM_BAR_TITLE_COLOUR equ 15              ; the title: bright text
WM_BAR_TITLE_MAX    equ 39              ; characters of a title kept
WM_BAR_RUNS_END     equ 0xFF
WM_WS_EMPTY         equ 0               ; a workspace as the bar shows it: no window,
WM_WS_USED          equ 1               ;   windows,
WM_WS_SHOWN         equ 2               ;   the one on the screen
WM_WS_UNKNOWN       equ 0xFF            ;   not drawn yet
WM_CLOCK_LOOK       equ HZ              ; jiffies between two looks at the modules (a second)

        section .rodata
wm_bar_rect         dw 0, 0, GFX_WIDTH, WM_BAR_HEIGHT
; A pill's rows, in runs that lose the same pixels at each end: the first row, how many rows, the pixels lost.
wm_bar_runs         db 0, 1, 5,  1, 1, 3,  2, 1, 2,  3, 2, 1,  5, 6, 0,  11, 2, 1,  13, 1, 2,  14, 1, 3,  15, 1, 5
                    db WM_BAR_RUNS_END
WM_BAR_RUN_SIZE     equ 3
; A workspace's number by its state (WM_WS_*): dim, bright, the background's colour on the accent.
wm_bar_ws_colours   db 8, 15, 0
wm_title_tty        db "tty", 0
wm_title_dash       db " - ", 0

        section .data
                    times PROC_NAME_MAX - 3 db 0

        section .bss
wm_bar_valid        resb 1              ; 1: the bar on the screen is what the memories below say
wm_bar_ws_shown     resb WM_WORKSPACES  ; each workspace's state as drawn (WM_WS_*)
wm_bar_ws_was       resb 1              ; bar_workspaces: the state the workspace being drawn had
wm_bar_text         resb WM_BAR_TITLE_MAX + 1   ; text being drawn: a workspace's number, the title
wm_bar_title_shown  resb WM_BAR_TITLE_MAX + 1   ; the title as drawn (whole, even when the pill shows less)
wm_bar_title_x      resw 1              ; the title's pill (its width 0: none)
wm_bar_title_w      resw 1
wm_bar_free_left    resw 1              ; where the title may start: after the workspaces shown,
wm_bar_free_right   resw 1              ;   where it must end: the modules start after it (modules.inc)
wm_bar_compact      resb 1              ; 1: the bar has room for the title only with the used workspaces (not all nine)
wm_bar_mask         resw 1              ; the workspaces shown, a bit each, as drawn (bar_ws_mask)
wm_bar_pill_x       resw 1              ; bar_pill's pill
wm_bar_pill_w       resw 1
wm_bar_part         resb rect_t_size    ; a pill's run, a title rubbed out
wm_clock_looked     resw 1              ; the jiffy (its low word) of the last look at the modules

        section .text

; wm_bar_paint: draw what has changed in the bar since it was last drawn (the file's header); all of it when it is
; stale. Nothing while the window manager is off the screen or a window is fullscreen.
;   in:  nothing
;   out: nothing
wm_bar_paint:
        cmp byte [wm_on], 0
        je .off
        cmp byte [wm_desk], 0
        jne .off                        ; (the desktop session has no bar: its taskbar is /bin/desk's)
        pusha
        mov bl, [wm_ws]
        xor bh, bh
        cmp byte [wm_ws_full + bx], WM_NONE
        je .shown
        mov byte [wm_bar_valid], 0      ; covered: to be drawn whole when the window stops being fullscreen
        jmp .done
.shown: PROF_BEGIN PROF_BAR
        call vt_freeze
        call bar_ws_mask
        cmp ax, [wm_bar_mask]
        je .same
        mov byte [wm_bar_valid], 0      ; other workspaces to show (a compact bar): all of it again
.same:  cmp byte [wm_bar_valid], 0
        jne .parts
        call bar_start
.parts: call bar_workspaces
        call bar_title
        call vt_thaw
        PROF_END PROF_BAR
.done:  popa
.off:   ret

; wm_bar_stale: the bar on the screen can no longer be trusted (the screen was the console's, or the settings have
; changed): the next wm_bar_paint draws all of it.
;   in:  nothing
;   out: nothing
wm_bar_stale:
        mov byte [wm_bar_valid], 0
        ret

; bar_start: the whole bar from nothing: the wallpaper, the workspaces' pill, the modules; the workspaces' numbers
; and the title are forgotten, so that wm_bar_paint draws them next.
;   in:  nothing
;   out: nothing; AX, CX, DX, SI, DI changed
bar_start:
        mov si, wm_bar_rect
        call wallpaper_paint
        call bar_modules_layout         ; (what room the modules leave: which workspaces are shown)
        call bar_ws_mask
        mov [wm_bar_mask], ax
        mov di, wm_bar_ws_shown
        mov cx, WM_WORKSPACES
        mov al, WM_WS_UNKNOWN
        rep stosb
        mov word [wm_bar_title_w], 0
        mov word [wm_bar_title_shown], WM_WS_UNKNOWN    ; (a title no window has: any title differs)
        mov ax, [wm_bar_mask]
        call bar_mask_count             ; CX = the workspaces shown
        mov ax, WM_BAR_WS_WIDTH
        mul cx
        mov cx, ax
        mov ax, WM_BAR_WS_X
        mov dl, WM_BAR_PILL
        call bar_pill
        call bar_modules_paint          ; (and wm_bar_free_right)
        mov byte [wm_bar_valid], 1
        ret

; bar_workspaces: draw each workspace whose state is not the one drawn: a pill in the accent under the one shown,
; in the bar's own colour under the others, and its number.
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
bar_workspaces:
        xor cx, cx                      ; CX = each workspace
.ws:    mov ax, [wm_bar_mask]
        shr ax, cl
        test al, 1
        jz .next                        ; not shown: a compact bar leaves the empty workspaces out
        mov bx, cx
        mov dh, WM_WS_EMPTY             ; DH = its state
        cmp byte [wm_ws_root + bx], WM_NONE
        je .state
        mov dh, WM_WS_USED
.state: cmp cl, [wm_ws]
        jne .known
        mov dh, WM_WS_SHOWN
.known: mov al, [wm_bar_ws_shown + bx]
        cmp dh, al
        je .next
        mov [wm_bar_ws_was], al
        mov [wm_bar_ws_shown + bx], dh
        push cx
        call bar_ws_x                   ; AX = its x
        mov dl, WM_BAR_PILL
        cmp dh, WM_WS_SHOWN
        jne .pill
        mov dl, [wm_col_active]
.pill:  mov bl, dh
        xor bh, bh
        mov dh, [wm_bar_ws_colours + bx]    ; DH = the number's colour
        mov bx, cx                      ; (the workspace)
        cmp byte [wm_bar_ws_was], WM_WS_UNKNOWN
        jne .draw
        cmp dl, WM_BAR_PILL
        je .number                      ; on the workspaces' pill just drawn: its colour is there already
.draw:  mov cx, WM_BAR_WS_WIDTH
        call bar_pill
.number:
        shl dl, ATTR_BG_SHIFT
        or dl, dh                       ; the number on the pill's colour
        mov di, wm_bar_text
        add bl, '1'
        mov [di], bl
        mov byte [di + 1], 0
        add ax, WM_BAR_CAP
        mov bx, WM_BAR_TEXT_Y
        mov si, di
        call draw_text
        pop cx
.next:  inc cx
        cmp cx, WM_WORKSPACES
        jb .ws
        ret

; bar_ws_mask: the workspaces the bar shows, a bit each: all nine, or when the bar is compact (it has room for a title
; only so) those with a window and the one shown.
;   in:  wm_bar_compact
;   out: AX = the bits
bar_ws_mask:
        push bx
        push cx
        push dx
        mov ax, WM_BAR_ALL_MASK
        cmp byte [wm_bar_compact], 0
        je .done
        xor ax, ax
        xor bx, bx                      ; BX = each workspace
.ws:    cmp byte [wm_ws_root + bx], WM_NONE
        jne .set
        cmp bl, [wm_ws]
        jne .next
.set:   mov cx, bx
        mov dx, 1
        shl dx, cl
        or ax, dx
.next:  inc bx
        cmp bx, WM_WORKSPACES
        jb .ws
.done:  pop dx
        pop cx
        pop bx
        ret

; bar_mask_count: how many workspaces a mask holds.
;   in:  AX = the mask
;   out: CX = the count
bar_mask_count:
        push ax
        xor cx, cx
.bit:   test ax, ax
        jz .done
        shr ax, 1
        adc cx, 0
        jmp .bit
.done:  pop ax
        ret

; bar_ws_x: where a workspace's pill starts: after those shown before it (wm_bar_mask).
;   in:  CL = the workspace (0-8)
;   out: AX = its x
bar_ws_x:
        push bx
        push cx
        push si
        mov si, [wm_bar_mask]
        xor bx, bx
        mov ch, cl                      ; CH = the workspaces before it to look at
.bit:   test ch, ch
        jz .done
        shr si, 1
        adc bx, 0
        dec ch
        jmp .bit
.done:  mov ax, WM_BAR_WS_WIDTH
        push dx
        mul bx
        pop dx
        add ax, WM_BAR_WS_X
        pop si
        pop cx
        pop bx
        ret

; bar_ws_at: the workspace under a pixel of the bar.
;   in:  AX = x
;   out: CF clear and AL = its number (1-9); CF set when no workspace is there
bar_ws_at:
        push bx
        push cx
        push dx
        sub ax, WM_BAR_WS_X
        jl .none
        mov bl, WM_BAR_WS_WIDTH
        div bl                          ; AL = the place in the pill
        mov cl, al
        xor ch, ch
        mov dx, [wm_bar_mask]
        xor bx, bx                      ; BX = the workspace
.find:  cmp bx, WM_WORKSPACES
        jae .none
        shr dx, 1                       ; CF = whether it is shown
        jnc .next
        test cx, cx
        jz .found
        dec cx
.next:  inc bx
        jmp .find
.found: mov ax, bx
        inc al
        pop dx
        pop cx
        pop bx
        clc
        ret
.none:  pop dx
        pop cx
        pop bx
        stc
        ret

; bar_title: draw the title when it is not the one drawn: its text alone when the pill stays as it is, else the old
; pill given back to the wallpaper and a new one drawn (the file's header says where).
;   in:  nothing
;   out: nothing; AX, BX, CX, DX, SI, DI changed
bar_title:
        call wm_title                   ; wm_bar_text
        jnc .titled
        mov byte [wm_bar_text], 0       ; no window: no title
.titled:
        mov si, wm_bar_text
        mov di, wm_bar_title_shown
.same:  lodsb
        cmp al, [di]
        jne .changed
        inc di
        test al, al
        jnz .same
        ret                             ; as drawn
.changed:
        mov si, wm_bar_text
        mov di, wm_bar_title_shown
        mov cx, WM_BAR_TITLE_MAX
        call str_copy                   ; CX = its length
        mov ax, [wm_bar_free_right]
        sub ax, [wm_bar_free_left]      ; the room there is,
        shr ax, DRAW_BYTE_SHIFT
        sub ax, 2                       ; in characters, between a pill's two ends
        jle .none
        cmp cx, ax
        jbe .fits
        mov cx, ax                      ; cut to the room, the cut marked by dots
        cmp cx, WM_BAR_ELLIPSIS + 1
        jb .fits
        mov bx, cx
        mov byte [wm_bar_text + bx - 1], '.'
        mov byte [wm_bar_text + bx - 2], '.'
        mov byte [wm_bar_text + bx - 3], '.'
.fits:  jcxz .none
        mov bx, cx
        mov byte [wm_bar_text + bx], 0
        add cx, 2
        shl cx, DRAW_BYTE_SHIFT         ; CX = the pill's width
        mov ax, GFX_WIDTH
        sub ax, cx
        shr ax, 1
        and ax, ~(GFX_GLYPH_WIDTH - 1)  ; AX = its x, centred on the screen, on a byte
        mov bx, [wm_bar_free_right]
        sub bx, cx
        cmp ax, bx
        jbe .right
        mov ax, bx                      ; as far right as the modules let it
.right: cmp ax, [wm_bar_free_left]
        jae .placed
        mov ax, [wm_bar_free_left]
.placed:
        cmp ax, [wm_bar_title_x]
        jne .new
        cmp cx, [wm_bar_title_w]
        je .text                        ; the same pill: only its text
.new:   call .rub
        mov [wm_bar_title_x], ax
        mov [wm_bar_title_w], cx
        mov dl, WM_BAR_PILL
        call bar_pill
.text:  add ax, WM_BAR_CAP
        mov bx, WM_BAR_TEXT_Y
        mov si, wm_bar_text
        mov dl, (WM_BAR_PILL << ATTR_BG_SHIFT) | WM_BAR_TITLE_COLOUR
        call draw_text
        ret
.none:  call .rub
        mov word [wm_bar_title_w], 0
        ret
.rub:                                   ; the pill drawn, if any, back to the wallpaper
        cmp word [wm_bar_title_w], 0
        je .rubbed
        push ax
        mov si, wm_bar_part
        mov ax, [wm_bar_title_x]
        mov [si + rect_t.x], ax
        mov ax, [wm_bar_title_w]
        mov [si + rect_t.w], ax
        mov word [si + rect_t.y], WM_BAR_PILL_Y
        mov word [si + rect_t.h], WM_BAR_PILL_H
        call wallpaper_paint
        pop ax
.rubbed:
        ret

; bar_pill: draw a pill: a rectangle of the bar's height with both ends round (wm_bar_runs), in one colour, over what
; is there (the wallpaper, or a pill it lies inside).
;   in:  AX = its x, CX = its width in pixels (two ends and the cells between), DL = its colour
;   out: nothing
bar_pill:
        pusha
        mov [wm_bar_pill_x], ax
        mov [wm_bar_pill_w], cx
        mov si, wm_bar_part
        mov bx, wm_bar_runs
.run:   mov al, [bx]                    ; the run's first row
        cmp al, WM_BAR_RUNS_END
        je .done
        xor ah, ah
        add ax, WM_BAR_PILL_Y
        mov [si + rect_t.y], ax
        mov al, [bx + 1]                ; its rows
        mov [si + rect_t.h], ax         ; (AH = 0 still: the y above is under 256)
        mov al, [bx + 2]                ; the pixels it loses at each end
        mov cx, [wm_bar_pill_w]
        sub cx, ax
        sub cx, ax
        mov [si + rect_t.w], cx
        add ax, [wm_bar_pill_x]
        mov [si + rect_t.x], ax
        mov al, dl
        call draw_fill
        add bx, WM_BAR_RUN_SIZE
        jmp .run
.done:  popa
        ret

; bar_cut_left: give a pill's left corners back to the wallpaper, after a cell (an icon) was drawn over its left end.
;   in:  AX = the pill's x
;   out: nothing
bar_cut_left:
        pusha
        mov dx, ax
        mov si, wm_bar_part
        mov bx, wm_bar_runs
.run:   mov al, [bx]
        cmp al, WM_BAR_RUNS_END
        je .done
        xor ah, ah
        add ax, WM_BAR_PILL_Y
        mov [si + rect_t.y], ax
        mov al, [bx + 1]
        mov [si + rect_t.h], ax
        mov al, [bx + 2]
        mov [si + rect_t.w], ax         ; (0: an empty rectangle, nothing drawn)
        mov [si + rect_t.x], dx
        call wallpaper_paint
        add bx, WM_BAR_RUN_SIZE
        jmp .run
.done:  popa
        ret

; wm_title: the focused window's title, in wm_bar_text.
;   in:  nothing
;   out: CF clear (wm_bar_text holds it); or CF set when the workspace shown has no window
wm_title:
        push ax
        push di
        call wm_focused
        jc .done
        mov di, wm_bar_text
        call wm_title_for
        clc
.done:  pop di
        pop ax
        ret

; wm_title_for: a window's title: a graphical window's is the one its program gave it; a terminal's is "ttyN" and " - "
; and the program in its terminal's foreground (vt_t.program, kept for each terminal: user/wm/term.inc).
;   in:  AL = the window (in use), DI = where (WM_BAR_TITLE_MAX characters and a zero)
;   out: nothing
wm_title_for:
        push ax
        push bx
        push cx
        push si
        push di
        call win_record_of              ; a graphical window: its own title
        jnc .titled
        mov bx, [si + wm_win_t.vt]
        mov al, [si + wm_win_t.number]
        mov si, wm_title_tty
        mov cx, 4
        call str_copy                   ; CX = what was copied
        add di, cx
        add al, '0'
        stosb
        mov byte [di], 0
        cmp byte [bx + vt_t.program], 0
        je .done                        ; (no program known yet)
        mov si, wm_title_dash
        mov cx, 3
        call str_copy
        add di, cx
        lea si, [bx + vt_t.program]
        mov cx, PROC_NAME_MAX - 1
        call str_copy
        jmp .done
.titled:
        add si, win_rec_t.title
        mov cx, WIN_TITLE_SIZE - 1
        call str_copy
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_title_changed: a terminal window's program has changed, so its title has: the bar is drawn again when the window
; is the focused one (its title bar too, when it floats), and everything when another window with a title bar is in
; sight (its place among the windows above it is not known here).
;   in:  AL = the window
;   out: nothing
wm_title_changed:
        mov byte [desk_dirty], 1        ; (the desktop's list names it: user/wm/desk.inc)
        cmp byte [wm_on], 0
        je .none
        push ax
        push bx
        push dx
        mov bl, al                      ; BL = the window
        call wm_focused                 ; AL = the focused window
        jc .other
        cmp al, bl
        jne .other
        call wm_bar_paint
        call float_title_again          ; (a floating window's title bar names it too: user/wm/decor.inc)
        jmp .done
.other: mov al, bl
        call wm_visible
        jc .done
        call wm_title_of
        test dx, dx
        jz .done                        ; no title bar to draw again
        call vt_freeze
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
.done:  pop dx
        pop bx
        pop ax
.none:  ret

; wm_idle: the server loop's work for the bar: once a second, the modules' values are taken again and those whose
; text has changed are drawn (user/wm/modules.inc).
;   in:  nothing
;   out: nothing
wm_idle:
        cmp byte [wm_on], 0
        je .done
        cmp byte [wm_desk], 0
        jne .done                       ; (no bar in the desktop session)
        push ax
        push dx
        push bx
        mov bl, [wm_ws]
        xor bh, bh
        cmp byte [wm_ws_full + bx], WM_NONE
        pop bx
        je .look
        mov byte [wm_bar_valid], 0      ; a fullscreen window covers the bar: all of it is drawn when it is back
.look:  mov ax, [wm_now]                ; the low word of the jiffies: enough to tell a second
        mov dx, ax
        sub ax, [wm_clock_looked]
        cmp ax, WM_CLOCK_LOOK
        jb .same
        mov [wm_clock_looked], dx
        PROF_BEGIN PROF_BAR
        call bar_modules_refresh
        PROF_END PROF_BAR
.same:  pop dx
        pop ax
.done:  ret
