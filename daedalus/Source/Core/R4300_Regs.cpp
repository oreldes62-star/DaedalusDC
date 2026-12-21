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

#include "stdafx.h"

#include "Core/R4300.h"
#include "R4300_Regs.h"
#include "Core/CPU.h"

#ifndef DAEDALUS_ALIGN_REGISTERS
// 32 64-bit General Purpose Registers
u32			g_bLLbit		= 0;

REG64		g_qwCCR[3][32];
TLBEntry	g_TLBs[32];
u8 *		g_pPCMemBase	= NULL;

#else
ALIGNED_GLOBAL(registers_struct_t, registers_struct, PAGE_ALIGN);
#endif
