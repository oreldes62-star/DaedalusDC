// FlashRAM 128 Ko (cartouches qui sauvent en flash), d'apres le comportement
// decrit par mupen64plus. Contenu garde dans l'ordre des octets N64.
#include "stdafx.h"
#include "FrontDC.h"
#include "Memory.h"
#include "ROM.h"

enum { FL_NONE, FL_ERASE, FL_WRITE, FL_READ, FL_STATUS };
static u8 *  sFlash = NULL;
static int   sMode = FL_NONE;
static u32   sOffset = 0, sWritePtr = 0;
static u64   sStatus = 0;
static u32   sStatusWords[ 2 ];

bool Flash_Active() { return sFlash != NULL; }

void Flash_Open( bool on )
{
	delete [] sFlash;
	sFlash = NULL;
	sMode = FL_NONE; sStatus = 0;
	if( !on ) return;
	sFlash = new u8[ 0x20000 ];
	if( !Front_LoadSave( SAVE_FLASH, sFlash, 0x20000 ) ) memset( sFlash, 0xFF, 0x20000 );
}

u8 * Flash_Data() { return sFlash; }

void Flash_Command( u32 c )
{
	switch( c & 0xFF000000 )
	{
	case 0x4B000000: sOffset = ( c & 0xFFFF ) * 128; break;
	case 0x78000000: sMode = FL_ERASE; sStatus = 0x1111800800C20000ULL; break;
	case 0xA5000000: sOffset = ( c & 0xFFFF ) * 128; sStatus = 0x1111800400C20000ULL; break;
	case 0xB4000000: sMode = FL_WRITE; break;
	case 0xD2000000:
		if( sOffset + 128 > 0x20000 ) break;
		if( sMode == FL_ERASE ) { memset( sFlash + sOffset, 0xFF, 128 ); Front_SaveChanged( SAVE_FLASH ); }
		else if( sMode == FL_WRITE && sWritePtr + 128 <= gRamSize )
		{
			for( u32 i = 0; i < 128; i++ ) sFlash[ sOffset + i ] = g_pu8RamBase[ ( sWritePtr + i ) ^ 3 ];
			Front_SaveChanged( SAVE_FLASH );
		}
		break;
	case 0xE1000000: sMode = FL_STATUS; sStatus = 0x1111800100C20000ULL; break;
	case 0xF0000000: sMode = FL_READ; sStatus = 0x11118004F0000000ULL; break;
	case 0x3C000000: break;		// effacement complet : prepare seulement
	}
}

void * Flash_StatusPtr( u32 offset )
{
	sStatusWords[ 0 ] = u32( sStatus >> 32 );
	sStatusWords[ 1 ] = u32( sStatus );
	return &sStatusWords[ ( offset >> 2 ) & 1 ];
}

// cartouche -> RAM
void Flash_DmaRead( u32 dram, u32 cart, u32 len )
{
	if( dram + len > gRamSize ) return;
	if( sMode == FL_STATUS )
	{
		u32 * d = (u32 *)( g_pu8RamBase + ( dram & ~3 ) );
		d[0] = u32( sStatus >> 32 ); if( len > 4 ) d[1] = u32( sStatus );
		return;
	}
	if( sMode != FL_READ ) return;
	u32 src = ( cart & 0xFFFF ) * 2;
	for( u32 i = 0; i < len && src + i < 0x20000; i++ ) g_pu8RamBase[ ( dram + i ) ^ 3 ] = sFlash[ src + i ];
}

// RAM -> cartouche : en mode ecriture, retient la page a recopier
void Flash_DmaWrite( u32 dram, u32 cart, u32 len )
{
	if( sMode == FL_WRITE ) sWritePtr = dram;
}
