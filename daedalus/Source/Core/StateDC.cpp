// Etats sauvegardes : processeur, TLB, evenements, toute la memoire, EEPROM.
#include "stdafx.h"
#include "FrontDC.h"
#include "CPU.h"
#include "Memory.h"
#include "ROM.h"
#include "R4300.h"
#include "OSHLE/ultra_R4300.h"
#include "Registers.h"
#include "HLEAudio/HLEAudioState.h"

extern void R4300_CALL_TYPE R4300_SetCop1Enable( bool enable );
extern void Dynarec_InvalidateAll();
extern u32  CPU_GetEvents( u32 * out, u32 max );
extern void CPU_SetEvents( const u32 * in, u32 n );
extern u8 * Core_EepromRaw( u32 * size );
extern u32  MemoryRegionSizes[];
extern BOOL g_bSRAMUsed;

struct SStateHead
{
	u32 magic, version, crc1, crc2, ram, eeprom, events, sram;
	u32 ev[ 32 ];
};

bool Core_StateSave( FrontIO wr, void * ctx )
{
	SStateHead h;
	memset( &h, 0, sizeof( h ) );
	h.magic = 0x34364344; h.version = 1;
	h.crc1 = g_ROM.rh.CRC1; h.crc2 = g_ROM.rh.CRC2;
	h.ram = gRamSize; h.sram = g_bSRAMUsed;
	u8 * eep = Core_EepromRaw( &h.eeprom );
	h.events = CPU_GetEvents( h.ev, 16 );
	bool ok = wr( ctx, &h, sizeof( h ) ) && wr( ctx, &gCPUState, sizeof( gCPUState ) )
		&& wr( ctx, g_qwCCR, sizeof( g_qwCCR ) ) && wr( ctx, g_TLBs, sizeof( g_TLBs ) )
		&& wr( ctx, &gAudioHLEState, sizeof( gAudioHLEState ) );
	if( ok && h.eeprom ) ok = wr( ctx, eep, h.eeprom );
	for( u32 m = 1; ok && m < NUM_MEM_BUFFERS; m++ )
	{
		u32 n = m == MEM_RD_RAM ? gRamSize : MemoryRegionSizes[ m ];
		if( m == MEM_SRAM && !g_bSRAMUsed ) continue;
		for( u32 o = 0; ok && o < n; o += 65536 )
			ok = wr( ctx, (u8 *)g_pMemoryBuffers[ m ] + o, n - o < 65536 ? n - o : 65536 );
	}
	return ok;
}

bool gStateTouched = false;

bool Core_StateLoad( FrontIO rd, void * ctx )
{
	SStateHead h;
	if( !rd( ctx, &h, sizeof( h ) ) || h.magic != 0x34364344 || h.version != 1
		|| h.crc1 != g_ROM.rh.CRC1 || h.crc2 != g_ROM.rh.CRC2 || h.ram != gRamSize ) return false;
	u32 esize; u8 * eep = Core_EepromRaw( &esize );
	if( h.eeprom != esize || h.events > 16 ) return false;
	gStateTouched = true;
	{ extern void DMA_PI_Finish(); DMA_PI_Finish(); }	// une lecture en cours ecraserait la memoire rechargee
	bool ok = rd( ctx, &gCPUState, sizeof( gCPUState ) ) && rd( ctx, g_qwCCR, sizeof( g_qwCCR ) )
		&& rd( ctx, g_TLBs, sizeof( g_TLBs ) ) && rd( ctx, &gAudioHLEState, sizeof( gAudioHLEState ) );
	if( ok && esize ) ok = rd( ctx, eep, esize );
	for( u32 m = 1; ok && m < NUM_MEM_BUFFERS; m++ )
	{
		u32 n = m == MEM_RD_RAM ? gRamSize : MemoryRegionSizes[ m ];
		if( m == MEM_SRAM && !h.sram ) continue;
		for( u32 o = 0; ok && o < n; o += 65536 )
			ok = rd( ctx, (u8 *)g_pMemoryBuffers[ m ] + o, n - o < 65536 ? n - o : 65536 );
	}
	if( !ok ) return false;
	g_bSRAMUsed = h.sram;
	extern void AudioDC_StateLoaded();
	AudioDC_StateLoaded();
	CPU_SetEvents( h.ev, h.events );
	u32 sr = g_qwCPR[0][C0_SR]._u32[0];
	R4300_SetCop1Enable( ( sr & SR_CU1 ) != 0 );
	Dynarec_InvalidateAll();
	CPU_SetPC( gCPUState.CurrentPC );
	if( esize ) Front_SaveChanged( SAVE_EEPROM );
	if( h.sram ) Front_SaveChanged( SAVE_SRAM );
	return true;
}
