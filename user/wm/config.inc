; user/wm/config.inc: the window manager's settings and key bindings, and reading them from /etc/wm.conf.
;
; Job: everything the window manager can be told, by name, in the manner of Hyprland's configuration (PLAN.md, "The
; graphical system"; docs/GUI.md, "Configuration"): SETTINGS (a name and a value: "general:gaps_in = 4") and BINDS
; (modifiers, a key, a dispatcher and its argument: "bind = ALT, RETURN, exec, terminal"). Both start as the defaults
; below (wm_config_defaults); a configuration file in Hyprland's syntax changes them. The file is read when the
; window server starts: /etc/wm.conf, or the file named by its argument; and when the shell's "wm FILE" asks for
; another one while the server runs (ioctl VT_WMCONFIG, which the kernel passes on as a WIN_MSG_CONFIG message:
; kernel/fs/win.inc). Reading a file starts again from the defaults, so what the file
; does not set keeps its default, and a file's binds REPLACE the default ones (the first bind clears them), as in
; Hyprland.
;
; The reading is shared with /bin/wmconf: lib/conf.inc reads the syntax and calls wm_config_event for each setting,
; bind and error; lib/conf_wm.inc names the settings and dispatchers both know and stores each setting where its key
; table says (conf_wm_*). wm_config_apply then gives the window manager its own value: a number held between the
; least and the most the window manager draws (a "rounding = 10" written for a large screen draws the largest corner
; here, 4), a colour as the nearest of the 16 the theme has (draw_nearest_colour: rgb(22d3ee) is cyan, 14; worked
; out at the file's end, wm_config_colours, so with the palette the file itself sets), a boolean as 0 or 1. A
; "palette:colorN" goes to the theme (user/wm/theme.inc); "source = FILE" names a second file, read in the line's place
; (config_read.inc, wm_config_source): a theme from /etc/themes. The file is read a line at a time (wm_config_read, not whole: no
; buffer for it here). The mistakes are counted for the bar's notice (wm_conf_errors). Settings the window manager does not use
; (general:layout, input:...) are read and ignored; "exec-once = COMMAND" names the windows the server opens when it starts
; (wm_once, wm_start_windows) in place of its shell.
; Each mistake is printed once on the server's standard output, the console (tty1), as Hyprland shows the errors of
; its configuration: "wm: /etc/wm.conf:12: unknown key: NOPE"; the line is skipped and the reading goes on.
;
; THE BINDS TABLE is records of four bytes: the modifiers (WM_MOD_SHIFT, _CTRL, _ALT, all three compared), the key
; (its key code, as /dev/fb0's FB_EV_KEY gives it: the keyboard driver's, kernel/drivers/kbd.inc, the make code, the
; same for both Enters and both sets of arrows), the
; dispatcher (WM_ACT_*, an index in wm_actions) and its argument (a direction, a workspace's number, or 0).
; An "exec" bind's argument is its COMMAND: 0 for "terminal" (a window with a shell), else the place of the
; command's text in wm_exec_text, in units of 4 bytes ("launch", or a file's "exec, wmconf /etc/wm.conf"), which the window's first
; process runs (user/wm/term.inc, term_program). The bytes before each text are the command's rule ("exec,
; [workspace 3] clock", "[float; size 336 324] launch": a conf_rule_t, user/wm/rules.inc), zeros for none. A
; "moveactive" or "resizeactive" bind's argument is the number of its move (dx, dy) in wm_pairs (user/wm/float.inc). A "windowrule" setting is not a setting of
; the key table: it is read by lib/conf_wm.inc and kept by user/wm/rules.inc.

WM_BINDS_MAX        equ 56              ; binds the table holds
WM_MOD_SHIFT        equ CONF_MOD_SHIFT  ; a key's modifiers (the keyboard driver's WM_MOD_*, lib/conf_keys.inc)
WM_MOD_CTRL         equ CONF_MOD_CTRL
WM_MOD_ALT          equ CONF_MOD_ALT
WM_MODS             equ WM_MOD_SHIFT | WM_MOD_CTRL | WM_MOD_ALT  ; the modifiers a bind names
WM_KEY_1            equ 0x02            ; the keyboard driver's key codes (kernel/drivers/kbd.inc, KBD_KEY_*) the
WM_KEY_Q            equ 0x10            ; default binds and the terminals' keys name: 1-9 are 02h-0Ah
WM_KEY_R            equ 0x13
WM_KEY_E            equ 0x12
WM_KEY_F            equ 0x21
WM_KEY_C            equ 0x2E
WM_KEY_V            equ 0x2F
WM_KEY_N            equ 0x31
WM_KEY_ENTER        equ 0x1C
WM_KEY_HOME         equ 0x47
WM_KEY_UP           equ 0x48
WM_KEY_LEFT         equ 0x4B
WM_KEY_RIGHT        equ 0x4D
WM_KEY_END          equ 0x4F
WM_KEY_DOWN         equ 0x50
WM_KEY_INSERT       equ 0x52
WM_KEY_DELETE       equ 0x53
WM_KEY_PGUP         equ 0x49
WM_KEY_PGDN         equ 0x51
WM_KEY_F1           equ 0x3B            ; F1-F4 are 3Bh-3Eh
WM_ACT_EXEC         equ CONF_WM_ACT_EXEC        ; the dispatchers (lib/conf_wm.inc)
WM_ACT_KILLACTIVE   equ CONF_WM_ACT_KILL
WM_ACT_MOVEFOCUS    equ CONF_WM_ACT_FOCUS
WM_ACT_SWAPWINDOW   equ CONF_WM_ACT_SWAP
WM_ACT_WORKSPACE    equ CONF_WM_ACT_WS
WM_ACT_MOVETOWS     equ CONF_WM_ACT_MOVETO
WM_ACT_FULLSCREEN   equ CONF_WM_ACT_FULL
WM_ACT_FLOAT        equ CONF_WM_ACT_FLOAT
WM_ACT_CENTER       equ CONF_WM_ACT_CENTER
WM_ACT_MOVE         equ CONF_WM_ACT_MOVE
WM_ACT_RESIZE       equ CONF_WM_ACT_RESIZE
WM_ACT_CYCLE        equ CONF_WM_ACT_CYCLE
WM_ACT_MOVEWIN      equ CONF_WM_ACT_MOVEWIN
WM_ACT_SIZEWIN      equ CONF_WM_ACT_SIZEWIN
WM_ACT_SHOWCONFIG   equ CONF_WM_ACT_SHOW
WM_ACT_EXIT         equ CONF_WM_ACT_EXIT
WM_ACT_MENU         equ CONF_WM_ACT_MENU
WM_SHADOW_MAX       equ CONF_WM_SHADOW_MAX  ; the furthest a shadow may lie from its window
%if CONF_WM_RADIUS_MAX != DRAW_MAX_RADIUS
%error "lib/conf_wm.inc's largest corner radius is not the one user/wm/draw.inc draws"
%endif
WM_STEP             equ 16              ; the default binds' moves: pixels a key moves or resizes a floating window by
WM_PAIR_LEFT        equ 0               ; those moves, in wm_default_pairs' order
WM_PAIR_RIGHT       equ 1
WM_PAIR_UP          equ 2
WM_PAIR_DOWN        equ 3
WM_LAUNCH_W         equ 336             ; the launcher's floating window: 40 columns,
WM_LAUNCH_H         equ 324             ;   20 rows (the default Alt+R's rule; with its shadow it fits the save-under)
WM_CONF_LINE_MAX    equ 255             ; the longest line of a configuration file kept (the rest of a longer one is dropped)
WM_CONF_CHUNK       equ 128             ; the bytes of a file read at once
WM_CONF_NEST_MAX    equ 3               ; files open one in another's place: the configuration, a file it sources, and one that names
WM_CONF_PATH_MAX    equ PATH_MAX + 1    ; a path and its zero
WM_COLUMN_FIRST     equ 0               ; the cursor at the start of a line
WM_EXEC_TEXT_MAX    equ 1024            ; the "exec" binds' and exec-once's commands: each a rule, its text and its zero,
WM_EXEC_UNIT_SHIFT  equ 2               ;   starting at a multiple of 4 bytes, so that a place fits in the bind's byte
WM_EXEC_LAUNCH      equ WM_EXEC_RULE_SIZE >> WM_EXEC_UNIT_SHIFT   ; the default Alt+R's command: "launch", first in wm_exec_text
WM_ONCE_MAX         equ 4               ; the commands "exec-once" may name

; One bind.
struc wm_bind_t
    .mods       resb 1
    .key        resb 1
    .action     resb 1
    .arg        resb 1
endstruc

; One file being read: its descriptor, the bytes of it read and not yet used, and the first file's state while this one
; is read in its place (lib/conf.inc, conf_enter).
struc wm_src_t
    .fd         resw 1
    .pos        resw 1                  ; the next byte of .buf to give
    .len        resw 1                  ; the bytes in .buf
    .save       resb CONF_SAVE_SIZE
    .buf        resb WM_CONF_CHUNK
endstruc

; How one setting of lib/conf_wm.inc becomes one of the window manager's bytes.
struc wm_apply_t
    .store      resw 1                  ; where conf_table_set stores it (conf_wm_*)
    .value      resw 1                  ; the window manager's byte
    .min        resb 1                  ; a number's least and largest value (colours and booleans: not used)
    .max        resb 1
endstruc

; WM_APPLY store, value, min, max: one record of wm_applies.
%macro WM_APPLY 4
        dw %1, %2
        db %3, %4
%endmacro

; WM_BIND mods, key, action, arg: one bind's record.
%macro WM_BIND 4
        db %1, %2, %3, %4
%endmacro

        section .rodata
; The settings' defaults (decided 2026-12-07: Hyprland's names; sizes scaled to 640 x 480), in the order of the
; bytes from wm_gaps_in on.
wm_setting_defaults:
        db 4                            ; general:gaps_in, pixels round every window
        db 8                            ; general:gaps_out, between the windows and the screen's edges
        db 2                            ; general:border_size
        db 14                           ; general:col.active_border: cyan, the accent (lib/palette.inc)
        db 8                            ; general:col.inactive_border: the line colour
        db 3                            ; decoration:rounding, the corners' radius
        db 1                            ; animations:enabled: windows grow open and workspaces slide
        db 0                            ; misc:background_color: the wallpaper's first colour, the theme's background
        db 8                            ; wallpaper:color: its second colour, the theme's line colour
        db 32                           ; wallpaper:top: per cent of the second colour on the first scan line,
        db 8                            ; wallpaper:bottom: and on the last
        db 1                            ; decoration:drop_shadow: floating windows have a shadow,
        db 4                            ; decoration:shadow_offset: so many pixels right and down
        db 1                            ; decoration:titlebar: and a title bar
        db 0                            ; input:follow_mouse: the focus does not follow the pointer
