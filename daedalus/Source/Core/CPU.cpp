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


// Stuff to handle Processor
#include "stdafx.h"
#include "DiagDC.h"

#include "CPU.h"
#include "FrontDC.h"
#ifdef DAEDALUS_DC
void Dynarec_InvalidateRange( u32 address, u32 length );
void Dynarec_InvalidateAll();
#endif
#ifdef DAEDALUS_DC
#include <kos/dbgio.h>
#include <arch/timer.h>
#endif
#include "Registers.h"					// For REG_?? defines
#include "RSP_HLE.h"
#include "RSP.h"
#include "Memory.h"
#include "Interrupt.h"
#include "ROMBuffer.h"

#include "Utility/PrintOpCode.h"
#include "Utility/Profiler.h"

#include "Resources/resource.h"

#include "Utility/ResourceString.h"
#include "Utility/Synchroniser.h"

#include "DaedHash.h"
#include "DaedThread.h"
#include "DaedTiming.h"

#include "Debug/MyDebug.h"
#include "Debug/DBGConsole.h"

#include "DynaRec/FragmentCache.h"
#include "DynaRec/Fragment.h"
#include "DynaRec/TraceRecorder.h"

#include "OSHLE/ultra_R4300.h"
#include "OSHLE/patch.h"				// GetCorrectOp

#include "Interface/MainWindow.h"		// For MWM_STARTEMU etc

#include "R4300.h"
#include "R4300_Regs.h"

#include "Plugins/GraphicsPlugin.h"
#include "Plugins/AudioPlugin.h"
#include "Plugins/DaedalusGraphics.h"

#ifdef DAEDALUS_XB
#include "GraphicsXb/GraphicsContext.h"
#endif
#ifdef DAEDALUS_PSP
#include "PSPGraphics/GraphicsContext.h"
#endif

#ifdef DAEDALUS_W32
#define DAED_AUDIO_THREAD_ENABLED
#endif

static const bool REALLY_ENABLE_DYNAREC = true;
static const bool SPEED_SYNC_REALLY_ENABLED = false;

//std::map< u32, u32 >	gAbortedTraceReasons;


//
//	New dynarec engine
//
u64									gTotalInstructionsExecuted = 0;
u64									gTotalInstructionsEmulated = 0;

#ifdef DAEDALUS_ENABLE_DYNAREC

#ifndef DAEDALUS_RELEASE_BUILD
#define COUNT_DYNAREC_INSTRUCTION_RATIO
#endif
static std::map< u32, u32 >			gHotTraceCountMap;
static CFragmentCache				gFragmentCache;
static const u32					gMaxFragmentCacheSize = 3000;
static const u32					gMaxHotTraceMapSize = 1500;
static bool							gResetFragmentCache = false;

static CTraceRecorder				gTraceRecorder;

static void							CPU_HandleDynaRecOnBranch( bool backwards, bool trace_already_enabled );
static void							CPU_UpdateTrace( u32 address, OpCode op_code, bool branch_delay_slot, bool branch_taken );
static void							CPU_CreateAndAddFragment();

#ifdef _DEBUG
void								CPU_DumpFragmentCache();
#endif
void								CPU_ResetFragmentCache();

#endif // DAEDALUS_ENABLE_DYNAREC

//*****************************************************************************
//
//*****************************************************************************
#if defined(_DEBUG) && defined(DAEDALUS_W32)

static u32		gTraceOutputFromCount = 0;

static u32		gTraceOutputContextLines = 0x150;

void TraceOutput( OpCode op_code )
{
	u32 count( *(u32 *)&g_qwCPR[0][C0_COUNT] );
	if( gTraceOutputFromCount != 0 &&
		count > gTraceOutputFromCount - gTraceOutputContextLines &&
		count < gTraceOutputFromCount + gTraceOutputContextLines )
	{
		char buf[ 200 ];
		SprintOpCodeInfo( buf, gCPUState.CurrentPC, op_code );
		char buf2[ 200 ];
		sprintf( buf2, "Normal: %08x: %s\n", gCPUState.CurrentPC, buf );
		OutputDebugString( buf2 );
	}
}

#define		TRACE_EXECUTION_PROCESS( op_code )		TraceOutput( op_code )

#else

#define		TRACE_EXECUTION_PROCESS( op_code )

#endif

//*****************************************************************************
//
//*****************************************************************************

#ifdef DAEDALUS_BREAKPOINTS_ENABLED
std::vector< DBG_BreakPoint > g_BreakPoints;
#endif

static bool	gCPURunning			= false;
CAudioPlugin * g_pAiPlugin		= NULL;

CPUEvent *			gpFirstCPUEvent( NULL );
static CPUEvent *	gpCPUEventPool( NULL );

static u64			gLastVITime( 0 );
static float		gFrequencyInverse( 0.0f );

// XXXX TODO: This value can have a very large impact on the framerate.
static const u32	MAX_VI_TIME_SAMPLES( 2 );

static float		g_fVITimeSamples[ MAX_VI_TIME_SAMPLES ];
static u32			gCurrentVITimeSample( 0 );
static f32			gCurrentRate( 0.0f );
static u32			gVerticalInterrupts( 0 );
f32					gStatVIs( 0.0f );
extern u32			gStatGfxUs, gStatWaitUs;
#ifdef DC_STAT
extern u32			gHang[];
#endif
f32					gStatFPS( 0.0f );
static f32			gTvRefreshFrequency( 1.0f / 60.0f );
static u32			VI_INTR_CYCLES( 625000 );

static s32			gCPUThreadHandle( daedalus::INVALID_THREAD_HANDLE );
static volatile bool gCPUThreadActive( false );
#ifdef DAED_AUDIO_THREAD_ENABLED
static s32			gAudioThreadHandle( daedalus::INVALID_THREAD_HANDLE );
#endif

ALIGNED_GLOBAL(SCPUState, gCPUState, CACHE_ALIGN);

SCPUState::SCPUState()
:	CurrentPC( 0 )
,	TargetPC( 0 )
,	Delay( NO_DELAY )
,	StuffToDo( 0 )
{
	MultLo._u64 = 0;
	MultHi._u64 = 0;
}

//*****************************************************************************
//
//*****************************************************************************
#ifdef DAEDALUS_DC
#include <kos/thread.h>
extern u64 Core_TimeUs();
static u64 gNextVIUs = 0;
u32  gFrontLagUs = 0;
u32  Core_VIPeriodUs()      { return u32( gTvRefreshFrequency * 1000000.0f ); }
u32  Core_CountsPerSecond() { return u32( f32( VI_INTR_CYCLES ) / gTvRefreshFrequency ); }
u32  CPU_GetEvents( u32 * out, u32 max )
{
	u32 n = 0;
	extern void DMA_PI_Finish(); DMA_PI_Finish();	// pas de transfert en cours dans un etat
	for( CPUEvent * e = gpFirstCPUEvent; e && n < max; e = e->pNext, n++ ) { out[ n * 2 ] = e->mCount; out[ n * 2 + 1 ] = e->mEventType; }
	return n;
}
void CPU_SetEvents( const u32 * in, u32 n )
{
	while( gpFirstCPUEvent ) { CPUEvent * v = gpFirstCPUEvent; gpFirstCPUEvent = v->pNext; delete v; }
	CPUEvent ** tail = &gpFirstCPUEvent, * prev = NULL;
	for( u32 i = 0; i < n; i++ )
	{
		CPUEvent * e = new CPUEvent;
		e->mCount = in[ i * 2 ]; e->mEventType = ECPUEventType( in[ i * 2 + 1 ] ); e->pNext = NULL;
		e->pPrev = prev; prev = e;		// sans lui, le premier ajout perdait des evenements : jeu fige apres un chargement
		*tail = e; tail = &e->pNext;
	}
	R4300SpecialInstruction[ 8 ] = R4300_Special_JR;
}
#endif
static u32 __stdcall CPUThreadFunc();
#ifdef DAED_AUDIO_THREAD_ENABLED
static u32 __stdcall AudioThreadFunc();
#endif

template< bool DynaRec, bool TraceEnabled, bool RunRSP > static void CPU_Go();

static void CPU_ClearEventList();
static void	CPU_RemoveHeadEvent();

#ifdef DAEDALUS_ENABLE_DYNAREC
static void (* g_pCPUCore)() = CPU_Go< true, false, false >;
#else
static void (* g_pCPUCore)() = CPU_Go< false, false, false >;
#endif

// TODO - On CPU_Fini, delete linked lists of events!

