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

#include "Debug.h"
#include "Dump.h"
#include "DBGConsole.h"

#include "DaedIO.h"

#ifdef DAEDALUS_LOG

//*****************************************************************************
//
//*****************************************************************************
BOOL	g_bLog = FALSE;

static u32		gDebugWatch		= DEBUG_MEMORY_PIF;
static FILE *	g_hOutputLog	= NULL;

//*****************************************************************************
//
//*****************************************************************************
HRESULT Debug_InitLogging()
{
	TCHAR szLogFileName[MAX_PATH+1];

	Dump_GetDumpDirectory(szLogFileName, TEXT(""));

	IO::Path::Append(szLogFileName, TEXT("daedalus.txt"));

	if ( CDebugConsole::IsAvailable() )
	{
		CDebugConsole::Get()->Msg( 0, "Creating Dump file '%s'", szLogFileName );
	}
	g_hOutputLog = fopen( szLogFileName, "w" );
	if (g_hOutputLog == NULL)
	{ 
		return E_FAIL;
	}

	return S_OK;
}

//*****************************************************************************
//
//*****************************************************************************
void Debug_FinishLogging()
{
	if( g_hOutputLog )
	{
		fclose( g_hOutputLog );
		g_hOutputLog = NULL;
	}
}

//*****************************************************************************
//
//*****************************************************************************
void Debug_Print( u32 level, const char * msg )
{
	if (g_bLog && (level & gDebugWatch))
	{
		fprintf( g_hOutputLog, "%s\n", msg );
	}
}
#endif // DAEDALUS_LOG
