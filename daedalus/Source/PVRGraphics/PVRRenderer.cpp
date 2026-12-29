#ifndef DC_DUMPN
#define DC_DUMPN 2
#endif
#include <stdlib.h>
#include <assert.h>
#include "stdafx.h"
#include "../Core/DiagDC.h"
#ifdef DC_GFXPROF
#include <arch/timer.h>
extern u64 gGfxProfNs[8]; extern u32 gGfxProfDepth;
struct GfxProfAlways { int k; u64 t; GfxProfAlways( int kk ) : k( kk ) { t = timer_ns_gettime64(); } ~GfxProfAlways() { gGfxProfNs[k] += timer_ns_gettime64() - t; } };
extern u32 gGfxProfCnt[8];
struct GfxProfScope { int k; u64 t; GfxProfScope( int kk ) : k( kk ) { t = gGfxProfDepth++ ? 0 : timer_ns_gettime64(); } ~GfxProfScope() { if( !--gGfxProfDepth ) gGfxProfNs[k] += timer_ns_gettime64() - t; else if( t ) {} } };
#endif

#include "Core/FrontDC.h"
#include "Core/CPU.h"
#include "ultra_gbi.h"
#include "PVRRenderer.h"
#include "RDP.h"

enum CycleType
{
	CYCLE_1CYCLE = 0,		// Please keep in this order - matches RDP
	CYCLE_2CYCLE,
	CYCLE_COPY,
	CYCLE_FILL,
};

PVRRenderer::PVRRenderer():
	m_dwAlphaRef(0),
	m_fScX0(0), m_fScY0(0), m_fScX1(640), m_fScY1(480),
	m_fScreenMultX(2.0f),
	m_fScreenMultY(2.0f),

	m_dwProjectionTop(0),
	m_dwModelViewTop(0),
	m_bForcedMVP(false),

	m_bTextureEnable(FALSE),
	m_bLightingEnable(FALSE),

	m_dwNumLights(0),

	m_bAlphaTestEnable(FALSE),
	m_bAlphaBlendEnable(FALSE),

	m_bZBuffer(FALSE),

	m_bCullFront(FALSE),
	m_bCullBack(TRUE),

	mSmooth(true),
	mSmoothShade(true),
	
	m_fFogMult(0.0f),			// * 0 + 0 = 0
	m_fFogOffset(0.0f),
	m_bFogEnable(FALSE),
	m_dwFogColor(0x00FFFFFF),
	
    m_lpsTexture( NULL ),

    m_fTileWidth(32.0f),
	m_fTileHeight(32.0f),
	m_fTexWidth(32.0f),
	m_fTexHeight(32.0f),
	m_fInvTileWidth(1/32.0f),
	m_fInvTileHeight(1/32.0f),
	m_fInvTexWidth(1/32.0f),
	m_fInvTexHeight(1/32.0f),

	m_bTextureGen(FALSE),
	m_dwTexFilter(PVR_FILTER_BILINEAR),
	
	m_dwUVClamp(0),
	m_dwUVFlip(0),

	m_dwNumVertices(0),
	m_pVertexBufferPtr(&m_pVertexBuffer[0]),
	m_pPTBufferPtr(&m_pPTBuffer[0]),
	m_bPunch(false),
	m_bHwFog(false),
	m_bRttTex(false), m_fRttOffU(0), m_fRttOffV(0)
{
    mAmbientColour = tColorF( 1.0f, 1.0f, 1.0f, 1.0f );
}

PVRRenderer::~PVRRenderer()
{
}

//*****************************************************************************
// Creator function for singleton
//*****************************************************************************
template<> bool CSingleton< PVRRenderer >::Create()
{
	DAEDALUS_ASSERT_Q(mpInstance == NULL);

	mpInstance = new PVRRenderer();
	if (!mpInstance)
	{
		return false;
	}

	return true;
}

//*****************************************************************************
//
//*****************************************************************************
static u32 sRectOrder = 0, sTris3D = 0;
// Bande opaque remplie par-dessus la 3D (cinema de Mario Kart, separations) : elle doit cacher aussi
// ce qui est en listes PT et TR, dessinees apres la liste opaque. Elle passe donc en liste TR, qui suit
// l'ordre d'envoi, et tout ce qui vient ensuite sans Z aussi.
static bool sBand = false;
static bool sPreLayer = false;	// sans Z-buffer, avant toute 3D : derriere, dans l'ordre


//*****************************************************************************
// Image N64 conservee (Pokemon Stadium) : certains ecrans ne redessinent a
// chaque image que ce qui bouge, le reste reste dans le tampon N64 (deux
// tampons alternes). Chaque image est rendue dans une texture 640x480 ; quand
// le jeu redessine dans le meme tampon, cette texture sert de fond. Une petite
// scene affiche ensuite l'image a l'ecran.
//*****************************************************************************
bool gKeepFrame = false;		// regle par jeu (dc_main / Emu)
static pvr_ptr_t sKeepTex[3] = { NULL, NULL, NULL };
static u32 sKeepSlotAddr[2] = { 0, 0 };
static int sKeepSlotTex[2] = { -1, -1 };
static int sKeepTarget = -1;
static u32 sKeepFrameAddr = 0;
static bool sKeepBgPending = false, sKeepActive = false;

static bool KeepAlloc()
{
	for( int k = 0; k < 3; k++ )
		if( !sKeepTex[k] && !( sKeepTex[k] = pvr_mem_malloc( 640 * 480 * 2 ) ) ) return false;
	return true;
}

static void KeepQuad( pvr_ptr_t tex, pvr_list_t list )
{
	pvr_poly_cxt_t cxt;
	pvr_poly_hdr_t bh;
	pvr_poly_cxt_txr( &cxt, list, PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED | PVR_TXRFMT_X32_STRIDE, 1024, 512, tex, PVR_FILTER_NONE );
	cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
	cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
	cxt.gen.culling = PVR_CULLING_NONE;
	cxt.txr.env = PVR_TXRENV_REPLACE;
	pvr_poly_compile( &bh, &cxt );
	pvr_prim( &bh, sizeof( bh ) );
	const f32 U1 = 640.0f / 1024.0f, V1 = 480.0f / 512.0f;
	const f32 X[4] = { 0, 0, 640, 640 }, Y[4] = { 480, 0, 480, 0 }, U[4] = { 0, 0, U1, U1 }, V[4] = { V1, 0, V1, 0 };
	pvr_vertex_t q;
	for( int k = 0; k < 4; k++ )
	{
		q.flags = k == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
		q.x = X[k]; q.y = Y[k]; q.z = 0.00000001f; q.u = U[k]; q.v = V[k];
		q.argb = 0xffffffff; q.oargb = 0;
		pvr_prim( &q, sizeof( q ) );
	}
}

static bool KeepLookup( u32 a, pvr_ptr_t & tex, u32 & base )
{
	if( !gKeepFrame ) return false;
	for( int s = 0; s < 2; s++ )
		if( sKeepSlotAddr[s] && sKeepSlotTex[s] >= 0 && a >= sKeepSlotAddr[s] && a < sKeepSlotAddr[s] + 640 * 480 * 2 )
		{ tex = sKeepTex[ sKeepSlotTex[s] ]; base = sKeepSlotAddr[s]; return true; }
	return false;
}

// Debut de l'image : rendu dans une texture libre
static bool KeepBegin()
{
	sKeepActive = false;
	if( !gKeepFrame || gFrontRequest != FRONT_NONE || !KeepAlloc() ) return false;
	int t = -1;
	for( int k = 0; k < 3 && t < 0; k++ )
		if( k != sKeepSlotTex[0] && k != sKeepSlotTex[1] ) t = k;
	if( t < 0 ) return false;
	sKeepTarget = t;
	pvr_txr_set_stride( 640 );
	pvr_scene_begin_rtt( sKeepTex[t], 640, 480, 640 );
	sKeepActive = true;
	sKeepBgPending = true;
	sKeepFrameAddr = 0;
	return true;
}

// Le jeu choisit son tampon d'affichage : l'ancien contenu de ce tampon en fond
void PVRRenderer::KeepFrameCImg( u32 addr )
{
	if( !sKeepActive || !sKeepBgPending ) return;
	sKeepBgPending = false;
	sKeepFrameAddr = addr;
	for( int s = 0; s < 2; s++ )
		if( sKeepSlotAddr[s] == addr && sKeepSlotTex[s] >= 0 )
			KeepQuad( sKeepTex[ sKeepSlotTex[s] ], PVR_LIST_OP_POLY );
}

// Fin de l'image : la texture devient le contenu de ce tampon, puis affichage
static void KeepEnd()
{
	if( !sKeepActive ) return;
	sKeepActive = false;
	int s = -1;
	for( int k = 0; k < 2; k++ ) if( sKeepSlotAddr[k] == sKeepFrameAddr ) s = k;
	static u32 sAge[2] = { 0, 0 }, sClock = 0;
	if( s < 0 ) s = sAge[0] <= sAge[1] ? 0 : 1;	// le plus ancien
	sAge[s] = ++sClock;
	sKeepSlotAddr[s] = sKeepFrameAddr;
	sKeepSlotTex[s] = sKeepTarget;
	// Affichage
	{ DIAG( DG_PVR ); pvr_wait_ready(); }
	pvr_scene_begin();
	pvr_list_begin( PVR_LIST_OP_POLY );
	KeepQuad( sKeepTex[ sKeepTarget ], PVR_LIST_OP_POLY );
	pvr_list_finish();
	pvr_list_begin( PVR_LIST_TR_POLY );
	Front_Overlay();
	pvr_list_finish();
	pvr_scene_finish();
}

void PVRRenderer::BeginScene()
{
	sRectOrder = 0; sTris3D = 0; sBand = false;
    // Szene beginnen
    extern u32 gStatWaitUs; u64 t0 = timer_us_gettime64();
    { DIAG( DG_PVR ); pvr_wait_ready(); }
    gStatWaitUs += u32( timer_us_gettime64() - t0 );
	// Menu demande : cette image va dans une texture, elle servira de fond
	if( KeepBegin() ) {}
	else if( gFrontRequest == FRONT_WAIT_PICTURE && gFrontPicture )
	{
		pvr_scene_begin_rtt( (pvr_ptr_t)gFrontPicture, 640, 480, 1024 );
		gFrontPictureOk = true;
	}
	else
		pvr_scene_begin();

	// VertexBuffer für transparente Vertices zurücksetzen
	m_pVertexBufferPtr = &m_pVertexBuffer[0];

    // Liste mit nicht-transparenten Polygonen beginnen
    pvr_list_begin( PVR_LIST_OP_POLY );
}

//*****************************************************************************
//
//*****************************************************************************
static u32 sRttAddr = 0;	// image cachee rendue en 3D cette image (voir RenderRtt)
void PVRRenderer::EndScene()
{
    // Liste mit nicht-transparenten Polygonen abschließen
    pvr_list_finish();

	// Decoupe alpha (punch-through) : test alpha materiel, Z ecrit, sans tri
	if( m_pPTBufferPtr != m_pPTBuffer )
	{
		pvr_list_begin( PVR_LIST_PT_POLY );
		sq_cpy( (void *)PVR_TA_INPUT, (void *)m_pPTBuffer, m_pPTBufferPtr - m_pPTBuffer );
		pvr_list_finish();
	}

	// Liste mit transparenten Polygonen rendern
    pvr_list_begin(PVR_LIST_TR_POLY);
#ifdef DC_GFXPROF
	{ static u64 sNs; static u32 sB, sLast; u64 t0 = timer_ns_gettime64();
	sq_cpy((void *)PVR_TA_INPUT, (void *)m_pVertexBuffer, m_pVertexBufferPtr - m_pVertexBuffer);
	sNs += timer_ns_gettime64() - t0; sB += m_pVertexBufferPtr - m_pVertexBuffer;
	extern u32 CPU_GetVerticalInterruptCount(); u32 vi = CPU_GetVerticalInterruptCount();
	if( vi - sLast >= 50 ) { dbgio_printf( "SQCPY %lums %luKo\n", (unsigned long)( sNs / 1000000 ), (unsigned long)( sB >> 10 ) ); sNs = 0; sB = 0; sLast = vi; } }
#else
	sq_cpy((void *)PVR_TA_INPUT, (void *)m_pVertexBuffer, m_pVertexBufferPtr - m_pVertexBuffer);
#endif
	if( gFrontRequest == FRONT_NONE && !sKeepActive ) Front_Overlay();
    pvr_list_finish();
    
    // Szene abschließen
    // Couleur du brouillard (une seule par image, comme le RDP dans la pratique)
    pvr_fog_vertex_color( ( ( m_dwFogColor >> 16 ) & 255 ) / 255.0f, ( ( m_dwFogColor >> 8 ) & 255 ) / 255.0f, ( m_dwFogColor & 255 ) / 255.0f );
    pvr_scene_finish();
    KeepEnd();
    RenderRtt();
	if( gFrontRequest == FRONT_WAIT_PICTURE ) { gFrontRequest = FRONT_READY; CPU_AddJob( CPU_FRONT ); }
}

void PVRRenderer::Reset()
{
    // Matrizzen zurücksetzen
    ResetMatrices();

    // Polygonspeicher zurücksetzen
	m_dwNumVertices = 0;
	m_pVertexBufferPtr = &m_pVertexBuffer[0];
	m_pPTBufferPtr = &m_pPTBuffer[0];

	// RenderState zurücksetzen
	m_bAlphaBlendEnable = FALSE;
	m_bAlphaTestEnable = FALSE;
}

