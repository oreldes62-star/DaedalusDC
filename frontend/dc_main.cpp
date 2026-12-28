/* DaedalusDC - Nintendo 64 emulator for the Sega Dreamcast.

   Frontend (themes, menu music, ROM list with box art, recent /
   favourites, in-game menu, save states, SD card / VMU storage) shared
   with DreamAdvance and snes-dc. The emulator core (daedalus/) is reached
   through Core/FrontDC.h and dcmain.cpp only. */

#include "dc_screen.h"
#include "dc_kos.h"
#include <sys/time.h>
#include <plx/font.h>
#include <vorbis/vorbisfile.h>
#include <math.h>
#include <ctype.h>
#include <malloc.h>
#include <zlib.h>
#include <stdarg.h>
#include <stddef.h>

#include "dc_menu.h"
#include "dc_utils.h"
#include "pvr_texture.h"
#include "XML.h"
#include "dc_controller.h"
#include "dc_file_browser.h"
#include "scherzo_snd_stream.h"
void HwVoices_Stop();
#include "utils.h"
#include "dc_storage.h"
#include "dc_gamedata.h"
#include "dc_vmustate.h"
#include "dc_boxart.h"
#include "n64_pad.h"

typedef unsigned char u8;
typedef unsigned long u32;
#include "Core/FrontDC.h"

bool Emu_Init();
bool Emu_Load(const char* path);
void Emu_Run();
void Emu_Stop();
void Emu_Service();
void Emu_Reset();
unsigned Emu_RomKey();
extern float gStatVIs;

KOS_INIT_FLAGS(INIT_DEFAULT);

#define SCREEN_WIDTH	640
#define SCREEN_HEIGHT	480
#define IN_GAME_COLOR	PVR_PACK_COLOR(1.0, 0.4, 0.4, 0.6)
#define COLOR_255_TO_FLOAT(base255)	(((float) base255) / ((float) 0xFF))

char rom_filename[0x200];
const char *progname = "DaedalusDC";

/* ---------------------------------------------------------------------
   Settings */

char theme_dir[0x100];
plx_font_t* fnt;
plx_fcxt_t* cxt;

DCMenu main_menu;
DCMenu options_menu;
DCMenu controller_menu;
DCMenu theme_menu;
DCFileBrowser rom_browser;

CPVRTexture background_texture;
CPVRTexture* rom_icon = NULL;
CPVRTexture* folder_icon = NULL;

int32 main_texture_index = -1;
int32 options_texture_index = -1;
int32 roms_texture_index = -1;
int32 controllers_texture_index = -1;
int32 theme_texture_index = -1;
int32 load_rom_texture_index = -1;

bool game_loaded = false;
static bool load_success = false;
static bool game_pending = false;  /* a new game was chosen: load it */
bool auto_save = true;
bool show_fps = false;
bool menu_music = true;
uint8 scanlines_level = 0;

/* global values kept aside while a game uses its own settings */
static bool game_override = false;
static GameSettings global_gs;

bool has_little = false;
float little_x = -1, little_y = -1, little_x2 = -1, little_y2 = -1;
bool in_main_menu_system = false;

static int boxart_x = 395, boxart_y = 80, boxart_w = 230, boxart_h = 300;
static bool boxart_enabled = true;
static int last_state_slot = 1;

static uint32 rom_crc = 0;     /* key for per-game data (VMU saves...) */

ScreenAdjustments screen_adjustments = {0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, 1.0f, 1.0f};

void ShowMsg(const char* str);
void InitTheme();
void ShowSplashIndex(int32 my_index, uint16 duration, uint16 fade_duration, void (*work_func)() = NULL);
void ShowSplash(const char* filename, uint16 duration, uint16 fade_duration, void (*work_func)() = NULL);

#define SETTINGS_VERSION 1
#define SETTINGS_FILE "daed64.cfg"

extern bool gAudioEco, gAudioLag, gAudioHalf;
extern bool gFrontBigSnd;
extern bool gJitSafe;
struct SDaedalusSettings
{
	uint16 version;
	char theme_dir[0x100];
	uint8 filter, skip, sound, dynarec, mempak;
	uint8 auto_save, show_fps, menu_music, scanlines, layout;
	uint8 buttons[PAD_BUTTONS];
	uint8 nofog;		/* 0 = brouillard PowerVR (defaut, compatible anciennes sauvegardes) */
	uint8 bigsnd;		/* 1 = grande reserve de son */
	uint8 jitsafe;		/* 1 = vidage complet du JIT au vidage du cache d'instructions (ancien comportement) */
	uint8 pad[12];
};

/* ---------------------------------------------------------------------
   Menu music (OGG in the theme folder) */

bool music_is_playing = false;
FILE* ogg_fp = NULL;
OggVorbis_File vf;
#define OGG_BUF_SIZE 65536
uint8 ogg_sound_buf[OGG_BUF_SIZE] __attribute__ ((aligned (32)));
uint8* pcm_ptr = ogg_sound_buf;
int32 pcm_count = 0;
int32 last_read = 0;
static int current_section;
void* interfaceGetSound(int samples_requested, int* samples_returned);

#define SD_THEME_PREFIX "SD: "
#define SD_ROOT "/sd/daedalusdc"

static const char* theme_root()
{
	static char root[0x180];
	size_t n = strlen(SD_THEME_PREFIX);
	if (strncmp(theme_dir, SD_THEME_PREFIX, n) == 0)
		snprintf(root, sizeof(root), SD_ROOT "/themes/%s", theme_dir + n);
	else
		snprintf(root, sizeof(root), "/cd/themes/%s", theme_dir);
	return root;
}

void StartMusic()
{
	if (music_is_playing || !menu_music)
		return;
	char ctemp[0x200];
	sprintf(ctemp, "%s/music.ogg", theme_root());
	ogg_fp = fopen(ctemp, "rb");
	if (!ogg_fp)
		return;
	if (ov_open(ogg_fp, &vf, NULL, 0) < 0)
	{
		fclose(ogg_fp);
		ogg_fp = NULL;
		return;
	}
	memset(ogg_sound_buf, 0, OGG_BUF_SIZE);
	pcm_count = 0;
	last_read = 0;
	pcm_ptr = ogg_sound_buf;
	vorbis_info* vi = ov_info(&vf, -1);
	scherzo_snd_stream_init(interfaceGetSound);
	scherzo_snd_stream_start(vi->rate, vi->channels - 1);
	music_is_playing = true;
}

void StopMusic()
{
	if (!music_is_playing)
		return;
	scherzo_snd_stream_stop();
	scherzo_snd_stream_shutdown();
	pcm_count = 0;
	last_read = 0;
	pcm_ptr = ogg_sound_buf;
	ov_clear(&vf);   /* closes ogg_fp */
	ogg_fp = NULL;
	music_is_playing = false;
}

void* interfaceGetSound(int samples_requested, int* samples_returned)
{
	if (samples_requested > OGG_BUF_SIZE)
		samples_requested = OGG_BUF_SIZE;
	if (last_read > 0)
	{
		pcm_count -= last_read;
		if (pcm_count < 0)
			pcm_count = 0;
		memmove(ogg_sound_buf, ogg_sound_buf + last_read, pcm_count);
		pcm_ptr = ogg_sound_buf + pcm_count;
	}
	long pcm_decoded = 0;
	while (pcm_count < samples_requested)
	{
		int room = OGG_BUF_SIZE - pcm_count;
		if (room > 4096)
			room = 4096;
		pcm_decoded = ov_read(&vf, (char*) pcm_ptr, room, 0, 2, 1, &current_section);
		if (pcm_decoded == 0)
		{
			if (ov_raw_seek(&vf, 0) >= 0)
				pcm_decoded = ov_read(&vf, (char*) pcm_ptr, room, 0, 2, 1, &current_section);
		}
		if (pcm_decoded <= 0)
			break;
		pcm_count += pcm_decoded;
		pcm_ptr += pcm_decoded;
	}
	*samples_returned = pcm_count > samples_requested ? samples_requested : pcm_count;
	last_read = *samples_returned;
	return *samples_returned ? ogg_sound_buf : NULL;
}

/* ---------------------------------------------------------------------
   Settings on the VMU */

bool FindFirstVMU(char* outPath)
{
	file_t fpd = fs_open("/vmu", O_DIR | O_RDONLY);
	if (fpd == FILEHND_INVALID)
		return false;
	const dirent_t* dirinfo;
	while ((dirinfo = fs_readdir(fpd)) && dirinfo->name[0] == '.')
		;
	bool ok = false;
	if (dirinfo)
	{
		sprintf(outPath, "/vmu/%s", dirinfo->name);
		ok = true;
	}
	fs_close(fpd);
	return ok;
}


static void fill_game_settings(GameSettings* g)
{
	g->skip = gFrontSkip;
	g->layout = pad_layout;
	g->filter = gFrontFilter;
}

static void use_game_settings(const GameSettings* g)
{
	gFrontSkip = g->skip <= 4 ? g->skip : 0;
	pad_layout = g->layout < PAD_LAYOUTS ? g->layout : 0;
	gFrontFilter = g->filter ? 1 : 0;
}

void SaveSettings()
{
	char vmu[64], path[128];
	if (!FindFirstVMU(vmu))
	{
		ShowMsg("No VMU found");
		return;
	}
	/* save the global values, not the ones of the running game */
	GameSettings g;
	if (game_override)
		g = global_gs;
	else
		fill_game_settings(&g);
	SDaedalusSettings s;
	memset(&s, 0, sizeof(s));
	s.version = SETTINGS_VERSION;
	strcpy(s.theme_dir, theme_dir);
	s.filter = g.filter; s.skip = g.skip; s.layout = g.layout;
	s.sound = !gFrontSound ? 0 : gAudioEco ? 2 : 1; s.bigsnd = gFrontBigSnd; s.jitsafe = gJitSafe; s.dynarec = gFrontDynarec; s.mempak = gFrontMempak;
	s.auto_save = auto_save; s.show_fps = show_fps; s.menu_music = menu_music;
	s.scanlines = scanlines_level;
	{ extern bool gHwFog; s.nofog = !gHwFog; }
	memcpy(s.buttons, pad_custom, PAD_BUTTONS);
	sprintf(path, "%s/" SETTINGS_FILE, vmu);
	FILE* fp = fopen(path, "wb");
	bool ok = fp && fwrite(&s, sizeof(s), 1, fp) == 1;
	if (fp)
		ok = fclose(fp) == 0 && ok;
	ShowMsg(ok ? "Settings saved to the VMU" : "Error writing settings on the VMU");
}

