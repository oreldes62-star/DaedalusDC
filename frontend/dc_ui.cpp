/* Menu de DaedalusDC. Dessin, police et navigation repris du menu de DreamPSX (meme auteur).
   Tout est dessine par le PowerVR avec une seule texture de 64 Ko (ui_font.h). */
#include "dc_kos.h"
#include <dc/pvr.h>
#include <arch/arch.h>
#include <dc/video.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <malloc.h>
#include "dc_ui.h"
#include "ui_font.h"
#include "dc_boxart.h"
#include "dc_gamedata.h"
#include "dc_storage.h"
#include "dc_vmustate.h"

#define ARRAY_N(a) ((int)(sizeof(a) / sizeof(a)[0]))
enum { FONT_BIG, FONT_SMALL, FONT_TITLE };

#define C_WHITE  0xffffffffu
#define C_TEXT   0xfff2f4fau
#define C_DIM    0xff9aa3bdu
#define C_ACCENT 0xfff0661au
#define C_CARD   0xff171d33u
#define C_LINE   0xff2a3252u
#define C_STAR   0xffffc83du
/* couleurs des boutons de la manette Dreamcast */
#define HINT_A 0xffd23b3bu
#define HINT_B 0xff2f6fd6u
#define HINT_X 0xffc9a21au
#define HINT_Y 0xff2f9e4fu

#define BTN_L (1u << 28)
#define BTN_R (1u << 29)
#define DIRS (CONT_DPAD_UP | CONT_DPAD_DOWN | CONT_DPAD_LEFT | CONT_DPAD_RIGHT)

bool (*ui_backdrop)() = NULL;

static pvr_ptr_t font_tex = NULL;
static float g_fade = 0.0f;               /* fondu d'ouverture */
static float g_z = 2.0f;

/* ------------------------------------------------------------------ dessin */
bool ui_init()
{
	font_tex = pvr_mem_malloc(MENU_TEX_W * MENU_TEX_H / 2);
	if (!font_tex)
		return false;
	/* 16 niveaux de transparence : texture 4 bits et palette (derniere des 64), au lieu de 256 Ko */
	uint8* px = (uint8*) memalign(32, sizeof(menu_pixels));
	if (!px)
		return false;
	for (unsigned i = 0; i < sizeof(menu_pixels); ++i)      /* le PowerVR lit le premier pixel dans les bits bas */
		px[i] = menu_pixels[i] >> 4 | menu_pixels[i] << 4;
	pvr_txr_load_ex(px, font_tex, MENU_TEX_W, MENU_TEX_H, PVR_TXRLOAD_4BPP);
	free(px);
	pvr_set_pal_format(PVR_PAL_ARGB4444);
	for (int i = 0; i < 16; ++i)
		pvr_set_pal_entry(63 * 16 + i, 0x0fff | i << 12);
	return true;
}

static void begin()
{
	static pvr_poly_hdr_t hdr;
	static bool ready = false;
	if (!ready)
	{
		pvr_poly_cxt_t cxt;
		pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, PVR_TXRFMT_PAL4BPP | PVR_TXRFMT_4BPP_PAL(63) | PVR_TXRFMT_TWIDDLED, MENU_TEX_W, MENU_TEX_H, font_tex, PVR_FILTER_BILINEAR);
		cxt.gen.culling = PVR_CULLING_NONE;
		cxt.depth.comparison = PVR_DEPTHCMP_GEQUAL;
		pvr_poly_compile(&hdr, &cxt);
		ready = true;
	}
	pvr_prim(&hdr, sizeof(hdr));
}

static uint32 with_alpha(uint32 c, float a) { return (c & 0xffffffu) | (uint32) ((float) (c >> 24) * a) << 24; }

static void quad(float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, uint32 top, uint32 bottom)
{
	pvr_vertex_t v;
	memset(&v, 0, sizeof(v));
	top = with_alpha(top, g_fade); bottom = with_alpha(bottom, g_fade);
	v.flags = PVR_CMD_VERTEX; v.z = g_z;
	v.argb = top;    v.x = x0; v.y = y0; v.u = u0 / MENU_TEX_W; v.v = v0 / MENU_TEX_H; pvr_prim(&v, sizeof(v));
	v.x = x1; v.u = u1 / MENU_TEX_W; pvr_prim(&v, sizeof(v));
	v.argb = bottom; v.x = x0; v.y = y1; v.u = u0 / MENU_TEX_W; v.v = v1 / MENU_TEX_H; pvr_prim(&v, sizeof(v));
	v.flags = PVR_CMD_VERTEX_EOL;
	v.x = x1; v.u = u1 / MENU_TEX_W; pvr_prim(&v, sizeof(v));
}

static void rect2(float x, float y, float w, float h, uint32 top, uint32 bottom)
{
	quad(x, y, x + w, y + h, MENU_SOLID_X, MENU_SOLID_Y, MENU_SOLID_X, MENU_SOLID_Y, top, bottom);
}
static void rect(float x, float y, float w, float h, uint32 c) { rect2(x, y, w, h, c, c); }

static void panel(float x, float y, float w, float h, float r, uint32 c)
{
	const float a = MENU_CORNER_X, b = MENU_CORNER_Y, s = MENU_CORNER_SIZE, m = s / 2.0f;
	quad(x, y, x + r, y + r, a, b, a + m, b + m, c, c);
	quad(x + w - r, y, x + w, y + r, a + m, b, a + s, b + m, c, c);
	quad(x, y + h - r, x + r, y + h, a, b + m, a + m, b + s, c, c);
	quad(x + w - r, y + h - r, x + w, y + h, a + m, b + m, a + s, b + s, c, c);
	rect(x + r, y, w - 2 * r, r, c);
	rect(x, y + r, w, h - 2 * r, c);
	rect(x + r, y + h - r, w - 2 * r, r, c);
}

