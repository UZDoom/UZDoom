/*
** v_drawtext.cpp
**
** Draws text to a canvas. Also has a text line-breaker thingy.
**
**---------------------------------------------------------------------------
**
** Copyright 1998-2016 Marisa Heit
** Copyright 2016 Christoph Oelckers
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

#include <stdlib.h>
#include <stdarg.h>
#include <ctype.h>
#include <wctype.h>

#include "v_text.h"
#include "utf8.h"
#include "v_draw.h"
#include "gstrings.h"
#include "vm.h"
#include "printf.h"

#include "Trex/TextShaper.hpp"
#include "Trex/BitmapHelpers.hpp"
#include "Trex/TextShaper.hpp"
#include <type_traits>
#include <span>
#include <string>
#include "Trex/Atlas.hpp"
#include <vector>
#include <string_view>
#include "simdutf.h"
#include "renderstyle.h"
#include "freetype/freetype.h"

int ListGetInt(VMVa_List &tags);


//==========================================================================
//
// Create a texture from a text in a given font.
//
//==========================================================================
#if 0
FGameTexture * BuildTextTexture(FFont *font, const char *string, int textcolor)
{
	int 		w;
	const uint8_t *ch;
	int 		cx;
	int 		cy;
	int			trans = -1;
	int			kerning;
	FGameTexture *pic;

	kerning = font->GetDefaultKerning();

	ch = (const uint8_t *)string;
	cx = 0;
	cy = 0;


	IntRect box;

	while (auto c = GetCharFromString(ch))
	{
		if (c == TEXTCOLOR_ESCAPE)
		{
			// Here we only want to measure the texture so just parse over the color.
			V_ParseFontColor(ch, 0, 0);
			continue;
		}

		if (c == '\n')
		{
			cx = 0;
			cy += font->GetHeight();
			continue;
		}

		if (nullptr != (pic = font->GetChar(c, CR_UNTRANSLATED, &w, nullptr)))
		{
			auto img = pic->GetImage();
			auto offsets = img->GetOffsets();
			int x = cx - offsets.first;
			int y = cy - offsets.second;
			int ww = img->GetWidth();
			int h = img->GetHeight();

			box.AddToRect(x, y);
			box.AddToRect(x + ww, y + h);
		}
		cx += (w + kerning);
	}

	cx = -box.left;
	cy = -box.top;

	TArray<TexPart> part(strlen(string));

	while (auto c = GetCharFromString(ch))
	{
		if (c == TEXTCOLOR_ESCAPE)
		{
			EColorRange newcolor = V_ParseFontColor(ch, textcolor, textcolor);
			if (newcolor != CR_UNDEFINED)
			{
				trans = font->GetColorTranslation(newcolor);
				textcolor = newcolor;
			}
			continue;
		}

		if (c == '\n')
		{
			cx = 0;
			cy += font->GetHeight();
			continue;
		}

		if (nullptr != (pic = font->GetChar(c, textcolor, &w, nullptr)))
		{
			auto img = pic->GetImage();
			auto offsets = img->GetOffsets();
			int x = cx - offsets.first;
			int y = cy - offsets.second;

			auto &tp = part[part.Reserve(1)];

			tp.OriginX = x;
			tp.OriginY = y;
			tp.Image = img;
			tp.Translation = range;
		}
		cx += (w + kerning);
	}
	FMultiPatchTexture *image = new FMultiPatchTexture(box.width, box.height, part, false, false);
	image->SetOffsets(-box.left, -box.top);
	FImageTexture *tex = new FImageTexture(image, "");
	tex->SetUseType(ETextureType::MiscPatch);
	TexMan.AddTexture(tex);
	return tex;
}
#endif


//==========================================================================
//
// DrawChar
//
// Write a single character using the given font
//
//==========================================================================

// fwd declare
void DrawDynamicFontText(F2DDrawer *drawer, FFont *originalFont, FFont *substitutedFont, int normalcolor, double x,
                         double y, std::u32string utf32String, DrawParms &parms);

void DrawChar(F2DDrawer *drawer, FFont* font, int normalcolor, double x, double y, int character, int tag_first, ...)
{
	if (font == NULL)
		return;

	if (normalcolor >= NumTextColors)
		normalcolor = CR_UNTRANSLATED;

	FGameTexture* pic;
	int dummy;

	if (FFont *const substitutedFont = FFont::GetDynamicSubstitutionForStaticFont(font))
	{
		pic = substitutedFont->GetDynamicFontAtlasTexture();
		DrawParms parms;
		Va_List   tags;
		va_start(tags.list, tag_first);
		bool res = ParseDrawTextureTags(drawer, pic, x, y, tag_first, tags, &parms, DrawTexture_Normal);
		va_end(tags.list);
		if (!res)
		{
			return;
		}
		bool     palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);
		PalEntry color        = 0xffffffff;
		if (!palettetrans)
			parms.TranslationId = substitutedFont->GetColorTranslation((EColorRange)normalcolor, &color);
		parms.color = PalEntry((color.a * parms.color.a) / 255, (color.r * parms.color.r) / 255,
		                       (color.g * parms.color.g) / 255, (color.b * parms.color.b) / 255);
		std::u32string u32str(1, character);
		DrawDynamicFontText(drawer, font, substitutedFont, normalcolor, x, y, u32str, parms);
	}
	else if (font->IsValidDynamicFont())
	{
		pic = font->GetDynamicFontAtlasTexture();
		DrawParms parms;
		Va_List   tags;
		va_start(tags.list, tag_first);
		bool res = ParseDrawTextureTags(drawer, pic, x, y, tag_first, tags, &parms, DrawTexture_Normal);
		va_end(tags.list);
		if (!res)
		{
			return;
		}
		bool     palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);
		PalEntry color        = 0xffffffff;
		if (!palettetrans)
			parms.TranslationId = font->GetColorTranslation((EColorRange)normalcolor, &color);
		parms.color = PalEntry((color.a * parms.color.a) / 255, (color.r * parms.color.r) / 255,
		                       (color.g * parms.color.g) / 255, (color.b * parms.color.b) / 255);
		std::u32string u32str(1, character);
		DrawDynamicFontText(drawer, font, font, normalcolor, x, y, u32str, parms);
	}
	else if (NULL != (pic = font->GetChar(character, normalcolor, &dummy)))
	{
		DrawParms parms;
		Va_List tags;
		va_start(tags.list, tag_first);
		bool res = ParseDrawTextureTags(drawer, pic, x, y, tag_first, tags, &parms, DrawTexture_Normal);
		va_end(tags.list);
		if (!res)
		{
			return;
		}
		bool palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);
		PalEntry color = 0xffffffff;
		if (!palettetrans) parms.TranslationId = font->GetColorTranslation((EColorRange)normalcolor, &color);
		parms.color = PalEntry((color.a * parms.color.a) / 255, (color.r * parms.color.r) / 255, (color.g * parms.color.g) / 255, (color.b * parms.color.b) / 255);
		drawer->AddTexture(pic, parms);
	}
}

void DrawChar(F2DDrawer *drawer,  FFont *font, int normalcolor, double x, double y, int character, VMVa_List &args)
{
	if (font == NULL)
		return;

	if (normalcolor >= NumTextColors)
		normalcolor = CR_UNTRANSLATED;

	FGameTexture *pic;
	int dummy;

	if (FFont *const substitutedFont = FFont::GetDynamicSubstitutionForStaticFont(font))
	{
		pic = substitutedFont->GetDynamicFontAtlasTexture();
		DrawParms parms;
		Va_List   tags;
		uint32_t  tag = ListGetInt(args);
		bool      res = ParseDrawTextureTags(drawer, pic, x, y, tag, args, &parms, DrawTexture_Normal);
		if (!res)
			return;
		bool     palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);
		PalEntry color        = 0xffffffff;
		if (!palettetrans)
			parms.TranslationId = substitutedFont->GetColorTranslation((EColorRange)normalcolor, &color);
		parms.color = PalEntry((color.a * parms.color.a) / 255, (color.r * parms.color.r) / 255,
		                       (color.g * parms.color.g) / 255, (color.b * parms.color.b) / 255);
		std::u32string u32str(1, character);
		DrawDynamicFontText(drawer, font, substitutedFont, normalcolor, x, y, u32str, parms);
	}
	else if (font->IsValidDynamicFont())
	{
		pic = font->GetDynamicFontAtlasTexture();
		DrawParms parms;
		uint32_t  tag = ListGetInt(args);
		bool      res = ParseDrawTextureTags(drawer, pic, x, y, tag, args, &parms, DrawTexture_Normal);
		if (!res)
			return;
		bool     palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);
		PalEntry color        = 0xffffffff;
		if (!palettetrans)
			parms.TranslationId = font->GetColorTranslation((EColorRange)normalcolor, &color);
		parms.color = PalEntry((color.a * parms.color.a) / 255, (color.r * parms.color.r) / 255,
		                       (color.g * parms.color.g) / 255, (color.b * parms.color.b) / 255);
		std::u32string u32str(1, character);
		DrawDynamicFontText(drawer, font, font, normalcolor, x, y, u32str, parms);
	}
	else if (NULL != (pic = font->GetChar(character, normalcolor, &dummy)))
	{
		DrawParms parms;
		uint32_t tag = ListGetInt(args);
		bool res = ParseDrawTextureTags(drawer, pic, x, y, tag, args, &parms, DrawTexture_Normal);
		if (!res) return;
		bool palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);
		PalEntry color = 0xffffffff;
		if (!palettetrans) parms.TranslationId = font->GetColorTranslation((EColorRange)normalcolor, &color);
		parms.color = PalEntry((color.a * parms.color.a) / 255, (color.r * parms.color.r) / 255, (color.g * parms.color.g) / 255, (color.b * parms.color.b) / 255);
		drawer->AddTexture(pic, parms);
	}
}

DEFINE_ACTION_FUNCTION(_Screen, DrawChar)
{
	PARAM_PROLOGUE;
	PARAM_POINTER(font, FFont);
	PARAM_INT(cr);
	PARAM_FLOAT(x);
	PARAM_FLOAT(y);
	PARAM_INT(chr);

	PARAM_VA_POINTER(va_reginfo)	// Get the hidden type information array

	if (!twod->HasBegun2D()) ThrowAbortException(X_OTHER, "Attempt to draw to screen outside a draw function");
	VMVa_List args = { param + 5, 0, numparam - 6, va_reginfo + 5 };
	DrawChar(twod, font, cr, x, y, chr, args);
	return 0;
}

DEFINE_ACTION_FUNCTION(FCanvas, DrawChar)
{
	PARAM_SELF_PROLOGUE(FCanvas);
	PARAM_POINTER(font, FFont);
	PARAM_INT(cr);
	PARAM_FLOAT(x);
	PARAM_FLOAT(y);
	PARAM_INT(chr);

	PARAM_VA_POINTER(va_reginfo)	// Get the hidden type information array

	VMVa_List args = { param + 6, 0, numparam - 7, va_reginfo + 6 };
	DrawChar(&self->Drawer, font, cr, x, y, chr, args);
	self->Tex->NeedUpdate();
	return 0;
}

//==========================================================================
//
// DrawText
//
// Write a string using the given font
//
//==========================================================================

// This is only needed as a dummy. The code using wide strings does not need color control.
EColorRange V_ParseFontColor(const char32_t *&color_value, int normalcolor, int boldcolor) { return CR_UNTRANSLATED; }

//split the strings into substrings based on what glyphs are supported by the target fonts.
//shape each substring separately.
void ParseIntoIntermediateDrawStrings(const std::u32string_view utf32SrcString, const FFont* font, int normalcolor, std::vector<IntermediateDrawString> &outStrings)
{
	outStrings.clear();
	
	auto* currentDrawString = &outStrings.emplace_back(IntermediateDrawString());
	currentDrawString->Font = font;
	bool insideEscapeSequence = false;
	bool insideNamedColorTagSequence = false;
	int currentcolor = V_LogColorFromColorRange((EColorRange)normalcolor);
	int boldcolor = normalcolor ? normalcolor - 1 : NumTextColors - 1;
	bool isInFallback                = false;
	std::u32string colorSubStr;
	for (size_t i =0; i < utf32SrcString.size(); ++i)
	{
		const char32_t& srcChar = utf32SrcString[i];
		if (srcChar == TEXTCOLOR_ESCAPE)
		{
			insideEscapeSequence = true;
			continue;
		}

		if (insideEscapeSequence && !insideNamedColorTagSequence && srcChar != '[')
		{
			if (srcChar == '+')
			{
				int intVal           = FindCVar("msgmidcolor", nullptr)->ToInt();
				currentcolor         = V_LogColorFromColorRange((EColorRange)boldcolor);
				insideEscapeSequence = false;
				continue;
			}
			else if (srcChar == '-')
			{
				currentcolor = V_LogColorFromColorRange((EColorRange)normalcolor);
				insideEscapeSequence = false;
				continue;
			}
			else if (srcChar == '*')
			{
				// use chat color
				int intVal   = FindCVar("msg3color", nullptr)->ToInt();
				currentcolor         = V_LogColorFromColorRange((EColorRange)intVal);
				insideEscapeSequence = false;
				continue;
			}
			else if (srcChar == '!')
			{
				//use team chat color
				int intVal           = FindCVar("msg4color", nullptr)->ToInt();
				currentcolor         = V_LogColorFromColorRange((EColorRange)intVal);
				insideEscapeSequence   = false;
				continue;
			}
			else if (srcChar != '[')
			{
				// each letter a,b,c etc maps to 1,2,3 .. and so on in EColorRange
				EColorRange colorRange = (EColorRange)((int)srcChar - (int)'a');
				currentcolor           = V_LogColorFromColorRange(colorRange);
				insideEscapeSequence   = false;
				continue;
			}
		}
		else if (insideEscapeSequence && srcChar == '[')
		{
			insideNamedColorTagSequence = true;
			continue;
		}
		else if (insideNamedColorTagSequence && srcChar != ']')
		{
			colorSubStr += srcChar;
			continue;
		}
		else if (insideNamedColorTagSequence && srcChar == ']')
		{
			insideEscapeSequence        = false;
			insideNamedColorTagSequence = false;
			std::string utf8ColorSubStr;
			utf8ColorSubStr.resize(
				simdutf::utf8_length_from_utf32(std::span<const char32_t>(colorSubStr.cbegin(), colorSubStr.cend())));
			std::ignore = simdutf::convert_utf32_to_utf8(colorSubStr.data(), colorSubStr.size(), utf8ColorSubStr.data());
			EColorRange newcolor        = V_FindFontColor(FName(utf8ColorSubStr.data()));
			colorSubStr.clear();
			if (newcolor != CR_UNDEFINED)
			{
				currentcolor = V_LogColorFromColorRange(newcolor);
				continue;
			}
			
			continue;
		}
		else if (insideEscapeSequence && srcChar != TEXTCOLOR_ESCAPE && srcChar != '[')
		{
			insideEscapeSequence        = false;
			insideNamedColorTagSequence = false;
		}
		else if (insideEscapeSequence)
		{
			continue;
		}
		//is this codepoint supported by the target font? If no, split
		//TODO: if we were writing to fallback and we encounter chars we can render with the desired font again,
		//go back to writing with the desired font
		if (!font->CanPrint(srcChar) && !isInFallback)
		{
			currentDrawString = &outStrings.emplace_back(IntermediateDrawString());
			currentDrawString->Font = font->GetDynamicFontFallbackForChar32(srcChar);
			isInFallback            = true;
			assert(currentDrawString->Font);
		}
		else if (isInFallback && font->CanPrint(srcChar))
		{
			currentDrawString       = &outStrings.emplace_back(IntermediateDrawString());
			currentDrawString->Font = font;
			isInFallback            = false;
			assert(currentDrawString->Font);
		}
		currentDrawString->StringUTF32 += srcChar;
		currentDrawString->Codepoints.push_back(srcChar);
		currentDrawString->Colors.push_back(currentcolor);
	}

	for (auto &s : outStrings)
	{
		auto res = s.Font->GetDynamicTextShaper()->ShapeUnicode(
			std::span<const uint32_t>(s.Codepoints.begin(), s.Codepoints.end()));
		s.TrexGlyphs = res;
	}
}

void DrawDynamicFontText(F2DDrawer *drawer, FFont* originalFont, FFont* substitutedFont, int normalcolor, double x, double y,
                         std::u32string utf32String, DrawParms &parms)
{
	auto                                font = substitutedFont;
	std::vector<IntermediateDrawString> DrawStrings;
	ParseIntoIntermediateDrawStrings(utf32String, font, normalcolor, DrawStrings);

	assert(originalFont == substitutedFont || (originalFont && substitutedFont->IsValidDynamicFont()));

	double                 cursorx             = x;
	double                 cursory             = y;
	double                 scalex              = parms.scalex;
	double                 scaley              = parms.scaley;
	constexpr FRenderStyle trexTextRenderStyle = {{ STYLEOP_Add, STYLEALPHA_Src, STYLEALPHA_InvSrc, STYLEF_RedIsAlpha }};

	for (auto &s : DrawStrings) 
	{
		DrawParms           atlasFragmentDrawParms = parms;

		FGameTexture *const atlasTexture = s.Font->GetDynamicFontAtlasTexture();
		const Trex::Atlas  &atlas        = *s.Font->GetDynamicFontAtlas();
		Trex::TextShaper   &shaper       = *s.Font->GetDynamicTextShaper();

		const bool          autoScale              = true;
		const double originalFontHeightInPixels = originalFont->GetHeight();
		const double fontHeightInPixels = substitutedFont->GetHeight();
		
		const double        scaleAdjust =  autoScale? fontHeightInPixels / originalFontHeightInPixels : 1.0;
		const double        shrinkScale            = s.Font->GetInvSupersampleScale(); 
		
		scalex                                     = atlasFragmentDrawParms.scalex * atlasFragmentDrawParms.patchscalex;
		scaley                                     = atlasFragmentDrawParms.scaley * atlasFragmentDrawParms.patchscaley;

		const double finalRescale = shrinkScale / scaleAdjust;

		for (size_t i = 0; i < s.TrexGlyphs.size(); ++i)
		{
			const Trex::ShapedGlyph &g            = s.TrexGlyphs[i];
			const double             cx = (cursorx + (g.xOffset * finalRescale*scalex) + (g.info.bearingX*finalRescale*scalex));
			double                   cy = (cursory - (g.yOffset * finalRescale *scaley) - (g.info.bearingY*finalRescale*scaley));

			//classic doom fonts don't really have descenders or ascenders. As a result, let's nudge the
			//vertical coords up by the descender to better match the intent of how they were placed.
			cy += s.Font->GetDynamicFontAtlas()->GetFont()->GetMetrics().ascender * finalRescale;
			int descender = s.Font->GetDynamicFontAtlas()->GetFont()->GetMetrics().descender;
			cy += s.Font->GetDynamicFontAtlas()->GetFont()->GetMetrics().descender * finalRescale;

			const double srcx = (double)g.info.x / (double)atlasTexture->GetDisplayWidth();
			const double srcy = (double)g.info.y / (double)atlasTexture->GetDisplayHeight();
			const double srcw = (double)g.info.width / (double)atlasTexture->GetDisplayWidth();
			const double srch = (double)g.info.height / (double)atlasTexture->GetDisplayHeight();
			SetTextureParmsSubrect(drawer, &atlasFragmentDrawParms, atlasTexture, cx, cy, srcx, srcy, srcw, srch);

			atlasFragmentDrawParms.style = trexTextRenderStyle;
			atlasFragmentDrawParms.destwidth *= finalRescale;
			atlasFragmentDrawParms.destheight *= finalRescale;
			atlasFragmentDrawParms.color   = s.Colors[i];
			atlasFragmentDrawParms.color.a = 255;

			// TODO: cvar
			const bool drawDropShadow = substitutedFont != SymbolsFont;
			if (drawDropShadow)
			{
				DrawParms shadowAtlasFragmentDrawParms = atlasFragmentDrawParms;
				shadowAtlasFragmentDrawParms.x += 1.5 * scalex;
				shadowAtlasFragmentDrawParms.y += 1.5 * scaley;
				shadowAtlasFragmentDrawParms.color    = MAKEARGB(255, 11, 11, 11);
				const FRenderStyle &shadowRenderStyle = LegacyRenderStyles[10];
				shadowAtlasFragmentDrawParms.style    = shadowRenderStyle;
				drawer->AddTexture(atlasTexture, shadowAtlasFragmentDrawParms);
			}

			drawer->AddTexture(atlasTexture, atlasFragmentDrawParms);
			cursorx += (g.xAdvance) * scalex * finalRescale;
			cursory += (g.yAdvance) * scaley * finalRescale;
		}
	}
}

template <typename chartype>
void DrawStaticFontText(F2DDrawer *drawer, FFont *font, int normalcolor, double x, double y, const chartype *string,
                        DrawParms &parms)
{
	int             w;
	const chartype *ch;
	int             c;
	double          cx;
	double          cy;
	int             boldcolor;
	FTranslationID  trans = INVALID_TRANSLATION;
	int             kerning;
	FGameTexture   *pic;

	double scalex = parms.scalex * parms.patchscalex;
	double scaley = parms.scaley * parms.patchscaley;

	if (parms.celly == 0)
		parms.celly = font->GetHeight() + 1;
	parms.celly = int(parms.celly * scaley);

	bool palettetrans = (normalcolor == CR_NATIVEPAL && parms.TranslationId != NO_TRANSLATION);

	if (normalcolor >= NumTextColors)
		normalcolor = CR_UNTRANSLATED;
	boldcolor = normalcolor ? normalcolor - 1 : NumTextColors - 1;

	PalEntry colorparm = parms.color;
	PalEntry color     = 0xffffffff;
	trans       = palettetrans ? INVALID_TRANSLATION : font->GetColorTranslation((EColorRange)normalcolor, &color);
	parms.color = PalEntry(colorparm.a, (color.r * colorparm.r) / 255, (color.g * colorparm.g) / 255,
	                       (color.b * colorparm.b) / 255);

	kerning = font->GetDefaultKerning();

	ch = string;
	cx = x;
	cy = y;

	if (parms.monospace == EMonospacing::CellCenter)
		cx += parms.spacing / 2;
	else if (parms.monospace == EMonospacing::CellRight)
		cx += parms.spacing;

	auto currentcolor = normalcolor;
	while (ch - string < parms.maxstrlen)
	{
		c = GetCharFromString(ch);
		if (!c)
			break;

		if (c == TEXTCOLOR_ESCAPE)
		{
			EColorRange newcolor = V_ParseFontColor(ch, normalcolor, boldcolor);
			if (newcolor != CR_UNDEFINED)
			{
				trans        = font->GetColorTranslation(newcolor, &color);
				parms.color  = PalEntry(colorparm.a, (color.r * colorparm.r) / 255, (color.g * colorparm.g) / 255,
				                        (color.b * colorparm.b) / 255);
				currentcolor = newcolor;
			}
			continue;
		}

		if (c == '\n')
		{
			cx = x;
			cy += parms.celly;
			continue;
		}

		if (NULL != (pic = font->GetChar(c, currentcolor, &w)))
		{
			// if palette translation is used, font colors will be ignored.
			if (!palettetrans)
				parms.TranslationId = trans;
			SetTextureParms(drawer, &parms, pic, cx, cy);
			if (parms.cellx)
			{
				w                = parms.cellx;
				parms.destwidth  = parms.cellx;
				parms.destheight = parms.celly;
			}
			if (parms.monospace == EMonospacing::CellLeft)
				parms.left = 0;
			else if (parms.monospace == EMonospacing::CellCenter)
				parms.left = w / 2.;
			else if (parms.monospace == EMonospacing::CellRight)
				parms.left = w;

			drawer->AddTexture(pic, parms);
		}
		if (parms.monospace == EMonospacing::Off)
		{
			cx += (w + kerning + parms.spacing) * scalex;
		}
		else
		{
			cx += (parms.spacing) * scalex;
		}
	}
}

template<class chartype>
std::u32string ConvertStringToUTF32(const chartype *string)
{
	// convert string to utf32 for straightforward and debuggable string parsing.
	std::u32string utf32String;

	if constexpr (std::is_same_v<chartype, uint8_t> || std::is_same_v<chartype, char> ||
	              std::is_same_v<chartype, char8_t>)
	{
		utf32String.resize(
			simdutf::utf32_length_from_utf8((const char *)string, std::char_traits<chartype>::length(string)), '\0');
		std::ignore = simdutf::convert_utf8_to_utf32((const char *)string, std::char_traits<chartype>::length(string),
		                               utf32String.data());
	}
	else if constexpr (std::is_same_v<chartype, char16_t>)
	{
		utf32String.resize(
			simdutf::utf32_length_from_utf16((const char16_t *)string, std::char_traits<chartype>::length(string)),
			'\0');
		simdutf::convert_utf16_to_utf32(string, std::char_traits<chartype>::length(string), utf32String);
	}
	else if constexpr (std::is_same_v<chartype, char32_t>)
	{
		utf32String = string;
	}
	assert(simdutf::validate_utf32(utf32String.c_str(), utf32String.length()));
	return utf32String;
}

template<class chartype>
void DrawTextCommon(F2DDrawer *drawer, FFont *font, int normalcolor, double x, double y, const chartype *string, DrawParms &parms)
{
	if (font->IsValidDynamicFont())
	{
		auto utf32String = ConvertStringToUTF32(string);
		DrawDynamicFontText(drawer, font, font, normalcolor, x, y, utf32String, parms);
	}
	else if (FFont* const substitutedFont = FFont::GetDynamicSubstitutionForStaticFont(font))
	{
		auto utf32String = ConvertStringToUTF32(string);
		DrawDynamicFontText(drawer, font, substitutedFont, normalcolor, x, y, utf32String, parms);
	}
	else
	{
		DrawStaticFontText<chartype>(drawer, font, normalcolor, x, y, string, parms);
	}
}

// For now the 'drawer' parameter is a placeholder - this should be the way to handle it later to allow different drawers.
void DrawText(F2DDrawer *drawer, FFont* font, int normalcolor, double x, double y, const char* string, int tag_first, ...)
{
	Va_List tags;
	DrawParms parms;

	if (font == NULL || string == NULL)
		return;

	va_start(tags.list, tag_first);
	bool res = ParseDrawTextureTags(drawer, nullptr, 0, 0, tag_first, tags, &parms, DrawTexture_Text);
	va_end(tags.list);
	if (!res)
	{
		return;
	}

	const char *txt = (parms.localize && string[0] == '$') ? GStrings.GetString(string + 1) : string;
	DrawTextCommon<uint8_t>(drawer, font, normalcolor, x, y, (const uint8_t*)string, parms);
}

void DrawText(F2DDrawer* drawer, FFont* font, int normalcolor, double x, double y, const FString& string, int tag_first, ...)
{
	Va_List tags;
	DrawParms parms;

	if (font == NULL || string.IsEmpty())
	{
		return;
	}

	va_start(tags.list, tag_first);
	bool res = ParseDrawTextureTags(drawer, nullptr, 0, 0, tag_first, tags, &parms, DrawTexture_Text);
	va_end(tags.list);
	if (!res)
	{
		return;
	}
	//const char* txt = (parms.localize && string[0] == '$') ? GStrings.GetString(&string[1]) : string;
	DrawTextCommon(drawer, font, normalcolor, x, y, (const uint8_t*)string.GetChars(), parms);
}

void DrawText(F2DDrawer *drawer, FFont* font, int normalcolor, double x, double y, const char32_t* string, int tag_first, ...)
{
	Va_List tags;
	DrawParms parms;

	if (font == NULL || string == NULL)
		return;

	va_start(tags.list, tag_first);
	bool res = ParseDrawTextureTags(drawer, nullptr, 0, 0, tag_first, tags, &parms, DrawTexture_Text);
	va_end(tags.list);
	if (!res)
	{
		return;
	}
	// [Gutawer] right now nothing needs the char32_t version to have localisation support, and i don't know how to do it
	assert(parms.localize == false);
	DrawTextCommon(drawer, font, normalcolor, x, y, string, parms);
}


void DrawText(F2DDrawer *drawer, FFont *font, int normalcolor, double x, double y, const FString& string, VMVa_List &args)
{
	DrawParms parms;

	if (font == NULL)
		return;

	uint32_t tag = ListGetInt(args);
	bool res = ParseDrawTextureTags(drawer, nullptr, 0, 0, tag, args, &parms, DrawTexture_Text, ~0u, 0.0, true);
	if (!res)
	{
		return;
	}
	const char *txt = (parms.localize && string.Len() >= 2 && string[0] == '$') ? GStrings.GetString(string.GetChars() + 1) : string.GetChars();

	DrawTextCommon(drawer, font, normalcolor, x, y, (uint8_t*)txt, parms);
}

DEFINE_ACTION_FUNCTION(_Screen, DrawText)
{
	PARAM_PROLOGUE;
	PARAM_POINTER_NOT_NULL(font, FFont);
	PARAM_INT(cr);
	PARAM_FLOAT(x);
	PARAM_FLOAT(y);
	PARAM_STRING(chr);

	PARAM_VA_POINTER(va_reginfo)	// Get the hidden type information array

	if (!twod->HasBegun2D()) ThrowAbortException(X_OTHER, "Attempt to draw to screen outside a draw function");
	VMVa_List args = { param + 5, 0, numparam - 6, va_reginfo + 5 };
	DrawText(twod, font, cr, x, y, chr, args);
	return 0;
}


DEFINE_ACTION_FUNCTION(FCanvas, DrawText)
{
	PARAM_SELF_PROLOGUE(FCanvas);
	PARAM_POINTER_NOT_NULL(font, FFont);
	PARAM_INT(cr);
	PARAM_FLOAT(x);
	PARAM_FLOAT(y);
	PARAM_STRING(chr);

	PARAM_VA_POINTER(va_reginfo)	// Get the hidden type information array

	VMVa_List args = { param + 6, 0, numparam - 7, va_reginfo + 6 };
	DrawText(&self->Drawer, font, cr, x, y, chr, args);
	self->Tex->NeedUpdate();
	return 0;
}
