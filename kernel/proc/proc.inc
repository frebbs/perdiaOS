; kernel/proc/proc.inc: the process table: what the kernel knows about each process, and how one is made.
;
; Job: keep a PROCESS TABLE of PROC_MAX entries (proc_t), one per process, as UNIX's proc table: its number (pid),
; its parent's, its process group, its state, the channel it sleeps on, its exit status once it has ended, its
; signals (pending, blocked, ignored), its session, its memory, its kernel stack and its view of the files. docs/PROCESSES.md tells the
; whole story; this file makes entries (proc_alloc, proc_fork_entry, proc_start_init), finds them (proc_find) and
; lists them (proc_info, for /dev/procs). The scheduler (kernel/proc/sched.inc) switches between them; the system
; calls that create and end them are kernel/syscall/sys_proc.inc.
;
; A process's STATE is one of: FREE (the entry is unused), RUNNABLE (running, or ready to), SLEEPING (in the kernel,
; waiting for something: a key, a tick, a child), ZOMBIE (ended; its exit status waits for its parent's wait4),
; STOPPED (by SIGSTOP, SIGTSTP, SIGTTIN or SIGTTOU, until SIGCONT or SIGKILL: kernel/syscall/sig_deliver.inc).
; A SESSION (proc_t.sid, Linux's setsid) is the processes of one login: a shell and its jobs; its leader's pid names
; it, and it has at most one controlling terminal (kernel/syscall/sys_tty.inc).
;
; MEMORY. Each process has one BLOCK of memory (kernel/proc/mem.inc; proc_t.mem, its first unit), just the size its
; program needs: first the instance data of the shared libraries it imports (proc_t.inst bytes: kernel/proc/lib.inc),
; then its IMAGE (proc_t.size bytes: text, data, bss, stack, and what brk added: kernel/syscall/sys_brk.inc); a
; program of two segments (docs/EXECUTABLE.md, "Two segments") has its code first, proc_t.text bytes, and the image
; after it is its data segment's. It has its own LOCAL DESCRIPTOR TABLE (LDT), the 286's
; way of giving each task its own segments, kept in the process area after its view of the files (PROC_LDT): code
; (selector 07h) and data and stack (0Fh), both based at the image, with the image's size as their limit, DPL 3 (in
; a program of two segments, the code covers its proc_t.text bytes and the data the image after them),
; then one entry per shared library and one per library's instance data, present for the libraries it imports. Every
; process uses the same selectors; which memory they reach depends on the LDT loaded (the GDT has a descriptor for
; each entry's LDT, proc_t.ldt_sel, and the scheduler loads the running one's with LLDT). A program therefore cannot
; even name another's memory.
;
; THE PROCESS AREA. What is big per process lives outside the kernel's (nearly full) 64 KB segment, in the process
; area (SEL_PROC, 80000h-8FFFFh: kernel/pm/gdt.inc): each entry's KERNEL STACK, PROC_KSTACK_SIZE bytes from offset
; 0, and from PROC_CTX_BASE its VIEW OF THE FILES (vfs_ctx_t: open files, current directory) followed by its LDT,
; its FPU save area (PROC_FPU: kernel/proc/fpu.inc), its signals' actions (PROC_SIG: a sigact_k_t per signal,
; kernel/syscall/sys_signal.inc) and its program's name (PROC_NAME, for ps);
; after those, the import table of the program execve is loading (PROC_IMPORTS, kernel/syscall/sys_exec.inc). An interrupt or a
; system call from ring 3 lands on the running process's kernel stack (SS = SEL_PROC, SP = the TSS's SP0), and a
; system call runs on it, so a call can sleep there while another process runs on its own. A process that is not
; running has its registers saved on its kernel stack, as sched_switch left them (switch_frame_t), and the stack
; pointer in proc_t.ksp. The VFS works on one view in the kernel's data, proc_vfs (vfs_context points at it): the
; scheduler copies the running process's view out to its place in the area, and the next one's in, at each switch.
; So kernel code must never reach a stack variable through DS: the stack is not in the kernel's segment.

