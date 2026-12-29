/* DaedalusDC - Nintendo 64 emulator for the Sega Dreamcast.

   Everything around the emulated console: settings, menu music, game saves,
   save states, speed counter, pause menu. The screens themselves are drawn by
   dc_ui.cpp. The emulator core (daedalus/) is reached through Core/FrontDC.h
   and dcmain.cpp only. */

#include "dc_kos.h"
#include <sys/time.h>
#include <vorbis/vorbisfile.h>
#include <math.h>
#include <ctype.h>
#include <malloc.h>
#include <zlib.h>
#include <stdarg.h>
#include <stddef.h>

#include "dc_ui.h"
#include "scherzo_snd_stream.h"
void HwVoices_Stop();
#include "dc_storage.h"
#include "dc_gamedata.h"
#include "dc_vmustate.h"
#include "dc_boxart.h"
#include "n64_pad.h"

typedef unsigned char u8;
typedef unsigned long u32;
#include "Core/FrontDC.h"
#include "Core/DiagDC.h"

bool Emu_Init();
bool Emu_Load(const char* path);
void Emu_Run();
void Emu_Stop();
void Emu_Service();
void Emu_Reset();
unsigned Emu_RomKey();
extern float gStatVIs;

KOS_INIT_FLAGS(INIT_DEFAULT);

char rom_filename[0x200];
/* ---------------------------------------------------------------------
   Settings */

bool game_loaded = false;
static bool game_pending = false;  /* a new game was chosen: load it */
bool auto_save = true;
bool show_fps = false;
bool menu_music = true;
uint8 scanlines_level = 0;

/* global values kept aside while a game uses its own settings */
static bool game_override = false;
static GameSettings global_gs;

bool in_main_menu_system = false;

static int last_state_slot = 1;

static uint32 rom_crc = 0;     /* key for per-game data (VMU saves...) */

/* what the pages of the menu say after a problem */
static void ShowMsg(const char* title, const char* text = "") { ui_message(title, text); }

#define SETTINGS_VERSION 1
#define SETTINGS_FILE "daed64.cfg"

extern bool gAudioEco, gAudioLag, gAudioHalf;
extern bool gFrontBigSnd;
extern bool gJitSafe;
struct SDaedalusSettings
{
	uint16 version;
	char unused[0x100];	/* theme des versions 1 a 29 */
	uint8 filter, skip, sound, dynarec, mempak;
	uint8 auto_save, show_fps, menu_music, scanlines, layout;
	uint8 buttons[PAD_BUTTONS];
	uint8 nofog;		/* 0 = brouillard PowerVR (defaut, compatible anciennes sauvegardes) */
	uint8 bigsnd;		/* 1 = grande reserve de son */
	uint8 jitsafe;		/* 1 = vidage complet du JIT au vidage du cache d'instructions (ancien comportement) */
	uint8 cover;		/* 1 = ecrans titres au lieu des jaquettes */
	uint8 pad[11];
};

/* ---------------------------------------------------------------------
   Menu music. A thread reads the whole OGG file, then decodes it from memory:
   neither the disc, nor a VMU being written, nor a slow frame can starve the
   sound buffer any more (it then played its last 104 ms again: crackles). */

static OggVorbis_File vf;
#define OGG_BUF_SIZE 65536
static uint8 ogg_sound_buf[OGG_BUF_SIZE] __attribute__ ((aligned (32)));
static uint8* pcm_ptr = ogg_sound_buf;
static int32 pcm_count = 0;
static int32 last_read = 0;
static int current_section;
void* interfaceGetSound(int samples_requested, int* samples_returned);

static kthread_t* music_thread = NULL;
static volatile bool music_run = false;
static uint8* ogg_data = NULL;
static long ogg_size = 0, ogg_pos = 0;

