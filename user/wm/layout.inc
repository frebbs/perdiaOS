; user/wm/layout.inc: the window manager's layout: Hyprland's dwindle tiling, as a binary tree per workspace.
;
; Job: say where every window of a workspace goes. Each workspace's windows are the LEAVES of a binary tree; every
; other node SPLITS its rectangle in two halves, side by side (WM_SPLIT_H) or one above the other (WM_SPLIT_V), and
; gives one to each child. This is the DWINDLE layout of Hyprland (and of bspwm before it): a new window SPLITS THE
; FOCUSED ONE, along that window's longer side, and takes the second half (the right or the lower one); closing a
; window gives its half back to its sibling, whose node takes the parent's place. So one window fills the
; workspace, a second halves it side by side, a third halves the second one top and bottom, and so on, each window
; smaller than the one before: a "dwindling" spiral.
;
; GAPS, as Hyprland's: gaps_out is the space between the windows and the screen's edges (and the bar), gaps_in is
; kept round every window, so two windows are 2 x gaps_in apart. The tree is laid out on the workspace's area made
; smaller by gaps_out - gaps_in all round, and every leaf's rectangle is then made smaller by gaps_in on each side;
; a gaps_out smaller than gaps_in counts as gaps_in. A window's rectangle (wm_win_t.rect) is its tile, border
; included. A FULLSCREEN window (Alt+F) instead covers the whole screen, the bar too, and the others are not drawn.
;
; The nodes come from one pool of WM_MAX_NODES records (a tree of n leaves has n - 1 splits). Every node keeps the
; rectangle it had at the last layout: the split a new window makes takes its direction from it, and the window's
; opening animation starts from the split line (user/wm/paint.inc). Node and window numbers are bytes; WM_NONE is
; "none".

WM_NODE_FREE        equ 0               ; wm_node_t.kind
WM_NODE_LEAF        equ 1               ; a window: .a is its number
WM_SPLIT_H          equ 2               ; two halves side by side: .a left, .b right
WM_SPLIT_V          equ 3               ; one above the other: .a above, .b below
WM_MAX_NODES        equ WM_MAX_WINDOWS * 2
WM_NODE_SHIFT       equ 4               ; a node record is 16 bytes
WM_DIR_LEFT         equ CONF_WM_DIR_LEFT    ; directions, for the focus and swap keys (lib/conf_wm.inc)
WM_DIR_RIGHT        equ CONF_WM_DIR_RIGHT
WM_DIR_UP           equ CONF_WM_DIR_UP
WM_DIR_DOWN         equ CONF_WM_DIR_DOWN

; One node of a workspace's tree.
struc wm_node_t
    .kind       resb 1                  ; WM_NODE_*, WM_SPLIT_*
    .parent     resb 1                  ; its parent node, or WM_NONE for the root
    .a          resb 1                  ; a split: its first child; a leaf: its window
    .b          resb 1                  ; a split: its second child
    .rect       resb rect_t_size        ; its rectangle at the last layout
    .pad        resb 4
endstruc

        section .bss
wm_nodes            resb WM_MAX_NODES * wm_node_t_size
wm_area             resb rect_t_size    ; the tree's rectangle: the workspace's area, less the outer gap
wm_best             resw 1              ; wm_neighbour: the best distance so far

        section .text

; wm_node: a node's record.
;   in:  AL = the node's number
;   out: DI = its wm_node_t
wm_node:
        push ax
        push cx
        xor ah, ah
        mov cl, WM_NODE_SHIFT
        shl ax, cl
        add ax, wm_nodes
        mov di, ax
        pop cx
        pop ax
        ret

; wm_node_alloc: a free node, made a leaf with no parent.
;   in:  nothing
;   out: AL = its number (there is always one: the pool holds a full tree of WM_MAX_WINDOWS)
wm_node_alloc:
        push di
        xor al, al
.find:  call wm_node
        cmp byte [di + wm_node_t.kind], WM_NODE_FREE
        je .found
        inc al
        jmp .find
.found: mov byte [di + wm_node_t.kind], WM_NODE_LEAF
        mov byte [di + wm_node_t.parent], WM_NONE
        pop di
        ret

