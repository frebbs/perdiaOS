; kernel/syscall/sys_info.inc: what the system is, how long it has run, how much memory it has; reboot.
;
; Job: the system calls uname (122), sysinfo (116) and reboot (88).
;   uname fills Linux's struct new_utsname: perdiaOS, the node's name, the release (the version), "#1", and the CPU
;   (i8086, i286 or i386, as machine_cpu_type finds it).
;   sysinfo fills Linux's struct sysinfo: the seconds since boot (the timer's jiffies, HZ a second: drivers/pit.inc),
;   conventional memory as "ram" and extended memory (above 1 MB) as "high", in units of 1 KB. The free memory is
;   that of the memory map's free blocks (kernel/proc/mem.inc), below 1 MB and above it, in whole KB; "shared" is
;   the shared libraries' blocks (rounded up to a KB); "procs" counts the processes. Decided 2026-12-07: the first byte of Linux's padding at the end is "fpu", 1 when the machine has a
;   floating-point unit (kernel/proc/fpu.inc): where programs ask, since without one they must not look themselves.
;   reboot restarts (REBOOT_CMD_RESTART) or halts (REBOOT_CMD_HALT) the machine.

        SYSCALL SYS_uname,   sys_uname
        SYSCALL SYS_sysinfo, sys_sysinfo
        SYSCALL SYS_reboot,  sys_reboot

        section .rodata
uts_sysname         db "perdiaOS", 0
uts_nodename        db "perdia", 0
uts_release         db VERSION_TEXT, 0
uts_version         db "#1", 0
uts_domainname      db "(none)", 0
uts_cpu_names       dw uts_i8086, 0, uts_i286, uts_i386     ; indexed by machine_cpu_type's AL
uts_i8086           db "i8086", 0
uts_i286            db "i286", 0
uts_i386            db "i386", 0
halt_msg            db "System halted.", 13, 10, 0

        section .bss
uts_buffer          resb utsname_t_size
info_buffer         resb sysinfo_t_size

        section .text

; sys_uname: uname(buffer).
;   in:  BX = the offset of a struct new_utsname (390 bytes) in the caller's segment
;   out: CF clear and AX = 0
sys_uname:
        push bx
        mov di, uts_buffer
        mov cx, utsname_t_size
        xor al, al
        rep stosb
        mov si, uts_sysname
        mov di, uts_buffer + utsname_t.sysname
        call .field
        mov si, uts_nodename
        mov di, uts_buffer + utsname_t.nodename
        call .field
        mov si, uts_release
        mov di, uts_buffer + utsname_t.release
        call .field
        mov si, uts_version
        mov di, uts_buffer + utsname_t.version
        call .field
        call machine_cpu_type           ; AL = 0, 2 or 3
        xor ah, ah
        mov bx, ax
        shl bx, 1
        mov si, [uts_cpu_names + bx]
        mov di, uts_buffer + utsname_t.machine
        call .field
        mov si, uts_domainname
        mov di, uts_buffer + utsname_t.domainname
        call .field
        pop di                          ; the caller's buffer
        mov si, uts_buffer
        mov cx, utsname_t_size
        call copy_to_user
        xor ax, ax
        clc
        ret
.field: mov cx, UTS_FIELD - 1
        jmp str_copy

; sys_sysinfo: sysinfo(buffer).
;   in:  BX = the offset of a struct sysinfo (64 bytes) in the caller's segment
;   out: CF clear and AX = 0
sys_sysinfo:
        push bx
        mov di, info_buffer
        mov cx, sysinfo_t_size
        xor al, al
        rep stosb
        call pit_jiffies                ; uptime = jiffies / HZ seconds
        mov bx, HZ
        call math_div32
        mov [info_buffer + sysinfo_t.uptime], ax
        mov [info_buffer + sysinfo_t.uptime + 2], dx
        call machine_conventional_kb
        mov [info_buffer + sysinfo_t.totalram], ax
        call machine_extended_kb
        jc .no_high
        mov [info_buffer + sysinfo_t.totalhigh], ax
.no_high:
        xor dx, dx                      ; MEM_OWNER_FREE
        call mem_count_kb               ; AX below 1 MB, DX above
        mov [info_buffer + sysinfo_t.freeram], ax
        mov [info_buffer + sysinfo_t.freehigh], dx
        mov dx, MEM_OWNER_LIBS
        call mem_count_kb
        mov [info_buffer + sysinfo_t.sharedram], ax
        call proc_count
        mov [info_buffer + sysinfo_t.procs], ax
        mov word [info_buffer + sysinfo_t.mem_unit], 1024
        mov al, [fpu_present]           ; (kernel/proc/fpu.inc)
        mov [info_buffer + sysinfo_t.fpu], al
        pop di
        mov si, info_buffer
        mov cx, sysinfo_t_size
        call copy_to_user
        xor ax, ax
        clc
        ret

; sys_reboot: reboot(command): restart or halt, once everything changed on the pfs volumes is written and they are
; marked clean (step 11c). Does not return when it succeeds.
;   in:  BX = REBOOT_CMD_RESTART or REBOOT_CMD_HALT
;   out: CF set and AX = EINVAL for any other command
sys_reboot:
        cmp bx, REBOOT_CMD_RESTART
        je .sync
        cmp bx, REBOOT_CMD_HALT
        je .sync
        mov ax, EINVAL
        stc
        ret
.sync:  mov ah, PFS_SYNC_CLEAN          ; the pfs volumes written and marked clean first (kernel/storage/gate.inc)
        call vfs_sync_all
        cmp bx, REBOOT_CMD_HALT
        je .halt
        jmp machine_reboot
.halt:  mov si, halt_msg
        call console_puts
.stop:  cli
        hlt
        jmp .stop