static unsigned next_char(const char** s)
{
	const uint8* p = (const uint8*) *s;
	unsigned c = *p++;
	/* UTF-8 pour les textes du menu ; les noms de fichiers du disque arrivent en Latin-1 (un octet = une lettre) */
	if (c >= 0xe0u && (p[0] & 0xc0u) == 0x80u && (p[1] & 0xc0u) == 0x80u) { c = (c & 15u) << 12 | (p[0] & 63u) << 6 | (p[1] & 63u); p += 2; }
	else if (c >= 0xc0u && c < 0xe0u && (p[0] & 0xc0u) == 0x80u) { c = (c & 31u) << 6 | (p[0] & 63u); p += 1; }
	*s = (const char*) p;
	return c;
}

static const MenuGlyph* find_glyph(int font, unsigned code)
{
	int lo = 0, hi = menu_fonts[font].count - 1;
	while (lo <= hi)
	{
		const int m = (lo + hi) / 2;
		const MenuGlyph* g = &menu_fonts[font].glyph[m];
		if (g->code == code) return g;
		if (g->code < code) lo = m + 1; else hi = m - 1;
	}
	return code == '?' ? NULL : find_glyph(font, '?');
}

static float text_width(int font, const char* s)
{
	unsigned w = 0;
	while (*s)
	{
		const unsigned c = next_char(&s);
		const MenuGlyph* g = c == ' ' ? NULL : find_glyph(font, c);
		w += g ? g->advance : menu_fonts[font].space;
	}
	return (float) w / 16.0f;
}

/* y = haut de la ligne. max : largeur au-dela de laquelle le texte est coupe par « … » (0 = jamais) */
static float text(int font, float x, float y, float max, uint32 c, const char* s)
{
	const float start = x;
	const bool cut = max > 0.0f && text_width(font, s) > max;
	const float limit = start + max - (cut ? text_width(font, "…") : 0.0f);
	while (*s)
	{
		const unsigned code = next_char(&s);
		const MenuGlyph* g = code == ' ' ? NULL : find_glyph(font, code);
		const float adv = (float) (g ? g->advance : menu_fonts[font].space) / 16.0f;
		if (cut && x + adv > limit) { g = find_glyph(font, 0x2026u); s = ""; }
		if (g)
		{
			const float gx = (float) (int) (x + 0.5f) + g->left, gy = y + g->top;
			quad(gx, gy, gx + g->w, gy + g->h, g->x, g->y, (float) g->x + g->w, (float) g->y + g->h, c, c);
		}
		x += adv;
	}
	return x - start;
}

static void text_right(int font, float x, float y, uint32 c, const char* s) { text(font, x - text_width(font, s), y, 0, c, s); }
static void text_center(int font, float x, float y, float max, uint32 c, const char* s)
{
	float w = text_width(font, s);
	if (max > 0.0f && w > max) w = max;
	text(font, x - w / 2.0f, y, max, c, s);
}

/* Texte sur plusieurs lignes, coupe aux espaces. Renvoie le y suivant. */
static float paragraph(int font, float x, float y, float width, float step, int lines, uint32 c, const char* s)
{
	char line[200];
	while (*s && lines-- > 0)
	{
		size_t n = 0, fit = 0;
		for (;;)
		{
			while (s[n] && s[n] != ' ') ++n;
			if (n >= sizeof(line)) break;
			memcpy(line, s, n); line[n] = 0;
			if (text_width(font, line) > width) break;
			fit = n;
			if (!s[n]) break;
			++n;
		}
		if (fit == 0 || lines == 0) { snprintf(line, sizeof(line), "%s", s); if (fit == 0) fit = strlen(s); else if (!s[fit]) line[fit] = 0; }
		else { memcpy(line, s, fit); line[fit] = 0; }
		text(font, x, y, width, c, line);
		y += step;
		s += fit;
		while (*s == ' ') ++s;
	}
	return y;
}

static float hint(float x, float y, const char* button, uint32 color, const char* label)
{
	const float r = MENU_BUTTON_SIZE;
	if (button[1])                         /* START, L R : pastille allongee */
	{
		const float w = text_width(FONT_SMALL, button) + 16.0f;
		panel(x, y, w, r, 10.0f, C_LINE);
		text(FONT_SMALL, x + 8.0f, y + 1.0f, 0, C_TEXT, button);
		x += w;
	}
	else
	{
		quad(x, y, x + r, y + r, MENU_BUTTON_X, MENU_BUTTON_Y, MENU_BUTTON_X + r, MENU_BUTTON_Y + r, color, color);
		text(FONT_SMALL, x + (r - text_width(FONT_SMALL, button)) / 2.0f, y + 1.0f, 0, C_WHITE, button);
		x += r;
	}
	return x + 8.0f + text(FONT_SMALL, x + 8.0f, y + 1.0f, 0, C_DIM, label) + 20.0f;
}

