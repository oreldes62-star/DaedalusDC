#ifndef DC_BOXART_H
#define DC_BOXART_H

/* Tell the box art module which ROM the cursor is on (NULL: none). */
void boxart_select(const char *rom_path);
/* A ROM next to the cursor: its picture is read ahead (NULL: ignored). */
void boxart_prefetch(const char *rom_path);
/* Stop reading and free every picture (before a game starts). */
void boxart_release();
/* Draw the cover inside the given box (inside an open TR list). */
void boxart_draw(float x, float y, float max_w, float max_h, float z);

/* 0: box art (/cd/boxart), 1: title screen (/cd/titles); falls back to
   the other picture when one is missing. */
void boxart_set_mode(int mode);
int boxart_get_mode();

#endif
