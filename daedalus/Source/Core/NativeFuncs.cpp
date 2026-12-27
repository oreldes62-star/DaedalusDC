//*****************************************************************************
// Routines de calcul de jeux N64 refaites pour le SH4
//
// Le traducteur reconnait certaines fonctions du jeu a l'empreinte de leur code
// (adresses exclues) et appelle a la place une version ecrite ici. Memes operations,
// dans le meme ordre : resultats identiques au bit pres (DC_NATCHK les compare a
// l'original, execute pas a pas, a chaque appel).
//
// Une routine renvoie le nombre d'instructions N64 qu'elle remplace, ou 0 si elle
// laisse faire l'original (cas rares). Tout abandon est permis en cours de route :
// l'original refait alors les memes ecritures.
//
// Fichier compile sans contraction (fmac n'arrondit pas comme fmul puis fadd).
//*****************************************************************************
#include "stdafx.h"
#include "CPU.h"
#include "Memory.h"
#include "NativeFuncs.h"
extern "C" int dbgio_printf( const char * fmt, ... );

#define A0	gGPR[4]._u32[0]
#define A1	gGPR[5]._u32[0]
#define A2	gGPR[6]._u32[0]
#define A3	gGPR[7]._u32[0]
#define SP_	gGPR[29]._u32[0]
#define F( n )	g_qwCPR[1][ n ]._f32[0]
#define likely( x )		__builtin_expect( !!( x ), 1 )
#define unlikely( x )	__builtin_expect( !!( x ), 0 )

static u8 * sB;				// RAM N64 - 0x80000000
static inline bool Ok( u32 a )	{ return ( a - 0x80000000u ) < gRamSize - 256 && !( a & 3 ); }
static inline f32 & RF( u32 a )	{ return *(f32 *)( sB + a ); }
static inline u32 & RW( u32 a )	{ return *(u32 *)( sB + a ); }
static inline s32 RH( u32 a )	{ return *(s16 *)( sB + ( a ^ 2 ) ); }
static inline u32 RHU( u32 a )	{ return *(u16 *)( sB + ( a ^ 2 ) ); }
static inline s32 RB( u32 a )	{ return *(s8 *)( sB + ( a ^ 3 ) ); }
static inline void RetV0( s32 v )	{ gGPR[2]._s32[0] = v; gGPR[2]._s32[1] = v >> 31; }

#ifdef DC_NATCHK
struct SLog { u32 a, old, val; };
static SLog sLog[ 4096 ]; static u32 sNLog;
static void Log( u32 a )	{ a &= ~3u; if( sNLog < 4096 ) { sLog[ sNLog ].a = a; sLog[ sNLog++ ].old = RW( a ); } }
#else
static inline void Log( u32 )	{}
#endif
static inline void WF( u32 a, f32 v )	{ Log( a ); RF( a ) = v; }
static inline void WW( u32 a, u32 v )	{ Log( a ); RW( a ) = v; }
static inline void WH( u32 a, u32 v )	{ Log( a ); *(u16 *)( sB + ( a ^ 2 ) ) = (u16)v; }
static inline void WB( u32 a, u32 v )	{ Log( a ); *(u8 *)( sB + ( a ^ 3 ) ) = (u8)v; }
static u32 HiLo( u32 hi, u32 lo )		{ return ( hi << 16 ) + (s32)(s16)lo; }		// lui + partie basse
static f64 RD( u32 a )					{ union { u32 w[2]; f64 d; } u; u.w[0] = RW( a + 4 ); u.w[1] = RW( a ); return u.d; }

//--- sinf / cosf (libultra) ---------------------------------------------------------
// Calcul en double precision, lent sur le SH4 ; les jeux redemandent sans cesse les memes angles : cache exact
struct SAng { u32 key; f32 val; };
static SAng	sSin[ 1024 ], sCos[ 1024 ];
struct SAngK { f64 c[4], inv, hi, lo; };
static SAngK sKSin, sKCos;
#ifdef DC_STAT
u32 gNatAng[2];
#endif
static inline u32 AngIdx( u32 k )	{ return ( k * 0x9E3779B1u ) >> 22; }
static f32 AngPoly( const SAngK & K, f64 x, s32 n )
{
	const f64 z = x * x;
	const f64 s = K.c[0] + ( ( K.c[3] * z + K.c[2] ) * z + K.c[1] ) * z;
	const f32 r = f32( ( x * z ) * s + x );
	return n & 1 ? -r : r;
}
static u32 N_Sin()
{
	const u32 k = g_qwCPR[1][12]._u32[0];
	SAng & e = sSin[ AngIdx( k ) ];
	if( unlikely( e.key != k ) )
	{
		const u32 ex = ( k >> 22 ) & 0x1FF;
		if( ex >= 0x136 ) return 0;
		const f32 f = F( 12 ); f32 r;
		if( ex < 0xE6 ) r = f;
		else if( ex < 0xFF ) r = AngPoly( sKSin, f, 0 );
		else
		{
			f64 x = f; const f64 dn = x * sKSin.inv;
			const s32 n = dn >= 0.0 ? s32( dn + 0.5 ) : s32( dn - 0.5 );
			const f64 d = n; x = x - d * sKSin.hi; x = x - d * sKSin.lo;
			r = AngPoly( sKSin, x, n );
		}
		e.key = k; e.val = r;
#ifdef DC_STAT
		gNatAng[1]++;
#endif
	}
#ifdef DC_STAT
	else gNatAng[0]++;
#endif
	F( 0 ) = e.val;
	return 60;
}
static u32 N_Cos()
{
	const u32 k = g_qwCPR[1][12]._u32[0];
	SAng & e = sCos[ AngIdx( k ) ];
	if( unlikely( e.key != k ) )
	{
		if( ( ( k >> 22 ) & 0x1FF ) >= 0x136 ) return 0;
		const f32 f = F( 12 );
		f64 x = 0.0f < f ? f : -f; const f64 dn = x * sKCos.inv + 0.5;
		const s32 n = 0.0 <= dn ? s32( dn + 0.5 ) : s32( dn - 0.5 );
		const f64 d = f64( n ) - 0.5; x = x - d * sKCos.hi; x = x - d * sKCos.lo;
		e.val = AngPoly( sKCos, x, n ); e.key = k;
#ifdef DC_STAT
		gNatAng[1]++;
#endif
	}
#ifdef DC_STAT
	else gNatAng[0]++;
#endif
	F( 0 ) = e.val;
	return 70;
}
static void InitAng( SAngK & K, SAng * t, u32 inv, u32 hi, u32 lo, u32 poly )
{
	K.inv = RD( inv ); K.hi = RD( hi ); K.lo = RD( lo );
	for( int i = 0; i < 4; i++ ) K.c[i] = RD( poly + 8 + 8 * i );
	for( u32 i = 0; i < 1024; i++ ) { t[i].key = 0x7FFFFFFF; t[i].val = 0; }
}
static void I_Sin( const u32 * w )	{ InitAng( sKSin, sSin, HiLo( w[36], w[37] ), HiLo( w[64], w[65] ), HiLo( w[67], w[68] ), HiLo( w[69], w[70] ) ); }
static void I_Cos( const u32 * w )	{ InitAng( sKCos, sCos, HiLo( w[14], w[20] ), HiLo( w[41], w[42] ), HiLo( w[44], w[45] ), HiLo( w[46], w[47] ) ); }

