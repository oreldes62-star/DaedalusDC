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

#include "stdafx.h"

#include "Texture.h"
#include "NativeTexture.h"
#include "DaedMathUtil.h"

#include "Debug/DBGConsole.h"

//*****************************************************************************
//
//*****************************************************************************
class ITexture : public CTexture
{
	public:
		ITexture();
		virtual ~ITexture();

		bool					Initialise(u32 width, u32 height);
		CNativeTexture *		GetTexture()					{ return mpTexture; }
		CNativeTexture *		GetRecolouredTexture( u32 mask, u32 colour );

#ifdef LIBPNG_SUPPORT
		bool					DumpImageAsPNG(const char * filename, u32 width, u32 height);
#endif
		virtual	void *			GetTexels()						{ return mpTexels; }
		virtual	u32				GetWidth() const				{ return mCorrectedWidth; }
		virtual	u32				GetHeight() const				{ return mCorrectedHeight; }
		
		virtual	u32				GetRealWidth() const			{ return mWidth; }
		virtual	u32				GetRealHeight() const			{ return mHeight; }

		// Provides access to "surface"
		bool					StartUpdate(DrawInfo *di);
		void					EndUpdate(DrawInfo *di);

	protected:

		u8 *					mpTexels;
		CNativeTexture *		mpTexture;
		CNativeTexture *		mpRecolouredTexture;
		
		u32						mWidth;			// The requested Texture w/h
		u32						mHeight;

		u32						mCorrectedWidth;	// What was actually created
		u32						mCorrectedHeight;
};



//*****************************************************************************
//
//*****************************************************************************
CTexture * CTexture::Create( u32 width, u32 height )
{
	ITexture * pTexture = new ITexture();

	if (!pTexture->Initialise(width, height))
	{
		delete pTexture;
		return NULL;
	}

	return pTexture;
}

//*****************************************************************************
//
//*****************************************************************************
ITexture::ITexture() :
	mpTexels(NULL),
	mpTexture(NULL),
	mpRecolouredTexture(NULL),
	mWidth(0),
	mHeight(0),
	mCorrectedWidth(0),
	mCorrectedHeight(0)
{
}

//*****************************************************************************
//
//*****************************************************************************
ITexture::~ITexture(void)
{
	delete [] mpTexels;

	if (mpTexture)
	{
		mpTexture->Release();
	}
	if(mpRecolouredTexture)
	{
		mpRecolouredTexture->Release();
	}
}

//*****************************************************************************
//
//*****************************************************************************
bool ITexture::Initialise(u32 width, u32 height)
{
	DAEDALUS_ASSERT_Q(mpTexture == NULL);

	CNativeTexture::CorrectDimensions( width, height, mCorrectedWidth, mCorrectedHeight );

	mpTexture = new CNativeTexture( mCorrectedWidth, mCorrectedHeight );

	if(mpTexture != NULL)
	{
		mpTexels = new u8[width * height * sizeof(u16)];

		mWidth = width;
		mHeight = height;
		return true;
	}

	return false;
}

//*****************************************************************************
//
//*****************************************************************************
CNativeTexture *	ITexture::GetRecolouredTexture( u32 mask, u32 colour )
{
	if(mpRecolouredTexture == NULL)
	{
		mpRecolouredTexture = new CNativeTexture( mCorrectedWidth, mCorrectedHeight );

		if(mpRecolouredTexture != NULL)
		{
			mpRecolouredTexture->SetDataForceColour( mpTexels, mCorrectedWidth, mCorrectedHeight, mask, colour );
		}
	}

	return mpRecolouredTexture;
}