void LoadSettings()
{
	char vmu[64], path[128];
	if (!FindFirstVMU(vmu))
		return;
	sprintf(path, "%s/" SETTINGS_FILE, vmu);
	FILE* fp = fopen(path, "rb");
	if (!fp)
		return;
	SDaedalusSettings s;
	memset(&s, 0, sizeof(s));
	size_t n = fread(&s, 1, sizeof(s), fp);
	fclose(fp);
	if (s.version != SETTINGS_VERSION || n < sizeof(s))
		return;
	s.theme_dir[sizeof(s.theme_dir) - 1] = 0;
	strcpy(theme_dir, s.theme_dir);
	GameSettings g;
	g.filter = s.filter; g.skip = s.skip; g.layout = s.layout;
	use_game_settings(&g);
	gFrontSound = s.sound != 0; gAudioEco = s.sound == 2; gFrontBigSnd = s.bigsnd == 1; gJitSafe = false; gFrontDynarec = s.dynarec; gFrontMempak = s.mempak;
	auto_save = s.auto_save; show_fps = s.show_fps; menu_music = s.menu_music;
	scanlines_level = s.scanlines <= 3 ? s.scanlines : 0;
	{ extern bool gHwFog; gHwFog = !s.nofog; }
	for (int k = 0; k < PAD_BUTTONS; ++k)
		pad_custom[k] = s.buttons[k] < ACT_COUNT ? s.buttons[k] : ACT_NONE;
}

/* ---------------------------------------------------------------------
   Video: the core draws the game itself. When the menu opens, one frame
   is rendered into a texture (640x480 in 1024x512) shown behind it. */

static pvr_poly_hdr_t pic_hdr;

static bool have_picture() { return gFrontPicture && gFrontPictureOk; }

static void picture_alloc()
{
	gFrontPictureOk = false;
	if (gFrontPicture)
		return;
	gFrontPicture = pvr_mem_malloc(1024 * 480 * 2);
	if (!gFrontPicture)
	{
		/* the textures of the game fill the video memory: they will be
		   loaded again when needed */
		Core_FreeTextures();
		gFrontPicture = pvr_mem_malloc(1024 * 480 * 2);
	}
	if (!gFrontPicture)
		return;
	pvr_poly_cxt_t c;
	pvr_poly_cxt_txr(&c, PVR_LIST_TR_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED, 1024, 512, (pvr_ptr_t) gFrontPicture, PVR_FILTER_BILINEAR);
	c.gen.culling = PVR_CULLING_NONE;
	pvr_poly_compile(&pic_hdr, &c);
}

static void picture_free()
{
	if (gFrontPicture)
	{
		pvr_wait_ready();
		pvr_mem_free((pvr_ptr_t) gFrontPicture);
	}
	gFrontPicture = NULL;
	gFrontPictureOk = false;
}

static void commit_quad(pvr_poly_hdr_t* hdr, float x1, float y1, float x2, float y2, uint32 color, float z, float u2, float v2)
{
	pvr_vertex_t v;
	pvr_prim(hdr, sizeof(pvr_poly_hdr_t));
	v.argb = color; v.oargb = 0; v.z = z;
	v.flags = PVR_CMD_VERTEX; v.x = x1; v.y = y2; v.u = 0; v.v = v2; pvr_prim(&v, sizeof(v));
	v.x = x1; v.y = y1; v.u = 0; v.v = 0; pvr_prim(&v, sizeof(v));
	v.x = x2; v.y = y2; v.u = u2; v.v = v2; pvr_prim(&v, sizeof(v));
	v.flags = PVR_CMD_VERTEX_EOL; v.x = x2; v.y = y1; v.u = u2; v.v = 0; pvr_prim(&v, sizeof(v));
}

static void draw_picture(float x1, float y1, float x2, float y2, uint32 color, float z)
{
	commit_quad(&pic_hdr, x1, y1, x2, y2, color, z, 640.0f / 1024.0f, 480.0f / 512.0f);
}

/* Scanlines: translucent quad with a tiny repeating texture */
static pvr_ptr_t scan_tex = NULL;
static pvr_poly_hdr_t scan_hdr;

static void scanlines_draw()
{
	if (!scanlines_level)
		return;
	if (!scan_tex)
	{
		scan_tex = pvr_mem_malloc(8 * 8 * 2);
		if (!scan_tex)
			return;
		uint16 px[64];
		for (int y = 0; y < 8; ++y)
			for (int x = 0; x < 8; ++x)
				px[y * 8 + x] = (y & 1) ? 0xf000 : 0x0000;
		pvr_txr_load_ex(px, scan_tex, 8, 8, PVR_TXRLOAD_16BPP);
		pvr_poly_cxt_t c;
		pvr_poly_cxt_txr(&c, PVR_LIST_TR_POLY, PVR_TXRFMT_ARGB4444, 8, 8, scan_tex, PVR_FILTER_NONE);
		c.gen.culling = PVR_CULLING_NONE;
		c.txr.env = PVR_TXRENV_MODULATEALPHA;
		c.txr.uv_clamp = PVR_UVCLAMP_NONE;
		pvr_poly_compile(&scan_hdr, &c);
	}
	static const uint8 alpha[4] = { 0, 0x50, 0x80, 0xb8 };
	commit_quad(&scan_hdr, 0, 0, 640, 480, ((uint32) alpha[scanlines_level & 3] << 24) | 0xffffff, 40.0f, 1.0f, 60.0f);
}

/* FPS counter: pictures drawn, speed of the emulated console, sound on time */
static uint32 fps_drawn = 0, fps_vis = 0;
static uint32 fps_snd_req = 0, fps_snd_under = 0, fps_snd_gaps = 0;
static uint64 fps_window_start = 0;
static char fps_text[64] = "";

static void fps_update()
{
	++fps_vis;
	uint64 now = timer_ms_gettime64();
	if (fps_window_start == 0)
		fps_window_start = now;
	uint64 elapsed = now - fps_window_start;
	if (elapsed < 1000)
		return;
	unsigned shown = (unsigned) (fps_drawn * 1000ull / elapsed);
	unsigned speed = (unsigned) ((uint64) fps_vis * Core_VIPeriodUs() / (elapsed * 10));
	unsigned snd = fps_snd_req ? (unsigned) (100ull * (fps_snd_req - fps_snd_under) / fps_snd_req) : 0;
	sprintf(fps_text, "%u fps  speed %u%%  snd %u%%", shown, speed, snd);
#ifdef DC_STAT
	printf("[FPS] %s lag=%lu trous=%lu eco=%d\n", fps_text, (unsigned long) gFrontLagUs, (unsigned long) fps_snd_gaps, (int) gAudioLag);
#endif
	fps_snd_req = fps_snd_under = 0; fps_snd_gaps = 0;
	fps_drawn = fps_vis = 0;
	fps_window_start = now;
}

/* Short message over the game (top left), for a few seconds */
static char toast_text[64] = "";
static uint64 toast_until = 0;

static void toast(const char* msg, uint32 ms = 2500)
{
	snprintf(toast_text, sizeof(toast_text), "%s", msg);
	toast_until = timer_ms_gettime64() + ms;
}

static void overlay_text(const char* msg, float y, uint32 color)
{
	float oldsize = cxt->size;
	cxt->size = 24.0f;
	point_t pos;
	pos.x = 24; pos.y = y; pos.z = 50;
	DrawStringWithBorder(msg, cxt, pos, color, PVR_PACK_COLOR(1.0f, 0, 0, 0));
	cxt->size = oldsize;
}

/* called by the renderer at the end of each frame, TR list open */
void Front_Overlay()
{
	++fps_drawn;
	scanlines_draw();
	if (show_fps && fps_text[0])
		overlay_text(fps_text, 460, 0xffffff00);
	if (toast_text[0] && timer_ms_gettime64() < toast_until)
		overlay_text(toast_text, 44, 0xffffffff);
}

/* Frameskip. The game is told that the picture is done, but nothing is
   drawn: its logic and sound keep their speed. */
static bool skip_decide()
{
#ifdef DC_HASH
	{ static int k; return ++k % 3 != 0; }		// saut fixe : empreintes independantes de la vitesse
#endif
	static uint32 count = 0, in_row = 0;
	if (gFrontSkip == 2 || gFrontSkip == 3)
		return (count++ % gFrontSkip) != 0;
	if (gFrontSkip == 1)
		return false;
	{ extern bool gKeepFrame; if (gKeepFrame) return false; }	/* image conservee : rien ne doit manquer */
	if (gFrontSkip == 4)
	{
		/* Regulier : rythme fixe (0, 1 sur 2, 2 sur 3), change seulement apres un
		   retard (ou une avance) qui dure, pour un mouvement sans a-coups */
		static uint32 cadence = 0, phase = 0, late = 0, early = 0;
		const uint32 vi = Core_VIPeriodUs();
		if (gFrontLagUs > vi * 2) { ++late; early = 0; }
		else if (gFrontLagUs < vi / 2) { ++early; late = 0; }
		else { late = early = 0; }
		if (late > 20 && cadence < 1) { ++cadence; late = 0; phase = 0; }	/* au plus 1 sur 2 : sauter plus ne rattrape pas un retard du processeur */
		if (early > 90 && cadence > 0) { --cadence; early = 0; phase = 0; }
		bool skip = (phase % (cadence + 1)) != 0;
		++phase;
		return skip;
	}
#ifndef DC_SKIPMAX
#define DC_SKIPMAX 2
#endif
	// Retard leger : 1 image sautee sur 2 ; gros retard : jusqu'a DC_SKIPMAX d'affilee
	uint32 max_row = gFrontLagUs > Core_VIPeriodUs() * 4 ? DC_SKIPMAX : 1;
	if (gFrontLagUs > Core_VIPeriodUs() * 3 / 2 && in_row < max_row)
	{
		++in_row;
		return true;
	}
	in_row = 0;
	return false;
}

bool Front_SkipFrame()
{
	const bool skip = skip_decide();
#ifdef DC_HASH
	return skip;
#endif
#ifndef DC_NOAUDIOLAG
	/* Son allege des que des images sautent souvent, et garde tant qu'il en saute : le remettre
	   au premier repit ferait rechuter le jeu aussitot. Retour au son complet apres "hold" images
	   avec moins d'un saut sur 15, de plus en plus long si le jeu rechute juste apres. */
	{
		static int32 score = 0; static uint32 calm = 0, hold = 200, since_off = 100000;
		if ((skip && gFrontSkip == 0) || gFrontLagUs > Core_VIPeriodUs() * 2) { calm = calm > 15 ? calm - 15 : 0; score += 3; if (score > 40) score = 40; }
		else { ++calm; if (score > 0) --score; }
		if (since_off < 100000) ++since_off;
		if (score > 12 && !gAudioLag)
		{
			gAudioLag = true;
			hold = since_off < 600 ? (hold < 1600 ? hold * 2 : hold) : 200;
		}
		if (score > 24) gAudioHalf = true;
		if (calm > hold && gAudioLag) { gAudioLag = gAudioHalf = false; since_off = 0; }
	}
#endif
	return skip;
}