; wm_node_replace: put a node where another was: in its parent's place for it, or as its workspace's root.
;   in:  AL = the old node, AH = the new one, BL = the old one's parent (WM_NONE: it was the root), DL = the
;        workspace
;   out: nothing (the new node's parent is set too)
wm_node_replace:
        push bx
        push di
        push ax
        mov al, ah
        call wm_node
        mov [di + wm_node_t.parent], bl
        pop ax
        cmp bl, WM_NONE
        jne .child
        xor bh, bh
        mov bl, dl
        mov [wm_ws_root + bx], ah
        jmp .done
.child: push ax
        mov al, bl
        call wm_node
        pop ax
        cmp [di + wm_node_t.a], al
        jne .second
        mov [di + wm_node_t.a], ah
        jmp .done
.second:
        mov [di + wm_node_t.b], ah
.done:  pop di
        pop bx
        ret

; wm_first_window: the window of the first leaf under a node (going down the first children).
;   in:  AL = the node
;   out: AL = the window
wm_first_window:
        push di
.down:  call wm_node
        mov al, [di + wm_node_t.a]
        cmp byte [di + wm_node_t.kind], WM_NODE_LEAF
        jne .down
        pop di
        ret

; wm_tree_insert: put a window into a workspace's tree: as its root when the workspace is empty, else by splitting the
; workspace's tile focused last (wm_ws_tile, user/wm/float.inc: the focused window itself may float) along its
; longer side, the new window taking the second half.
;   in:  AL = the window, DL = the workspace
;   out: nothing
wm_tree_insert:
        push ax
        push bx
        push cx
        push si
        push di
        mov cl, al                      ; CL = the window
        call wm_layout                  ; the rectangles the split is decided from
        call wm_node_alloc
        mov ch, al                      ; CH = its leaf
        call wm_node
        mov [di + wm_node_t.a], cl
        mov al, cl
        call wm_win
        mov [si + wm_win_t.node], ch
        xor bh, bh
        mov bl, dl
        mov al, [wm_ws_root + bx]
        cmp al, WM_NONE
        jne .split
        mov [wm_ws_root + bx], ch
        jmp .done
.split: mov al, [wm_ws_tile + bx]       ; the leaf to split: the tile focused last (or the first one)
        cmp al, WM_NONE
        jne .focused
        mov al, [wm_ws_root + bx]
        call wm_first_window
.focused:
        call wm_win
        mov al, [si + wm_win_t.node]    ; AL = that leaf
        call wm_node
        mov si, di                      ; SI = its record
        push ax
        call wm_node_alloc
        mov ah, al                      ; AH = the new split
        pop bx
        mov al, bl                      ; AL = the leaf
        mov bl, [si + wm_node_t.parent]
        call wm_node_replace            ; the split takes the leaf's place
        push ax
        mov al, ah
        call wm_node                    ; DI = the split
        pop ax
        mov [di + wm_node_t.a], al
        mov [di + wm_node_t.b], ch
        mov byte [di + wm_node_t.kind], WM_SPLIT_H
        mov bx, [si + wm_node_t.rect + rect_t.w]
        cmp bx, [si + wm_node_t.rect + rect_t.h]
        jae .dir
        mov byte [di + wm_node_t.kind], WM_SPLIT_V    ; taller than wide: one above the other
.dir:   push si
        push di
        add si, wm_node_t.rect
        add di, wm_node_t.rect
        call wm_rect_copy               ; the split's rectangle is the leaf's (until the next layout)
        pop di
        pop si
        mov [si + wm_node_t.parent], ah
        mov al, ch
        mov bl, ah
        call wm_node
        mov [di + wm_node_t.parent], bl
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_tree_remove: take a window out of its workspace's tree; its sibling's node takes their parent's place.
;   in:  AL = the window
;   out: AL = a window to give the focus to (one in the sibling's half), or WM_NONE when the workspace is now empty
wm_tree_remove:
        push bx
        push dx
        push si
        push di
        push ax
        call wm_win
        mov dl, [si + wm_win_t.ws]
        mov al, [si + wm_win_t.node]
        call wm_node
        mov byte [di + wm_node_t.kind], WM_NODE_FREE
        mov bl, [di + wm_node_t.parent]
        cmp bl, WM_NONE
        jne .parent
        xor bh, bh                      ; it was the root: the workspace is empty
        mov bl, dl
        mov byte [wm_ws_root + bx], WM_NONE
        mov al, WM_NONE
        jmp .done
.parent:
        mov ah, al                      ; AH = the leaf
        mov al, bl
        call wm_node                    ; DI = the parent
        mov byte [di + wm_node_t.kind], WM_NODE_FREE
        mov bh, [di + wm_node_t.a]      ; BH = the sibling
        cmp bh, ah
        jne .sibling
        mov bh, [di + wm_node_t.b]
.sibling:
        mov ah, bh                      ; the sibling takes the parent's place
        mov bl, [di + wm_node_t.parent]
        call wm_node_replace
        mov al, ah
        call wm_first_window
.done:  mov dl, al
        pop ax                          ; AH as it came
        mov al, dl
        pop di
        pop si
        pop dx
        pop bx
        ret

; wm_swap: swap two windows' places in their tree (their leaves change windows).
;   in:  AL = one window, AH = the other
;   out: nothing
wm_swap:
        push bx
        push si
        push di
        push ax
        call wm_win
        mov bl, [si + wm_win_t.node]    ; BL = the first's leaf
        mov al, ah
        call wm_win
        mov bh, [si + wm_win_t.node]    ; BH = the second's leaf
        mov [si + wm_win_t.node], bl
        pop ax
        push ax
        call wm_win
        mov [si + wm_win_t.node], bh
        mov al, bl
        call wm_node
        mov [di + wm_node_t.a], ah      ; the first leaf now holds the second window
        pop ax
        push ax
        xchg al, bh
        call wm_node
        mov [di + wm_node_t.a], bh      ; and the second leaf the first window
        pop ax
        pop di
        pop si
        pop bx
        ret

; wm_layout: work out the rectangle of every window of a workspace (see the file's header).
;   in:  DL = the workspace
;   out: nothing
wm_layout:
        push ax
        push bx
        push cx
        push si
        push di
        call float_layout               ; the floating windows: each its own rectangle (user/wm/float.inc)
        xor bh, bh
        mov bl, dl
        mov al, [wm_ws_root + bx]
        cmp al, WM_NONE
        je .full
        push ax
        mov al, [wm_gaps_out]
        xor ah, ah
        sub al, [wm_gaps_in]
        jae .inset
        xor al, al                      ; the outer gap is never smaller than the inner one
.inset: mov cx, ax                      ; CX = how much smaller than the workspace's area all round
        mov [wm_area + rect_t.x], cx
        mov ax, WM_BAR_HEIGHT
        add ax, cx
        mov [wm_area + rect_t.y], ax
        shl cx, 1
        mov ax, GFX_WIDTH
        sub ax, cx
        mov [wm_area + rect_t.w], ax
        mov ax, GFX_HEIGHT - WM_BAR_HEIGHT
        sub ax, cx
        mov [wm_area + rect_t.h], ax
        pop ax
        call wm_node
        mov si, wm_area
        push di
        add di, wm_node_t.rect
        call wm_rect_copy
        pop di
        call wm_layout_node
.full:  mov al, [wm_ws_full + bx]       ; a fullscreen window: the whole screen
        cmp al, WM_NONE
        je .done
        call wm_win
        mov word [si + wm_win_t.rect + rect_t.x], 0
        mov word [si + wm_win_t.rect + rect_t.y], 0
        mov word [si + wm_win_t.rect + rect_t.w], GFX_WIDTH
        mov word [si + wm_win_t.rect + rect_t.h], GFX_HEIGHT
.done:  pop di
        pop si
        pop cx
        pop bx
        pop ax
        ret

; wm_layout_node: lay out a node whose rectangle is set: a leaf gives its window the rectangle less gaps_in all
; round; a split halves it for its children and lays them out in turn.
;   in:  AL = the node
;   out: nothing
wm_layout_node:
        push ax
        push bx
        push cx
        push dx
        push si
        push di
        call wm_node
        cmp byte [di + wm_node_t.kind], WM_NODE_LEAF
        jne .split
        mov al, [di + wm_node_t.a]
        call wm_win
        add si, wm_win_t.rect
        xchg si, di
        add si, wm_node_t.rect
        call wm_rect_copy               ; the window's tile: the leaf's rectangle...
        mov al, [wm_gaps_in]
        xor ah, ah
        add [di + rect_t.x], ax         ; ...less gaps_in on every side
        add [di + rect_t.y], ax
        shl ax, 1
        sub [di + rect_t.w], ax
        sub [di + rect_t.h], ax
        jmp .done
.split: mov si, di                      ; SI = the split
        mov bx, rect_t.w                ; BX: the field that is halved (w or h), the one the second half moves on
        mov dx, rect_t.x
        cmp byte [si + wm_node_t.kind], WM_SPLIT_H
        je .halve
        mov bx, rect_t.h
        mov dx, rect_t.y
.halve: mov al, [si + wm_node_t.a]
        call wm_node                    ; DI = the first child
        push si
        add si, wm_node_t.rect
        add di, wm_node_t.rect
        call wm_rect_copy
        pop si
        mov cx, [si + wm_node_t.rect + bx]
        shr cx, 1                       ; CX = the first half
        mov [di + bx], cx
        call wm_layout_node
        mov al, [si + wm_node_t.b]
        call wm_node                    ; DI = the second child
        push si
        add si, wm_node_t.rect
        add di, wm_node_t.rect
        call wm_rect_copy
        pop si
        sub [di + bx], cx               ; the rest...
        xchg bx, dx
        add [di + bx], cx               ; ...after the first half
        call wm_layout_node
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        pop ax
        ret

; wm_rect_copy: copy a rectangle.
;   in:  SI = the rect_t to copy, DI = where to
;   out: nothing
wm_rect_copy:
        push ax
        mov ax, [si + rect_t.x]
        mov [di + rect_t.x], ax
        mov ax, [si + rect_t.y]
        mov [di + rect_t.y], ax
        mov ax, [si + rect_t.w]
        mov [di + rect_t.w], ax
        mov ax, [si + rect_t.h]
        mov [di + rect_t.h], ax
        pop ax
        ret

; wm_neighbour: the window next to another in a direction: of the windows of its workspace lying wholly on that side
; of it, the one whose centre is nearest (by |dx| + |dy|).
;   in:  AL = the window, DL = the direction (WM_DIR_*)
;   out: CF clear and AL = the neighbour; or CF set (AL unchanged) when there is none
wm_neighbour:
        push bx
        push cx
        push dx
        push si
        push di
        call wm_win
        mov di, si                      ; DI = the window
        mov word [wm_best], 0xFFFF
        mov ah, WM_NONE                 ; AH = the best so far
        xor cl, cl                      ; CL = each window in turn
.next:  cmp cl, WM_MAX_WINDOWS
        jae .end
        push ax
        mov al, cl
        call wm_win
        pop ax
        cmp cl, al
        je .skip
        test byte [si + wm_win_t.flags], WM_WIN_USED
        jz .skip
        mov ch, [si + wm_win_t.ws]
        cmp ch, [di + wm_win_t.ws]
        jne .skip
        call .beside
        jc .skip
        call .distance                  ; BX = it
        cmp bx, [wm_best]
        jae .skip
        mov [wm_best], bx
        mov ah, cl
.skip:  inc cl
        jmp .next
.end:   cmp ah, WM_NONE
        stc
        je .done
        mov al, ah
        clc
.done:  pop di
        pop si
        pop dx
        pop cx
        pop bx
        ret
.beside:                                ; is SI's window wholly on side DL of DI's? CF set when not
        push ax
        push bx
        mov bx, rect_t.x                ; left and right compare x and w; up and down y and h
        cmp dl, WM_DIR_UP
        jb .axis
        mov bx, rect_t.y
.axis:  test dl, 1                      ; left and up are even: the other window ends before this one starts
        jnz .after
        mov ax, [si + wm_win_t.rect + bx]
        add ax, [si + wm_win_t.rect + bx + rect_t.w - rect_t.x]
        cmp ax, [di + wm_win_t.rect + bx]
        jg .no
        jmp .yes
.after: mov ax, [di + wm_win_t.rect + bx]   ; right and down: it starts after this one ends
        add ax, [di + wm_win_t.rect + bx + rect_t.w - rect_t.x]
        cmp [si + wm_win_t.rect + bx], ax
        jl .no
.yes:   pop bx
        pop ax
        clc
        ret
.no:    pop bx
        pop ax
        stc
        ret
.distance:                              ; BX = |dx| + |dy| between the centres of SI's and DI's windows
        push ax
        push dx
        mov bx, rect_t.x
        call .axis_gap
        mov dx, ax
        mov bx, rect_t.y
        call .axis_gap
        add ax, dx
        mov bx, ax
        pop dx
        pop ax
        ret
.axis_gap:                              ; AX = |centre(SI) - centre(DI)| along the axis of field BX (x or y)
        push cx
        mov ax, [si + wm_win_t.rect + bx + rect_t.w - rect_t.x]
        sar ax, 1
        add ax, [si + wm_win_t.rect + bx]
        mov cx, [di + wm_win_t.rect + bx + rect_t.w - rect_t.x]
        sar cx, 1
        add cx, [di + wm_win_t.rect + bx]
        sub ax, cx
        jns .positive
        neg ax
.positive:
        pop cx
        ret
