/*
Copyright (C) 2006 StrmnNrmn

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


#ifndef UICONTEXT_H_
#define UICONTEXT_H_

class CUIScreen;

class CUIContext
{
	public:
		virtual ~CUIContext();

		static CUIContext *		Create();

		virtual void				Run( CUIScreen * p_screen ) = 0;
		virtual void				SetBackgroundTexture( const char * p_filename ) = 0;
};

#endif	// UICONTEXT_H_
