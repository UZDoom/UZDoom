/*
** i_interface.cpp
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2019-2025 GZDoom Maintainers and Contributors
** Copyright 2020 Christoph Oelckers
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
*/

#include "i_interface.h"
#include "st_start.h"
#include "gamestate.h"
#include "startupinfo.h"
#include "c_cvars.h"
#include "gstrings.h"
#include "version.h"
#include "m_argv.h"
#include "m_random.h"

#ifdef HAS_UPDATER
#include "curl_loader.h"
#endif

static_assert(sizeof(void*) == 8,
	"Only LP64/LLP64 builds are officially supported. "
	"Please do not attempt to build for other platforms; "
	"even if the program succeeds in a MAP01 smoke test, "
	"there are e.g. known visual artifacts "
	"<https://forum.zdoom.org/viewtopic.php?f=7&t=75673> "
	"that lead to a bad user experience.");

// Some global engine variables taken out of the backend code.
FStartupScreen* StartWindow;
SystemCallbacks sysCallbacks;
FString endoomName;
bool batchrun;
float menuBlurAmount;

bool AppActive = true;
int chatmodeon;
gamestate_t 	gamestate = GS_STARTUP;
bool ToggleFullscreen;
int 			paused;
bool			pauseext;

FStartupInfo GameStartupInfo;

