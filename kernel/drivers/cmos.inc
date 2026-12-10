; kernel/drivers/cmos.inc: the real-time clock and its CMOS memory (a Motorola MC146818 or a chip like it).
;
; Job: read and set the clock, and read and write the bytes of battery-backed memory beside it. Every AT-class PC
; (the IBM AT, the PS/2 Model 30-286, QEMU's PC) has this chip: a clock that keeps counting while the machine is off,
; and a small RAM, both kept alive by a battery. It is reached through two ports:
;   70h  the index: which byte the next access to 71h reaches (bits 0-6). Bit 7 is not the chip's: on an AT it
;        switches off the CPU's non-maskable interrupt (NMI) while it is set. The port is write-only on an AT (a
;        read gives no index back; QEMU gives FFh), so the driver cannot find the bit by reading it: it keeps it in
;        cmos_nmi_bit, clear as the BIOS leaves it after its self-test (NMI on), and writes it with every index.
;   71h  the data: reads or writes the byte the index chose.
; An index and its data access go together, so interrupts are off between them.
;
; THE BYTES. 00h-0Dh are the clock; the rest is memory that the BIOS uses for the machine's configuration:
;   00h seconds, 02h minutes, 04h hours, 06h day of the week (1 = Sunday), 07h day of the month, 08h month,
;   09h year (two digits); 01h, 03h, 05h the alarm (not used)
;   0Ah register A: bit 7 UIP, "update in progress": once a second the chip spends about 2 ms moving the time on,
;       and reads then may give half old, half new values; bits 4-6 the divider (010b: the 32.768 kHz crystal, the
;       clock runs; anything else stops it); bits 0-3 the rate of the periodic interrupt (0110b: 1024 Hz)
;   0Bh register B: bit 7 SET (the clock stops while the time is written), bit 2 DM (1: the values are binary,
;       0: BCD, two decimal digits in a byte, 59 seconds as 59h), bit 1 24/12 (1: hours 0-23; 0: 1-12 with bit 7
;       for PM), bits 4-6 the interrupt enables (not used), bit 0 summer time (left as found)
;   0Ch register C (the interrupt flags), 0Dh register D: bit 7 VRT, clear when the battery has run down
;   0Eh-3Fh the BIOS's configuration (the AT's layout, docs/HARDWARE.md; /bin/cmos shows it), 40h-7Fh more memory
; The BIOS chooses BCD or binary and 12 or 24 hours (IBM's: BCD, 24 hours); the driver reads register B and
; follows it, in both directions.
;
; THE CENTURY. The chip counts two digits of year; the BIOS keeps the century in a memory byte of its own: 32h on
; an IBM AT and the machines that copy it (QEMU among them), 37h on IBM's PS/2s. Decided 2026-12-07: cmos_init asks
; the BIOS which machine this is (int 15h AH=C0h: its model and submodel bytes) and takes 37h for the PS/2 Model
; 30-286 (model FCh, submodel 09h), as 86Box's emulation of that machine keeps it (its NVR_PS parameters), and 32h
; for every other machine. A century byte that holds no century (19 to 21) is not trusted: then, as Linux does,
; two-digit years 70-99 are 19xx and 00-69 are 20xx. Setting the clock writes the century byte too.
;
; THE CHECKS. An AT-class BIOS checks the configuration at power-on; a wrong check is POST error 162. The IBM AT's
; check is the 16-bit sum of 10h-2Dh, kept at 2Eh-2Fh. IBM's PS/2 Model 30-286 checks a CRC-16 instead (lib/crc.inc:
; CRC-16/CCITT-FALSE) of 10h-31h, kept at 32h (high byte) and 33h (low byte): free on that machine, whose century is
; at 37h, but the century itself on an AT. cmos_update_checksum writes the AT's sum on every machine (the PS/2's
; CRC covers it, and leaves it alone) and, on the machine cmos_init found to be the PS/2, the CRC after it.
; Decided 2026-12-07: the PS/2's layout (the century at 37h, the CRC at 32h-33h) is one choice, made by cmos_init
; from the model the BIOS reports; a kernel assembled with PERDIA_PS2_CMOS takes it on any machine, so that the
; short check can test the CRC under QEMU.
; Decided 2026-12-10: a kernel assembled with PERDIA_TEST_RTC_BINARY sets register B to binary and 12 hours in
; cmos_init (the rtc.binary12 tests), so that the driver's paths for both modes are run; the normal kernel has none
; of its bytes.
; Decided 2026-12-07: perdiaOS keeps the clock in UTC, as Linux and other UNIX systems do; DOS and Windows keep
; local time in it.

