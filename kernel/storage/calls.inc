; kernel/storage/calls.inc: the macros of the calls between the kernel's segment and the storage segment.
;
; Job: one place for the four macros both sides use (docs/STORAGE.md, "Calls"), included by kernel/kernel.asm before
; any code, since a NASM macro must be defined before its first use:
;   STORAGE name        the kernel calls the storage segment's routine name: a far call to its entry, se_name
;   STORAGE_ENTRY name  an entry of the segment's table (kernel/storage/storage.inc): "call name", then RETF
;   KCALL name          the storage segment calls the kernel's routine name: a far call to its gate, kgate_name
;   KGATE name          a gate (kernel/storage/gate.inc): "call name", then RETF
; A far call pushes CS and IP and RETF takes both back, so a routine reached this way returns to the other segment;
; the routine itself ends with an ordinary RET to its entry or gate. Nothing else changes: the registers, the flags,
; DS, ES and SS are the caller's (docs/CONVENTIONS.md's convention), and the stack is the caller's.

        section .text

%macro STORAGE 1
        call SEL_STORAGE:se_%1
%endmacro

%macro STORAGE_ENTRY 1
se_%1:  call %1
        retf
%endmacro

%macro KCALL 1
        call SEL_KCODE:kgate_%1
%endmacro

%macro KGATE 1
kgate_%1:
        call %1
        retf
%endmacro