/* ---------------------------------------------------------------------
   Sound: the core pushes the N64 audio buffers into a ring that the AICA
   stream reads, at the sample rate of the game. A small thread keeps the
   AICA buffer filled while the emulator works. */

#define SND_RING_FRAMES 16384
static uint32* snd_ring = NULL;            /* L | R << 16, as the AICA wants */
static volatile uint32 snd_wr = 0, snd_rd = 0;
#define SND_OUT_FRAMES 4096
static uint32 snd_out[SND_OUT_FRAMES] __attribute__ ((aligned (32)));
static int snd_last_l = 0, snd_last_r = 0;
static bool snd_priming = true;
static volatile bool snd_thread_run = false;
static kthread_t* snd_thread = NULL;
static int snd_rate = 0;                   /* 0: stopped */

static volatile uint32 snd_loud = 0;		/* fin du dernier morceau non muet */
static inline uint32 snd_level() { return snd_wr - snd_rd; }

void Front_AudioPush(const u32* samples, u32 count)
{
	if (!snd_rate)
		return;
	uint32 room = SND_RING_FRAMES - snd_level();
	if (count > room)
		count = room;
	uint32 w = snd_wr;
	for (u32 k = 0; k < count; ++k)
	{
		uint32 s = samples[k];
		snd_ring[(w + k) & (SND_RING_FRAMES - 1)] = (s >> 16) | (s << 16);
	}
	{ uint32 o = 0; for (uint32 k = 0; k < count; ++k) o |= snd_ring[(w + k) & (SND_RING_FRAMES - 1)]; if (o) snd_loud = w + count; }
	snd_wr = w + count;
	/* Le flux AICA est rempli ici, par le fil principal : sous KOS 2.x le
	   PowerVR garde le verrou des store queues pendant toute une liste, un
	   fil a part restait bloque pendant le rendu (son hache, reveils couteux).
	   Le verrou est recursif et sq_unlock restaure l'adresse du TA. */
	scherzo_snd_stream_poll();
}

bool gFrontBigSnd = false;
static uint32 snd_step = 65536, snd_frac = 0;	/* pas de lecture (16.16) : < 1 etire le son */
static inline uint32 snd_lerp(uint32 a, uint32 b, uint32 f)	/* f sur 8 bits */
{
	int al = (int16) a, ar = (int16) (a >> 16), bl = (int16) b, br = (int16) (b >> 16);
	int l = al + (((bl - al) * (int) f) >> 8), r = ar + (((br - ar) * (int) f) >> 8);
	return (uint16) l | ((uint32) (uint16) r << 16);
}

static void* game_get_sound(int bytes_requested, int* bytes_returned)
{
	int frames = bytes_requested / 4;
	if (frames > SND_OUT_FRAMES)
		frames = SND_OUT_FRAMES;
	uint32 target = gFrontBigSnd ? snd_rate / 8 : snd_rate / 20;	/* 125 ms ou 50 ms */
	if (snd_level() > 4 * target + (uint32) frames)
		{ snd_rd = snd_wr - (target + frames); snd_frac = 0; }   /* too late: catch up */
	int avail = (int) snd_level();
	if (snd_priming && avail < (int) target)
		avail = 0;
	else
		snd_priming = false;
	int n = 0;
#ifndef DC_NOSTRETCH
	/* Jeu trop lent : plutot que des trous de silence, le son est lu un peu plus
	   lentement (jusqu'a -12 %) selon le remplissage du tampon */
	{
		int lvl = avail;
		int32 want = 65536 + (int32) ((int64) (lvl - (int) target * 2) * 8000 / (int) target);
		if (want < 55705) want = 55705;		/* 0,85 */
		if (want > 66847) want = 66847;		/* 1,02 : rattrape doucement */
		snd_step += (want - (int32) snd_step) / 8;
		uint32 r = snd_rd, f = snd_frac;
		if (avail > 0 && (int32) (snd_loud - r) <= 0)		/* tout est muet (notes sur la puce) */
		{
			int m = (int) ((((int64) (avail - 1) << 16) - f) / snd_step);
			if (m > frames) m = frames;
			if (m > 0) { memset(snd_out, 0, m * 4); n = m; f += m * snd_step; }
		}
		else while (n < frames && avail > 0)
		{
			uint32 i = f >> 16;
			if ((int) i + 1 >= avail) break;
			snd_out[n++] = snd_lerp(snd_ring[(r + i) & (SND_RING_FRAMES - 1)], snd_ring[(r + i + 1) & (SND_RING_FRAMES - 1)], (f >> 8) & 255);
			f += snd_step;
		}
		snd_rd = r + (f >> 16);
		snd_frac = f & 0xFFFF;
	}
#else
	n = avail < frames ? avail : frames;
	{
		uint32 r = snd_rd;
		for (int k = 0; k < n; ++k)
			snd_out[k] = snd_ring[(r + k) & (SND_RING_FRAMES - 1)];
		snd_rd = r + n;
	}
#endif
	if (n > 0)
	{
		snd_last_l = (int16) snd_out[n - 1];
		snd_last_r = (int16) (snd_out[n - 1] >> 16);
	}
	fps_snd_req += frames;
	if (n < frames)
	{
		if (!snd_priming) ++fps_snd_gaps;
		fps_snd_under += frames - n;
		snd_priming = true;
	}
	for (int k = n; k < frames; ++k)       /* ran dry: fade out, no click */
	{
		snd_last_l = snd_last_l * 250 / 256;
		snd_last_r = snd_last_r * 250 / 256;
		snd_out[k] = (uint16) snd_last_l | ((uint32) (uint16) snd_last_r << 16);
	}
	*bytes_returned = frames * 4;
	return snd_out;
}

static void* snd_thread_fn(void*) __attribute__((unused));
static void* snd_thread_fn(void*)
{
	while (snd_thread_run)
	{
		scherzo_snd_stream_poll();
		thd_sleep(4);
	}
	return NULL;
}

static void game_sound_start()
{
	if (snd_rate || !gFrontSound)
		return;
	if (!snd_ring)
		snd_ring = (uint32*) malloc(SND_RING_FRAMES * 4);
	if (!snd_ring)
		return;
	snd_wr = snd_rd = 0;
	snd_last_l = snd_last_r = 0;
	snd_priming = true;
	scherzo_snd_stream_init(game_get_sound);
	snd_rate = gFrontAudioRate;
	scherzo_snd_stream_start(snd_rate, 1);
	/* plus de fil son : voir Front_AudioPush() */
	snd_thread_run = false;
	snd_thread = NULL;
}

static void game_sound_stop()
{
	if (!snd_rate)
		return;
	if (snd_thread)
	{
		snd_thread_run = false;
		thd_join(snd_thread, NULL);
		snd_thread = NULL;
	}
	HwVoices_Stop();
	scherzo_snd_stream_stop();
	scherzo_snd_stream_shutdown();
	snd_rate = 0;
}

/* ---------------------------------------------------------------------
   Game saves (EEPROM, SRAM, Controller Pak).
   SD card: <root>/saves/<game>.eep / .sra / .mpk (raw, like other
   emulators). No SD card: the first VMU, compressed. */

static const char* save_ext[SAVE_KINDS] = { "eep", "sra", "mpk", "fla" };
static uint32 save_sum[SAVE_KINDS];
static volatile uint32 save_dirty = 0;
static uint64 save_time = 0;

static void save_path(int kind, char* out, size_t out_size)
{
	char base[200], name[240];
	storage_rom_basename(rom_filename, base, sizeof(base));
	snprintf(name, sizeof(name), "%s.%s", base, save_ext[kind]);
	storage_path(out, out_size, "saves", name);
}

/* gzip in memory; both return the size, 0 on failure */
static uint32 gz_pack(const void* in, uint32 n, uint8* out, uint32 cap)
{
	z_stream z;
	memset(&z, 0, sizeof(z));
	if (deflateInit2(&z, 9, Z_DEFLATED, 13 + 16, 5, Z_DEFAULT_STRATEGY) != Z_OK)
		return 0;
	z.next_in = (Bytef*) in; z.avail_in = n;
	z.next_out = out; z.avail_out = cap;
	int r = deflate(&z, Z_FINISH);
	uint32 len = z.total_out;
	deflateEnd(&z);
	return r == Z_STREAM_END ? len : 0;
}

static uint32 gz_unpack(const void* in, uint32 n, uint8* out, uint32 cap)
{
	z_stream z;
	memset(&z, 0, sizeof(z));
	if (inflateInit2(&z, 15 + 32) != Z_OK)
		return 0;
	z.next_in = (Bytef*) in; z.avail_in = n;
	z.next_out = out; z.avail_out = cap;
	int r = inflate(&z, Z_FINISH);
	uint32 len = z.total_out;
	inflateEnd(&z);
	return r == Z_STREAM_END ? len : 0;
}

void Front_SaveChanged(int kind)
{
	save_dirty |= 1 << kind;
	save_time = timer_ms_gettime64();
}

/* called by the core when the cartridge memory is first needed */
bool Front_LoadSave(int kind, u8* data, u32 size)
{
	bool ok = false;
	rom_crc = Emu_RomKey();
	if (storage_is_sd())
	{
		char path[0x200];
		save_path(kind, path, sizeof(path));
		FILE* fp = fopen(path, "rb");
		if (fp)
		{
			ok = fread(data, 1, size, fp) == size;
			fclose(fp);
		}
	}
	if (!ok && vmustate_exists(rom_crc, kind))
	{
		uint8* pack = (uint8*) malloc(size + 1024);
		int n = pack ? vmustate_load_mem(rom_crc, kind, pack, size + 1024) : -1;
		ok = n > 0 && gz_unpack(pack, n, data, size) == size;
		free(pack);
	}
#ifdef DC_STAT
	printf("[SAVE] load kind=%d ok=%d first=%02x%02x%02x%02x\n", kind, ok, data[0], data[1], data[2], data[3]);
#endif
	save_sum[kind] = ok ? crc32(0L, data, size) : 0;
	return ok;
}

