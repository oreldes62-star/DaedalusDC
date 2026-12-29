// Version de diagnostic (DC_DIAG) : ou passe le temps sur une vraie console.
// Une seule categorie active a la fois (fil principal), temps exclusif.
#ifndef DIAGDC_H
#define DIAGDC_H
enum { DG_CPU, DG_JIT, DG_GFX, DG_TEX, DG_PVR, DG_SND, DG_ROM, DG_IDLE, DG_N };
#ifdef DC_DIAG
int  Diag_Switch( int cat );		// rend la categorie precedente
struct SDiag { int p; SDiag( int c ) : p( Diag_Switch( c ) ) {} ~SDiag() { Diag_Switch( p ); } };
#define DIAG( c ) SDiag diag_( c )
#else
#define DIAG( c )
#endif
#endif
