/*
** banner.cpp
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2025-2026 UZDoom Maintainers and Contributors
**
** SPDX-License-Identifier: GPL-3.0-or-later
**
**---------------------------------------------------------------------------
**
*/

#include "banner.h"
#include "../const.h"

#include "printf.h"

#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QLinearGradient>
#include <QPainter>
#include <QPalette>
#include <QPen>
#include <QRandomGenerator>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace
{
	struct StripeDef
	{
		int weight;
		const char* hex;
	};

	struct FlagStripe
	{
		int weight = 1;
		QColor color;
	};

	enum class BannerFillStyle
	{
		Stripes,
		Solid,
		Gradient,
	};

	// Procedural shapes for building flags component-wise on HiDPI screens.
	enum class FlagShapeKind
	{
		HoistChevron,
		HoistTriangle,
		Ring,
	};

	struct FlagShapeDef
	{
		FlagShapeKind kind = FlagShapeKind::HoistChevron;
		const char* hex = "#000000";
		float xInH = 0.0f;
		float cyRatio = 0.5f;
		float radiusInH = 0.0f;
		float strokeInH = 0.0f;
	};

	struct FlagShape
	{
		FlagShapeKind kind = FlagShapeKind::HoistChevron;
		QColor color;
		float xInH = 0.0f;
		float cyRatio = 0.5f;
		float radiusInH = 0.0f;
		float strokeInH = 0.0f;
	};

	constexpr FlagShapeDef hoistChevron(const char* hex, float tipXInH)
	{
		return { FlagShapeKind::HoistChevron, hex, tipXInH, 0.5f, 0.0f, 0.0f };
	}

	constexpr FlagShapeDef hoistTriangle(const char* hex, float tipXInH)
	{
		return { FlagShapeKind::HoistTriangle, hex, tipXInH, 0.5f, 0.0f, 0.0f };
	}

	constexpr FlagShapeDef flagRing(const char* hex, float cxInH, float cyRatio, float radiusInH, float strokeInH)
	{
		return { FlagShapeKind::Ring, hex, cxInH, cyRatio, radiusInH, strokeInH };
	}

	struct SolidDef
	{
		const char* id;
		const char* label;
		const char* hex;
	};

	struct GradientDef
	{
		const char* id;
		const char* label;
		std::initializer_list<const char*> stops;
	};

	struct FlagDef
	{
		const char* id;
		const char* label;
		std::initializer_list<StripeDef> stripes;
		std::initializer_list<FlagShapeDef> shapes;
	};

	const SolidDef kUnicolorBanners[] = {
		{ "color:crimson",  "Crimson",  "#9E1B1B" },
		{ "color:rust",     "Rust",     "#A63A14" },
		{ "color:amber",    "Amber",    "#C47A12" },
		{ "color:olive",    "Olive",    "#355E2B" },
		{ "color:teal",     "Teal",     "#16697A" },
		{ "color:cobalt",   "Cobalt",   "#1E4D8C" },
		{ "color:indigo",   "Indigo",   "#3F2E7E" },
		{ "color:plum",     "Plum",     "#6B2D5C" },
		{ "color:slate",    "Slate",    "#364152" },
		{ "color:charcoal", "Charcoal", "#1E2126" },
		{ "color:silver",   "Silver",   "#C8CFD8" },
	};

	const GradientDef kGradientBanners[] = {
		{ "gradient:hellfire",  "Hellfire",  { "#3B0A0A", "#B81D13", "#F27D16" } },
		{ "gradient:cyber",     "Cyber",     { "#0F172A", "#1D4ED8", "#06B6D4" } },
		{ "gradient:synthwave", "Synthwave", { "#2B0F54", "#B8298B", "#FF6B6B" } },
		{ "gradient:toxic",     "Toxic",     { "#0B2418", "#1E7A3A", "#84CC16" } },
		{ "gradient:ocean",     "Ocean",     { "#0B1F3A", "#0E6BA8", "#48CAE4" } },
		{ "gradient:sunset",    "Sunset",    { "#4A154B", "#D94E4E", "#F5AF19" } },
		{ "gradient:amethyst",  "Amethyst",  { "#1E1238", "#6D28D9", "#C084FC" } },
		{ "gradient:obsidian",  "Obsidian",  { "#121418", "#2B323C", "#4B5563" } },
		{ "gradient:aurora",    "Aurora",    { "#0D2B3E", "#148F77", "#6C5CE7" } },
		{ "gradient:gold",      "Gold",      { "#3D2506", "#B7791F", "#F6E05E" } },
	};

	const FlagDef kPrideFlags[] = {
		{ "aceflux",      "Aceflux",      { {1, "#C62253"}, {1, "#C12678"}, {1, "#C0279A"}, {1, "#A928AC"}, {1, "#8C26AE"} }, {} },
		{ "agender",      "Agender",      { {1, "#000000"}, {1, "#BCC4C7"}, {1, "#FFFFFF"}, {1, "#B7F684"}, {1, "#FFFFFF"}, {1, "#BCC4C7"}, {1, "#000000"} }, {} },
		{ "aroace",       "Aroace",       { {1, "#E28C00"}, {1, "#ECCD00"}, {1, "#FFFFFF"}, {1, "#62AEDC"}, {1, "#203856"} }, {} },
		{ "aroflux",      "Aroflux",      { {1, "#E7516A"}, {1, "#D86D65"}, {1, "#B7A55D"}, {1, "#A3C95A"}, {1, "#92E454"} }, {} },
		{ "aromantic",    "Aromantic",    { {1, "#3DA542"}, {1, "#A7D379"}, {1, "#FFFFFF"}, {1, "#A9A9A9"}, {1, "#000000"} }, {} },
		{ "asexual",      "Asexual",      { {1, "#000000"}, {1, "#A3A3A3"}, {1, "#FFFFFF"}, {1, "#800080"} }, {} },
		{ "bear",         "Bear",         { {1, "#613704"}, {1, "#D46300"}, {1, "#FDDC62"}, {1, "#FDE5B7"}, {1, "#FFFFFF"}, {1, "#545454"}, {1, "#000000"} }, {} },
		{ "bisexual",     "Bisexual",     { {2, "#D60270"}, {1, "#9B4F96"}, {2, "#0038A8"} }, {} },
		{ "demiromantic", "Demiromantic", { {2, "#FFFFFF"}, {1, "#3DA542"}, {2, "#D2D2D2"} }, {
			hoistTriangle("#000000", 0.62f)
		} },
		{ "demisexual",   "Demisexual",   { {2, "#FFFFFF"}, {1, "#6E0070"}, {2, "#D2D2D2"} }, {
			hoistTriangle("#000000", 0.62f)
		} },
		{ "diversity",    "Diversity",    { {1, "#CD66FF"}, {1, "#FF6599"}, {1, "#FF0000"}, {1, "#FF9900"}, {1, "#FFFF01"}, {1, "#009A00"}, {1, "#0099CB"}, {1, "#330099"}, {1, "#990099"} }, {} },
		{ "gay",          "Gay",          { {1, "#078D70"}, {1, "#26CEAA"}, {1, "#98E8C1"}, {1, "#FFFFFF"}, {1, "#7BADE2"}, {1, "#5049CC"}, {1, "#3D1A78"} }, {} },
		{ "genderfluid",  "Genderfluid",  { {1, "#FF76A4"}, {1, "#FFFFFF"}, {1, "#C011D7"}, {1, "#000000"}, {1, "#2F3CBE"} }, {} },
		{ "genderqueer",  "Genderqueer",  { {1, "#B57EDC"}, {1, "#FFFFFF"}, {1, "#4A8123"} }, {} },
		{ "intersex",     "Intersex",     { {1, "#FFD800"} }, {
			flagRing("#7902AA", -1.0f, 0.5f, 0.28f, 0.085f)
		} },
		{ "lesbian",      "Lesbian",      { {1, "#D52D00"}, {1, "#EF7627"}, {1, "#FF9A56"}, {1, "#FFFFFF"}, {1, "#D162A4"}, {1, "#B55690"}, {1, "#A30262"} }, {} },
		{ "nonbinary",    "Non-binary",   { {1, "#FCF434"}, {1, "#FFFFFF"}, {1, "#9C59D1"}, {1, "#2C2C2C"} }, {} },
		{ "omnisexual",   "Omnisexual",   { {1, "#FE9ACE"}, {1, "#FF53BF"}, {1, "#200044"}, {1, "#6760FE"}, {1, "#8EA6FF"} }, {} },
		{ "pansexual",    "Pansexual",    { {1, "#FF218C"}, {1, "#FFD800"}, {1, "#21B1FF"} }, {} },
		{ "philadelphia", "Philadelphia", { {1, "#000000"}, {1, "#784F17"}, {1, "#D12229"}, {1, "#F68A1E"}, {1, "#FDE01A"}, {1, "#007940"}, {1, "#24408E"}, {1, "#732982"} }, {} },
		{ "polysexual",   "Polysexual",   { {1, "#F714BA"}, {1, "#01D66A"}, {1, "#1594F6"} }, {} },
		{ "progress",     "Progress",     { {1, "#E40303"}, {1, "#FF8C00"}, {1, "#FFED00"}, {1, "#008026"}, {1, "#004CFF"}, {1, "#732982"} }, {
			hoistChevron("#000000", 1.06f),
			hoistChevron("#613915", 0.92f),
			hoistChevron("#74D7EE", 0.78f),
			hoistChevron("#FFAFC8", 0.64f),
			hoistChevron("#FFFFFF", 0.50f),
		} },
		{ "queer",        "Queer",        { {1, "#000000"}, {1, "#99D9EA"}, {1, "#00A2E8"}, {1, "#B5E61D"}, {1, "#FFFFFF"}, {1, "#FFC90E"}, {1, "#FD6666"}, {1, "#FFAEC9"}, {1, "#000000"} }, {} },
		{ "rainbow",      "Rainbow",      { {1, "#E40303"}, {1, "#FF8C00"}, {1, "#FFED00"}, {1, "#008026"}, {1, "#004CFF"}, {1, "#732982"} }, {} },
		{ "transgender",  "Transgender",  { {1, "#5BCEFA"}, {1, "#F5A9B8"}, {1, "#FFFFFF"}, {1, "#F5A9B8"}, {1, "#5BCEFA"} }, {} },
		{ "unity",        "Unity",        { {1, "#E40303"}, {1, "#FF8C00"}, {1, "#FFED00"}, {1, "#008026"}, {1, "#004CFF"}, {1, "#732982"} }, {
			hoistChevron("#000000", 1.20f),
			hoistChevron("#613915", 1.06f),
			hoistChevron("#74D7EE", 0.92f),
			hoistChevron("#FFAFC8", 0.78f),
			hoistChevron("#FFFFFF", 0.64f),
			hoistChevron("#FFD800", 0.50f),
			flagRing("#7902AA", 0.207f, 0.5f, 0.125f, 0.042f),
		} },
	};

	bool parseHexColorToken(QString token, QColor& out)
	{
		token = token.trimmed();
		if (token.startsWith(QLatin1Char('#')))
			token.remove(0, 1);
		if (token.size() != 6)
			return false;
		bool ok = false;
		const uint32_t val = token.toUInt(&ok, 16);
		if (!ok || val > 0xFFFFFFu)
			return false;
		out = QColor((val >> 16) & 0xFF, (val >> 8) & 0xFF, val & 0xFF);
		return true;
	}

	const QSet<QString>& supportedBannerImageExtensions()
	{
		static const QSet<QString> exts = []() {
			QSet<QString> set = {
				QStringLiteral("png"), QStringLiteral("jpg"), QStringLiteral("jpeg"),
				QStringLiteral("webp"), QStringLiteral("bmp"), QStringLiteral("gif"),
				QStringLiteral("svg"), QStringLiteral("tif"), QStringLiteral("tiff"),
				QStringLiteral("ico"), QStringLiteral("avif"), QStringLiteral("tga")
			};
			for (const QByteArray& fmt : QImageReader::supportedImageFormats())
			{
				const QString ext = QString::fromLatin1(fmt).trimmed().toLower();
				if (!ext.isEmpty())
					set.insert(ext);
			}
			return set;
		}();
		return exts;
	}

	QPixmap cropAndScaleToFill(const QImage& src, const QSize& targetPhys, qreal dpr)
	{
		const int srcW = src.width();
		const int srcH = src.height();
		if (srcW <= 0 || srcH <= 0 || targetPhys.width() <= 0 || targetPhys.height() <= 0)
			return {};

		const double dstAspect = static_cast<double>(targetPhys.width()) / static_cast<double>(targetPhys.height());
		const double srcAspect = static_cast<double>(srcW) / static_cast<double>(srcH);

		int cropX = 0, cropY = 0, cropW = srcW, cropH = srcH;
		if (srcAspect > dstAspect)
		{
			cropW = std::clamp(static_cast<int>(std::round(srcH * dstAspect)), 1, srcW);
			cropX = (srcW - cropW) / 2;
		}
		else if (srcAspect < dstAspect)
		{
			cropH = std::clamp(static_cast<int>(std::round(srcW / dstAspect)), 1, srcH);
			cropY = (srcH - cropH) / 2;
		}

		const QImage cropped = (cropX == 0 && cropY == 0 && cropW == srcW && cropH == srcH)
			? src
			: src.copy(cropX, cropY, cropW, cropH);

		const QImage scaled = (cropped.size() == targetPhys)
			? cropped
			: cropped.scaled(targetPhys, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);

		QPixmap pm = QPixmap::fromImage(scaled);
		pm.setDevicePixelRatio(dpr);
		return pm;
	}
}

