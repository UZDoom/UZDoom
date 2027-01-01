/*
** i_input.cpp
**
** Handles input from keyboard, mouse, and joystick
**
**---------------------------------------------------------------------------
**
** Copyright 2005-2016 Marisa Heit
** Copyright 2010-2016 Christoph Oelckers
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

#include <SDL3/SDL.h>
#include <assert.h>
#include <ctype.h>
#include <stdio.h>

#include "basics.h"
#include "c_buttons.h"
#include "c_cvars.h"
#include "d_eventbase.h"
#include "d_gui.h"
#include "dikeys.h"
#include "engineerrors.h"
#include "i_input.h"
#include "i_interface.h"
#include "keydef.h"
#include "m_haptics.h"
#include "m_joy.h"
#include "tarray.h"
#include "utf8.h"
#include "v_video.h"
#include "version.h"

bool GUICapture;
static bool NativeMouse = true;

CVAR (Bool, use_mouse, true, CVAR_ARCHIVE|CVAR_GLOBALCONFIG)
CVAR (Bool, m_swapbuttons, false, CVAR_ARCHIVE|CVAR_GLOBALCONFIG)
CVAR (Bool, k_allowfullscreentoggle, true, CVAR_ARCHIVE|CVAR_GLOBALCONFIG)
CVAR (Bool, k_mergekeys, true, CVAR_ARCHIVE|CVAR_GLOBALCONFIG)
CUSTOM_CVARD (Int, joykey_stop_conflict, -1, CVAR_ARCHIVE|CVAR_GLOBALCONFIG,
	"Detect joypad/keyboard conflicts, dropping events as needed. "
	"Useful for handheld PCs such as the SteamDeck. "
	"-1: auto-detect, 0: disabled, 1: detected, 2: forced"
)
{
	if (self < -1) self = -1;
	else if (self > 2) self = 2;
}

extern int WaitingForKey;
extern bool ToggleFullscreen;

static const SDL_Keycode DIKToKeySym[256] =
{
	SDLK_UNKNOWN,  SDLK_ESCAPE,       SDLK_1,            SDLK_2,
	SDLK_3,        SDLK_4,            SDLK_5,            SDLK_6,
	SDLK_7,        SDLK_8,            SDLK_9,            SDLK_0,
	SDLK_MINUS,    SDLK_EQUALS,       SDLK_BACKSPACE,    SDLK_TAB,
	SDLK_Q,        SDLK_W,            SDLK_E,            SDLK_R,
	SDLK_T,        SDLK_Y,            SDLK_U,            SDLK_I,
	SDLK_O,        SDLK_P,            SDLK_LEFTBRACKET,  SDLK_RIGHTBRACKET,
	SDLK_RETURN,   SDLK_LCTRL,        SDLK_A,            SDLK_S,
	SDLK_D,        SDLK_F,            SDLK_G,            SDLK_H,
	SDLK_J,        SDLK_K,            SDLK_L,            SDLK_SEMICOLON,
	SDLK_APOSTROPHE,    SDLK_GRAVE,    SDLK_LSHIFT,       SDLK_BACKSLASH,
	SDLK_Z,        SDLK_X,            SDLK_C,            SDLK_V,
	SDLK_B,        SDLK_N,            SDLK_M,            SDLK_COMMA,
	SDLK_PERIOD,   SDLK_SLASH,        SDLK_RSHIFT,       SDLK_KP_MULTIPLY,
	SDLK_LALT,     SDLK_SPACE,        SDLK_CAPSLOCK,     SDLK_F1,
	SDLK_F2,       SDLK_F3,           SDLK_F4,           SDLK_F5,
	SDLK_F6,       SDLK_F7,           SDLK_F8,           SDLK_F9,
	SDLK_F10,      SDLK_NUMLOCKCLEAR, SDLK_SCROLLLOCK,   SDLK_KP_7,
	SDLK_KP_8,     SDLK_KP_9,         SDLK_KP_MINUS,     SDLK_KP_4,
	SDLK_KP_5,     SDLK_KP_6,         SDLK_KP_PLUS,      SDLK_KP_1,
	SDLK_KP_2,     SDLK_KP_3,         SDLK_KP_0,         SDLK_KP_PERIOD,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_F11,
	SDLK_F12,      SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_F13,      SDLK_F14,          SDLK_F15,          SDLK_F16,
	SDLK_F17,      SDLK_F18,          SDLK_F19,          SDLK_F20,
	SDLK_F21,      SDLK_F22,          SDLK_F23,          SDLK_F24,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_KP_EQUALS,    SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_AT,           SDLK_COLON,        SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_KP_ENTER, SDLK_RCTRL,        SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_KP_COMMA,
	SDLK_UNKNOWN,  SDLK_KP_DIVIDE,    SDLK_UNKNOWN,      SDLK_SYSREQ,
	SDLK_RALT,     SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_PAUSE,        SDLK_UNKNOWN,      SDLK_HOME,
	SDLK_UP,       SDLK_PAGEUP,       SDLK_UNKNOWN,      SDLK_LEFT,
	SDLK_UNKNOWN,  SDLK_RIGHT,        SDLK_UNKNOWN,      SDLK_END,
	SDLK_DOWN,     SDLK_PAGEDOWN,     SDLK_INSERT,       SDLK_DELETE,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_LGUI,
	SDLK_RGUI,     SDLK_MENU,         SDLK_POWER,        SDLK_SLEEP,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_AC_SEARCH,    SDLK_AC_BOOKMARKS, SDLK_AC_REFRESH,
	SDLK_AC_STOP,  SDLK_AC_FORWARD,   SDLK_AC_BACK,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_MEDIA_SELECT, SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN,
	SDLK_UNKNOWN,  SDLK_UNKNOWN,      SDLK_UNKNOWN,      SDLK_UNKNOWN
};

static const SDL_Scancode DIKToKeyScan[256] =
{
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_ESCAPE,       SDL_SCANCODE_1,            SDL_SCANCODE_2,
	SDL_SCANCODE_3,          SDL_SCANCODE_4,            SDL_SCANCODE_5,            SDL_SCANCODE_6,
	SDL_SCANCODE_7,          SDL_SCANCODE_8,            SDL_SCANCODE_9,            SDL_SCANCODE_0,
	SDL_SCANCODE_MINUS,      SDL_SCANCODE_EQUALS,       SDL_SCANCODE_BACKSPACE,    SDL_SCANCODE_TAB,
	SDL_SCANCODE_Q,          SDL_SCANCODE_W,            SDL_SCANCODE_E,            SDL_SCANCODE_R,
	SDL_SCANCODE_T,          SDL_SCANCODE_Y,            SDL_SCANCODE_U,            SDL_SCANCODE_I,
	SDL_SCANCODE_O,          SDL_SCANCODE_P,            SDL_SCANCODE_LEFTBRACKET,  SDL_SCANCODE_RIGHTBRACKET,
	SDL_SCANCODE_RETURN,     SDL_SCANCODE_LCTRL,        SDL_SCANCODE_A,            SDL_SCANCODE_S,
	SDL_SCANCODE_D,          SDL_SCANCODE_F,            SDL_SCANCODE_G,            SDL_SCANCODE_H,
	SDL_SCANCODE_J,          SDL_SCANCODE_K,            SDL_SCANCODE_L,            SDL_SCANCODE_SEMICOLON,
	SDL_SCANCODE_APOSTROPHE, SDL_SCANCODE_GRAVE,        SDL_SCANCODE_LSHIFT,       SDL_SCANCODE_BACKSLASH,
	SDL_SCANCODE_Z,          SDL_SCANCODE_X,            SDL_SCANCODE_C,            SDL_SCANCODE_V,
	SDL_SCANCODE_B,          SDL_SCANCODE_N,            SDL_SCANCODE_M,            SDL_SCANCODE_COMMA,
	SDL_SCANCODE_PERIOD,     SDL_SCANCODE_SLASH,        SDL_SCANCODE_RSHIFT,       SDL_SCANCODE_KP_MULTIPLY,
	SDL_SCANCODE_LALT,       SDL_SCANCODE_SPACE,        SDL_SCANCODE_CAPSLOCK,     SDL_SCANCODE_F1,
	SDL_SCANCODE_F2,         SDL_SCANCODE_F3,           SDL_SCANCODE_F4,           SDL_SCANCODE_F5,
	SDL_SCANCODE_F6,         SDL_SCANCODE_F7,           SDL_SCANCODE_F8,           SDL_SCANCODE_F9,
	SDL_SCANCODE_F10,        SDL_SCANCODE_NUMLOCKCLEAR, SDL_SCANCODE_SCROLLLOCK,   SDL_SCANCODE_KP_7,
	SDL_SCANCODE_KP_8,       SDL_SCANCODE_KP_9,         SDL_SCANCODE_KP_MINUS,     SDL_SCANCODE_KP_4,
	SDL_SCANCODE_KP_5,       SDL_SCANCODE_KP_6,         SDL_SCANCODE_KP_PLUS,      SDL_SCANCODE_KP_1,
	SDL_SCANCODE_KP_2,       SDL_SCANCODE_KP_3,         SDL_SCANCODE_KP_0,         SDL_SCANCODE_KP_PERIOD,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_NONUSBACKSLASH, SDL_SCANCODE_F11,
	SDL_SCANCODE_F12,        SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_F13,        SDL_SCANCODE_F14,          SDL_SCANCODE_F15,          SDL_SCANCODE_F16,
	SDL_SCANCODE_F17,        SDL_SCANCODE_F18,          SDL_SCANCODE_F19,          SDL_SCANCODE_F20,
	SDL_SCANCODE_F21,        SDL_SCANCODE_F22,          SDL_SCANCODE_F23,          SDL_SCANCODE_F24,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_KP_EQUALS,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_KP_ENTER,   SDL_SCANCODE_RCTRL,        SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_KP_COMMA,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_KP_DIVIDE,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_SYSREQ,
	SDL_SCANCODE_RALT,       SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_PAUSE,        SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_HOME,
	SDL_SCANCODE_UP,         SDL_SCANCODE_PAGEUP,       SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_LEFT,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_RIGHT,        SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_END,
	SDL_SCANCODE_DOWN,       SDL_SCANCODE_PAGEDOWN,     SDL_SCANCODE_INSERT,       SDL_SCANCODE_DELETE,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_LGUI,
	SDL_SCANCODE_RGUI,       SDL_SCANCODE_MENU,         SDL_SCANCODE_POWER,        SDL_SCANCODE_SLEEP,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_AC_SEARCH,    SDL_SCANCODE_AC_BOOKMARKS, SDL_SCANCODE_AC_REFRESH,
	SDL_SCANCODE_AC_STOP,    SDL_SCANCODE_AC_FORWARD,   SDL_SCANCODE_AC_BACK,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_MEDIA_SELECT, SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,
	SDL_SCANCODE_UNKNOWN,    SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN,      SDL_SCANCODE_UNKNOWN
};

static TMap<SDL_Keycode, uint8_t> InitKeySymMap ()
{
	TMap<SDL_Keycode, uint8_t> KeySymToDIK;

	for (int i = 0; i < 256; ++i)
	{
		KeySymToDIK[DIKToKeySym[i]] = i;
	}
	KeySymToDIK[0] = 0;
	// Depending on your Linux flavor, you may get SDLK_PRINT or SDLK_SYSREQ
	KeySymToDIK[SDLK_PRINTSCREEN] = DIK_SYSRQ;

	return KeySymToDIK;
}
static const TMap<SDL_Keycode, uint8_t> KeySymToDIK(InitKeySymMap());

static TMap<SDL_Scancode, uint8_t> InitKeyScanMap ()
{
	TMap<SDL_Scancode, uint8_t> KeyScanToDIK;

	for (int i = 0; i < 256; ++i)
	{
		KeyScanToDIK[DIKToKeyScan[i]] = i;
	}
	KeyScanToDIK[SDL_SCANCODE_UNKNOWN] = 0;
	KeyScanToDIK[SDL_SCANCODE_PRINTSCREEN] = DIK_SYSRQ;
	KeyScanToDIK[SDL_SCANCODE_NONUSHASH] = DIK_BACKSLASH;

	return KeyScanToDIK;
}
static const TMap<SDL_Scancode, uint8_t> KeyScanToDIK(InitKeyScanMap());

extern SDL_Window *I_GetSDLWindow();
extern void ProcessSDLWindowEvent(const SDL_WindowEvent &);
extern void I_UpdateWindowTheme();
#ifdef _WIN32
extern void Win32_CheckCrashAPC();
#endif

void I_PutInClipboard (const char *str)
{
	SDL_SetClipboardText(str);
}

FString I_GetFromClipboard (bool use_primary_selection)
{
#ifdef _WIN32
	if (use_primary_selection)
		return "";
#else
	(void)use_primary_selection;
#endif
	if (char *ret = SDL_GetClipboardText())
	{
		FString text(ret);
		SDL_free(ret);
#ifdef _WIN32
		text.Substitute("\r\n", "\n");
#endif
		return text;
	}
	return "";
}

static void I_CheckGUICapture ()
{
	bool wantCapt = sysCallbacks.WantGuiCapture && sysCallbacks.WantGuiCapture();

	if (wantCapt != GUICapture)
	{
		GUICapture = wantCapt;
		if (wantCapt)
		{
			buttonMap.ResetButtonStates();
		}
	}

	if (SDL_Window *win = I_GetSDLWindow())
	{
		if (GUICapture && !SDL_TextInputActive(win))
			SDL_StartTextInput(win);
		else if (!GUICapture && SDL_TextInputActive(win))
			SDL_StopTextInput(win);
	}
}

void I_SetMouseCapture()
{
	// Clear out any mouse movement.
	SDL_GetRelativeMouseState (NULL, NULL);
	SDL_CaptureMouse (true);
}

void I_ReleaseMouseCapture()
{
	SDL_CaptureMouse (false);
}

static void MouseRead ()
{
	static float accumX = 0.0f, accumY = 0.0f;
	float x, y;

	if (NativeMouse)
	{
		accumX = 0.0f;
		accumY = 0.0f;
		return;
	}

	SDL_GetRelativeMouseState (&x, &y);

	if (joykey_stop_conflict > 0) return;

	accumX += x;
	accumY += y;
	int ix = static_cast<int>(accumX);
	int iy = static_cast<int>(accumY);
	accumX -= ix;
	accumY -= iy;

	PostMouseMove (ix, iy);
}

void I_ResetNativeMouse ()
{
	if (!NativeMouse)
	{
		NativeMouse = true;
		SDL_ShowCursor();
		if (SDL_Window *win = I_GetSDLWindow())
		{
			SDL_SetWindowRelativeMouseMode(win, false);
		}
	}
}

static void I_CheckNativeMouse ()
{
	SDL_Window *win = I_GetSDLWindow();
	if (win == nullptr)
	{
		NativeMouse = true;
		return;
	}

	bool focus = SDL_GetKeyboardFocus() != NULL;

	bool captureModeInGame = sysCallbacks.CaptureModeInGame && sysCallbacks.CaptureModeInGame();
	bool wantNative = !focus || (!use_mouse || GUICapture || !captureModeInGame);

	if (!wantNative && sysCallbacks.WantNativeMouse && sysCallbacks.WantNativeMouse() && joykey_stop_conflict <= 0)
		wantNative = true;

	if (wantNative != NativeMouse)
	{
		NativeMouse = wantNative;
		if (wantNative)
		{
			SDL_ShowCursor();
			SDL_SetWindowRelativeMouseMode (win, false);
		}
		else
		{
			SDL_HideCursor();
			SDL_GetRelativeMouseState (NULL, NULL);
			SDL_SetWindowRelativeMouseMode (win, true);
		}
	}
}


void MessagePump (const SDL_Event &sev)
{
	event_t event = { 0,0,0,0,0,0,0 };

	if (joykey_stop_conflict == -1 || joykey_stop_conflict == 1)
	{
		const int threshold = 1;

		static Uint64 eventTimestamp;
		static bool seenKeyEvent, seenJoyEvent;
		static int duplicateEvents;

		if (eventTimestamp == 0)
		{
			eventTimestamp = 0;
			duplicateEvents = 0;
			seenKeyEvent = seenJoyEvent = false;

			if (joykey_stop_conflict == 1)
				joykey_stop_conflict = -1;
		}

		if (joykey_stop_conflict == -1)
		{
			Uint64 timestampMs = sev.common.timestamp / 1000000;
			if (eventTimestamp != timestampMs)
			{
				if (seenKeyEvent != seenJoyEvent)
					duplicateEvents = 0;
				eventTimestamp = timestampMs;
				seenKeyEvent = seenJoyEvent = false;
			}

			switch (sev.type)
			{
				case SDL_EVENT_KEY_DOWN:
					seenKeyEvent = true;
					break;
				case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
				case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
					seenJoyEvent = true;
					break;
			}

			if (seenJoyEvent && seenKeyEvent && ++duplicateEvents >= threshold)
			{
				joykey_stop_conflict = 1;

				// TODO: use CustomMessageBox https://github.com/ZDoom/gzdoom/pull/1821
				SDL_Window *window = I_GetSDLWindow();
				if (window) SDL_HideWindow(window);
				SDL_ShowSimpleMessageBox(
					SDL_MESSAGEBOX_INFORMATION,
					GAMENAME,
					"Simultaneous input from a gamepad and keyboard detected!\n"
					"All keyboard/mouse input has been temporarily disabled.\n"
					"\n"
					"If using a handheld PC, try switching from DESKTOP to GAMEPAD bindings.\n"
					"This can generally be done by holding down START.\n"
					"\n"
					"To disable this detection, set joykey_stop_conflict to 0.",
					window
				);
				if (window) SDL_ShowWindow(window);
			}
		}
	}

	if (sev.type >= SDL_EVENT_WINDOW_FIRST && sev.type <= SDL_EVENT_WINDOW_LAST)
	{
		ProcessSDLWindowEvent(sev.window);
		return;
	}

	switch (sev.type)
	{
	case SDL_EVENT_QUIT:
		throw CExitEvent(0);

	case SDL_EVENT_SYSTEM_THEME_CHANGED:
		I_UpdateWindowTheme();
		break;

	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP:
		if (joykey_stop_conflict > 0 && sev.type == SDL_EVENT_MOUSE_BUTTON_DOWN) break;
		if (!GUICapture)
		{
			event.type = sev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? EV_KeyDown : EV_KeyUp;

			Uint8 button = sev.button.button;
			if (m_swapbuttons)
			{
				if (button == SDL_BUTTON_LEFT) button = SDL_BUTTON_RIGHT;
				else if (button == SDL_BUTTON_RIGHT) button = SDL_BUTTON_LEFT;
			}

			switch (button)
			{
			case SDL_BUTTON_LEFT:	event.data1 = KEY_MOUSE1;		break;
			case SDL_BUTTON_MIDDLE:	event.data1 = KEY_MOUSE3;		break;
			case SDL_BUTTON_RIGHT:	event.data1 = KEY_MOUSE2;		break;
			case SDL_BUTTON_X1:		event.data1 = KEY_MOUSE4;		break;
			case SDL_BUTTON_X2:		event.data1 = KEY_MOUSE5;		break;
			case 6:		event.data1 = KEY_MOUSE6;		break;
			case 7:		event.data1 = KEY_MOUSE7;		break;
			case 8:		event.data1 = KEY_MOUSE8;		break;
			default:	printf("SDL mouse button %s %d\n",
				sev.type == SDL_EVENT_MOUSE_BUTTON_DOWN ? "down" : "up", sev.button.button);	break;
			}

			if (event.data1 != 0)
			{
				D_PostEvent(&event);
			}
		}
		else if ((sev.button.button >= SDL_BUTTON_LEFT && sev.button.button <= SDL_BUTTON_X2))
		{
			event.type = EV_GUI_Event;
			event.data1 = static_cast<int>(sev.button.x);
			event.data2 = static_cast<int>(sev.button.y);

			screen->ScaleCoordsFromWindow(event.data1, event.data2);

			if (sev.type == SDL_EVENT_MOUSE_BUTTON_DOWN)
			{
				switch(sev.button.button)
				{
				case SDL_BUTTON_LEFT:   event.subtype = EV_GUI_LButtonDown;    break;
				case SDL_BUTTON_MIDDLE: event.subtype = EV_GUI_MButtonDown;    break;
				case SDL_BUTTON_RIGHT:  event.subtype = EV_GUI_RButtonDown;    break;
				case SDL_BUTTON_X1:     event.subtype = EV_GUI_BackButtonDown; break;
				case SDL_BUTTON_X2:     event.subtype = EV_GUI_FwdButtonDown;  break;
				default: assert(false); event.subtype = EV_GUI_None;           break;
				}
			}
			else
			{
				switch(sev.button.button)
				{
				case SDL_BUTTON_LEFT:   event.subtype = EV_GUI_LButtonUp;    break;
				case SDL_BUTTON_MIDDLE: event.subtype = EV_GUI_MButtonUp;    break;
				case SDL_BUTTON_RIGHT:  event.subtype = EV_GUI_RButtonUp;    break;
				case SDL_BUTTON_X1:     event.subtype = EV_GUI_BackButtonUp; break;
				case SDL_BUTTON_X2:     event.subtype = EV_GUI_FwdButtonUp;  break;
				default: assert(false); event.subtype = EV_GUI_None;         break;
				}
			}

			SDL_Keymod kmod = SDL_GetModState();
			event.data3 = ((kmod & SDL_KMOD_SHIFT) ? GKM_SHIFT : 0) |
				((kmod & SDL_KMOD_CTRL) ? GKM_CTRL : 0) |
				((kmod & SDL_KMOD_ALT) ? GKM_ALT : 0);

			D_PostEvent(&event);
		}
		break;

	case SDL_EVENT_MOUSE_MOTION:
		if (joykey_stop_conflict > 0) break;
		if (GUICapture)
		{
			event.data1 = static_cast<int>(sev.motion.x);
			event.data2 = static_cast<int>(sev.motion.y);

			screen->ScaleCoordsFromWindow(event.data1, event.data2);

			event.type = EV_GUI_Event;
			event.subtype = EV_GUI_MouseMove;

			SDL_Keymod kmod = SDL_GetModState();
			event.data3 = ((kmod & SDL_KMOD_SHIFT) ? GKM_SHIFT : 0) |
			              ((kmod & SDL_KMOD_CTRL) ? GKM_CTRL : 0) |
			              ((kmod & SDL_KMOD_ALT) ? GKM_ALT : 0);

			D_PostEvent(&event);
		}
		break;

	case SDL_EVENT_MOUSE_WHEEL:
		if (joykey_stop_conflict > 0) break;
		if (GUICapture)
		{
			event.type = EV_GUI_Event;

			if (sev.wheel.y == 0)
				event.subtype = sev.wheel.x > 0 ? EV_GUI_WheelRight : EV_GUI_WheelLeft;
			else
				event.subtype = sev.wheel.y > 0 ? EV_GUI_WheelUp : EV_GUI_WheelDown;

			SDL_Keymod kmod = SDL_GetModState();
			event.data3 = ((kmod & SDL_KMOD_SHIFT) ? GKM_SHIFT : 0) |
				((kmod & SDL_KMOD_CTRL) ? GKM_CTRL : 0) |
				((kmod & SDL_KMOD_ALT) ? GKM_ALT : 0);

			D_PostEvent (&event);
		}
		else
		{
			event.type = EV_KeyDown;

			if (sev.wheel.y != 0)
				event.data1 = sev.wheel.y > 0 ? KEY_MWHEELUP : KEY_MWHEELDOWN;
			else
				event.data1 = sev.wheel.x > 0 ? KEY_MWHEELRIGHT : KEY_MWHEELLEFT;

			D_PostEvent (&event);
			event.type = EV_KeyUp;
			D_PostEvent (&event);
		}
		break;

	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP:
		if (joykey_stop_conflict > 0 && sev.type == SDL_EVENT_KEY_DOWN) break;
		if (k_allowfullscreentoggle && sev.type == SDL_EVENT_KEY_DOWN && !sev.key.repeat
			&& (sev.key.key == SDLK_RETURN || sev.key.key == SDLK_KP_ENTER)
			&& (SDL_GetModState() & SDL_KMOD_ALT))
		{
			ToggleFullscreen = !ToggleFullscreen;
			break;
		}
		if (!GUICapture)
		{
			if (sev.key.repeat)
			{
				break;
			}

			event.type = sev.type == SDL_EVENT_KEY_DOWN ? EV_KeyDown : EV_KeyUp;

#ifdef _WIN32
			// Windows historically bound keys by hardware DirectInput scancode, so preserve existing bindings
			if (const uint8_t *scanDik = KeyScanToDIK.CheckKey (sev.key.scancode); scanDik && *scanDik)
				event.data1 = *scanDik;
			else if (const uint8_t *dik = KeySymToDIK.CheckKey (sev.key.key); dik && *dik)
				event.data1 = *dik;
#else
			// Try to look up our key mapped key for conversion to DirectInput.
			// If that fails, then we'll do a lookup against the scan code,
			// which may not return the right key, but at least the key should
			// work in the game.
			if (const uint8_t *dik = KeySymToDIK.CheckKey (sev.key.key); dik && *dik)
				event.data1 = *dik;
			else if (const uint8_t *scanDik = KeyScanToDIK.CheckKey (sev.key.scancode); scanDik && *scanDik)
				event.data1 = *scanDik;
#endif

			if (k_mergekeys)
			{
				if (event.data1 == DIK_NUMPADENTER || event.data1 == DIK_RMENU || event.data1 == DIK_RCONTROL)
					event.data1 &= 0x7F;
				else if (event.data1 == DIK_RSHIFT)
					event.data1 = DIK_LSHIFT;
			}

			if (event.data1)
			{
				if (sev.key.key < 256u)
				{
					event.data2 = static_cast<int16_t>(sev.key.key);
				}
				SDL_Keymod kmod = SDL_GetModState();
				event.data3 = ((kmod & SDL_KMOD_SHIFT) ? GKM_SHIFT : 0) |
					((kmod & SDL_KMOD_CTRL) ? GKM_CTRL : 0) |
					((kmod & SDL_KMOD_ALT) ? GKM_ALT : 0);
				D_PostEvent (&event);
			}
		}
		else
		{
			event.type = EV_GUI_Event;
			event.subtype = sev.type == SDL_EVENT_KEY_DOWN ? EV_GUI_KeyDown : EV_GUI_KeyUp;
			SDL_Keymod kmod = SDL_GetModState();
			event.data3 = ((kmod & SDL_KMOD_SHIFT) ? GKM_SHIFT : 0) |
				((kmod & SDL_KMOD_CTRL) ? GKM_CTRL : 0) |
				((kmod & SDL_KMOD_ALT) ? GKM_ALT : 0);

			if (event.subtype == EV_GUI_KeyDown && sev.key.repeat)
			{
				event.subtype = EV_GUI_KeyRepeat;
			}

			switch (sev.key.key)
			{
			case SDLK_KP_ENTER:	event.data1 = GK_RETURN;	break;
			case SDLK_PAGEUP:	event.data1 = GK_PGUP;		break;
			case SDLK_PAGEDOWN:	event.data1 = GK_PGDN;		break;
			case SDLK_END:		event.data1 = GK_END;		break;
			case SDLK_HOME:		event.data1 = GK_HOME;		break;
			case SDLK_LEFT:		event.data1 = GK_LEFT;		break;
			case SDLK_RIGHT:	event.data1 = GK_RIGHT;		break;
			case SDLK_UP:		event.data1 = GK_UP;		break;
			case SDLK_DOWN:		event.data1 = GK_DOWN;		break;
			case SDLK_DELETE:	event.data1 = GK_DEL;		break;
			case SDLK_ESCAPE:	event.data1 = GK_ESCAPE;	break;
			case SDLK_F1:		event.data1 = GK_F1;		break;
			case SDLK_F2:		event.data1 = GK_F2;		break;
			case SDLK_F3:		event.data1 = GK_F3;		break;
			case SDLK_F4:		event.data1 = GK_F4;		break;
			case SDLK_F5:		event.data1 = GK_F5;		break;
			case SDLK_F6:		event.data1 = GK_F6;		break;
			case SDLK_F7:		event.data1 = GK_F7;		break;
			case SDLK_F8:		event.data1 = GK_F8;		break;
			case SDLK_F9:		event.data1 = GK_F9;		break;
			case SDLK_F10:		event.data1 = GK_F10;		break;
			case SDLK_F11:		event.data1 = GK_F11;		break;
			case SDLK_F12:		event.data1 = GK_F12;		break;
			case SDLK_KP_9:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_PGUP;	break;
			case SDLK_KP_3:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_PGDN;	break;
			case SDLK_KP_1:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_END;	break;
			case SDLK_KP_7:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_HOME;	break;
			case SDLK_KP_4:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_LEFT;	break;
			case SDLK_KP_6:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_RIGHT;	break;
			case SDLK_KP_8:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_UP;	break;
			case SDLK_KP_2:		if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_DOWN;	break;
			case SDLK_KP_PERIOD:	if (!(kmod & SDL_KMOD_NUM)) event.data1 = GK_DEL;	break;
			default:
				if (sev.key.key < 256u)
				{
					event.data1 = static_cast<int16_t>(sev.key.key);
				}
				break;
			}
			if (event.data1 > 0 && event.data1 < 128)
			{
				event.data1 = toupper(event.data1);
				D_PostEvent (&event);
			}
		}
		break;

	case SDL_EVENT_TEXT_INPUT:
		if (joykey_stop_conflict > 0 && sev.type == SDL_EVENT_TEXT_INPUT) break;
		if (GUICapture && sev.text.text)
		{
			const uint8_t *p = reinterpret_cast<const uint8_t*>(sev.text.text);
			const int16_t altDown = !!(SDL_GetModState() & SDL_KMOD_ALT);
			while (*p != '\0')
			{
				int size = 0;
				int unichar = utf8_decode(p, &size);
				if (size <= 0) break;
				p += size;
				if (unichar >= 0 && size != 4)
				{
					event.type = EV_GUI_Event;
					event.subtype = EV_GUI_Char;
					event.data1 = static_cast<int16_t>(unichar);
					event.data2 = altDown;
					D_PostEvent (&event);
				}
			}
		}
		break;

	case SDL_EVENT_JOYSTICK_BUTTON_DOWN:
	case SDL_EVENT_JOYSTICK_BUTTON_UP:
		if (SDL_GetGamepadFromID(sev.jbutton.which))
			break; // let SDL_EVENT_GAMEPAD_BUTTON_* handle this
		event.type = sev.type == SDL_EVENT_JOYSTICK_BUTTON_DOWN ? EV_KeyDown : EV_KeyUp;
		event.data1 = KEY_FIRSTJOYBUTTON + sev.jbutton.button;
		if(event.data1 != 0)
			I_JoyConsumeEvent(sev.jbutton.which, &event);
		break;

	case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
	case SDL_EVENT_GAMEPAD_BUTTON_UP:
		event.type = sev.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ? EV_KeyDown : EV_KeyUp;
		switch (sev.gbutton.button)
		{
			case SDL_GAMEPAD_BUTTON_SOUTH:             event.data1 = KEY_PAD_A;          break;
			case SDL_GAMEPAD_BUTTON_EAST:             event.data1 = KEY_PAD_B;          break;
			case SDL_GAMEPAD_BUTTON_WEST:             event.data1 = KEY_PAD_X;          break;
			case SDL_GAMEPAD_BUTTON_NORTH:             event.data1 = KEY_PAD_Y;          break;
			case SDL_GAMEPAD_BUTTON_BACK:          event.data1 = KEY_PAD_BACK;       break;
			case SDL_GAMEPAD_BUTTON_GUIDE:         event.data1 = KEY_PAD_GUIDE;      break;
			case SDL_GAMEPAD_BUTTON_START:         event.data1 = KEY_PAD_START;      break;
			case SDL_GAMEPAD_BUTTON_LEFT_STICK:     event.data1 = KEY_PAD_LTHUMB;     break;
			case SDL_GAMEPAD_BUTTON_RIGHT_STICK:    event.data1 = KEY_PAD_RTHUMB;     break;
			case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:  event.data1 = KEY_PAD_LSHOULDER;  break;
			case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: event.data1 = KEY_PAD_RSHOULDER;  break;
			case SDL_GAMEPAD_BUTTON_DPAD_UP:       event.data1 = KEY_PAD_DPAD_UP;    break;
			case SDL_GAMEPAD_BUTTON_DPAD_DOWN:     event.data1 = KEY_PAD_DPAD_DOWN;  break;
			case SDL_GAMEPAD_BUTTON_DPAD_LEFT:     event.data1 = KEY_PAD_DPAD_LEFT;  break;
			case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:    event.data1 = KEY_PAD_DPAD_RIGHT; break;
			case SDL_GAMEPAD_BUTTON_MISC1:         event.data1 = KEY_PAD_MISC1;      break;
			case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1:       event.data1 = KEY_PAD_PADDLE1;    break;
			case SDL_GAMEPAD_BUTTON_LEFT_PADDLE1:       event.data1 = KEY_PAD_PADDLE2;    break;
			case SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2:       event.data1 = KEY_PAD_PADDLE3;    break;
			case SDL_GAMEPAD_BUTTON_LEFT_PADDLE2:       event.data1 = KEY_PAD_PADDLE4;    break;
			case SDL_GAMEPAD_BUTTON_TOUCHPAD:      event.data1 = KEY_PAD_TOUCHPAD;   break;
			default:                                  event.data1 = 0;
		}
		if(event.data1 != 0)
			I_JoyConsumeEvent(sev.gbutton.which, &event);
		break;

	case SDL_EVENT_JOYSTICK_ADDED:
	case SDL_EVENT_GAMEPAD_ADDED:
		if (sev.type == SDL_EVENT_JOYSTICK_ADDED && SDL_IsGamepad(sev.jdevice.which)) // DeviceIndex Here
			break; // skip double event
		I_UpdateDeviceList();
		event.type = EV_DeviceChange;
		D_PostEvent (&event);
		break;

	case SDL_EVENT_JOYSTICK_REMOVED:
	case SDL_EVENT_GAMEPAD_REMOVED:
	case SDL_EVENT_GAMEPAD_REMAPPED:
		if (sev.type == SDL_EVENT_JOYSTICK_REMOVED && SDL_GetGamepadFromID(sev.jdevice.which))
			break; // skip double event
		I_UpdateDeviceList();
		event.type = EV_DeviceChange;
		D_PostEvent (&event);
		break;
	}
}

void I_GetEvent ()
{
#ifdef _WIN32
	Win32_CheckCrashAPC();
#endif
	SDL_Event sev;

	while (SDL_PollEvent (&sev))
	{
		MessagePump (sev);
	}
	if (use_mouse)
	{
		MouseRead ();
	}
}

void I_StartTic ()
{
	I_CheckGUICapture ();
	I_CheckNativeMouse ();
	I_GetEvent ();
	Joy_RumbleTick();
}

void I_ProcessJoysticks ();
void I_StartFrame ()
{
	I_ProcessJoysticks();
}