/* 1: written, 0: nothing new, -1: failed */
static int write_save(int kind, bool force)
{
	uint32 n = Core_SaveSize(kind);
	if (!n)
		return 0;
	Core_EnsureFree(n * 2 + 256 * 1024);	/* memoire pleine : la compression echouait et la partie n'etait pas sauvee */
	uint8* buf = (uint8*) malloc(n * 2 + 1024);
	if (!buf)
		return -1;
	Core_GetSave(kind, buf);
	uint32 sum = crc32(0L, buf, n);
	bool ok = true;
	if (!force && sum == save_sum[kind])
	{
		free(buf);
		return 0;
	}
	char base[200];
	storage_rom_basename(rom_filename, base, sizeof(base));
	if (storage_is_sd())
	{
		char path[0x200];
		save_path(kind, path, sizeof(path));
		FILE* fp = fopen(path, "wb");
		ok = fp && fwrite(buf, 1, n, fp) == n;
		if (fp)
			ok = fclose(fp) == 0 && ok;
		storage_sync();
	}
	else
	{
		uint32 len = gz_pack(buf, n, buf + n, n + 1024);
#ifdef DC_SAVELOG
		printf("[SAVE] kind=%d taille=%lu compresse=%lu\n", kind, n, len);
#endif
		ok = len && vmustate_available() && vmustate_save_mem(buf + n, len, rom_crc, kind, base);
	}
	free(buf);
	if (ok)
		save_sum[kind] = sum;
	return ok ? 1 : -1;
}

static bool warned_once = false;
/* writes what changed; the message goes over the game */
static void flush_saves()
{
	if (!game_loaded || !save_dirty)
		return;
	uint32 d = save_dirty;
	save_dirty = 0;
	int done = 0;
	for (int k = 0; k < SAVE_KINDS; ++k)
		if (d & (1 << k))
		{
			int r = write_save(k, false);
			if (r < 0) done = -1;
			else if (r > 0 && done == 0) done = 1;
		}
	if (done > 0)
		toast(storage_is_sd() ? "Game saved (SD card)" : "Game saved (VMU)");
	else if (done < 0)
	{
		/* Une seule fois par partie : le jeu reecrit souvent sa sauvegarde */
		if (!warned_once)
			toast(storage_is_sd() || vmustate_available() ? "Game NOT saved: VMU full?" : "Game NOT saved: no VMU", 6000);
		warned_once = true;
	}
#ifdef DC_STAT
	printf("[SAVE] dirty=%lx result=%d\n", (unsigned long) d, done);
#endif
}

/* ---------------------------------------------------------------------
   Save states (about 4.3 MB, compressed while written): SD card. Without
   one, a single state is kept in memory until the power is off. */

#define THUMB_W 160
#define THUMB_H 120
#define CHUNK 65536
static uint8* mem_state[64];
static uint32 mem_state_size = 0, mem_state_crc = 0;

static void mem_state_free()
{
	for (int i = 0; i < 64; ++i)
	{
		free(mem_state[i]);
		mem_state[i] = NULL;
	}
	mem_state_size = 0;
}

struct StateStream
{
	z_stream z;
	FILE* fp;              /* NULL: mem_state */
	uint8* buf;            /* CHUNK bytes, file only */
	uint32 pos;            /* bytes written / read in memory */
};

static bool state_out_full(StateStream* s)      /* output chunk done */
{
	uint32 n = s->z.next_out ? CHUNK - s->z.avail_out : 0;
	if (s->fp)
	{
		if (n && fwrite(s->buf, 1, n, s->fp) != n)
			return false;
		s->z.next_out = s->buf;
	}
	else
	{
		s->pos += n;
		if (n == CHUNK || s->z.next_out == NULL)
		{
			uint32 k = s->pos / CHUNK;
			/* leave some memory to the game */
			if (k >= 64 || !(mem_state[k] = (uint8*) malloc(CHUNK)))
				return false;
			s->z.next_out = mem_state[k];
		}
		else
			return true;
	}
	s->z.avail_out = CHUNK;
	return true;
}

static bool state_wr(void* ctx, void* data, u32 size)
{
	StateStream* s = (StateStream*) ctx;
	s->z.next_in = (Bytef*) data;
	s->z.avail_in = size;
	while (s->z.avail_in)
	{
		if (deflate(&s->z, Z_NO_FLUSH) != Z_OK)
			return false;
		if (!s->z.avail_out && !state_out_full(s))
			return false;
	}
	return true;
}

static bool state_rd(void* ctx, void* data, u32 size)
{
	StateStream* s = (StateStream*) ctx;
	s->z.next_out = (Bytef*) data;
	s->z.avail_out = size;
	while (s->z.avail_out)
	{
		if (!s->z.avail_in)
		{
			uint32 n;
			if (s->fp)
			{
				n = fread(s->buf, 1, CHUNK, s->fp);
				s->z.next_in = s->buf;
			}
			else
			{
				n = mem_state_size - s->pos;
				if (n > CHUNK)
					n = CHUNK;
				s->z.next_in = mem_state[s->pos / CHUNK];
				s->pos += n;
			}
			if (!n)
				return false;
			s->z.avail_in = n;
		}
		int r = inflate(&s->z, Z_NO_FLUSH);
		if (r != Z_OK && !(r == Z_STREAM_END && !s->z.avail_out))
			return false;
	}
	return true;
}

static void state_path(int slot, char* out, size_t out_size)
{
	char base[200], name[240];
	storage_rom_basename(rom_filename, base, sizeof(base));
	snprintf(name, sizeof(name), "%s.st%d", base, slot);
	storage_path(out, out_size, "states", name);
}

static bool slot_used(int k)
{
	if (!storage_is_sd())
		return k == 1 && mem_state_size && mem_state_crc == rom_crc;
	char path[0x200];
	state_path(k, path, sizeof(path));
	return storage_file_exists(path);
}

/* one line in the middle of the screen while something long runs */
static void ShowBusy(const char* str)
{
	float l, u, r, d;
	plx_fcxt_str_metrics(cxt, str, &l, &u, &r, &d);
	point_t pos;
	pos.x = (640.0f - r) / 2; pos.y = 250; pos.z = 45;
	for (int k = 0; k < 2; ++k)
	{
		pvr_wait_ready();
		pvr_scene_begin();
		pvr_list_begin(PVR_LIST_TR_POLY);
		if (have_picture())
			draw_picture(0, 0, 640, 480, 0xff606070, 1.0f);
		DrawStringWithBorder(str, cxt, pos, 0xffffffff, PVR_PACK_COLOR(1.0f, 0, 0, 0));
		pvr_list_finish();
		pvr_scene_finish();
	}
}

/* average of 4x4 pixels of the picture in video memory */
static void make_thumb(uint16* out)
{
	const volatile uint16* t = (const volatile uint16*) gFrontPicture;
	for (int y = 0; y < THUMB_H; ++y)
		for (int x = 0; x < THUMB_W; ++x)
		{
			uint32 r = 0, g = 0, b = 0;
			for (int k = 0; k < 4; ++k)
			{
				uint16 c = have_picture() ? t[(y * 4 + (k & 2)) * 1024 + x * 4 + (k & 1) * 2] : 0;
				r += c >> 11; g += (c >> 5) & 63; b += c & 31;
			}
			*out++ = ((r >> 2) << 11) | ((g >> 2) << 5) | (b >> 2);
		}
}

static bool state_save(int slot)
{
	char path[0x200], msg[64];
	bool sd = storage_is_sd();
	ShowBusy("Saving state...");
	StateStream s;
	memset(&s, 0, sizeof(s));
	bool ok = true;
	if (sd)
	{
		state_path(slot, path, sizeof(path));
		s.fp = fopen(path, "wb");
		s.buf = (uint8*) malloc(CHUNK);
		ok = s.fp && s.buf;
	}
	else
		mem_state_free();
	uint16* thumb = (uint16*) malloc(THUMB_W * THUMB_H * 2);
	bool z = ok && thumb && deflateInit2(&s.z, 1, Z_DEFLATED, 15, 8, Z_DEFAULT_STRATEGY) == Z_OK;
	ok = z && state_out_full(&s);
	if (ok)
	{
		make_thumb(thumb);
		ok = state_wr(&s, thumb, THUMB_W * THUMB_H * 2) && Core_StateSave(state_wr, &s);
		while (ok)
		{
			int r = deflate(&s.z, Z_FINISH);
			if (r == Z_STREAM_END)
			{
				if (sd)
					ok = state_out_full(&s);
				else
				{
					mem_state_size = s.pos + CHUNK - s.z.avail_out;
					mem_state_crc = rom_crc;
				}
				break;
			}
			ok = (r == Z_OK) && state_out_full(&s);
		}
	}
	if (z)
		deflateEnd(&s.z);
	free(thumb);
	free(s.buf);
	if (s.fp)
		ok = fclose(s.fp) == 0 && ok;
	if (sd)
	{
		if (!ok)
			remove(path);
		storage_sync();
	}
	else if (!ok)
		mem_state_free();
#ifdef DC_STAT
	printf("[STATE] save ok=%d mem=%lu\n", ok, (unsigned long) mem_state_size);
#endif
	if (ok)
	{
		if (sd) sprintf(msg, "State %i saved (SD card)", slot);
		else strcpy(msg, "State kept until power off");
		toast(msg, 3500);
	}
	else
		ShowMsg(sd ? "Could not write the state" : "Not enough memory for the state");
	return ok;
}

/* thumb only when out != NULL, otherwise the whole state */
static bool state_read(int slot, uint16* out)
{
	StateStream s;
	memset(&s, 0, sizeof(s));
	if (storage_is_sd())
	{
		char path[0x200];
		state_path(slot, path, sizeof(path));
		s.fp = fopen(path, "rb");
		s.buf = (uint8*) malloc(CHUNK);
		if (!s.fp || !s.buf)
		{
			if (s.fp)
				fclose(s.fp);
			free(s.buf);
			return false;
		}
	}
	uint16* thumb = out ? out : (uint16*) malloc(THUMB_W * THUMB_H * 2);
	bool ok = false;
	if (thumb && inflateInit(&s.z) == Z_OK)
	{
		ok = state_rd(&s, thumb, THUMB_W * THUMB_H * 2);
		if (ok && !out)
			ok = Core_StateLoad(state_rd, &s);
		inflateEnd(&s.z);
	}
	if (!out)
		free(thumb);
	free(s.buf);
	if (s.fp)
		fclose(s.fp);
	return ok;
}

