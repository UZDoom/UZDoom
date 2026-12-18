/*
** doommenus.zs
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 1993-1996 id Software
** Copyright 1999-2016 Marisa Heit
** Copyright 2006-2016 Christoph Oelckers
** Copyright 2017-2025 GZDoom Maintainers and Contributors
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
*/

class GameplayMenu : OptionMenu
{
	override void Drawer ()
	{
		Super.Drawer();

		String s = String.Format("dmflags = %d  dmflags2 = %d  dmflags3 = %d", dmflags, dmflags2, dmflags3);
		screen.DrawText (OptionFont(), OptionMenuSettings.mFontColorValue,
			(screen.GetWidth() - OptionWidth (s) * CleanXfac_1) / 2, 35 * CleanXfac_1, s,
			DTA_CleanNoMove_1, true);
	}
}

class CompatibilityMenu : OptionMenu
{
	clearscope static native int GetCompatOverride(CVar cv);
	clearscope static native int GetComplvlInfo();
	clearscope static native int GetBuiltinCompatMask(int slot);

	private clearscope static String FormatCompatHeader(String label, int levelVal, int userVal, int wadFlags, int wadMask, int builtinMask, bool ignWad)
	{
		int effMask = (ignWad ? 0 : wadMask) | builtinMask;
		bool pureOverride = (levelVal != userVal) && ((userVal & ~effMask) == 0);
		if (pureOverride)
		{
			int wadApplied = ignWad ? userVal : ((userVal & ~wadMask) | (wadFlags & wadMask));
			bool wadChanged = !ignWad && (wadApplied != userVal);
			bool builtinChanged = (levelVal != wadApplied);
			if (wadChanged && builtinChanged)
				return String.Format("%s = (WAD + %s: %d)", label, StringTable.Localize("$CMPTMNU_SRC_BUILTIN"), levelVal);
			if (wadChanged)
				return String.Format("%s = (WAD: %d)", label, levelVal);
			if (builtinChanged)
				return String.Format("%s = (%s: %d)", label, StringTable.Localize("$CMPTMNU_SRC_BUILTIN"), levelVal);
		}
		return String.Format("%s = %d", label, levelVal);
	}

