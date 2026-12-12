/*
** banner.h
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

#pragma once

#include <QColor>
#include <QImage>
#include <QPixmap>
#include <QSize>
#include <QString>
#include <QWidget>
#include <memory>
#include <string>
#include <vector>

struct BannerPresetEntry
{
	const char* id;
	const char* label;
};

const std::vector<BannerPresetEntry>& getBuiltInUnicolorBanners();
const std::vector<BannerPresetEntry>& getBuiltInPrideFlags();
const std::vector<BannerPresetEntry>& getBuiltInGradientBanners();

QColor parseBannerColorId(const std::string& rawId);
QImage loadCustomBannerImage(const QString& path);
QString buildBannerImageFilter();
bool copyBannerToLauncherDir(const QString& sourcePath, QString& outDestPath);

class LauncherBannerWidget final : public QWidget
{
public:
	static constexpr int kBannerHeight = 104;

	explicit LauncherBannerWidget(float mixVal = 0.0f, QWidget* parent = nullptr);
	~LauncherBannerWidget() override;

	QSize sizeHint() const override { return QSize(240, kBannerHeight); }
	QSize minimumSizeHint() const override { return QSize(0, kBannerHeight); }

	void applySelection(const std::string& rawId, QImage preloadedCustom = {});
	void setMix(float mixVal);
	void invalidateCache();

protected:
	void paintEvent(QPaintEvent* event) override;
	void changeEvent(QEvent* event) override;

private:
	struct FlagSpec;

	void setBanner(FlagSpec flagSpec, bool plainLogo = false, QImage customBanner = {});
	void ensureEngineLogosLoaded();
	void rebuildBannerCache(int logicalW, int logicalH, qreal dpr, QRgb bgRgb);

	std::unique_ptr<FlagSpec> flag;
	float mix = 0.0f;
	bool showPlainLogo = false;
	QImage customImage;

	bool engineLogosLoaded = false;
	QPixmap logoLight;
	QPixmap logoDark;

	QPixmap cachedBanner;
	QSize cachedBannerPhys;
	qreal cachedBannerDpr = 0.0;
	QRgb cachedBannerBgRgb = 0;
	bool cachedBannerValid = false;
};