WM_SETTINGS         equ $ - wm_setting_defaults

wm_applies:
        WM_APPLY conf_wm_gaps_in, wm_gaps_in, 0, CONF_WM_GAPS_IN_MAX
        WM_APPLY conf_wm_gaps_out, wm_gaps_out, 0, CONF_WM_GAPS_OUT_MAX
        WM_APPLY conf_wm_border_size, wm_border_size, 0, CONF_WM_BORDER_MAX
        WM_APPLY conf_wm_active_border, wm_col_active, 0, 0
        WM_APPLY conf_wm_inactive_border, wm_col_inactive, 0, 0
        WM_APPLY conf_wm_rounding, wm_rounding, 0, CONF_WM_RADIUS_MAX
        WM_APPLY conf_wm_animations, wm_animations, 0, 0
        WM_APPLY conf_wm_background, wm_wp_base, 0, 0
        WM_APPLY conf_wm_wallpaper_color, wm_wp_colour, 0, 0
        WM_APPLY conf_wm_wallpaper_top, wm_wp_top, 0, CONF_WM_PERCENT_MAX
        WM_APPLY conf_wm_wallpaper_bottom, wm_wp_bottom, 0, CONF_WM_PERCENT_MAX
        WM_APPLY conf_wm_drop_shadow, wm_drop_shadow, 0, 0
        WM_APPLY conf_wm_shadow_offset, wm_shadow_offset, 0, CONF_WM_SHADOW_MAX
        WM_APPLY conf_wm_titlebar, wm_titlebar_set, 0, 0
        WM_APPLY conf_wm_follow_mouse, wm_follow_mouse, 0, CONF_WM_FOLLOW_MAX
