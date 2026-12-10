; kernel/kernel.asm: the perdiaOS kernel.
;
; Job: the program the boot sector loads from KERNEL.BIN and jumps to, at 1000:0000. It makes itself a home
; (segments, a stack, a zeroed .bss), moves into protected mode, starts the console, the system calls and the
; processes, says what it is, and starts the first process, /bin/sh (pid 1), which from then on talks to the kernel
; only through INT 80h.
;
; KERNEL.BIN is one flat binary (nasm -f bin) built from this file and the files it includes, from the repository's
; root (nasm -I <root>/):
;   kernel/drivers/   hardware: the serial port, the VGA in graphics (or text, the fallback), the interrupt
;                     controllers, the timer, the keyboard and the mouse, the machine (CPU, memory, reboot), the real-time
;                     clock and its CMOS memory, the speaker and the sound card (a Sound Blaster 16 and its FM chip)
;   kernel/storage/   the STORAGE SEGMENT, code of its own beside the kernel's 64 KB (docs/STORAGE.md): the floppy
;                     controller and DMA, the block devices, the block cache in extended memory, FAT12 with long
;                     names (VFAT) and pfs, perdiaOS's own file system (read-only); assembled here as the section
;                     .storage and reached through its entry table (gate.inc is its side in the kernel)
;   kernel/vt.inc, kernel/vt_draw.inc, kernel/ansi.inc, kernel/console.inc, kernel/tty.inc   the console: tty1's
;                     cell grid drawn full screen, ANSI escapes, COM1, line editing, the terminal devices tty1-tty8
;                     and their input queues
;   kernel/syscall/   INT 80h, the system calls, their numbers and errno values
;   kernel/fs/        the VFS (paths, open files, the current directory, the mount table), /dev and its devices;
;                     /dev/ttyS0 (COM1 as raw bytes, for the serial link) and /tmp (a file system in memory); /dev/fb0
;                     (the screen given to the window server, and the switch between it and the console), /dev/ptmx
;                     (pseudo-terminals) and /dev/win (the relay between graphical programs and the window server:
;                     docs/WINDOWS.md). The window manager itself is a program, /bin/wm (user/wm/; docs/GUI.md);
;                     /dev/dsp, /dev/mixer and /dev/dmfm0 (sound: docs/SOUND.md); /dev/mouse (docs/MOUSE.md).
;                     The network: /dev/eth0 (the NE2000's frames) and /dev/net (the relay between programs and the
;                     network stack, the program /bin/netd: docs/NETWORK.md)
;   kernel/proc/      processes: the process table, the memory map, the scheduler, the FPU shared between them
;                     (docs/PROCESSES.md)
;   lib/              routines with no hardware or kernel state in them (strings, 32-bit arithmetic, dates)
; Programs (user/bin/), the shell (/bin/sh, from user/sh/) among them, are built apart, each a file of its own in
; /bin, and loaded by execve.
; docs/CONVENTIONS.md says how routines are written and called.
;
; SECTIONS. The binary is laid out as .text (code), .rodata (constant text), .systab (the system call table), .data
; (variables with a starting value), in that order; then two sections NASM counts from 0, whose bytes are moved out
; at start: .fontimg (the font) and .storage (the storage segment's code, kernel/storage/storage.inc). .bss (variables that
; start as zero) follows .data but is NOT in the file: kernel_start zeroes it. .ktab (the kernel's large tables,
; which start as zero) is not in the file either, nor in the kernel's segment: it is a segment of its own, KTAB_SEG
; (kernel/pm/gdt.inc), whose offsets NASM counts from 0; pm_main zeroes it.
;
; MEMORY, once the kernel runs (physical addresses; docs/EXECUTABLE.md):
;   00000-003FF   the interrupt vector table (INT 80h's vector is at 00200)
;   00400-004FF   the BIOS data area
;   07C00-07DFF   the boot sector, no longer needed
;   08000-092BF   tty1's cell grid, 80 x 30 cells of 2 bytes (kernel/vt.inc; the tests read it there)
;   10000-1FFFF   the kernel's 64 KB segment (its selectors SEL_KCODE and SEL_KDATA):
;                   0000        .text, .rodata, .systab, .data, then .bss (with the process table,
;                               kernel/proc/proc.inc)
;                   ... free ...
;                   STACK_TOP   the stack the kernel starts on, until the first process
;   20000-7FFFF   memory for programs, libraries and /tmp, given in blocks by the memory map (kernel/proc/mem.inc)
;   80000-8FFFF   the process area (SEL_PROC): each process's kernel stack and view of the files (kernel/proc/proc.inc)
;   90000-        the kernel's tables (SEL_KTAB, section .ktab: the IDT, the floppy's track buffer, the memory map, the
;                 terminals' lines and histories, the pseudo-terminals' rings, the serial buffer, the font), up to
;                 ktab_end; the rest, to 9FBFF, free
;   9FC00-9FFFF   the BIOS's last KB (on QEMU and the PS/2 int 12h says 639 KB)
;   A0000-AFFFF   the VGA's four planes (drivers/vga_gfx.inc); B0000-FFFFF text memory and ROMs
;   100000-       extended memory: more memory for blocks; the storage segment's code and the block cache come first
;                 (on a machine with none, they are the first blocks of conventional memory)
; Each of these regions is a record of the memory map with its owner (kernel/proc/mem.inc, /dev/memmap); each program
; reaches only its own block (its LDT); the kernel's memory is out of its reach.
; The build checks that .bss ends at least STACK_SIZE bytes below STACK_TOP (the kernel.layout test reads the map
; NASM writes, build/kernel_gfx.map): the stack grows down towards .bss and nothing would catch it if they met. It
; checks too that the kernel's tables fit below the BIOS's last KB, and that KERNEL_FREE_MIN bytes more stay free
; (docs/CONVENTIONS.md, "The kernel's 64 KB").
;
; The screen: the kernel switches the VGA to graphics (mode 12h) as soon as it starts, so what the boot sector
; printed is gone from the screen (COM1 still has it); a kernel assembled with -DPERDIA_TEXT_CONSOLE keeps text mode.
;
; PERDIA_VERSION comes from the build (CMakeLists.txt passes -DPERDIA_VERSION=<project version>).

        cpu 8086
        bits 16

