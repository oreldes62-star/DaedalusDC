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
#include "R4300.h"

#include "Debug/MyDebug.h"
#include "CPU.h"
#include "RSP.h"
#include "Interrupt.h"

#include "OSHLE/Patch.h"				// For g_PatchSymbols
#include "OSHLE/ultra_r4300.h"

#include "ROM.h"
#include "Core/Registers.h"			// For REG_?? defines
#include "R4300_Jump.inl"		// Jump table
#include "Debug/DBGConsole.h"
#include "Interface/MainWindow.h"

#include <float.h>

#define		R4300_CALL_MAKE_OP( var )	OpCode	var;	var._u32 = op_code_bits

enum ERoundingMode
{
	RM_NEAR = 0,
	RM_CHOP,
	RM_UP,
	RM_DOWN,
	RM_NUM_MODES,
};
static ERoundingMode	gRoundingMode( RM_NEAR );

#if defined(DAEDALUS_PSP) || defined(DAEDALUS_DC)

// The PSP doesn't support doubles - use 32 bits floats
typedef f32	d64;

inline void SET_ROUND_MODE( ERoundingMode mode )
{
	// XXXX
}

inline bool _isnan(f32 x)
{
	// XXXX
	return false;
}

#else

typedef f64 d64;

static const int		gNativeRoundingModes[ RM_NUM_MODES ] =
{
	_RC_NEAR,	// RM_NEAR,
	_RC_CHOP,	// RM_CHOP,
	_RC_UP,		// RM_UP,
	_RC_DOWN,	// RM_DOWN,
};

void SET_ROUND_MODE( ERoundingMode mode )
{
	_controlfp( gNativeRoundingModes[ mode ], _MCW_RC );
}

#endif



// Conveniently, the x87 status bits correspond to the MIPS fp status bits (shifted by 2!)
// _EM_INEXACT		0x01		FPCSR_FI		0x04
// _EM_UNDERFLOW	0x02		FPCSR_FU		0x08
// _EM_OVERFLOW		0x04		FPCSR_FO		0x10
// _EM_ZERODIVIDE	0x08		FPCSR_FZ		0x20
// _EM_INVALID		0x10		FPCSR_FV		0x40
#define X86_EM_MASK		(_EM_INEXACT|_EM_UNDERFLOW|_EM_OVERFLOW|_EM_ZERODIVIDE|_EM_INVALID)

/*
	_clearfp();

	f32	fR = op( fX, fY );

	// On S_CVT_W etc
	if ( _fpclass( fX ) & (_FPCLASS_NINF|_FPCLASS_PINF ) )
	{
		g_qwCCR[1][ 31 ]._u32[ 0 ] |= FPCSR_CE;

		R4300_Exception_FP();
		return;
	}

	u32		flags( (_statusfp() & (X86_EM_MASK)) );
	if ( flags )
	{
		if ( g_qwCCR[1][ 31 ]._u32[ 0 ] & ( flags << 7 ) )	// Compare with enable bits
		{
			g_qwCCR[1][ 31 ]._u32[ 0 ] |= flags << 12;		// Set cause bits
			R4300_Exception_FP();
			return;
		}
		else
		{
			g_qwCCR[1][ 31 ]._u32[ 0 ] |= flags << 2;		// Set flags
		}
	}
*/


inline void SpeedHack( OpCode op )
{
	u32 dwNextOp;

	dwNextOp = *(u32 *)(g_pPCMemBase+4);

	// If nop, then this is a busy-wait for an interrupt
	if (dwNextOp == 0)
	{ 
		g_qwCPR[0][C0_COUNT]._u32[0] += (CPU_GetFirstEvent()->mCount - 1);
		CPU_GetFirstEvent()->mCount = 1;
	}
	// XXXX check this....need to update count....
	// This is:
	// 0x7f0d01e8: BNEL      v0 != v1 --> 0x7f0d01e8
	// 0x7f0d01ec: ADDIU     v0 = v0 + 0x0004
	else if (op._u32 == 0x5443ffff && dwNextOp == 0x24420004)
	{
		gGPR[REG_v0]._u64 = gGPR[REG_v1]._u64 - 4;
	}
	/*else
	{
		static bool warned = false;

		if (!warned)
		{
			DBGConsole_Msg(0, "Missed Speedhack 0x%08x", gCPUState.CurrentPC);
			warned = true;
		}
	}*/
}


//
//	A bit on FPU exceptions.
//		LWC1/LDC1/SWC1/SDC1		are unformatted, so no exceptions raised
//		MTC1/MFC1/DMTC1/DMFC1	are unformatted, so no exceptions raised
//		Word accessed must be 4 byte aligned, DWord accesses must be 8 byte aligned
//

//*****************************************************************************
//
//*****************************************************************************
inline s64 LoadFPR_Long( u32 reg )
{
	if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
	{
		return g_qwCPR[1][reg]._s64;
	}
	else
	{
		REG64 res;
		res._u32[1] = g_qwCPR[1][reg+1]._u32[0];
		res._u32[0] = g_qwCPR[1][reg+0]._u32[0];
		return res._s64;
	}
}

//*****************************************************************************
//
//*****************************************************************************
template< bool FullLength > inline void StoreFPR_LongT( u32 reg, u64 value )
{
	if( FullLength )
	{
		g_qwCPR[1][reg]._u64 = value;
	}
	else
	{
		REG64	r;
		r._u64 = value;

		// TODO - Don't think these need sign extending...
		g_qwCPR[1][reg+0]._u32[0] = r._u32[0];
		g_qwCPR[1][reg+1]._u32[0] = r._u32[1];
	}
}

inline void StoreFPR_Long( u32 reg, u64 value )
{
	if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
	{
		StoreFPR_LongT<true>( reg, value );
	}
	else
	{
		StoreFPR_LongT<false>( reg, value );
	}
}

//*****************************************************************************
//
//*****************************************************************************

template< bool FullLength > __forceinline d64 LoadFPR_Double( u32 reg )
{
	if( FullLength )
	{
		return d64( g_qwCPR[1][reg]._f64 );
	}
	else
	{
		REG64 res;
		res._u32[1] = g_qwCPR[1][reg+1]._u32[0];
		res._u32[0] = g_qwCPR[1][reg+0]._u32[0];
		return d64( res._f64 );
	}
}

template< bool FullLength > __forceinline void StoreFPR_Double( u32 reg, d64 value )
{
	if( FullLength )
	{
		g_qwCPR[1][reg]._f64 = f64( value );
	}
	else
	{
		REG64	r;
		r._f64 = f64( value );

		// TODO - Don't think these need sign extending...
		g_qwCPR[1][reg+0]._u32[0] = r._u32[0];
		g_qwCPR[1][reg+1]._u32[0] = r._u32[1];
	}
}

//*****************************************************************************
//
//*****************************************************************************

__forceinline s32 LoadFPR_Word( u32 reg )
{
	return g_qwCPR[1][reg]._s32[ 0 ];
}

__forceinline void StoreFPR_Word( u32 reg, s32 value )
{
	g_qwCPR[1][reg]._s32[ 0 ] = value;
}

__forceinline f32 LoadFPR_Single( u32 reg )
{
	return g_qwCPR[1][reg]._f32[ 0 ];
}

__forceinline void StoreFPR_Single( u32 reg, f32 value )
{
	g_qwCPR[1][reg]._f32[ 0 ] = value;
}

//*****************************************************************************
//
//	int -> float conversion routines
//
//*****************************************************************************
__forceinline f32 s32_to_f32( s32 x )
{
	return (f32)x;
}

__forceinline d64 s32_to_d64( s32 x )
{
	return (d64)x;
}

__forceinline f32 s64_to_f32( s64 x )
{
	return (f32)x;
}

__forceinline d64 s64_to_d64( s64 x )
{
	return (d64)x;
}

//*****************************************************************************
//
//	float -> float conversion routines
//
//*****************************************************************************
__forceinline d64 f32_to_d64( f32 x )
{
	return (d64)x;
}

__forceinline f32 d64_to_f32( d64 x )
{
	return (f32)x;
}


//*****************************************************************************
//
//	Float -> int conversion routines
//
// This was using the following code, but I don't think it deals
// with NaNs etc well:
//
//	s32 result;
//
//	result = (s32)x;
//
//	__asm
//	{
//		fld		x;
//		fistp	result;
//	}
//
//	return result;
//
//
//*****************************************************************************
__forceinline s32 f32_to_s32( f32 x )
{
	return (s32)x;
}

__forceinline s32 d64_to_s32( d64 x )
{
	return (s32)x;
}

__forceinline s64 f32_to_s64( f32 x )
{
	return (s64)x;
}

__forceinline s64 d64_to_s64( d64 x )
{
	return (s64)x;
}

//*****************************************************************************
//
//*****************************************************************************
CPU_Instruction	R4300_GetInstructionHandler( OpCode op_code )
{
	switch( op_code.op )
	{
	case OP_SPECOP:
		return R4300SpecialInstruction[ op_code.spec_op ];

	case OP_REGIMM:
		return R4300RegImmInstruction[ op_code.regimm_op ];

	case OP_COPRO0:
		switch( op_code.cop0_op )
		{
		case Cop0Op_TLB:
			return R4300TLBInstruction[ op_code.cop0tlb_funct ];
		default:
			return R4300Cop0Instruction[ op_code.cop0_op ];
		}

	case OP_COPRO1:
		// It is the responsibility of the caller to check whether the
		// copprocessor is enabled, and throw and exception accordingly.
		switch( op_code.cop1_op )
		{
		case Cop1Op_BCInstr:
			return R4300Cop1BC1Instruction[ op_code.cop1_bc ];
		case Cop1Op_SInstr:	
			return R4300Cop1SInstruction[ op_code.cop1_funct ];
		case Cop1Op_DInstr:
			if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
				return R4300Cop1DInstruction_64[ op_code.cop1_funct ];
			else
				return R4300Cop1DInstruction_32[ op_code.cop1_funct ];

		}
		return R4300Cop1Instruction[ op_code.cop1_op ];

	default:
		return R4300Instruction[ op_code.op ];
	}
}

//*****************************************************************************
//	Returns true if the specified opcode handler needs a valid entry in 
//	gCPUState.CurrentPC to function correctly.
//	The PC must be set up for all branching instructions, but also
//	for any instruction that can potentially throw an exception (as it needs
//	to keep track of the location of the exception)
//	We could possibly get around this by explicitly setting the ErrorPC
//	AFTER the exception has been thrown. This might be a bit fiddly so
//	this function provides a conservative result for now.
//*****************************************************************************
bool	R4300_InstructionHandlerNeedsPC( OpCode op_code )
{
	switch( op_code.op )
	{

	case OP_ADDI:
	case OP_ADDIU:
	case OP_SLTI:
	case OP_SLTIU:
	case OP_ANDI:
	case OP_ORI:
	case OP_XORI:
	case OP_LUI:
	case OP_DADDI:
	case OP_DADDIU:
	case OP_CACHE:
		return false;

	case OP_SPECOP:
		//return R4300SpecialInstruction[ op_code.funct ];

		switch( op_code.spec_op )
		{
		case SpecOp_SLL:
		case SpecOp_SRL:
		case SpecOp_SRA:
		case SpecOp_SLLV:
		case SpecOp_SRLV:
		case SpecOp_SRAV:
		case SpecOp_MFHI:
		case SpecOp_MTHI:
		case SpecOp_MFLO:
		case SpecOp_MTLO:
		case SpecOp_DSLLV:
		case SpecOp_DSRLV:
		case SpecOp_DSRAV:
		case SpecOp_MULT:
		case SpecOp_MULTU:
		case SpecOp_DIV:		// Need to remove this if we can throw exception on divide by 0
		case SpecOp_DIVU:		// Ditto
		case SpecOp_DMULT:
		case SpecOp_DMULTU:
		case SpecOp_DDIV:		// Ditto
		case SpecOp_DDIVU:		// Ditto
		case SpecOp_ADD:		// Potentially can throw
		case SpecOp_ADDU:
		case SpecOp_SUB:		// Potentially can throw
		case SpecOp_SUBU:
		case SpecOp_AND:
		case SpecOp_OR:
		case SpecOp_XOR:
		case SpecOp_NOR:
		case SpecOp_SLT:
		case SpecOp_SLTU:
		case SpecOp_DADD:		// Potentially can throw
		case SpecOp_DADDU:
		case SpecOp_DSUB:		// Potentially can throw
		case SpecOp_DSUBU:
		case SpecOp_DSLL:
		case SpecOp_DSRL:
		case SpecOp_DSRA:
		case SpecOp_DSLL32:
		case SpecOp_DSRL32:
		case SpecOp_DSRA32:
			return false;
		default:
			break;
		}
		return true;

	case OP_REGIMM:
		// These are all traps or branches
		return true;

	case OP_COPRO0:
		// Possibly could return false for some of these
		return true;

	case OP_COPRO1:
		// Potentially these can all throw, if cop1 is disabled
		// We explicitly handle this in the dynarec (we check the usuable flag once
		// per fragment). Care needs to be take if this is used elsewhere.
		return false;

	default:
		// 
		return true;
	}
}