struct LauncherBannerWidget::FlagSpec
{
	BannerFillStyle fillStyle = BannerFillStyle::Stripes;
	std::vector<FlagStripe> stripes;
	std::vector<FlagShape> shapes;

	bool isEmpty() const { return stripes.empty() && shapes.empty(); }
	bool usesCenterVeil() const { return fillStyle == BannerFillStyle::Stripes; }

	QColor centerColor() const
	{
		if (stripes.empty())
			return {};
		if (stripes.size() == 1)
			return stripes[0].color;
		return stripes[stripes.size() / 2].color;
	}

	static FlagSpec resolve(const std::string& rawId)
	{
		const QString id = QString::fromStdString(rawId).trimmed().toLower();
		if (id.isEmpty())
			return {};

		if (id.startsWith(QStringLiteral("color:")))
		{
			FlagSpec spec;
			spec.fillStyle = BannerFillStyle::Solid;
			for (const auto& solid : kUnicolorBanners)
			{
				if (id == QLatin1String(solid.id))
				{
					spec.stripes.push_back(FlagStripe{ 1, QColor(QLatin1String(solid.hex)) });
					return spec;
				}
			}
			QColor custom;
			if (parseHexColorToken(id.mid(6), custom))
			{
				spec.stripes.push_back(FlagStripe{ 1, custom });
				return spec;
			}
			Printf("Unknown banner color '%s'\n", id.toUtf8().constData());
			return {};
		}

		if (id.startsWith(QStringLiteral("gradient:")))
		{
			FlagSpec spec;
			spec.fillStyle = BannerFillStyle::Gradient;
			for (const auto& grad : kGradientBanners)
			{
				if (id == QLatin1String(grad.id))
				{
					spec.stripes.reserve(grad.stops.size());
					for (const char* hex : grad.stops)
						spec.stripes.push_back(FlagStripe{ 1, QColor(QLatin1String(hex)) });
					return spec;
				}
			}
			const QStringList parts = id.mid(9).split(',', Qt::KeepEmptyParts);
			for (const QString& part : parts)
			{
				QColor c;
				if (!parseHexColorToken(part, c))
				{
					spec.stripes.clear();
					break;
				}
				spec.stripes.push_back(FlagStripe{ 1, c });
			}
			if (spec.isEmpty())
				Printf("Unknown banner gradient '%s'\n", id.toUtf8().constData());
			return spec;
		}

		const size_t flagCount = std::size(kPrideFlags);
		size_t chosen = flagCount;
		if (id == QStringLiteral("random") || id == QStringLiteral("list"))
		{
			chosen = static_cast<size_t>(QRandomGenerator::global()->bounded(static_cast<quint32>(flagCount)));
			if (id == QStringLiteral("list"))
			{
				QString avail = QStringLiteral("Available flag colors: random");
				for (const auto& f : kPrideFlags)
					avail += QStringLiteral(", ") + QLatin1String(f.id);
				avail += QStringLiteral("\nSelecting: ") + QLatin1String(kPrideFlags[chosen].id);
				Printf("%s\nOpen an issue on our github if your flag is missing\n", avail.toUtf8().constData());
			}
		}
		else
		{
			for (size_t i = 0; i < flagCount; ++i)
			{
				if (id == QLatin1String(kPrideFlags[i].id))
				{
					chosen = i;
					break;
				}
			}
		}

		FlagSpec spec;
		if (chosen < flagCount)
		{
			const FlagDef& def = kPrideFlags[chosen];
			spec.stripes.reserve(def.stripes.size());
			for (const auto& s : def.stripes)
				spec.stripes.push_back(FlagStripe{ std::max(1, s.weight), QColor(QLatin1String(s.hex)) });

			spec.shapes.reserve(def.shapes.size());
			for (const auto& sh : def.shapes)
			{
				spec.shapes.push_back(FlagShape{
					sh.kind,
					QColor(QLatin1String(sh.hex)),
					sh.xInH,
					sh.cyRatio,
					sh.radiusInH,
					sh.strokeInH
				});
			}
			return spec;
		}

		const QStringList parts = id.split(',', Qt::KeepEmptyParts);
		for (const QString& part : parts)
		{
			QColor c;
			if (!parseHexColorToken(part, c))
			{
				spec.stripes.clear();
				break;
			}
			spec.stripes.push_back(FlagStripe{ 1, c });
		}
		if (spec.isEmpty())
			Printf("Unknown flag '%s'\n", id.toUtf8().constData());
		return spec;
	}