PROC_MAX            equ PM_LDT_COUNT    ; entries: a GDT descriptor each for their LDT (kernel/pm/gdt.inc)
PROC_KSTACK_SIZE    equ 1024
PROC_CTX_BASE       equ PROC_MAX * PROC_KSTACK_SIZE ; the views of the files and the LDTs, after the kernel stacks
PROC_LDT            equ vfs_ctx_t_size  ; a process's LDT: straight after its view of the files (from proc_t.ctx)
PROC_FPU            equ vfs_ctx_t_size + LDT_SIZE   ; its FPU save area, after its LDT (kernel/proc/fpu.inc)
PROC_SIG            equ PROC_FPU + FPU_STATE_SIZE   ; its signals' actions, after its FPU area (kernel/syscall/sys_signal.inc)
PROC_NAME           equ PROC_SIG + NSIG * sigact_k_t_size   ; its program's name, for ps (PROC_NAME_MAX bytes)
PROC_AREA_ENTRY     equ PROC_NAME + PROC_NAME_MAX   ; each process's part of the area after the kernel stacks
PROC_IMPORTS        equ PROC_CTX_BASE + PROC_MAX * PROC_AREA_ENTRY  ; execve's copy of an import table
PROC_IMPORTS_MAX    equ 512             ; the longest import table a program may have
PID_INIT            equ 1               ; the first process: /bin/sh, started by the kernel
PID_LIMIT           equ 0x8000          ; pids stay positive as signed numbers (wait4 and kill read -1 and 0)
PROC_FREE           equ 0
PROC_RUNNABLE       equ 1
PROC_SLEEPING       equ 2
PROC_ZOMBIE         equ 3
PROC_STOPPED        equ 4
PROC_VFORK          equ 0x01            ; flags: the parent sleeps in vfork until this one calls execve or exits
PROC_STOP_NEWS      equ 0x04            ;   it has stopped, and wait4 (WUNTRACED) has not said so yet
PROC_SUSPENDED      equ 0x08            ;   in sigsuspend: its mask before is kept in its signals' area (sigact 0)
TTY_NONE            equ 0xFF            ; proc_t.tty of a process with no controlling terminal
PUSHA_AX            equ 14              ; where PUSHA leaves AX, from SP (it pushes AX first, DI last)
PUSHA_DX            equ 10              ; and DX
PROC_NO_PROGRAM_STATUS equ 127 << 8     ; the wait status of proc_spawn's process when its program cannot run (sh's 127)

