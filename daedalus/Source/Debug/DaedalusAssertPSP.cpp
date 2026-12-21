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
#include "DaedalusAssert.h"
#include "PSPGraphics/PSPColour.h"
#include <pspdebug.h>
#include <pspctrl.h>
#include <pspgu.h>
#include <pspsysmem.h>

#ifndef DAEDALUS_RELEASE_BUILD
#define PSP_LINE_SIZE 512
#define PSP_PIXEL_FORMAT 3
#include <pspdisplay.h>

//
//	Return -1 to ignore once, 0 to ignore permenantly, 1 to break
//
int DaedalusAssert( const char * msg, const char * expression, const char * file, unsigned int line )
{

	//
	//	Enter the debug menu as soon as select is newly pressed
	//
    SceCtrlData pad;

	static u32 oldButtons = 0;

	sceCtrlPeekBufferPositive(&pad, 1);
	oldButtons = pad.Buttons;

	bool	button_pressed( false );
	int		result( 0 );

	void * p_base_address( sceGeEdramGetAddr() );
	void * p_vram_base = reinterpret_cast<void *>(0x40000000 | reinterpret_cast<u32>(p_base_address) );
	sceDisplaySetFrameBuf( p_vram_base, PSP_LINE_SIZE, PSP_PIXEL_FORMAT, PSP_DISPLAY_SETBUF_IMMEDIATE );
	pspDebugScreenSetOffset( 0 );

	pspDebugScreenSetXY(0, 0);

	pspDebugScreenSetBackColor( MAKE_COLOUR_U32( 0,0,255 ) );
	pspDebugScreenSetTextColor( MAKE_COLOUR_U32( 255,255,255 ) );

	pspDebugScreenPrintf( "************************************************************\n" );
	pspDebugScreenPrintf( "Assert Failed: %s\n", expression );
	//pspDebugScreenPrintf( "MemFree: Total - %d, Max - %d\n", sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize() );
	pspDebugScreenPrintf( "Location: %s(%d)\n", file, line );
	pspDebugScreenPrintf( "\n" );
	pspDebugScreenPrintf( "%s\n", msg );
	pspDebugScreenPrintf( "\n" );
	pspDebugScreenPrintf( "Press X to ignore once, [] to ignore forever, O to break\n" );
	pspDebugScreenPrintf( "************************************************************\n" );


	printf( "************************************************************\n" );
	printf( "Assert Failed: %s\n", expression );
	//printf( "MemFree: Total - %d, Max - %d\n", sceKernelTotalFreeMemSize(), sceKernelMaxFreeMemSize() );
	printf( "Location: %s(%d)\n", file, line );
	printf( "\n" );
	printf( "%s\n", msg );
	printf( "\n" );
	printf( "Press X to ignore once, [] to ignore forever, O to break\n" );
	printf( "************************************************************\n" );


	pspDebugScreenSetBackColor( MAKE_COLOUR_U32( 0,0,0 ) );
	pspDebugScreenSetTextColor( MAKE_COLOUR_U32( 255,255,255 ) );

	// Remain paused until the Select button is pressed again
	while(!button_pressed)
	{
		sceCtrlPeekBufferPositive(&pad, 1);
		if(oldButtons != pad.Buttons)
		{
			if(pad.Buttons & PSP_CTRL_CROSS)
			{
				button_pressed = true;
				result = -1;
			}
			if(pad.Buttons & PSP_CTRL_SQUARE)
			{
				button_pressed = true;
				result = 0;
			}
			if(pad.Buttons & PSP_CTRL_CIRCLE)
			{
				button_pressed = true;
				result = +1;
			}
		}

		oldButtons = pad.Buttons;
		//sceDisplayWaitVblankStart();
		//sceGuSwapBuffers();
	}

	return result;
}

#endif		// DAEDALUS_RELEASE_BUILD