//--- arc tangente (table du jeu) -------------------------------------------------------
static u32 sAtanTab;
static u32 At( f32 y, f32 x )
{
	if( x == 0.0f ) return RHU( sAtanTab );
	const s32 t = s32( y / x * 1024.0f + 0.5f );
	return RHU( t < 0x401 ? sAtanTab + t * 2 : sAtanTab );
}
static u32 N_Atan2()
{
	const f32 a = F( 12 ), b = F( 14 ); s32 v;
	if( 0.0f <= b )
	{
		if( 0.0f <= a )	v = b <= a ? At( b, a ) : 0x4000 - At( a, b );
		else			v = -a < b ? At( -a, b ) + 0x4000 : 0x8000 - At( b, -a );
	}
	else if( a < 0.0f )	v = -b <= -a ? At( -b, -a ) + 0x8000 : 0xC000 - At( -a, -b );
	else				v = a < -b ? At( a, -b ) + 0xC000 : -At( -b, a );
	RetV0( (s16)v );
	return 55;
}
static void I_Atan2( const u32 * w )	// la table est lue par la fonction appelee
{
	const u32 * c = (const u32 *)( sB + ( 0x80000000u | ( ( w[22] & 0x3FFFFFF ) << 2 ) ) );
	sAtanTab = HiLo( c[1], c[7] );
}

