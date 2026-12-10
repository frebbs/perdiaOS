; user/bin/wget.asm: /bin/wget: fetch a file from a web server (HTTP/1.0 GET) into /tmp.
;
; Job: the smallest useful TCP client:   wget [-O FILE] URL
;   wget http://10.0.2.2:8080/notes.txt       saves /tmp/notes.txt ("wget: saved 1234 bytes to /tmp/notes.txt")
;   wget example.org                          the page "/", saved as /tmp/index.html
;   wget -O /tmp/n.txt 10.0.2.2:8080/notes.txt     saved under that name
;   wget -O - 10.0.2.2:8080/notes.txt         written to standard output instead
; A URL is [http://]HOST[:PORT][/PATH]; the port is 80 unless given; HOST is a name or an address. /tmp is the one
; place that can be written (a file system in memory), so a page must fit there. The program opens a TCP connection
; (user/libnet/net.inc), sends
;   GET /PATH HTTP/1.0        Host: HOST        and an empty line
; and reads until the server closes the connection, as HTTP/1.0 ends a page: first the HEADER (a status line,
; "HTTP/1.0 200 OK", and lines up to an empty one), then the page itself. Any status but 200 is reported
; ("wget: server said: HTTP/1.0 404 Not Found") and nothing is saved; the exit status is then 1.
; Limits: no HTTPS, no redirects, no chunked answers (HTTP/1.0 has none), the header's fields are not read.

%include "user/libc/crt0_shared.inc"
        IMPORT_LIBC open, close, read, write, ioctl, puts, put_newline, put_udec32, complain, \
                    str_parse_uint, str_equal_nocase, str_len
%include "user/libnet/net.inc"
%include "user/libnet/inet.inc"
%include "user/libnet/dns.inc"

WGET_PORT           equ 80
WGET_HOST_MAX       equ 63
WGET_PATH_MAX       equ 127
WGET_STATUS_MAX     equ 79
WGET_CHUNK          equ 512
WGET_NAME_MAX       equ 63              ; the saved file's name, with "/tmp/"
HTTP_OK_AT          equ 9               ; where the status is in "HTTP/1.0 200 OK"
EXIT_FAILURE        equ 1

        section .rodata
wget_name           db "wget", 0
wget_usage          db "wget: usage: wget [-O FILE] [http://]HOST[:PORT][/PATH]", 13, 10, 0
wget_opt_o          db "-O", 0
wget_stdout         db "-", 0
wget_scheme         db "http://", 0
wget_tmp            db "/tmp/", 0
wget_index          db "index.html", 0
wget_get            db "GET ", 0
wget_version        db " HTTP/1.0", 13, 10, "Host: ", 0
wget_blank          db 13, 10, 13, 10, 0
wget_unknown        db ": unknown host", 13, 10, 0
wget_prefix         db "wget: ", 0
wget_said           db "wget: server said: ", 0
wget_no_answer      db "wget: the server sent no answer", 13, 10, 0
wget_saved          db "wget: saved ", 0
wget_bytes_to       db " bytes to ", 0

        section .bss
wget_fd             resw 1              ; the connection
wget_out            resw 1              ; where the page goes
wget_file           resw 1              ; -O's name, or 0
wget_path           resw 1              ; the path in the URL (or 0: "/")
wget_port           resw 1
wget_matched        resb 1              ; how much of the header's end (CR LF CR LF) has been seen
wget_in_body        resb 1              ; 1 once the header is over
wget_status_done    resb 1              ; 1 once the status line has been read whole
wget_status_len     resw 1
wget_total          resd 1              ; the page's bytes so far
wget_address        resb 4
wget_host           resb WGET_HOST_MAX + 1
wget_status         resb WGET_STATUS_MAX + 1
wget_save           resb WGET_NAME_MAX + 1
wget_request        resb WGET_PATH_MAX + WGET_HOST_MAX + 32
wget_buffer         resb WGET_CHUNK

        section .text

; main: wget [-O FILE] URL.
;   in:  CX = argc, SI = argv
;   out: AX = the exit status: 0, or 1
main:
        cmp cx, 2
        je .url
        cmp cx, 4
        jne .usage
        push si
        mov si, [si + 2]
        mov di, wget_opt_o
        call str_equal_nocase
        pop si
        jc .usage
        mov ax, [si + 4]
        mov [wget_file], ax
        add si, 4
.url:   mov si, [si + 2]
        call wget_parse_url
        jc .usage
        mov si, wget_host
        mov di, wget_address
        call gethostbyname
        jnc .connect
        cmp ax, -ENOENT
        jne .failed
        mov si, wget_prefix
        call puts
        mov si, wget_host
        call puts
        mov si, wget_unknown
        call puts
        jmp .fail
.connect:
        mov ax, SOCK_STREAM
        call socket
        jc .failed
        mov [wget_fd], ax
        mov bx, ax
        mov si, wget_address
        mov dx, [wget_port]
        call connect
        jc .failed
        call wget_send_request
        jc .failed
        mov word [wget_out], STDOUT     ; (until the header says the page is there)
.read:  mov bx, [wget_fd]
        mov cx, wget_buffer
        mov dx, WGET_CHUNK
        call read
        jc .failed
        test ax, ax
        jz .end
        mov cx, ax
        mov si, wget_buffer
        call wget_take                  ; CF set: stop (AX = the exit status)
        jnc .read
        push ax
        call .close
        pop ax
        ret
.end:   call .close
        cmp byte [wget_in_body], 0
        jne .done
        mov si, wget_no_answer
        call puts
        jmp .fail
.done:  cmp word [wget_out], STDOUT
        je .ok
        mov si, wget_saved              ; "wget: saved 1234 bytes to /tmp/notes.txt"
        call puts
        mov ax, [wget_total]
        mov dx, [wget_total + 2]
        xor cx, cx
        call put_udec32
        mov si, wget_bytes_to
        call puts
        mov si, [wget_file]
        call puts
        call put_newline
.ok:    xor ax, ax
        ret
.close: mov bx, [wget_fd]
        call close
        mov bx, [wget_out]
        cmp bx, STDOUT
        je .closed
        call close
.closed:
        ret
.failed:
        mov di, wget_name
        mov si, wget_host
        call complain
.fail:  mov ax, EXIT_FAILURE
        ret
.usage: mov si, wget_usage
        call puts
        jmp .fail

; wget_parse_url: take a URL apart: [http://]HOST[:PORT][/PATH], into wget_host, wget_port and wget_path.
;   in:  SI = the URL
;   out: CF clear; or CF set when it has no host, or a host or port that cannot be right
wget_parse_url:
        mov word [wget_port], WGET_PORT
        mov di, wget_scheme             ; an "http://" at the start is stepped over
        mov bx, si
.scheme:
        mov al, [di]
        test al, al
        jz .host
        cmp al, [bx]
        jne .plain
        inc di
        inc bx
        jmp .scheme
.host:  mov si, bx
.plain: mov di, wget_host
        mov cx, WGET_HOST_MAX
.char:  lodsb
        test al, al
        jz .ended
        cmp al, '/'
        je .ended
        cmp al, ':'
        je .ended
        jcxz .bad
        stosb
        dec cx
        jmp .char
.ended: mov byte [di], 0
        cmp di, wget_host
        je .bad
        cmp al, ':'
        jne .path
        call str_parse_uint             ; AX = the port
        jc .bad
        test ax, ax
        jz .bad
        mov [wget_port], ax
        lodsb
.path:  test al, al
        jz .ok
        cmp al, '/'
        jne .bad
        dec si
        mov [wget_path], si
        call str_len
        cmp cx, WGET_PATH_MAX
        ja .bad
.ok:    clc
        ret
.bad:   stc
        ret

; wget_send_request: send "GET path HTTP/1.0", the Host line and the empty line.
;   in:  nothing
;   out: CF set and AX = -errno when it cannot be sent
wget_send_request:
        mov di, wget_request
        mov si, wget_get
        call .add
        mov si, [wget_path]
        test si, si
        jnz .path
        mov si, wget_blank + 4          ; (an empty string)
        mov al, '/'
        stosb
.path:  call .add
        mov si, wget_version
        call .add
        mov si, wget_host
        call .add
        mov si, wget_blank
        call .add
        mov cx, di
        sub cx, wget_request
        mov si, wget_request
        mov bx, [wget_fd]
        jmp send_all
.add:   lodsb                           ; a string joins the request
        test al, al
        jz .added
        stosb
        jmp .add
.added: ret

; wget_take: take the bytes just read: the header's (the status line is kept, the rest stepped over), then the
; page's, which are written out.
;   in:  SI = the bytes, CX = how many
;   out: CF clear to go on; CF set to stop, AX = the exit status
wget_take:
.next:  test cx, cx
        jz .more
        cmp byte [wget_in_body], 0
        jne .body
        lodsb
        dec cx
        mov bl, [wget_matched]
        xor bh, bh
        cmp al, [wget_blank + bx]       ; the next character of CR LF CR LF?
        je .match
        xor bl, bl
        cmp al, 13
        jne .keep
.match: inc bl
.keep:  mov [wget_matched], bl
        cmp bl, 4
        je .header_end
        cmp byte [wget_status_done], 0  ; the first line is kept: the status
        jne .next
        cmp al, 13
        je .line_end
        mov bx, [wget_status_len]
        cmp bx, WGET_STATUS_MAX
        jae .next
        mov [wget_status + bx], al
        inc word [wget_status_len]
        jmp .next
.line_end:
        mov byte [wget_status_done], 1  ; (the buffer started as zeros: the line is terminated)
        jmp .next
.header_end:
        mov byte [wget_in_body], 1
        cmp word [wget_status + HTTP_OK_AT], "20"
        jne .refused
        cmp byte [wget_status + HTTP_OK_AT + 2], '0'
        jne .refused
        call wget_open_output
        jnc .next
        mov ax, EXIT_FAILURE
        stc
        ret
.body:  mov bx, [wget_out]              ; the page: written out, all of it
        add [wget_total], cx
        adc word [wget_total + 2], 0
.write: mov dx, cx
        push cx
        mov cx, si
        call write
        pop cx
        jc .failed
        add si, ax
        sub cx, ax
        jnz .write
.more:  clc
        ret
.failed:
        mov di, wget_name
        mov si, [wget_file]
        call complain
        mov ax, EXIT_FAILURE
        stc
        ret
.refused:
        mov si, wget_said               ; "wget: server said: HTTP/1.0 404 Not Found"
        call puts
        mov si, wget_status
        call puts
        call put_newline
        mov ax, EXIT_FAILURE
        stc
        ret

; wget_open_output: open the file the page is saved in: -O's (or standard output for "-"), else /tmp/ and the last
; name of the URL's path ("index.html" when it has none).
;   in:  nothing
;   out: CF clear; or CF set when it cannot be opened (said)
wget_open_output:
        push cx
        push si
        mov si, [wget_file]
        test si, si
        jz .from_url
        mov di, wget_stdout
        call str_equal_nocase
        jc .open
        jmp .ok                         ; "-": standard output (wget_out is STDOUT already)
.from_url:
        mov di, wget_save
        mov si, wget_tmp
        call wget_send_request.add
        mov si, [wget_path]
        mov bx, wget_index
        test si, si
        jz .name
.scan:  lodsb                           ; BX = what follows the path's last "/"
        test al, al
        jz .scanned
        cmp al, '/'
        jne .scan
        mov bx, si
        jmp .scan
.scanned:
        cmp byte [bx], 0
        jne .name
        mov bx, wget_index
.name:  mov si, bx
        mov cx, WGET_NAME_MAX - 5
.copy:  lodsb
        stosb
        test al, al
        jz .named
        loop .copy
        mov byte [di], 0
.named: mov si, wget_save
        mov [wget_file], si
.open:  mov bx, si
        mov cx, O_WRONLY | O_CREAT | O_TRUNC
        call open
        jc .failed
        mov [wget_out], ax
.ok:    clc
        jmp .done
.failed:
        mov di, wget_name
        mov si, [wget_file]
        call complain
        stc
.done:  pop si
        pop cx
        ret

%include "user/libc/libc_shared.inc"