%defstr VERSION_TEXT PERDIA_VERSION
%include "kernel/storage/calls.inc"    ; STORAGE and KCALL: the calls between the kernel and its storage segment

STACK_TOP           equ 0xFFFE
STACK_SIZE          equ 4096            ; the room the stack is guaranteed above .bss (checked by kernel.layout)

        section .text   start=0
        section .rodata follows=.text
        section .systab follows=.rodata align=2
        section .data   follows=.systab align=2
        section .fontimg follows=.data vstart=0 ; the font's bytes in the file, moved out at start (kernel_move_font)
        section .storage follows=.fontimg vstart=0  ; the storage segment's bytes (kernel/storage/storage.inc)
        section .bss    follows=.data   align=2 nobits
        section .ktab   nobits vstart=0         ; a segment of its own (KTAB_SEG): offsets from 0
        sectalign off                   ; ALIGNB only pads: it must not give .ktab an alignment, which NASM refuses

        section .text

        cpu 8086                        ; real mode until pm_enter

; kernel_start: the kernel's first instruction. Does not return.
;   in:  DL = the BIOS drive the boot code came from: 00h, the floppy A: (boot/boot.asm), or 80h, the first hard
;        disk (boot/pfsboot.asm, docs/BOOT.md); CS = the kernel's segment
kernel_start:
        cli                             ; no interrupt while the stack moves
        mov ax, cs
        mov ds, ax
        mov es, ax
        call kernel_move_storage        ; (on the boot sector's stack: the kernel's own is over those bytes)
        mov ss, ax
        mov sp, STACK_TOP
        sti
        cld
