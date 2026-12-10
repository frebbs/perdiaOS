/* user/solitaire/solitaire.h: what the files of /bin/solitaire share: the piles, the window, and each file's routines.
 *
 * /bin/solitaire is three files (docs/C.md, "a program of several files"): user/bin/solitaire.c (the start, the events,
 * the pointer and the keys), user/solitaire/rules.c (Klondike's rules: the deal, the moves, taking a move back) and
 * user/solitaire/table.c (where every card lies in the window, and drawing it). The thirteen piles are numbered:
 *     0 the STOCK (face down; a click deals from it), 1 the WASTE (what the stock dealt, face up),
 *     2-5 the FOUNDATIONS (one suit each, from the ace up), 6-12 the TABLEAU (seven piles, down in alternate colours).
 */
#ifndef SOLITAIRE_H
#define SOLITAIRE_H

#include <cards.h>
#include <stdio.h>

#define STOCK 0
#define WASTE 1
#define FOUNDATION 2
#define TABLEAU 6
#define PILES 13
#define IS_FOUNDATION(p) ((p) >= FOUNDATION && (p) < TABLEAU)
#define IS_TABLEAU(p) ((p) >= TABLEAU)

enum { PLAYING, WON };

/* user/bin/solitaire.c */
extern ui_t ui;
#define G (&ui.gfx)
extern ui_widget_t widgets[];
#define TABLE (&widgets[1])             /* the space the cards lie in */
#define STATUS (&widgets[6])            /* the space of the counters: the moves and the seconds */
extern card_pile_t piles[PILES];
extern game_timer_t timer;
extern int state, moves, draw_three, verbose, drawn, nearly_won;

/* user/solitaire/rules.c */
void deal(void);
int can_take(int p, int i);
int move(int p, int i, int to);
int draw_stock(void);
int undo(void);
int to_foundation(int p);
void pile_name(int p, char *s);

/* user/solitaire/table.c */
void layout(void);
void card_at(int p, int i, int *x, int *y, int *h);
int first_up(int p);
int hit(int x, int y, int *index);
int drop_target(int x, int y);
void run_rect(int p, int i, int *x, int *y, int *w, int *h);
void draw_area(int x, int y, int w, int h, int clear);
void shown(int p, int from);
void steps_drawn(void);
void draw_counters(int which);
#define OVER_CURSOR 0                   /* the keys' cursor, in the accent */
#define OVER_HELD 1                     /* the cards the keys have picked up, in violet */
#define OVER_DRAG 2                     /* the outline the pointer drags */
void over_show(int which, int x, int y, int w, int h);
void over_hide(int which);
void over_forget(int which);            /* the frames of WHICH (1 << OVER_...) are gone: not to be rubbed out */
void anim_start(void);
void anim_stop(void);
void anim_step(void);
extern int anim_on;

#endif
