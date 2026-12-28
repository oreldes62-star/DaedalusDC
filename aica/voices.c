/* Voies materielles : cote ARM7. Voir voices.h */
#include "aica_cmd_iface.h"
#include "aica.h"
#include "voices.h"

#define ctrl    ((volatile hv_ctrl_t *)HV_CTRL)
#define NEV     64                       /* blocs en attente (64 x 5 ms) */
#define TARGET  4400                     /* avance visee : 100 ms */
#define MAXLVL  9700                     /* 220 ms */

typedef struct { unsigned char slot, start, ring, pad, tll, tlr, pad2, pad3; unsigned long pos, step; } evv_t;	/* 16 octets */
typedef struct { unsigned long dur, nv; evv_t v[HV_SLOTS]; } ev_t;

static ev_t * const ev = (ev_t *)0x22000;       /* zone reservee 0x22000 - 0x30000 */
static unsigned long ev_r, ev_w, ev_n, ev_level;
static int running;
static unsigned long next_t;             /* 24.8 */
static long stretch;                     /* 16.16 autour de 0 : > 0 joue plus lentement */
static unsigned long active, epoch, turn;
static unsigned char s_tl[HV_SLOTS], s_tr[HV_SLOTS];
static unsigned long s_oct[HV_SLOTS];

/* Horloge en echantillons (44100 Hz) : interruptions tous les 10 echantillons + compteur courant */
static unsigned long now(void) {
	unsigned long a, b, c;
	do {
		a = *(volatile unsigned long *)AICA_MEM_CLOCK;
		c = SNDREG32(0x2890) & 0xff;
		b = *(volatile unsigned long *)AICA_MEM_CLOCK;
	} while(a != b);
	c -= 256 - 10;
	if(c > 9) c = 0;
	return a * 10 + c;
}

static unsigned long to_fns(unsigned long step) {        /* 16.16 -> octave et fraction */
	int oct = 0;
	if(step < 64) step = 64;
	while(step >= 0x20000) { step >>= 1; oct++; }
	while(step < 0x10000) { step <<= 1; oct--; }
	return ((oct & 15) << 11) | ((step >> 6) & 1023);
}

static void key_off(int s) {
	int c = HV_FIRST_CH + s * 2;
	CHNREG32(c, 0) = CHNREG32(c, 0) & 0x3fff;
	CHNREG32(c + 1, 0) = (CHNREG32(c + 1, 0) & 0x3fff) | 0x8000;
}

static void key_on(const evv_t *v) {
	int s = v->slot, c = HV_FIRST_CH + s * 2, k;
	unsigned long base = ctrl->rings + (s * 2 + v->ring) * HV_RING * 2, f = to_fns(v->step);
	if(active & (1UL << s)) {               /* la puce ne voit les coupures qu'a l'echantillon suivant */
		unsigned long t0 = now();
		key_off(s);
		while(now() - t0 < 3) ;
	}
	for(k = 0; k < 2; k++) {
		CHNREG32(c + k, 4) = base & 0xffff;
		CHNREG32(c + k, 8) = 0;
		CHNREG32(c + k, 12) = HV_RING;
		CHNREG32(c + k, 16) = 0x1f;
		CHNREG32(c + k, 20) = 0x1f;
		CHNREG32(c + k, 24) = f;
		CHNREG8(c + k, 36) = k ? 0x0f : 0x1f;   /* tout a droite, tout a gauche */
		CHNREG8(c + k, 37) = 0x0f;
		CHNREG8(c + k, 40) = 0x24;
		CHNREG8(c + k, 41) = k ? v->tlr : v->tll;
	}
	CHNREG32(c, 0) = 0x4200 | (base >> 16);
	CHNREG32(c + 1, 0) = 0xc200 | (base >> 16);     /* les deux partent ensemble */
	s_tl[s] = v->tll; s_tr[s] = v->tlr; s_oct[s] = f;
	active |= 1UL << s;
	ctrl->starts++;
}

static unsigned long channel_pos(int ch) {
	int i;
	SNDREG8(0x280d) = ch;
	for(i = 0; i < 12; i++) __asm__ volatile("nop");
	return SNDREG32(0x2814) & 0xffff;
}

static void all_off(void) {
	int s;
	for(s = 0; s < HV_SLOTS; s++) if(active & (1UL << s)) key_off(s);
	active = 0;
}

/* Copie vers un anneau ; source et destination ont la meme parite de demi-mot */
static void copy_half(unsigned long d, unsigned long s, unsigned long n) {
	/* l'ARM7DI ne connait pas les acces de 16 bits : deux octets */
#define HALF() (((volatile unsigned char *)d)[0] = ((volatile unsigned char *)s)[0], ((volatile unsigned char *)d)[1] = ((volatile unsigned char *)s)[1])
	if(n && (d & 2)) { HALF(); d += 2; s += 2; n--; }
	{
		unsigned long w = n >> 1;
		unsigned long b8 = w >> 3; w &= 7;
		if(b8) __asm__ volatile(
			"1: ldmia %1!, {r3-r10}\n stmia %0!, {r3-r10}\n subs %2, %2, #1\n bne 1b\n"
			: "+r"(d), "+r"(s), "+r"(b8) : : "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "cc", "memory");
		while(w--) { *(volatile unsigned long *)d = *(volatile unsigned long *)s; d += 4; s += 4; }
	}
	if(n & 1) HALF();
}

static void receive(void) {
	unsigned long tail = ctrl->tail;
	while(tail != ctrl->head && ev_n < NEV) {
		hv_block_t *b = (hv_block_t *)(ctrl->inbox + tail);
		hv_voice_t *v = (hv_voice_t *)(b + 1);
		ev_t *e = ev + ev_w;
		unsigned long i;
		if(b->size == HV_WRAP) { tail = 0; ctrl->tail = 0; continue; }
		if(b->magic != HV_MAGIC || b->nv > HV_SLOTS) { tail = ctrl->head; break; }
		for(i = 0; i < b->nv; i++, v++) {
			unsigned long id = v->id, slot = id & 31, ring = (id >> 8) & 1, n = id >> 16;
			unsigned long pos = v->data >> 16, src = (unsigned long)b + (v->data & 0xffff);
			unsigned long base = ctrl->rings + (slot * 2 + ring) * HV_RING * 2, k = HV_RING - pos;
			evv_t *q = e->v + i;
			if(k > n) k = n;
			copy_half(base + pos * 2, src, k);
			if(n > k) copy_half(base, src + k * 2, n - k);
			q->slot = slot; q->start = (id >> 9) & 1; q->ring = ring;
			q->pos = pos; q->step = v->step;
			q->tll = v->tl; q->tlr = v->tl >> 8;
		}
		e->dur = b->dur; e->nv = b->nv;
		if(++ev_w == NEV) ev_w = 0;
		ev_n++; ev_level += b->dur;
		tail += b->size;
		ctrl->tail = tail;
		ctrl->blocks++;
	}
}

static void apply(const ev_t *e, unsigned long late) {
	unsigned long seen = 0, i;
	for(i = 0; i < e->nv; i++) {
		const evv_t *v = e->v + i;
		int s = v->slot, c = HV_FIRST_CH + s * 2;
		unsigned long step = v->step, f;
		seen |= 1UL << s;
		/* etirement : pas x (1 - stretch) */
		step -= (long)(step >> 4) * (stretch >> 4) >> 8;
		if(v->start) { evv_t w = *v; w.step = step; key_on(&w); continue; }
		if(!(active & (1UL << s))) continue;    /* repart au prochain depart envoye par le SH4 */
		if(((i ^ turn) & 3) == 0 && step > 2048) {             /* une note sur quatre : position reelle contre position prevue */
			long err = (long)((channel_pos(c) - v->pos - ((step * late) >> 16) + HV_RING / 2) & (HV_RING - 1)) - HV_RING / 2;
			long a = err < 0 ? -err : err;
			if(a > (long)ctrl->maxerr) ctrl->maxerr = a;
			if(a > 1500) {                  /* perdue : silence, le SH4 la fera repartir */
				key_off(s); active &= ~(1UL << s); ctrl->lost ^= 1UL << s; continue;
			}
			if(a > 6) {
				long corr = err << 5, lim = step >> 5;  /* rattrape l'ecart en douceur, au plus 3 % */
				if(corr > lim) corr = lim;
				if(corr < -lim) corr = -lim;
				step -= corr;
			}
		}
		f = to_fns(step);
		if(f != s_oct[s]) { CHNREG32(c, 24) = f; CHNREG32(c + 1, 24) = f; s_oct[s] = f; }
		if(v->tll != s_tl[s]) { CHNREG8(c, 41) = v->tll; s_tl[s] = v->tll; }
		if(v->tlr != s_tr[s]) { CHNREG8(c + 1, 41) = v->tlr; s_tr[s] = v->tlr; }
	}
	for(i = 0; i < HV_SLOTS; i++)
		if((active & ~seen) & (1UL << i)) key_off(i);
	active &= seen;
	turn++;
}

void hv_init(void) {
	ctrl->head = ctrl->tail = ctrl->enable = ctrl->ack = ctrl->lost = 0;
}

void hv_poll(void) {
	unsigned long t;
	if(ctrl->enable != epoch) {
		epoch = ctrl->enable;
		all_off();
		ev_r = ev_w = ev_n = ev_level = 0; running = 0; stretch = 0;
		ctrl->tail = 0; ctrl->maxerr = 0;
		ctrl->ack = epoch;
	}
	if(!epoch) return;
	t = now();
	receive();
	ctrl->busy += now() - t;
	t = now();
	if(!running) {
		if((ev_level >> 8) < TARGET) return;
		running = 1; next_t = t << 8;
	}
	while((long)((t << 8) - next_t) >= 0) {
		ev_t *e = ev + ev_r;
		long lvl;
		if(!ev_n) {                             /* plus rien a jouer : silence, on se remplit a nouveau */
			all_off(); running = 0; ctrl->breaks++; ev_level = 0;
			break;
		}
		lvl = ev_level >> 8;
		ctrl->level = lvl;
		{                                       /* meme principe que le flux logiciel : -13 % a +3 %, sans a-coup */
			long want = TARGET - lvl;
			if(want > -900 && want < 900) want = 0;
			else want = (want > 0 ? want - 900 : want + 900) * 3;
			if(want > 8500) want = 8500;
			if(want < -2000) want = -2000;
			stretch += (want - stretch) >> 5;
		}
		apply(e, ((t << 8) - next_t) >> 8);     /* la difference d'abord : 24.8 deborde toutes les 380 s */
		ctrl->busy += now() - t;
		next_t += e->dur + ((long)(e->dur >> 4) * (stretch >> 2) >> 10);
		ev_level -= e->dur;
		if(++ev_r == NEV) ev_r = 0;
		ev_n--;
		if(lvl > MAXLVL) {                      /* bien trop en avance : on saute, tout repart */
			while((ev_level >> 8) > TARGET && ev_n) {
				ev_level -= ev[ev_r].dur; ev_n--;
				if(++ev_r == NEV) ev_r = 0;
			}
			all_off(); next_t = t << 8; ctrl->late++; ctrl->breaks++;
		}
		t = now();
	}
}
