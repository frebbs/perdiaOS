; user/libc/errors.inc: error messages.
;
; Job: turn an errno into the sentence a UNIX program prints ("No such file or directory"), and print a program's
; complaint in the usual shape: "cat: notes.txt: No such file or directory". The sentences are the C library's.
;
; The sentences are constants in the library's own segment. In the shared library (user/lib/libc.asm) that is its
; code segment, not the caller's DS, so they are read with a CS: prefix (in a static program CS and DS reach the
; same bytes, so the same code works there), and they are printed by put_strerror, which copies one onto the
; caller's stack first; a pointer into the library would mean nothing to the program.

ERROR_TEXT_MAX      equ 64              ; room for the longest sentence and its zero

        section .rodata
; Pairs of (errno, message); the list ends with errno 0.
error_messages:
        dw EPERM,        err_eperm
        dw ENOENT,       err_enoent
        dw ESRCH,        err_esrch
        dw EINTR,        err_eintr
        dw EIO,          err_eio
        dw ENXIO,        err_enxio
        dw E2BIG,        err_e2big
        dw ENOEXEC,      err_enoexec
        dw EBADF,        err_ebadf
        dw ECHILD,       err_echild
        dw EAGAIN,       err_eagain
        dw ENOMEM,       err_enomem
        dw EACCES,       err_eacces
        dw EFAULT,       err_efault
        dw ENOTBLK,      err_enotblk
        dw EBUSY,        err_ebusy
        dw EEXIST,       err_eexist
        dw EXDEV,        err_exdev
        dw ENODEV,       err_enodev
        dw ENOTDIR,      err_enotdir
        dw EISDIR,       err_eisdir
        dw EINVAL,       err_einval
        dw ENFILE,       err_enfile
        dw EMFILE,       err_emfile
        dw EFBIG,        err_efbig
        dw ENOTTY,       err_enotty
        dw ENOSPC,       err_enospc
        dw ESPIPE,       err_espipe
        dw EROFS,        err_erofs
        dw EMLINK,       err_emlink
        dw ERANGE,       err_erange
        dw ENAMETOOLONG, err_enametoolong
        dw ENOSYS,       err_enosys
        dw ENOTEMPTY,    err_enotempty
        dw ELOOP,        err_eloop
        dw ELIBACC,      err_elibacc
        dw ELIBBAD,      err_elibbad
        dw ELIBMAX,      err_elibmax
        dw EPIPE,        err_epipe
        dw EMSGSIZE,     err_emsgsize
        dw EADDRINUSE,   err_eaddrinuse
        dw ENETDOWN,     err_enetdown
        dw ENETUNREACH,  err_enetunreach
        dw ECONNRESET,   err_econnreset
        dw EISCONN,      err_eisconn
        dw ENOTCONN,     err_enotconn
        dw ETIMEDOUT,    err_etimedout
        dw ECONNREFUSED, err_econnrefused
        dw EHOSTUNREACH, err_ehostunreach
        dw 0,            err_unknown
