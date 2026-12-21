/*
** i_gui.cpp
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2008-2016 Marisa Heit
** Copyright 2017-2025 GZDoom Maintainers and Contributors
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
** Code written prior to 2026 is also licensed under:
**
** SPDX-License-Identifier: BSD-3-Clause
**
**---------------------------------------------------------------------------
**
*/

#include <cstring>

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_mouse.h>
#include <SDL3/SDL_surface.h>

#include "basics.h"
#include "bitmap.h"
#include "c_cvars.h"
#include "gametexture.h"
#include "palentry.h"
#include "textures.h"

EXTERN_CVAR(Bool, vid_cursor_invert);

bool I_SetCursor(FGameTexture *cursorpic)
{
	static SDL_Cursor *cursor;
	static SDL_Surface *cursorSurface;

	if (cursorpic != NULL && cursorpic->isValid())
	{
		auto src = cursorpic->GetTexture()->GetBgraBitmap(nullptr);
		// Must be no larger than 32x32.
		if (src.GetWidth() > 32 || src.GetHeight() > 32)
		{
			return false;
		}

		SDL_ShowCursor(SDL_DISABLE);
		if (cursorSurface == NULL)
			cursorSurface = SDL_CreateRGBSurface (0, 32, 32, 32, MAKEARGB(0,255,0,0), MAKEARGB(0,0,255,0), MAKEARGB(0,0,0,255), MAKEARGB(255,0,0,0));

		int xhot = vid_cursor_invert? src.GetWidth()-1: 0;
		int yhot = 0;

		SDL_LockSurface(cursorSurface);
		uint8_t buffer[32*32*4];
		memset(buffer, 0, 32*32*4);
		FBitmap bmp(buffer, 32*4, 32, 32);
		bmp.Blit(0, 0, src, src.GetWidth(), src.GetHeight(), vid_cursor_invert? FBitmap::Transform::MIRROR: FBitmap::Transform::NONE); // expand to 32*32
		memcpy(cursorSurface->pixels, bmp.GetPixels(), 32*32*4);
		SDL_UnlockSurface(cursorSurface);

		if (cursor)
			SDL_DestroyCursor (cursor);
		cursor = SDL_CreateColorCursor (cursorSurface, xhot, yhot);
		SDL_SetCursor (cursor);
		SDL_ShowCursor(SDL_ENABLE);
	}
	else
	{
		if (cursor)
		{
			SDL_SetCursor (NULL);
			SDL_DestroyCursor (cursor);
			cursor = NULL;
		}
		if (cursorSurface != NULL)
		{
			SDL_DestroySurface(cursorSurface);
			cursorSurface = NULL;
		}
	}
	return true;
}
