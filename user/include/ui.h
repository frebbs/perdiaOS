/* user/include/ui.h: libui, the widget library (/lib/libui.so), called from C.
 *
 * A program describes its window as a WIDGET TABLE (labels, buttons, toggles, fields, lists, meters, spaces, in
 * boxes that lay them out: docs/APPLICATIONS.md, "Writing a libui program"), gives libui a ui_t to keep the
 * window's state in, and loops on ui_next_event, which does what the widgets do by themselves (drawing, the focus,
 * editing, scrolling, the pointer over them) and comes back when the program has something to do. In C:
 *
 *     static ui_widget_t widgets[] = {
 *         UI_VBOX(8, 8, 0, 0),
 *             UI_LABEL(title, UI_BRIGHT, 0, 0),
 *             UI_BUTTON(caption, 0, 0, 0),
 *         UI_END
 *     };
 *     static ui_t ui;                  (zeroed: a static variable is)
 *     ui_open(&ui, "Title", "class", widgets);
 *     for (;;) { ui_next_event(&ui, &event); ... }
 *
 * libui is written in assembly (user/libui/): its routines take the ui_t in BX and the rest in registers, keep every
 * register they do not return, and set CF with AX = the errno on an error. Each routine here is a "#pragma aux"
 * whose code is the far call through the routine's pointer in the import table, as in libc_so.h and gfx.h; a
 * routine that may fail returns 0 or the errno ("sbb cx, cx" and "and ax, cx" after the call: gfx.h). A routine
 * that gives back several registers stores them in a ui_event_t the program passes in DI, in the pragma's own
 * instructions after the call, so that C sees one structure.
 *
 * The constants and the structures are those of user/libui/exports.inc, written again here for C (the routines'
 * ordinals are read from that file by tools/mkpex.py, not from this one): an ordinal or a field there is never
 * changed, and each structure's size is checked below when a program is compiled. Decided 2026-12-10 (step
 * minesweeper): a widget's handler (ui_run's) is not used from C, which loops on ui_next_event itself.
 */
#ifndef UI_H
#define UI_H

#include "gfx.h"
#include "win.h"

typedef void (__far *ui_entry_t)(void);         /* a routine's far pointer in the import table */

/* The kinds of widget. */
#define UI_END_BOX 0                    /* ends a box (UI_END) */
#define UI_KIND_VBOX 1                  /* a column of widgets */
#define UI_KIND_HBOX 2                  /* a row of widgets */
#define UI_KIND_LABEL 3                 /* a line of text */
#define UI_KIND_BUTTON 4                /* a pill with a caption: Enter or Space presses it */
#define UI_KIND_TOGGLE 5                /* a caption and a switch, off or on */
#define UI_KIND_FIELD 6                 /* a line of text the user edits */
#define UI_KIND_LIST 7                  /* rows of text, one selected, scrolling */
#define UI_KIND_METER 8                 /* a bar filled from 0 to its most */
#define UI_KIND_RULE 9                  /* a thin line between two parts */
#define UI_KIND_SPACE 10                /* nothing: room, or a place the program draws in itself */

/* A widget's flags. */
#define UI_DISABLED 0x01                /* cannot be focused or pressed; drawn dim */
#define UI_RIGHT 0x02                   /* a label's text ends at its right edge */
#define UI_CENTRE 0x04                  /* a label's text is centred */
#define UI_COLOURED 0x08                /* a list: each item's first byte is its colour */
#define UI_HIDDEN 0x10                  /* not drawn, takes no room, cannot be focused or hit */
#define UI_PRESSED 0x20                 /* the library's: a button held down by the pointer */
#define UI_CHANGED 0x40                 /* the library's: its content must be drawn again */
#define UI_DIRTY 0x80                   /* the library's: all of it must be drawn again */

/* The colours by role (docs/APPLICATIONS.md, "The look"). */
#define UI_BACK 0                       /* a window's surface */
#define UI_LINE 8                       /* borders, rules, an unfocused button */
#define UI_TEXT 7
#define UI_BRIGHT 15                    /* headings, a button's caption */
#define UI_ACCENT 14                    /* the focus and the selection */
#define UI_ACCENT2 12
#define UI_ACCENT3 13
#define UI_GOOD 10
#define UI_WARN 11
#define UI_ERROR 9

