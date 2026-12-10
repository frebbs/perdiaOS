#!/usr/bin/env python3
"""tests/check_user_copy.py: every copy_from_user in the kernel is followed by a test of its failure, or says why not.

Job: keep REVIEW.md's F-01 from coming back. copy_from_user (kernel/syscall/syscall.inc) fills its destination with
zeros when the program's pointer is bad, and sets CF; a handler that goes on with the zeros may change something
lasting (a file, a disk, the clock, a terminal's foreground) before the call returns -EFAULT. So each
"call copy_from_user" in kernel/ must be followed, within 3 lines of code, by a jc or jnc, or by a look at
syscall_faulted; or carry the mark "; (a fault reads zeros)" on its own line or the next, for a place where the zeros
do no harm. The test names each call that does neither.
"""

import pathlib
import re
import sys

WINDOW = 3
MARK = "(a fault reads zeros)"
CALL = re.compile(r"^\s*(?:\.?\w+:\s*)?call\s+copy_from_user\b", re.IGNORECASE)
TEST = re.compile(r"^\s*(?:\.?\w+:\s*)?(?:jc|jnc)\b|\bsyscall_faulted\b", re.IGNORECASE)


def code_of(line):
    """The instruction part of a line: what comes before its comment."""
    return line.split(";", 1)[0]


def unchecked(path):
    """The line numbers (from 1) of the unchecked calls in one file."""
    lines = path.read_text().splitlines()
    found = []
    for i, line in enumerate(lines):
        if not CALL.match(code_of(line)):
            continue
        if MARK in line or (i + 1 < len(lines) and MARK in lines[i + 1]):
            continue
        following = [code_of(text) for text in lines[i + 1:] if code_of(text).strip()][:WINDOW]
        if not any(TEST.search(text) for text in following):
            found.append(i + 1)
    return found


def main():
    root = pathlib.Path(sys.argv[1])
    bad = []
    for path in sorted((root / "kernel").rglob("*")):
        if path.suffix in (".asm", ".inc"):
            for number in unchecked(path):
                bad.append(f"{path.relative_to(root)}:{number}: copy_from_user's failure (CF) is not tested "
                           f"within {WINDOW} lines, and the call is not marked \"; {MARK}\"")
    for line in bad:
        print(line)
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