//*****************************************************************************
//
//*****************************************************************************
void PVRRenderer::SetTexture( u32 index,
							CTexture* lpsTexture,
							s32  nTileLeft, s32 nTileTop,
							u32 dwTileWidth, u32 dwTileHeight )
{
    // Nur Texturen für die erste Texture-Stage annehmen
    if(index != 0)
        return;
        
    //lpsTexture = NULL; - For wireframe
	if (m_lpsTexture != lpsTexture || m_bRttTex)
	{
		m_bRttTex = false;
		const bool same = m_lpsTexture == lpsTexture;
		// Dereference the previous texture
		if ( m_lpsTexture && !same )
		{
			m_lpsTexture->Release();
			m_lpsTexture = NULL;
		}

		m_lpsTexture = lpsTexture;

		if ( m_lpsTexture )
		{
			if( !same ) m_lpsTexture->AddRef();

			m_fTileWidth = (float)dwTileWidth;
			m_fTileHeight = (float)dwTileHeight;

			// Update the bogus scale parameters
			m_fTexLeft = (float)nTileLeft;
			m_fTexTop  = (float)nTileTop;

			m_fTexWidth = (float)m_lpsTexture->GetWidth();
			m_fTexHeight = (float)m_lpsTexture->GetHeight();

			m_fInvTileWidth = 1.0f / m_fTileWidth;
			m_fInvTileHeight = 1.0f / m_fTileHeight;
			m_fInvTexWidth = 1.0f / m_fTexWidth;
			m_fInvTexHeight = 1.0f / m_fTexHeight;
		}
	}
}

void PVRRenderer::SetTextureScale(float fScaleX, float fScaleY)
{
    m_fTexScaleX = fScaleX;
	m_fTexScaleY = fScaleY;
}

// Generate texture coords?
void PVRRenderer::SetTextureGen(bool bTextureGen)
{
    m_bTextureGen = bTextureGen;
}

void PVRRenderer::SetAddressMode( u32 index, ETextureAddressMode mode_u, ETextureAddressMode mode_v )
{
    // Bei TAM_WRAP darf weder m_dwUVClamp noch m_dwUVFlip gesetzt sein
    if(mode_u == TAM_WRAP)
    {
        m_dwUVClamp = m_dwUVClamp &(~PVR_UVCLAMP_U);
        m_dwUVFlip = m_dwUVFlip &(~PVR_UVFLIP_U);
    }

    // Bei TAM_MIRROR darf nur m_dwUVFlip gesetzt sein
    if(mode_u == TAM_MIRROR)
    {
        m_dwUVClamp = m_dwUVClamp &(~PVR_UVCLAMP_U);
        m_dwUVFlip = m_dwUVFlip | PVR_UVFLIP_U;
    }

    // Bei TAM_CLAMP darf nur m_dwUVClamp gesetzt sein
    if(mode_u == TAM_CLAMP)
    {
        m_dwUVClamp = m_dwUVClamp | PVR_UVCLAMP_U;
        m_dwUVFlip = m_dwUVFlip &(~PVR_UVFLIP_U);
    }
    
    // Bei TAM_WRAP darf weder m_dwUVClamp noch m_dwUVFlip gesetzt sein
    if(mode_v == TAM_WRAP)
    {
        m_dwUVClamp = m_dwUVClamp &(~PVR_UVCLAMP_V);
        m_dwUVFlip = m_dwUVFlip &(~PVR_UVFLIP_V);
    }

    // Bei TAM_MIRROR darf nur m_dwUVFlip gesetzt sein
    if(mode_v == TAM_MIRROR)
    {
        m_dwUVClamp = m_dwUVClamp &(~PVR_UVCLAMP_V);
        m_dwUVFlip = m_dwUVFlip | PVR_UVFLIP_V;
    }

    // Bei TAM_CLAMP darf nur m_dwUVClamp gesetzt sein
    if(mode_v == TAM_CLAMP)
    {
        m_dwUVClamp = m_dwUVClamp | PVR_UVCLAMP_V;
        m_dwUVFlip = m_dwUVFlip &(~PVR_UVFLIP_V);
    }
}

//*****************************************************************************
//
//*****************************************************************************
void PVRRenderer::SetCullMode( bool bCullFront, bool bCullBack )
{
	m_bCullFront = bCullFront;
	m_bCullBack = bCullBack;
}

void PVRRenderer::SetD3DViewport( u32 dwX, u32 dwY, u32 dwWidth, u32 dwHeight )
{
    m_fScreenMultX = (float)dwWidth  / 320.0f;
	m_fScreenMultY = (float)dwHeight / 240.0f;

    m_nVPLeft   = dwX;
	m_nVPTop    = dwY;
	m_nVPWidth  = dwWidth;
	m_nVPHeight = dwHeight;
	m_fVPsx = m_fVPtx = dwWidth * 0.5f; m_fVPsy = m_fVPty = dwHeight * 0.5f;
	m_fScX0 = (f32)dwX; m_fScY0 = (f32)dwY; m_fScX1 = (f32)( dwX + dwWidth ); m_fScY1 = (f32)( dwY + dwHeight );
}

// Init matrix stack to identity matrices
void PVRRenderer::ResetMatrices()
{
    tMatrix mat;

	m_dwProjectionTop = 0;
	m_dwModelViewTop = 0;
	m_mProjection[0] = mat;
	m_mModelView[0] = mat;
	m_bForcedMVP = false;
}

void PVRRenderer::SetProjection(const tMatrix & mat, bool bPush, EMatrixLoadStyle load_style)
{
	// Sur le RSP la projection n'a pas de pile : le bit push est ignore
	m_bForcedMVP = false;
	if (load_style == MATRIX_LOAD)
		m_mProjection[m_dwProjectionTop] = mat;
	else
		m_mProjection[m_dwProjectionTop] = (tMatrix)mat * m_mProjection[m_dwProjectionTop];
}
	
void PVRRenderer::SetWorldView(const tMatrix & mat, bool bPush, EMatrixLoadStyle load_style)
{
    // ModelView
	m_bForcedMVP = false;
	if (bPush)
	{
		if (m_dwModelViewTop >= (DAEDALUS_MATRIX_STACK-1))
			DBGConsole_Msg(0, "Pushing past modelview stack limits!");
		else
			m_dwModelViewTop++;

		// We should store the current projection matrix...
		if (load_style == MATRIX_LOAD)
		{
			// Load projection matrix
			m_mModelView[m_dwModelViewTop] = mat;
		}
		else			// Multiply projection matrix
		{
			m_mModelView[m_dwModelViewTop] = (tMatrix)mat * m_mModelView[m_dwModelViewTop-1];
		}
	}
	else	// NoPush
	{
		if (load_style == MATRIX_LOAD)
		{
			// Load projection matrix
			m_mModelView[m_dwModelViewTop] = mat;
        }
		else
		{
			// Multiply projection matrix
			m_mModelView[m_dwModelViewTop] = (tMatrix)mat * m_mModelView[m_dwModelViewTop];
		}

	}
}

void PVRRenderer::PopProjection()
{
    if (m_dwProjectionTop > 0)
		m_dwProjectionTop--;
	m_bForcedMVP = false;
}

void PVRRenderer::PopWorldView()
{
    if (m_dwModelViewTop > 0)
		m_dwModelViewTop--;
	m_bForcedMVP = false;
}

void PVRRenderer::ForceMatrix( const tMatrix & mat )
{
	m_mForcedMVP = mat;
	m_bForcedMVP = true;
}

// Ecrit une moitie (entiere ou fractionnaire) de deux elements de la MVP, en 16.16
void PVRRenderer::InsertMatrix( u32 where, u32 num )
{
	if( ( where & 3 ) || where > 0x3C ) return;
	if( !m_bForcedMVP )
	{
		m_mForcedMVP = m_mModelView[m_dwModelViewTop] * m_mProjection[m_dwProjectionTop];
		m_bForcedMVP = true;
	}
	const bool frac = where >= 0x20;
	const u32 k = ( frac ? where - 0x20 : where ) >> 1;
	for( u32 e = 0; e < 2; e++ )
	{
		f32 & v = m_mForcedMVP.m[ ( k + e ) >> 2 ][ ( k + e ) & 3 ];
		s32 fx = (s32)floorf( v * 65536.0f );
		const u32 half = e == 0 ? ( num >> 16 ) : ( num & 0xFFFF );
		if( frac )	fx = ( fx & (s32)0xFFFF0000 ) | half;
		else		fx = ( fx & 0xFFFF ) | (s32)( half << 16 );
		v = (f32)fx * ( 1.0f / 65536.0f );
	}
}

//*****************************************************************************
//
//*****************************************************************************
void PVRRenderer::SetAmbientLight( float r, float g, float b )
{
	mAmbientColour.x = r;
	mAmbientColour.y = g;
	mAmbientColour.z = b;
	//mAmbientColour.w = 1.0f;
}

//*****************************************************************************
//
//*****************************************************************************
void PVRRenderer::SetLightCol(u32 dwLight, u32 colour)
{
	mLights[dwLight].Colour.x = (float)((colour >> 24)&0xFF) / 255.0f;
	mLights[dwLight].Colour.y = (float)((colour >> 16)&0xFF) / 255.0f;
	mLights[dwLight].Colour.z = (float)((colour >>  8)&0xFF) / 255.0f;
	mLights[dwLight].Colour.w = 1.0f;	// Ignore light alpha
}

//*****************************************************************************
//
//*****************************************************************************
void PVRRenderer::SetLightDirection(u32 l, float x, float y, float z)
{
	tVector3	normal( x, y, z );
	normal = normal.normalize();

	mLights[l].Direction.x = normal.x;
	mLights[l].Direction.y = normal.y;
	mLights[l].Direction.z = normal.z;
	mLights[l].Padding0 = 0.0f;
}

tColorF PVRRenderer::LightVert(tVector3 & norm)
{
	// Do ambient
	tColorF	result( mAmbientColour );

	for ( s32 l = 0; l < m_dwNumLights; l++ )
	{
		f32 fCosT = norm.dot( &mLights[l].Direction );
		if (fCosT > 0)
		{
			result.x += mLights[l].Colour.x * fCosT;
			result.y += mLights[l].Colour.y * fCosT;
			result.z += mLights[l].Colour.z * fCosT;
		//	result.w += mLights[l].Colour.w * fCosT;
		}
	}

	if( result.x > 1.0f ) result.x = 1.0f;
	if( result.y > 1.0f ) result.y = 1.0f;
	if( result.z > 1.0f ) result.z = 1.0f;
	if( result.w > 1.0f ) result.w = 1.0f;

	return result;
}


void PVRRenderer::InitBlendMode()
{
	/*KOS
    switch ( gRDPOtherMode.cycle_type )
	{
		case CYCLE_COPY:			InitCycleCopy();	break;
		case CYCLE_FILL:			InitCycleFill();	break;
		case CYCLE_1CYCLE:			InitCycle1();		break;
		case CYCLE_2CYCLE:			InitCycle2();		break;
	}*/

	switch ( gRDPOtherMode.text_filt )
	{
		case 0:			//G_TF_POINT:	// 0
			m_dwTexFilter = PVR_FILTER_NEAREST;
			break;
		case 2:			//G_TF_BILERP:	// 2
			m_dwTexFilter = PVR_FILTER_BILINEAR;
			break;
		case 3:			//G_TF_AVERAGE:	// 3?
			m_dwTexFilter = PVR_FILTER_BILINEAR;
			break;
	}

	if( !gFrontFilter ) m_dwTexFilter = PVR_FILTER_NEAREST;

    //
	// I can't think why the hand in mario's menu screen is rendered with an opaque rendermode,
	// and no alpha threshold. We set the alpha reference to 1 to ensure that the transparent pixels
	// don't get rendered. I hope this doesn't fuck anything else up.
	//
	if ( gRDPOtherMode.alpha_compare == 0 )
	{
		if ( gRDPOtherMode.cvg_x_alpha )
			SetAlphaTestEnable(true);
		else
			SetAlphaTestEnable(false);
	}
	else
	{
		// G_AC_THRESHOLD || G_AC_DITHER
		SetAlphaTestEnable(true);
	}

    // Blend-Modes einlesen
	u32 blendmode_1 = u32( gRDPOtherMode._u32[0] & 0xcccc0000 );
	u32 blendmode_2 = u32( gRDPOtherMode._u32[0] & 0x33330000 );

    // Alpha-Blending festlegen
	if ( gRDPOtherMode.cycle_type == CYCLE_FILL )
	{
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == 0 && blendmode_2 == 0 )
	{
        SetAlphaBlendFunc(PVR_BLEND_SRCALPHA, PVR_BLEND_INVSRCALPHA);
        SetAlphaBlendEnable(true);
	}
	else if ( blendmode_1 == BLEND_FOG_ASHADE1 && blendmode_2 == BLEND_OPA2 )
	{
		// c811
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == BLEND_FOG_ASHADE1 && blendmode_2 == BLEND_XLU2 )
	{
		// c810
		SetAlphaBlendFunc(PVR_BLEND_SRCALPHA, PVR_BLEND_INVSRCALPHA);
        SetAlphaBlendEnable(true);
	}
	else if ( blendmode_1 == BLEND_XLU1 && blendmode_2 == BLEND_XLU2 )
	{
		// 0x0050
		SetAlphaBlendFunc(PVR_BLEND_SRCALPHA, PVR_BLEND_INVSRCALPHA);
        SetAlphaBlendEnable(true);
	}
	else if ( blendmode_1 == BLEND_XLU1 && blendmode_2 == BLEND_NOOP2 )
	{
		// 0x0040
		SetAlphaBlendFunc(PVR_BLEND_SRCALPHA, PVR_BLEND_INVSRCALPHA);
        SetAlphaBlendEnable(true);
	}
	else if ( blendmode_1 == BLEND_XLU1 && blendmode_2 == BLEND_ADD2 )
	{
		// 0x005n
		// XXXX
		/*KOS
		SetAlphaBlendFunc(PVR_BLEND_SRCCOLOR, PVR_BLEND_DSTCOLOR);
        SetAlphaBlendEnable(true);
        */
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == BLEND_OPA1 && blendmode_2 == BLEND_OPA2 )
	{
		// 0x0055
		// Would have thoughts this was SRCALPHA/DSTALPHA, but apparently not
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == BLEND_OPA1 && blendmode_2 == BLEND_NOOP2 )
	{
		// 0x0044
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == BLEND_PASS1 && blendmode_2 == BLEND_PASS2 )
	{
		// 0x0f0a
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == BLEND_PASS1 && blendmode_2 == BLEND_XLU2 )
	{
		// 0x0c18
		SetAlphaBlendFunc(PVR_BLEND_SRCALPHA, PVR_BLEND_INVSRCALPHA);
        SetAlphaBlendEnable(true);
	}
	else if ( blendmode_1 == BLEND_PASS1 && blendmode_2 == BLEND_OPA2 )
	{
		// 0x0c19
        SetAlphaBlendEnable(false);
	}
	else if ( blendmode_1 == BLEND_MEM1 && blendmode_2 == BLEND_MEM2 )
	{
		// 0x5f50
        SetAlphaBlendEnable(false);
	}
	else if ( !gRDPOtherMode.force_bl )
	{
		// Sans force_bl, le RDP ne melange qu'aux bords (anticrenelage) : surface opaque
		// (ex. 0xc411 : brouillard + AA opaque, personnages de Smash Bros.)
        SetAlphaBlendEnable(false);
	}
	else
	{
		SetAlphaBlendFunc(PVR_BLEND_SRCALPHA, PVR_BLEND_INVSRCALPHA);
        SetAlphaBlendEnable(true);
	}
}

