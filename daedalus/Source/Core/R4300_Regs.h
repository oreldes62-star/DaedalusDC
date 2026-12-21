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

#ifndef __R4300_REGS_H__
#define __R4300_REGS_H__

#include "PushStructPack1.h"
struct TLBEntry
{
	u32 pagemask, hi, pfne, pfno;

	// For speed/convenience
	u32 mask, mask2;			// Mask, Mask/2
	u32 vpnmask, vpn2mask;	// Vpn Mask, VPN/2 Mask
	u32 pfnohi, pfnehi;		// Even/Odd highbits
	u32 g, checkbit;

	u32 addrcheck;			// vpn2 & vpnmask
	u32 lastaccessed;			// for least recently used algorithm

	u32 padding1, padding2; // ensures 64-byte size and thus alignment
};
#include "PopStructPack.h"

typedef REG64 register_set[32];

#ifndef DAEDALUS_ALIGN_REGISTERS
extern u32	g_bLLbit;

extern REG64	g_qwCCR[3][32];
extern TLBEntry g_TLBs[32];
extern u8		*g_pPCMemBase;

#else /* DAEDALUS_RELEASE_BUILD */

// types are layed out in decreasing order of size
ALIGNED_TYPE(struct, registers_struct_t, PAGE_ALIGN)
{
	TLBEntry	 _g_TLBs[32];
	register_set _g_qwCCR0;
	register_set _g_qwCCR1;
	register_set _g_qwCCR2;
	u32			 _g_dwPC;
	u32			 _g_dwNewPC;
	u8*			 _g_pPCMemBase;
	u32			 _g_bLLbit;
};

ALIGNED_EXTERN(registers_struct_t, registers_struct, PAGE_ALIGN);

#define g_TLBs (registers_struct._g_TLBs)
#define g_pPCMemBase (registers_struct._g_pPCMemBase)
#define g_bLLbit (registers_struct._g_bLLbit)

#define g_qwCCR ((register_set*)registers_struct._g_qwCCR0)

#endif	//DAEDALUS_ALIGN_REGISTERS

#endif	// __R4300_REGS_H__
