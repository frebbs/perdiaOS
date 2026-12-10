# Configuration files: Hyprland's syntax, read by lib/conf.inc

Decided 2026-12-07: the window manager (PLAN.md, "The graphical system") is configured by a text file in the syntax of
Hyprland's `hyprland.conf`, `/etc/wm.conf`, so that what is known from Hyprland carries over. The reader is a
library, `lib/conf.inc` (with `lib/conf_keys.inc`, `lib/conf_values.inc`, `lib/conf_vars.inc`,
`lib/conf_bind.inc`): it touches no hardware and no kernel state, so the kernel's window manager (until processes
existed) and a program (since 0.35.0, the window server /bin/wm) can both include it. `/bin/wmconf` reads a file with
it and prints what it read; the window server reads `/etc/wm.conf` (or the file `wm FILE` names) with it when it
starts, and another file when `wm FILE` names one while it runs. `lib/conf_wm.inc` holds what both know of the window manager: its settings and dispatchers.

## The syntax
```
# a comment, to the end of the line; "##" is a "#" that does not start one
$mod = ALT                          # a variable; "$mod" in a later value is replaced by "ALT"
general {                           # a section: the settings inside are named "general:..."
    gaps_in = 4                     # the setting "general:gaps_in", value "4"
    col.active_border = rgb(22d3ee)
}
decoration:rounding = 3             # a full name outside any section: the same as inside "decoration { }"
animations { enabled = true }       # a section on one line
input { touchpad { natural_scroll = 1 } }    # sections inside sections: "input:touchpad:natural_scroll"
bind = $mod SHIFT, left, swapwindow, l       # a key binding: MODS, KEY, dispatcher, argument
```
- Lines end with LF (a CR before it is ignored); a tab counts as a space; the spaces round names and values are
  removed. `{` and `}` are always section marks, never part of a value.
- A **variable** is `$` and a name of letters, digits and `_` (compared ignoring case). It may be set again, and its
  value may use variables set before it. A `$` not followed by a name stays as it is.
- **Values** are read by the program that knows the setting (below): an **integer** in decimal (`4`, `-2`) or after
  `0x` (`0x1F`); a **boolean** `true`/`false`, `yes`/`no`, `on`/`off`, `1`/`0` in any case; a **colour**
  `rgb(rrggbb)`, `rgba(rrggbbaa)` or `0xAARRGGBB` (Hyprland's forms), given back as 24-bit RGB: the alpha is read
  and dropped, as the 16-colour screen draws nothing see-through; a **gradient**, Hyprland's several colours and an
  angle (`rgba(33ccffee) rgba(00ff99ee) 45deg`, its default border), read as its first colour (the screen draws a
  border in one colour; the other colours and the angle are only checked: a colour of the same forms, one angle,
  last); **text** as written.
- A **binding** `bind = MODS, KEY, dispatcher, argument` is split at its first three commas (so the argument may hold
  commas). MODS are modifier names apart by spaces, `_` or `+` (`ALT SHIFT`, `SUPER_SHIFT`, `CTRL+ALT`), or
  nothing; the argument may be left out, with its comma or without.

### Key and modifier names
Case does not matter. A key's name becomes the key code the keyboard driver reports (`kernel/drivers/kbd.inc`: the
key's scan code set 1 make code without E0h, so the grey arrows and the keypad's share codes); the first name is the
one `conf_lookup_name` gives back for printing.

