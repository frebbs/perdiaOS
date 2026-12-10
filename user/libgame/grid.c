/* user/libgame/grid.c: libgame's board of square cells: its fit in a rectangle and the cell under a point.
 *
 * Job: a game's board (Minesweeper's cells, the falling blocks' well) drawn as large as the window allows: the cell
 * is the largest whole number of pixels for which every column fits the width and every row the height, kept to a
 * most (a few large cells look like a toy), and the board is centred in what is left. The window's size can change
 * at any time (a tile split, a floating window resized), so a game fits its board again at every full redraw.
 */
#include <game.h>

void game_grid_fit(game_grid_t *grid, int cols, int rows, int x, int y, int w, int h, int most)
{
    int cell = most;

    if (cols > 0 && w / cols < cell)
        cell = w / cols;
    if (rows > 0 && h / rows < cell)
        cell = h / rows;
    if (cell < 1)
        cell = 1;
    grid->cell = cell;
    grid->cols = cols;
    grid->rows = rows;
    grid->x = x + (w - cell * cols) / 2;
    grid->y = y + (h - cell * rows) / 2;
}

int game_grid_at(const game_grid_t *grid, int px, int py)
{
    int col, row;

    px -= grid->x;
    py -= grid->y;
    if (px < 0 || py < 0)
        return -1;
    col = px / grid->cell;
    row = py / grid->cell;
    if (col >= grid->cols || row >= grid->rows)
        return -1;
    return row * grid->cols + col;
}