/* What ui_next_event gives (ui_event_t.type). */
#define UI_EV_ACTIVATE 1                /* widget: a button pressed, a list's row chosen, Enter in a field */
#define UI_EV_CHANGE 2                  /* widget: a toggle switched, a list's selection moved, a field edited */
#define UI_EV_KEY 3                     /* a key no widget took: UI_EVENT_CHAR, UI_EVENT_CODE, mods */
#define UI_EV_TICK 4                    /* the timer (ui_timer): a = the periods gone by */
#define UI_EV_CLOSE 5                   /* the window is asked to close (Alt+Q), or is gone */
#define UI_EV_PAINT 6                   /* the window (or a part: ui.win.ex ...) was drawn again: draw your own */
#define UI_EV_POINTER 7                 /* the pointer over no widget: a, b = where; mods = the buttons held */
#define UI_EV_EDGE 8                    /* widget: a list's first or last row and a key that would go beyond */

#define UI_BUTTON_LEFT WIN_BUTTON_LEFT  /* the pointer's buttons */
#define UI_BUTTON_RIGHT WIN_BUTTON_RIGHT
#define UI_BUTTON_MIDDLE WIN_BUTTON_MIDDLE

/* Characters and key codes a program meets in UI_EV_KEY. */
#define UI_KEY_ESC 27
#define UI_KEY_ENTER 13
#define UI_KEY_TAB 9
#define UI_KEY_BACKSPACE 8
#define UI_CODE_HOME 0x47
#define UI_CODE_UP 0x48
#define UI_CODE_PGUP 0x49
#define UI_CODE_LEFT 0x4B
#define UI_CODE_RIGHT 0x4D
#define UI_CODE_END 0x4F
#define UI_CODE_DOWN 0x50
#define UI_CODE_PGDN 0x51
#define UI_CODE_DELETE 0x53
#define UI_MOD_SHIFT 0x01
#define UI_MOD_CTRL 0x02
#define UI_MOD_ALT 0x04

#define UI_CELL 8                       /* the grid of sizes: a character's width */
#define UI_ROW 16                       /* a row of text */
#define UI_CONTROL 24                   /* a button, a toggle, a field */
#define UI_NUMBER_SIZE 12               /* ui_number's buffer */

#pragma pack(push, 1)

/* One widget (ui_widget_t of user/libui/exports.inc): kind to rows, and text to stride, are the program's (the
 * macros below write them); the rectangle is the library's, worked out from the window's size. */
typedef struct ui_widget_t {
    unsigned char kind;                 /* UI_KIND_*, or UI_END_BOX */
    unsigned char flags;                /* UI_DISABLED ... */
    unsigned char cells;                /* the width wished, in cells of 8 pixels; 0: elastic */
    unsigned char rows;                 /* the height wished, in units of 8 pixels; 0: the kind's own, or elastic */
    short x, y, w, h;                   /* where it is, in pixels of the window's inside (set by the layout) */
    char *text;                         /* its caption; a field's buffer; a list's items */
    unsigned short value;               /* toggle: 0 or 1; meter: its value; list: the row selected; field: cursor */
    unsigned short max;                 /* meter: a full bar; list: its rows; field: the most characters; box: padding */
    unsigned short top;                 /* list: the first row shown; field: the first character; box: the gap */
    unsigned short handler;             /* ui_run's routine (assembly programs); 0 from C */
    unsigned char colour;               /* label: its colour; meter: the bar's */
    unsigned char stride;               /* list: an item's bytes (0: text is a table of pointers) */
} ui_widget_t;

/* A window and its widgets: the state libui keeps for the program, in the program's memory. */
typedef struct ui_t {
    win_t win;                          /* libwin's window (win.h): win.w and win.h are the inside's size */
    gfx_t gfx;                          /* the drawing batch: a program draws its own things through it */
    ui_widget_t *widgets;               /* the widget table shown */
    ui_widget_t *end;                   /* where it ends */
    ui_widget_t *focus;                 /* the widget the keys go to, or 0 */
    unsigned short handler;             /* ui_run's routine for the events of no widget; 0 from C */
    ui_widget_t *held;                  /* the button the pointer holds down */
    unsigned char buttons;              /* the pointer's buttons at its last event */
    unsigned char state;                /* the library's; but UI_STATE_TAB is set by the program (after ui_open) */
} ui_t;