//--- matrices et vecteurs ----------------------------------------------------------------
static inline void MtxVec( const f32 * m, const f32 * v, f32 * o )
{
	o[0] = ( v[0] * m[0] + v[1] * m[4] ) + v[2] * m[8] + m[12];
	o[1] = ( v[0] * m[1] + v[1] * m[5] ) + v[2] * m[9] + m[13];
	o[2] = ( v[0] * m[2] + v[1] * m[6] ) + v[2] * m[10] + m[14];
}
static inline void Log3( u32 a )	{ Log( a ); Log( a + 4 ); Log( a + 8 ); }
static u32 N_MtxVec()
{
	if( !Ok( A0 ) || !Ok( A1 ) || !Ok( A2 ) ) return 0;
	Log3( A2 );
	MtxVec( &RF( A0 ), &RF( A1 ), &RF( A2 ) );
	return 44;
}
static u32 sCurMtx;
static u32 N_CurMtxVec()
{
	const u32 m = RW( sCurMtx );
	if( !Ok( m ) || !Ok( A0 ) || !Ok( A1 ) ) return 0;
	Log3( A1 );
	MtxVec( &RF( m ), &RF( A0 ), &RF( A1 ) );
	return 46;
}
static void I_CurMtx( const u32 * w )	{ sCurMtx = HiLo( w[0], w[1] ); }
static u32 N_MtxMul()
{
	if( !Ok( A0 ) || !Ok( A1 ) || !Ok( A2 ) ) return 0;
	const f32 * a = &RF( A0 ), * b = &RF( A1 ); f32 * o = &RF( A2 );
#ifdef DC_NATCHK
	for( int i = 0; i < 16; i++ ) Log( A2 + i * 4 );
#endif
	for( int i = 0; i < 4; i++, a++, o++ )
	{
		const f32 m0 = a[0], m1 = a[4], m2 = a[8], m3 = a[12];
		o[0]  = ( m0 * b[0]  + m1 * b[1] )  + m2 * b[2]  + m3 * b[3];
		o[4]  = ( m0 * b[4]  + m1 * b[5] )  + m2 * b[6]  + m3 * b[7];
		o[8]  = ( m0 * b[8]  + m1 * b[9] )  + m2 * b[10] + m3 * b[11];
		o[12] = ( m0 * b[12] + m1 * b[13] ) + m2 * b[14] + m3 * b[15];
	}
	return 215;
}
static u32 N_MtxFix()		// matrice flottante -> virgule fixe 16.16 (parties hautes puis basses)
{
	if( !Ok( A0 ) || !Ok( A1 ) ) return 0;
	const f32 * m = &RF( A0 ); u32 * o = &RW( A1 );
#ifdef DC_NATCHK
	for( int i = 0; i < 16; i++ ) Log( A1 + i * 4 );
#endif
	if( A0 + 64 > A1 && A1 + 64 > A0 ) return 0;
	for( int i = 0; i < 8; i++, m += 2 )
	{
		const u32 x = (u32)(s32)( m[0] * 65536.0f ), y = (u32)(s32)( m[1] * 65536.0f );
		o[i] = ( x & 0xFFFF0000u ) | ( y >> 16 );
		o[i + 8] = ( x << 16 ) | ( y & 0xFFFF );
	}
	gGPR[2] = gGPR[5];		// renvoie l'adresse du resultat (le jeu s'en sert)
	return 135;
}
static u32 N_VecS2F()
{
	if( ( A0 - 0x80000000u ) >= gRamSize - 256 || ( A0 & 1 ) || !Ok( A1 ) ) return 0;
	const u32 s = A0, d = A1;
	WF( d, f32( RH( s ) ) ); WF( d + 4, f32( RH( s + 2 ) ) ); WF( d + 8, f32( RH( s + 4 ) ) );
	return 17;
}
// Peau des personnages : position et normale de chaque sommet
static u32 N_Skin()
{
	const u32 pos = RW( SP_ + 0x10 );
	if( !Ok( A0 ) || !Ok( pos ) || ( ( A1 | A2 | A3 ) & 1 ) || ( A1 - 0x80000000u ) >= gRamSize - 0x40000 || ( A2 - 0x80000000u ) >= gRamSize - 256
		|| ( A3 - 0x80000000u ) >= gRamSize - 0x100010 ) return 0;
	const u32 n = RHU( A2 ); const f32 * m = &RF( A0 );
	const s32 px = s32( RF( pos ) ), py = s32( RF( pos + 4 ) ), pz = s32( RF( pos + 8 ) );
	u32 s = A1;
	const f32 m0 = m[0], m1 = m[1], m2 = m[2], m4 = m[4], m5 = m[5], m6 = m[6], m8 = m[8], m9 = m[9], m10 = m[10];
	for( u32 i = 0; i < n; i++, s += 10 )
	{
		const u32 o = A3 + RHU( s ) * 16;
		WH( o, px ); WH( o + 2, py ); WH( o + 4, pz );
		const f32 x = f32( RB( s + 6 ) ), y = f32( RB( s + 7 ) ), z = f32( RB( s + 8 ) );
		WB( o + 12, s32( ( x * m0 + y * m4 ) + z * m8 ) );
		WB( o + 13, s32( ( x * m1 + y * m5 ) + z * m9 ) );
		WB( o + 14, s32( ( x * m2 + y * m6 ) + z * m10 ) );
	}
	return 50 + n * 112;
}

