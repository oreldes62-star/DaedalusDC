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

#ifndef __DAEDALUS_FRAGMENT_H__
#define __DAEDALUS_FRAGMENT_H__

#include "Trace.h"
#include "RegisterSpan.h"

#include "Core/R4300Instruction.h"

#include "AssemblyUtils.h"

#include <vector>

//*************************************************************************************
//	Enable this to allow simulation of the buffer rather than direct execution
//*************************************************************************************
//#define FRAGMENT_SIMULATE_EXECUTION

//
//	This determines whether we retain the trace and the branch details
//
#if defined( FRAGMENT_SIMULATE_EXECUTION ) || defined( _DEBUG )
	#define FRAGMENT_RETAIN_ADDITIONAL_INFO
#endif

//*************************************************************************************
//
//*************************************************************************************
class CFragmentCache;
class CCodeGenerator;
class CCodeBufferManager;
class CIndirectExitMap;

struct SFragmentPatchDetails
{
	u32				Address;
	CJumpLocation	Jump;
};
typedef std::vector<SFragmentPatchDetails>	FragmentPatchList;

//*************************************************************************************
//
//*************************************************************************************
class CFragment
{
	typedef std::vector<STraceEntry>		TraceBuffer;
	typedef std::vector<SBranchDetails>		BranchBuffer;
public:
		CFragment( CCodeBufferManager * p_manager, u32 entry_address, u32 exit_address, const TraceBuffer & trace, const BranchBuffer & branch_details, bool need_indirect_exit_map );
		~CFragment();

		void		Execute();

#ifdef _DEBUG
		void		DumpFragmentInfo( FILE * fh ) const;
#endif

		u32			GetEntryAddress() const						{ return mEntryAddress; }
		CCodeLabel	GetEntryTarget() const						{ return mEntryPoint; }

		u32			GetMemoryUsage() const;
		u32			GetInputLength() const						{ return mInputLength; }
		u32			GetOutputLength() const						{ return mFragmentFunctionLength; }

		void		SetCache( const CFragmentCache * p_cache );

		const FragmentPatchList &	GetPatchList() const		{ return mPatchList; }
		void		DiscardPatchList()							{ mPatchList.clear(); }

#ifdef FRAGMENT_RETAIN_ADDITIONAL_INFO
		u32			GetHitCount() const							{ return mHitCount; }
#endif

private:
		void		Analyse( const std::vector< STraceEntry > & trace, RegisterSpanList & span_list );
		void		Assemble( CCodeBufferManager * p_manager, u32 exit_address, const std::vector< STraceEntry > & trace, const std::vector<SBranchDetails> & branch_details, const RegisterSpanList & span_list );

#ifdef FRAGMENT_SIMULATE_EXECUTION
		CFragment *	Simulate();
#endif

private:
		u32								mEntryAddress;

		std::vector< SFragmentPatchDetails >	mPatchList;

		CCodeLabel						mEntryPoint;
		u32								mInputLength;
		u32								mFragmentFunctionLength;

		CIndirectExitMap *				mpIndirectExitMap;

#ifdef FRAGMENT_RETAIN_ADDITIONAL_INFO
		u32								mHitCount;
		std::vector< STraceEntry >		mTraceBuffer;
		std::vector< SBranchDetails >	mBranchBuffer;

		u32								mRegistersRead;
		u32								mRegistersWritten;
		u32								mRegistersAsBases;
		RegisterSpanList				mRegisterSpanList;
#endif
#ifdef FRAGMENT_SIMULATE_EXECUTION
		u32								mExitAddress;
		const CFragmentCache *			mpCache;
#endif

};

#endif
