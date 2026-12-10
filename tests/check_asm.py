#!/usr/bin/env python3
"""tests/check_asm.py: the assembly follows docs/CONVENTIONS.md where a script can tell.

Job: fail, naming file and line, when
  - a routine (a label alone on its line, in a .text section) has no documentation block right above it: a comment
    naming the routine ("; name: what it does"), and "in:" and "out:" lines (a routine that never returns says
    "Does not return" instead of "out:");
  - a file does not start with a comment block naming the file;
  - a kernel file lacks a "section" line (every file says where its code and data go);
  - a C file (.c, .h) in user/ or tests/ does not start with a comment naming the file: "/* <path>: <its job>"
    (docs/CONVENTIONS.md, "C"); the headers made by the build (build/include) are not in the tree;
  - a call crosses between the kernel's segment and the storage segment the wrong way (docs/STORAGE.md, "Calls"):
    the kernel's code names a label of the section .storage (it must call through "STORAGE name", the entry table),
    or the storage segment's code makes a near CALL or jump to a routine of the kernel's .text (it must use
    "KCALL name", a gate), or reads one of its own tables without a CS: prefix (DS is the kernel's data there).
An object file's sections (user/crt: "section _TEXT class=CODE ...") count as a .text section when named _TEXT.
Local labels (starting with a dot) and labels in data sections are not routines and are not checked.
"""

import pathlib
import re
import sys

LABEL = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*):\s*(;.*)?$")
SECTION = re.compile(r"^\s*section\s+(\.?\w+)")
CODE_SECTIONS = (".text", "_TEXT", ".storage")   # NASM's flat binaries, Open Watcom's code segment in an OMF object,
                                                # and the kernel's storage segment
STORAGE_DIR = "kernel/storage"
STORAGE_KERNEL_SIDE = ("kernel/storage/gate.inc", "kernel/storage/calls.inc")   # assembled into the kernel's segment
STORAGE_BOUNDS = {"storage_start", "storage_end"}   # the segment's first and last byte: the kernel measures it by them
ANY_LABEL = re.compile(r"^([A-Za-z_][A-Za-z0-9_]*):")
BRANCH = re.compile(r"^\s*(?:\.\w+:\s*)?(?:call|jmp|j[a-z]{1,3}|loop[a-z]*)\s+(?:near\s+|short\s+)?([A-Za-z_]\w*)\s*$")
WORD = re.compile(r"(?<![\w.])([A-Za-z_]\w*)")


def check(path, root):
    problems = []
    lines = path.read_text().splitlines()
    rel = path.relative_to(root)
    if not lines or not lines[0].startswith(f"; {rel}:"):
        problems.append(f"{rel}:1: the file must start with '; {rel}: <its job>'")
    section = ".text"
    for number, line in enumerate(lines, 1):
        found = SECTION.match(line)
        if found:
            section = found.group(1)
            continue
        label = LABEL.match(line)
        if not label or section not in CODE_SECTIONS:
            continue
        name = label.group(1)
        if name in STORAGE_BOUNDS or (section == ".storage" and is_data(lines, number)):
            continue
        block = []
        i = number - 2
        while i >= 0 and lines[i].startswith(";"):
            block.insert(0, lines[i])
            i -= 1
        text = "\n".join(block)
        if not block or not block[0].startswith(f"; {name}:"):
            problems.append(f"{rel}:{number}: routine {name} needs a comment block starting '; {name}: '")
            continue
        if "in:" not in text:
            problems.append(f"{rel}:{number}: routine {name}: its comment block needs an 'in:' line")
        if "out:" not in text and "Does not return" not in text:
            problems.append(f"{rel}:{number}: routine {name}: its comment block needs an 'out:' line")
    if not any(SECTION.match(l) for l in lines):
        problems.append(f"{rel}: no 'section' line")
    return problems


def is_data(lines, number):
    """Is the label on line NUMBER (from 1) a table, not a routine: the next line with code on it is a data directive,
    another label or a section line (or there is none)? (The storage segment holds its constant tables beside its
    code.)"""
    for line in lines[number:]:
        code = code_of(line).strip()
        if code:
            return bool(re.match(r"(d[bwd]|times|res[bwd])\b", code) or ANY_LABEL.match(code) or SECTION.match(code))
    return True


def code_of(line):
    """A line without its comment (a ';' outside quotes ends the code)."""
    quote = None
    for i, c in enumerate(line):
        if quote:
            if c == quote:
                quote = None
        elif c in "'\"`":
            quote = c
        elif c == ";":
            return line[:i]
    return line


def labels_by_section(paths):
    """{section: set of top-level labels} over the files."""
    found = {}
    for path in paths:
        section = ".text"
        for line in path.read_text().splitlines():
            m = SECTION.match(line)
            if m:
                section = m.group(1)
                continue
            m = ANY_LABEL.match(line)
            if m:
                found.setdefault(section, set()).add(m.group(1))
    return found


def check_storage(root):
    """The two segments' calls (docs/STORAGE.md, "Calls"): see this file's header."""
    kernel_files = sorted((root / "kernel").rglob("*.inc")) + sorted((root / "kernel").rglob("*.asm"))
    labels = labels_by_section(kernel_files + sorted((root / "lib").rglob("*.inc")))
    storage, text = labels.get(".storage", set()), labels.get(".text", set()) - labels.get(".storage", set())
    problems = []
    for path in kernel_files:
        rel = str(path.relative_to(root))
        inside = rel.startswith(STORAGE_DIR + "/") and rel not in STORAGE_KERNEL_SIDE
        section = ".text"
        for number, line in enumerate(path.read_text().splitlines(), 1):
            m = SECTION.match(line)
            if m:
                section = m.group(1)
                continue
            code = code_of(line)
            if not inside:
                code = re.sub(r"\bSTORAGE\s+\w+", "", code)     # the macro that calls an entry
                for word in WORD.findall(code):
                    if word in storage and word not in STORAGE_BOUNDS and not ANY_LABEL.match(line.strip() + " "):
                        problems.append(f"{rel}:{number}: {word} is in the storage segment: reach it with "
                                        f"'STORAGE {word}' (its entry), never by name from the kernel's segment")
                continue
            if section != ".storage":
                continue
            branch = BRANCH.match(code)
            if branch and branch.group(1) in text:
                problems.append(f"{rel}:{number}: a near jump or call to the kernel's {branch.group(1)}: use "
                                f"'KCALL {branch.group(1)}' (a gate, kernel/storage/gate.inc)")
            for operand in re.findall(r"\[([^\]]*)\]", code):
                if operand.replace(" ", "").startswith("cs:"):
                    continue
                for word in WORD.findall(operand):
                    if word in storage:
                        problems.append(f"{rel}:{number}: {word} is the storage segment's: read it with a CS: "
                                        "prefix (DS is the kernel's data)")
    return problems


def check_c(path, root):
    """A C file opens with its job: "/* <path>: <its job>"."""
    rel = path.relative_to(root)
    lines = path.read_text().splitlines()
    if not lines or not lines[0].startswith(f"/* {rel}:"):
        return [f"{rel}:1: a C file must start with '/* {rel}: <its job>'"]
    return []


def main():
    root = pathlib.Path(sys.argv[1])
    problems = []
    for folder in ("kernel", "lib", "user"):
        for path in sorted((root / folder).rglob("*.inc")) + sorted((root / folder).rglob("*.asm")):
            problems += check(path, root)
    for folder in ("user", "tests"):
        for path in sorted((root / folder).rglob("*.c")) + sorted((root / folder).rglob("*.h")):
            problems += check_c(path, root)
    problems += check_storage(root)
    for line in problems:
        print(line)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
