#ifndef VECTOR2_H__
#define VECTOR2_H__

class v2
{
public:
	v2() {}
	v2( float _x, float _y ) : x( _x ), y( _y ) {}

	v2 operator+( const v2 & v ) const
	{
		return v2( x + v.x, y + v.y );
	}

	v2 operator-( const v2 & v ) const
	{
		return v2( x - v.x, y - v.y );
	}

	v2 operator+() const
	{
		return *this;
	}

	v2 operator-() const
	{
		return v2( -x, -y );
	}

	v2 operator*( float s ) const
	{
		return v2( x * s, y * s );
	}

	inline friend v2 operator*( float s, const v2 & v )
	{
		return v2( v.x * s, v.y * s );
	}

	v2 operator/( float s ) const
	{
		float r( 1.0f / s );
		return v2( x * r, y * r );
	}

	const v2 & operator+=( const v2 & rhs )
	{
		x += rhs.x;
		y += rhs.y;
		return *this;
	}

	float x, y;
};

#endif // VECTOR2_H__
