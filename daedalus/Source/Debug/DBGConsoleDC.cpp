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
#include "DBGConsole.h"
#include <kos.h>
#include <stdarg.h>

class IDebugConsole : public CDebugConsole
{
	public:
		IDebugConsole();
		virtual ~IDebugConsole();

		void			EnableConsole( bool bEnable );
		bool			IsVisible() const;

		void			UpdateDisplay();

		void __cdecl	Msg(u32 type, const TCHAR * szFormat, ...);

		void			MsgOverwriteStart();
		void __cdecl	MsgOverwrite(u32 type, const TCHAR * szFormat, ...);
		void			MsgOverwriteEnd();
		void __cdecl	Stats( StatType stat, const TCHAR * szFormat, ...)			{}
    private:
   			bool				mDebugScreenEnabled;
			u32					mCurrentY;
};

//*****************************************************************************
//
//*****************************************************************************
template<> bool	CSingleton< CDebugConsole >::Create()
{
	DAEDALUS_ASSERT_Q(mpInstance == NULL);
	
	mpInstance = new IDebugConsole();
	
	return true;
}

//*****************************************************************************
//
//*****************************************************************************
IDebugConsole::IDebugConsole() 
:	mDebugScreenEnabled( true )
,	mCurrentY( 0 )
{
    /*KOS
	pspDebugScreenSetXY(0, 0);*/
}

//*****************************************************************************
//
//*****************************************************************************
IDebugConsole::~IDebugConsole()
{
}

//*****************************************************************************
//
//*****************************************************************************
void	IDebugConsole::EnableConsole( bool bEnable )
{
/*	if( !mDebugScreenEnabled && bEnable )
	{
		pspDebugScreenSetXY(0, 0);
	}
	mDebugScreenEnabled = bEnable;*/
}

//*****************************************************************************
//
//*****************************************************************************
bool	IDebugConsole::IsVisible() const
{
	return mDebugScreenEnabled;
}

//*****************************************************************************
//
//*****************************************************************************
void	IDebugConsole::UpdateDisplay()
{
}

//*****************************************************************************
//
//*****************************************************************************
void __cdecl	IDebugConsole::Msg(u32 type, const TCHAR * szFormat, ...)
{
	va_list			va;

	// Format the output
	va_start( va, szFormat );
	// Don't use wvsprintf as it doesn't handle floats!
	char mFormattingBuffer[1024];
	vsprintf( mFormattingBuffer, szFormat, va );
	va_end( va );

    dbgio_write_str( mFormattingBuffer ); dbgio_write_str( "\n" );
}

//*****************************************************************************
//
//*****************************************************************************
void	IDebugConsole::MsgOverwriteStart()
{
    /*KOS
	mCurrentY = pspDebugScreenGetY();
	printf( TERMINAL_SAVE_CURSOR );
	*/
}

//*****************************************************************************
//
//*****************************************************************************
void __cdecl	IDebugConsole::MsgOverwrite(u32 type, const TCHAR * szFormat, ...)
{
    /*KOS
	va_list			va;

	// Format the output
	va_start( va, szFormat );
	// Don't use wvsprintf as it doesn't handle floats!
	vsprintf( mFormattingBuffer, szFormat, va );
	va_end( va );

	pspDebugScreenSetXY(0, mCurrentY);
	printf( "%s%s", TERMINAL_ERASE_LINE, TERMINAL_RESTORE_CURSOR );

	ParseAndDisplayString( mFormattingBuffer, TC_w );
	//DisplayString( "\n" );
	if( mDebugScreenEnabled )
	{
		pspDebugScreenPrintf( "\n" );
	}
	*/
}

//*****************************************************************************
//
//*****************************************************************************
void	IDebugConsole::MsgOverwriteEnd()
{
	printf( "\n" );		// Final newline for the terminal
}

