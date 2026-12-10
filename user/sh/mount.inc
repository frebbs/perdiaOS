; user/sh/mount.inc: the shell's commands for file systems: mount and umount.
;
; Job: put a pfs floppy's files into the tree and take them out again, through the mount and umount system calls
; (kernel/fs/vfs_mount.inc), as UNIX's commands of the same names do:
;   mount /dev/fd1 /mnt pfs     the pfs floppy in drive B: becomes /mnt (read-write when it was unmounted cleanly;
;                               else read-only, and the kernel says why: docs/PFS.md)
;   umount /mnt
;   mount                       the file systems mounted, one a line, as /dev/mounts gives them (kernel/fs/dev.inc)
;   mount -q DEVICE DIR pfs     the same, and a failure is not reported (the status says it): /etc/rc mounts the
;                               applications disk so, when there may be no disk in drive B: (docs/DISK.md)
; The device, the directory and the type are all given: there is no /etc/fstab to look them up in, and pfs is the
; one type there is to mount. A failure is reported with both paths ("mount: /dev/fd1 on /mnt: Device or resource
; busy"), as the error can be either's.

MOUNT_WORDS         equ 3               ; device, directory, type

        COMMAND "mount",  sh_mount,  "mount a pfs floppy: mount [-q] <device> <directory> pfs (none: list)"
        COMMAND "umount", sh_umount, "unmount a file system: umount <directory>"

        section .rodata
mount_name          db "mount", 0
umount_name         db "umount", 0
mount_list          db "/dev/mounts", 0
mount_usage         db "mount: usage: mount <device> <directory> pfs (mount /dev/fd1 /mnt pfs)", 13, 10, 0
umount_usage        db "umount: usage: umount <directory>", 13, 10, 0
mount_on            db " on ", 0

        section .bss
mount_words         resw MOUNT_WORDS
mount_what          resb SH_LINE_MAX + 1    ; "<device> on <directory>"
mount_quiet         resb 1                  ; 1 after "-q": an error is not said

        section .text

; sh_mount: mount <device> <directory> <type>: mount a file system through the mount system call; with no
; arguments, list the file systems mounted.
;   in:  SI = the arguments
;   out: nothing
sh_mount:
        cmp byte [si], 0
        jne .words
        mov si, mount_list
        jmp cat_quiet                   ; (user/sh/files.inc)
.words: mov byte [mount_quiet], 0
        cmp word [si], '-q'             ; "-q " first: say nothing when it fails (the word's bytes: '-', 'q')
        jne .arguments
        cmp byte [si + 2], ' '
        jne .arguments
        mov byte [mount_quiet], 1
        add si, 3
.arguments:
        mov di, mount_words
        mov cx, MOUNT_WORDS
.word:  call sh_split_word              ; AX = the word
        jc .usage
        mov [di], ax
        add di, 2
        loop .word
        call str_skip_spaces
        cmp byte [si], 0
        jne .usage
        mov bx, [mount_words]
        mov cx, [mount_words + 2]
        mov dx, [mount_words + 4]
        xor si, si                      ; no flags: read-write when the volume is clean
        xor di, di                      ; no data
        call mount
        jnc .done
        cmp byte [mount_quiet], 0
        jne .done
        push ax                         ; the error
        mov di, mount_what              ; "<device> on <directory>"
        mov si, [mount_words]
        call .append
        mov si, mount_on
        call .append
        mov si, [mount_words + 2]
        call .append
        pop ax
        mov si, mount_what
        mov di, mount_name
        call complain
.done:  ret
.usage: mov si, mount_usage
        call puts
        ret
.append:                                ; SI's text to DI, with a zero after it
        lodsb
        mov [di], al
        test al, al
        jz .appended
        inc di
        jmp .append
.appended:
        ret

; sh_umount: umount <directory>: unmount the file system mounted there, through the umount system call.
;   in:  SI = the arguments
;   out: nothing
sh_umount:
        call sh_split_word
        jc .usage
        call str_skip_spaces
        cmp byte [si], 0
        jne .usage
        mov si, ax
        mov bx, si
        call umount
        jnc .done
        mov di, umount_name
        call complain
.done:  ret
.usage: mov si, umount_usage
        call puts
        ret

; sh_split_word: take the next word of a line: spaces before it are skipped, and the space after it becomes its
; zero.
;   in:  SI = the line
;   out: CF clear, AX = the word and SI past it; or CF set when the line has no more words
sh_split_word:
        call str_skip_spaces
        cmp byte [si], 0
        je .none
        mov ax, si
.char:  inc si
        cmp byte [si], 0
        je .end
        cmp byte [si], ' '
        jne .char
        mov byte [si], 0
        inc si
.end:   clc
        ret
.none:  stc
        ret
