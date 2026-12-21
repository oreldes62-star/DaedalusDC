
#ifdef LIBPNG_SUPPORT

#pragma warning(disable : 4096)			// '__cdecl' must be used with '...' in zlib.h

#include <png.h>

BOOL PngSaveImage (LPCTSTR pstrFileName, png_byte *pDiData,
                   int iWidth, int iHeight);

void PngSaveSurface(LPCTSTR szFileName, LPDIRECT3DSURFACE8 pSurf);

#endif //LIBPNG_SUPPORT
