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
#include "Fragment.h"

#include "FragmentCache.h"
#include "BranchType.h"
#include "StaticAnalysis.h"
#include "IndirectExitMap.h"

#include "Core/Registers.h"
#include "Core/CPU.h"			// Try to remove this cyclic dependency
#include "Core/R4300.h"
#include "Core/Interrupt.h"

#include "Debug/DBGConsole.h"

#include "DynaRec/CodeBufferManager.h"
#include "DynaRec/CodeGenerator.h"

#include "Utility/PrintOpCode.h"
#include "Utility/Synchroniser.h"
#include "Utility/Profiler.h"

#include "oshle/ultra_R4300.h"

//#define IMMEDIATE_COUNTER_UPDATE

extern "C" { void _EnterDynaRec( const void * p_function, const void * p_base_pointer, const void * p_read_table ); } 

typedef void (* FragmentFunction)();

//*************************************************************************************
//
//*************************************************************************************
namespace
{

	typedef std::vector<STraceEntry> TraceBuffer;

	const u32	INVALID_IDX( u32(~0) );

}

//*************************************************************************************
//
//*************************************************************************************
CFragment::CFragment( CCodeBufferManager * p_manager,
					  u32 entry_address,
					  u32 exit_address,
					  const TraceBuffer & trace,
					  const BranchBuffer & branch_details,
					  bool need_indirect_exit_map )
:	mEntryAddress( entry_address )
,	mEntryPoint( NULL )
,	mInputLength( trace.size() * sizeof( OpCode ) )
,	mFragmentFunctionLength( 0 )
,	mpIndirectExitMap( need_indirect_exit_map ? new CIndirectExitMap : NULL )
#ifdef FRAGMENT_RETAIN_ADDITIONAL_INFO
,	mHitCount( 0 )
,	mTraceBuffer( trace )
,	mBranchBuffer( branch_details )
,	mRegistersRead( 0 )
,	mRegistersWritten( 0 )
,	mRegistersAsBases( 0 )
#endif
#ifdef FRAGMENT_SIMULATE_EXECUTION
,	mExitAddress( exit_address )
,	mpCache( NULL )
#endif
{
	RegisterSpanList	span_list;

	Analyse( trace, span_list );
#ifdef FRAGMENT_RETAIN_ADDITIONAL_INFO
	mRegisterSpanList = span_list;
#endif

	Assemble( p_manager, exit_address, trace, branch_details, span_list );
}

//*************************************************************************************
//
//*************************************************************************************
CFragment::~CFragment()
{
	delete mpIndirectExitMap;
}

//*************************************************************************************
//
//*************************************************************************************
void	CFragment::SetCache( const CFragmentCache * p_cache )
{
#ifdef FRAGMENT_SIMULATE_EXECUTION
	mpCache = p_cache;
#endif

	if( mpIndirectExitMap != NULL )
	{
		mpIndirectExitMap->SetCache( p_cache );
	}
}

//*************************************************************************************
//
//*************************************************************************************
void CFragment::Execute()
{
	DAEDALUS_PROFILE( "CFragment::Execute" );

	SYNCH_POINT( DAED_SYNC_FRAGMENT_PC, gCPUState.CurrentPC + gCPUState.Delay, "Program Counter/Delay doesn't match on entry to fragment" );

#ifdef FRAGMENT_SIMULATE_EXECUTION
	CFragment * p_fragment( this );
	while( p_fragment != NULL )
	{
		p_fragment->mHitCount++;
		p_fragment = p_fragment->Simulate();
	}

#else

#ifdef FRAGMENT_RETAIN_ADDITIONAL_INFO
	mHitCount++;
#endif

#if	defined( DAEDALUS_W32 )
	reinterpret_cast< FragmentFunction >( mEntryPoint.GetTarget() )();
#elif defined( DAEDALUS_PSP )
	_EnterDynaRec( mEntryPoint.GetTarget(), &gCPUState, g_ReadAddressPointerLookupTable );
#else
	DAEDALUS_STATIC_ASSERT( false );
#endif

#endif

	SYNCH_POINT( DAED_SYNC_FRAGMENT_PC, gCPUState.CurrentPC + gCPUState.Delay, "Program Counter/Delay doesn't match on exit from fragment" );
	//if(gCPUState.Delay != NO_DELAY)
	//{
	//	SYNCH_POINT( DAED_SYNC_FRAGMENT_PC, gCPUState.TargetPC, "New Program Counter doesn't match on exit from fragment" );
	//}

	// We have to do this when we exit to make sure the cached read pointer is updated correctly
	CPU_SetPC( gCPUState.CurrentPC );
}

