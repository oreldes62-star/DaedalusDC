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

#include "../../../frontend/n64_pad.h"
extern void Front_MenuCombo();

const char * pad_act_names[ ACT_COUNT ] = { "Aucun", "A", "B", "Z", "L", "R", "Start",
	"C haut", "C bas", "C gauche", "C droite", "Croix haut", "Croix bas", "Croix gauche", "Croix droite", "Garder : C / croix" };
const char * pad_button_names[ PAD_BUTTONS ] = { "Bouton A", "Bouton B", "Bouton X", "Bouton Y", "Start",
	"GÃ¢chette L", "GÃ¢chette R", "Croix haut", "Croix bas", "Croix gauche", "Croix droite" };
const char * pad_layout_names[ PAD_LAYOUTS ] = { "Standard", "Z sur gÃ¢chette", "Croix N64", "Personnelle" };
int pad_layout = 0;
#define DC_CPAD	ACT_CUP, ACT_CDOWN, ACT_CLEFT, ACT_CRIGHT
#define DC_DPAD	ACT_DUP, ACT_DDOWN, ACT_DLEFT, ACT_DRIGHT
static const unsigned char sPresets[ 3 ][ PAD_BUTTONS ] = {
	{ ACT_A, ACT_B, ACT_Z, ACT_SWAP, ACT_START, ACT_L, ACT_R, DC_CPAD },
	{ ACT_A, ACT_B, ACT_L, ACT_SWAP, ACT_START, ACT_Z, ACT_R, DC_CPAD },
	{ ACT_A, ACT_B, ACT_Z, ACT_SWAP, ACT_START, ACT_L, ACT_R, DC_DPAD } };
unsigned char pad_custom[ PAD_BUTTONS ] = { ACT_A, ACT_B, ACT_Z, ACT_SWAP, ACT_START, ACT_L, ACT_R, DC_CPAD };
const unsigned char * pad_map() { return pad_layout == PAD_CUSTOM ? pad_custom : sPresets[ pad_layout ]; }
static const u16 sActBits[ ACT_COUNT ] = { 0, A_BUTTON, B_BUTTON, Z_TRIG, L_TRIG, R_TRIG, START_BUTTON,
	U_CBUTTONS, D_CBUTTONS, L_CBUTTONS, R_CBUTTONS, U_JPAD, D_JPAD, L_JPAD, R_JPAD, 0 };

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

	const unsigned char * map = pad_map();
	MAPLE_FOREACH_BEGIN( MAPLE_FUNC_CONTROLLER, cont_state_t, st )
		// L + R + Start sur la premiere manette : menu
		if( iCont == 0 && ( st->buttons & CONT_START ) && st->ltrig > 128 && st->rtrig > 128 )
		{
			Front_MenuCombo();
			break;
		}
		// Stick : -128..127 -> -80..80
		pPad[iCont].stick_x = (int)((float)st->joyx * 0.625f);
		pPad[iCont].stick_y = (int)((float)-st->joyy * 0.625f);

		const bool held[ PAD_BUTTONS ] = {
			( st->buttons & CONT_A ) != 0, ( st->buttons & CONT_B ) != 0, ( st->buttons & CONT_X ) != 0, ( st->buttons & CONT_Y ) != 0,
			( st->buttons & CONT_START ) != 0, st->ltrig > 60, st->rtrig > 60,
			( st->buttons & CONT_DPAD_UP ) != 0, ( st->buttons & CONT_DPAD_DOWN ) != 0, ( st->buttons & CONT_DPAD_LEFT ) != 0, ( st->buttons & CONT_DPAD_RIGHT ) != 0 };
		bool swap = false;
		for( int k = 0; k < PAD_BUTTONS; k++ )
			if( held[ k ] && map[ k ] == ACT_SWAP ) swap = true;
		for( int k = 0; k < PAD_BUTTONS; k++ )
		{
			if( !held[ k ] ) continue;
			int a = map[ k ];
			if( swap )
			{
				if( a >= ACT_CUP && a <= ACT_CRIGHT ) a += ACT_DUP - ACT_CUP;
				else if( a >= ACT_DUP && a <= ACT_DRIGHT ) a -= ACT_DUP - ACT_CUP;
			}
			pPad[iCont].button |= sActBits[ a ];
		}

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
			if( vi >= script[i].a && vi < script[i].b && script[i].btn == 0xFFFF ) { static u32 done = ~0u; if( done != i ) { done = i; Front_MenuCombo(); } }
			else if( vi >= script[i].a && vi < script[i].b ) { pPad[0].button = script[i].btn; pPad[0].stick_x = script[i].x; pPad[0].stick_y = script[i].y; }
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


