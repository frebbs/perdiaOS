#!/usr/bin/env python3
"""tests/man_test.py: every program and every file a person edits has a manual page, and every page keeps the format.

Job: the rule of CLAUDE.md, "Everything installed has a manual page" (PLAN.md, "Manual pages"), checked on the
host. A host test: it reads the repository, not an image.
  - Every program of the system image's /bin has a page in disk/usr/share/man/man1/NAME.1, and every program of the
    applications disk (PERDIA_APPS_PROGRAMS: /apps/bin) has one in disk-apps/share/man/man1/NAME.1 (/apps/share/man;
    docs/DISK.md). The programs are user/bin/*.asm and *.c less the ones only the tests use (PERDIA_TEST_PROGRAMS in
    CMakeLists.txt, which are on the test images and not on the floppy a person gets; PERDIA_PROF_PROGRAMS, the measuring
    tools of the measuring floppy, are left out too).
  - Every command of the shell (a COMMAND of user/sh) is a line of disk/usr/share/man/builtins, which man answers
    with "see sh(1)", and every line is a command of the shell.
  - Every file of disk/etc that a person edits has a page in man5: wm.conf, rc, sound.conf, net.conf, motd, colours
    TZ, passwd and desktop (when the disk has them) a page of their own name; the files of /etc/themes are theme(5); the manifests
    of /usr/share/apps are app(5). The data of the tests (disk-tests/etc/net-tests, wm-tests, disk/etc/a-long-file-name.txt) are
    not files a person edits.
  - A page is a plain text file of at most 44 lines of at most 78 characters, in ASCII (code page 437 text a person
    can type), with its headings in capitals at the left edge and the text indented; it starts with NAME, whose one
    line is "name - what it does" with the page's own name; a page of section 1 has NAME and SYNOPSIS, one of
    section 5 or 7 has NAME and DESCRIPTION.
Usage: man_test.py [REPOSITORY]
"""
import re
import sys
from pathlib import Path

MAX_LINES = 44
MAX_COLUMNS = 78
# The files of /etc that a person edits, and the page that explains each (TZ is not on the disk as shipped).
ETC_FILES = ["wm.conf", "rc", "sound.conf", "net.conf", "motd", "colours", "TZ", "passwd", "desktop"]
REQUIRED = {"1": ["NAME", "SYNOPSIS"], "5": ["NAME", "DESCRIPTION"], "7": ["NAME", "DESCRIPTION"]}
NAME_LINE = re.compile(r"^    (\S+) - \S.*$")


def system_programs(root):
    """The programs of the floppy's /bin: every source of user/bin, less the programs of the test images."""
    cmake = (root / "CMakeLists.txt").read_text()
    found = re.search(r"set\(PERDIA_TEST_PROGRAMS([^)]*)\)", cmake)
    if not found:
        raise SystemExit("man_test: CMakeLists.txt has no set(PERDIA_TEST_PROGRAMS ...)")
    test_programs = set(found.group(1).split())
    prof = re.search(r"set\(PERDIA_PROF_PROGRAMS([^)]*)\)", cmake)
    if prof:
        test_programs |= set(prof.group(1).split())
    names = {path.stem for path in (root / "user" / "bin").iterdir() if path.suffix in (".asm", ".c")}
    return sorted(names - test_programs - apps_programs(root))


def apps_programs(root):
    """The programs of the applications disk: PERDIA_APPS_PROGRAMS of CMakeLists.txt."""
    found = re.search(r"set\(PERDIA_APPS_PROGRAMS([^)]*)\)", (root / "CMakeLists.txt").read_text())
    if not found:
        raise SystemExit("man_test: CMakeLists.txt has no set(PERDIA_APPS_PROGRAMS ...)")
    return set(found.group(1).split())


def wanted_pages(root, programs):
    """The pages the rule asks for: (section, name, why)."""
    pages = [("1", name, "program /bin/" + name) for name in programs]
    for name in ETC_FILES:
        if (root / "disk" / "etc" / name).exists():
            pages.append(("5", name, "file /etc/" + name))
    themes = root / "disk" / "etc" / "themes"
    if themes.is_dir() and any(themes.iterdir()):
        pages.append(("5", "theme", "the files of /etc/themes"))
    apps = root / "disk" / "usr" / "share" / "apps"
    if (apps.is_dir() and any(apps.glob("*.app"))) or any((root / "disk-apps" / "share" / "apps").glob("*.app")):
        pages.append(("5", "app", "the manifests of /usr/share/apps"))
    return pages


