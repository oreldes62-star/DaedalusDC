#include "vector3.h"

#include <kos.h>
#include <math.h>

static tVector3 sm __attribute__((aligned(32)));
/*
 * Initialisierungskonstruktor
 * x: X-Komponente des Vektors
 * y: Y-Komponente des Vektors
 * z: Z-Komponente des Vektors
 */
tVector3::tVector3( float x, float y, float z )
{
	this->x = x;
	this->y = y;
	this->z = z;
}

/*
 * Destruktor
 */
tVector3::~tVector3()
{
}

/*
 * Überladener Vergleichsoperator, welcher zwei Vektoren auf Gleichheit überprüft
 * other: Vektor, mit dem der linksseitige Operant verglichen wird
 * returns: true, bei Gleichheit der Objekte, ansonsten false
 */
bool tVector3::operator == ( tVector3 other )
{
	if( other.x == x && other.y == y && other.z == z )
		return true;
	else
		return false;
}

/*
 * Überladener + Operator, welcher zwei Vektoren addiert
 * other: Vektor, der zum linksseitigen Vektor addirt wird
 * returns: Addierter Vektor
 */
tVector3 tVector3::operator + ( const tVector3 &rhs ) const
{
	// Ergebnisvektor zurückgeben
	return tVector3( x + rhs.x, y + rhs.y, z + rhs.z );
}

/*
 * Überladener + Operator, welcher zwei Vektoren addiert
 * other: Vektor, der zum linksseitigen Vektor addiert wird
 */
void tVector3::operator += ( tVector3 other )
{
	// Berechnung durchführen
	x += other.x;
	y += other.y;
	z += other.z;
}

/*
 * Überladener - Operator, welcher den Vektor invertiert
 * returns: Invertierter Vektor
 */
tVector3 tVector3::operator - () const
{
	return tVector3( -x, -y, -z );
}

/*
 * Überladener - Operator, welcher zwei Vektoren subtrahiert
 * other: Vektor, der vom linksseitigen Vektor abgezogen wird
 * returns: Subrahierten Vektor
 */
tVector3 tVector3::operator - ( const tVector3 &rhs ) const
{
	// Ergebnisvektor zurückgeben
	return tVector3( x - rhs.x, y - rhs.y, z - rhs.z );
}

/*
 * Überladener * Operator, welcher einen Vektor mit einem Faktor multipliziert
 * other: Faktor, mit welchen der linkseitige Vektor multipliziert wird
 * returns: Multiplizierter Vektor
 */
tVector3 tVector3::operator * ( const float rhs ) const
{
	// Ergebnisvektor zurückgeben
	return tVector3( x * rhs, y * rhs, z * rhs );
}

/*
 * Überladener / Operator, welcher einen Vektor durch einen Faktor dividiert
 * other: Faktor, durch welchen der linkseitige Vektor dividiert wird
 * returns: Dividierter Vektor
 */
tVector3 tVector3::operator / ( float f )
{
	// Ergebnisvektor zurückgeben
	return (*this) * ( 1.0f / f );
}

/*
 * Überladener [] Operator für den Zugriff auf die einzelnen Komponenten des Vektors
 * iIndex: Index des Elements
 * returns: Wert des Elements mit dem angegebenen Index
 */
float& tVector3::operator [] ( int iIndex )
{
	return ((float *)this)[iIndex];
}
/*
 * Berechnet das Produkt zweier Vektoren
 * other: Zweiter Vektor
 * returns: Produkt zweier Vektoren
 */
float tVector3::dot( tVector3 *other )
{

  	return x * other->x + y * other->y + z * other->z;
  	/*float erg = other.z;
  	vector_dot(x, y, z, other.x, other.y, erg );
  	return erg;*/
  	//return vec_dot( (float *)&other, (float *)this );
  /*	register float __x1 __asm__("fr0") = (x);
  	register float __y1 __asm__("fr1") = (y);
  	register float __z1 __asm__("fr2") = (z);
  	register float __w1 __asm__("fr3") = (0);
  	
  	register float __x2 __asm__("fr4") = (other.x);
  	register float __y2 __asm__("fr5") = (other.y);
  	register float __z2 __asm__("fr6") = (other.z);
  	register float __w2 __asm__("fr7") = (0);
  	
  	__asm__ __volatile__( "
	   fldi0	fr3

	   fipr		fv0, fv4"
	);
	
    float x0 = __w2;
    __y1 = __z1 = __x2 = __y2 = __z2 = __x1 = __x1 = __w1;
    return x0;*/
}