| Names | Keys |
|---|---|
| `A`-`Z`, `0`-`9`, `F1`-`F12` | letters, the digits of the main keyboard, function keys |
| `RETURN`/`ENTER`, `SPACE`, `TAB`, `ESCAPE`/`ESC`, `BACKSPACE` | |
| `LEFT`, `RIGHT`, `UP`, `DOWN`, `HOME`, `END`, `PAGE_UP`/`PRIOR`/`PGUP`, `PAGE_DOWN`/`NEXT`/`PGDN`, `INSERT`, `DELETE` | grey keys (and the keypad's, as the driver reports them) |
| `MINUS`, `EQUAL`, `BRACKETLEFT`, `BRACKETRIGHT`, `SEMICOLON`, `APOSTROPHE`, `GRAVE`, `BACKSLASH`, `COMMA`, `PERIOD`, `SLASH` | punctuation (X11's key names, as Hyprland uses) |
| `mouse:272`, `mouse:273`, `mouse:274` | the mouse's left, right and middle buttons ("Mouse binds"; codes F0h-F2h, which no key has) |

Modifiers become the driver's `KBD_MOD_*` bits: `SHIFT` 1, `CTRL`/`CONTROL` 2, `ALT`/`MOD1` 4. Decided
2026-12-07: `SUPER` (and `WIN`, `LOGO`, `MOD4`) means Alt, as the PS/2's keyboard has no Windows key, so a file
written for Hyprland with `$mod = SUPER` works unchanged. The `repo.conf_keys` test checks every name against the
driver's tables and constants, since `lib/` may not use them.

## The interface
`conf_parse` reads a whole file's text and calls the caller's routine, the **callback**, for each thing it finds:

    conf_parse   in:  SI = the text (ends at its first zero byte), BX = the callback
                 out: AX = the errors reported; CF set when there was at least one

| AL on the call | DX | SI | DI |
|---|---|---|---|
| `CONF_SETTING` | the line's number | the full name, `"general:gaps_in"` | the value, variables put in |
| `CONF_BIND` | the line's number | a `conf_bind_t`: `.mods` (bits), `.key` (key code), `.dispatcher`, `.argument` (strings; the argument may be empty) | |
| `CONF_ERROR` | the line's number | the message | what it is about, or 0 |

A caller that holds the file itself (the window server reads a line at a time: docs/GUI.md, "Configuration") uses the
parts of `conf_parse`: `conf_begin` (BX = the callback), then `conf_feed` for each line (SI = its text, up to a line feed
or a zero; SI comes back at the next line), then `conf_end` (AX = the errors, CF set when there were some).
`conf_enter` (DI = a save area of `CONF_SAVE_SIZE` bytes) and `conf_leave` (SI = the same area) read a second file in
the place of a line of the first, as Hyprland's `source` does: the first file's line number and open sections are put
aside and come back, the variables and the count of errors go on.

For a setting or a binding the callback returns CF clear to accept it, or **CF set with SI = a message and DI = what
it is about** (or 0) to reject it; the reader then reports that as the line's error, the same way as its own errors.
It may change AX, BX, CX and DX. The strings it gets last only until it returns. A wrong line never stops the
reading: the next line is read as if it had not been there (a wrong section name still opens the section, so that
its `}` closes it).

**A key table** does the usual work of a callback for settings: a list of `conf_key_t` records (the full name, a type,
a text buffer's size, where to store the value), ended by a name of 0. `conf_table_set` (BX = the table, SI = the
name, DI = the value) finds the setting, converts the value and stores it, or returns CF set with a message, so a
callback for settings can be three instructions:

    CONF_INT     a word      CONF_BOOL   a byte, 0 or 1
    CONF_COLOUR  a dword, 00RRGGBBh      CONF_TEXT   the text and its zero, in a buffer of .size bytes

The conversions are routines of their own: `conf_int` (AX), `conf_bool` (AL), `conf_colour` (DX:AX = 00RRGGBBh),
each CF set when the text is not one. `conf_lookup` and `conf_lookup_name` read name tables (`conf_key_names`,
`conf_mod_names`, or a caller's own, such as `/bin/wmconf`'s list of dispatchers).

### Limits and errors
One file is read at a time, or one in another's place with `conf_enter` (the reader's state is in its .bss). A line keeps 159 characters, a full name 63, a value
127; sections nest 4 deep; there are 16 variables of 15-character names and 63-character values. Past a limit the
line gets an error. The messages:

| Message | When |
|---|---|
| `line too long` | over 159 characters, comment included |
| `expected 'name = value', 'name {' or '}'` | a statement with no `=` |
| `nothing before '='` | |
| `'}' with no section open`, `section not closed with '}'` | the second at the file's last line |
| `bad section name`, `sections nested too deep`, `name too long` | |
| `no such variable`, `bad variable name`, `too many variables`, `value too long` | |
| `bind needs MODS, KEY, dispatcher[, argument]`, `bind has no key`, `bind has no dispatcher`, `unknown key`, `unknown modifier` | |
| `no such setting`, `not an integer`, `not a boolean ...`, `not a colour ...`, `text too long` | from `conf_table_set` |

## /bin/wmconf
`wmconf [file]` reads a file (`/etc/wm.conf` by default) and prints each setting and binding in one plain form, in
the file's order, then each error with the file's name and line, then a count; its exit status is 0, 1 when the file
has errors, 2 when it cannot be read:

    general:gaps_in = 4
    general:col.active_border = rgb(22d3ee)
    bind ALT+SHIFT+LEFT -> swapwindow l
    /etc/wm-tests/errors.conf:15: unknown key: NOPE
    /etc/wm.conf: 8 settings, 29 binds, 0 errors

**Warnings** are not errors: a number outside what the window manager draws (held to it: `general:gaps_in = 40` draws 32),
`general:layout` other than `dwindle`, `decoration:dim_inactive = true` and the `input:` settings for the keyboard are read and
then dropped or changed, and `wmconf` says so after the setting with the line's number:
`/etc/wm-tests/warnings.conf:3: warning: out of range, held to the nearest the window manager draws: general:gaps_in`;
after the count of errors a line `/etc/wm-tests/warnings.conf: 6 warnings` when there are some (the status is not
changed). (A colour that becomes the nearest of the 16 is not said: TD-093.) `wmconf -e [file]` prints only the errors,
the warnings and the counts: the window the `showconfig` dispatcher opens (docs/GUI.md) runs it.

Its settings and dispatchers are the window manager's own, from `lib/conf_wm.inc`, which the window server
includes too (`user/wm/config.inc`; docs/GUI.md, "Configuration"), so the two read the same words. The
key table holds `general:gaps_in`, `gaps_out`, `border_size`, `col.active_border`, `col.inactive_border`,
`layout`; `decoration:rounding`, `dim_inactive`; `animations:enabled`; `misc:background_color`;
`input:kb_layout`, `repeat_rate`, `repeat_delay`, `touchpad:natural_scroll` (the window manager uses the first
nine but `layout` and `dim_inactive`); and, perdiaOS's own (step 15a; docs/GUI.md, "The wallpaper", "The bar",
"Themes"): `wallpaper:kind`, `color`, `top`, `bottom`; `bar:modules`; `palette:color0` to `palette:color15`;
`source`; and step 20's `decoration:drop_shadow`, `decoration:shadow_offset`, `decoration:titlebar`. Both programs store a setting with `conf_wm_set`, which is `conf_table_set` with this table and a check
of the two settings that are a choice of words, of the two formats of the bar's date and clock (`bar:date_format`,
`bar:clock_format`: strftime's letters `%a %b %d %e %H %I %M %S %m %p %y %Y %%` (`%I` the hour on a 12-hour clock, `%p` AM or PM) and other characters as they are, at most 14
characters of output; `not a format ...` and the default instead) and of the keywords of Hyprland's that this window manager
has no use for (`binde`, `bindl`, `bindr`, `bindn`, `bindt`, `bindi`, `bindel`, `bindle`, `bindre`, `bindlr`, `monitor`, `env`, `exec`, `execr`,
`exec-shutdown`, `workspace`, `windowrulev2`, `layerrule`, `submap`, `device`: `keyword not supported by this window manager: monitor`),
and `exec-once = COMMAND` (an exec rule in brackets and a command, as `exec`'s argument: the window the server opens when it
starts, in place of its shell; up to 4; `terminal` is a shell's window; `too many exec-once commands`): `wallpaper:kind` (`not a wallpaper (solid, gradient, pattern)`)
and `bar:modules`, a list of names apart by spaces or commas (`cpu`, `memory`, `date`, `clock`, `network`, `volume`; `unknown module`, `too many modules`). The dispatchers are `exec`, `killactive`, `movefocus`, `swapwindow`,
`workspace`, `movetoworkspace`, `fullscreen`, `togglefloating`, `centerwindow`, `moveactive`, `resizeactive`, `cyclenext`, `exit`, `menu` (the desktop session's launcher menu: docs/GUI.md, "The desktop session"), and for the mouse's buttons `movewindow` and `resizewindow`; `conf_wm_bind_check` checks each binding's argument too: a
direction (`l`, `r`, `u`, `d`) for `movefocus` and `swapwindow`, a workspace (1-9) for `workspace` and
`movetoworkspace`, a command for `exec` (read by the window manager: `terminal`, or a program and its arguments,
after its rule), two numbers for `moveactive` and `resizeactive`, anything (not read) for the others. A dispatcher the window manager does not have is an error
(`unknown dispatcher`), as are `not a direction (l, r, u, d)` and `not a workspace (1-9)`. Values are printed back from where they were stored, so the output
shows what a program read. Modifiers are printed in the order CTRL, ALT, SHIFT.

## Themes and `source`
Decided 2026-12-07 (step 15a): a **theme** is a `palette` section, the screen's 16 colours by number (docs/GUI.md,
"Themes", says what each number is for):

    palette {
        color0 = rgb(05060a)        # the background
        color14 = rgb(22d3ee)       # the accent
    }

and `source = FILE` in a configuration reads a second file, which is how `/etc/wm.conf` chooses a theme from
`/etc/themes`. As in Hyprland a sourced file is read **in the line's place** (decided 2026-12-10, with the window
server reading a line at a time): the lines after the `source` win over it, and the lines before are won by it. A file
may source another, to 3 files deep (`files sourced too deep`); its sections and line numbers are its own, the variables
go on. A file that cannot be read is said so (`wm: /etc/themes/nope.conf: No such
file or directory`) and the rest still counts. `/bin/wmconf` prints a `source` line and does not follow it (so it shows one file's mistakes: a sourced file's are on the
console).