static void background()
{
	const float t = (float) (timer_ms_gettime64() % 24000u) / 24000.0f;
	rect2(0, 0, 640, 480, 0xff151c3cu, 0xff06080fu);
	for (int k = 0; k < 3; ++k)            /* larges bandes obliques qui glissent lentement */
	{
		float x = t + (float) k / 3.0f; x -= (float) (int) x;
		x = x * 1100.0f - 330.0f;
		pvr_vertex_t v;
		memset(&v, 0, sizeof(v));
		v.z = g_z; v.u = (float) MENU_SOLID_X / MENU_TEX_W; v.v = (float) MENU_SOLID_Y / MENU_TEX_H;
		v.flags = PVR_CMD_VERTEX;
		v.argb = with_alpha(0x1a5a78d8u, g_fade);
		v.x = x + 190.0f; v.y = 0.0f;   pvr_prim(&v, sizeof(v));
		v.x = x + 330.0f; v.y = 0.0f;   pvr_prim(&v, sizeof(v));
		v.argb = 0x005a78d8u;
		v.x = x;          v.y = 480.0f; pvr_prim(&v, sizeof(v));
		v.flags = PVR_CMD_VERTEX_EOL;
		v.x = x + 140.0f; v.y = 480.0f; pvr_prim(&v, sizeof(v));
	}
}

static void header(const char* right)
{
	text(FONT_TITLE, 40, 26, 0, C_TEXT, "Daedalus");
	text(FONT_TITLE, 40 + text_width(FONT_TITLE, "Daedalus"), 26, 0, C_ACCENT, "DC");
	if (right) text_right(FONT_SMALL, 600, 46, C_DIM, right);
}

/* Vrai pendant une pause : les ecrans se dessinent par-dessus l'image du jeu */
static bool g_over_game = false;

static void frame(void (*draw)())
{
	if (g_fade < 1.0f && (g_fade += 0.06f) > 1.0f) g_fade = 1.0f;
	pvr_wait_ready();
	pvr_scene_begin();
	pvr_list_begin(PVR_LIST_TR_POLY);
	const bool picture = g_over_game && ui_backdrop && ui_backdrop();
	begin();
	if (picture) rect(0, 0, 640, 480, 0xb0000000u);
	else background();
	draw();
	pvr_list_finish();
	pvr_scene_finish();
}

/* ------------------------------------------------------------------ manette */
static uint32 pad()
{
	maple_device_t* dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
	const cont_state_t* st = dev ? (const cont_state_t*) maple_dev_status(dev) : NULL;
	if (!st) return 0;
	uint32 b = st->buttons;
	if (st->joyy < -64) b |= CONT_DPAD_UP;
	if (st->joyy > 64) b |= CONT_DPAD_DOWN;
	if (st->joyx < -64) b |= CONT_DPAD_LEFT;
	if (st->joyx > 64) b |= CONT_DPAD_RIGHT;
	if (st->ltrig > 100) b |= BTN_L;
	if (st->rtrig > 100) b |= BTN_R;
	return b;
}

static uint32 g_prev = 0xffffffffu;        /* au debut d'un ecran : ignore ce qui est deja enfonce */
static uint64 g_repeat;

/* Boutons qui viennent d'etre enfonces ; les directions se repetent si on les garde. */
static uint32 pressed()
{
	const uint32 b = pad(), fresh = b & ~g_prev;
	const uint64 now = timer_ms_gettime64();
	uint32 out = fresh;
	if (fresh & DIRS) g_repeat = now + 350;
	else if ((b & DIRS) && now >= g_repeat) { out |= b & DIRS; g_repeat = now + 90; }
	g_prev = b;
	return out;
}
static void forget_buttons() { g_prev = 0xffffffffu; }

void ui_wait_release()
{
	for (int n = 0; n < 200 && (pad() & (CONT_A | CONT_B | CONT_START | BTN_L | BTN_R)); ++n)
		thd_sleep(10);
}

static int step_selection(int sel, int count, uint32 p, int page)
{
	if (count <= 0) return 0;
	if (p & CONT_DPAD_UP) sel = sel > 0 ? sel - 1 : count - 1;
	if (p & CONT_DPAD_DOWN) sel = sel + 1 < count ? sel + 1 : 0;
	if (page && (p & CONT_DPAD_LEFT)) sel = sel - page < 0 ? 0 : sel - page;
	if (page && (p & CONT_DPAD_RIGHT)) sel = sel + page >= count ? count - 1 : sel + page;
	return sel;
}

static float approach(float v, float target) { const float d = target - v; return d > -0.5f && d < 0.5f ? target : v + d * 0.35f; }

/* fenetre d'une liste plus longue que l'ecran */
static void follow(int sel, int rows, int* top) { if (sel < *top) *top = sel; if (sel >= *top + rows) *top = sel - rows + 1; }
static void scrollbar(float x, float y, float h, int top, int rows, int count)
{
	if (count <= rows) return;
	const float k = h * rows / (float) count;
	rect(x, y, 3, h, C_LINE);
	rect(x, y + (h - k) * (float) top / (float) (count - rows), 3, k, C_DIM);
}

/* ------------------------------------------------------------------ messages */
static const char *g_title = "", *g_text = "";

static void draw_message()
{
	if (!g_over_game) header(NULL);
	panel(90, 140, 460, 200, 10, C_CARD);
	text(FONT_BIG, 116, 162, 408, C_TEXT, g_title);
	paragraph(FONT_SMALL, 116, 202, 408, 24, 4, C_DIM, g_text);
	hint(116, 304, "A", HINT_A, "Continuer");
}

void ui_message(const char* title, const char* msg)
{
	const char *t = g_title, *m = g_text;
	g_title = title; g_text = msg;
	forget_buttons();
	do frame(draw_message); while (!(pressed() & (CONT_A | CONT_B | CONT_START)));
	forget_buttons();
	g_title = t; g_text = m;
}

static void draw_loading()
{
	header(NULL);
	text_center(FONT_SMALL, 320, 204, 0, C_DIM, "Ouverture du jeu…");
	text_center(FONT_BIG, 320, 232, 520, C_TEXT, g_title);
}

