/* tests/c/cuitest.c: /bin/cuitest, the test of the C headers of libgfx and libui (user/include/gfx.h, ui.h).
 *
 * Job: call every entry point of the two libraries from C, through the headers' pragmas, and say on standard output
 * what came back, for the test c.ui_headers (CMakeLists.txt) to read on the serial line and in the window's pixels:
 *   - gfx_text_width and ui_number, which need no window;
 *   - ui_open with a widget table written with ui.h's macros (a label, a button, a space), and ui_focus 0;
 *   - at the first UI_EV_PAINT: in the space, a fill (lime, 10), a line, an ellipse, a filled ellipse and text, then
 *     a clip to a square of 16 pixels and a fill of 64 pixels in it (pink, 13: only the square is drawn), through
 *     ui.gfx (gfx_begin and gfx_flush on a gfx_t of its own after that); ui_redraw of the label;
 *   - ui_pointer: a press and a release on the button give UI_EV_ACTIVATE for that widget (the button's place
 *     read from the widget, which the layout filled in: the structure's fields are where libui writes them);
 *   - ui_timer: a UI_EV_TICK, then none; gfx_send of WIN_REQ_INVALIDATE: a UI_EV_PAINT for that part;
 *   - the keys the test types reach the program as UI_EV_KEY, the arrows too while no widget has the focus
 *     (user/libui/keys.inc); Enter shows ui_message, which a second Enter dismisses; ui_set shows a second table;
 *     q closes the window with ui_close.
 * It is on the test copy of the applications disk (build/perdia_apps_tests.img), not on a disk a person gets.
 */
#include <ui.h>
#include <stdio.h>

static char caption[] = "Press";
static ui_widget_t widgets[] = {
    UI_VBOX(8, 8, 0, 0),
        UI_LABEL("C headers", UI_BRIGHT, 0, 0),
        UI_BUTTON(caption, 12, 0, 0),
        UI_SPACE(0, 0),
    UI_END
};
static ui_widget_t second[] = {
    UI_VBOX(8, 8, 0, 0),
        UI_LABEL("second table", UI_GOOD, 0, 0),
    UI_END
};
static ui_t ui;
static gfx_t own;

static void draw(void)
{
    ui_widget_t *space = &widgets[3];
    int x = space->x, y = space->y;

    gfx_fill(&ui.gfx, UI_GOOD, x, y, 40, 20);
    gfx_line(&ui.gfx, UI_WARN, x, y + 30, x + 39, y + 30);
    gfx_ellipse(&ui.gfx, UI_ACCENT2, x + 80, y + 20, 15, 10);
    gfx_fill_ellipse(&ui.gfx, UI_ACCENT, x + 120, y + 20, 10, 10);
    gfx_text(&ui.gfx, GFX_COLOURS(UI_BRIGHT, UI_LINE), x, y + 40, "text");
    gfx_flush(&ui.gfx);
    gfx_begin(&own, ui.win.fd);
    gfx_clip(&own, x, y + 70, 16, 16);
    gfx_fill(&own, UI_ACCENT3, x, y + 70, 64, 64);
    printf("cuitest: flush %d\n", gfx_flush(&own));
    printf("cuitest: space at %d,%d\n", x, y);
    ui_redraw(&ui, &widgets[1]);
}

int main(void)
{
    ui_event_t e;
    char number[UI_NUMBER_SIZE];
    int painted = 0, ticks = 0, r;
    ui_widget_t *button = &widgets[2];

    ui_number(4000000000UL, number);
    printf("cuitest: width %u, number %s\n", gfx_text_width("abcd"), number);
    r = ui_open(&ui, "C headers", "cuitest", widgets);
    if (r) {
        printf("cuitest: ui_open %d\n", r);
        return 1;
    }
    ui_focus(&ui, 0);
    for (;;) {
        if (ui_next_event(&ui, &e))
            break;
        if (e.type == UI_EV_CLOSE)
            break;
        if (e.type == UI_EV_PAINT) {
            if (!painted++) {
                printf("cuitest: window %ux%u\n", ui.win.w, ui.win.h);
                draw();
                ui_pointer(&ui, button->x + 4, button->y + 4, UI_BUTTON_LEFT, &e);
                ui_pointer(&ui, button->x + 4, button->y + 4, 0, &e);
                printf("cuitest: pointer %d %d\n", e.type, e.widget == button);
                ui_focus(&ui, 0);       /* (the press gave the button the focus) */
                printf("cuitest: timer %d\n", ui_timer(&ui, 10));
            } else
                printf("cuitest: paint %d,%d %ux%u\n", ui.win.ex, ui.win.ey, ui.win.ew, ui.win.eh);
        } else if (e.type == UI_EV_TICK) {
            if (!ticks++) {
                ui_timer(&ui, 0);
                printf("cuitest: tick %u\n", e.a);
                gfx_send(ui.win.fd, GFX_COLOURS(WIN_REQ_INVALIDATE, 0), 8, 200, 32, 16);
            }
        } else if (e.type == UI_EV_KEY) {
            printf("cuitest: key %u %u %u\n", UI_EVENT_CHAR(&e), UI_EVENT_CODE(&e), e.mods);
            if (UI_EVENT_CHAR(&e) == 'q')
                break;
            if (UI_EVENT_CHAR(&e) == UI_KEY_ENTER)
                printf("cuitest: message %d\n", ui_message(&ui, "a message", UI_TEXT));
            if (UI_EVENT_CHAR(&e) == 's')
                ui_set(&ui, second);
        } else
            printf("cuitest: event %d\n", e.type);
    }
    printf("cuitest: close %d, ticks %d\n", ui_close(&ui), ticks);
    return 0;
}
