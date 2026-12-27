/* Box art shown next to the ROM list.

   Images live on the disc as /cd/boxart/<rom name without extension>.bmp
   (24-bit BMP, at most 256x256; tools/fetch_boxart.py makes them).
   A low priority thread reads them from the disc into a small cache, the
   picture under the cursor first, then its neighbours: the menu itself never
   waits for the disc. One 256x256 RGB565 texture in video RAM is reused. */

#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>

#include "dc_kos.h"
#include <kos/thread.h>
#include <kos/mutex.h>

#include "dc_boxart.h"
#include "dc_storage.h"

#define BOXART_TEX_SIZE   256
#define NCOVER 10

enum { EMPTY, LOADING, READY, MISSING };
struct Cover {
	char rom[256];
	int mode, state, w, h;
	uint32_t used;
	uint16_t *pix;                 /* w x h, RGB565 */
};

static pvr_ptr_t tex = NULL;
static pvr_poly_hdr_t hdr;
static Cover cover[NCOVER];            /* protected by lock */
static mutex_t lock = MUTEX_INITIALIZER;
static kthread_t *worker = NULL;
static volatile bool worker_run = false;
static uint32_t clock_use = 0;

static char wanted[256];               /* ROM the cursor is on */
static char near_rom[2][256];          /* read ahead */
static int near_next = 0;
static char shown[256];                /* ROM whose cover is in tex */
static int shown_mode = -1;
static bool have_image = false;
static int img_w = 0, img_h = 0;
static int mode = 0;                   /* 0: box art, 1: title screen */

static const char *const dirs[2] = { "/cd/boxart", "/cd/titles" };

void boxart_set_mode(int m) { mode = m; }
int boxart_get_mode() { return mode; }

static bool boxart_init()
{
	if (tex)
		return true;
	tex = pvr_mem_malloc(BOXART_TEX_SIZE * BOXART_TEX_SIZE * 2);
	if (!tex)
		return false;
	pvr_poly_cxt_t cxt;
	pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED,
	                 BOXART_TEX_SIZE, BOXART_TEX_SIZE, tex, PVR_FILTER_BILINEAR);
	pvr_poly_compile(&hdr, &cxt);
	return true;
}

static uint32_t rd32(const uint8_t *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t) p[3] << 24); }
static uint16_t rd16(const uint8_t *p) { return p[0] | (p[1] << 8); }

/* Load a 24-bit uncompressed BMP. Returns the pixels (malloc) or NULL. */
static uint16_t *load_cover(const char *path, int *pw, int *ph)
{
	file_t fd = fs_open(path, O_RDONLY);
	if (fd == FILEHND_INVALID)
		return NULL;
	uint16_t *pix = NULL;
	int size = fs_total(fd);
	uint8_t *buf = size > 54 && size < 260000 ? (uint8_t *) memalign(32, (size + 31) & ~31) : NULL;
	int got = 0;
	/* small reads: the disc is never held for long */
	while (buf && got < size && worker_run) {
		int n = size - got < 16384 ? size - got : 16384;
#ifdef DC_SLOWCD
		thd_sleep(DC_SLOWCD);
#endif
		if (fs_read(fd, buf + got, n) != n)
			break;
		got += n;
	}
	fs_close(fd);
	if (buf && got == size && buf[0] == 'B' && buf[1] == 'M' && rd16(buf + 28) == 24 && rd32(buf + 30) == 0) {
		uint32_t offset = rd32(buf + 10);
		int32_t w = (int32_t) rd32(buf + 18), h = (int32_t) rd32(buf + 22);
		bool top_down = h < 0;
		if (top_down)
			h = -h;
		uint32_t stride = (w * 3 + 3) & ~3u;
		if (w > 0 && h > 0 && w <= BOXART_TEX_SIZE && h <= BOXART_TEX_SIZE && offset <= (uint32_t) size && stride * h <= size - offset
		    && (pix = (uint16_t *) malloc(w * h * 2))) {
			for (int32_t r = 0; r < h; ++r) {
				uint16_t *dst = pix + (top_down ? r : h - 1 - r) * w;
				const uint8_t *src = buf + offset + r * stride;
				for (int32_t x = 0; x < w; ++x, src += 3)
					dst[x] = ((src[2] >> 3) << 11) | ((src[1] >> 2) << 5) | (src[0] >> 3);
			}
			*pw = w;
			*ph = h;
		}
	}
	free(buf);
	return pix;
}

static Cover *find(const char *rom, int m)
{
	for (int i = 0; i < NCOVER; ++i)
		if (cover[i].state != EMPTY && cover[i].mode == m && !strcmp(cover[i].rom, rom))
			return &cover[i];
	return NULL;
}

/* Next picture to read: cursor first, then neighbours. Lock held. */
static Cover *next_job()
{
	const char *rom[3] = { wanted, near_rom[0], near_rom[1] };
	for (int k = 0; k < 3; ++k) {
		if (!rom[k][0] || find(rom[k], mode))
			continue;
		Cover *c = NULL;
		for (int i = 0; i < NCOVER; ++i)
			if (!c || cover[i].state == EMPTY || (c->state != EMPTY && cover[i].used < c->used))
				c = &cover[i];
		free(c->pix);
		c->pix = NULL;
		snprintf(c->rom, sizeof(c->rom), "%s", rom[k]);
		c->mode = mode;
		c->state = LOADING;
		c->used = ++clock_use;
		return c;
	}
	return NULL;
}