void ui_loading(const char* path)
{
	static char title[96];
	ui_rom_title(path, title, sizeof(title), NULL, 0);
	const bool over = g_over_game;
	g_title = title; g_over_game = false; g_fade = 1.0f;
	frame(draw_loading); frame(draw_loading);       /* deux fois : la premiere image n'est montree qu'a la suivante */
	g_over_game = over;
}

static void draw_busy()
{
	const float w = text_width(FONT_BIG, g_text) + 48.0f;
	panel(320 - w / 2.0f, 216, w, 48, 10, C_CARD);
	text_center(FONT_BIG, 320, 226, 0, C_TEXT, g_text);
}
void ui_busy(const char* s) { g_text = s; frame(draw_busy); frame(draw_busy); }

/* ------------------------------------------------------------------ par-dessus le jeu */
static void overlay_pill(float x, float y, const char* s, uint32 dot)
{
	const float fade = g_fade, z = g_z, left = dot ? 30.0f : 12.0f;
	g_fade = 1.0f; g_z = 50.0f;
	begin();
	const float w = text_width(FONT_SMALL, s) + left + 12.0f;
	if (x < 0) x = 320 - w / 2.0f;
	panel(x, y, w, 28, 10, 0xc8171d33u);
	if (dot) rect(x + 13, y + 10, 8, 8, dot);
	text(FONT_SMALL, x + left, y + 3, 0, C_TEXT, s);
	g_fade = fade; g_z = z;
}
/* tableau du diagnostic : 5 colonnes, puis des lignes de texte */
void ui_overlay_diag(const char* const* tab, int rows, const char* const* lines, int count)
{
	const float fade = g_fade, z = g_z, lh = 21.0f, x0 = 40.0f, y0 = 36.0f;
	static const float col[4] = { 250.0f, 316.0f, 382.0f, 460.0f };
	g_fade = 1.0f; g_z = 50.0f;
	begin();
	panel(x0 - 8, y0 - 4, 440, rows * lh + 8, 8, 0xc8101428u);
	for (int r = 0; r < rows; ++r)
	{
		const float y = y0 + r * lh;
		const uint32 c = r == 0 ? C_STAR : C_WHITE;
		text(FONT_SMALL, x0, y, 0, c, tab[r * 5]);
		for (int k = 0; k < 4; ++k) text_right(FONT_SMALL, col[k], y, c, tab[r * 5 + 1 + k]);
	}
	const float y1 = y0 + rows * lh + 14;
	panel(x0 - 8, y1 - 4, 576, count * lh + 8, 8, 0xc8101428u);
	for (int i = 0; i < count; ++i) text(FONT_SMALL, x0, y1 + i * lh, 560, i < 3 ? C_WHITE : C_STAR, lines[i]);
	g_fade = fade; g_z = z;
}
void ui_overlay_speed(const char* s) { overlay_pill(20, 440, s, 0); }
void ui_overlay_notice(const char* s, bool warn) { overlay_pill(-1, 24, s, warn ? 0xffe05040u : C_ACCENT); }

/* ------------------------------------------------------------------ reglages */
#define OPT_ROWS 6
#define OPT_H 42.0f
static const UiOption* g_opt;
static int g_opt_count, g_opt_sel, g_opt_top;
static float g_opt_y;

static void draw_options()
{
	float x, y, w;
	if (g_over_game) { panel(48, 48, 544, 372, 10, C_CARD); text(FONT_BIG, 80, 60, 0, C_TEXT, g_title); x = 64; y = 98; w = 512; }
	else { header(g_title); x = 60; y = 92; w = 520; }
	panel(x, y + g_opt_y, w - 14, 38, 10, C_ACCENT);
	for (int r = 0; r < OPT_ROWS && g_opt_top + r < g_opt_count; ++r)
	{
		const int i = g_opt_top + r;
		const UiOption& o = g_opt[i];
		const bool on = i == g_opt_sel;
		const float ry = y + (float) r * OPT_H;
		text(FONT_BIG, x + 16, ry + 5, 0, on ? C_WHITE : C_TEXT, o.name);
		if (!o.label) { text(FONT_BIG, x + w - 40, ry + 5, 0, on ? C_WHITE : C_DIM, ">"); continue; }
		int v = o.get();
		if (v < 0 || v >= o.count) v = 0;
		const float vw = text_width(FONT_BIG, o.label[v]);
		text(FONT_BIG, x + w - 48 - vw, ry + 5, 0, on ? C_WHITE : C_DIM, o.label[v]);
		if (on) { text(FONT_BIG, x + w - 68 - vw, ry + 5, 0, C_WHITE, "<"); text(FONT_BIG, x + w - 40, ry + 5, 0, C_WHITE, ">"); }
	}
	scrollbar(x + w - 3, y, OPT_ROWS * OPT_H - 4.0f, g_opt_top, OPT_ROWS, g_opt_count);
	const float hy = y + (g_opt_count < OPT_ROWS ? g_opt_count : OPT_ROWS) * OPT_H + 6.0f;
	rect(x + 16, hy, w - 32, 1, C_LINE);
	paragraph(FONT_SMALL, x + 16, hy + 8, w - 32, 21, 2, C_DIM, g_opt[g_opt_sel].help);
	x = hint(g_over_game ? 60 : 40, g_over_game ? 432 : 430, "A", HINT_A, g_opt[g_opt_sel].label ? "Changer" : "Ouvrir");
	hint(x, g_over_game ? 432 : 430, "B", HINT_B, "Retour");
}

