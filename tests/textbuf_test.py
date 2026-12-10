#!/usr/bin/env python3
"""tests/textbuf_test.py: libtext (user/libtext/) checked on the host: the gap buffer, its lines, undo and redo.

Job: the test repo.textbuf. libtext is plain C with no system call in text.c and undo.c, so the host's C compiler
builds them with tests/c/textbuf_host.c, which drives random edits against a plain array and checks every state, undo
back through the history and redo forward (that file's header says how). The header user/include/textbuf.h is copied
alone into a temporary folder, so the host's own <string.h> and <stdio.h> are used, not perdiaOS's. A host test: it
needs a C compiler (cc), not QEMU.
Usage: textbuf_test.py REPOSITORY
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def main():
    root = Path(sys.argv[1] if len(sys.argv) > 1 else ".").resolve()
    compiler = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if not compiler:
        print("textbuf_test: no host C compiler (cc)")
        return 1
    with tempfile.TemporaryDirectory() as tmp:
        shutil.copy(root / "user/include/textbuf.h", tmp)
        program = Path(tmp) / "textbuf_host"
        sources = [root / "tests/c/textbuf_host.c", root / "user/libtext/text.c", root / "user/libtext/undo.c"]
        build = subprocess.run([compiler, "-std=c99", "-O1", "-Wall", "-Wextra", "-Werror", "-fsanitize=address,undefined",
                                "-I", tmp, "-I", str(root / "user/libtext"), "-o", str(program)]
                               + [str(source) for source in sources], capture_output=True, text=True)
        if build.returncode != 0:
            print(build.stdout + build.stderr)
            return 1
        run = subprocess.run([str(program)], capture_output=True, text=True, timeout=120)
        print(run.stdout + run.stderr)
        return run.returncode


if __name__ == "__main__":
    sys.exit(main())
