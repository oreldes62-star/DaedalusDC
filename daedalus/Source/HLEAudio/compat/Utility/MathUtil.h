#pragma once
#include "stdafx.h"
template< typename T > static inline T Saturate( s32 x );
template<> inline s16 Saturate( s32 x )
{
	if( __builtin_expect( (s32)(s16)x != x, 0 ) ) return x < 0 ? -32768 : 32767;
	return (s16)x;
}