//*************************************************************************************
//
//*************************************************************************************
namespace
{
	void HandleException()
	{
		switch (gCPUState.Delay)
		{
			case DO_DELAY:
				gCPUState.CurrentPC += 4;
				gCPUState.Delay = EXEC_DELAY;
				break;
			case EXEC_DELAY:
				gCPUState.CurrentPC = gCPUState.TargetPC;
				gCPUState.Delay = NO_DELAY;
				break;
			case NO_DELAY:
				gCPUState.CurrentPC += 4;
				break;
			default:	// MSVC extension - the default will never be reached
				NODEFAULT;
		}	
	}

	void CheckCop1Usable()
	{
		if( (g_qwCPR[0][C0_SR]._u32[0] & SR_CU1) == 0 )
		{
			DAEDALUS_ERROR( "Benign: Cop1 unusable fired - check logic" );
			R4300_Exception_CopUnusuable();
		}

	}
}

#ifdef FRAGMENT_SIMULATE_EXECUTION
//*************************************************************************************
//
//*************************************************************************************
CFragment * CFragment::Simulate()
{
	DAEDALUS_ASSERT( !gCPUState.StuffToDo, "Entering when there is stuff to do?" );
	DAEDALUS_ASSERT( gCPUState.CurrentPC == mEntryAddress, "Why are we entering at the wrong address?" );
	DAEDALUS_ASSERT( gCPUState.Delay == NO_DELAY, "Why are we entering with a delay slot active?" );
	
	//
	//	Keep executing ops until we take a branch
	//
	u32			instruction_count( 0 );

	u32			branch_idx_taken( INVALID_IDX );		// Index into mBranchBuffer of the taken branch
	u32			branch_taken_address( 0 );
	bool		checked_cop1_usable( false );

	for( u32 i = 0; i < mTraceBuffer.size(); ++i )
	{
		const STraceEntry & ti( mTraceBuffer[ i ] );
		OpCode				op_code( ti.OpCode );
		u32					branch_idx( ti.BranchIdx );

		bool				branch_taken;

		if( ti.BranchDelaySlot )
		{
			gCPUState.Delay = EXEC_DELAY;
		}
		u32		expected_delay(  ti.BranchDelaySlot ? EXEC_DELAY : NO_DELAY );
		DAEDALUS_ASSERT( expected_delay == gCPUState.Delay, "Delay doesn't match expectations" );

		// Check the cop1 usable flag. Do this only once (theoretically it could be toggled mid-fragment but this is unlikely)
		if( op_code.op == OP_COPRO1 && !checked_cop1_usable )
		{
			checked_cop1_usable = true;
			CheckCop1Usable();
			if(gCPUState.StuffToDo)
			{
				HandleException();
				return NULL;
			}
		}

		CPU_ExecuteOpRaw( ti.Address, op_code, R4300_GetInstructionHandler( op_code ), &branch_taken );

#ifdef IMMEDIATE_COUNTER_UPDATE
		CPU_UpdateCounter( 1 );
#endif
		instruction_count++;

		if(gCPUState.StuffToDo)
		{
			HandleException();
			return NULL;
		}

		// Break out of the loop if this is a branch instruction and it was taken
		if( branch_idx != INVALID_IDX )
		{
			DAEDALUS_ASSERT( branch_idx < mBranchBuffer.size(), "Branch index is out of bounds" );
			const SBranchDetails &	details( mBranchBuffer[ branch_idx ] );

			// Check whether we want to invert the status of this branch
			bool	exit_trace;
			
			if( details.Eret )
			{
				exit_trace = true;
			}
			else if( !details.Direct )
			{
				exit_trace = (gCPUState.TargetPC != details.TargetAddress);
			}
			else
			{
				exit_trace = details.ConditionalBranchTaken ? !branch_taken : branch_taken;
			}

			if( exit_trace )
			{
				branch_taken_address = ti.Address;
				branch_idx_taken = branch_idx;
				break;
			}
		}
		else
		{
			DAEDALUS_ASSERT( !branch_taken, "Why are we branching with no branch details?" );
			if(ti.BranchDelaySlot)
			{
				gCPUState.Delay = NO_DELAY;
			}
		}
	}

	//
	//	Now we're leaving the fragment, handle the exit stubs
	//
	CFragment * p_target_fragment( NULL );
	u32			exit_address;
	u32			exit_delay;
	if( branch_idx_taken != INVALID_IDX )
	{
		//
		//	A branch was taken - this means we have to execute it's delay op
		//
		DAEDALUS_ASSERT( branch_idx_taken < mBranchBuffer.size(), "The branch index is invalid?" );

		SBranchDetails &	details( mBranchBuffer[ branch_idx_taken ] );
		bool				executed_delay_op( true );

		if( details.Likely )
		{
			if( details.ConditionalBranchTaken )
			{
				// The branch was taken in our trace, so we flipped the logic around
				// This means the likely branch WASN'T taken just now.
				// Bail out with an address of PC+8
				// TODO: Could cache this target fragment?
				exit_delay = NO_DELAY;
				exit_address = branch_taken_address + 8;

				p_target_fragment = mpCache->LookupFragment( exit_address );
			}
			else
			{
				// The branch wasn't taken in our trace, so the original logic is used
				// We never saw the branch delay slot, so bail out to interpreter
				exit_delay = EXEC_DELAY;
				gCPUState.TargetPC = details.TargetAddress;
				exit_address = branch_taken_address + 4;		// i.e. execute the branch

				// XXXX This is potentially unsafe - we exit with the flag set. The target 
				// fragment may not behave properly if an exception is thrown on the first instruction
				p_target_fragment = mpCache->LookupFragment( exit_address );
			}
			executed_delay_op = false;
			//return NULL;
		}
		else if( details.Direct )
		{
			exit_address = details.TargetAddress;
			exit_delay = NO_DELAY;
			p_target_fragment = mpCache->LookupFragment( details.TargetAddress );
		}
		else
		{
			if( details.Eret )
			{
				DAEDALUS_ASSERT( instruction_count == mTraceBuffer.size(), "Why wasn't ERET the last instruction?" );
				DAEDALUS_ASSERT( details.DelaySlotAddress == 0, "Why does this ERET have a return instruction?" );

				exit_address = gCPUState.CurrentPC + 4;
				p_target_fragment = mpIndirectExitMap->LookupIndirectExit( exit_address );
			}
			else 
			{
				exit_address = gCPUState.TargetPC;

				p_target_fragment = mpIndirectExitMap->LookupIndirectExit( gCPUState.TargetPC );
			}
			exit_delay = NO_DELAY;
		}

		//
		//	Not all branches have delay instructions
		//
		u32			delay_address( details.DelaySlotAddress );
		if( executed_delay_op && delay_address != 0 )
		{
			OpCode		delay_op_code( details.DelaySlotOpCode );

			bool		dummy_branch_taken;
			gCPUState.Delay = EXEC_DELAY;

			if( delay_op_code.op == OP_COPRO1 && !checked_cop1_usable )
			{
				checked_cop1_usable = true;
				CheckCop1Usable();
				if(gCPUState.StuffToDo)
				{
					HandleException();
					return NULL;
				}
			}

			CPU_ExecuteOpRaw( delay_address, delay_op_code, R4300Instruction[ delay_op_code.op ], &dummy_branch_taken );

	#ifdef IMMEDIATE_COUNTER_UPDATE
			CPU_UpdateCounter( 1 );
	#endif
			instruction_count++;

			if(gCPUState.StuffToDo)
			{
				HandleException();
				return NULL;
			}

			gCPUState.Delay = NO_DELAY;
		}
	}
	else
	{
		DAEDALUS_ASSERT( instruction_count == mTraceBuffer.size(), "Didn't handle the expected number of instructions" );

		p_target_fragment = mpCache->LookupFragment( mExitAddress );
		exit_address = mExitAddress;
		exit_delay = NO_DELAY;
	}

#ifndef IMMEDIATE_COUNTER_UPDATE
	CPU_UpdateCounter( instruction_count );
#endif

	//
	//	Finally set up all the registers required for transfering controll to the next branch
	//

	DAEDALUS_ASSERT( exit_address != u32( ~0 ), "Invalid exit address" );

	gCPUState.CurrentPC = exit_address;
	gCPUState.Delay = exit_delay;

	if( exit_address == mEntryAddress )
	{
		p_target_fragment = this;
	}

	if( gCPUState.StuffToDo != 0 )
	{
		// Quit to the interpreter if there are CPU jobs to do
		p_target_fragment = NULL;
	}

	return p_target_fragment;
}
#endif

