//*****************************************************************************
// Dynarec MIPS R4300 -> SH4 pour Dreamcast (inclus par CPU.cpp)
//
// Par bloc de base, dans la RAM N64 vue par KSEG0. Registres SH4 :
//   r8-r11  : gGPR (4 bancs de 8 registres MIPS)     r12 : RAM hote - 0x80000000
//   r13     : cycles avant le prochain evenement      r14 : cop1[16]
//   r4-r7   : cache de registres MIPS (mot bas)       fr4-fr11 : cache FPU
//   r0-r3   : temporaires
// Le mot bas est ecrit tout de suite en memoire ; l'extension 64 bits est differee
// jusqu'a la sortie. Tout cas delicat (registres materiels, TLB, COP0...) sort vers
// l'interpreteur AVANT d'avoir modifie l'etat : il rejoue alors l'instruction.
//*****************************************************************************
#include <arch/cache.h>
#ifdef DC_DBLVERIFY
void DblCheck( u32 op );
#endif

#include "DiagDC.h"
// Mouchard des blocages (DC_STAT) : temps passe dans chaque tache depuis la derniere trame
#ifdef DC_STAT
u32 gHang[ 12 ];		// 0 traduction us, 1 blocs, 2 retraits us, 3 appels, 4 verif us, 5 rom us, 6 segments, 7 dma ko
struct SHang { u64 t; int k; SHang( int k_ ) : t( timer_us_gettime64() ), k( k_ ) {} ~SHang() { gHang[ k ] += u32( timer_us_gettime64() - t ); gHang[ k + 1 ]++; } };
#define HANG( k ) SHang hang_( k )
#else
#define HANG( k )
#endif
namespace SH4
{
enum { JIT_BYTES = 2560 * 1024, JIT_HASH = 16384, JIT_MAXOPS = 40 };
enum EKind { K_INTERP = 0, K_EVENT = 1, K_LINK = 2, K_MISS = 3 };
enum EHi { HI_MEM = 0, HI_SIGN = 1, HI_ZERO = 2, HI_OK = 3 };	// OK : deja ecrit et extension de signe connue

struct SEntry { u32 pc; u32 code; };		// code == 1 : a interpreter (dans sTable, pc | 2 : la recherche native l'ignore)
struct SRet { u32 pc; s32 count; u32 kind; u32 * link; };

static u8 *		sBuf = NULL;
static u16 *	sP = NULL;
static u16 *	sStart = NULL;
static SEntry	sTable[ JIT_HASH ] __attribute__((aligned(32)));
static SRet		sRet __attribute__((aligned(32)));
static u8		sPage[ 1024 ];
static u16		sPageLo[ 1024 ], sPageHi[ 1024 ];	// plage exacte du code compile dans chaque page
static void MarkCode( u32 a, u32 b )				// [a, b[ adresses N64
{
	a &= 0x1FFFFFFF; b &= 0x1FFFFFFF;
	for( u32 p = a >> 12; p <= ( b - 1 ) >> 12 && p < 1024; p++ )
	{
		u32 lo = p == ( a >> 12 ) ? a & 0xFFF : 0, hi = p == ( ( b - 1 ) >> 12 ) ? ( ( b - 1 ) & 0xFFF ) + 1 : 0x1000;
		if( lo < sPageLo[p] ) sPageLo[p] = lo;
		if( hi > sPageHi[p] ) sPageHi[p] = hi;
	}
}
static SEntry	sAll[ 16384 ];
// Fin et empreinte du code MIPS de chaque bloc (verification apres un vidage du cache d'instructions)
struct SExt { u32 end; u32 sum; };
static SExt	sAllExt[ 16384 ];
static u32	sLastEnd = 0, sLastSum = 0;
static inline u32 CodeSum( u32 a, u32 b ) { u32 h = 0x9e3779b9; for( u32 p = a & 0x7ffffc; p < ( b & 0x7ffffc ) && p < 0x800000; p += 4 ) h = ( ( h << 5 ) | ( h >> 27 ) ) ^ g_pu32RamBase[ p >> 2 ]; return h; }		// tous les blocs : sTable n'en est que le cache direct
static u32		sNAll = 0;
// Blocs de chaque page de 4 Ko (chaines d'indices de sAll) : les retirer sans parcourir toutes les tables. A chaque scene, Zelda signale son
// nouveau code par lignes de 32 octets : 578 parcours complets de suite, soit 0,6 s d'arret.
static u16		sPageHead[ 1024 ], sPageNext[ 16384 ];
static inline void PageAdd( u32 k )
{
	const u32 p = ( sAll[k].pc & 0x1FFFFFFF ) >> 12;
	if( p < 1024 ) { sPageNext[k] = sPageHead[p]; sPageHead[p] = u16( k ); }
}
static bool		sAny = false;
static u32 *	sLastLink = NULL;
static u32		sExit[4], sIndirect;
static s32		(*sEnter)( u32 code, s32 count ) = NULL;
u32				sMissKind[3];
u32				sNExt;
u32				sBlocks = 0, sFlushes = 0, sInterp = 0, sLinks = 0, sMiss = 0, sWhy[ 256 ], sWhyPc[ 256 ];

//--- assembleur ----------------------------------------------------------------
static inline void E( u32 w ) { *sP++ = (u16)w; }
#define NM( n, m ) ( ( (n) << 8 ) | ( (m) << 4 ) )
static inline void MOV( int m, int n )	{ if( m != n ) E( 0x6003 | NM( n, m ) ); }
static inline void MOVI( int i, int n )	{ E( 0xE000 | ( n << 8 ) | ( i & 255 ) ); }
static inline void ADDI( int i, int n )	{ if( i ) E( 0x7000 | ( n << 8 ) | ( i & 255 ) ); }
static inline void ADD( int m, int n )	{ E( 0x300C | NM( n, m ) ); }
static inline void LDL( int d, int m, int n )	{ E( 0x5000 | NM( n, m ) | ( d >> 2 ) ); }
static inline void STL( int m, int d, int n )	{ E( 0x1000 | NM( n, m ) | ( d >> 2 ) ); }
static inline void NOP()				{ E( 0x0009 ); }
static inline void JMP( int n )			{ E( 0x402B | ( n << 8 ) ); }

struct SLit { u16 * at; u32 v; };
static SLit	sLit[ 256 ];
static int	sNLit;

static void Pool()
{
	if( (u32)sP & 2 ) NOP();
	u32 * p = (u32 *)sP;
	int nv = 0;
	for( int i = 0; i < sNLit; i++ )
	{
		int j = 0;
		while( j < nv && p[j] != sLit[i].v ) j++;
		if( j == nv ) p[ nv++ ] = sLit[i].v;
		u32 base = ( (u32)sLit[i].at & ~3u ) + 4;
		*sLit[i].at |= ( ( (u32)&p[j] - base ) >> 2 ) & 255;
	}
	sNLit = 0;
	sP = (u16 *)( p + nv );
}
static void Lit( u32 v, int n )
{
	sLit[ sNLit ].at = sP; sLit[ sNLit++ ].v = v;
	E( 0xD000 | ( n << 8 ) );
}
static void LI( u32 v, int n )
{
	if( (s32)v >= -128 && (s32)v <= 127 ) MOVI( v, n );
	else if( v < 256 ) { MOVI( v, n ); E( 0x600C | NM( n, n ) ); }
	else Lit( v, n );
}
// A appeler entre deux instructions MIPS : vide les litteraux avant la limite de portee
static void PoolCheck( bool falls )
{
	if( sNLit && ( (u8 *)sP - (u8 *)sLit[0].at > 560 || sNLit > 200 ) )
	{
		if( falls )
		{
			u16 * b = sP; E( 0xA000 ); NOP();
			Pool();
			*b |= ( ( sP - b ) - 2 ) & 0xFFF;
		}
		else Pool();
	}
}
static inline void Patch8( u16 * b )	{ *b |= ( ( sP - b ) - 2 ) & 0xFF; }
static inline void Patch12( u16 * b )	{ *b |= ( ( sP - b ) - 2 ) & 0xFFF; }

//--- etat de compilation ---------------------------------------------------------
#ifndef DC_NSLOT
#define DC_NSLOT 4
#endif
enum { NSLOT = DC_NSLOT };
static int	sSlot[NSLOT], sAge[NSLOT], sTick;		// r4-r7 (+ r14)
static inline int SR( int i )	{ return i < 4 ? 4 + i : 14; }	// case -> registre SH4
static inline int RS( int r )	{ return r == 14 ? 4 : r - 4; }	// registre SH4 -> case
static u32	sDirty;							// mot bas pas encore ecrit en memoire (ecriture differee)
static int	sFSlot[8], sFAge[8];			// fr4-fr11
static u32	sFDirty;						// registre flottant pas encore ecrit en memoire
static u8	sHi[32], sVer[32], sKnown[32];
static u32	sConst[32];
static bool	sFpuOk;
static u32	sPin;
static u32	sFpuBits;

struct SStub { u16 * at; u32 pc; int n; u8 hi[32]; u32 dirty; int slot[NSLOT]; u32 link; u32 fdirty; int fslot[8]; };
static SStub	sStub[ 64 ];
static int		sNStub;

static inline int Bank( int m )	{ return 8 + ( m >> 3 ); }
static inline int Off( int m )	{ return ( m & 7 ) * 8; }

static int AllocSlot()
{
	int best = -1;
	for( int i = 0; i < NSLOT; i++ )
	{
		if( sPin & ( 1 << i ) ) continue;
		if( sSlot[i] < 0 ) { best = i; break; }
		if( best < 0 || sAge[i] < sAge[best] ) best = i;
	}
	if( sDirty & ( 1 << best ) ) { STL( SR( best ), Off( sSlot[best] ), Bank( sSlot[best] ) ); sDirty &= ~( 1 << best ); }
	sSlot[best] = -1; sAge[best] = ++sTick; sPin |= 1 << best;
	return best;
}
static int Get( int m )		// registre SH4 contenant le mot bas de m
{
	for( int i = 0; i < NSLOT; i++ )
		if( sSlot[i] == m ) { sAge[i] = ++sTick; sPin |= 1 << i; return SR( i ); }
	int s = AllocSlot();
	sSlot[s] = m;
	if( m == 0 ) MOVI( 0, SR( s ) );
	else if( sKnown[m] && (s32)sConst[m] >= -128 && (s32)sConst[m] <= 127 ) MOVI( sConst[m], SR( s ) );
	else LDL( Off( m ), Bank( m ), SR( s ) );
	return SR( s );
}
static int New()	{ return SR( AllocSlot() ); }
static void Set( int m, int reg, int hi )
{
	for( int i = 0; i < NSLOT; i++ ) if( sSlot[i] == m && i != RS( reg ) ) { sSlot[i] = -1; sDirty &= ~( 1 << i ); }
	if( m == 0 ) { sSlot[ RS( reg ) ] = -1; sDirty &= ~( 1 << RS( reg ) ); return; }
	sSlot[ RS( reg ) ] = m; sHi[m] = hi; sVer[m] = 0; sKnown[m] = 0;
	sDirty |= 1 << RS( reg );					// ecrit plus tard (sortie, eviction)
}
static void FStoreMem( int f, int fr )	{ MOVI( f * 8 - 128, 0 ); E( 0xF007 | NM( 14, fr ) ); }		// (r0 perdu)
static void FFlushAll( u32 dirty, const int * slot )	{ for( int i = 0; i < 8; i++ ) if( dirty & ( 1 << i ) ) FStoreMem( slot[i], 4 + i ); }
static void FlushLow()
{
	FFlushAll( sFDirty, sFSlot ); sFDirty = 0;
	for( int i = 0; i < NSLOT; i++ )
		if( sDirty & ( 1 << i ) ) STL( SR( i ), Off( sSlot[i] ), Bank( sSlot[i] ) );
	sDirty = 0;
}
// k31 : registre contenant -31 (shad : extension de signe en 1 instruction), ou -1
static bool sZeroR3 = false;		// r3 vaut 0 (sorties : plusieurs mots hauts nuls a ecrire)
static void FlushHiReg( int m, u8 * hi, bool cached, int k31 = -1 )
{
	if( hi[m] == HI_SIGN )
	{
		int s = -1;
		if( cached ) for( int i = 0; i < NSLOT; i++ ) if( sSlot[i] == m ) s = SR( i );
		if( s >= 0 ) MOV( s, 1 ); else LDL( Off( m ), Bank( m ), 1 );
		if( k31 >= 0 ) E( 0x410C | ( k31 << 4 ) );	// shad k31,r1
		else { E( 0x4100 ); E( 0x311A ); }			// shll r1 ; subc r1,r1
		STL( 1, Off( m ) + 4, Bank( m ) );
	}
	else if( hi[m] == HI_ZERO ) { if( sZeroR3 ) STL( 3, Off( m ) + 4, Bank( m ) ); else { MOVI( 0, 1 ); STL( 1, Off( m ) + 4, Bank( m ) ); } }
	else return;
	hi[m] = HI_OK;
}
static void FlushHiAll( u8 * hi, bool cached )
{
	int n = 0, z = 0;
	for( int m = 1; m < 32; m++ ) { if( hi[m] == HI_SIGN ) n++; else if( hi[m] == HI_ZERO ) z++; }
	int k = -1;
	if( n >= 2 ) { MOVI( -31, 2 ); k = 2; }		// r2 libre aux points de sortie
	if( z >= 2 ) { MOVI( 0, 3 ); sZeroR3 = true; }	// r3 aussi
	for( int m = 1; m < 32; m++ ) FlushHiReg( m, hi, cached, k );
	sZeroR3 = false;
}
static void FlushHi()	{ FlushLow(); FlushHiAll( sHi, true ); }
static inline bool HiKnown( int m )	{ return m == 0 || sHi[m] != HI_MEM; }
static void LoadHi( int m, int n )		// mot haut -> r_n (r1 a r3)
{
	if( m == 0 ) { MOVI( 0, n ); return; }
	FlushHiReg( m, sHi, true );
	LDL( Off( m ) + 4, Bank( m ), n );
}
static void Forget()
{
	sDirty = 0; sFDirty = 0;
	for( int i = 0; i < NSLOT; i++ ) sSlot[i] = -1;
	for( int i = 0; i < 8; i++ ) sFSlot[i] = -1;
}

//--- FPU ---
static u32 sFPin;
static int FAlloc()
{
	int best = -1;
	for( int i = 0; i < 8; i++ )
	{
		if( sFPin & ( 1 << i ) ) continue;
		if( sFSlot[i] < 0 ) { best = i; break; }
		if( best < 0 || sFAge[i] < sFAge[best] ) best = i;
	}
	if( sFDirty & ( 1 << best ) ) { FStoreMem( sFSlot[best], 4 + best ); sFDirty &= ~( 1 << best ); }
	sFSlot[best] = -1; sFAge[best] = ++sTick; sFPin |= 1 << best;
	return best;
}
static int FGet( int f )
{
	for( int i = 0; i < 8; i++ )
		if( sFSlot[i] == f ) { sFAge[i] = ++sTick; sFPin |= 1 << i; return 4 + i; }
	int s = FAlloc();
	sFSlot[s] = f;
	MOVI( f * 8 - 128, 0 );
	E( 0xF006 | NM( 4 + s, 14 ) );
	return 4 + s;
}
static void FDrop( int f )	{ for( int i = 0; i < 8; i++ ) if( sFSlot[i] == f ) { sFSlot[i] = -1; sFDirty &= ~( 1 << i ); } }
static void FSync( int f )	{ for( int i = 0; i < 8; i++ ) if( sFSlot[i] == f && ( sFDirty & ( 1 << i ) ) ) { FStoreMem( f, 4 + i ); sFDirty &= ~( 1 << i ); } }
static void FSet( int f, int fr )
{
	FDrop( f );
	sFSlot[ fr - 4 ] = f; sFDirty |= 1 << ( fr - 4 );		// ecrit plus tard (sortie, eviction)
}

//--- sorties -----------------------------------------------------------------------
// Saut vers la sortie "interpreteur" : T=1 signifie que tout va bien
static void SlowUnlessT( u32 pc, int n )
{
	E( 0x8901 );								// bt +1 instruction apres le nop
	SStub & s = sStub[ sNStub++ ];
	s.at = sP; s.pc = pc; s.n = n; memcpy( s.hi, sHi, 32 ); s.dirty = sDirty; memcpy( s.slot, sSlot, sizeof( sSlot ) ); s.fdirty = sFDirty; memcpy( s.fslot, sFSlot, sizeof( sFSlot ) ); s.link = 0;
	E( 0xA000 ); NOP();
}
// Sortie laterale liee (branche prise au milieu d'un bloc etendu) : saute si T == t ;
// l'etat (registres sales, mots hauts) est vide dans le stub, hors du chemin principal
static void SideExit( u32 target, int n, bool t )
{
	E( t ? 0x8B01 : 0x8901 );
	SStub & s = sStub[ sNStub++ ];
	s.at = sP; s.pc = target; s.n = n; memcpy( s.hi, sHi, 32 ); s.dirty = sDirty; memcpy( s.slot, sSlot, sizeof( sSlot ) ); s.fdirty = sFDirty; memcpy( s.fslot, sFSlot, sizeof( sFSlot ) ); s.link = 1;
	E( 0xA000 ); NOP();
}
static void ExitLink( u32 pc, int n );
static void EmitStubs()
{
	for( int i = 0; i < sNStub; i++ )
	{
		PoolCheck( false );
		SStub & s = sStub[i];
		Patch12( s.at );
		for( int i = 0; i < NSLOT; i++ ) if( s.dirty & ( 1 << i ) ) STL( SR( i ), Off( s.slot[i] ), Bank( s.slot[i] ) );
		FFlushAll( s.fdirty, s.fslot );
		FlushHiAll( s.hi, false );
		if( s.link ) { ExitLink( s.pc, s.n ); continue; }
		Lit( s.pc, 4 );
		Lit( sExit[ s.n < 0 ? K_EVENT : K_INTERP ], 1 );
		JMP( 1 );
		if( s.n > 0 ) ADDI( -s.n, 13 ); else NOP();
	}
	sNStub = 0;
}
static void ExitLink( u32 pc, int n )
{
	if( (u32)sP & 2 ) NOP();
	E( 0xD101 );								// mov.l @(4,pc),r1 : cible
	E( 0x410B );								// jsr @r1 : pr = &lien (lu par la sortie K_LINK tant que rien n'est lie)
	E( 0x7D00 | ( -n & 255 ) );					// add #-n,r13
	NOP();
	u32 * d = (u32 *)sP;
	d[0] = sExit[ K_LINK ]; d[1] = pc;
	sP += 4;
}

//--- instructions simples -----------------------------------------------------------
#define iRS ( ( op >> 21 ) & 31 )
#define iRT ( ( op >> 16 ) & 31 )
#define iRD ( ( op >> 11 ) & 31 )
#define iSA ( ( op >> 6 ) & 31 )
#define iIMM ( (s32)(s16)op )
enum { ADR_MI_MASK = 0xA430000Cu };

static bool IsBranch( u32 op )
{
	u32 o = op >> 26;
	if( o == 0 ) return ( op & 63 ) == 8 || ( op & 63 ) == 9;
	return o == 1 || ( o >= 2 && o <= 7 ) || ( o >= 20 && o <= 23 ) || ( o == 17 && iRS == 8 );
}
// 0 : non gere, 1 : natif, 2 : appel du gestionnaire d'origine (sans exception possible)
static int Class( u32 op )
{
	switch( op >> 26 )
	{
	case 0:
		switch( op & 63 )
		{
		case 0: case 2: case 3: case 4: case 6: case 7: case 16: case 18: case 24: case 25:
		case 32: case 33: case 34: case 35: case 36: case 37: case 38: case 39: case 42: case 43: return 1;
		case 17: case 19: case 20: case 22: case 23: case 26: case 27: case 28: case 29: case 30: case 31:
		case 44: case 45: case 46: case 47: case 56: case 58: case 59: case 60: case 62: case 63: return 2;
		}
		return 0;
	case 8: case 9: case 10: case 11: case 12: case 13: case 14: case 15:
	case 32: case 33: case 35: case 36: case 37: case 40: case 41: case 43: case 55: case 63:
	case 49: case 57: return 1;
	case 24: case 25: return 2;
	case 34: case 38: case 42: case 46: return 1;	// LWL LWR SWL SWR : adresse verifiee puis gestionnaire d'origine
	case 47: return ( iRT & 3 ) ? 1 : 0;		// CACHE : seules les operations cache I comptent
	case 16: return iRS == 0 && iRD != C0_COUNT && iRD != C0_RAND ? 2 : 0;	// MFC0
	case 53: case 61: return ( sFpuBits & 4 ) ? 0 : 1;
	case 17:
		switch( iRS )
		{
		case 0: case 4: return 1;
		case 1: case 2: case 5: case 6: return 2;
		case 16:
			switch( op & 63 ) { case 0: case 1: case 2: case 4: case 5: case 6: case 7: case 13: case 50: case 60: case 62: return 1;
#ifndef DC_NODBL
			case 33: return ( sFpuBits & 4 ) ? 2 : 1;
#endif
			}
			return 2;
#ifndef DC_NODBL
		case 17:	// format D (FR=0) : calcule par le SH4 en double precision
			if( sFpuBits & 4 ) return 2;
			switch( op & 63 ) { case 0: case 1: case 2: case 3: case 5: case 6: case 7: case 32: case 50: case 60: case 62: return 1; }
			return 2;
		case 21: return 2;
		case 20: return ( op & 63 ) == 32 || ( ( op & 63 ) == 33 && !( sFpuBits & 4 ) ) ? 1 : 2;
#else
		case 17: case 21: return 2;
		case 20: return ( op & 63 ) == 32 ? 1 : 2;
#endif
		}
		return 0;
	}
	return 0;
}
static int Dest( u32 op )	// registre entier ecrit (0 : aucun)
{
	u32 o = op >> 26;
	if( o == 0 ) return ( ( op & 63 ) >= 24 && ( op & 63 ) <= 31 ) || ( op & 63 ) == 17 || ( op & 63 ) == 19 ? 0 : iRD;
	if( ( o >= 8 && o <= 15 ) || o == 24 || o == 25 || ( o >= 32 && o <= 38 ) || o == 55 ) return iRT;
	if( ( o == 17 && iRS <= 2 ) || ( o == 16 && iRS == 0 ) ) return iRT;
	return 0;
}
static bool Reads( u32 op, int m )
{
	if( m == 0 ) return false;
	return (int)iRS == m || (int)iRT == m;		// prudent : peut dire vrai a tort
}

// Verifie que COP1 est actif (et en meme mode FR qu'a la compilation)
static void FpuCheck( u32 pc, int n )
{
	if( sFpuOk ) return;
	Lit( (u32)&g_qwCPR[0][C0_SR]._u32[0] + 3, 1 );
	E( 0x6010 );								// mov.b @r1,r0 (octet haut de SR)
	E( 0xC924 );								// and #0x24,r0
	E( 0x8800 | ( 0x20 | sFpuBits ) );			// cmp/eq
	SlowUnlessT( pc, n );
	sFpuOk = true;
}

// Adresse N64 -> r0, verifiee dans la RAM KSEG0
static void Addr( u32 op, u32 pc, int n )
{
	int b = iRS;
	if( sKnown[b] && b )
		LI( sConst[b] + iIMM, 0 );
	else
	{
		MOV( Get( b ), 0 );
		if( iIMM >= -128 && iIMM <= 127 ) ADDI( iIMM, 0 );
		else { LI( iIMM, 1 ); ADD( 1, 0 ); }
	}
	bool ok = sKnown[b] ? ( sConst[b] + iIMM - 0x80000000u ) < gRamSize : sVer[b] != 0;
	if( !ok )
	{
		Lit( 0x80000000u - gRamSize, 1 );		// bits 30 a 22 (23) nuls : RAM en KSEG0 (0x00000000 en est le miroir : r12 + adresse)
		E( 0x2008 | NM( 0, 1 ) );				// tst r1,r0
		SlowUnlessT( pc, n );
		if( !sKnown[b] ) sVer[b] = 1;
	}
}

static void CallHandler( u32 op )
{
	FlushHi();
	LI( op, 4 );
	CPU_Instruction f = R4300Instruction[ op >> 26 ];
	if( ( op >> 26 ) == 0 ) f = R4300SpecialInstruction[ op & 63 ];
	else if( ( op >> 26 ) == 17 ) f = R4300_CoPro1;
	else if( ( op >> 26 ) == 16 ) f = R4300_CoPro0;
	Lit( (u32)f, 1 );
	E( 0x410B ); NOP();
	Forget();
	int d = Dest( op );
	if( d ) { sHi[d] = HI_MEM; sVer[d] = 0; sKnown[d] = 0; }
}

static void Logic( u32 op, u32 enc, bool nor )
{
	int rs = iRS, rt = iRT, rd = iRD;
	int hk = HI_MEM;
	if( HiKnown( rs ) && HiKnown( rt ) ) hk = HI_SIGN;
	else if( rd )
	{
		LoadHi( rs, 2 ); LoadHi( rt, 3 );
		E( enc | NM( 3, 2 ) );
		if( nor ) E( 0x6007 | NM( 3, 3 ) );
	}
	int a = Get( rs ), b = Get( rt ), d = New();
	if( rt == 0 && enc != 0x2009 ) MOV( a, d );
	else if( rs == 0 && enc != 0x2009 ) MOV( b, d );
	else { MOV( a, d ); E( enc | NM( d, b ) ); }
	if( nor ) E( 0x6007 | NM( d, d ) );
	Set( rd, d, hk );
	if( rd && hk == HI_MEM ) STL( 3, Off( rd ) + 4, Bank( rd ) );
}

static void Shift( int rt, int rd, int amount, bool arith )	// > 0 gauche, < 0 droite
{
	int a = Get( rt ), d = New();
	MOV( a, d );
	switch( amount )
	{
	case 0: break;
	case 1: E( 0x4000 | ( d << 8 ) ); break;
	case 2: E( 0x4008 | ( d << 8 ) ); break;
	case 8: E( 0x4018 | ( d << 8 ) ); break;
	case 16: E( 0x4028 | ( d << 8 ) ); break;
	default:
		if( !arith && amount == -16 ) E( 0x4029 | ( d << 8 ) );
		else if( !arith && amount == -2 ) E( 0x4009 | ( d << 8 ) );
		else { MOVI( amount, 1 ); E( ( arith ? 0x400C : 0x400D ) | NM( d, 1 ) ); }
	}
	Set( rd, d, HI_SIGN );
}

static void SetC()		// bit C de FCR31 := r2 (0/1)
{
	Lit( (u32)&g_qwCCR[1][31]._u32[0], 1 );
	E( 0x6012 );								// mov.l @r1,r0
	Lit( ~(u32)FPCSR_C, 3 );
	E( 0x2039 | ( 0 << 8 ) );					// and r3,r0
	MOVI( 23, 3 ); E( 0x400D | NM( 2, 3 ) );	// shld r3,r2
	E( 0x202B );								// or r2,r0
	E( 0x2102 );								// mov.l r0,@r1
}

// Double N64 (FR=0 : mot bas dans f, mot haut dans f+1) <-> DR du SH4 (FRpair = haut, FRimpair = bas)
static void DLoad( int f, int dr )
{
	FSync( f ); FSync( f + 1 );
	MOVI( ( f + 1 ) * 8 - 128, 0 ); E( 0xF006 | NM( dr, 14 ) );
	MOVI( f * 8 - 128, 0 ); E( 0xF006 | NM( dr + 1, 14 ) );
}
#ifdef DC_DBLVERIFY
u32 sDblChk[2];
static void ChkStore( int fr0 )		// resultat natif -> sDblChk (verification contre l'interpreteur)
{
	Lit( (u32)sDblChk, 2 ); E( 0xF00A | NM( 2, fr0 ) ); ADDI( 4, 2 ); E( 0xF00A | NM( 2, fr0 + 1 ) );
}
#endif
static void DStore( int f, int dr )
{
#ifdef DC_DBLVERIFY
	ChkStore( dr ); return;
#endif
	FDrop( f ); FDrop( f + 1 );
	MOVI( ( f + 1 ) * 8 - 128, 0 ); E( 0xF007 | NM( 14, dr ) );
	MOVI( f * 8 - 128, 0 ); E( 0xF007 | NM( 14, dr + 1 ) );
}
static void PrOn()	{ E( 0x016A ); MOVI( 8, 2 ); E( 0x4228 ); E( 0x221B ); E( 0x426A ); }	// sts fpscr,r1 ; r2 = r1 | PR ; lds r2,fpscr
static void PrOff()	{ E( 0x416A ); }													// lds r1,fpscr
static bool OpDouble( u32 op )
{
	const int fs = iRD, ft = iRT, fd = iSA, rs = iRS;
	if( rs == 16 )		// CVT.D.S
	{
		int a = FGet( fs ); E( 0xF01D | ( a << 8 ) );
		PrOn(); E( 0xF0AD ); PrOff();				// fcnvsd fpul,dr0
		DStore( fd, 0 ); return true;
	}
	if( rs == 20 )		// CVT.D.W
	{
		int a = FGet( fs ); E( 0xF01D | ( a << 8 ) );
		PrOn(); E( 0xF02D ); PrOff();				// float fpul,dr0
		DStore( fd, 0 ); return true;
	}
	switch( op & 63 )
	{
	case 0: case 1: case 2: case 3:
		DLoad( fs, 0 ); DLoad( ft, 2 );
		PrOn(); E( 0xF020 | ( op & 3 ) ); PrOff();	// fadd/fsub/fmul/fdiv dr2,dr0
		DStore( fd, 0 ); return true;
	case 6:		// MOV.D
		DLoad( fs, 0 ); DStore( fd, 0 ); return true;
	case 5: case 7:
		DLoad( fs, 0 );
		PrOn(); E( ( op & 63 ) == 5 ? 0xF05D : 0xF04D ); PrOff();
		DStore( fd, 0 ); return true;
	case 32:	// CVT.S.D
		{
			DLoad( fs, 0 );
			PrOn(); E( 0xF0BD ); PrOff();			// fcnvds dr0,fpul
#ifdef DC_DBLVERIFY
			E( 0x025A ); Lit( (u32)sDblChk, 3 ); E( 0x2322 ); return true;	// sts fpul,r2 ; mov.l r2,@r3
#endif
			int d = 4 + FAlloc(); E( 0xF00D | ( d << 8 ) ); FSet( fd, d );
		}
		return true;
	case 50: case 60: case 62:
		DLoad( fs, 0 ); DLoad( ft, 2 );
		PrOn();
		if( ( op & 63 ) == 50 ) { E( 0xF024 ); E( 0x0229 ); }			// fcmp/eq dr2,dr0 ; movt r2
		else if( ( op & 63 ) == 60 ) { E( 0xF205 ); E( 0x0229 ); }		// fcmp/gt dr0,dr2 (fs < ft)
		else { E( 0xF205 ); E( 0x0229 ); E( 0xF204 ); E( 0x0329 ); E( 0x223B ); }
		PrOff();
#ifdef DC_DBLVERIFY
		Lit( (u32)sDblChk, 3 ); E( 0x2322 ); return true;
#endif
		SetC(); return true;
	}
	return false;
}
static void Op( u32 op, u32 pc, int n )
{
	sPin = 0; sFPin = 0;
	const int rs = iRS, rt = iRT, rd = iRD;
	if( ( op >> 26 ) == 17 || ( op >> 26 ) == 49 || ( op >> 26 ) == 57 || ( op >> 26 ) == 53 || ( op >> 26 ) == 61 )
		FpuCheck( pc, n );
	if( Class( op ) == 2 ) { CallHandler( op ); return; }

	switch( op >> 26 )
	{
	case 0:
		switch( op & 63 )
		{
		case 0:		if( rd ) Shift( rt, rd, iSA, false ); return;
		case 2:		if( rd ) Shift( rt, rd, -(int)iSA, false ); return;
		case 3:		if( rd ) Shift( rt, rd, -(int)iSA, true ); return;
		case 4: case 6: case 7:
			{
				int s = Get( rs ), a = Get( rt ), d = New();
				MOV( s, 0 ); E( 0xC91F );		// and #31,r0
				if( ( op & 63 ) != 4 ) E( 0x600B );	// neg r0,r0
				MOV( a, d ); E( ( ( op & 63 ) == 7 ? 0x400C : 0x400D ) | NM( d, 0 ) );
				Set( rd, d, HI_SIGN );
			}
			return;
		case 16: case 18:
			if( rd )
			{
				Lit( (u32)( ( op & 63 ) == 16 ? &gCPUState.MultHi : &gCPUState.MultLo ), 1 );
				int d = New();
				LDL( 0, 1, d ); LDL( 4, 1, 2 );
				Set( rd, d, HI_MEM );
				STL( 2, Off( rd ) + 4, Bank( rd ) );
			}
			return;
		case 24: case 25:
			{
				int a = Get( rs ), b = Get( rt );
				E( ( ( op & 63 ) == 24 ? 0x300D : 0x3005 ) | NM( b, a ) );
				Lit( (u32)&gCPUState.MultLo, 1 );
				int hiOff = (int)( (u32)&gCPUState.MultHi - (u32)&gCPUState.MultLo );
				E( 0x021A ); E( 0x030A );		// sts macl,r2 ; sts mach,r3
				STL( 2, 0, 1 ); STL( 3, hiOff, 1 );
				E( 0x4200 ); E( 0x322A ); STL( 2, 4, 1 );
				E( 0x4300 ); E( 0x333A ); STL( 3, hiOff + 4, 1 );
			}
			return;
		case 32: case 33:
			if( rd )
			{
				int a = Get( rs ), b = Get( rt ), d = New();
				if( rt == 0 ) MOV( a, d ); else if( rs == 0 ) MOV( b, d ); else { MOV( a, d ); ADD( b, d ); }
				bool v = ( rt == 0 && sVer[rs] ) || ( rs == 0 && sVer[rt] );
				Set( rd, d, HI_SIGN ); sVer[rd] = v;
			}
			return;
		case 34: case 35:	{ int a = Get( rs ), b = Get( rt ), d = New(); MOV( a, d ); E( 0x3008 | NM( d, b ) ); Set( rd, d, HI_SIGN ); } return;
		case 36:	Logic( op, 0x2009, false ); return;
		case 37:	{ bool v = ( rt == 0 && sVer[rs] ) || ( rs == 0 && sVer[rt] ); Logic( op, 0x200B, false ); if( rd ) sVer[rd] = v; } return;
		case 38:	Logic( op, 0x200A, false ); return;
		case 39:	Logic( op, 0x200B, true ); return;
		case 42: case 43:	// comparaison 32 bits, comme le dynarec PSP
			{ int a = Get( rs ), b = Get( rt ), d = New(); E( ( ( op & 63 ) == 42 ? 0x3007 : 0x3006 ) | NM( b, a ) ); E( 0x0029 | ( d << 8 ) ); Set( rd, d, HI_ZERO ); }
			return;
		}
		return;

	case 8: case 9:
		if( rt )
		{
			if( sKnown[rs] )
			{
				u32 v = sConst[rs] + iIMM; int d = New(); LI( v, d );
				Set( rt, d, HI_SIGN ); sKnown[rt] = 1; sConst[rt] = v;
			}
			else
			{
				bool v = sVer[rs]; int a = Get( rs ), d = New(); MOV( a, d );
				if( iIMM >= -128 && iIMM <= 127 ) ADDI( iIMM, d ); else { LI( iIMM, 1 ); ADD( 1, d ); }
				Set( rt, d, HI_SIGN ); sVer[rt] = v;
			}
		}
		return;
	case 10: case 11:
		{ int a = Get( rs ), d = New(); LI( iIMM, 1 ); E( ( ( op >> 26 ) == 10 ? 0x3007 : 0x3006 ) | NM( 1, a ) ); E( 0x0029 | ( d << 8 ) ); Set( rt, d, HI_ZERO ); }
		return;
	case 12:
		{
			u32 k = op & 0xFFFF; int a = Get( rs ), d = New();
			if( k < 256 ) { MOV( a, 0 ); E( 0xC900 | k ); MOV( 0, d ); }
			else if( k == 0xFFFF ) E( 0x600D | NM( d, a ) );
			else { LI( k, d ); E( 0x2009 | NM( d, a ) ); }
			Set( rt, d, HI_ZERO );
		}
		return;
	case 13: case 14:
		if( rt )
		{
			u32 k = op & 0xFFFF; bool x = ( op >> 26 ) == 14;
			if( sKnown[rs] )
			{
				u32 v = x ? sConst[rs] ^ k : sConst[rs] | k; int d = New(); LI( v, d );
				Set( rt, d, HI_SIGN ); sKnown[rt] = 1; sConst[rt] = v;
				return;
			}
			int hk = HiKnown( rs ) ? HI_SIGN : HI_MEM;
			if( hk == HI_MEM && rs != rt ) LoadHi( rs, 3 );
			int a = Get( rs ), d = New();
			LI( k, d ); E( ( x ? 0x200A : 0x200B ) | NM( d, a ) );
			Set( rt, d, hk );
			if( hk == HI_MEM && rs != rt ) STL( 3, Off( rt ) + 4, Bank( rt ) );
		}
		return;
	case 15:
		if( rt ) { u32 v = op << 16; int d = New(); LI( v, d ); Set( rt, d, HI_SIGN ); sKnown[rt] = 1; sConst[rt] = v; }
		return;

	case 32: case 36:	{ Addr( op, pc, n ); int d = New(); E( 0xCA03 ); E( 0x000C | NM( d, 12 ) ); if( ( op >> 26 ) == 36 ) E( 0x600C | NM( d, d ) ); Set( rt, d, ( op >> 26 ) == 36 ? HI_ZERO : HI_SIGN ); } return;
	case 33: case 37:	{ Addr( op, pc, n ); int d = New(); E( 0xCA02 ); E( 0x000D | NM( d, 12 ) ); if( ( op >> 26 ) == 37 ) E( 0x600D | NM( d, d ) ); Set( rt, d, ( op >> 26 ) == 37 ? HI_ZERO : HI_SIGN ); } return;
	case 34: case 38: case 42: case 46:	Addr( op, pc, n ); CallHandler( op ); return;
	case 35:
		if( sKnown[rs] && sConst[rs] + iIMM == ADR_MI_MASK )		// masque d'interruptions (lu par chaque osDisableInt)
		{ Lit( (u32)g_pMemoryBuffers[ MEM_MI_REG ] + 12, 1 ); int d = New(); E( 0x6002 | NM( d, 1 ) ); Set( rt, d, HI_SIGN ); return; }
		{ Addr( op, pc, n ); int d = New(); E( 0x000E | NM( d, 12 ) ); Set( rt, d, HI_SIGN ); } return;
	case 55:
		{
			Addr( op, pc, n ); E( 0x000E | NM( 3, 12 ) ); ADDI( 4, 0 ); int d = New(); E( 0x000E | NM( d, 12 ) );
			Set( rt, d, HI_MEM ); if( rt ) STL( 3, Off( rt ) + 4, Bank( rt ) );
		}
		return;
	case 40:	{ int v = Get( rt ); Addr( op, pc, n ); E( 0xCA03 ); E( 0x0004 | NM( 12, v ) ); } return;
	case 41:	{ int v = Get( rt ); Addr( op, pc, n ); E( 0xCA02 ); E( 0x0005 | NM( 12, v ) ); } return;
	case 43:	{ int v = Get( rt ); Addr( op, pc, n ); E( 0x0006 | NM( 12, v ) ); } return;
	case 63:	{ LoadHi( rt, 3 ); int v = Get( rt ); Addr( op, pc, n ); E( 0x0006 | NM( 12, 3 ) ); ADDI( 4, 0 ); E( 0x0006 | NM( 12, v ) ); } return;

	case 49:	{ int s = 4 + FAlloc(); Addr( op, pc, n ); E( 0xF006 | NM( s, 12 ) ); FSet( rt, s ); } return;
	case 57:
		{
			int s = FGet( rt );
			Addr( op, pc, n ); E( 0xF007 | NM( 12, s ) );
		}
		return;
	case 53:	// LDC1, FR=0 : mot haut dans ft+1
		{
			int s = 4 + FAlloc(), t = 4 + FAlloc();		// (avant l'adresse : une eviction ecrase r0)
			Addr( op, pc, n );
			E( 0xF006 | NM( s, 12 ) ); ADDI( 4, 0 ); E( 0xF006 | NM( t, 12 ) );
			FSet( rt + 1, s ); FSet( rt, t );
		}
		return;
	case 61:
		{
			int s = FGet( rt + 1 ), t = FGet( rt );
			Addr( op, pc, n );
			E( 0xF007 | NM( 12, s ) ); ADDI( 4, 0 ); E( 0xF007 | NM( 12, t ) );
		}
		return;

	case 17:
		{
			const int fs = iRD, ft = iRT, fd = iSA;
			if( rs == 0 )		// MFC1
			{
				if( rt == 0 ) return;
				int d = New(), in = -1;
				for( int i = 0; i < 8; i++ ) if( sFSlot[i] == fs ) in = 4 + i;
				if( in >= 0 ) { E( 0xF01D | ( in << 8 ) ); E( 0x005A | ( d << 8 ) ); }
				else { MOVI( fs * 8 - 128, 0 ); E( 0x000E | NM( d, 14 ) ); }
				Set( rt, d, HI_SIGN );
			}
			else if( rs == 4 )	// MTC1
			{
				int a = Get( rt ), s = 4 + FAlloc();
				E( 0x405A | ( a << 8 ) ); E( 0xF00D | ( s << 8 ) );
				FSet( fs, s );
			}
#ifndef DC_NODBL
			else if( ( rs == 17 || ( rs == 16 && ( op & 63 ) == 33 ) || ( rs == 20 && ( op & 63 ) == 33 ) ) && OpDouble( op ) )
			{
#ifdef DC_DBLVERIFY
				CallHandler( op ); LI( op, 4 ); Lit( (u32)::DblCheck, 1 ); E( 0x410B ); NOP(); Forget();
#endif
			}
#endif
			else if( rs == 20 )	// CVT.S.W : le registre contient un entier brut
			{
				int a = FGet( fs ), d = 4 + FAlloc();
				E( 0xF01D | ( a << 8 ) ); E( 0xF02D | ( d << 8 ) );
				FSet( fd, d );
			}
			else switch( op & 63 )
			{
			case 0: case 1: case 2:
				{
					int a = FGet( fs ), b = FGet( ft ), d = 4 + FAlloc();
					E( 0xF00C | NM( d, a ) ); E( 0xF000 | ( op & 3 ) | NM( d, b ) );
					FSet( fd, d );
				}
				return;
			case 4: case 5: case 6: case 7:
				{
					int a = FGet( fs ), d = 4 + FAlloc();
					E( 0xF00C | NM( d, a ) );
					if( ( op & 63 ) == 4 ) E( 0xF06D | ( d << 8 ) );
					if( ( op & 63 ) == 5 ) E( 0xF05D | ( d << 8 ) );
					if( ( op & 63 ) == 7 ) E( 0xF04D | ( d << 8 ) );
					FSet( fd, d );
				}
				return;
			case 13:	// TRUNC.W.S
				{ int a = FGet( fs ), d = 4 + FAlloc(); E( 0xF03D | ( a << 8 ) ); E( 0xF00D | ( d << 8 ) ); FSet( fd, d ); }
				return;
			case 50:	{ int a = FGet( fs ), b = FGet( ft ); E( 0xF004 | NM( a, b ) ); E( 0x0229 ); SetC(); } return;
			case 60:	{ int a = FGet( fs ), b = FGet( ft ); E( 0xF005 | NM( b, a ) ); E( 0x0229 ); SetC(); } return;
			case 62:	{ int a = FGet( fs ), b = FGet( ft ); E( 0xF005 | NM( b, a ) ); E( 0x0229 ); E( 0xF004 | NM( b, a ) ); E( 0x0329 ); E( 0x223B ); SetC(); } return;
			}
		}
		return;
	}
}

//--- branchements ---------------------------------------------------------------------
// Emet la condition dans T ; renvoie true si T=1 veut dire "branche prise"
static bool Cond( u32 op )
{
	sPin = 0;
	const int rs = iRS, rt = iRT;
	switch( op >> 26 )
	{
	case 1:		E( 0x4011 | ( Get( rs ) << 8 ) ); return rt & 1;
	case 4: case 20: case 5: case 21:
		{
			bool eq = ( op >> 26 ) == 4 || ( op >> 26 ) == 20;
			if( rt == 0 ) { int a = Get( rs ); E( 0x2008 | NM( a, a ) ); }
			else if( rs == 0 ) { int a = Get( rt ); E( 0x2008 | NM( a, a ) ); }
			else { int a = Get( rs ), b = Get( rt ); E( 0x3000 | NM( a, b ) ); }
			return eq;
		}
	case 6: case 22:	E( 0x4015 | ( Get( rs ) << 8 ) ); return false;
	case 7: case 23:	E( 0x4015 | ( Get( rs ) << 8 ) ); return true;
	case 17:
		Lit( (u32)&g_qwCCR[1][31]._u32[0], 1 ); E( 0x6012 );
		E( 0x4029 ); E( 0xC880 );				// shlr16 r0 ; tst #0x80,r0
		return !( rt & 1 );						// T=1 : C=0
	}
	return true;
}

static bool sExtend;		// le bloc peut continuer apres une branche conditionnelle
static int Branch( u32 op, u32 ds, u32 pc, int n )
{
	const u32 o = op >> 26;
	const bool isJr = o == 0;
	// BAL (bgezal $0) et B (beq $0,$0) : sauts sans condition (Mario Kart decompresse avec des BAL : 180 000 par seconde)
	const bool bal = o == 1 && iRT == 17 && iRS == 0, b0 = o == 4 && iRS == 0 && iRT == 0 && (s16)op != -1;
	const bool isJ = o == 2 || o == 3 || bal || b0, link = o == 3 || bal;
	const bool likely = ( o >= 20 && o <= 23 ) || ( o == 1 && ( iRT & 2 ) ) || ( o == 17 && ( iRT & 2 ) );

	if( IsBranch( ds ) || !Class( ds ) ) return false;
	if( o == 1 && iRT > 3 && !bal ) return false;
	if( !isJr && !isJ && (s16)op == -1 ) return false;		// boucle d'attente : SpeedHack
	u32 target = isJ && !bal && !b0 ? ( pc & 0xF0000000 ) | ( ( op & 0x03FFFFFF ) << 2 ) : pc + 4 + ( iIMM << 2 );
	if( isJ && target == pc ) return false;
	if( link && ( Reads( ds, 31 ) || Dest( ds ) == 31 ) ) return false;
	if( isJr && ( op & 63 ) == 9 && ( iRD == iRS || Reads( ds, iRD ) || Dest( ds ) == (int)iRD ) ) return false;

	if( o == 17 ) FpuCheck( pc, n );

	if( isJ || isJr )
	{
		int d = Dest( ds );
		bool save = isJr && d && d == (int)iRS;
		if( save ) { sPin = 0; STL( Get( iRS ), 0, 15 ); }
		Op( ds, pc, n );
		sPin = 0;
		if( link || ( isJr && ( op & 63 ) == 9 && iRD ) )
		{
			int m = link ? 31 : iRD, r = New();
			LI( pc + 8, r ); Set( m, r, HI_SIGN );
		}
		FlushHi();
		if( isJ ) { ExitLink( target, n + 2 ); return true; }
		sPin = 0;
		if( save ) LDL( 0, 15, 4 ); else { int a = Get( iRS ); MOV( a, 4 ); }
		Lit( sIndirect, 1 );
		JMP( 1 ); ADDI( -( n + 2 ), 13 );
		return true;
	}

	if( likely )
	{
		FlushHi();
		bool pol = Cond( op );
		E( pol ? 0x8901 : 0x8B01 );
		u16 * b = sP; E( 0xA000 ); NOP();
		Op( ds, pc, n );
		FlushHi();
		ExitLink( target, n + 2 );
		Patch12( b );
		ExitLink( pc + 8, n + 1 );
		return true;
	}

	int d = Dest( ds );
	bool conflict = o == 17 ? ( ds >> 26 ) == 17 : d && ( d == (int)iRS || ( o != 1 && o != 6 && o != 7 && d == (int)iRT ) );
	bool pol;
	if( conflict )
	{
		pol = Cond( op );
		E( 0x0029 ); STL( 0, 0, 15 );
		Op( ds, pc, n );
#ifndef DC_NOEXTEND
		if( sExtend ) { LDL( 0, 15, 0 ); E( 0x2008 ); SideExit( target, n + 2, !pol ); return 2; }
#endif
		FlushHi();
		LDL( 0, 15, 0 ); E( 0x2008 );			// tst r0,r0 : T inverse
		pol = !pol;
	}
	else
	{
		Op( ds, pc, n );
#ifndef DC_NOEXTEND
		if( sExtend ) { pol = Cond( op ); SideExit( target, n + 2, pol ); return 2; }
#endif
		FlushHi();
		pol = Cond( op );
	}
	u16 * b = sP; E( pol ? 0x8B00 : 0x8900 );
	ExitLink( target, n + 2 );
	Patch8( b );
	ExitLink( pc + 8, n + 2 );
	return true;
}

//--- mise en place ----------------------------------------------------------------------
static u32 sWhyReset[3];
enum { JIT_SEGS = 4 };
static u32	sSegBytes = 0, sCurSeg = 0, sSegEvict = 0;
static inline u16 * SegStart( u32 k ) { return (u16 *)( (u8 *)sStart + k * sSegBytes ); }
static void RebuildAll( u8 * scratch )	// recopie sAll sans les pierres tombales (scratch : 256 Ko libres)
{
	SEntry * sTmp = (SEntry *)scratch; SExt * sTmpX = (SExt *)( scratch + 16384 * sizeof( SEntry ) );
	u32 n = 0;
	for( int k = 0; k < 16384; k++ ) if( sAll[k].pc > 3 ) { sTmp[n] = sAll[k]; sTmpX[n] = sAllExt[k]; n++; }
	memset( sAll, 0, sizeof( sAll ) );
	memset( sPageHead, 0xFF, sizeof( sPageHead ) );
	for( u32 i = 0; i < n; i++ )
	{
		const u32 pc = sTmp[i].pc;
		u32 h = ( ( pc >> 2 ) ^ ( pc >> 13 ) ) & 16383;
		while( sAll[h].pc ) h = ( h + 1 ) & 16383;
		sAll[h] = sTmp[i]; sAllExt[h] = sTmpX[i]; PageAdd( h );
	}
	sNAll = n;
}
static void NextSeg()
{
	sCurSeg = ( sCurSeg + 1 ) % JIT_SEGS;
	const u32 lo = (u32)SegStart( sCurSeg ), hi = lo + sSegBytes;
	// 1. blocs du segment retires des tables
	for( int k = 0; k < 16384; k++ )
		if( sAll[k].pc > 3 && sAll[k].code >= lo && sAll[k].code < hi ) sAll[k].pc = 3;
	for( int k = 0; k < JIT_HASH; k++ )
		if( sTable[k].pc > 3 && sTable[k].code >= lo && sTable[k].code < hi ) { sTable[k].pc = 1; sTable[k].code = 1; }
	// 2. sauts lies vers ce segment depuis les autres : la sortie repasse par la boucle C
	//    (talon ExitLink : mov.l @(4,pc),r1 ; jsr @r1 ; add #-n,r13 ; nop ; cible ; pc)
	const u32 link = sExit[ K_LINK ];
	for( u32 * w = (u32 *)sStart, * e = (u32 *)( (u8 *)sStart + JIT_SEGS * sSegBytes ) - 4; w < e; w++ )
	{
		if( w[0] != 0x410BD101u || ( w[1] & 0xFFFFFF00u ) != 0x00097D00u ) continue;
		const u32 t = w[2];
		if( t >= lo && t < hi ) w[2] = link;
		w += 3;
	}
	RebuildAll( (u8 *)lo );
	sP = (u16 *)lo; sNLit = 0; sNStub = 0; sLastLink = NULL;
	sFlushes++;			// la boucle C ne doit pas lier un talon peut-etre efface
	sSegEvict++;
}
static void Reset()
{
	memset( sTable, 0, sizeof( sTable ) );
	for( int i = 0; i < JIT_HASH; i++ ) sTable[i].pc = 1;
	memset( sPage, 0, sizeof( sPage ) );
	memset( sPageLo, 0xFF, sizeof( sPageLo ) ); memset( sPageHi, 0, sizeof( sPageHi ) );
	memset( sAll, 0, sizeof( sAll ) ); sNAll = 0; memset( sPageHead, 0xFF, sizeof( sPageHead ) );
	sP = sStart; sNLit = 0; sNStub = 0; sAny = false; sLastLink = NULL; sCurSeg = 0;
	sFlushes++;
}
static void Reserve() { if( !sBuf ) sBuf = (u8 *)memalign( 32, JIT_BYTES ); }
static bool Init()
{
	Reserve();
	if( !sBuf ) return false;
	sP = (u16 *)sBuf; sNLit = 0;

	sEnter = (s32 (*)( u32, s32 ))sP;
	for( int i = 8; i <= 14; i++ ) E( 0x2F06 | ( i << 4 ) );
	E( 0x4F22 ); ADDI( -8, 15 );
	MOV( 5, 13 );
	Lit( (u32)&gGPR[0], 8 ); Lit( (u32)&gGPR[8], 9 ); Lit( (u32)&gGPR[16], 10 ); Lit( (u32)&gGPR[24], 11 );
	Lit( (u32)g_pMemoryBuffers[ MEM_RD_RAM ] - 0x80000000u, 12 );
	Lit( (u32)&g_qwCPR[1][16], 14 );
	JMP( 4 ); NOP();
	Pool();

	u16 * br[4];
	for( int k = 0; k < 4; k++ )
	{
		if( (u32)sP & 2 ) NOP();
		sExit[k] = (u32)sP; if( k == K_LINK ) { E( 0x002A ); ADDI( 2, 0 ); E( 0x5401 ); }	// sts pr,r0 ; add #2,r0 ; mov.l @(4,r0),r4
		MOVI( k, 2 ); br[k] = sP; E( 0xA000 ); NOP();
	}
	for( int k = 0; k < 4; k++ ) Patch12( br[k] );
	Lit( (u32)&sRet, 1 );
	STL( 4, 0, 1 ); STL( 13, 4, 1 ); STL( 2, 8, 1 ); STL( 0, 12, 1 );
	ADDI( 8, 15 ); E( 0x4F26 );
	for( int i = 14; i >= 9; i-- ) E( 0x60F6 | ( i << 8 ) );
	E( 0x000B ); E( 0x68F6 );
	Pool();

	sIndirect = (u32)sP;
	MOV( 4, 0 ); Lit( ( JIT_HASH - 1 ) * 8, 1 );	// index = ( pc << 1 ) & masque
	E( 0x4000 ); Lit( (u32)sTable, 2 );
	E( 0x2019 ); ADD( 0, 2 );
	LDL( 0, 2, 0 ); LDL( 4, 2, 1 );
	E( 0x3040 );								// cmp/eq r4,r0 (entree "a interpreter" : pc | 2, jamais egale)
	u16 * b = sP; E( 0x8B00 );
	JMP( 1 ); NOP();
	Patch8( b );
	Lit( sExit[ K_MISS ], 1 ); JMP( 1 ); NOP();
	Pool();
	if( (u32)sP & 2 ) NOP();
	while( (u32)sP & 31 ) NOP();
	sStart = sP;
	sSegBytes = ( ( sBuf + JIT_BYTES - (u8 *)sStart ) / JIT_SEGS ) & ~31u;	// > 256 Ko (RebuildAll)
	icache_flush_range( (u32)sBuf, (u8 *)sP - sBuf );
	Reset();
	return true;
}

static u32 Compile( const u32 pc0, const u32 * ip )
{
	HANG( 0 ); DIAG( DG_JIT );
#ifdef DC_JITFULLRESET
	if( (u8 *)sP > sBuf + JIT_BYTES - 16384 || sNAll > 12000 ) { if( sNAll > 12000 ) sWhyReset[0]++; else sWhyReset[1]++; Reset(); }
#else
	// Tampon en anneau de JIT_SEGS segments : quand le segment courant est plein, on libere
	// seulement le plus ancien (le code de la scene en cours reste traduit)
	if( (u8 *)sP > (u8 *)SegStart( sCurSeg ) + sSegBytes - 16384 || sNAll > 12000 ) { if( sNAll > 12000 ) sWhyReset[0]++; else sWhyReset[1]++; NextSeg(); }
#endif
	SEntry & e = sTable[ ( pc0 >> 2 ) & ( JIT_HASH - 1 ) ];
	e.pc = pc0 | 2;
	sPage[ ( pc0 >> 12 ) & 1023 ] = 1;

	sFpuBits = ( g_qwCPR[0][C0_SR]._u32[0] >> 24 ) & 4;
	const u32 first = ip[0];
	const bool mtsr = ( first >> 26 ) == 16 && ( ( first >> 21 ) & 31 ) == 4 && ( ( first >> 11 ) & 31 ) == C0_SR;
	if( mtsr ) ; else if( IsBranch( first ) ? !Class( ip[1] ) || IsBranch( ip[1] ) : !Class( first ) )
	{
		e.code = 1;
		return 1;
	}

	while( ( (u32)sP + 16 ) & 31 ) NOP();
	u16 * const stub0 = sP;
	E( 0xD401 ); E( 0xD102 ); JMP( 1 ); NOP();	// sortie "evenement en attente", juste avant l'entree : le cas courant ne saute pas
	( (u32 *)sP )[0] = pc0; ( (u32 *)sP )[1] = sExit[ K_EVENT ]; sP += 4;
	u16 * const start = sP;
	Forget(); sTick = 0; sFpuOk = false; sNStub = 0; sNLit = 0;
	memset( sAge, 0, sizeof( sAge ) ); memset( sFAge, 0, sizeof( sFAge ) );
	memset( sHi, HI_MEM, 32 ); memset( sVer, 0, 32 ); memset( sKnown, 0, 32 );
	sKnown[0] = 1; sConst[0] = 0;

	E( 0x4D15 );								// cmp/pl r13 : evenement en attente ?
	E( 0x8BF5 );								// bf stub0

#ifndef DC_NONATIVE
	// Fonction du jeu refaite pour le SH4 : appel direct, puis retour a $ra
	{
		u32 len; NativeFn fn = Native_Find( ip, len );
		if( fn )
		{
			FpuCheck( pc0, 0 );
			Lit( (u32)fn, 1 ); E( 0x410B ); NOP();
			E( 0x2008 );							// tst r0,r0 : 0 = laisse a l'original
			u16 * b = sP; E( 0x8B00 );
			Lit( pc0, 4 ); Lit( sExit[ K_INTERP ], 1 ); JMP( 1 ); NOP();
			Patch8( b );
			E( 0x3D08 );							// sub r0,r13
			LDL( Off( 31 ), Bank( 31 ), 4 );
			Lit( sIndirect, 1 ); JMP( 1 ); NOP();
			EmitStubs(); Pool();
			icache_flush_range( (u32)stub0, (u8 *)sP - (u8 *)stub0 );
			e.pc = pc0; e.code = (u32)start;
			sLastEnd = pc0 + len * 4; sLastSum = CodeSum( pc0, sLastEnd );
			for( u32 a = pc0 & 0x1FFFFFFF; a < ( sLastEnd & 0x1FFFFFFF ); a += 1024 ) sPage[ ( a >> 12 ) & 1023 ] = 1;
			MarkCode( pc0, sLastEnd );
			sAny = true; sBlocks++;
			return e.code;
		}
	}
#endif
	int n = 0;
	bool sMask = false;		// ecriture du masque d'interruptions : traitee comme MTC0 SR
	u32 pc = pc0;
	for( ;; )
	{
		const u32 op = ip[n];
		PoolCheck( true );
		if( IsBranch( op ) )
		{
			sExtend = n + 2 < JIT_MAXOPS - 4 && sNStub < 35;
			int br = Branch( op, ip[n + 1], pc, n );
			if( br == 2 )
			{
				n += 2; pc += 8;
				sPage[ ( pc >> 12 ) & 1023 ] = 1;
				sNExt++;
				continue;
			}
			if( br ) { sPage[ ( ( pc + 4 ) >> 12 ) & 1023 ] = 1; break; }
			goto stop;
		}
		if( !Class( op ) ) goto stop;
		{
			// Acces a adresse constante hors RAM (registres materiels) : interpreteur
			u32 o = op >> 26;
			if( o >= 32 && iRS && sKnown[ iRS ] && ( sConst[ iRS ] + iIMM - 0x80000000u ) >= gRamSize )
			{
				if( sConst[ iRS ] + iIMM != ADR_MI_MASK || ( o != 35 && o != 43 ) ) goto stop;
				if( o == 43 ) { sMask = true; goto stop; }
			}
		}
		Op( op, pc, n );
		n++; pc += 4;
		sPage[ ( pc >> 12 ) & 1023 ] = 1;
		if( n >= JIT_MAXOPS || sNStub > 47 ) { FlushHi(); ExitLink( pc, n ); break; }
		continue;

	stop:
		if( sMask || ( ( op >> 26 ) == 16 && iRS == 4 && iRD == C0_SR ) )
		{
			// MTC0 SR : peut declencher une interruption, la boucle C verifie StuffToDo
			sPin = 0;
			CallHandler( op );
#ifndef DC_NOSRLINK
			// Pas d'interruption en attente : on reste dans le code compile (bloc suivant lie)
			Lit( (u32)&gCPUState.StuffToDo, 1 ); E( 0x6012 ); E( 0x2008 );	// mov.l @r1,r0 ; tst r0,r0
			{ u16 * b = sP; E( 0x8B00 );									// bf : quelque chose a faire
			  ExitLink( pc + 4, n + 1 );
			  Patch8( b ); }
#endif
			Lit( pc + 4, 4 ); Lit( sExit[ K_MISS ], 1 ); JMP( 1 ); ADDI( -( n + 1 ), 13 );
			break;
		}
		if( n == 0 ) { sP = stub0; sNLit = 0; sNStub = 0; e.code = 1; return 1; }
		FlushHi();
		Lit( pc, 4 ); Lit( sExit[ K_INTERP ], 1 ); JMP( 1 ); ADDI( -n, 13 );
		break;
	}
	PoolCheck( false );
	EmitStubs();
	Pool();
	icache_flush_range( (u32)stub0, (u8 *)sP - (u8 *)stub0 );
#ifdef DC_JITDUMP
	if( pc0 == DC_JITDUMP )
	{
		dbgio_printf( "JITD mips %08lx n=%d\n", pc0, n );
		for( int k = 0; k <= n + 1; k++ ) dbgio_printf( "JITM %08lx\n", ip[k] );
		for( u16 * q = start; q < sP; q++ ) dbgio_printf( "JITC %04x\n", *q );
	}
#endif
#ifdef DC_LOOPDUMP
	{
		// Bloc qui reboucle sur lui-meme (branche finale vers pc0) : candidat boucle d'attente
		u32 last = ip[ n ];
		if( IsBranch( last ) && ( last >> 26 ) != 0 && ( last >> 26 ) != 2 && ( last >> 26 ) != 3 && pc + 4 + ( (s32)(s16)last << 2 ) == pc0 )
		{
			static u32 sNL; if( sNL++ < 60 ) { dbgio_printf( "LOOP %08lx n=%d :", pc0, n ); for( int k = 0; k <= n + 1; k++ ) dbgio_printf( " %08lx", ip[k] ); dbgio_printf( "\n" ); }
		}
	}
#endif
	e.pc = pc0; e.code = (u32)start;
	MarkCode( pc0, pc + 8 );
	sLastEnd = pc + 8; sLastSum = CodeSum( pc0, pc + 8 );
	sAny = true; sBlocks++;
	return e.code;
}

// Code froid : les premiers passages sont interpretes, seul le code repete est traduit (un changement de scene
// traduisait jusqu'a 1500 blocs en une trame, la plupart executes une ou deux fois)
#ifndef DC_COLD
#define DC_COLD 4
#endif
static u8	sHeat[ 8192 ];
static inline u32 Find( u32 pc, const u32 * ip )
{
	SEntry & e = sTable[ ( pc >> 2 ) & ( JIT_HASH - 1 ) ];
	if( e.pc == pc ) return e.code;
	if( e.pc == ( pc | 2 ) ) return 1;
	u32 h = ( ( pc >> 2 ) ^ ( pc >> 13 ) ) & 16383;
	while( sAll[h].pc )
	{
		if( sAll[h].pc == pc ) { e = sAll[h]; if( e.code == 1 ) e.pc |= 2; return e.code; }
		h = ( h + 1 ) & 16383;
	}
	u8 & heat = sHeat[ ( ( pc >> 2 ) ^ ( pc >> 15 ) ) & 8191 ];
	if( heat < DC_COLD ) { heat++; return 0; }
	u32 code = Compile( pc, ip );
	h = ( ( pc >> 2 ) ^ ( pc >> 13 ) ) & 16383;		// Compile() a pu vider la table
	while( sAll[h].pc ) h = ( h + 1 ) & 16383;
	sAll[h].pc = pc; sAll[h].code = code; sNAll++; PageAdd( h );
	sAllExt[h].end = code > 1 ? sLastEnd : 0; sAllExt[h].sum = sLastSum;
	return code;
}
// Invalidation fine : les blocs qui commencent dans [s0 - 256, s1[ (un bloc fait au plus
// 40 instructions) sont retires des tables ; leur premiere instruction (cmp/pl r13) devient
// clrt, ce qui fait sortir les sauts deja lies vers eux : la boucle C recompile le nouveau code
u32 sDropped;
static void DropBlocks( u32 s0, u32 s1 )
{
	HANG( 2 ); DIAG( DG_JIT );
	const u32 a0 = s0 > 256 ? s0 - 256 : 0;
	for( u32 page = a0 >> 12; page < 1024 && page <= ( s1 - 1 ) >> 12; page++ )
	{
		for( u16 * q = &sPageHead[ page ]; *q != 0xFFFF; )
		{
			const u32 k = *q, pc = sAll[k].pc, p = pc & 0x1FFFFFFF;
			if( pc > 3 && ( p < a0 || p >= s1 ) ) { q = &sPageNext[k]; continue; }
			*q = sPageNext[k];			// (deja retire par ailleurs, ou a retirer)
			if( pc <= 3 ) continue;
			const u32 code = sAll[k].code;
			if( code > 1 ) { *(volatile u16 *)code = 0x0008; icache_flush_range( code & ~31u, 32 ); sDropped++; }
			sAll[k].pc = 3;		// pierre tombale : garde les chaines de sondage intactes
			SEntry & e = sTable[ ( pc >> 2 ) & ( JIT_HASH - 1 ) ];
			if( ( e.pc & ~2u ) == pc ) { e.pc = 1; e.code = 1; }
		}
	}
}
// Vidage complet du cache d'instructions par le jeu (osInvalICache sur une grande zone,
// a chaque chargement de scene de Zelda) : au lieu de tout retraduire, on ne retire que
// les blocs dont le code MIPS a change (le code charge par DMA est deja retire a la copie)
u32 sVerified, sVerifyDrops;
static void VerifyAll()
{
	HANG( 4 ); DIAG( DG_JIT );
	for( int k = 0; k < 16384; k++ )
	{
		const u32 pc = sAll[k].pc, code = sAll[k].code;
		if( pc <= 3 || code <= 1 || !sAllExt[k].end ) continue;
		sVerified++;
		const bool direct = ( pc >> 30 ) == 2;	// KSEG0/KSEG1 : adresse physique connue
		if( direct && CodeSum( pc, sAllExt[k].end ) == sAllExt[k].sum ) continue;
		*(volatile u16 *)code = 0x0008; icache_flush_range( code & ~31u, 32 ); sDropped++; sVerifyDrops++;
		sAll[k].pc = 3;
		SEntry & e = sTable[ ( pc >> 2 ) & ( JIT_HASH - 1 ) ];
		if( ( e.pc & ~2u ) == pc ) { e.pc = 1; e.code = 1; }
	}
}
} // namespace SH4
// Au demarrage : une fois la memoire morcelee, le tampon ne tiendrait plus d'un seul tenant
void Dynarec_ReserveMemory() { SH4::Reserve(); }
#ifdef DC_DIAG
void Dynarec_JitRange( uint32_t * lo, uint32_t * hi ) { *lo = (u32)SH4::sBuf & 0x1FFFFFFF; *hi = *lo + SH4::JIT_BYTES; }
void Dynarec_DiagCounts( uint32_t * blocks, uint32_t * misses, uint32_t * interp )
{
	*blocks = SH4::sBlocks; *misses = SH4::sMiss; *interp = SH4::sInterp;
	SH4::sBlocks = SH4::sMiss = SH4::sInterp = 0;
}
#endif