//*****************************************************************************
// Combinateur RDP : on evalue (A-B)*C+D pour texture et shade valant 0 puis 1.
// Le resultat etant lineaire en chacun, on obtient directement les facteurs du
// PowerVR : couleur = texture * argb + oargb.
//*****************************************************************************
static inline f32 CombIn( u32 sel, int ch, f32 comb, f32 t, f32 sh, const f32 * prim, const f32 * env, f32 one, f32 other )
{
	switch( sel )
	{
	case 0: return comb;
	case 1: case 2: return t;
	case 3: return prim[ch];
	case 4: return sh;
	case 5: return env[ch];
	case 6: return one;
	}
	return other;
}

// Cache du combineur : le calcul ne depend que du mux, des couleurs prim/env,
// du type de cycle et de la presence d'une texture
// Lignes de cache separees : la cle (une ligne) suffit a changer de reglage, les constantes ne sont lues qu'au dessin
struct CombCacheEntry { u32 m0, m1, prim, env, flags; bool valid, texAlpha, useOffset, useTexture; int combine; u32 pad; s32 k[16]; };
static CombCacheEntry sCombCache[ 64 ] __attribute__((aligned(32)));
#define kMul0	mK
#define kMul1	( mK + 4 )
#define kOfs0	( mK + 8 )
#define kOfs1	( mK + 12 )

void PVRRenderer::UpdateCombiner()
{
	const bool useTex = m_bTextureEnable && m_lpsTexture != NULL;
	const u32 flags = ( useTex ? 1 : 0 ) | ( (u32)gRDPOtherMode.cycle_type << 1 );
	u32 h = ( gRDPMux.cmd0 ^ ( gRDPMux.cmd1 * 7 ) ^ ( m_dwPrimitiveColor * 13 ) ^ ( m_dwEnvColor * 31 ) ^ flags );
	// Rien n'a change depuis la derniere fois
	static CombCacheEntry * sLast = NULL;
	if( sLast && sLast->m0 == gRDPMux.cmd0 && sLast->m1 == gRDPMux.cmd1 && sLast->prim == m_dwPrimitiveColor && sLast->env == m_dwEnvColor && sLast->flags == flags ) return;
	CombCacheEntry & e = sCombCache[ ( h ^ ( h >> 6 ) ^ ( h >> 12 ) ^ ( h >> 18 ) ^ ( h >> 24 ) ) & 63 ];
	if( e.valid && e.m0 == gRDPMux.cmd0 && e.m1 == gRDPMux.cmd1 && e.prim == m_dwPrimitiveColor && e.env == m_dwEnvColor && e.flags == flags )
	{
		mTexAlpha = e.texAlpha; mUseOffset = e.useOffset; mUseTexture = e.useTexture; mCombine = e.combine;
		mK = e.k;
		sLast = &e;
		return;
	}
	mK = e.k;
	UpdateCombinerFull();
	sLast = &e;
	e.valid = true; e.m0 = gRDPMux.cmd0; e.m1 = gRDPMux.cmd1; e.prim = m_dwPrimitiveColor; e.env = m_dwEnvColor; e.flags = flags;
	e.texAlpha = mTexAlpha; e.useOffset = mUseOffset; e.useTexture = mUseTexture; e.combine = mCombine;
}

void PVRRenderer::UpdateCombinerFull()
{
	mTexAlpha = true; mUseOffset = false;
	mUseTexture = m_bTextureEnable && m_lpsTexture != NULL;

	if( gRDPOtherMode.cycle_type == CYCLE_FILL )	{ mCombine = CMB_RAW; return; }
	if( gRDPOtherMode.cycle_type == CYCLE_COPY )	{ mCombine = CMB_RAW; return; }

	const u32 m0 = gRDPMux.cmd0, m1 = gRDPMux.cmd1;
	const int cycles = gRDPOtherMode.cycle_type == CYCLE_2CYCLE ? 2 : 1;

	// (TEXEL - SHADE) * TEXEL_ALPHA + SHADE : melange par l'alpha de la texture
	if( mUseTexture && ( ( m0 >> 20 ) & 15 ) == 1 && ( m1 >> 28 ) == 4 && ( ( m0 >> 15 ) & 31 ) == 8 && ( ( m1 >> 15 ) & 7 ) == 4 )
	{
		mCombine = CMB_DECALALPHA;
		return;
	}

	f32 prim[4], env[4];
	for( int c = 0; c < 4; c++ )
	{
		static const int shift[4] = { 16, 8, 0, 24 };
		prim[c] = (f32)( ( m_dwPrimitiveColor >> shift[c] ) & 255 ) * ( 1.0f / 255.0f );
		env[c] = (f32)( ( m_dwEnvColor >> shift[c] ) & 255 ) * ( 1.0f / 255.0f );
	}

	f32 out[2][2][4];		// [texture][shade][canal]
	for( int t = 0; t < 2; t++ ) for( int sh = 0; sh < 2; sh++ )
	{
		f32 cv[4] = { 0, 0, 0, 0 };
		const f32 ft = (f32)t, fs = (f32)sh;
		for( int k = 0; k < cycles; k++ )
		{
			const u32 ca = k ? ( m0 >> 5 ) & 15 : ( m0 >> 20 ) & 15, cb = k ? ( m1 >> 24 ) & 15 : ( m1 >> 28 ) & 15;
			const u32 cc = k ? m0 & 31 : ( m0 >> 15 ) & 31, cd = k ? ( m1 >> 6 ) & 7 : ( m1 >> 15 ) & 7;
			const u32 aa = k ? ( m1 >> 21 ) & 7 : ( m0 >> 12 ) & 7, ab = k ? ( m1 >> 3 ) & 7 : ( m1 >> 12 ) & 7;
			const u32 ac = k ? ( m1 >> 18 ) & 7 : ( m0 >> 9 ) & 7, ad = k ? m1 & 7 : ( m1 >> 9 ) & 7;
			f32 n[4];
			for( int c = 0; c < 3; c++ )
			{
				f32 a = CombIn( ca, c, cv[c], ft, fs, prim, env, 1.0f, 0.0f );
				// Texture de detail (TEX0 - TEX1) : une seule texture ici, TEX1 vaut sa
				// valeur moyenne, le grain de TEX0 reste visible (sol de Pokemon Stadium)
				f32 b = ( ca == 1 && cb == 2 ) ? 0.5f : CombIn( cb, c, cv[c], ft, fs, prim, env, 0.0f, 0.0f );
				f32 d = CombIn( cd, c, cv[c], ft, fs, prim, env, 1.0f, 0.0f );
				f32 m;
				if( cc < 6 ) m = CombIn( cc, c, cv[c], ft, fs, prim, env, 0.0f, 0.0f );
				else if( cc >= 7 && cc <= 12 ) m = CombIn( cc - 7, 3, cv[3], ft, fs, prim, env, 0.0f, 0.0f );
				else m = 0.0f;
				n[c] = ( a - b ) * m + d;
			}
			f32 a = CombIn( aa, 3, cv[3], ft, fs, prim, env, 1.0f, 0.0f );
			f32 b = CombIn( ab, 3, cv[3], ft, fs, prim, env, 1.0f, 0.0f );
			f32 d = CombIn( ad, 3, cv[3], ft, fs, prim, env, 1.0f, 0.0f );
			f32 m = ( ac >= 1 && ac <= 5 ) ? CombIn( ac, 3, 0.0f, ft, fs, prim, env, 0.0f, 0.0f ) : 0.0f;
			n[3] = ( a - b ) * m + d;
			for( int c = 0; c < 4; c++ ) cv[c] = n[c];
		}
		for( int c = 0; c < 4; c++ ) out[t][sh][c] = cv[c];
	}

	bool ofs = false, mul = false, plain = true, shade = true;
	for( int c = 0; c < 4; c++ )
	{
		if( !mUseTexture )
		{
			// Sans texture : tout dans la couleur de base
			kMul0[c] = (s32)( out[1][0][c] * 256.0f );
			kMul1[c] = (s32)( ( out[1][1][c] - out[1][0][c] ) * 256.0f );
			kOfs0[c] = kOfs1[c] = 0;
		}
		else
		{
			f32 o0 = out[0][0][c], o1 = out[0][1][c] - o0;
			f32 u0 = out[1][0][c] - out[0][0][c], u1 = out[1][1][c] - out[0][1][c] - u0;
			kOfs0[c] = (s32)( o0 * 256.0f ); kOfs1[c] = (s32)( o1 * 256.0f );
			kMul0[c] = (s32)( u0 * 256.0f ); kMul1[c] = (s32)( u1 * 256.0f );
		}
		if( c < 3 && ( kOfs0[c] | kOfs1[c] ) ) ofs = true;
		if( c < 3 && ( kMul0[c] | kMul1[c] ) ) mul = true;
		if( kMul0[c] != 0 || kMul1[c] != 256 ) plain = false;
	}
	if( mUseTexture )
	{
		if( !( kMul0[3] | kMul1[3] ) )		// l'alpha ne depend pas de la texture
		{
			mTexAlpha = false;
			kMul0[3] = kOfs0[3]; kMul1[3] = kOfs1[3];
			plain = false;
		}
		if( !mul && !mTexAlpha )			// texture inutile
		{
			mUseTexture = false;
			for( int c = 0; c < 3; c++ ) { kMul0[c] = kOfs0[c]; kMul1[c] = kOfs1[c]; }
			ofs = false;
		}
	}
	mUseOffset = ofs;
	mCombine = plain && !ofs ? CMB_MODULATE : CMB_GENERAL;
}

static inline u32 CombPack( const s32 * k0, const s32 * k1, u32 col, bool alpha )
{
	s32 r = k0[0] * 255 + k1[0] * (s32)( ( col >> 16 ) & 255 );
	s32 g = k0[1] * 255 + k1[1] * (s32)( ( col >> 8 ) & 255 );
	s32 b = k0[2] * 255 + k1[2] * (s32)( col & 255 );
	s32 a = alpha ? k0[3] * 255 + k1[3] * (s32)( col >> 24 ) : 0;
	r >>= 8; g >>= 8; b >>= 8; a >>= 8;
	if( (u32)r > 255 ) r = r < 0 ? 0 : 255;
	if( (u32)g > 255 ) g = g < 0 ? 0 : 255;
	if( (u32)b > 255 ) b = b < 0 ? 0 : 255;
	if( (u32)a > 255 ) a = a < 0 ? 0 : 255;
	return ( a << 24 ) | ( r << 16 ) | ( g << 8 ) | b;
}

u32 PVRRenderer::VertexAlphaOut( const N64VERTEX & v ) const
{
	u32 a = v.dcDiffuse >> 24;
	if( mCombine == CMB_GENERAL )
	{
		s32 r = ( kMul0[3] * 255 + kMul1[3] * (s32)a ) >> 8;
		a = r < 0 ? 0 : r > 255 ? 255 : r;
	}
	return a;
}

inline void PVRRenderer::WriteVertex( pvr_vertex_t * d, const N64VERTEX * v, u32 flags )
{
	d->flags = flags;
	d->x = v->pos.x;
	d->y = v->pos.y;
	d->z = v->rhw;
	d->u = v->tu;
	d->v = v->tv;
	if( mCombine == CMB_GENERAL )
	{
		d->argb = CombPack( kMul0, kMul1, v->dcDiffuse, true );
		d->oargb = mUseOffset ? CombPack( kOfs0, kOfs1, v->dcDiffuse, false ) : 0;
	}
	else
	{
		d->argb = v->dcDiffuse;
		d->oargb = 0;
	}	if( m_bHwFog )
	{
		f32 f = v->pos.z * m_fFogMult + m_fFogOffset;
		u32 a = v->pos.z > 1.0e8f || f <= 0.0f ? 0 : f >= 255.0f ? 255 : (u32)f;
		d->oargb = ( d->oargb & 0x00FFFFFF ) | ( a << 24 );
	}
}

