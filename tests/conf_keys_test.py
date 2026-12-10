#!/usr/bin/env python3
"""tests/conf_keys_test.py: the key and modifier names of lib/conf_keys.inc stand for the codes the keyboard driver
reports.

Job: lib/ may not use the kernel's constants, so lib/conf_keys.inc writes each key's code as a number; this test
reads both files and checks every name in its key table against kernel/drivers/kbd.inc: a name for a character (a
letter, a digit, MINUS, SPACE, RETURN...) must be the key whose character in the driver's kbd_plain table is that
character, and a name for a key without one (F1, LEFT, PAGE_UP...) must have the driver's KBD_KEY_* value; a mouse
button's name (mouse:272 ...) must have a code no key has, in the buttons' order. The
CONF_MOD_* bits must be the driver's KBD_MOD_* bits. A name the test does not know how to check fails it, so a new
name comes with its check.
"""

import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
KBD_TABLE_SIZE = 0x59
MOUSE_FIRST = 0xF0                          # lib/conf_keys.inc, CONF_MOUSE_LEFT: the mouse's buttons, codes no key has
SYMBOLS = {"ASCII_ESC": 0x1B}               # the names kbd_plain uses for characters
CHARACTER_NAMES = {"MINUS": "-", "EQUAL": "=", "BRACKETLEFT": "[", "BRACKETRIGHT": "]", "SEMICOLON": ";",
                   "APOSTROPHE": "'", "GRAVE": "`", "BACKSLASH": "\\", "COMMA": ",", "PERIOD": ".", "SLASH": "/",
                   "SPACE": " ", "TAB": "\t", "BACKSPACE": "\b", "RETURN": "\r", "ENTER": "\r", "ESCAPE": "\x1b",
                   "ESC": "\x1b"}
CONSTANT_NAMES = {"F1": "KBD_KEY_F1", "F10": "KBD_KEY_F10", "F11": "KBD_KEY_F11", "F12": "KBD_KEY_F12",
                  "LEFT": "KBD_KEY_LEFT", "RIGHT": "KBD_KEY_RIGHT", "UP": "KBD_KEY_UP", "DOWN": "KBD_KEY_DOWN",
                  "HOME": "KBD_KEY_HOME", "END": "KBD_KEY_END", "PAGE_UP": "KBD_KEY_PGUP", "PRIOR": "KBD_KEY_PGUP",
                  "PGUP": "KBD_KEY_PGUP", "PAGE_DOWN": "KBD_KEY_PGDN", "NEXT": "KBD_KEY_PGDN",
                  "PGDN": "KBD_KEY_PGDN", "INSERT": "KBD_KEY_INSERT", "DELETE": "KBD_KEY_DELETE"}
FIRST_FUNCTION_KEYS = 9                     # F1-F9 follow KBD_KEY_F1 one by one (the driver: "F1-F10 are 3Bh-44h")


def db_items(line):
    """The bytes of one "db" line: strings give their characters, numbers and symbols one byte each."""
    items, token, i = [], "", line.index("db") + 2
    while i < len(line):
        char = line[i]
        if char in "\"'":
            end = line.index(char, i + 1)
            items.extend(ord(c) for c in line[i + 1:end])
            i = end + 1
            continue
        if char == ";":
            break
        if char == ",":
            items.extend(value(token))
            token = ""
        else:
            token += char
        i += 1
    items.extend(value(token))
    return items


def value(token):
    token = token.strip()
    if not token:
        return []
    if token in SYMBOLS:
        return [SYMBOLS[token]]
    return [int(token, 0)]


def main():
    problems = []
    kbd = (ROOT / "kernel/drivers/kbd.inc").read_text()
    conf = (ROOT / "lib/conf_keys.inc").read_text()
    constants = {name: int(number, 0) for name, number in re.findall(r"^(KBD_\w+)\s+equ\s+(0x[0-9A-Fa-f]+|\d+)", kbd, re.M)}
    rows = kbd[kbd.index("kbd_plain:"):kbd.index("kbd_shifted:")].splitlines()[1:]
    plain = [byte for row in rows if row.strip().startswith("db") for byte in db_items(row)]
    if len(plain) != KBD_TABLE_SIZE:
        sys.exit(f"kbd_plain has {len(plain)} entries, not {KBD_TABLE_SIZE}: this test reads it wrong")
    table = conf[conf.index("conf_key_names:"):]
    table = table[:table.index("CONF_TABLE_END")]
    names = re.findall(r'CONF_NAME\s+(0x[0-9A-Fa-f]+),\s*"([^"]+)"', table)
    for code, name in names:
        code = int(code, 0)
        if len(name) == 1 or name in CHARACTER_NAMES:
            char = CHARACTER_NAMES.get(name, name.lower())
            if plain[code] != ord(char):
                problems.append(f"{name} is {code:02X}h, whose character in kbd_plain is {plain[code]:02X}h")
        elif name in CONSTANT_NAMES:
            if constants[CONSTANT_NAMES[name]] != code:
                problems.append(f"{name} is {code:02X}h, not {CONSTANT_NAMES[name]}")
        elif re.fullmatch(r"F[1-9]", name):
            if constants["KBD_KEY_F1"] + int(name[1:]) - 1 != code:
                problems.append(f"{name} is {code:02X}h, not KBD_KEY_F1 + {int(name[1:]) - 1}")
        elif re.fullmatch(r"mouse:27[2-4]", name):
            if code != MOUSE_FIRST + int(name[6:]) - 272 or code < KBD_TABLE_SIZE:
                problems.append(f"{name} is {code:02X}h, not {MOUSE_FIRST:02X}h + its button's number")
        else:
            problems.append(f"{name}: this test does not know how to check it")
    seen = [name.upper() for _, name in names]
    problems += [f"{name} is in the table twice" for name in set(seen) if seen.count(name) > 1]
    for bit in ("SHIFT", "CTRL", "ALT"):
        found = re.search(rf"^CONF_MOD_{bit}\s+equ\s+(0x[0-9A-Fa-f]+)", conf, re.M)
        if not found or int(found.group(1), 0) != constants[f"KBD_MOD_{bit}"]:
            problems.append(f"CONF_MOD_{bit} is not KBD_MOD_{bit}")
    print(f"{len(names)} key names checked")
    for problem in problems:
        print(problem)
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
