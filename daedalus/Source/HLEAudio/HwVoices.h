#ifndef HLEAUDIO_HWVOICES_H
#define HLEAUDIO_HWVOICES_H
// Notes jouees par la puce sonore de la Dreamcast (voir aica/voices.h)
#include "Base/Types.h"
extern bool gHwVoices;				// actif pour la liste en cours
void HwVoices_BeginList( bool wanted );
void HwVoices_EndList();
void HwVoices_EndUpdate( u32 samples );
// r : commande de reechantillonnage et les suivantes. Rend le nombre de commandes prises en charge par la puce (0 : aucune)
u32 HwVoices_Note( const u32 * r, u32 left );
void HwVoices_Stop();
#endif