//*****************************************************************************
//
//*****************************************************************************
void CPU_Reset( u32 new_pc )
{
	u32 i;
	u32 dwReg;
	u32 dwCPU;
	DBGConsole_Msg(0, "Resetting with PC of 0x%08x", new_pc);

	u64 frequency;

	if(NTiming::GetPreciseFrequency(&frequency))
	{
		gFrequencyInverse = 1.0f / f32( frequency );
	}
	else
	{
		gFrequencyInverse = 1.0f;
	}

	// Initialise the array - assume perfect timekeeping
	for (i = 0; i < MAX_VI_TIME_SAMPLES; i++)
	{
		g_fVITimeSamples[i] = gTvRefreshFrequency;
	}

	// Point to the first sample
	gCurrentRate = 0.0f;
	gCurrentVITimeSample = 0;

#ifdef DAEDALUS_DC
	Dynarec_InvalidateAll();
#endif
	CPU_SetPC( new_pc );
	g_qwMultHI._u64 = 0;
	g_qwMultLO._u64 = 0;

	for (dwReg = 0; dwReg < 32; dwReg++)
	{
		gGPR[dwReg]._u64 = 0;
		for (dwCPU = 0; dwCPU < 3; dwCPU++)
			g_qwCPR[dwCPU][dwReg]._u64 = 0;
	}

	// Init TLBs:
	for (i = 0; i < 32; i++)
	{	
		g_TLBs[i].pfno = 0;	// Clear Valid bit;
		g_TLBs[i].pfne = 0;	// Clear Valid bit;

		g_TLBs[i].pagemask = 0;

		g_TLBs[i].g		   = 1;

		g_TLBs[i].mask     =  g_TLBs[i].pagemask | 0x00001FFF;
		g_TLBs[i].mask2    =  g_TLBs[i].mask>>1;
		g_TLBs[i].vpnmask  = ~g_TLBs[i].mask;
		g_TLBs[i].vpn2mask =  g_TLBs[i].vpnmask>>1;

		g_TLBs[i].pfnehi = ((g_TLBs[i].pfne<<TLBLO_PFNSHIFT) & g_TLBs[i].vpn2mask);
		g_TLBs[i].pfnohi = ((g_TLBs[i].pfno<<TLBLO_PFNSHIFT) & g_TLBs[i].vpn2mask);
		
		g_TLBs[i].addrcheck = 0;
		g_TLBs[i].lastaccessed = 0;
	}

	// From R4300 manual			
    g_qwCPR[0][C0_RAND]._u64		= 32-1;			// TLBENTRIES-1
    //g_qwCPR[0][C0_SR]._u64		= 0x70400004;	//*SR_FR |*/ SR_ERL | SR_CU2|SR_CU1|SR_CU0;
	R4300_SetSR(0x70400004);
    g_qwCPR[0][C0_PRID]._u64	= 0x00000b10;	// Was 0xb00 - test rom reports 0xb10!!
	g_qwCPR[0][C0_CONFIG]._u64	= 0x0006E463;	// 0x00066463;	
	g_qwCPR[0][C0_WIRED]._u64   = 0x0;	

	g_qwCCR[1][0]._u64 = 0x00000511;
	
	Memory_MI_SetRegister(MI_VERSION_REG, 0x02020102);
	Memory_SP_SetRegister(SP_STATUS_REG, SP_STATUS_HALT);			// SP is halted

	((u32 *)g_pMemoryBuffers[MEM_RI_REG])[3] = 1;					// RI_CONFIG_REG Skips most of init


	// Look for Game boot address jump (so we know when to patch)
	// This op re-patches itself to R4300_Special_JR when 
	// the jump is detected
	R4300SpecialInstruction[SpecOp_JR] = R4300_Special_JR_CheckBootAddress;

	gCPUState.Delay = NO_DELAY;
	gCPUState.StuffToDo = 0;
	gVerticalInterrupts = 0;

#ifdef DAEDALUS_ENABLE_DYNAREC
	Dynarec_ClearedCPUStuffToDo();
#endif

	// Clear event list:
	CPU_ClearEventList();
#ifdef DAEDALUS_DC
	{ extern void DMA_PI_Reset(); DMA_PI_Reset(); }
#endif
	CPU_AddEvent(VI_INTR_CYCLES, CPU_EVENT_VBL);

#ifdef DAEDALUS_BREAKPOINTS_ENABLED
	g_BreakPoints.clear();
#endif

#ifdef DAEDALUS_ENABLE_DYNAREC
	gHotTraceCountMap.clear();
	gTraceRecorder.AbortTrace();
#endif

	//
	// We could call CPU_SelectCore here, but we know the RSP is halted, and we don't want to set any flags
	//
#ifdef DAEDALUS_ENABLE_DYNAREC
	if (g_bUseDynarec && REALLY_ENABLE_DYNAREC)
	{
		g_pCPUCore = CPU_Go< true, false, false >;
	}
	else
#endif
	{
		g_pCPUCore = CPU_Go< false, false, false >;
	}
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_Finalise()
{
	CPU_ClearEventList();

#ifdef DAEDALUS_ENABLE_DYNAREC
#ifdef _DEBUG
	CPU_DumpFragmentCache();
#endif
#endif
}

//*****************************************************************************
// For running the CPU in the main thread. This may need revising when
// audio is introduced
//*****************************************************************************
bool CPU_Run()
{
	DAEDALUS_ASSERT( gCPUThreadHandle == daedalus::INVALID_THREAD_HANDLE, "Calling CPU_Run when a thread is already running" );

	if (RomBuffer::IsRomLoaded())
	{
		gCPURunning = true;

#ifdef DAED_AUDIO_THREAD_ENABLED
		gAudioThreadHandle = daedalus::CreateThread( AudioThreadFunc, true );
#endif

		CPUThreadFunc();

		// Should wrap all of this up into a single cleanup function
		CPU_ClearEventList();
#ifdef DAEDALUS_ENABLE_DYNAREC
		gFragmentCache.Clear();
		gHotTraceCountMap.clear();
		gResetFragmentCache = false;
#endif

		return true;
	}

	return false;
}

//*****************************************************************************
// Thread stuff
//*****************************************************************************
bool CPU_StartThread( char * p_failure_reason, u32 length )
{
	if (!RomBuffer::IsRomLoaded())
	{
		strncpy( p_failure_reason, CResourceString(IDS_NOROMLOADED), length );
		p_failure_reason[ length - 1 ] = '\0';
		return false;
	}

	// If the thread is already running, just return
	if (gCPUThreadHandle != daedalus::INVALID_THREAD_HANDLE)
		return true;

	// Attempt to create the thread
	gCPURunning = true;

#ifdef DAED_AUDIO_THREAD_ENABLED
	gAudioThreadHandle = daedalus::CreateThread( AudioThreadFunc, true );
#endif

	gCPUThreadHandle = daedalus::CreateThread( CPUThreadFunc, true );
	if (gCPUThreadHandle != daedalus::INVALID_THREAD_HANDLE)
	{
		return true;
	}
	else
	{
		strncpy( p_failure_reason, CResourceString(IDS_UNABLETOSTARTCPUTHREAD), length );
		p_failure_reason[ length - 1 ] = '\0';
		return false;
	}
}

//*****************************************************************************
//
//*****************************************************************************
static void WaitForCPUThreadTermination()
{
	if(gCPUThreadHandle != daedalus::INVALID_THREAD_HANDLE)
	{
		// Wait forever for it to finish. It will clear/close gCPUThreadHandle when it exits
		while(gCPUThreadActive && daedalus::WaitForThreadTermination(gCPUThreadHandle, 1000))
		{
			DBGConsole_Msg(0, "Waiting for CPU thread (0x%08x) to finish", gCPUThreadHandle);
		}

		DAEDALUS_ASSERT( !gCPUThreadActive, "How come the thread is still marked as active?" );

		daedalus::ReleaseThreadHandle( gCPUThreadHandle );
		gCPUThreadHandle = daedalus::INVALID_THREAD_HANDLE;

		DBGConsole_Msg(0, "CPU Thread finished");
	}
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_StopThread()
{
	// If it's no running, just return silently
	if (gCPUThreadHandle == daedalus::INVALID_THREAD_HANDLE)
		return;

	// If it is running, we need to signal for it to stop
	CPU_AddJob(CPU_STOP_RUNNING);

	WaitForCPUThreadTermination();
}

// BEGIN ADDED BY Lkb - 20/jul/2001 - Savestate support
//*****************************************************************************
//
//*****************************************************************************
extern bool g_bStopOnSimpleState;

void CPU_RunUntilStateIsSimple()
{
	if(gCPUThreadHandle != daedalus::INVALID_THREAD_HANDLE)
	{
		CPU_StopThread();
	}

	BOOL rsp_halted = Memory_SP_GetRegister( SP_STATUS_REG ) & SP_STATUS_HALT;

	bool simple_state = rsp_halted && !RSP_HLE_IsTaskLoaded() && (gCPUState.Delay == NO_DELAY);	// Not sure if we need to check RSP_HLE_IsTaskLoaded??
	
	if( !simple_state )
	{
		g_bStopOnSimpleState = true;
		TCHAR dummyReason[MAX_PATH];
		CPU_StartThread(dummyReason, MAX_PATH);
		WaitForCPUThreadTermination();
		g_bStopOnSimpleState = false;
	}
}
// END ADDED BY Lkb - 20/jul/2001 - Savestate support

#ifdef DAED_AUDIO_THREAD_ENABLED
//*****************************************************************************
//
//*****************************************************************************
u32 __stdcall AudioThreadFunc()
{
	BOOL bResult; 
	CAudioPlugin * pAiPlugin;

	DBGConsole_Msg(0, "Audio thread started");

	//
	// Close the plugin if it's currently running (shouldn't be?)
	//
	pAiPlugin = g_pAiPlugin;

	// Close the existing plugin if it's already opened
	if ( pAiPlugin )
	{
		g_pAiPlugin = NULL;
		pAiPlugin->CloseDll();
		pAiPlugin->Close();
		delete pAiPlugin;
		pAiPlugin = NULL;
	}

	//
	// Only try to init if an audio plugin has been specified
	//
	if (strlen(g_DaedalusConfig.szAiPluginFileName) > 0)
	{
		DBGConsole_Msg(0, "Initialising Audio Plugin [C%s]", g_DaedalusConfig.szAiPluginFileName);
		pAiPlugin = new CAudioPlugin(g_DaedalusConfig.szAiPluginFileName);

		bResult = FALSE;
		if ( pAiPlugin )
		{
			bResult = pAiPlugin->Open();
			if (bResult)
				bResult = pAiPlugin->Init();

			// Stupid hack to force plugins to create the sound buffer
			pAiPlugin->DacrateChanged(SYSTEM_NTSC);
		}

		if (!bResult)
		{
			DBGConsole_Msg(0, "Error loading audio plugin");
		}
	}

	g_pAiPlugin = pAiPlugin;


	daedalus::SetThreadPriority( gAudioThreadHandle, TP_TIME_CRITICAL );

#ifdef DAEDALUS_USE_EXCEPTIONS
	try 
#endif
	{
		// Audio plugin may die on us - in which case the wrapper will unload the plugin
		while ( g_pAiPlugin && gCPURunning )
		{
			// There's a pretty huge overhead calling the normal Update() function 
			// (i.e. going through the critsect and the try/except block.)
			//g_pAiPlugin->Update(TRUE);
			g_pAiPlugin->UpdateFast( TRUE );
		}
	}
#ifdef DAEDALUS_USE_EXCEPTIONS
	catch (...)
	{
		if ( g_DaedalusConfig.TrapExceptions )
		{
			CMainWindow::Get()->MessageBox(CResourceString(IDS_AUDIOTHREAD_EXCEPTION),
										   g_szDaedalusName,
										   MB_ICONEXCLAMATION|MB_OK);
		}
		else
			throw;
	}
#endif

	DBGConsole_Msg(0, "Audio thread stopping");
	{
		// Make a copy of the plugin, and set the global pointer to NULL; 
		// This stops other threads from trying to access the plugin
		// while we're in the process of shutting it down.
		pAiPlugin = g_pAiPlugin;

		if (pAiPlugin != NULL)
		{
			g_pAiPlugin = NULL;
			pAiPlugin->CloseDll();
			pAiPlugin->Close();
			delete pAiPlugin;
			pAiPlugin = NULL;
		}
	}

	//
	//	Ick - I think this should really be done from the main thread
	//
	daedalus::ReleaseThreadHandle( gAudioThreadHandle );
	gAudioThreadHandle = daedalus::INVALID_THREAD_HANDLE;

	return 0;
}
#endif // DAED_AUDIO_THREAD_ENABLED

//*****************************************************************************
//
//*****************************************************************************
u32 __stdcall CPUThreadFunc()
{
	gCPUThreadActive = true;

#if defined(DAEDALUS_W32)
	// From Lkb- avoid GFX exceptions when the RDP is configured for the ROM ucode 
	//CMainWindow::Get()->PostMessage( CMainWindow::MWM_STARTEMU, 0,0);
	CMainWindow::Get()->SendMessage( CMainWindow::MWM_STARTEMU, 0,0 );

	{
		DAEDALUS_ASSERT( !CGraphicsPlugin::IsAvailable(), "The graphics plugin should not be initialised at this point" );
		
		if (strlen(g_DaedalusConfig.szGfxPluginFileName) > 0)
		{
			BOOL bResult;
			DBGConsole_Msg(0, "Initialising Graphics Plugin [C%s]", g_DaedalusConfig.szGfxPluginFileName);

			CGraphicsPlugin::Create();

			bResult = CGraphicsPlugin::Get()->Open(g_DaedalusConfig.szGfxPluginFileName);
			if (bResult)
			{
				bResult = CGraphicsPlugin::Get()->Init();

				if (bResult)
				{
					CGraphicsPlugin::Get()->RomOpen();
					CGraphicsPlugin::Get()->ExecuteCommand( DAEDALUS_GFX_USENEWCOMBINER, (LPVOID)g_bDisplayNewCombiner );
					CGraphicsPlugin::Get()->ExecuteCommand( DAEDALUS_GFX_SET_DEBUG, CDebugConsole::Get() );
				}
			}

			if (!bResult)
			{
				DBGConsole_Msg(0, "Error loading graphics plugin");
				CGraphicsPlugin::Get()->Close();
				CGraphicsPlugin::Destroy();
			}
		}
	}
#elif defined(DAEDALUS_PSP) || defined(DAEDALUS_DC)

	{
		DBGConsole_Msg(0, "Initialising Graphics Plugin [C%s]", g_DaedalusConfig.szGfxPluginFileName);

		extern bool PSPGraphics_Initialise();
		if (!PSPGraphics_Initialise())
		{
			DBGConsole_Msg(0, "Error loading graphics plugin");
		}

	}
#else

#endif

#ifdef DAEDALUS_USE_EXCEPTIONS
	try
#endif
	{
		while (gCPURunning)
		{
			// This function is either CPU_Go< x, y, true > or CPU_Go< x, y, false >
			// depending on whether the RSP is halted or not
			g_pCPUCore();
		}
	}
#ifdef DAEDALUS_USE_EXCEPTIONS
	catch (...)
	{
		if (g_DaedalusConfig.TrapExceptions)
		{
			CMainWindow::Get()->MessageBox(CResourceString(IDS_CPUTHREAD_EXCEPTION),
										   g_szDaedalusName,
										   MB_ICONEXCLAMATION|MB_OK);
			gCPURunning = false;
		}
		else
			throw;
	}
#endif

	// NB - this order is very critical. The main thread is polling on gCPUThreadActive after
	// a call to CPU_StopThread(), and so it can't process its message pump. This means that
	// any calls below that can potentially send a message to our main window will block indefinitely.
	gCPUThreadActive = false;

	// Update the screen. It's probably better handled elsewhere...
	DBGConsole_UpdateDisplay();

	if ( CGraphicsPlugin::IsAvailable() )
	{
		CGraphicsPlugin::Get()->RomClosed();
		CGraphicsPlugin::Get()->CloseDll();
#ifdef DAEDALUS_W32
		CGraphicsPlugin::Get()->Close();
		CGraphicsPlugin::Destroy();
#endif
	}

	//
	//	Clean up resources used by the PSP build
	//
#if defined(DAEDALUS_PSP) || defined(DAEDALUS_DC)
	DBGConsole_Msg(0, "Finalising PSPGraphics");
	extern bool PSPGraphics_Finalise();
	PSPGraphics_Finalise();
#endif

#ifdef DAEDALUS_W32
	// This causes a few problems with synchronisation if we call here
	// (it passes a message to the main window, but the main window's 
	// handling thread is busy waiting for this thread to exit). I've
	// put the call at the end of CPU_StopThread()
	//Main_ActivateList();
	CMainWindow::Get()->PostMessage(CMainWindow::MWM_ENDEMU, 0,0);
#endif

	return 0;
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_DynarecEnable()
{
	g_bUseDynarec = TRUE;
	CPU_AddJob(CPU_CHANGE_CORE);
}


//*****************************************************************************
//	Indicate that the instruction cache is invalid
//	(we have to dump the dynarec contents and start over, but this is 
//	better than crashing :) )
//*****************************************************************************
void	CPU_InvalidateICache()
{
#ifdef DAEDALUS_ENABLE_DYNAREC
	CPU_ResetFragmentCache();
#endif
}

// ADDED BY Lkb - 20/jul/2001 - Savestate support
bool g_bStopOnSimpleState = false;

//*****************************************************************************
//
//*****************************************************************************
void CPU_SelectCore()
{
	bool run_rsp = (Memory_SP_GetRegister( SP_STATUS_REG ) & SP_STATUS_HALT) == 0;

#ifdef DAEDALUS_ENABLE_DYNAREC
	bool trace_enabled = gTraceRecorder.IsTraceActive();

	if (g_bUseDynarec && REALLY_ENABLE_DYNAREC)
	{
		if (trace_enabled)
		{
			if (run_rsp)
				g_pCPUCore = CPU_Go< true, true, true >;
			else
				g_pCPUCore = CPU_Go< true, true, false >;
		}
		else
		{
			if (run_rsp)
				g_pCPUCore = CPU_Go< true, false, true >;
			else
				g_pCPUCore = CPU_Go< true, false, false >;
		}
	}
	else
#endif
	{
#ifdef DAEDALUS_ENABLE_DYNAREC
		DAEDALUS_ASSERT( !trace_enabled, "No dynarec but trace active?" );
#endif

		if (run_rsp)
			g_pCPUCore = CPU_Go< false, false, true >;
		else
			g_pCPUCore = CPU_Go< false, false, false >;
	}

	bool simple_state = !run_rsp && !RSP_HLE_IsTaskLoaded() && (gCPUState.Delay == NO_DELAY);

	if( g_bStopOnSimpleState && simple_state )
		CPU_AddJob( CPU_STOP_RUNNING );
	else
	{
		CPU_AddJob( CPU_CHANGE_CORE );
	}
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_Halt( const char * reason )
{
	DBGConsole_Msg( 0, "CPU Halting: %s", reason );
	CPU_AddJob( CPU_STOP_RUNNING );
}

#ifdef DAEDALUS_BREAKPOINTS_ENABLED
//*****************************************************************************
//
//*****************************************************************************
void CPU_AddBreakPoint( u32 address )
{
	OpCode * pdwOp;

	// Force 4 byte alignment
	address &= 0xFFFFFFFC;

	if (!Memory_GetInternalReadAddress(address, (void**)&pdwOp))
	{
		DBGConsole_Msg(0, "Invalid Address for BreakPoint: 0x%08x", address);
	}
	else
	{
		DBG_BreakPoint bpt;
		DBGConsole_Msg(0, "[YInserting BreakPoint at 0x%08x]", address);
		
		bpt.mOriginalOp = *pdwOp;
		bpt.bEnabled = TRUE;
		bpt.bTemporaryDisable = FALSE;
		g_BreakPoints.push_back(bpt);

		pdwOp->op = OP_DBG_BKPT;
		pdwOp->bp_index = (g_BreakPoints.size() - 1);
	}
}
#endif

#ifdef DAEDALUS_BREAKPOINTS_ENABLED
//*****************************************************************************
//
//*****************************************************************************
void CPU_EnableBreakPoint( u32 address, bool enable )
{
	OpCode * pdwOp;

	// Force 4 byte alignment
	address &= 0xFFFFFFFC;

	if (!Memory_GetInternalReadAddress(address, (void**)&pdwOp))
	{
		DBGConsole_Msg(0, "Invalid Address for BreakPoint: 0x%08x", address);
	}
	else
	{
		OpCode op_code( *pdwOp );

		if (op_code.op != OP_DBG_BKPT)
		{
			DBGConsole_Msg(0, "[YNo breakpoint is set at 0x%08x]", address);
			return;
		}

		// Entry is in lower 26 bits...
		u32 breakpoint_idx( op_code.bp_index );

		if (breakpoint_idx < g_BreakPoints.size())
		{
			g_BreakPoints[breakpoint_idx].bEnabled = enable;
			// Alwyas disable
			g_BreakPoints[breakpoint_idx].bTemporaryDisable = FALSE;
		}
	}
}
#endif

//*****************************************************************************
//
//*****************************************************************************
u32 gSleepUs = 0;
u64 gGfxProfNs[8]; u32 gGfxProfDepth; u32 gGfxProfCnt[8];
static void CPU_HANDLE_COUNT_INTERRUPT()
{
	CPUEvent * pEvent = gpFirstCPUEvent;
	if (pEvent == NULL)
		return;

	// Remove this event from the list, and place in the pool. 
	// The pointer is still valid afterwards
	CPU_RemoveHeadEvent();
	

	switch (pEvent->mEventType)
	{
	case CPU_EVENT_VBL:
		{
			u64		now;
			u64		elapsed_ticks;
			float fElapsed; 
			//float fSleepTime;
			float fSumOfVITimeSamples;

			u32		vertical_sync_reg( *VI_REG_ADDRESS(VI_V_SYNC_REG) );
			if (vertical_sync_reg == 0)
			{
				VI_INTR_CYCLES = 625000;
			}
			else
			{
				VI_INTR_CYCLES = (vertical_sync_reg+1) * 1500;
			}

			// Add another Interrupt at the next time:
			CPU_AddEvent(VI_INTR_CYCLES, CPU_EVENT_VBL);

			gVerticalInterrupts++;
#ifdef DC_STAT
			{
				static u64 t0 = 0; static u32 g0, a0, w0; u64 t = timer_us_gettime64(); extern u32 gStatAudUs;
				u32 g = gStatGfxUs - ( gStatGfxUs >= g0 ? g0 : 0 ), a = gStatAudUs - ( gStatAudUs >= a0 ? a0 : 0 ), w = gStatWaitUs - ( gStatWaitUs >= w0 ? w0 : 0 );
				if( t0 && t - t0 > 60000 )
					dbgio_printf( "[GELE] vi=%lu %lums : trad %lu (%lu blocs) retraits %lu (%lu) verif %lu rom %lu (%lu) gfx %lu dont attente %lu son %lu\n", gVerticalInterrupts, u32( t - t0 ) / 1000,
						gHang[0] / 1000, gHang[1], gHang[2] / 1000, gHang[3], gHang[4] / 1000, gHang[6] / 1000, gHang[7], g / 1000, w / 1000, a / 1000 );
#ifdef DC_HASH
				if( gVerticalInterrupts % DC_HASH == 0 ) { u32 h = 0, q = 0; const u32 * m = g_pu32RamBase; for( u32 i = 0; i < 0x100000; i++ ) { h = ( ( h << 5 ) | ( h >> 27 ) ) ^ m[i]; } for( u32 i = 1; i < 32; i++ ) q = q * 33 + gGPR[i]._u32[0] + 7 * gGPR[i]._u32[1]; dbgio_printf( "[HASH] %lu %08lx %08lx cnt=%08lx\n", gVerticalInterrupts, h, q, g_qwCPR[0][C0_COUNT]._u32[0] ); }
#endif
#ifdef DC_VILOG
				{ extern u32 gJitOps, gRDPFrame; static u32 o0; if( gVerticalInterrupts >= DC_VILOG && gVerticalInterrupts < DC_VILOG + 40 ) dbgio_printf( "[VI] %lu ms=%lu ops=%luk dl=%lu gfx=%lu son=%lu pc=%08lx ra=%08lx\n", gVerticalInterrupts, u32( t - t0 ) / 1000, ( gJitOps - o0 ) / 1000, gRDPFrame, g / 1000, a / 1000, gCPUState.CurrentPC, gGPR[31]._u32[0] ); o0 = gJitOps; }
#endif
				memset( gHang, 0, sizeof( u32 ) * 12 ); g0 = gStatGfxUs; a0 = gStatAudUs; w0 = gStatWaitUs; t0 = timer_us_gettime64();
			}
#endif
#ifdef DAEDALUS_DC
			// Limiteur : ne pas depasser 50/60 Hz quand la machine est en avance.
			// Le retard sert au saut d'images automatique.
			{
				extern u64 Core_TimeUs(); extern void Core_ClockCheck();
				Core_ClockCheck();
				u64 t = Core_TimeUs();
				s64 d = s64( gNextVIUs - t );
				if( gNextVIUs == 0 || d > 100000 ) gNextVIUs = t;
#ifndef DC_BENCH
				else if( d > 0 ) { DIAG( DG_IDLE ); u64 t0 = t; while( gNextVIUs > t + 1500 ) { thd_sleep( 1 ); t = Core_TimeUs(); } while( Core_TimeUs() < gNextVIUs ) ; t = gNextVIUs; gSleepUs += u32( t - t0 ); }
#endif
				// En retard : on garde une avance de 100 ms a rattraper, pour ne pas
				// attendre sur les images legeres alors que la moyenne est trop lente
				else if( d < -200000 ) gNextVIUs = t - 100000;
				gFrontLagUs = t > gNextVIUs ? u32( t - gNextVIUs ) : 0;
				gNextVIUs += u32( gTvRefreshFrequency * 1000000.0f );
			}
			Front_VBlank();
#ifdef DC_FREEZE
			if( gVerticalInterrupts == DC_FREEZE ) { dbgio_printf( "[GEL] vi=%lu\n", gVerticalInterrupts ); for( ;; ) thd_sleep( 1000 ); }
#endif
#endif
#ifdef DAEDALUS_DC
			// Mesure de vitesse : VI/s (60 = pleine vitesse) et images/s
			{
				extern u32 gRDPFrame;
				static u64 stat_t0 = 0; static u32 stat_vi = 0, stat_dl = 0;
				now = Core_TimeUs() / 1000;
				if( stat_t0 == 0 ) { stat_t0 = now; stat_vi = gVerticalInterrupts; stat_dl = gRDPFrame; }
				else if( now - stat_t0 >= 1000 )
				{
					f32 k = 1000.0f / f32( u32( now - stat_t0 ) );
					gStatVIs = f32( gVerticalInterrupts - stat_vi ) * k;
					gStatFPS = f32( gRDPFrame - stat_dl ) * k;
					extern u32 gStatAudUs;
#if defined(DC_BENCH) || defined(DC_STAT)
					{ extern u32 gRomChunkReads; dbgio_printf( "[STAT] vi=%lu VI/s=%.2f FPS=%.2f GFX=%lums ATT=%lums AUD=%lums ROM=%lu SLP=%lums PC=%08x\n", gVerticalInterrupts, gStatVIs, gStatFPS, gStatGfxUs / 1000, gStatWaitUs / 1000, gStatAudUs / 1000, gRomChunkReads, gSleepUs / 1000, (unsigned)gCPUState.CurrentPC ); gRomChunkReads = 0; gSleepUs = 0; extern void HwVoices_Stat(); HwVoices_Stat(); }
#ifdef DC_GFXPROF
					dbgio_printf( "GFXP tex=%lu vtx=%lu flush=%lu tri=%lu hdr=%lu/%lu wr=%lu/%lu st=%lu/%lu new=%lu conv=%lu create=%lums\n", (unsigned long)( gGfxProfNs[0] / 1000000 ), (unsigned long)( gGfxProfNs[1] / 1000000 ), (unsigned long)( gGfxProfNs[2] / 1000000 ), (unsigned long)( gGfxProfNs[3] / 1000000 ), (unsigned long)( gGfxProfNs[4] / 1000000 ), gGfxProfCnt[4], (unsigned long)( gGfxProfNs[5] / 1000000 ), gGfxProfCnt[5], (unsigned long)( gGfxProfNs[6] / 1000000 ), gGfxProfCnt[6], gGfxProfCnt[0], gGfxProfCnt[7], (unsigned long)( gGfxProfNs[7] / 1000000 ) ); memset( gGfxProfNs, 0, sizeof( gGfxProfNs ) ); memset( gGfxProfCnt, 0, sizeof( gGfxProfCnt ) );
#endif
#ifdef DC_AUDPROF
					{ extern void Audio_ProfDump(); Audio_ProfDump(); }
#endif
#ifdef DC_PCDUMP
					{ u32 pc = gCPUState.CurrentPC & 0x7ffffc;
#ifdef DC_PCADDR
					  pc = ( DC_PCADDR & 0x7ffffc ) + 110 * 4;
#endif
					  for( int k = -110; k < 60; k++ ) dbgio_printf( "PCD %08lx %08lx\n", (unsigned long)( 0x80000000 | ( pc + k * 4 ) ), (unsigned long)*(u32 *)( g_pu8RamBase + pc + k * 4 ) ); }
#endif
#endif
					gStatAudUs = 0;
					gStatGfxUs = gStatWaitUs = 0;
#if defined(DC_BENCH) || defined(DC_STAT)
					{ extern void Dynarec_Stats(); Dynarec_Stats(); }
#ifdef DC_NATCHK
					{ extern void Native_Report(); static int k; if( ++k % 20 == 0 ) Native_Report(); }
#endif
					{ extern u32 gNatAng[2]; dbgio_printf( "[ANGLES] cache=%lu calcul=%lu\n", gNatAng[0], gNatAng[1] ); gNatAng[0] = gNatAng[1] = 0; }
#endif
#ifdef DC_BENCH
					dbgio_printf( "[CHK] n=%lu acc=%08lx\n", (unsigned long)g_pu32RamBase[0x300004/4], (unsigned long)g_pu32RamBase[0x300008/4] );
#endif
					stat_t0 = now; stat_vi = gVerticalInterrupts; stat_dl = gRDPFrame;
				}
			}
#endif

			{
				float fCurrentRate;
				// dwSleepTime;

				// We're aiming for 60 vis/sec
				// This is a bit of a hack - busy wait until we're exactly on schedule
				do {

					// Check how long since last vi
					NTiming::GetPreciseTime(&now);

					elapsed_ticks = now - gLastVITime;
					fElapsed = f32( elapsed_ticks ) * gFrequencyInverse;

					// We could do a "rolling" sum (subtract the item to be replaced, add the
					// new values) but this will slowy degrade through fp inaccuracy
					g_fVITimeSamples[gCurrentVITimeSample] = fElapsed;

					// Update the running total - subtract the value we removed, and add the new value
					fSumOfVITimeSamples = 0.0f;
					for (u32 i = 0; i < MAX_VI_TIME_SAMPLES; i++)
						fSumOfVITimeSamples += g_fVITimeSamples[i];
					fCurrentRate = fSumOfVITimeSamples / (float)MAX_VI_TIME_SAMPLES;

					// If we need to wait over 1 millisec, use Sleep()?
					/*fSleepTime = gTvRefreshFrequency - fCurrentRate;
					if (fSleepTime > 0)
					{
						dwSleepTime = u32(fSleepTime * 1000.0f);

						//DBGConsole_Msg(0, "Sleeping for %f -> %d", fSleepTime, u32(fSleepTime * 1000));
						if (dwSleepTime > 0)
							Sleep(dwSleepTime);
					}*/


				}
				while (SPEED_SYNC_REALLY_ENABLED && g_bSpeedSync && fCurrentRate < gTvRefreshFrequency);

				//DBGConsole_Msg( 0, DSPrintf( "Last frame took %.3fms\n", fCurrentRate * 1000.0f ) );
				gCurrentRate = fCurrentRate;

				gLastVITime = now;
				// Point to next sample, and loop round if necessary
				gCurrentVITimeSample = (gCurrentVITimeSample + 1) % MAX_VI_TIME_SAMPLES;
			}

			Memory_MI_SetRegisterBits(MI_INTR_REG, MI_INTR_VI);
			R4300_Interrupt_UpdateCause3();

			if (CGraphicsPlugin::IsAvailable())
			{
				CGraphicsPlugin::Get()->UpdateScreen();
			}



#if defined(DAEDALUS_PSP)
			static u32		last_origin = 0;
			u32 current_origin = Memory_VI_GetRegister(VI_ORIGIN_REG);
			if( current_origin != last_origin )
			{
				//printf( "Flip (%08x, %08x)\n", current_origin, last_origin );
				CGraphicsContext::Get()->UpdateFrame( false );
				last_origin = current_origin;
	#ifdef DAEDALUS_ENABLE_PROFILING
				static bool done_once( false );
				static SProfileItemHandle	root_handle( CProfiler::Get()->AddItem( "<root>" ) );

				if(done_once)
				{
					CProfiler::Get()->Exit( root_handle );
				}

				CProfiler::Get()->Update();
				CProfiler::Get()->Display();

				CProfiler::Get()->Enter( root_handle );
				done_once = true;
	#endif
			}
#endif

		}
		break;
	case CPU_EVENT_COMPARE:
		{
			//DBGConsole_Msg(0, "Compare Interrupt 0x%08x", (u32)g_qwCPR[0][C0_COMPARE]);
			//CPU_Halt("Compare");
			g_qwCPR[0][C0_CAUSE]._u64 |= CAUSE_IP8;
			CPU_AddJob( CPU_CHECK_INTERRUPTS );
		}
		break;
	case CPU_EVENT_PI:
		{ extern void DMA_PI_Poll(); DMA_PI_Poll(); }
		break;
	default:
		NODEFAULT;
	}
}


//*****************************************************************************
//
//*****************************************************************************
void CPU_SetCompare(u64 qwNewValue)
{
	g_qwCPR[0][C0_CAUSE]._u64 &= ~CAUSE_IP8;

	DPF( DEBUG_REGS, DSPrintf( "COMPARE set to 0x%08x.", (u32)qwNewValue ) );
	//DBGConsole_Msg(0, "COMPARE set to 0x%08x Count is 0x%08x.", (u32)qwNewValue, (u32)g_qwCPR[0][C0_COUNT]);

	// Add an event for this compare:
	if (qwNewValue == g_qwCPR[0][C0_COMPARE]._u64)
	{
		//	DBGConsole_Msg(0, "Clear");
	}
	else
	{
		if ((u32)qwNewValue > g_qwCPR[0][C0_COUNT]._u32[0])
		{
			CPU_AddEvent((u32)qwNewValue - g_qwCPR[0][C0_COUNT]._u32[0], CPU_EVENT_COMPARE);									
		}
		else if (qwNewValue != 0)
		{
			//DBGConsole_Msg(0, "COMPARE set to 0x%08x%08x < Count is 0x%08x%08x.",
			//	(u32)(qwNewValue>>32), (u32)qwNewValue,
			//	(u32)(g_qwCPR[0][C0_COUNT]>>32), g_qwCPR[0][C0_COUNT]._u32[0]);

			CPU_AddEvent((u32)qwNewValue - g_qwCPR[0][C0_COUNT]._u32[0], CPU_EVENT_COMPARE);									
			//DBGConsole_Msg(0, "0x%08x", (u32)qwNewValue - g_qwCPR[0][C0_COUNT]._u32[0]);
		}
		g_qwCPR[0][C0_COMPARE]._u64 = qwNewValue;
	}


}

//*****************************************************************************
//
//*****************************************************************************
u32	CPU_ProduceRegisterHash()
{
	u32	hash( 0 );

	if ( DAED_SYNC_MASK & DAED_SYNC_REG_GPR )
	{
		hash = daedalus::hash( (u8*)&(gGPR[0]), sizeof( gGPR ), hash );
	}

	if ( DAED_SYNC_MASK & DAED_SYNC_REG_CPU0 )
	{
		hash = daedalus::hash( (u8*)&(g_qwCPR[0][0]), sizeof( g_qwCPR[0] ), hash );
	}
	if ( DAED_SYNC_MASK & DAED_SYNC_REG_CCR0 )
	{
		hash = daedalus::hash( (u8*)&(g_qwCCR[0][0]), sizeof( g_qwCCR[0] ), hash );
	}

	if ( DAED_SYNC_MASK & DAED_SYNC_REG_CPU1 )
	{
		hash = daedalus::hash( (u8*)&(g_qwCPR[1][0]), sizeof( g_qwCPR[1] ), hash );
	}
	if ( DAED_SYNC_MASK & DAED_SYNC_REG_CCR1 )
	{
		hash = daedalus::hash( (u8*)&(g_qwCCR[1][0]), sizeof( g_qwCCR[1] ), hash );
	}

	return hash;
}

//*****************************************************************************
//	Execute the specified opcode 
//*****************************************************************************
void	CPU_ExecuteOpRaw( u32 address, OpCode op_code, CPU_Instruction p_instruction, bool * p_branch_taken )
{
	gCPUState.CurrentPC = address;

	SYNCH_POINT( DAED_SYNC_REG_PC, gCPUState.CurrentPC, "Program Counter doesn't match" );
	TRACE_EXECUTION_PROCESS( op_code );

	p_instruction( op_code._u32 );

	SYNCH_POINT( DAED_SYNC_REGS, CPU_ProduceRegisterHash(), "Registers don't match" );

	*p_branch_taken = gCPUState.Delay == DO_DELAY;
}


//*****************************************************************************
//
//*****************************************************************************
extern "C"
{
void CPU_UpdateCounter( u32 ops_executed )
{
	SYNCH_POINT( DAED_SYNC_FRAGMENT_PC, ops_executed, "Number of executed ops doesn't match" );

	if( ops_executed > 0 )
	{
		const u32	cycles( ops_executed * COUNTER_INCREMENT_PER_OP );

#ifdef COUNT_DYNAREC_INSTRUCTION_RATIO
		gTotalInstructionsExecuted += ops_executed;
#endif

		// Increment count register
		*(u32 *)&g_qwCPR[0][C0_COUNT] += cycles;

		gpFirstCPUEvent->mCount -= cycles;
		if (gpFirstCPUEvent->mCount <= 0)
		{
			CPU_HANDLE_COUNT_INTERRUPT();
		}
	}
}
}
//*****************************************************************************
//	Execute a single MIPS op. The conditionals for the templated arguments
//	are completely optimised away by the compiler.
//	
//	DynaRec:		Run this function with dynarec enabled
//	TranslateOp:	Use this to translate breakpoints/patches to original op
//					before execution.
//*****************************************************************************
template< bool DynaRec, bool TraceEnabled, bool TranslateOp > __forceinline void CPU_EXECUTE_OP()
{
	OpCode op_code = *(OpCode *)g_pPCMemBase;

	if ( TranslateOp )
	{
	#ifdef DAEDALUS_BREAKPOINTS_ENABLED
		// Handle breakpoints correctly
		if (op_code.op == OP_DBG_BKPT)
		{
			// Turn temporary disable on to allow instr to be processed
			// Entry is in lower 26 bits...
			u32	breakpoint( op_code.bp_index );

			if ( breakpoint < g_BreakPoints.size() )
			{
				if (g_BreakPoints[ breakpoint ].bEnabled)
				{
					g_BreakPoints[ breakpoint ].bTemporaryDisable = true;
				}
			}
		}
		else
	#endif
		{
			op_code = GetCorrectOp( op_code );
		}
	}

	SYNCH_POINT( DAED_SYNC_REG_PC, gCPUState.CurrentPC, "Program Counter doesn't match" );
	SYNCH_POINT( DAED_SYNC_FRAGMENT_PC, gCPUState.CurrentPC + gCPUState.Delay, "Program Counter/Delay doesn't match while interpreting" );

	TRACE_EXECUTION_PROCESS( op_code );

#ifdef DAEDALUS_ENABLE_DYNAREC
	if( TraceEnabled )
	{
		DAEDALUS_ASSERT( gTraceRecorder.IsTraceActive(), "If TraceEnabled is set, trace should be active" );
		u32		pc( gCPUState.CurrentPC );
		bool	branch_delay_slot( gCPUState.Delay == EXEC_DELAY );

		R4300Instruction[ op_code.op ]( op_code._u32 );

		bool	branch_taken( gCPUState.Delay == DO_DELAY );

		CPU_UpdateTrace( pc, op_code, branch_delay_slot, branch_taken );
	}
	else
#endif
	{
#ifdef DAEDALUS_ENABLE_DYNAREC
		DAEDALUS_ASSERT( !gTraceRecorder.IsTraceActive(), "If TraceEnabled is not set, trace should be inactive" );
#endif

		R4300Instruction[ op_code.op ]( op_code._u32 );

#ifdef COUNT_DYNAREC_INSTRUCTION_RATIO
		gTotalInstructionsEmulated++;
#endif
	}

	SYNCH_POINT( DAED_SYNC_REGS, CPU_ProduceRegisterHash(), "Registers don't match" );

	// Increment count register
	*(u32 *)&g_qwCPR[0][C0_COUNT] = *(u32 *)&g_qwCPR[0][C0_COUNT]+COUNTER_INCREMENT_PER_OP;

	gpFirstCPUEvent->mCount -= COUNTER_INCREMENT_PER_OP;
	if (gpFirstCPUEvent->mCount <= 0)
	{
		CPU_HANDLE_COUNT_INTERRUPT();
	}

	switch (gCPUState.Delay)
	{
		case DO_DELAY:
			// We've got a delayed instruction to execute. Increment
			// PC as normal, so that subsequent instruction is executed
			INCREMENT_PC();
			gCPUState.Delay = EXEC_DELAY;

			break;
		case EXEC_DELAY:
			{
				bool	backwards( gCPUState.TargetPC <= gCPUState.CurrentPC );

				// We've just executed the delayed instr. Now carry out jump as stored in gCPUState.TargetPC;
				CPU_SetPC(gCPUState.TargetPC);
				gCPUState.Delay = NO_DELAY;

			#ifdef DAEDALUS_ENABLE_DYNAREC
				if( DynaRec )
				{
					CPU_HandleDynaRecOnBranch( backwards, TraceEnabled );
				}
			#endif
			}
			break;
		case NO_DELAY:
			// Normal operation - just increment the PC
			INCREMENT_PC();
			break;
		default:	// MSVC extension - the default will never be reached
			NODEFAULT;
	}	
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_TakeBranch( u32 new_pc, ECPUBranchType branch_type )
{
	gCPUState.TargetPC = new_pc;
	gCPUState.Delay = DO_DELAY;
}

#ifdef DAEDALUS_ENABLE_DYNAREC
u32 gFragmentLookupSuccess = 0;
u32 gFragmentLookupFailure = 0;

//*****************************************************************************
//
//*****************************************************************************
void CPU_HandleDynaRecOnBranch( bool backwards, bool trace_already_enabled )
{
	DAEDALUS_PROFILE( "CPU_HandleDynaRecOnBranch" );

	bool	start_of_trace( false );

	if( backwards )
	{
		start_of_trace = true;
	}

	bool	change_core( false );

	while( gCPUState.StuffToDo == 0 )
	{
		CFragment * p_fragment( gFragmentCache.LookupFragment( gCPUState.CurrentPC ) );
		if( p_fragment != NULL )
		{
			gFragmentLookupSuccess++;
			// Check if another trace is active and we're about to enter
			if( gTraceRecorder.IsTraceActive() )
			{
				gTraceRecorder.StopTrace( gCPUState.CurrentPC );
				CPU_CreateAndAddFragment();

				// We need to change the core when exiting
				change_core = true;
			}

			p_fragment->Execute();

			start_of_trace = true;
		}
		else
		{
			gFragmentLookupFailure++;
			if( start_of_trace )
			{
				start_of_trace = false;

				if( !gTraceRecorder.IsTraceActive() )
				{
					if( gFragmentCache.GetCacheSize() > gMaxFragmentCacheSize || gResetFragmentCache )
					{
						DBGConsole_Msg( 0, "Clearing fragment cache of %d fragments", gFragmentCache.GetCacheSize() );
						gFragmentCache.Clear();
						gHotTraceCountMap.clear();		// Makes sense to clear this now, to get accurate usage stats
						gResetFragmentCache = false;
					}

					// If there is no fragment for this target, start tracing
					gHotTraceCountMap[ gCPUState.CurrentPC ]++;
					if( gHotTraceCountMap.size() >= gMaxHotTraceMapSize )
					{
						DBGConsole_Msg( 0, "Hot trace cache hit %d, dumping", gHotTraceCountMap.size() );
						gHotTraceCountMap.clear();
						gFragmentCache.Clear();
					}
					else if( gHotTraceCountMap[ gCPUState.CurrentPC ] == 50 )
					{
						//DBGConsole_Msg( 0, "Identified hot trace at [R%08x]! (size is %d)", gCPUState.CurrentPC, gHotTraceCountMap.size() );
						gTraceRecorder.StartTrace( gCPUState.CurrentPC );

						if(!trace_already_enabled)
						{
							change_core = true;
						}
					}
					//else if( gHotTraceCountMap[ gCPUState.CurrentPC ] > 50 )
					//{
					//	if(gAbortedTraceReasons.find( gCPUState.CurrentPC ) != gAbortedTraceReasons.end() )
					//	{
					//		//u32 reason( gAbortedTraceReasons[ gCPUState.CurrentPC ] );
					//		//DBGConsole_Msg( 0, "Hot trace at [R%08x] has count of %d! (reason is %x) size %d", gCPUState.CurrentPC, gHotTraceCountMap[ gCPUState.CurrentPC ], reason, gHotTraceCountMap.size( ) );
					//	}
					//	else
					//	{
					//		DBGConsole_Msg( 0, "Hot trace at [R%08x] has count of %d! (reason is UNKNOWN!)", gCPUState.CurrentPC, gHotTraceCountMap[ gCPUState.CurrentPC ] );
					//	}
					//}
				}
			}
			break;
		}
	}

	if(change_core)
	{
		CPU_SelectCore();
	}
}
#endif

#ifdef DAEDALUS_ENABLE_DYNAREC
//*****************************************************************************
//
//*****************************************************************************
void CPU_UpdateTrace( u32 address, OpCode op_code, bool branch_delay_slot, bool branch_taken )
{
	DAEDALUS_PROFILE( "CPU_UpdateTrace" );

	DAEDALUS_ASSERT_Q( (gCPUState.Delay == EXEC_DELAY) == branch_delay_slot );

	CFragment * p_address_fragment( gFragmentCache.LookupFragment( address ) );

	if( gTraceRecorder.UpdateTrace( address, branch_delay_slot, branch_taken, op_code, p_address_fragment ) == CTraceRecorder::UTS_CREATE_FRAGMENT )
	{
		CPU_CreateAndAddFragment();

		DAEDALUS_ASSERT( !gTraceRecorder.IsTraceActive(), "Why is a trace still active?" );

		CPU_SelectCore();
	}
	else
	{
		DAEDALUS_ASSERT( gTraceRecorder.IsTraceActive(), "The trace should still be enabled" );
	}
}
#endif

#ifdef DAEDALUS_ENABLE_DYNAREC
//*****************************************************************************
//
//*****************************************************************************
void CPU_CreateAndAddFragment()
{
	CFragment * p_fragment( gTraceRecorder.CreateFragment( gFragmentCache.GetCodeBufferManager() ) );

	if( p_fragment != NULL )
	{
		gHotTraceCountMap.erase( p_fragment->GetEntryAddress() );
		gFragmentCache.InsertFragment( p_fragment );

		//DBGConsole_Msg( 0, "Inserted hot trace at [R%08x]! (size is %d. %dKB)", p_fragment->GetEntryAddress(), gFragmentCache.GetCacheSize(), gFragmentCache.GetMemoryUsage() / 1024 );
	}
}
#endif

#ifdef DAEDALUS_ENABLE_DYNAREC
#ifdef _DEBUG
//*****************************************************************************
//
//*****************************************************************************
void	CPU_DumpFragmentCache()
{
	FILE  * fh( fopen( "trace_counts.csv", "w" ) );
	if(fh)
	{
		fputs( "Address, Hit Count\n", fh );
		for(std::map<u32,u32>::const_iterator it = gHotTraceCountMap.begin(); it != gHotTraceCountMap.end(); ++it )
		{
			fprintf( fh, "%x,%d\n", it->first, it->second );
		}

		fclose(fh);
	}

	gFragmentCache.DumpStats( "trace_info.txt" );
}
#endif
#endif

#ifdef DAEDALUS_ENABLE_DYNAREC
//*****************************************************************************
//
//*****************************************************************************
void	CPU_ResetFragmentCache()
{
	// Need to make sure this happens at a safe point, so we use a flag
	gResetFragmentCache	= true;
}
#endif

//*****************************************************************************
// Hacky function to use when debugging
//*****************************************************************************
void CPU_Skip()
{
	if (gCPURunning || gCPUThreadHandle != daedalus::INVALID_THREAD_HANDLE)
	{
		DBGConsole_Msg(0, "Already Running");
		return;
	}

	INCREMENT_PC();
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_Step()
{
	if (gCPURunning || gCPUThreadHandle != daedalus::INVALID_THREAD_HANDLE)
	{
		DBGConsole_Msg(0, "Already Running");
		return;
	}

	// We do this in a slightly different order to ensure that
	// any interrupts are taken care of before we execute an op
	if (gCPUState.StuffToDo)
	{	
		// Process Interrupts/Exceptions on a priority basis
		// Call most likely first!
		if (gCPUState.StuffToDo & CPU_CHECK_INTERRUPTS)
		{
			R4300_Handle_Interrupt();
			CPU_ClearJob( CPU_CHECK_INTERRUPTS );
		}
		else if (gCPUState.StuffToDo & CPU_CHECK_EXCEPTIONS)
		{
			R4300_Handle_Exception();
			CPU_ClearJob( CPU_CHECK_EXCEPTIONS );
		}
		else if (gCPUState.StuffToDo & CPU_STOP_RUNNING)
		{
			CPU_ClearJob( CPU_STOP_RUNNING );
			gCPURunning = false;
		}
		else if (gCPUState.StuffToDo & CPU_CHANGE_CORE)
		{
			CPU_ClearJob( CPU_CHANGE_CORE );
		}
		// Clear gCPUState.StuffToDo?
	}

	CPU_EXECUTE_OP< false, false, true >();

	bool rsp_halted( (Memory_SP_GetRegister( SP_STATUS_REG ) & SP_STATUS_HALT) != 0 );

	if ( !rsp_halted )
	{
		RSP_Step();
	}

	DBGConsole_UpdateDisplay();
}


//*****************************************************************************
// Keep executing instructions until there are other tasks to do (i.e. gCPUState.StuffToDo is set)
// Process these tasks and loop
//*****************************************************************************
#ifdef DAEDALUS_DC
#include <malloc.h>
#ifdef DC_NATCHK
// Execute l'original pas a pas jusqu'au retour (controle des routines natives), sans evenement
bool CPU_StepUntil( u32 pc, u32 ra )
{
	const s32 c = gpFirstCPUEvent->mCount; const u32 n0 = *(u32 *)&g_qwCPR[0][C0_COUNT];
	gpFirstCPUEvent->mCount = 0x40000000;
	gCPUState.Delay = NO_DELAY; CPU_SetPC( pc );
	bool ok = false;
	for( u32 i = 0; i < 2000000 && !gCPUState.StuffToDo; i++ ) { CPU_EXECUTE_OP< false, false, false >(); if( gCPUState.CurrentPC == ra && gCPUState.Delay == NO_DELAY ) { ok = true; break; } }
	gpFirstCPUEvent->mCount = c; *(u32 *)&g_qwCPR[0][C0_COUNT] = n0;
	return ok;
}
#endif
#include "NativeFuncs.h"
#include "DynarecSH4.inl"
#include "CPU_FastDC.inl"
#endif

template < bool DynaRec, bool TraceEnabled, bool RunRSP > void CPU_Go()
{
	DAEDALUS_PROFILE( __FUNCTION__ );

	while (gCPURunning)
	{
		//
		// Keep executing ops as long as there's nothing to do
		//
		while (gCPUState.StuffToDo == 0)
		{
#if defined(DAEDALUS_DC) && !defined(DC_OLD_CORE)
			if ( !RunRSP )
			{
				CPU_FastRunDC();
				continue;
			}
#endif	
			if ( RunRSP )
			{
				RSP_Step();						// At this point we know that the RSP is running. RSPStep() asserts that it is not halted
			}
			CPU_EXECUTE_OP< DynaRec, TraceEnabled, false >();
		}

	#ifdef DAEDALUS_ENABLE_DYNAREC
		if( TraceEnabled && (gCPUState.StuffToDo != CPU_CHANGE_CORE) )
		{
			if(gTraceRecorder.IsTraceActive())
			{
				//DBGConsole_Msg( 0, "Aborting tracing of [R%08x] - StuffToDo is %08x", gTraceRecorder.GetStartTraceAddress(), gCPUState.StuffToDo );

				//u32 start_address( gTraceRecorder.GetStartTraceAddress() );
				//gAbortedTraceReasons[ start_address ] = gCPUState.StuffToDo;
			}
			gTraceRecorder.AbortTrace();		// Abort any traces that were terminated through an interrupt etc
			CPU_SelectCore();
		}
	#endif
		
		//
		// Handle whatever it was that cause us to stop
		//
		if (gCPUState.StuffToDo & CPU_CHECK_INTERRUPTS)
		{
			R4300_Handle_Interrupt();
			CPU_ClearJob( CPU_CHECK_INTERRUPTS );
		}
		else if (gCPUState.StuffToDo & CPU_CHECK_EXCEPTIONS)
		{
			R4300_Handle_Exception();
			CPU_ClearJob( CPU_CHECK_EXCEPTIONS );
		}
		else if (gCPUState.StuffToDo & CPU_STOP_RUNNING)
		{
			CPU_ClearJob( CPU_STOP_RUNNING );
			gCPURunning = false;
		}
		else if (gCPUState.StuffToDo & CPU_CHANGE_CORE)
		{
			// Break out of this loop. The new core is selected automatically
			CPU_ClearJob( CPU_CHANGE_CORE );
			break;
		}
#ifdef DAEDALUS_DC
		else if (gCPUState.StuffToDo & CPU_PI_WAIT)
		{
			// ici et pas dans l'ecriture du registre : le compteur de la boucle rapide est a jour
			CPU_ClearJob( CPU_PI_WAIT );
			CPU_AddEvent( 1000, CPU_EVENT_PI );
		}
		else if (gCPUState.StuffToDo & CPU_FRONT)
		{
			CPU_ClearJob( CPU_FRONT );
			Front_Service();	// peut relancer le jeu ou recharger un etat
			gNextVIUs = 0;
			CPU_SelectCore();
			break;
		}
#endif
	}
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_ClearEventList()
{
	while ( gpFirstCPUEvent != NULL )
	{
		CPUEvent * p_victim( gpFirstCPUEvent );

		gpFirstCPUEvent = p_victim->pNext;
		delete p_victim;
	}

	while( gpCPUEventPool != NULL )
	{
		CPUEvent * p_victim( gpCPUEventPool );

		gpCPUEventPool = gpCPUEventPool->pNext;
		delete p_victim;
	}
}

//*****************************************************************************
//
//*****************************************************************************
void CPU_AddEvent( u32 count, ECPUEventType event )
{
	if (count == 0)
	{
//		DBGConsole_Msg(0, "CPU: Attempt to add event with 0 time");
		return;
	}

	// Insert event at Count cycles into list
	CPUEvent * pNewEvent = gpCPUEventPool;
	if (pNewEvent)
	{
		gpCPUEventPool = pNewEvent->pNext;
	}
	else
	{
		pNewEvent = new CPUEvent;
		// Handle failures?
		if (pNewEvent == NULL)
			return;
	}

	pNewEvent->mCount = count;
	pNewEvent->mEventType = event;
	

	CPUEvent * pCheckEvent = gpFirstCPUEvent;
	CPUEvent * pPrev = NULL;

	while (pCheckEvent != NULL &&
		   pNewEvent->mCount > pCheckEvent->mCount)
	{
		// Decrease time by time waiter for this event
		pNewEvent->mCount -= pCheckEvent->mCount;

		// Check the next event
		pPrev = pCheckEvent;
		pCheckEvent = pCheckEvent->pNext;
	}

	// pCheckEvent points to an event that occurs AFTER us, so we need to update it:
	if (pCheckEvent != NULL)
	{
		pCheckEvent->mCount -= pNewEvent->mCount;

		// Link into this list
		pNewEvent->pPrev = pCheckEvent->pPrev;
		pNewEvent->pNext = pCheckEvent;

		if (pNewEvent->pPrev != NULL)
			pNewEvent->pPrev->pNext = pNewEvent;
		else
			gpFirstCPUEvent = pNewEvent;
		
		pNewEvent->pNext->pPrev = pNewEvent;
	}
	else if (pPrev != NULL)
	{
		// We've been inserted at the end of the list: Insert us after pPrev
		pNewEvent->pPrev = pPrev;
		pNewEvent->pNext = NULL;

		pNewEvent->pPrev->pNext = pNewEvent;
	}
	else
	{
		// We must be the first event in the list
		pNewEvent->pPrev = NULL;
		pNewEvent->pNext = NULL;
		gpFirstCPUEvent = pNewEvent;
	}
}

//*****************************************************************************
// Remove the event from the head of the event list, and place in the pool queue
// Ignores count of item being removed!
//*****************************************************************************
void CPU_RemoveHeadEvent()
{
	if (gpFirstCPUEvent != NULL)
	{
		CPUEvent * pEvent = gpFirstCPUEvent;

		if (pEvent->pNext != NULL)
			pEvent->pNext->pPrev = NULL;

		gpFirstCPUEvent = pEvent->pNext;

		// Add to head of pool:
		pEvent->pNext = gpCPUEventPool;
		gpCPUEventPool = pEvent;
	}
}

//*****************************************************************************
//
//*****************************************************************************
CPUEvent* CPU_GetVideoInterruptEvent()
{
	CPUEvent* p;
	for(p = gpFirstCPUEvent; p != NULL; p = p->pNext)
	{
		if(p->mEventType == CPU_EVENT_VBL)
			return p;
	}

	return NULL;
}

//*****************************************************************************
//
//*****************************************************************************
void	CPU_SetTvFrequency( f32 frequency )
{
	gTvRefreshFrequency = 1.0f / frequency;
}

//*****************************************************************************
//	Return true if the CPU is running
//*****************************************************************************
bool	CPU_IsRunning()
{
	return gCPURunning;
}

//*****************************************************************************
//	Get the current sync
//*****************************************************************************
f32	CPU_GetSync()
{
	return gTvRefreshFrequency / gCurrentRate;
}

//*****************************************************************************
//	Return the total number of vi interrupts
//*****************************************************************************
u32	CPU_GetVerticalInterruptCount()
{
	return gVerticalInterrupts;
}

#ifdef DC_HWLOG
// Histogramme des acces materiels (lectures / ecritures) pour le diagnostic
static u32 sHwA[64], sHwN[64], sHwV[64]; static u8 sHwW[64]; static u32 sHwLastVi;
void HwLog( u32 a, u32 v )
{
	u8 w = v != 0;
#ifdef DC_HWLOGVI
	if( gVerticalInterrupts >= DC_HWLOGVI ) { static u32 sNn; if( sNn++ < 3000 && ( a & 0xFFF00000 ) != 0xA4400000 ) dbgio_printf( "HA %c %08lx v=%08lx pc=%08x vi=%lu\n", w ? 'W' : 'R', a, v, (unsigned)gCPUState.CurrentPC, gVerticalInterrupts ); }
#endif
	int i;
	for( i = 0; i < 64; i++ ) if( sHwN[i] && sHwA[i] == a && sHwW[i] == w ) break;
	if( i == 64 ) for( i = 0; i < 64; i++ ) if( !sHwN[i] ) { sHwA[i] = a; sHwW[i] = w; break; }
	if( i < 64 ) { sHwN[i]++; sHwV[i] = v; }
	if( gVerticalInterrupts - sHwLastVi >= 100 )
	{
		sHwLastVi = gVerticalInterrupts;
		dbgio_printf( "HW vi=%lu pc=%08x\n", gVerticalInterrupts, (unsigned)gCPUState.CurrentPC );
		for( int k = 0; k < 64; k++ ) if( sHwN[k] ) dbgio_printf( "  %c %08lx x%lu v=%08lx\n", sHwW[k] ? 'W' : 'R', sHwA[k], sHwN[k], sHwV[k] );
		memset( sHwN, 0, sizeof( sHwN ) );
	}
}
#endif