## Rules
Decided 2026-12-07: Hyprland's two ways of saying how a window opens (`lib/conf_wm_rules.inc` reads them,
`user/wm/rules.inc` keeps and obeys them; docs/WINDOWS.md, "Where it opens"; docs/GUI.md, "Floating windows"):

    bind = $mod, C, exec, [workspace 3] clock            # an exec rule: the command's window opens on workspace 3
    bind = $mod, S, exec, [workspace 4 silent] clock     # ... and the screen stays as it is
    bind = $mod, R, exec, [float; size 336 324; notitle] launch     # a floating window of that size, no title bar
    windowrule = workspace 3, class:clock                # every window of class "clock" opens on workspace 3
    windowrule = float, class:calc                       # every window of class "calc" floats,
    windowrule = size 256 320, class:calc                # in this size

| Item | Means |
|---|---|
| `workspace N` (1-9), `workspace N silent` | the window opens on workspace N, which is then shown; with `silent` the screen stays as it is |
| `float` | it floats over the tiles, in the middle of the screen |
| `size W H` | a floating window's size in pixels (held to what one may have: docs/GUI.md) |
| `center` | read for Hyprland's files: a floating window opens in the middle anyway |
| `notitle` | perdiaOS's own: a floating window with no title bar (the launcher) |

