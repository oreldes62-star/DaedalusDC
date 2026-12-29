/* Diagnostic build: measures the real console and shows the result over the
   game. TMU2 gives the wall time, PRFC0 the active CPU cycles, PRFC1 one kind
   of stall at a time (a different one every second). */
#include "dc_kos.h"
#ifdef DC_DIAG
#include <dc/perfctr.h>
#include <stdio.h>
#include <string.h>
#include "dc_ui.h"
#include "../daedalus/Source/Core/DiagDC.h"

#define VERSION_DIAG "v33 diag 1"
#define PC0 (*(volatile uint32_t*) 0xff100008)
#define PC1 (*(volatile uint32_t*) 0xff100010)

static uint32_t us[DG_N], cy[DG_N], ev[DG_N], calls[DG_N];
static int cat = -1;
static uint32_t t_last, c_last, e_last;

int Diag_Switch(int k)
{
	const uint32_t t = (uint32_t) timer_us_gettime64(), c = PC0, e = PC1;
	const int old = cat;
	if (old >= 0) { us[old] += t - t_last; cy[old] += c - c_last; ev[old] += e - e_last; }
	t_last = t; c_last = c; e_last = e;
	cat = k;
	if (k >= 0) ++calls[k];
	return old;
}

/* one kind of stall per second */
enum { E_CODE, E_DATA, E_FPU, E_N };
static const perf_cntr_event_t ev_mode[E_N] = { PMCR_PIPELINE_FREEZE_BY_ICACHE_MISS_MODE,
	PMCR_PIPELINE_FREEZE_BY_DCACHE_MISS_MODE, PMCR_PIPELINE_FREEZE_BY_FPU_MODE };
static int ev_now = 0;

/* what is on the screen */
static int pct[DG_N], stall[E_N][DG_N + 1];
static char line1[96], line2[96], line3[96], top[2][96];
static bool ready = false;

/* sampler: where the main thread is, about 100 times a second, since the game started */
#define BIN 9			/* 512 bytes */
#define BINS 1536
static uint16_t hist[BINS];
static volatile uint32_t in_jit, in_c, cpu_jit, cpu_c, other;
void Dynarec_JitRange(uint32_t* lo, uint32_t* hi);
void Dynarec_DiagCounts(uint32_t* blocks, uint32_t* misses, uint32_t* interp);
unsigned Core_DiagClockMHz();

static void* sampler(void* p)
{
	kthread_t* m = (kthread_t*) p;
	static const uint8_t step[4] = { 7, 11, 9, 13 };
	unsigned n = 0;
	for (;;)
	{
		thd_sleep(step[n++ & 3]);
		if (cat < 0 || cat == DG_IDLE || cat == DG_PVR) continue;
		const uint32_t pc = CONTEXT_PC(m->context) & 0x1fffffff;
		uint32_t lo, hi;
		Dynarec_JitRange(&lo, &hi);
		const bool jit = pc >= lo && pc < hi;
		if (cat == DG_CPU) { if (jit) ++cpu_jit; else ++cpu_c; }
		if (jit) ++in_jit;
		else if (pc >= 0x0c010000 && pc < ((uint32_t) &_etext & 0x1fffffff))
		{
			const uint32_t b = (pc - 0x0c010000) >> BIN;
			if (b < BINS && hist[b] < 65535) ++hist[b];
			++in_c;
		}
		else ++other;
	}
	return NULL;
}

static uint32_t w_t0, w_vis, w_drawn;
static bool settle = false;

void Diag_Start()
{
	static bool once = false;
	if (!once)
	{
		once = true;
		kthread_attr_t a;
		memset(&a, 0, sizeof(a));
		a.create_detached = true; a.stack_size = 4096; a.prio = 1; a.label = "diag";
		thd_create_ex(&a, sampler, thd_get_current());
	}
	memset(hist, 0, sizeof(hist));
	in_jit = in_c = cpu_jit = cpu_c = other = 0;
	memset(us, 0, sizeof(us)); memset(cy, 0, sizeof(cy)); memset(ev, 0, sizeof(ev)); memset(calls, 0, sizeof(calls));
	memset(pct, 0, sizeof(pct)); memset(stall, 0, sizeof(stall));
	if (!perf_cntr_timer_enabled()) perf_cntr_timer_enable();
	perf_cntr_clear(PRFC1); ev_now = 0;
	perf_cntr_start(PRFC1, ev_mode[0], PMCR_COUNT_CPU_CYCLES);
	cat = -1; ready = false;
	Diag_Switch(DG_CPU);
	w_t0 = (uint32_t) timer_us_gettime64(); w_vis = w_drawn = 0;
}
void Diag_Stop() { if (cat >= 0) Diag_Switch(-1); }
void Diag_Drawn() { ++w_drawn; }

static int per(uint32_t a, uint32_t b) { return b ? (int) (((uint64_t) a * 100 + b / 2) / b) : 0; }

/* every emulated vertical blank */
void Diag_VBlank(unsigned vi_us)
{
	if (cat < 0) return;
	++w_vis;
	const uint32_t now = (uint32_t) timer_us_gettime64(), dt = now - w_t0;
	if (dt < 1000000) return;
	Diag_Switch(cat);
	uint32_t sum = 0, csum = 0, esum = 0;
	for (int k = 0; k < DG_N; ++k) { sum += us[k]; csum += cy[k]; esum += ev[k]; }
	for (int k = 0; k < DG_N; ++k)
	{
		pct[k] = per(us[k], sum);
		stall[ev_now][k] = cy[k] > 200000 ? per(ev[k], cy[k]) : -1;
	}
	stall[ev_now][DG_N] = per(esum, csum);
	const uint32_t mhz = Core_DiagClockMHz();
	const uint32_t f10 = (uint32_t) ((uint64_t) w_drawn * 10000000 / dt);
	const uint32_t gfx = us[DG_GFX] + us[DG_TEX];
	uint32_t bl, mi, in;
	Dynarec_DiagCounts(&bl, &mi, &in);
	snprintf(line1, sizeof(line1), "%s · SH4 %lu MHz · %lu,%lu img/s · vitesse %lu %%", VERSION_DIAG, (unsigned long) mhz,
		(unsigned long) f10 / 10, (unsigned long) f10 % 10, (unsigned long) ((uint64_t) w_vis * vi_us * 100 / dt));
	snprintf(line2, sizeof(line2), "3D %lu ms/image · N64 %lu ms/VI · son %lu ms/VI",
		(unsigned long) (w_drawn ? gfx / w_drawn / 1000 : 0), (unsigned long) (w_vis ? (us[DG_CPU] + us[DG_JIT]) / w_vis / 1000 : 0),
		(unsigned long) (w_vis ? us[DG_SND] / w_vis / 1000 : 0));
	const uint32_t cs = cpu_jit + cpu_c;
	snprintf(line3, sizeof(line3), "N64 : JIT %d %% / C %d %% · blocs %lu · ratés %lu · interp %lu",
		per(cpu_jit, cs), cs ? 100 - per(cpu_jit, cs) : 0, (unsigned long) bl, (unsigned long) mi, (unsigned long) in);
	/* the 8 busiest places of the C code */
	const uint32_t all = in_jit + in_c + other;
	int best[8];
	for (int n = 0; n < 8; ++n)
	{
		int b = -1;
		for (int i = 0; i < BINS; ++i)
		{
			bool used = false;
			for (int j = 0; j < n; ++j) used |= best[j] == i;
			if (!used && hist[i] && (b < 0 || hist[i] > hist[b])) b = i;
		}
		best[n] = b;
	}
	for (int l = 0; l < 2; ++l)
	{
		int o = 0;
		top[l][0] = 0;
		for (int n = l * 4; n < l * 4 + 4; ++n)
			if (best[n] >= 0)
				o += snprintf(top[l] + o, sizeof(top[l]) - o, "%s%03X=%lu,%lu", o ? "  " : "", (unsigned) best[n],
					(unsigned long) (hist[best[n]] * 1000ul / (all ? all : 1) / 10), (unsigned long) (hist[best[n]] * 1000ul / (all ? all : 1) % 10));
	}
#ifdef DC_DIAGLOG
	dbgio_printf("[DIAG] %s\n[DIAG] %s\n[DIAG] %s\n[DIAG] %s | %s\n", line1, line2, line3, top[0], top[1]);
	for (int k = 0; k < DG_N; ++k) dbgio_printf("[DIAG] cat %d : %d %% code %d data %d fpu %d appels %lu\n", k, pct[k], stall[0][k], stall[1][k], stall[2][k], (unsigned long) calls[k]);
#endif
	ready = true;
	ev_now = (ev_now + 1) % E_N;
	perf_cntr_clear(PRFC1);
	perf_cntr_start(PRFC1, ev_mode[ev_now], PMCR_COUNT_CPU_CYCLES);
	e_last = PC1;
	memset(us, 0, sizeof(us)); memset(cy, 0, sizeof(cy)); memset(ev, 0, sizeof(ev)); memset(calls, 0, sizeof(calls));
	w_vis = w_drawn = 0;
	w_t0 = now;
}

void Diag_Draw()
{
	if (!ready) return;
	static const char* const name[DG_N] = { "Processeur N64", "Traduction", "3D", "Textures", "Attente PowerVR", "Son", "Disque", "Repos" };
	static const char* const head[5] = { "", "temps", "code", "mém.", "calcul" };
	static char cell[DG_N + 2][5][24];
	const char* tab[(DG_N + 2) * 5];
	int n = 0;
	for (int c = 0; c < 5; ++c) tab[n++] = head[c];
	for (int k = 0; k <= DG_N; ++k)
	{
		if (k < DG_N) { tab[n++] = name[k]; sprintf(cell[k][0], "%d %%", pct[k]); }
		else { tab[n++] = "Ensemble"; strcpy(cell[k][0], ""); }
		tab[n++] = cell[k][0];
		for (int e = 0; e < E_N; ++e)
		{
			if (stall[e][k] < 0) strcpy(cell[k][1 + e], "-"); else sprintf(cell[k][1 + e], "%d", stall[e][k]);
			tab[n++] = cell[k][1 + e];
		}
	}
	const char* lines[5] = { line1, line2, line3, top[0], top[1] };
	ui_overlay_diag(tab, DG_N + 2, lines, 5);
}
#endif
