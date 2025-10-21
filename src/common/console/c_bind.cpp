/*
** c_bind.cpp
**
** Functions for using and maintaining key bindings
**
**---------------------------------------------------------------------------
**
** Copyright 1998-2016 Marisa Heit
** Copyright 2006-2016 Christoph Oelckers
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

#include <stdint.h>

#include "doomdef.h"
#include "cmdlib.h"
#include "keydef.h"
#include "c_commandline.h"
#include "c_bind.h"
#include "c_dispatch.h"
#include "configfile.h"
#include "filesystem.h"

#include "i_time.h"
#include "printf.h"
#include "sc_man.h"
#include "c_cvars.h"

#include "d_eventbase.h"

const FString KeyNames[NUM_KEYS] =
{
	// We use the DirectInput codes and assume a qwerty keyboard layout.
	// See <dinput.h> for the DIK_* codes

	nullptr,      "Escape",     "1",        "2",          "3",        "4",           "5",         "6",         //00
	"7",          "8",          "9",        "0",          "-",        "=",           "Backspace", "Tab",       //08
	"Q",          "W",          "E",        "R",          "T",        "Y",           "U",         "I",         //10
	"O",          "P",          "[",        "]",          "Enter",    "Ctrl",        "A",         "S",         //18
	"D",          "F",          "G",        "H",          "J",        "K",           "L",         ";",         //20
	"'",          "`",          "Shift",    "\\",         "Z",        "X",           "C",         "V",         //28
	"B",          "N",          "M",        ",",          ".",        "/",           "RShift",    "KP*",       //30
	"Alt",        "Space",      "CapsLock", "F1",         "F2",       "F3",          "F4",        "F5",        //38
	"F6",         "F7",         "F8",       "F9",         "F10",      "NumLock",     "Scroll",    "KP7",       //40
	"KP8",        "KP9",        "KP-",      "KP4",        "KP5",      "KP6",         "KP+",       "KP1",       //48
	"KP2",        "KP3",        "KP0",      "KP.",        nullptr,    nullptr,       "OEM102",    "F11",       //50
	"F12",        nullptr,      nullptr,    nullptr,      nullptr,    nullptr,       nullptr,     nullptr,     //58
	nullptr,      nullptr,      nullptr,    nullptr,      "F13",      "F14",         "F15",       "F16",       //60
	"F17",        "F18",        "F19",      "F20",        "F21",      "F22",         "F23",       "F24",       //68
	"Kana",       nullptr,      nullptr,    "Abnt_C1",    nullptr,    nullptr,       nullptr,     nullptr,     //70
	nullptr,      "Convert",    nullptr,    "NoConvert",  nullptr,    "Yen",         "Abnt_C2",   nullptr,     //78
	nullptr,      nullptr,      nullptr,    nullptr,      nullptr,    nullptr,       nullptr,     nullptr,     //80
	nullptr,      nullptr,      nullptr,    nullptr,      nullptr,    "KP=",         nullptr,     nullptr,     //88
	"Circumflex", "@",          ":",        "_",          "Kanji",    "Stop",        "Ax",        "Unlabeled", //90
	nullptr,      "PrevTrack",  nullptr,    nullptr,      "KP-Enter", "RCtrl",       nullptr,     nullptr,     //98
	"Mute",       "Calculator", "Play",     nullptr,      "Stop",     nullptr,       nullptr,     nullptr,     //A0
	nullptr,      nullptr,      nullptr,    nullptr,      nullptr,    nullptr,       "VolDown",   nullptr,     //A8
	"VolUp",      nullptr,      "WebHome",  "KP,",        nullptr,    "KP/",         nullptr,     "SysRq",     //B0
	"RAlt",       nullptr,      nullptr,    nullptr,      nullptr,    nullptr,       nullptr,     nullptr,     //B8
	nullptr,      nullptr,      nullptr,    nullptr,      nullptr,    "Pause",       nullptr,     "Home",      //C0
	"UpArrow",    "PgUp",       nullptr,    "LeftArrow",  nullptr,    "RightArrow",  nullptr,     "End",       //C8
	"DownArrow",  "PgDn",       "Ins",      "Del",        nullptr,    nullptr,       nullptr,     nullptr,     //D0
#ifdef __APPLE__
	nullptr,      nullptr,      nullptr,    "Command",    nullptr,    "Apps",        "Power",     "Sleep",     //D8
#else // !__APPLE__
	nullptr,      nullptr,      nullptr,    "LWin",       "RWin",     "Apps",        "Power",     "Sleep",     //D8
#endif // __APPLE__
	nullptr,      nullptr,      nullptr,    "Wake",       nullptr,    "Search",      "Favorites", "Refresh",   //E0
	"WebStop",    "WebForward", "WebBack",  "MyComputer", "Mail",     "MediaSelect", nullptr,     nullptr,     //E8
	nullptr,      nullptr,      nullptr,    nullptr,      nullptr,    nullptr,       nullptr,     nullptr,     //F0
	nullptr,      nullptr,      nullptr,    nullptr,      nullptr,    nullptr,       nullptr,     nullptr,     //F8

	// non-keyboard buttons that can be bound
	"Mouse1",      "Mouse2",     "Mouse3",       "Mouse4",     // 8 mouse buttons
	"Mouse5",      "Mouse6",     "Mouse7",       "Mouse8",     //
	"Joy1",        "Joy2",       "Joy3",         "Joy4",       // 128 joystick buttons!
	"Joy5",        "Joy6",       "Joy7",         "Joy8",       //
	"Joy9",        "Joy10",      "Joy11",        "Joy12",      //
	"Joy13",       "Joy14",      "Joy15",        "Joy16",      //
	"Joy17",       "Joy18",      "Joy19",        "Joy20",      //
	"Joy21",       "Joy22",      "Joy23",        "Joy24",      //
	"Joy25",       "Joy26",      "Joy27",        "Joy28",      //
	"Joy29",       "Joy30",      "Joy31",        "Joy32",      //
	"Joy33",       "Joy34",      "Joy35",        "Joy36",      //
	"Joy37",       "Joy38",      "Joy39",        "Joy40",      //
	"Joy41",       "Joy42",      "Joy43",        "Joy44",      //
	"Joy45",       "Joy46",      "Joy47",        "Joy48",      //
	"Joy49",       "Joy50",      "Joy51",        "Joy52",      //
	"Joy53",       "Joy54",      "Joy55",        "Joy56",      //
	"Joy57",       "Joy58",      "Joy59",        "Joy60",      //
	"Joy61",       "Joy62",      "Joy63",        "Joy64",      //
	"Joy65",       "Joy66",      "Joy67",        "Joy68",      //
	"Joy69",       "Joy70",      "Joy71",        "Joy72",      //
	"Joy73",       "Joy74",      "Joy75",        "Joy76",      //
	"Joy77",       "Joy78",      "Joy79",        "Joy80",      //
	"Joy81",       "Joy82",      "Joy83",        "Joy84",      //
	"Joy85",       "Joy86",      "Joy87",        "Joy88",      //
	"Joy89",       "Joy90",      "Joy91",        "Joy92",      //
	"Joy93",       "Joy94",      "Joy95",        "Joy96",      //
	"Joy97",       "Joy98",      "Joy99",        "Joy100",     //
	"Joy101",      "Joy102",     "Joy103",       "Joy104",     //
	"Joy105",      "Joy106",     "Joy107",       "Joy108",     //
	"Joy109",      "Joy110",     "Joy111",       "Joy112",     //
	"Joy113",      "Joy114",     "Joy115",       "Joy116",     //
	"Joy117",      "Joy118",     "Joy119",       "Joy120",     //
	"Joy121",      "Joy122",     "Joy123",       "Joy124",     //
	"Joy125",      "Joy126",     "Joy127",       "Joy128",     //
	"POV1Up",      "POV1Right",  "POV1Down",     "POV1Left",   // First POV hat
	"POV2Up",      "POV2Right",  "POV2Down",     "POV2Left",   // Second POV hat
	"POV3Up",      "POV3Right",  "POV3Down",     "POV3Left",   // Third POV hat
	"POV4Up",      "POV4Right",  "POV4Down",     "POV4Left",   // Fourth POV hat
	"MWheelUp",    "MWheelDown", "MWheelRight",  "MWheelLeft", // the mouse wheel
	"Axis1Plus",   "Axis1Minus", "Axis2Plus",    "Axis2Minus", // joystick axiis as buttons
	"Axis3Plus",   "Axis3Minus", "Axis4Plus",    "Axis4Minus", //
	"Axis5Plus",   "Axis5Minus", "Axis6Plus",    "Axis6Minus", //
	"Axis7Plus",   "Axis7Minus", "Axis8Plus",    "Axis8Minus", //
	"LStickRight", "LStickLeft", "LStickDown",   "LStickUp",   // Gamepad axis-based buttons
	"RStickRight", "RStickLeft", "RStickDown",   "RStickUp",   //
	"DPadUp",      "DPadDown",   "DPadLeft",     "DPadRight",  // Gamepad buttons
	"Pad_Start",   "Pad_Back",   "LThumb",       "RThumb",     //
	"LShoulder",   "RShoulder",  "LTrigger",     "RTrigger",   //
	"Pad_A",       "Pad_B",      "Pad_X",        "Pad_Y",      //
	"Paddle_1",    "Paddle_2",   "Paddle_3",     "Paddle_4",   //
	"Guide",       "Pad_Misc",   "Pad_Touchpad",               //
};

CVAR(Int, cl_doubleclickthreshold, 225, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)

FKeyBindings Bindings;
FKeyBindings DoubleBindings;
FKeyBindings AutomapBindings;

static unsigned int DoubleClickDeadline[NUM_KEYS];
static FixedBitArray<NUM_KEYS> DoubleClickedKeys;

static FixedBitArray<NUM_KEYS> QueuedPresses;
static FixedBitArray<NUM_KEYS> QueuedPressReleases;
static const FKeyBindings *QueuedBindings[NUM_KEYS];

static FixedBitArray<NUM_KEYS> DelayedReleases;
static unsigned int DelayedReleaseTime[NUM_KEYS];
static FString DelayedReleaseBindings[NUM_KEYS];

static constexpr unsigned int SYNTHETIC_RELEASE_DELAY = 1000 / TICRATE;

static void ClearQueuedPress(unsigned int key)
{
	QueuedPresses.Clear(key);
	QueuedPressReleases.Clear(key);
	QueuedBindings[key] = nullptr;
	DoubleClickDeadline[key] = 0;
}

static bool ExecBinding(FString binding, unsigned int key, bool keyup, bool isDoubleClick)
{
	if (binding.IsEmpty() || (keyup && binding[0] != '+'))
	{
		return false;
	}

	char *copy = binding.LockBuffer();
	if (keyup)
	{
		copy[0] = '-';
	}
	AddCommandString(copy, isDoubleClick ? key | KEY_DBLCLICKED : key);

	return true;
}

void C_TickQueuedInputs()
{
	unsigned int nowtime = (unsigned)I_msTime();

	// Flush and execute delayed synthetic releases
	for (unsigned int key = 0; key < NUM_KEYS; ++key)
	{
		if (!DelayedReleases[key] || int(DelayedReleaseTime[key] - nowtime) > 0)
		{
			continue;
		}

		FString binding = DelayedReleaseBindings[key];
		DelayedReleases.Clear(key);
		DelayedReleaseTime[key] = 0;
		DelayedReleaseBindings[key] = "";

		ExecBinding(binding, key, true, false);
	}

	// Flush and execute queued presses with expired double-click deadlines
	for (unsigned int key = 0; key < NUM_KEYS; ++key)
	{
		if (!QueuedPresses[key] || int(DoubleClickDeadline[key] - nowtime) > 0)
		{
			continue;
		}

		FString binding = QueuedBindings[key] != nullptr ? QueuedBindings[key]->GetBinding(key) : Bindings.GetBinding(key);
		bool queueSyntheticRelease = QueuedPressReleases[key] && binding.Len() > 0 && binding[0] == '+';

		ClearQueuedPress(key);
		ExecBinding(binding, key, false, false);

		// Queue a delayed synthetic release for already released "+ commands"
		if (queueSyntheticRelease)
		{
			DelayedReleases.Set(key);
			DelayedReleaseTime[key] = nowtime + SYNTHETIC_RELEASE_DELAY;
			DelayedReleaseBindings[key] = binding;
		}
	}
}

//=============================================================================
//
//
//
//=============================================================================

static int GetKeyFromName (const FString& name)
{
	int i;

	// Names of the form #xxx are translated to key xxx automatically
	if (name[0] == '#' && name[1] != 0)
	{
		return strtoul(name.GetChars() + 1, NULL, 0);
	}

	// Otherwise, we scan the KeyNames[] array for a matching name
	for (i = 0; i < NUM_KEYS; i++)
	{
		if (KeyNames[i].Len() > 0 && (KeyNames[i].IsEqualNoCase(name)))
		{
			return i;
		}
	}
	return 0;
}

//=============================================================================
//
//
//
//=============================================================================

static int GetConfigKeyFromName (const FString& key)
{
	int keynum = GetKeyFromName(key);

	if (keynum == 0)
	{
		static const char* mapping[][2] = {
			{ "LeftBracket", "["},
			{ "RightBracket", "]"},
			{ "Equals", "="},
			{ "KP-Equals", "kp="},
			{ "Semicolon", ";"},
			{ "Colon", ":"},
		};

		for (auto& [alias, actual]: mapping) {
			if (key.IsEqualNoCase(alias))
			{
				keynum = GetKeyFromName(actual);
				break;
			}
		}
	}
	return keynum;
}

//=============================================================================
//
//
//
//=============================================================================

FString KeyName (int key)
{
	if (KeyNames[key].Len() > 0)
	{
		return KeyNames[key];
	}

	static char name[5];
	mysnprintf (name, countof(name), "Key_%d", key);
	return name;
}

//=============================================================================
//
//
//
//=============================================================================

static FString ConfigKeyName(int keynum)
{
	const FString name = KeyName(keynum);
	if (name[1] == 0)	// Make sure given name is config-safe
	{
		if (name[0] == '[')
			return "LeftBracket";
		else if (name[0] == ']')
			return "RightBracket";
		else if (name[0] == '=')
			return "Equals";
		else if (name == FString("kp="))
			return "KP-Equals";
	}
	return name;
}

//=============================================================================
//
//
//
//=============================================================================

void C_NameKeys (char *str, int first, int second, bool colors)
{
	int c = 0;

	*str = 0;
	if (second == first) second = 0;
	if (first)
	{
		c++;
		strcpy (str, KeyName (first).GetChars());
		if (second)
			strcat (str, colors ? TEXTCOLOR_BLACK ", " TEXTCOLOR_NORMAL : ", ");
	}

	if (second)
	{
		c++;
		strcat (str, KeyName (second).GetChars());
	}

	if (!c)
		*str = '\0';
}

//=============================================================================
//
//
//
//=============================================================================

FString C_NameKeys (int *keys, int count, bool colors)
{
	FString result;
	for (int i = 0; i < count; i++)
	{
		int key = keys[i];
		if (key == 0) continue;
		for (int j = 0; j < i; j++)
		{
			if (key == keys[j])
			{
				key = 0;
				break;
			}
		}
		if (key == 0) continue;
		if (result.IsNotEmpty()) result += colors? TEXTCOLOR_BLACK ", " TEXTCOLOR_NORMAL : ", ";
		result += KeyName(key);
	}
	return result;
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::DoBind (const FString& key, const FString& bind)
{
	int keynum = GetConfigKeyFromName (key);
	if (keynum != 0)
	{
		Binds[keynum] = bind;
	}
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::DoBindsBackup()
{
	for (int i = 0; i < NUM_KEYS; ++i)
	{
		BackupBinds[i] = Binds[i];
	}
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::RestoreBindsBackup()
{
	for (int i = 0; i < NUM_KEYS; ++i)
	{
		Binds[i] = BackupBinds[i];
	}
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::UnbindAll (const TArray<int> *filter_ptr)
{
	if (filter_ptr != nullptr)
	{
		const TArray<int> &filter = *filter_ptr;
		for (auto key : filter)
		{
			assert(key >= 0 && key < NUM_KEYS);
			Binds[key] = "";
		}
	}
	else
	{
		for (int i = 0; i < NUM_KEYS; ++i)
		{
			Binds[i] = "";
		}
	}
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::UnbindKey(const FString& key)
{
	int i;

	if ( (i = GetKeyFromName (key)) )
	{
		Binds[i] = "";
	}
	else
	{
		Printf ("Unknown key \"%s\"\n", key.GetChars());
		return;
	}
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::PerformBind(FCommandLine &argv, const FString& msg)
{
	int i = -1;

	if (argv.argc() > 1)
	{
		i = GetKeyFromName (argv[1]);
		if (!i)
		{
			Printf ("Unknown key \"%s\"\n", argv[1]);
			return;
		}
		if (argv.argc() == 2)
		{
			Printf ("\"%s\" = \"%s\"\n", argv[1], Binds[i].GetChars());
		}
		else
		{
			Binds[i] = argv[2];
		}
	}
	else
	{
		Printf ("%s:\n", msg.GetChars());

		for (i = 0; i < NUM_KEYS; i++)
		{
			if (!Binds[i].IsEmpty())
				Printf ("%s \"%s\"\n", KeyName (i).GetChars(), Binds[i].GetChars());
		}
	}
}


//=============================================================================
//
// This function is first called for functions in custom key sections.
// In this case, matchcmd is non-null, and only keys bound to that command
// are stored. If a match is found, its binding is set to "\1".
// After all custom key sections are saved, it is called one more for the
// normal Bindings and DoubleBindings sections for this game. In this case
// matchcmd is null and all keys will be stored. The config section was not
// previously cleared, so all old bindings are still in place. If the binding
// for a key is empty, the corresponding key in the config is removed as well.
// If a binding is "\1", then the binding itself is cleared, but nothing
// happens to the entry in the config.
//
//=============================================================================

void FKeyBindings::ArchiveBindings(FConfigFile *f, const FString matchcmd)
{
	int i = -1;

	for (i = 0; i < NUM_KEYS; i++)
	{
		if (Binds[i].IsEmpty())
		{
			if (matchcmd.IsEmpty())
			{
				f->ClearKey(ConfigKeyName(i).GetChars());
			}
		}
		else if (matchcmd.IsEmpty() || Binds[i].CompareNoCase(matchcmd) == 0)
		{
			if (Binds[i][0] == '\1')
			{
				Binds[i] = "";
				continue;
			}
			f->SetValueForKey(ConfigKeyName(i), Binds[i]);
			if (!matchcmd.IsEmpty())
			{ // If saving a specific command, set a marker so that
			  // it does not get saved in the general binding list.
				Binds[i] = "\1";
			}
		}
	}
}

//=============================================================================
//
//
//
//=============================================================================

int FKeyBindings::GetKeysForCommand (const FString& cmd, int* first, int* second)
{
	int c, i;

	*first = *second = c = i = 0;

	if (cmd[0] == '\0')
	{
		return 0;
	}

	while (i < NUM_KEYS && c < 2)
	{
		if (cmd == Binds[i])
		{
			if (c++ == 0)
				*first = i;
			else
				*second = i;
		}
		i++;
	}
	return c;
}

//=============================================================================
//
// Returns bind from key name, or NULL if unbound
//
//=============================================================================

FString FKeyBindings::GetBind(const char *key)
{
	return GetBind(GetKeyFromName(key));
}

//=============================================================================
//
//
//
//=============================================================================

TArray<int> FKeyBindings::GetKeysForCommand (const FString& cmd)
{
	int i = 0;
	TArray<int> result;

	while (i < NUM_KEYS)
	{
		if (cmd.IsEqualNoCase(Binds[i]))
		{
			result.Push(i);
		}
		i++;
	}
	return result;
}

//=============================================================================
//
//
//
//=============================================================================

void FKeyBindings::UnbindACommand (const FString& str)
{
	int i;

	for (i = 0; i < NUM_KEYS; i++)
	{
		if (str.IsEqualNoCase(Binds[i]))
		{
			Binds[i] = "";
		}
	}
}

//=============================================================================
//
// Bind a command to a key if the neither the key or command are already bound
//
//=============================================================================

void FKeyBindings::DefaultBind(const FString& keyname, const FString& cmd)
{
	int key = GetKeyFromName (keyname);
	if (key == 0)
	{
		Printf ("Unknown key \"%s\"\n", keyname.GetChars());
		return;
	}
	if (!Binds[key].IsEmpty())
	{ // This key is already bound.
		Printf ("Key already bound to \"%s\"\n", Binds[key].GetChars());
		return;
	}
	for (int i = 0; i < NUM_KEYS; ++i)
	{
		if (!Binds[i].IsEmpty() && Binds[i].IsEqualNoCase(cmd))
		{ // This command is already bound to a key.
			Printf ("Command already bound to \"%d\"\n", i);
			return;
		}
	}
	// It is safe to do the bind, so do it.
	Binds[key] = cmd;
}

//=============================================================================
//
//
//
//=============================================================================

void C_UnbindAll (const TArray<int> *filter)
{
	Bindings.UnbindAll(filter);
	DoubleBindings.UnbindAll(filter);
	AutomapBindings.UnbindAll(filter);
}

UNSAFE_CCMD (unbindall)
{
	C_UnbindAll ();
}

//=============================================================================
//
//
//
//=============================================================================

CCMD (unbind)
{
	if (argv.argc() > 1)
	{
		Bindings.UnbindKey(argv[1]);
	}
}

CCMD (undoublebind)
{
	if (argv.argc() > 1)
	{
		DoubleBindings.UnbindKey(argv[1]);
	}
}

CCMD (unmapbind)
{
	if (argv.argc() > 1)
	{
		AutomapBindings.UnbindKey(argv[1]);
	}
}

//=============================================================================
//
//
//
//=============================================================================

CCMD (bind)
{
	Bindings.PerformBind(argv, "Current key bindings");
}

CCMD (doublebind)
{
	DoubleBindings.PerformBind(argv, "Current key doublebindings");
}

CCMD (mapbind)
{
	AutomapBindings.PerformBind(argv, "Current automap key bindings");
}

//==========================================================================
//
// CCMD defaultbind
//
// Binds a command to a key if that key is not already bound and if
// that command is not already bound to another key.
//
//==========================================================================

CCMD (defaultbind)
{
	if (argv.argc() < 3)
	{
		Printf ("Usage: defaultbind <key> <command>\n");
	}
	else
	{
		Bindings.DefaultBind(argv[1], argv[2]);
	}
}

//=============================================================================
//
//
//
//=============================================================================

CCMD(rebind)
{
	FKeyBindings* bindings;

	if (key == 0)
	{
		Printf("Rebind cannot be used from the console\n");
		return;
	}

	if (key & KEY_DBLCLICKED)
	{
		bindings = &DoubleBindings;
		key &= KEY_DBLCLICKED - 1;
	}
	else
	{
		bindings = &Bindings;
	}

	if (argv.argc() > 1)
	{
		bindings->SetBind(key, argv[1]);
	}
}

//=============================================================================
//
//
//
//=============================================================================

void ReadBindings(int lump, bool override, const TArray<int> *filter = nullptr)
{
	FScanner sc(lump);

	while (sc.GetString())
	{
		FKeyBindings* dest = &Bindings;
		int key;

		if (sc.Compare("unbind"))
		{
			sc.MustGetString();
			if (override)
			{
				// This is only for games to clear unsuitable base defaults, not for mods.
				if (filter != nullptr)
				{
					key = GetKeyFromName(sc.String);
					if (!filter->Contains(key))
					{
						continue;
					}
				}

				dest->UnbindKey(sc.String);
			}
			continue;
		}

		// bind destination is optional and is the same as the console command
		if (sc.Compare("bind"))
		{
			sc.MustGetString();
		}
		else if (sc.Compare("doublebind"))
		{
			dest = &DoubleBindings;
			sc.MustGetString();
		}
		else if (sc.Compare("mapbind"))
		{
			dest = &AutomapBindings;
			sc.MustGetString();
		}

		key = GetConfigKeyFromName(sc.String);

		if (filter != nullptr)
		{
			if (!filter->Contains(key))
			{
				continue;
			}
		}

		sc.MustGetString();
		dest->SetBind(key, sc.String, override);
	}
}

//=============================================================================
//
//
//
//=============================================================================

void C_SetDefaultKeys(const FString& baseconfig, const TArray<int> *filter = nullptr)
{
	auto lump = fileSystem.CheckNumForFullName("engine/commonbinds.txt");
	if (lump >= 0)
	{
		// Bail out if a mod tries to override this. Main game resources are allowed to do this, though.
		auto fileno2 = fileSystem.GetFileContainer(lump);
		if (fileno2 > fileSystem.GetMaxIwadNum())
		{
			I_FatalError("File %s is overriding core lump %s.",
				fileSystem.GetResourceFileFullName(fileno2), "engine/commonbinds.txt");
		}

		ReadBindings(lump, true, filter);
	}
	int lastlump = 0;

	while ((lump = fileSystem.FindLumpFullName(baseconfig.GetChars(), &lastlump)) != -1)
	{
		// Read this only from the main game resources.
		if (fileSystem.GetFileContainer(lump) <= fileSystem.GetMaxIwadNum())
			ReadBindings(lump, true, filter);
	}

	lastlump = 0;
	while ((lump = fileSystem.FindLump("DEFBINDS", &lastlump)) != -1)
	{
		// [SW] - We need to check to see the origin of the DEFBINDS... if it
		// Comes from an IWAD/IPK3/IPK7 allow it to override the users settings...
		// If it comes from a user mod however, don't.
		if (fileSystem.GetFileContainer(lump) > fileSystem.GetMaxIwadNum())
			ReadBindings(lump, false, filter);
		else
			ReadBindings(lump, true, filter);
	}
}

//=============================================================================
//
//
//
//=============================================================================
CVAR(Int, cl_defaultconfiguration, 0, CVAR_ARCHIVE | CVAR_GLOBALCONFIG)


void C_BindDefaults(const TArray<int> *filter = nullptr)
{
	C_SetDefaultKeys(
		cl_defaultconfiguration == 1 ? "engine/origbinds.txt" : cl_defaultconfiguration == 2 ? "engine/leftbinds.txt" : "engine/defbinds.txt",
		filter
	);
}

void C_SetDefaultBindings(const TArray<int> *filter)
{
	C_UnbindAll(filter);
	C_BindDefaults(filter);
}


CCMD(controlpreset)
{
	if (argv.argc() < 2)
	{
		Printf("Usage: Controlpreset {0,1,2}\n");
		return;
	}
	int v = atoi(argv[1]);
	if (v < 0 || v > 2) return;
	cl_defaultconfiguration = v;
	C_SetDefaultBindings();
}

CCMD(binddefaults)
{
	C_BindDefaults();
}

//=============================================================================
//
//
//
//=============================================================================

bool C_DoKey(event_t *ev, FKeyBindings *binds, FKeyBindings *doublebinds)
{
	if ((ev->type != EV_KeyDown && ev->type != EV_KeyUp) || (unsigned int)ev->data1 >= NUM_KEYS)
	{
		return false;
	}

	const unsigned int key = (unsigned int)ev->data1;
	const bool isKeyUp = ev->type == EV_KeyUp;

	// Clean up queued input state
	C_TickQueuedInputs();

	// Ignore non-keyboard input if chat is active
	if (chatmodeon != 0 && key >= 256)
	{
		return false;
	}

	FString binding;
	const bool hasDoubleBind = doublebinds != nullptr && doublebinds->GetBind(key).IsNotEmpty();
	const bool hasQueuedPress = QueuedPresses[key] && QueuedBindings[key] == binds;

	bool isDoubleClick = false;
	const unsigned int nowtime = (unsigned)I_msTime();

	if (!isKeyUp)
	{
		if (!hasDoubleBind)
		{
			binding = binds->GetBinding(key);
		}
		else if (hasQueuedPress && int(DoubleClickDeadline[key] - nowtime) > 0)
		{
			// Second press within the double-click window, use the double-binding
			binding = doublebinds->GetBinding(key);
			ClearQueuedPress(key);
			DoubleClickedKeys.Set(key);
			isDoubleClick = true;
		}
		else
		{
			// Key has a double-binding. Queue and delay the press to allow for a double-click
			QueuedPresses.Set(key);
			QueuedPressReleases.Clear(key);
			QueuedBindings[key] = binds;
			DoubleClickDeadline[key] = nowtime + cl_doubleclickthreshold;
			return true;
		}
	}
	else
	{
		if (hasDoubleBind && DoubleClickedKeys[key])
		{
			// Double-click binding released
			binding = doublebinds->GetBinding(key);
			DoubleClickedKeys.Clear(key);
			isDoubleClick = true;
		}
		else if (hasQueuedPress)
		{
			// Mark the queued press for a synthetic release
			QueuedPressReleases.Set(key);
			return true;
		}
		else
		{
			binding = binds->GetBinding(key);
		}
	}

	// Empty double-binding. Fall back to the normal binding
	if (binding.IsEmpty())
	{
		binding = binds->GetBinding(key);
		isDoubleClick = false;
	}

	if (isKeyUp && (binding.Len() == 0 || binding[0] != '+'))
	{
		return false;
	}

	return ExecBinding(binding, key, isKeyUp, isDoubleClick);
}
