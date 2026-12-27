// Routines de jeux refaites pour le SH4 (NativeFuncs.cpp)
#ifndef NATIVEFUNCS_H_
#define NATIVEFUNCS_H_
typedef u32 (*NativeFn)();
NativeFn Native_Find( const u32 * ip, u32 & len );	// 0 : fonction inconnue
#endif