wm_applies_end:

; The default binds, Hyprland's with Alt as the mod key (the same as /etc/wm.conf's).
wm_default_binds:
        WM_BIND WM_MOD_ALT, WM_KEY_ENTER, WM_ACT_EXEC, 0
        WM_BIND WM_MOD_ALT, WM_KEY_R, WM_ACT_EXEC, WM_EXEC_LAUNCH
        WM_BIND WM_MOD_ALT, WM_KEY_Q, WM_ACT_KILLACTIVE, 0
        WM_BIND WM_MOD_ALT, WM_KEY_F, WM_ACT_FULLSCREEN, 0
        WM_BIND WM_MOD_ALT, WM_KEY_E, WM_ACT_SHOWCONFIG, 0
        WM_BIND WM_MOD_ALT | WM_MOD_SHIFT, WM_KEY_E, WM_ACT_EXIT, 0
        WM_BIND WM_MOD_ALT, WM_KEY_V, WM_ACT_FLOAT, 0
        WM_BIND WM_MOD_ALT, WM_KEY_C, WM_ACT_CENTER, 0
        WM_BIND WM_MOD_ALT, WM_KEY_N, WM_ACT_CYCLE, 0
        WM_BIND WM_MOD_ALT, CONF_MOUSE_LEFT, WM_ACT_MOVEWIN, 0      ; (Hyprland's bindm = ALT, mouse:272, movewindow)
        WM_BIND WM_MOD_ALT, CONF_MOUSE_RIGHT, WM_ACT_SIZEWIN, 0
        WM_BIND WM_MOD_ALT, WM_KEY_LEFT, WM_ACT_MOVEFOCUS, WM_DIR_LEFT
        WM_BIND WM_MOD_ALT, WM_KEY_RIGHT, WM_ACT_MOVEFOCUS, WM_DIR_RIGHT
        WM_BIND WM_MOD_ALT, WM_KEY_UP, WM_ACT_MOVEFOCUS, WM_DIR_UP
        WM_BIND WM_MOD_ALT, WM_KEY_DOWN, WM_ACT_MOVEFOCUS, WM_DIR_DOWN
        WM_BIND WM_MOD_ALT | WM_MOD_SHIFT, WM_KEY_LEFT, WM_ACT_SWAPWINDOW, WM_DIR_LEFT
        WM_BIND WM_MOD_ALT | WM_MOD_SHIFT, WM_KEY_RIGHT, WM_ACT_SWAPWINDOW, WM_DIR_RIGHT
        WM_BIND WM_MOD_ALT | WM_MOD_SHIFT, WM_KEY_UP, WM_ACT_SWAPWINDOW, WM_DIR_UP
        WM_BIND WM_MOD_ALT | WM_MOD_SHIFT, WM_KEY_DOWN, WM_ACT_SWAPWINDOW, WM_DIR_DOWN
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL, WM_KEY_LEFT, WM_ACT_MOVE, WM_PAIR_LEFT
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL, WM_KEY_RIGHT, WM_ACT_MOVE, WM_PAIR_RIGHT
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL, WM_KEY_UP, WM_ACT_MOVE, WM_PAIR_UP
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL, WM_KEY_DOWN, WM_ACT_MOVE, WM_PAIR_DOWN
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL | WM_MOD_SHIFT, WM_KEY_LEFT, WM_ACT_RESIZE, WM_PAIR_LEFT
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL | WM_MOD_SHIFT, WM_KEY_RIGHT, WM_ACT_RESIZE, WM_PAIR_RIGHT
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL | WM_MOD_SHIFT, WM_KEY_UP, WM_ACT_RESIZE, WM_PAIR_UP
        WM_BIND WM_MOD_ALT | WM_MOD_CTRL | WM_MOD_SHIFT, WM_KEY_DOWN, WM_ACT_RESIZE, WM_PAIR_DOWN
%assign n 1
%rep WM_WORKSPACES
        WM_BIND WM_MOD_ALT, WM_KEY_1 + n - 1, WM_ACT_WORKSPACE, n
        WM_BIND WM_MOD_ALT | WM_MOD_SHIFT, WM_KEY_1 + n - 1, WM_ACT_MOVETOWS, n
%assign n n + 1
%endrep
wm_default_binds_end:
WM_DEFAULT_BINDS    equ (wm_default_binds_end - wm_default_binds) / wm_bind_t_size

; The default binds' moves (wm_pairs' first entries): dx, dy.
wm_default_pairs    dw -WM_STEP, 0, WM_STEP, 0, 0, -WM_STEP, 0, WM_STEP
WM_DEFAULT_PAIRS    equ ($ - wm_default_pairs) >> WM_PAIR_SHIFT
wm_conf_default     db "/etc/wm.conf", 0
wm_conf_prefix      db "wm: ", 0
wm_conf_separator   db ": ", 0
wm_conf_newline     db 13, 10, 0
wm_conf_show_command db "[float; size 576 264] wmconf -e ", 0   ; "showconfig": the file's mistakes, in a window
wm_conf_msg_full    db "too many binds", 0
wm_conf_msg_deep    db "files sourced too deep", 0
wm_conf_msg_exec    db "no room for more exec commands", 0
wm_conf_msg_once    db "too many exec-once commands", 0
wm_exec_terminal    db "terminal", 0    ; "exec, terminal": a shell's window
WM_EXEC_TERMINAL_SIZE equ $ - wm_exec_terminal