void ui_options(const char* title, const UiOption* o, int count)
{
	/* un sous-ecran peut rappeler cette fonction */
	const char* old_title = g_title;
	const UiOption* old = g_opt;
	const int old_count = g_opt_count, old_sel = g_opt_sel, old_top = g_opt_top;
	const float old_y = g_opt_y;
	g_title = title; g_opt = o; g_opt_count = count; g_opt_sel = g_opt_top = 0; g_opt_y = 0;
	forget_buttons();
	for (;;)
	{
		frame(draw_options);
		const uint32 p = pressed();
		if (p & (CONT_B | CONT_START)) break;
		g_opt_sel = step_selection(g_opt_sel, count, p, 0);
		follow(g_opt_sel, OPT_ROWS, &g_opt_top);
		g_opt_y = approach(g_opt_y, (float) (g_opt_sel - g_opt_top) * OPT_H);
		const UiOption& c = o[g_opt_sel];
		if (!c.label) { if (p & CONT_A) { c.open(); forget_buttons(); } }
		else if (p & (CONT_DPAD_LEFT | CONT_DPAD_RIGHT | CONT_A))
			c.set((c.get() + ((p & CONT_DPAD_LEFT) ? c.count - 1 : 1)) % c.count);
	}
	forget_buttons();
	g_title = old_title; g_opt = old; g_opt_count = old_count; g_opt_sel = old_sel; g_opt_top = old_top; g_opt_y = old_y;
}

/* ------------------------------------------------------------------ a propos */
struct Line { const char *name, *value; };
static int g_page;
static float g_mhz;
static char g_mem[32], g_vram[32], g_cpu[40];

static void rows(const Line* l, int n)
{
	for (int i = 0; i < n; ++i)
	{
		const float y = 149 + (float) i * (n > 8 ? 28.5f : 30.0f);
		text(FONT_SMALL, 84, y, 0, C_DIM, l[i].name);
		text(FONT_SMALL, 236, y, 324, C_TEXT, l[i].value);
	}
}

static void draw_about()
{
	static const char* const tabs[] = { "Émulateur", "Console", "Commandes" };
	header("À propos");
	float x = 60;
	for (int i = 0; i < 3; ++i)
	{
		const float w = text_width(FONT_BIG, tabs[i]) + 32.0f;
		if (i == g_page) panel(x, 86, w, 36, 10, C_ACCENT);
		text(FONT_BIG, x + 16, 90, 0, i == g_page ? C_WHITE : C_DIM, tabs[i]);
		x += w + 8.0f;
	}
	panel(60, 134, 520, 284, 10, C_CARD);
	if (g_page == 0)
	{
		static const Line l[] = {
			{ "Version", "DaedalusDC " DAEDALUSDC_VERSION ", décembre 2026" },
			{ "Rôle", "Émulateur Nintendo 64 pour Dreamcast" },
			{ "Projet", "oreldes62-star/DaedalusDC (GitHub)" },
			{ "Base", "DaedalusDC R8, Simpson474 (2008)" },
			{ "Origine", "Daedalus PSP, StrmnNrmn" },
			{ "Son", "Azimer et StrmnNrmn (DaedalusX64)" },
			{ "Outils", "KallistiOS, zlib, Vorbis, police Inter" },
			{ "Licence", "GPL v2, code ouvert, aucun jeu fourni" },
		};
		rows(l, ARRAY_N(l));
	}
	else if (g_page == 1)
	{
		const int cable = vid_check_cable();
		const Line l[] = {
			{ "Processeur", g_cpu },
			{ "Traduction", "MIPS vers SH4 à la volée (recompileur)" },
			{ "Image", "PowerVR 2, 640 x 480" },
			{ "Son", "AICA, jusqu'à 23 notes sur la puce" },
			{ "Mémoire libre", g_mem },
			{ "Vidéo libre", g_vram },
			{ "Câble", cable == CT_VGA ? "VGA" : cable == CT_RGB ? "RVB (Péritel)" : "Composite" },
			{ "Carte mémoire", vmustate_available() ? "VMU présente" : "Aucune VMU" },
			{ "Carte SD", storage_is_sd() ? "Présente" : "Absente" },
		};
		rows(l, ARRAY_N(l));
	}
	else
	{
		static const Line l[] = {
			{ "L + R + Start", "Ouvre ce menu pendant le jeu" },
			{ "A, B, Start", "A, B, Start" },
			{ "X", "Z" },
			{ "L, R", "L, R" },
			{ "Croix", "Boutons C jaunes" },
			{ "Y + croix", "Croix de la Nintendo 64" },
			{ "Stick", "Stick" },
		};
		rows(l, ARRAY_N(l));
		text(FONT_SMALL, 84, 150 + 7.5f * 30.0f, 0, C_DIM, "Tout se change dans Réglages, Manette.");
	}
	x = hint(40, 430, "L R", 0, "Page");
	hint(x, 430, "B", HINT_B, "Retour");
}

extern "C" void* sbrk(ptrdiff_t);