static bool state_load(int slot)
{
	gStateTouched = false;
	if (!slot_used(slot))
	{
		ShowMsg("This slot is empty");
		return false;
	}
	ShowBusy("Loading state...");
	bool ok = state_read(slot, NULL);
#ifdef DC_STAT
	printf("[STATE] load ok=%d\n", ok);
#endif
	if (ok)
		toast("State loaded");
	else if (gStateTouched)
	{
		/* the memory of the game is half replaced: start it again */
		ShowMsg("Damaged state: the game restarts");
		Emu_Reset();
	}
	else
	{
		ShowMsg("This state cannot be read");
		return false;
	}
	return true;
}

/* Thumbnail shown next to the slot list */
static pvr_ptr_t thumb_tex = NULL;
static pvr_poly_hdr_t thumb_hdr;
static int thumb_slot = -1;
static bool thumb_ok = false;

static void thumb_free()
{
	if (thumb_tex)
	{
		pvr_wait_ready();
		pvr_mem_free(thumb_tex);
	}
	thumb_tex = NULL;
	thumb_slot = -1;
}

static void thumb_draw(int slot)
{
	if (!thumb_tex)
	{
		thumb_tex = pvr_mem_malloc(256 * 128 * 2);
		if (!thumb_tex)
			return;
		pvr_poly_cxt_t c;
		pvr_poly_cxt_txr(&c, PVR_LIST_TR_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED, 256, 128, thumb_tex, PVR_FILTER_BILINEAR);
		pvr_poly_compile(&thumb_hdr, &c);
	}
	if (slot != thumb_slot)
	{
		thumb_slot = slot;
		uint16* pic = (uint16*) malloc(THUMB_W * THUMB_H * 2);
		thumb_ok = pic && slot_used(slot) && state_read(slot, pic);
		if (thumb_ok)
		{
			/* inside an open list: plain writes, not the store queues */
			volatile uint16* t = (volatile uint16*) thumb_tex;
			uint32 any = 0;      /* all black: nothing to show */
			for (int y = 0; y < THUMB_H; ++y)
				for (int x = 0; x < THUMB_W; ++x)
					any |= t[y * 256 + x] = pic[y * THUMB_W + x];
			thumb_ok = any != 0;
		}
		free(pic);
	}
	if (thumb_ok)
		commit_quad(&thumb_hdr, 330, 130, 330 + 256, 130 + 192, 0xffffffff, 40.0f, 159.0f / 256.0f, 119.0f / 128.0f);
}

void InGameMenuDrawExtra(DCMenu* pMenu)
{
	if (have_picture())
		draw_picture(0, 0, 640, 480, IN_GAME_COLOR, 1.0f);
}

static void slot_menu_draw(DCMenu* pMenu)
{
	InGameMenuDrawExtra(pMenu);
	DCMenuItem* it = pMenu->GetItem(0);
	if (it)
		thumb_draw(it->m_current_choice + 1);
}

void OnChooseSaveSlot(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	last_state_slot = value;
	thumb_slot = -1;
	if (state_save(value))
		pMenu->Stop(true);
}

void OnChooseLoadSlot(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	last_state_slot = value;
	if (state_load(value))
		pMenu->Stop(true);
}

static void slot_menu(DCMenu* pMenu, const char* text, DC_MENU_CALLBACK func)
{
	DCMenu m(cxt, pMenu);
	m.x = 50; m.y = 90; m.depth = 15;
	m.max_width = SCREEN_WIDTH; m.max_height = SCREEN_HEIGHT - MIN_Y;
	m.force_callback_on_select = true;
	m.SetSelectedColor(0xffffd84a);
	m.SetDrawExtraCallback(slot_menu_draw);
	DCMenuItem* it = m.AddItem(text, func);
	it->choice_style = CHOICE_STYLE_BELOW;
	int slots = storage_is_sd() ? 9 : 1;
	if (last_state_slot > slots)
		last_state_slot = 1;
	for (int k = 1; k <= slots; ++k)
	{
		char t[0x40];
		sprintf(t, slot_used(k) ? "%i*" : "%i", k);
		it->AddChoice(t, k, k == last_state_slot);
	}
	m.footer = storage_is_sd() ? "Left / Right: slot   A: ok   B: back" : "No SD card: the state is lost at power off";
	thumb_slot = -1;
	m.Run();
	thumb_free();
}

void OnSaveState(DCMenu* pMenu, DCMenuItem* pMenuItem, int value) { slot_menu(pMenu, "Save to slot:", OnChooseSaveSlot); }
void OnLoadState(DCMenu* pMenu, DCMenuItem* pMenuItem, int value) { slot_menu(pMenu, "Load from slot:", OnChooseLoadSlot); }

/* Screenshot: 640x480 BMP on the SD card */
void OnScreenshot(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	if (!have_picture())
	{
		ShowMsg("No picture");
		return;
	}
	char base[200], name[240], path[0x200], msg[64];
	storage_rom_basename(rom_filename, base, sizeof(base));
	int n = 1;
	for (; n <= 999; ++n)
	{
		snprintf(name, sizeof(name), "%s-%03d.bmp", base, n);
		storage_path(path, sizeof(path), "screens", name);
		if (!storage_file_exists(path))
			break;
	}
	uint8* line = (uint8*) malloc(640 * 3);
	FILE* fp = line ? fopen(path, "wb") : NULL;
	bool ok = fp != NULL;
	if (fp)
	{
		uint32 v, data = 640 * 480 * 3;
		uint8 head[54];
		memset(head, 0, sizeof(head));
		head[0] = 'B'; head[1] = 'M';
		v = 54 + data; memcpy(head + 2, &v, 4);
		v = 54; memcpy(head + 10, &v, 4);
		v = 40; memcpy(head + 14, &v, 4);
		v = 640; memcpy(head + 18, &v, 4);
		v = 480; memcpy(head + 22, &v, 4);
		head[26] = 1; head[28] = 24;
		v = data; memcpy(head + 34, &v, 4);
		ok = fwrite(head, 1, 54, fp) == 54;
		const volatile uint16* t = (const volatile uint16*) gFrontPicture;
		for (int y = 479; y >= 0 && ok; --y)
		{
			for (int x = 0; x < 640; ++x)
			{
				uint16 c = t[y * 1024 + x];
				line[x * 3] = (c & 31) * 255 / 31;
				line[x * 3 + 1] = ((c >> 5) & 63) * 255 / 63;
				line[x * 3 + 2] = (c >> 11) * 255 / 31;
			}
			ok = fwrite(line, 1, 640 * 3, fp) == 640 * 3;
		}
		ok = fclose(fp) == 0 && ok;
	}
	free(line);
	storage_sync();
	if (ok)
		sprintf(msg, "Screenshot %03d saved (SD card)", n);
	ShowMsg(ok ? msg : "Could not save the screenshot");
}

/* ---------------------------------------------------------------------
   Per-game settings (frameskip, buttons, filtering), saved by ROM key. */

static void restore_global_settings()
{
	if (!game_override)
		return;
	use_game_settings(&global_gs);
	game_override = false;
}

static void apply_game_settings()
{
	restore_global_settings();
	GameSettings g;
	if (!gamedata_get_game(rom_crc, &g) || !g.used)
		return;
	fill_game_settings(&global_gs);
	game_override = true;
	use_game_settings(&g);
}

/* before a change: keep the global values; after it: write */
static void game_setting(int* val, int v)
{
	if (!game_override)
	{
		fill_game_settings(&global_gs);
		game_override = true;
	}
	*val = v;
	GameSettings g;
	memset(&g, 0, sizeof(g));
	g.crc = rom_crc;
	fill_game_settings(&g);
	g.used = 1;
	gamedata_set_game(g);
}

void OnGameSkip(DCMenu* m, DCMenuItem* i, int v) { game_setting(&gFrontSkip, v); }
void OnGameFilter(DCMenu* m, DCMenuItem* i, int v) { game_setting(&gFrontFilter, v); }
void OnGameLayout(DCMenu* m, DCMenuItem* i, int v) { game_setting(&pad_layout, v); }

static void add_skip_choices(DCMenuItem* it)
{
	static const char* n[5] = { "Auto", "Off", "Skip 1", "Skip 2", "Steady" };
	for (int k = 0; k < 5; ++k)
		it->AddChoice(n[k], k, gFrontSkip == k);
}

static void add_layout_choices(DCMenuItem* it)
{
	for (int k = 0; k < PAD_LAYOUTS; ++k)
		it->AddChoice(pad_layout_names[k], k, pad_layout == k);
}

void OnGameSettings(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	DCMenu m(cxt, pMenu);
	m.x = 50; m.y = 90; m.depth = 15;
	m.max_width = SCREEN_WIDTH; m.max_height = SCREEN_HEIGHT - MIN_Y;
	m.SetSelectedColor(0xffffd84a);
	m.SetDrawExtraCallback(InGameMenuDrawExtra);
	DCMenuItem* it = m.AddItem("Frameskip", OnGameSkip);
	add_skip_choices(it);
	it = m.AddItem("Textures", OnGameFilter);
	it->AddChoice("Smooth", 1, gFrontFilter == 1);
	it->AddChoice("Pixels", 0, gFrontFilter == 0);
	it = m.AddItem("Buttons", OnGameLayout);
	add_layout_choices(it);
	m.footer = "Saved automatically for this game";
	m.Run();
}

/* ---------------------------------------------------------------------
   In-game menu (L + R + Start) */

static bool want_main_menu = false;

void OnResume(DCMenu* pMenu, DCMenuItem* pMenuItem, int value) { pMenu->Stop(); }

void OnReset(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	flush_saves();
	Emu_Reset();
	pMenu->Stop();
}

void OnWriteSave(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	int done = 0;
	save_dirty = 0;
	for (int k = 0; k < SAVE_KINDS; ++k)
	{
		int r = write_save(k, true);
		if (r < 0) done = -1;
		else if (r > 0 && done == 0) done = 1;
	}
	ShowMsg(done > 0 ? "Game save written" : done < 0 ? "Could not write the game save" : "This game has no save memory");
}

void OnQuitToMainMenu(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	want_main_menu = true;
	pMenu->Stop(true);
}

static void InGameMenu()
{
	DCMenu m(cxt);
	m.x = 50;
	m.y = 50;
	m.depth = 15;
	m.max_width = SCREEN_WIDTH;
	m.max_height = SCREEN_HEIGHT - MIN_Y;
	m.SetSelectedColor(0xffffd84a);
	m.SetDrawExtraCallback(InGameMenuDrawExtra);
	m.AddItem("Resume Game", OnResume);
	m.AddItem("Save State", OnSaveState);
	m.AddItem("Load State", OnLoadState);
	if (storage_is_sd())
		m.AddItem("Screenshot", OnScreenshot);
	m.AddItem("Write Game Save", OnWriteSave);
	m.AddItem("Game Settings", OnGameSettings);
	m.AddItem("Reset Game", OnReset);
	m.AddItem("Quit to Main Menu", OnQuitToMainMenu);
	m.Run();
}