	override void Drawer ()
	{
		Super.Drawer();

		String s1, s2;
		int wad1 = (gamestate == GS_LEVEL && level.info != null) ? level.info.compatflags : 0;
		int wad2 = (gamestate == GS_LEVEL && level.info != null) ? level.info.compatflags2 : 0;
		int mask1 = (gamestate == GS_LEVEL && level.info != null) ? level.info.compatmask : 0;
		int mask2 = (gamestate == GS_LEVEL && level.info != null) ? level.info.compatmask2 : 0;
		int builtin1 = (gamestate == GS_LEVEL) ? GetBuiltinCompatMask(0) : 0;
		int builtin2 = (gamestate == GS_LEVEL) ? GetBuiltinCompatMask(1) : 0;
		let ignCv = CVar.FindCVar('alwaysapplycompatflags');
		bool ignWad = (ignCv != null && ignCv.GetBool());

		if (gamestate == GS_LEVEL)
		{
			s1 = FormatCompatHeader("compatflags", level.compatflags, compatflags, wad1, mask1, builtin1, ignWad);
			s2 = FormatCompatHeader("compatflags2", level.compatflags2, compatflags2, wad2, mask2, builtin2, ignWad);
		}
		else
		{
			s1 = String.Format("compatflags = %d", compatflags);
			s2 = String.Format("compatflags2 = %d", compatflags2);
		}
		String s = String.Format("%s  %s", s1, s2);
		screen.DrawText (OptionFont(), OptionMenuSettings.mFontColorValue,
			(screen.GetWidth() - OptionWidth (s) * CleanXfac_1) / 2, 35 * CleanXfac_1, s,
			DTA_CleanNoMove_1, true);

		if (gamestate != GS_LEVEL) return;
		int clInfo = GetComplvlInfo();

		int y = mDesc.mPosition;
		if (y <= 0)
		{
			y = DrawCaption(mDesc.mTitle, -y, false);
		}
		int fontheight = OptionHeight() * CleanYfac_1;
		int indent = GetIndent();

		for (int i = 0; i < mDesc.mItems.Size() && y <= LastRow; i++)
		{
			if (i == mDesc.mScrollTop)
			{
				i += mDesc.mScrollPos;
				if (i >= mDesc.mItems.Size()) break;
				if (i < 0) i = 0;
			}
			if (!mDesc.mItems[i].Visible())
			{
				continue;
			}

			let opt = OptionMenuItemOption(mDesc.mItems[i]);
			if (opt != null && opt.mCVar != null)
			{
				String tag;
				int col = OptionMenuSettings.mFontColorValue;

				if (opt.mCVar == CVar.FindCVar('compatmode'))
				{
					bool hasMapinfo = (clInfo == 0) && ((mask1 | mask2) != 0);
					bool hasBuiltin = ((builtin1 | builtin2) != 0);

					if (clInfo != 0 || hasMapinfo)
					{
						bool ign = (clInfo < 0) || (hasMapinfo && ignWad);
						bool outOfSpec = ((compatflags & ~(mask1 | builtin1)) != 0) || ((compatflags2 & ~(mask2 | builtin2)) != 0);
						String lvlName;
						switch (abs(clInfo))
						{
						case 1: lvlName = "Vanilla"; break;
						case 2: lvlName = "Boom"; break;
						case 3: lvlName = "MBF"; break;
						case 4: lvlName = "MBF21"; break;
						}
						if (hasMapinfo)
						{
							lvlName = "MAPINFO";
						}
						if (lvlName.Length() > 0)
						{
							String builtinLabel = StringTable.Localize("$CMPTMNU_SRC_BUILTIN");
							if (ign)
							{
								String ignText = String.Format(StringTable.Localize("$CMPTMNU_MODE_IGNORED"), lvlName);
								if (hasBuiltin)
								{
									tag = String.Format("%s (+ %s)", ignText, builtinLabel);
									col = OptionMenuSettings.mFontColorValue;
								}
								else
								{
									tag = ignText;
									col = Font.CR_DARKGRAY;
								}
							}
							else
							{
								String activeLabel = hasBuiltin ? String.Format("%s + %s", lvlName, builtinLabel) : lvlName;
								tag = outOfSpec ? String.Format("(+ %s)", activeLabel) : String.Format("(%s)", activeLabel);
								col = outOfSpec ? Font.CR_RED : OptionMenuSettings.mFontColorValue;
							}
						}
					}
					else if (hasBuiltin)
					{
						bool extraUser = ((compatflags & ~builtin1) != 0) || ((compatflags2 & ~builtin2) != 0);
						String builtinLabel = StringTable.Localize("$CMPTMNU_SRC_BUILTIN");
						tag = extraUser ? String.Format("(+ %s)", builtinLabel) : String.Format("(%s)", builtinLabel);
						col = OptionMenuSettings.mFontColorValue;
					}
				}
				else if (gamestate == GS_LEVEL)
				{
					int ov = GetCompatOverride(opt.mCVar);
					if (ov != 0)
					{
						switch (ov)
						{
						case 1:
							tag = StringTable.Localize("$CMPTMNU_MAP_NO");
							col = OptionMenuSettings.mFontColorValue;
							break;
						case 2:
							tag = StringTable.Localize("$CMPTMNU_MAP_YES");
							col = OptionMenuSettings.mFontColorValue;
							break;
						case 3:
							tag = StringTable.Localize("$CMPTMNU_BUILTIN_YES");
							col = OptionMenuSettings.mFontColorValue;
							break;
						case 4:
							tag = StringTable.Localize("$CMPTMNU_MAP_NO_IGN");
							col = Font.CR_DARKGRAY;
							break;
						default:
							tag = StringTable.Localize("$CMPTMNU_MAP_YES_IGN");
							col = Font.CR_DARKGRAY;
							break;
						}
					}
				}

				if (tag.Length() > 0)
				{
					int sel = opt.GetSelection();
					String valText = StringTable.Localize(OptionValues.GetText(opt.mValues, sel));
					if (valText.Length() == 0) valText = StringTable.Localize("$TXT_UNKNOWN");

					int itemIndent = opt.mCenter ? (screen.GetWidth() / 2) : indent;
					int x = itemIndent + opt.CursorSpace() + (OptionWidth(valText) + 6) * CleanXfac_1;
					DrawOptionText(x, y, col, tag, false, false);
				}
			}

			y += fontheight;
		}
	}
}

//=============================================================================
//
// Placeholder classes for overhauled video mode menu. Do not use!
// Their sole purpose is to support mods with full copy of embedded MENUDEF
//
//=============================================================================

class OptionMenuItemScreenResolution : OptionMenuItem
{
	String mResTexts[3];
	int mSelection;
	int mHighlight;
	int mMaxValid;

	enum EValues
	{
		SRL_INDEX = 0x30000,
		SRL_SELECTION = 0x30003,
		SRL_HIGHLIGHT = 0x30004,
	};

	OptionMenuItemScreenResolution Init(String command)
	{
		return self;
	}

	override bool Selectable()
	{
		return false;
	}
}

class VideoModeMenu : OptionMenu
{
	static bool SetSelectedSize()
	{
		return false;
	}
}

class DoomMenuDelegate : MenuDelegateBase
{
	override void PlaySound(Name snd)
	{
		String s = snd;
		S_StartSound (s, CHAN_VOICE, CHANF_UI, snd_menuvolume);
	}
}
