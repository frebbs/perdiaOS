; lib/palette.inc: perdiaOS's sixteen colours, "perdia night": the one table the kernel and the window server share.
;
; Job: say what each of the screen's 16 colours is. Mode 12h gives every pixel a number from 0 to 15; the VGA's DAC
; (its palette chip: 256 entries of red, green and blue, 6 bits each, written through ports 3C8h and 3C9h) turns the
; number into the light the monitor shows. The kernel loads entries 0-15 from this table at boot and again whenever
; the console takes the screen back (kernel/drivers/vga_gfx.inc); the window server starts from the same table and
; may load another theme over it while the screen is its own (user/wm/theme.inc).
;
; Decided 2026-12-07: a dark theme with neon accents in place of the IBM PC's 16 colours. The numbers follow ANSI's
; order (the order of "ESC [ 3n m": black, red, green, yellow, blue, magenta, cyan, white; 8-15 the bright ones), so
; a terminal's colour n is palette entry n and nothing has to be translated, and each number keeps a ROLE that
; programs may rely on whatever theme is loaded:
;    0  the background (near black)         8  lines, borders, dimmed decoration
;    7  text                               15  bright text, headings
;   14  THE accent: focus and selection (black text on it); 12 and 13 the second accents
;   10  good, 11 a warning, 9 an error;    1-6 the plain hues for terminal programs
; A theme changes the shades, never the roles or the hues.
;
; PERDIA_PALETTE emits the 48 bytes (16 entries of red, green, blue, each 0-63); tests/boot_test.py reads the lines
; below to know what colour a pixel of QEMU's picture is, so they stay one entry a line in this form.

PALETTE_COLOURS     equ 16
PALETTE_RGB         equ 3               ; bytes an entry: red, green, blue
PALETTE_SIZE        equ PALETTE_COLOURS * PALETTE_RGB

%macro PERDIA_PALETTE 0
        db 0x01, 0x01, 0x02             ;  0 background  #05060a
        db 0x2F, 0x04, 0x0F             ;  1 red         #be123c
        db 0x19, 0x28, 0x03             ;  2 green       #65a30d
        db 0x36, 0x1D, 0x01             ;  3 amber       #d97706
        db 0x13, 0x11, 0x39             ;  4 indigo      #4f46e5
        db 0x30, 0x09, 0x34             ;  5 magenta     #c026d3
        db 0x03, 0x29, 0x31             ;  6 teal        #0ea5c6
        db 0x30, 0x33, 0x36             ;  7 text        #c3ccd8
        db 0x0D, 0x0F, 0x17             ;  8 line        #343e5c
        db 0x3E, 0x1C, 0x21             ;  9 rose        #fb7185
        db 0x28, 0x39, 0x0D             ; 10 lime        #a3e635
        db 0x3E, 0x2F, 0x09             ; 11 yellow      #fbbf24
        db 0x29, 0x22, 0x3E             ; 12 violet      #a78bfa
        db 0x3A, 0x1E, 0x3E             ; 13 pink        #e879f9
        db 0x08, 0x34, 0x3B             ; 14 cyan        #22d3ee
        db 0x39, 0x3B, 0x3C             ; 15 bright text #e6edf3
%endmacro

        section .text