void PVRRenderer::RecompileHeader()
{
#ifdef DC_GFXPROF
	GfxProfAlways _gpa( 4 ); gGfxProfCnt[4]++;
#endif
    // Alpha-Blending bzw. Alpha-Test-Status aktualisieren
    InitBlendMode();
    UpdateCombiner();
    // Evtl. Alpha-Blending behandeln
    u32 list = PVR_LIST_OP_POLY;
    // Couverture tiree de l'alpha de la texture (TEX_EDGE : feuillages, grilles) sans
    // melange : liste punch-through, le PowerVR jette les texels transparents
    m_bPunch = !m_bAlphaBlendEnable && mUseTexture && mTexAlpha && gRDPOtherMode.alpha_compare == 0
               && ( gRDPOtherMode.alpha_cvg_sel || gRDPOtherMode.cvg_x_alpha );
#ifdef DC_NOPUNCH
    m_bPunch = false;
#endif
    if( m_bPunch )
        list = PVR_LIST_PT_POLY;
    else if(m_bAlphaBlendEnable || m_bAlphaTestEnable)
        list = PVR_LIST_TR_POLY;
    extern bool gRdpOffscreen;
    if( sBand && !m_bZBuffer && list != PVR_LIST_TR_POLY && !gRdpOffscreen )
    {
        if( m_bPunch ) { m_dwAlphaBlendSrc = PVR_BLEND_SRCALPHA; m_dwAlphaBlendDst = PVR_BLEND_INVSRCALPHA; }
        else           { m_dwAlphaBlendSrc = PVR_BLEND_ONE; m_dwAlphaBlendDst = PVR_BLEND_ZERO; }
        m_bAlphaBlendEnable = true; m_bPunch = false;
        list = PVR_LIST_TR_POLY;
    }

    // Zwischen Polygonheader mit Textur und Polygonheader ohne Textur unterscheiden
    extern pvr_ptr_t gRttBindTex; extern u32 gRttBindS, gRttBindT, gRttBindFmt;
    if( mUseTexture && m_bRttTex && gRttBindTex )
        pvr_poly_cxt_txr(&cxt, list, gRttBindFmt, gRttBindS, gRttBindT, gRttBindTex, m_dwTexFilter);
    else if( mUseTexture && m_lpsTexture->GetTexture()->GetData() )
        pvr_poly_cxt_txr(&cxt, list, PVR_TXRFMT_ARGB4444, m_lpsTexture->GetWidth(), m_lpsTexture->GetHeight(), m_lpsTexture->GetTexture()->GetData(), m_dwTexFilter);
    else
		pvr_poly_cxt_col(&cxt, list);
		
    // Backface-Culling aktivieren
	if(m_bCullFront)
        cxt.gen.culling = PVR_CULLING_CCW;
	else if( m_bCullBack )
        cxt.gen.culling = PVR_CULLING_CW;
	else
		cxt.gen.culling = PVR_CULLING_NONE;

    // Textur-Adressierung festlegen
    cxt.txr.uv_clamp = m_dwUVClamp;
    cxt.txr.uv_flip = m_dwUVFlip;

    // Alpha-Blending-Mode festlegen
    if( m_bAlphaBlendEnable )
    {
        cxt.blend.src = m_dwAlphaBlendSrc;
        cxt.blend.dst = m_dwAlphaBlendDst;
    }

    // Only update if ZBuffer is enabled
	if (m_bZBuffer)
	{
		if(!gRDPOtherMode.z_cmp)
            cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
        if(!gRDPOtherMode.z_upd)
            cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
	}
	else if( sPreLayer )
	{
		// Derriere tout ce qui suit, mais dans l'ordre entre eux (voir FlushN64Tris)
		cxt.depth.comparison = PVR_DEPTHCMP_GEQUAL;
		cxt.depth.write = list != PVR_LIST_TR_POLY ? PVR_DEPTHWRITE_ENABLE : PVR_DEPTHWRITE_DISABLE;
	}
#ifndef DC_NOZGEQ
	else if( list != PVR_LIST_OP_POLY && sTris3D )
#else
	else if( 0 )
#endif
	{
		// Sans Z apres la 3D, en liste PT / TR : ces listes passent apres toute la
		// liste opaque, ALWAYS les mettrait devant ce qui est dessine ensuite
		// (Smash, Chateau d'Hyrule : toit de la tour devant Mario). On compare
		// avec leur vraie profondeur, sans l'ecrire. L'interface (w = 1) reste devant.
		cxt.depth.comparison = PVR_DEPTHCMP_GEQUAL;
		cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
	}
	else
	{
        // ZBuffer vollständig deaktivieren
        cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
        cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
	}
	
	// Shading festlegen
	cxt.gen.shading = mSmoothShade ? PVR_SHADE_GOURAUD : PVR_SHADE_FLAT;
	// Brouillard N64 (blender FOG_SHADE_A) : brouillard PowerVR par sommet, la densite
	// est l'alpha de la couleur secondaire (oargb), la couleur est globale
	{
		extern bool gHwFog;
		m_bHwFog = gHwFog && m_bFogEnable && gRDPOtherMode.cycle_type < CYCLE_COPY
		           && ( gRDPOtherMode._u32[0] & 0xcccc0000 ) == BLEND_FOG_ASHADE1;
	}
	cxt.gen.fog_type = m_bHwFog ? PVR_FOG_VERTEX : PVR_FOG_DISABLE;
#ifdef DC_DUMPVI
	{ extern u32 CPU_GetVerticalInterruptCount(); u32 vi = CPU_GetVerticalInterruptCount(); static u32 sN; if( m_bHwFog && vi >= DC_DUMPVI && vi < DC_DUMPVI + DC_DUMPN && sN++ < 20 )
		dbgio_printf( "FOG fm=%d fo=%d col=%08lx om=%08lx geo=%d\n", (int)m_fFogMult, (int)m_fFogOffset, m_dwFogColor, gRDPOtherMode._u32[0], (int)m_bFogEnable ); }
#endif
	cxt.gen.specular = ( mUseOffset || m_bHwFog ) ? PVR_SPECULAR_ENABLE : PVR_SPECULAR_DISABLE;
	if( mUseTexture )
	{
		cxt.txr.env = mCombine == CMB_DECALALPHA ? PVR_TXRENV_DECAL : PVR_TXRENV_MODULATEALPHA;
		// Punch-through : seul l'alpha de la texture decide (l'alpha des sommets sert au brouillard)
		if( m_bPunch && cxt.txr.env == PVR_TXRENV_MODULATEALPHA ) cxt.txr.env = PVR_TXRENV_MODULATE;
		cxt.txr.alpha = mTexAlpha ? PVR_TXRALPHA_ENABLE : PVR_TXRALPHA_DISABLE;
		// ALPHA_CVG_SEL sans CVG_X_ALPHA : surface opaque ordinaire, l'alpha de la texture ne perce rien
		if( m_bPunch && !gRDPOtherMode.cvg_x_alpha ) cxt.txr.alpha = PVR_TXRALPHA_DISABLE;
	}

    // Header kompilieren (sauf si le contexte n'a pas change)
	static pvr_poly_cxt_t sLastCxt;
	static bool sLastValid = false;
	if( sLastValid && memcmp( &sLastCxt, &cxt, sizeof( cxt ) ) == 0 )
		return;
	pvr_poly_compile(&hdr, &cxt);
	sLastCxt = cxt; sLastValid = true;
}


//*****************************************************************************
// Rendu 3D hors ecran (Pokemon Stadium : Pokemon du choix, portraits) : les
// triangles destines a une image cachee sont gardes a part, puis rendus par le
// PowerVR dans une texture apres l'image, par-dessus le contenu actuel de
// l'image N64 ; le resultat est recopie en RDRAM (RGBA5551) pour que le jeu
// s'en serve comme texture (une image de decalage).
//*****************************************************************************
enum { RTT_OP = 48 * 1024, RTT_PT = 16 * 1024, RTT_TR = 32 * 1024, RTT_DIM = 256, RTT_N = 4 };
struct RttTarget
{
	u32 addr, w, h;
	u8 * base[3]; u8 * ptr[3];
};
static u8 sRttMem[ RTT_N ][ RTT_OP + RTT_PT + RTT_TR ] __attribute__((aligned(32)));
static const u32 sRttCap[3] = { RTT_OP, RTT_PT, RTT_TR };
static RttTarget sTgt[ RTT_N ];
static u32 sTgtN = 0;
// Rendus termines, utilises comme textures a l'image suivante (RttBind)
struct RttDone { u32 addr, w, h, S, T; pvr_ptr_t tex[2]; int cur; };
static RttDone sDone[ RTT_N ];

pvr_ptr_t gRttBindTex = NULL;
u32 gRttBindS = 0, gRttBindT = 0;
u32 gRttBindFmt = PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED;
static bool KeepLookup( u32 a, pvr_ptr_t & tex, u32 & base );

void PVRRenderer::RttBind( u32 addr, u32 pitch, u32 fmt, u32 siz, s32 left, s32 top )
{
	m_bRttTex = false;
	u32 a = addr & 0x7fffff;
#ifdef DC_FBTEXLOG
	if( a >= 0x2d0000 && a < 0x400000 ) { static u32 sN; if( sN++ < 60 ) dbgio_printf( "FBTEX %08lx p%lu f%lu s%lu vi %lu keep %d slots %08lx %08lx\n", a, pitch, fmt, siz, CPU_GetVerticalInterruptCount(), (int)gKeepFrame, sKeepSlotAddr[0], sKeepSlotAddr[1] ); }
#endif
	if( fmt != 0 || siz != 2 ) return;
	{
		// Image N64 conservee (tampon d'affichage lu comme texture : fond d'ecran
		// assombri de Pokemon Stadium)
		pvr_ptr_t kt; u32 kb;
		if( pitch == 1280 && KeepLookup( a, kt, kb ) )
		{
			u32 off = a - kb;
			f32 row = f32( off / pitch ), col = f32( ( off % pitch ) / 2 );
			m_bRttTex = true;
			gRttBindTex = kt; gRttBindS = 1024; gRttBindT = 512;
			gRttBindFmt = PVR_TXRFMT_RGB565 | PVR_TXRFMT_NONTWIDDLED | PVR_TXRFMT_X32_STRIDE;
			m_fRttOffU = f32( left ) + col; m_fRttOffV = f32( top ) + row;
			m_fTexLeft = -col; m_fTexTop = -row;
			m_fTexWidth = 1024.0f; m_fTexHeight = 512.0f;
			m_fTileWidth = m_fTexWidth; m_fTileHeight = m_fTexHeight;
			m_fInvTexWidth = 1.0f / m_fTexWidth; m_fInvTexHeight = 1.0f / m_fTexHeight;
			m_fInvTileWidth = m_fInvTexWidth; m_fInvTileHeight = m_fInvTexHeight;
			return;
		}
	}
	for( u32 n = 0; n < RTT_N; n++ )
	{
		const RttDone & d = sDone[n];
		if( !d.addr || d.cur < 0 || pitch != d.w * 2 || a < d.addr || a >= d.addr + d.w * d.h * 2 ) continue;
		gRttBindFmt = PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED;
		u32 off = a - d.addr;
		f32 row = f32( off / pitch ), col = f32( ( off % pitch ) / 2 );
		m_bRttTex = true;
		gRttBindTex = d.tex[ d.cur ]; gRttBindS = d.S; gRttBindT = d.T;
		m_fRttOffU = f32( left ) + col; m_fRttOffV = f32( top ) + row;
		m_fTexLeft = -col; m_fTexTop = -row;
		m_fTexWidth = f32( d.S ); m_fTexHeight = f32( d.T );
		m_fTileWidth = m_fTexWidth; m_fTileHeight = m_fTexHeight;
		m_fInvTexWidth = 1.0f / m_fTexWidth; m_fInvTexHeight = 1.0f / m_fTexHeight;
		m_fInvTileWidth = m_fInvTexWidth; m_fInvTileHeight = m_fInvTexHeight;
		return;
	}
}

void PVRRenderer::StoreRtt( N64VERTEX * v, u32 count, int list )
{
	extern u32 gCIWidth, gCIAddress;
	u32 a = gCIAddress & 0x7fffff, w = gCIWidth;
	if( w > RTT_DIM ) return;
	RttTarget * t = NULL;
	for( u32 n = 0; n < sTgtN; n++ ) if( sTgt[n].addr == a ) t = &sTgt[n];
	if( !t )
	{
		if( sTgtN >= RTT_N ) return;
		t = &sTgt[ sTgtN ];
		u8 * m = sRttMem[ sTgtN++ ];
		t->addr = a; t->w = w; t->h = 0;
		t->base[0] = m; t->base[1] = m + RTT_OP; t->base[2] = m + RTT_OP + RTT_PT;
		for( int l = 0; l < 3; l++ ) t->ptr[l] = t->base[l];
	}
	sRttAddr = a;
	u32 h = u32( m_fScY1 + 0.5f );
	if( h > RTT_DIM ) h = RTT_DIM;
	if( h > t->h ) t->h = h;
	u8 *& ptr = t->ptr[list];
	if( u32( ptr - t->base[list] ) + sizeof( pvr_poly_hdr_t ) + count * sizeof( pvr_vertex_t ) >= sRttCap[list] ) return;
	*(pvr_poly_hdr_t *)ptr = hdr;
	pvr_vertex_t * vert = (pvr_vertex_t *)( ptr + sizeof( pvr_poly_hdr_t ) );
	for( u32 i = 0; i + 2 < count; i += 3, v += 3 )
	{
		WriteVertex( vert++, v, PVR_CMD_VERTEX );
		WriteVertex( vert++, v + 1, PVR_CMD_VERTEX );
		WriteVertex( vert++, v + 2, PVR_CMD_VERTEX_EOL );
	}
	ptr = (u8 *)vert;
}