//*************************************************************************************
//
//*************************************************************************************
u32	CFragment::GetMemoryUsage() const
{
	// Ignore the 'additional info' when computing this

	return sizeof( CFragment ) +
		   mPatchList.size() * sizeof( SFragmentPatchDetails );
}

//*************************************************************************************
//
//*************************************************************************************
void CFragment::Analyse( const std::vector< STraceEntry > & trace, RegisterSpanList & span_list )
{
	DAEDALUS_PROFILE( "CFragment::Analyse" );

	std::pair< s32, s32 >		reg_spans[ NUM_N64_REGS ];
	std::pair< s32, s32 >		invalid_span( std::pair< s32, s32 >( trace.size(), -1 ) );

	std::fill( reg_spans, reg_spans + NUM_N64_REGS, invalid_span );		// Set the interval to an invalid range

	for( u32 i = 0; i < trace.size(); ++i )
	{
		const STraceEntry & ti( trace[ i ] );
		OpCode				op_code( ti.OpCode );

		StaticAnalysis::RegisterUsage	usage;

		StaticAnalysis::Analyse( op_code, usage );

#ifdef FRAGMENT_RETAIN_ADDITIONAL_INFO
		mRegistersRead |= usage.RegReads;
		mRegistersWritten |= usage.RegWrites;
		mRegistersAsBases |= usage.RegBase;
#endif

		u32		all_uses( usage.RegReads | usage.RegWrites | usage.RegBase );

		// Update the live span
		for( s32 reg = 1; reg < NUM_N64_REGS; ++reg )
		{
			if( all_uses & (1<<reg) )
			{
				if( s32( i ) < reg_spans[ reg ].first )		reg_spans[ reg ].first = i;
				if( s32( i ) > reg_spans[ reg ].second )	reg_spans[ reg ].second = i;
			}
		}
	}

	span_list.clear();
	span_list.reserve( NUM_N64_REGS );

	// Iterate through registers, inserting all that are used into span list
	for( u32 i = 0; i < NUM_N64_REGS; ++i )
	{
		s32		start( reg_spans[ i ].first );
		s32		end( reg_spans[ i ].second );

		if( start < end )
		{
			SRegisterSpan	span( EN64Reg( i ), start, end );

			span_list.push_back( span );
		}
	}
}

