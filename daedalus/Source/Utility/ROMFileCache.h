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

#if _MSC_VER > 1000
#pragma once
#endif // _MSC_VER > 1000

#ifndef __DAEDALUS_ROMFILECACHE_H__
#define __DAEDALUS_ROMFILECACHE_H__

class ROMFile;
struct SChunkInfo;

class ROMFileCache
{
		typedef u16			CacheIdx;

	public:
		ROMFileCache( ROMFile * p_rom_file );
		~ROMFileCache();

		bool				GetChunk( u32 rom_offset, u8 ** p_p_chunk_base, u32 * p_chunk_offset, u32 * p_chunk_size );

		bool				Prepare( u32 rom_offset, u32 length );	// lecture en arriere-plan ; vrai si tout est la
		void				FinishJob();							// attend la lecture en cours

		u8 *				Hot( u32 rom_offset ) const				// octets toujours en memoire (voir ROMHot.inl)
		{
			const u32 s( rom_offset / HOT_SIZE );
			return s < mHotEnd && mpHotMap[ s ] ? mpHot + ( mpHotMap[ s ] - 1 ) * HOT_SIZE + rom_offset % HOT_SIZE : NULL;
		}
		bool				AllHot( u32 rom_offset, u32 length ) const
		{
			if( length > 2 * HOT_SIZE ) return false;
			for( u32 a = rom_offset / HOT_SIZE; a <= ( rom_offset + length - 1 ) / HOT_SIZE; a++ )
				if( a >= mHotEnd || !mpHotMap[ a ] ) return false;
			return true;
		}
		enum { HOT_SIZE = 2048 };

	private:
		void				LoadHot( u32 rom_size );
		u8 *				mpHot;
		u16 *				mpHotMap;
		u32					mHotEnd;

		bool				StartJob( u32 chunk );
		bool				StepJob( bool wait );
		bool				WaitChunk( u32 chunk );
		CacheIdx			OldestSlot() const;
		void				PurgeChunk( CacheIdx cache_idx );

		CacheIdx			GetCacheIndex( u32 address );

		static u32			AddressToChunkMapIndex( u32 address );
		static u32			GetChunkStartAddress( u32 address );
		
	private:
		ROMFile *			mpROMFile;

		enum { SEG_CHUNKS = 16, MAX_SEGS = 256 };
		u8 *				mpSeg[ MAX_SEGS ];	// memoire du cache, par tranches de SEG_CHUNKS blocs
		u32					mNumSeg, mAliveSeg;
		u8 *				ChunkPtr( u32 idx ) const;
	public:
		bool				ReleaseSegment();	// rend 512 Ko (manque de memoire)
		void				Grow();				// les reprend
	private:
		SChunkInfo *		mpChunkInfo;		// Info about which region a chunk is allocated to

		u32					mChunkMapEntries;	// i.e. Number of chunks in the rom
		CacheIdx *			mpChunkMap;			// Map allowing quick lookups from address -> chunkidx

		u32					mMRUIdx;			// Most recently used index
		u32					mCacheSize;			// nombre de blocs en memoire (selon la RAM libre)

		static const CacheIdx	INVALID_IDX = CacheIdx(-1);
};

#endif // __DAEDALUS_ROMFILECACHE_H__
