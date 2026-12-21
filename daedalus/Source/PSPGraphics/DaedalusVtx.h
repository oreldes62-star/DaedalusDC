/*
Copyright (C) 2001,2006 StrmnNrmn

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

#ifndef __DAEDALUS_DAEDALUSVTX_H__
#define __DAEDALUS_DAEDALUSVTX_H__

#include "Vector2.h"
#include "Vector3.h"
#include "Vector4.h"

// The ordering of these elements is required for the VectorTnL code.
ALIGNED_TYPE(struct, DaedalusVtx4, 16)
{
    v4	TransformedPos;
    v4	ProjectedPos;
    v4	color;
    v2	t0;
	f32	Padding[2];

	void			Interpolate( const DaedalusVtx4 & lhs, const DaedalusVtx4 & rhs, float factor );
};

DAEDALUS_STATIC_ASSERT( sizeof(DaedalusVtx4) == 64 );


// The ordering of these elements is determined by the PSP hardware
struct DaedalusVtx
{
    v2	t0;
    u32 color;
    v3	pos;
};

DAEDALUS_STATIC_ASSERT( sizeof(DaedalusVtx) == 24 );

#define DAEDALUS_VERTEX_FLAGS (GU_TEXTURE_32BITF|GU_COLOR_8888|GU_VERTEX_32BITF )

#endif // __DAEDALUS_DAEDALUSVTX_H__