//*************************************************************************************
//
//*************************************************************************************
namespace
{
	struct SBranchHandlerInfo
	{
		SBranchHandlerInfo()
			:	Index( u32( ~0 ) )
			,	Jump()
			,	RegisterSnapshot( u32( ~0 ) )
		{
		}

		u32						Index;
		CJumpLocation			Jump;
		RegisterSnapshotHandle	RegisterSnapshot;
	};
}

//*************************************************************************************
//
//*************************************************************************************
void DynaRec_SpeedHack()
{
	DBGConsole_Msg( 0, "Executing speedhack!" );
	g_qwCPR[0][C0_COUNT]._u32[0] += (CPU_GetFirstEvent()->mCount - 1);
	CPU_GetFirstEvent()->mCount = 1;
}

//*************************************************************************************
//
//*************************************************************************************
void CFragment::Assemble( CCodeBufferManager * p_manager,
						  u32 exit_address,
						  const std::vector< STraceEntry > & trace,
						  const std::vector< SBranchDetails > & branch_details,
						  const RegisterSpanList & span_list )
{
	DAEDALUS_PROFILE( "CFragment::Assemble" );

	const u32				NO_JUMP_ADDRESS( 0 );

	CCodeGenerator *		p_generator( p_manager->StartNewBlock() );

	mEntryPoint = p_generator->GetEntryPoint();

	p_generator->SetCachedBasePointer( &gCPUState );
	p_generator->SetRegisterSpanList( span_list );

	// Experimental
#if 0
	//Trace: (3 ops, 13 hits)
	//80317934:  SLT       at = (t7<a0)
	//BRANCH 0 -> 80317940
	//80317938:  BNEL      at != r0 --> 0x80317934
	//8031793c:  LW        t7 <- 0x0000(v0)

	if(trace.size() == 3)
	{
		if( trace[0].OpCode._u32 == 0x01E4082A &&
			trace[1].OpCode._u32 == 0x5420FFFE &&
			trace[2].OpCode._u32 == 0x8C4F0000)
		{
			DBGConsole_Msg( 0, "Found speedhack at: %08x", trace[0].Address );

			p_generator->ExecuteSpeedHack( CCodeLabel( reinterpret_cast< const void * >( DynaRec_SpeedHack ) ) );
		}
	}
#endif

	//
	//	Keep executing ops until we take a branch
	//
	std::vector< CJumpLocation >		exception_handler_jumps;
	std::vector< SBranchHandlerInfo >	branch_handler_info( branch_details.size() );
	bool								checked_cop1_usable( false );

	for( u32 i = 0; i < trace.size(); ++i )
	{
		const STraceEntry & ti( trace[ i ] );
		OpCode				op_code( ti.OpCode );
		u32					branch_idx( ti.BranchIdx );
		u32					address( ti.Address );

		p_generator->UpdateRegisterCaching( i );

		// Check the cop1 usable flag. Do this only once (theoretically it could be toggled mid-fragment but this is unlikely)
		if( op_code.op == OP_COPRO1 && !checked_cop1_usable )
		{
			checked_cop1_usable = true;

			// TODO
			//CJumpLocation	handler( p_generator->GenerateCheckCop1Usable( CheckCop1Usable(), ti.BranchDelaySlot ) );
			//exception_handler_jumps.push_back( handler );
		}

		const SBranchDetails * p_branch( NULL );
		if( branch_idx != INVALID_IDX )
		{
			DAEDALUS_ASSERT( branch_idx < branch_details.size(), "Branch index is out of bounds" );
			p_branch = &branch_details[ branch_idx ];
		}

		CJumpLocation	branch_jump( NULL );

		CJumpLocation	exception_handler_jump( p_generator->GenerateOpCode( address, ti.BranchDelaySlot, op_code, p_branch, &branch_jump ) );

		if( exception_handler_jump.IsSet() )
		{
			exception_handler_jumps.push_back( exception_handler_jump );
		}

		// Check whether we want to invert the status of this branch
		if( p_branch != NULL )
		{
			branch_handler_info[ branch_idx ].Index = i;
			branch_handler_info[ branch_idx ].Jump = branch_jump;
			branch_handler_info[ branch_idx ].RegisterSnapshot = p_generator->GetRegisterSnapshot();
		}
	}

	CCodeLabel				no_next_fragment( NULL );
	SFragmentPatchDetails	patch_details;

	patch_details.Address = exit_address;
	patch_details.Jump = p_generator->GenerateExitCode( exit_address, NO_JUMP_ADDRESS, trace.size(), no_next_fragment );

	mPatchList.push_back( patch_details );

	//
	//	Generate handlers for each exit branch
	//
	for( u32 i = 0; i < branch_details.size(); ++i )
	{
		const SBranchDetails &	details( branch_details[ i ] );
		u32						instruction_idx( branch_handler_info[ i ].Index );

		// If we didn't generate a branch instruction, then it didn't need handling
		if(!branch_handler_info[ i ].Jump.IsSet())
		{
			continue;
		}

		DAEDALUS_ASSERT( instruction_idx < trace.size(), "The instruction index is invalid" );

		u32					branch_instruction_address( trace[ instruction_idx ].Address );
		u32					num_instructions_executed( instruction_idx + 1 );

		p_generator->GenerateBranchHandler( branch_handler_info[ i ].Jump, branch_handler_info[ i ].RegisterSnapshot );

		//
		//	Not all branches have delay instructions
		//
		u32			delay_address( details.DelaySlotAddress );
		if( !details.Likely && delay_address != 0 )
		{
			OpCode		delay_op_code( details.DelaySlotOpCode );

			if( delay_op_code.op == OP_COPRO1 && !checked_cop1_usable )
			{
				checked_cop1_usable = true;

				//CJumpLocation	handler( p_generator->GenerateCheckCop1Usable( CheckCop1Usable(), true ) );
				//exception_handler_jumps.push_back( handler );
			}


			CJumpLocation	exception_handler_jump( p_generator->GenerateOpCode( delay_address, true, delay_op_code, NULL, NULL ) );

			if( exception_handler_jump.IsSet() )
			{
				exception_handler_jumps.push_back( exception_handler_jump );
			}

			num_instructions_executed++;
		}


		if( details.Likely )
		{
			u32				exit_address;
			CJumpLocation	jump_location;
			if( details.ConditionalBranchTaken )
			{
				exit_address = branch_instruction_address + 8;
				jump_location = p_generator->GenerateExitCode( exit_address, NO_JUMP_ADDRESS, num_instructions_executed, no_next_fragment );
			}
			else
			{
				exit_address = branch_instruction_address + 4;
				jump_location = p_generator->GenerateExitCode( exit_address, details.TargetAddress, num_instructions_executed, no_next_fragment );
			}
			SFragmentPatchDetails patch_details;
			
			patch_details.Address = exit_address;
			patch_details.Jump = jump_location;

			mPatchList.push_back( patch_details );
		}
		else if( details.Direct )
		{
			SFragmentPatchDetails patch_details;
			
			patch_details.Address = details.TargetAddress;
			patch_details.Jump = p_generator->GenerateExitCode( details.TargetAddress, NO_JUMP_ADDRESS, num_instructions_executed, no_next_fragment );

			mPatchList.push_back( patch_details );
		}
		else
		{
			DAEDALUS_ASSERT( mpIndirectExitMap != NULL, "There is no indirect exit map!" );

			if( details.Eret )
			{
				DAEDALUS_ASSERT( details.DelaySlotAddress == 0, "Why does this ERET have a return instruction?" );
				p_generator->GenerateEretExitCode( num_instructions_executed, mpIndirectExitMap );
			}
			else 
			{
				p_generator->GenerateIndirectExitCode( num_instructions_executed, mpIndirectExitMap );
			}
		}
	}

	if( !exception_handler_jumps.empty() )
	{
		p_generator->GenerateExceptionHander( HandleException, exception_handler_jumps );
	}

	mFragmentFunctionLength = p_manager->FinaliseCurrentBlock( p_generator );

	//static bool first = true;
	//FILE * fh( fopen( "pc_caching_traceinfo.txt", first ? "w" : "a" ) );
	//if(fh != NULL)
	//{
	//	DumpFragmentInfo( fh );
	//	fclose(fh );
	//	first = false;
	//}

	delete p_generator;
}


