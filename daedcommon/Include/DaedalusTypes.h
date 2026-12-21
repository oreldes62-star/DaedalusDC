/*
Copyright (C) 2001 StrmnNrmn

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

#ifndef DAEDALUSTYPES_H__
#define DAEDALUSTYPES_H__

#ifdef DAEDALUS_PSP
typedef unsigned char				u8;
typedef unsigned short				u16;
typedef unsigned int				u32;
typedef unsigned long long			u64;

typedef signed char					s8;	
typedef short						s16;
typedef int							s32;
typedef long long					s64;

typedef float						f32;
typedef double						f64;

#elif defined(DAEDALUS_DC)

typedef unsigned char				u8;
typedef unsigned short				u16;
typedef unsigned long				u32;
typedef unsigned long long			u64;

typedef signed char					s8;
typedef short						s16;
typedef long						s32;
typedef long long					s64;

typedef float						f32;
typedef long double					f64;

#else

typedef unsigned char				u8;
typedef unsigned short				u16;
typedef unsigned long				u32;
typedef unsigned long long			u64;

typedef signed char					s8;	
typedef short						s16;
typedef long						s32;
typedef long long					s64;

typedef float						f32;
typedef double						f64;


#endif

namespace daedalus
{

DAEDALUS_STATIC_ASSERT( sizeof( u8 ) == 1 );
DAEDALUS_STATIC_ASSERT( sizeof( s8 ) == 1 );
DAEDALUS_STATIC_ASSERT( sizeof( u16 ) == 2 );
DAEDALUS_STATIC_ASSERT( sizeof( s16 ) == 2 );
DAEDALUS_STATIC_ASSERT( sizeof( u32 ) == 4 );
DAEDALUS_STATIC_ASSERT( sizeof( s32 ) == 4 );
DAEDALUS_STATIC_ASSERT( sizeof( u64 ) == 8 );
DAEDALUS_STATIC_ASSERT( sizeof( s64 ) == 8 );
DAEDALUS_STATIC_ASSERT( sizeof( f32 ) == 4 );
DAEDALUS_STATIC_ASSERT( sizeof( f64 ) == 8 );

#ifdef DAED_MATH_TYPES

typedef D3DXVECTOR2					CVector2;
typedef D3DXVECTOR3					CVector3;
typedef D3DXVECTOR4					CVector4;

typedef D3DXMATRIX					CMatrix;

#endif //#ifdef DAED_MATH_TYPES

union VECTOR
{
	s64		_s64[2];
	u64		_u64[2];
	s32		_s32[4];
	u32		_u32[4];
	s16		_s16[8];
	u16		_u16[8];
	s8		_s8[16];
	u8		_u8[16];
};

DAEDALUS_STATIC_ASSERT( sizeof( VECTOR ) == 16 );

union REG64
{
	f64		_f64;
	s64		_s64;
	u64		_u64;
	f32		_f32[2];
	s32		_s32[2];
	u32		_u32[2];
	s16		_s16[4];
	u16		_u16[4];
	s8		_s8[8];
	u8		_u8[8];
};

DAEDALUS_STATIC_ASSERT( sizeof( REG64 ) == sizeof( u64 ) );

union REG32
{
	s32		_s32;
	u32		_u32;
	s16		_s16[2];
	u16		_u16[2];
	s8		_s8[4];
	u8		_u8[4];
};

DAEDALUS_STATIC_ASSERT( sizeof( REG32 ) == sizeof( u32 ) );


}		// daedalus


#include "DaedString.h"

#endif // DAEDALUSTYPES_H__
