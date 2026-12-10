# Icons

The desktop's pictures: the format, how they are made, and the set. Decided 2026-12-10: a 16-colour picture format of
perdiaOS's own ("PIC1"), icons drawn as text in the repository, built by `tools/mkicon.py`, kept on the system disk
in `/usr/share/icons`. The manual page is icons(5).

## The format: PIC1

| Bytes | What |
|---|---|
| 0-3 | `PIC1` |
| 4 | the width in pixels, a multiple of 8 |
| 5 | the height in pixels, a multiple of 8 |
| 6 ... | the pixels: `height` rows of `width / 2` bytes, two pixels a byte, the first (left) in the high nibble |
| then | the mask: `height` rows of `width / 8` bytes, the leftmost pixel in bit 7; 1 drawn, 0 transparent |

A pixel is a palette number 0-15, a role of "perdia night" (docs/GUI.md, "Themes": 0 background, 7 text, 8 lines, 14
the accent), so a theme changes the shades of every icon. A transparent pixel has the number 0 in the pixel data and 0 in
the mask. The file is `6 + h * w / 2 + h * w / 8` bytes: 646 for 32 x 32, 166 for 16 x 16. The planes of mode 12h
take a row of 8 pixels from the mask byte as it is (the mask is the same bit order as the VGA's), so a drawing routine
can use it for the bit mask register.

## Names and sizes

`/usr/share/icons/NAME.icn` is 32 x 32 and `NAME16.icn` the 16 x 16 version drawn for the taskbar and the menu (not a
shrunk copy). A manifest's `icon = NAME` (docs/APPLICATIONS.md, "Manifests") names the pair.

| Icon | What it is | Used by |
|---|---|---|
| perdia | the launcher button's logo | the taskbar |
| terminal | a terminal window | shell |
| folder | a folder | directories |
| files | a window with a list and a grid | files |
| document | a page with text | text files, tour |
| computer | a monitor | fetch |
| settings | a gear | settings |
| chart | bars | btop |
| clock | a clock face | date, clock |
| chip | a chip | cmos |
| list | rows with status dots | ps |
| sliders | three sliders | wmconf |
| wave | a speech bubble with a wave | hello |
| app | a window with four tiles | any other application |
| logoff | a door and an arrow | the start menu |
| shutdown | a power symbol | the start menu |

The look (PLAN.md, "the desktop's look"): dark, flat, line and fill; light grey (7, 15) and dim blue (8) for shapes,
amber for folders, status colours (9, 10, 11) where they mean something, and cyan (14) used sparingly, once an icon.

Solitaire and Minesweeper use `app` for now (Solitaire's own icon waits with the mines icon; TD-505). A mines icon (icons/mines.txt and mines16.txt: a dark mine with a cyan glint) waits for
room on the test floppy (build/perdia_tests.img had 1 024 bytes free at 0.70.0; two icon files take two clusters).

Icons are edited with /apps/bin/paint (`paint /usr/share/icons/NAME.icn`); a picture there is at most 248 pixels a side
and 40 000 pixels in all. A paint icon (icons/paint.txt and paint16.txt) waits for room on the test floppy, as the mines
icon does; Paint's manifest uses `app`.

## Source and tool

`icons/NAME.txt` draws an icon as text, like fonts/ does the font: one character a pixel, `.` transparent, `0`-`9`
`a`-`f` the palette number; every row as long as the first, the width and the height multiples of 8; a line starting
with `;` is a comment. `tools/mkicon.py icons/NAME.txt --out NAME.icn` writes the file; CMake does so for every
source and puts each in `/usr/share/icons` on the system disk. `tools/mkicon.py --sheet build/icons.png build/icons/*.icn`
(the target `icons_sheet`, built with the rest) draws every icon on the dark background to look at.

`tests/icons_test.py` (`repo.icons`) checks that every source parses and round-trips through the format, that every
icon has both sizes, that the set above is complete, and that every manifest's icon exists.