static void wait_buttons_released()
{
	DCController* c = &g_controllers[0];
	for (int n = 0; n < 120; ++n)
	{
		c->Poll();
		if (c->GetLTrig() < 64 && c->GetRTrig() < 64 && !c->IsPressed(CONT_START)
			&& !c->IsPressed(CONT_A) && !c->IsPressed(CONT_B))
			break;
		thd_sleep(16);
	}
}

void ShowMainMenu();

static uint64 request_time = 0;

/* L+R+Start, seen while the game reads its controllers */
void Front_MenuCombo()
{
	if (gFrontRequest != FRONT_NONE || request_time)
		return;
	request_time = timer_ms_gettime64();
	Emu_Service();
}

/* every vertical blank of the N64 */
void Front_VBlank()
{
	fps_update();
	static int poll = 0;
	if (++poll >= 6)      /* also when the game does not read its pads */
	{
		poll = 0;
		maple_device_t* d = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
		cont_state_t* st = d ? (cont_state_t*) maple_dev_status(d) : NULL;
		if (st && (st->buttons & CONT_START) && st->ltrig > 128 && st->rtrig > 128)
			Front_MenuCombo();
	}
	if (gFrontRequest == FRONT_WAIT_PICTURE && timer_ms_gettime64() - request_time > 500)
	{
		gFrontRequest = FRONT_READY;      /* the game draws nothing now */
		Emu_Service();
	}
	if (save_dirty && auto_save && gFrontRequest == FRONT_NONE && timer_ms_gettime64() - save_time > 1500)
		Emu_Service();
	if (snd_rate && snd_rate != gFrontAudioRate)
	{
		game_sound_stop();
		game_sound_start();
	}
}

/* between two instructions of the game: anything may be done here */
void Front_Service()
{
	if (gFrontRequest == FRONT_NONE)
	{
		if (request_time)
		{
			/* first step: the next frame goes to a texture */
			pvr_wait_ready();
			picture_alloc();
			gFrontRequest = FRONT_WAIT_PICTURE;
			request_time = timer_ms_gettime64();
		}
		else if (auto_save)
			flush_saves();
		return;
	}
	if (gFrontRequest != FRONT_READY)
		return;
	game_sound_stop();
	/* room for the pictures of the menus */
	pvr_wait_ready();
	Core_FreeTextures();
	wait_buttons_released();
	want_main_menu = false;
	InGameMenu();
	if (auto_save)
		flush_saves();
	if (want_main_menu)
	{
		in_main_menu_system = true;
		StartMusic();
		ShowMainMenu();
		StopMusic();
		in_main_menu_system = false;
	}
	wait_buttons_released();
	picture_free();
	gFrontRequest = FRONT_NONE;
	request_time = 0;
	fps_window_start = 0;
	fps_drawn = fps_vis = 0;
	if (game_pending)
		Emu_Stop();
	else
		game_sound_start();
}

/* ---------------------------------------------------------------------
   Splash, theme and main menu */

void ShowSplashIndex(int32 my_index, uint16 duration, uint16 fade_duration, void (*work_func)())
{
	pvr_wait_ready();
	background_texture.SetCurrentIndex(my_index);
	uint16 fade_step = fade_duration / 60;
	if (fade_step == 0)
		fade_step = 1;
	float alpha_step = 1.0f / ((float) fade_step);
	float cur_alpha = 0.0f;
	for (uint16 f = 0; f < (fade_step + 4); ++f)
	{
		if (f < fade_step)
		{
			cur_alpha = (f == fade_step - 1) ? 1.0f : cur_alpha + alpha_step;
			if (cur_alpha > 1.0f)
				cur_alpha = 1.0f;
		}
		pvr_wait_ready();
		pvr_scene_begin();
		pvr_list_begin(PVR_LIST_TR_POLY);
		background_texture.DrawFullscreen(10, cur_alpha);
		pvr_list_finish();
		pvr_scene_finish();
	}
	if (work_func)
		work_func();
	else
		thd_sleep(duration);
	if (load_success)
		return;      /* "Loading..." stays until the first picture of the game */
	for (uint16 f = 0; f < (fade_step + 4); ++f)
	{
		if (f < fade_step)
		{
			cur_alpha = (f == fade_step - 1) ? 0.0f : cur_alpha - alpha_step;
			if (cur_alpha < 0.0f)
				cur_alpha = 0.0f;
		}
		pvr_wait_ready();
		pvr_scene_begin();
		pvr_list_begin(PVR_LIST_TR_POLY);
		background_texture.DrawFullscreen(10, cur_alpha);
		pvr_list_finish();
		pvr_scene_finish();
	}
}

void ShowSplash(const char* filename, uint16 duration, uint16 fade_duration, void (*work_func)())
{
	int32 my_index = background_texture.LoadBMP(filename);
	ShowSplashIndex(my_index, duration, fade_duration, work_func);
	background_texture.FreeBMP(my_index);
}

void MainMenuDrawExtra(DCMenu* pMenu)
{
	if (main_texture_index >= 0 && background_texture.GetCurrentIndex() != main_texture_index)
		background_texture.SetCurrentIndex(main_texture_index);
	if (has_little && game_loaded && have_picture())
		draw_picture(little_x, little_y, little_x2, little_y2, 0xffffffff, 20.0f);
}

void OptionsMenuDrawExtra(DCMenu* pMenu)
{
	if (options_texture_index >= 0 && background_texture.GetCurrentIndex() != options_texture_index)
		background_texture.SetCurrentIndex(options_texture_index);
}

void ControllerMenuDrawExtra(DCMenu* pMenu)
{
	if (controllers_texture_index >= 0 && background_texture.GetCurrentIndex() != controllers_texture_index)
		background_texture.SetCurrentIndex(controllers_texture_index);
}

void ThemeMenuDrawExtra(DCMenu* pMenu)
{
	if (theme_texture_index >= 0 && background_texture.GetCurrentIndex() != theme_texture_index)
		background_texture.SetCurrentIndex(theme_texture_index);
}

void RomMenuButton(DCMenu* pMenu, DCMenuItem* item, int button)
{
	if (button == CONT_X)
	{
		/* box art <-> title screen */
		boxart_set_mode(boxart_get_mode() ^ 1);
		return;
	}
	if (button != CONT_Y || item->GetSelectCallback() != DCFileBrowser::OnChooseFile)
		return;
	char path[0x300];
	rom_browser.ItemPath(item, path, sizeof(path));
	bool fav = gamedata_toggle_favorite(path);
	item->color = fav ? rom_browser.favorite_color : pMenu->GetColor();
	rom_browser.Invalidate();
}

void RomMenuDrawExtra(DCMenu* pMenu)
{
	if (roms_texture_index >= 0 && background_texture.GetCurrentIndex() != roms_texture_index)
		background_texture.SetCurrentIndex(roms_texture_index);
	if (!boxart_enabled)
		return;
	DCMenuItem* item = pMenu->GetItem(pMenu->GetCurrentIndex());
	if (item && item->GetSelectCallback() == DCFileBrowser::OnChooseFile && rom_browser.GetDirectory())
	{
		char path[0x300];
		rom_browser.ItemPath(item, path, sizeof(path));
		boxart_select(path);
		for (int k = -1; k <= 1; k += 2)
		{
			DCMenuItem* near_item = pMenu->GetItem(pMenu->GetCurrentIndex() + k);
			if (!near_item || near_item->GetSelectCallback() != DCFileBrowser::OnChooseFile)
				continue;
			rom_browser.ItemPath(near_item, path, sizeof(path));
			boxart_prefetch(path);
		}
#ifdef DC_MENULOG
		{
			static uint64 last; uint64 now = timer_ms_gettime64();
			if (last && now - last > 25) printf("[MENU] image de %lu ms\n", (unsigned long) (now - last));
			last = now;
		}
#endif
		boxart_draw(screen_adjustments.x1 + boxart_x * screen_adjustments.xscale,
			screen_adjustments.y1 + boxart_y * screen_adjustments.yscale,
			boxart_w * screen_adjustments.xscale, boxart_h * screen_adjustments.yscale,
			pMenu->depth + 1);
	}
	else
		boxart_select(NULL);
}

static char load_path[0x200];

static void LoadROMWorker()
{
	load_success = Emu_Load(rom_filename);
}

/* The core stops first if a game runs, then main() loads the new one */
void OnLoadGame(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	pvr_wait_ready();
	background_texture.SetCurrentIndex(roms_texture_index);
	if (!rom_browser.Browse(true))
		return;
	snprintf(load_path, sizeof(load_path), "%s", rom_browser.GetChosenFilePath());
	game_pending = true;
	pMenu->Stop(true);
}

/* Options */

/* the menus change the global value, unless the game has its own */
static void set_global(int* cur, uint8* global, int v)
{
	if (game_override)
		*global = v;
	else
		*cur = v;
}

void OnChangeFilter(DCMenu* m, DCMenuItem* i, int v) { set_global(&gFrontFilter, &global_gs.filter, v); }
void OnChangeFrameskip(DCMenu* m, DCMenuItem* i, int v) { set_global(&gFrontSkip, &global_gs.skip, v); }
void OnChangeScanlines(DCMenu* m, DCMenuItem* i, int v) { scanlines_level = v; }
void OnChangeShowFps(DCMenu* m, DCMenuItem* i, int v) { show_fps = v; }
void OnChangeAutoSave(DCMenu* m, DCMenuItem* i, int v) { auto_save = v != 0; }
extern bool gAudioEco, gAudioLag;
void OnChangeSound(DCMenu* m, DCMenuItem* i, int v) { gFrontSound = v != 0; gAudioEco = v == 2; }
void OnChangeSndBuf(DCMenu* m, DCMenuItem* i, int v) { gFrontBigSnd = v != 0; }
void OnChangeJitSafe(DCMenu* m, DCMenuItem* i, int v) { gJitSafe = v != 0; }
void OnChangeCpu(DCMenu* m, DCMenuItem* i, int v) { gFrontDynarec = v != 0; }
void OnChangeMempak(DCMenu* m, DCMenuItem* i, int v) { gFrontMempak = v != 0; }
extern bool gHwFog;
void OnChangeFog(DCMenu* m, DCMenuItem* i, int v) { gHwFog = v != 0; }

void OnChangeMenuMusic(DCMenu* m, DCMenuItem* i, int v)
{
	menu_music = v != 0;
	if (menu_music)
		StartMusic();
	else
		StopMusic();
}