#ifdef DC_DBLVERIFY
void DblCheck( u32 op )
{
	static u32 nbad, nok;
	const u32 fd = ( op >> 6 ) & 31, f = op & 63, rs = ( op >> 21 ) & 31;
	u32 a0, a1, b0 = SH4::sDblChk[0], b1 = SH4::sDblChk[1];
	bool bad;
	if( rs == 17 && f >= 48 ) { a0 = ( g_qwCCR[1][31]._u32[0] >> 23 ) & 1; bad = a0 != b0; a1 = 0; }
	else if( rs == 17 && f == 32 ) { a0 = g_qwCPR[1][fd]._u32[0]; a1 = 0; bad = a0 != b0; }
	else { a0 = g_qwCPR[1][fd+1]._u32[0]; a1 = g_qwCPR[1][fd]._u32[0]; bad = a0 != b0 || a1 != b1; }
	if( bad ) { if( nbad++ < 40 ) dbgio_printf( "DBLBAD op=%08lx interp=%08lx:%08lx jit=%08lx:%08lx\n", op, a0, a1, b0, b1 ); }
	else if( ( ++nok & 0xFFFF ) == 0 ) dbgio_printf( "DBLOK %lu bad=%lu\n", nok, nbad );
}
#endif
bool gJitSafe = false;		// option du menu : ancien comportement (vidage complet)
void Dynarec_VerifyAll()
{
	if( !SH4::sAny ) return;
#ifndef DC_ICFULL
	if( !gJitSafe ) { SH4::VerifyAll(); return; }
#endif
	SH4::sWhyReset[2]++; SH4::Reset();
}