	void paint(QPainter& p, int W, int H, int logoX, int logoW) const
	{
		if (fillStyle == BannerFillStyle::Solid)
		{
			if (!stripes.empty())
				p.fillRect(0, 0, W, H, stripes[0].color);
			return;
		}

		if (fillStyle == BannerFillStyle::Gradient)
		{
			if (stripes.empty())
				return;
			if (stripes.size() == 1)
			{
				p.fillRect(0, 0, W, H, stripes[0].color);
				return;
			}
			QLinearGradient grad(0.0, 0.0, static_cast<qreal>(W), static_cast<qreal>(H) * 0.35);
			const size_t n = stripes.size();
			for (size_t i = 0; i < n; ++i)
				grad.setColorAt(static_cast<qreal>(i) / static_cast<qreal>(n - 1), stripes[i].color);
			p.fillRect(0, 0, W, H, grad);
			return;
		}

		if (!stripes.empty())
		{
			int totalWeight = 0;
			for (const FlagStripe& s : stripes)
				totalWeight += std::max(1, s.weight);
			int accum = 0;
			for (const FlagStripe& s : stripes)
			{
				const int w = std::max(1, s.weight);
				const int y0 = static_cast<int>(std::floor(static_cast<double>(H) * accum / totalWeight));
				accum += w;
				const int y1 = static_cast<int>(std::ceil(static_cast<double>(H) * accum / totalWeight));
				p.fillRect(0, y0, W, std::max(1, y1 - y0), s.color);
			}
		}

		if (shapes.empty())
			return;

		p.save();
		p.setRenderHint(QPainter::Antialiasing, true);
		const qreal hF = static_cast<qreal>(H);
		const qreal halfH = hF * 0.5;

		for (const FlagShape& shape : shapes)
		{
			switch (shape.kind)
			{
			case FlagShapeKind::HoistChevron:
			{
				const qreal tipX = static_cast<qreal>(shape.xInH) * hF;
				const qreal edgeX = tipX - halfH;
				p.setPen(Qt::NoPen);
				p.setBrush(shape.color);
				if (edgeX > 0.0)
				{
					const QPointF pts[5] = {
						{ 0.0, 0.0 },
						{ edgeX, 0.0 },
						{ tipX, halfH },
						{ edgeX, hF },
						{ 0.0, hF }
					};
					p.drawPolygon(pts, 5);
				}
				else
				{
					const QPointF pts[3] = {
						{ 0.0, halfH - tipX },
						{ tipX, halfH },
						{ 0.0, halfH + tipX }
					};
					p.drawPolygon(pts, 3);
				}
				break;
			}
			case FlagShapeKind::HoistTriangle:
			{
				const qreal tipX = static_cast<qreal>(shape.xInH) * hF;
				const QPointF pts[3] = {
					{ 0.0, 0.0 },
					{ tipX, halfH },
					{ 0.0, hF }
				};
				p.setPen(Qt::NoPen);
				p.setBrush(shape.color);
				p.drawPolygon(pts, 3);
				break;
			}
			case FlagShapeKind::Ring:
			{
				const qreal radius = static_cast<qreal>(shape.radiusInH) * hF;
				const qreal strokeW = std::max<qreal>(1.0, static_cast<qreal>(shape.strokeInH) * hF);
				const qreal cy = static_cast<qreal>(shape.cyRatio) * hF;
				qreal cx = static_cast<qreal>(shape.xInH) * hF;
				if (shape.xInH < 0.0f)
				{
					const qreal outerR = radius + strokeW * 0.5;
					cx = (logoW > 0 && static_cast<qreal>(logoX) >= outerR * 2.0 + 8.0)
						? static_cast<qreal>(logoX) * 0.5
						: static_cast<qreal>(W) * 0.5;
				}
				p.setPen(QPen(shape.color, strokeW, Qt::SolidLine, Qt::FlatCap));
				p.setBrush(Qt::NoBrush);
				p.drawEllipse(QPointF(cx, cy), radius, radius);
				break;
			}
			}
		}
		p.restore();
	}
};