//*****************************************************************************
//
//*****************************************************************************
void R4300_CALL_TYPE R4300_SetCop1Enable( bool enable )
{
	if ( enable )
	{
		R4300Instruction[OP_COPRO1] = R4300_CoPro1;
	}
	else
	{
		R4300Instruction[OP_COPRO1] = R4300_CoPro1_Disabled;
	}
}

//*****************************************************************************
//
//*****************************************************************************
void R4300_CALL_TYPE R4300_SetSR( u32 new_value )
{
	if ((g_qwCPR[0][C0_SR]._u32[0] & SR_FR) != (new_value & SR_FR))
	{
		if (new_value & SR_FR)
			DBGConsole_Msg(0, "FP changed to 64bit register mode");
		else
			DBGConsole_Msg(0, "FP changed to 32bit register mode");
	}

	/*if (((u32)g_qwCPR[0][C0_SR] & SR_UX) != (new_value & SR_UX))
	{
		if (new_value & SR_UX)
			DBGConsole_Msg(0, "CPU changed to 64bit register mode");
		else
			DBGConsole_Msg(0, "CPU changed to 32bit register mode");
	}*/

	bool interrupts_enabled_before = (g_qwCPR[0][C0_SR]._u32[0] & SR_IE) != 0;

	g_qwCPR[0][C0_SR]._s64 = (s64)(s32)new_value;

	bool interrupts_enabled_after = (g_qwCPR[0][C0_SR]._u32[0] & SR_IE) != 0;
	
	R4300_SetCop1Enable( (g_qwCPR[0][C0_SR]._u64 & SR_CU1) != 0 );

	if ( !interrupts_enabled_before && interrupts_enabled_after )
	{
		if (g_qwCPR[0][C0_SR]._u32[0] & g_qwCPR[0][C0_CAUSE]._u32[0] & CAUSE_IPMASK)
		{
			//DBGConsole_Msg( 0, "[MShould be servicing pending interrupts here: %02x %02x?", 
			//	(g_qwCPR[0][C0_SR]._u32[0] & g_qwCPR[0][C0_CAUSE]._u32[0] & CAUSE_IPMASK) >> 8,
			//	Memory_MI_GetRegister(MI_INTR_MASK_REG) & Memory_MI_GetRegister(MI_INTR_REG)
			//	);
			CPU_AddJob( CPU_CHECK_INTERRUPTS );
		}
	}

}

/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////

#if !defined(DAEDALUS_PSP) && !defined(DAEDALUS_DC)
#define WARN_NOEXIST(inf) { CMainWindow::Get()->MessageBox("Instruction Unknown", inf); CPU_Halt("Instruction Unknown"); }
#define WARN_NOIMPL(op) { CMainWindow::Get()->MessageBox("Instruction Not Implemented", op); CPU_Halt("Instruction Not Implemented"); }
#else
#define WARN_NOEXIST(inf)	// XXXX
#define WARN_NOIMPL(op)
#endif 