struc proc_t
    .state      resb 1                  ; PROC_FREE ...
    .flags      resb 1                  ; PROC_VFORK
    .pid        resw 1
    .ppid       resw 1                  ; the parent's pid (0 for init)
    .pgid       resw 1                  ; its process group: Ctrl+C goes to the terminal's foreground group
    .channel    resw 1                  ; what it sleeps on (sched.inc: CHAN_*, or a process's entry)
    .status     resw 1                  ; a zombie's wait status
    .pending    resd 1                  ; signals sent and not yet acted on: bit n for signal n
    .ignored    resd 1                  ; signals thrown away when sent: SIG_IGN, or SIG_DFL whose default is to ignore
    .blocked    resd 1                  ; signals that stay pending until unblocked (sigprocmask)
    .sid        resw 1                  ; its session: the pid of the session's leader
    .cloexec    resw 1                  ; its descriptors execve closes: bit n for descriptor n (kernel/fs/files.inc)
    .tty        resb 1                  ; its controlling terminal's unit (kernel/tty.inc; 0: tty1), or TTY_NONE
    .mem        resw 1                  ; its memory block's first unit, or MEM_NONE (kernel/proc/mem.inc)
    .inst       resw 1                  ; the bytes of its libraries' instance data, at the block's start
    .size       resw 1                  ; its image's size, after them (its segments' limit + 1)
    .heap       resw 1                  ; the image's size execve gave: brk may not go below it
    .ksp        resw 1                  ; its kernel stack pointer while it is not running
    .kstack_top resw 1                  ; where its kernel stack starts (the TSS's SP0 while it runs)
    .ldt_sel    resw 1                  ; the GDT selector of its LDT (the LDT is at .ctx + PROC_LDT)
    .libs       resb 1                  ; the shared libraries it imports: bit n for library n (kernel/proc/lib.inc)
    .fpu        resb 1                  ; 1 once it has used the FPU: it has a state to keep (kernel/proc/fpu.inc)
    .ticks      resd 1                  ; the timer's ticks it has been given the CPU for (user and kernel time: sched_tick)
    .ctx        resw 1                  ; where its view of the files (vfs_ctx_t) is kept, in the process area
    .wake_at    resw 1                  ; a timed sleep's end: the jiffy (low word) it is woken at (sched.inc, PROC_TIMED)
    .text       resw 1                  ; a program of two segments: its code segment's bytes, before the image; else 0
endstruc

; One signal's action, in the process area (PROC_SIG: one for each signal number; number 0's holds the SIGFPE's FPU
; status and sigsuspend's mask: kernel/syscall/sys_signal.inc).
struc sigact_k_t
    .handler    resw 1                  ; SIG_DFL, SIG_IGN, or the handler's offset in the program's code
    .flags      resw 1                  ; sigaction_t.flags' high word, and SA_NOCLDSTOP in bit 0
    .mask       resd 1                  ; blocked while the handler runs
endstruc
PROC_SIG_INFO       equ PROC_SIG + sigact_k_t.handler   ; (number 0's) the FPU's status word of the last SIGFPE
PROC_SIG_SAVED      equ PROC_SIG + sigact_k_t.mask      ; (number 0's) the mask sigsuspend replaced

%if PROC_IMPORTS + PROC_IMPORTS_MAX - 1 > PROC_AREA_LIMIT
%error "the kernel stacks, the views of the files, the LDTs, the FPU areas and the import table do not fit the process area"
%endif
%if PROC_AREA_BASE & 0xFFFF
%error "the LDTs' descriptors take the process area's base to be on a 64 KB boundary"
%endif

        section .rodata
proc_init_path      db "/bin/sh", 0
proc_init_arg0      db "-sh", 0         ; a login shell's name starts with "-": it shows the message of the day
proc_init_argv      dw proc_init_arg0, 0
proc_init_envp      dw 0
proc_state_letters  db "-RSZT"          ; ps's STAT for each state
msg_no_init         db "No init found (/bin/sh could not be run)", 0

        section .data
proc_next_pid       dw PID_INIT

        section .bss
        alignb 2
proc_current        resw 1              ; the running process's entry
proc_spawn_path     resw 1              ; proc_spawn's program, until the process it made runs
proc_spawn_argv     resw 1
proc_table          resb PROC_MAX * proc_t_size
proc_table_end:
proc_vfs            resb vfs_ctx_t_size ; the running process's view of the files (vfs_context points here)

        section .text

; proc_init: prepare the table: each entry's kernel stack, view of the files and LDT selector, the GDT's
; descriptors of the LDTs (the memory map is made earlier, by pm_main: mem_init); and hook the scheduler to the timer and the terminal.
;   in:  nothing
;   out: nothing
proc_init:
        pusha
        mov word [vfs_context], proc_vfs
        mov si, proc_table
        mov dx, PROC_KSTACK_SIZE        ; offsets in the process area
        mov bp, PROC_CTX_BASE
        mov di, pm_gdt + SEL_LDT_FIRST
        mov cx, PROC_MAX
.entry: mov [si + proc_t.kstack_top], dx
        mov [si + proc_t.ctx], bp
        mov ax, di
        sub ax, pm_gdt
        mov [si + proc_t.ldt_sel], ax
        push cx
        push dx
        lea ax, [bp + PROC_LDT]         ; the LDT's descriptor in the GDT: its physical address, in the area
        add bp, PROC_AREA_ENTRY
        mov dl, PROC_AREA_BASE >> 16
        mov cx, LDT_SIZE - 1
        mov bl, ACC_LDT
        call gdt_write_descriptor
        pop dx
        pop cx
        add si, proc_t_size
        add dx, PROC_KSTACK_SIZE
        add di, 8
        loop .entry
        mov bx, sched_tick
        call pit_add_tick_hook
        mov bx, proc_user_return        ; the timer's interrupt from ring 3 may switch, or deliver a signal
        call pit_set_user_hook
        mov bx, tty_input               ; a key wakes the terminal's readers; Ctrl+C sends SIGINT
        mov dx, tty_wait                ; a reader with no key sleeps
        call console_set_wait_hooks
        mov bx, tty_step                ; the kernel's step (kernel/syscall/tty_session.inc): from a reader's wait,
        call console_set_step
        mov [sched_idle_hook], bx       ; and from the idle loop
        popa
        ret

; proc_alloc: take a free entry and give it a new pid. It stays PROC_FREE until its maker fills it in (nothing else
; makes processes meanwhile: the kernel is not preempted).
;   in:  nothing
;   out: CF clear and BX = the entry; or CF set and AX = EAGAIN when the table is full
proc_alloc:
        mov bx, proc_table
.next:  cmp byte [bx + proc_t.state], PROC_FREE
        je .found
        add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        mov ax, EAGAIN
        stc
        ret
.found: push ax
        call proc_new_pid
        mov [bx + proc_t.pid], ax
        xor ax, ax                      ; no CPU time yet (execve keeps it: the process goes on)
        mov [bx + proc_t.ticks], ax
        mov [bx + proc_t.ticks + 2], ax
        pop ax
        clc
        ret

; proc_new_pid: the next pid no process has, counting up from the last one given (after PID_LIMIT - 1, from 2:
; init keeps 1).
;   in:  nothing
;   out: AX = the pid
proc_new_pid:
        push bx
.next:  mov ax, [proc_next_pid]
        inc word [proc_next_pid]
        cmp word [proc_next_pid], PID_LIMIT
        jb .check
        mov word [proc_next_pid], PID_INIT + 1
.check: call proc_find
        jnc .next                       ; taken (a long-lived process): the next
        pop bx
        ret

; proc_find: the entry of a pid.
;   in:  AX = the pid
;   out: CF clear and BX = its entry (a process, or a zombie); or CF set when no process has it
proc_find:
        mov bx, proc_table
.next:  cmp byte [bx + proc_t.state], PROC_FREE
        je .skip
        cmp [bx + proc_t.pid], ax
        je .found
.skip:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        stc
        ret
.found: clc
        ret

; proc_set_memory: describe a process's image in its LDT: the code and data descriptors cover the image's bytes in
; its block (after the libraries' instance data), so an access past the image faults; in a program of two segments
; (proc_t.text not 0) the code descriptor covers the code and the data descriptor the image after it. The running
; process's own descriptors may change too (execve, brk): a segment register keeps the old one until it is loaded
; again, as it is when the system call returns.
;   in:  BX = the entry (its mem, inst, text and size set)
;   out: nothing
proc_set_memory:
        push ax
        mov al, ACC_UCODE
        call proc_set_segments
        pop ax
        ret

; proc_set_segments: proc_set_memory, with the code descriptor's access byte given: execve makes it a data segment
; while it writes the text (kernel/syscall/sys_exec.inc, exec_load).
;   in:  BX = the entry (its mem, inst, text and size set), AL = the code descriptor's access byte
;   out: nothing
proc_set_segments:
        pusha
        push es
        mov dx, SEL_PROC
        mov es, dx
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT
        mov si, [bx + proc_t.text]      ; SI = the code segment's bytes (0: one segment)
        mov cx, [bx + proc_t.size]      ; CX = the image's
        push ax
        mov ax, [bx + proc_t.mem]
        call mem_unit_base              ; DL:AX = the block
        add ax, [bx + proc_t.inst]      ; the code, after the instance data
        adc dl, 0
        pop bx                          ; BL = the code's access byte
        push cx
        test si, si
        jz .code
        mov cx, si
.code:  dec cx                          ; the limit: the last valid offset
        call gdt_write_descriptor
        pop cx
        add ax, si                      ; the data: after the code (two segments), or the same bytes
        adc dl, 0
        dec cx
        add di, 8
        mov bl, ACC_UDATA
        call gdt_write_descriptor
        pop es
        popa
        ret

; proc_new_ldt: proc_set_memory for a new program (execve) or a new process (fork): and no framebuffer (kernel/fs/fb.inc):
; null descriptors for the planes and the second segment.
;   in:  BX = the entry (its mem, inst and size set)
;   out: nothing
proc_new_ldt:
        call proc_set_memory
        pusha
        push es
        mov ax, SEL_PROC
        mov es, ax
        mov di, [bx + proc_t.ctx]
        add di, PROC_LDT + LDT_FB * 8
        xor ax, ax
        mov cx, 8
        rep stosw
        pop es
        popa
        ret

; proc_fork_entry: fill in a child's entry from the running process (the parent): its memory (a block of its own, with
; a copy of the parent's: the image and the libraries' instance data, and the same shared libraries), its files,
; current directory, name, process group and ignored signals; and a kernel
; stack from which the scheduler starts it in proc_child_start (kernel/syscall/sys_proc.inc), returning 0 from the
; same system call. The child is left RUNNABLE.
;   in:  BX = the child's entry (from proc_alloc)
;   out: CF clear; or CF set and AX = ENOMEM when no block is free (the entry stays free)
proc_fork_entry:
        pusha
        mov si, [proc_current]
        mov ax, [si + proc_t.inst]
        add ax, [si + proc_t.text]      ; (execve checked that the sum fits a word)
        mov dx, [si + proc_t.size]
        call mem_units                  ; CX = the parent's block's units
        mov dx, [bx + proc_t.pid]
        call mem_alloc                  ; AX = the child's block
        jc .failed
        mov [bx + proc_t.mem], ax
        mov dx, ax
        mov ax, [si + proc_t.mem]
        call mem_copy                   ; the parent's image and instance data, into it
        mov ax, [si + proc_t.inst]
        mov [bx + proc_t.inst], ax
        mov ax, [si + proc_t.size]
        mov [bx + proc_t.size], ax
        mov ax, [si + proc_t.heap]
        mov [bx + proc_t.heap], ax
        mov ax, [si + proc_t.text]
        mov [bx + proc_t.text], ax
        call proc_new_ldt
        mov byte [bx + proc_t.libs], 0  ; the parent's libraries, shared: counted once more
        mov al, [si + proc_t.libs]
        call lib_commit
        mov ax, [si + proc_t.pid]
        mov [bx + proc_t.ppid], ax
        push si
        push di
        lea si, [si + proc_t.pgid]      ; the same process group and session, ignored and blocked signals,
        lea di, [bx + proc_t.pgid]      ; descriptors to close on execve and controlling terminal
        mov cx, proc_t.tty + 1 - proc_t.pgid
        rep movsb
        pop di
        pop si
        call proc_signals_fork          ; the same signals' actions (kernel/syscall/sys_signal.inc)
        xor ax, ax
        mov [bx + proc_t.pending], ax   ; none pending: a signal sent to the parent is not the child's
        mov [bx + proc_t.pending + 2], ax
        mov [bx + proc_t.flags], al
        mov [bx + proc_t.status], ax
        call fpu_fork                   ; the parent's FPU state, copied
        push si
        push es                         ; its name (in the process area), and the files and directory: the
        mov ax, SEL_PROC                ; running view, into the child's place
        mov es, ax
        push ds
        mov si, [si + proc_t.ctx]
        add si, PROC_NAME
        mov di, [bx + proc_t.ctx]
        add di, PROC_NAME
        mov cx, PROC_NAME_MAX
        mov ds, ax
        rep movsb
        pop ds
        mov si, proc_vfs
        mov di, [bx + proc_t.ctx]
        mov cx, vfs_ctx_t_size
        rep movsb
        pop es
        call vfs_ctx_share              ; the child names the parent's open files too (kernel/fs/files.inc)
        pop si
        call proc_child_stack
        mov byte [bx + proc_t.state], PROC_RUNNABLE
        popa
        clc
        ret
.failed:
        mov bp, sp
        mov [bp + PUSHA_AX], ax         ; the errno, into the AX that POPA gives back
        popa
        stc
        ret

; proc_child_stack: lay out a new child's kernel stack, in the process area: at its top a copy of the parent's user
; frame (the registers its system call came with: kernel/syscall/syscall.inc), and below it a switch frame
; (switch_frame_t, kernel/proc/sched.inc) whose return address is proc_child_start, so that the first switch to the
; child returns from the system call in the child's memory, with the child's AX.
;   in:  BX = the child's entry
;   out: nothing
proc_child_stack:
        pusha
        push ds
        push es
        mov si, [proc_current]
        mov si, [si + proc_t.kstack_top]
        sub si, user_frame_t_size       ; the parent's frame
        mov di, [bx + proc_t.kstack_top]
        sub di, user_frame_t_size
        mov dx, di                      ; DX = the child's frame
        mov ax, di
        sub ax, switch_frame_t_size
        mov [bx + proc_t.ksp], ax
        mov ax, SEL_PROC
        mov ds, ax
        mov es, ax
        mov cx, user_frame_t_size
        rep movsb
        mov di, dx
        sub di, switch_frame_t_size
        push di
        mov cx, switch_frame_t_size
        xor al, al
        rep stosb
        pop di
        mov word [es:di + switch_frame_t.ip], proc_child_start
        mov word [es:di + switch_frame_t.user_ds], SEL_UDATA3
        mov word [es:di + switch_frame_t.user_ss], SEL_PROC
        mov [es:di + switch_frame_t.user_sp], dx
        pop es
        pop ds
        popa
        ret

; proc_start_init: make the first process, pid 1, and start /bin/sh in it at ring 3, as Linux starts init: the
; kernel's own execve, from a process entry whose kernel stack the kernel moves onto. Without /bin/sh there is
; nothing to run: a kernel panic. Does not return.
;   in:  nothing (proc_init has run)
proc_start_init:
        call proc_alloc                 ; the first entry, pid 1
        mov word [bx + proc_t.ppid], 0
        mov word [bx + proc_t.pgid], PID_INIT   ; (its memory: execve gives it a block)
        mov word [bx + proc_t.sid], PID_INIT    ; the first session: tty1's (kernel/tty.inc)
        call proc_signals_reset
        push bx
        mov bx, proc_vfs
        mov al, TTY_CONSOLE
        call vfs_ctx_init               ; descriptors 0-2 on tty1, the root as its directory
        pop bx
        mov byte [bx + proc_t.state], PROC_RUNNABLE
        cli
        mov [proc_current], bx
        mov ax, SEL_PROC                ; the boot stack is left for good, for the process's own kernel stack;
        mov ss, ax                      ; the room at its top is for the user frame execve lays out there, as
        mov sp, [bx + proc_t.kstack_top]        ; a system call's would be
        sub sp, user_frame_t_size
        call sched_load
        sti
        mov word [syscall_user_ds], SEL_KDATA   ; the "caller" of this execve is the kernel: its strings are here
        mov word [syscall_faulted], 0
        mov bx, proc_init_path
        mov cx, proc_init_argv
        mov dx, proc_init_envp
        call sys_execve
        jc .none
        xor ax, ax
        jmp syscall_resume              ; into /bin/sh at ring 3
.none:  mov si, msg_no_init
        jmp kernel_panic

; proc_spawn: make a process that runs a program on a terminal, started by the kernel itself (the window server:
; kernel/fs/fb.inc, fb_start_server): a new entry (its memory is given by execve), its own process group, the terminal as its
; controlling terminal, the kernel as its parent (ppid 0: the one that started it collects it, as fb_step does), and
; a kernel stack from which the scheduler starts it in proc_spawn_start, which makes the execve. It is left RUNNABLE.
; The path and argv are kept in proc_spawn_path and proc_spawn_argv until it runs: one spawn at a time.
;   in:  AL = the terminal's unit, BX = the program's path, CX = its argv (both in the kernel's data, and left there)
;   out: CF clear and AX = its pid; or CF set and AX = EAGAIN (the table is full)
proc_spawn:
        push bx
        push cx
        push dx
        push si
        push di
        mov [proc_spawn_path], bx
        mov [proc_spawn_argv], cx
        mov dl, al                      ; DL = the unit
        call proc_alloc                 ; BX = the entry (still free until it is filled in; its memory: execve's)
        jc .done
        mov [bx + proc_t.tty], dl
        mov ax, [bx + proc_t.pid]
        mov [bx + proc_t.pgid], ax
        mov [bx + proc_t.sid], ax       ; a session of its own (on the terminal it is given)
        call proc_signals_reset
        xor ax, ax
        mov [bx + proc_t.ppid], ax
        mov [bx + proc_t.cloexec], ax
        mov [bx + proc_t.status], ax
        mov [bx + proc_t.flags], al
        mov [bx + proc_t.libs], al
        mov di, [bx + proc_t.ctx]
        add di, PROC_NAME
        mov si, [proc_spawn_argv]
        mov si, [si]                    ; its name until execve gives it its own: argv[0]
        mov cx, PROC_NAME_MAX - 1
        push es
        push SEL_PROC
        pop es
        call str_copy
        pop es
        call proc_spawn_stack
        mov byte [bx + proc_t.state], PROC_RUNNABLE
        mov ax, [bx + proc_t.pid]
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret

; proc_spawn_stack: lay out a new process's kernel stack: room at its top for the user frame execve writes, and below
; it a switch frame (switch_frame_t, kernel/proc/sched.inc) whose return address is proc_spawn_start, with the kernel's
; data as the "caller's" segment (execve's strings are the kernel's).
;   in:  BX = the entry
;   out: nothing
proc_spawn_stack:
        pusha
        push es
        mov di, [bx + proc_t.kstack_top]
        sub di, user_frame_t_size
        mov dx, di                      ; DX = where its user frame will be
        sub di, switch_frame_t_size
        mov [bx + proc_t.ksp], di
        mov ax, SEL_PROC
        mov es, ax
        push di
        mov cx, switch_frame_t_size
        xor al, al
        rep stosb
        pop di
        mov word [es:di + switch_frame_t.ip], proc_spawn_start
        mov word [es:di + switch_frame_t.user_ds], SEL_KDATA
        mov word [es:di + switch_frame_t.user_ss], SEL_PROC
        mov [es:di + switch_frame_t.user_sp], dx
        pop es
        popa
        ret

; proc_spawn_start: where a process made by proc_spawn first runs, as the new process, on its own kernel stack: its
; view of the files (descriptors 0-2 on its terminal, the root as its directory), then execve of the program
; proc_spawn was given, as the kernel's own call, whose frame sends it to ring 3. When the program cannot be run it
; ends (status 127). Does not return.
;   in:  nothing (the switch frame proc_spawn_stack laid out)
proc_spawn_start:
        sti                             ; (the switch frame's flags were 0)
        mov bx, [proc_current]
        mov al, [bx + proc_t.tty]
        mov bx, proc_vfs
        call vfs_ctx_init
        mov bx, [proc_spawn_path]
        mov cx, [proc_spawn_argv]
        mov dx, proc_init_envp
        call sys_execve
        jc .none
        xor ax, ax
        jmp syscall_resume              ; into the program at ring 3
.none:  mov ax, PROC_NO_PROGRAM_STATUS
        jmp proc_exit

; proc_info: the process table as /dev/procs gives it: first the IDLE record, pid 0 ("idle", whose ticks are the
; ticks the CPU rested: no process was runnable; UNIX's pid 0, Linux's idle field of /proc/stat), then a procinfo_t
; record (kernel/syscall/calls.inc) for each process, zombies included, in the table's order.
;   in:  DI = where the records go (room for PROC_MAX + 1 of them)
;   out: CF clear and CX = their length in bytes
proc_info:
        push ax
        push bx
        push dx
        push si
        push di
        mov dx, di                      ; DX = where they start
        mov cx, procinfo_t_size         ; the idle record: zeros (pid, ppid, pgid, tty),
        xor al, al
        rep stosb
        mov di, dx
        mov byte [di + procinfo_t.state], 'R'
        mov word [di + procinfo_t.name], 'id'
        mov word [di + procinfo_t.name + 2], 'le'
        mov ax, [sched_idle_ticks]
        mov [di + procinfo_t.ticks], ax
        mov ax, [sched_idle_ticks + 2]
        mov [di + procinfo_t.ticks + 2], ax
        add di, procinfo_t_size
        mov bx, proc_table
.next:  mov al, [bx + proc_t.state]
        cmp al, PROC_FREE
        je .skip
        push bx
        mov bl, al
        xor bh, bh
        mov al, [proc_state_letters + bx]
        pop bx
        mov [di + procinfo_t.state], al
        mov ax, [bx + proc_t.pid]
        mov [di + procinfo_t.pid], ax
        mov ax, [bx + proc_t.ppid]
        mov [di + procinfo_t.ppid], ax
        mov ax, [bx + proc_t.pgid]
        mov [di + procinfo_t.pgid], ax
        mov al, [bx + proc_t.tty]
        inc al                          ; n of "ttyn" (TTY_NONE: 0, none)
        mov [di + procinfo_t.tty], al
        mov si, [bx + proc_t.ctx]
        add si, PROC_NAME
        add di, procinfo_t.name
        mov cx, PROC_NAME_MAX
        push ds
        push SEL_PROC
        pop ds
        rep movsb                       ; (DI = the record's ticks, after the name)
        pop ds
        mov ax, [bx + proc_t.ticks]
        stosw
        mov ax, [bx + proc_t.ticks + 2]
        stosw
        push dx
        mov dx, [bx + proc_t.pid]
        call mem_count_kb               ; AX = the KB of its blocks (a zombie has none)
        pop dx
        stosw
.skip:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        mov cx, di
        sub cx, dx
        pop di
        pop si
        pop dx
        pop bx
        pop ax
        clc
        ret

; proc_count: how many processes there are, zombies included (sysinfo's procs).
;   in:  nothing
;   out: AX = the count
proc_count:
        push bx
        xor ax, ax
        mov bx, proc_table
.next:  cmp byte [bx + proc_t.state], PROC_FREE
        je .skip
        inc ax
.skip:  add bx, proc_t_size
        cmp bx, proc_table_end
        jb .next
        pop bx
        ret