static size_t ogg_read(void* out, size_t size, size_t count, void*)
{
	size_t n = size * count;
	if ((long) n > ogg_size - ogg_pos)
		n = ogg_size - ogg_pos;
	memcpy(out, ogg_data + ogg_pos, n);
	ogg_pos += n;
	return size ? n / size : 0;
}
static int ogg_seek(void*, ogg_int64_t off, int whence)
{
	long p = (long) off + (whence == SEEK_CUR ? ogg_pos : whence == SEEK_END ? ogg_size : 0);
	if (p < 0 || p > ogg_size)
		return -1;
	ogg_pos = p;
	return 0;
}
static long ogg_tell(void*) { return ogg_pos; }

static bool ogg_load(const char* path)
{
	file_t fd = fs_open(path, O_RDONLY);
	if (fd == FILEHND_INVALID)
		return false;
	ogg_size = fs_total(fd);
	ogg_pos = 0;
	/* over 1 MB the memory is better left to the rest: no music */
	ogg_data = ogg_size > 0 && ogg_size <= 1024 * 1024 ? (uint8*) memalign(32, (ogg_size + 31) & ~31) : NULL;
	long got = 0;
	while (ogg_data && music_run && got < ogg_size)
	{
		long n = ogg_size - got < 16384 ? ogg_size - got : 16384;
#ifdef DC_SLOWCD
		thd_sleep(DC_SLOWCD);
#endif
		if (fs_read(fd, ogg_data + got, n) != n)
			break;
		got += n;
	}
	fs_close(fd);
	return ogg_data && got == ogg_size;
}

static void* music_main(void*)
{
	static const ov_callbacks cb = { ogg_read, ogg_seek, NULL, ogg_tell };
	if (ogg_load("/cd/menu/music.ogg") && ov_open_callbacks(ogg_data, &vf, NULL, 0, cb) == 0)
	{
		pcm_count = last_read = 0;
		pcm_ptr = ogg_sound_buf;
		vorbis_info* vi = ov_info(&vf, -1);
		scherzo_snd_stream_init(interfaceGetSound);
		scherzo_snd_stream_start(vi->rate, vi->channels - 1, 32 * 1024);	/* 370 ms at 44.1 kHz */
		while (music_run)
		{
			scherzo_snd_stream_poll();
			thd_sleep(10);
		}
		scherzo_snd_stream_stop();
		scherzo_snd_stream_shutdown();
		ov_clear(&vf);
	}
	free(ogg_data);
	ogg_data = NULL;
	return NULL;
}

void StartMusic()
{
	if (music_thread || !menu_music)
		return;
	/* above the menu: a late picture is seen less than a hole in the sound is heard */
	kthread_attr_t attr = { false, 64 * 1024, NULL, PRIO_DEFAULT - 1, "music", false };
	music_run = true;
	music_thread = thd_create_ex(&attr, music_main, NULL);
}