void OnOptions(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	pvr_wait_ready();
	background_texture.SetCurrentIndex(options_texture_index);
	options_menu.RemoveAllItems();
	int skip = game_override ? global_gs.skip : gFrontSkip;
	int filter = game_override ? global_gs.filter : gFrontFilter;
	DCMenuItem* it = options_menu.AddItem("Frameskip", OnChangeFrameskip);
	it->AddChoice("Auto", 0, skip == 0);
	it->AddChoice("Off", 1, skip == 1);
	it->AddChoice("Skip 1", 2, skip == 2);
	it->AddChoice("Skip 2", 3, skip == 3);
	it->AddChoice("Steady", 4, skip == 4);
	it = options_menu.AddItem("Textures", OnChangeFilter);
	it->AddChoice("Smooth", 1, filter == 1);
	it->AddChoice("Pixels", 0, filter == 0);
	it = options_menu.AddItem("Scanlines", OnChangeScanlines);
	it->AddChoice("Off", 0, scanlines_level == 0);
	it->AddChoice("Light", 1, scanlines_level == 1);
	it->AddChoice("Medium", 2, scanlines_level == 2);
	it->AddChoice("Strong", 3, scanlines_level == 3);
	it = options_menu.AddItem("Fog", OnChangeFog);
	it->AddChoice("On", 1, gHwFog);
	it->AddChoice("Off", 0, !gHwFog);
	it = options_menu.AddItem("Sound", OnChangeSound);
	it->AddChoice("On", 1, gFrontSound && !gAudioEco);
	it->AddChoice("Eco (no reverb)", 2, gFrontSound && gAudioEco);
	it->AddChoice("Off (no emulation)", 0, !gFrontSound);
	it = options_menu.AddItem("Sound Buffer", OnChangeSndBuf);
	it->AddChoice("Normal", 0, !gFrontBigSnd);
	it->AddChoice("Large", 1, gFrontBigSnd);
	it = options_menu.AddItem("Menu Music", OnChangeMenuMusic);
	it->AddChoice("On", 1, menu_music);
	it->AddChoice("Off", 0, !menu_music);
	it = options_menu.AddItem("Show FPS", OnChangeShowFps);
	it->AddChoice("On", 1, show_fps);
	it->AddChoice("Off", 0, !show_fps);
	it = options_menu.AddItem("Auto Save Game", OnChangeAutoSave);
	it->AddChoice("On", 1, auto_save);
	it->AddChoice("Off", 0, !auto_save);
	it = options_menu.AddItem("Controller Pak (next game)", OnChangeMempak);
	it->AddChoice("Off", 0, !gFrontMempak);
	it->AddChoice("On", 1, gFrontMempak);
	it = options_menu.AddItem("CPU", OnChangeCpu);
	it->AddChoice("Recompiler", 1, gFrontDynarec);
	it->AddChoice("Interpreter", 0, !gFrontDynarec);
	options_menu.Run();
}

static void show_map_in_menu(DCMenu* m)
{
	const uint8* map = pad_map();
	for (int k = 0; k < PAD_BUTTONS; ++k)
	{
		DCMenuItem* it = m->GetItem(k + 1);
		if (it)
			it->m_current_choice = map[k] < ACT_COUNT ? map[k] : 0;
	}
}

void OnChangeLayout(DCMenu* m, DCMenuItem* i, int v)
{
	pad_layout = v;
	if (game_override)
		global_gs.layout = v;
	show_map_in_menu(m);
}

/* one button changed: the current layout becomes the custom one */
void OnChangeButton(DCMenu* m, DCMenuItem* i, int v)
{
	int k = (int) (intptr_t) i->user_data;
	if (pad_layout != PAD_CUSTOM)
	{
		uint8 copy[PAD_BUTTONS];
		memcpy(copy, pad_map(), PAD_BUTTONS);
		memcpy(pad_custom, copy, PAD_BUTTONS);
		pad_layout = PAD_CUSTOM;
		if (game_override)
			global_gs.layout = PAD_CUSTOM;
		DCMenuItem* preset = m->GetItem(0);
		if (preset)
			preset->m_current_choice = PAD_CUSTOM;
	}
	pad_custom[k] = (uint8) v;
}

void OnConfigureControllers(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	pvr_wait_ready();
	background_texture.SetCurrentIndex(controllers_texture_index);
	controller_menu.RemoveAllItems();
	controller_menu.double_height = false;
	DCMenuItem* it = controller_menu.AddItem("Layout", OnChangeLayout);
	it->choice_style = CHOICE_STYLE_ONE;
	add_layout_choices(it);
	for (int k = 0; k < PAD_BUTTONS; ++k)
	{
		it = controller_menu.AddItem(pad_button_names[k], OnChangeButton);
		it->choice_style = CHOICE_STYLE_ONE;
		it->user_data = (void*) (intptr_t) k;
		for (int a = 0; a < ACT_COUNT; ++a)
			it->AddChoice(pad_act_names[a], a, false);
	}
	show_map_in_menu(&controller_menu);
	controller_menu.footer = "Change a button to make your own layout.  L+R+Start: menu";
	controller_menu.Run();
}

void OnSaveSettings(DCMenu* pMenu, DCMenuItem* pMenuItem, int value) { SaveSettings(); }

static bool main_menu_leave_to_game = true;
DCMenu* main_menu_ptr = &main_menu;

void OnSelectTheme(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	StopMusic();
	strcpy(theme_dir, pMenuItem->GetText());
	char* cur = strstr(theme_dir, " (current)");
	if (cur)
		*cur = '\0';
	background_texture.FreeAll();
	char ctemp[0x200];
	sprintf(ctemp, "%s/splash.bmp", theme_root());
	ShowSplash(ctemp, 2500, 1500, InitTheme);
	pMenu->Stop();
	main_menu_leave_to_game = false;
	main_menu.Stop();
	StartMusic();
}

static void list_themes(const char* dir, const char* prefix)
{
	file_t fpd = fs_open(dir, O_DIR | O_RDONLY);
	if (fpd == FILEHND_INVALID)
		return;
	const dirent_t* d;
	while ((d = fs_readdir(fpd)))
	{
		if (d->name[0] == '.')
			continue;
		char name[0x100], ctemp[0x120];
		snprintf(name, sizeof(name), "%s%s", prefix, d->name);
		if (strcmp(name, theme_dir) == 0)
		{
			snprintf(ctemp, sizeof(ctemp), "%s (current)", name);
			theme_menu.AddItem(ctemp, OnSelectTheme);
		}
		else
			theme_menu.AddItem(name, OnSelectTheme);
	}
	fs_close(fpd);
}

void OnChangeTheme(DCMenu* pMenu, DCMenuItem* pMenuItem, int value)
{
	pvr_wait_ready();
	background_texture.SetCurrentIndex(theme_texture_index);
	theme_menu.RemoveAllItems();
	list_themes("/cd/themes", "");
	if (storage_is_sd())
		list_themes(SD_ROOT "/themes", SD_THEME_PREFIX);
	theme_menu.Run();
}

void ShowMainMenu()
{
	do
	{
		main_menu_leave_to_game = true;
		pvr_wait_ready();
		background_texture.SetCurrentIndex(main_texture_index);
		main_menu.RemoveAllItems();
		if (game_loaded)
			main_menu.AddItem("Resume Play", OnResume);
		main_menu.AddItem("Select Game", OnLoadGame);
		main_menu.AddItem("Options", OnOptions);
		main_menu.AddItem("Controller", OnConfigureControllers);
		main_menu.AddItem("Save Settings", OnSaveSettings);
		main_menu.AddItem("Change Theme", OnChangeTheme);
		main_menu.Run();
	} while (!game_pending && (!game_loaded || !main_menu_leave_to_game));
}

void ShowMsg(const char* str)
{
	float oldsize = cxt->size;
	cxt->size = screen_adjustments.yscale * cxt->size;
	float outleft, outup, outright, outdown;
	plx_fcxt_str_metrics(cxt, str, &outleft, &outup, &outright, &outdown);
	point_t pos;
	pos.x = (640.0f - outright) / 2;
	pos.y = ((480.0f - outup) / 2) + (outup + 10);
	pos.z = 15;
	while (true)
	{
		pvr_wait_ready();
		pvr_scene_begin();
		pvr_list_begin(PVR_LIST_TR_POLY);
		DrawStringWithBorder(str, cxt, pos, 0xffffffff, PVR_PACK_COLOR(1.0f, 0, 0, 0));
		pvr_list_finish();
		pvr_scene_finish();
		if (in_main_menu_system)
			scherzo_snd_stream_poll();
		g_controllers[0].Poll();
		if (g_controllers[0].JustPressed(CONT_A) || g_controllers[0].JustPressed(CONT_B))
			break;
	}
	cxt->size = oldsize;
}

static uint32 theme_border(const char* sz)
{
	if (!strcasecmp(sz, "none"))
		return 0;
	uint32 c;
	if (hexstr_to_uint32(sz, &c))
		return c + 0xFF000000;
	return 0xFF000000;
}

void ScreenInit(DCMenu* pMenu, CXML* pXML)
{
	const char* sztemp = NULL;
	char ctemp[0x200];
	if (!pXML)
		return;
	sztemp = pXML->GetAttribute("background");
	if (sztemp)
	{
		sprintf(ctemp, "%s/%s", theme_root(), sztemp);
		int32 idx = background_texture.LoadBMP(ctemp);
		pMenu->SetBackground(&background_texture);
		if (pMenu == &main_menu) main_texture_index = idx;
		else if (pMenu == rom_browser.GetMenu()) roms_texture_index = idx;
		else if (pMenu == &options_menu) options_texture_index = idx;
		else if (pMenu == &controller_menu) controllers_texture_index = idx;
		else if (pMenu == &theme_menu) theme_texture_index = idx;
	}
	CXML* x = pXML->Find("MENU");
	if (x)
	{
		uint32 c;
		if ((sztemp = x->GetAttribute("x"))) pMenu->x = atoi(sztemp);
		if ((sztemp = x->GetAttribute("y"))) pMenu->y = atoi(sztemp);
		if ((sztemp = x->GetAttribute("max_width"))) pMenu->max_width = atoi(sztemp);
		if ((sztemp = x->GetAttribute("max_height"))) pMenu->max_height = atoi(sztemp);
		if ((sztemp = x->GetAttribute("color")) && hexstr_to_uint32(sztemp, &c)) pMenu->SetColor(c + 0xFF000000);
		if ((sztemp = x->GetAttribute("selected_color")) && hexstr_to_uint32(sztemp, &c)) pMenu->SetSelectedColor(c + 0xFF000000);
		if ((sztemp = x->GetAttribute("font_size"))) pMenu->SetFontSize(atoi(sztemp));
		if ((sztemp = x->GetAttribute("border"))) pMenu->border_color = theme_border(sztemp);
	}
	x = pXML->Find("TITLE");
	if (x)
	{
		uint32 c;
		if ((sztemp = x->GetAttribute("x"))) pMenu->title_x = atoi(sztemp);
		if ((sztemp = x->GetAttribute("y"))) pMenu->title_y = atoi(sztemp);
		if ((sztemp = x->GetAttribute("slant"))) pMenu->title_slant = atoi(sztemp);
		if ((sztemp = x->GetAttribute("size"))) pMenu->title_size = atoi(sztemp);
		if ((sztemp = x->GetAttribute("color")) && hexstr_to_uint32(sztemp, &c)) pMenu->title_color = c + 0xFF000000;
		if ((sztemp = x->GetAttribute("border"))) pMenu->title_border_color = theme_border(sztemp);
		if ((sztemp = x->GetAttribute("text"))) pMenu->SetTitle(sztemp);
	}
}