%ifndef PERDIA_TEXT_CONSOLE
        call kernel_move_font           ; out of where .bss goes, before .bss is cleared
%endif
        call kernel_clear_bss           ; before anything stores a variable there
        mov [boot_drive], dl
        call machine_detect             ; the CPU and the memory, asked while the BIOS can still be asked
        mov si, msg_need_286            ; an 8086: no protected mode; say so through the BIOS, and stop
        cmp byte [machine_cpu], CPU_286
        jb .refuse
        mov si, msg_need_640            ; the kernel's tables are at the top of conventional memory
        call machine_conventional_kb
        cmp ax, KTAB_TOP >> 10
        jae .protected
.refuse:
        call machine_bios_puts
.stop:  hlt
        jmp .stop
.protected:
        call cmos_init                  ; the clock: where this machine keeps the century (it asks the BIOS)
        jmp pm_enter                    ; into protected mode: on at pm_main (kernel/pm/switch.inc)
        cpu 286

; pm_main: the kernel's first instruction in protected mode, reached by pm_enter's far jump. Does not return.
;   in:  CS = SEL_KCODE; interrupts off
pm_main:
        mov ax, SEL_KDATA
        mov ds, ax
        mov es, ax
        mov ss, ax
        mov sp, STACK_TOP
        call kernel_clear_ktab          ; the kernel's tables, before the IDT in them is filled in
        call idt_init
        mov ax, SEL_TSS
        ltr ax                          ; the TSS: where an interrupt from ring 3 finds the kernel's stack
        sti
        call pit_init                   ; the kernel's clock, before anything waits on it
        call snd_init                   ; the speaker's tones, and the sound card if there is one
        call mouse_init                 ; the mouse, if there is one: before the keyboard's driver takes the 8042
        call console_init
%ifndef PERDIA_TEXT_CONSOLE
        call screen_init                ; the screens: the console, and /dev/fb0's owner's (Alt+F7: kernel/fs/fb.inc)
%endif
        call syscall_init
        call mem_init                   ; the memory map: blocks for the storage segment and the block cache
        call storage_init               ; the disks' segment: the floppy controller, ours from here on, and the cache
        call ne_init                    ; the network card, if there is one (kernel/drivers/ne2000.inc)
        mov al, [boot_drive]
        call vfs_init                   ; the boot floppy, mounted at "/"
        pushf
        call kernel_banner              ; (before a panic too: it says what booted, from which drive)
        popf
        jnc .mounted
        mov si, msg_no_disk
        call kernel_panic
.mounted:
        call fpu_init                   ; the coprocessor: found or not, said in the banner's last line
        call proc_init                  ; the process table, the memory map, the scheduler's hooks
        jmp proc_start_init             ; /bin/sh as pid 1, at ring 3 (kernel/proc/proc.inc)

; kernel_clear_bss: zero the .bss section, which the file does not carry.
;   in:  nothing
;   out: nothing
kernel_clear_bss:
        push ax
        push cx
        push di
        mov di, bss_start
        mov cx, bss_end - bss_start
        xor al, al
        rep stosb
        pop di
        pop cx
        pop ax
        ret

%ifndef PERDIA_TEXT_CONSOLE
; kernel_move_font: copy the font from where the file brought it (.fontimg, just after .data, where .bss is about to
; be) to its place in the kernel's tables (gfx_font). Real mode: the tables are reached by their paragraph.
;   in:  DS = the kernel's segment
;   out: nothing
kernel_move_font:
        push cx
        push si
        push di
        push es
        mov cx, KTAB_BASE >> 4
        mov es, cx
        mov si, section..fontimg.start
        mov di, gfx_font
        mov cx, GFX_FONT_SIZE
        rep movsb
        pop es
        pop di
        pop si
        pop cx
        ret
%endif