//--- collisions : triangle vu de dessus --------------------------------------------------------
static u32 sPolyV, sNormK, sEpsNy, sEpsEdge, sNearPt;
static inline f32 Abs( f32 x )	{ return __builtin_fabsf( x ); }
static bool InBox( f32 a0, f32 a1, f32 b0, f32 b1, f32 c0, f32 c1, f32 p0, f32 p1, f32 r )
{
	f32 lo = a0, hi = a0;
	if( b0 < lo ) lo = b0; else if( a0 < b0 ) hi = b0;
	if( c0 < lo ) lo = c0; else if( hi < c0 ) hi = c0;
	if( !( lo - r <= p0 ) || !( p0 <= hi + r ) ) return false;
	lo = hi = a1;
	if( b1 < lo ) lo = b1; else if( a1 < b1 ) hi = b1;
	if( c1 < lo ) lo = c1; else if( hi < c1 ) hi = c1;
	return lo - r <= p1 && p1 <= hi + r;
}
static bool EdgeDist( f32 p0, f32 p1, f32 a0, f32 a1, f32 b0, f32 b1, f32 & out )
{
	const f32 d0 = b0 - a0, d1 = b1 - a1, L = d0 * d0 + d1 * d1;
	if( Abs( L ) < RF( sEpsEdge ) ) { out = 0.0f; return false; }
	const f32 t = ( ( p0 - a0 ) * d0 + ( p1 - a1 ) * d1 ) / L;
	const f32 q0 = d0 * t + a0, q1 = d1 * t + a1;
	WF( sNearPt, q0 ); WF( sNearPt + 4, q1 );
	const f32 e0 = q0 - p0, e1 = q1 - p1;
	out = e0 * e0 + e1 * e1;
	return 0.0f <= t && t <= 1.0f;
}
// a, b, c : sommets ; p0 = z, p1 = x
static bool InTri( const f32 * a, const f32 * b, const f32 * c, f32 p0, f32 p1, f32 lim, f32 r, f32 ny )
{
	if( !InBox( a[2], a[0], b[2], b[0], c[2], c[0], p0, p1, r ) ) return false;
	const f32 r2 = r * r;
	const f32 a0 = a[2] - p0, a1 = a[0] - p1;
	if( a0 * a0 + a1 * a1 < r2 ) return true;
	const f32 b0 = b[2] - p0, b1 = b[0] - p1;
	if( b0 * b0 + b1 * b1 < r2 ) return true;
	const f32 c0 = c[2] - p0, c1 = c[0] - p1;
	if( c0 * c0 + c1 * c1 < r2 ) return true;
	const f32 x1 = a0 * b1 - a1 * b0, x2 = b0 * c1 - b1 * c0, x3 = c0 * a1 - c1 * a0;
	if( x1 <= lim && x2 <= lim && x3 <= lim ) return true;
	const f32 nl = -lim;
	if( nl <= x1 && nl <= x2 && nl <= x3 ) return true;
	if( !( 0.5f < Abs( ny ) ) ) return false;
	f32 d;
	if( EdgeDist( p0, p1, a[2], a[0], b[2], b[0], d ) && d < r2 ) return true;
	if( EdgeDist( p0, p1, b[2], b[0], c[2], c[0], d ) && d < r2 ) return true;
	if( EdgeDist( p0, p1, c[2], c[0], a[2], a[0], d ) && d < r2 ) return true;
	return false;
}
static inline void Vert( u32 v, u32 d )	{ WF( d, f32( RH( v ) ) ); WF( d + 4, f32( RH( v + 2 ) ) ); WF( d + 8, f32( RH( v + 4 ) ) ); }
static bool PolyY( u32 poly, u32 vtx, f32 x, f32 z, f32 r, f32 & y )
{
	Vert( vtx + ( RHU( poly + 2 ) & 0x1FFF ) * 6, sPolyV );
	Vert( vtx + ( RHU( poly + 4 ) & 0x1FFF ) * 6, sPolyV + 12 );
	Vert( vtx + RHU( poly + 6 ) * 6, sPolyV + 24 );
	const f32 k = RF( sNormK );
	const f32 ny = f32( RH( poly + 10 ) ) * k;
	if( Abs( ny ) < RF( sEpsNy ) ) return false;
	const f32 * v = &RF( sPolyV );
	if( !InTri( v, v + 3, v + 6, z, x, 0.0f, r, ny ) ) return false;
	const f32 nx = f32( RH( poly + 8 ) ) * k, nz = f32( RH( poly + 12 ) ) * k;
	y = ( ( -nx * x - nz * z ) - f32( RH( poly + 14 ) ) ) / ny;
	return true;
}
static u32 N_PolyY()
{
	const u32 sp = SP_;
	if( !Ok( A0 ) || ( A1 - 0x80000000u ) >= gRamSize - 0x60000 || ( A1 & 1 ) ) return 0;
	const u32 o = RW( sp + 0x10 );
	if( !Ok( o ) ) return 0;
	f32 y; union { u32 u; f32 f; } x, z; x.u = A2; z.u = A3;
	const bool hit = PolyY( A0, A1, x.f, z.f, RF( sp + 0x14 ), y );
	if( hit ) WF( o, y );
	RetV0( hit );
	return hit ? 420 : 280;
}
static void I_PolyY( const u32 * w )
{
	#define CALLEE( i )	( (const u32 *)( sB + ( 0x80000000u | ( ( w[i] & 0x3FFFFFF ) << 2 ) ) ) )
	sPolyV = HiLo( w[5], w[6] );
	const u32 * n = CALLEE( 12 ), * t = CALLEE( 37 );
	sNormK = HiLo( n[0], n[1] ); sEpsNy = HiLo( t[4], t[5] );
	w = t; t = CALLEE( 19 );			// triangle
	w = t; t = CALLEE( 137 );			// distance au segment
	sEpsEdge = HiLo( t[10], t[11] ); sNearPt = HiLo( t[60], t[68] );
}
// Liste de triangles sous un point : le sol le plus haut sous pos
static u32 N_FloorList()
{
	const u32 sp = SP_, ctx = A0, pos = RW( sp + 0x10 );
	f32 best = RF( sp + 0x14 );
	if( ( A2 & 1 ) || ( A2 - 0x80000000u ) >= gRamSize - 4 || !Ok( ctx ) || !Ok( pos ) ) return 0;
	u32 id = RHU( A2 );
	if( id == 0xFFFF ) { F( 0 ) = best; return 40; }
	const u32 tab = RW( ctx + 0x48 ), hdr = RW( ctx );
	if( !Ok( tab ) || !Ok( hdr ) ) return 0;
	const u32 polys = RW( hdr + 0x18 ), vtx = RW( hdr + 0x10 ), mask = ( A1 & 7 ) << 13;
	if( !Ok( polys ) || ( vtx - 0x80000000u ) >= gRamSize - 0x60000 || ( vtx & 1 ) || ( tab - 0x80000000u ) >= gRamSize - 0x40000 ) return 0;
	const f32 px = RF( pos ), py = RF( pos + 4 ), pz = RF( pos + 8 ), r = RF( sp + 0x18 );
	const bool up = RW( sp + 0x1C ) & 1;
	u32 cost = 40;
	for( u32 guard = 0; guard < 4096; guard++ )
	{
		const u32 node = tab + id * 4, poly = polys + RH( node ) * 16, va = RHU( poly + 2 );
		cost += 20;
		if( !( va & mask ) && !( up && RH( poly + 10 ) < 0 ) )
		{
			if( py < f32( RH( vtx + ( va & 0x1FFF ) * 6 + 2 ) ) && py < f32( RH( vtx + ( RHU( poly + 4 ) & 0x1FFF ) * 6 + 2 ) )
				&& py < f32( RH( vtx + RHU( poly + 6 ) * 6 + 2 ) ) ) { F( 0 ) = best; return cost + 30; }
			f32 y;
			cost += 270;
			if( PolyY( poly, vtx, px, pz, r, y ) && y < py && best < y ) { best = y; WW( A3, poly ); }
		}
		id = RHU( node + 2 );
		if( id == 0xFFFF ) { F( 0 ) = best; return cost; }
	}
	return 0;
}
static void I_FloorList( const u32 * w )	{ I_PolyY( CALLEE( 98 ) ); }

