#pragma once
#include "stdafx.h"
// Copie d'octets N64 (mots de 32 bits inverses en memoire)
static inline void memcpy_swizzle( void * dst, const void * src, size_t n )
{
	u32 d = (u32)dst, s = (u32)src;
	if( !( ( d | s | n ) & 3 ) ) { memmove( dst, src, n ); return; }
	for( size_t i = 0; i < n; i++ ) *(u8 *)( ( d + i ) ^ 3 ) = *(const u8 *)( ( s + i ) ^ 3 );
}
