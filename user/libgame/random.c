/* user/libgame/random.c: libgame's chance: a 32-bit xorshift generator (user/include/game.h).
 *
 * Job: numbers that look random for shuffles and mines. Marsaglia's xorshift (2003): the state x, never 0, becomes
 * x ^= x << 13, x ^= x >> 17, x ^= x << 5, which runs through all 2^32 - 1 numbers but 0 before it repeats, with
 * shifts and XORs alone (wcc makes a long's shifts in line; no multiply or divide routine is needed). A number below
 * n is the state's top 16 bits modulo n: for the n of a game (a few hundred at most) the bias is below 1 in 100.
 * Seeding from the clock mixes the time of day (seconds) with the time since the start (its nanoseconds change
 * between two runs in the same second); a test gives a seed of its own, so that the same board comes again.
 */
#include <game.h>
#include <sys.h>

static unsigned long state = 1;

void game_seed(unsigned long seed)
{
    state = seed ? seed : 1;
}

void game_seed_clock(void)
{
    struct timespec since;

    since.tv_sec = since.tv_nsec = 0;
    clock_gettime(CLOCK_MONOTONIC, &since);
    game_seed(time(0) ^ since.tv_nsec ^ (since.tv_sec << 20));
}

unsigned game_random(unsigned n)
{
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return n ? (unsigned)(state >> 16) % n : 0;
}