; The default binds' command, after its rule, "[float; size 336 324; notitle] launch" (a conf_rule_t), which starts
; wm_exec_text; then a file's commands follow it (wm_exec_store).
wm_exec_default     db 0, 0, CONF_RULE_FLOAT | CONF_RULE_SIZE | CONF_RULE_NOTITLE, 0
                    dw WM_LAUNCH_W, WM_LAUNCH_H
                    db "launch", 0, 0   ; (a record is a multiple of 4 bytes)
WM_EXEC_DEFAULT_SIZE equ $ - wm_exec_default
%if WM_EXEC_DEFAULT_SIZE & 3
%error "the default exec record must be a multiple of 4 bytes"
%endif

        section .bss
wm_exec_text        resb WM_EXEC_TEXT_MAX   ; the commands, each after its rule
wm_exec_used        resw 1              ; the bytes of wm_exec_text in use
wm_once_count       resb 1              ; the "exec-once" commands: how many, and the place of each in wm_exec_text,
wm_once             resb WM_ONCE_MAX    ;   as a bind's argument is (0: a shell)
; The settings the window manager reads (their defaults: wm_setting_defaults, in this order).
wm_gaps_in          resb 1              ; pixels round every window
wm_gaps_out         resb 1              ; pixels between the windows and the screen's edges
wm_border_size      resb 1              ; the border's thickness
wm_col_active       resb 1              ; the focused window's border (a palette number)
wm_col_inactive     resb 1              ; the others'
wm_rounding         resb 1              ; the corners' radius
wm_animations       resb 1              ; 1: windows grow open and workspaces slide
wm_wp_base          resb 1              ; the wallpaper (user/wm/wallpaper.inc): its first colour,
wm_wp_colour        resb 1              ;   its second,
wm_wp_top           resb 1              ;   and the second's share, in per cent, on the first scan line
wm_wp_bottom        resb 1              ;   and on the last
wm_drop_shadow      resb 1              ; 1: floating windows have a shadow (user/wm/shadow.inc),
wm_shadow_offset    resb 1              ;   so many pixels right and down;
wm_titlebar_set     resb 1              ; 1: and a title bar (user/wm/decor.inc)
wm_follow_mouse     resb 1              ; 1: the window under the pointer gets the focus (user/wm/pointer.inc)
wm_bind_count       resb 1
wm_binds            resb WM_BINDS_MAX * wm_bind_t_size
wm_conf_had_bind    resb 1              ; the file being read has had a bind (the defaults are gone)
wm_conf_path        resb WM_CONF_PATH_MAX   ; the configuration file
wm_conf_source     resb CONF_WM_PATH_SIZE * (WM_CONF_NEST_MAX - 1)   ; the files "source = FILE" names, one for each level
wm_conf_name        resw 1              ; the file being read, for its error messages
wm_conf_level       resb 1              ; how many files are open one in another's place (0: the configuration itself)
wm_conf_colours     resw 1              ; the colour settings the file has set: bit n for wm_applies' entry n
wm_conf_levels      resb WM_CONF_NEST_MAX * wm_src_t_size
wm_conf_line        resb WM_CONF_LINE_MAX + 1   ; the line being read

        section .text

