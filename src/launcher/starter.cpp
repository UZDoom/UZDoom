/*
** starter.cpp
**
** The Qt6 Laucher STARTS HERE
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

#include "starter.h"
#include "about.h"
#include "const.h"
#include "launcherMainWindow.h"
#include "loader.h"
#include "profile.h"
#include "custom/theme.h"

#ifdef HAS_UPDATER
#include "curl_loader.h"
#include "updater.h"
#endif

#include "gstrings.h"
#include "i_interface.h"
#include "i_specialpaths.h"
#include "m_argv.h"
#include "version.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QMetaObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <algorithm>
#include <cstdlib>
#include <memory>
#include <vector>

#ifdef __APPLE__
extern void I_CocoaSetQtQuitCallback(void (*cb)());
#endif

namespace
{
#ifdef __APPLE__
	QPointer<LauncherMainWindow> g_activeMainWindow;

	void handleCocoaQuitRequest()
	{
		QPointer<LauncherMainWindow> win = g_activeMainWindow;
		if (!win)
		{
			QApplication::quit();
			return;
		}
		QMetaObject::invokeMethod(win.data(), [win]()
		{
			if (!win)
				return;
			if (!win->isVisible())
				win->showNormal();
			win->close();
		}, Qt::QueuedConnection);
	}
#endif

	std::string engineThemeIdToName(int themeId)
	{
		if (themeId == 1)
			return "dark";
		if (themeId == 2)
			return "light";
		return "auto";
	}

	int themeNameToEngineThemeId(const std::string& themeName)
	{
		if (isAutoLauncherTheme(themeName))
			return 0;
		return isDarkLauncherTheme(themeName) ? 1 : 2;
	}

	QString resolveExecutableDir()
	{
		const QString binDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
#ifdef __APPLE__
		QDir dir(binDir);
		if (dir.dirName().compare(QStringLiteral("MacOS"), Qt::CaseInsensitive) == 0 && dir.cdUp()
			&& dir.dirName().compare(QStringLiteral("Contents"), Qt::CaseInsensitive) == 0 && dir.cdUp()
			&& dir.dirName().endsWith(QStringLiteral(".app"), Qt::CaseInsensitive) && dir.cdUp())
		{
			return QDir::cleanPath(dir.absolutePath());
		}
#elif defined(__linux__)
		if (const char* appImage = std::getenv("APPIMAGE"); appImage && appImage[0])
		{
			const QString aiDir = QFileInfo(QString::fromUtf8(appImage)).absolutePath();
			if (!aiDir.isEmpty())
				return QDir::cleanPath(aiDir);
		}
#endif
		return binDir;
	}

	QStringList collectForwardedStartupArgs(const FArgs* args)
	{
		QStringList out;
		if (!args)
			return out;
		const int argc = args->NumArgs();
		for (int i = 1; i < argc; ++i)
		{
			const char* raw = args->GetArg(i);
			if (!raw || !raw[0])
				continue;
			const QString arg = QString::fromUtf8(raw);
			if (arg.compare(QStringLiteral("-showlauncher"), Qt::CaseInsensitive) == 0)
				continue;
			if (arg.compare(QStringLiteral("-pride"), Qt::CaseInsensitive) == 0)
			{
				if (i + 1 < argc)
				{
					const char* next = args->GetArg(i + 1);
					if (next && next[0] != '-' && next[0] != '+')
						++i;
				}
				continue;
			}
			out << arg;
		}
		return out;
	}
}

bool Starter::ExecModal(FStartupSelectionInfo& info)
{
#ifdef HAS_UPDATER
	LoadCurl();
#endif

	QApplication* app = ensureLauncherQtApplication(false);

	const QString appDataRoot = QDir::cleanPath(QString::fromUtf8(M_GetAppDataPath(true).GetChars()));
	const QString launcherRoot = QDir(appDataRoot).filePath("launcher");
	const QString profilesRoot = QDir(launcherRoot).filePath("profiles");
	const QString themesRoot = QDir(launcherRoot).filePath("themes");
	QDir().mkpath(launcherRoot);
	QDir().mkpath(profilesRoot);

	LauncherConst::ROOT_DIR = QDir::cleanPath(launcherRoot).toStdString();
	LauncherConst::PROFILE_DIR = QDir::cleanPath(profilesRoot).toStdString();
	LauncherConst::THEMES_DIR = QDir::cleanPath(themesRoot).toStdString();
	LauncherConst::CONFIG_FILE = QDir(launcherRoot).filePath("config.json").toStdString();
	LauncherConst::EXEC_DIR = resolveExecutableDir().toStdString();

	g_discoveredEngineIWads.clear();
	if (info.Wads)
	{
		g_discoveredEngineIWads.reserve(info.Wads->Size());
		for (unsigned i = 0; i < info.Wads->Size(); ++i)
		{
			DiscoveredIWad item;
			item.name = (*info.Wads)[i].Name.GetChars();
			const QString rawPath = QString::fromUtf8((*info.Wads)[i].Path.GetChars()).trimmed();
			item.path = rawPath.isEmpty()
				? std::string()
				: normalizeSlashPath(QFileInfo(rawPath).absoluteFilePath()).toStdString();
			g_discoveredEngineIWads.push_back(std::move(item));
		}
	}

	const bool firstLauncherConfig = !QFileInfo::exists(QString::fromStdString(LauncherConst::CONFIG_FILE));
	LauncherConfig cfg = loadLauncherConfig();
	if (firstLauncherConfig)
	{
		if (info.DefaultLanguage.IsNotEmpty())
			cfg.language = info.DefaultLanguage.GetChars();
		cfg.theme = engineThemeIdToName(info.DefaultPreferredTheme);
		cfg.showReleaseNotes = info.notifyNewRelease;
		cfg.maximized = info.RememberSize ? info.LauncherMaximized : false;
		cfg.dontAskAgain = !info.DefaultQueryIWAD;
		if (!info.PrideFromCmdLine && info.prideColors != NAME_None)
		{
			const std::string legacyBanner = info.prideColors.GetChars();
			if (!legacyBanner.empty())
				cfg.banner = legacyBanner;
		}
		saveLauncherConfig(cfg);
	}
	else
	{
		cfg.dontAskAgain = !info.DefaultQueryIWAD;
		if (!info.notifyNewRelease)
			cfg.showReleaseNotes = false;
	}

	if (!cfg.language.empty())
		GStrings.UpdateLanguage(cfg.language.c_str());

	applyLauncherTheme(cfg.theme);

	std::vector<Profile> profiles = loadAllProfiles();
	const QStringList forwardedArgs = collectForwardedStartupArgs(info.Args);

	{
		const bool showUpcoming = (info.displayRelease >= 3);
		const std::string prideStr = (info.prideColors != NAME_None) ? std::string(info.prideColors.GetChars()) : std::string();
		LauncherMainWindow mainWin(
			cfg,
			std::move(profiles),
			showUpcoming,
			prideStr,
			info.prideMix,
			info.PrideFromCmdLine,
			forwardedArgs);

		if (info.RememberSize && info.LauncherWidth >= 780 && info.LauncherHeight >= 520)
			mainWin.resize(static_cast<int>(info.LauncherWidth), static_cast<int>(info.LauncherHeight));

		if (info.RememberSize && cfg.maximized)
			mainWin.showMaximized();
		else
			mainWin.show();

		const bool shouldShowReleaseNotes = info.displayRelease && info.notifyNewRelease && cfg.showReleaseNotes;
		QTimer::singleShot(0, &mainWin, [&mainWin, shouldShowReleaseNotes, showUpcoming]() {
			mainWin.startStartupIWadDetection();

			if (shouldShowReleaseNotes)
			{
				bool showAfter = mainWin.config().showReleaseNotes;
				AboutDialog::showAdditionalInfo(showAfter, true, &mainWin, mainWin.makeUpdateCheckCallback(), showUpcoming);
				mainWin.setShowReleaseNotes(showAfter);
			}

#ifdef HAS_UPDATER
			if (IsCurlLoaded())
				mainWin.startStartupUpdateCheck();
#endif
		});

		const bool prevQuitOnClose = QApplication::quitOnLastWindowClosed();
		QApplication::setQuitOnLastWindowClosed(true);
#ifdef __APPLE__
		g_activeMainWindow = &mainWin;
		I_CocoaSetQtQuitCallback(&handleCocoaQuitRequest);
#endif
		app->exec();
#ifdef __APPLE__
		I_CocoaSetQtQuitCallback(nullptr);
		g_activeMainWindow = nullptr;
#endif
		QApplication::setQuitOnLastWindowClosed(prevQuitOnClose);

		const LauncherConfig& finalCfg = mainWin.config();
		info.notifyNewRelease = finalCfg.showReleaseNotes;
		info.DefaultQueryIWAD = !finalCfg.dontAskAgain;
		if (mainWin.languageWasChanged())
		{
			info.DefaultLanguage = finalCfg.language.c_str();
			info.UpdateLanguage = true;
		}
		info.DefaultPreferredTheme = themeNameToEngineThemeId(finalCfg.theme);

		if (mainWin.bannerWasChanged())
		{
			const QString bannerQ = QString::fromStdString(finalCfg.banner).trimmed();
			if (bannerQ.isEmpty()
				|| bannerQ.compare(QStringLiteral("default"), Qt::CaseInsensitive) == 0
				|| bannerQ.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive)
				|| QFileInfo::exists(bannerQ))
			{
				info.prideColors = NAME_None;
			}
			else
			{
				info.prideColors = FName(finalCfg.banner.c_str());
			}
			info.UpdatePrideColors = true;
		}

		if (info.Wads && !mainWin.lastLaunchedIwadPath().isEmpty())
		{
			const QString launchedKey = normalizePathKey(mainWin.lastLaunchedIwadPath());
			for (unsigned i = 0; i < g_discoveredEngineIWads.size(); ++i)
			{
				if (normalizePathKey(QString::fromStdString(g_discoveredEngineIWads[i].path)) == launchedKey)
				{
					info.DefaultIWAD = static_cast<int>(i);
					info.UpdateDefaultIWAD = true;
					break;
				}
			}
		}

		if (info.RememberSize)
		{
			const QRect normalGeom = mainWin.isMaximized() ? mainWin.normalGeometry() : mainWin.geometry();
			if (normalGeom.width() >= 780 && normalGeom.height() >= 520)
			{
				info.LauncherWidth = static_cast<unsigned>(normalGeom.width());
				info.LauncherHeight = static_cast<unsigned>(normalGeom.height());
			}
			else if (!mainWin.isMaximized() && mainWin.width() >= 780 && mainWin.height() >= 520)
			{
				info.LauncherWidth = static_cast<unsigned>(mainWin.width());
				info.LauncherHeight = static_cast<unsigned>(mainWin.height());
			}
			info.LauncherMaximized = finalCfg.maximized;
		}

#ifdef HAS_UPDATER
		if (IsCurlLoaded())
			syncStartupUpdaterInfo(info);
#endif
	}

	return false;
}