/*
 * Berechnet das Kreuz-Produkt zweier Vektoren
 * other: Zweiter Vektor
 * returns: Kreuz-Produkt zweier Vektoren
 */
tVector3 tVector3::cross( tVector3 *other )
{
	// Speichert den Ergebnisvektor
	tVector3 erg;
	
	// Berechnung durchführen
	erg.x = y * other->z - z * other->y;
	erg.y = z * other->x - x * other->z;
	erg.z = x * other->y - y * other->x;
		
	// Ergebnisvektor zurückgeben
	return erg;
}

/*
 * Gibt die Länge des Vektors zurück
 * returns: Länge des Vektors
 */
float tVector3::length()
{
	return fsqrt( x * x + y * y + z * z );
/*	float erg = 0;
	vector_length( x, y, z, erg );
	return erg;*/
	/*memcpy( &sm, &x, sizeof(tVector3) );
	vec_length( (float *)&sm );
	return sm.z;*/
}

/*
 * Gibt die quadrierte Länge des Vektors zurück
 * returns: Quadrierte Länge des Vektors
 * remarks: Schneller als die length-Methode
 */
float tVector3::lengthSQRT()
{
	return x * x + y * y + z * z;
/*	float erg = 0;
	vector_length_sqrt( x, y, z, erg );
	return erg;*/
   // return vec_length_sqrt( &x );
}

/*
 * Normalisiert den Vektor
 * returns: Normalisierter Vektor
 */
tVector3 tVector3::normalize()
{
	// Länge des Vektors ermitteln
/*	float len = this->lengthSQRT();

	// Sollte die Länge 0 sein, oder der Vektor ist bereits normalisiert, dann abbrechen
	if( len == 0.0f || len == 1.0f )
		return (*this);
		
	return (*this) * frsqrt( len );*/
	
	// L'ancien asm n'annoncait pas les registres fr4-fr7 au compilateur : reecrit en C.
	float len = x * x + y * y + z * z;
	if( len <= 0.0f )
		return (*this);
	float inv = frsqrt( len );
	tVector3 erg( x * inv, y * inv, z * inv );
    return erg;
}

/*
 * Berechnet den Punkt auf der Linie, welcher dem vom Vektor repräsentierten Punkt am nähsten liegt
 * a: Vektor, welcher den Startpunkt der Linie darstellt
 * b: Vektor, welcher den Endpunkt der Linie darstellt
 * returns: Punkt auf der Linie, welcher dem vom Vektor repräsentierten Punkt am nähsten liegt
 */
tVector3 tVector3::closestPointOnLine( tVector3 *a, tVector3 *b )
{
	// t berechnen
	tVector3 c = (*this) - (*a);
	tVector3 ba = (*b) - (*a);
	float d = ba.length();
	tVector3 V = ba * ( 1.0f / d );
	float t = V.dot( &c );
	
	// Überprüfen, ob t auf der Linie von a nach b liegt
	if( t < 0.0f ) 
		return (*a);
	if( t > d ) 
		return (*b);
 
   // Wenn ja, dann den berechneten Punkt zwischen a und b zurückgeben
   return (*a) + V * t;
}

/*
 * Berechnet den Punkt auf der Linie, welcher dem vom Vektor repräsentierten Punkt am nähsten liegt
 * a: Vektor, welcher den Startpunkt der Linie darstellt
 * b: Vektor, welcher den Endpunkt der Linie darstellt
 * d: Länge der Linie
 * returns: Punkt auf der Linie, welcher dem vom Vektor repräsentierten Punkt am nähsten liegt
 * remarks: Schneller als ohne die d-Komponente, da die Länge oft vorberechnete gespeichert werden kann
 */
