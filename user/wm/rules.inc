; user/wm/rules.inc: where windows open: workspace rules, and putting a window on a workspace.
;
; Job: Hyprland's two ways of sending a window to a workspace other than the one shown (docs/CONFIG.md, "Rules"):
;   - an EXEC RULE in brackets before a bind's command: "bind = $mod, C, exec, [workspace 3] clock" opens the window
;     of that command on workspace 3. The rule is kept with the command in wm_exec_text (user/wm/config.inc), as
;     a conf_rule_t (lib/conf_wm_rules.inc) just before its text: the workspace, "silent", and what its other
;     items say: "[float; size 336 320] launch" opens a floating window of that size (user/wm/float.inc);
;   - a WINDOW RULE in the configuration file: "windowrule = workspace 3, class:clock" opens every window of that
;     class on workspace 3 (a graphical window's class is what its program gives WIN_CREATE: user/wm/window.inc);
;     "windowrule = float, class:calc" and "windowrule = size 320 240, class:calc" make them floating windows of
;     that size. Every rule that names the class counts (wm_rule_find).
; As in Hyprland, the workspace is then SHOWN (the new window has the focus) unless the rule says "silent"
; ("workspace 3 silent"): the window opens there, focused on that workspace, and the screen stays as it was. A
; program started by the launcher whose manifest says "workspace = 3" is placed the same way: the launcher's spawn
; request carries an exec rule (user/wm/spawn.inc). A program may also move its own command window (ioctl
; VT_WMWORKSPACE, wm_tty_workspace: the tour does, scene by scene).
; lib/conf_wm.inc reads both rules' text (for the window manager and for /bin/wmconf); here they are kept and obeyed.
; wm_open_on and wm_move_window are the window manager's two ways of putting a window on a workspace, used by
; "exec", "movetoworkspace", the rules and the graphical windows.

WM_RULES_MAX        equ 12              ; window rules kept
WM_EXEC_RULE_SIZE   equ conf_rule_t_size    ; an exec rule: the bytes before its command's text

; One window rule: what it says (a conf_rule_t, lib/conf_wm_rules.inc) and the class or title it is for.
struc wm_rule_t
    .rule       resb conf_rule_t_size
    .class      resb WIN_CLASS_SIZE     ; the class matched (ignoring case), or the start of the title
endstruc

        section .rodata
wm_rule_msg_full    db "too many window rules", 0

        section .bss
wm_rule_count       resb 1
wm_open_exec        resb conf_rule_t_size   ; a terminal window's exec rule, while its window rules are looked up
        alignb 2
wm_rules            resb WM_RULES_MAX * wm_rule_t_size

        section .text

; wm_exec_rule: an exec bind's rule, from the bytes before its command's text: where its window opens, and (into
; wm_open) whether it floats and in what size.
;   in:  DI = the command's text (in wm_exec_text); DL = the workspace shown, DH = 0
;   out: DL = the workspace to open on (0-8), DH = 1 when "silent" (both unchanged when the rule names none)
wm_exec_rule:
        push cx
        push si
        push di
        lea si, [di - WM_EXEC_RULE_SIZE]
        mov di, wm_open
        mov cx, conf_rule_t_size
        rep movsb
        pop di
        pop si
        pop cx
; wm_open_place: the workspace wm_open names, if it names one.
;   in:  wm_open; DL = the workspace shown, DH = 0
;   out: DL = the workspace to open on (0-8), DH = 1 when "silent" (both unchanged when it names none)
wm_open_place:
        cmp byte [wm_open + conf_rule_t.ws], 0
        je .done
        mov dl, [wm_open + conf_rule_t.ws]
        dec dl
        mov dh, [wm_open + conf_rule_t.silent]
.done:  ret

; wm_rule_clear: forget the window rules (a configuration file is read from the defaults, which have none).
;   in:  nothing
;   out: nothing
wm_rule_clear:
        mov byte [wm_rule_count], 0
        ret

; wm_rule_add: keep a window rule.
;   in:  conf_wm_rule = the rule (as conf_wm_rule_check read it), SI = the class or the title
;   out: CF clear; or CF set with SI = a message and DI = 0 when the table is full
wm_rule_add:
        push ax
        push cx
        push di
        mov al, [wm_rule_count]
        cmp al, WM_RULES_MAX
        jae .full
        mov cl, wm_rule_t_size
        mul cl
        mov di, ax
        add di, wm_rules
        push si
        mov si, conf_wm_rule
        mov cx, conf_rule_t_size
        rep movsb                       ; (DI: the class's place now)
        pop si
        mov cx, WIN_CLASS_SIZE - 1
        call str_copy
        inc byte [wm_rule_count]
        clc
        pop di
        jmp .done
.full:  pop di
        mov si, wm_rule_msg_full
        xor di, di
        stc
.done:  pop cx
        pop ax
        ret

; wm_rule_find: the window rules for a graphical window's class (wm_rule_find_title, with no title).
;   in:  SI = the class
;   out: CF clear when a rule names it (wm_open = what they say); CF set when none does (wm_open says nothing)
wm_rule_find:
        push dx
        xor dx, dx
        call wm_rule_find_title
        pop dx
        ret

; wm_rule_find_title: the window rules for a class and a title, all of them together in wm_open, as Hyprland obeys
; every rule that matches: the workspace of the first that names one, the size of the first that names one, floating
; when any says so. A "class:" rule matches the class as a whole (ignoring case); a "title:" rule matches a title
; that begins with its text (ignoring case), and a window with no title (DX = 0) matches none.
;   in:  SI = the class, DX = the title or 0
;   out: CF clear when a rule names it (wm_open = what they say); CF set when none does (wm_open says nothing)
wm_rule_find_title:
        push ax
        push bx
        push cx
        push di
        call wm_open_clear
        xor bx, bx                      ; BX = 1 once a rule matched
        mov cl, [wm_rule_count]
        xor ch, ch
        mov di, wm_rules
        jcxz .end
.next:  cmp byte [di + conf_rule_t.match], CONF_MATCH_TITLE
        je .title
        push di
        add di, wm_rule_t.class
        call str_equal_nocase
        pop di
        jc .other
        jmp .matched
.title: test dx, dx
        jz .other
        call wm_rule_title              ; CF clear when the title begins with the rule's text
        jc .other
.matched:
        mov bx, 1
        mov al, [di + conf_rule_t.flags]
        or [wm_open + conf_rule_t.flags], al
        cmp byte [wm_open + conf_rule_t.ws], 0
        jne .size
        push ax
        mov ax, [di + conf_rule_t.ws]   ; (and .silent)
        mov [wm_open + conf_rule_t.ws], ax
        pop ax
.size:  test al, CONF_RULE_SIZE
        jz .other
        cmp word [wm_open + conf_rule_t.w], 0
        jne .other
        mov ax, [di + conf_rule_t.w]
        mov [wm_open + conf_rule_t.w], ax
        mov ax, [di + conf_rule_t.h]
        mov [wm_open + conf_rule_t.h], ax
.other: add di, wm_rule_t_size
        loop .next
.end:   cmp bx, 1                       ; CF set when BX is 0: none matched
        pop di
        pop cx
        pop bx
        pop ax
        ret

; wm_rule_title: does a title begin with a title rule's text (ignoring case)?
;   in:  DI = the rule (a wm_rule_t), DX = the title
;   out: CF clear when it does; CF set when not
wm_rule_title:
        push ax
        push bx
        push si
        mov bx, dx
        lea si, [di + wm_rule_t.class]
.char:  mov al, [si]
        test al, al
        jz .yes                         ; the whole text matched
        call char_lower
        mov ah, al
        mov al, [bx]
        call char_lower
        cmp al, ah
        jne .no
        inc si
        inc bx
        jmp .char
.yes:   clc
        jmp .done
.no:    stc
.done:  pop si
        pop bx
        pop ax
        ret

; wm_term_rules: the window rules for a terminal window about to open: its class is its program's name ("launch";
; "terminal" for a shell's window), its title the command as written, so "windowrule = float, class:launch" and
; "windowrule = workspace 2, title:launch /etc" reach it. What they say joins the window's own exec rule (wm_open):
; the flags of both count, the exec rule's workspace and size come before the window rule's.
;   in:  DI = the command (zero-terminated; in wm_exec_text or the spawn texts), or 0 for a shell; wm_open = the exec
;        rule; DL, DH = the workspace and "silent" it gave
;   out: wm_open, DL and DH with the window rules' words added; the other registers kept
wm_term_rules:
        push ax
        push bx
        push cx
        push si
        push di
        push bp
        cmp byte [wm_rule_count], 0
        je .done                        ; no window rules at all: nothing to look for
        mov bp, dx                      ; BP = DL and DH, while DX holds the title
        mov si, wm_exec_terminal        ; a shell's window: its class and its title are "terminal"
        mov dx, si
        test di, di
        jz .rules
        mov dx, di                      ; the title: the command as written
        call term_name_of               ; the class: its program's name
.rules: mov di, wm_open_exec            ; the exec rule, kept
        push si
        mov si, wm_open
        mov cx, conf_rule_t_size
        rep movsb
        pop si
        call wm_rule_find_title         ; wm_open = what the window rules say, or nothing
        jc .restore
        mov al, [wm_open_exec + conf_rule_t.flags]
        or [wm_open + conf_rule_t.flags], al
        cmp byte [wm_open_exec + conf_rule_t.ws], 0
        je .size
        mov ax, [wm_open_exec + conf_rule_t.ws]     ; (and .silent)
        mov [wm_open + conf_rule_t.ws], ax
.size:  test byte [wm_open_exec + conf_rule_t.flags], CONF_RULE_SIZE
        jz .place
        mov ax, [wm_open_exec + conf_rule_t.w]
        mov [wm_open + conf_rule_t.w], ax
        mov ax, [wm_open_exec + conf_rule_t.h]
        mov [wm_open + conf_rule_t.h], ax
.place: mov dx, bp
        call wm_open_place              ; DL, DH = where the rules say
        mov bp, dx
        jmp .back
.restore:
        mov si, wm_open_exec
        mov di, wm_open
        mov cx, conf_rule_t_size
        rep movsb
.back:  mov dx, bp
.done:  pop bp
        pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_open_on: put a new window (its record filled, not yet on a workspace) on a workspace, focused there: a tile
; splits the tile focused last on that workspace; a window whose rule says so (wm_open) floats in the middle. On
; the workspace shown it grows into its place; elsewhere that workspace is shown, unless silent. While the console
; has the screen nothing is drawn. A floating window opening over a workspace that stays as it is (no fullscreen
; window) changes nothing under it: what it covers is copied first (save-under), and only the window that had the
; focus has its border drawn again.
;   in:  AL = the window, DL = the workspace (0-8), DH = 1 for "silent", wm_open = its rule (used up)
;   out: nothing
wm_open_on:
        push ax
        push bx
        push cx
        push si
        call wm_win
        call desk_opened                ; its serial (user/wm/desk.inc)
        call float_open_rule
        xor bh, bh
        mov bl, dl
        mov cl, [wm_ws_full + bx]       ; CL = the workspace's fullscreen window before,
        mov ch, [wm_ws_focus + bx]      ; CH = and its focused one
        call wm_attach
        test byte [si + wm_win_t.flags], WM_WIN_FLOAT
        jz .tile
        cmp byte [wm_on], 0
        je .order
        cmp dl, [wm_ws]
        jne .order
        cmp cl, WM_NONE
        jne .order
        call vt_freeze                  ; over the workspace as it is:
        cmp ch, WM_NONE
        je .alone
        xchg al, ch
        call wm_paint_border            ; the window that had the focus (the new one is not in the order yet, so
        xchg al, ch                     ; all of that border is drawn, and copied below)
.alone: call wm_z_push
        call wm_relayout
        call su_take                    ; what it is about to cover
        call anim_open                  ; its outline grows from its centre (user/wm/anim.inc)
        call wm_paint_window
        call wm_bar_paint
        call vt_thaw
        jmp .done
.order: call wm_z_push
.tile:  cmp byte [wm_on], 0
        je .off
        cmp dl, [wm_ws]
        jne .elsewhere
        call vt_freeze
        call wm_relayout
        call wm_paint_all               ; everything but the new window, whose outline grows into its place...
        call wm_paint_window            ; ...and then the window itself
        call vt_thaw
        jmp .done
.elsewhere:
        call wm_show_or_mark
        jmp .done
.off:   test dh, dh
        jnz .done
        mov [wm_ws], dl                 ; the workspace the window manager's screen will show
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_show_or_mark: a window has gone to a workspace that is not shown: show that workspace, or (silent) only draw
; the bar again, whose marks show which workspaces hold windows.
;   in:  DL = the workspace, DH = 1 for "silent"
;   out: nothing
wm_show_or_mark:
        push ax
        test dh, dh
        jnz .mark
        mov al, dl
        inc al
        call wm_act_workspace
        jmp .done
.mark:  call wm_bar_paint
.done:  pop ax
        ret

; wm_move_window: move a window to another workspace, focused there (a tile splits the tile focused last there; a
; floating window keeps its place on the screen); that workspace is shown unless silent ("movetoworkspace", a
; window rule).
;   in:  AL = the window, DL = the workspace (0-8), DH = 1 for "silent"
;   out: nothing
wm_move_window:
        push ax
        push bx
        push cx
        push si
        call wm_win
        mov cl, [si + wm_win_t.ws]      ; CL = where it was
        cmp cl, dl
        je .done
        call float_leaving              ; (a floating window in sight: what it uncovers, if the screen stays)
        call su_drop
        call wm_detach
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .moved
        push ax
        push bx
        mov bx, [si + wm_win_t.vt]
        xor al, al
        call vt_show                    ; off the screen until its new workspace is shown
        pop bx
        pop ax
.moved: call wm_attach
        cmp byte [wm_on], 0
        je .off
        cmp dl, [wm_ws]
        je .repaint
        test dh, dh
        jz .show
        cmp cl, [wm_ws]
        jne .show                       ; (silent, between two hidden workspaces: the bar only)
.repaint:
        call vt_freeze                  ; the workspace shown has lost (or gained) a window
        call float_gone_repair
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
        jmp .done
.show:  call wm_show_or_mark
        jmp .done
.off:   test dh, dh
        jnz .done
        mov [wm_ws], dl
.done:  mov word [float_gone + rect_t.w], 0
        pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_tty_workspace: a WIN_MSG_WORKSPACE message (a program's ioctl VT_WMWORKSPACE, passed on by the kernel): move
; the window of the caller's controlling terminal to a workspace, when that window was opened for a command (the
; window a graphical program would take over: user/wm/window.inc). The tour (/bin/demo) asks this before each of
; its scenes.
;   in:  DL = the workspace's number (1-9), DH = 1 for "silent" (0 to show it), CL = the caller's terminal's unit
;        (n of ttyn, less one)
;   out: nothing
wm_tty_workspace:
        push ax
        push bx
        push cx
        push dx
        push si
        cmp dl, 1
        jb .done
        cmp dl, WM_WORKSPACES
        ja .done
        cmp dh, 1
        ja .done
        dec dl
        inc cl                          ; CL = n of ttyn
        xor al, al
.find:  call wm_win
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .next
        test byte [si + wm_win_t.flags], WM_WIN_GFX
        jnz .next
        cmp [si + wm_win_t.number], cl
        jne .next
        mov bx, [si + wm_win_t.vt]
        cmp word [bx + vt_t.command], 0
        je .done                        ; a shell's window: not moved
        call wm_move_window
        jmp .done
.next:  inc al
        cmp al, WM_MAX_WINDOWS
        jb .find
.done:  pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret
