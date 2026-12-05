/*
** c_console.h
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 1998-2016 Marisa Heit
** Copyright 2002-2016 Christoph Oelckers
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

#pragma once

#include <cstdarg>
#include <string_view>

#include "basics.h"
#include "c_tabcomplete.h"
#include "printf.h"
#include "textureid.h"

struct event_t;

enum cstate_t : uint8_t
{
	c_up=0, c_down=1, c_falling=2, c_rising=3
};

enum
{
	PRINTLEVELS = 5
};
extern int PrintColors[PRINTLEVELS + 2];

extern uint8_t ConsoleState;

// Initialize the console
void C_InitConsole (int width, int height, bool ingame);
void C_DeinitConsole ();
void C_InitConback(FTextureID fallback, bool tile, double lightlevel = 1.);

// Adjust the console for a new screen mode
void C_NewModeAdjust (void);

void C_Ticker (void);

void AddToConsole (int printlevel, const char *string);
int PrintString (int printlevel, const char *string);
int PrintStringHigh (const char *string);
int VPrintf (int printlevel, const char *format, va_list parms) PRINTFISH(2, 0);

void C_DrawConsole ();
void C_ToggleConsole (void);
void C_FullConsole (void);
void C_HideConsole (void);
void C_AdjustBottom (void);
void C_FlushDisplay (void);
class FNotifyBufferBase;
void C_SetNotifyBuffer(FNotifyBufferBase *nbb);

bool C_Responder (event_t *ev);

extern double NotifyFontScale;
void C_SetNotifyFontScale(double scale);

extern const char *console_bar;
extern int chatmodeon;

namespace detail
{
// Don't call me directly
void DebugLog(std::string_view, size_t, const char *, ...) PRINTFISH(3, 4);
}

// Heavy print statement that knows where it was called from
#define DEBUG_LOG(format, ...) ::detail::DebugLog(__FILE__, __LINE__, format, __VA_ARGS__);