static void RenderOneRtt( RttTarget & t )
{
	u32 addr = t.addr, w = t.w, h = t.h;
	bool any = false;
	for( int l = 0; l < 3; l++ ) any |= t.ptr[l] != t.base[l];
	if( !any || !w || !h || ( w & 1 ) || addr + w * h * 2 > gRamSize ) return;
	// Emplacement du rendu termine pour cette image cachee
	RttDone * d = NULL;
	for( u32 n = 0; n < RTT_N && !d; n++ ) if( sDone[n].addr == addr ) d = &sDone[n];
	for( u32 n = 0; n < RTT_N && !d; n++ ) if( !sDone[n].addr ) d = &sDone[n];
	if( !d ) { static u32 sRr; d = &sDone[ sRr++ % RTT_N ]; }
	u32 S = 8, T = 8;
	while( S < w ) S <<= 1;
	while( T < h ) T <<= 1;
	if( d->addr != addr || d->S * d->T < S * T )
	{
		for( int k = 0; k < 2; k++ ) { if( d->tex[k] ) pvr_mem_free( d->tex[k] ); d->tex[k] = pvr_mem_malloc( S * T * 2 ); }
		d->cur = -1;
	}
	if( !d->tex[0] || !d->tex[1] ) { d->addr = 0; return; }
	d->addr = addr; d->w = w; d->h = h; d->S = S; d->T = T;
	const int nx = d->cur < 0 ? 0 : d->cur ^ 1;
	pvr_ptr_t dst = d->tex[ nx ];
	static pvr_ptr_t sSrc = NULL;
	if( !sSrc ) sSrc = pvr_mem_malloc( RTT_DIM * RTT_DIM * 2 );
	if( !sSrc ) return;
	{ DIAG( DG_PVR ); pvr_wait_ready(); }
	// Contenu actuel de l'image N64 (fonds dessines par le SH4) -> texture source
	{
		extern const u8 * RttBgSource( u32 base );
		const u8 * src = RttBgSource( addr );
		u16 * dd = (u16 *)sSrc;
		for( u32 y = 0; y < h; y++, dd += RTT_DIM )
		{
			const u8 * s = src + y * w * 2;
			for( u32 x = 0; x < w; x += 2 )
			{
				u32 p = *(const u32 *)( s + x * 2 );
				*(u32 *)( dd + x ) = ( ( p >> 17 ) & 0x7fff ) | ( ( p >> 16 ) & 1 ? 0x8000 : 0 )
				                   | ( ( ( p & 0xffff ) >> 1 ) << 16 ) | ( ( p & 1 ) ? 0x80000000 : 0 );
			}
		}
	}
	pvr_scene_begin_rtt( dst, w, h, S );
	const u32 oldCfg = PVR_GET( PVR_FB_CFG_2 );
	PVR_SET( PVR_FB_CFG_2, ( oldCfg & ~0x00ff0007 ) | 3 | ( 0x80 << 16 ) );	// sortie ARGB1555
	pvr_list_begin( PVR_LIST_OP_POLY );
	{
		pvr_poly_cxt_t cxt;
		pvr_poly_hdr_t bh;
		pvr_poly_cxt_txr( &cxt, PVR_LIST_OP_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED, RTT_DIM, RTT_DIM, sSrc, PVR_FILTER_NONE );
		cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
		cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
		cxt.gen.culling = PVR_CULLING_NONE;
		cxt.txr.env = PVR_TXRENV_REPLACE;
		pvr_poly_compile( &bh, &cxt );
		pvr_prim( &bh, sizeof( bh ) );
		const f32 X1 = f32( w ), Y1 = f32( h ), U1 = X1 / RTT_DIM, V1 = Y1 / RTT_DIM;
		const f32 X[4] = { 0, 0, X1, X1 }, Y[4] = { Y1, 0, Y1, 0 }, U[4] = { 0, 0, U1, U1 }, V[4] = { V1, 0, V1, 0 };
		pvr_vertex_t q;
		for( int k = 0; k < 4; k++ )
		{
			q.flags = k == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
			q.x = X[k]; q.y = Y[k]; q.z = 0.0000001f; q.u = U[k]; q.v = V[k];
			q.argb = 0xffffffff; q.oargb = 0;
			pvr_prim( &q, sizeof( q ) );
		}
	}
	if( t.ptr[0] != t.base[0] ) sq_cpy( (void *)PVR_TA_INPUT, t.base[0], t.ptr[0] - t.base[0] );
	pvr_list_finish();
	if( t.ptr[1] != t.base[1] ) { pvr_list_begin( PVR_LIST_PT_POLY ); sq_cpy( (void *)PVR_TA_INPUT, t.base[1], t.ptr[1] - t.base[1] ); pvr_list_finish(); }
	pvr_list_begin( PVR_LIST_TR_POLY );
	if( t.ptr[2] != t.base[2] ) sq_cpy( (void *)PVR_TA_INPUT, t.base[2], t.ptr[2] - t.base[2] );
	pvr_list_finish();
	pvr_scene_finish();
	{ DIAG( DG_PVR ); pvr_wait_ready(); }
	PVR_SET( PVR_FB_CFG_2, oldCfg );
	d->cur = nx;
}

void PVRRenderer::RenderRtt()
{
	extern void RttFrameEnd( const u32 * addrs, u32 n );
	u32 addrs[ RTT_N ], n = 0;
	for( u32 k = 0; k < sTgtN; k++ )
	{
		RenderOneRtt( sTgt[k] );
		addrs[ n++ ] = sTgt[k].addr;
	}
	sTgtN = 0;
	sRttAddr = 0;
	RttFrameEnd( addrs, n );
}

//*****************************************************************************
// Fond pre-calcule RGBA16 (S2DEX BgCopy) : copie dans une texture 512x256 non
// twiddlee, reconvertie seulement si l'image change (echantillons), dessinee en
// liste opaque sans test de profondeur : elle recouvre ce qui a ete dessine
// avant (comme la N64) et garde leur Z pour la suite (Link devant les meubles)
//*****************************************************************************
void PVRRenderer::DrawBackground( u32 img, f32 ix, f32 iy, u32 iw, u32 ih, f32 fx, f32 fy, f32 fw, f32 fh, f32 sw, f32 sh )
{
	enum { BW = 512, BH = 256 };
	static pvr_ptr_t sTex = NULL;
	static u32 sImg = 0, sHash = 0, sW = 0, sH = 0;
	if( iw == 0 || ih == 0 || iw > BW || ih > BH || ( iw & 15 ) || ( img & 3 ) || img + iw * ih * 2 > gRamSize ) return;
	if( !sTex ) { sTex = pvr_mem_malloc( BW * BH * 2 ); if( !sTex ) return; }
	const u32 * src = (const u32 *)( g_pu8RamBase + img );
	u32 nw = iw * ih / 2, h = nw;
	for( u32 i = 0; i < nw; i += 61 ) h = ( h * 33 ) ^ src[i];
	if( img != sImg || h != sHash || iw != sW || ih != sH )
	{
		sImg = img; sHash = h; sW = iw; sH = ih;
		static u32 sRow[ BW / 2 ] __attribute__((aligned(32)));
		u16 * dst = (u16 *)sTex;
		for( u32 y = 0; y < ih; y++, dst += BW )
		{
			for( u32 x = 0; x < iw / 2; x++ )
			{
				u32 p = *src++;		// deux pixels N64 RGBA5551 -> ARGB1555 opaques
				sRow[x] = ( p >> 17 ) | ( ( p & 0xfffe ) << 15 ) | 0x80008000;
			}
			sq_cpy( dst, sRow, iw * 2 );
		}
	}
	// Morceau visible : de (fx,fy) a (fx+fw,fy+fh) a l'ecran, a partir de (ix,iy) dans l'image
	f32 u0 = ix / BW, v0 = iy / BH, u1 = ( ix + fw / sw ) / BW, v1 = ( iy + fh / sh ) / BH;
	f32 mu = f32( iw ) / BW, mv = f32( ih ) / BH;
	if( u1 > mu ) u1 = mu;
	if( v1 > mv ) v1 = mv;
	pvr_poly_cxt_t cxt;
	pvr_poly_hdr_t bh;
	pvr_poly_cxt_txr( &cxt, PVR_LIST_OP_POLY, PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED, BW, BH, sTex, PVR_FILTER_BILINEAR );
	cxt.depth.comparison = PVR_DEPTHCMP_ALWAYS;
	cxt.depth.write = PVR_DEPTHWRITE_DISABLE;
	cxt.gen.culling = PVR_CULLING_NONE;
	cxt.txr.env = PVR_TXRENV_REPLACE;
	pvr_poly_compile( &bh, &cxt );
	pvr_prim( &bh, sizeof( bh ) );
	f32 x0 = fx * m_fScreenMultX, y0 = fy * m_fScreenMultY, x1 = ( fx + fw ) * m_fScreenMultX, y1 = ( fy + fh ) * m_fScreenMultY;
	const f32 X[4] = { x0, x0, x1, x1 }, Y[4] = { y1, y0, y1, y0 }, U[4] = { u0, u0, u1, u1 }, V[4] = { v1, v0, v1, v0 };
	pvr_vertex_t q;
	for( int k = 0; k < 4; k++ )
	{
		q.flags = k == 3 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
		q.x = X[k]; q.y = Y[k]; q.z = 0.0000001f; q.u = U[k]; q.v = V[k];
		q.argb = 0xffffffff; q.oargb = 0;
		pvr_prim( &q, sizeof( q ) );
	}
}

bool PVRRenderer::TexRect( const tVector2 & xy0, const tVector2 & xy1, const tVector2 & uv0, const tVector2 & uv1 )
{
    // TODO - In 1/2cycle mode, skip bottom/right edges!?
	tVector2 screen0;
	tVector2 screen1;
	tVector2 tex_uv0( uv0 );
	tVector2 tex_uv1( uv1 );
	if( m_bRttTex ) { tex_uv0.x += m_fRttOffU; tex_uv1.x += m_fRttOffU; tex_uv0.y += m_fRttOffV; tex_uv1.y += m_fRttOffV; }

	// Scale to Actual texture coords
	// The two cases are to handle the oversized textures hack on voodoos
	float width_scale = (m_fTileWidth > m_fTexWidth) ? m_fInvTileWidth : m_fInvTexWidth;
	float height_scale = (m_fTileHeight > m_fTexHeight) ? m_fInvTileHeight : m_fInvTexHeight;

	tex_uv0.x *= width_scale;
	tex_uv1.x *= width_scale;

	tex_uv0.y *= height_scale;
	tex_uv1.y *= height_scale;

	// Save ZBuffer state
	BOOL bZEnabled = m_bZBuffer;
    ZBufferEnable(FALSE);

	// Um ein texturiertes Rechteck zu zeichnen, muss m_bTextureEnable true sein
	BOOL bTextureEnable = m_bTextureEnable;
	SetTextureEnable(TRUE);
#ifdef DC_EXP
	m_bAlphaTestEnable = false; m_bAlphaBlendEnable = false;
#endif

	//
	// In Fill/Copy mode the coordinates are inclusive (i.e. add 1.0f to the w/h)
	//
	tVector2 edge( 0, 0 );

	switch ( gRDPOtherMode.cycle_type )
	{
		case CYCLE_COPY:			edge.x += 1.0f; edge.y += 1.0f;	break;
		case CYCLE_FILL:			edge.x += 1.0f; edge.y += 1.0f;	break;
		case CYCLE_1CYCLE:											break;
		case CYCLE_2CYCLE:											break;
	}

#ifdef DC_DUMPVI
	{ extern u32 CPU_GetVerticalInterruptCount(); u32 vi = CPU_GetVerticalInterruptCount(); if( vi >= DC_DUMPVI && vi < DC_DUMPVI + DC_DUMPN && m_lpsTexture ) {
		const u16 * t = (const u16 *)m_lpsTexture->GetTexture()->GetData(); u32 a0 = 0, a15 = 0;
		if( t ) for( int i = 0; i < 256; i++ ) { u32 a = t[i] >> 12; if( a == 0 ) a0++; if( a == 15 ) a15++; }
		dbgio_printf( "RECT xy %d,%d-%d,%d uv %d,%d-%d,%d /1000 tex %lux%lu (tile %dx%d) data=%p alpha0=%lu alpha15=%lu t0=%04x %04x\n", (int)xy0.x, (int)xy0.y, (int)xy1.x, (int)xy1.y,
			(int)(tex_uv0.x*1000), (int)(tex_uv0.y*1000), (int)(tex_uv1.x*1000), (int)(tex_uv1.y*1000), m_lpsTexture->GetWidth(), m_lpsTexture->GetHeight(), (int)m_fTileWidth, (int)m_fTileHeight, t, a0, a15, t ? t[0] : 0, t ? t[100] : 0 ); } }
#endif
	// Erstes Dreieck erstellen
	// Rectangle qui ne repete pas sa texture : au bord, le lissage ne doit pas aller chercher le bord
	// oppose (traits entre les morceaux des portraits de Mario Kart)
	const u32 old_clamp = m_dwUVClamp;
	if( tex_uv0.x >= 0.0f && tex_uv0.x <= 1.0001f && tex_uv1.x >= 0.0f && tex_uv1.x <= 1.0001f ) m_dwUVClamp |= PVR_UVCLAMP_U;
	if( tex_uv0.y >= 0.0f && tex_uv0.y <= 1.0001f && tex_uv1.y >= 0.0f && tex_uv1.y <= 1.0001f ) m_dwUVClamp |= PVR_UVCLAMP_V;
    InitRectVertex(m_ucRectBuffer[0], xy0.x,          xy0.y,          tex_uv0.x, tex_uv0.y);
    InitRectVertex(m_ucRectBuffer[1], xy0.x,          xy1.y + edge.y, tex_uv0.x, tex_uv1.y);
    InitRectVertex(m_ucRectBuffer[2], xy1.x + edge.x, xy0.y,          tex_uv1.x, tex_uv0.y);

    // Zweites Dreieck erstellen
    InitRectVertex(m_ucRectBuffer[3], xy1.x + edge.x, xy0.y,          tex_uv1.x, tex_uv0.y);
    InitRectVertex(m_ucRectBuffer[4], xy0.x,          xy1.y + edge.y, tex_uv0.x, tex_uv1.y);
    InitRectVertex(m_ucRectBuffer[5], xy1.x + edge.x, xy1.y + edge.y, tex_uv1.x, tex_uv1.y);

    // Rechteck rendern
    // Les rectangles 2D ne sont jamais elimines (le mode de la 3D s'appliquait aussi)
	{ BOOL cf = m_bCullFront, cb = m_bCullBack; m_bCullFront = m_bCullBack = FALSE;
    FlushN64Tris(m_ucRectBuffer, 6);
	  m_bCullFront = cf; m_bCullBack = cb; }

    // Restore state
	m_dwUVClamp = old_clamp;
	ZBufferEnable( bZEnabled );
	SetTextureEnable(bTextureEnable);

    return true;
}

