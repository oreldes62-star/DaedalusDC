/*
Copyright (C) 2006 StrmnNrmn

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/

#include "stdafx.h"
#include "../Core/DiagDC.h"
#include <malloc.h>
#include <new>
#include <kos/thread.h>
#include <kos/sem.h>
#include <kos/dbgio.h>
extern u32 CPU_GetVerticalInterruptCount();
#include "ROMFileCache.h"
#ifdef DC_STAT
#include <arch/timer.h>
#endif

#include "ROMFile.h"

#include "DaedMathUtil.h"

#include "Debug/DBGConsole.h"

namespace
{
	static const u32	CHUNK_SIZE = 32 * 1024;
	static const u32	MIN_CHUNKS = 64;					// 2 Mo
	static const u32	RESERVE = 1152 * 1024;		// laisse au reste du programme (le code recompile a deja sa place)
	static const u32	READ_AHEAD = 8;

	static const u32	INVALID_ADDRESS = u32( ~0 );
}

u32 gRomChunkReads = 0;
static ROMFileCache * sInstance = NULL;
static void NewHandler()
{
	// Plus de memoire : le cache de la ROM rend une tranche
	if( !sInstance || !sInstance->ReleaseSegment() ) std::set_new_handler( NULL );
}
// malloc() n'appelle pas NewHandler : a demander avant un travail en C (compression d'une sauvegarde)
bool Core_EnsureFree( u32 bytes )
{
	for( ;; )
	{
		void * p = malloc( bytes );
		if( p ) { free( p ); return true; }
		if( !sInstance || !sInstance->ReleaseSegment() ) return false;
	}
}

struct SChunkInfo
{
	u32				StartOffset;
	mutable u32		LastUseIdx;

	bool		ContainsAddress( u32 address ) const
	{
		return address >= StartOffset && address < StartOffset + CHUNK_SIZE;
	}

	bool		InUse() const
	{
		return StartOffset != INVALID_ADDRESS;
	}

};


//*****************************************************************************
//
//*****************************************************************************
#include "ROMHot.inl"

// Garde en memoire les petits morceaux dont le jeu a besoin d'un coup, au milieu de l'action
// (gestes, voix, bruitages) : la premiere fois ne fait plus attendre le disque
void ROMFileCache::LoadHot( u32 rom_size )
{
	u8 * tmp = (u8 *)memalign( 32, CHUNK_SIZE );
	if( !tmp ) return;
	if( mpROMFile->ReadChunk( 0, tmp, CHUNK_SIZE ) )
	{
		const u32 crc = *(u32 *)( tmp + 0x10 );
		for( u32 g = 0; g < sizeof( sHotGames ) / sizeof( sHotGames[ 0 ] ); g++ )
		{
			const SHotGame & h( sHotGames[ g ] );
			if( h.crc != crc || !h.count ) continue;
			u32 total = 0;
			for( u32 i = 0; i < h.count; i++ ) total += h.list[ i * 2 + 1 ];
			const u32 end = h.list[ h.count * 2 - 2 ] + h.list[ h.count * 2 - 1 ];
			if( end * HOT_SIZE > rom_size ) break;
			mpHot = (u8 *)memalign( 32, total * HOT_SIZE );
			mpHotMap = (u16 *)calloc( end, 2 );
			if( !mpHot || !mpHotMap ) { free( mpHot ); free( mpHotMap ); mpHot = NULL; mpHotMap = NULL; break; }
			u32 n = 0, have = 0;
			for( u32 i = 0; i < h.count; i++ )
				for( u32 s = h.list[ i * 2 ], e = s + h.list[ i * 2 + 1 ]; s < e; s++ )
				{
					const u32 c = s * HOT_SIZE / CHUNK_SIZE;
					if( c != have )
					{
						u32 len = rom_size - c * CHUNK_SIZE; if( len > CHUNK_SIZE ) len = CHUNK_SIZE;
						if( !mpROMFile->ReadChunk( c * CHUNK_SIZE, tmp, len ) ) { have = ~0u; continue; }
						have = c;
					}
					memcpy( mpHot + n * HOT_SIZE, tmp + s * HOT_SIZE % CHUNK_SIZE, HOT_SIZE );
					mpHotMap[ s ] = ++n;
				}
			mHotEnd = end;
#ifdef DC_STAT
			printf( "[ROMHOT] %lu Ko\n", n * HOT_SIZE / 1024 );
#endif
			break;
		}
	}
	free( tmp );
}

ROMFileCache::ROMFileCache( ROMFile * p_rom_file )
:	mpROMFile( p_rom_file )
,	mpHot( NULL )
,	mpHotMap( NULL )
,	mHotEnd( 0 )
,	mNumSeg( 0 )
,	mAliveSeg( 0 )
,	mpChunkInfo( NULL )
,	mChunkMapEntries( 0 )
,	mpChunkMap( NULL )
,	mMRUIdx( 0 )
{
	u32		rom_size( p_rom_file->GetRomSize() );
	u32		rom_chunks( daedalus::AlignPow2( rom_size, CHUNK_SIZE ) / CHUNK_SIZE );

#ifndef DC_NOHOT
	LoadHot( rom_size );
#endif

	// Le plus de blocs possible, par tranches de 512 Ko, en gardant RESERVE octets libres
	u32		want( rom_chunks > MAX_SEGS * SEG_CHUNKS ? MAX_SEGS * SEG_CHUNKS : rom_chunks );
	while( mNumSeg * SEG_CHUNKS < want )
	{
		u8 * p = (u8 *)memalign( 32, SEG_CHUNKS * CHUNK_SIZE );
		if( !p ) break;
		mpSeg[ mNumSeg++ ] = p;
	}
	while( mNumSeg > MIN_CHUNKS / SEG_CHUNKS )
	{
		void * test = malloc( RESERVE );
		if( test ) { free( test ); break; }
		free( mpSeg[ --mNumSeg ] );
	}
#ifdef DC_MENULOG
	{ struct mallinfo mi = mallinfo(); printf( "cache ROM %u x 512 Ko, occupe %u libre %u\n", (unsigned)mNumSeg, (unsigned)mi.uordblks, (unsigned)mi.fordblks ); }
#endif
	mAliveSeg = mNumSeg;
	// Deux tranches de plus, sans memoire pour l'instant : Grow() les prend si le jeu en laisse
	for( u32 k = 0; k < 2 && mNumSeg * SEG_CHUNKS < want && mNumSeg < MAX_SEGS; k++ ) mpSeg[ mNumSeg++ ] = NULL;
	mCacheSize = mNumSeg * SEG_CHUNKS;
	sInstance = this;
	std::set_new_handler( NewHandler );
	mpChunkInfo = new SChunkInfo[ mCacheSize ];

	mChunkMapEntries = rom_chunks;
	mpChunkMap = new CacheIdx[ rom_chunks ];

	// Invalidate all entries
	for(u32 i = 0; i < rom_chunks; ++i)
	{
		mpChunkMap[ i ] = INVALID_IDX;
	}

	for(u32 i = 0; i < mCacheSize; ++i)
	{
		mpChunkInfo[ i ].StartOffset = INVALID_ADDRESS;
		mpChunkInfo[ i ].LastUseIdx = mpSeg[ i / SEG_CHUNKS ] ? 0 : ~0u;		// ~0 : jamais choisi
	}

	// Toute la ROM tient en memoire : lecture d'un trait maintenant, plus
	// aucun acces au disque pendant le jeu
	if( mAliveSeg * SEG_CHUNKS >= rom_chunks )
	{
		for( u32 i = 0; i < rom_chunks; i += 8 )
		{
			u32 n = rom_chunks - i < 8 ? rom_chunks - i : 8;
			u32 len = n * CHUNK_SIZE;
			if( i * CHUNK_SIZE + len > rom_size ) len = rom_size - i * CHUNK_SIZE;
			for( u32 k = 0; k < n; k++ )
			{
				u32 l = len > k * CHUNK_SIZE ? len - k * CHUNK_SIZE : 0;
				if( l > CHUNK_SIZE ) l = CHUNK_SIZE;
				if( l ) mpROMFile->ReadChunk( ( i + k ) * CHUNK_SIZE, ChunkPtr( i + k ), l );
			}
			for( u32 k = 0; k < n; k++ )
			{
				mpChunkInfo[ i + k ].StartOffset = ( i + k ) * CHUNK_SIZE;
				mpChunkInfo[ i + k ].LastUseIdx = 0;
				mpChunkMap[ i + k ] = i + k;
			}
		}
	}
#ifdef DC_STAT
	printf( "[ROMCACHE] %lu blocs de %lu Ko pour %lu\n", mCacheSize, CHUNK_SIZE / 1024, rom_chunks );
#endif
}

//*****************************************************************************
//
//*****************************************************************************
ROMFileCache::~ROMFileCache()
{
	FinishJob();
	{ extern void DMA_PI_Reset(); DMA_PI_Reset(); }
	delete mpROMFile;
	free( mpHot ); free( mpHotMap );
	for( u32 i = 0; i < mNumSeg; i++ ) free( mpSeg[ i ] );
	if( sInstance == this ) { sInstance = NULL; std::set_new_handler( NULL ); }
	delete [] mpChunkInfo;
	delete [] mpChunkMap;
}

//*****************************************************************************
//
//*****************************************************************************
u32		ROMFileCache::AddressToChunkMapIndex( u32 address )
{
	return address / CHUNK_SIZE;
}

//*****************************************************************************
//
//*****************************************************************************
u32		ROMFileCache::GetChunkStartAddress( u32 address )
{
	return ( address / CHUNK_SIZE ) * CHUNK_SIZE;
}


//*****************************************************************************
//
//*****************************************************************************
void	ROMFileCache::PurgeChunk( CacheIdx cache_idx )
{
	DAEDALUS_ASSERT( cache_idx < mCacheSize, "Invalid chunk index" );

	SChunkInfo &		chunk_info( mpChunkInfo[ cache_idx ] );
	u32		current_chunk_address( chunk_info.StartOffset );
	if( chunk_info.InUse() )
	{
		//DBGConsole_Msg( 0, "[CRomCache - purging %02x %08x-%08x", cache_idx, chunk_info.StartOffset, chunk_info.StartOffset + CHUNK_SIZE );
		u32		chunk_map_idx( AddressToChunkMapIndex( current_chunk_address ) );

		DAEDALUS_ASSERT( chunk_map_idx < mChunkMapEntries, "Chunk address is out of range?" );
		DAEDALUS_ASSERT( mpChunkMap[ chunk_map_idx ] == cache_idx, "Chunk map inconsistancy" );

		// Scrub down the chunk map to show it's no longer cached
		mpChunkMap[ chunk_map_idx ] = INVALID_IDX;
	}
	else
	{
		//DBGConsole_Msg( 0, "[CRomCache - purging %02x (unused)", cache_idx );
	}

	// Scrub these down
	chunk_info.StartOffset = INVALID_ADDRESS;
	chunk_info.LastUseIdx = 0;
}

//*****************************************************************************
//	Fil de lecture : lit une suite de blocs droit dans leurs emplacements,
//	reserves par le fil du jeu, qui seul touche aux tables du cache.
//*****************************************************************************
namespace
{
	struct SJob { u32 chunk, count, last; ROMFile * file; u8 * dst[ READ_AHEAD ]; u32 slot[ READ_AHEAD ]; volatile bool ok[ READ_AHEAD ]; };
	SJob				sJob;
	bool				sJobActive = false;		// pour le fil du jeu
	u32					sJobInst = 0;			// blocs deja ranges par le fil du jeu
	volatile bool		sJobCancel = false;
	semaphore_t			sJobStart = SEM_INITIALIZER( 0 ), sJobStep = SEM_INITIALIZER( 0 );
	kthread_t *			sReader = NULL;

	void LogRead( u32 chunk, u32 n )
	{
#ifdef DC_STAT
		dbgio_printf( "[LU] %lu %lu vi=%lu\n", chunk, n, CPU_GetVerticalInterruptCount() );
#endif
	}
	void SlowDisc( u32 bytes, bool seek = true )					// essais : lecteur reel (acces 60 ms, 1 Mo/s)
	{
#ifdef DC_SLOWROM
		thd_sleep( ( seek ? 60 : 0 ) + bytes / 1024 );
#endif
	}
	void * ReaderThread( void * )
	{
		for( ;; )
		{
			sem_wait( &sJobStart );
			for( u32 c = 0; c < sJob.count; c++ )
			{
				sJob.ok[ c ] = false;
				if( !sJobCancel )
				{
					SlowDisc( CHUNK_SIZE, c == 0 );
					sJob.ok[ c ] = sJob.file->ReadChunk( ( sJob.chunk + c ) * CHUNK_SIZE, sJob.dst[ c ], CHUNK_SIZE )
						|| sJob.chunk + c + 1 == sJob.last;		// fin de la ROM : bloc incomplet
				}
				sem_signal( &sJobStep );
			}
		}
		return NULL;
	}
}

ROMFileCache::CacheIdx	ROMFileCache::OldestSlot() const
{
	CacheIdx selected_idx( 0 );
	u32 oldest_timestamp( ~0u );
	for( CacheIdx i = 0; i < mCacheSize; ++i )
	{
		u32 timestamp( mpChunkInfo[ i ].LastUseIdx );
		if( timestamp < oldest_timestamp ) { oldest_timestamp = timestamp; selected_idx = i; }
	}
	return selected_idx;
}

static u32 sNextSeq = ~0u;

bool	ROMFileCache::StartJob( u32 chunk )
{
	if( !sReader )
	{
		// au-dessus du jeu : il dort presque tout le temps, le lecteur travaille seul (DMA)
		kthread_attr_t attr = { false, 16 * 1024, NULL, PRIO_DEFAULT - 1, "cartouche", false };
		sReader = thd_create_ex( &attr, ReaderThread, NULL );
		if( !sReader ) return false;
	}
	const u32 ahead = ( chunk == sNextSeq ) ? READ_AHEAD : 2;
	u32 count = 1;
	while( count < ahead && chunk + count < mChunkMapEntries && mpChunkMap[ chunk + count ] == INVALID_IDX ) count++;
	sJob.chunk = chunk; sJob.count = count; sJob.file = mpROMFile; sJob.last = mChunkMapEntries;
	for( u32 c = 0; c < count; c++ )
	{
		CacheIdx s = OldestSlot();
		PurgeChunk( s );
		mpChunkInfo[ s ].LastUseIdx = ~0u;		// reserve : jamais choisi
		sJob.slot[ c ] = s; sJob.dst[ c ] = ChunkPtr( s );
	}
	sNextSeq = chunk + count;
	gRomChunkReads += count; LogRead( chunk, count );
	sJobInst = 0; sJobCancel = false; sJobActive = true;
	sem_signal( &sJobStart );
	return true;
}

// Range le prochain bloc lu. Faux s'il n'y en a pas (ou pas encore)
bool	ROMFileCache::StepJob( bool wait )
{
	if( !sJobActive ) return false;
	if( wait ) sem_wait( &sJobStep ); else if( sem_trywait( &sJobStep ) < 0 ) return false;
	const u32 c = sJobInst++;
	SChunkInfo & info( mpChunkInfo[ sJob.slot[ c ] ] );
	if( sJob.ok[ c ] )
	{
		info.StartOffset = ( sJob.chunk + c ) * CHUNK_SIZE;
		info.LastUseIdx = ++mMRUIdx;
		mpChunkMap[ sJob.chunk + c ] = CacheIdx( sJob.slot[ c ] );
	}
	else
		{ info.StartOffset = INVALID_ADDRESS; info.LastUseIdx = 0; }
	if( sJobInst >= sJob.count ) sJobActive = false;
	return true;
}
void	ROMFileCache::FinishJob() { sJobCancel = true; while( StepJob( true ) ) {} }

// Attend ce bloc, et lui seul : la suite de la lecture continue en arriere-plan
bool	ROMFileCache::WaitChunk( u32 chunk )
{
	DIAG( DG_ROM );
	for( int tries = 0; tries < 3; tries++ )
	{
		if( sJobActive && ( chunk < sJob.chunk + sJobInst || chunk >= sJob.chunk + sJob.count ) ) FinishJob();	// il lit autre chose
		if( !sJobActive && mpChunkMap[ chunk ] == INVALID_IDX && !StartJob( chunk ) ) return false;
		while( mpChunkMap[ chunk ] == INVALID_IDX && StepJob( true ) ) {}
		if( mpChunkMap[ chunk ] != INVALID_IDX ) return true;
	}
	return false;
}

bool	ROMFileCache::Prepare( u32 rom_offset, u32 length )
{
	while( StepJob( false ) ) {}
	if( !length || AllHot( rom_offset, length ) ) return true;
	u32 first = AddressToChunkMapIndex( rom_offset ), last = AddressToChunkMapIndex( rom_offset + length - 1 );
	if( last >= mChunkMapEntries ) last = mChunkMapEntries - 1;
	if( last - first + 1 > mAliveSeg * SEG_CHUNKS / 4 ) return true;		// enorme : lecture directe, morceau par morceau
	u32 missing = ~0u;
	for( u32 c = first; c <= last; c++ )
	{
		CacheIdx i = mpChunkMap[ c ];
		if( i == INVALID_IDX ) { if( missing == ~0u ) missing = c; }
		else mpChunkInfo[ i ].LastUseIdx = ++mMRUIdx;		// garde ce qui est deja la jusqu'a la copie
	}
	if( missing == ~0u ) return true;
	if( !sJobActive ) return !StartJob( missing );
	if( missing < sJob.chunk + sJobInst || missing >= sJob.chunk + sJob.count ) sJobCancel = true;	// il lit autre chose : qu'il se libere
	return false;
}

//*****************************************************************************
//
//*****************************************************************************
ROMFileCache::CacheIdx	ROMFileCache::GetCacheIndex( u32 address )
{
	u32		chunk_map_idx( AddressToChunkMapIndex( address ) );
	DAEDALUS_ASSERT( chunk_map_idx < mChunkMapEntries, "Chunk address is out of range?" );

	//
	//	Check if this chunk is already cached, load if necessary
	//
	CacheIdx	idx( mpChunkMap[ chunk_map_idx ] );
#ifdef DC_SYNCDISC
	if( sJobActive ) FinishJob();
#else
	if( idx == INVALID_IDX )
	{
#ifdef DC_STAT
		extern u32 gHang[]; const u64 t = timer_us_gettime64();
#endif
		WaitChunk( chunk_map_idx ); idx = mpChunkMap[ chunk_map_idx ];
#ifdef DC_STAT
		gHang[ 6 ] += u32( timer_us_gettime64() - t ); gHang[ 7 ]++;
#endif
	}
#endif
	if(idx == INVALID_IDX)
	{
		// Lecture anticipee : les blocs suivants absents viennent avec celui-ci,
		// en une seule requete au lecteur (les jeux lisent souvent en sequence)
		// Lecture anticipee longue seulement si la lecture suit la precedente
		// (chargement d'un decor) ; un acces isole lit peu, le jeu attend moins
#ifdef DC_STAT
		extern u32 gHang[]; struct T { u64 t; T() : t( timer_us_gettime64() ) {} ~T() { gHang[ 6 ] += u32( timer_us_gettime64() - t ); gHang[ 7 ]++; } } t_;
#endif
		const u32 ahead = ( chunk_map_idx == sNextSeq ) ? READ_AHEAD : 2;
		u32 count = 1;
		while( count < ahead && chunk_map_idx + count < mChunkMapEntries
			&& mpChunkMap[ chunk_map_idx + count ] == INVALID_IDX ) count++;
		CacheIdx slots[ READ_AHEAD ];
		for( u32 c = 0; c < count; c++ )
		{
			CacheIdx selected_idx( OldestSlot() );
			PurgeChunk( selected_idx );
			SChunkInfo & chunk_info( mpChunkInfo[ selected_idx ] );
			chunk_info.StartOffset = ( chunk_map_idx + c ) * CHUNK_SIZE;
			chunk_info.LastUseIdx = c == 0 ? ++mMRUIdx : mMRUIdx - 1;	// les blocs anticipes partent en premier s'ils ne servent pas
			mpChunkMap[ chunk_map_idx + c ] = selected_idx;
			slots[ c ] = selected_idx;
		}
		// Lecture groupee dans un tampon puis repartition (les emplacements ne se suivent pas)
		static u8 * sTemp = NULL;
		LogRead( chunk_map_idx, count ); SlowDisc( count * CHUNK_SIZE );
		if( !sTemp ) sTemp = (u8 *)memalign( 32, READ_AHEAD * CHUNK_SIZE );
		if( sTemp && count > 1 )
		{
			mpROMFile->ReadChunk( chunk_map_idx * CHUNK_SIZE, sTemp, count * CHUNK_SIZE );
			for( u32 c = 0; c < count; c++ ) memcpy( ChunkPtr( slots[ c ] ), sTemp + c * CHUNK_SIZE, CHUNK_SIZE );
		}
		else
			mpROMFile->ReadChunk( chunk_map_idx * CHUNK_SIZE, ChunkPtr( slots[ 0 ] ), CHUNK_SIZE );
		gRomChunkReads += count;
		sNextSeq = chunk_map_idx + count;
		idx = slots[ 0 ];
	}

	return idx;
}

//*****************************************************************************
//
//*****************************************************************************
bool	ROMFileCache::GetChunk( u32 rom_offset, u8 ** p_p_chunk_base, u32 * p_chunk_offset, u32 * p_chunk_size )
{
	u32		chunk_map_idx( AddressToChunkMapIndex( rom_offset ) );

	if(chunk_map_idx < mChunkMapEntries)
	{
		CacheIdx	idx( GetCacheIndex( rom_offset ) );

		DAEDALUS_ASSERT( idx < mCacheSize, "Invalid chunk index!" );

		const SChunkInfo &	chunk_info( mpChunkInfo[ idx ] );

		DAEDALUS_ASSERT( AddressToChunkMapIndex( chunk_info.StartOffset ) == chunk_map_idx, "Inconsistant map indices" );
		DAEDALUS_ASSERT( chunk_info.ContainsAddress( rom_offset ), "Address is out of range for chunk" );

		u32		storage_offset( idx * CHUNK_SIZE );

		*p_p_chunk_base = ChunkPtr( idx );
		*p_chunk_offset = chunk_info.StartOffset;
		*p_chunk_size = CHUNK_SIZE;					// XXXX if last chunk, adjust this?

		chunk_info.LastUseIdx = ++mMRUIdx;
		return true;
	}
	else
	{
		// Invalid address, no chunk available
		return false;
	}
}


u8 * ROMFileCache::ChunkPtr( u32 idx ) const
{
	return mpSeg[ idx / SEG_CHUNKS ] + ( idx % SEG_CHUNKS ) * CHUNK_SIZE;
}

bool ROMFileCache::ReleaseSegment()
{
	if( mAliveSeg <= MIN_CHUNKS / SEG_CHUNKS / ( mpHot ? 2 : 1 ) ) return false;
	FinishJob();
	u32 seg = mNumSeg;
	while( seg > 0 && !mpSeg[ seg - 1 ] ) seg--;
	if( !seg ) return false;
	seg--;
	for( u32 i = seg * SEG_CHUNKS; i < ( seg + 1 ) * SEG_CHUNKS; i++ )
	{
		if( mpChunkInfo[ i ].InUse() ) PurgeChunk( (CacheIdx)i );
		mpChunkInfo[ i ].StartOffset = INVALID_ADDRESS;
		mpChunkInfo[ i ].LastUseIdx = ~0u;		// jamais choisi
	}
	free( mpSeg[ seg ] );
	mpSeg[ seg ] = NULL;
	mAliveSeg--;
#ifdef DC_STAT
	printf( "[ROMCACHE] memoire rendue : %lu tranches restent\n", mAliveSeg );
#endif
	return true;
}

// Apres une sauvegarde ou un menu : reprend la memoire rendue
void ROMFileCache::Grow()
{
	for( u32 seg = 0; seg < mNumSeg; seg++ )
	{
		if( mpSeg[ seg ] ) continue;
		u8 * p = (u8 *)memalign( 32, SEG_CHUNKS * CHUNK_SIZE );
		void * test = p ? malloc( RESERVE / 3 ) : NULL;		// le jeu tourne : il a deja pris l'essentiel de sa part
		if( !test ) { free( p ); break; }
		free( test );
		mpSeg[ seg ] = p;
		mAliveSeg++;
		for( u32 i = seg * SEG_CHUNKS; i < ( seg + 1 ) * SEG_CHUNKS; i++ ) mpChunkInfo[ i ].LastUseIdx = 0;
	}
#ifdef DC_STAT
	struct mallinfo mi = mallinfo();
	printf( "[ROMCACHE] %lu tranches sur %lu, occupe %u libre %u\n", mAliveSeg, mNumSeg, (unsigned)mi.uordblks, (unsigned)mi.fordblks );
#endif
}
void Core_CacheGrow() { if( sInstance ) sInstance->Grow(); }