const std::vector<BannerPresetEntry>& getBuiltInUnicolorBanners()
{
	static const std::vector<BannerPresetEntry> entries = []() {
		std::vector<BannerPresetEntry> v;
		v.reserve(std::size(kUnicolorBanners));
		for (const auto& s : kUnicolorBanners)
			v.push_back(BannerPresetEntry{ s.id, s.label });
		return v;
	}();
	return entries;
}

const std::vector<BannerPresetEntry>& getBuiltInPrideFlags()
{
	static const std::vector<BannerPresetEntry> entries = []() {
		std::vector<BannerPresetEntry> v;
		v.reserve(std::size(kPrideFlags));
		for (const auto& f : kPrideFlags)
			v.push_back(BannerPresetEntry{ f.id, f.label });
		return v;
	}();
	return entries;
}

const std::vector<BannerPresetEntry>& getBuiltInGradientBanners()
{
	static const std::vector<BannerPresetEntry> entries = []() {
		std::vector<BannerPresetEntry> v;
		v.reserve(std::size(kGradientBanners));
		for (const auto& g : kGradientBanners)
			v.push_back(BannerPresetEntry{ g.id, g.label });
		return v;
	}();
	return entries;
}

QColor parseBannerColorId(const std::string& rawId)
{
	const QString id = QString::fromStdString(rawId).trimmed().toLower();
	if (!id.startsWith(QStringLiteral("color:")))
		return {};
	for (const auto& solid : kUnicolorBanners)
	{
		if (id == QLatin1String(solid.id))
			return QColor(QLatin1String(solid.hex));
	}
	QColor parsed;
	return parseHexColorToken(id.mid(6), parsed) ? parsed : QColor();
}