bool PVRRenderer::TexRectFlip( const tVector2 & xy0, const tVector2 & xy1, const tVector2 & uv0, const tVector2 & uv1 )
{
    // TODO - In 1/2cycle mode, skip bottom/right edges!?
	tVector2 screen0;
	tVector2 screen1;
	tVector2 tex_uv0( uv0 );
	tVector2 tex_uv1( uv1 );
	if( m_bRttTex ) { tex_uv0.x += m_fRttOffU; tex_uv1.x += m_fRttOffU; tex_uv0.y += m_fRttOffV; tex_uv1.y += m_fRttOffV; }
	
	float width_scale = (m_fTileWidth > m_fTexWidth) ? m_fInvTileWidth : m_fInvTexWidth;
	float height_scale = (m_fTileHeight > m_fTexHeight) ? m_fInvTileHeight : m_fInvTexHeight;

	tex_uv0.x *= width_scale;
	tex_uv1.x *= width_scale;

	tex_uv0.y *= height_scale;
	tex_uv1.y *= height_scale;
	
	// Save ZBuffer state
	BOOL bZEnabled = m_bZBuffer;
    ZBufferEnable(FALSE);
	
	// Um ein texturiertes Rechteck zu zeichnen, muss m_bTextureEnable true sein
	BOOL bTextureEnable = m_bTextureEnable;
	SetTextureEnable(TRUE);

	//
	// In Fill/Copy mode the coordinates are inclusive (i.e. add 1.0f to the w/h)
	//
	tVector2 edge( 0, 0 );

	switch ( gRDPOtherMode.cycle_type )
	{
		case CYCLE_COPY:			edge.x += 1.0f; edge.y += 1.0f;	break;
		case CYCLE_FILL:			edge.x += 1.0f; edge.y += 1.0f;	break;
		case CYCLE_1CYCLE:											break;
		case CYCLE_2CYCLE:											break;
	}

	// Erstes Dreieck erstellen
	// Rectangle qui ne repete pas sa texture : au bord, le lissage ne doit pas aller chercher le bord
	// oppose (traits entre les morceaux des portraits de Mario Kart)
	const u32 old_clamp = m_dwUVClamp;
	if( tex_uv0.x >= 0.0f && tex_uv0.x <= 1.0001f && tex_uv1.x >= 0.0f && tex_uv1.x <= 1.0001f ) m_dwUVClamp |= PVR_UVCLAMP_U;
	if( tex_uv0.y >= 0.0f && tex_uv0.y <= 1.0001f && tex_uv1.y >= 0.0f && tex_uv1.y <= 1.0001f ) m_dwUVClamp |= PVR_UVCLAMP_V;
    InitRectVertex(m_ucRectBuffer[0], xy0.x,          xy0.y,          tex_uv0.x, tex_uv0.y);
    InitRectVertex(m_ucRectBuffer[1], xy0.x,          xy1.y + edge.y, tex_uv1.x, tex_uv0.y);
    InitRectVertex(m_ucRectBuffer[2], xy1.x + edge.x, xy0.y,          tex_uv0.x, tex_uv1.y);

    // Zweites Dreieck erstellen
    InitRectVertex(m_ucRectBuffer[3], xy1.x + edge.x, xy0.y,          tex_uv0.x, tex_uv1.y);
    InitRectVertex(m_ucRectBuffer[4], xy0.x,          xy1.y + edge.y, tex_uv1.x, tex_uv0.y);
    InitRectVertex(m_ucRectBuffer[5], xy1.x + edge.x, xy1.y + edge.y, tex_uv1.x, tex_uv1.y);

    // Rechteck rendern
    // Les rectangles 2D ne sont jamais elimines (le mode de la 3D s'appliquait aussi)
	{ BOOL cf = m_bCullFront, cb = m_bCullBack; m_bCullFront = m_bCullBack = FALSE;
    FlushN64Tris(m_ucRectBuffer, 6);
	  m_bCullFront = cf; m_bCullBack = cb; }
    
    // Restore state
	m_dwUVClamp = old_clamp;
	ZBufferEnable( bZEnabled );
	SetTextureEnable(bTextureEnable);

    return true;
}

bool PVRRenderer::FillRect( const tVector2 & xy0, const tVector2 & xy1, u32 color )
{
	tVector2 screen0;
	tVector2 screen1;

	if ( (gRDPOtherMode._u32[0] & 0xffff0000) == 0x5f500000 )
	{
		// this blend mode is mem*0 + mem*1, so we don't need to render it... Very odd!
		return true;
	}

	// Save ZBuffer state
	BOOL bZEnabled = m_bZBuffer;

	ZBufferEnable(FALSE);

    // Erstes Dreieck erstellen
	// Une bande seulement : un grand remplissage efface l'image avant une autre scene
	if( gRDPOtherMode.cycle_type == CYCLE_FILL )
	{
		color |= 0xff000000;
		if( sTris3D && ( xy1.x - xy0.x ) * ( xy1.y - xy0.y ) <= 320.0f * 240.0f / 4.0f ) sBand = true;
	}
    InitRectVertex(m_ucRectBuffer[0], xy0.x, xy0.y, 0.0f, 0.0f, color);
    InitRectVertex(m_ucRectBuffer[1], xy0.x, xy1.y, 0.0f, 0.0f, color);
    InitRectVertex(m_ucRectBuffer[2], xy1.x, xy0.y, 0.0f, 0.0f, color);

    // Zweites Dreieck erstellen
    InitRectVertex(m_ucRectBuffer[3], xy1.x, xy0.y, 0.0f, 0.0f, color);
    InitRectVertex(m_ucRectBuffer[4], xy0.x, xy1.y, 0.0f, 0.0f, color);
    InitRectVertex(m_ucRectBuffer[5], xy1.x, xy1.y, 0.0f, 0.0f, color);

    // Rechteck rendern
    // Les rectangles 2D ne sont jamais elimines (le mode de la 3D s'appliquait aussi)
	{ BOOL cf = m_bCullFront, cb = m_bCullBack; m_bCullFront = m_bCullBack = FALSE;
    FlushN64Tris(m_ucRectBuffer, 6);
	  m_bCullFront = cf; m_bCullBack = cb; }

	// Restore state
	ZBufferEnable( bZEnabled );

    return true;
}

inline void PVRRenderer::InitRectVertex(N64VERTEX &v, float x, float y, float tu, float tv, uint32_t color)
{
    // Vertex mit Daten füllen
    // Coordonnees de l'image couleur : 640 de large = 1:1, 320 = x2 (comme le scissor)
    extern u32 gCIWidth;
    f32 rm = ( gCIWidth >= 256 && gCIWidth <= 640 ) ? 640.0f / f32( gCIWidth ) : 2.0f;
    v.pos.x = x * m_fScreenMultX * ( rm * 0.5f );
    v.pos.y = y * m_fScreenMultY * ( rm * 0.5f );
    // Profondeur selon l'ordre de dessin : avant toute 3D (fonds), au fond ;
    // apres (interface, textes), devant. Croissante dans chaque cas.
    v.pos.z = 1.0e9f;	// rectangle 2D : jamais de brouillard
    v.rhw   = 64.0f;	// interface 2D : devant les effets 3D translucides proches de la camera (tri de la liste TR)
    v.tu    = tu;
    v.tv    = tv;
    v.dcDiffuse = color;
}

// Assumes dwAddress has already been checked!
// Don't inline - it's too big with the transform macros
bool gUcodeNoNear = false;	// microcode "NoN" : pas de decoupe au plan proche
void PVRRenderer::SetNewVertexInfo(u32 dwAddress, u32 dwV0, u32 dwNum)
{
#ifdef DC_GFXPROF
	GfxProfScope _gps( 1 );
#endif

	static matrix_t	mvp __attribute__((aligned(32)));
	static matrix_t	mv __attribute__((aligned(32)));
	const FiddledVtx * vert = (const FiddledVtx *)(g_pu8RamBase + dwAddress);

	if( dwV0 >= MAX_VERTS ) return;
	if( dwV0 + dwNum > MAX_VERTS ) dwNum = MAX_VERTS - dwV0;

	// Produit ModelView * Projection par l'unite matricielle du SH4 (XMTRX)
	memcpy( &mv, &m_mModelView[m_dwModelViewTop], sizeof( matrix_t ) );
	if( m_bForcedMVP )
		memcpy( &mvp, &m_mForcedMVP, sizeof( matrix_t ) );
	else
	{
		memcpy( &mvp, &m_mProjection[m_dwProjectionTop], sizeof( matrix_t ) );
		mat_load( &mvp );
		mat_apply( &mv );
		mat_store( &mvp );
	}
	mat_load( &mvp );


	// Comme le RSP : les lumieres passent dans le repere du modele, une fois par lot
	f32 ldir[8][3];
	f32 gx = 0, gy = 0, gz = 0, hx = 0, hy = 0, hz = 0;
	const u32 num_lights = m_dwNumLights > 7 ? 7 : m_dwNumLights;
	const bool texgen = m_bTextureGen && m_bLightingEnable;
	if( m_bLightingEnable )
	{
		for( u32 l = 0; l < num_lights; l++ )
		{
			const tVector3 & d = mLights[l].Direction;
			f32 x = mv[0][0] * d.x + mv[0][1] * d.y + mv[0][2] * d.z;
			f32 y = mv[1][0] * d.x + mv[1][1] * d.y + mv[1][2] * d.z;
			f32 z = mv[2][0] * d.x + mv[2][1] * d.y + mv[2][2] * d.z;
			f32 q = x * x + y * y + z * z;
			q = q > 0.0f ? frsqrt( q ) * ( 1.0f / 127.0f ) : 0.0f;
			ldir[l][0] = x * q; ldir[l][1] = y * q; ldir[l][2] = z * q;
		}
		if( texgen )
		{
			f32 q = mv[0][0] * mv[0][0] + mv[1][0] * mv[1][0] + mv[2][0] * mv[2][0];
			q = q > 0.0f ? frsqrt( q ) * ( 0.5f / 127.0f ) : 0.0f;
			gx = mv[0][0] * q; gy = mv[1][0] * q; gz = mv[2][0] * q;
			q = mv[0][1] * mv[0][1] + mv[1][1] * mv[1][1] + mv[2][1] * mv[2][1];
			q = q > 0.0f ? frsqrt( q ) * ( 0.5f / 127.0f ) : 0.0f;
			hx = mv[0][1] * q; hy = mv[1][1] * q; hz = mv[2][1] * q;
		}
	}

	// 1. Positions. Tout ce qui sert dans la boucle est en registres : gcc relirait les membres a chaque sommet
	{
		const FiddledVtx * vt = vert;
		const f32 sx = m_fVPsx, sy = m_fVPsy, tx = m_fVPtx, ty = m_fVPty;
		tVector3 * un = &m_vecUnProjected[ dwV0 ], * pr = &m_vecProjected[ dwV0 ];
		tVector2 * sc = &m_vecScreen[ dwV0 ];
		f32 * dist = &m_fDist[ dwV0 ], * rhw = &m_fRHW[ dwV0 ];
		for( u32 n = dwNum; n; n--, vt++, un++, pr++, sc++ )
		{
			f32 x = (f32)vt->x, y = (f32)vt->y, z = (f32)vt->z, w = 1.0f;
			un->x = x; un->y = y; un->z = z;
			mat_trans_nodiv( x, y, z, w );
			*dist++ = z + w;							// distance au plan proche
			w = w > 0.0f ? frsqrt( w * w ) : 1.0f / w;	// 1/w : fsrra, bien plus court que fdiv
			x *= w; y *= w;
			pr->x = x; pr->y = y; pr->z = z * w;
			sc->x = x * sx + tx; sc->y = ty - y * sy;
			*rhw++ = w;
		}
	}
	// Projection a plat (affichage tete haute) sans decoupe au plan proche : le coeur qui bat de Zelda est devant ce plan
	if( gUcodeNoNear && mvp[0][3] == 0.0f && mvp[1][3] == 0.0f && mvp[2][3] == 0.0f )
		for( u32 i = dwV0; i < dwV0 + dwNum; i++ ) m_fDist[i] = mvp[3][3];
	u32 * col = &m_dwVecCol[ dwV0 ];
	tVector2 * tex = &m_vecTexture[ dwV0 ];
	const f32 tsx = m_fTexScaleX, tsy = m_fTexScaleY;
	if( !m_bLightingEnable )
	{
		for( u32 n = dwNum; n; n--, vert++, tex++ )
		{
			*col++ = RGBA_MAKE( vert->u0.rgba.r, vert->u0.rgba.g, vert->u0.rgba.b, vert->u0.rgba.a );
			tex->x = (f32)vert->tu * tsx;
			tex->y = (f32)vert->tv * tsy;
		}
		return;
	}

	// 2. Lumieres : jusqu'a quatre cosinus d'un coup (ftrv)
	const f32 ar = mAmbientColour.x * 255.0f, ag = mAmbientColour.y * 255.0f, ab = mAmbientColour.z * 255.0f;
	f32 lc[8][3];
	for( u32 l = 0; l < num_lights; l++ )
	{
		lc[l][0] = mLights[l].Colour.x * 255.0f; lc[l][1] = mLights[l].Colour.y * 255.0f; lc[l][2] = mLights[l].Colour.z * 255.0f;
	}
	const u32 fast = num_lights < 4 ? num_lights : 4;
	if( fast )
	{
		static matrix_t lm __attribute__((aligned(32)));
		memset( &lm, 0, sizeof( lm ) );
		for( u32 l = 0; l < fast; l++ ) for( int c = 0; c < 3; c++ ) lm[c][l] = ldir[l][c];
		mat_load( &lm );
	}
	for( u32 n = dwNum; n; n--, vert++, tex++ )
	{
		const f32 nx = (f32)vert->u0.norma.nx, ny = (f32)vert->u0.norma.ny, nz = (f32)vert->u0.norma.nz;
		f32 r = ar, g = ag, b = ab;
		if( fast )
		{
			f32 c0 = nx, c1 = ny, c2 = nz, c3 = 0.0f;
			mat_trans_nodiv( c0, c1, c2, c3 );
			if( c0 > 0.0f ) { r += lc[0][0] * c0; g += lc[0][1] * c0; b += lc[0][2] * c0; }
			if( c1 > 0.0f ) { r += lc[1][0] * c1; g += lc[1][1] * c1; b += lc[1][2] * c1; }
			if( fast > 2 )
			{
				if( c2 > 0.0f ) { r += lc[2][0] * c2; g += lc[2][1] * c2; b += lc[2][2] * c2; }
				if( c3 > 0.0f ) { r += lc[3][0] * c3; g += lc[3][1] * c3; b += lc[3][2] * c3; }
				for( u32 l = 4; l < num_lights; l++ )
				{
					const f32 c = nx * ldir[l][0] + ny * ldir[l][1] + nz * ldir[l][2];
					if( c > 0.0f ) { r += lc[l][0] * c; g += lc[l][1] * c; b += lc[l][2] * c; }
				}
			}
		}
		const s32 ir = r >= 255.0f ? 255 : (s32)r, ig = g >= 255.0f ? 255 : (s32)g, ib = b >= 255.0f ? 255 : (s32)b;
		*col++ = RGBA_MAKE( ir, ig, ib, (u32)(u8)vert->u0.rgba.a );
		if( texgen )
		{
			tex->x = 0.5f + nx * gx + ny * gy + nz * gz;
			tex->y = 0.5f - ( nx * hx + ny * hy + nz * hz );
		}
		else
		{
			tex->x = (f32)vert->tu * tsx;
			tex->y = (f32)vert->tv * tsy;
		}
	}
	if( fast ) mat_load( &mvp );		// la decoupe au plan proche s'en sert (ClipN64Vertex)
}