// Du code N64 a peut-etre change (instruction CACHE, DMA) : on repart a zero si la page contient un bloc
void Dynarec_InvalidateRange( u32 address, u32 length )
{
	if( !SH4::sAny ) return;
	if( !length ) return;
	const u32 s0 = address & 0x1FFFFFFF, s1 = s0 + length;		// [s0, s1[
	u32 a = s0 >> 12, b = ( s1 - 1 ) >> 12;
	for( ; a <= b && a < 1024; a++ )
	{
		if( !SH4::sPage[a] ) continue;
#ifndef DC_PAGEFLUSH
		// Seulement si la copie touche vraiment le code compile de la page
		const u32 pb = a << 12, lo = pb + SH4::sPageLo[a], hi = pb + SH4::sPageHi[a];
		if( !SH4::sPageHi[a] || s1 <= lo || s0 >= hi ) continue;	// (entrees interpretees : independantes du code)
#endif
#ifndef DC_FULLFLUSH
		if( length >= 1024 ) memset( SH4::sHeat, 0, sizeof( SH4::sHeat ) );		// du code remplace : de nouveau froid (pas a chaque copie : le son en fait plusieurs par image)
		SH4::DropBlocks( s0, s1 );
		return;
#else
		SH4::Reset(); return;
#endif
	}
}
void Dynarec_InvalidateAll()	{ if( SH4::sAny ) { SH4::sWhyReset[2]++; SH4::Reset(); } }