void R4300_CALL_TYPE R4300_Unk( R4300_CALL_SIGNATURE )     { WARN_NOEXIST("R4300_Unk"); }
void R4300_CALL_TYPE R4300_Special( R4300_CALL_SIGNATURE ) { R4300_CALL_MAKE_OP( op_code ); R4300SpecialInstruction[ op_code.spec_op ]( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_RegImm( R4300_CALL_SIGNATURE )  { R4300_CALL_MAKE_OP( op_code ); R4300RegImmInstruction[ op_code.regimm_op ]( R4300_CALL_ARGUMENTS );     }
void R4300_CALL_TYPE R4300_CoPro0( R4300_CALL_SIGNATURE )  { R4300_CALL_MAKE_OP( op_code ); R4300Cop0Instruction[ op_code.cop0_op ]( R4300_CALL_ARGUMENTS );  }
void R4300_CALL_TYPE R4300_CoPro1( R4300_CALL_SIGNATURE )  { R4300_CALL_MAKE_OP( op_code ); R4300Cop1Instruction[ op_code.cop1_op ]( R4300_CALL_ARGUMENTS );  }

void R4300_CALL_TYPE R4300_CoPro1_Disabled( R4300_CALL_SIGNATURE )
{
	// Cop1 Unusable
	DBGConsole_Msg(0, "Thread accessing Cop1, throwing COP1 unusuable exception");

	DAEDALUS_ASSERT( (g_qwCPR[0][C0_SR]._u64 & SR_CU1) == 0, "COP1 usable flag in inconsistant state!" );

	R4300_Exception_CopUnusuable();
}

// These are the only unimplemented R4300 instructions now:
void R4300_CALL_TYPE R4300_LL( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("LL"); }
void R4300_CALL_TYPE R4300_LLD( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("LLD"); }

void R4300_CALL_TYPE R4300_SC( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("SC"); }
void R4300_CALL_TYPE R4300_SCD( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("SCD"); }


void R4300_CALL_TYPE R4300_LDC2( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("LDC2"); }
void R4300_CALL_TYPE R4300_SDC2( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("SDC2"); }

void R4300_CALL_TYPE R4300_RegImm_TGEI( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TGEI"); }
void R4300_CALL_TYPE R4300_RegImm_TGEIU( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TGEIU"); }
void R4300_CALL_TYPE R4300_RegImm_TLTI( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TLTI"); }
void R4300_CALL_TYPE R4300_RegImm_TLTIU( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TLTIU"); }
void R4300_CALL_TYPE R4300_RegImm_TEQI( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TEQI"); }
void R4300_CALL_TYPE R4300_RegImm_TNEI( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TNEI"); }

void R4300_CALL_TYPE R4300_RegImm_BLTZALL( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("BLTZALL"); }
void R4300_CALL_TYPE R4300_RegImm_BGEZALL( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("BGEZALL"); }

void R4300_CALL_TYPE R4300_Special_TGE( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TGE"); }
void R4300_CALL_TYPE R4300_Special_TGEU( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TGEU"); }
void R4300_CALL_TYPE R4300_Special_TLT( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TLT"); }
void R4300_CALL_TYPE R4300_Special_TLTU( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TLTU"); }
void R4300_CALL_TYPE R4300_Special_TEQ( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TEQ"); }
void R4300_CALL_TYPE R4300_Special_TNE( R4300_CALL_SIGNATURE ) {  WARN_NOIMPL("TNE"); }


void R4300_CALL_TYPE R4300_DBG_Bkpt( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

#ifdef DAEDALUS_BREAKPOINTS_ENABLED
	// Entry is in lower 26 bits...
	u32 dwBreakPoint = op_code.bp_index;

	if (g_BreakPoints[dwBreakPoint].bEnabled &&
		!g_BreakPoints[dwBreakPoint].bTemporaryDisable)
	{
		// Set the temporary disable so we don't execute bp immediately again
		g_BreakPoints[dwBreakPoint].bTemporaryDisable = true;
		CPU_Halt("BreakPoint");
		DBGConsole_Msg(0, "[RBreakPoint at 0x%08x]", gCPUState.CurrentPC);

		// Decrement, so we move onto this instruction next
		DECREMENT_PC();
	}
	else
	{
		// If this was on, disable it
		g_BreakPoints[dwBreakPoint].bTemporaryDisable = false;

		OpCode	original_op( g_BreakPoints[dwBreakPoint].mOriginalOp );

		R4300Instruction[ original_op.op ]( original_op._u32 );
	}
#else

	DAEDALUS_ASSERTMSG( "How did we get here when breakpoints are disabled?" );

#endif
	
}

void R4300_CALL_TYPE R4300_Patch( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

#ifdef DAEDALUS_ENABLE_OS_HOOKS
	// Read patch info from g_PatchSymbols[]
	u32 dwPatchNum = op_code.patch_index;

	u32 dwRet = g_PatchSymbols[dwPatchNum]->pFunction();
	if (dwRet == PATCH_RET_JR_RA)
	{
		// TODO - We could call DynaRec_CompileCode here to compile the subsequent code
		CPU_SetPC(gGPR[REG_ra]._u32[0]);
		DECREMENT_PC();		// We increment PC after this call..
		gCPUState.Delay = NO_DELAY;

	}
	else if (dwRet == PATCH_RET_ERET)
	{
		// Bit of a hack for now - we should have a seperate R4300_FNCion...
		R4300_TLB_ERET( R4300_CALL_ARGUMENTS );	
	}
	else
	{
		OpCode	original_op( g_PatchSymbols[dwPatchNum]->opReplaced );

		R4300Instruction[ original_op.op ]( original_op._u32 );
	}
#else
	DAEDALUS_ERROR( "OS hooks are not installed" );
#endif
}

void R4300_CALL_TYPE R4300_J( R4300_CALL_SIGNATURE ) 				// Jump
{
	R4300_CALL_MAKE_OP( op_code );

	u32 new_pc( (gCPUState.CurrentPC & 0xF0000000) | (op_code.target<<2) );

	if( new_pc == gCPUState.CurrentPC )
	{
		SpeedHack( op_code );
	}
	CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
}

void R4300_CALL_TYPE R4300_JAL( R4300_CALL_SIGNATURE ) 				// Jump And Link
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[REG_ra]._s64 = (s64)(s32)(gCPUState.CurrentPC + 8);		// Store return address
	u32	new_pc( (gCPUState.CurrentPC & 0xF0000000) | (op_code.target<<2) );

	CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
}

void R4300_CALL_TYPE R4300_BEQ( R4300_CALL_SIGNATURE ) 		// Branch on Equal
{
	R4300_CALL_MAKE_OP( op_code );

	DAEDALUS_ASSERT( (gGPR[op_code.rs]._u32[0] == gGPR[op_code.rt]._u32[0]) == (gGPR[op_code.rs]._u64 == gGPR[op_code.rt]._u64), "Branching assumption invalid" )

	//branch if rs == rt
	if ( gGPR[op_code.rs]._u32[0] == gGPR[op_code.rt]._u32[0] )
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}
			
		u32 new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
}

void R4300_CALL_TYPE R4300_BNE( R4300_CALL_SIGNATURE )             // Branch on Not Equal
{
	R4300_CALL_MAKE_OP( op_code );

	DAEDALUS_ASSERT( (gGPR[op_code.rs]._u32[0] != gGPR[op_code.rt]._u32[0]) == (gGPR[op_code.rs]._u64 != gGPR[op_code.rt]._u64), "Branching assumption invalid" )

	//branch if rs <> rt
	if ( gGPR[op_code.rs]._u32[0] != gGPR[op_code.rt]._u32[0] )
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32	new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_BLEZ( R4300_CALL_SIGNATURE ) 			// Branch on Less than of Equal to Zero
{
	R4300_CALL_MAKE_OP( op_code );

	DAEDALUS_ASSERT( (gGPR[op_code.rs]._s32[0] <= 0) == (gGPR[op_code.rs]._s64 <= 0), "Branching assumption invalid" )

	//branch if rs <= 0
	//if ((s64)gGPR[op_code.rs] <= 0)
	if (gGPR[op_code.rs]._s32[0] <= 0)
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32	new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_BGTZ( R4300_CALL_SIGNATURE ) 			// Branch on Greater than Zero
{
	R4300_CALL_MAKE_OP( op_code );

	DAEDALUS_ASSERT( (gGPR[op_code.rs]._s32[0] > 0) == (gGPR[op_code.rs]._s64 > 0), "Branching assumption invalid" )

	//branch if rs > 0
	//if ((s64)gGPR[op_code.rs] > 0)
	if (gGPR[op_code.rs]._s32[0] > 0)
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32 new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}


void R4300_CALL_TYPE R4300_DADDI( R4300_CALL_SIGNATURE ) 			// Doubleword ADD Immediate
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Check for overflow
	// Reserved Instruction exception

	//rt = rs + immediate
	gGPR[op_code.rt]._s64 = gGPR[op_code.rs]._s64 + (s32)(s16)op_code.immediate;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_DADDIU( R4300_CALL_SIGNATURE ) 			// Doubleword ADD Immediate Unsigned
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Reserved Instruction exception

	//rt = rs + immediate
	gGPR[op_code.rt]._s64 = gGPR[op_code.rs]._s64 + (s32)(s16)op_code.immediate;
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_ADDI( R4300_CALL_SIGNATURE ) 
{
	R4300_CALL_MAKE_OP( op_code );

	// Generates overflow exception

	//rt = rs + immediate
	gGPR[op_code.rt]._s64 = (s64)(s32)(gGPR[op_code.rs]._s32[0] + (s32)(s16)op_code.immediate);

	CHECK_R0();
}

void R4300_CALL_TYPE R4300_ADDIU( R4300_CALL_SIGNATURE ) 		// Add Immediate Unsigned
{
	R4300_CALL_MAKE_OP( op_code );

	//rt = rs + immediate
	gGPR[op_code.rt]._s64 = (s64)(s32)(gGPR[op_code.rs]._s32[0] + (s32)(s16)op_code.immediate);
	CHECK_R0();

}

void R4300_CALL_TYPE R4300_SLTI( R4300_CALL_SIGNATURE ) 			// Set on Less Than Immediate
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Cast to s32s to ensure sign is taken into account
	if (gGPR[op_code.rs]._s64 < (s64)(s32)(s16)op_code.immediate)
	{
		gGPR[op_code.rt]._u64 = 1;
		CHECK_R0();
	}
	else
	{
		gGPR[op_code.rt]._u64 = 0;
	}
}

void R4300_CALL_TYPE R4300_SLTIU( R4300_CALL_SIGNATURE ) 		// Set on Less Than Immediate Unsigned 	
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Cast to s32s to ensure sign is taken into account
	if (gGPR[op_code.rs]._u64 < (u64)(s64)(s32)(s16)op_code.immediate)
	{
		gGPR[op_code.rt]._u64 = 1;
		CHECK_R0();
	}
	else
	{
		gGPR[op_code.rt]._u64 = 0;
	}
}


void R4300_CALL_TYPE R4300_ANDI( R4300_CALL_SIGNATURE ) 				// AND Immediate
{
	R4300_CALL_MAKE_OP( op_code );

	//rt = rs & immediate
	gGPR[op_code.rt]._u64 = gGPR[op_code.rs]._u64 & (u64)(u16)op_code.immediate;
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_ORI( R4300_CALL_SIGNATURE ) 				// OR Immediate
{
	R4300_CALL_MAKE_OP( op_code );
				
	//rt = rs | immediate
	gGPR[op_code.rt]._u64 = gGPR[op_code.rs]._u64 | (u64)(u16)op_code.immediate;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_XORI( R4300_CALL_SIGNATURE ) 				// XOR Immediate
{
	R4300_CALL_MAKE_OP( op_code );

	//rt = rs ^ immediate
	gGPR[op_code.rt]._u64 = gGPR[op_code.rs]._u64 ^ (u64)(u16)op_code.immediate;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_LUI( R4300_CALL_SIGNATURE ) 				// Load Upper Immediate
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[op_code.rt]._s64 = (s64)(s32)((s32)(s16)op_code.immediate<<16);
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_BEQL( R4300_CALL_SIGNATURE ) 			// Branch on Equal Likely
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs == rt
	if ( gGPR[op_code.rs]._u64 == gGPR[op_code.rt]._u64 )
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32	new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}

void R4300_CALL_TYPE R4300_BNEL( R4300_CALL_SIGNATURE ) 			// Branch on Not Equal Likely
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs <> rt
	if ( gGPR[op_code.rs]._u64 != gGPR[op_code.rt]._u64 )
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32	new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}

void R4300_CALL_TYPE R4300_BLEZL( R4300_CALL_SIGNATURE ) 		// Branch on Less than or Equal to Zero Likely
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs <= 0
	if ( gGPR[op_code.rs]._s64 <= 0 )
	{
		u32	new_pc( gCPUState.CurrentPC + ((s32)(s16)op_code.immediate<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}

void R4300_CALL_TYPE R4300_BGTZL( R4300_CALL_SIGNATURE ) 		// Branch on Greater than Zero Likely
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs > 0
	if ( gGPR[op_code.rs]._s64 > 0 )
	{
		u32	new_pc( gCPUState.CurrentPC + ((s32)(s16)op_code.immediate<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}





void R4300_CALL_TYPE R4300_LB( R4300_CALL_SIGNATURE ) 			// Load Byte
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );

	gGPR[op_code.rt]._s64 = (s64)(s8)Read8Bits(address);
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_LBU( R4300_CALL_SIGNATURE ) 			// Load Byte Unsigned -- Zero extend byte...
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate);
	
	gGPR[op_code.rt]._s64 = (s64)(u8)Read8Bits(address);
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_LH( R4300_CALL_SIGNATURE ) 		// Load Halfword
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	gGPR[op_code.rt]._s64 = (s64)(s16)Read16Bits(address);
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_LHU( R4300_CALL_SIGNATURE )			// Load Halfword Unsigned -- Zero extend word
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );

	gGPR[op_code.rt]._u64 = (u64)(u16)Read16Bits(address);
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_LWL( R4300_CALL_SIGNATURE ) 			// Load Word Left
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate ); 
	u32 nMemory = Read32Bits(address & ~0x3);

	u32 nReg = gGPR[op_code.rt]._u32[0];

	switch (address % 4)
	{
        case 0: nReg = nMemory; break;
        case 1: nReg = ((nReg & 0x000000FF) | (nMemory << 8));  break;
        case 2: nReg = ((nReg & 0x0000FFFF) | (nMemory << 16)); break;
        case 3: nReg = ((nReg & 0x00FFFFFF) | (nMemory << 24)); break;
    }

	gGPR[op_code.rt]._s64 = (s64)(s32)nReg;
	CHECK_R0();
}

// Starcraft - not tested!
void R4300_CALL_TYPE R4300_LDL( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate ); 
	u64 nMemory = Read64Bits(address & ~0x7);		

	u64 nReg = gGPR[op_code.rt]._u64;

	switch (address % 8)
	{
        case 0: nReg = nMemory; break;
        case 1: nReg = ((nReg & 0x00000000000000FFLL) | (nMemory << 8));  break;
        case 2: nReg = ((nReg & 0x000000000000FFFFLL) | (nMemory << 16)); break;
        case 3: nReg = ((nReg & 0x0000000000FFFFFFLL) | (nMemory << 24)); break;
        case 4: nReg = ((nReg & 0x00000000FFFFFFFFLL) | (nMemory << 32)); break;
        case 5: nReg = ((nReg & 0x000000FFFFFFFFFFLL) | (nMemory << 40)); break;
        case 6: nReg = ((nReg & 0x0000FFFFFFFFFFFFLL) | (nMemory << 48)); break;
        case 7: nReg = ((nReg & 0x00FFFFFFFFFFFFFFLL) | (nMemory << 56)); break;
   }

	gGPR[op_code.rt]._u64 = nReg;
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_LWR( R4300_CALL_SIGNATURE ) 			// Load Word Right
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate ); 
	u32 nMemory = Read32Bits(address & ~0x3);
	
	u32 nReg = gGPR[op_code.rt]._u32[0];

	
	switch (address % 4)
	{
        case 0: nReg = (nReg & 0xFFFFFF00) | (nMemory >> 24); break;
        case 1: nReg = (nReg & 0xFFFF0000) | (nMemory >> 16); break;
        case 2: nReg = (nReg & 0xFF000000) | (nMemory >>  8); break;
        case 3: nReg = nMemory; break;
    }

	gGPR[op_code.rt]._s64 = (s64)(s32)nReg;
	CHECK_R0();
}

// Starcraft - not tested!
void R4300_CALL_TYPE R4300_LDR( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate ); 
	u64 nMemory = Read64Bits(address & ~0x7);
	
	u64 nReg = gGPR[op_code.rt]._u64;

	switch (address % 8)
	{
        case 0: nReg = (nReg & 0xFFFFFFFFFFFFFF00LL) | (nMemory >> 56); break;
        case 1: nReg = (nReg & 0xFFFFFFFFFFFF0000LL) | (nMemory >> 48); break;
        case 2: nReg = (nReg & 0xFFFFFFFFFF000000LL) | (nMemory >> 40); break;
        case 3: nReg = (nReg & 0xFFFFFFFF00000000LL) | (nMemory >> 32); break;
        case 4: nReg = (nReg & 0xFFFFFF0000000000LL) | (nMemory >> 24); break;
        case 5: nReg = (nReg & 0xFFFF000000000000LL) | (nMemory >> 16); break;
        case 6: nReg = (nReg & 0xFF00000000000000LL) | (nMemory >>  8); break;
        case 7: nReg = nMemory; break;
    }

	gGPR[op_code.rt]._u64 = nReg;
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_LW( R4300_CALL_SIGNATURE ) 			// Load Word
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	gGPR[op_code.rt]._s64 = (s64)(s32)Read32Bits(address);

	CHECK_R0();
}



void R4300_CALL_TYPE R4300_LWU( R4300_CALL_SIGNATURE ) 			// Load Word Unsigned
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	gGPR[op_code.rt]._u64 = (u64)(u32)Read32Bits(address);

	CHECK_R0();
}

void R4300_CALL_TYPE R4300_SW( R4300_CALL_SIGNATURE ) 			// Store Word
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );

	Write32Bits(address, gGPR[op_code.rt]._u32[0]);
}

void R4300_CALL_TYPE R4300_SH( R4300_CALL_SIGNATURE ) 			// Store Halfword
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	Write16Bits(address, gGPR[op_code.rt]._u16[0]);
}

void R4300_CALL_TYPE R4300_SB( R4300_CALL_SIGNATURE ) 			// Store Byte
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	Write8Bits(address, gGPR[op_code.rt]._u8[0]);
}



void R4300_CALL_TYPE R4300_SWL( R4300_CALL_SIGNATURE ) 			// Store Word Left
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
  
	u32 dwMemory = Read32Bits(address & ~0x3);
	u32 dwReg = gGPR[op_code.rt]._u32[0];
	u32 dwNew = 0;

	switch (address % 4)
	{
	case 0:	dwNew = dwReg; break;			// Aligned
	case 1:	dwNew = (dwMemory & 0xFF000000) | (dwReg >> 8 ); break;
	case 2:	dwNew = (dwMemory & 0xFFFF0000) | (dwReg >> 16); break;
	case 3:	dwNew = (dwMemory & 0xFFFFFF00) | (dwReg >> 24); break;
	}
	Write32Bits(address & ~0x3, dwNew);
}


void R4300_CALL_TYPE R4300_SWR( R4300_CALL_SIGNATURE ) 			// Store Word Right 
{
	R4300_CALL_MAKE_OP( op_code );
	
	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
  
	u32 dwMemory = Read32Bits(address & ~0x3);
	u32 dwReg = gGPR[op_code.rt]._u32[0];
	u32 dwNew = 0;

	switch (address % 4)
	{
	case 0:	dwNew = (dwMemory & 0x00FFFFFF) | (dwReg << 24); break;
	case 1:	dwNew = (dwMemory & 0x0000FFFF) | (dwReg << 16); break;
	case 2:	dwNew = (dwMemory & 0x000000FF) | (dwReg << 8); break;
	case 3:	dwNew = dwReg; break;			// Aligned
	}
	Write32Bits(address & ~0x3, dwNew);

}


void R4300_CALL_TYPE R4300_SDL( R4300_CALL_SIGNATURE )//CYRUS64
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate);
	
	u64 nMemory = Read64Bits(address & ~0x7);
	u64 nReg = gGPR[op_code.rt]._u64;
	u64 nNew = 0;
	
	switch (address % 8)
	{
	case 0:	nNew = nReg; break;			// Aligned
	case 1:	nNew = (nMemory & 0xFF00000000000000LL) | (nReg >> 8); break;
	case 2:	nNew = (nMemory & 0xFFFF000000000000LL) | (nReg >> 16); break;
	case 3:	nNew = (nMemory & 0xFFFFFF0000000000LL) | (nReg >> 24); break;
	case 4:	nNew = (nMemory & 0xFFFFFFFF00000000LL) | (nReg >> 32); break;
	case 5:	nNew = (nMemory & 0xFFFFFFFFFF000000LL) | (nReg >> 40); break;
	case 6:	nNew = (nMemory & 0xFFFFFFFFFFFF0000LL) | (nReg >> 48); break;
	default:nNew = (nMemory & 0xFFFFFFFFFFFFFF00LL) | (nReg >> 56); break;
	}
	Write64Bits(address & ~0x7, nNew);
}

