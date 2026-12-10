; kernel/storage/fat_names.inc: the names in a FAT directory: 8.3 names and VFAT long names.
;
; Job: give each directory entry the name perdiaOS shows and looks up. FAT's own entry holds an 8.3 name: 11 bytes,
; upper case, space padded, without the dot ("README  TXT"); fat_name_from_83 turns it into "readme.txt", the lower
; case form perdiaOS shows when there is nothing better. Windows 95 added LONG NAMES (VFAT) without changing that
; entry, so every old reader still works: a long name is kept in extra entries placed just before its 8.3 entry,
; with the attribute 0Fh (read-only, hidden, system and volume label together, which no real file has, so DOS skips
; them). Each such PIECE holds 13 characters of the name, in UCS-2 (16 bits each, Unicode's first 65536 characters):
;   byte 0      its number: 1 for the name's first 13 characters, 2 for the next 13...; the piece holding the end
;               of the name has 40h added, and is stored FIRST, so the pieces run backwards to the 8.3 entry
;   bytes 1-10  characters 1 to 5        byte 11  the attribute, 0Fh
;   byte 13     the checksum of the 8.3 name the long name belongs to
;   bytes 14-25 characters 6 to 11       bytes 28-31  characters 12 and 13
; A name that does not fill its last piece ends with the character 0, and the unused rest is FFFFh.
; The checksum lets a reader see that a long name still belongs to the 8.3 entry after it: a program that knows only
; 8.3 names may have deleted or renamed the file and left the pieces behind. A long name is used only when its
; pieces count down without a gap to 1, all carry the same checksum, and that is the checksum of the 8.3 entry that
; follows; otherwise the 8.3 name is shown. fat_lfn_take gathers the pieces one entry at a time, as a directory is
; read, and fat_entry_name decides at the 8.3 entry.
; Characters beyond ASCII (UCS-2 values above 7Fh) are shown as "?" for now: the screen's font is code page 437 and
; nothing translates yet. A name is kept to FAT_LONG_MAX (255) characters, Linux's NAME_MAX. Code of the storage
; segment (kernel/storage/storage.inc), with fat.inc; its table of places is read through CS.

FAT_ATTR_LFN        equ 0x0F            ; the attribute of a long name's pieces
FAT_ATTR_KINDS      equ 0x3F            ; the attribute bits that say what an entry is (the top two are unused)
FAT_LFN_NUMBER      equ 0x1F            ; byte 0: the piece's number
FAT_LFN_LAST        equ 0x40            ; byte 0: added to the number of the name's last piece
FAT_LFN_CHECKSUM    equ 13
FAT_LFN_CHARS       equ 13              ; characters in a piece
FAT_LFN_PIECES      equ 20              ; 20 * 13 = 260 characters: room for the longest name, 255
FAT_LFN_NONE        equ 0xFF            ; fat_lfn_next when no long name is being gathered
FAT_LONG_MAX        equ 255
FAT_SHORT_MAX       equ 12              ; "12345678.123"
CHAR_UNKNOWN        equ '?'             ; a character that cannot be shown

        section .storage
fat_lfn_places      db 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30   ; where a piece's 13 characters are

        section .data
fat_lfn_next        db FAT_LFN_NONE     ; the number of the piece expected next (0: all gathered)

        section .bss
fat_lfn_sum         resb 1              ; the checksum the pieces carry
fat_lfn_count       resb 1              ; the pieces of the long name being gathered (its last piece's number)
fat_name_pieces     resb 1              ; the entries fat_name's long name took before its 8.3 entry (0: the 8.3 name)
fat_name            resb FAT_LFN_PIECES * FAT_LFN_CHARS + 1 ; the name of the entry last read: long or 8.3
fat_short_name      resb FAT_SHORT_MAX + 1

        section .storage

; fat_lfn_forget: drop any long name being gathered (a deleted entry or a volume label came between its pieces).
;   in:  nothing
;   out: nothing
fat_lfn_forget:
        mov byte [fat_lfn_next], FAT_LFN_NONE
        ret

; fat_lfn_take: add one piece of a long name to the one being gathered in fat_name. The last piece (40h) starts a
; new name; any other piece must be the one expected next, with the same checksum, or the name is dropped.
;   in:  SI = the piece (a 32-byte entry whose attribute is FAT_ATTR_LFN)
;   out: nothing
fat_lfn_take:
        push ax
        push bx
        push cx
        push dx
        push di
        mov al, [si]
        test al, FAT_LFN_LAST
        jz .middle
        and al, FAT_LFN_NUMBER          ; the last piece: its number says how many there are
        jz .drop
        cmp al, FAT_LFN_PIECES
        ja .drop
        mov ah, [si + FAT_LFN_CHECKSUM]
        mov [fat_lfn_sum], ah
        mov [fat_lfn_count], al
        push ax
        mov cl, FAT_LFN_CHARS
        mul cl
        mov di, ax
        mov byte [fat_name + di], 0     ; the name ends with its last piece, at the latest
        pop ax
        jmp .store
.middle:
        test al, al
        jz .drop                        ; there is no piece 0
        cmp al, FAT_LFN_PIECES
        ja .drop
        cmp al, [fat_lfn_next]
        jne .drop                       ; a gap, or no last piece before it
        mov ah, [si + FAT_LFN_CHECKSUM]
        cmp ah, [fat_lfn_sum]
        jne .drop
.store: mov [fat_lfn_next], al          ; AL = the piece's number
        dec al                          ; its characters go at (number - 1) * 13
        mov cl, FAT_LFN_CHARS
        mul cl
        mov di, ax
        add di, fat_name
        mov bx, fat_lfn_places
        mov cx, FAT_LFN_CHARS
.char:  mov al, [cs:bx]                 ; the next character's place in the piece
        xor ah, ah
        push si
        add si, ax
        mov ax, [si]                    ; a UCS-2 character
        pop si
        test ah, ah
        jnz .unknown
        cmp al, 0x80
        jb .put                         ; ASCII (0 ends the name)
.unknown:
        mov al, CHAR_UNKNOWN
.put:   mov [di], al
        inc di
        inc bx
        loop .char
        dec byte [fat_lfn_next]         ; the next piece is numbered one lower
        jmp .done
.drop:  call fat_lfn_forget
.done:  pop di
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; fat_checksum: the checksum of an 8.3 name that its long name's pieces carry: for each of the 11 bytes, rotate
; the sum right by one bit and add the byte (8 bits, carries dropped).
;   in:  SI = the 11 bytes
;   out: AL = the checksum
fat_checksum:
        push cx
        push si
        xor al, al
        mov cx, FAT_NAME_LEN
.byte:  ror al, 1
        add al, [si]
        inc si
        loop .byte
        pop si
        pop cx
        ret

; fat_entry_name: the name of an 8.3 entry just read, in fat_name: the long name gathered before it when it is whole
; and belongs to this entry, else the 8.3 name in lower case. Ends the gathering.
;   in:  SI = the 8.3 entry
;   out: CX = the name's length (fat_name is zero-terminated)
fat_entry_name:
        push ax
        push si
        push di
        cmp byte [fat_lfn_next], 0      ; every piece gathered, down to piece 1?
        jne .short
        call fat_checksum
        cmp al, [fat_lfn_sum]
        jne .short
        cmp byte [fat_name], 0
        je .short
        mov byte [fat_name + FAT_LONG_MAX], 0   ; keep it to 255 characters
        mov si, fat_name
        KCALL str_len
        mov al, [fat_lfn_count]
        mov [fat_name_pieces], al
        jmp .done
.short: mov di, fat_name
        call fat_name_from_83
        mov byte [fat_name_pieces], 0
.done:  call fat_lfn_forget
        pop di
        pop si
        pop ax
        ret

; fat_name_from_83: turn the 11 bytes of a directory entry into "readme.txt" (lower case, no padding).
;   in:  SI = the 11 bytes, DI = room for 13 bytes
;   out: CX = the name's length (it is zero-terminated)
fat_name_from_83:
        push ax
        push bx
        push si
        push di
        mov bx, di
        mov cx, 8
.base:  lodsb
        cmp al, ' '
        je .base_end
        call fat_char_lower
        stosb
        loop .base
        jmp .ext
.base_end:
        add si, cx                      ; skip the rest of the padding
        dec si
.ext:   cmp byte [si], ' '
        je .end
        mov al, '.'
        stosb
        mov cx, 3
.e_next:
        lodsb
        cmp al, ' '
        je .end
        call fat_char_lower
        stosb
        loop .e_next
.end:   mov byte [di], 0
        mov cx, di
        sub cx, bx
        pop di
        pop si
        pop bx
        pop ax
        ret

; fat_char_lower: an upper-case letter to lower case, anything else unchanged: lib/string.inc's char_lower, here
; because fat_name_from_83 asks for it for every character of every entry a search passes, and a call through the
; gate into the kernel's segment cost more than the work.
;   in:  AL = a character
;   out: AL = the character in lower case
fat_char_lower:
        cmp al, 'A'
        jb .done
        cmp al, 'Z'
        ja .done
        add al, 'a' - 'A'
.done:  ret