//*****************************************************************************
// Lock the texture so we can start updating it
//*****************************************************************************
bool ITexture::StartUpdate(DrawInfo *di)
{
	if (mpTexture != NULL)
	{
		if(mpTexels != NULL)
		{
			// Return a temporary buffer to use
			di->pSurface = mpTexels;
			di->Width = mWidth;
			di->Height = mHeight;
			di->Pitch = mWidth * sizeof(u16);

			return true;
		}
	}

	return false;
}
/* Linear/iterative twiddling algorithm from Marcus' tatest */
#define TWIDTAB(x) ( (x&1)|((x&2)<<1)|((x&4)<<2)|((x&8)<<3)|((x&16)<<4)| \
	((x&32)<<5)|((x&64)<<6)|((x&128)<<7)|((x&256)<<8)|((x&512)<<9) )
#define TWIDOUT(x, y) ( TWIDTAB((y)) | (TWIDTAB((x)) << 1) )

#define MIN(a, b) ( (a)<(b)? (a):(b) )
//*****************************************************************************
// Finish updating the texture and copy the memory to the native surface
//*****************************************************************************
// Repetition / miroir N64 selon le masque de la tuile (fixe avant la conversion)
u8 gTexWrap[4];

static void ApplyTexWrap( u16 * px, u32 w, u32 h )
{
	u32 ms = gTexWrap[0], mt = gTexWrap[1];
	if( ms && ms < 11 && ( 1u << ms ) < w )
	{
		u32 m = 1u << ms;
		for( u32 y = 0; y < h; y++ )
		{
			u16 * row = px + y * w;
			for( u32 x = m; x < w; x++ )
			{
				u32 xx = x & ( m - 1 );
				if( gTexWrap[2] && ( ( x >> ms ) & 1 ) ) xx = m - 1 - xx;
				row[x] = row[xx];
			}
		}
	}
	if( mt && mt < 11 && ( 1u << mt ) < h )
	{
		u32 m = 1u << mt;
		for( u32 y = m; y < h; y++ )
		{
			u32 yy = y & ( m - 1 );
			if( gTexWrap[3] && ( ( y >> mt ) & 1 ) ) yy = m - 1 - yy;
			memcpy( px + y * w, px + yy * w, w * 2 );
		}
	}
	gTexWrap[0] = gTexWrap[1] = 0;
}

void ITexture::EndUpdate(DrawInfo *di)
{
	if (mpTexels != NULL)
		ApplyTexWrap( (u16 *)mpTexels, mWidth, mHeight );
	if (mpTexture != NULL)
	{
        if(mWidth != mCorrectedWidth || mHeight != mCorrectedHeight)
        {
            if( !mpTexture->GetData() ) return;
            int size = mWidth * mHeight;
	        int min = MIN(mCorrectedWidth, mCorrectedHeight);
	        int mask = min - 1;
    		uint16_t* pixels = (uint16_t *)mpTexels;
    		uint16_t* vtex = (uint16_t*)mpTexture->GetData();
    		// Le remplissage jusqu'a la puissance de 2 repete le dernier texel : le
    		// filtrage bilineaire ne va plus chercher du vide au bord (lignes entre les bandes)
    		static u32 sTw[1024]; static bool sTwInit;
    		if( !sTwInit ) { for( int i = 0; i < 1024; i++ ) sTw[i] = TWIDTAB(i); sTwInit = true; }
    		int lmin = 0; while( ( 1 << lmin ) < min ) lmin++;
    		for(int y=0; y<(int)mCorrectedHeight; y++)
    		{
    			const uint16_t * src = pixels + (y<(int)mHeight?y:(int)mHeight-1)*mWidth;
    			const u32 ty = sTw[y&mask] + ( (u32)( y >> lmin ) << ( 2*lmin ) );
    			const int wl = (int)mWidth - 1;
    			for(int x=0; x<(int)mCorrectedWidth; x++)
    				vtex[ ty + ( sTw[x&mask] << 1 ) + ( (u32)( x >> lmin ) << ( 2*lmin ) ) ] = src[ x < wl ? x : wl ];
    		}
        }
        else
        {
            mpTexture->SetData( mpTexels, mWidth, mHeight );
        }
	}
}
