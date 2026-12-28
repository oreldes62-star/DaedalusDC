//*****************************************************************************
// Notes jouees par la puce sonore : cote SH4 (voir aica/voices.h)
//
// Dans Zelda, chaque note de musique ou bruitage suit toujours les quatre memes
// commandes : reechantillonnage, deux reglages d'enveloppe, dosage. Au lieu de les
// calculer, on envoie a la puce les echantillons decodes, le pas et les volumes.
// Tout le reste (reverberation, cas particuliers) garde le melange logiciel.
//*****************************************************************************
#include "HwVoices.h"
#include <string.h>
#include <stdlib.h>
#include <malloc.h>
#include <kos/thread.h>
#include <arch/cache.h>
#include <dc/spu.h>
#include <dc/g2bus.h>
#include <dc/sound/sound.h>
#include "Core/Memory.h"
#include "HLEAudio/HLEAudioInternal.h"
#include "HLEAudio/HLEAudioState.h"
extern "C" {
#include "../../../aica/voices.h"
}

#define REG( f )	( SPU_RAM_UNCACHED_BASE + HV_CTRL + offsetof( hv_ctrl_t, f ) )
#ifdef DC_STAT
#include <kos/dbgio.h>
u32 gHvNotes = 0, gHvSoft = 0, gHvBytes = 0;
bool sReadyStat();
void HwVoices_Stat()
{
	if( !sReadyStat() ) return;
	dbgio_printf( "[VOIX] notes=%lu logiciel=%lu octets=%lu | file=%lu trous=%lu departs=%lu ecart=%lu blocs=%lu retard=%lu arm=%lu%%\n", gHvNotes, gHvSoft, gHvBytes,
		g2_read_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 28 ), g2_read_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 24 ), g2_read_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 32 ),
		g2_read_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 36 ), g2_read_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 40 ), g2_read_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 44 ), g2_read_32( REG( busy ) ) / 441 );
	g2_write_32( REG( busy ), 0 );
	g2_write_32( SPU_RAM_UNCACHED_BASE + HV_CTRL + 36, 0 ); gHvNotes = gHvSoft = gHvBytes = 0;
}
#endif
extern int gFrontAudioRate;

bool gHwVoices = false;

static const u32 STAGE = 28672, UPDATE_MAX = 14336, HEAD = sizeof( hv_block_t ) + HV_SLOTS * sizeof( hv_voice_t );

static bool sReady = false, sFailed = false;
static u32 sInbox = 0, sRings = 0;
static u8 * sStage[2];
static u32 sCur = 0, sUsed = 0, sFill = 0;		// tampon courant, octets prets, octets du bloc en cours
static u32 sNv = 0, sHead = 0, sBreaks = 0, sUpdate = 0, sLost = 0;
static volatile bool sBusy = false;
static struct { u32 addr, last; u16 pos; u8 ring; } sSlot[ HV_SLOTS ];

#ifdef DC_STAT
bool sReadyStat() { return gHwVoices; }
#endif

static u8 sTl[ 256 ];			// attenuation : 16 pas par division par deux (0,376 dB)
static inline u32 Tl( u32 v )	// volume 0 a 65535
{
	if( v < 16 ) return 255;
	u32 sh = 0; while( v < 0x8000 ) { v <<= 1; sh += 16; }
	const u32 t = sh + sTl[ ( v >> 7 ) & 255 ];
	return t > 255 ? 255 : t;
}

static bool Init()
{
	if( sReady ) return true;
	if( sFailed ) return false;
	sFailed = true;
	sInbox = snd_mem_malloc( HV_INBOX );
	sRings = snd_mem_malloc( HV_SLOTS * 2 * HV_RING * 2 );
	for( int i = 0; i < 2; i++ ) sStage[i] = (u8 *)memalign( 32, STAGE );
	if( !sInbox || !sRings || !sStage[0] || !sStage[1] )
	{
		if( sInbox ) snd_mem_free( sInbox );
		if( sRings ) snd_mem_free( sRings );
		free( sStage[0] ); free( sStage[1] );
		return false;
	}
	for( int i = 0; i < 256; i++ )		// 16 x log2( 512 / ( 256 + i ) ), par produits successifs
	{
		u32 n = 0, x = ( 256 + i ) << 14;	// x 2^(1/16) jusqu'a depasser 512
		while( n < 16 && x < ( 501u << 14 ) ) { x += (u32)( ( (u64)x * 2903 ) >> 16 ); n++; }
		sTl[i] = n;
	}
	g2_write_32( REG( enable ), 0 );
	for( int k = 0; k < 50 && g2_read_32( REG( ack ) ) != 0; k++ ) thd_sleep( 1 );
	g2_write_32( REG( head ), 0 );
	g2_write_32( REG( inbox ), sInbox );
	g2_write_32( REG( rings ), sRings );
	g2_write_32( REG( breaks ), 0 );
	g2_write_32( REG( lost ), 0 );
	g2_write_32( REG( enable ), 1 );
	for( int k = 0; k < 50 && g2_read_32( REG( ack ) ) != 1; k++ ) thd_sleep( 1 );
	if( g2_read_32( REG( ack ) ) != 1 ) return false;	// ce n'est pas notre programme
	sHead = 0; sBreaks = 0; sLost = 0; sFailed = false; sReady = true;
	return true;
}