def check_page(path, section, name):
    """The format's mistakes of one page, as text."""
    problems = []
    raw = path.read_bytes()
    try:
        text = raw.decode("ascii")
    except UnicodeDecodeError:
        return [f"{path.name}: not plain ASCII"]
    if "\r" in text or "\t" in text:
        problems.append(f"{path.name}: has a carriage return or a tab")
    lines = text.split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    if len(lines) > MAX_LINES:
        problems.append(f"{path.name}: {len(lines)} lines (at most {MAX_LINES})")
    headings = []
    for number, line in enumerate(lines, 1):
        if len(line) > MAX_COLUMNS:
            problems.append(f"{path.name}:{number}: {len(line)} columns (at most {MAX_COLUMNS})")
        if line and not line[0].isspace():
            if not re.fullmatch(r"[A-Z][A-Z -]*", line):
                problems.append(f"{path.name}:{number}: a heading is capitals at the left edge: {line!r}")
            headings.append((number, line))
        elif line.rstrip() != line:
            problems.append(f"{path.name}:{number}: blanks at the end of the line")
    names = [heading for _, heading in headings]
    for needed in REQUIRED[section]:
        if needed not in names:
            problems.append(f"{path.name}: has no {needed} section")
    if headings and headings[0][1] != "NAME":
        problems.append(f"{path.name}: does not start with NAME")
    elif headings:
        line = lines[headings[0][0]] if headings[0][0] < len(lines) else ""
        found = NAME_LINE.match(line)
        if not found:
            problems.append(f"{path.name}: the NAME line is not 'name - what it does': {line!r}")
        elif found.group(1) != name:
            problems.append(f"{path.name}: the NAME line names {found.group(1)}, not {name}")
    return problems


def main():
    root = Path(sys.argv[1] if len(sys.argv) > 1 else Path(__file__).resolve().parent.parent)
    man = root / "disk" / "usr" / "share" / "man"
    programs = system_programs(root)
    errors = []
    builtins = set((man / "builtins").read_text().split()) if (man / "builtins").exists() else set()
    commands = set()
    for source in (root / "user" / "sh").glob("*.inc"):
        commands |= set(re.findall(r'^\s+COMMAND "([a-z0-9]+)"', source.read_text(), re.M))
    for name in sorted(commands - builtins):
        errors.append(f"the shell's command {name} is not in disk/usr/share/man/builtins")
    for name in sorted(builtins - commands):
        errors.append(f"disk/usr/share/man/builtins: {name} is not a command of the shell")
    for section, name, why in wanted_pages(root, programs):
        page = man / f"man{section}" / f"{name}.{section}"
        if not page.exists():
            errors.append(f"no page {name}({section}) for the {why}: write disk/usr/share/man/man{section}/{name}.{section}")
    apps_man = root / "disk-apps" / "share" / "man"
    for name in sorted(apps_programs(root)):
        if not (apps_man / "man1" / f"{name}.1").exists():
            errors.append(f"no page {name}(1) for the program /apps/bin/{name}: write disk-apps/share/man/man1/{name}.1")
        if (man / "man1" / f"{name}.1").exists():
            errors.append(f"{name}(1) is on both disks: the page goes with the program, on the applications disk")
    for section in sorted(REQUIRED):
        for top in (man, apps_man):
            folder = top / f"man{section}"
            for page in sorted(folder.glob(f"*.{section}")) if folder.is_dir() else []:
                errors.extend(check_page(page, section, page.name[: -len(section) - 1]))
            for stray in sorted(folder.iterdir()) if folder.is_dir() else []:
                if not stray.name.endswith("." + section):
                    errors.append(f"{stray.relative_to(root)}: a page of section {section} is named NAME.{section}")
    if errors:
        print("\n".join(errors))
        print(f"man_test: {len(errors)} problems")
        return 1
    count = sum(1 for _ in man.glob("man*/*")) + sum(1 for _ in apps_man.glob("man*/*"))
    print(f"man_test: {count} pages, {len(programs)} system programs, {len(apps_programs(root))} applications")
    return 0


if __name__ == "__main__":
    sys.exit(main())
