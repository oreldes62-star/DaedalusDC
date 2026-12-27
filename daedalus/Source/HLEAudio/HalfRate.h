#ifndef HLEAUDIO_HALFRATE_H
#define HLEAUDIO_HALFRATE_H
// Demi-cadence : quand l'emulation est durablement en retard, un seul echantillon est calcule par paire
// et ecrit deux fois. Les tampons restent toujours valides : chaque etape peut passer d'un mode a l'autre
// a tout moment. L'entrelacement final recalcule l'echantillon intermediaire par interpolation.
#include "Base/Types.h"
extern bool gAudioHalf;

// Ajoute v (16 bits signes) a la moitie haute du mot, avec saturation, et recopie le resultat dans les deux moities
static inline __attribute__((always_inline)) u32 HalfAdd( s32 word, s32 v )
{
	s32 t;
	if( __builtin_expect( __builtin_add_overflow( word, (s32)( (u32)v << 16 ), &t ), 0 ) ) t = v < 0 ? (s32)0x80000000 : 0x7fffffff;
	const u32 h = (u32)t >> 16;
	return ( (u32)t & 0xffff0000u ) | h;
}
static inline __attribute__((always_inline)) s32 HalfMul( s32 word, s32 v ) { return (s32)( ( (s64)word * v ) >> 32 ); }
#endif