CMOS_INDEX          equ 0x70
CMOS_DATA           equ 0x71
CMOS_NMI_OFF        equ 0x80            ; port 70h, bit 7: NMI disabled while set
CMOS_SECONDS        equ 0x00
CMOS_MINUTES        equ 0x02
CMOS_HOURS          equ 0x04
CMOS_WEEKDAY        equ 0x06
CMOS_DAY            equ 0x07
CMOS_MONTH          equ 0x08
CMOS_YEAR           equ 0x09
CMOS_REG_A          equ 0x0A
CMOS_REG_B          equ 0x0B
CMOS_A_UIP          equ 0x80            ; register A: an update is in progress
CMOS_A_DIVIDER      equ 0x70            ; register A: the divider bits
CMOS_A_RUNNING      equ 0x20            ;   010b: the 32.768 kHz crystal; the clock runs
CMOS_A_START        equ 0x26            ; register A as the BIOS sets it: the clock running, the rate 1024 Hz
CMOS_B_SET          equ 0x80            ; register B: the clock is stopped while the time is set
CMOS_B_BINARY       equ 0x04            ; register B: binary values (clear: BCD)
CMOS_B_24_HOUR      equ 0x02            ; register B: hours 0-23 (clear: 1-12 and CMOS_HOUR_PM)
CMOS_HOUR_PM        equ 0x80            ; in 12-hour mode, the hours byte's bit 7: after noon
CMOS_SUM_FIRST      equ 0x10            ; the AT's checksum: the 16-bit sum of the bytes 10h to 2Dh,
CMOS_SUM_LAST       equ 0x2D
CMOS_SUM_HIGH       equ 0x2E            ; kept in 2Eh (high byte) and 2Fh (low byte)
CMOS_SUM_LOW        equ 0x2F
CMOS_CRC_FIRST      equ 0x10            ; the PS/2's CRC: over the bytes 10h to 31h,
CMOS_CRC_LAST       equ 0x31
CMOS_CRC_HIGH       equ 0x32            ; kept in 32h (high byte) and 33h (low byte)
CMOS_CRC_LOW        equ 0x33
CMOS_CENTURY_AT     equ 0x32            ; where the century is kept: an AT, and most PCs
CMOS_CENTURY_PS2    equ 0x37            ; IBM's PS/2s
CMOS_UPDATE_TRIES   equ 0xFFFF          ; reads of register A while waiting for an update to end (far more than 2 ms)
CMOS_FIELDS         equ 6               ; the clock's values the driver keeps (cmos_fields), in this order:
CMOS_FIELD_SECOND   equ 0
CMOS_FIELD_MINUTE   equ 1
CMOS_FIELD_HOUR     equ 2
CMOS_FIELD_DAY      equ 3
CMOS_FIELD_MONTH    equ 4
CMOS_FIELD_YEAR     equ 5
HOURS_PER_HALF_DAY  equ 12
YEAR_WINDOW         equ 70              ; without a century: 70-99 are 19xx, 00-69 are 20xx
CENTURY_FIRST       equ 19              ; the centuries a century byte may hold (1970 to 2105, lib/time.inc's range)
CENTURY_LAST        equ 21
BIOS_SYSTEM_CONFIG  equ 0xC0            ; int 15h AH=C0h: ES:BX = the BIOS's configuration table
BIOS_CONFIG_MODEL   equ 2               ; in it: the model byte, then the submodel byte
PS2_M30_286_MODEL   equ 0x09FC          ; the PS/2 Model 30-286: model FCh, submodel 09h (as one word)

        section .rodata
; The clock's registers, in the order the driver keeps their values (cmos_fields, CMOS_FIELD_...).
cmos_field_regs     db CMOS_SECONDS, CMOS_MINUTES, CMOS_HOURS, CMOS_DAY, CMOS_MONTH, CMOS_YEAR
; The largest value of each, and the smallest (in binary).
cmos_field_max      db 59, 59, 23, 31, 12, 99
cmos_field_min      db 0, 0, 0, 1, 1, 0

        section .data
cmos_century        db CMOS_CENTURY_AT  ; the century byte's index (cmos_init)

        section .bss
cmos_ps2_layout     resb 1              ; 1 on the PS/2 (cmos_init): century at 37h, the CRC at 32h-33h
cmos_nmi_bit        resb 1              ; port 70h's bit 7, kept for every index written (0: NMI on)
cmos_fields         resb CMOS_FIELDS    ; the clock's values, in cmos_field_regs's order
cmos_century_value  resb 1
cmos_reg_b          resb 1              ; register B while the time is read or written: BCD or binary, 12 or 24 h

        section .text

; cmos_init: find which layout this machine's configuration has, the AT's or the PS/2's (where the century is
; kept, and the check the BIOS wants), by the model the BIOS reports (see the file's comment). Real mode only.
;   in:  nothing
;   out: nothing (cmos_century, cmos_ps2_layout)
cmos_init:
        push ax
        push bx
        push es
%ifdef PERDIA_TEST_RTC_BINARY
        mov al, CMOS_REG_B              ; a test kernel: the clock counts in binary and in 12 hours (DM set, 24/12
        mov ah, CMOS_B_BINARY           ; clear), as no BIOS here leaves it; the time is set by the test's "date -s"
        call cmos_write
%endif
%ifdef PERDIA_PS2_CMOS
        jmp .ps2                        ; a test kernel: the PS/2's layout on any machine
%endif
        mov ah, BIOS_SYSTEM_CONFIG
        int 0x15                        ; CF set (or AH not 0) on a BIOS that has no table
        jc .done
        test ah, ah
        jnz .done
        cmp word [es:bx + BIOS_CONFIG_MODEL], PS2_M30_286_MODEL
        jne .done
.ps2:   mov byte [cmos_century], CMOS_CENTURY_PS2
        mov byte [cmos_ps2_layout], 1
.done:  pop es
        pop bx
        pop ax
        ret

; cmos_read: read one byte of the clock or its memory.
;   in:  AL = its index (00h-7Fh)
;   out: AL = the byte
cmos_read:
        pushf
        cli                             ; the index and the data go together
        or al, [cmos_nmi_bit]
        out CMOS_INDEX, al
        in al, CMOS_DATA
        popf
        ret

; cmos_write: write one byte of the clock or its memory.
;   in:  AL = its index (00h-7Fh), AH = the byte
;   out: nothing
cmos_write:
        push ax
        pushf
        cli
        or al, [cmos_nmi_bit]
        out CMOS_INDEX, al
        mov al, ah
        out CMOS_DATA, al
        popf
        pop ax
        ret

; cmos_update_checksum: write the AT's checksum of the configuration (bytes 10h-2Dh) into 2Eh-2Fh, and on the PS/2
; its CRC of 10h-31h into 32h-33h after it, as the BIOS checks them at power-on (a wrong one is POST error 162).
;   in:  nothing
;   out: nothing
cmos_update_checksum:
        push ax
        push bx
        push cx
        push dx
        xor bx, bx                      ; BX = the sum
        mov cl, CMOS_SUM_FIRST
.add:   mov al, cl
        call cmos_read
        xor ah, ah
        add bx, ax
        inc cl
        cmp cl, CMOS_SUM_LAST
        jbe .add
        mov al, CMOS_SUM_HIGH
        mov ah, bh
        call cmos_write
        mov al, CMOS_SUM_LOW
        mov ah, bl
        call cmos_write
        cmp byte [cmos_ps2_layout], 1
        jne .done                       ; an AT: 32h is the century
        mov dx, CRC16_CCITT_INIT        ; DX = the CRC (lib/crc.inc), over the sum just written too
        mov cl, CMOS_CRC_FIRST
.crc:   mov al, cl
        call cmos_read
        call crc16_ccitt_byte
        inc cl
        cmp cl, CMOS_CRC_LAST
        jbe .crc
        mov al, CMOS_CRC_HIGH
        mov ah, dh
        call cmos_write
        mov al, CMOS_CRC_LOW
        mov ah, dl
        call cmos_write
.done:  pop dx
        pop cx
        pop bx
        pop ax
        ret

; cmos_from_bcd: a byte of the clock as a number: from BCD, unless register B says the clock counts in binary.
;   in:  AL = the byte; cmos_reg_b = register B
;   out: CF clear and AL = its value; or CF set when it is not BCD (a digit above 9)
cmos_from_bcd:
        test byte [cmos_reg_b], CMOS_B_BINARY
        jnz .ok
        push cx
        mov cx, ax                      ; CH keeps AH, CL the byte
        and al, 0x0F                    ; AL = the units
        cmp al, 9
        ja .bad
        mov ah, cl
        mov cl, 4
        shr ah, cl                      ; AH = the tens
        cmp ah, 9
        ja .bad
        aad                             ; AL = AH * 10 + AL
        mov ah, ch
        pop cx
.ok:    clc
        ret
.bad:   mov ah, ch
        pop cx
        stc
        ret

; cmos_to_bcd: a number as the clock keeps it: in BCD, unless register B says binary.
;   in:  AL = the number (0-99); cmos_reg_b = register B
;   out: AL = the byte for the clock
cmos_to_bcd:
        test byte [cmos_reg_b], CMOS_B_BINARY
        jnz .done
        push cx
        mov ch, ah
        aam                             ; AH = the tens, AL = the units
        mov cl, 4
        shl ah, cl
        or al, ah
        mov ah, ch
        pop cx
.done:  ret

; cmos_hour_value: the hours byte as an hour of the day, 0-23: in 12-hour mode 12 AM is 0 h, and PM adds 12.
;   in:  AL = the byte; cmos_reg_b = register B
;   out: CF clear and AL = the hour; or CF set when it is not BCD
cmos_hour_value:
        test byte [cmos_reg_b], CMOS_B_24_HOUR
        jz .twelve
        jmp cmos_from_bcd
.twelve:
        push cx
        mov ch, al
        and al, ~CMOS_HOUR_PM & 0xFF
        call cmos_from_bcd
        jc .done
        cmp al, HOURS_PER_HALF_DAY
        jne .pm
        xor al, al
.pm:    test ch, CMOS_HOUR_PM
        jz .done                        ; (CF is clear)
        add al, HOURS_PER_HALF_DAY
.done:  pop cx
        ret

; cmos_hour_byte: an hour of the day as the clock keeps it: 0-23, or in 12-hour mode 1-12 with CMOS_HOUR_PM.
;   in:  AL = the hour (0-23); cmos_reg_b = register B
;   out: AL = the byte for the clock
cmos_hour_byte:
        test byte [cmos_reg_b], CMOS_B_24_HOUR
        jz .twelve
        jmp cmos_to_bcd
.twelve:
        push cx
        xor ch, ch                      ; CH = the PM bit
        cmp al, HOURS_PER_HALF_DAY
        jb .am
        sub al, HOURS_PER_HALF_DAY
        mov ch, CMOS_HOUR_PM
.am:    test al, al
        jnz .encode
        mov al, HOURS_PER_HALF_DAY      ; 0 h is 12 AM, 12 h is 12 PM
.encode:
        call cmos_to_bcd
        or al, ch
        pop cx
        ret

; cmos_get_time: read the clock: wait for an update to end, take every field at once, and turn them into numbers,
; hours 0-23 and a full year.
;   in:  BX = a tm_t (lib/time.inc) to fill
;   out: CF clear; or CF set and AX = EIO when the clock never ended an update or holds no valid date
cmos_get_time:
        push ax
        push cx
        push si
        mov cx, CMOS_UPDATE_TRIES
.wait:  pushf
        cli                             ; once UIP reads clear, the next update is at least 244 us away
        mov al, CMOS_REG_A
        call cmos_read
        test al, CMOS_A_UIP
        jz .take
        popf
        loop .wait
        jmp .bad
.take:  xor si, si
.field: mov al, [cmos_field_regs + si]
        call cmos_read
        mov [cmos_fields + si], al
        inc si
        cmp si, CMOS_FIELDS
        jb .field
        mov al, [cmos_century]
        call cmos_read
        mov [cmos_century_value], al
        mov al, CMOS_REG_B
        call cmos_read
        mov [cmos_reg_b], al
        popf
        xor si, si                      ; each field as a number, in its range
.decode:
        mov al, [cmos_fields + si]
        cmp si, CMOS_FIELD_HOUR
        jne .number
        call cmos_hour_value
        jmp .decoded
.number:
        call cmos_from_bcd
.decoded:
        jc .bad
        mov [cmos_fields + si], al
        cmp al, [cmos_field_min + si]
        jb .bad
        cmp al, [cmos_field_max + si]
        ja .bad
        inc si
        cmp si, CMOS_FIELDS
        jb .decode
        mov al, [cmos_fields + CMOS_FIELD_SECOND]
        mov [bx + tm_t.second], al
        mov al, [cmos_fields + CMOS_FIELD_MINUTE]
        mov [bx + tm_t.minute], al
        mov al, [cmos_fields + CMOS_FIELD_HOUR]
        mov [bx + tm_t.hour], al
        mov al, [cmos_fields + CMOS_FIELD_DAY]
        mov [bx + tm_t.day], al
        mov al, [cmos_fields + CMOS_FIELD_MONTH]
        mov [bx + tm_t.month], al
        mov al, [cmos_century_value]    ; the century: from its byte when it holds one, else by the window
        call cmos_from_bcd
        jc .window
        cmp al, CENTURY_FIRST
        jb .window
        cmp al, CENTURY_LAST
        jbe .century
.window:
        mov al, CENTURY_FIRST
        cmp byte [cmos_fields + CMOS_FIELD_YEAR], YEAR_WINDOW
        jae .century
        inc al
.century:
        mov cl, 100
        mul cl                          ; AX = the century's first year
        add al, [cmos_fields + CMOS_FIELD_YEAR]
        adc ah, 0
        mov [bx + tm_t.year], ax
        pop si
        pop cx
        pop ax
        clc
        ret
.bad:   pop si
        pop cx
        add sp, 2                       ; AX is the result: not the value saved
        mov ax, EIO
        stc
        ret

; cmos_set_time: set the clock, in the mode register B chooses, with the clock stopped (SET) while it is written;
; the century byte too. A clock whose divider is stopped (a fresh chip) is started, as the BIOS would start it.
;   in:  BX = a tm_t with the date and time (years 1970 to 2105), AL = the day of the week (0 = Sunday)
;   out: nothing
cmos_set_time:
        push ax
        push cx
        push dx
        push si
        inc al                          ; the chip counts the days of the week from 1 (Sunday)
        mov dl, al                      ; DL = the day of the week
        mov al, [bx + tm_t.second]
        mov [cmos_fields + CMOS_FIELD_SECOND], al
        mov al, [bx + tm_t.minute]
        mov [cmos_fields + CMOS_FIELD_MINUTE], al
        mov al, [bx + tm_t.hour]
        mov [cmos_fields + CMOS_FIELD_HOUR], al
        mov al, [bx + tm_t.day]
        mov [cmos_fields + CMOS_FIELD_DAY], al
        mov al, [bx + tm_t.month]
        mov [cmos_fields + CMOS_FIELD_MONTH], al
        mov ax, [bx + tm_t.year]
        mov cl, 100
        div cl                          ; AL = the century, AH = the year in it
        mov [cmos_fields + CMOS_FIELD_YEAR], ah
        mov [cmos_century_value], al
        pushf
        cli
        mov al, CMOS_REG_B
        call cmos_read
        mov [cmos_reg_b], al
        mov ah, al
        or ah, CMOS_B_SET               ; stop the clock while it is written
        mov al, CMOS_REG_B
        call cmos_write
        xor si, si
.field: mov al, [cmos_fields + si]
        cmp si, CMOS_FIELD_HOUR
        jne .number
        call cmos_hour_byte
        jmp .write
.number:
        call cmos_to_bcd
.write: mov ah, al
        mov al, [cmos_field_regs + si]
        call cmos_write
        inc si
        cmp si, CMOS_FIELDS
        jb .field
        mov al, dl                      ; the day of the week
        call cmos_to_bcd
        mov ah, al
        mov al, CMOS_WEEKDAY
        call cmos_write
        mov al, [cmos_century_value]
        call cmos_to_bcd
        mov ah, al
        mov al, [cmos_century]
        call cmos_write
        mov al, CMOS_REG_A              ; a stopped divider: start the clock
        call cmos_read
        and al, CMOS_A_DIVIDER
        cmp al, CMOS_A_RUNNING
        je .run
        mov ax, CMOS_A_START << 8 | CMOS_REG_A
        call cmos_write
.run:   mov ah, [cmos_reg_b]
        and ah, ~CMOS_B_SET & 0xFF      ; the clock runs on from the new time
        mov al, CMOS_REG_B
        call cmos_write
        popf
        pop si
        pop dx
        pop cx
        pop ax
        ret