static void menu_defaults(DCMenu* m, DC_MENU_DRAW_EXTRA_CALLBACK draw)
{
	m->SetFontContext(cxt);
	m->poll_sound_stream = true;
	m->SetTitle(NULL);
	m->SetDrawExtraCallback(draw);
	m->SetSelectedColor(PVR_PACK_COLOR(1.0f, 1.0f, COLOR_255_TO_FLOAT(0xA1), COLOR_255_TO_FLOAT(0x47)));
	m->title_slant = 0;
	m->x = 20;
	m->y = MIN_Y + 20;
	m->depth = 15;
	m->max_width = SCREEN_WIDTH;
	m->max_height = SCREEN_HEIGHT - MIN_Y;
}

void InitTheme()
{
	char ctemp[0x200];
	sprintf(ctemp, "%s/theme.xml", theme_root());
	char* szDoc = read_text_file(ctemp);
	if (!szDoc && strcmp(theme_dir, "default") != 0)
	{
		strcpy(theme_dir, "default");
		sprintf(ctemp, "%s/theme.xml", theme_root());
		szDoc = read_text_file(ctemp);
	}
	if (!szDoc)
	{
		ShowMsg("theme.xml not found");
		return;
	}
	CXML* root = CXML::Parse(szDoc);
	delete[] szDoc;
	if (!root)
	{
		ShowMsg("Error reading theme XML file");
		return;
	}
	const char* sztemp = NULL;

	menu_defaults(&main_menu, MainMenuDrawExtra);
	has_little = false;
	CXML* main_xml = root->Find("MAIN_SCREEN");
	if (main_xml)
	{
		ScreenInit(&main_menu, main_xml);
		CXML* mini = main_xml->Find("PAUSED_MINI");
		if (mini)
		{
			int w = -1, h = -1;
			if ((sztemp = mini->GetAttribute("x"))) little_x = atoi(sztemp);
			if ((sztemp = mini->GetAttribute("y"))) little_y = atoi(sztemp);
			if ((sztemp = mini->GetAttribute("width"))) w = atoi(sztemp);
			if ((sztemp = mini->GetAttribute("height"))) h = atoi(sztemp);
			if (little_x >= 0 && little_y >= 0 && w > 0 && h > 0)
			{
				little_x2 = little_x + w;
				little_y2 = little_y + h;
				has_little = true;
			}
		}
	}

	DCMenu* bm = rom_browser.GetMenu();
	bm->poll_sound_stream = true;
	bm->SetTitle(NULL);
	bm->SetDrawExtraCallback(RomMenuDrawExtra);
	bm->button_callback = RomMenuButton;
	bm->footer = "Y: favorite   X: cover / title   L R: letters";
	bm->letter_jump = true;
	bm->SetFontContext(cxt);
	bm->SetFontSize(36.0f);
	bm->title_slant = 0;
	bm->x = 20;
	bm->y = 36;
	bm->depth = 15;
	bm->max_width = 464;
	CXML* rom_xml = root->Find("ROM_SCREEN");
	if (rom_xml)
	{
		ScreenInit(bm, rom_xml);
		CXML* box = rom_xml->Find("BOXART");
		if (box)
		{
			const char* att;
			if ((att = box->GetAttribute("x"))) boxart_x = atoi(att);
			if ((att = box->GetAttribute("y"))) boxart_y = atoi(att);
			if ((att = box->GetAttribute("width"))) boxart_w = atoi(att);
			if ((att = box->GetAttribute("height"))) boxart_h = atoi(att);
			att = box->GetAttribute("enabled");
			boxart_enabled = !(att && atoi(att) == 0);
		}
		if ((sztemp = rom_xml->GetAttribute("folder_icon")))
		{
			sprintf(ctemp, "%s/%s", theme_root(), sztemp);
			delete folder_icon;
			folder_icon = new CPVRTexture();
			folder_icon->LoadBMP(ctemp);
			rom_browser.SetFolderIcon(folder_icon);
		}
		if ((sztemp = rom_xml->GetAttribute("rom_icon")))
		{
			sprintf(ctemp, "%s/%s", theme_root(), sztemp);
			delete rom_icon;
			rom_icon = new CPVRTexture();
			rom_icon->LoadBMP(ctemp);
			rom_browser.SetDefaultIcon(rom_icon);
		}
		uint32 c;
		if ((sztemp = rom_xml->GetAttribute("folder_color")) && hexstr_to_uint32(sztemp, &c))
			rom_browser.directory_color = c + 0xFF000000;
	}

	menu_defaults(&options_menu, OptionsMenuDrawExtra);
	options_menu.double_height = true;
	if (CXML* x = root->Find("OPTIONS_SCREEN"))
		ScreenInit(&options_menu, x);
	menu_defaults(&controller_menu, ControllerMenuDrawExtra);
	if (CXML* x = root->Find("CONTROLLER_SCREEN"))
		ScreenInit(&controller_menu, x);
	menu_defaults(&theme_menu, ThemeMenuDrawExtra);
	if (CXML* x = root->Find("THEME_SCREEN"))
		ScreenInit(&theme_menu, x);
	CXML* load_rom_xml = root->Find("LOAD_ROM_IMAGE");
	if (load_rom_xml && (sztemp = load_rom_xml->GetAttribute("file")))
	{
		sprintf(ctemp, "%s/%s", theme_root(), sztemp);
		load_rom_texture_index = background_texture.LoadBMP(ctemp);
	}
	delete root;
}

/* ---------------------------------------------------------------------
   Main */

static pvr_init_params_t pvr_params =
{
	{ PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_16, PVR_BINSIZE_0, PVR_BINSIZE_16 },
	512 * 1024, 0, 0, 1, 3	/* liste transparente dans l'ordre d'envoi, comme la N64 */
};

static bool dir_exists(const char* dir)
{
	file_t d = fs_open(dir, O_DIR | O_RDONLY);
	if (d == FILEHND_INVALID)
		return false;
	fs_close(d);
	return true;
}

static void main_menu_music()
{
	in_main_menu_system = true;
	StartMusic();
	ShowMainMenu();
	StopMusic();
	in_main_menu_system = false;
}

int main(int argc, char** argv)
{
	strcpy(theme_dir, "default");
	vid_set_mode(DM_640x480, PM_RGB565);
	pvr_init(&pvr_params);
	PVR_SET(PVR_PT_ALPHA_REF, 0x20);	/* decoupe alpha : texels quasi transparents jetes */
	pvr_set_bg_color(0.0f, 0.0f, 0.0f);
	/* default background plane at 0.0001: it hid far objects of the games */
	pvr_set_zclip(0.0000001f);
	/* the big blocks of the emulator first, before the heap is cut up */
	bool core_ok = Emu_Init();
	dc_maple_init();
	storage_init();
	gamedata_load();

	const char* roms = dir_exists("/cd/roms") ? "/cd/roms" : "/cd";
	rom_browser.SetDirectory(roms);
	rom_browser.SetHighestDirecty(roms);
	for (int k = 0; k < 4; ++k)
		g_controllers[k].SetDevice(dc_maple_controller_info[k].dev);

	fnt = plx_font_load("/rd/fonts/handelgothic.txf");
	cxt = plx_fcxt_create(fnt, PVR_LIST_TR_POLY);
	cxt->size = cxt->size * 2.0f;
	rom_filename[0] = 0;
	LoadSettings();

	char ctemp[0x200];
	sprintf(ctemp, "%s/splash.bmp", theme_root());
	ShowSplash(ctemp, 1500, 1000, InitTheme);
	if (!core_ok)
		ShowMsg("Not enough memory for the emulator");

#ifdef DC_AUTOROM
	strcpy(load_path, DC_AUTOROM);
	game_pending = true;
#endif
	while (1)
	{
		if (!game_pending)
			main_menu_music();
		/* here no game runs */
		game_pending = false;
		if (game_loaded)
		{
			if (auto_save)
				flush_saves();
			game_loaded = false;
		}
		save_dirty = 0;
		restore_global_settings();
		boxart_release();	/* memoire et lecteur rendus au jeu */
		strcpy(rom_filename, load_path);
		rom_crc = 0;
		load_success = false;
		ShowSplashIndex(load_rom_texture_index, 0, 0, LoadROMWorker);
		bool loaded = load_success;
		load_success = false;
		if (!loaded)
		{
			snprintf(ctemp, sizeof(ctemp), "Could not load rom: %s", rom_filename);
			ShowMsg(ctemp);
			continue;
		}
		game_loaded = true;
		warned_once = false;
		rom_crc = Emu_RomKey();
		gamedata_add_recent(rom_filename);
		rom_browser.Invalidate();
		apply_game_settings();
		{
			/* Ecrans redessines en partie seulement : image N64 conservee */
			extern bool gKeepFrame; extern bool Emu_RomNameHas(const char*);
			gKeepFrame = Emu_RomNameHas("STADIUM");
#ifdef DC_NOKEEP
			gKeepFrame = false;
#endif
		}
#ifdef DC_TESTNOFOG
		{ extern bool gHwFog; gHwFog = false; }
#endif
#ifdef DC_TESTSKIP
		gFrontSkip = DC_TESTSKIP;
#endif
#ifdef DC_TESTSND
		gFrontSound = DC_TESTSND != 0; gAudioEco = DC_TESTSND == 2;
#endif
		toast("L + R + Start: menu", 5000);
		fps_window_start = 0;
		game_sound_start();
		Emu_Run();
		game_sound_stop();
		Core_FreeTextures();
	}
	return 0;
}