void StopMusic()
{
	if (!music_thread)
		return;
	music_run = false;
	thd_join(music_thread, NULL);
	music_thread = NULL;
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

static void fill_settings(SDaedalusSettings* out)
{
	/* save the global values, not the ones of the running game */
	GameSettings g;
	if (game_override)
		g = global_gs;
	else
		fill_game_settings(&g);
	SDaedalusSettings& s = *out;
	memset(&s, 0, sizeof(s));
	s.version = SETTINGS_VERSION;
	s.filter = g.filter; s.skip = g.skip; s.layout = g.layout;
	s.sound = !gFrontSound ? 0 : gAudioEco ? 2 : 1; s.bigsnd = gFrontBigSnd; s.jitsafe = gJitSafe; s.dynarec = gFrontDynarec; s.mempak = gFrontMempak;
	s.auto_save = auto_save; s.show_fps = show_fps; s.menu_music = menu_music;
	s.scanlines = scanlines_level;
	{ extern bool gHwFog; s.nofog = !gHwFog; }
	s.cover = boxart_get_mode();
	memcpy(s.buttons, pad_custom, PAD_BUTTONS);
}

static bool SaveSettings()
{
	char vmu[64], path[128];
	if (!FindFirstVMU(vmu))
		return false;
	SDaedalusSettings s;
	fill_settings(&s);
	sprintf(path, "%s/" SETTINGS_FILE, vmu);
	FILE* fp = fopen(path, "wb");
	bool ok = fp && fwrite(&s, sizeof(s), 1, fp) == 1;
	if (fp)
		ok = fclose(fp) == 0 && ok;
	return ok;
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
	GameSettings g;
	g.filter = s.filter; g.skip = s.skip; g.layout = s.layout;
	use_game_settings(&g);
	gFrontSound = s.sound != 0; gAudioEco = s.sound == 2; gFrontBigSnd = s.bigsnd == 1; gJitSafe = false; gFrontDynarec = s.dynarec; gFrontMempak = s.mempak;
	auto_save = s.auto_save; show_fps = s.show_fps; menu_music = s.menu_music;
	scanlines_level = s.scanlines <= 3 ? s.scanlines : 0;
	{ extern bool gHwFog; gHwFog = !s.nofog; }
	boxart_set_mode(s.cover == 1);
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

#ifdef DC_DIAG
void Diag_Start(); void Diag_Stop(); void Diag_Drawn(); void Diag_VBlank(unsigned vi_us); void Diag_Draw();
#endif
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
	sprintf(fps_text, "%u images/s · vitesse %u %% · son %u %%", shown, speed, snd);
#ifdef DC_STAT
	printf("[FPS] %s lag=%lu trous=%lu eco=%d\n", fps_text, (unsigned long) gFrontLagUs, (unsigned long) fps_snd_gaps, (int) gAudioLag);
#endif
	fps_snd_req = fps_snd_under = 0; fps_snd_gaps = 0;
	fps_drawn = fps_vis = 0;
	fps_window_start = now;
}

/* Short message over the game (top left), for a few seconds */
static char toast_text[80] = "";
static uint64 toast_until = 0;
static bool toast_warn = false;

static void toast(const char* msg, uint32 ms = 2500, bool warn = false)
{
	snprintf(toast_text, sizeof(toast_text), "%s", msg);
	toast_until = timer_ms_gettime64() + ms;
	toast_warn = warn;
}

/* called by the renderer at the end of each frame, TR list open */
void Front_Overlay()
{
	++fps_drawn;
	scanlines_draw();
#ifdef DC_DIAG
	Diag_Drawn();
	Diag_Draw();
#else
	if (show_fps && fps_text[0])
		ui_overlay_speed(fps_text);
#endif
	if (toast_text[0] && timer_ms_gettime64() < toast_until)
		ui_overlay_notice(toast_text, toast_warn);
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
#ifndef DC_SKIPTH
#define DC_SKIPTH 5	/* demi-VI de retard admis : le tampon du son couvre, sauter plus tot perdait des images pour rien */
#endif
	if (gFrontLagUs > Core_VIPeriodUs() * DC_SKIPTH / 2 && in_row < max_row)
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
		if ((skip && gFrontSkip == 0) || gFrontLagUs > Core_VIPeriodUs() * (DC_SKIPTH + 1) / 2) { calm = calm > 15 ? calm - 15 : 0; score += 3; if (score > 40) score = 40; }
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
	DIAG(DG_SND);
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
	scherzo_snd_stream_start(snd_rate, 1, 0);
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
#ifdef DC_TESTSAVE
	{
		/* tests only: cartridge memory taken from the disc */
		file_t fd = fs_open("/cd/state.bin", O_RDONLY);
		if (fd != FILEHND_INVALID) { ok = fs_read(fd, data, size) == (ssize_t) size; fs_close(fd); }
	}
#endif
	if (!ok && storage_is_sd())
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
	Core_CacheGrow();
	if (done > 0)
		toast(storage_is_sd() ? "Partie sauvegardée (carte SD)" : "Partie sauvegardée (VMU)");
	else if (done < 0)
	{
		/* Une seule fois par partie : le jeu reecrit souvent sa sauvegarde */
		if (!warned_once)
			toast(storage_is_sd() || vmustate_available() ? "Partie NON sauvegardée : VMU pleine ?" : "Partie NON sauvegardée : pas de VMU", 6000, true);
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
			/* the ROM cache gives memory back when there is none left */
			Core_EnsureFree(CHUNK + 64 * 1024);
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
	ui_busy("Sauvegarde de l'état…");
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
	Core_EnsureFree(512 * 1024);	/* zlib and the thumbnail */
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
		if (sd) sprintf(msg, "État %i sauvé (carte SD)", slot);
		else strcpy(msg, "État gardé jusqu'à l'extinction");
		toast(msg, 3500);
	}
	else
		ShowMsg("État non sauvé", sd ? "L'écriture sur la carte SD a échoué." : "Il ne reste pas assez de mémoire.");
	return ok;
}

/* thumb only when out != NULL, otherwise the whole state */
static bool state_read(int slot, uint16* out)
{
	StateStream s;
	memset(&s, 0, sizeof(s));
	Core_EnsureFree(256 * 1024);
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
		ShowMsg("Emplacement vide", "Aucun état n'a encore été sauvé ici.");
		return false;
	}
	ui_busy("Chargement de l'état…");
	bool ok = state_read(slot, NULL);
#ifdef DC_STAT
	printf("[STATE] load ok=%d\n", ok);
#endif
	if (ok)
		toast("État chargé");
	else if (gStateTouched)
	{
		/* the memory of the game is half replaced: start it again */
		ShowMsg("État abîmé", "Le jeu doit recommencer depuis le début.");
		Emu_Reset();
	}
	else
	{
		ShowMsg("État illisible", "Le fichier est abîmé ou vient d'une autre version.");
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

static bool thumb_draw(int slot, float x, float y, float w, float h)
{
	if (!thumb_tex)
	{
		thumb_tex = pvr_mem_malloc(256 * 128 * 2);
		if (!thumb_tex)
			return false;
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
		commit_quad(&thumb_hdr, x, y, x + w, y + h, 0xffffffff, 2.1f, 159.0f / 256.0f, 119.0f / 128.0f);
	return thumb_ok;
}

/* picture of the game behind the pause menu */
static bool backdrop()
{
	if (!have_picture())
		return false;
	draw_picture(0, 0, 640, 480, 0xffffffff, 1.0f);
	return true;
}

/* true: back to the game */
static bool states_screen(bool save)
{
	const int slots = storage_is_sd() ? 9 : 1;
	if (last_state_slot > slots)
		last_state_slot = 1;
	thumb_slot = -1;
	const int slot = ui_slots(save ? "Sauver l'état" : "Charger un état", slots, last_state_slot, slot_used, thumb_draw);
	bool done = false;
	if (slot)
	{
		last_state_slot = slot;
		done = save ? state_save(slot) : state_load(slot);
	}
	thumb_free();
	return done;
}

/* Screenshot: 640x480 BMP on the SD card */
static void take_screenshot()
{
	if (!have_picture())
	{
		ShowMsg("Capture impossible", "Il n'y a pas d'image à enregistrer.");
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
		sprintf(msg, "Image %03d, dossier « screens » de la carte SD.", n);
	ShowMsg(ok ? "Capture enregistrée" : "Capture non enregistrée", ok ? msg : "L'écriture sur la carte SD a échoué.");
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

/* ---------------------------------------------------------------------
   Settings screens. During a pause, frameskip, textures and buttons only
   concern the running game; in the list of games they are the usual values. */

static bool in_pause = false;
static bool game_changed = false;

static void set_game_or_global(int* cur, uint8* global, int v)
{
	if (in_pause)
	{
		if (!game_override)
		{
			fill_game_settings(&global_gs);
			game_override = true;
		}
		*cur = v;
		game_changed = true;
	}
	else if (game_override)
		*global = v;	/* the running game keeps its own value */
	else
		*cur = v;
}
#define SHOWN(cur, global) (!in_pause && game_override ? (int) (global) : (int) (cur))

extern bool gHwFog;
static const char* const l_yes[] = { "Non", "Oui" };
static const char* const l_skip[] = { "Automatique", "Aucun", "1 sur 2", "2 sur 3", "Régulier" };
static const char* const l_tex[] = { "Pixels", "Lissées" };
static const char* const l_scan[] = { "Non", "Légères", "Moyennes", "Fortes" };
static const char* const l_sound[] = { "Coupé", "Normal", "Économique" };
static const char* const l_buf[] = { "Normale", "Grande" };
static const char* const l_cpu[] = { "Interpréteur", "Recompileur" };
static const char* const l_cover[] = { "Jaquettes", "Écrans titres" };

static int g_skip() { return SHOWN(gFrontSkip, global_gs.skip); }
static void s_skip(int v) { set_game_or_global(&gFrontSkip, &global_gs.skip, v); }
static int g_tex() { return SHOWN(gFrontFilter, global_gs.filter); }
static void s_tex(int v) { set_game_or_global(&gFrontFilter, &global_gs.filter, v); }
static int g_layout() { return SHOWN(pad_layout, global_gs.layout); }
static void s_layout(int v) { set_game_or_global(&pad_layout, &global_gs.layout, v); }
static int g_scan() { return scanlines_level; }
static void s_scan(int v) { scanlines_level = v; }
static int g_fog() { return gHwFog; }
static void s_fog(int v) { gHwFog = v != 0; }
static int g_sound() { return !gFrontSound ? 0 : gAudioEco ? 2 : 1; }
static void s_sound(int v) { gFrontSound = v != 0; gAudioEco = v == 2; }
static int g_buf() { return gFrontBigSnd; }
static void s_buf(int v) { gFrontBigSnd = v != 0; }
static int g_music() { return menu_music; }
static void s_music(int v) { menu_music = v != 0; if (!menu_music) StopMusic(); else if (in_main_menu_system) StartMusic(); }
static int g_fps() { return show_fps; }
static void s_fps(int v) { show_fps = v != 0; }
static int g_auto() { return auto_save; }
static void s_auto(int v) { auto_save = v != 0; }
static int g_pak() { return gFrontMempak; }
static void s_pak(int v) { gFrontMempak = v != 0; }
static int g_cpu() { return gFrontDynarec; }
static void s_cpu(int v) { gFrontDynarec = v != 0; }
static int g_cover() { return boxart_get_mode(); }
static void s_cover(int v) { boxart_set_mode(v); }

/* one button changed: the current layout becomes the personal one */
template <int K> static int g_btn() { const uint8* m = pad_map(); return m[K] < ACT_COUNT ? m[K] : 0; }
template <int K> static void s_btn(int v)
{
	if (pad_layout != PAD_CUSTOM)
	{
		uint8 copy[PAD_BUTTONS];
		memcpy(copy, pad_map(), PAD_BUTTONS);
		memcpy(pad_custom, copy, PAD_BUTTONS);
		s_layout(PAD_CUSTOM);
		pad_layout = PAD_CUSTOM;
	}
	pad_custom[K] = (uint8) v;
}
#define BTN(k) { pad_button_names[k], "Changer un bouton crée votre disposition personnelle.", pad_act_names, ACT_COUNT, g_btn<k>, s_btn<k>, NULL }

static void open_pad()
{
	const UiOption o[] = {
		{ "Disposition", "Standard : X = Z. Z sur gâchette : L = Z. Croix N64 : la croix sert de croix, pas de boutons C.", pad_layout_names, PAD_LAYOUTS, g_layout, s_layout, NULL },
		BTN(0), BTN(1), BTN(2), BTN(3), BTN(4), BTN(5), BTN(6), BTN(7), BTN(8), BTN(9), BTN(10),
	};
	ui_options("Manette", o, 1 + PAD_BUTTONS);
}

void OpenSettings()
{
	static const UiOption o[] = {
		{ "Saut d'images", "Automatique garde la vitesse du jeu. Régulier donne une image plus stable, mais peut ralentir.", l_skip, 5, g_skip, s_skip, NULL },
		{ "Textures", "Lissées comme sur la Nintendo 64, ou en gros pixels nets.", l_tex, 2, g_tex, s_tex, NULL },
		{ "Manette", "Rôle de chaque bouton de la manette Dreamcast.", NULL, 0, NULL, NULL, open_pad },
		{ "Compteur de vitesse", "Affiche les images par seconde, la vitesse du jeu et celle du son en bas de l'écran.", l_yes, 2, g_fps, s_fps, NULL },
		{ "Son", "Économique : sans réverbération, plus rapide. Coupé : le jeu tourne sans calculer le son.", l_sound, 3, g_sound, s_sound, NULL },
		{ "Réserve de son", "Grande : moins de coupures quand le jeu ralentit, mais un léger retard du son.", l_buf, 2, g_buf, s_buf, NULL },
		{ "Brouillard", "Le brouillard des jeux, dessiné par le PowerVR.", l_yes, 2, g_fog, s_fog, NULL },
		{ "Lignes d'écran", "Imite les lignes sombres d'une vieille télévision.", l_scan, 4, g_scan, s_scan, NULL },
		{ "Sauvegarde auto", "Écrit la partie sur la VMU ou la carte SD dès que le jeu sauvegarde.", l_yes, 2, g_auto, s_auto, NULL },
		{ "Controller Pak", "Carte mémoire dans la manette N64. Prend effet au prochain jeu lancé.", l_yes, 2, g_pak, s_pak, NULL },
		{ "Images des jeux", "Ce que montre la liste des jeux.", l_cover, 2, g_cover, s_cover, NULL },
		{ "Musique du menu", "Joue une musique dans la liste des jeux.", l_yes, 2, g_music, s_music, NULL },
		{ "Processeur", "Le recompileur est beaucoup plus rapide. L'interpréteur ne sert qu'aux essais.", l_cpu, 2, g_cpu, s_cpu, NULL },
		{ "À propos", "Version, auteurs, état de la console et rappel des commandes.", NULL, 0, NULL, NULL, ui_about },
	};
	SDaedalusSettings before, after;
	fill_settings(&before);
	game_changed = false;
	ui_options(in_pause ? "Réglages (saut, textures, manette : ce jeu)" : "Réglages", o, sizeof(o) / sizeof(o[0]));
	if (game_changed)
	{
		GameSettings g;
		memset(&g, 0, sizeof(g));
		g.crc = rom_crc;
		fill_game_settings(&g);
		g.used = 1;
		gamedata_set_game(g);
	}
	fill_settings(&after);
	if (memcmp(&before, &after, sizeof(before)) != 0)
	{
		ui_busy("Enregistrement…");
		if (!SaveSettings())
			ShowMsg("Réglages non enregistrés", "Pas de VMU avec de la place : ils seront oubliés à l'extinction de la console.");
	}
}

/* ---------------------------------------------------------------------
   Pause menu (L + R + Start) */

static bool want_list = false;

static void write_save_now()
{
	int done = 0;
	save_dirty = 0;
	ui_busy("Écriture de la sauvegarde…");
	for (int k = 0; k < SAVE_KINDS; ++k)
	{
		int r = write_save(k, true);
		if (r < 0) done = -1;
		else if (r > 0 && done == 0) done = 1;
	}
	if (done > 0) ShowMsg("Partie sauvegardée", storage_is_sd() ? "Elle est sur la carte SD." : "Elle est sur la VMU.");
	else if (done < 0) ShowMsg("Partie non sauvegardée", "Branchez une VMU avec de la place, puis réessayez.");
	else ShowMsg("Rien à sauvegarder", "Ce jeu n'a encore rien écrit dans sa mémoire de sauvegarde.");
}

static void PauseMenu()
{
	in_pause = true;
	for (bool stay = true; stay; )
		switch (ui_pause(rom_filename, storage_is_sd()))
		{
			case UI_SAVE_STATE: stay = !states_screen(true); break;
			case UI_LOAD_STATE: stay = !states_screen(false); break;
			case UI_SCREENSHOT: take_screenshot(); break;
			case UI_SETTINGS: OpenSettings(); break;
			case UI_WRITE_SAVE: write_save_now(); break;
			case UI_RESET: flush_saves(); Emu_Reset(); stay = false; break;
			case UI_LIST: want_list = true; stay = false; break;
			default: stay = false; break;
		}
	in_pause = false;
}

static void ShowGameList();

static uint64 request_time = 0;

/* L+R+Start, seen while the game reads its controllers */
void Front_MenuCombo()
{
	if (gFrontRequest != FRONT_NONE || request_time)
		return;
	request_time = timer_ms_gettime64();
	Emu_Service();
}

static int cache_grow = 0;

/* every vertical blank of the N64 */
void Front_VBlank()
{
#if defined(DC_DUMPSTATE) || defined(DC_LOADSTATE)
	{
		extern int test_state_req(int);
		static uint32 n = 0;
		++n;
#ifdef DC_DUMPSTATE
		if (n == DC_DUMPSTATE) test_state_req(1);
#else
		if (n == 60) test_state_req(2);
#endif
	}
#endif
	fps_update();
#ifdef DC_DIAG
	Diag_VBlank(Core_VIPeriodUs());
#ifdef DC_DIAGTEST	/* essai sans jeu : une image vide avec le tableau, 5 fois par seconde */
	{
		static uint32 n = 0;
		if (++n % 10 == 0)
		{
			DIAG(DG_GFX);
			{ DIAG(DG_PVR); pvr_wait_ready(); }
			pvr_scene_begin();
			pvr_list_begin(PVR_LIST_OP_POLY); pvr_list_finish();
			pvr_list_begin(PVR_LIST_TR_POLY); Front_Overlay(); pvr_list_finish();
			pvr_scene_finish();
		}
	}
#endif
#endif
	/* la memoire que le jeu laisse sert au cache */
	++cache_grow;
	if (cache_grow == 750 || cache_grow == 3000) Core_CacheGrow();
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
#if defined(DC_DUMPSTATE) || defined(DC_LOADSTATE)
/* tests only: the state goes out through the serial port once, then comes back from the disc */
static int test_state = 0;
int test_state_req(int k)
{
	test_state = k;
	Emu_Service();
	return 0;
}
static void test_state_service()
{
	if (test_state == 1)
	{
		state_save(1);
		/* the test emulator writes the whole RAM to a file when it stops */
		for (uint32 k = 0; k * CHUNK < mem_state_size; ++k)
			dbgio_printf("[ETATBLOC] %lu %p\n", (unsigned long) k, mem_state[k]);
		dbgio_printf("[ETATFIN] %lu\n", (unsigned long) mem_state_size);
		dcache_purge_all();
		for (;;) thd_sleep(1000);
	}
	else if (test_state == 2)
	{
		file_t fd = fs_open("/cd/state.bin", O_RDONLY);
		if (fd != FILEHND_INVALID)
		{
			mem_state_free();
			mem_state_size = fs_total(fd);
			for (uint32 o = 0; o < mem_state_size; o += CHUNK)
			{
				Core_EnsureFree(CHUNK + 64 * 1024);
				mem_state[o / CHUNK] = (uint8*) memalign(32, CHUNK);
				fs_read(fd, mem_state[o / CHUNK], mem_state_size - o < CHUNK ? mem_state_size - o : CHUNK);
			}
			fs_close(fd);
			mem_state_crc = rom_crc;
			dbgio_printf("[ETATLU] %d\n", state_load(1));
#ifdef DC_SWORD
			{
				/* Zelda: Link already has his sword */
				extern void* g_pMemoryBuffers[]; uint8* r = (uint8*) g_pMemoryBuffers[DC_SWORD];
#define RB(o) r[(o) ^ 3]
				for (uint32 o = 0x100000; o < 0x130000; o += 4)
					if (RB(o) == 'Z' && RB(o+1) == 'E' && RB(o+2) == 'L' && RB(o+3) == 'D' && RB(o+4) == 'A' && RB(o+5) == 'Z')
					{
						uint32 b = o - 0x1C;
						dbgio_printf("[EPEE] %lx vie %d\n", (unsigned long) b, RB(b + 0x31));
						RB(b + 0x68) = 0x3B; RB(b + 0x71) |= 1; RB(b + 0x9D) |= 1;
						RB(b + 0x71) |= 0x10; RB(b + 0x9D) |= 0x10;
					}
			}
#endif
			mem_state_free();
		}
	}
	test_state = 0;
	Core_CacheGrow();
}
#endif

void Front_Service()
{
#if defined(DC_DUMPSTATE) || defined(DC_LOADSTATE)
	if (test_state)
	{
		test_state_service();
		return;
	}
#endif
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
	ui_wait_release();
	want_list = false;
	PauseMenu();
	if (auto_save)
		flush_saves();
	if (want_list)
		ShowGameList();
	ui_wait_release();
	ui_free_list();
	picture_free();
	if (!game_pending)
	{
		boxart_release();
		Core_CacheGrow();
	}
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
   List of games */

static char load_path[0x200];
static const char* roms_dir = "/cd";

static void ShowGameList()
{
	in_main_menu_system = true;
	if (game_loaded)
		Core_EnsureFree(1280 * 1024);	/* covers and music beside a paused game */
	StartMusic();
	if (ui_choose_game(roms_dir, game_loaded, load_path, sizeof(load_path)))
		game_pending = true;
	StopMusic();
	in_main_menu_system = false;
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

int main(int argc, char** argv)
{
	vid_set_mode(DM_640x480, PM_RGB565);
	pvr_init(&pvr_params);
	PVR_SET(PVR_PT_ALPHA_REF, 0x20);	/* decoupe alpha : texels quasi transparents jetes */
	pvr_set_bg_color(0.0f, 0.0f, 0.0f);
	/* default background plane at 0.0001: it hid far objects of the games */
	pvr_set_zclip(0.0000001f);
	/* the big blocks of the emulator first, before the heap is cut up */
	bool core_ok = Emu_Init();
	storage_init();
	gamedata_load();

	if (dir_exists("/cd/roms"))
		roms_dir = "/cd/roms";
	ui_backdrop = backdrop;
	ui_init();
	rom_filename[0] = 0;
	LoadSettings();
	if (!core_ok)
		ShowMsg("Mémoire insuffisante", "L'émulateur n'a pas pu réserver la mémoire de la Nintendo 64.");

#ifdef DC_AUTOROM
	strcpy(load_path, DC_AUTOROM);
	game_pending = true;
#endif
	while (1)
	{
		if (!game_pending)
			ShowGameList();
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
		ui_free_list();
		strcpy(rom_filename, load_path);
		rom_crc = 0;
		ui_loading(rom_filename);
		bool loaded = Emu_Load(rom_filename);
		if (!loaded)
		{
			ShowMsg("Ouverture impossible", "Ce fichier n'est pas un jeu Nintendo 64 lisible.");
			continue;
		}
		game_loaded = true;
		warned_once = false;
		rom_crc = Emu_RomKey();
		gamedata_add_recent(rom_filename);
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
		cache_grow = 0;
		toast("L + R + Start : menu", 5000);
		fps_window_start = 0;
		game_sound_start();
#ifdef DC_DIAG
		Diag_Start();
#endif
		Emu_Run();
#ifdef DC_DIAG
		Diag_Stop();
#endif
		game_sound_stop();
		Core_FreeTextures();
	}
	return 0;
}
