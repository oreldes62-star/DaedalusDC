#ifndef DC_UI_H
#define DC_UI_H
/* Menu de DaedalusDC, repris de celui de DreamPSX : dessin (une seule texture), manette, liste
   des jeux, reglages, pause. La logique (sauvegardes, etats, son...) reste dans dc_main.cpp. */
#include "dc_types.h"

#define DAEDALUSDC_VERSION "33"

/* une ligne de reglage : soit une valeur parmi « count », soit un sous-ecran */
struct UiOption
{
	const char *name, *help;
	const char* const* label;
	int count;
	int (*get)();
	void (*set)(int v);
	void (*open)();
};

enum UiPause { UI_RESUME, UI_SAVE_STATE, UI_LOAD_STATE, UI_SCREENSHOT, UI_SETTINGS, UI_WRITE_SAVE, UI_RESET, UI_LIST };

bool ui_init();
/* fond dessine par dc_main quand un jeu est en pause */
extern bool (*ui_backdrop)();            /* vrai : l'image du jeu a ete dessinee */

/* ecrans : reviennent quand le joueur a choisi */
bool ui_choose_game(const char* roms_dir, bool running, char* out, int out_size);   /* faux : B, reprendre la partie */
void ui_options(const char* title, const UiOption* o, int count);
UiPause ui_pause(const char* title, bool sd);
int ui_slots(const char* title, int slots, int current, bool (*used)(int), bool (*thumb)(int slot, float x, float y, float w, float h));   /* 0 : retour */
void ui_about();
void ui_message(const char* title, const char* text);
void ui_loading(const char* path);       /* reste a l'ecran jusqu'a la premiere image du jeu */
void ui_busy(const char* text);
void ui_wait_release();                  /* le jeu ne doit pas recevoir l'appui qui ferme le menu */
void ui_free_list();                     /* memoire rendue au jeu */

/* par-dessus le jeu, liste translucide ouverte */
void ui_overlay_speed(const char* text);
void ui_overlay_diag(const char* const* tab, int rows, const char* const* lines, int count);
void ui_overlay_notice(const char* text, bool warn);

/* « /cd/roms/Legend of Zelda, The - X (Europe).z64 » -> « The Legend of Zelda - X », « Europe » */
void ui_rom_title(const char* path, char* title, int title_size, char* region, int region_size);
#endif
