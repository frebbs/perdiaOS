; user/bin/cmos.asm: /bin/cmos: show the machine's configuration in CMOS memory, or write a valid one.
;
; Job: an AT-class BIOS keeps the machine's configuration in the battery-backed CMOS memory beside the clock, and
; checks it at every power-on; IBM's PS/2s set it from the Reference Diskette. This program reads it through
; /dev/nvram (CMOS byte 0Eh + n is the file's byte n: kernel/fs/dev.inc) and shows the bytes the BIOS checks, in the
; IBM AT's layout:
;   0Eh  diagnostic status, the BIOS's own findings at power-on: bit 7 the battery ran down (POST error 161), bit 6
;        the checksum is wrong (162), bit 5 the configuration does not match the machine (162), bit 4 the memory
;        size does not match (164), bit 3 the hard disk did not start, bit 2 the time is not valid (163)
;   10h  the floppy drives' types: A: in the high nibble, B: in the low (0 none, 1 360 KB, 2 1.2 MB, 3 720 KB,
;        4 1.44 MB)
;   12h  the hard disks' types: C: high nibble, D: low (0 none; 1-14 a type of the BIOS's table; 15: see 19h/1Ah)
;   14h  equipment: bits 7-6 the floppy drives less one, bits 5-4 the display (00 EGA or VGA), bit 1 a maths
;        coprocessor, bit 0 floppy drives fitted
;   15h-16h  base memory in KB (low byte first); 17h-18h extended memory (above 1 MB) in KB; 30h-31h the extended
;        memory the BIOS counted at power-on
;   2Eh-2Fh  the checksum: the 16-bit sum of the bytes 10h-2Dh, high byte first
; IBM's PS/2 Model 30-286 keeps two more (docs/HARDWARE.md): its hard disk's type in 11h (a whole byte, which the
; BIOS compares with the type its XTA controller reports), and in place of the AT's sum it checks a CRC-16 of the
; bytes 10h-31h (lib/crc.inc), kept at 32h (high byte) and 33h (low byte). On an AT, 32h is the century: the
; report shows 32h-33h on every machine and says whether they hold the CRC a PS/2 wants; on an AT they do not.
; "cmos fix" writes a configuration that is valid for this machine: no errors in 0Eh, drive A: a 1.44 MB drive and
; no B: (10h = 40h), hard disk C: of type 9 (12h = 90h: 900 cylinders, 15 heads, 17 sectors in the AT's table, the
; PS/2 Model 30-286's 112 MB XTA drive; and 11h = 09h, where the PS/2's BIOS reads it), the equipment byte (one floppy drive, VGA, the coprocessor when one is
; found), 640 KB of base memory, and the extended memory sysinfo reports (which the BIOS counted). The kernel works
; the checksum out again after the write, and on the PS/2 the CRC (kernel/drivers/cmos.inc); this program writes
; only 0Eh-31h, never 32h. Decided 2026-12-07: 11h is written on every machine, as this program cannot tell an AT
; from a PS/2; on an AT the byte is not used by the BIOS's checks. docs/HARDWARE.md says what the BIOS checks and what
; is still to be seen on the real machine. The time is set apart, with date -s (an invalid time is error 163).

