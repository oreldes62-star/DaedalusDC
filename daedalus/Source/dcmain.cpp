/*
 * DaedalusDC - lancement du coeur ; le menu et main() sont dans frontend/
 * Portage d'origine : Simpson474 (2008), d'apres Daedalus PSP R8 de StrmnNrmn.
 * GPL v2 - voir copying.txt
 */
#include "stdafx.h"
#include <kos/dbgio.h>
#include <arch/timer.h>
#include <zlib.h>
#include <string.h>

#include "Core/FrontDC.h"
#include "Core/Memory.h"
#include "Core/PIF.h"
#include "Core/CPU.h"
#include "Core/ROM.h"
#include "Core/RomSettings.h"
#include "Input/InputManager.h"
#include "Debug/DBGConsole.h"
#include "Interface/RomDB.h"

TCHAR		g_szDaedalusExeDir[MAX_PATH+1] = "/cd/";
TCHAR		g_szDaedalusName[256] = "Daedalus";
TCHAR		g_szDaedalusIniFile[MAX_PATH+1] = "/cd/daedalus.ini";
TCHAR		g_szDaedalusLogFile[MAX_PATH+1] = "daedalus.txt";

int    gFrontFilter = 1, gFrontSkip = 0;
bool   gFrontSound = true, gFrontDynarec = true, gFrontMempak = false, gFrontPictureOk = false;
int    gFrontRequest = FRONT_NONE;
void * gFrontPicture = NULL;

extern void Dynarec_ReserveMemory();
bool Emu_Init()
{
	dbgio_dev_select( "scif" );
	if( !CDebugConsole::Create() ) return false;
	CDebugConsole::Get()->EnableConsole( false );
	if( !CRomSettingsDB::Create() ) return false;
	CRomSettingsDB::Get()->OpenIniFile( g_szDaedalusIniFile );
	if( !Memory_Init() ) return false;
	Dynarec_ReserveMemory();
	return CRomDB::Create() && CInputManager::Create()
		&& CInputManager::Get()->Initialise() && CController::Create();
}

bool Emu_Load( const char * path ) { return ROM_LoadFile( path ); }
#if defined(DC_STAT) && !defined(DC_PROF)
extern void Dynarec_WatchStart();
void Emu_Run()                     { static bool w = false; if( !w ) { w = true; Dynarec_WatchStart(); } CPU_Run(); }
#elif defined(DC_PROF)
extern void Dynarec_ProfStart();
void Emu_Run()                     { Dynarec_ProfStart(); CPU_Run(); }
#else
void Emu_Run()                     { CPU_Run(); }
#endif
void Emu_Stop()                    { CPU_AddJob( CPU_STOP_RUNNING ); }
void Emu_Service()                 { CPU_AddJob( CPU_FRONT ); }
void Emu_Reset()                   { ROM_ReBoot(); }

// Cle des sauvegardes et reglages : les deux sommes de controle de la cartouche
// Nom interne de la ROM (20 caracteres, dans un sens ou l'autre selon l'ordre des octets)
bool Emu_RomNameHas( const char * what )
{
	char a[21], b[21];
	const char * n = (const char *)g_ROM.rh.Name;
	for( int i = 0; i < 20; i++ ) { a[i] = n[i]; b[i] = n[i ^ 3]; }
	a[20] = b[20] = 0;
	return strstr( a, what ) || strstr( b, what );
}

unsigned Emu_RomKey()
{
	unsigned k[ 3 ] = { g_ROM.rh.CRC1, g_ROM.rh.CRC2, g_ROM.rh.CountryID };
	return crc32( 0, (const Bytef *)k, 12 );
}
u64 Core_TimeUs() { return timer_us_gettime64(); }