static void DmaDone( void * h ) { g2_write_32( REG( head ), (u32)h ); sBusy = false; }

static void RestartAll() { for( int i = 0; i < HV_SLOTS; i++ ) sSlot[i].last = 0; }

static void Flush()
{
	if( !sUsed ) return;
	while( sBusy ) thd_pass();
	u8 * b = sStage[ sCur ]; const u32 n = sUsed;
	sUsed = 0; sCur ^= 1;
	const u32 tail = g2_read_32( REG( tail ) );
	u32 at = sHead;
	if( at >= tail )
	{
		if( at + n + 32 > HV_INBOX )
		{
			if( n + 32 > tail ) { RestartAll(); return; }
			g2_write_32( SPU_RAM_UNCACHED_BASE + sInbox + at, HV_WRAP );
			at = 0;
		}
	}
	else if( at + n + 32 > tail ) { RestartAll(); return; }		// boite pleine : l'ARM ne suit pas
	sHead = at + n;
	dcache_flush_range( (uintptr_t)b, n );
	sBusy = true;
	if( spu_dma_transfer( b, sInbox + at, n, 0, DmaDone, (void *)sHead ) < 0 )
	{
		spu_memload_sq( sInbox + at, b, n );
		DmaDone( (void *)sHead );
	}
}

static void StartBlock() { sFill = HEAD; sNv = 0; }

void HwVoices_BeginList( bool wanted )
{
	const bool was = gHwVoices;
	gHwVoices = wanted && Init();
	if( !gHwVoices ) return;
	const u32 br = g2_read_32( REG( breaks ) );
	if( !was || br != sBreaks ) { sBreaks = br; RestartAll(); }
	const u32 lost = g2_read_32( REG( lost ) );
	for( u32 d = lost ^ sLost, i = 0; d; d >>= 1, i++ ) if( d & 1 ) sSlot[i].last = 0;
	sLost = lost;
	StartBlock();
}

void HwVoices_EndList() { if( gHwVoices ) Flush(); }

void HwVoices_Stop()
{
	gHwVoices = false;
	if( !sReady ) return;
	while( sBusy ) thd_pass();
	g2_write_32( REG( enable ), 0 );
	snd_mem_free( sInbox ); snd_mem_free( sRings );
	free( sStage[0] ); free( sStage[1] );
	sReady = false; sUsed = 0;
}

void HwVoices_EndUpdate( u32 samples )
{
	hv_block_t * h = (hv_block_t *)( sStage[ sCur ] + sUsed );
	h->size = ( sFill + 31 ) & ~31;
	h->dur = (u32)( (u64)samples * 44100 * 256 / gFrontAudioRate );
	h->nv = sNv; h->magic = HV_MAGIC;
	sUsed += h->size; sUpdate++;
	if( sUsed + UPDATE_MAX > STAGE ) Flush();
	StartBlock();
}