err_eperm           db "Operation not permitted", 0
err_enoent          db "No such file or directory", 0
err_esrch           db "No such process", 0
err_eintr           db "Interrupted system call", 0
err_eio             db "Input/output error", 0
err_enxio           db "No such device or address", 0
err_e2big           db "Argument list too long", 0
err_enoexec         db "Exec format error", 0
err_ebadf           db "Bad file descriptor", 0
err_echild          db "No child processes", 0
err_eagain          db "Resource temporarily unavailable", 0
err_enomem          db "Cannot allocate memory", 0
err_eacces          db "Permission denied", 0
err_efault          db "Bad address", 0
err_enotblk         db "Block device required", 0
err_ebusy           db "Device or resource busy", 0
err_eexist          db "File exists", 0
err_exdev           db "Invalid cross-device link", 0
err_enodev          db "No such device", 0
err_enotdir         db "Not a directory", 0
err_eisdir          db "Is a directory", 0
err_einval          db "Invalid argument", 0
err_enfile          db "Too many open files in system", 0
err_emfile          db "Too many open files", 0
err_efbig           db "File too large", 0
err_enotty          db "Inappropriate ioctl for device", 0
err_enospc          db "No space left on device", 0
err_espipe          db "Illegal seek", 0
err_erofs           db "Read-only file system", 0
err_emlink          db "Too many links", 0
err_erange          db "Numerical result out of range", 0
err_enametoolong    db "File name too long", 0
err_enosys          db "Function not implemented", 0
err_enotempty       db "Directory not empty", 0
err_eloop           db "Too many levels of symbolic links", 0
err_elibacc         db "Can not access a needed shared library", 0
err_elibbad         db "Accessing a corrupted shared library", 0
err_elibmax         db "Attempting to link in too many shared libraries", 0
err_epipe           db "Broken pipe", 0
err_emsgsize        db "Message too long", 0
err_eaddrinuse      db "Address already in use", 0
err_enetdown        db "Network is down", 0
err_enetunreach     db "Network is unreachable", 0
err_econnreset      db "Connection reset by peer", 0
err_eisconn         db "Transport endpoint is already connected", 0
err_enotconn        db "Transport endpoint is not connected", 0
err_etimedout       db "Connection timed out", 0
err_econnrefused    db "Connection refused", 0
err_ehostunreach    db "No route to host", 0
err_unknown         db "Unknown error", 0

        section .text

; strerror: the message for an error number, in the library's own segment.
;   in:  AX = the errno (positive, or the negative value a system call returned)
;   out: CS:SI = the message
strerror:
        push ax
        push bx
        test ax, ax
        jns .look
        neg ax
.look:  mov bx, error_messages
.next:  cmp word [cs:bx], 0
        je .found
        cmp [cs:bx], ax
        je .found
        add bx, 4
        jmp .next
.found: mov si, [cs:bx + 2]
        pop bx
        pop ax
        ret

; put_strerror: print the message for an error number on standard output ("No such file or directory").
;   in:  AX = the errno (positive, or the negative value a system call returned)
;   out: nothing
put_strerror:
        push ax
        push si
        push di
        push bp
        mov bp, sp
        sub sp, ERROR_TEXT_MAX          ; a copy on the stack, which is in the program's DS (and ES)
        call strerror
        mov di, sp
.copy:  cs lodsb
        stosb
        test al, al
        jnz .copy
        mov si, sp
        call puts
        mov sp, bp
        pop bp
        pop di
        pop si
        pop ax
        ret

; put_separator: print ": ", between the parts of a complaint.
;   in:  nothing
;   out: nothing
put_separator:
        push ax
        mov al, ':'
        call putchar
        mov al, ' '
        call putchar
        pop ax
        ret

; complain: print "program: what: message" and a newline on the error stream (descriptor 2), as UNIX programs report
; a failure: standard output is pointed at standard error for the moment (dup, dup2) and then given back; when
; the descriptors cannot be copied the message goes to standard output.
;   in:  DI = the program's name, SI = what failed (a file name), AX = the errno
;   out: nothing
complain:
        push ax                         ; the errno
        push bx
        push cx
        mov bx, STDOUT
        call dup                        ; AX = a copy of standard output
        jc .plain
        push ax
        mov bx, STDERR
        mov cx, STDOUT
        call dup2
        mov bx, sp
        mov ax, [ss:bx + 6]             ; the errno again
        call complain_text
        pop bx                          ; the copy: standard output back
        mov cx, STDOUT
        call dup2
        call close
        jmp .done
.plain: mov bx, sp
        mov ax, [ss:bx + 4]
        call complain_text
.done:  pop cx
        pop bx
        pop ax
        ret

; complain_text: the words of complain, on standard output.
;   in:  DI = the program's name, SI = what failed, AX = the errno
;   out: nothing
complain_text:
        push si
        push si
        mov si, di
        call puts
        call put_separator
        pop si
        call puts
        call put_separator
        call put_strerror
        call put_newline
        pop si
        ret
