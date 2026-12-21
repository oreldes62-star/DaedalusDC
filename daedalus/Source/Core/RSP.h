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

#ifndef __RSP_H__
#define __RSP_H__

extern REG32		gRegRSP[32];

#define RSPPC() (*(u32 *)(g_pMemoryBuffers[MEM_SP_PC_REG]))

void RSP_Reset();
void RSP_Step();
														
void RSP_DumpVector(u32 reg);
void RSP_DumpVectors(u32 reg1, u32 reg2, u32 reg3);

#endif
