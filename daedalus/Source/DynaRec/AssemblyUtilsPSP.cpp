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
#include "AssemblyUtils.h"

#include "DynarecTargetPSP.h"

#include <limits.h>

#include <psputilsforkernel.h>
#include <psputils.h>

#include "DaedMathUtil.h"
extern "C" { void _DaedalusICacheInvalidate( const void * address, u32 length ); } 

namespace AssemblyUtils
{

//*****************************************************************************
//	Patch a long jump to target the specified location.
//*****************************************************************************
void	PatchJumpLong( CJumpLocation jump, CCodeLabel target )
{
	// Get an uncached pointer
	PspOpCode *	p_jump_addr( reinterpret_cast< PspOpCode * >( jump.GetWritableU8P() ) );
	PspOpCode &	op_code( *p_jump_addr );

	if( op_code.op == OP_J || op_code.op == OP_JAL )
	{
		op_code.target = target.GetTargetU32() >> 2;
	}
	else
	{
#ifdef _DEBUG
		bool	is_standard_branch( op_code.op == OP_BNE || op_code.op == OP_BEQ || op_code.op == OP_BLEZ || op_code.op == OP_BGTZ );
		bool	is_regimm_branch(  (op_code.op == OP_REGIMM && (op_code.regimm_op == RegImmOp_BGEZ ||
																op_code.regimm_op == RegImmOp_BLTZ ||
																op_code.regimm_op == RegImmOp_BGEZL ||
																op_code.regimm_op == RegImmOp_BLTZL ) ) );

		DAEDALUS_ASSERT( is_standard_branch || is_regimm_branch, "Unhandled branch type" );
#endif

		s32		offset( jump.GetOffset( target ) >> 2 );
		DAEDALUS_ASSERT( (offset - 1) >= SHRT_MIN && (offset - 1) <= SHRT_MAX, "A branch too far!" );
		op_code.offset = s16(offset - 1);	// Already divided by 4
	}

//	sceKernelDcacheWritebackRange( jump.GetTargetU8P(), 4 );
//	sceKernelIcacheInvalidateRange( jump.GetTargetU8P(), 4 );

	const u8 * p_lower( RoundPointerDown( jump.GetTargetU8P(), 64 ) );
	const u8 * p_upper( RoundPointerUp( jump.GetTargetU8P() + 8, 64 ) );
	const u32  size( p_upper - p_lower);

	_DaedalusICacheInvalidate( p_lower, size );
}

}
