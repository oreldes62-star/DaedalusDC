/*
Copyright (C) 2005 StrmnNrmn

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

#include "Precompiled.h"
#include "DaedThread.h"

#include <Windows.h>

namespace daedalus
{

static const int	gThreadPriorities[ TP_NUM_PRIORITIES ] = 
{
	THREAD_PRIORITY_BELOW_NORMAL,		// TP_LOW
	THREAD_PRIORITY_NORMAL,				// TP_NORMAL
	THREAD_PRIORITY_ABOVE_NORMAL,		// TP_HIGH
	THREAD_PRIORITY_TIME_CRITICAL,		// TP_TIME_CRITICAL
};

const s32	INVALID_THREAD_HANDLE( NULL );

//*****************************************************************************
//	The real thread is passed in as an argument. We call it and return the result
//*****************************************************************************
static DWORD WINAPI StartThreadFunc(LPVOID p_arg)
{
	DaedThread	p_function( reinterpret_cast< DaedThread >( p_arg ) );

    return p_function();
}

//*****************************************************************************
//
//*****************************************************************************
s32		CreateThread( DaedThread p_function, bool start_on_creation )
{
	DWORD	id;
	HANDLE	h( ::CreateThread(NULL, 0, StartThreadFunc, p_function, CREATE_SUSPENDED, &id) );

	if(h != NULL)
	{
		if(start_on_creation)
		{
			ResumeThread(h);
			return reinterpret_cast< s32 >( h );
		}
	}

	return 0;
}

//*****************************************************************************
//
//*****************************************************************************
void	SetThreadPriority( s32 handle, EThreadPriority pri )
{
	HANDLE	h( reinterpret_cast< HANDLE >( handle ) );
	if(h != NULL)
	{
		::SetThreadPriority( h, gThreadPriorities[ pri ] );
	}
}

//*****************************************************************************
//
//*****************************************************************************
void	ReleaseThreadHandle( s32 handle )
{
	HANDLE	h( reinterpret_cast< HANDLE >( handle ) );
	if(h != NULL)
	{
		CloseHandle(h);
	}
}

//*****************************************************************************
//	Wait the specified time for the thread to finish.
//	Returns false if the thread didn't terminate
//*****************************************************************************
bool	WaitForThreadTermination( s32 handle, s32 timeout )
{
	u32		delay( timeout > 0 ? timeout : INFINITE );
	bool	signalled( true );

	HANDLE	h( reinterpret_cast< HANDLE >( handle ) );
	if(h != NULL)
	{
		// Wait forever for it to finish. 
		switch(WaitForSingleObject(h, delay))
		{
		case WAIT_ABANDONED:
			signalled = true;
			break;
		case WAIT_OBJECT_0:
			signalled = true;
			break;
		case WAIT_TIMEOUT:
			signalled = false;
			break;
		default:
			DAEDALUS_ASSERTMSG( "Unhandled result from WaitForSingleObject" );
			break;
		}
	}

	return signalled;
}


}