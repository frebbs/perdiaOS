/* user/paint/paint.h: what /bin/paint's files share: the picture, its undo log, the drawing tools and the PIC1 file.
 *
 * Job: the part of Paint that is not a window (user/bin/paint.c is the window). The PICTURE (canvas.c) is a PIC1
 * picture as docs/ICONS.md has it, held in memory exactly as the file keeps it: two pixels a byte (the left one in
 * the high nibble) and, apart, a mask of one bit a pixel (bit 7 the leftmost; 1 drawn, 0 transparent), so a file is
 * written from the two arrays as they are. A cell's VALUE is a colour 0-15, or PAINT_CLEAR (16) for a transparent
 * pixel. A picture is MASKED when it may have transparent pixels (icons do); one that is not has every mask bit set,
 * and cannot be given a transparent pixel.
 *
 * The UNDO LOG (canvas.c) keeps, for each of the last strokes, the pixels the stroke changed and their old values
 * (3 bytes a pixel): an undo puts them back, newest first. A stroke is what one press of a button draws, from the
 * press to the release; a fill and a shape are one stroke each. The log holds PAINT_STROKES strokes and PAINT_LOG
 * changed pixels in all; the oldest strokes are forgotten to make room, and a single stroke that changes more pixels
 * than the log holds cannot be undone at all (the log is emptied: cv_end says so).
 *
 * The tools (tools.c) draw into the picture with cv_put, which clips to the picture, writes the undo log and widens
 * the DIRTY rectangle: the program draws again only what changed, from cv_dirty. The file (file.c) is PIC1.
 */
#ifndef PAINT_H
#define PAINT_H

#define PAINT_SIDE 248                  /* the most a side may be: PIC1 keeps it in a byte (a multiple of 8, so 248) */
#define PAINT_PIXELS 40000              /* the most pixels (200 x 200, 248 x 161 ...): the heap's room in the 64 KB */
#define PAINT_CLEAR 16                  /* the value of a transparent pixel */
#define PAINT_LOG 4096                  /* changed pixels the undo log holds */
#define PAINT_STROKES 16                /* strokes it remembers */
#define PAINT_MAGIC "PIC1"

extern unsigned char cv_pix[PAINT_PIXELS / 2];
extern unsigned char cv_mask[PAINT_PIXELS / 8];
extern int cv_w, cv_h;                  /* the picture's size, multiples of 8 */
extern int cv_masked;                   /* may it have transparent pixels? */

/* cv_fits: is a W x H picture one we can hold (multiples of 8 between 8 and PAINT_SIDE, at most PAINT_PIXELS)? */
int cv_fits(int w, int h);
/* cv_new: an empty picture: colour 0 all over (opaque), or transparent all over when MASKED. Forgets the undo log. */
void cv_new(int w, int h, int masked);
/* cv_adopt: the picture is what cv_pix and cv_mask now hold (a file was read into them): its size and whether it has
 * a mask; forgets the undo log. */
void cv_adopt(int w, int h, int masked);
/* cv_get: the value at (X, Y): 0-15 or PAINT_CLEAR. (X, Y) must be in the picture. */
int cv_get(int x, int y);
/* cv_put: set (X, Y) to VALUE (0-15, or PAINT_CLEAR when the picture is masked) if it is in the picture and differs;
 * logs the old value in the open stroke and widens the dirty rectangle. 1 when it changed the pixel. */
int cv_put(int x, int y, int value);

/* The undo log: cv_begin opens a stroke, cv_end closes it and says how many pixels it changed (0: it is dropped; -1:
 * it was too big for the log, which is now empty). cv_undo takes back the newest stroke: the pixels changed, 0 when
 * there is nothing to undo. cv_undo_strokes: strokes that can be undone. */
void cv_begin(void);
int cv_end(void);
int cv_undo(void);
int cv_undo_strokes(void);
/* cv_dirty: the rectangle (inclusive) changed since the last call, and clears it; 0 when nothing changed. */
int cv_dirty(int *x0, int *y0, int *x1, int *y1);

/* The tools. Every one draws VALUE into the picture with cv_put, clipped to it; the corners of a rectangle or an
 * ellipse may be given in any order, and the ellipse is the one inscribed in the rectangle. */
void cv_line(int x0, int y0, int x1, int y1, int value);
void cv_rect(int x0, int y0, int x1, int y1, int value, int filled);
void cv_ellipse(int x0, int y0, int x1, int y1, int value, int filled);
/* cv_flood: paint the pixels joined to (X, Y) (up and down, left and right) that have its value, with VALUE. 0, or 1
 * when the list of places still to look at (PAINT_SEEDS) filled up and some of the region was left unpainted. */
#define PAINT_SEEDS 600
int cv_flood(int x, int y, int value);

/* The file: cv_load gives 0, or an errno (EINVAL: not a PIC1 picture of a size we can hold); the picture is replaced
 * only when it gives 0. cv_save gives 0 or an errno, and the file's size in *BYTES. */
int cv_load(const char *path);
int cv_save(const char *path, unsigned *bytes);
unsigned cv_file_size(int w, int h);    /* the bytes of a PIC1 file W x H */

#endif
