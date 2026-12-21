/*
 * PSP Software Development Kit - http://www.pspdev.org
 * -----------------------------------------------------------------------
 * Licensed under the BSD license, see LICENSE in PSPSDK root for details.
 *
 * Copyright (c) 2005 Jesper Svennevid
 */

#include "stdafx.h"
#include <kos.h>
#include "core/memory.h"
#include "core/pif.h"
#include "core/cpu.h"
#include "input/inputmanager.h"
#include "debug/DBGConsole.h"
#include "Interface\RomDB.h"
#include "DaedIO.h"
#include "conio/conio.h"

TCHAR		g_szDaedalusExeDir[MAX_PATH+1] = "/cd/";
TCHAR		g_szDaedalusName[] = "Daedalus";
TCHAR		g_szDaedalusIniFile[MAX_PATH+1] = "/cd/daedalus.ini";
TCHAR		g_szDaedalusLogFile[MAX_PATH+1] = "daedalus.txt";


// KOS initialisieren
KOS_INIT_FLAGS(INIT_DEFAULT | INIT_MALLOCSTATS);
int main()
{
    // Debugausgabe initialisieren (serielles Kabel)
	dbgio_init();

     // Video-Mode festlegen
	vid_set_mode( DM_640x480_NTSC_IL, PM_RGB565 );
	
	// GPU initialisieren
	pvr_init_defaults();
	pvr_set_bg_color( 0.0f, 0.0f, 1.0f );
	
	// Debug-Konsole erstellen (wenn Sie auch nichts macht)
	if (!CDebugConsole::Create())
		return 1;

    // Debug-Konsole aktivieren
	CDebugConsole::Get()->EnableConsole(false);
	DBGConsole_Msg( 0, "Konsole aktiv" );
		
	// CRomSettingsDB erstellen
	if (!CRomSettingsDB::Create())
		return 1;

	// CRomSettingsDB aus INI-Datei erstellen
	if (!CRomSettingsDB::Get()->OpenIniFile( g_szDaedalusIniFile ))
	{

	}
	
    // Speicher initialisieren
   	if (!Memory_Init())
		return 1;

    // ROM-DB erstellen
    if (!CRomDB::Create())
        return 1;

    // ROM-DB laden
    char romdb_filename[ MAX_PATH + 1 ];
	IO::Path::Combine( romdb_filename, g_szDaedalusExeDir, "rom.db" );
	if(!CRomDB::Get()->OpenDB(romdb_filename))
	{
		// Wird ziemlich sicher nicht existieren -- ist aber kein Problem
	}
	
	// Input-Manager erstellen
	if (!CInputManager::Create())
		return 1;
	if(!CInputManager::Get()->Initialise())
		return 1;
	if (!CController::Create())
		return 1;
    
	// CD-Inhalt auflisten
	uint32 hnd = fs_open("/cd", O_RDONLY | O_DIR);
	if (!hnd) {
		conio_printf("Error accesing disk\n");
		return -1;
	}

	conio_init(CONIO_TTY_PVR, CONIO_INPUT_LINE);
	
	// So lange ausführen, bis eine ROM-Datei ausgewählt wurde
	bool bSelected = false;
	char rom_filename[256];
	while(!bSelected)
	{
		dirent_t *ent = fs_readdir(hnd);
		if(ent == NULL)
		{
			// Verzeichnis schließen und anschließend noch einmal neu auflisten
			fs_close(hnd);
			hnd = fs_open("/cd", O_RDONLY | O_DIR);
			if (!hnd) {
				conio_printf("Error accesing disk\n");
				return -1;
			}

			ent = fs_readdir(hnd);
			if(ent == NULL)
			{
				conio_printf("Empty disk\n");
				return -1;
			}
		}

		// Bildschirm löschen
		conio_clear();
		conio_gotoxy(0, 0);

		// Aktuelle Datei ausgeben
		conio_printf("Press Start to boot the ROM.\nPress A to list next ROM.\n");
		conio_printf(ent->name);

		// So lange ausführen, bis eine der beiden erlaubten Tasten gedrückt wird
		bool bPressed = false;
		bool bLastPressedA = false;
		while(!bPressed)
		{
			// Für jeden angeschlossenen Kontroller ausführen
			MAPLE_FOREACH_BEGIN( MAPLE_FUNC_CONTROLLER, cont_state_t, st )
				// A-Taste gedrückt, nächste ROM-Datei anzeigen
				if(st->buttons & CONT_A)
					bLastPressedA = true;
				if( bLastPressedA && !(st->buttons & CONT_A) )
					bPressed = true;

				// Auswahl getätigt
				if( st->buttons & CONT_START )
				{
					// ROM-Pfad kopieren
					sprintf(rom_filename, "/cd/%s", ent->name);
					bPressed = true;
					bSelected = true;
				}

			MAPLE_FOREACH_END()
		}
	}

	// Menü aufräumen
	fs_close(hnd);
	conio_shutdown();

    RomID		rom_id;
	u32			rom_size;
	ECicType	boot_type;
	
    if(ROM_GetRomID( rom_filename, &rom_id, &rom_size, &boot_type ))
	{
		RomSettings		settings;

		if ( !CRomSettingsDB::Get()->GetSettings( rom_id, &settings ) )
		{
			ROM_ResetSettings( &settings );
		}

        ROM_LoadFile( rom_filename, rom_id, settings );
	}
	printf("ROM loaded\n");

    // Emulation starten
	CPU_Run();

    return 0;
}