void R4300_CALL_TYPE R4300_SDR( R4300_CALL_SIGNATURE )//CYRUS64
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate);
	
	u64 nMemory = Read64Bits(address & ~0x7);
	u64 nReg = gGPR[op_code.rt]._u64;
	u64 nNew = 0;
	
	//DBGConsole_Msg(0,"Address:		0x%08x", dwAddress );
	
	switch (address % 8)
	{
	case 0:	nNew = (nMemory & 0x00FFFFFFFFFFFFFFLL) | (nReg << 56); break;
	case 1:	nNew = (nMemory & 0x0000FFFFFFFFFFFFLL) | (nReg << 48); break;
	case 2:	nNew = (nMemory & 0x000000FFFFFFFFFFLL) | (nReg << 40); break;
	case 3:	nNew = (nMemory & 0x00000000FFFFFFFFLL) | (nReg << 32); break;
	case 4:	nNew = (nMemory & 0x0000000000FFFFFFLL) | (nReg << 24); break;
	case 5:	nNew = (nMemory & 0x000000000000FFFFLL) | (nReg << 16); break;
	case 6:	nNew = (nMemory & 0x00000000000000FFLL) | (nReg << 8); break;
	default:nNew = nReg; break;			// Aligned
	}
	Write64Bits(address & ~0x7, nNew);
	
	
}


static const char * const gCacheNames[] =
{
	"I", "D", "SI", "SD"
};	

void R4300_CALL_TYPE R4300_CACHE( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

//	return;

#ifdef DAEDALUS_ENABLE_DYNAREC
	u32 cache_op  = op_code.rt;

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );

	// Do Nothing
	u32 dwCache = cache_op & 0x3;
	u32 dwAction = (cache_op >> 2) & 0x7;

	if(dwCache == 0 && dwAction == 0 && address == 0x80000000)
	{
		DBGConsole_Msg( 0, "Cache invalidate - forcibly dumping dynarec contents" );
		CPU_InvalidateICache();
	}

	//DBGConsole_Msg(0, "CACHE %s/%d, 0x%08x", gCacheNames[dwCache], dwAction, address);
#endif
}

void R4300_CALL_TYPE R4300_LWC1( R4300_CALL_SIGNATURE ) 				// Load Word to Copro 1 (FPU)
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	StoreFPR_Word( op_code.ft, Read32Bits(address) );
}


void R4300_CALL_TYPE R4300_LDC1( R4300_CALL_SIGNATURE )				// Load Doubleword to Copro 1 (FPU)
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	StoreFPR_Long( op_code.ft, Read64Bits(address));
}


void R4300_CALL_TYPE R4300_LD( R4300_CALL_SIGNATURE ) 				// Load Doubleword
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	gGPR[op_code.rt]._u64 = Read64Bits(address);
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_SWC1( R4300_CALL_SIGNATURE ) 			// Store Word From Copro 1
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	//Write32Bits(address, (u32)g_qwCPR[1][dwFT]);
	Write32Bits(address, LoadFPR_Word(op_code.ft));
}

void R4300_CALL_TYPE R4300_SDC1( R4300_CALL_SIGNATURE )		// Store Doubleword From Copro 1
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );

	Write64Bits(address, LoadFPR_Long(op_code.ft));
}


void R4300_CALL_TYPE R4300_SD( R4300_CALL_SIGNATURE )			// Store Doubleword
{
	R4300_CALL_MAKE_OP( op_code );

	u32 address = (u32)( gGPR[op_code.base]._s32[0] + (s32)(s16)op_code.immediate );
	Write64Bits(address, gGPR[op_code.rt]._u64);
}



/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////

void R4300_CALL_TYPE R4300_Special_Unk( R4300_CALL_SIGNATURE ) { WARN_NOEXIST("R4300_Special_Unk"); }
void R4300_CALL_TYPE R4300_Special_SLL( R4300_CALL_SIGNATURE ) 		// Shift word Left Logical
{
	R4300_CALL_MAKE_OP( op_code );

	// NOP!
	if ( op_code._u32 == 0 ) return;

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( (gGPR[ op_code.rt ]._u32[0] << op_code.sa) & 0xFFFFFFFF );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SRL( R4300_CALL_SIGNATURE ) 		// Shift word Right Logical
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rt ]._u32[0] >> op_code.sa );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SRA( R4300_CALL_SIGNATURE ) 		// Shift word Right Arithmetic
{
	R4300_CALL_MAKE_OP( op_code );
	
	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rt ]._s32[0] >> op_code.sa );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SLLV( R4300_CALL_SIGNATURE ) 		// Shift word Left Logical Variable
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( (gGPR[ op_code.rt ]._u32[0] << ( gGPR[ op_code.rs ]._u32[0] & 0x1F ) ) & 0xFFFFFFFF );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SRLV( R4300_CALL_SIGNATURE ) 		// Shift word Right Logical Variable
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rt ]._u32[0] >> ( gGPR[ op_code.rs ]._u32[0] & 0x1F ) );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SRAV( R4300_CALL_SIGNATURE ) 		// Shift word Right Arithmetic Variable
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rt ]._s32[0] >> ( gGPR[ op_code.rs ]._u32[0] & 0x1F ) );
	CHECK_R0();
}



void R4300_CALL_TYPE R4300_Special_JR_CheckBootAddress( R4300_CALL_SIGNATURE ) 			// Jump Register
{
	R4300_CALL_MAKE_OP( op_code );
	
	u32	new_pc( gGPR[ op_code.rs ]._u32[0] );

	// This is a hack to detect when the rom's boot code
	// has finished with the CRC check, and is *just* about to 
	// start executing the game code. We apply patches here,
	// otherwise the CRC would fail (which is bad :-)
	if (new_pc == SwapEndian(g_ROM.rh.BootAddress))
	{
		Write32Bits(0x80000318, gRamSize);
		//Write32Bits(0x800003F0, gRamSize);
		DBGConsole_Msg(0, "[RJumping to Game Boot Address]");

		// Disable this on the PSP for the time being (faster booting...)
#ifndef DAEDALUS_PSP
		//Patch_ApplyPatches();
#endif

//		CPU_Halt( "Boot" );

		// Restore normal op handling - this reduces the 
		// overhead of this check for the rest of the
		// execution of the rom.
		R4300SpecialInstruction[SpecOp_JR] = R4300_Special_JR;
	}

	CPU_TakeBranch( new_pc, CPU_BRANCH_INDIRECT );
}

void R4300_CALL_TYPE R4300_Special_JR( R4300_CALL_SIGNATURE ) 			// Jump Register
{
	R4300_CALL_MAKE_OP( op_code );
	
	u32	new_pc( gGPR[ op_code.rs ]._u32[0] );

	CPU_TakeBranch( new_pc, CPU_BRANCH_INDIRECT );
}


void R4300_CALL_TYPE R4300_Special_JALR( R4300_CALL_SIGNATURE ) 		// Jump and Link register
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Jump And Link
	u32	new_pc( gGPR[ op_code.rs ]._u32[0] );
	gGPR[ op_code.rd ]._s64 = (s64)(s32)(gCPUState.CurrentPC + 8);		// Store return address
	CHECK_R0();
	
	CPU_TakeBranch( new_pc, CPU_BRANCH_INDIRECT );
}


void R4300_CALL_TYPE R4300_Special_SYSCALL( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	R4300_Exception_Syscall();
}

void R4300_CALL_TYPE R4300_Special_BREAK( R4300_CALL_SIGNATURE ) 	// BREAK
{
	R4300_CALL_MAKE_OP( op_code );

	DPF( DEBUG_INTR, DSPrintf( "BREAK Called. PC: 0x%08x. COUNT: 0x%08x", gCPUState.CurrentPC, g_qwCPR[0][C0_COUNT]._u32[0] ) );
	R4300_Exception_Break();
}

void R4300_CALL_TYPE R4300_Special_SYNC( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Just ignore
}

void R4300_CALL_TYPE R4300_Special_MFHI( R4300_CALL_SIGNATURE ) 			// Move From MultHI
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = g_qwMultHI._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_MTHI( R4300_CALL_SIGNATURE ) 			// Move To MultHI
{
	R4300_CALL_MAKE_OP( op_code );

	g_qwMultHI._u64 = gGPR[ op_code.rs ]._u64;
}

void R4300_CALL_TYPE R4300_Special_MFLO( R4300_CALL_SIGNATURE ) 			// Move From MultLO
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = g_qwMultLO._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_MTLO( R4300_CALL_SIGNATURE ) 			// Move To MultLO
{
	R4300_CALL_MAKE_OP( op_code );

	g_qwMultLO._u64 = gGPR[ op_code.rs ]._u64;
}

// BEGIN MODIFIED BY Lkb - 8/jun/2001 - changed 0x1f to 0x3f because the value to be shifted is 64-bit long
void R4300_CALL_TYPE R4300_Special_DSLLV( R4300_CALL_SIGNATURE ) 
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 << ( gGPR[ op_code.rs ]._u32[0] & 0x3F );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSRLV( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 >> ( gGPR[ op_code.rs ]._u32[0] & 0x3F );
	CHECK_R0();
}

// Aeroguage uses!
void R4300_CALL_TYPE R4300_Special_DSRAV( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._s64 >> ( gGPR[ op_code.rs ]._u32[0] & 0x3F );
	CHECK_R0();

}
// END MODIFIED BY Lkb - 8/jun/2001



void R4300_CALL_TYPE R4300_Special_MULT( R4300_CALL_SIGNATURE ) 			// MULTiply Signed
{
	R4300_CALL_MAKE_OP( op_code );

	s64 dwResult = (s64)gGPR[ op_code.rs ]._s32[0] * (s64)gGPR[ op_code.rt ]._s32[0];
	g_qwMultLO._u64 = (s64)(s32)(dwResult);
	g_qwMultHI._u64 = (s64)(s32)(dwResult >> 32);

}

void R4300_CALL_TYPE R4300_Special_MULTU( R4300_CALL_SIGNATURE ) 		// MULTiply Unsigned
{
	R4300_CALL_MAKE_OP( op_code );

	u64 dwResult = (u64)gGPR[ op_code.rs ]._u32[0] * (u64)gGPR[ op_code.rt ]._u32[0];
	g_qwMultLO._u64 = (s64)(s32)(dwResult);
	g_qwMultHI._u64 = (s64)(s32)(dwResult >> 32);
}

void R4300_CALL_TYPE R4300_Special_DIV( R4300_CALL_SIGNATURE ) 			//DIVide
{
	R4300_CALL_MAKE_OP( op_code );

	s32 nDividend = gGPR[ op_code.rs ]._s32[0];
	s32 nDivisor  = gGPR[ op_code.rt ]._s32[0];

	if (nDivisor)
	{
		g_qwMultLO._u64 = (s64)(s32)(nDividend / nDivisor);
		g_qwMultHI._u64 = (s64)(s32)(nDividend % nDivisor);
	}
}

void R4300_CALL_TYPE R4300_Special_DIVU( R4300_CALL_SIGNATURE ) 			// DIVide Unsigned
{
	R4300_CALL_MAKE_OP( op_code );

	u32 dwDividend = gGPR[ op_code.rs ]._u32[0];
	u32 dwDivisor  = gGPR[ op_code.rt ]._u32[0];

	if (dwDivisor) {
		g_qwMultLO._u64 = (s64)(s32)(dwDividend / dwDivisor);
		g_qwMultHI._u64 = (s64)(s32)(dwDividend % dwDivisor);
	}
}