// Assumes dwAddress has already been checked!
// Don't inline - it's too big with the transform macros
// DKR seems to use longer vert info
void PVRRenderer::SetNewVertexInfoDKR(u32 dwAddress, u32 dwV0, u32 dwNum)
{
    // Diddy Kong Racing funktioniert sowieso nicht (vielleicht jetzt doch?)
}

void PVRRenderer::SetVtxColor( u32 vert, u32 color )
{
    if(vert < MAX_VERTS)
        m_dwVecCol[vert] = color;
}
void PVRRenderer::SetVtxTextureCoord( u32 vert, short tu, short tv )
{
    if(vert < MAX_VERTS)
    {
        m_vecTexture[vert].x = (float)tu / 32.0f;
		m_vecTexture[vert].y = (float)tv / 32.0f;
    }
}
void PVRRenderer::SetVtxXY( u32 vert, float x, float y )
{
    if(vert < MAX_VERTS)
    {
        m_vecProjected[vert].x = x;
        m_vecProjected[vert].y = y;
        m_vecScreen[vert].x = x * m_fVPsx + m_fVPtx; m_vecScreen[vert].y = m_fVPty - y * m_fVPsy;
    }
}


// Returns TRUE if it thinks the triangle is visible
// Returns FALSE if it is clipped
bool PVRRenderer::TestTri(u32 dwV0, u32 dwV1, u32 dwV2)
{
    // Check vertices are valid!
	if (dwV0 >= 32 || dwV1 >= 32 || dwV2 >= 32)
		return FALSE;

	return TRUE;
}

inline void PVRRenderer::InitN64Vertex(N64VERTEX & v, u32 dwV)
{
    // Globale Komponenten eines Vertex initialisieren
    v.pos.x = m_vecScreen[dwV].x;
	v.pos.y = m_vecScreen[dwV].y;
	//v.pos.z = ( m_vecProjected[dwV].z + 1.0f) * 0.5f;
	v.pos.z = m_vecProjected[dwV].z;
	v.rhw = m_fRHW[dwV];
	v.dcDiffuse = m_dwVecCol[dwV];
}

inline void PVRRenderer::InitTLitVertex(N64VERTEX & v, u32 dwV)
{
    // Globale Komponenten des Vertex initialisieren
    InitN64Vertex(v, dwV);

    // Textur-Koordinaten unverändert übernehmen (werden später noch angepasst)
	v.tu = m_vecTexture[dwV].x;
	v.tv = m_vecTexture[dwV].y;

	// Bias points by normal
	if (IsZModeDecal())
        v.rhw *= 1.002f;
}

inline void PVRRenderer::InitLitVertex(N64VERTEX & v, u32 dwV)
{
    // Globale Komponenten des Vertex initialisieren
    InitN64Vertex(v, dwV);

    v.tu = 0.0f;
    v.tv = 0.0f;
}

void PVRRenderer::ClipN64Vertex(N64VERTEX &v, N64VERTEX &v0, u32 dwV0, N64VERTEX &v1, u32 dwV1)
{
    // Zeiger auf die untransformierten Positionsdaten zwecks Lesbarkeit speichern
    tVector3 *uv0 = &m_vecUnProjected[dwV0];
    tVector3 *uv1 = &m_vecUnProjected[dwV1];
    
    // Faktor zum Interpolieren berechnen
    float t = m_fDist[dwV0] / (m_fDist[dwV0] - m_fDist[dwV1]);

    // Position linear interpolieren
    v.pos.x = uv0->x + t * (uv1->x - uv0->x);
    v.pos.y = uv0->y + t * (uv1->y - uv0->y);
    v.pos.z = uv0->z + t * (uv1->z - uv0->z);
    v.rhw = 1.0f;
    
    mat_trans_single4(v.pos.x, v.pos.y, v.pos.z, v.rhw);
    
    v.pos.x = v.pos.x * m_fVPsx + m_fVPtx;
	v.pos.y = -v.pos.y * m_fVPsy + m_fVPty;
	//v.pos.z = (v.pos.z + 1.0f) * 0.5f;

    // Textur-Koordinate interpolieren
    v.tu = v0.tu + t * (v1.tu - v0.tu);
    v.tv = v0.tv + t * (v1.tv - v0.tv);

    // Farbe linear interpolieren
    v.dcDiffuse = RGBA_MAKE((BYTE)(RGBA_GETRED(v0.dcDiffuse) + t * (int)(RGBA_GETRED(v1.dcDiffuse) - RGBA_GETRED(v0.dcDiffuse))),
                            (BYTE)(RGBA_GETGREEN(v0.dcDiffuse) + t * (int)(RGBA_GETGREEN(v1.dcDiffuse) - RGBA_GETGREEN(v0.dcDiffuse))),
                            (BYTE)(RGBA_GETBLUE(v0.dcDiffuse) + t * (int)(RGBA_GETBLUE(v1.dcDiffuse) - RGBA_GETBLUE(v0.dcDiffuse))),
                            (BYTE)(RGBA_GETALPHA(v0.dcDiffuse) + t * (int)(RGBA_GETALPHA(v1.dcDiffuse) - RGBA_GETALPHA(v0.dcDiffuse))));
}

void PVRRenderer::ClipN64Vertices(N64VERTEX *v, u32 dwV[])
{
    // Early out - Sind alle Vertices innerhalb der Clipping-Plane dann abbrechen
    if( m_fDist[dwV[0]] > 0.0f && m_fDist[dwV[1]] > 0.0f && m_fDist[dwV[2]] > 0.0f )
    {
        memcpy(&m_ucVertexBuffer[m_dwNumVertices], v, sizeof(N64VERTEX) * 3);
        m_dwNumVertices += 3;
        return;
    }

    // Zeiger auf den Speicherplatz für die geclippten Vertices zwecks Lesbarkeit speichern
    N64VERTEX *tmp = (N64VERTEX *)m_ucClipTmpBuffer;

    // Sutherland-Hodgeman-Algorithmus
    u32 dwNumVertices = 0;
    for( int i0 = 0; i0 < 3; i0++ )
    {
        // Index für den jeweils folgenden Vertex berechnen
        int i1 = (i0 + 1) % 3;

        // Alle Fälle des Sutherland-Hodgeman Algorithmus durchgehen
        if( m_fDist[dwV[i0]] <= 0.0f )
        {
            if( m_fDist[dwV[i1]] > 0.0f )
            {
                // Dieser Vertex ist außerhalb der ZNearPlane, der nächste innerhalb
                ClipN64Vertex(tmp[dwNumVertices++], v[i0], dwV[i0], v[i1], dwV[i1]);
                tmp[dwNumVertices++] = v[i1];
            }
        }
        else if( m_fDist[dwV[i1]] <= 0.0f )
        {
            // Dieser Vertex ist innerhalb der ZNearPlane, der nächste außerhalb
            ClipN64Vertex(tmp[dwNumVertices++], v[i0], dwV[i0], v[i1], dwV[i1]);
        }
        else
        {
            // Beide Vertices sind innerhalb der ZNearPlane
            tmp[dwNumVertices++] = v[i1];
        }
    }
    
    // Aus den geclippten Daten wieder Dreiecke erstellen
    memcpy(&m_ucVertexBuffer[m_dwNumVertices], tmp, sizeof(N64VERTEX) * 3);
    m_dwNumVertices += 3;
    if(dwNumVertices == 4)
    {
        m_ucVertexBuffer[m_dwNumVertices++] = tmp[0];
        m_ucVertexBuffer[m_dwNumVertices++] = tmp[2];
        m_ucVertexBuffer[m_dwNumVertices++] = tmp[3];
    }
}


bool PVRRenderer::AddTri(u32 dwV0, u32 dwV1, u32 dwV2)
{
#ifdef DC_GFXPROF
	GfxProfScope _gps( 3 );
#endif
	const f32 d0 = m_fDist[dwV0], d1 = m_fDist[dwV1], d2 = m_fDist[dwV2];
	const f32 w0 = m_fRHW[dwV0], w1 = m_fRHW[dwV1], w2 = m_fRHW[dwV2];
	const bool front = d0 > 0.0f && d1 > 0.0f && d2 > 0.0f;

	// Aucun sommet devant la camera
	if( !front && d0 <= 0.0f && d1 <= 0.0f && d2 <= 0.0f )
		return false;

	if( __builtin_expect( front && w0 > 0.0f && w1 > 0.0f && w2 > 0.0f, 1 ) )
	{
		const f32 x0 = m_vecScreen[dwV0].x, y0 = m_vecScreen[dwV0].y;
		const f32 x1 = m_vecScreen[dwV1].x, y1 = m_vecScreen[dwV1].y;
		const f32 x2 = m_vecScreen[dwV2].x, y2 = m_vecScreen[dwV2].y;
		// Entierement hors du rectangle de decoupe : inutile d'aller plus loin
		if( x0 <= m_fScX0 && x1 <= m_fScX0 && x2 <= m_fScX0 ) return false;
		if( x0 >= m_fScX1 && x1 >= m_fScX1 && x2 >= m_fScX1 ) return false;
		if( y0 <= m_fScY0 && y1 <= m_fScY0 && y2 <= m_fScY0 ) return false;
		if( y0 >= m_fScY1 && y1 >= m_fScY1 && y2 >= m_fScY1 ) return false;
		// Faces cachees : inutile de les transmettre au PowerVR (y vers le bas a l'ecran)
		if( m_bCullFront || m_bCullBack )
		{
			const f32 area = ( x2 - x0 ) * ( y1 - y0 ) - ( x1 - x0 ) * ( y2 - y0 );
			if( m_bCullBack && area < 0.0f ) return false;
			if( m_bCullFront && area > 0.0f ) return false;
		}
	}

	// Cas courant : directement dans le tampon, sans copie
	N64VERTEX * v = front ? &m_ucVertexBuffer[ m_dwNumVertices ] : m_ucClipBuffer;
	if( m_bTextureEnable )
	{
		InitTLitVertex( v[0], dwV0 ); InitTLitVertex( v[1], dwV1 ); InitTLitVertex( v[2], dwV2 );
	}
	else
	{
		InitLitVertex( v[0], dwV0 ); InitLitVertex( v[1], dwV1 ); InitLitVertex( v[2], dwV2 );
	}
	if( front )
	{
		m_dwNumVertices += 3;
		return true;
	}
	u32 dwV[] = { dwV0, dwV1, dwV2 };
	ClipN64Vertices( m_ucClipBuffer, dwV );
	return true;
}

void PVRRenderer::StoreTris(N64VERTEX *v, u32 count, bool pt)
{
	u8 *& ptr = pt ? m_pPTBufferPtr : m_pVertexBufferPtr;
	u8 * base = pt ? m_pPTBuffer : m_pVertexBuffer;
	const u32 cap = pt ? PT_BUFFER_SIZE : TR_BUFFER_SIZE;
	if( (u32)( ptr - base ) + sizeof(pvr_poly_hdr_t) + count * sizeof(pvr_vertex_t) >= cap )
		return;		// tampon plein : on perd ces triangles plutot que d'ecraser la memoire
#ifdef DC_GFXPROF
	GfxProfAlways _gpa( 6 ); gGfxProfCnt[6] += count;
#endif
    // Sicherstellen, dass die Vertices noch in den VertexBuffer passen

	// Polygon-Header im VertexBuffer speichern
	pvr_poly_hdr_t *hdrPtr = (pvr_poly_hdr_t *)ptr;
	*hdrPtr = hdr;
	hdrPtr++;	

	// Zeiger auf den VertexBuffer speichern
	pvr_vertex_t *vert = (pvr_vertex_t *)hdrPtr;

	for( u32 i = 0; i + 2 < count; i += 3, v += 3 )
	{
		WriteVertex( vert++, v, PVR_CMD_VERTEX );
		WriteVertex( vert++, v + 1, PVR_CMD_VERTEX );
		WriteVertex( vert++, v + 2, PVR_CMD_VERTEX_EOL );
	}

	ptr = (uint8_t *)vert;
}

