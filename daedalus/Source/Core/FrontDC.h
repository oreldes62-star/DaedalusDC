// Lien entre l'emulateur et l'interface Dreamcast (dossier frontend/)
#ifndef FRONTDC_H_
#define FRONTDC_H_

// --- Reglages, ecrits par l'interface
extern int  gFrontFilter;		// 0 : pixels nets, 1 : filtrage choisi par le jeu
extern int  gFrontSkip;			// 0 : auto, 1 : jamais, 2 : 1 image sur 2, 3 : 1 sur 3
extern bool gFrontSound;
extern bool gFrontDynarec;
extern int  gFrontAudioRate;	// frequence de sortie du jeu (Hz)
extern bool gFrontMempak;

// --- Demandes de l'interface
enum { FRONT_NONE, FRONT_WAIT_PICTURE, FRONT_READY };
extern int   gFrontRequest;		// menu demande : prochaine image rendue dans gFrontPicture
extern void *gFrontPicture;		// texture 1024x512 (640x480 utiles)
extern bool  gFrontPictureOk;
extern u32   gFrontLagUs;		// retard sur le temps reel

// --- Fournis par l'interface
void Front_Service();			// appele hors du code du jeu (tache CPU_FRONT)
void Front_VBlank();			// a chaque VI
void Front_Overlay();			// dans la liste translucide ouverte
bool Front_SkipFrame();			// true : ne pas dessiner cette image
bool Front_LoadSave( int kind, u8 * data, u32 size );	// octets dans l'ordre N64
void Front_SaveChanged( int kind );
void Front_AudioPush( const u32 * samples, u32 count );	// mots N64 : gauche<<16 | droite
enum { SAVE_EEPROM, SAVE_SRAM, SAVE_MEMPAK, SAVE_FLASH, SAVE_KINDS };
bool Flash_Active();
void Flash_Open( bool on );
u8 * Flash_Data();
void Flash_Command( u32 c );
void * Flash_StatusPtr( u32 offset );
void Flash_DmaRead( u32 dram, u32 cart, u32 len );
void Flash_DmaWrite( u32 dram, u32 cart, u32 len );

// --- Fournis par le coeur
u32  Core_SaveSize( int kind );				// 0 : inutilise par ce jeu
void Core_GetSave( int kind, u8 * out );	// octets dans l'ordre N64
u32  Core_VIPeriodUs();
u32  Core_CountsPerSecond();
void Core_FreeTextures();
void Core_CacheGrow();					// le cache de la ROM reprend la memoire libre
bool Core_EnsureFree( u32 bytes );	// rend de la memoire (cache de la ROM) si besoin
typedef bool (*FrontIO)( void * ctx, void * data, u32 size );
bool Core_StateSave( FrontIO write, void * ctx );
bool Core_StateLoad( FrontIO read, void * ctx );
extern bool gStateTouched;	// chargement rate apres avoir commence a remplacer la memoire du jeu

void AudioDC_Reset();
void AudioDC_ProcessAList();
void AudioDC_LenChanged();
u32  AudioDC_ReadLength();
u32  AudioDC_ReadStatus();
#endif
