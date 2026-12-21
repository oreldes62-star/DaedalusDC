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
#include "IndirectExitMap.h"

#include "FragmentCache.h"
#include "Fragment.h"

#include "Debug/DBGConsole.h"

//*************************************************************************************
//
//*************************************************************************************
CIndirectExitMap::CIndirectExitMap()
:	mpCache( NULL )
{
}

//*************************************************************************************
//
//*************************************************************************************
CIndirectExitMap::~CIndirectExitMap()
{
}

//*************************************************************************************
//
//*************************************************************************************
CFragment *	CIndirectExitMap::LookupIndirectExit( u32 exit_address )
{
	DAEDALUS_ASSERT( mpCache != NULL, "Why do we have no cache?" );

	FragmentMap::const_iterator	it( mFragmentMap.find( exit_address ) );
	if( it != mFragmentMap.end() )
	{
		//DBGConsole_Msg( 0, "Fragment %08x - exiting to indirect exit %08x (%d total)", mEntryAddress, exit_address, mFragmentMap.size() );
		return it->second;
	}

	// 
	//	There is no entry - add a new one
	//
	CFragment *		p_fragment( mpCache->LookupFragment( exit_address ) );
	if( p_fragment != NULL )
	{
		mFragmentMap[ exit_address ] = p_fragment;
	}
	else
	{

	}

	return p_fragment;
}

//*************************************************************************************
//
//*************************************************************************************
extern "C"
{

const void *	IndirectExitMap_Lookup( CIndirectExitMap * p_map, u32 exit_address )
{
	CFragment *	p_fragment( p_map->LookupIndirectExit( exit_address ) );
	if( p_fragment != NULL )
	{
		return p_fragment->GetEntryTarget().GetTarget();
	}

	return NULL;
}

}
