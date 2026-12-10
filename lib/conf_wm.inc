; lib/conf_wm.inc: the window manager's words: the settings and dispatchers a configuration file may name.
;
; Job: say, in ONE place, what a window manager configuration (/etc/wm.conf, in Hyprland's syntax: docs/CONFIG.md)
; may contain, for the two programs that read one: the window server (user/wm/config.inc), which obeys
; it, and /bin/wmconf (user/bin/wmconf.asm), which prints what it understood. Both include this file after
; lib/conf.inc, so a setting or a dispatcher added here is known to both at once and the two cannot drift apart.
;
; THE SETTINGS are a key table (conf_key_t records, lib/conf_values.inc): each a full name, a type and the variable
; below where conf_table_set stores its value. They are Hyprland's names. Some only exist for a configuration written
; for Hyprland to be read without errors (general:layout, decoration:dim_inactive, the input: settings): they are
; stored and shown by /bin/wmconf, and the window manager does not use them (docs/GUI.md says which it uses). Others
; are perdiaOS's own: the wallpaper ("wallpaper:kind", "color", "top", "bottom"), the bar's modules ("bar:modules"),
; the theme's 16 colours ("palette:color0" to "palette:color15") and "source", a second file to read. conf_wm_set
; stores a setting and checks the two that are a choice of words (a wallpaper's kind, the modules' names) and the
; two formats of the bar's date and clock (a wrong one is replaced by the default), and turns
; away the keywords of Hyprland's that have no use here (the other kinds of bind, "monitor", "env"...) with a message
; that names them (conf_wm_keywords).
;
; THE DISPATCHERS are a name table (CONF_NAME records, lib/conf_keys.inc) whose values are their numbers,
; CONF_WM_ACT_*, which the window manager uses as indexes in its table of routines. Each takes an argument of one
; kind (conf_wm_arg_kinds): none (the rest of the line is not read), a direction (l, r, u, d), a workspace's number
; (1-9), or a command, read by the window manager itself ("exec, terminal" opens a shell's window, "exec, launch" a
; window running /bin/launch: user/wm/config.inc). conf_wm_bind_check checks a binding's dispatcher and argument and turns them into two
; numbers. Pure: no hardware, no kernel state; it uses lib/conf.inc and lib/string.inc.

CONF_WM_WORKSPACES  equ 9               ; workspaces 1-9
CONF_WM_ACT_EXEC    equ 0               ; the dispatchers: open a window running a program ("exec, terminal")
CONF_WM_ACT_KILL    equ 1               ;   close the focused window ("killactive")
CONF_WM_ACT_FOCUS   equ 2               ;   focus the window in a direction ("movefocus")
CONF_WM_ACT_SWAP    equ 3               ;   swap the focused window with the one in a direction ("swapwindow")
CONF_WM_ACT_WS      equ 4               ;   show workspace n ("workspace")
CONF_WM_ACT_MOVETO  equ 5               ;   move the focused window to workspace n, and show it ("movetoworkspace")
CONF_WM_ACT_FULL    equ 6               ;   the focused window fills the screen, or stops filling it ("fullscreen")
CONF_WM_ACT_FLOAT   equ 7               ;   the focused window floats, or is tiled again ("togglefloating")
CONF_WM_ACT_CENTER  equ 8               ;   a floating window to the middle of the screen ("centerwindow")
CONF_WM_ACT_MOVE    equ 9               ;   move a floating window by dx, dy pixels ("moveactive")
CONF_WM_ACT_RESIZE  equ 10              ;   make it larger or smaller by dx, dy pixels ("resizeactive")
CONF_WM_ACT_CYCLE   equ 11              ;   focus the next window of the workspace, floating ones too ("cyclenext")
CONF_WM_ACT_MOVEWIN equ 12              ;   a mouse button held: drag the floating window under the pointer ("movewindow"),
CONF_WM_ACT_SIZEWIN equ 13              ;   or resize it ("resizewindow"): Hyprland's two "bindm" dispatchers
CONF_WM_ACT_SHOW    equ 14              ;   open a window that shows what the configuration says, and its mistakes ("showconfig")
CONF_WM_ACT_EXIT    equ 15              ;   end the session: log off, back to the login screen ("exit")
CONF_WM_ACT_MENU    equ 16              ;   the desktop session: open the desk's launcher menu ("menu")
CONF_WM_ACTIONS     equ 17
CONF_WM_ARG_NONE    equ 0               ; how a dispatcher's argument is read: not at all,
CONF_WM_ARG_DIR     equ 1               ;   a direction,
CONF_WM_ARG_NUMBER  equ 2               ;   a workspace's number,
CONF_WM_ARG_COMMAND equ 3               ;   a command: the text as written (the caller reads it),
CONF_WM_ARG_PAIR    equ 4               ;   two signed numbers of pixels, into conf_wm_pair (lib/conf_wm_rules.inc)
CONF_WM_DIR_LEFT    equ 0               ; the directions, in the order of conf_wm_dir_letters
CONF_WM_DIR_RIGHT   equ 1
CONF_WM_DIR_UP      equ 2
CONF_WM_DIR_DOWN    equ 3
CONF_WM_DIRS        equ 4
CONF_WM_LAYOUT_SIZE equ 16              ; the text settings' buffers, their zero included
CONF_WM_KB_SIZE     equ 8
CONF_WM_PATH_SIZE   equ 64              ; "source"'s path, its zero included
CONF_WM_WORD_SIZE   equ 12              ; a word of a setting that is a choice of words, its zero included
CONF_WM_WP_SOLID    equ 0               ; the wallpaper's kinds: one colour,
CONF_WM_WP_GRADIENT equ 1               ;   two colours dithered, more of the second down the screen,
CONF_WM_WP_PATTERN  equ 2               ;   two colours dithered evenly
CONF_WM_MOD_CPU     equ 0               ; the bar's modules (user/wm/modules.inc keeps their table in this order):
CONF_WM_MOD_MEMORY  equ 1               ;   the CPU's use, the memory used,
CONF_WM_MOD_DATE    equ 2               ;   the date,
CONF_WM_MOD_CLOCK   equ 3               ;   the time
CONF_WM_MOD_NETWORK equ 4               ;   the network: up with the address's last part, or off,
CONF_WM_MOD_VOLUME  equ 5               ;   the sound's master volume
CONF_WM_MODULES     equ 6
CONF_WM_MODULES_MAX equ 8               ; modules a bar may list
CONF_WM_MODULES_SIZE equ 48             ; "bar:modules"'s text, its zero included
CONF_WM_COLOURS     equ 16              ; the palette's colours (lib/palette.inc)
CONF_WM_FORMAT_SIZE equ 16              ; a bar module's format (the date's, the clock's), its zero included
CONF_WM_FORMAT_MAX  equ 14              ; the characters a format may give (the module's text has a space before them)
CONF_WM_GAPS_IN_MAX equ 32              ; the largest numbers the window manager draws: gaps, border, corner radius, shadow,
CONF_WM_GAPS_OUT_MAX equ 64             ;   a share in per cent, and the focus setting (a number held to them is a warning:
CONF_WM_BORDER_MAX  equ 8               ;   conf_wm_warning)
CONF_WM_RADIUS_MAX  equ 4
CONF_WM_SHADOW_MAX  equ 8
CONF_WM_PERCENT_MAX equ 100
CONF_WM_FOLLOW_MAX  equ 1

; CONF_WM_KEY name, type, size, store: one record of the key table.
%macro CONF_WM_KEY 4
        dw %1
        db %2, %3
        dw %4
%endmacro

; CONF_WM_LIMIT store, largest: a number setting the window manager holds between 0 and the largest.
%macro CONF_WM_LIMIT 2
        dw %1
        db %2
%endmacro

        section .rodata
conf_wm_keys:
        CONF_WM_KEY conf_wm_name_gaps_in,     CONF_INT,    0, conf_wm_gaps_in
        CONF_WM_KEY conf_wm_name_gaps_out,    CONF_INT,    0, conf_wm_gaps_out
        CONF_WM_KEY conf_wm_name_border,      CONF_INT,    0, conf_wm_border_size
        CONF_WM_KEY conf_wm_name_active,      CONF_COLOUR, 0, conf_wm_active_border
        CONF_WM_KEY conf_wm_name_inactive,    CONF_COLOUR, 0, conf_wm_inactive_border
        CONF_WM_KEY conf_wm_name_layout,      CONF_TEXT,   CONF_WM_LAYOUT_SIZE, conf_wm_layout
        CONF_WM_KEY conf_wm_name_rounding,    CONF_INT,    0, conf_wm_rounding
        CONF_WM_KEY conf_wm_name_dim,         CONF_BOOL,   0, conf_wm_dim_inactive
        CONF_WM_KEY conf_wm_name_animations,  CONF_BOOL,   0, conf_wm_animations
        CONF_WM_KEY conf_wm_name_background,  CONF_COLOUR, 0, conf_wm_background
        CONF_WM_KEY conf_wm_name_kb_layout,   CONF_TEXT,   CONF_WM_KB_SIZE, conf_wm_kb_layout
        CONF_WM_KEY conf_wm_name_repeat_rate, CONF_INT,    0, conf_wm_repeat_rate
        CONF_WM_KEY conf_wm_name_repeat_delay, CONF_INT,   0, conf_wm_repeat_delay
        CONF_WM_KEY conf_wm_name_natural,     CONF_BOOL,   0, conf_wm_natural_scroll
        CONF_WM_KEY conf_wm_name_follow,      CONF_INT,    0, conf_wm_follow_mouse
        CONF_WM_KEY conf_wm_name_accel,       CONF_TEXT,   CONF_WM_WORD_SIZE, conf_wm_accel_profile
        CONF_WM_KEY conf_wm_name_source,      CONF_TEXT,   CONF_WM_PATH_SIZE, conf_wm_source
        CONF_WM_KEY conf_wm_name_wp_kind,     CONF_TEXT,   CONF_WM_WORD_SIZE, conf_wm_wallpaper_kind
        CONF_WM_KEY conf_wm_name_wp_color,    CONF_COLOUR, 0, conf_wm_wallpaper_color
        CONF_WM_KEY conf_wm_name_wp_top,      CONF_INT,    0, conf_wm_wallpaper_top
        CONF_WM_KEY conf_wm_name_wp_bottom,   CONF_INT,    0, conf_wm_wallpaper_bottom
        CONF_WM_KEY conf_wm_name_modules,     CONF_TEXT,   CONF_WM_MODULES_SIZE, conf_wm_bar_modules
        CONF_WM_KEY conf_wm_name_shadow,      CONF_BOOL,   0, conf_wm_drop_shadow
        CONF_WM_KEY conf_wm_name_shadow_off,  CONF_INT,    0, conf_wm_shadow_offset
        CONF_WM_KEY conf_wm_name_titlebar,    CONF_BOOL,   0, conf_wm_titlebar
        CONF_WM_KEY conf_wm_name_date_format, CONF_TEXT,   CONF_WM_FORMAT_SIZE, conf_wm_date_format
        CONF_WM_KEY conf_wm_name_clock_format, CONF_TEXT,  CONF_WM_FORMAT_SIZE, conf_wm_clock_format
%assign n 0
%rep CONF_WM_COLOURS                    ; palette:color0 ... palette:color15, each a colour of its own
        CONF_WM_KEY conf_wm_name_color %+ n,  CONF_COLOUR, 0, conf_wm_palette + n * 4
%assign n n + 1
%endrep
        dw 0
conf_wm_name_gaps_in        db "general:gaps_in", 0
conf_wm_name_gaps_out       db "general:gaps_out", 0
conf_wm_name_border         db "general:border_size", 0
conf_wm_name_active         db "general:col.active_border", 0
conf_wm_name_inactive       db "general:col.inactive_border", 0
conf_wm_name_layout         db "general:layout", 0
conf_wm_name_rounding       db "decoration:rounding", 0
conf_wm_name_dim            db "decoration:dim_inactive", 0
conf_wm_name_animations     db "animations:enabled", 0
conf_wm_name_background     db "misc:background_color", 0
conf_wm_name_kb_layout      db "input:kb_layout", 0
conf_wm_name_repeat_rate    db "input:repeat_rate", 0
conf_wm_name_repeat_delay   db "input:repeat_delay", 0
conf_wm_name_natural        db "input:touchpad:natural_scroll", 0
conf_wm_name_follow         db "input:follow_mouse", 0
conf_wm_name_accel          db "input:accel_profile", 0
conf_wm_name_source         db "source", 0
conf_wm_name_wp_kind        db "wallpaper:kind", 0
conf_wm_name_wp_color       db "wallpaper:color", 0
conf_wm_name_wp_top         db "wallpaper:top", 0
conf_wm_name_wp_bottom      db "wallpaper:bottom", 0
conf_wm_name_modules        db "bar:modules", 0
conf_wm_name_shadow         db "decoration:drop_shadow", 0
conf_wm_name_shadow_off     db "decoration:shadow_offset", 0
conf_wm_name_titlebar       db "decoration:titlebar", 0
conf_wm_name_date_format    db "bar:date_format", 0
conf_wm_name_clock_format   db "bar:clock_format", 0
%assign n 0
%rep CONF_WM_COLOURS
conf_wm_name_color %+ n:    db "palette:color"
%if n >= 10
                            db '1'
%endif
                            db '0' + n % 10, 0
%assign n n + 1
%endrep

; The dispatchers by name; the value is the dispatcher's number.
conf_wm_dispatchers:
        CONF_NAME CONF_WM_ACT_EXEC, "exec"
        CONF_NAME CONF_WM_ACT_KILL, "killactive"
        CONF_NAME CONF_WM_ACT_FOCUS, "movefocus"
        CONF_NAME CONF_WM_ACT_SWAP, "swapwindow"
        CONF_NAME CONF_WM_ACT_WS, "workspace"
        CONF_NAME CONF_WM_ACT_MOVETO, "movetoworkspace"
        CONF_NAME CONF_WM_ACT_FULL, "fullscreen"
        CONF_NAME CONF_WM_ACT_FLOAT, "togglefloating"
        CONF_NAME CONF_WM_ACT_CENTER, "centerwindow"
        CONF_NAME CONF_WM_ACT_MOVE, "moveactive"
        CONF_NAME CONF_WM_ACT_RESIZE, "resizeactive"
        CONF_NAME CONF_WM_ACT_CYCLE, "cyclenext"
        CONF_NAME CONF_WM_ACT_MOVEWIN, "movewindow"
        CONF_NAME CONF_WM_ACT_SIZEWIN, "resizewindow"
        CONF_NAME CONF_WM_ACT_SHOW, "showconfig"
        CONF_NAME CONF_WM_ACT_EXIT, "exit"
        CONF_NAME CONF_WM_ACT_MENU, "menu"
        db CONF_TABLE_END
; The wallpaper's kinds ("wallpaper:kind"), and the bar's modules ("bar:modules"), by name.
conf_wm_wallpapers:
        CONF_NAME CONF_WM_WP_SOLID, "solid"
        CONF_NAME CONF_WM_WP_GRADIENT, "gradient"
        CONF_NAME CONF_WM_WP_PATTERN, "pattern"
        db CONF_TABLE_END
conf_wm_module_names:
        CONF_NAME CONF_WM_MOD_CPU, "cpu"
        CONF_NAME CONF_WM_MOD_MEMORY, "memory"
        CONF_NAME CONF_WM_MOD_DATE, "date"
        CONF_NAME CONF_WM_MOD_CLOCK, "clock"
        CONF_NAME CONF_WM_MOD_NETWORK, "network"
        CONF_NAME CONF_WM_MOD_VOLUME, "volume"
        db CONF_TABLE_END
; Each dispatcher's kind of argument, in CONF_WM_ACT_* order.
conf_wm_arg_kinds   db CONF_WM_ARG_COMMAND, CONF_WM_ARG_NONE, CONF_WM_ARG_DIR, CONF_WM_ARG_DIR
                    db CONF_WM_ARG_NUMBER, CONF_WM_ARG_NUMBER, CONF_WM_ARG_NONE
                    db CONF_WM_ARG_NONE, CONF_WM_ARG_NONE, CONF_WM_ARG_PAIR, CONF_WM_ARG_PAIR, CONF_WM_ARG_NONE
                    db CONF_WM_ARG_NONE, CONF_WM_ARG_NONE, CONF_WM_ARG_NONE, CONF_WM_ARG_NONE, CONF_WM_ARG_NONE
; The directions' letters, in CONF_WM_DIR_* order (Hyprland: "movefocus, l").
conf_wm_dir_letters db "lrud"
conf_wm_msg_dispatcher  db "unknown dispatcher", 0
conf_wm_msg_direction   db "not a direction (l, r, u, d)", 0
conf_wm_msg_workspace   db "not a workspace (1-9)", 0
conf_wm_msg_wallpaper   db "not a wallpaper (solid, gradient, pattern)", 0
conf_wm_msg_module      db "unknown module", 0
conf_wm_msg_modules     db "too many modules", 0
conf_wm_msg_format      db "not a format (%a %b %d %e %H %I %M %S %m %p %y %Y %%; 14 characters at most)", 0
conf_wm_default_date    db "%d %b", 0   ; the formats a bar has when no configuration says: "07 Dec", "10:15"
conf_wm_default_clock   db "%H:%M", 0
; The letters a format may use after a "%" (strftime's) and the characters each gives.
conf_wm_format_widths   db 'a', 3, 'b', 3, 'd', 2, 'e', 2, 'H', 2, 'I', 2, 'M', 2, 'S', 2, 'm', 2, 'p', 2, 'y', 2, 'Y', 4, '%', 1, 0
conf_wm_msg_range       db "out of range, held to the nearest the window manager draws", 0
conf_wm_msg_layout      db "only the dwindle layout exists, it is used", 0
conf_wm_msg_dim         db "windows are not dimmed", 0
conf_wm_msg_ignored     db "read and ignored", 0
conf_wm_word_dwindle    db "dwindle", 0
; The numbers the window manager holds between 0 and a largest (user/wm/config.inc takes the same constants).
conf_wm_limits:
        CONF_WM_LIMIT conf_wm_gaps_in, CONF_WM_GAPS_IN_MAX
        CONF_WM_LIMIT conf_wm_gaps_out, CONF_WM_GAPS_OUT_MAX
        CONF_WM_LIMIT conf_wm_border_size, CONF_WM_BORDER_MAX
        CONF_WM_LIMIT conf_wm_rounding, CONF_WM_RADIUS_MAX
        CONF_WM_LIMIT conf_wm_wallpaper_top, CONF_WM_PERCENT_MAX
        CONF_WM_LIMIT conf_wm_wallpaper_bottom, CONF_WM_PERCENT_MAX
        CONF_WM_LIMIT conf_wm_shadow_offset, CONF_WM_SHADOW_MAX
        CONF_WM_LIMIT conf_wm_follow_mouse, CONF_WM_FOLLOW_MAX
        dw 0
; The settings read for a Hyprland file's sake that the window manager has no use for.
conf_wm_ignored:
        dw conf_wm_kb_layout, conf_wm_repeat_rate, conf_wm_repeat_delay, conf_wm_natural_scroll, 0
conf_wm_msg_keyword     db "keyword not supported by this window manager", 0
; The keywords of Hyprland's configuration this window manager has no use for: the other kinds of bind (a key held,
; repeating, on release...), the monitors, the environment, the commands run at other times than the start, and the
; rest. A line that starts with one is an error that says so, not "no such setting".
conf_wm_keywords:
        CONF_NAME 0, "binde"
        CONF_NAME 0, "bindl"
        CONF_NAME 0, "bindr"
        CONF_NAME 0, "bindn"
        CONF_NAME 0, "bindt"
        CONF_NAME 0, "bindi"
        CONF_NAME 0, "bindel"
        CONF_NAME 0, "bindle"
        CONF_NAME 0, "bindre"
        CONF_NAME 0, "bindlr"
        CONF_NAME 0, "monitor"
        CONF_NAME 0, "env"
        CONF_NAME 0, "exec"
        CONF_NAME 0, "execr"
        CONF_NAME 0, "exec-shutdown"
        CONF_NAME 0, "workspace"
        CONF_NAME 0, "windowrulev2"
        CONF_NAME 0, "layerrule"
        CONF_NAME 0, "submap"
        CONF_NAME 0, "device"
        db CONF_TABLE_END

        section .bss
; Where conf_table_set stores each setting (CONF_INT a word, CONF_BOOL a byte, CONF_COLOUR a dword 00RRGGBBh,
; CONF_TEXT the text): the window manager takes its values from here (user/wm/config.inc), /bin/wmconf prints them.
conf_wm_gaps_in         resw 1
conf_wm_gaps_out        resw 1
conf_wm_border_size     resw 1
conf_wm_active_border   resd 1
conf_wm_inactive_border resd 1
conf_wm_layout          resb CONF_WM_LAYOUT_SIZE
conf_wm_rounding        resw 1
conf_wm_dim_inactive    resb 1
conf_wm_animations      resb 1
conf_wm_background      resd 1
conf_wm_kb_layout       resb CONF_WM_KB_SIZE
conf_wm_repeat_rate     resw 1
conf_wm_repeat_delay    resw 1
conf_wm_natural_scroll  resb 1
conf_wm_follow_mouse    resw 1                      ; "input:follow_mouse": not 0: the focus follows the pointer
conf_wm_accel_profile   resb CONF_WM_WORD_SIZE      ; "input:accel_profile": "flat", or "adaptive" (the default)
conf_wm_source          resb CONF_WM_PATH_SIZE      ; "source = FILE": a second file, read after this one
conf_wm_wallpaper_kind  resb CONF_WM_WORD_SIZE      ; "wallpaper:kind" as written,
conf_wm_wallpaper       resb 1                      ;   and as its number (CONF_WM_WP_*)
conf_wm_wallpaper_color resd 1
conf_wm_wallpaper_top   resw 1
conf_wm_wallpaper_bottom resw 1
conf_wm_bar_modules     resb CONF_WM_MODULES_SIZE   ; "bar:modules" as written,
conf_wm_module_list     resb CONF_WM_MODULES_MAX + 1    ; and as numbers (CONF_WM_MOD_*), ended by CONF_TABLE_END
conf_wm_word            resb CONF_WM_WORD_SIZE      ; one word of a list, for a message about it
conf_wm_palette         resd CONF_WM_COLOURS        ; palette:colorN, each 00RRGGBBh
conf_wm_date_format     resb CONF_WM_FORMAT_SIZE    ; "bar:date_format", and
conf_wm_clock_format    resb CONF_WM_FORMAT_SIZE    ;   "bar:clock_format": the date module's and the clock module's text, strftime's letters
conf_wm_drop_shadow     resb 1                      ; floating windows: a shadow under them,
conf_wm_titlebar        resb 1                      ;   a title bar on them,
conf_wm_shadow_offset   resw 1                      ;   and how far right and down the shadow lies, in pixels

        section .text

; conf_wm_set: store a setting where the key table says (conf_table_set with conf_wm_keys), and check the two whose
; text is a choice of words: "wallpaper:kind" (its number goes to conf_wm_wallpaper) and "bar:modules" (a list of
; modules' names apart by spaces or commas; their numbers go to conf_wm_module_list).
;   in:  SI = the setting's full name, DI = its value
;   out: CF clear and BX = the setting's record when it was stored; CF set when not, with SI = a message and DI =
;        what it is about; BX changed
conf_wm_set:
        push ax
        mov bx, conf_wm_keywords
        call conf_lookup                ; a keyword of Hyprland's that is not used here?
        pop ax
        jc .setting
        mov di, si
        mov si, conf_wm_msg_keyword
        stc
        ret
.setting:
        mov bx, conf_wm_keys
        call conf_table_set
        jc .done
        cmp word [bx + conf_key_t.store], conf_wm_wallpaper_kind
        je .kind
        cmp word [bx + conf_key_t.store], conf_wm_bar_modules
        je conf_wm_modules_read
        cmp word [bx + conf_key_t.store], conf_wm_date_format
        je .format
        cmp word [bx + conf_key_t.store], conf_wm_clock_format
        je .format
        clc
.done:  ret
.format:
        push ax
        push si
        mov si, [bx + conf_key_t.store]
        call conf_wm_format_len         ; CF set: a letter that is not a field, or too long
        pop si
        pop ax
        jnc .done
        push cx
        push si
        push di
        mov si, conf_wm_default_date    ; a format that is wrong is replaced by the default
        mov di, [bx + conf_key_t.store]
        cmp di, conf_wm_date_format
        je .restore
        mov si, conf_wm_default_clock
.restore:
        mov cx, CONF_WM_FORMAT_SIZE - 1
        call str_copy
        pop di
        pop si
        pop cx
        mov si, conf_wm_msg_format      ; (DI: the value as written)
        stc
        ret
.kind:  push ax
        push bx
        push si
        mov si, conf_wm_wallpaper_kind
        mov bx, conf_wm_wallpapers
        call conf_lookup                ; AL = the kind
        jc .bad
        mov [conf_wm_wallpaper], al
        pop si
        pop bx
        pop ax
        clc
        ret
.bad:   pop si
        pop bx
        pop ax
        mov si, conf_wm_msg_wallpaper
        stc
        ret

; conf_wm_format_len: how many characters a format gives (a module's text: strftime's letters after a "%", which stand for
; a weekday's or a month's name of three letters, two-digit numbers (the 12-hour clock's too), "AM" or "PM", a four-digit year, or the "%" itself; every other
; character stands for itself).
;   in:  SI = the format
;   out: CF clear and AL = the characters; CF set when a "%" is followed by another letter or ends it, or the text
;        would be more than CONF_WM_FORMAT_MAX characters
conf_wm_format_len:
        push bx
        push dx
        push si
        xor dl, dl                      ; DL = the length so far
.next:  lodsb
        test al, al
        jz .ok
        cmp al, '%'
        jne .literal
        lodsb
        mov bx, conf_wm_format_widths
.find:  cmp byte [bx], 0
        je .bad
        cmp [bx], al
        je .got
        add bx, 2
        jmp .find
.got:   add dl, [bx + 1]
        jmp .check
.literal:
        inc dl
.check: cmp dl, CONF_WM_FORMAT_MAX
        jbe .next
.bad:   pop si
        pop dx
        pop bx
        stc
        ret
.ok:    mov al, dl
        pop si
        pop dx
        pop bx
        clc
        ret

; conf_wm_warning: is the setting just stored changed on its way in, or not used? A number outside the range the window
; manager draws is held to it (conf_wm_limits); the layout other than dwindle, dimming and the "input:" settings
; for the keyboard are read and ignored. A warning is not an error: the file is read all the same. (A colour becomes
; the nearest of the 16 without a word: the palette it is compared with is the file's whole, user/wm/config.inc.)
;   in:  BX = the setting's record (kept), as conf_wm_set gave it
;   out: CF clear when nothing was changed or dropped; CF set with SI = the message
conf_wm_warning:
        push ax
        push dx
        push di
        mov di, [bx + conf_key_t.store]
        mov si, conf_wm_limits
.limit: cmp word [si], 0
        je .ignored
        cmp [si], di
        je .check
        add si, 3
        jmp .limit
.check: mov ax, [di]                    ; the number, signed
        test ax, ax
        js .range
        xor dh, dh
        mov dl, [si + 2]
        cmp ax, dx
        jle .none
.range: mov si, conf_wm_msg_range
        jmp .warn
.ignored:
        mov si, conf_wm_ignored
.next:  cmp word [si], 0
        je .layout
        cmp [si], di
        je .drop
        add si, 2
        jmp .next
.drop:  mov si, conf_wm_msg_ignored
        jmp .warn
.layout:
        cmp di, conf_wm_layout
        jne .dim
        mov si, di
        mov di, conf_wm_word_dwindle
        call str_equal_nocase
        jnc .none
        mov si, conf_wm_msg_layout
        jmp .warn
.dim:   cmp di, conf_wm_dim_inactive
        jne .none
        cmp byte [di], 0
        je .none
        mov si, conf_wm_msg_dim
.warn:  pop di
        pop dx
        pop ax
        stc
        ret
.none:  pop di
        pop dx
        pop ax
        clc
        ret

; conf_wm_modules_read: "bar:modules": turn the list of names in conf_wm_bar_modules into conf_wm_module_list. A
; name the bar does not have is a mistake, and the list is then left as it was.
;   in:  BX = the setting's record (kept)
;   out: CF clear; or CF set with SI = a message and DI = the name it is about
conf_wm_modules_read:
        push si
        push di
        push ax
        push bx
        push cx
        push dx
        push bp
        mov bp, sp                      ; the new list is built on the stack and copied when every name is known
        sub sp, CONF_WM_MODULES_MAX + 2
        mov si, conf_wm_bar_modules
        xor dx, dx                      ; DX = the modules so far
.word:  call .skip
        cmp byte [si], 0
        je .end
        mov di, conf_wm_word            ; one name, up to a space, a comma or the end
        mov cx, CONF_WM_WORD_SIZE - 1
.char:  mov al, [si]
        test al, al
        jz .named
        cmp al, ' '
        je .named
        cmp al, ','
        je .named
        inc si
        jcxz .char                      ; (too long to be a name: the rest is dropped, and it is not found)
        mov [di], al
        inc di
        dec cx
        jmp .char
.named: mov byte [di], 0
        push si
        mov si, conf_wm_word
        mov bx, conf_wm_module_names
        call conf_lookup                ; AL = the module
        pop si
        jc .unknown
        cmp dx, CONF_WM_MODULES_MAX
        jae .many
        mov di, sp
        add di, dx
        mov [ss:di], al
        inc dx
        jmp .word
.end:   mov cx, dx
        mov si, sp
        mov di, conf_wm_module_list
        jcxz .ended
.copy:  mov al, [ss:si]
        mov [di], al
        inc si
        inc di
        loop .copy
.ended: mov byte [di], CONF_TABLE_END
        mov sp, bp
        pop bp
        pop dx
        pop cx
        pop bx
        pop ax
        pop di
        pop si
        clc
        ret
.unknown:
        mov si, conf_wm_msg_module
        jmp .failed
.many:  mov si, conf_wm_msg_modules
.failed:
        mov di, conf_wm_word
        mov sp, bp
        pop bp
        pop dx
        pop cx
        pop bx
        pop ax
        add sp, 4                       ; (SI and DI: the message's now)
        stc
        ret
.skip:  cmp byte [si], ' '              ; past the spaces and commas between two names
        je .next
        cmp byte [si], ','
        jne .skipped
.next:  inc si
        jmp .skip
.skipped:
        ret

; conf_wm_bind_check: check a binding's dispatcher and its argument, and give both as numbers.
;   in:  BX = the binding (a conf_bind_t, as conf_parse gives it to its callback)
;   out: CF clear, AL = the dispatcher (CONF_WM_ACT_*), AH = its argument (a CONF_WM_DIR_*, a workspace 1-9, or 0);
;        or CF set with SI = a message and DI = what it is about (the dispatcher, or the argument)
conf_wm_bind_check:
        push bx
        push cx
        mov si, [bx + conf_bind_t.dispatcher]
        push bx
        mov bx, conf_wm_dispatchers
        call conf_lookup                ; AL = the dispatcher
        pop bx
        jc .unknown
        mov si, [bx + conf_bind_t.argument]
        mov cl, al                      ; CL = the dispatcher
        mov bl, al
        xor bh, bh
        mov al, [conf_wm_arg_kinds + bx]
        cmp al, CONF_WM_ARG_DIR
        je .dir
        cmp al, CONF_WM_ARG_NUMBER
        je .number
        cmp al, CONF_WM_ARG_PAIR
        je .pair
        xor ah, ah                      ; none, or a command: its rule checked, the rest not read here
        cmp al, CONF_WM_ARG_COMMAND
        jne .ok
        push ax
        call conf_wm_exec_rule
        pop ax
        jc .bad
        xor ah, ah
        jmp .ok
.dir:   mov al, [si]
        call char_lower
        xor bx, bx
.letter:
        cmp [conf_wm_dir_letters + bx], al
        je .found
        inc bx
        cmp bx, CONF_WM_DIRS
        jb .letter
        jmp .not_dir
.found: cmp byte [si + 1], 0            ; one letter, nothing after it
        jne .not_dir
        mov ah, bl
        jmp .ok
.not_dir:
        mov di, si
        mov si, conf_wm_msg_direction
        jmp .bad
.number:
        push si
        call conf_int                   ; AX = the number
        pop si
        jc .not_ws
        cmp ax, 1
        jb .not_ws
        cmp ax, CONF_WM_WORKSPACES
        ja .not_ws
        mov ah, al
        jmp .ok
.not_ws:
        mov di, si
        mov si, conf_wm_msg_workspace
        jmp .bad
.pair:  call conf_wm_pair_check         ; conf_wm_pair = dx, dy (SI, DI: its message)
        jc .bad
        xor ah, ah
        jmp .ok
.unknown:
        mov di, si
        mov si, conf_wm_msg_dispatcher
.bad:   pop cx
        pop bx
        stc
        ret
.ok:    mov al, cl
        pop cx
        pop bx
        clc
        ret

%include "lib/conf_wm_rules.inc"       ; rules, moves and animation lines