- An **exec rule** is a list of items in brackets before an `exec` bind's command, apart by `;`;
  `[workspace 2] terminal` opens a shell's window there. It is kept with the command, just before its text. The
  launcher's spawn request carries one the same way (docs/APPLICATIONS.md).
- A **window rule** is the setting `windowrule`, its value one item, a comma, and the match: `class:NAME`, the
  class a graphical program gives its window, or, for a terminal window, its program's name (`launch` for
  `exec, launch /etc/apps`; `terminal` for a shell's window), compared ignoring case; or `title:TEXT`, which matches a
  terminal window whose command as written begins with TEXT (decided 2026-12-10; a graphical window has no title
  match yet: TD-175). Hyprland's regular expressions are not read; a title keeps 15 characters. Up to 12 are kept, and **every rule that names the class counts** (Hyprland's way: the workspace and the
  size of the first that names one, floating when any says so); they are applied after an exec rule (they decide
  last). A graphical program that took over a tiled command window is made to float then.
- As in Hyprland, the workspace is **shown** (the new window has the focus there) unless the rule says `silent`;
  with `silent` the window opens there, focused on that workspace, and the bar's number for it turns bright.
- A manifest may say `workspace = N`, `float = true` and `size = WxH` (docs/APPLICATIONS.md): the launcher puts
  them in its spawn request as an exec rule.
