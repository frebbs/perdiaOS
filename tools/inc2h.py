#!/usr/bin/env python3
"""tools/inc2h.py: turn the constants of a NASM include file into a C header.

Job: the system calls' numbers and constants (kernel/syscall/calls.inc) and the error numbers
(kernel/syscall/errno.inc) are written once, for NASM, and shared by the kernel and the programs. C programs need
the same numbers, so the build makes a header of each (build/include/perdia_calls.h, perdia_errno.h) rather than a
second copy that could drift: every line "NAME equ VALUE ; comment" becomes "#define NAME VALUE /* comment */".
NASM's octal (0o100) becomes C's (0100); a decimal number too big for a 16-bit int gets C's L. For every number below
65536 whose name starts with SYS_ the header also has NAME_LO and NAME_HI, its two bytes, for a pragma's byte list
(user/include/sys.h, SYS_CALL16: a call numbered 256 or more is "mov ax, n" with both bytes).
A "struc NAME ... endstruc" block of "resb", "resw" and "resd" fields becomes a packed C structure, "typedef struct NAME
{ ... } NAME;" with the fields' names (a "resb N" is an array of N unsigned chars, a "resw" an unsigned short, a "resd"
an unsigned long), and a line that stops the compiler when its size is not the sum of the fields': the programs' structures are the
kernel's own. Each structure's size is NAME_size too, as NASM names it (a later field or constant may use it: win_post_t's
event is "resb win_event_t_size"), and NASM's "NAME.field", a field's offset, becomes C's offsetof(NAME, field).
Anything else on the line (sections, code) is left out.
"""

import argparse
import pathlib
import re
import sys

STRUC = re.compile(r"^struc\s+(\w+)")
FIELD = re.compile(r"^\s+\.(\w+)\s+res([bwd])\s+([^;]+?)\s*(?:;\s*(.*))?$")
C_TYPES = {"b": ("unsigned char", 1), "w": ("unsigned short", 2), "d": ("unsigned long", 4)}
EQU = re.compile(r"^([A-Za-z_]\w*)\s+equ\s+([^;]+?)\s*(?:;\s*(.*))?$")


def c_value(value):
    if re.fullmatch(r"0o[0-7]+", value):
        return "0" + value[2:]
    if re.fullmatch(r"\d+", value) and int(value) > 32767:
        return value + "L"
    if re.fullmatch(r"0x[0-9A-Fa-f]+|\d+", value):
        return value
    value = re.sub(r"\b([A-Za-z_]\w*)\.(\w+)", r"offsetof(\1, \2)", value)     # a field's offset (stddef.h)
    return f"({value})"                 # another constant's name, or an expression of them


def number(expression, constants):
    """The value of an expression of numbers and the constants seen so far, or None."""
    text = re.sub(r"[A-Za-z_]\w*", lambda m: str(constants.get(m.group(0), "None")), expression)
    text = re.sub(r"0o([0-7]+)", r"0o\1", text)
    try:
        return int(eval(text, {"__builtins__": {}}, {}))       # numbers and + - * only: from the kernel's own file
    except (SyntaxError, TypeError, NameError, ValueError):
        return None


def structure(name, fields, constants):
    """The lines of one C structure, and its size when every field's count is known."""
    lines = [f"typedef struct {name} {{"]
    total = 0
    for field, kind, count, comment in fields:
        c_type = C_TYPES[kind][0]
        value = number(count, constants)
        suffix = "" if count == "1" else f"[{c_value(count)}]"
        tail = f" /* {comment.replace('*/', '* /')} */" if comment else ""
        lines.append(f"    {c_type} {field}{suffix};{tail}")
        total = None if total is None or value is None else total + value * C_TYPES[kind][1]
    lines.append(f"}} {name};")
    if total is not None:
        lines.append(f"typedef char {name}_is_{total}_bytes[sizeof({name}) == {total} ? 1 : -1];")
        lines.append(f"#define {name}_size {total}")
    return ["#pragma pack(push, 1)"] + lines + ["#pragma pack(pop)", ""], total


def header(source, guard, rel):
    lines = [f"/* {guard.lower()}.h: made by tools/inc2h.py from {rel}; edit that file, not this one. */",
             f"#ifndef {guard}_H", f"#define {guard}_H", ""]
    constants = {}
    open_struc = None
    for line in source.splitlines():
        if open_struc:
            f = FIELD.match(line)
            if f:
                open_struc[1].append(f.groups())
            elif line.startswith("endstruc"):
                struc_lines, total = structure(open_struc[0], open_struc[1], constants)
                lines.extend(struc_lines)
                if total is not None:
                    constants[open_struc[0] + "_size"] = total
                open_struc = None
            continue
        s = STRUC.match(line)
        if s:
            open_struc = (s.group(1), [])
            continue
        m = EQU.match(line)
        if m:
            comment = f" /* {m.group(3).replace('*/', '* /')} */" if m.group(3) else ""
            lines.append(f"#define {m.group(1)} {c_value(m.group(2).strip())}{comment}")
            value = number(m.group(2).strip(), constants)
            if value is not None:
                constants[m.group(1)] = value
                if m.group(1).startswith("SYS_") and 0 <= value < 65536:
                    lines.append(f"#define {m.group(1)}_LO {value & 255}")
                    lines.append(f"#define {m.group(1)}_HI {value >> 8}")
    return "\n".join(lines + ["", "#endif", ""])


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("source")
    parser.add_argument("--guard", required=True, help="the header's name in capitals (PERDIA_CALLS)")
    parser.add_argument("--rel", required=True, help="the source's path in the repository, for the header's comment")
    parser.add_argument("--out", required=True)
    args = parser.parse_args()
    pathlib.Path(args.out).write_text(header(pathlib.Path(args.source).read_text(), args.guard, args.rel))
    return 0


if __name__ == "__main__":
    sys.exit(main())