; wm_config_defaults: every setting and bind back to its default.
;   in:  nothing
;   out: nothing
wm_config_defaults:
        push cx
        push si
        push di
        mov si, wm_setting_defaults
        mov di, wm_gaps_in
        mov cx, WM_SETTINGS
        rep movsb
        mov si, wm_default_binds
        mov di, wm_binds
        mov cx, wm_default_binds_end - wm_default_binds
        rep movsb
        mov byte [wm_bind_count], WM_DEFAULT_BINDS
        mov si, wm_default_pairs
        mov di, wm_pairs
        mov cx, WM_DEFAULT_PAIRS << (WM_PAIR_SHIFT - 1)
        rep movsw
        mov byte [wm_pair_count], WM_DEFAULT_PAIRS
        mov si, wm_exec_default
        mov di, wm_exec_text
        mov cx, WM_EXEC_DEFAULT_SIZE
        rep movsb
        mov word [wm_exec_used], WM_EXEC_DEFAULT_SIZE
        mov byte [wm_once_count], 0
        mov word [wm_conf_colours], 0
        mov byte [conf_wm_source], 0
        mov byte [conf_wm_accel_profile], 0
        mov byte [conf_wm_wallpaper], CONF_WM_WP_GRADIENT
        call theme_defaults
        call tz_load                    ; (the zone of /etc/TZ: the bar's date and time)
        call bar_modules_defaults
        call wallpaper_setup
        call wm_decor_setup
        call anim_defaults
        call wm_rule_clear
        pop di
        pop si
        pop cx
        ret

; wm_config_load: read a configuration file: the defaults first, then every line of the file through lib/conf.inc, a
; line at a time (a file it "source"s is read in the line's place), each mistake printed on the console. When the
; window manager is on the screen, it is laid out and drawn again.
;   in:  SI = the path
;   out: CF clear (the file was read, mistakes or not); or CF set and AX = why it cannot be read (ENOENT, ENOTDIR,
;        EISDIR, EMFILE, EIO...): the settings and binds are then as they were
wm_config_load:
        push bx
        push cx
        push si
        push di
        cmp si, wm_conf_path
        je .read
        mov di, wm_conf_path            ; kept for the error messages
        mov cx, WM_CONF_PATH_MAX - 1
        call str_copy
.read:  mov si, wm_conf_path
        mov byte [wm_conf_level], 0
        call wm_config_read             ; AX = the mistakes (each printed already)
        jc .done
        mov [wm_conf_errors], ax        ; (the bar's notice counts them: user/wm/modules.inc)
        call wm_config_colours          ; rgb() to palette numbers, now that the palette is known
        call bar_formats_apply          ; the width of the date's and the clock's text
        call wallpaper_setup
        call wm_decor_setup
        call desk_config                ; (the desktop session's own binds: user/wm/desk.inc)
        cmp byte [wm_on], 0
        je .ok
        push ax
        call vt_freeze
        call theme_load
        call wm_bar_stale
        call wm_relayout
        mov al, WM_NONE
        call wm_paint_all
        call vt_thaw
        pop ax
.ok:    clc
.done:  pop di
        pop si
        pop cx
        pop bx
        ret

; wm_decor_setup: the floating windows' decoration from its settings: how far their shadows lie (wm_shadow_now: 0
; without shadows) and whether they have title bars; and how the pointer moves ("input:accel_profile"). A copy kept for what a window covers is forgotten: a shadow
; of another size covers something else.
;   in:  wm_drop_shadow, wm_shadow_offset, wm_titlebar_set, conf_wm_accel_profile
;   out: nothing
wm_decor_setup:
        push ax
        xor ax, ax
        cmp byte [wm_drop_shadow], 0
        je .shadow
        mov al, [wm_shadow_offset]
.shadow:
        mov [wm_shadow_now], ax
        mov al, [wm_titlebar_set]
        mov [wm_titlebar], al
        mov al, [conf_wm_accel_profile] ; "input:accel_profile = flat": the pointer moves count for pixel
        call char_lower
        cmp al, 'f'
        mov al, 0                       ; (the flags kept)
        jne .accel
        inc al
.accel: mov [ptr_flat], al
        call su_drop
        pop ax
        ret

; wm_config_event: lib/conf.inc's callback: take a setting or a bind, or print a mistake.
;   in:  AL = CONF_SETTING, CONF_BIND or CONF_ERROR; DX = the line's number; SI, DI as lib/conf.inc says
;   out: CF clear to accept; CF set with SI = a message and DI = what it is about (or 0) to reject; AX, BX, CX, DX
;        changed
wm_config_event:
        cmp al, CONF_SETTING
        je .setting
        cmp al, CONF_BIND
        je .bind
        jmp wm_config_error
.setting:
        push di
        mov di, conf_wm_once_word
        call str_equal_nocase           ; "exec-once = [workspace 2] clock"?
        pop di
        jc .rule
        mov si, di
        jmp wm_once_add
.rule:  push di
        mov di, conf_wm_rule_word
        call str_equal_nocase           ; "windowrule = workspace 3, class:clock"?
        pop di
        jc .table
        mov si, di
        call conf_wm_rule_check         ; AL = the workspace, AH = silent, SI = the class
        jc .done
        jmp wm_rule_add                 ; (CF, SI, DI as it returns them)
.table: push di
        mov di, conf_wm_anim_word
        call str_equal_nocase           ; "animation = windows, 1, 1.5" in the animations section?
        pop di
        jc .key
        mov si, di
        call conf_wm_anim_check         ; AL = the animation, AH = whether it runs, CX = its duration
        jc .done
        call anim_set
        clc
        ret
.key: call conf_wm_set                ; BX = the setting's record
        jc .done
        call wm_config_apply
        clc
.done:  ret
.bind:  mov bx, si
        call conf_wm_bind_check         ; AL = the dispatcher, AH = its argument
        jc .done
        cmp al, WM_ACT_EXEC
        jne .move
        call wm_exec_store              ; AH = the command
        jc .done
.move:  cmp al, WM_ACT_MOVE
        je .pair
        cmp al, WM_ACT_RESIZE
        jne .first
.pair:  call wm_pair_add                ; AH = the move's number (conf_wm_pair: conf_wm_bind_check read it)
        jc .full
.first: cmp byte [wm_conf_had_bind], 0
        jne .add
        mov byte [wm_conf_had_bind], 1
        call wm_bind_clear              ; a file's binds replace the defaults
.add:   mov cl, [bx + conf_bind_t.mods]
        mov ch, [bx + conf_bind_t.key]
        mov bx, cx
        call wm_bind_add
        jnc .done
.full:  mov si, wm_conf_msg_full
        xor di, di
        stc
        ret

; wm_config_apply: give the window manager a setting conf_table_set has just stored (see the file's header).
;   in:  BX = the setting's record in conf_wm_keys
;   out: nothing
wm_config_apply:
        push ax
        push dx
        push si
        push di
        call theme_setting              ; one of the palette's colours: the theme has taken it
        jnc .done
        mov di, [bx + conf_key_t.store]
        mov si, wm_applies
.find:  cmp si, wm_applies_end
        jae .done                       ; a setting the window manager does not use
        cmp [si + wm_apply_t.store], di
        je .found
        add si, wm_apply_t_size
        jmp .find
.found: mov al, [bx + conf_key_t.type]
        cmp al, CONF_BOOL
        je .bool
        cmp al, CONF_COLOUR
        je .colour
        mov ax, [di]                    ; a number, held between min and max
        xor dh, dh
        mov dl, [si + wm_apply_t.min]
        cmp ax, dx
        jge .low
        mov ax, dx
.low:   mov dl, [si + wm_apply_t.max]
        cmp ax, dx
        jle .store
        mov ax, dx
        jmp .store
.bool:  mov al, [di]
        jmp .store
.colour:
        mov ax, si                      ; noted: wm_config_colours turns it into a palette number at the file's
        sub ax, wm_applies              ; end, when the palette it is compared with is the file's own
        mov dl, wm_apply_t_size
        div dl                          ; AL = the entry's number
        mov dx, 1
        xchg ax, cx
        shl dx, cl
        xchg ax, cx
        or [wm_conf_colours], dx
        jmp .done
.store: mov di, [si + wm_apply_t.value]
        mov [di], al
.done:  pop di
        pop si
        pop dx
        pop ax
        ret

; wm_config_colours: give the window manager the colours the file set: each rgb() as the nearest of the palette's 16
; (draw_nearest_colour), compared once the whole file has been read, so with the palette the file itself sets.
;   in:  wm_conf_colours
;   out: nothing
wm_config_colours:
        push ax
        push bx
        push dx
        push si
        push di
        mov si, wm_applies
        mov bx, 1                       ; BX = the entry's bit
.next:  cmp si, wm_applies_end
        jae .done
        test [wm_conf_colours], bx
        jz .skip
        mov di, [si + wm_apply_t.store]
        mov ax, [di]
        mov dx, [di + 2]
        call draw_nearest_colour
        mov di, [si + wm_apply_t.value]
        mov [di], al
.skip:  add si, wm_apply_t_size
        shl bx, 1
        jmp .next
.done:  pop di
        pop si
        pop dx
        pop bx
        pop ax
        ret

; wm_config_error: print a mistake in the configuration file on the console: "wm: path:line: message: about".
;   in:  DX = the line's number, SI = the message, DI = what it is about, or 0
;   out: CF clear; AX changed
wm_config_error:
        push cx
        push dx
        push si
        mov si, wm_conf_prefix
        call puts
        mov si, [wm_conf_name]
        call puts
        mov al, ':'
        call putchar
        mov ax, dx
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, wm_conf_separator
        call puts
        pop si
        push si
        call puts
        test di, di
        jz .line
        mov si, wm_conf_separator
        call puts
        mov si, di
        call puts
.line:  mov si, wm_conf_newline
        call puts
        pop si
        pop dx
        pop cx
        clc
        ret

; wm_exec_store: keep an "exec" bind's command (wm_exec_store_text).
;   in:  AL = the dispatcher (kept), BX = the binding (a conf_bind_t)
;   out: as wm_exec_store_text
wm_exec_store:
        mov si, [bx + conf_bind_t.argument]
        ; (continues)

; wm_exec_store_text: keep a command that opens a window: "terminal" (or nothing), with no rule, is a shell's window;
; any other command is copied to wm_exec_text after its rule (a conf_rule_t: user/wm/rules.inc), for the window it
; will open ("[workspace 3] terminal" is kept as an empty command: a shell's window, on workspace 3).
;   in:  AL = the dispatcher (kept), SI = the command as written
;   out: CF clear and AH = 0 (the terminal) or the command's place in wm_exec_text, in units of 4 bytes; or CF set
;        with SI = a message and DI = what it is about when the rule is wrong or wm_exec_text is full
wm_exec_store_text:
        push cx
        push dx
        mov dl, al
        call conf_wm_exec_rule          ; conf_wm_rule = the rule, SI = the command
        jc .done
        mov di, wm_exec_terminal
        call str_equal_nocase
        jc .command
        mov si, wm_exec_terminal + WM_EXEC_TERMINAL_SIZE - 1    ; "terminal": an empty command
.command:
        xor ah, ah
        cmp byte [conf_wm_rule + conf_rule_t.ws], 0
        jne .keep
        cmp byte [conf_wm_rule + conf_rule_t.flags], 0
        jne .keep
        cmp byte [si], 0
        je .stored                      ; a shell's window, no rule (CF clear)
.keep:  call str_len                    ; CX = the command's length
        mov di, [wm_exec_used]          ; DI = the rule's place
        mov ax, di
        add ax, cx
        add ax, WM_EXEC_RULE_SIZE + 1 + 3   ; the rule, the text, its zero, and up to 3 bytes to the next unit
        and al, 0xFC
        cmp ax, WM_EXEC_TEXT_MAX
        ja .full
        mov [wm_exec_used], ax
        add di, wm_exec_text
        push si
        push cx
        mov si, conf_wm_rule
        mov cx, conf_rule_t_size
        rep movsb
        pop cx
        pop si
        call str_copy                   ; (DI stays at the text)
        mov ax, di
        sub ax, wm_exec_text
        shr ax, WM_EXEC_UNIT_SHIFT
        mov ah, al
.stored:
        clc
.done:  mov al, dl
        pop dx
        pop cx
        ret
.full:  mov si, wm_conf_msg_exec
        xor di, di
        stc
        jmp .done

; wm_once_add: "exec-once = COMMAND": keep a command for the window the server opens first (wm_start_windows).
;   in:  SI = the value
;   out: CF clear; or CF set with SI = a message and DI = what it is about (a wrong rule, too many commands, no room)
wm_once_add:
        push bx
        call wm_exec_store_text         ; AH = the command
        jc .done
        mov bl, [wm_once_count]
        cmp bl, WM_ONCE_MAX
        jae .many
        xor bh, bh
        mov [wm_once + bx], ah
        inc byte [wm_once_count]
        clc
.done:  pop bx
        ret
.many:  mov si, wm_conf_msg_once
        xor di, di
        stc
        jmp .done

; wm_start_windows: the windows the server opens when it starts: one for each "exec-once" command of the
; configuration, or a shell's window when it has none; in the desktop session /bin/desk first (desk_start), and no
; shell's window when it runs.
;   in:  nothing
;   out: nothing
wm_start_windows:
        push ax
        push bx
        call desk_start                 ; CF clear: /bin/desk runs (user/wm/desk.inc)
        jc .once
        cmp byte [wm_once_count], 0
        je .done
.once:  xor bx, bx
        cmp byte [wm_once_count], 0
        je .shell
.next:  mov al, [wm_once + bx]
        call wm_act_exec
        inc bx
        cmp bl, [wm_once_count]
        jb .next
        jmp .done
.shell: xor al, al
        call wm_act_exec
.done:  pop bx
        pop ax
        ret

; wm_bind_clear: forget every bind (a configuration file's binds then replace the defaults).
;   in:  nothing
;   out: nothing
wm_bind_clear:
        mov byte [wm_bind_count], 0
        ret

; wm_bind_add: add a bind to the table.
;   in:  BL = the modifiers (WM_MOD_*), BH = the key code, AL = the dispatcher (WM_ACT_*), AH = its argument
;   out: CF clear; or CF set and AX = ENOMEM when the table is full
wm_bind_add:
        push di
        push ax
        mov al, [wm_bind_count]
        cmp al, WM_BINDS_MAX
        jae .full
        xor ah, ah
        shl ax, 1
        shl ax, 1                       ; four bytes a bind
        add ax, wm_binds
        mov di, ax
        pop ax
        mov [di + wm_bind_t.mods], bl
        mov [di + wm_bind_t.key], bh
        mov [di + wm_bind_t.action], al
        mov [di + wm_bind_t.arg], ah
        inc byte [wm_bind_count]
        pop di
        clc
        ret
.full:  pop ax
        pop di
        mov ax, ENOMEM
        stc
        ret