/* ui_t.state's flag a program sets after ui_open: while no widget has the focus, Tab is the program's key (UI_EV_KEY),
 * not a move of the focus (an editor's text takes it). */
#define UI_STATE_TAB 0x04

/* What ui_next_event and ui_pointer give back. */
typedef struct ui_event_t {
    unsigned char type;                 /* UI_EV_* (0: none, from ui_pointer) */
    unsigned char mods;                 /* UI_EV_KEY: the modifiers; UI_EV_POINTER: the buttons held */
    unsigned short a;                   /* UI_EV_KEY: the character (low byte) and the key code; UI_EV_TICK: the
                                           periods gone by; UI_EV_POINTER: x */
    unsigned short b;                   /* UI_EV_POINTER: y */
    ui_widget_t *widget;                /* the widget it is about, or 0 */
} ui_event_t;

#pragma pack(pop)
typedef char ui_widget_t_is_24_bytes[sizeof(ui_widget_t) == 24 ? 1 : -1];
typedef char ui_t_is_294_bytes[sizeof(ui_t) == 294 ? 1 : -1];

#define UI_EVENT_CHAR(e) ((unsigned char)(e)->a)        /* a key's character (0 for a cursor key) */
#define UI_EVENT_CODE(e) ((unsigned char)((e)->a >> 8)) /* its key code */

/* The widget table's entries, as the NASM macros of user/libui/exports.inc write them (C has no default
 * arguments, so every one is given). */
#define UI_WIDGET(kind, flags, cells, rows, text, value, max, top, colour, stride) \
    { kind, flags, cells, rows, 0, 0, 0, 0, text, value, max, top, 0, colour, stride }
#define UI_VBOX(padding, gap, cells, rows) UI_WIDGET(UI_KIND_VBOX, 0, cells, rows, 0, 0, padding, gap, 0, 0)
#define UI_HBOX(padding, gap, cells, rows) UI_WIDGET(UI_KIND_HBOX, 0, cells, rows, 0, 0, padding, gap, 0, 0)
#define UI_END UI_WIDGET(UI_END_BOX, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define UI_LABEL(text, colour, flags, cells) UI_WIDGET(UI_KIND_LABEL, flags, cells, 0, text, 0, 0, 0, colour, 0)
#define UI_BUTTON(caption, cells, rows, flags) UI_WIDGET(UI_KIND_BUTTON, flags, cells, rows, caption, 0, 0, 0, 0, 0)
#define UI_TOGGLE(caption, value, flags) UI_WIDGET(UI_KIND_TOGGLE, flags, 0, 0, caption, value, 0, 0, 0, 0)
#define UI_FIELD(buffer, most, cells) UI_WIDGET(UI_KIND_FIELD, 0, cells, 0, buffer, 0, most, 0, 0, 0)
#define UI_LIST(items, stride, count, rows, flags, cells) \
    UI_WIDGET(UI_KIND_LIST, flags, cells, rows, items, 0, count, 0, 0, stride)
#define UI_METER(value, most, colour, cells) UI_WIDGET(UI_KIND_METER, 0, cells, 0, 0, value, most, 0, colour, 0)
#define UI_RULE UI_WIDGET(UI_KIND_RULE, 0, 0, 0, 0, 0, 0, 0, 0, 0)
#define UI_SPACE(cells, rows) UI_WIDGET(UI_KIND_SPACE, 0, cells, rows, 0, 0, 0, 0, 0, 0)

/* ui_open: open the window (TITLE shown in the bar, CLASS what window rules match) and show a widget table in it,
 * drawn at its first expose. The ui_t starts zeroed. 0, or the errno (ENODEV: no window server runs). */
extern ui_entry_t import_ui_open;
int ui_open(ui_t *ui, const char *title, const char *class_name, ui_widget_t *widgets);
#pragma aux ui_open = "call dword ptr import_ui_open" "sbb cx, cx" "and ax, cx" \
    parm [bx] [si] [di] [dx] value [ax] modify exact [ax cx];