u32 gJitUs = 0, gJitOps = 0;
void Dynarec_Stats()
{
	dbgio_printf( "[JIT] temps=%lums ops=%luk\n", gJitUs / 100000, gJitOps / 1000 / COUNTER_INCREMENT_PER_OP ); gJitUs = gJitOps = 0;
	dbgio_printf( "[JIT] ratees: interp=%lu present=%lu absent=%lu etendus=%lu retires=%lu\n", SH4::sMissKind[0], SH4::sMissKind[1], SH4::sMissKind[2], SH4::sNExt, SH4::sDropped ); SH4::sDropped = 0; memset( SH4::sMissKind, 0, sizeof( SH4::sMissKind ) );
	dbgio_printf( "[JIT] verif=%lu retires=%lu reset: nb=%lu plein=%lu tout=%lu segs=%lu\n", SH4::sVerified, SH4::sVerifyDrops, SH4::sWhyReset[0], SH4::sWhyReset[1], SH4::sWhyReset[2], SH4::sSegEvict ); SH4::sSegEvict = 0; memset( SH4::sWhyReset, 0, sizeof( SH4::sWhyReset ) ); SH4::sVerified = SH4::sVerifyDrops = 0;
	dbgio_printf( "[JIT] blocs=%lu vidages=%lu interp=%lu liens=%lu ratees=%lu octets=%lu\n", SH4::sBlocks, SH4::sFlushes, SH4::sInterp, SH4::sLinks, SH4::sMiss, (u32)( (u8 *)SH4::sP - SH4::sBuf ) );
	for( int k = 0; k < 6; k++ )
	{
		int b = 0;
		for( int i = 1; i < 256; i++ ) if( SH4::sWhy[i] > SH4::sWhy[b] ) b = i;
		if( !SH4::sWhy[b] ) break;
		dbgio_printf( "   op %s%d x%lu (ex. pc %08lx)\n", b >= 128 ? "SPECIAL " : "", b & 127, SH4::sWhy[b], SH4::sWhyPc[b] );
		SH4::sWhy[b] = 0;
	}
	memset( SH4::sWhy, 0, sizeof( SH4::sWhy ) );
	SH4::sInterp = SH4::sBlocks = SH4::sFlushes = SH4::sLinks = SH4::sMiss = 0;
}