QImage loadCustomBannerImage(const QString& path)
{
	if (path.isEmpty() || !QFileInfo::exists(path))
		return {};
	QImageReader reader(path);
	reader.setAutoTransform(true);
	return reader.read();
}

QString buildBannerImageFilter()
{
	QStringList patterns;
	for (const QByteArray& fmt : QImageReader::supportedImageFormats())
	{
		const QString ext = QString::fromLatin1(fmt).trimmed().toLower();
		if (!ext.isEmpty())
			patterns << (QStringLiteral("*.") + ext);
	}
	if (patterns.isEmpty())
	{
		for (const QString& ext : supportedBannerImageExtensions())
			patterns << (QStringLiteral("*.") + ext);
	}
	patterns.removeDuplicates();
	return QString("%1 (%2);;%3 (*.*)")
		.arg(LStr("LAUNCHER_FILTER_IMAGES", "Image Files"),
			patterns.join(' '),
			LStr("FILEPICKER_ANY", "All Files"));
}

bool copyBannerToLauncherDir(const QString& sourcePath, QString& outDestPath)
{
	const QFileInfo srcInfo(sourcePath);
	QString ext = srcInfo.suffix().toLower();
	if (ext.isEmpty())
		ext = QString::fromLatin1(QImageReader(sourcePath).format()).toLower();
	if (ext.isEmpty())
		ext = QStringLiteral("png");

	const QDir destDir(QString::fromStdString(LauncherConst::ROOT_DIR));
	destDir.mkpath(QStringLiteral("."));
	const QString destPath = QDir::cleanPath(destDir.filePath(QStringLiteral("banner.") + ext));
	const QString srcKey = normalizePathKey(srcInfo.absoluteFilePath());
	const QString destKey = normalizePathKey(QFileInfo(destPath).absoluteFilePath());

	if (srcKey != destKey && !atomicReplaceFile(sourcePath, destPath))
		return false;

	const QSet<QString>& imageExts = supportedBannerImageExtensions();
	const QFileInfoList existing = destDir.entryInfoList({QStringLiteral("banner.*")}, QDir::Files);
	for (const QFileInfo& fi : existing)
	{
		const QString otherPath = QDir::cleanPath(fi.absoluteFilePath());
		if (normalizePathKey(otherPath) == destKey)
			continue;
		if (imageExts.contains(fi.suffix().toLower()))
		{
			QFile::setPermissions(otherPath, QFile::permissions(otherPath) | QFileDevice::WriteOwner | QFileDevice::WriteUser);
			QFile::remove(otherPath);
		}
	}

	outDestPath = destPath;
	return true;
}