/* ui_close: close the window. 0, or the errno. */
extern ui_entry_t import_ui_close;
int ui_close(ui_t *ui);
#pragma aux ui_close = "call dword ptr import_ui_close" "sbb cx, cx" "and ax, cx" \
    parm [bx] value [ax] modify exact [ax cx];

/* ui_next_event: wait for the next thing the program must know of, into *E. 0, or the errno (EINTR: a signal). */
extern ui_entry_t import_ui_next_event;
int ui_next_event(ui_t *ui, ui_event_t *e);
#pragma aux ui_next_event = "call dword ptr import_ui_next_event" "mov [di], ax" "mov [di+2], cx" \
    "mov [di+4], dx" "mov [di+6], si" "sbb cx, cx" "and ax, cx" \
    parm [bx] [di] value [ax] modify exact [ax cx dx si];

/* ui_redraw: draw a widget again before the next event (after the program changed its text or value); 0: the
 * whole window, cleared and laid out again (a UI_EV_PAINT follows). */
extern ui_entry_t import_ui_redraw;
void ui_redraw(ui_t *ui, ui_widget_t *widget);
#pragma aux ui_redraw = "call dword ptr import_ui_redraw" parm [bx] [si] modify exact [];

/* ui_set: show another widget table: cleared, laid out and drawn before the next event (a UI_EV_PAINT follows). */
extern ui_entry_t import_ui_set;
void ui_set(ui_t *ui, ui_widget_t *widgets);
#pragma aux ui_set = "call dword ptr import_ui_set" parm [bx] [dx] modify exact [];

/* ui_focus: give a widget the focus; 0: none (then every key, the arrows too, is the program's: UI_EV_KEY). */
extern ui_entry_t import_ui_focus;
void ui_focus(ui_t *ui, ui_widget_t *widget);
#pragma aux ui_focus = "call dword ptr import_ui_focus" parm [bx] [si] modify exact [];

/* ui_timer: a UI_EV_TICK every so many jiffies (100 a second); 0: none. 0, or the errno. */
extern ui_entry_t import_ui_timer;
int ui_timer(ui_t *ui, unsigned jiffies);
#pragma aux ui_timer = "call dword ptr import_ui_timer" "sbb cx, cx" "and ax, cx" \
    parm [bx] [cx] value [ax] modify exact [ax cx];

/* ui_pointer: as if the pointer were at (x, y) with BUTTONS held: what the widgets do, into *E (type 0: nothing
 * for the program). For tests without a mouse. */
extern ui_entry_t import_ui_pointer;
void ui_pointer(ui_t *ui, int x, int y, unsigned char buttons, ui_event_t *e);
#pragma aux ui_pointer = "call dword ptr import_ui_pointer" "mov [di], ax" "mov [di+2], cx" "mov [di+4], dx" \
    "mov [di+6], si" parm [bx] [cx] [dx] [al] [di] modify exact [ax si];

/* ui_number: N as decimal text into BUFFER (UI_NUMBER_SIZE bytes are enough); gives the text's end, its zero. */
extern ui_entry_t import_ui_number;
char *ui_number(unsigned long n, char *buffer);
#pragma aux ui_number = "call dword ptr import_ui_number" parm [dx ax] [di] value [di] modify exact [di];

/* ui_flush: draw now what is marked for drawing, and send it with what the program drew through ui.gfx. */
extern ui_entry_t import_ui_flush;
void ui_flush(ui_t *ui);
#pragma aux ui_flush = "call dword ptr import_ui_flush" parm [bx] modify exact [];

/* ui_message: a line of text (in COLOUR: UI_TEXT, UI_ERROR ...) and an OK button over the window, until dismissed.
 * 0 when it was; -1 when the window is to close (the program should end). */
extern ui_entry_t import_ui_message;
int ui_message(ui_t *ui, const char *text, unsigned char colour);
#pragma aux ui_message = "call dword ptr import_ui_message" "sbb ax, ax" parm [bx] [si] [al] value [ax] \
    modify exact [ax];

#endif