//--- sinus par table (libultra sins / coss) et rotation de la matrice courante ---------------------------
#define CALLEE_W( w, i )	( (const u32 *)( sB + ( 0x80000000u | ( ( (w)[i] & 0x3FFFFFF ) << 2 ) ) ) )
static inline u32 RBU( u32 a )	{ return *(u8 *)( sB + ( a ^ 3 ) ); }
static u32 sTabUp, sTabDn, sKSinS, sKCosS;
static inline s32 Sins( u32 a )
{
	const u32 i = ( a >> 4 ) & 0x3FF;
	const s32 v = RH( a & 0x4000 ? sTabDn - i * 2 : sTabUp + i * 2 );
	return a & 0x8000 ? (s16)-v : v;
}
static u32 N_Sins()		{ RetV0( Sins( A0 ) ); return 25; }
static void I_Sins( const u32 * w )	{ sTabDn = HiLo( w[10], w[13] ); sTabUp = HiLo( w[16], w[18] ); }
static u32 N_SinS()		{ F( 0 ) = f32( Sins( A0 ) ) * RF( sKSinS ); return 42; }
static u32 N_CosS()		{ F( 0 ) = f32( Sins( A0 + 0x4000 ) ) * RF( sKCosS ); return 50; }
static bool IsSins( const u32 * c )	{ return c[0] == 0x308EFFFF && c[3] == 0x33190400; }
// Deux fonctions au code identique, aux adresses pres : l'une appelle sins, l'autre coss
static u32 (*PickAngS( const u32 * w ))()
{
	const u32 * c = CALLEE_W( w, 5 );
	if( IsSins( c ) ) { I_Sins( c ); sKSinS = HiLo( w[8], w[9] ); return N_SinS; }
	for( int i = 0; i < 10; i++ ) if( c[i] >> 26 == 3 && IsSins( CALLEE_W( c, i ) ) ) { I_Sins( CALLEE_W( c, i ) ); sKCosS = HiLo( w[8], w[9] ); return N_CosS; }
	return 0;
}
static u32 sRotMtx;
static u32 N_Rotate()		// translation, puis rotations z, y, x
{
	const u32 mp = RW( sRotMtx );
	if( !Ok( mp ) || !Ok( A0 ) || ( A1 & 1 ) || ( A1 - 0x80000000u ) >= gRamSize - 8 || !sKSinS || !sKCosS ) return 0;
#ifdef DC_NATCHK
	for( int i = 0; i < 16; i++ ) Log( mp + i * 4 );
#endif
	f32 * m = &RF( mp ); const f32 * t = &RF( A0 );
	const f32 ks = RF( sKSinS ), kc = RF( sKCosS );
	const s32 rx = RH( A1 ), ry = RH( A1 + 2 ), rz = RH( A1 + 4 );
	f32 s = f32( Sins( rz ) ) * ks, c = f32( Sins( rz + 0x4000 ) ) * kc;
	const f32 x = t[0], y = t[1], z = t[2];
	for( int i = 0; i < 4; i++ )
	{
		const f32 a = m[i], b = m[4 + i];
		m[12 + i] = m[12 + i] + ( ( a * x + b * y ) + m[8 + i] * z );
		m[i] = a * c + b * s; m[4 + i] = b * c - a * s;
	}
	if( ry )
	{
		s = f32( Sins( ry ) ) * ks; c = f32( Sins( ry + 0x4000 ) ) * kc;
		for( int i = 0; i < 4; i++ ) { const f32 a = m[i], b = m[8 + i]; m[i] = a * c - b * s; m[8 + i] = a * s + b * c; }
	}
	if( rx )
	{
		s = f32( Sins( rx ) ) * ks; c = f32( Sins( rx + 0x4000 ) ) * kc;
		for( int i = 0; i < 4; i++ ) { const f32 a = m[4 + i], b = m[8 + i]; m[4 + i] = a * c + b * s; m[8 + i] = b * c - a * s; }
	}
	return 440;
}
static void I_Rotate( const u32 * w )	{ sRotMtx = HiLo( w[7], w[9] ); PickAngS( CALLEE_W( w, 10 ) ); PickAngS( CALLEE_W( w, 13 ) ); }

//--- moteur audio ---------------------------------------------------------------------------------------
static u32 sAud;
// Echantillon deja present dans un des tampons ? (sinon : l'original lance la lecture de la cartouche)
static u32 N_SampleDma()
{
	if( A2 || ( A3 - 0x80000000u ) >= gRamSize ) return 0;
	const u32 G = sAud, n = RW( G + 0x2624 ), tab = RW( G + 0x261C ), dev = A0, size = A1;
	u32 v = RBU( A3 );
	if( v >= n || n > 256 || !Ok( tab ) ) return 0;
	u32 e = tab + v * 16;
	for( u32 i = 0; i <= n; e = tab + i * 16, i++ )
	{
		const s32 d = s32( dev - RW( e + 4 ) );
		if( d < 0 || RHU( e + 10 ) - size < (u32)d ) continue;
		if( !RBU( e + 14 ) )
		{
			u32 r = RBU( G + 0x282C ); const u32 k = RBU( e + 13 );
			if( r != k )
			{
				WB( G + 0x262C + k, RBU( G + 0x262C + r ) );
				WB( tab + RBU( G + 0x262C + r ) * 16 + 13, k );
				r = RBU( G + 0x282C );
			}
			WB( G + 0x282C, r + 1 );
		}
		WB( e + 14, 2 );
		RetV0( RW( e ) + dev - RW( e + 4 ) );
		return 40 + i * 14;
	}
	return 0;
}
static void I_SampleDma( const u32 * w )	{ sAud = HiLo( w[10], w[11] ); }