void R4300_CALL_TYPE R4300_Special_DMULT( R4300_CALL_SIGNATURE ) 		// Double Multiply
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	g_qwMultLO._u64 = gGPR[ op_code.rs ]._s64 * gGPR[ op_code.rt ]._s64;
	g_qwMultHI._u64 = 0;
}

void R4300_CALL_TYPE R4300_Special_DMULTU( R4300_CALL_SIGNATURE ) 			// Double Multiply Unsigned
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	g_qwMultLO._u64 = gGPR[ op_code.rs ]._u64 * gGPR[ op_code.rt ]._u64;
	g_qwMultHI._u64 = 0;
}

void R4300_CALL_TYPE R4300_Special_DDIV( R4300_CALL_SIGNATURE ) 				// Double Divide
{
	R4300_CALL_MAKE_OP( op_code );

	s64 qwDividend = gGPR[ op_code.rs ]._s64;
	s64 qwDivisor = gGPR[ op_code.rt ]._s64;

	// Reserved Instruction exception
	if (qwDivisor)
	{
		g_qwMultLO._u64 = qwDividend / qwDivisor;
		g_qwMultHI._u64 = qwDividend % qwDivisor;
	}
}

void R4300_CALL_TYPE R4300_Special_DDIVU( R4300_CALL_SIGNATURE ) 			// Double Divide Unsigned
{
	R4300_CALL_MAKE_OP( op_code );
	
	u64 qwDividend = gGPR[ op_code.rs ]._u64;
	u64 qwDivisor = gGPR[ op_code.rt ]._u64;

	// Reserved Instruction exception
	if (qwDivisor)
	{
		g_qwMultLO._u64 = qwDividend / qwDivisor;
		g_qwMultHI._u64 = qwDividend % qwDivisor;
	}
}

void R4300_CALL_TYPE R4300_Special_ADD( R4300_CALL_SIGNATURE ) 			// ADD signed - may throw exception
{
	R4300_CALL_MAKE_OP( op_code );

	// Can generate overflow exception
	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rs ]._s32[0] + gGPR[ op_code.rt ]._s32[0] );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_ADDU( R4300_CALL_SIGNATURE ) 			// ADD Unsigned - doesn't throw exception
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rs ]._s32[0] + gGPR[ op_code.rt ]._s32[0] );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SUB( R4300_CALL_SIGNATURE ) 			// SUB Signed - may throw exception
{
	R4300_CALL_MAKE_OP( op_code );

	// Can generate overflow exception
	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rs ]._s32[0] - gGPR[ op_code.rt ]._s32[0] );
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_Special_SUBU( R4300_CALL_SIGNATURE ) 			// SUB Unsigned - doesn't throw exception
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._s64 = (s64)(s32)( gGPR[ op_code.rs ]._s32[0] - gGPR[ op_code.rt ]._s32[0] );
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_Special_AND( R4300_CALL_SIGNATURE ) 				// logical AND
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rs ]._u64 & gGPR[ op_code.rt ]._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_OR( R4300_CALL_SIGNATURE ) 				// logical OR
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rs ]._u64 | gGPR[ op_code.rt ]._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_XOR( R4300_CALL_SIGNATURE ) 				// logical XOR
{
	R4300_CALL_MAKE_OP( op_code );


	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rs ]._u64 ^ gGPR[ op_code.rt ]._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_NOR( R4300_CALL_SIGNATURE ) 				// logical Not OR
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = ~( gGPR[ op_code.rs ]._u64 | gGPR[ op_code.rt ]._u64 );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_SLT( R4300_CALL_SIGNATURE ) 				// Set on Less Than
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Cast to s32s to ensure sign is taken into account
	if ( gGPR[ op_code.rs ]._s64 < gGPR[ op_code.rt ]._s64 )
	{
		gGPR[ op_code.rd ]._u64 = 1;
		CHECK_R0();
	}
	else
	{
		gGPR[ op_code.rd ]._u64 = 0;
	}
}

void R4300_CALL_TYPE R4300_Special_SLTU( R4300_CALL_SIGNATURE ) 				// Set on Less Than Unsigned
{
	R4300_CALL_MAKE_OP( op_code );

	// Treated as unsigned....
	if ( gGPR[ op_code.rs ]._u64 < gGPR[ op_code.rt ]._u64 )
	{
		gGPR[ op_code.rd ]._u64 = 1;
		CHECK_R0();
	}
	else
	{
		gGPR[ op_code.rd ]._u64 = 0;
	}

}


void R4300_CALL_TYPE R4300_Special_DADD( R4300_CALL_SIGNATURE )//CYRUS64 
{
	R4300_CALL_MAKE_OP( op_code );
  
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 + gGPR[ op_code.rs ]._u64;	
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DADDU( R4300_CALL_SIGNATURE )//CYRUS64
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 + gGPR[ op_code.rs ]._u64;
	CHECK_R0();
}