#ifdef DC_PROF
// Profil : un fil prioritaire note ou en est le fil principal toutes les ms
static u32 sProf[ 1500 ], sProfR[ 1500 ], sProfS[ 1500 ][ 4 ];
extern char _etext[]; static u32 sProfN = 0;
extern u32 CPU_GetVerticalInterruptCount();
static void * ProfThread( void * t )
{
	kthread_t * m = (kthread_t *)t;
	while( CPU_GetVerticalInterruptCount() < DC_PROF ) thd_sleep( 5 );
	while( sProfN < 1500 ) { thd_sleep( 1 ); sProfR[ sProfN ] = m->context.pr; u32 * sp = (u32 *)m->context.r[15]; int k = 0;
		for( int w = 0; w < 64 && k < 4; w++ ) { u32 v = sp[w]; if( v >= 0x8c010000 && v < (u32)_etext ) sProfS[ sProfN ][ k++ ] = v; }
		while( k < 4 ) sProfS[ sProfN ][ k++ ] = 0;
		sProf[ sProfN++ ] = m->context.pc; }
	dbgio_printf( "[PROFBEGIN]\n" );
	for( u32 i = 0; i < sProfN; i++ )
	{
		u32 p = sProf[i] & 0x1fffffff, best = 0, mips = 0;
		if( p >= ( (u32)SH4::sBuf & 0x1fffffff ) && p < ( (u32)SH4::sBuf & 0x1fffffff ) + SH4::JIT_BYTES )
			for( u32 k = 0; k < 16384; k++ ) { u32 c = (u32)SH4::sAll[k].code & 0x1ffffffe; if( SH4::sAll[k].pc && c <= p && c > best ) { best = c; mips = SH4::sAll[k].pc; } }
		if( mips ) dbgio_printf( "J %lx %lx\n", mips, p - best ); else dbgio_printf( "P %lx %lx %lx %lx %lx %lx\n", p, sProfR[i] & 0x1fffffff, sProfS[i][0] & 0x1fffffff, sProfS[i][1] & 0x1fffffff, sProfS[i][2] & 0x1fffffff, sProfS[i][3] & 0x1fffffff );
	}
	dbgio_printf( "[PROFEND]\n" );
	return 0;
}
void Dynarec_ProfStart() { kthread_t * t = thd_create( 1, ProfThread, thd_current ); thd_set_prio( t, 1 ); }
#endif

#ifdef DC_STAT
// Chien de garde : si les VI s'arretent, dire ou en est le fil principal
extern u32 CPU_GetVerticalInterruptCount();
static void * WatchThread( void * t )
{
	kthread_t * m = (kthread_t *)t; u32 last = ~0u, same = 0;
	for( ;; )
	{
		thd_sleep( 1000 );
		u32 v = CPU_GetVerticalInterruptCount();
		if( v == last && ++same >= 2 )
			dbgio_printf( "[BLOQUE] vi=%lu sh4pc=%08lx pr=%08lx r4=%08lx mips=%08lx todo=%lx\n", v, m->context.pc, m->context.pr, m->context.r[4], gCPUState.CurrentPC, gCPUState.StuffToDo );
		else if( v != last ) same = 0;
		last = v;
	}
	return 0;
}
void Dynarec_WatchStart() { kthread_t * t = thd_create( 1, WatchThread, thd_current ); thd_set_prio( t, 1 ); }
#endif