CVAR(Bool, vid_fps, false, 0)
CVAR(Bool, queryiwad, QUERYIWADDEFAULT, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Bool, saveargs, true, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Bool, savenetfile, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Bool, savenetargs, true, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, defaultiwad, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, defaultargs, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, defaultnetiwad, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, defaultnetargs, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnetplayers, 8, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnethostport, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnetticdup, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnetgamemode, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Bool, defaultnetaltdm, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, defaultnetaddress, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnetjoinport, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnetpage, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnethostteam, 255, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Int, defaultnetjointeam, 255, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(Bool, defaultnetextratic, false, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, defaultnetsavefile, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
CVAR(String, ui_colors, "", CVAR_ARCHIVE | CVAR_GLOBALCONFIG);
CVAR(Float, ui_color_mix, .35, CVAR_ARCHIVE | CVAR_GLOBALCONFIG);

CUSTOM_CVARD(Int, ui_theme, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG, "launcher theme. 0: auto, 1: dark, 2: light, 3: high-contrast dark, 4: high-contrast light")
{
	if (self < 0) self = 0;
	if (self > 4) self = 4;
}

// This is the cvar exposed to the launcher to ensure that high-contrast themes don't break.
CUSTOM_CVAR(Int, ui_preferred_theme, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)
{
	if (self < 0)
		self = 0;
	else if (self > 2)
		self = 2;
}

EXTERN_CVAR(Bool, ui_generic)
EXTERN_CVAR(Int, vid_preferbackend)
EXTERN_CVAR(Bool, vid_fullscreen)
EXTERN_CVAR(Bool, vid_vsync)
EXTERN_CVAR(Bool, r_dynlights)
EXTERN_CVAR(Bool, gl_light_shadowmap)

#ifdef HAS_UPDATER
EXTERN_CVAR(Int, updater_update_interval)
EXTERN_CVAR(Bool, updater_auto_updates)
EXTERN_CVAR(Bool, updater_check_updates)
#endif

CUSTOM_CVAR(String, language, "auto", CVAR_ARCHIVE | CVAR_NOINITCALL | CVAR_GLOBALCONFIG)
{
	GStrings.UpdateLanguage(self);
	UpdateGenericUI(ui_generic);
	if (sysCallbacks.LanguageChanged) sysCallbacks.LanguageChanged(self);
}

FARG(pride, "Launcher", "Show pride colors", "",
	 "Show pride colors in launcher.");

// Some of this info has to be passed and managed from the front end since it's game-engine specific.
FStartupSelectionInfo::FStartupSelectionInfo(const TArray<WadStuff>& wads, FArgs& args, int startFlags) : Wads(&wads), Args(&args), DefaultStartFlags(startFlags)
{
	DefaultQueryIWAD = queryiwad;
	DefaultLanguage = language;
	DefaultBackend = vid_preferbackend;
	DefaultFullscreen = vid_fullscreen;
	DefaultVsync = vid_vsync;
	DefaultDynLights = r_dynlights;
	DefaultShadowmaps = gl_light_shadowmap;
	DefaultPreferredTheme = ui_preferred_theme;

	if (defaultiwad[0] != '\0')
	{
		for (int i = 0; i < wads.SSize(); ++i)
		{
			if (!wads[i].Name.CompareNoCase(defaultiwad))
			{
				DefaultIWAD = i;
				break;
			}
		}
	}
	DefaultArgs = defaultargs;
	bSaveArgs = saveargs;

	if (defaultnetiwad[0] != '\0')
	{
		for (int i = 0; i < wads.SSize(); ++i)
		{
			if (!wads[i].Name.CompareNoCase(defaultnetiwad))
			{
				DefaultNetIWAD = i;
				break;
			}
		}
	}
	DefaultNetArgs = defaultnetargs;
	DefaultNetPage = defaultnetpage;
	DefaultNetSaveFile = defaultnetsavefile;
	bSaveNetFile = savenetfile;
	bSaveNetArgs = savenetargs;

	DefaultNetPlayers = defaultnetplayers;
	DefaultNetHostPort = defaultnethostport;
	DefaultNetTicDup = defaultnetticdup;
	DefaultNetGameMode = defaultnetgamemode;
	DefaultNetAltDM = defaultnetaltdm;
	DefaultNetHostTeam = defaultnethostteam;
	DefaultNetExtraTic = defaultnetextratic;

	DefaultNetAddress = defaultnetaddress;
	DefaultNetJoinPort = defaultnetjoinport;
	DefaultNetJoinTeam = defaultnetjointeam;

	const char *pride = ui_colors;
	PrideFromCmdLine = false;
	if (Args->CheckParm(FArg_pride))
	{
		PrideFromCmdLine = true;
		pride = Args->CheckValue(FArg_pride);
		pride = pride? pride: "list";
	}
	prideColors = pride;
	prideMix = ui_color_mix;

#ifdef HAS_UPDATER
	DefaultUpdateInterval = updater_update_interval;
	bAutoUpdate = updater_auto_updates;
	bCheckUpdate = updater_check_updates;
#endif
}

// Return whatever IWAD the user selected.
int FStartupSelectionInfo::SaveInfo()
{
	DefaultLanguage.StripLeftRight();

	DefaultArgs.StripLeftRight();

	DefaultNetArgs.StripLeftRight();
	AdditionalNetArgs.StripLeftRight();
	DefaultNetAddress.StripLeftRight();
	DefaultNetSaveFile.StripLeftRight();

#ifdef HAS_UPDATER
	if(IsCurlLoaded())
	{
		updater_update_interval = DefaultUpdateInterval;
		updater_auto_updates = bAutoUpdate;
		updater_check_updates = bCheckUpdate;
	}
#endif

	queryiwad = DefaultQueryIWAD;
	language = DefaultLanguage.GetChars();
	vid_fullscreen = DefaultFullscreen;
	vid_vsync = DefaultVsync;
	r_dynlights = DefaultDynLights;
	gl_light_shadowmap = DefaultShadowmaps;
	ui_preferred_theme = DefaultPreferredTheme;
	if (DefaultBackend != vid_preferbackend)
		vid_preferbackend = DefaultBackend;

	savenetfile = bSaveNetFile;
	savenetargs = bSaveNetArgs;

	if (Wads && DefaultNetIWAD >= 0 && DefaultNetIWAD < Wads->SSize())
		defaultnetiwad = (*Wads)[DefaultNetIWAD].Name.GetChars();
	defaultnetpage = DefaultNetPage;
	defaultnetsavefile = savenetfile ? DefaultNetSaveFile.GetChars() : "";
	defaultnetargs = savenetargs ? DefaultNetArgs.GetChars() : "";

	defaultnetplayers = DefaultNetPlayers;
	defaultnethostport = DefaultNetHostPort;
	defaultnetticdup = DefaultNetTicDup;
	defaultnetgamemode = DefaultNetGameMode;
	defaultnetaltdm = DefaultNetAltDM;
	defaultnethostteam = DefaultNetHostTeam;
	defaultnetextratic = DefaultNetExtraTic;

	defaultnetaddress = DefaultNetAddress.GetChars();
	defaultnetjoinport = DefaultNetJoinPort;
	defaultnetjointeam = DefaultNetJoinTeam;

	if (Wads && DefaultIWAD >= 0 && DefaultIWAD < Wads->SSize())
		defaultiwad = (*Wads)[DefaultIWAD].Name.GetChars();
	saveargs = bSaveArgs;
	defaultargs = saveargs ? DefaultArgs.GetChars() : "";

	if (bNetStart)
	{
		if (!DefaultNetArgs.IsEmpty())
			Args->AppendRawArgsString(DefaultNetArgs);
		if (!AdditionalNetArgs.IsEmpty())
			Args->AppendRawArgsString(AdditionalNetArgs);

		return DefaultNetIWAD;
	}

	if (!DefaultArgs.IsEmpty())
		Args->AppendRawArgsString(DefaultArgs);

	return DefaultIWAD;
}

void FStartupSelectionInfo::SaveLauncherPrefs()
{
	DefaultLanguage.StripLeftRight();

#ifdef HAS_UPDATER
	if (IsCurlLoaded())
	{
		updater_update_interval = DefaultUpdateInterval;
		updater_auto_updates = bAutoUpdate;
		updater_check_updates = bCheckUpdate;
	}
#endif

	queryiwad = DefaultQueryIWAD;
	if (UpdateLanguage)
		language = DefaultLanguage.GetChars();
	ui_preferred_theme = DefaultPreferredTheme;
	if (UpdatePrideColors)
		ui_colors = (prideColors != NAME_None) ? prideColors.GetChars() : "";
	if (UpdateDefaultIWAD && Wads && DefaultIWAD >= 0 && DefaultIWAD < Wads->SSize())
		defaultiwad = (*Wads)[DefaultIWAD].Name.GetChars();
}

FString GameUUID;
static FRandom pr_uuid("GameUUID");

FString GenerateUUID()
{
	FString uuid;
	uuid.AppendFormat("%08X-%04X-4%03X-9%03X-%08X%04X", pr_uuid.GenRand32(), pr_uuid(UINT16_MAX), pr_uuid(4095), pr_uuid(4095), pr_uuid.GenRand32(), pr_uuid(UINT16_MAX));
	return uuid;
}