void ui_about()
{
	const bool over = g_over_game;
	g_over_game = false;
	g_page = 0;
	/* l'image bat a 59,94 Hz quoi qu'il arrive ; les horloges du SH4, elles, suivent son acceleration */
	pvr_stats_t st;
	pvr_get_stats(&st);
	uint32 v0 = st.vbl_count;
	uint64 t0 = timer_us_gettime64();
	snprintf(g_cpu, sizeof(g_cpu), "SH4, mesure en cours…");
	forget_buttons();
	for (;;)
	{
		struct mallinfo mi = mallinfo();
		snprintf(g_mem, sizeof(g_mem), "%lu Ko sur %d Mo", (unsigned long) ((mi.fordblks + (_arch_mem_top - 0x10000u - (uint32) sbrk(0))) / 1024), DBL_MEM ? 32 : 16);
		snprintf(g_vram, sizeof(g_vram), "%lu Ko sur 8 Mo", (unsigned long) (pvr_mem_available() / 1024));
		frame(draw_about);
		pvr_get_stats(&st);
		if (st.vbl_count - v0 >= 60)
		{
			const uint64 t1 = timer_us_gettime64();
			const float us = (float) (uint32) (t1 - t0) / (float) (st.vbl_count - v0);
			g_mhz = 200.0f * us / 16683.3f;
			snprintf(g_cpu, sizeof(g_cpu), "SH4 à environ %d MHz", (int) (g_mhz + 0.5f));
			v0 = st.vbl_count; t0 = t1;
		}
		const uint32 p = pressed();
		if (p & (CONT_B | CONT_START)) break;
		if (p & (CONT_DPAD_RIGHT | BTN_R | CONT_A)) g_page = (g_page + 1) % 3;
		if (p & (CONT_DPAD_LEFT | BTN_L)) g_page = (g_page + 2) % 3;
	}
	forget_buttons();
	g_over_game = over;
}

/* ------------------------------------------------------------------ liste des jeux */
#define ROWS 8
#define ROW_H 40.0f
#define MAX_GAMES 1000
struct Game { char path[256], title[72], region[20]; uint32 size; bool fav; };
static Game* g_games = NULL;
static int g_count = 0, g_cap = 0;
static short g_view[MAX_GAMES];
static int g_shown = 0, g_filter = 0, g_sel = 0, g_top = 0;
static float g_bar = 0;
static bool g_running = false;
static char g_keep[256] = "";             /* jeu sur lequel revenir : le dernier choisi */
static const char* const filter_names[] = { "Tous les jeux", "Favoris", "Récents" };

void ui_rom_title(const char* path, char* title, int title_size, char* region, int region_size)
{
	char base[200];
	storage_rom_basename(path, base, sizeof(base));
	if (region && region_size) region[0] = 0;
	char* par = strstr(base, " (");
	if (par)
	{
		if (region)
		{
			snprintf(region, region_size, "%s", par + 2);
			char* end = strchr(region, ')');
			if (end) *end = 0;
		}
		*par = 0;
	}
	/* « Legend of Zelda, The - Ocarina » : l'article revient devant */
	char* the = strstr(base, ", The");
	if (the && (the[5] == 0 || the[5] == ' '))
	{
		*the = 0;
		snprintf(title, title_size, "The %s%s", base, the + 5);
	}
	else
		snprintf(title, title_size, "%s", base);
}

static bool is_rom(const char* name)
{
	const char* e = strrchr(name, '.');
	return e && (!stricmp(e, ".z64") || !stricmp(e, ".v64") || !stricmp(e, ".n64") || !stricmp(e, ".rom"));
}

static void scan(const char* dir, int depth)
{
	file_t fd = fs_open(dir, O_DIR | O_RDONLY);
	if (fd == FILEHND_INVALID) return;
	char sub[24][64];
	int subs = 0;
	const dirent_t* d;
	while ((d = fs_readdir(fd)))
	{
		if (d->name[0] == '.') continue;
		if (d->size == -1)
		{
			if (depth > 0 && subs < 24 && strlen(d->name) < sizeof(sub[0])) strcpy(sub[subs++], d->name);
			continue;
		}
		if (!is_rom(d->name) || g_count >= MAX_GAMES || strlen(dir) + strlen(d->name) + 2 > sizeof(g_games[0].path)) continue;
		if (g_count == g_cap)
		{
			Game* n = (Game*) realloc(g_games, (g_cap + 32) * sizeof(Game));
			if (!n) break;
			g_games = n; g_cap += 32;
		}
		Game* g = &g_games[g_count++];
		snprintf(g->path, sizeof(g->path), "%s/%s", dir, d->name);
		ui_rom_title(g->path, g->title, sizeof(g->title), g->region, sizeof(g->region));
		g->size = d->size;
		g->fav = gamedata_is_favorite(g->path);
	}
	fs_close(fd);
	for (int i = 0; i < subs; ++i)
	{
		char path[256];
		if (snprintf(path, sizeof(path), "%s/%s", dir, sub[i]) < (int) sizeof(path)) scan(path, depth - 1);
	}
}

static int by_title(const void* a, const void* b) { return strcasecmp(((const Game*) a)->title, ((const Game*) b)->title); }

/* refait la liste montree ; garde la selection si possible */
static void build_view()
{
	g_shown = 0;
	if (g_filter == 2)
	{
		for (int r = 0; r < gamedata_recent_count(); ++r)
			for (int i = 0; i < g_count; ++i)
				if (!strcmp(g_games[i].path, gamedata_recent(r))) { g_view[g_shown++] = i; break; }
	}
	else
		for (int i = 0; i < g_count; ++i)
			if (g_filter == 0 || g_games[i].fav) g_view[g_shown++] = i;
	g_sel = 0;
	for (int i = 0; i < g_shown; ++i)
		if (!strcmp(g_games[g_view[i]].path, g_keep)) g_sel = i;
	g_top = g_sel >= ROWS ? g_sel - ROWS + 1 : 0;
	g_bar = (float) (g_sel - g_top) * ROW_H;
}