void R4300_CALL_TYPE R4300_Special_DSUB( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 - gGPR[ op_code.rs ]._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSUBU( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 - gGPR[ op_code.rs ]._u64;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSLL( R4300_CALL_SIGNATURE ) 
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 << op_code.sa;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSRL( R4300_CALL_SIGNATURE ) 
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
    gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 >> op_code.sa;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSRA( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._s64 >> op_code.sa;
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSLL32( R4300_CALL_SIGNATURE ) 			// Double Shift Left Logical 32
{
	R4300_CALL_MAKE_OP( op_code );
	
	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 << ( 32 + op_code.sa );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSRL32( R4300_CALL_SIGNATURE ) 			// Double Shift Right Logical 32
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._u64 >> ( 32 + op_code.sa );
	CHECK_R0();
}

void R4300_CALL_TYPE R4300_Special_DSRA32( R4300_CALL_SIGNATURE ) 			// Double Shift Right Arithmetic 32
{
	R4300_CALL_MAKE_OP( op_code );

	// Reserved Instruction exception
	gGPR[ op_code.rd ]._u64 = gGPR[ op_code.rt ]._s64 >> ( 32 + op_code.sa );
	CHECK_R0();
}


/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////




void R4300_CALL_TYPE R4300_RegImm_Unk( R4300_CALL_SIGNATURE ) {  WARN_NOEXIST("R4300_RegImm_Unk"); }


void R4300_CALL_TYPE R4300_RegImm_BLTZ( R4300_CALL_SIGNATURE ) 			// Branch on Less than Zero
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs < 0
	if ( gGPR[ op_code.rs ]._s64 < 0 )
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32	new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_RegImm_BLTZL( R4300_CALL_SIGNATURE ) 			// Branch on Less than Zero Likely
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs < 0
	if ( gGPR[ op_code.rs ]._s64 < 0 )
	{
		u32	new_pc( gCPUState.CurrentPC + ((s32)(s16)op_code.immediate<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}

}
void R4300_CALL_TYPE R4300_RegImm_BLTZAL( R4300_CALL_SIGNATURE ) 		// Branch on Less than Zero And Link
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs >= 0
	// Store the return address even if branch not taken
	gGPR[REG_ra]._s64 = (s64)(s32)(gCPUState.CurrentPC + 8);		// Store return address	
	if ( gGPR[ op_code.rs ]._s64 < 0 )
	{
		u32	new_pc( gCPUState.CurrentPC + ((s32)(s16)op_code.immediate<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_RegImm_BGEZ( R4300_CALL_SIGNATURE ) 			// Branch on Greater than or Equal to Zero
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs >= 0
	if ( gGPR[ op_code.rs ]._s64 >= 0 )
	{
		s16 offset = (s16)op_code.immediate;

		if( offset == -1 )
		{
			SpeedHack( op_code );
		}

		u32	new_pc( gCPUState.CurrentPC + ((s32)offset<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_RegImm_BGEZL( R4300_CALL_SIGNATURE ) 			// Branch on Greater than or Equal to Zero Likely
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs >= 0
	if ( gGPR[ op_code.rs ]._s64 >= 0 )
	{
		u32	new_pc( gCPUState.CurrentPC + ((s32)(s16)op_code.immediate<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}

void R4300_CALL_TYPE R4300_RegImm_BGEZAL( R4300_CALL_SIGNATURE ) 		// Branch on Greater than or Equal to Zero And Link
{
	R4300_CALL_MAKE_OP( op_code );

	//branch if rs >= 0
	// This always happens, even if branch not taken
	gGPR[REG_ra]._s64 = (s64)(s32)(gCPUState.CurrentPC + 8);		// Store return address	
	if ( gGPR[ op_code.rs ]._s64 >= 0 )
	{
		u32	new_pc( gCPUState.CurrentPC + ((s32)(s16)op_code.immediate<<2) + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}



/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////

void R4300_CALL_TYPE R4300_Cop0_Unk( R4300_CALL_SIGNATURE ) { WARN_NOEXIST("R4300_Cop0_Unk"); }
void R4300_CALL_TYPE R4300_TLB_Unk( R4300_CALL_SIGNATURE )  { WARN_NOEXIST("R4300_TLB_Unk"); }

void R4300_CALL_TYPE R4300_Cop0_TLB( R4300_CALL_SIGNATURE ) { R4300_CALL_MAKE_OP( op_code ); R4300TLBInstruction[ op_code.cop0tlb_funct ]( R4300_CALL_ARGUMENTS ); }


void R4300_CALL_TYPE R4300_Cop0_MFC0( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

#ifdef _DEBUG
	if ( op_code.fs == C0_CAUSE )
	{
		bool	mi_interrupt_set( (Memory_MI_GetRegister(MI_INTR_MASK_REG) & Memory_MI_GetRegister(MI_INTR_REG)) != 0 );
		bool	cause_int_3_set( (g_qwCPR[0][C0_CAUSE]._u32[ 0 ] & CAUSE_IP3) != 0 );

		DAEDALUS_ASSERT( mi_interrupt_set == cause_int_3_set, "CAUSE_IP3 inconsistant with MI_INTR_REG" );
	}
#endif

	// Copy from FS to RT
	if ( op_code.fs == C0_RAND )
	{
		u32 dwWired = g_qwCPR[0][C0_WIRED]._u32[0] & 0x1F;

		// Select a value between dwWired and 31
		// We should use TLB least-recently used here too?
		gGPR[ op_code.rt ]._s64 = (rand()%(32-dwWired)) + dwWired;
	}
	else
	{
		gGPR[ op_code.rt ]._s64 = (s64)g_qwCPR[0][ op_code.fs ]._s32[0];
	}

	CHECK_R0();
}

// Move Word To CopReg
void R4300_CALL_TYPE R4300_Cop0_MTC0( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Copy from RT to FS
	u64 new_value = gGPR[ op_code.rt ]._u64;

	switch ( op_code.fs )
	{
		case C0_CONTEXT:
			DBGConsole_Msg(0, "Setting context register to 0x%08x", (u32)new_value);
			g_qwCPR[0][ op_code.fs ]._u64 = new_value;
			break;

		case C0_WIRED:
			// Set to top limit on write to wired
			g_qwCPR[0][C0_RAND]._u64 = 32-1;
			DBGConsole_Msg(0, "Setting Wired register to 0x%08x", (u32)new_value);
			g_qwCPR[0][ op_code.fs ]._u64 = new_value;
			break;
		case C0_RAND:
		case C0_BADVADDR:
		case C0_PRID:
		case C0_CACHE_ERR:			// Furthermore, this reg must return 0 on reads.

			// All these registers are read only - make sure that software doesn't write to them
			DBGConsole_Msg(0, "MTC0. Software attempted to write to read only reg %s: 0x%08x", Cop0RegNames[ op_code.fs ], (u32)new_value);
			break;

		case C0_CAUSE:
			// Only IP1:0 (Interrupt Pending) bits are software writeable.
			// On writes, set all others to 0. Is this correct?
			//  Other bits are CE (copro error) BD (branch delay), the other
			// Interrupt pendings and EscCode.
			if ( (new_value&~(CAUSE_SW1|CAUSE_SW2)) != (g_qwCPR[0][C0_CAUSE]._u64&~(CAUSE_SW1|CAUSE_SW2))  )
			{
				DBGConsole_Msg( 0, "[MWas previously clobbering CAUSE REGISTER" );
			}

			DPF( DEBUG_REGS, DSPrintf( "CAUSE set to 0x%08x (was: 0x%08x)", (u32)new_value, gGPR[ op_code.rt ]._u32[0] ) );
			g_qwCPR[0][C0_CAUSE]._u64 &=             ~(CAUSE_SW1|CAUSE_SW2);
			g_qwCPR[0][C0_CAUSE]._u64 |= (new_value & (CAUSE_SW1|CAUSE_SW2));
			break;
		case C0_SR:
			// Software can enable/disable interrupts here. We check if Interrupt Enable is
			//  set, and if there are any pending interrupts. If there are, then we set the
			//  CHECK_POSTPONED_INTERRUPTS flag to make sure we check for interrupts that have
			//  occurred since we disabled interrupts

			R4300_SetSR((u32)new_value);
			break;

		case C0_COUNT:
			{
				// See comments below for COMPARE.
				// When this register is set, we need to check whether the next timed interrupt will
				//  be due to vertical blank or COMPARE
				g_qwCPR[0][C0_COUNT]._u64 = new_value;

				DBGConsole_Msg(0, "Count set - setting int");
				// Add an event for this compare:
				/*if ((u32)g_qwCPR[0][C0_COMPARE] > (u32)g_qwCPR[0][C0_COUNT])
				{
					CPU_AddEvent((u32)g_qwCPR[0][C0_COMPARE] - (u32)g_qwCPR[0][C0_COUNT],
								CPU_EVENT_COMPARE);
				}*/

				break;
			}
		case C0_COMPARE:
			{
				// When the value of COUNT equals the value of COMPARE, IP7 of the CAUSE register is set 
				// (Timer interrupt). Writing to this register clears the timer interrupt pending flag.
				CPU_SetCompare(new_value);
			}
			break;


		// Need to check CONFIG register writes - not all fields are writable.
		// This also sets Endianness mode.

		// WatchHi/WatchLo are used to create a Watch Trap. This may not need implementing, but we should
		// Probably provide a warning on writes, just so that we know
		case C0_WATCHLO:	
			DBGConsole_Msg( 0, "[MWROTE TO WATCHLO REGISTER!" );
			g_qwCPR[0][ op_code.fs ]._u64 = new_value;
			break;
		case C0_WATCHHI:
			DBGConsole_Msg( 0, "[MWROTE TO WATCHHI REGISTER!" );
			g_qwCPR[0][ op_code.fs ]._u64 = new_value;
			break;

		default:
			// No specific handling needs for writes to these registers.
			g_qwCPR[0][ op_code.fs ]._u64 = new_value;
			break;
	}
}


void R4300_CALL_TYPE R4300_TLB_TLBR( R4300_CALL_SIGNATURE ) 				// TLB Read
{
	R4300_CALL_MAKE_OP( op_code );

	u32 index = g_qwCPR[0][C0_INX]._u32[0] & 0x1F;

	g_qwCPR[0][C0_PAGEMASK]._u64 = g_TLBs[index].mask;
	g_qwCPR[0][C0_ENTRYHI ]._u64 = g_TLBs[index].hi   & (~g_TLBs[index].pagemask);
	g_qwCPR[0][C0_ENTRYLO0]._u64 = g_TLBs[index].pfne | g_TLBs[index].g;
	g_qwCPR[0][C0_ENTRYLO1]._u64 = g_TLBs[index].pfno | g_TLBs[index].g;

	DPF( DEBUG_TLB, DSPrintf( "TLBR: INDEX: 0x%04x. PAGEMASK: 0x%08x.", index, g_qwCPR[0][C0_PAGEMASK]._u32[0] ) );
	DPF( DEBUG_TLB, DSPrintf( "      ENTRYHI: 0x%08x. ENTRYLO1: 0x%08x. ENTRYLO0: 0x%08x", g_qwCPR[0][C0_ENTRYHI]._u32[0], g_qwCPR[0][C0_ENTRYLO1]._u32[0], g_qwCPR[0][C0_ENTRYLO0]._u32[0] ) );
}


void R4300_CALL_TYPE R4300_TLB_TLBWI( R4300_CALL_SIGNATURE )			// TLB Write Index
{
	R4300_CALL_MAKE_OP( op_code );

	u32 i = g_qwCPR[0][C0_INX]._u32[0] & 0x1F;

	DPF( DEBUG_TLB, DSPrintf( "TLBWI: INDEX: 0x%04x. PAGEMASK: 0x%08x.", i, g_qwCPR[0][C0_PAGEMASK]._u32[0] ) );
	DPF( DEBUG_TLB, DSPrintf( "       ENTRYHI: 0x%08x. ENTRYLO1: 0x%08x. ENTRYLO0: 0x%08x", g_qwCPR[0][C0_ENTRYHI]._u32[0], g_qwCPR[0][C0_ENTRYLO1]._u32[0], g_qwCPR[0][C0_ENTRYLO0]._u32[0] ) );

	// From the R4300i Instruction manual:
	// The G bit of the TLB is written with the logical AND of the G bits of the EntryLo0 and EntryLo1 regs
	// The TLB entry is loaded with the contents of the EntryHi and EntryLo regs.

	// TLB[INDEX] <- PageMask || (EntryHi AND NOT PageMask) || EntryLo1 || EntryLo0

	g_TLBs[i].pagemask	= g_qwCPR[0][C0_PAGEMASK]._u32[0];
	g_TLBs[i].hi		= g_qwCPR[0][C0_ENTRYHI ]._u32[0];
	g_TLBs[i].pfno		= g_qwCPR[0][C0_ENTRYLO1]._u32[0];		// Clear Global bit?
	g_TLBs[i].pfne		= g_qwCPR[0][C0_ENTRYLO0]._u32[0];		// Clear Global bit?

	g_TLBs[i].g = g_qwCPR[0][C0_ENTRYLO1]._u32[0] &
		          g_qwCPR[0][C0_ENTRYLO0]._u32[0] &
				  TLBLO_G;

	// Build the masks:
	g_TLBs[i].mask     =  g_TLBs[i].pagemask | (~TLBHI_VPN2MASK);
	g_TLBs[i].mask2    =  g_TLBs[i].mask>>1;
	g_TLBs[i].vpnmask  = ~g_TLBs[i].mask;
	g_TLBs[i].vpn2mask =  g_TLBs[i].vpnmask>>1;

	g_TLBs[i].addrcheck= g_TLBs[i].hi & g_TLBs[i].vpnmask;

	g_TLBs[i].pfnehi = ((g_TLBs[i].pfne<<TLBLO_PFNSHIFT) & g_TLBs[i].vpn2mask);
	g_TLBs[i].pfnohi = ((g_TLBs[i].pfno<<TLBLO_PFNSHIFT) & g_TLBs[i].vpn2mask);

	switch (g_TLBs[i].pagemask)
	{
		case TLBPGMASK_4K:	// 4k 
			DPF(DEBUG_TLB, "       4k Pagesize");
            g_TLBs[i].checkbit = 0x00001000;   // bit 12
            break;
        case TLBPGMASK_16K: //  16k pagesize 
			DPF(DEBUG_TLB, "       16k Pagesize");
            g_TLBs[i].checkbit = 0x00004000;   // bit 14
            break;
        case TLBPGMASK_64K: //  64k pagesize
			DPF(DEBUG_TLB, "       64k Pagesize");
            g_TLBs[i].checkbit = 0x00010000;   // bit 16
            break;
        case 0x0007e000: // 256k pagesize
			DPF(DEBUG_TLB, "       256k Pagesize");
            g_TLBs[i].checkbit = 0x00040000;   // bit 18
            break;
        case 0x001fe000: //   1M pagesize
			DPF(DEBUG_TLB, "       1M Pagesize");
            g_TLBs[i].checkbit = 0x00100000;   // bit 20
            break;
        case 0x007fe000: //   4M pagesize
			DPF(DEBUG_TLB, "       4M Pagesize");
            g_TLBs[i].checkbit = 0x00400000;   // bit 22
            break;
        case 0x01ffe000: //  16M pagesize
			DPF(DEBUG_TLB, "       16M Pagesize");
            g_TLBs[i].checkbit = 0x01000000;   // bit 24
            break;
        default: // should not happen! 
			DPF(DEBUG_TLB, "       Unknown Pagesize");
            g_TLBs[i].checkbit = 0;
            break;
	}
}


void R4300_CALL_TYPE R4300_TLB_TLBWR( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	u32 i;
	u32 iLeastRecent( 0 );			// Was uninitialised - not sure if this mattered
	u32 dwLeastRecent;
	
	// Select a value for index between dwWired and 31
	u32 dwWired = g_qwCPR[0][C0_WIRED]._u32[0] & 0x1F;
	//i = (rand()%(32-dwWired)) + dwWired;

	// Don't choose random value - choose the least recently used page to 
	// replace
	dwLeastRecent = ~0;
	for (i = dwWired; i < 32; i++)
	{
		if (g_TLBs[i].lastaccessed < dwLeastRecent)
		{
			iLeastRecent = i;
			dwLeastRecent = g_TLBs[i].lastaccessed;
		}
	}

	i = iLeastRecent;

	//DBGConsole_Msg(0, "TLBWR: Using %d for C0_RAND", i);

	DPF( DEBUG_TLB, DSPrintf( "TLBWR: INDEX: 0x%04x. PAGEMASK: 0x%08x.", i, g_qwCPR[0][C0_PAGEMASK]._u32[0] ) );
	DPF( DEBUG_TLB, DSPrintf( "       ENTRYHI: 0x%08x. ENTRYLO1: 0x%08x. ENTRYLO0: 0x%08x", g_qwCPR[0][C0_ENTRYHI]._u32[0], g_qwCPR[0][C0_ENTRYLO1]._u32[0], g_qwCPR[0][C0_ENTRYLO0]._u32[0] ) );

	// From the R4300i Instruction manual:
	// The G bit of the TLB is written with the logical AND of the G bits of the EntryLo0 and EntryLo1 regs
	// The TLB entry is loaded with the contents of the EntryHi and EntryLo regs.

	// TLB[INDEX] <- PageMask || (EntryHi AND NOT PageMask) || EntryLo1 || EntryLo0

	g_TLBs[i].pagemask	= g_qwCPR[0][C0_PAGEMASK]._u32[0];
	g_TLBs[i].hi		= g_qwCPR[0][C0_ENTRYHI ]._u32[0];
	g_TLBs[i].pfno		= g_qwCPR[0][C0_ENTRYLO1]._u32[0];		// Clear Global bit?
	g_TLBs[i].pfne		= g_qwCPR[0][C0_ENTRYLO0]._u32[0];		// Clear Global bit?

	g_TLBs[i].g = g_qwCPR[0][C0_ENTRYLO1]._u32[0] &
		          g_qwCPR[0][C0_ENTRYLO0]._u32[0] &
				  TLBLO_G;

	// Build the masks:
	g_TLBs[i].mask      =  g_TLBs[i].pagemask | (~TLBHI_VPN2MASK); // 0x1fff
	g_TLBs[i].mask2     =  g_TLBs[i].mask>>1;
	g_TLBs[i].vpnmask   = ~g_TLBs[i].mask;
	g_TLBs[i].vpn2mask  =  g_TLBs[i].vpnmask>>1;

	g_TLBs[i].addrcheck = g_TLBs[i].hi & g_TLBs[i].vpnmask;

	g_TLBs[i].pfnehi = ((g_TLBs[i].pfne<<TLBLO_PFNSHIFT) & g_TLBs[i].vpn2mask);
	g_TLBs[i].pfnohi = ((g_TLBs[i].pfno<<TLBLO_PFNSHIFT) & g_TLBs[i].vpn2mask);


	switch (g_TLBs[i].pagemask)
	{
		case TLBPGMASK_4K:	// 4k 
			DPF(DEBUG_TLB, "       4k Pagesize");
            g_TLBs[i].checkbit = 0x00001000;   // bit 12
            break;
        case TLBPGMASK_16K: //  16k pagesize 
			DPF(DEBUG_TLB, "       16k Pagesize");
            g_TLBs[i].checkbit = 0x00004000;   // bit 14
            break;
        case TLBPGMASK_64K: //  64k pagesize
			DPF(DEBUG_TLB, "       64k Pagesize");
            g_TLBs[i].checkbit = 0x00010000;   // bit 16
            break;
        case 0x0007e000: // 256k pagesize
			DPF(DEBUG_TLB, "       256k Pagesize");
            g_TLBs[i].checkbit = 0x00040000;   // bit 18
            break;
        case 0x001fe000: //   1M pagesize
			DPF(DEBUG_TLB, "       1M Pagesize");
            g_TLBs[i].checkbit = 0x00100000;   // bit 20
            break;
        case 0x007fe000: //   4M pagesize
			DPF(DEBUG_TLB, "       4M Pagesize");
            g_TLBs[i].checkbit = 0x00400000;   // bit 22
            break;
        case 0x01ffe000: //  16M pagesize
			DPF(DEBUG_TLB, "       16M Pagesize");
            g_TLBs[i].checkbit = 0x01000000;   // bit 24
            break;
        default: // should not happen! 
			DPF(DEBUG_TLB, "       Unknown Pagesize");
            g_TLBs[i].checkbit = 0;
            break;
	}
}


void R4300_CALL_TYPE R4300_TLB_TLBP( R4300_CALL_SIGNATURE ) 				// TLB Probe
{
	R4300_CALL_MAKE_OP( op_code );

	bool bFound = false;

	u32 dwEntryHi = g_qwCPR[0][C0_ENTRYHI]._u32[0];

	DPF( DEBUG_TLB, DSPrintf( "TLBP: ENTRYHI: 0x%08x", dwEntryHi ) );
	//DBGConsole_Msg(0, "TLBP: ENTRYHI: 0x%08x", dwEntryHi);

    for( u32 i = 0; i < 32; i++ )
	{
		if( ((g_TLBs[i].hi & TLBHI_VPN2MASK) ==
		     (dwEntryHi    & TLBHI_VPN2MASK)) &&
			(
				 (g_TLBs[i].g) ||
				((g_TLBs[i].hi & TLBHI_PIDMASK) ==
				 (dwEntryHi    & TLBHI_PIDMASK))
			) ) {
				DPF( DEBUG_TLB, DSPrintf( "   Found matching TLB Entry - 0x%04x", i ) );
				g_qwCPR[0][C0_INX]._u64 = i;
				bFound = true;
				break;
            }       
    }

	if (!bFound)
	{
		//DBGConsole_Msg(0, "   No matching TLB Entry Found for 0x%08x", dwEntryHi);
		DPF( DEBUG_TLB, DSPrintf( "   No matching TLB Entry Found for 0x%08x", dwEntryHi ) );
		g_qwCPR[0][C0_INX]._u64 = TLBINX_PROBE;

		//CPUHalt();
	}
	else
	{
		//DBGConsole_Msg(0, "   Matching TLB Entry Found for 0x%08x", dwEntryHi);
		//CPUHalt();
	}

}

void R4300_CALL_TYPE R4300_TLB_ERET( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	if( g_qwCPR[0][C0_SR]._u64 & SR_ERL )
	{
		// Returning from an error trap
		DPF(DEBUG_INTR, "ERET: Returning from error trap");
		CPU_SetPC( g_qwCPR[0][C0_ERROR_EPC]._u32[0] );
		g_qwCPR[0][C0_SR]._u64 &= ~SR_ERL;
	}
	else
	{
		DPF(DEBUG_INTR, "ERET: Returning from interrupt/exception");
		// Returning from an exception
		CPU_SetPC( g_qwCPR[0][C0_EPC]._u32[0] );
		g_qwCPR[0][C0_SR]._u64 &= ~SR_EXL;
	}
	// Point to previous instruction (as we increment the pointer immediately afterwards
	DECREMENT_PC();

	// Ensure we don't execute this in the delay slot
	gCPUState.Delay = NO_DELAY;

	g_bLLbit = 0;
}

/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////


void R4300_CALL_TYPE R4300_Cop1_Unk( R4300_CALL_SIGNATURE )     { WARN_NOEXIST("R4300_Cop1_Unk"); }
void R4300_CALL_TYPE R4300_Cop1_BCInstr( R4300_CALL_SIGNATURE ) { R4300_CALL_MAKE_OP( op_code ); R4300Cop1BC1Instruction[ op_code.cop1_bc ]( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_SInstr( R4300_CALL_SIGNATURE )  { R4300_CALL_MAKE_OP( op_code ); R4300Cop1SInstruction[ op_code.cop1_funct ]( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_DInstr( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code ); 

	if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
	{
		R4300Cop1DInstruction_64[ op_code.cop1_funct ]( R4300_CALL_ARGUMENTS );
	}
	else
	{
		R4300Cop1DInstruction_32[ op_code.cop1_funct ]( R4300_CALL_ARGUMENTS );
	}
}

void R4300_CALL_TYPE R4300_Cop1_LInstr( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	switch ( op_code.cop1_funct )
	{
		case Cop1OpFunc_CVT_S:
			R4300_Cop1_L_CVT_S( R4300_CALL_ARGUMENTS );
			return;
		case Cop1OpFunc_CVT_D:
			R4300_Cop1_L_CVT_D( R4300_CALL_ARGUMENTS );
			return;
	}
}


void R4300_CALL_TYPE R4300_Cop1_WInstr( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	switch ( op_code.cop1_funct )
	{
		case Cop1OpFunc_CVT_S:
			R4300_Cop1_W_CVT_S( R4300_CALL_ARGUMENTS );
			return;
		case Cop1OpFunc_CVT_D:
			R4300_Cop1_W_CVT_D( R4300_CALL_ARGUMENTS );
			return;
	}
	WARN_NOEXIST("R4300_Cop1_WInstr_Unk");
}



void R4300_CALL_TYPE R4300_Cop1_MTC1( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Manual says top bits undefined after load
	StoreFPR_Word( op_code.fs,  gGPR[ op_code.rt ]._s32[0] );
}

void R4300_CALL_TYPE R4300_Cop1_DMTC1( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// Manual says top bits undefined after load
	StoreFPR_Long( op_code.fs, gGPR[ op_code.rt ]._u64 );
}


void R4300_CALL_TYPE R4300_Cop1_MFC1( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// MFC1 in the manual says this is a sign-extended result
	gGPR[ op_code.rt ]._s64 = (s64)(s32)LoadFPR_Word( op_code.fs );
	CHECK_R0();

}

void R4300_CALL_TYPE R4300_Cop1_DMFC1( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	gGPR[ op_code.rt ]._s64 = LoadFPR_Long( op_code.fs );
	CHECK_R0();
}


void R4300_CALL_TYPE R4300_Cop1_CFC1( R4300_CALL_SIGNATURE ) 		// move Control word From Copro 1
{
	R4300_CALL_MAKE_OP( op_code );

	// Only defined for reg 0 or 31
	if ( op_code.fs == 0 || op_code.fs == 31 )
	{
		gGPR[ op_code.rt ]._s64 = (s64)g_qwCCR[1][ op_code.fs ]._s32[0];
		CHECK_R0();

		//if ( op_code.fs == 0 )
		//{
		//	DBGConsole_Msg( 0, "Reading FCR00 - %08x at %08x", gGPR[ op_code.rt ]._u32[ 0 ], gCPUState.CurrentPC  );
		//}
		//else
		//{
		//	DBGConsole_Msg( 0, "Reading FCR32 - %08x at %08x", gGPR[ op_code.rt ]._u32[ 0 ], gCPUState.CurrentPC  );
		//}
	}
	else
	{
	}
}

void R4300_CALL_TYPE R4300_Cop1_CTC1( R4300_CALL_SIGNATURE ) 		// move Control word To Copro 1
{
	R4300_CALL_MAKE_OP( op_code );

	// Only defined for reg 0 or 31
	// TODO - Maybe an exception was raised?
	if ( op_code.fs == 0 )
	{
		g_qwCCR[1][ op_code.fs ]._u64 = gGPR[ op_code.rt ]._u64;

	}
	else if ( op_code.fs == 31 )
	{
		g_qwCCR[1][ op_code.fs ] = gGPR[ op_code.rt ];

		u32		fpcr( g_qwCCR[1][ op_code.fs ]._u32[ 0 ] );

		/*
		if ( fpcr & FPCSR_FS )
		{
			DBGConsole_Msg( 0, "FCR31: Flush denormalised results to 0, no exception" );
		}
		else
		{
			DBGConsole_Msg( 0, "FCR31: denormalised results cause exception" );
		}

		u32		fp_cause(  fpcr & ( FPCSR_CE|FPCSR_CV|FPCSR_CZ|FPCSR_CO|FPCSR_CU|FPCSR_CI ) );
		u32		fp_enable( fpcr & (	         FPCSR_EV|FPCSR_EZ|FPCSR_EO|FPCSR_EU|FPCSR_EI ) );
		u32		fp_flags(  fpcr & (          FPCSR_FV|FPCSR_FZ|FPCSR_FO|FPCSR_FU|FPCSR_FI ) );
	
		if ( fp_cause || fp_enable || fp_flags )
		{
			DBGConsole_Msg( 0, "FPCR: Cause %08x, Enable %08x, Flags %08x",
				(fp_cause >> 12), (fp_enable>>7), (fp_flags>>2) );
		}
		*/

		switch ( fpcr & FPCSR_RM_MASK )
		{
		case FPCSR_RM_RN:		gRoundingMode = RM_NEAR;	break;
		case FPCSR_RM_RZ:		gRoundingMode = RM_CHOP;	break;
		case FPCSR_RM_RP:		gRoundingMode = RM_UP;		break;
		case FPCSR_RM_RM:		gRoundingMode = RM_DOWN;	break;
		default:				NODEFAULT;
		}

		SET_ROUND_MODE( gRoundingMode );
	}
	else
	{

	}

	// Now generate lots of exceptions :-)
}




void R4300_CALL_TYPE R4300_BC1_BC1F( R4300_CALL_SIGNATURE )		// Branch on FPU False
{
	R4300_CALL_MAKE_OP( op_code );

	if ( !(g_qwCCR[1][31]._u64 & FPCSR_C) )
	{
		u32	new_pc( gCPUState.CurrentPC + (s32)(s16)op_code.immediate*4 + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_BC1_BC1T( R4300_CALL_SIGNATURE )	// Branch on FPU True
{
	R4300_CALL_MAKE_OP( op_code );

	if ( g_qwCCR[1][31]._u64 & FPCSR_C )
	{
		u32	new_pc( gCPUState.CurrentPC + (s32)(s16)op_code.immediate*4 + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	} 
}

void R4300_CALL_TYPE R4300_BC1_BC1FL( R4300_CALL_SIGNATURE )	// Branch on FPU False Likely
{
	R4300_CALL_MAKE_OP( op_code );

	if ( !(g_qwCCR[1][31]._u64 & FPCSR_C) )
	{
		u32	new_pc( gCPUState.CurrentPC + (s32)(s16)op_code.immediate*4 + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}

void R4300_CALL_TYPE R4300_BC1_BC1TL( R4300_CALL_SIGNATURE )		// Branch on FPU True Likely
{
	R4300_CALL_MAKE_OP( op_code );

	if ( g_qwCCR[1][31]._u64 & FPCSR_C )
	{
		u32	new_pc( gCPUState.CurrentPC + (s32)(s16)op_code.immediate*4 + 4 );
		CPU_TakeBranch( new_pc, CPU_BRANCH_DIRECT );
	}
	else
	{
		// Don't execute subsequent instruction
		INCREMENT_PC();
	}
}


/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////// WORD FP Instrs /////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////


void R4300_CALL_TYPE R4300_Cop1_W_CVT_S( R4300_CALL_SIGNATURE )
{	
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	s32 nTemp = LoadFPR_Word( op_code.fs );

	StoreFPR_Single( op_code.fd, s32_to_f32( nTemp ) );
}

void R4300_CALL_TYPE R4300_Cop1_W_CVT_D( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	s32 nTemp = LoadFPR_Word( op_code.fs );

	// Convert using current rounding mode?

	if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
		StoreFPR_Double<true>( op_code.fd, s32_to_d64( nTemp ) );
	else
		StoreFPR_Double<false>( op_code.fd, s32_to_d64( nTemp ) );
}

/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
//////////////////////////////////// LONG FP Instrs /////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////


void R4300_CALL_TYPE R4300_Cop1_L_CVT_S( R4300_CALL_SIGNATURE )
{	
	R4300_CALL_MAKE_OP( op_code );

	s64 nTemp = LoadFPR_Long( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, s64_to_f32( nTemp ));
}

void R4300_CALL_TYPE R4300_Cop1_L_CVT_D( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	s64 nTemp = LoadFPR_Long( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
		StoreFPR_Double<true>( op_code.fd, s64_to_d64( nTemp ) );
	else
		StoreFPR_Double<false>( op_code.fd, s64_to_d64( nTemp ) );
}


/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
///////////////////////////////////// Single FP Instrs //////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////


void R4300_CALL_TYPE R4300_Cop1_S_Unk( R4300_CALL_SIGNATURE ) { WARN_NOEXIST("R4300_Cop1_S_Unk"); }


void R4300_CALL_TYPE R4300_Cop1_S_ADD( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs+ft
	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, fX + fY );
}

void R4300_CALL_TYPE R4300_Cop1_S_SUB( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs-ft
	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, fX - fY );
}

void R4300_CALL_TYPE R4300_Cop1_S_MUL( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs*ft
	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, fX * fY );
}

void R4300_CALL_TYPE R4300_Cop1_S_DIV( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs/ft
	f32 fDividend = LoadFPR_Single( op_code.fs );
	f32 fDivisor  = LoadFPR_Single( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	if ( fDivisor == 0 )
	{
		if ( g_qwCCR[1][ 31 ]._u32[ 0 ] & FPCSR_EZ )
		{
			// Exception
			DBGConsole_Msg( 0, "[MShould trigger FPU exception for /0 here" );
		}
		else
		{
			//DBGConsole_Msg( 0, "Float divide by zero, setting flag" );
			g_qwCCR[1][ 31 ]._u32[ 0 ] |= FPCSR_FZ;
		}
	}

	StoreFPR_Single( op_code.fd, fDividend / fDivisor );
}

void R4300_CALL_TYPE R4300_Cop1_S_SQRT( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = sqrt(fs)
	f32 fX = LoadFPR_Single( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, sqrtf(fX) );
}


void R4300_CALL_TYPE R4300_Cop1_S_NEG( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = -(fs)
	f32 fX = LoadFPR_Single( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, -fX );
}

void R4300_CALL_TYPE R4300_Cop1_S_MOV( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs
	f32 fValue = LoadFPR_Single( op_code.fs );

	// Just copy bits directly?
	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, fValue );
}

void R4300_CALL_TYPE R4300_Cop1_S_ABS( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	f32 fX = LoadFPR_Single( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, fabsf(fX) );
}


void R4300_CALL_TYPE R4300_Cop1_S_TRUNC_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_CHOP );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Word( op_code.fd, f32_to_s32( fX ) );
}

void R4300_CALL_TYPE R4300_Cop1_S_TRUNC_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_CHOP );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Long( op_code.fd, f32_to_s64( fX ) );
}


void R4300_CALL_TYPE R4300_Cop1_S_ROUND_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_NEAR );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Word( op_code.fd, f32_to_s32( fX ) );
}

void R4300_CALL_TYPE R4300_Cop1_S_ROUND_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_NEAR );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Long( op_code.fd, f32_to_s64( fX ) );
}


void R4300_CALL_TYPE R4300_Cop1_S_CEIL_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_UP );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Word( op_code.fd, f32_to_s32( fX ) );
}

void R4300_CALL_TYPE R4300_Cop1_S_CEIL_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_UP );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Long( op_code.fd, f32_to_s64( fX ) );
}

void R4300_CALL_TYPE R4300_Cop1_S_FLOOR_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_DOWN );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Word( op_code.fd, f32_to_s32( fX ) );
}

void R4300_CALL_TYPE R4300_Cop1_S_FLOOR_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_DOWN );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Long( op_code.fd, f32_to_s64( fX ) );
}


// Convert single to long - this is used by WarGods
void R4300_CALL_TYPE R4300_Cop1_S_CVT_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( gRoundingMode );

	f32 fX = LoadFPR_Single( op_code.fs );

	StoreFPR_Long( op_code.fd, f32_to_s64( fX ) );
}

// Convert single to word...
void R4300_CALL_TYPE R4300_Cop1_S_CVT_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( gRoundingMode );

	f32 fX = LoadFPR_Single( op_code.fs );
	s32	sX = f32_to_s32( fX );

	StoreFPR_Word( op_code.fd, sX );
}

// Convert single to f64...
void R4300_CALL_TYPE R4300_Cop1_S_CVT_D( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	f32 fX = LoadFPR_Single( op_code.fs );


	if (g_qwCPR[0][C0_SR]._u32[0] & SR_FR)
		StoreFPR_Double<true>( op_code.fd, f32_to_d64( fX ) );
	else
		StoreFPR_Double<false>( op_code.fd, f32_to_d64( fX ) );
}


void R4300_CALL_TYPE R4300_Cop1_S_EQ( R4300_CALL_SIGNATURE ) 				// Compare for Equality
{
	R4300_CALL_MAKE_OP( op_code );

	// fs == ft?
	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	if ( fX == fY )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;
}

void R4300_CALL_TYPE R4300_Cop1_S_LT( R4300_CALL_SIGNATURE ) 				// Compare for Equality
{
	R4300_CALL_MAKE_OP( op_code );

	// fs < ft?
	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	if ( fX < fY )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;
}



void R4300_CALL_TYPE R4300_Cop1_C_S_Generic( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fs < ft?
	bool less;
	bool equal;
	bool unordered;
	bool cond;
	bool cond0 = (op_code._u32   ) & 0x1;
	bool cond1 = (op_code._u32>>1) & 0x1;
	bool cond2 = (op_code._u32>>2) & 0x1;
	bool cond3 = (op_code._u32>>3) & 0x1;

	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	if (_isnan(fX) || _isnan(fY))
	{
		//DBGConsole_Msg(0, "is nan");
		less = false;
		equal = false;
		unordered = true;

		// exception
		if (cond3)
		{
			// Exception
			DBGConsole_Msg( 0, "[MShould throw fp nan exception?" );
		}
	}
	else
	{
		less  = (fX < fY);
		equal = (fX == fY);
		unordered = false;	
	}

	cond = ((cond0 && unordered) ||
			(cond1 && equal) ||
			(cond2 && less));

	if ( cond )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;

}

// Same as above, but unordered?
// cond3 = 1
// cond2 = 1
// cond1 = 0
// cond0 = 1
void R4300_CALL_TYPE R4300_Cop1_S_NGE( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fs < ft?
	bool less;
	bool unordered;
	bool cond;

	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	if (_isnan(fX) || _isnan(fY))
	{
		less = false;
		unordered = true;

		// exception
	}
	else
	{
		less = ( fX < fY );
		unordered = false;
	}

	cond = (unordered || less);

	if ( cond )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;

}

void R4300_CALL_TYPE R4300_Cop1_S_LE( R4300_CALL_SIGNATURE ) 				// Compare for Equality
{
	R4300_CALL_MAKE_OP( op_code );

	// fs <= ft?
	f32 fX = LoadFPR_Single( op_code.fs );
	f32 fY = LoadFPR_Single( op_code.ft );

	// SRInliner didn't like two rets (I think). 
	// VC6++ with SP4 generates 2 rets with the commented code
	if ( fX <= fY )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;

}


void R4300_CALL_TYPE R4300_Cop1_S_F( R4300_CALL_SIGNATURE )			{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_UN( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_UEQ( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_OLT( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_ULT( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_OLE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_ULE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_SF( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_NGLE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_SEQ( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_NGL( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }
void R4300_CALL_TYPE R4300_Cop1_S_NGT( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_S_Generic( R4300_CALL_ARGUMENTS ); }


/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////////////////////////////


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_Unk( R4300_CALL_SIGNATURE )		{ WARN_NOEXIST("R4300_Cop1_D_Unk"); }


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_ABS( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, fabs(fX) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_ADD( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs+ft
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, fX + fY );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_SUB( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs-ft
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, fX - fY );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_MUL( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs*ft
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, fX * fY );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_DIV( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs/ft
	d64 fDividend = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fDivisor = LoadFPR_Double< FullLength >( op_code.ft );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd,  fDividend / fDivisor );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_SQRT( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = sqrt(fs)
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, sqrt(fX) );
}


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_NEG( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = -(fs)
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, -fX );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_MOV( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fd = fs
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	
	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Double< FullLength >( op_code.fd, fX );

	// TODO - Just copy bits - don't interpret!
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_TRUNC_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_CHOP );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_Word( op_code.fd, d64_to_s32( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_TRUNC_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_CHOP );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_LongT< FullLength >( op_code.fd, d64_to_s64( fX ) );
}


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_ROUND_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_NEAR );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_Word( op_code.fd, d64_to_s32( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_ROUND_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_NEAR );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_LongT< FullLength >( op_code.fd, d64_to_s64( fX ) );
}


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_CEIL_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_UP );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_Word( op_code.fd, d64_to_s32( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_CEIL_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_UP );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_LongT< FullLength >( op_code.fd, d64_to_s64( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_FLOOR_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_DOWN );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_Word( op_code.fd, d64_to_s32( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_FLOOR_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( RM_DOWN );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_LongT< FullLength >( op_code.fd, d64_to_s64( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_CVT_S( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );
	
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	
	SET_ROUND_MODE( gRoundingMode );		//XXXX Is this needed?

	StoreFPR_Single( op_code.fd, d64_to_f32( fX ) );
}

// Convert f64 to word...
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_CVT_W( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );
	
	SET_ROUND_MODE( gRoundingMode );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_Word( op_code.fd, d64_to_s32( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_CVT_L( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	SET_ROUND_MODE( gRoundingMode );

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );

	StoreFPR_LongT< FullLength >( op_code.fd, d64_to_s64( fX ) );
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_C_D_Generic( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fs < ft?
	bool less;
	bool equal;
	bool unordered;
	bool cond;
	bool cond0 = (op_code._u32   ) & 0x1;
	bool cond1 = (op_code._u32>>1) & 0x1;
	bool cond2 = (op_code._u32>>2) & 0x1;
	bool cond3 = (op_code._u32>>3) & 0x1;

	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	if (_isnan(fX) || _isnan(fY))
	{
		//DBGConsole_Msg(0, "is nan");
		less = false;
		equal = false;
		unordered = true;

		// exception
		if (cond3)
		{
			// Exception
			DBGConsole_Msg( 0, "[MShould throw fp nan exception?" );
		}
	}
	else
	{
		less  = (fX < fY);
		equal = (fX == fY);
		unordered = false;	
	}

	cond = ((cond0 && unordered) ||
			(cond1 && equal) ||
			(cond2 && less));

	if ( cond )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;

}


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_EQ( R4300_CALL_SIGNATURE )				// Compare for Equality
{
	R4300_CALL_MAKE_OP( op_code );

	// fs == ft?
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	if( fX == fY )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;
}

template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_LE( R4300_CALL_SIGNATURE )				// Compare for Less Than or Equal
{
	R4300_CALL_MAKE_OP( op_code );

	// fs <= ft?
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	if( fX <= fY )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;

}


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_LT( R4300_CALL_SIGNATURE )
{
	R4300_CALL_MAKE_OP( op_code );

	// fs < ft?
	d64 fX = LoadFPR_Double< FullLength >( op_code.fs );
	d64 fY = LoadFPR_Double< FullLength >( op_code.ft );

	if( fX < fY )
		g_qwCCR[1][31]._u64 |= FPCSR_C;
	else
		g_qwCCR[1][31]._u64 &= ~FPCSR_C;

}


template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_F( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_UN( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_UEQ( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_OLT( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_ULT( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_OLE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_ULE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_SF( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_NGLE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_SEQ( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_NGL( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_NGE( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }
template < bool FullLength > void R4300_CALL_TYPE R4300_Cop1_D_NGT( R4300_CALL_SIGNATURE )		{ R4300_Cop1_C_D_Generic< FullLength >( R4300_CALL_ARGUMENTS ); }