static void *worker_main(void *)
{
	while (worker_run) {
		mutex_lock(&lock);
		Cover *c = next_job();
		mutex_unlock(&lock);
		if (!c) {
			thd_sleep(20);
			continue;
		}
		/* only this thread changes the entry while it is LOADING */
		char name[200], path[300];
		storage_rom_basename(c->rom, name, sizeof(name));
		/* the picture asked for, else the other one */
		snprintf(path, sizeof(path), "%s/%s.bmp", dirs[c->mode], name);
		uint16_t *pix = load_cover(path, &c->w, &c->h);
		if (!pix) {
			snprintf(path, sizeof(path), "%s/%s.bmp", dirs[c->mode ^ 1], name);
			pix = load_cover(path, &c->w, &c->h);
		}
		mutex_lock(&lock);
		c->pix = pix;
		c->state = pix ? READY : MISSING;
		mutex_unlock(&lock);
	}
	return NULL;
}

void boxart_release()
{
	if (worker) {
		worker_run = false;
		thd_join(worker, NULL);
		worker = NULL;
	}
	for (int i = 0; i < NCOVER; ++i) {
		free(cover[i].pix);
		cover[i].pix = NULL;
		cover[i].state = EMPTY;
	}
	wanted[0] = near_rom[0][0] = near_rom[1][0] = '\0';
}

void boxart_select(const char *rom_path)
{
	if (!rom_path)
		rom_path = "";
	if (strcmp(wanted, rom_path) != 0) {
		mutex_lock(&lock);
		snprintf(wanted, sizeof(wanted), "%s", rom_path);
		near_rom[0][0] = near_rom[1][0] = '\0';
		mutex_unlock(&lock);
	}
}

void boxart_prefetch(const char *rom_path)
{
	if (!rom_path || !strcmp(near_rom[0], rom_path) || !strcmp(near_rom[1], rom_path))
		return;
	mutex_lock(&lock);
	snprintf(near_rom[near_next], sizeof(near_rom[0]), "%s", rom_path);
	near_next ^= 1;
	mutex_unlock(&lock);
}

void boxart_draw(float x, float y, float max_w, float max_h, float z)
{
	if (!wanted[0] || !boxart_init())
		return;
	if (!worker) {
		kthread_attr_t attr = { false, 32 * 1024, NULL, PRIO_DEFAULT + 5, "boxart", false };
		worker_run = true;
		worker = thd_create_ex(&attr, worker_main, NULL);
		if (!worker)
			return;
	}

	if (shown_mode != mode || strcmp(wanted, shown) != 0) {
		have_image = false;
		mutex_lock(&lock);
		Cover *c = find(wanted, mode);
		if (c)
			c->used = ++clock_use;
		if (c && c->state == READY) {
			/* We are inside an open display list, where the store queues
			   feed the TA: upload with plain 32-bit writes instead of sq_cpy. */
			for (int r = 0; r < c->h; ++r) {
				volatile uint32_t *dst = (volatile uint32_t *) ((uint16_t *) tex + r * BOXART_TEX_SIZE);
				const uint16_t *src = c->pix + r * c->w;
				for (int i = 0; i < c->w; i += 2)
					*dst++ = src[i] | (i + 1 < c->w ? (uint32_t) src[i + 1] << 16 : 0);
			}
			img_w = c->w;
			img_h = c->h;
			have_image = true;
		}
		if (c && c->state >= READY) {
			snprintf(shown, sizeof(shown), "%s", wanted);
			shown_mode = mode;
		}
		mutex_unlock(&lock);
	}
	if (!have_image)
		return;

	/* Fit inside the box, keep the aspect ratio, centre it. */
	float scale = max_w / img_w;
	if (img_h * scale > max_h)
		scale = max_h / img_h;
	float w = img_w * scale, h = img_h * scale;
	float x1 = x + (max_w - w) / 2, y1 = y + (max_h - h) / 2;
	float x2 = x1 + w, y2 = y1 + h;
	float u2 = (float) img_w / BOXART_TEX_SIZE, v2 = (float) img_h / BOXART_TEX_SIZE;

	pvr_vertex_t v;
	pvr_prim(&hdr, sizeof(hdr));
	v.argb = 0xffffffff;
	v.oargb = 0;
	v.z = z;
	v.flags = PVR_CMD_VERTEX;
	v.x = x1; v.y = y2; v.u = 0;  v.v = v2; pvr_prim(&v, sizeof(v));
	v.x = x1; v.y = y1; v.u = 0;  v.v = 0;  pvr_prim(&v, sizeof(v));
	v.x = x2; v.y = y2; v.u = u2; v.v = v2; pvr_prim(&v, sizeof(v));
	v.flags = PVR_CMD_VERTEX_EOL;
	v.x = x2; v.y = y1; v.u = u2; v.v = 0;  pvr_prim(&v, sizeof(v));
}