//*************************************************************************************
//
//*************************************************************************************
#ifdef _DEBUG

#if defined( DAEDALUS_W32 )

#ifdef _DEBUG
	#pragma comment( lib, "libdisasm_d.lib" )
#else
	#pragma comment( lib, "libdisasm_r.lib" )
#endif

extern "C"
{

#include <libdis.h>

}

void DisassembleBuffer( const u8 * buf, int buf_size, FILE * fh )
{
	int pos = 0;             /* current position in buffer */
	int size;                /* size of instruction */
	x86_insn_t insn;         /* representation of the code instruction */
	const int STRBUF_LEN = 1024;
	char strbuf[STRBUF_LEN+1];

	const u32	base_address( reinterpret_cast< u32 >( buf ) );

	x86_init(opt_none, NULL);

	fprintf( fh, "\n\nIntel Disassembly:\n\n" );
	while ( pos < buf_size )
	{
		size = x86_disasm( const_cast< u8 * >( buf ), buf_size, base_address, pos, &insn );
		if (size)
		{ 
			x86_format_insn( &insn, strbuf, STRBUF_LEN, intel_syntax );

			fprintf( fh, "0x%08lX", insn.addr );
			for ( u32 i = 0; i < 10; i++ ) {
				if ( i < insn.size ) {
					fprintf( fh, " %02X", insn.bytes[i] );
				} else {
					fprintf( fh, "   " );
				}
			}
			fprintf( fh, "  %s\n", strbuf );
			pos += size;
		}
		else
		{
			// invalid/unrecognized instruction
			fprintf( fh, "%08x: ?\n", base_address + pos );
			pos++;
		}

		x86_oplist_free( &insn );
	}
	fprintf( fh, "\n\n" );

	x86_cleanup();
}

