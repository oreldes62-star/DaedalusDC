//*****************************************************************************
// Interpreteur rapide pour Dreamcast (inclus par CPU.cpp)
//
// L'interpreteur d'origine relit et reecrit tout l'etat (PC, pointeur, COUNT,
// evenement, etat du delay slot) a chaque instruction, plus un ou deux appels de
// fonction. Ici cet etat vit dans des variables locales, et les instructions
// courantes sont traitees sur place. Tout le reste (TLB, COP0, doubles, registres
// materiels, exceptions...) repasse par CPU_EXECUTE_OP() apres synchronisation :
// un seul code fait donc autorite pour les cas delicats.
//*****************************************************************************

#define FC_RS		r[ ( op >> 21 ) & 31 ]
#define FC_RT		r[ ( op >> 16 ) & 31 ]
#define FC_RD		r[ ( op >> 11 ) & 31 ]
#define FC_SA		( ( op >> 6 ) & 31 )
#define FC_IMM		( (s32)(s16)op )
#define FC_SET32( reg, v )	do { s32 v_ = (s32)( v ); (reg)._s32[0] = v_; (reg)._s32[1] = v_ >> 31; } while( 0 )
#define FC_BOOL( reg, v )	do { u32 v_ = ( v ) ? 1 : 0; (reg)._u32[0] = v_; (reg)._u32[1] = 0; } while( 0 )
#define FC_RPTR( a )	( (s32)( reinterpret_cast< u32 >( g_ReadAddressPointerLookupTable[ (a) >> 18 ] ) + (a) ) )
#define FC_WPTR( a )	( (s32)( reinterpret_cast< u32 >( g_WriteAddressPointerLookupTable[ (a) >> 18 ] ) + (a) ) )
#define FC_FPR( n )		cop1[ n ]
#define FC_FS			( ( op >> 11 ) & 31 )
#define FC_FT			( ( op >> 16 ) & 31 )
#define FC_FD			( ( op >> 6 ) & 31 )
#define FC_LOAD( expr_align )	u32 a = FC_RS._u32[0] + FC_IMM; s32 p = FC_RPTR( a expr_align ); if( __builtin_expect( p < 0, 0 ) ) goto slow;
#define FC_STORE( expr_align )	u32 a = FC_RS._u32[0] + FC_IMM; s32 p = FC_WPTR( a expr_align ); if( __builtin_expect( p < 0, 0 ) ) goto slow;
// Branche prise : offset -1 = boucle d'attente, laissee a SpeedHack() du code d'origine
#define FC_BRANCH( cond )	if( in_delay ) goto slow; if( cond ) { if( (s16)op == -1 ) goto slow; target = pc + 4 + ( FC_IMM << 2 ); goto taken; } break;
#define FC_BRANCHL( cond )	if( in_delay || !( cond ) || (s16)op == -1 ) goto slow; target = pc + 4 + ( FC_IMM << 2 ); goto taken;

#define FC_SYNC()	do {															\
		gCPUState.CurrentPC = pc; g_pPCMemBase = (u8 *)ip;							\
		gCPUState.Delay = in_delay ? EXEC_DELAY : NO_DELAY; gCPUState.TargetPC = target;	\
		*(u32 *)&g_qwCPR[0][C0_COUNT] += count0 - count;							\
		gpFirstCPUEvent->mCount = count; count0 = count; } while( 0 )
#define FC_LOADSTATE()	do {														\
		pc = gCPUState.CurrentPC; ip = (const u32 *)g_pPCMemBase;					\
		in_delay = gCPUState.Delay == EXEC_DELAY; target = gCPUState.TargetPC;		\
		count = count0 = gpFirstCPUEvent->mCount;									\
		cop1_ok = R4300Instruction[ OP_COPRO1 ] == R4300_CoPro1; } while( 0 )