static u32 sEnvA, sEnvB;
static u32 N_Envelope()		// commandes de volume d'une voix
{
	const u32 cmd = A0, sub = A1, st = A2, sp = SP_;
	const s32 n = s32( A3 ) >> 3;
	if( !Ok( cmd ) || !Ok( sub ) || !Ok( st ) || n <= 0 ) return 0;
	const u32 w = RW( sub );
	if( w & 0x10000 ) return 0;
	const s32 tl = ( RHU( sub + 8 ) << 4 ) & 0xFFFF, tr = ( RHU( sub + 10 ) << 4 ) & 0xFFFF, cl = RHU( st + 16 ), cr = RHU( st + 18 );
	const u32 rv = RBU( sub + 5 ), rs = RBU( st + 4 );
	const s32 rl = cl == tl ? 0 : (s16)( ( tl - cl ) / n ), rr = cr == tr ? 0 : (s16)( ( tr - cr ) / n );
	s32 rw = 0;
	if( rs != rv ) { rw = ( ( s32( rv & 0x7F ) - s32( rs & 0x7F ) ) * 512 ) / n; WB( st + 4, rv ); }
	WH( st + 16, cl + rl * n ); WH( st + 18, cr + rr * n );
	WW( cmd, 0x12000000 | ( ( ( rs & 0x7F ) * 2 ) << 16 ) | ( rw & 0xFFFF ) );
	WW( cmd + 4, ( (u32)rl << 16 ) | ( rr & 0xFFFF ) );
	WW( cmd + 8, 0x16000000 );
	WW( cmd + 12, ( (u32)cl << 16 ) | cr );
	const u32 dry = RW( sEnvA );
	WW( cmd + 20, dry );
	WW( cmd + 16, RW( sEnvB ) | ( ( RHU( sp + 0x12 ) >> 4 & 0xFF ) << 16 ) | ( ( A3 & 0xFF ) << 8 ) | ( ( rs >> 7 ) << 4 )
		| ( ( w >> 25 & 1 ) << 3 ) | ( ( w >> 24 & 1 ) << 2 ) | ( ( w >> 27 & 1 ) << 1 ) | ( w >> 26 & 1 ) );
	RetV0( cmd + 24 );
	return 190;
}
static void I_Envelope( const u32 * w )	{ sEnvA = HiLo( w[86], w[157] ); sEnvB = HiLo( w[163], w[164] ); }

static u32 sVM, sVMono, sVDefL, sVDefR, sVStL, sVStR, sVK, sVF1, sVF2, sVF3;
static u32 N_Voice()		// reglages d'une voix : hauteur, panoramique, volumes
{
	const u32 note = A0, d = A1, at = A2;
	if( !Ok( note ) || !Ok( d ) || !Ok( at ) ) return 0;
	const s32 mode = RB( sVM ); const u32 pos = RBU( note + 0x35 );
	if( pos && mode == 1 ) return 0;		// casque : rare
	const u32 rev = RBU( at ), st = RBU( at + 3 ), pan = RBU( at + 2 ) & 0x7F;
	f32 vel = RF( at + 8 ); const f32 fr = RF( at + 4 );
	u32 b1 = RBU( note + 0xC1 ), b0 = ( RBU( note + 0xC0 ) & 0xF0 ) | ( st & 3 );
	f32 f;
	if( fr < 2.0f ) { b1 &= 0xFD; const f32 k = RF( sVF1 ); f = k < fr ? k : fr; }
	else { b1 |= 2; f = RF( sVF2 ) < fr ? RF( sVF3 ) : fr * 0.5f; }
	WW( d + 16, RW( note + 0xD0 ) );
	WB( d + 6, RBU( note + 0xC6 ) );
	WH( d + 12, s32( f * 32768.0f ) );
	f32 l, r;
	if( pos && !mode )
	{
		b1 &= 0xFE;
		WB( d + 3, 0 ); WB( d + 4, 0 );
		l = RF( sVStL + pan * 4 ); r = RF( sVStR - pan * 4 );
		const u32 auto_ = ( pan < 0x20 ? 4 : 0 ) | ( pan >= 0x61 ? 8 : 0 ), man = st & 12;
		switch( ( st >> 4 ) & 3 ) { case 0: b0 |= auto_; break; case 1: b0 |= man; break; case 2: b0 |= auto_ | man; break; case 3: b0 |= auto_ ^ man; break; }
	}
	else if( mode == 3 ) { b0 &= 0xFC; l = r = RF( sVMono ); }
	else { b0 |= st & 12; l = RF( sVDefL + pan * 4 ); r = RF( sVDefR - pan * 4 ); }
	if( vel < 0.0f ) vel = 0.0f;
	if( 1.0f < vel ) vel = 1.0f;
	const f32 k = RF( sVK );
	WB( d, b0 ); WB( d + 1, b1 );
	WH( d + 8, s32( vel * l * k ) ); WH( d + 10, s32( vel * r * k ) );
	WB( d + 2, RBU( at + 1 ) ); WW( d + 20, RW( at + 16 ) ); WB( d + 7, RBU( at + 20 ) ); WH( d + 14, RHU( at + 22 ) ); WB( d + 5, rev );
	return 220;
}
static void I_Voice( const u32 * w )
{
	sVM = HiLo( w[55], w[60] ); sVMono = HiLo( w[211], w[212] );
	sVDefL = HiLo( w[229], w[239] ); sVDefR = HiLo( w[242], w[244] ); sVStL = HiLo( w[103], w[107] ); sVStR = HiLo( w[110], w[112] ); sVK = HiLo( w[258], w[259] );
	const u32 * c = CALLEE_W( w, 30 );
	sVF1 = HiLo( c[3], c[8] ); sVF2 = HiLo( c[20], c[23] ); sVF3 = HiLo( c[29], c[31] );
}
// Vidage du cache de donnees de la N64 : sans effet ici (512 lignes parcourues une a une par l'original)
//--- petites boucles du jeu ----------------------------------------------------------------------------
static u32 N_Clear()		// memoire de travail d'un acteur : le jeu l'efface octet par octet
{
	if( !Ok( A0 ) ) return 0;
	const u32 n = A1, d = RW( A0 + 8 );
	if( !n || n > 0x40000 || ( d - 0x80000000u ) >= gRamSize - 0x40000 || ( A0 + 12 > d && A0 < d + n ) ) return 0;
#ifdef DC_NATCHK
	if( n > 8000 ) return 0;
	for( u32 a = d & ~3u; a < d + n; a += 4 ) Log( a );
#endif
	u32 a = d; const u32 e = d + n;
	while( ( a & 3 ) && a < e ) { *(u8 *)( sB + ( a ^ 3 ) ) = 0; a++; }
	memset( sB + a, 0, ( e - a ) & ~3u ); a += ( e - a ) & ~3u;
	while( a < e ) { *(u8 *)( sB + ( a ^ 3 ) ) = 0; a++; }
	RetV0( (s32)e );
	return 6 * n + 8;
}
static u32 N_NoCache()	{ return 2050; }

