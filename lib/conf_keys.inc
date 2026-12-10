; lib/conf_keys.inc: the names of keys and modifiers in a configuration file, and the codes they stand for.
;
; Job: turn the names a configuration file writes in a key binding ("bind = ALT SHIFT, left, swapwindow, l") into
; what perdiaOS's keyboard driver reports for a key event (kernel/drivers/kbd.inc): the KEY CODE, which is the key's
; scan code set 1 MAKE code without the E0h prefix (A is 1Eh, Enter 1Ch, the grey Up arrow and the keypad's 8 both
; 48h), and the MODIFIER BITS held with it (Shift 1, Ctrl 2, Alt 4: the driver's KBD_MOD_*). The names are
; Hyprland's, which come from X11's key names (Return, space, Escape, Page_Up), with shorter aliases (ENTER, ESC,
; PGUP); case does not matter. A key's first name in the table is its usual one, which conf_lookup_name gives back
; for printing.
;
; The PS/2's keyboard has no Windows key, so SUPER (and its other names, WIN, LOGO, MOD4) means Alt here: a
; configuration written for Hyprland with "$mod = SUPER" works unchanged (PLAN.md, "The graphical system").
;
; This file is in lib/ and so may not use the driver's constants; the codes below are written as numbers, and the
; repo.conf_keys test (tests/conf_keys_test.py) checks every one against kernel/drivers/kbd.inc: the characters of
; its kbd_plain table for letters, digits and punctuation, and its KBD_KEY_* and KBD_MOD_* constants for the rest.
;
; The tables are lists of (value, name) records, each "db value, name, 0", ended by CONF_TABLE_END; conf_lookup and
; conf_lookup_name read them (lib/conf_values.inc reads its booleans the same way).

CONF_TABLE_END      equ 0xFF            ; ends a name table: no key code, modifier set or boolean has this value
CONF_MOD_SHIFT      equ 0x01            ; the modifier bits: the keyboard driver's KBD_MOD_SHIFT,
CONF_MOUSE_LEFT     equ 0xF0            ; a mouse button as a bind's "key": codes no key of the keyboard has
CONF_MOUSE_RIGHT    equ 0xF1
CONF_MOUSE_MIDDLE   equ 0xF2
CONF_MOD_CTRL       equ 0x02            ; KBD_MOD_CTRL,
CONF_MOD_ALT        equ 0x04            ; KBD_MOD_ALT

; CONF_NAME value, "name": one record of a name table.
%macro CONF_NAME 2
        db %1, %2, 0
%endmacro

        section .rodata
; The keys, by key code (set-1 make code). Rows of the main keyboard first, then the keys with names.
conf_key_names:
        CONF_NAME 0xF0, "mouse:272"     ; the mouse's buttons (CONF_MOUSE_*), by Linux's event codes, as Hyprland's
        CONF_NAME 0xF1, "mouse:273"     ; "bindm = ALT, mouse:272, movewindow" names them: left, right, middle
        CONF_NAME 0xF2, "mouse:274"
        CONF_NAME 0x1E, "A"
        CONF_NAME 0x30, "B"
        CONF_NAME 0x2E, "C"
        CONF_NAME 0x20, "D"
        CONF_NAME 0x12, "E"
        CONF_NAME 0x21, "F"
        CONF_NAME 0x22, "G"
        CONF_NAME 0x23, "H"
        CONF_NAME 0x17, "I"
        CONF_NAME 0x24, "J"
        CONF_NAME 0x25, "K"
        CONF_NAME 0x26, "L"
        CONF_NAME 0x32, "M"
        CONF_NAME 0x31, "N"
        CONF_NAME 0x18, "O"
        CONF_NAME 0x19, "P"
        CONF_NAME 0x10, "Q"
        CONF_NAME 0x13, "R"
        CONF_NAME 0x1F, "S"
        CONF_NAME 0x14, "T"
        CONF_NAME 0x16, "U"
        CONF_NAME 0x2F, "V"
        CONF_NAME 0x11, "W"
        CONF_NAME 0x2D, "X"
        CONF_NAME 0x15, "Y"
        CONF_NAME 0x2C, "Z"
        CONF_NAME 0x0B, "0"
        CONF_NAME 0x02, "1"
        CONF_NAME 0x03, "2"
        CONF_NAME 0x04, "3"
        CONF_NAME 0x05, "4"
        CONF_NAME 0x06, "5"
        CONF_NAME 0x07, "6"
        CONF_NAME 0x08, "7"
        CONF_NAME 0x09, "8"
        CONF_NAME 0x0A, "9"
        CONF_NAME 0x0C, "MINUS"
        CONF_NAME 0x0D, "EQUAL"
        CONF_NAME 0x1A, "BRACKETLEFT"
        CONF_NAME 0x1B, "BRACKETRIGHT"
        CONF_NAME 0x27, "SEMICOLON"
        CONF_NAME 0x28, "APOSTROPHE"
        CONF_NAME 0x29, "GRAVE"
        CONF_NAME 0x2B, "BACKSLASH"
        CONF_NAME 0x33, "COMMA"
        CONF_NAME 0x34, "PERIOD"
        CONF_NAME 0x35, "SLASH"
        CONF_NAME 0x1C, "RETURN"
        CONF_NAME 0x1C, "ENTER"
        CONF_NAME 0x39, "SPACE"
        CONF_NAME 0x0F, "TAB"
        CONF_NAME 0x01, "ESCAPE"
        CONF_NAME 0x01, "ESC"
        CONF_NAME 0x0E, "BACKSPACE"
        CONF_NAME 0x3B, "F1"
        CONF_NAME 0x3C, "F2"
        CONF_NAME 0x3D, "F3"
        CONF_NAME 0x3E, "F4"
        CONF_NAME 0x3F, "F5"
        CONF_NAME 0x40, "F6"
        CONF_NAME 0x41, "F7"
        CONF_NAME 0x42, "F8"
        CONF_NAME 0x43, "F9"
        CONF_NAME 0x44, "F10"
        CONF_NAME 0x57, "F11"
        CONF_NAME 0x58, "F12"
        CONF_NAME 0x4B, "LEFT"
        CONF_NAME 0x4D, "RIGHT"
        CONF_NAME 0x48, "UP"
        CONF_NAME 0x50, "DOWN"
        CONF_NAME 0x47, "HOME"
        CONF_NAME 0x4F, "END"
        CONF_NAME 0x49, "PAGE_UP"
        CONF_NAME 0x49, "PRIOR"
        CONF_NAME 0x49, "PGUP"
        CONF_NAME 0x51, "PAGE_DOWN"
        CONF_NAME 0x51, "NEXT"
        CONF_NAME 0x51, "PGDN"
        CONF_NAME 0x52, "INSERT"
        CONF_NAME 0x53, "DELETE"
        db CONF_TABLE_END

; The modifiers. The first three are the names printed, in the order a key's modifiers are printed (CTRL+ALT+SHIFT).
conf_mod_names:
        CONF_NAME CONF_MOD_CTRL, "CTRL"
        CONF_NAME CONF_MOD_ALT, "ALT"
        CONF_NAME CONF_MOD_SHIFT, "SHIFT"
        CONF_NAME CONF_MOD_CTRL, "CONTROL"
        CONF_NAME CONF_MOD_ALT, "MOD1"
        CONF_NAME CONF_MOD_ALT, "SUPER"         ; no Windows key on the PS/2: Super is Alt
        CONF_NAME CONF_MOD_ALT, "WIN"
        CONF_NAME CONF_MOD_ALT, "LOGO"
        CONF_NAME CONF_MOD_ALT, "MOD4"
        db CONF_TABLE_END

        section .text

; conf_lookup: find a name in a name table, ignoring case.
;   in:  BX = the table (records "db value, name, 0", ended by CONF_TABLE_END), SI = the name (zero-terminated)
;   out: CF clear and AL = the value when the name is there; CF set when it is not
conf_lookup:
        push bx
        push di
.next:  mov al, [bx]
        cmp al, CONF_TABLE_END
        je .none
        lea di, [bx + 1]
        call str_equal_nocase
        jnc .found
        mov bx, di
.skip:  inc bx                          ; past the record's name and its zero
        cmp byte [bx - 1], 0
        jne .skip
        jmp .next
.found: mov al, [bx]
        pop di
        pop bx
        clc
        ret
.none:  pop di
        pop bx
        stc
        ret

; conf_lookup_name: a value's first name in a name table (its usual name, for printing).
;   in:  BX = the table, AL = the value
;   out: CF clear and SI = the name when a record has that value; CF set when none has
conf_lookup_name:
        push bx
.next:  cmp byte [bx], CONF_TABLE_END
        je .none
        cmp [bx], al
        je .found
.skip:  inc bx
        cmp byte [bx], 0
        jne .skip
        inc bx                          ; past the zero: the next record
        jmp .next
.found: lea si, [bx + 1]
        pop bx
        clc
        ret
.none:  pop bx
        stc
        ret
