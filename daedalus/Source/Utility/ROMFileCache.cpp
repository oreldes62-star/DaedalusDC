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
#include <malloc.h>
#include <new>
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
ROMFileCache::ROMFileCache( ROMFile * p_rom_file )
:	mpROMFile( p_rom_file )
,	mNumSeg( 0 )
,	mAliveSeg( 0 )
,	mpChunkInfo( NULL )
,	mChunkMapEntries( 0 )
,	mpChunkMap( NULL )
,	mMRUIdx( 0 )
{
	u32		rom_size( p_rom_file->GetRomSize() );
	u32		rom_chunks( daedalus::AlignPow2( rom_size, CHUNK_SIZE ) / CHUNK_SIZE );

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
		mpChunkInfo[ i ].LastUseIdx = 0;
	}

	// Toute la ROM tient en memoire : lecture d'un trait maintenant, plus
	// aucun acces au disque pendant le jeu
	if( mCacheSize >= rom_chunks )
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
	delete mpROMFile;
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
	if(idx == INVALID_IDX)
	{
		// Lecture anticipee : les blocs suivants absents viennent avec celui-ci,
		// en une seule requete au lecteur (les jeux lisent souvent en sequence)
		// Lecture anticipee longue seulement si la lecture suit la precedente
		// (chargement d'un decor) ; un acces isole lit peu, le jeu attend moins
		static u32 sNextSeq = ~0u;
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
			CacheIdx selected_idx( 0 );
			u32 oldest_timestamp( ~0u );
			for( CacheIdx i = 0; i < mCacheSize; ++i )
			{
				u32 timestamp( mpChunkInfo[ i ].LastUseIdx );
				if( timestamp < oldest_timestamp ) { oldest_timestamp = timestamp; selected_idx = i; }
			}
			PurgeChunk( selected_idx );
			SChunkInfo & chunk_info( mpChunkInfo[ selected_idx ] );
			chunk_info.StartOffset = ( chunk_map_idx + c ) * CHUNK_SIZE;
			chunk_info.LastUseIdx = c == 0 ? ++mMRUIdx : mMRUIdx - 1;	// les blocs anticipes partent en premier s'ils ne servent pas
			mpChunkMap[ chunk_map_idx + c ] = selected_idx;
			slots[ c ] = selected_idx;
		}
		// Lecture groupee dans un tampon puis repartition (les emplacements ne se suivent pas)
		static u8 * sTemp = NULL;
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
	if( mAliveSeg <= MIN_CHUNKS / SEG_CHUNKS ) return false;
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