//--- reconnaissance -------------------------------------------------------------------------------
struct SNat { u32 first, len, hash; u32 (*fn)(); void (*init)( const u32 * w ); const char * name; int ret; };
static const SNat kNat[] =
{
#include "NativeSigs.inl"
};
enum { NNAT = sizeof( kNat ) / sizeof( kNat[0] ) };
static u32 Masked( u32 w )		// sans les adresses, propres a chaque jeu
{
	const u32 o = w >> 26, rs = ( w >> 21 ) & 31, rt = ( w >> 16 ) & 31;
	if( o == 3 ) return w & 0xFC000000;
	if( o == 15 ) return w & 0xFFFF0000;
	if( ( o == 9 || ( o >= 32 && o <= 37 ) || o == 49 || o == 53 || o == 57 ) && ( rs == 1 || ( rs == rt && rs != 29 && o < 48 ) ) ) return w & 0xFFFF0000;
	return w;
}
static const SNat * Match( const u32 * w )
{
	for( u32 i = 0; i < NNAT; i++ )
	{
		if( kNat[i].first != Masked( w[0] ) ) continue;
		u32 h = 0x811C9DC5;
		for( u32 k = 0; k < kNat[i].len; k++ ) h = ( h ^ Masked( w[k] ) ) * 0x01000193;
		if( h == kNat[i].hash ) return &kNat[i];
	}
	return 0;
}
#ifdef DC_NATCHK
u32 sChkBad[ 24 ], sChkOk[ 24 ], sChkSkip[ 24 ]; static u32 sChkPc[ 24 ]; static NativeFn sChkFn[ 24 ];
extern bool CPU_StepUntil( u32 pc, u32 ra );
static u32 Checked( int i )
{
	static register_set g0, c0, g1, c1; static bool busy = false;
	if( busy ) return 0;
	memcpy( &g0, &gGPR, sizeof( g0 ) ); memcpy( &c0, &g_qwCPR[1], sizeof( c0 ) );
	sNLog = 0;
	const u32 n = sChkFn[i]();
	memcpy( &g1, &gGPR, sizeof( g1 ) ); memcpy( &c1, &g_qwCPR[1], sizeof( c1 ) );
	for( u32 k = 0; k < sNLog; k++ ) sLog[k].val = RW( sLog[k].a );
	for( u32 k = sNLog; k--; ) RW( sLog[k].a ) = sLog[k].old;
	memcpy( &gGPR, &g0, sizeof( g0 ) ); memcpy( &g_qwCPR[1], &c0, sizeof( c0 ) );
	if( !n || sNLog >= 4096 ) { sChkSkip[i]++; return 0; }
	static u32 nsnap[24], cnt[24], sSum[512]; const u32 sp = g0[29]._u32[0];
	const bool snap = nsnap[i] < 10 || ++cnt[i] % 20000 == 0;
	if( snap ) for( u32 pg = 0; pg < gRamSize >> 14; pg++ )
	{
		const u32 * m = (const u32 *)g_pu8RamBase; u32 t = 0;
		for( u32 q = pg * 4096; q < ( pg + 1 ) * 4096; q++ ) { const u32 ad = 0x80000000u + q * 4; if( !( ad + 1024 >= sp && ad < sp + 16 ) ) t += m[q]; }
		sSum[pg] = t;
	}
	busy = true;
	const bool done = CPU_StepUntil( sChkPc[i], g0[31]._u32[0] );
	busy = false;
	if( !done ) { sChkSkip[i]++; return 0; }
	bool bad = false; u32 ba = 0, bv = 0, bo = 0;
	for( u32 k = 0; k < sNLog; k++ ) if( RW( sLog[k].a ) != sLog[k].val ) { bad = true; ba = sLog[k].a; bv = sLog[k].val; bo = RW( ba ); break; }
	if( !bad && kNat[i].ret == 1 && gGPR[2]._u32[0] != g1[2]._u32[0] ) { bad = true; ba = 2; bv = g1[2]._u32[0]; bo = gGPR[2]._u32[0]; }
	if( !bad && kNat[i].ret == 2 && g_qwCPR[1][0]._u32[0] != c1[0]._u32[0] ) { bad = true; ba = 3; bv = c1[0]._u32[0]; bo = g_qwCPR[1][0]._u32[0]; }
	// Valeur renvoyee non declaree : v0 ou f0 modifie par l'original, autrement que par la version native
	{
		static u32 nv[24], nf[24], arg[24];
		if( kNat[i].ret != 1 && gGPR[2]._u32[0] != g1[2]._u32[0] )
		{
			nv[i]++; const u32 v = gGPR[2]._u32[0];
			for( int q = 4; q < 8; q++ ) if( v == g0[q]._u32[0] && v ) { arg[i]++; if( nv[i] < 4 ) dbgio_printf( "NATRET %s v0=%08lx = a%d\n", kNat[i].name, v, q - 4 ); }
			if( nv[i] == 200 ) dbgio_printf( "NATRET %s v0 different 200 fois, dont argument %lu\n", kNat[i].name, arg[i] );
		}
		if( kNat[i].ret != 2 && g_qwCPR[1][0]._u32[0] != c1[0]._u32[0] && ++nf[i] == 1 ) dbgio_printf( "NATRET %s f0 modifie\n", kNat[i].name );
	}
	if( snap )		// ecritures de l'original oubliees par la version native ?
	{
		nsnap[i]++;
		for( u32 k = 0; k < sNLog; k++ )
		{
			const u32 ad = sLog[k].a & ~3u; bool dup = false; for( u32 q = 0; q < k; q++ ) if( ( sLog[q].a & ~3u ) == ad ) { dup = true; break; }
			if( !dup && !( ad + 1024 >= sp && ad < sp + 16 ) ) sSum[ ( ad & 0x7FFFFF ) >> 14 ] += RW( ad ) - sLog[k].old;
		}
		const u32 * m = (const u32 *)g_pu8RamBase;
		for( u32 pg = 0; pg < gRamSize >> 14; pg++ )
		{
			u32 t = 0; for( u32 q = pg * 4096; q < ( pg + 1 ) * 4096; q++ ) { const u32 ad = 0x80000000u + q * 4; if( !( ad + 1024 >= sp && ad < sp + 16 ) ) t += m[q]; }
			if( t != sSum[pg] ) dbgio_printf( "NATMEM %s page %08lx (sp %08lx)\n", kNat[i].name, 0x80000000u + ( pg << 14 ), sp );
		}
	}
	if( bad ) { if( sChkBad[i]++ < 6 ) dbgio_printf( "NATBAD %s a=%08lx natif=%08lx original=%08lx f12=%08lx\n", kNat[i].name, ba, bv, bo, c0[12]._u32[0] ); }
	else sChkOk[i]++;
	return n;
}
#endif