inline void PVRRenderer::FlushN64Vertices(pvr_dr_state_t &dr_state, N64VERTEX *v, u32 count)
{
#ifdef DC_GFXPROF
	GfxProfAlways _gpa( 5 ); gGfxProfCnt[5] += count;
#endif
	for( u32 i = 0; i + 2 < count; i += 3, v += 3 )
		for( int k = 0; k < 3; k++ )
		{
			pvr_vertex_t * vert = pvr_dr_target( dr_state );
			WriteVertex( vert, v + k, k == 2 ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX );
			pvr_dr_commit( vert );
		}
}

//*****************************************************************************
// Scissor N64 : les triangles qui depassent le rectangle de decoupe sont
// recoupes en espace ecran (Sutherland-Hodgman). 1/w est lineaire a l'ecran,
// u/w et v/w aussi : les textures gardent leur perspective.
//*****************************************************************************
static N64VERTEX sScOut[ 3072 ];
char gCurTexDesc[160] = "";

static inline void ScLerp( N64VERTEX & o, const N64VERTEX & a, const N64VERTEX & b, f32 t )
{
	o.pos.x = a.pos.x + ( b.pos.x - a.pos.x ) * t;
	o.pos.y = a.pos.y + ( b.pos.y - a.pos.y ) * t;
	o.pos.z = a.pos.z + ( b.pos.z - a.pos.z ) * t;
	f32 w = a.rhw + ( b.rhw - a.rhw ) * t;
	f32 iw = w != 0.0f ? 1.0f / w : 0.0f;
	o.tu = ( a.tu * a.rhw + ( b.tu * b.rhw - a.tu * a.rhw ) * t ) * iw;
	o.tv = ( a.tv * a.rhw + ( b.tv * b.rhw - a.tv * a.rhw ) * t ) * iw;
	o.rhw = w;
	u32 c = 0;
	for( int s = 0; s < 32; s += 8 )
	{
		s32 ca = ( a.dcDiffuse >> s ) & 255, cb = ( b.dcDiffuse >> s ) & 255;
		s32 r = ca + (s32)( ( cb - ca ) * t + 0.5f );
		c |= (u32)( r < 0 ? 0 : r > 255 ? 255 : r ) << s;
	}
	o.dcDiffuse = c;
}

static u32 ScClipEdge( const N64VERTEX * in, u32 n, N64VERTEX * out, int axis, f32 lim, bool keepGreater )
{
	u32 o = 0;
	for( u32 i = 0; i < n; i++ )
	{
		const N64VERTEX & a = in[i];
		const N64VERTEX & b = in[ i + 1 < n ? i + 1 : 0 ];
		f32 va = axis ? a.pos.y : a.pos.x, vb = axis ? b.pos.y : b.pos.x;
		bool ia = keepGreater ? va >= lim : va <= lim;
		bool ib = keepGreater ? vb >= lim : vb <= lim;
		if( ia ) out[o++] = a;
		if( ia != ib ) ScLerp( out[o++], a, b, ( lim - va ) / ( vb - va ) );
	}
	return o;
}

u32 PVRRenderer::ScissorTris( N64VERTEX * & v, u32 count )
{
	// Les bords de l'ecran : le PowerVR coupe lui-meme (sauf rendu dans une texture)
	extern bool gRdpOffscreen;
	const f32 far = gRdpOffscreen ? 0.0f : 1.0e9f;
	const f32 x0 = m_fScX0 <= 0.5f ? m_fScX0 - far : m_fScX0, y0 = m_fScY0 <= 0.5f ? m_fScY0 - far : m_fScY0;
	const f32 x1 = m_fScX1 >= 639.5f ? m_fScX1 + far : m_fScX1, y1 = m_fScY1 >= 479.5f ? m_fScY1 + far : m_fScY1;
	if( m_fScX0 <= 0.5f && m_fScY0 <= 0.5f && m_fScX1 >= 639.5f && m_fScY1 >= 479.5f ) return count;
	// Passe rapide : rien a faire si tout est dedans
	u32 i;
	for( i = 0; i < count; i++ )
		if( v[i].pos.x < x0 || v[i].pos.x > x1 || v[i].pos.y < y0 || v[i].pos.y > y1 ) break;
	if( i == count ) return count;

	u32 o = 0;
	for( u32 t = 0; t + 2 < count; t += 3 )
	{
		const N64VERTEX * tv = &v[t];
		f32 mnx = tv[0].pos.x, mxx = mnx, mny = tv[0].pos.y, mxy = mny;
		for( int k = 1; k < 3; k++ )
		{
			if( tv[k].pos.x < mnx ) mnx = tv[k].pos.x; if( tv[k].pos.x > mxx ) mxx = tv[k].pos.x;
			if( tv[k].pos.y < mny ) mny = tv[k].pos.y; if( tv[k].pos.y > mxy ) mxy = tv[k].pos.y;
		}
		if( mxx <= x0 || mnx >= x1 || mxy <= y0 || mny >= y1 ) continue;		// dehors
		if( o + 15 > sizeof( sScOut ) / sizeof( sScOut[0] ) ) break;
		if( mnx >= x0 && mxx <= x1 && mny >= y0 && mxy <= y1 )
		{
			sScOut[o++] = tv[0]; sScOut[o++] = tv[1]; sScOut[o++] = tv[2];
			continue;
		}
		N64VERTEX pa[9], pb[9];
		const N64VERTEX * in = tv; N64VERTEX * out = pa;
		u32 n = 3;
		#define SC_EDGE( need, axis, lim, keep )	if( need ) { n = ScClipEdge( in, n, out, axis, lim, keep ); if( n < 3 ) continue; in = out; out = out == pa ? pb : pa; }
		SC_EDGE( mnx < x0, 0, x0, true )
		SC_EDGE( mxx > x1, 0, x1, false )
		SC_EDGE( mny < y0, 1, y0, true )
		SC_EDGE( mxy > y1, 1, y1, false )
		for( u32 k = 1; k + 1 < n; k++ ) { sScOut[o++] = in[0]; sScOut[o++] = in[k]; sScOut[o++] = in[k+1]; }
	}
	v = sScOut;
	return o;
}

void PVRRenderer::FlushN64Tris(N64VERTEX *v, u32 count)
{
#ifdef DC_GFXPROF
	GfxProfScope _gps( 2 );
#endif

    extern bool gRdpOffscreen;
    const bool rtt = gRdpOffscreen;	// rendu dans une texture : gardes a part, voir RenderRtt
    count = ScissorTris( v, count );
    const u32 keep3D = sTris3D;
    // Sans Z-buffer, la N64 dessine dans l'ordre d'envoi. Le PowerVR trie par
    // profondeur : on donne a ces triangles une profondeur qui suit l'ordre,
    // au fond tant qu'aucune 3D avec Z-buffer n'est passee (fonds), devant
    // apres (interface). Chaque triangle est mis a l'echelle d'un seul facteur :
    // les rapports de 1/w, donc la perspective des textures, sont gardes.
    sPreLayer = !rtt && count && !m_bZBuffer && !sTris3D;
    if( sPreLayer )
    {
        sRectOrder++;
        f32 layer = 0.000001f + f32( sRectOrder ) * 0.000000001f;
#ifdef DC_DUMPVI
        { extern u32 CPU_GetVerticalInterruptCount(); u32 vi = CPU_GetVerticalInterruptCount(); if( vi >= DC_DUMPVI && vi < DC_DUMPVI + DC_DUMPN )
          dbgio_printf( "NOZ n=%lu rhw %d %d %d e-9 pos.z %d\n", count, (int)( v[0].rhw * 1e9f ), (int)( v[1].rhw * 1e9f ), (int)( v[2].rhw * 1e9f ), (int)( v[0].pos.z * 1000 ) ); }
#endif
        for( u32 i = 0; i < count; i++ ) v[i].rhw = layer;	// couche plate : l'ordre prime
    }
    else if( count && gRDPOtherMode.z_upd && !rtt )
        sTris3D = 1;
    (void)keep3D;
    // Early out - Falls alle Vertices geclippt wurden, dann bereits hier abbrechen
    if (count == 0)
        return;

    // Polygonheader neu kompilieren
    RecompileHeader();

    // Falls AlphaBlending aktiviert ist, müssen die Vertices zwischengespeichert werden
    // Test alpha N64 (seuil = alpha de la couleur de blend) : le PowerVR ne l'a
    // pas en liste translucide, on jette les triangles entierement sous le seuil
    // quand l'alpha ne depend pas de la texture
    if( m_bAlphaTestEnable && ( !mUseTexture || !mTexAlpha ) && ( gRDPOtherMode.alpha_compare == 1 || m_bAlphaBlendEnable ) )
    {
        u32 ref = gRDPOtherMode.alpha_compare == 1 ? m_dwAlphaRef : 0;
        u32 o = 0;
        for( u32 i = 0; i + 2 < count; i += 3 )
        {
            u32 a0 = VertexAlphaOut( v[i] ), a1 = VertexAlphaOut( v[i+1] ), a2 = VertexAlphaOut( v[i+2] );
            bool gone = ( a0 < ref && a1 < ref && a2 < ref ) || ( m_bAlphaBlendEnable && !( a0 | a1 | a2 ) );
            if( gone ) continue;
            if( o != i ) { v[o] = v[i]; v[o+1] = v[i+1]; v[o+2] = v[i+2]; }
            o += 3;
        }
        count = o;
        if( !count ) return;
    }
    if( m_bPunch )
    {
#ifdef DC_DUMPVI
	{ extern u32 CPU_GetVerticalInterruptCount(); u32 vi = CPU_GetVerticalInterruptCount(); if( vi >= DC_DUMPVI && vi < DC_DUMPVI + DC_DUMPN )
		dbgio_printf( "TRI PT [%s] n=%lu uv %d,%d %d,%d %d,%d (%d,%d) (%d,%d) col=%08lx om=%08lx mux=%08lx %08lx\n", gCurTexDesc, count, (int)(v[0].tu*100),(int)(v[0].tv*100),(int)(v[1].tu*100),(int)(v[1].tv*100),(int)(v[2].tu*100),(int)(v[2].tv*100), (int)v->pos.x, (int)v->pos.y, (int)v[2].pos.x, (int)v[2].pos.y, v->dcDiffuse, gRDPOtherMode._u32[0], gRDPMux.cmd0, gRDPMux.cmd1 ); }
#endif
        if( rtt ) return StoreRtt( v, count, 1 );
        return StoreTris( v, count, true );
    }
    if(m_bAlphaBlendEnable || m_bAlphaTestEnable)
	{
#ifdef DC_DUMPVI
	extern u32 CPU_GetVerticalInterruptCount();
	{ u32 vi = CPU_GetVerticalInterruptCount(); if( vi >= DC_DUMPVI && vi < DC_DUMPVI + DC_DUMPN )
		dbgio_printf( "TRI TR [%s] n=%lu cmb=%d tex=%d z=%d b=%d t=%d (%d,%d,%d/1000) (%d,%d) col=%08lx om=%08lx mux=%08lx %08lx\n", mUseTexture ? gCurTexDesc : "-", count, mCombine, mUseTexture, m_bZBuffer, m_bAlphaBlendEnable, m_bAlphaTestEnable, (int)v->pos.x, (int)v->pos.y, (int)( v->rhw * 1000 ), (int)v[2].pos.x, (int)v[2].pos.y, v->dcDiffuse, gRDPOtherMode._u32[0], gRDPMux.cmd0, gRDPMux.cmd1 ); }
#endif
        if( rtt ) return StoreRtt( v, count, 2 );
        return StoreTris(v, count);
	}
        
#ifdef DC_DUMPVI
	extern u32 CPU_GetVerticalInterruptCount();
	{ u32 vi = CPU_GetVerticalInterruptCount(); if( vi >= DC_DUMPVI && vi < DC_DUMPVI + DC_DUMPN )
		dbgio_printf( "TRI OP [%s] n=%lu cmb=%d tex=%d z=%d cyc=%d (%d,%d,%d/1000) (%d,%d) col=%08lx om=%08lx mux=%08lx %08lx cull=%d%d\n", mUseTexture ? gCurTexDesc : "-", count, mCombine, mUseTexture, m_bZBuffer, (int)gRDPOtherMode.cycle_type, (int)v->pos.x, (int)v->pos.y, (int)( v->rhw * 1000 ), (int)v[2].pos.x, (int)v[2].pos.y, v->dcDiffuse, gRDPOtherMode._u32[0], gRDPMux.cmd0, gRDPMux.cmd1, m_bCullFront, m_bCullBack ); }
#endif
    if( rtt ) return StoreRtt( v, count, 0 );
    // Polygon-Header festlegen
    pvr_prim( &hdr, sizeof(hdr) );

    // DirectRendering-State initialisieren
    pvr_dr_state_t dr_state;
    pvr_dr_init(dr_state);

    // Vertices rendern
    FlushN64Vertices(dr_state, v, count);
}

void PVRRenderer::FlushTris()
{
	// Only scale if not generated automatically
	if (m_bTextureEnable && !( m_bTextureGen && m_bLightingEnable ) )
	{
		for ( u32 v = 0; v < m_dwNumVertices; v++ )
		{
			m_ucVertexBuffer[v].tu = (m_ucVertexBuffer[v].tu * m_fShiftS - m_fTexLeft) * m_fInvTexWidth;
			m_ucVertexBuffer[v].tv = (m_ucVertexBuffer[v].tv * m_fShiftT - m_fTexTop) * m_fInvTexHeight;
		}
	}
	
    // Dreiecke rendern
    FlushN64Tris(m_ucVertexBuffer, m_dwNumVertices);
    
    // Anzahl Vertices zurücksetzen
    m_dwNumVertices = 0;
}
// Option du menu : brouillard N64 rendu par le PowerVR (repli : pas de brouillard)
bool gHwFog = true;