u32 HwVoices_Note( const u32 * r, u32 left )
{
	if( left < 6 || sNv >= HV_SLOTS ) return 0;
	const u32 * p = r;
	u32 cmds = 4;
	// Filtre passe-bas entre les deux (deux commandes) : deja saute par le son allege
	if( ( ( r[2] >> 24 ) & 31 ) == 7 )
	{
		if( ( ( r[4] >> 24 ) & 31 ) != 7 || ( ( r[2] >> 16 ) & 0xFF ) < 2 || ( ( r[4] >> 16 ) & 0xFF ) > 1 || ( r[4] & 0xFFFF ) != gAudioHLEState.OutBuffer ) return 0;
		p += 4; cmds = 6;
	}
	if( ( ( p[2] >> 24 ) & 31 ) != 0x12 || ( ( p[4] >> 24 ) & 31 ) != 0x16 || ( ( p[6] >> 24 ) & 31 ) != 0x13 ) return 0;
	if( p[6] & 3 ) return 0;									// son inverse sur un cote
	if( ( ( p[6] >> 12 ) & 0xFF0 ) != gAudioHLEState.OutBuffer ) return 0;
	const u32 steps = ( ( ( p[6] >> 8 ) & 0xFF ) + 15 ) >> 4;
	const u32 n = ( ( gAudioHLEState.Count + 0xF ) & 0xFFF0 ) >> 1;
	const u32 flags = ( r[0] >> 16 ) & 0xFF, pitch = ( r[0] & 0xFFFF ) * 2, addr = r[1] & 0xFFFFFF;

	// Note deja connue, ou la place la plus ancienne
	u32 s = HV_SLOTS, old = 0;
	for( u32 i = 0; i < HV_SLOTS; i++ )
	{
		if( sSlot[i].addr == addr ) { s = i; break; }
		if( sSlot[i].last < sSlot[old].last ) old = i;
	}
	const u32 upd = sUpdate + 2;
	if( s == HV_SLOTS ) { if( sSlot[old].last >= upd - 1 ) return 0; s = old; sSlot[s].addr = addr; sSlot[s].last = 0; }
	else if( sSlot[s].last == upd ) return 0;					// deux fois la meme note : cas inconnu

	u32 src = ( gAudioHLEState.InBuffer >> 1 ) - 1;					// index logique ; le jeu range par paires inversees
	u32 acc = 0; s16 * buf = (s16 *)gAudioHLEState.Buffer;
	if( flags & 1 ) buf[ src ^ 1 ] = 0;
	else { buf[ src ^ 1 ] = ( (s16 *)rdram )[ ( addr >> 1 ) ^ 1 ]; acc = *(u16 *)( rdram + addr + 10 ); }
	const u32 total = n * pitch + acc, used = total >> 16;
	if( used > 2048 || src + used + 2 > sizeof( gAudioHLEState.Buffer ) / 2 || sFill + used * 2 + 8 > UPDATE_MAX ) return 0;

	bool start = false;
	if( sSlot[s].last != upd - 1 || ( flags & 1 ) ) { start = true; sSlot[s].ring ^= 1; sSlot[s].pos = 0; }
	sSlot[s].last = upd;

	// Echantillons remis dans l'ordre, meme parite que leur place dans l'anneau
	u8 * blk = sStage[ sCur ] + sUsed;
	u32 pos = sSlot[s].pos, at = sFill + ( pos & 1 ) * 2, m = used, i = src;
	const u32 data = at;
	s16 * d = (s16 *)( blk + at );
	if( ( pos & 1 ) && m ) { *d++ = buf[ i ^ 1 ]; i++; m--; }
	u32 * w = (u32 *)d;
	const u32 * q = (const u32 *)buf + ( i >> 1 );
	if( i & 1 )	{ u32 a = *q++; for( u32 k = m >> 1; k; k-- ) { const u32 b = *q++; *w++ = ( a & 0xFFFF ) | ( b & 0xFFFF0000 ); a = b; } }
	else for( u32 k = m >> 1; k; k-- ) { const u32 a = *q++; *w++ = ( a >> 16 ) | ( a << 16 ); }
	if( m & 1 ) *(s16 *)w = buf[ ( src + used - 1 ) ^ 1 ];
	sFill = ( at + used * 2 + 3 ) & ~3;
	( (s16 *)rdram )[ ( addr >> 1 ) ^ 1 ] = buf[ ( src + used ) ^ 1 ];
	*(u16 *)( rdram + addr + 10 ) = (u16)total;

	// Volumes au milieu du morceau
	const s32 dl = (s16)( p[3] >> 16 ), dr = (s16)p[3];
	const u32 vl = (u16)( ( p[5] >> 16 ) + dl * (s32)steps ), vr = (u16)( p[5] + dr * (s32)steps );

	hv_voice_t * v = (hv_voice_t *)( blk + sizeof( hv_block_t ) ) + sNv++;
	v->id = s | (u32)sSlot[s].ring << 8 | ( start ? 0x200 : 0 ) | used << 16;
	v->step = (u32)( (u64)pitch * gFrontAudioRate / 44100 );
	v->tl = Tl( vl ) | Tl( vr ) << 8;
	v->data = data | pos << 16;
	sSlot[s].pos = ( pos + used ) & ( HV_RING - 1 );
#ifdef DC_STAT
	gHvNotes++; gHvBytes += used * 2;
#endif
	return cmds;
}