- Mistakes: `not a rule (workspace N [silent], float, size W H, center, notitle)` for an exec rule, `not a window
  rule (RULE, class:NAME or title:TEXT)`, `too many window rules`. `/bin/wmconf` prints a window rule as it understood it,
  `windowrule = workspace 3 silent, class:clock` (counted with the settings), and a bind with its exec rule as
  written.

## Mouse binds
Decided 2026-12-07 (step 20): Hyprland's `bindm` is a keyword as `bind` is (`lib/conf.inc`), written the same
way, its "key" a mouse button by Linux's event code, as Hyprland names them (`lib/conf_keys.inc`):

    bindm = $mod, mouse:272, movewindow      # Alt and the left button: drag the floating window under the pointer
    bindm = $mod, mouse:273, resizewindow    # Alt and the right button: resize it

`mouse:272` is the left button, `mouse:273` the right one, `mouse:274` the middle one; `movewindow` and
`resizewindow` are the two dispatchers a mouse bind may name (docs/GUI.md, "The pointer"); the modifiers may be
left out (`bindm = , mouse:274, movewindow`). `/bin/wmconf` prints one as a bind:
`bind ALT+mouse:272 -> movewindow`. Two settings of the `input` section are the pointer's:
`input:accel_profile` (`adaptive`, the default, or `flat`) and `input:follow_mouse` (0 or 1).

## Moves and animation lines
- `moveactive` and `resizeactive` take **two signed numbers** of pixels: `bind = $mod CTRL, right, moveactive,
  16 0`, `bind = $mod CTRL SHIFT, up, resizeactive, 0 -16`. Anything else is `not a move (DX DY)`.
- An **animation line** is Hyprland's `animation = NAME, ONOFF, SPEED` in the `animations { }` section (the
  setting `animations:animation`): NAME is `windows`, `windowsMove`, `workspaces`, `layers` or `global`
  (docs/GUI.md says what each animates), ONOFF a boolean, SPEED the duration in tenths of a second (`1`, `1.5`);
  what follows the speed in a Hyprland file (a curve, a style) is not read. Mistakes: `not an animation (NAME,
  ONOFF, SPEED)`, `unknown animation`. `/bin/wmconf` prints the line as written.

## Tests
`wmconf.default` reads `/etc/wm.conf` (typed at the keyboard) and expects every setting and binding;
`wmconf.theme` reads a theme (`/etc/themes/paper.conf`) and a file with a `source` line; `wmconf.words` reads
`disk-tests/etc/wm-tests/badwords.conf` (a wallpaper's kind and a module's name that do not exist);
`wmconf.forms` reads `disk-tests/etc/wm-tests/forms.conf`, which has every form of line above; `wmconf.errors` reads
`disk-tests/etc/wm-tests/errors.conf`, a mistake a line with good lines between, and expects each error with its line's
number, the good lines still read, status 1, and status 2 for a file that is not there; `wmconf.rules` reads
`disk-tests/etc/wm-tests/badrules.conf`: window and exec rules and animation lines, good and bad; `wmconf.gradient`,
`wmconf.keywords`, `wmconf.warnings`, `wmconf.format` and `wmconf.rule_title` read the files of their names in
`disk-tests/etc/wm-tests`; `wm.source_nested` and `wm.config_long` (a file of 11 KB, a line too long, a last line with no line
feed) read files through the server. The rules themselves are tested by
`clock.bind`, `clock.silent`, `clock.windowrule` and `clock.manifest` (docs/WINDOWS.md), and by `wm.float`,
`wm.float_rule` and `calc.launcher` (docs/GUI.md). `repo.conf_keys` checks the
key names against the keyboard driver.
