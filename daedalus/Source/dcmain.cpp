/*
 * DaedalusDC - point d'entree Dreamcast
 * Portage d'origine : Simpson474 (2008), d'apres Daedalus PSP R8 de StrmnNrmn.
 * GPL v2 - voir copying.txt
 */
#include "stdafx.h"
#include <kos.h>
#include <dc/biosfont.h>
#include <dirent.h>
#include <vector>
#include <string>
#include <algorithm>

#include "Core/Memory.h"
#include "Core/PIF.h"
#include "Core/CPU.h"
#include "Core/ROM.h"
#include "Core/RomSettings.h"
#include "Input/InputManager.h"
#include "Debug/DBGConsole.h"
#include "Interface/RomDB.h"
#include "DaedIO.h"

TCHAR		g_szDaedalusExeDir[MAX_PATH+1] = "/cd/";
TCHAR		g_szDaedalusName[256] = "Daedalus";
TCHAR		g_szDaedalusIniFile[MAX_PATH+1] = "/cd/daedalus.ini";
TCHAR		g_szDaedalusLogFile[MAX_PATH+1] = "daedalus.txt";

KOS_INIT_FLAGS( INIT_DEFAULT );

static bool IsRom( const char * name )
{
	const char * ext = strrchr( name, '.' );
	return ext && ( !strcasecmp( ext, ".z64" ) || !strcasecmp( ext, ".v64" ) || !strcasecmp( ext, ".n64" ) || !strcasecmp( ext, ".rom" ) );
}

static void ListRoms( std::vector< std::string > & roms )
{
	roms.clear();
	DIR * d = opendir( "/cd" );
	if( !d ) return;
	while( struct dirent * e = readdir( d ) )
		if( IsRom( e->d_name ) )
			roms.push_back( e->d_name );
	closedir( d );
	std::sort( roms.begin(), roms.end() );
}

static void Text( int x, int y, u16 colour, const char * s )
{
	bfont_draw_str_ex( vram_s + y * 640 + x, 640, colour, 0x0008, 16, true, s );
}

static u32 ReadButtons()
{
	u32 b = 0;
	MAPLE_FOREACH_BEGIN( MAPLE_FUNC_CONTROLLER, cont_state_t, st )
		b |= st->buttons;
	MAPLE_FOREACH_END()
	return b;
}

static std::string SelectRom()
{
	std::vector< std::string > roms;
	ListRoms( roms );

	int sel = 0;
	bool redraw = true;
	u32 last = ~0u;
	const int PAGE = 13;

	// Une seule ROM : lancement direct
	if( roms.size() == 1 )
		return roms[0];

	for( ;; )
	{
		if( redraw )
		{
			vid_clear( 0, 0, 64 );
			Text( 40, 24, 0xFFE0, "DaedalusDC - Nintendo 64" );
			if( roms.empty() )
			{
				Text( 40, 90, 0xF800, "Aucune ROM (.z64 .v64 .n64) sur le disque" );
				Text( 40, 420, 0xC618, "Y : relire le disque" );
			}
			else
			{
				int top = ( sel / PAGE ) * PAGE;
				for( int i = top; i < (int)roms.size() && i < top + PAGE; i++ )
				{
					std::string s = ( i == sel ? "> " : "  " ) + roms[i].substr( 0, 42 );
					Text( 40, 76 + ( i - top ) * 25, i == sel ? 0xFFFF : 0x9CF3, s.c_str() );
				}
				Text( 40, 420, 0xC618, "Haut/Bas : choisir   A : lancer" );
			}
			redraw = false;
		}

		thd_sleep( 16 );
		u32 b = ReadButtons();
		u32 pressed = b & ~last;
		last = b;

		if( pressed & CONT_Y ) { ListRoms( roms ); sel = 0; redraw = true; }
		if( roms.empty() ) continue;
		if( pressed & CONT_DPAD_DOWN ) { sel = ( sel + 1 ) % roms.size(); redraw = true; }
		if( pressed & CONT_DPAD_UP )   { sel = ( sel + roms.size() - 1 ) % roms.size(); redraw = true; }
		if( pressed & ( CONT_A | CONT_START ) ) return roms[sel];
	}
}

int main()
{
	// Pas de DM_*_IL force : KOS choisit VGA ou video selon le cable branche
	vid_set_mode( DM_640x480, PM_RGB565 );

	pvr_init_params_t params = { { PVR_BINSIZE_16, 0, PVR_BINSIZE_16, 0, 0 }, 512 * 1024, 0, 0, 0, 3 };

	dbgio_dev_select( "scif" );
	if( !CDebugConsole::Create() ) return 1;
	CDebugConsole::Get()->EnableConsole( false );

	if( !CRomSettingsDB::Create() ) return 1;
	CRomSettingsDB::Get()->OpenIniFile( g_szDaedalusIniFile );

	if( !Memory_Init() )
	{
		Text( 40, 200, 0xF800, "Memoire insuffisante" );
		return 1;
	}
	if( !CRomDB::Create() ) return 1;
	if( !CInputManager::Create() || !CInputManager::Get()->Initialise() ) return 1;
	if( !CController::Create() ) return 1;

	for( ;; )
	{
		std::string rom = SelectRom();
		vid_clear( 0, 0, 64 );
		Text( 40, 200, 0xFFFF, "Chargement..." );

		std::string path = std::string( "/cd/" ) + rom;
		if( ROM_LoadFile( path.c_str() ) )
		{
			pvr_init( &params );
			pvr_set_bg_color( 0.0f, 0.0f, 0.0f );
			// Plan de fond par defaut a 0.0001 : il cachait tout objet lointain (w > 10000)
			pvr_set_zclip( 0.0000001f );
			CPU_Run();
			pvr_shutdown();
			vid_set_mode( DM_640x480, PM_RGB565 );
		}
		else
		{
			Text( 40, 240, 0xF800, "Impossible de lire cette ROM" );
			thd_sleep( 2500 );
		}
	}
	return 0;
}
