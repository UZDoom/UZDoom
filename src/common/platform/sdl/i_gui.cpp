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

	if (cursorpic != NULL && cursorpic->isValid())
	{
		auto src = cursorpic->GetTexture()->GetBgraBitmap(nullptr);
		// Must be no larger than 32x32.
		if (src.GetWidth() > 32 || src.GetHeight() > 32)
		{
			return false;
		}

		SDL_Surface *cursorSurface = SDL_CreateSurface(32, 32, SDL_PIXELFORMAT_ARGB8888);
		if (cursorSurface == nullptr)
		{
			return false;
		}

		int xhot = vid_cursor_invert ? src.GetWidth() - 1 : 0;
		int yhot = 0;

		SDL_LockSurface(cursorSurface);
		uint8_t buffer[32 * 32 * 4];
		memset(buffer, 0, sizeof(buffer));
		FBitmap bmp(buffer, 32 * 4, 32, 32);
		bmp.Blit(0, 0, src, src.GetWidth(), src.GetHeight(), vid_cursor_invert ? FBitmap::Transform::MIRROR : FBitmap::Transform::NONE);
		memcpy(cursorSurface->pixels, bmp.GetPixels(), sizeof(buffer));
		SDL_UnlockSurface(cursorSurface);

		for (int scale : { 2, 3, 4 })
		{
			if (SDL_Surface *scaled = SDL_ScaleSurface(cursorSurface, 32 * scale, 32 * scale, SDL_SCALEMODE_NEAREST))
			{
				SDL_AddSurfaceAlternateImage(cursorSurface, scaled);
				SDL_DestroySurface(scaled);
			}
		}

		const bool wasVisible = SDL_CursorVisible();
		if (wasVisible)
			SDL_HideCursor();
		if (cursor)
			SDL_DestroyCursor(cursor);
		cursor = SDL_CreateColorCursor(cursorSurface, xhot, yhot);
		SDL_DestroySurface(cursorSurface);
		SDL_SetCursor(cursor);
		if (wasVisible)
			SDL_ShowCursor();
	}
	else if (cursor)
	{
		SDL_SetCursor(SDL_GetDefaultCursor());
		SDL_DestroyCursor(cursor);
		cursor = NULL;
	}
	return true;
}