static void draw_games()
{
	char s[80];
	snprintf(s, sizeof(s), "%s · %d", filter_names[g_filter], g_shown);
	header(s);
	if (!g_shown)
	{
		panel(60, 110, 520, 280, 10, C_CARD);
		if (g_filter)
		{
			text(FONT_BIG, 88, 132, 0, C_TEXT, g_filter == 1 ? "Aucun favori" : "Aucun jeu récent");
			paragraph(FONT_SMALL, 88, 172, 464, 24, 5, C_DIM, g_filter == 1 ? "Dans la liste de tous les jeux, appuyez sur Y pour ajouter le jeu choisi aux favoris."
				: "Les derniers jeux lancés apparaîtront ici.");
		}
		else
		{
			text(FONT_BIG, 88, 132, 0, C_TEXT, "Aucun jeu trouvé");
			paragraph(FONT_SMALL, 88, 172, 464, 24, 6, C_DIM, "Placez vos jeux dans le dossier « roms » du disque, directement ou dans des dossiers. Formats reconnus : Z64, V64 et N64, sans compression.");
			paragraph(FONT_SMALL, 88, 288, 464, 24, 3, C_DIM, "Pour changer de disque, insérez-le puis appuyez sur Y.");
		}
	}
	else
	{
		panel(40, 92 + g_bar, 360, ROW_H - 2.0f, 10, C_ACCENT);
		for (int r = 0; r < ROWS && g_top + r < g_shown; ++r)
		{
			const int i = g_top + r;
			const Game* g = &g_games[g_view[i]];
			text(FONT_BIG, 56, 92 + (float) r * ROW_H + 5, g->fav ? 300 : 328, i == g_sel ? C_WHITE : C_TEXT, g->title);
			if (g->fav) text(FONT_SMALL, 372, 92 + (float) r * ROW_H + 8, 0, i == g_sel ? C_WHITE : C_STAR, "★");
		}
		scrollbar(408, 92, ROWS * ROW_H - 2.0f, g_top, ROWS, g_shown);
		const Game* g = &g_games[g_view[g_sel]];
		panel(424, 92, 176, 318, 10, C_CARD);
		rect(432, 100, 160, 160, 0xff0d1122u);
		boxart_draw(432, 100, 160, 160, g_z + 0.1f);
		begin();
		paragraph(FONT_BIG, 436, 266, 152, 27, 3, C_TEXT, g->title);
		rect(436, 354, 152, 1, C_LINE);
		text(FONT_SMALL, 436, 361, 152, C_DIM, g->region[0] ? g->region : "Nintendo 64");
		snprintf(s, sizeof(s), "%lu Mo", (unsigned long) ((g->size + 524288u) / 1048576u));
		text(FONT_SMALL, 436, 382, 152, C_DIM, s);
	}
	float x = 40;
	if (g_shown) x = hint(x, 430, "A", HINT_A, "Jouer");
	if (g_running) x = hint(x, 430, "B", HINT_B, "Reprendre");
	x = hint(x, 430, "X", HINT_X, "Réglages");
	if (g_shown || !g_filter) x = hint(x, 430, "Y", HINT_Y, g_shown ? "Favori" : "Chercher");
	if (g_count) hint(x, 430, "L R", 0, "Listes");
}

static void draw_wait() { header(NULL); text_center(FONT_BIG, 320, 220, 0, C_TEXT, "Recherche des jeux…"); }

static void rescan(const char* dir)
{
	frame(draw_wait); frame(draw_wait);
	g_count = 0;
	scan(dir, 2);
	qsort(g_games, g_count, sizeof(Game), by_title);
	if (!g_keep[0] && gamedata_recent_count()) snprintf(g_keep, sizeof(g_keep), "%s", gamedata_recent(0));
	build_view();
}

void ui_free_list()
{
	free(g_games);
	g_games = NULL; g_count = g_cap = g_shown = 0;
}

extern void OpenSettings();               /* dc_main.cpp */

bool ui_choose_game(const char* dir, bool running, char* out, int out_size)
{
	const bool over = g_over_game;
	bool chosen = false;
	g_over_game = false; g_running = running;
	rescan(dir);
	if (g_filter && !g_shown) { g_filter = 0; build_view(); }
	forget_buttons();
	for (;;)
	{
		if (g_shown)
		{
			boxart_select(g_games[g_view[g_sel]].path);
			if (g_sel + 1 < g_shown) boxart_prefetch(g_games[g_view[g_sel + 1]].path);
			if (g_sel > 0) boxart_prefetch(g_games[g_view[g_sel - 1]].path);
		}
		else
			boxart_select(NULL);
		frame(draw_games);
		const uint32 p = pressed();
		if (g_running && (p & CONT_B)) break;
		if (p & CONT_X) { OpenSettings(); forget_buttons(); continue; }
		if (g_count && (p & (BTN_L | BTN_R)))
		{
			if (g_shown) snprintf(g_keep, sizeof(g_keep), "%s", g_games[g_view[g_sel]].path);
			g_filter = (g_filter + ((p & BTN_L) ? 2 : 1)) % 3;
			build_view();
			continue;
		}
		if ((p & CONT_Y) && !g_shown && !g_filter) { rescan(dir); forget_buttons(); continue; }
		if (!g_shown) continue;
		if (p & CONT_Y)
		{
			Game* g = &g_games[g_view[g_sel]];
			g->fav = gamedata_toggle_favorite(g->path);
			if (g_filter == 1) { const int s = g_sel; build_view(); g_sel = s < g_shown ? s : g_shown ? g_shown - 1 : 0; }
		}
		g_sel = step_selection(g_sel, g_shown, p, ROWS);
		follow(g_sel, ROWS, &g_top);
		g_bar = approach(g_bar, (float) (g_sel - g_top) * ROW_H);
		if (g_shown && (p & (CONT_A | CONT_START)))
		{
			snprintf(g_keep, sizeof(g_keep), "%s", g_games[g_view[g_sel]].path);
			snprintf(out, out_size, "%s", g_keep);
			chosen = true;
			break;
		}
	}
	forget_buttons();
	g_over_game = over;
	return chosen;
}