; kernel_clear_ktab: zero the kernel's tables (section .ktab, KTAB_SEG), which the file does not carry either.
;   in:  nothing
;   out: nothing
kernel_clear_ktab:
        push ax
        push cx
        push di
        push es
        push KTAB_SEG
        pop es
        xor di, di
        mov cx, ktab_clear_end - ktab_start     ; (the font after it, moved there already, is kept)
        xor al, al
        rep stosb
        pop es
        pop di
        pop cx
        pop ax
        ret

; kernel_banner: the kernel's name and version (bright, by an ANSI sequence), its boot drive and its memory.
;   in:  nothing
;   out: nothing
kernel_banner:
        mov si, msg_banner
        call console_puts
        mov si, msg_drive
        call console_puts
        mov al, [boot_drive]
        call console_put_hex8
        mov si, msg_hex
        call console_puts
        mov al, [boot_drive]            ; the floppy's kind and data rate, as the kernel's own driver found them
        STORAGE fdc_media_name
        jc .memory
        push si
        mov si, msg_fdc
        call console_puts
        pop si
        call console_puts
        call console_newline
.memory:
        call blk_banner                 ; the hard disk, as its controller described it (kernel/fs/blk.inc)
        mov si, msg_memory
        call console_puts
        call machine_conventional_kb
        call console_put_dec
        mov si, msg_kb
        call console_puts
        smsw ax                         ; protected mode, as the CPU's machine status word says
        test ax, MSW_PE
        jz .real
        mov si, msg_protected
        call console_puts
        mov si, msg_a20_off
        cmp byte [pm_a20_on], 1
        jne .a20
        mov si, msg_a20_on
.a20:   call console_puts
.real:
        ret

; kernel_panic: something that must never happen has happened. Says so, in bright red, and stops the machine.
; Does not return.
;   in:  DS:SI = what happened
kernel_panic:
        push si
        mov si, msg_panic
        call console_puts
        pop si
        call console_puts
        call console_newline
.halt:  cli
        hlt
        jmp .halt

        section .rodata
msg_banner          db 13, 10, ASCII_ESC, "[1mperdiaOS kernel ", VERSION_TEXT, ASCII_ESC, "[0m", 13, 10, 0
msg_drive           db "boot drive ", 0
msg_hex             db "h", 13, 10, 0
msg_memory          db "memory ", 0
msg_fdc             db "fdc: ", 0
msg_kb              db " KB", 13, 10, 0
msg_protected       db "protected mode: 286, A20 ", 0
msg_a20_on          db "on", 13, 10, 0
msg_a20_off         db "off (memory above 1 MB wraps)", 13, 10, 0
msg_need_286        db 13, 10, "perdiaOS needs an 80286 or later.", 13, 10, 0
msg_need_640        db 13, 10, "perdiaOS needs 640 KB of conventional memory.", 13, 10, 0
msg_panic           db ASCII_ESC, "[1;31mPANIC: ", 0
msg_no_disk         db "cannot read the boot disk's file system", 0

        section .data
boot_drive          db 0

        section .bss
bss_start:

        section .ktab
ktab_start:

        section .systab
syscall_table:

%include "kernel/syscall/errno.inc"
%include "kernel/syscall/calls.inc"
%include "kernel/syscall/exec_format.inc"
%include "kernel/syscall/win_format.inc"
%include "kernel/syscall/net_format.inc"
%include "kernel/drivers/serial.inc"
%ifdef PERDIA_TEXT_CONSOLE
%include "kernel/drivers/vga_text.inc"
%else
%include "kernel/drivers/vga_gfx.inc"
%endif
%include "kernel/pm/gdt.inc"
%include "kernel/pm/idt.inc"
%include "kernel/pm/switch.inc"
%include "kernel/drivers/pic.inc"
%include "kernel/drivers/pit.inc"
%include "kernel/drivers/kbd.inc"
%include "kernel/drivers/mouse.inc"     ; the 8042's second port (docs/MOUSE.md)
%include "kernel/drivers/machine.inc"
%include "kernel/drivers/cmos.inc"
%include "kernel/storage/gate.inc"     ; the storage segment's side in the kernel: its start, IRQ 6, the gates
%include "kernel/syscall/snd_format.inc" ; sound: the speaker, the Sound Blaster 16 and the FM chip (docs/SOUND.md)
%include "kernel/drivers/speaker.inc"
%include "kernel/drivers/sb16.inc"
%include "kernel/fs/snd.inc"             ; /dev/dsp, /dev/mixer, /dev/dmfm0 (here: the VFS and ioctl use its SND_NODE)
%include "kernel/fs/mouse.inc"           ; /dev/mouse (here: the VFS uses its MOUSE_NODE)
%include "kernel/vt.inc"
%include "kernel/vt_draw.inc"
%include "kernel/ansi.inc"
%include "kernel/console.inc"
%include "kernel/tty.inc"
%include "kernel/syscall/syscall.inc"
%include "kernel/syscall/sys_tty.inc"
%include "kernel/syscall/tty_session.inc"
%include "kernel/syscall/sys_info.inc"
%include "kernel/syscall/sys_time.inc"
%include "kernel/syscall/sys_poll.inc"
%include "kernel/syscall/sys_ioctl.inc"
%include "lib/time.inc"                 ; before the file system, whose buffers are sized by its tm_t
%include "kernel/syscall/sys_clock.inc"
%include "kernel/storage/storage.inc"  ; the storage segment: the disks, the block cache, FAT and pfs (docs/STORAGE.md)
%include "kernel/fs/vfs.inc"
%include "kernel/fs/files.inc"           ; the open files, the descriptors, dup, lseek
%include "kernel/fs/pipe.inc"
%include "kernel/fs/vfs_mount.inc"
%include "kernel/fs/vfs_pfs.inc"         ; pfs written: the calls that change a disk's files (step 11c)
%include "kernel/fs/vfs_cwd.inc"
%include "kernel/fs/blk.inc"             ; /dev/fd0, /dev/fd1, /dev/hda and its partitions: read, written, sized
%include "kernel/fs/dev.inc"
%include "kernel/fs/win.inc"
%include "kernel/fs/ttys.inc"
%include "kernel/fs/pty.inc"
%ifndef PERDIA_TEXT_CONSOLE
%include "kernel/fs/fb.inc"
%endif
%include "kernel/fs/ramfs.inc"
%include "kernel/fs/ramfs_names.inc"     ; unlink and rename
%include "kernel/drivers/ne2000.inc"    ; the network: the card, /dev/eth0, /dev/net (docs/NETWORK.md)
%include "kernel/fs/eth.inc"
%include "kernel/fs/net.inc"
%include "kernel/proc/mem.inc"
%include "kernel/proc/fpu.inc"           ; the 287: found, and given to each process that uses it
%include "kernel/proc/proc.inc"
%include "kernel/proc/sched.inc"
%include "kernel/proc/lib.inc"
%include "kernel/syscall/sys_proc.inc"
%include "kernel/syscall/sys_signal.inc"
%include "kernel/syscall/sig_deliver.inc"
%include "kernel/syscall/sys_exec.inc"
%include "kernel/syscall/sys_brk.inc"
%include "lib/string.inc"
%include "lib/math.inc"
%include "lib/crc.inc"                  ; the PS/2's CMOS check (kernel/drivers/cmos.inc)

        section .systab
syscall_table_end:

        section .data
kernel_file_end:                        ; the last byte the file holds: .bss follows, but only in memory

        section .bss
bss_end:

        section .storage
storage_end:                            ; the storage segment's size (STORAGE_SIZE: kernel/storage/gate.inc)

        section .ktab
ktab_clear_end:                         ; what kernel_clear_ktab zeroes ends here: the font follows
%ifndef PERDIA_TEXT_CONSOLE
gfx_font            resb GFX_FONT_SIZE  ; the font (kernel/drivers/vga_gfx.inc), put here by kernel_move_font
%endif
ktab_end:
