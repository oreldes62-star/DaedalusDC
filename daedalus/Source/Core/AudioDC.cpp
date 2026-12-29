// Son : listes audio N64 executees en C (HLEAudio, repris de DaedalusX64),
// file d'attente de l'interface audio modelisee sur le compteur du processeur.
#include "stdafx.h"
extern u64 Core_TimeUs();
#include "FrontDC.h"
#include "DiagDC.h"
#include "CPU.h"
#include "Memory.h"
#include "ROM.h"
#include "OSHLE/ultra_rcp.h"
#include "OSHLE/ultra_R4300.h"

extern void Audio_Ucode();
extern void Audio_Reset();

int  gFrontAudioRate = 32000;
u32  gStatAudUs = 0;
static u32 s_end0, s_end1;		// fin du tampon en cours / du dernier tampon (COUNT)
static bool s_busy;

static inline u32 Count() { return *(u32 *)&g_qwCPR[0][C0_COUNT]; }

void AudioDC_Reset()
{
	Audio_Reset();
	s_busy = false;
	s_end0 = s_end1 = 0;
	gFrontAudioRate = 32000;
}

void AudioDC_ProcessAList()
{
	if( !gFrontSound ) return;
	DIAG( DG_SND );
	u64 t0 = Core_TimeUs();
	Audio_Ucode();
	gStatAudUs += u32( Core_TimeUs() - t0 );
}

void AudioDC_StateLoaded() { s_busy = false; }

static u32 CountsFor( u32 bytes )
{
	return u32( (u64)( bytes / 4 ) * Core_CountsPerSecond() / gFrontAudioRate );
}

void AudioDC_LenChanged()
{
	u32 dac = Memory_AI_GetRegister( AI_DACRATE_REG ) & 0x3FFF;
	u32 clock = g_ROM.nTvType == 0 ? 49656530 : 48681812;	// PAL / NTSC
	if( dac > 100 )
	{
		int rate = int( clock / ( dac + 1 ) );
		if( rate >= 4000 && rate <= 48500 ) gFrontAudioRate = rate;
	}
	u32 addr = Memory_AI_GetRegister( AI_DRAM_ADDR_REG ) & 0x00FFFFF8;
	u32 len  = Memory_AI_GetRegister( AI_LEN_REG ) & 0x3FFF8;
	if( !len || addr + len > gRamSize ) return;

	u32 now = Count();
	if( !s_busy || s32( s_end1 - now ) <= 0 ) s_end1 = now;
	s_end0 = s_end1;
	s_end1 += CountsFor( len );
	if( s_end0 == now ) s_end0 = s_end1;
	s_busy = true;

	if( gFrontSound ) Front_AudioPush( (const u32 *)( g_pu8RamBase + addr ), len / 4 );
}

u32 AudioDC_ReadLength()
{
	if( !s_busy ) return 0;
	u32 now = Count();
	s32 left = s32( s_end0 - now );
	if( left <= 0 ) left = s32( s_end1 - now );
	if( left <= 0 ) { s_busy = false; return 0; }
	return u32( (u64)left * gFrontAudioRate / Core_CountsPerSecond() ) * 4 & ~7u;
}

u32 AudioDC_ReadStatus()
{
	if( !s_busy ) return 0;
	u32 now = Count();
	if( s32( s_end1 - now ) <= 0 ) return 0;
	bool full = s_end0 != s_end1 && s32( s_end0 - now ) > 0;
	return 0x40000000 | ( full ? 0x80000001 : 0 );
}