/* ------------------------------------------------------------------ menu en cours de jeu */
static const char* const pause_names[] = { "Reprendre", "Sauver l'état", "Charger un état", "Capture d'écran", "Réglages", "Écrire la sauvegarde", "Recommencer le jeu", "Liste des jeux" };
static uint8 g_items[8];
static int g_item_count, g_pause_sel, g_confirm;
static float g_pause_y;
static char g_pause_title[96];

static void draw_pause()
{
	const float h = 40.0f, ph = 74.0f + h * g_item_count, y = (450.0f - ph) / 2.0f;
	panel(150, y, 340, ph, 10, C_CARD);
	text(FONT_SMALL, 174, y + 14, 292, C_DIM, g_pause_title);
	rect(174, y + 44, 292, 1, C_LINE);
	panel(162, y + 58 + g_pause_y, 316, h - 2.0f, 10, C_ACCENT);
	for (int i = 0; i < g_item_count; ++i)
		text(FONT_BIG, 178, y + 63 + (float) i * h, 290, i == g_pause_sel ? C_WHITE : C_TEXT, g_confirm == i ? "Sûr ? A pour valider" : pause_names[g_items[i]]);
	float x = hint(174, y + ph + 10, "A", HINT_A, "Valider");
	hint(x, y + ph + 10, "B", HINT_B, "Reprendre");
}

UiPause ui_pause(const char* rom, bool sd)
{
	ui_rom_title(rom, g_pause_title, sizeof(g_pause_title), NULL, 0);
	g_item_count = 0;
	for (int i = 0; i < ARRAY_N(pause_names); ++i)
		if (i != UI_SCREENSHOT || sd) g_items[g_item_count++] = i;
	if (g_pause_sel >= g_item_count) g_pause_sel = 0;
	g_pause_y = (float) g_pause_sel * 40.0f; g_confirm = -1; g_over_game = true; g_fade = 1.0f;
	forget_buttons();
	for (;;)
	{
		frame(draw_pause);
		const uint32 p = pressed();
		const int sel = step_selection(g_pause_sel, g_item_count, p, 0);
		if (sel != g_pause_sel) { g_pause_sel = sel; g_confirm = -1; }
		g_pause_y = approach(g_pause_y, (float) g_pause_sel * 40.0f);
		int r = -1;
		if (p & (CONT_B | CONT_START)) r = UI_RESUME;
		else if (p & CONT_A)
		{
			r = g_items[g_pause_sel];
			if (r == UI_RESET && g_confirm != g_pause_sel) { g_confirm = g_pause_sel; continue; }      /* la partie en cours serait perdue */
		}
		if (r < 0) continue;
		if (r == UI_RESUME || r == UI_RESET || r == UI_LIST) { g_over_game = false; g_pause_sel = 0; }
		forget_buttons();
		return (UiPause) r;
	}
}

/* ------------------------------------------------------------------ etats */
static int g_slots, g_slot;
static bool g_slot_used[10];
static float g_slot_y;
static bool (*g_slot_thumb)(int, float, float, float, float);

static void draw_slots()
{
	char s[40];
	panel(48, 62, 544, 344, 10, C_CARD);
	text(FONT_BIG, 72, 74, 0, C_TEXT, g_title);
	panel(60, 112 + g_slot_y, 240, 30, 10, C_ACCENT);
	for (int i = 0; i < g_slots; ++i)
	{
		const uint32 c = i == g_slot ? C_WHITE : C_TEXT;
		snprintf(s, sizeof(s), "Emplacement %d", i + 1);
		text(FONT_SMALL, 74, 116 + (float) i * 31.0f, 0, c, s);
		text_right(FONT_SMALL, 286, 116 + (float) i * 31.0f, i == g_slot ? C_WHITE : C_DIM, g_slot_used[i] ? "occupé" : "vide");
	}
	rect(316, 116, 256, 192, 0xff0d1122u);
	const bool seen = g_slot_thumb(g_slot + 1, 316, 116, 256, 192);
	begin();
	if (!seen) text_center(FONT_SMALL, 444, 200, 0, C_DIM, g_slot_used[g_slot] ? "Aperçu indisponible" : "Vide");
	paragraph(FONT_SMALL, 316, 322, 256, 22, 3, C_DIM, storage_is_sd() ? "Gardé sur la carte SD." : "Sans carte SD, l'état est perdu à l'extinction de la console.");
	float x = hint(60, 418, "A", HINT_A, "Valider");
	hint(x, 418, "B", HINT_B, "Retour");
}

int ui_slots(const char* title, int slots, int current, bool (*used)(int), bool (*thumb)(int, float, float, float, float))
{
	g_title = title; g_slots = slots; g_slot = current - 1; g_slot_thumb = thumb;
	for (int i = 0; i < slots; ++i) g_slot_used[i] = used(i + 1);
	g_slot_y = (float) g_slot * 31.0f;
	forget_buttons();
	for (;;)
	{
		frame(draw_slots);
		const uint32 p = pressed();
		g_slot = step_selection(g_slot, slots, p, 0);
		g_slot_y = approach(g_slot_y, (float) g_slot * 31.0f);
		if (p & (CONT_B | CONT_START)) { forget_buttons(); return 0; }
		if (p & CONT_A) { forget_buttons(); return g_slot + 1; }
	}
}
