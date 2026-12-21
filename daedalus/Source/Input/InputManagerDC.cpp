#include "stdafx.h"
#include "InputManager.h"

#include <kos.h>
#include "Core/CPU.h"

#include "Utility/Synchroniser.h"
#include "Utility/IniFile.h"

#include "Debug/DBGConsole.h"

#include "DaedStream.h"

#include <stack>
#include <string>
#include <vector>

//*****************************************************************************
//
//*****************************************************************************

class IInputManager : public CInputManager
{
	public:
		IInputManager();
		virtual ~IInputManager();

		virtual bool						Initialise();
		virtual void						Finalise()					{}

		virtual bool						GetState( OSContPad pPad[4] );

		virtual u32							GetNumConfigurations() const;
		virtual const char *				GetConfigurationName( u32 configuration_idx ) const;
		virtual const char *				GetConfigurationDescription( u32 configuration_idx ) const;
		virtual void						SetConfiguration( u32 configuration_idx );
};

//*****************************************************************************
//
//*****************************************************************************
IInputManager::IInputManager()
{
}

//*****************************************************************************
//
//*****************************************************************************
IInputManager::~IInputManager()
{
}

//*****************************************************************************
//
//*****************************************************************************
bool	IInputManager::Initialise()
{
	/*KOS
    CControllerConfig * p_default_config( BuildDefaultConfig() );

	mControllerConfigs.push_back( p_default_config );

	// Parse all the ini files here
	LoadControllerConfigs( "ControllerConfigs/" );

	mpControllerConfig = mControllerConfigs.front();*/

	return true;
}

//*****************************************************************************
//
//*****************************************************************************
bool IInputManager::GetState( OSContPad pPad[4] )
{
    // Speichert den aktuellen Kontroller
    int iCont = 0;

    // Eingaben für jeden Kontroller zurücksetzen
    for( int cont = 0; cont < 4; cont++ )
	{
		pPad[cont].button = 0;
		pPad[cont].stick_x = 0;
		pPad[cont].stick_y = 0;
	}

    // Für jeden angeschlossenen Kontroller ausführen
	MAPLE_FOREACH_BEGIN( MAPLE_FUNC_CONTROLLER, cont_state_t, st )
        // Abbrechen, falls am ersten Kontroller Start, Trigger links und Trigger rechts gedrückt sind
		if( iCont == 0 && st->buttons & CONT_START && st->ltrig > 250 && st->rtrig > 250 )
            CPU_AddJob( CPU_STOP_RUNNING );

        // Achsen an den Emu weiterreichen (Wertebereich -128 bis 128 in Wertebereich -80 bis 80 umwandeln
        pPad[iCont].stick_x = (int)((float)st->joyx * 0.625f);
        pPad[iCont].stick_y = (int)((float)-st->joyy * 0.625f);

        // Buttons an den Emu weiterreichen
        if( st->buttons & CONT_START )
            pPad[iCont].button |= START_BUTTON;
        if( st->buttons & CONT_A )
            pPad[iCont].button |= A_BUTTON;
        if( st->buttons & CONT_B )
            pPad[iCont].button |= B_BUTTON;

        // Trigger an den Emu weiterreichen
        if( st->buttons & CONT_X )
            pPad[iCont].button |= Z_TRIG;
        if( st->rtrig > 16 )
            pPad[iCont].button |= R_TRIG;
        if( st->ltrig > 16 )
            pPad[iCont].button |= L_TRIG;

        // Steuerkreuz an den Emu weiterreichen
        // Croix = boutons C (camera) ; avec Y maintenu = croix N64
        const bool jpad = ( st->buttons & CONT_Y ) != 0;
        if( st->buttons & CONT_DPAD_UP )	pPad[iCont].button |= jpad ? U_JPAD : U_CBUTTONS;
        if( st->buttons & CONT_DPAD_DOWN )	pPad[iCont].button |= jpad ? D_JPAD : D_CBUTTONS;
        if( st->buttons & CONT_DPAD_LEFT )	pPad[iCont].button |= jpad ? L_JPAD : L_CBUTTONS;
        if( st->buttons & CONT_DPAD_RIGHT )	pPad[iCont].button |= jpad ? R_JPAD : R_CBUTTONS;


		// Mit nächstem Kontroller fortfahren
		if( ++iCont >= 4 ) break;
	MAPLE_FOREACH_END()

#ifdef DC_AUTO
	{
		// Pilote automatique pour les tests : { VI de debut, VI de fin, boutons, x, y }
		static const struct { u32 a, b; u16 btn; s8 x, y; } script[] = {
#include "/tmp/auto.inc"
		};
		u32 vi = CPU_GetVerticalInterruptCount();
		for( u32 i = 0; i < sizeof( script ) / sizeof( script[0] ); i++ )
			if( vi >= script[i].a && vi < script[i].b ) { pPad[0].button = script[i].btn; pPad[0].stick_x = script[i].x; pPad[0].stick_y = script[i].y; }
	}
#endif
	return true;
}

//*****************************************************************************
//
//*****************************************************************************
template<> bool	CSingleton< CInputManager >::Create()
{
	DAEDALUS_ASSERT_Q(mpInstance == NULL);
	
	mpInstance = new IInputManager();
	
	return true;
}

//*****************************************************************************
//
//*****************************************************************************
u32	 IInputManager::GetNumConfigurations() const
{
	return 1;
}

//*****************************************************************************
//
//*****************************************************************************
const char *	IInputManager::GetConfigurationName( u32 configuration_idx ) const
{
	return "?";
}

//*****************************************************************************
//
//*****************************************************************************
const char *	IInputManager::GetConfigurationDescription( u32 configuration_idx ) const
{
	return "?";
}

//*****************************************************************************
//
//*****************************************************************************
void			IInputManager::SetConfiguration( u32 configuration_idx )
{
}


