; kernel/syscall/sys_ioctl.inc: ioctl, the call for what read and write cannot say to a device.
;
; Job: the system call ioctl (54): ioctl(fd, request, argument) asks the device behind a descriptor to do something
; that is not reading or writing; each device has its own requests, Linux's numbers. perdiaOS knows these:
;   TIOCGPGRP (540Fh) and TIOCSPGRP (5410h), on the terminal: get or set its foreground process group, the one
;   Ctrl+C reaches (kernel/syscall/sys_tty.inc, tty_ioctl), as the shell does for each job;
;   TCGETS (5401h) and TCSETS (5402h; TCSETSW, TCSETSF), on a terminal or /dev/ttyS0: get or set its modes, a struct
;   termios, as tcgetattr and tcsetattr do (tty_ioctl, ttys_ioctl; the shell's line editor and /bin/launch read keys
;   so); TIOCSCTTY (540Eh), on a terminal: make it the controlling terminal of the caller's session;
;   VT_ACTIVATE (5606h), on the terminal: show virtual terminal n, the console (1) or the window server's screen
;   (7), as Linux's chvt asks for a console (kernel/fs/fb.inc, screen_activate); the first time, the kernel starts
;   the login screen, /bin/login, which becomes the window server, /bin/wm (fb_start_server).
;   VT_WMSTART (56F3h, perdiaOS's own), on the terminal: as VT_ACTIVATE 7, but the kernel starts /bin/wm itself, with
;   no login screen (fb_start_session): the shell's "wm" makes this call, as startx is run from a logged-in console.
;   VT_WMCONFIG (56F0h, perdiaOS's own), on the terminal: the window server reads the configuration file whose path
;   is the argument: passed on to it as a message when it runs, else given to it as its argument when the kernel
;   starts it (kernel/fs/fb.inc, fb_config); "wm FILE" makes this call before VT_ACTIVATE.
;   VT_WMWORKSPACE (56F1h, perdiaOS's own), on the terminal: move the window of the caller's terminal, when it was
;   opened for a command, to workspace n (the argument's low byte; 100h added: silent): passed on to the window
;   server (kernel/fs/win.inc); the launcher asks it for an application whose manifest names a workspace.
;   VT_WMSPAWN (56F2h, perdiaOS's own), on the terminal: the window server starts the command the argument points
;   at in a window of its own (as an "exec" bind's: "[float] calc"), once the caller's own window has closed when
;   the caller is a window's first process; passed on to the server (kernel/fs/fb.inc); the launcher asks it.
;   On /dev/win: the window device's requests, WIN_CREATE and the others (kernel/fs/win.inc).
;   KIOCSOUND (4B2Fh) and KDMKTONE (4B30h), on any terminal: the speaker's tones (kernel/drivers/speaker.inc); on
;   /dev/dsp: SNDCTL_DSP_RESET, SYNC and SPEED (kernel/fs/snd.inc). Both in kernel/syscall/snd_format.inc.
;   On /dev/eth0 and /dev/net: the network's requests (kernel/syscall/net_format.inc; kernel/fs/net.inc).
;   HDIO_GETGEO (0301h), on /dev/hda and its partitions: the disk's geometry and the partition's start, Linux's
;   struct hd_geometry (hd_geometry_t: kernel/fs/blk.inc, blk_ioctl); /bin/fdisk asks it.
; A descriptor that is not the terminal gets -ENOTTY, as on Linux; a request perdiaOS does not know, -EINVAL. In the
; text-mode build there is no window server, and the VT_ requests are -EINVAL.

        SYSCALL SYS_ioctl, sys_ioctl

        section .text

; sys_ioctl: ioctl(fd, request, argument).
;   in:  BX = the descriptor, CX = the request, DX = its argument
;   out: CF clear and AX = 0; or CF set and AX = EBADF, ENOTTY or EINVAL; VT_WMCONFIG: or why the file cannot be
;        read (ENOENT, EFBIG...)
sys_ioctl:
        cmp cx, TCGETS                  ; the terminal's modes and process group, 5401h-5410h: sys_tty.inc
        jb .screen
        cmp cx, TIOCGPTN                ; (and the pseudo-terminals' and window sizes', up to 5430h)
        ja .screen
        jmp tty_ioctl
.screen:
        call vfs_file
        jc .done
        cmp byte [bx + file_t.kind], NODE_WIN
        jne .not_win
        jmp win_dev_ioctl               ; /dev/win's requests (kernel/fs/win.inc)
.not_win:
        SND_NODE byte [bx + file_t.kind], snd_ioctl     ; the sound devices' requests (kernel/fs/snd.inc)
        mov al, [bx + file_t.kind]
        call net_kind
        je net_node_ioctl               ; /dev/eth0's and /dev/net's requests (kernel/fs/net.inc)
%ifndef PERDIA_TEXT_CONSOLE
        cmp byte [bx + file_t.kind], NODE_FB
        jne .not_fb
        jmp fb_ioctl                    ; /dev/fb0's requests (kernel/fs/fb.inc)
.not_fb:
%endif
        cmp byte [bx + file_t.kind], NODE_HD
        jne .not_hd
        jmp blk_ioctl                   ; HDIO_GETGEO: the hard disk's geometry (kernel/fs/blk.inc)
.not_hd:
        cmp byte [bx + file_t.kind], NODE_TTY
        jne .notty
        cmp ch, KD_IOCTL_GROUP
        jne .not_speaker
        jmp speaker_ioctl               ; KIOCSOUND, KDMKTONE: the speaker (kernel/drivers/speaker.inc)
.not_speaker:
%ifdef PERDIA_TEXT_CONSOLE
        jmp .invalid
%else
        mov al, WIN_MSG_CONFIG
        cmp cx, VT_WMCONFIG
        je .message
        mov al, WIN_MSG_SPAWN
        cmp cx, VT_WMSPAWN
        jne .activate
.message:
        call fb_config                  ; CF and AX as it returns them (kernel/fs/fb.inc)
        jc .done
        xor ax, ax
        ret
.activate:
        cmp cx, VT_WMWORKSPACE
        jne .vt
        call win_workspace              ; CF and AX as it returns them (kernel/fs/win.inc)
        jc .done
        xor ax, ax
        ret
.vt:    cmp cx, VT_WMSTART
        jne .chvt
        call fb_start_session           ; CF and AX as it returns them (kernel/fs/fb.inc)
        jmp .shown
.chvt:  cmp cx, VT_ACTIVATE
        jne .invalid
        test dh, dh
        jnz .invalid
        mov al, dl
        call screen_activate            ; CF and AX as this call returns them
.shown: jc .done
        xor ax, ax
        ret
%endif
.notty: mov ax, ENOTTY
        stc
.done:  ret
.invalid:
        mov ax, EINVAL
        stc
        ret