static __attribute__((noinline)) void CPU_FastRunDC()
{
	REG64 * const	r = &gGPR[0];
	REG64 * const	cop1 = &g_qwCPR[1][0];
	u32				pc, target;
	const u32 *		ip;
	s32				count, count0;
	bool			in_delay, cop1_ok;

	if( gCPUState.Delay == DO_DELAY )
	{
		CPU_EXECUTE_OP< false, false, false >();
		return;
	}
	FC_LOADSTATE();

#ifndef DC_NO_JIT
	bool jit = gFrontDynarec && ( SH4::sEnter || SH4::Init() ) && R4300SpecialInstruction[ 8 ] == R4300_Special_JR;
	bool try_jit = jit;
	bool cold = false;		// code froid : interprete jusqu'a la prochaine branche prise
	u32 * link; u32 flushes, code;
#endif

	for( ;; )
	{
#ifndef DC_NO_JIT
		if( try_jit && !in_delay && ( pc - 0x80000000u ) < gRamSize )
		{
			link = NULL;
			for( ;; )
			{
				flushes = SH4::sFlushes;
				code = SH4::Find( pc, ip );
				if( code <= 1 ) { cold = !code; break; }
				// Liaison directe du bloc precedent (sauf si le cache vient d'etre vide)
				if( link && flushes == SH4::sFlushes ) *link = code;
#ifdef DC_STAT
				{ extern u32 gJitUs, gJitOps; s32 c0 = count; u64 t0 = timer_ns_gettime64(); SH4::sEnter( code, count ); gJitUs += u32( timer_ns_gettime64() - t0 ) / 10; gJitOps += c0 - SH4::sRet.count; }
#else
				SH4::sEnter( code, count );
#endif
				if( SH4::sRet.kind == SH4::K_LINK ) SH4::sLinks++; else if( SH4::sRet.kind == SH4::K_MISS ) { SH4::sMiss++;
#ifdef DC_STAT
					{ const SH4::SEntry & me = SH4::sTable[ ( SH4::sRet.pc >> 2 ) & ( SH4::JIT_HASH - 1 ) ]; if( me.pc == SH4::sRet.pc ) SH4::sMissKind[ me.code == 1 ? 0 : 1 ]++; else SH4::sMissKind[2]++; }
#endif
				}
				count = SH4::sRet.count; pc = SH4::sRet.pc;
				if( gCPUState.StuffToDo ) { FC_SYNC(); CPU_SetPC( pc ); if( count <= 0 ) CPU_HANDLE_COUNT_INTERRUPT(); return; }
				link = SH4::sRet.kind == SH4::K_LINK ? SH4::sRet.link : NULL;
				if( ( pc - 0x80000000u ) >= gRamSize )
				{
					FC_SYNC(); CPU_SetPC( pc );
					if( gCPUState.StuffToDo ) return;
					FC_LOADSTATE();
					if( count <= 0 ) goto event;
					break;
				}
				ip = (const u32 *)FC_RPTR( pc );
				if( count <= 0 ) goto event;
				if( SH4::sRet.kind == SH4::K_INTERP ) break;
			}
			try_jit = false;
			SH4::sInterp++;
#if defined(DC_BENCH) || defined(DC_STAT)
			{ u32 w = *ip >> 26; w = w ? w : 128 + ( *ip & 63 ); SH4::sWhy[w]++; SH4::sWhyPc[w] = pc; }
#endif
		}
		else if( jit && !in_delay && !cold ) try_jit = true;
#endif
		u32 op; op = *ip;

		switch( op >> 26 )
		{
		case 0:		// SPECIAL
			switch( op & 63 )
			{
			case 0:		if( op ) { FC_SET32( FC_RD, FC_RT._u32[0] << FC_SA ); goto check_r0; } break;
			case 2:		FC_SET32( FC_RD, FC_RT._u32[0] >> FC_SA ); goto check_r0;
			case 3:		FC_SET32( FC_RD, FC_RT._s32[0] >> FC_SA ); goto check_r0;
			case 4:		FC_SET32( FC_RD, FC_RT._u32[0] << ( FC_RS._u32[0] & 31 ) ); goto check_r0;
			case 6:		FC_SET32( FC_RD, FC_RT._u32[0] >> ( FC_RS._u32[0] & 31 ) ); goto check_r0;
			case 7:		FC_SET32( FC_RD, FC_RT._s32[0] >> ( FC_RS._u32[0] & 31 ) ); goto check_r0;
			case 8:		// JR (le gestionnaire est remplace pendant le demarrage : on respecte la table)
				if( in_delay || R4300SpecialInstruction[ 8 ] != R4300_Special_JR ) goto slow;
				target = FC_RS._u32[0];
				goto taken;
			case 9:		// JALR
				if( in_delay ) goto slow;
				target = FC_RS._u32[0];
				if( FC_FS ) FC_SET32( FC_RD, pc + 8 );
				goto taken;
			case 16:	FC_RD._u64 = g_qwMultHI._u64; goto check_r0;
			case 18:	FC_RD._u64 = g_qwMultLO._u64; goto check_r0;
			case 24:	{ s64 m = (s64)FC_RS._s32[0] * (s64)FC_RT._s32[0]; FC_SET32( g_qwMultLO, m ); FC_SET32( g_qwMultHI, m >> 32 ); } break;
			case 25:	{ u64 m = (u64)FC_RS._u32[0] * (u64)FC_RT._u32[0]; FC_SET32( g_qwMultLO, m ); FC_SET32( g_qwMultHI, m >> 32 ); } break;
			case 32:	// ADD (l'original ignore aussi le debordement)
			case 33:	FC_SET32( FC_RD, FC_RS._u32[0] + FC_RT._u32[0] ); goto check_r0;
			case 34:
			case 35:	FC_SET32( FC_RD, FC_RS._u32[0] - FC_RT._u32[0] ); goto check_r0;
			case 36:	{ u32 l = FC_RS._u32[0] & FC_RT._u32[0], h = FC_RS._u32[1] & FC_RT._u32[1]; FC_RD._u32[0] = l; FC_RD._u32[1] = h; } goto check_r0;
			case 37:	{ u32 l = FC_RS._u32[0] | FC_RT._u32[0], h = FC_RS._u32[1] | FC_RT._u32[1]; FC_RD._u32[0] = l; FC_RD._u32[1] = h; } goto check_r0;
			case 38:	{ u32 l = FC_RS._u32[0] ^ FC_RT._u32[0], h = FC_RS._u32[1] ^ FC_RT._u32[1]; FC_RD._u32[0] = l; FC_RD._u32[1] = h; } goto check_r0;
			case 39:	{ u32 l = ~( FC_RS._u32[0] | FC_RT._u32[0] ), h = ~( FC_RS._u32[1] | FC_RT._u32[1] ); FC_RD._u32[0] = l; FC_RD._u32[1] = h; } goto check_r0;
			case 42:	{ const REG64 & x = FC_RS; const REG64 & y = FC_RT; bool lt = x._s32[1] == y._s32[1] ? x._u32[0] < y._u32[0] : x._s32[1] < y._s32[1]; FC_BOOL( FC_RD, lt ); } goto check_r0;
			case 43:	{ const REG64 & x = FC_RS; const REG64 & y = FC_RT; bool lt = x._u32[1] == y._u32[1] ? x._u32[0] < y._u32[0] : x._u32[1] < y._u32[1]; FC_BOOL( FC_RD, lt ); } goto check_r0;
			default:	goto slow;
			}
			break;

		case 1:		// REGIMM
			switch( ( op >> 16 ) & 31 )
			{
			case 0:		FC_BRANCH( FC_RS._s32[0] < 0 );
			case 1:		FC_BRANCH( FC_RS._s32[0] >= 0 );
			case 2:		FC_BRANCHL( FC_RS._s32[0] < 0 );
			case 3:		FC_BRANCHL( FC_RS._s32[0] >= 0 );
			default:	goto slow;
			}
			break;

		case 2:		// J
			{
				if( in_delay ) goto slow;
				u32 t = ( pc & 0xF0000000 ) | ( ( op & 0x03FFFFFF ) << 2 );
				if( t == pc ) goto slow;
				target = t;
				goto taken;
			}
		case 3:		// JAL
			if( in_delay ) goto slow;
			target = ( pc & 0xF0000000 ) | ( ( op & 0x03FFFFFF ) << 2 );
			FC_SET32( r[31], pc + 8 );
			goto taken;

		case 4:		FC_BRANCH( FC_RS._u32[0] == FC_RT._u32[0] );
		case 5:		FC_BRANCH( FC_RS._u32[0] != FC_RT._u32[0] );
		case 6:		FC_BRANCH( FC_RS._s32[0] <= 0 );
		case 7:		FC_BRANCH( FC_RS._s32[0] > 0 );
		case 20:	FC_BRANCHL( FC_RS._u64 == FC_RT._u64 );
		case 21:	FC_BRANCHL( FC_RS._u64 != FC_RT._u64 );
		case 22:	FC_BRANCHL( FC_RS._s32[0] <= 0 );
		case 23:	FC_BRANCHL( FC_RS._s32[0] > 0 );

		case 8:
		case 9:		FC_SET32( FC_RT, FC_RS._u32[0] + FC_IMM ); goto check_r0;
		case 10:	{ const REG64 & x = FC_RS; s32 i = FC_IMM, h = i >> 31; bool lt = x._s32[1] == h ? x._u32[0] < (u32)i : x._s32[1] < h; FC_BOOL( FC_RT, lt ); } goto check_r0;
		case 11:	{ const REG64 & x = FC_RS; s32 i = FC_IMM, h = i >> 31; bool lt = x._s32[1] == h ? x._u32[0] < (u32)i : x._u32[1] < (u32)h; FC_BOOL( FC_RT, lt ); } goto check_r0;
		case 12:	{ u32 l = FC_RS._u32[0] & ( op & 0xFFFF ); FC_RT._u32[0] = l; FC_RT._u32[1] = 0; } goto check_r0;
		case 13:	{ u32 l = FC_RS._u32[0] | ( op & 0xFFFF ), h = FC_RS._u32[1]; FC_RT._u32[0] = l; FC_RT._u32[1] = h; } goto check_r0;
		case 14:	{ u32 l = FC_RS._u32[0] ^ ( op & 0xFFFF ), h = FC_RS._u32[1]; FC_RT._u32[0] = l; FC_RT._u32[1] = h; } goto check_r0;
		case 15:	FC_SET32( FC_RT, op << 16 ); goto check_r0;

		case 32:	{ FC_LOAD( ^ 3 ); s32 v = *(s8 *)p;  FC_SET32( FC_RT, v ); } goto check_r0;
		case 33:	{ FC_LOAD( ^ 2 ); s32 v = *(s16 *)p; FC_SET32( FC_RT, v ); } goto check_r0;
		case 35:	{ FC_LOAD( ); s32 v = *(s32 *)p; FC_SET32( FC_RT, v ); } goto check_r0;
		case 36:	{ FC_LOAD( ^ 3 ); u32 v = *(u8 *)p;  FC_RT._u32[0] = v; FC_RT._u32[1] = 0; } goto check_r0;
		case 37:	{ FC_LOAD( ^ 2 ); u32 v = *(u16 *)p; FC_RT._u32[0] = v; FC_RT._u32[1] = 0; } goto check_r0;
		case 55:	{ FC_LOAD( ); u32 h = ((u32 *)p)[0], l = ((u32 *)p)[1]; FC_RT._u32[0] = l; FC_RT._u32[1] = h; } goto check_r0;
		case 40:	{ FC_STORE( ^ 3 ); *(u8 *)p = FC_RT._u8[0]; } break;
		case 41:	{ FC_STORE( ^ 2 ); *(u16 *)p = FC_RT._u16[0]; } break;
		case 43:	{ FC_STORE( ); *(u32 *)p = FC_RT._u32[0]; } break;
		case 63:	{ FC_STORE( ); ((u32 *)p)[0] = FC_RT._u32[1]; ((u32 *)p)[1] = FC_RT._u32[0]; } break;

		case 49:	{ if( !cop1_ok ) goto slow; FC_LOAD( );  FC_FPR( FC_FT )._u32[0] = *(u32 *)p; } break;
		case 57:	{ if( !cop1_ok ) goto slow; FC_STORE( ); *(u32 *)p = FC_FPR( FC_FT )._u32[0]; } break;

		case 17:	// COP1
			if( !cop1_ok ) goto slow;
			switch( ( op >> 21 ) & 31 )
			{
			case 0:		FC_SET32( FC_RT, FC_FPR( FC_FS )._s32[0] ); goto check_r0;		// MFC1
			case 4:		FC_FPR( FC_FS )._u32[0] = FC_RT._u32[0]; break;					// MTC1
			case 8:		// BC1x
				{
					bool c = ( g_qwCCR[1][31]._u32[0] & FPCSR_C ) != 0;
					switch( ( op >> 16 ) & 3 )
					{
					case 0:		if( in_delay ) goto slow; if( !c ) { target = pc + 4 + ( FC_IMM << 2 ); goto taken; } break;
					case 1:		if( in_delay ) goto slow; if( c )  { target = pc + 4 + ( FC_IMM << 2 ); goto taken; } break;
					default:	goto slow;
					}
				}
				break;
			case 16:	// simple precision
				{
					f32 x = FC_FPR( FC_FS )._f32[0];
					switch( op & 63 )
					{
					case 0:		FC_FPR( FC_FD )._f32[0] = x + FC_FPR( FC_FT )._f32[0]; break;
					case 1:		FC_FPR( FC_FD )._f32[0] = x - FC_FPR( FC_FT )._f32[0]; break;
					case 2:		FC_FPR( FC_FD )._f32[0] = x * FC_FPR( FC_FT )._f32[0]; break;
					case 60:	if( x < FC_FPR( FC_FT )._f32[0] )  g_qwCCR[1][31]._u32[0] |= FPCSR_C; else g_qwCCR[1][31]._u32[0] &= ~FPCSR_C; break;
					case 62:	if( x <= FC_FPR( FC_FT )._f32[0] ) g_qwCCR[1][31]._u32[0] |= FPCSR_C; else g_qwCCR[1][31]._u32[0] &= ~FPCSR_C; break;
					default:	goto slow;
					}
				}
				break;
			default:	goto slow;
			}
			break;

		default:
			goto slow;
		}
		goto next;

	check_r0:
		r[0]._u64 = 0;

	next:
		--count;
		if( __builtin_expect( in_delay, 0 ) )
		{
			in_delay = false;
#ifndef DC_NO_JIT
			cold = false; try_jit = jit;
#endif
			pc = target;
			s32 p = FC_RPTR( pc );
			if( __builtin_expect( p < 0, 0 ) )
			{
				// Code en memoire TLB ou en ROM : la version d'origine s'en charge
				FC_SYNC();
				CPU_SetPC( target );
				if( gCPUState.StuffToDo ) { if( count <= 0 ) CPU_HANDLE_COUNT_INTERRUPT(); return; }
				FC_LOADSTATE();
			}
			else
				ip = (const u32 *)p;
		}
		else
		{
			pc += 4;
			ip++;
		}
		if( __builtin_expect( count <= 0, 0 ) )
			goto event;
		continue;

	taken:		// branche prise : l'instruction suivante est le delay slot
		in_delay = true;
		pc += 4;
		ip++;
		if( --count <= 0 )
			goto event;
		continue;

	event:
		FC_SYNC();
#ifndef DC_NO_JIT
		cold = false;
#endif
		CPU_HANDLE_COUNT_INTERRUPT();
		if( gCPUState.StuffToDo )
			return;
		FC_LOADSTATE();
		continue;

	slow:
		FC_SYNC();
#ifndef DC_NO_JIT
		{ const u32 pc0 = pc;
#endif
		CPU_EXECUTE_OP< false, false, false >();
		if( gCPUState.StuffToDo )
			return;
		FC_LOADSTATE();
#ifndef DC_NO_JIT
		if( pc != pc0 + 4 ) cold = false; }
		if( !jit ) jit = SH4::sBuf && R4300SpecialInstruction[ 8 ] == R4300_Special_JR;
#endif
	}
}
