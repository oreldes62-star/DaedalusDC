#ifndef DC_GAMEDATA_H
#define DC_GAMEDATA_H

#include "dc_types.h"

/* Small persistent data: recent games, favourites, per-game settings.
   Stored on the SD card (/sd/daedalusdc/) when present, otherwise on the
   first VMU (two small files, 2-4 blocks). */

#define GD_PATH_LEN   96
#define GD_RECENT     8
#define GD_FAVORITES  24
#define GD_GAMES      64

void gamedata_load();

/* Recent games (most recent first) */
void gamedata_add_recent(const char *rom_path);
int gamedata_recent_count();
const char *gamedata_recent(int i);

/* Favourites */
bool gamedata_is_favorite(const char *rom_path);
bool gamedata_toggle_favorite(const char *rom_path);   /* returns new state */
int gamedata_favorite_count();
const char *gamedata_favorite(int i);

/* Per-game settings, keyed by ROM CRC32. */
struct GameSettings {
	uint32 crc;
	uint8 skip;          /* 0 auto, 1 off, 2: 1/2, 3: 1/3 */
	uint8 layout;        /* button layout */
	uint8 used;          /* 1 once written */
	uint8 filter;        /* texture filtering */
	uint8 pad[4];
};
bool gamedata_get_game(uint32 crc, GameSettings *out);
void gamedata_set_game(const GameSettings &g);   /* saves immediately */

/* Raw small-file persistence (SD or VMU); name max 12 chars */
bool persist_write(const char *name, const void *data, int size);
int persist_read(const char *name, void *data, int size);

#endif