#ifdef DC_NATCHK
template< int I > static u32 Chk()	{ return Checked( I ); }
static const NativeFn kChk[24] = { Chk<0>, Chk<1>, Chk<2>, Chk<3>, Chk<4>, Chk<5>, Chk<6>, Chk<7>, Chk<8>, Chk<9>, Chk<10>, Chk<11>, Chk<12>, Chk<13>, Chk<14>, Chk<15>, Chk<16>, Chk<17>, Chk<18>, Chk<19>, Chk<20>, Chk<21>, Chk<22>, Chk<23> };
void Native_Report()	{ for( int i = 0; i < NNAT; i++ ) dbgio_printf( "[NATCHK] %s ok=%lu faux=%lu laisses=%lu\n", kNat[i].name, sChkOk[i], sChkBad[i], sChkSkip[i] ); }
#endif
#ifdef DC_NATCHK
static u32 sSinSPc;
#endif
NativeFn Native_Find( const u32 * ip, u32 & len )
{
	sB = g_pu8RamBase - 0x80000000u;
	const SNat * n = Match( ip );
	if( !n ) return 0;
	if( n->init ) n->init( ip );
	u32 (*fn)() = n->fn;
	if( fn == N_SinS && !( fn = PickAngS( ip ) ) ) return 0;
	len = n->len;
#ifdef DC_STAT
	dbgio_printf( "[NATIF] %s\n", n->name );
#endif
#ifdef DC_NATCHK
	sChkPc[ n - kNat ] = 0x80000000u + ( (u32)ip - (u32)g_pu8RamBase );
	{ int i = n - kNat; if( fn == N_CosS ) i++; sChkPc[i] = sChkPc[ n - kNat ]; sChkFn[i] = fn; if( fn == N_CosS ) sChkPc[ n - kNat ] = sSinSPc; else if( fn == N_SinS ) sSinSPc = sChkPc[i]; return kChk[i]; }
#endif
	return fn;
}