NV_BASE             equ 0x0E            ; the CMOS byte that is /dev/nvram's first
NV_DIAG             equ 0x0E - NV_BASE  ; offsets in the file of the bytes used here
NV_FLOPPY           equ 0x10 - NV_BASE
NV_DISK_PS2         equ 0x11 - NV_BASE
NV_DISK             equ 0x12 - NV_BASE
NV_EQUIPMENT        equ 0x14 - NV_BASE
NV_BASE_MEMORY      equ 0x15 - NV_BASE
NV_EXT_MEMORY       equ 0x17 - NV_BASE
NV_SUM_FIRST        equ 0x10 - NV_BASE
NV_SUM_LAST         equ 0x2D - NV_BASE
NV_SUM              equ 0x2E - NV_BASE
NV_EXT_COUNTED      equ 0x30 - NV_BASE
NV_CRC_FIRST        equ 0x10 - NV_BASE  ; the PS/2's CRC: over 10h-31h, kept in 32h-33h (high byte first)
NV_CRC_LAST         equ 0x31 - NV_BASE
NV_CRC              equ 0x32 - NV_BASE
NV_USED             equ 0x32 - NV_BASE  ; the bytes this program writes: 0Eh to 31h
NV_SHOWN            equ 0x34 - NV_BASE  ; the bytes it reads: to 33h
NV_SIZE             equ 0x80 - NV_BASE
EXIT_FAILURE        equ 1
FIX_FLOPPY          equ 0x40            ; A: type 4 (1.44 MB 3.5"), B: none
FIX_DISK            equ 0x90            ; C: type 9 (900 x 15 x 17), D: none
FIX_DISK_PS2        equ 9               ; the PS/2's 11h: C:'s type, 9
FIX_BASE_KB         equ 640
EQUIP_FLOPPIES      equ 0x01            ; equipment: floppy drives fitted (bits 7-6 = 00: one)
EQUIP_FPU           equ 0x02            ; a maths coprocessor
EQUIP_DISPLAY       equ 0x30            ; the display's two bits (00: EGA or VGA)
EQUIP_DRIVES_SHIFT  equ 6
DISPLAY_SHIFT       equ 4
DISK_EXTENDED       equ 0x0F            ; a hard disk nibble of 15: the type is in 19h (C:) or 1Ah (D:)
FLOPPY_TYPES        equ 5               ; the floppy types with a name
NIBBLE_SHIFT        equ 4

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC read, write, open, close, sysinfo, puts, putchar, put_newline, put_udec32, \
                    str_equal_nocase

        section .rodata
cmos_path           db "/dev/nvram", 0
cmos_opt_fix        db "fix", 0
cmos_usage          db "cmos: usage: cmos [fix]", 13, 10, 0
cmos_written        db "cmos: configuration written", 13, 10, 0
cmos_short          db "cmos: /dev/nvram: too short", 13, 10, 0
cmos_cannot_read    db "cmos: cannot read /dev/nvram", 13, 10, 0
cmos_cannot_write   db "cmos: cannot write /dev/nvram", 13, 10, 0
cmos_title          db "CMOS configuration (/dev/nvram):", 13, 10, 0
line_diag           db "  0Eh  diagnostic status  ", 0
line_floppy         db "  10h  floppy drives      ", 0
line_disk           db "  12h  hard disks         ", 0
line_equipment      db "  14h  equipment          ", 0
line_base           db "  15h  base memory        ", 0
line_ext            db "  17h  extended memory    ", 0
line_disk_ps2       db "  11h  PS/2 hard disk     ", 0
line_sum            db "  2Eh  checksum           ", 0
line_crc            db "  32h  PS/2 CRC           ", 0
text_kb             db " KB", 0
text_counted        db " KB (30h, counted at power-on: ", 0
text_counted_end    db " KB)", 13, 10, 0
text_no_errors      db "  no errors", 0
text_drive_a        db "  A: ", 0
text_drive_b        db ", B: ", 0
text_drive_c        db "  C: ", 0
text_drive_d        db ", D: ", 0
text_type           db "type ", 0
text_valid          db "  valid", 13, 10, 0
text_invalid        db "  invalid: the sum of 10h-2Dh is ", 0
text_crc_valid      db "  valid on a PS/2", 13, 10, 0
text_crc_invalid    db "  invalid on a PS/2: the CRC of 10h-31h is ", 0
text_one_drive      db "  1 floppy drive", 0
text_drives         db " floppy drives", 0
text_no_drives      db "  no floppy drives", 0
text_fpu            db ", coprocessor", 0
text_comma          db ",", 0
text_space          db " ", 0
; The diagnostic status's bits, from bit 7 down, and what each says (with the POST error it gives).
diag_names          dw diag_battery, diag_checksum, diag_config, diag_memory, diag_disk, diag_time
DIAG_BITS           equ ($ - diag_names) / 2
diag_battery        db "battery (161)", 0
diag_checksum       db "checksum (162)", 0
diag_config         db "configuration (162)", 0
diag_memory         db "memory size (164)", 0
diag_disk           db "hard disk", 0
diag_time           db "time (163)", 0
floppy_names        dw floppy_none, floppy_360, floppy_1200, floppy_720, floppy_1440
floppy_none         db "none", 0
floppy_360          db '360 KB 5.25"', 0
floppy_1200         db '1.2 MB 5.25"', 0
floppy_720          db '720 KB 3.5"', 0
floppy_1440         db '1.44 MB 3.5"', 0
display_names       dw display_vga, display_40, display_80, display_mono
display_vga         db ", EGA/VGA", 0
display_40          db ", colour 40x25", 0
display_80          db ", colour 80x25", 0
display_mono        db ", monochrome", 0
hex_digits          db "0123456789ABCDEF"

        section .bss
nvram               resb NV_SIZE
cmos_info           resb sysinfo_t_size

        section .text

; main: show the configuration; with "fix", write a valid one first.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1 when /dev/nvram cannot be read or written, or the arguments are wrong
main:
        cmp cx, 1
        je .show
        cmp cx, 2
        jne .usage
        mov si, [si + 2]
        mov di, cmos_opt_fix
        call str_equal_nocase
        jc .usage
        call cmos_load
        jc .failed
        call cmos_fix
        jc .failed
        mov si, cmos_written
        call puts
.show:  call cmos_load
        jc .failed
        call cmos_show
        xor ax, ax
        ret
.usage: mov si, cmos_usage
        call puts
        mov ax, EXIT_FAILURE
        ret
.failed:
        mov ax, EXIT_FAILURE
        ret

; cmos_load: read /dev/nvram into nvram.
;   in:  nothing
;   out: CF clear; or CF set when it cannot be read (the reason has been printed)
cmos_load:
        push ax
        push bx
        push cx
        push dx
        mov bx, cmos_path
        xor cx, cx                      ; O_RDONLY
        call open
        jc .error
        mov bx, ax
        mov cx, nvram
        mov dx, NV_SIZE
        call read
        pushf
        push ax
        call close
        pop ax
        popf
        jc .error
        cmp ax, NV_SHOWN
        jb .short
        clc
        jmp .done
.short: mov si, cmos_short
        call puts
        stc
        jmp .done
.error: mov si, cmos_cannot_read
        call puts
        stc
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; cmos_fix: put a valid configuration for this machine into nvram, and write it to /dev/nvram (the kernel makes
; the checksum right).
;   in:  nothing
;   out: CF clear; or CF set when it cannot be written (the reason has been printed)
cmos_fix:
        push ax
        push bx
        push cx
        push dx
        mov byte [nvram + NV_DIAG], 0
        mov byte [nvram + NV_FLOPPY], FIX_FLOPPY
        mov byte [nvram + NV_DISK], FIX_DISK
        mov byte [nvram + NV_DISK_PS2], FIX_DISK_PS2
        mov al, EQUIP_FLOPPIES
        call cmos_has_fpu
        jnc .equipment
        or al, EQUIP_FPU
.equipment:
        mov [nvram + NV_EQUIPMENT], al
        mov word [nvram + NV_BASE_MEMORY], FIX_BASE_KB
        mov bx, cmos_info
        call sysinfo
        mov ax, [cmos_info + sysinfo_t.totalhigh]   ; extended memory in KB (mem_unit is 1 KB)
        mov [nvram + NV_EXT_MEMORY], ax
        mov [nvram + NV_EXT_COUNTED], ax
        mov bx, cmos_path
        mov cx, O_WRONLY
        call open
        jc .error
        mov bx, ax
        mov cx, nvram
        mov dx, NV_USED
        call write
        pushf
        push ax
        call close
        pop ax
        popf
        jc .error
        clc
        jmp .done
.error: mov si, cmos_cannot_write
        call puts
        stc
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; cmos_has_fpu: is a maths coprocessor fitted? The kernel looked when it started (FNINIT, FNSTSW:
; kernel/proc/fpu.inc) and says so in sysinfo; a program does not look itself, because on a machine without one the
; kernel ends a program at its first FPU instruction.
;   in:  nothing
;   out: CF set when there is one
cmos_has_fpu:
        push ax
        push bx
        mov bx, cmos_info
        call sysinfo
        cmp byte [cmos_info + sysinfo_t.fpu], 1
        cmc                             ; (CMP left CF set when the byte was 0)
        pop bx
        pop ax
        ret

; cmos_show: print the configuration in nvram, a line per item.
;   in:  nothing
;   out: nothing
cmos_show:
        mov si, cmos_title
        call puts
        mov si, line_diag
        mov al, [nvram + NV_DIAG]
        call show_byte
        call show_diag
        call put_newline
        mov si, line_floppy
        mov al, [nvram + NV_FLOPPY]
        call show_byte
        call show_floppies
        call put_newline
        mov si, line_disk_ps2
        mov al, [nvram + NV_DISK_PS2]
        call show_byte
        call show_disk_ps2
        call put_newline
        mov si, line_disk
        mov al, [nvram + NV_DISK]
        call show_byte
        call show_disks
        call put_newline
        mov si, line_equipment
        mov al, [nvram + NV_EQUIPMENT]
        call show_byte
        call show_equipment
        call put_newline
        mov si, line_base
        call puts
        mov ax, [nvram + NV_BASE_MEMORY]
        call put_kb
        call put_newline
        mov si, line_ext
        call puts
        mov ax, [nvram + NV_EXT_MEMORY]
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, text_counted
        call puts
        mov ax, [nvram + NV_EXT_COUNTED]
        call put_udec32
        mov si, text_counted_end
        call puts
        call show_checksum
        jmp show_crc

; show_byte: the start of a line: its title, then a byte in hexadecimal.
;   in:  SI = the title, AL = the byte
;   out: nothing
show_byte:
        call puts
        call put_hex8
        ret

; show_diag: the diagnostic status's set bits by name, or "no errors".
;   in:  AL = the status byte
;   out: nothing
show_diag:
        push ax
        push bx
        push cx
        push si
        test al, al
        jnz .bits
        mov si, text_no_errors
        call puts
        jmp .done
.bits:  xor bx, bx
        mov cx, DIAG_BITS
        mov si, text_space
.bit:   shl al, 1                       ; bit 7 first
        jnc .next
        call puts                       ; a space before the first name, a comma before the others
        push si
        mov si, [diag_names + bx]
        call puts
        pop si
        mov si, text_comma
.next:  add bx, 2
        loop .bit
.done:  pop si
        pop cx
        pop bx
        pop ax
        ret

; show_floppies: the floppy drives' types: "A: 1.44 MB 3.5", B: none".
;   in:  AL = the byte (A: in the high nibble)
;   out: nothing
show_floppies:
        push si
        mov si, text_drive_a
        call puts
        push ax
        mov cl, NIBBLE_SHIFT
        shr al, cl
        call put_floppy
        pop ax
        mov si, text_drive_b
        call puts
        and al, 0x0F
        call put_floppy
        pop si
        ret

; put_floppy: a floppy drive's type by name, or "type n".
;   in:  AL = the type
;   out: nothing
put_floppy:
        push ax
        push bx
        push si
        cmp al, FLOPPY_TYPES
        jae .number
        mov bl, al
        xor bh, bh
        shl bx, 1
        mov si, [floppy_names + bx]
        call puts
        jmp .done
.number:
        call put_type
.done:  pop si
        pop bx
        pop ax
        ret

; show_disks: the hard disks' types: "C: type 9, D: none".
;   in:  AL = the byte (C: in the high nibble)
;   out: nothing
show_disks:
        push si
        mov si, text_drive_c
        call puts
        push ax
        mov cl, NIBBLE_SHIFT
        shr al, cl
        mov ah, [nvram + 0x19 - NV_BASE]    ; C:'s type when the nibble is 15
        call put_disk
        pop ax
        mov si, text_drive_d
        call puts
        and al, 0x0F
        mov ah, [nvram + 0x1A - NV_BASE]    ; D:'s
        call put_disk
        pop si
        ret

; put_disk: a hard disk's type: "none", or "type n".
;   in:  AL = its nibble, AH = its byte in 19h or 1Ah (used when the nibble is 15)
;   out: nothing
put_disk:
        push ax
        push si
        test al, al
        jnz .type
        mov si, floppy_none
        call puts
        jmp .done
.type:  cmp al, DISK_EXTENDED
        jne .put
        mov al, ah
.put:   call put_type
.done:  pop si
        pop ax
        ret

; put_type: "type n".
;   in:  AL = n
;   out: nothing
put_type:
        push ax
        push cx
        push dx
        push si
        mov si, text_type
        call puts
        xor ah, ah
        xor dx, dx
        xor cx, cx
        call put_udec32
        pop si
        pop dx
        pop cx
        pop ax
        ret

; show_equipment: the equipment byte in words: "1 floppy drive, EGA/VGA, coprocessor".
;   in:  AL = the byte
;   out: nothing
show_equipment:
        push ax
        push bx
        push cx
        push dx
        push si
        mov bl, al                      ; BL = the byte
        test bl, EQUIP_FLOPPIES
        jnz .drives
        mov si, text_no_drives
        call puts
        jmp .display
.drives:
        mov cl, EQUIP_DRIVES_SHIFT
        shr al, cl
        mov si, text_one_drive
        test al, al
        jz .one
        inc al
        xor ah, ah
        xor dx, dx
        mov cx, 3                       ; "  2"
        call put_udec32
        mov si, text_drives
.one:   call puts
.display:
        mov al, bl
        and al, EQUIP_DISPLAY
        mov cl, DISPLAY_SHIFT - 1       ; the two bits times 2: an index into display_names
        shr al, cl
        xor ah, ah
        mov si, ax
        mov si, [display_names + si]
        call puts
        test bl, EQUIP_FPU
        jz .done
        mov si, text_fpu
        call puts
.done:  pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; show_checksum: the checksum kept in 2Eh-2Fh and whether it is the sum of 10h-2Dh.
;   in:  nothing
;   out: nothing
show_checksum:
        mov si, line_sum
        call puts
        mov ah, [nvram + NV_SUM]        ; high byte first
        mov al, [nvram + NV_SUM + 1]
        call put_hex16
        xor dx, dx                      ; DX = the sum
        mov bx, NV_SUM_FIRST
.add:   mov al, [nvram + bx]
        xor ah, ah
        add dx, ax
        inc bx
        cmp bx, NV_SUM_LAST
        jbe .add
        mov ah, [nvram + NV_SUM]
        mov al, [nvram + NV_SUM + 1]
        cmp ax, dx
        jne .invalid
        mov si, text_valid
        call puts
        ret
.invalid:
        mov si, text_invalid
        call puts
        mov ax, dx
        call put_hex16
        call put_newline
        ret

; show_disk_ps2: the PS/2's hard disk type byte (11h): "C: type 9", or "C: none".
;   in:  AL = the byte
;   out: nothing
show_disk_ps2:
        push si
        mov si, text_drive_c
        call puts
        mov ah, al                      ; a whole byte: never the AT's 15 for "see 19h"
        call put_disk
        pop si
        ret

; show_crc: the PS/2's CRC kept in 32h-33h and whether it is the CRC of 10h-31h (lib/crc.inc).
;   in:  nothing
;   out: nothing
show_crc:
        mov si, line_crc
        call puts
        mov ah, [nvram + NV_CRC]        ; high byte first
        mov al, [nvram + NV_CRC + 1]
        call put_hex16
        mov dx, CRC16_CCITT_INIT        ; DX = the CRC
        mov bx, NV_CRC_FIRST
.byte:  mov al, [nvram + bx]
        call crc16_ccitt_byte
        inc bx
        cmp bx, NV_CRC_LAST
        jbe .byte
        mov ah, [nvram + NV_CRC]
        mov al, [nvram + NV_CRC + 1]
        cmp ax, dx
        jne .invalid
        mov si, text_crc_valid
        call puts
        ret
.invalid:
        mov si, text_crc_invalid
        call puts
        mov ax, dx
        call put_hex16
        call put_newline
        ret

; put_kb: a number of KB: "640 KB".
;   in:  AX = the number
;   out: nothing
put_kb:
        push cx
        push dx
        push si
        xor dx, dx
        xor cx, cx
        call put_udec32
        mov si, text_kb
        call puts
        pop si
        pop dx
        pop cx
        ret

; put_hex16: a word in hexadecimal, as "05A3h".
;   in:  AX = the word
;   out: nothing
put_hex16:
        push ax
        mov al, ah
        call put_hex_digits
        pop ax
        jmp put_hex8

; put_hex8: a byte in hexadecimal, as "40h".
;   in:  AL = the byte
;   out: nothing
put_hex8:
        call put_hex_digits
        push ax
        mov al, 'h'
        call putchar
        pop ax
        ret

; put_hex_digits: a byte's two hexadecimal digits.
;   in:  AL = the byte
;   out: nothing
put_hex_digits:
        push ax
        push bx
        push cx
        mov bx, hex_digits
        mov ah, al
        mov cl, NIBBLE_SHIFT
        shr al, cl
        xlatb
        call putchar
        mov al, ah
        and al, 0x0F
        xlatb
        call putchar
        pop cx
        pop bx
        pop ax
        ret

%include "lib/crc.inc"                  ; the PS/2's CRC (static: the shared C library does not hold it)
%include "user/libc/libc_shared.inc"