LauncherBannerWidget::LauncherBannerWidget(float mixVal, QWidget* parent)
	: QWidget(parent)
	, flag(std::make_unique<FlagSpec>())
	, mix(mixVal)
{
	setFixedHeight(kBannerHeight);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

LauncherBannerWidget::~LauncherBannerWidget() = default;

void LauncherBannerWidget::setBanner(FlagSpec flagSpec, bool plainLogo, QImage customBanner)
{
	*flag = std::move(flagSpec);
	showPlainLogo = plainLogo;
	customImage = std::move(customBanner);
	cachedBannerValid = false;
	cachedBanner = QPixmap();

	const bool shouldShow = showPlainLogo || !flag->isEmpty() || !customImage.isNull();
	if (isHidden() == shouldShow)
		setVisible(shouldShow);
	updateGeometry();
	update();
}

void LauncherBannerWidget::applySelection(const std::string& rawId, QImage preloadedCustom)
{
	const QString raw = QString::fromStdString(rawId).trimmed();
	const QString lower = raw.toLower();

	if (lower.isEmpty())
	{
		setBanner({}, false);
	}
	else if (lower == QStringLiteral("default"))
	{
		setBanner({}, true);
	}
	else if (lower.startsWith(QStringLiteral("file:")))
	{
		const QString path = raw.mid(5).trimmed();
		setBanner({}, false, !preloadedCustom.isNull() ? std::move(preloadedCustom) : loadCustomBannerImage(path));
	}
	else if (QFileInfo::exists(raw))
	{
		setBanner({}, false, !preloadedCustom.isNull() ? std::move(preloadedCustom) : loadCustomBannerImage(raw));
	}
	else
	{
		setBanner(FlagSpec::resolve(rawId), false);
	}
}

void LauncherBannerWidget::setMix(float mixVal)
{
	if (mix == mixVal)
		return;
	mix = mixVal;
	invalidateCache();
}

void LauncherBannerWidget::invalidateCache()
{
	cachedBannerValid = false;
	cachedBanner = QPixmap();
	update();
}

void LauncherBannerWidget::changeEvent(QEvent* event)
{
	QWidget::changeEvent(event);
	if (!event)
		return;
	switch (event->type())
	{
	case QEvent::PaletteChange:
	case QEvent::ApplicationPaletteChange:
	case QEvent::StyleChange:
		invalidateCache();
		break;
	default:
		break;
	}
}

void LauncherBannerWidget::ensureEngineLogosLoaded()
{
	if (engineLogosLoaded)
		return;
	engineLogosLoaded = true;
	const auto entries = readBaseWadEntries({"ui/banner-light.png", "ui/banner-dark.png"});
	if (auto it = entries.find("ui/banner-light.png"); it != entries.end() && !it->second.isEmpty())
		logoLight.loadFromData(reinterpret_cast<const uchar*>(it->second.constData()), static_cast<uint>(it->second.size()));
	if (auto it = entries.find("ui/banner-dark.png"); it != entries.end() && !it->second.isEmpty())
		logoDark.loadFromData(reinterpret_cast<const uchar*>(it->second.constData()), static_cast<uint>(it->second.size()));
}

void LauncherBannerWidget::rebuildBannerCache(int logicalW, int logicalH, qreal dpr, QRgb bgRgb)
{
	const QSize targetPhys(std::max(1, qRound(logicalW * dpr)), std::max(1, qRound(logicalH * dpr)));
	cachedBannerPhys = targetPhys;
	cachedBannerDpr = dpr;
	cachedBannerBgRgb = bgRgb;
	cachedBannerValid = true;

	if (!customImage.isNull())
	{
		cachedBanner = cropAndScaleToFill(customImage, targetPhys, dpr);
		return;
	}

	if (!showPlainLogo && flag->isEmpty())
	{
		cachedBanner = QPixmap();
		return;
	}

	ensureEngineLogosLoaded();

	const bool positiveMix = (mix > 0.0f);
	const float m = std::clamp(std::abs(mix), 0.0f, 1.0f);
	const QColor bg = QColor::fromRgb(bgRgb);
	const QColor base = positiveMix ? QColor(255, 255, 255) : bg;
	const bool usesVeil = flag->usesCenterVeil();
	const bool useLightLogo = usesVeil
		? ((!flag->isEmpty() && positiveMix) || bg.lightness() > 127)
		: (flag->centerColor().isValid() ? flag->centerColor().lightness() > 140 : bg.lightness() > 127);
	const QPixmap& logo = useLightLogo ? logoLight : logoDark;

	const int logoW = !logo.isNull()
		? std::min(logicalW, static_cast<int>(std::round(static_cast<double>(logo.width()) * logicalH / std::max(1, logo.height()))))
		: 0;
	const int logoX = (logicalW - logoW) / 2;

	QPixmap buf(targetPhys);
	buf.setDevicePixelRatio(dpr);
	buf.fill(flag->stripes.empty() ? bg : Qt::transparent);

	QPainter p(&buf);
	flag->paint(p, logicalW, logicalH, logoX, logoW);

	if (usesVeil && !flag->isEmpty() && logoW > 0 && m < 1.0f)
	{
		QColor veil = base;
		veil.setAlphaF(1.0f - m);
		p.fillRect(logoX, 0, logoW, logicalH, veil);
	}

	if (!logo.isNull() && logoW > 0)
	{
		p.setRenderHint(QPainter::SmoothPixmapTransform, true);
		p.drawPixmap(QRect(logoX, 0, logoW, logicalH), logo);
	}

	p.end();
	cachedBanner = std::move(buf);
}

void LauncherBannerWidget::paintEvent(QPaintEvent*)
{
	const int W = width();
	const int H = height();
	if (W <= 0 || H <= 0)
		return;

	if (customImage.isNull() && !showPlainLogo && flag->isEmpty())
		return;

	const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
	const QSize targetPhys(std::max(1, qRound(W * dpr)), std::max(1, qRound(H * dpr)));
	const QRgb bgRgb = customImage.isNull() ? palette().color(QPalette::Window).rgb() : 0u;

	if (!cachedBannerValid || cachedBannerPhys != targetPhys || cachedBannerDpr != dpr || cachedBannerBgRgb != bgRgb)
		rebuildBannerCache(W, H, dpr, bgRgb);

	if (!cachedBanner.isNull())
	{
		QPainter p(this);
		p.drawPixmap(0, 0, cachedBanner);
	}
}