#elif defined ( DAEDALUS_PSP )

void DisassembleBuffer( const u8 * buf, int buf_size, FILE * fh )
{
	const int	STRBUF_LEN = 1024;
	char		strbuf[STRBUF_LEN+1];

	const OpCode *	p_op( reinterpret_cast< const OpCode * >( buf ) );
	const OpCode *	p_op_end( reinterpret_cast< const OpCode * >( buf + buf_size ) );

	fprintf( fh, "\n\nPSP Disassembly:\n\n" );
	while( p_op < p_op_end )
	{
		u32		address( reinterpret_cast< u32 >( p_op ) );
		OpCode	op_code( *p_op );

		SprintOpCodeInfo( strbuf, address, op_code );
		fprintf( fh, "%08x: %08x %s\n", address, op_code._u32, strbuf );	
		p_op++;
	}
	fprintf( fh, "\n\n" );
}

#endif

#endif // defined( _DEBUG )

#ifdef _DEBUG
//*************************************************************************************
//
//*************************************************************************************
void CFragment::DumpFragmentInfo( FILE * fh ) const
{
	fprintf( fh, "\n\nTrace: (%d ops, %d hits)\n", mTraceBuffer.size(), mHitCount );

	u32		last_address( mTraceBuffer.size() > 0 ? mTraceBuffer[ 0 ].Address-4 : 0 );
	for(TraceBuffer::const_iterator it = mTraceBuffer.begin(); it != mTraceBuffer.end(); ++it)
	{
		u32		address( it->Address );
		OpCode	op_code( it->OpCode );
		u32		branch_index( it->BranchIdx );

		if( branch_index != INVALID_IDX )
		{
			DAEDALUS_ASSERT( branch_index < mBranchBuffer.size(), "The branch index is out of range" );

			const SBranchDetails &	details( mBranchBuffer[ branch_index ] );

			fprintf( fh, " BRANCH %d -> %08x\n", branch_index, details.TargetAddress );
		}

		char		buf[100];
		SprintOpCodeInfo( buf, address, op_code );

		bool		is_jump( address != last_address + 4 );

		fprintf( fh, "%08x: %c%s\n", address, is_jump ? '*' : ' ', buf );

		last_address = address;
	}

	fprintf( fh, "\n\nRegister Usage:\n\n" );

	fprintf( fh, "Reads  : " );
	for(u32 i = 1; i < NUM_N64_REGS; ++i)
	{
		if(mRegistersRead&(1<<i)) { fprintf( fh, "%s ", RegNames[i] ); }
	}
	fprintf( fh, "\nWrites : " );
	for(u32 i = 1; i < NUM_N64_REGS; ++i)
	{
		if(mRegistersWritten&(1<<i)) { fprintf( fh, "%s ", RegNames[i] ); }
	}
	fprintf( fh, "\nAsBases: " );
	for(u32 i = 1; i < NUM_N64_REGS; ++i)
	{
		if(mRegistersAsBases&(1<<i)) { fprintf( fh, "%s ", RegNames[i] ); }
	}
	fprintf( fh, "\n" );

	fprintf( fh, "\nSpans: \n" );
	for(RegisterSpanList::const_iterator span_it = mRegisterSpanList.begin(); span_it < mRegisterSpanList.end(); ++span_it )
	{
		const SRegisterSpan &	span( *span_it );

		fprintf( fh, "%s: %3d -> %3d   [", RegNames[ span.Register ], span.SpanStart, span.SpanEnd );

		// Display the span as a line
		u32 count( 0 );
		while( count < span.SpanStart )
		{
			fprintf( fh, " " );
			count++;
		}
		while( count <= span.SpanEnd )		// <= (span end is inclusive)
		{
			fprintf( fh, "-" );
			count++;
		}
		while( count < mTraceBuffer.size() )
		{
			fprintf( fh, " " );
			count++;
		}

		fprintf( fh, "]\n" );
	}
	fprintf( fh, "\n" );


	if( mEntryPoint.IsSet() )
	{
		DisassembleBuffer( mEntryPoint.GetTargetU8P(), mFragmentFunctionLength, fh );
	}
}
#endif // _DEBUG