tVector3 tVector3::closestPointOnLine( tVector3 *a, tVector3 *b, float d )
{
	// t berechnen
	tVector3 c = (*this) - (*a);
	tVector3 V = ((*b) - (*a)) / d;
	float t = V.dot( &c );

	// Überprüfen, ob t auf der Linie von a nach b liegt
	if( t < 0.0f )
		return (*a);
	if( t > d )
		return (*b);

   // Wenn ja, dann den berechneten Punkt zwischen a und b zurückgeben
   return (*a) + V * t;
}

/*
 * Verschiebt den Vektor um die angegebene Matrix
 * m: Matrix, durch welche der Vektor verschoben wird
 * returns: Verschobener Vektor
 */
tVector3 tVector3::translateCoord( tMatrix m )
{
	// Vektor verschieben und zurückgeben	
	return tVector3( x + m.m[3][0], y + m.m[3][1], z + m.m[3][2] );
}

/*
 * Verschiebt den invertierten Vektor um die angegebene Matrix
 * m: Matrix, durch welche der invertierte Vektor verschoben wird
 * returns: Verschobener Vektor
 */
tVector3 tVector3::inverseTranslateCoord( tMatrix m )
{
	// Vektor verschieben und zurückgeben	
	return tVector3( x - m.m[3][0], y - m.m[3][1], z - m.m[3][2] );
}

/*
 * Rotiert den Vektor um die angegebene Matrix
 * m: Matrix, durch welche der Vektor rotiert wird
 * returns: Rotierter Vektor
 */
tVector3 tVector3::rotateCoord( tMatrix m )
{
	// Speichert den Ergebnisvektor
	tVector3 erg;
	
	erg.x = m.m[0][0] * x + m.m[1][0] * y + m.m[2][0] * z;
	erg.y = m.m[0][1] * x + m.m[1][1] * y + m.m[2][1] * z;
	erg.z = m.m[0][2] * x + m.m[1][2] * y + m.m[2][2] * z;
	
	// Ergebnisvektor zurückgeben
	return erg;
}

/*
 * Rotiert den invertierten Vektor um die angegebene Matrix
 * m: Matrix, durch welche der invertierte Vektor rotiert wird
 * returns: Rotierter Vektor
 */
tVector3 tVector3::inverseRotateCoord( tMatrix m )
{
	// Speichert den Ergebnisvektor
	tVector3 erg;
	
	erg.x = m.m[0][0] * x + m.m[0][1] * y + m.m[0][2] * z;
	erg.y = m.m[1][0] * x + m.m[1][1] * y + m.m[1][2] * z;
	erg.z = m.m[2][0] * x + m.m[2][1] * y + m.m[2][2] * z;
	
	// Ergebnisvektor zurückgeben
	return erg;
}

/*
 * Transformiert den Vektor durch die angegebene Matrix
 * m: Matrix, durch welche der Vektor transformiert wird
 * returns: Transformierter Vektor
 */
tVector3 tVector3::transformCoord( tMatrix m )
{
	// Vektor verschieben
	tVector3 erg = rotateCoord( m );
	
	// Vektor rotieren
	erg = erg.translateCoord( m );	
   
	// Ergebnis zurückgeben
	return erg;
}

/*
 * Transformiert die Normale durch die angegebene Matrix
 * m: Matrix, durch welche die Normale transformiert wird
 * returns: Transformierte Normale
 */
tVector3 tVector3::transformNormal( tMatrix m )
{
	// Vektor verschieben
	tVector3 erg = rotateCoord( m );

	// Ergebnis zurückgeben
	return erg;
}

/*
 * Transformiert den invertierten Vektor durch die angegebene Matrix
 * m: Matrix, durch welche der invertierte Vektor transformiert wird
 * returns: Transformierter Vektor
 */
tVector3 tVector3::inverseTransformCoord( tMatrix m )
{
	// Vektor verschieben
	tVector3 erg = inverseTranslateCoord( m );
		
	// Vektor rotieren
	erg = erg.inverseRotateCoord( m );	
			
	// Ergebnis zurückgeben
	return erg;
}
