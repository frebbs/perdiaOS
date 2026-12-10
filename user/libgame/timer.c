/* user/libgame/timer.c: libgame's timer: a game's seconds, counted from the window's timer events.
 *
 * Job: the time a game has taken, for its counter. The window's timer (ui_timer, WIN_TIMER) sends an event every
 * GAME_TIMER_JIFFIES (a quarter of a second) while the game runs and none otherwise, so a game at rest costs no
 * wake-ups; each event says how many periods went by since the last (a busy program that read late loses none), and
 * the seconds are the periods over four. The counter stops at GAME_TIMER_MOST, as its three figures do.
 */
#include <game.h>

#define PER_SECOND (100 / GAME_TIMER_JIFFIES)

void game_timer_start(game_timer_t *t, ui_t *ui)
{
    t->ticks = 0;
    t->running = 1;
    ui_timer(ui, GAME_TIMER_JIFFIES);
}

void game_timer_stop(game_timer_t *t, ui_t *ui)
{
    t->running = 0;
    ui_timer(ui, 0);
}

int game_timer_tick(game_timer_t *t, unsigned periods)
{
    unsigned before;

    if (!t->running)
        return 0;
    before = game_timer_seconds(t);
    t->ticks += periods;
    return game_timer_seconds(t) != before;
}

unsigned game_timer_seconds(const game_timer_t *t)
{
    unsigned long seconds = t->ticks / PER_SECOND;

    return seconds > GAME_TIMER_MOST ? GAME_TIMER_MOST : (unsigned)seconds;
}
