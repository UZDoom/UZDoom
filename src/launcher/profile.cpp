/*
** profile.cpp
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

#include "profile.h"
#include "const.h"
#include "loader.h"
#include "doomdef.h"

#include <QDate>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <miniz.h>
#include <optional>

namespace
{
	bool copyDirectoryRecursively(const QString& srcPath, const QString& dstPath, bool skipRootLogs = false)
	{
		const QDir srcDir(srcPath);
		if (!srcDir.exists())
			return false;
		if (!QDir().mkpath(dstPath))
			return false;

		const QFileInfoList entries = srcDir.entryInfoList(
			QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden);
		for (const QFileInfo& entry : entries)
		{
			if (skipRootLogs)
			{
				if (entry.isDir() && entry.fileName().compare(QStringLiteral("logs"), Qt::CaseInsensitive) == 0)
					continue;
				if (entry.isFile() && entry.fileName().compare(QStringLiteral("last_launch.log"), Qt::CaseInsensitive) == 0)
					continue;
			}
			const QString target = QDir(dstPath).filePath(entry.fileName());
			if (entry.isDir())
			{
				if (!copyDirectoryRecursively(entry.absoluteFilePath(), target, false))
					return false;
			}
			else
			{
				if (QFile::exists(target))
					QFile::remove(target);
				if (!QFile::copy(entry.absoluteFilePath(), target))
					return false;
			}
		}
		return true;
	}

	bool isCrossPlatformAbsolute(const QString& normPath)
	{
		if (QFileInfo(normPath).isAbsolute())
			return true;
		if (normPath.size() >= 3 && normPath[0].isLetter() && normPath[1] == QLatin1Char(':') && normPath[2] == QLatin1Char('/'))
			return true;
		if (normPath.startsWith(QStringLiteral("//")))
			return true;
		return false;
	}

	QString allocateUniqueProfileFolder(const std::string& title)
	{
		const std::string baseSlug = sanitizeFolderName(title);
		std::string folderName = baseSlug;
		int suffix = 1;
		while (true)
		{
			const QString candidate = QDir(qStr(LauncherConst::PROFILE_DIR)).filePath(qStr(folderName));
			if (!QFileInfo::exists(candidate))
				return candidate;
			folderName = baseSlug + "_" + std::to_string(++suffix);
		}
	}

	bool isPathInsideBase(const QString& normPath, const QString& normBase, QString& outRelative)
	{
		if (normPath.isEmpty() || normBase.isEmpty())
			return false;
		const Qt::CaseSensitivity cs = launcherPathCaseSensitivity();
		if (normPath.compare(normBase, cs) == 0)
		{
			outRelative = QStringLiteral(".");
			return true;
		}
		const QString prefix = normBase.endsWith('/') ? normBase : (normBase + '/');
		if (normPath.startsWith(prefix, cs))
		{
			outRelative = normPath.mid(prefix.size());
			return true;
		}
		return false;
	}

	QString toStoredPath(const std::string& rawPath, const QString& profFolder)
	{
		const QString trimmed = qStr(rawPath).trimmed();
		if (trimmed.isEmpty())
			return {};

		if (trimmed.startsWith(QStringLiteral("${LAUNCHER_DIR}"), Qt::CaseInsensitive)
			|| trimmed.startsWith(QStringLiteral("${EXEC_DIR}"), Qt::CaseInsensitive))
		{
			return normalizeSlashPath(trimmed);
		}
		const QString normTrimmed = normalizeSlashPath(trimmed);
		if (!isCrossPlatformAbsolute(normTrimmed))
			return normTrimmed;

		const QString normPath = normalizeSlashPath(QFileInfo(trimmed).absoluteFilePath());
		QString rel;
		if (!profFolder.isEmpty())
		{
			const QString normProf = normalizeSlashPath(QFileInfo(profFolder).absoluteFilePath());
			if (isPathInsideBase(normPath, normProf, rel))
				return rel;
		}
		if (!LauncherConst::ROOT_DIR.empty())
		{
			const QString normRoot = normalizeSlashPath(QFileInfo(qStr(LauncherConst::ROOT_DIR)).absoluteFilePath());
			if (isPathInsideBase(normPath, normRoot, rel))
				return (rel == QStringLiteral("."))
					? QStringLiteral("${LAUNCHER_DIR}")
					: (QStringLiteral("${LAUNCHER_DIR}/") + rel);
		}
		if (!LauncherConst::EXEC_DIR.empty())
		{
			const QString normExec = normalizeSlashPath(QFileInfo(qStr(LauncherConst::EXEC_DIR)).absoluteFilePath());
			if (isPathInsideBase(normPath, normExec, rel))
				return (rel == QStringLiteral("."))
					? QStringLiteral("${EXEC_DIR}")
					: (QStringLiteral("${EXEC_DIR}/") + rel);
		}
		return normPath;
	}

	QString remapSinglePath(const QString& original, const QString& oldBase, const QString& newBase);

	std::string fromStoredPath(const QString& storedRaw, const QString& profFolder, bool keepBareRelative = false)
	{
		const QString trimmed = storedRaw.trimmed();
		if (trimmed.isEmpty())
			return {};

		const QString norm = normalizeSlashPath(trimmed);

		auto expandToken = [&](const QString& token, const std::string& baseDir) -> std::optional<std::string>
		{
			if (baseDir.empty())
				return std::nullopt;
			const QString cleanBase = normalizeSlashPath(QFileInfo(qStr(baseDir)).absoluteFilePath());
			if (norm.compare(token, Qt::CaseInsensitive) == 0)
				return stdStr(cleanBase);
			const QString prefix = token + '/';
			if (norm.startsWith(prefix, Qt::CaseInsensitive))
			{
				const QString rel = norm.mid(prefix.size());
				return stdStr(normalizeSlashPath(QDir(cleanBase).filePath(rel)));
			}
			return std::nullopt;
		};

		if (auto expanded = expandToken(QStringLiteral("${LAUNCHER_DIR}"), LauncherConst::ROOT_DIR))
			return *expanded;
		if (auto expanded = expandToken(QStringLiteral("${EXEC_DIR}"), LauncherConst::EXEC_DIR))
			return *expanded;

		if (!isCrossPlatformAbsolute(norm))
		{
			if (keepBareRelative)
				return stdStr(norm);
			if (!profFolder.isEmpty())
				return stdStr(normalizeSlashPath(QDir(profFolder).filePath(norm)));
			if (!LauncherConst::ROOT_DIR.empty())
				return stdStr(normalizeSlashPath(QDir(qStr(LauncherConst::ROOT_DIR)).filePath(norm)));
			return stdStr(norm);
		}

		if (!profFolder.isEmpty() && !QFileInfo::exists(norm))
		{
			const QString remapped = remapSinglePath(norm, {}, profFolder);
			if (remapped != norm)
				return stdStr(remapped);
		}

		return stdStr(norm);
	}

	void resolveProfilePathsInPlace(Profile& profile, const QString& profFolder)
	{
		auto resolveField = [&](std::string& field, bool keepRelative = false)
		{
			if (!field.empty())
				field = fromStoredPath(qStr(field), profFolder, keepRelative);
		};

		resolveField(profile.configFilePath);
		resolveField(profile.saveDirPath);
		resolveField(profile.screenshotDirPath);
		resolveField(profile.demoDirPath);
		resolveField(profile.coverImagePath);
		resolveField(profile.iwadPath);
		resolveField(profile.pwadPath);
		for (auto& mod : profile.mods)
			resolveField(mod);
		for (auto& dmod : profile.disabledMods)
			resolveField(dmod);
		resolveField(profile.selectedLaunchSave, true);
		resolveField(profile.selectedLaunchDemoPlayback, true);
		resolveField(profile.selectedLaunchDemoRecord, true);
	}

	QJsonObject serializeProfileToJson(const Profile& profile, const QString& profFolder)
	{
		QJsonObject obj;
		obj["title"] = qStr(profile.title);
		obj["author"] = qStr(profile.author);
		obj["releaseDate"] = qStr(profile.releaseDate);
		obj["description"] = qStr(profile.description);
		obj["lastPlayed"] = qStr(profile.lastPlayed);
		obj["playtime"] = static_cast<qint64>(profile.playtime);
		obj["orderIndex"] = profile.orderIndex;
		obj["favorite"] = profile.favorite;
		obj["coverImagePath"] = toStoredPath(profile.coverImagePath, profFolder);
		obj["coverChecked"] = profile.coverChecked;

		obj["isIWAD"] = profile.isIWAD;
		obj["iwadPath"] = toStoredPath(profile.iwadPath, profFolder);
		obj["pwadPath"] = toStoredPath(profile.pwadPath, profFolder);
		QJsonArray modsArr;
		for (const auto& m : profile.mods)
			modsArr.append(toStoredPath(m, profFolder));
		obj["mods"] = modsArr;
		QJsonArray disabledModsArr;
		for (const auto& dm : profile.disabledMods)
			disabledModsArr.append(toStoredPath(dm, profFolder));
		obj["disabledMods"] = disabledModsArr;
		obj["copyModsToProfile"] = profile.copyModsToProfile;

		obj["launchParameters"] = profile.launchParameters;
		obj["selectedLaunchMap"] = qStr(profile.selectedLaunchMap);
		obj["selectedLaunchSave"] = toStoredPath(profile.selectedLaunchSave, profFolder);
		obj["selectedLaunchDemoPlayback"] = toStoredPath(profile.selectedLaunchDemoPlayback, profFolder);
		obj["recordDemo"] = profile.recordDemo;
		obj["selectedLaunchDemoRecord"] = toStoredPath(profile.selectedLaunchDemoRecord, profFolder);

		obj["difficulty"] = profile.difficulty;
		obj["fastMonsters"] = profile.fastMonsters;
		obj["respawnMonsters"] = profile.respawnMonsters;
		obj["noMonsters"] = profile.noMonsters;
		obj["allowMultiplayerItems"] = profile.allowMultiplayerItems;
		obj["pistolStartAllLevels"] = profile.pistolStartAllLevels;

		obj["playerName"] = qStr(profile.playerName);
		obj["playerClass"] = qStr(profile.playerClass);
		obj["playerGender"] = profile.playerGender;
		obj["wadLanguage"] = qStr(profile.wadLanguage);

		obj["compatLevel"] = profile.compatLevel;
		obj["complevel"] = qStr(profile.complevel);
		obj["alwaysApplyDMFlags"] = profile.alwaysApplyDMFlags;
		obj["alwaysApplyCompatFlags"] = profile.alwaysApplyCompatFlags;
		obj["dmflags"] = static_cast<qint64>(profile.dmflags);
		obj["dmflags2"] = static_cast<qint64>(profile.dmflags2);
		obj["dmflags3"] = static_cast<qint64>(profile.dmflags3);
		obj["compatflags"] = static_cast<qint64>(profile.compatflags);
		obj["compatflags2"] = static_cast<qint64>(profile.compatflags2);

		obj["remoteAddress"] = qStr(profile.remoteAddress);
		obj["remotePort"] = profile.remotePort;
		obj["remoteTeam"] = profile.remoteTeam;

		obj["hostPort"] = profile.hostPort;
		obj["maxPlayers"] = profile.maxPlayers;
		obj["hostTicRate"] = profile.hostTicRate;
		obj["hostExtraTic"] = profile.hostExtraTic;
		obj["hostGamemode"] = profile.hostGamemode;
		obj["hostAltDeathmatch"] = profile.hostAltDeathmatch;
		obj["hostTeam"] = profile.hostTeam;

		obj["configFilePath"] = toStoredPath(profile.configFilePath, profFolder);
		obj["saveDirPath"] = toStoredPath(profile.saveDirPath, profFolder);
		obj["screenshotDirPath"] = toStoredPath(profile.screenshotDirPath, profFolder);
		obj["demoDirPath"] = toStoredPath(profile.demoDirPath, profFolder);

		obj["fullscreen"] = profile.fullscreen;
		obj["vsync"] = profile.vsync;
		obj["loadSupportWads"] = profile.loadSupportWads;
		obj["disableAutoload"] = profile.disableAutoload;
		obj["enableDynLights"] = profile.enableDynLights;
		obj["enableShadowmaps"] = profile.enableShadowmaps;
		obj["fileLoadStrictness"] = profile.fileLoadStrictness;
		obj["renderingAPI"] = profile.renderingAPI;
		obj["extraLights"] = profile.extraLights;
		obj["extraBrightmaps"] = profile.extraBrightmaps;
		obj["extraWidescreen"] = profile.extraWidescreen;

		obj["appendAdditionalParameters"] = qStr(profile.appendAdditionalParameters);
		return obj;
	}

	void appendModArg(QStringList& args, const QString& path)
	{
		if (path.isEmpty())
			return;
		const QString lower = path.toLower();
		if (lower.endsWith(".deh"))
			args << "-deh" << path;
		else if (lower.endsWith(".bex"))
			args << "-bex" << path;
		else
			args << "-file" << path;
	}

	QString resolveRelativeToDir(const QString& path, const QString& baseDir)
	{
		if (path.isEmpty())
			return {};
		const QFileInfo fi(path);
		if (fi.isAbsolute() || baseDir.isEmpty())
			return path;
		return QDir(baseDir).filePath(path);
	}

	QString remapSinglePath(const QString& original, const QString& oldBase, const QString& newBase)
	{
		if (original.isEmpty() || newBase.isEmpty())
			return original;
		const QString normOrig = normalizeSlashPath(original);
		const QString normOld = oldBase.isEmpty() ? QString() : normalizeSlashPath(oldBase);
		const QString normNew = normalizeSlashPath(newBase);
		if (!normOld.isEmpty())
		{
			const Qt::CaseSensitivity cs = isCrossPlatformAbsolute(normOld) && normOld.size() >= 3 && normOld[1] == QLatin1Char(':')
				? Qt::CaseInsensitive
				: launcherPathCaseSensitivity();
			if (normOrig.compare(normOld, cs) == 0)
				return normNew;
			const QString oldPrefix = normOld.endsWith('/') ? normOld : (normOld + '/');
			if (normOrig.startsWith(oldPrefix, cs))
			{
				const QString rel = normOrig.mid(oldPrefix.size());
				return normNew.endsWith('/') ? (normNew + rel) : (normNew + '/' + rel);
			}
			return original;
		}

		const QString profilesToken = QStringLiteral("/profiles/");
		const int idx = normOrig.lastIndexOf(profilesToken, -1, Qt::CaseInsensitive);
		if (idx >= 0)
		{
			const int nextSlash = normOrig.indexOf('/', idx + profilesToken.size());
			if (nextSlash >= 0)
			{
				const QString rel = normOrig.mid(nextSlash + 1);
				const QString candidate = normNew.endsWith('/') ? (normNew + rel) : (normNew + '/' + rel);
				if (QFileInfo::exists(candidate))
					return candidate;
			}
		}
		return original;
	}
}

QString expandProfilePathTokens(const QString& rawPath, const QString& profFolder)
{
	return qStr(fromStoredPath(rawPath, profFolder, false));
}

QString resolveProfileIniPath(const QString& rawIni, const QString& profileFilePath, bool* outUsesGlobal)
{
	const QString globalIni = getGlobalConfigIniPath();
	const QString trimmed = rawIni.trimmed();
	if (trimmed.isEmpty())
	{
		if (outUsesGlobal)
			*outUsesGlobal = true;
		return globalIni;
	}
	const QString profDir = profileFilePath.isEmpty() ? QString() : QFileInfo(profileFilePath).absolutePath();
	const QString resolved = QFileInfo(expandProfilePathTokens(trimmed, profDir)).absoluteFilePath();
	if (outUsesGlobal)
		*outUsesGlobal = !globalIni.isEmpty() && normalizePathKey(resolved) == normalizePathKey(globalIni);
	return resolved;
}

QString quoteLauncherArg(const QString& arg)
{
	if (!arg.isEmpty() && !arg.contains(' ') && !arg.contains('\t') && !arg.contains('"'))
		return arg;
	QString escaped = arg;
	escaped.replace('"', QStringLiteral("\\\""));
	return '"' + escaped + '"';
}

std::string formatLaunchCommand(const QStringList& args)
{
	QStringList quoted;
	quoted.reserve(args.size());
	for (const auto& a : args)
		quoted << quoteLauncherArg(a);
	return stdStr(quoted.join(' '));
}

QString formatPlaytime(uint64_t minutes)
{
	const uint64_t hours = minutes / 60;
	const uint64_t mins = minutes % 60;
	return LStr("LAUNCHER_PLAYTIME_FMT", "%1h:%2min").arg(hours).arg(mins);
}

std::string normalizeReleaseDate(const std::string& raw)
{
	QString s = qStr(raw).trimmed();
	if (s.isEmpty() || s == QStringLiteral("?") || s.compare("Unknown", Qt::CaseInsensitive) == 0)
		return "Unknown";

	static const QRegularExpression reParen("\\s*\\([^)]*\\)$");
	static const QRegularExpression reOrdinal("\\b(\\d{1,2})(?:st|nd|rd|th)\\b", QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression reNumSep("\\s*[.\\-/]+\\s*");
	static const QRegularExpression reTextSep("[.\\-/]+");

	s.remove(reParen);
	s.replace(reOrdinal, QStringLiteral("\\1"));
	s.remove(QLatin1Char(','));
	s = s.simplified();

	const QStringList parts = s.split(reNumSep, Qt::SkipEmptyParts);
	if (parts.size() >= 1 && parts.size() <= 3)
	{
		bool allDigits = true;
		int v[3] = {};
		for (int i = 0; i < parts.size(); ++i)
		{
			bool ok = false;
			v[i] = parts[i].toInt(&ok);
			if (!ok || v[i] < 0 || parts[i].startsWith(QLatin1Char('+')))
			{
				allDigits = false;
				break;
			}
		}
		if (allDigits)
		{
			if (parts.size() == 3)
			{
				int d = v[0], m = v[1], y = v[2];
				if (parts[0].size() == 4)
				{
					y = v[0]; m = v[1]; d = v[2];
				}
				else
				{
					if (parts[2].size() == 2)
						y += (y >= 70 ? 1900 : 2000);
					else if (parts[2].size() != 4)
						y = 0;
					if (d <= 12 && m > 12)
						std::swap(d, m);
				}
				if (const QDate date(y, m, d); date.isValid())
					return stdStr(date.toString(QStringLiteral("dd-MM-yyyy")));
			}
			else if (parts.size() == 2)
			{
				int y = 0, m = 0;
				if (parts[0].size() == 4) { y = v[0]; m = v[1]; }
				else if (parts[1].size() == 4) { m = v[0]; y = v[1]; }
				if (const QDate date(y, m, 1); date.isValid())
					return stdStr(date.toString(QStringLiteral("MM-yyyy")));
			}
			else if (parts[0].size() == 4 && v[0] >= 1900 && v[0] <= 2099)
			{
				return stdStr(parts[0]);
			}
		}
	}

	QString textDate = s;
	textDate.replace(reTextSep, QStringLiteral(" "));
	textDate = textDate.simplified();

	const QLocale cLoc = QLocale::c();
	static const char* const kFullFormats[] = {
		"MMMM d yyyy", "MMM d yyyy", "d MMMM yyyy", "d MMM yyyy", "yyyy MMMM d", "yyyy MMM d"
	};
	for (const char* pat : kFullFormats)
	{
		if (const QDate date = cLoc.toDate(textDate, QLatin1String(pat)); date.isValid())
			return stdStr(date.toString(QStringLiteral("dd-MM-yyyy")));
	}

	static const char* const kMonthYearFormats[] = {
		"MMMM yyyy", "MMM yyyy", "yyyy MMMM", "yyyy MMM"
	};
	for (const char* pat : kMonthYearFormats)
	{
		if (const QDate date = cLoc.toDate(textDate, QLatin1String(pat)); date.isValid())
			return stdStr(date.toString(QStringLiteral("MM-yyyy")));
	}

	return "Unknown";
}

std::string sanitizeFolderName(const std::string& name)
{
	QString clean = qStr(name).trimmed();
	clean.replace(QRegularExpression("[<>:\"/\\\\|?*\\x00-\\x1F]"), "_");
	clean.replace(QRegularExpression("\\s+"), "_");
	while (clean.startsWith('.') || clean.startsWith(' '))
		clean.remove(0, 1);
	while (clean.endsWith('.') || clean.endsWith(' '))
		clean.chop(1);
	if (clean.size() > 120)
		clean.truncate(120);
	while (clean.endsWith('.') || clean.endsWith(' '))
		clean.chop(1);
	if (clean.isEmpty())
		clean = QStringLiteral("profile");

	const QString baseUpper = clean.section('.', 0, 0).toUpper();
	static const QSet<QString> kReservedNames = {
		QStringLiteral("CON"), QStringLiteral("PRN"), QStringLiteral("AUX"), QStringLiteral("NUL"),
		QStringLiteral("COM1"), QStringLiteral("COM2"), QStringLiteral("COM3"), QStringLiteral("COM4"),
		QStringLiteral("COM5"), QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"), QStringLiteral("COM9"),
		QStringLiteral("LPT1"), QStringLiteral("LPT2"), QStringLiteral("LPT3"), QStringLiteral("LPT4"),
		QStringLiteral("LPT5"), QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"), QStringLiteral("LPT9")
	};
	if (kReservedNames.contains(baseUpper))
		clean.prepend(QLatin1Char('_'));

	return stdStr(clean);
}

std::string findBestDefaultIWADPath(const std::vector<Profile>& existingProfiles)
{
	for (const auto& p : existingProfiles)
	{
		if (p.isIWAD && !p.iwadPath.empty() && QFileInfo::exists(qStr(p.iwadPath)))
			return p.iwadPath;
	}
	for (const auto& w : g_discoveredEngineIWads)
	{
		if (!w.path.empty() && QFileInfo::exists(qStr(w.path)))
			return w.path;
	}
	return {};
}

QStringList Profile::buildLaunchArguments(LaunchTargetMode mode, const std::string& launcherLanguage, bool forceLauncherLanguage) const
{
	QStringList args;
	const bool isJoin = (mode == LaunchTargetMode::Join);

	const QString normIwad = iwadPath.empty() ? QString() : normalizeSlashPath(qStr(iwadPath));
	if (!normIwad.isEmpty())
		args << "-iwad" << qStr(iwadPath);

	QSet<QString> seenFiles;
	if (!normIwad.isEmpty())
		seenFiles.insert(normalizePathKey(normIwad));

	QSet<QString> disabledSet;
	for (const auto& dm : disabledMods)
	{
		if (!dm.empty())
			disabledSet.insert(normalizePathKey(qStr(dm)));
	}

	if (!isIWAD && !pwadPath.empty())
	{
		const QString pwad = qStr(pwadPath);
		const QString key = normalizePathKey(pwad);
		if (!seenFiles.contains(key))
		{
			appendModArg(args, pwad);
			seenFiles.insert(key);
		}
	}

	for (const auto& m : mods)
	{
		if (m.empty())
			continue;
		const QString modQ = qStr(m);
		const QString key = normalizePathKey(modQ);
		if (disabledSet.contains(key))
			continue;
		if (!seenFiles.contains(key))
		{
			appendModArg(args, modQ);
			seenFiles.insert(key);
		}
	}

	if (!configFilePath.empty())
		args << "-config" << qStr(configFilePath);
	if (!saveDirPath.empty())
		args << "-savedir" << qStr(saveDirPath);
	if (!screenshotDirPath.empty())
		args << "-shotdir" << qStr(screenshotDirPath);

	if (fullscreen >= 0)
		args << "+set" << "vid_fullscreen" << (fullscreen ? "1" : "0");
	if (vsync >= 0)
		args << "+set" << "vid_vsync" << (vsync ? "1" : "0");
	args << "+set" << "i_loadsupportwad" << (loadSupportWads ? "1" : "0");
	if (enableDynLights >= 0)
		args << "+set" << "r_dynlights" << (enableDynLights ? "1" : "0");
	if (enableShadowmaps >= 0)
		args << "+set" << "gl_light_shadowmap" << (enableShadowmaps ? "1" : "0");
	if (fileLoadStrictness >= 0)
		args << "+set" << "i_exit_on_not_found" << QString::number(fileLoadStrictness);

	args << "+set" << "disableautoload" << (disableAutoload ? "1" : "0");
	if (disableAutoload)
		args << "-noautoload";

	if (renderingAPI >= 0)
		args << "+set" << "vid_preferbackend" << QString::number(std::clamp(renderingAPI, 0, 2));
	args << "+set" << "autoloadlights" << (extraLights ? "1" : "0");
	args << "+set" << "autoloadbrightmaps" << (extraBrightmaps ? "1" : "0");
	args << "+set" << "autoloadwidescreen" << (extraWidescreen ? "1" : "0");

	if (!isJoin)
	{
		if (launchParameters == 1 && !selectedLaunchMap.empty())
		{
			const QString mapTrimmed = qStr(selectedLaunchMap).trimmed();
			const QStringList warpTokens = mapTrimmed.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
			bool allNonNegDigits = !warpTokens.isEmpty() && warpTokens.size() <= 2;
			for (const auto& tok : warpTokens)
			{
				bool ok = false;
				const int val = tok.toInt(&ok);
				if (!ok || val < 0)
				{
					allNonNegDigits = false;
					break;
				}
			}
			if (allNonNegDigits)
			{
				args << "-warp";
				args << warpTokens;
			}
			else
			{
				args << "+map" << mapTrimmed;
			}
		}
		else if (launchParameters == 2 && !selectedLaunchSave.empty())
		{
			QString saveArg = normalizeSlashPath(qStr(selectedLaunchSave).trimmed());
			if (QFileInfo(saveArg).isAbsolute() && !saveDirPath.empty())
			{
				const QString cleanSaveDir = normalizeSlashPath(QFileInfo(qStr(saveDirPath)).absoluteFilePath());
				const QString cleanSaveFile = normalizeSlashPath(QFileInfo(saveArg).absoluteFilePath());
				QString rel;
				if (isPathInsideBase(cleanSaveFile, cleanSaveDir, rel))
					saveArg = rel;
			}
			args << "-loadgame" << saveArg;
		}
		else if (launchParameters == 3 && !selectedLaunchDemoPlayback.empty())
		{
			args << "-playdemo" << resolveRelativeToDir(qStr(selectedLaunchDemoPlayback), qStr(demoDirPath));
		}
	}

	if (recordDemo && !selectedLaunchDemoRecord.empty() && (isJoin || launchParameters != 3))
	{
		args << "-record" << resolveRelativeToDir(qStr(selectedLaunchDemoRecord), qStr(demoDirPath));
	}

	if (!isJoin)
	{
		if (difficulty > 0)
			args << "-skill" << QString::number(std::clamp(difficulty, 1, 5));

		if (!complevel.empty())
			args << "-complevel" << qStr(complevel);
	}

	if (mode == LaunchTargetMode::Host)
	{
		const int players = std::clamp(maxPlayers, 1, 64);
		args << "-host" << QString::number(players);
		if (hostPort > 0 && hostPort <= 65535)
			args << "-port" << QString::number(hostPort);
		const int clampedTicRate = std::clamp(hostTicRate, 0, 2);
		if (clampedTicRate > 0)
			args << "-dup" << QString::number(clampedTicRate + 1);
		if (hostExtraTic)
			args << "-extratic";

		switch (hostGamemode)
		{
		case 1:
			args << "-coop";
			break;
		case 2:
			args << (hostAltDeathmatch ? "-altdeath" : "-deathmatch");
			break;
		case 3:
			args << (hostAltDeathmatch ? "-altdeath" : "-deathmatch");
			args << "+set" << "teamplay" << "1";
			args << "+set" << "team" << QString::number(std::clamp(hostTeam, 0, 255));
			break;
		default:
			break;
		}
	}
	else if (isJoin)
	{
		QString target = qStr(remoteAddress).trimmed();
		if (!target.isEmpty())
		{
			if (remotePort > 0 && remotePort <= 65535)
			{
				const bool hasBracketedIpv6 = target.startsWith('[') && target.contains(']');
				if (hasBracketedIpv6)
				{
					const int closeBracket = target.indexOf(']');
					if (target.indexOf(':', closeBracket + 1) < 0)
						target += ":" + QString::number(remotePort);
				}
				else if (target.count(':') > 1)
				{
					target = "[" + target + "]:" + QString::number(remotePort);
				}
				else if (!target.contains(':'))
				{
					target += ":" + QString::number(remotePort);
				}
			}
			args << "-join" << target;
		}
		const int clampedTeam = std::clamp(remoteTeam, 0, 255);
		if (clampedTeam < 255)
			args << "+set" << "team" << QString::number(clampedTeam);
	}

	if (!isJoin)
	{
		uint32_t effDmflags = dmflags;
		uint32_t effDmflags2 = dmflags2;
		uint32_t effDmflags3 = dmflags3;
		if (fastMonsters)
			effDmflags |= DF_FAST_MONSTERS;
		if (respawnMonsters)
			effDmflags |= DF_MONSTERS_RESPAWN;
		if (noMonsters)
			effDmflags |= DF_NO_MONSTERS;
		if (allowMultiplayerItems)
			effDmflags2 |= DF2_ALWAYS_SPAWN_MULTI;
		if (pistolStartAllLevels)
			effDmflags3 |= DF3_PISTOL_START;

		const bool hasHostModeDefaults = (mode == LaunchTargetMode::Host && hostGamemode >= 1 && hostGamemode <= 3);
		if (alwaysApplyDMFlags)
		{
			args << "+set" << "alwaysapplydmflags" << "1";
			if (!hasHostModeDefaults || effDmflags != 0)
				args << "+set" << "dmflags" << QString::number(effDmflags);
			if (!hasHostModeDefaults || effDmflags2 != 0)
				args << "+set" << "dmflags2" << QString::number(effDmflags2);
			if (!hasHostModeDefaults || effDmflags3 != 0)
				args << "+set" << "dmflags3" << QString::number(effDmflags3);
		}
		else
		{
			constexpr uint32_t cliDmMask = DF_FAST_MONSTERS | DF_MONSTERS_RESPAWN | DF_NO_MONSTERS;
			if ((effDmflags & ~cliDmMask) != 0)
			{
				args << "+set" << "dmflags" << QString::number(effDmflags);
			}
			else
			{
				if ((effDmflags & DF_FAST_MONSTERS) != 0)
					args << "-fast";
				if ((effDmflags & DF_MONSTERS_RESPAWN) != 0)
					args << "-respawn";
				if ((effDmflags & DF_NO_MONSTERS) != 0)
					args << "-nomonsters";
			}
			if (effDmflags2 == DF2_ALWAYS_SPAWN_MULTI)
				args << "+set" << "sv_alwaysspawnmulti" << "1";
			else if (effDmflags2 != 0)
				args << "+set" << "dmflags2" << QString::number(effDmflags2);

			if (effDmflags3 == DF3_PISTOL_START)
				args << "+set" << "sv_pistolstart" << "1";
			else if (effDmflags3 != 0)
				args << "+set" << "dmflags3" << QString::number(effDmflags3);
		}

		if (alwaysApplyCompatFlags)
			args << "+set" << "alwaysapplycompatflags" << "1";
		const int matchedCompatMode = findMatchingCompatModeId(compatflags, compatflags2);
		if (matchedCompatMode > 0)
		{
			args << "-compatmode" << QString::number(matchedCompatMode);
		}
		else if (compatflags != 0 || compatflags2 != 0)
		{
			args << "+set" << "compatflags" << QString::number(compatflags);
			args << "+set" << "compatflags2" << QString::number(compatflags2);
		}
		else if (alwaysApplyCompatFlags)
		{
			args << "-compatmode" << "0";
		}
	}

	if (!playerName.empty())
		args << "+set" << "name" << qStr(playerName);
	if (!playerClass.empty())
		args << "+playerclass" << qStr(playerClass);
	if (playerGender == 1)
		args << "+set" << "gender" << "male";
	else if (playerGender == 2)
		args << "+set" << "gender" << "female";
	else if (playerGender == 3)
		args << "+set" << "gender" << "neutral";
	std::string effectiveLanguage;
	if (!wadLanguage.empty() && wadLanguage != "default")
		effectiveLanguage = wadLanguage;
	else if (forceLauncherLanguage && !launcherLanguage.empty() && launcherLanguage != "default")
		effectiveLanguage = launcherLanguage;
	if (!effectiveLanguage.empty())
		args << "+set" << "language" << qStr(effectiveLanguage);

	if (!appendAdditionalParameters.empty())
		args << QProcess::splitCommand(qStr(appendAdditionalParameters));

	return args;
}

std::string Profile::giveLaunchCommand(LaunchTargetMode mode, const std::string& launcherLanguage, bool forceLauncherLanguage) const
{
	return formatLaunchCommand(buildLaunchArguments(mode, launcherLanguage, forceLauncherLanguage));
}

LauncherConfig loadLauncherConfig()
{
	LauncherConfig cfg;
	QFile f(qStr(LauncherConst::CONFIG_FILE));
	if (!f.open(QIODevice::ReadOnly))
		return cfg;

	const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
	if (!doc.isObject())
		return cfg;

	const QJsonObject obj = doc.object();
	if (obj.contains("language"))
		cfg.language = stdStr(obj["language"].toString());
	if (obj.contains("theme"))
		cfg.theme = stdStr(obj["theme"].toString());
	if (obj.contains("banner"))
	{
		const QString rawBanner = obj["banner"].toString();
		if (rawBanner.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive))
		{
			const std::string resolved = fromStoredPath(rawBanner.mid(5), {});
			cfg.banner = resolved.empty() ? std::string(LauncherConst::DEFAULT_BANNER) : ("file:" + resolved);
		}
		else
		{
			cfg.banner = stdStr(rawBanner);
		}
	}
	if (obj.contains("hideWhilePlaying"))
		cfg.hideWhilePlaying = obj["hideWhilePlaying"].toBool(false);
	if (obj.contains("showReleaseNotes"))
		cfg.showReleaseNotes = obj["showReleaseNotes"].toBool(true);
	if (obj.contains("maximized"))
		cfg.maximized = obj["maximized"].toBool(false);
	if (obj.contains("dontAskAgain"))
		cfg.dontAskAgain = obj["dontAskAgain"].toBool(false);
	if (obj.contains("lastSelectedProfile"))
		cfg.lastSelectedProfile = fromStoredPath(obj["lastSelectedProfile"].toString(), {});
	if (obj.contains("lastSelectedRow"))
		cfg.lastSelectedRow = obj["lastSelectedRow"].toInt(0);
	if (obj.contains("sortColumn"))
		cfg.sortColumn = obj["sortColumn"].toInt(-1);
	if (obj.contains("sortDescending"))
		cfg.sortDescending = obj["sortDescending"].toBool(false);
	if (obj.contains("splitterTopSize"))
		cfg.splitterTopSize = obj["splitterTopSize"].toInt(0);
	if (obj.contains("splitterBottomSize"))
		cfg.splitterBottomSize = obj["splitterBottomSize"].toInt(0);
	return cfg;
}

void saveLauncherConfig(const LauncherConfig& cfg)
{
	QDir().mkpath(qStr(LauncherConst::ROOT_DIR));
	QJsonObject obj;
	obj["language"] = qStr(cfg.language);
	obj["theme"] = qStr(cfg.theme);
	const QString bannerQ = qStr(cfg.banner);
	if (bannerQ.startsWith(QStringLiteral("file:"), Qt::CaseInsensitive))
		obj["banner"] = QStringLiteral("file:") + toStoredPath(stdStr(bannerQ.mid(5)), {});
	else
		obj["banner"] = bannerQ;
	obj["hideWhilePlaying"] = cfg.hideWhilePlaying;
	obj["showReleaseNotes"] = cfg.showReleaseNotes;
	obj["maximized"] = cfg.maximized;
	obj["dontAskAgain"] = cfg.dontAskAgain;
	obj["lastSelectedProfile"] = toStoredPath(cfg.lastSelectedProfile, {});
	obj["lastSelectedRow"] = cfg.lastSelectedRow;
	obj["sortColumn"] = cfg.sortColumn;
	obj["sortDescending"] = cfg.sortDescending;
	obj["splitterTopSize"] = cfg.splitterTopSize;
	obj["splitterBottomSize"] = cfg.splitterBottomSize;

	atomicWriteFile(qStr(LauncherConst::CONFIG_FILE), QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

void createDefaultDirectoryStructure(Profile& profile)
{
	QDir().mkpath(qStr(LauncherConst::PROFILE_DIR));

	QString folderPath;
	if (!profile.filePath.empty())
		folderPath = QFileInfo(qStr(profile.filePath)).absolutePath();
	else
		folderPath = allocateUniqueProfileFolder(profile.title);

	QDir dir(folderPath);
	dir.mkpath(".");
	dir.mkpath("saves");
	dir.mkpath("screenshots");
	dir.mkpath("demos");
	dir.mkpath("mods");

	if (profile.configFilePath.empty())
		profile.configFilePath = stdStr(dir.filePath("uzdoom.ini"));
	if (profile.saveDirPath.empty())
		profile.saveDirPath = stdStr(dir.filePath("saves"));
	if (profile.screenshotDirPath.empty())
		profile.screenshotDirPath = stdStr(dir.filePath("screenshots"));
	if (profile.demoDirPath.empty())
		profile.demoDirPath = stdStr(dir.filePath("demos"));
	if (profile.filePath.empty())
		profile.filePath = stdStr(dir.filePath("profile.Uzdoomprofile"));
}

bool saveProfileToDisk(Profile& profile)
{
	if (profile.filePath.empty())
		createDefaultDirectoryStructure(profile);

	QFileInfo fi(qStr(profile.filePath));
	const QString profFolder = fi.absolutePath();
	QDir().mkpath(profFolder);

	resolveProfilePathsInPlace(profile, profFolder);
	const QJsonObject obj = serializeProfileToJson(profile, profFolder);
	return atomicWriteFile(qStr(profile.filePath), QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

namespace
{
	void parseProfileFromJsonObject(const QJsonObject& obj, const std::string& path, Profile& p)
	{
		const QString profFolder = QFileInfo(qStr(path)).absolutePath();

		p = Profile{};
		p.filePath = path;

		p.title = stdStr(obj["title"].toString("New Profile"));
		p.author = stdStr(obj["author"].toString("Unknown"));
		p.releaseDate = normalizeReleaseDate(stdStr(obj["releaseDate"].toString("Unknown")));
		p.description = stdStr(obj["description"].toString());
		p.lastPlayed = stdStr(obj["lastPlayed"].toString("Never"));
		p.playtime = static_cast<uint64_t>(std::max<qint64>(0, obj["playtime"].toInteger(0)));
		p.orderIndex = obj["orderIndex"].toInt(-1);
		p.favorite = obj["favorite"].toBool(false);
		p.coverImagePath = fromStoredPath(obj["coverImagePath"].toString(), profFolder);
		p.coverChecked = obj["coverChecked"].toBool(!p.coverImagePath.empty());

		p.isIWAD = obj["isIWAD"].toBool(false);
		p.iwadPath = fromStoredPath(obj["iwadPath"].toString(), profFolder);
		p.pwadPath = fromStoredPath(obj["pwadPath"].toString(), profFolder);
		const QJsonArray modsArr = obj["mods"].toArray();
		for (const auto& v : modsArr)
		{
			if (v.isString() && !v.toString().isEmpty())
				p.mods.push_back(fromStoredPath(v.toString(), profFolder));
		}
		const QJsonArray disabledModsArr = obj["disabledMods"].toArray();
		for (const auto& v : disabledModsArr)
		{
			if (v.isString() && !v.toString().isEmpty())
				p.disabledMods.push_back(fromStoredPath(v.toString(), profFolder));
		}
		p.copyModsToProfile = obj["copyModsToProfile"].toBool(true);

		p.launchParameters = std::clamp(obj["launchParameters"].toInt(0), 0, 3);
		if (obj["selectedLaunchMap"].isDouble())
		{
			const int legacyMap = obj["selectedLaunchMap"].toInt(0);
			if (legacyMap > 0)
				p.selectedLaunchMap = std::to_string(legacyMap);
		}
		else
		{
			p.selectedLaunchMap = stdStr(obj["selectedLaunchMap"].toString());
		}
		p.selectedLaunchSave = fromStoredPath(obj["selectedLaunchSave"].toString(), profFolder, true);
		p.selectedLaunchDemoPlayback = fromStoredPath(obj["selectedLaunchDemoPlayback"].toString(), profFolder, true);
		p.recordDemo = obj["recordDemo"].toBool(false);
		p.selectedLaunchDemoRecord = fromStoredPath(obj["selectedLaunchDemoRecord"].toString(), profFolder, true);

		p.difficulty = std::clamp(obj["difficulty"].toInt(0), 0, 5);
		p.fastMonsters = obj["fastMonsters"].toBool(false);
		p.respawnMonsters = obj["respawnMonsters"].toBool(false);
		p.noMonsters = obj["noMonsters"].toBool(false);
		p.allowMultiplayerItems = obj["allowMultiplayerItems"].toBool(false);
		p.pistolStartAllLevels = obj["pistolStartAllLevels"].toBool(false);

		p.playerName = stdStr(obj["playerName"].toString());
		p.playerClass = stdStr(obj["playerClass"].toString());
		p.playerGender = std::clamp(obj["playerGender"].toInt(0), 0, 3);
		p.wadLanguage = stdStr(obj["wadLanguage"].toString("default"));

		p.compatLevel = obj["compatLevel"].toInt(0);
		p.complevel = stdStr(obj["complevel"].toString().trimmed().toLower());
		p.alwaysApplyDMFlags = obj["alwaysApplyDMFlags"].toBool(false);
		p.alwaysApplyCompatFlags = obj["alwaysApplyCompatFlags"].toBool(false);
		p.dmflags = static_cast<uint32_t>(obj["dmflags"].toInteger(0));
		p.dmflags2 = static_cast<uint32_t>(obj["dmflags2"].toInteger(0));
		p.dmflags3 = static_cast<uint32_t>(obj["dmflags3"].toInteger(0));
		p.compatflags = static_cast<uint32_t>(obj["compatflags"].toInteger(0));
		p.compatflags2 = static_cast<uint32_t>(obj["compatflags2"].toInteger(0));
		if (p.compatLevel > 0 && p.compatflags == 0 && p.compatflags2 == 0)
		{
			CompatModeInfo cmInfo;
			if (findCompatModeById(p.compatLevel, cmInfo))
			{
				p.compatflags = cmInfo.compatflags;
				p.compatflags2 = cmInfo.compatflags2;
			}
		}

		p.remoteAddress = stdStr(obj["remoteAddress"].toString("127.0.0.1"));
		p.remotePort = std::clamp(obj["remotePort"].toInt(0), 0, 65535);
		p.remoteTeam = std::clamp(obj["remoteTeam"].toInt(255), 0, 255);

		p.hostPort = std::clamp(obj["hostPort"].toInt(0), 0, 65535);
		p.maxPlayers = std::clamp(obj["maxPlayers"].toInt(8), 1, 64);
		p.hostTicRate = std::clamp(obj["hostTicRate"].toInt(0), 0, 2);
		p.hostExtraTic = obj["hostExtraTic"].toBool(false);
		p.hostGamemode = obj["hostGamemode"].toInt(0);
		p.hostAltDeathmatch = obj["hostAltDeathmatch"].toBool(false);
		if (p.hostGamemode == 4)
		{
			p.hostGamemode = 2;
			p.hostAltDeathmatch = true;
		}
		p.hostGamemode = std::clamp(p.hostGamemode, 0, 3);
		p.hostTeam = std::clamp(obj["hostTeam"].toInt(255), 0, 255);

		p.configFilePath = fromStoredPath(obj["configFilePath"].toString(), profFolder);
		p.saveDirPath = fromStoredPath(obj["saveDirPath"].toString(), profFolder);
		p.screenshotDirPath = fromStoredPath(obj["screenshotDirPath"].toString(), profFolder);
		p.demoDirPath = fromStoredPath(obj["demoDirPath"].toString(), profFolder);

		const auto readTriState = [](const QJsonValue& val, int fallback = -1) -> int
		{
			if (val.isBool())
				return val.toBool() ? 1 : 0;
			if (val.isDouble())
				return std::clamp(val.toInt(fallback), -1, 1);
			return fallback;
		};

		p.fullscreen = readTriState(obj["fullscreen"], -1);
		p.vsync = readTriState(obj["vsync"], -1);
		p.loadSupportWads = obj["loadSupportWads"].toBool(true);
		p.disableAutoload = obj["disableAutoload"].toBool(false);
		p.enableDynLights = readTriState(obj["enableDynLights"], -1);
		p.enableShadowmaps = readTriState(obj["enableShadowmaps"], -1);
		p.fileLoadStrictness = obj["fileLoadStrictness"].toInt(-1);
		p.renderingAPI = std::clamp(obj["renderingAPI"].toInt(-1), -1, 2);
		p.extraLights = obj["extraLights"].toBool(true);
		p.extraBrightmaps = obj["extraBrightmaps"].toBool(true);
		p.extraWidescreen = obj["extraWidescreen"].toBool(true);

		p.appendAdditionalParameters = stdStr(obj["appendAdditionalParameters"].toString());
	}
}

bool loadProfileFromDisk(const std::string& path, Profile& p)
{
	QFile f(qStr(path));
	if (!f.open(QIODevice::ReadOnly))
		return false;

	const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
	if (!doc.isObject())
		return false;
	parseProfileFromJsonObject(doc.object(), path, p);
	return true;
}

std::vector<Profile> loadAllProfiles()
{
	std::vector<Profile> profiles;
	const QString profRoot = qStr(LauncherConst::PROFILE_DIR);
	if (!QFileInfo::exists(profRoot))
		return profiles;

	QDir rootDir(profRoot);
	const QFileInfoList subDirs = rootDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
	for (const QFileInfo& sub : subDirs)
	{
		QDir subDir(sub.absoluteFilePath());
		QString chosenMeta;
		QString fallbackJson;
		for (const QString& fname : subDir.entryList(QDir::Files))
		{
			const QString lower = fname.toLower();
			if (lower.endsWith(QStringLiteral(".uzdoomprofile")))
			{
				chosenMeta = subDir.filePath(fname);
				break;
			}
			if (fallbackJson.isEmpty() && lower.endsWith(QStringLiteral(".json")))
				fallbackJson = subDir.filePath(fname);
		}
		if (chosenMeta.isEmpty())
			chosenMeta = fallbackJson;
		if (chosenMeta.isEmpty())
			continue;

		Profile p;
		if (loadProfileFromDisk(stdStr(chosenMeta), p))
		{
			const QString covPath = qStr(p.coverImagePath);
			const bool missingCover = covPath.isEmpty() || !QFileInfo::exists(covPath);
			if (missingCover && !p.coverChecked)
			{
				p.coverChecked = true;
				tryExtractCoverForProfile(p);
				saveProfileToDisk(p);
			}
			profiles.push_back(std::move(p));
		}
	}

	std::sort(profiles.begin(), profiles.end(), [](const Profile& a, const Profile& b)
	{
		if (a.orderIndex >= 0 && b.orderIndex >= 0)
		{
			if (a.orderIndex != b.orderIndex)
				return a.orderIndex < b.orderIndex;
		}
		else if (a.orderIndex >= 0)
		{
			return true;
		}
		else if (b.orderIndex >= 0)
		{
			return false;
		}
		const int titleCmp = qStr(a.title).compare(qStr(b.title), Qt::CaseInsensitive);
		if (titleCmp != 0)
			return titleCmp < 0;
		return a.filePath < b.filePath;
	});

	return profiles;
}

void persistProfileOrdering(std::vector<Profile>& profiles)
{
	for (size_t i = 0; i < profiles.size(); ++i)
	{
		const int desiredIndex = static_cast<int>(i);
		if (profiles[i].orderIndex != desiredIndex || profiles[i].filePath.empty())
		{
			profiles[i].orderIndex = desiredIndex;
			saveProfileToDisk(profiles[i]);
		}
	}
}

void applyProfilePathMapping(Profile& profile, const std::string& oldBaseDir, const std::string& newBaseDir)
{
	const QString oldQ = qStr(oldBaseDir);
	const QString newQ = qStr(newBaseDir);

	auto remapField = [&](std::string& field)
	{
		if (!field.empty())
			field = stdStr(remapSinglePath(qStr(field), oldQ, newQ));
	};

	remapField(profile.iwadPath);
	remapField(profile.pwadPath);
	remapField(profile.coverImagePath);
	remapField(profile.configFilePath);
	remapField(profile.saveDirPath);
	remapField(profile.screenshotDirPath);
	remapField(profile.demoDirPath);
	remapField(profile.selectedLaunchSave);
	remapField(profile.selectedLaunchDemoPlayback);
	remapField(profile.selectedLaunchDemoRecord);

	for (auto& mod : profile.mods)
		remapField(mod);
	for (auto& dmod : profile.disabledMods)
		remapField(dmod);
}

bool cloneProfile(const Profile& source, const std::string& newTitle, Profile& outClone)
{
	if (source.filePath.empty())
		return false;

	const QString srcFolder = QFileInfo(qStr(source.filePath)).absolutePath();
	outClone = source;
	outClone.title = newTitle.empty() ? (source.title + " (Copy)") : newTitle;
	outClone.filePath.clear();
	outClone.orderIndex = -1;
	outClone.lastPlayed = "Never";
	outClone.playtime = 0;

	const QString destFolder = allocateUniqueProfileFolder(outClone.title);

	if (!copyDirectoryRecursively(srcFolder, destFolder, true))
	{
		QDir(destFolder).removeRecursively();
		return false;
	}

	QDir destDir(destFolder);
	for (const QString& oldMeta : destDir.entryList(QDir::Files))
	{
		if (oldMeta.endsWith(QStringLiteral(".uzdoomprofile"), Qt::CaseInsensitive))
			destDir.remove(oldMeta);
	}

	outClone.filePath = stdStr(destDir.filePath("profile.Uzdoomprofile"));
	applyProfilePathMapping(outClone, stdStr(srcFolder), stdStr(destFolder));
	if (!saveProfileToDisk(outClone))
	{
		QDir(destFolder).removeRecursively();
		return false;
	}
	return true;
}

bool deleteProfileDirectory(const Profile& profile)
{
	if (profile.filePath.empty())
		return false;

	const QString folder = QFileInfo(qStr(profile.filePath)).absolutePath();
	const QString normFolder = normalizeSlashPath(folder);
	const QString normRoot = normalizeSlashPath(QFileInfo(qStr(LauncherConst::PROFILE_DIR)).absoluteFilePath());

	QString rel;
	if (!isPathInsideBase(normFolder, normRoot, rel) || rel == QStringLiteral("."))
		return QFile::remove(qStr(profile.filePath));

	return QDir(folder).removeRecursively();
}

namespace
{
	size_t qfileZipReadCb(void* pOpaque, mz_uint64 file_ofs, void* pBuf, size_t n)
	{
		auto* f = static_cast<QFile*>(pOpaque);
		if (!f)
			return 0;
		const qint64 ofs = static_cast<qint64>(file_ofs);
		if (f->pos() != ofs && !f->seek(ofs))
			return 0;
		const qint64 r = f->read(static_cast<char*>(pBuf), static_cast<qint64>(n));
		return r > 0 ? static_cast<size_t>(r) : 0;
	}

	size_t qfileZipWriteCb(void* pOpaque, mz_uint64 file_ofs, const void* pBuf, size_t n)
	{
		auto* f = static_cast<QFile*>(pOpaque);
		if (!f)
			return 0;
		const qint64 ofs = static_cast<qint64>(file_ofs);
		if (f->pos() != ofs && !f->seek(ofs))
			return 0;
		const qint64 w = f->write(static_cast<const char*>(pBuf), static_cast<qint64>(n));
		return w > 0 ? static_cast<size_t>(w) : 0;
	}

	size_t qfileStreamWriteCb(void* pOpaque, mz_uint64, const void* pBuf, size_t n)
	{
		auto* f = static_cast<QFile*>(pOpaque);
		if (!f)
			return 0;
		const qint64 w = f->write(static_cast<const char*>(pBuf), static_cast<qint64>(n));
		return w > 0 ? static_cast<size_t>(w) : 0;
	}
}

bool extractZipArchiveToDir(const QString& zipPath, const QString& destDir, std::vector<QString>* extractedFiles, std::string* errOut)
{
	QFile inFile(zipPath);
	if (!inFile.open(QIODevice::ReadOnly))
	{
		if (errOut)
			*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_OPEN", "Failed to open archive."));
		return false;
	}

	mz_zip_archive zip{};
	zip.m_pRead = qfileZipReadCb;
	zip.m_pIO_opaque = &inFile;
	if (!mz_zip_reader_init(&zip, static_cast<mz_uint64>(inFile.size()), 0))
	{
		if (errOut)
			*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_DIR", "Failed to read archive central directory."));
		return false;
	}

	const mz_uint numFiles = mz_zip_reader_get_num_files(&zip);
	if (numFiles == 0)
	{
		mz_zip_reader_end(&zip);
		if (errOut)
			*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_EMPTY", "Archive is empty."));
		return false;
	}

	const QString cleanDest = normalizeSlashPath(QFileInfo(destDir).absoluteFilePath());
	const QString destPrefix = cleanDest.endsWith('/') ? cleanDest : (cleanDest + '/');
	const Qt::CaseSensitivity cs = launcherPathCaseSensitivity();
	QDir().mkpath(cleanDest);
	for (mz_uint i = 0; i < numFiles; ++i)
	{
		mz_zip_archive_file_stat st{};
		if (!mz_zip_reader_file_stat(&zip, i, &st))
			continue;

		QString entryName = QString::fromUtf8(st.m_filename).replace('\\', '/');
		while (entryName.startsWith('/'))
			entryName.remove(0, 1);
		if (entryName.isEmpty() || entryName.contains(':') || QFileInfo(entryName).isAbsolute())
			continue;
		const QStringList parts = entryName.split('/', Qt::SkipEmptyParts);
		if (parts.isEmpty() || parts.contains(QStringLiteral("..")))
			continue;

		const QString outPath = normalizeSlashPath(QDir(cleanDest).filePath(entryName));
		if (!outPath.startsWith(destPrefix, cs))
			continue;

		if (mz_zip_reader_is_file_a_directory(&zip, i))
		{
			QDir().mkpath(outPath);
			continue;
		}

		QDir().mkpath(QFileInfo(outPath).absolutePath());
		QFile outFile(outPath);
		if (!outFile.open(QIODevice::WriteOnly)
			|| !mz_zip_reader_extract_to_callback(&zip, i, qfileStreamWriteCb, &outFile, 0))
		{
			mz_zip_reader_end(&zip);
			if (errOut)
				*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_ENTRY", "Failed to extract archive entry: %1").arg(entryName));
			return false;
		}
		if (extractedFiles)
			extractedFiles->push_back(outPath);
	}

	mz_zip_reader_end(&zip);
	return true;
}

bool exportProfileToZip(const Profile& profile, const std::string& destZipPath, std::string& errOut)
{
	if (profile.filePath.empty())
	{
		errOut = stdStr(LStr("LAUNCHER_ERR_NO_PROFILE_DIR", "Profile has no directory on disk."));
		return false;
	}

	QFile destFile(qStr(destZipPath));
	if (!destFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		errOut = stdStr(LStr("LAUNCHER_ERR_EXPORT_CREATE", "Could not create export archive."));
		return false;
	}

	const QString profFolder = QFileInfo(qStr(profile.filePath)).absolutePath();
	mz_zip_archive zip{};
	zip.m_pWrite = qfileZipWriteCb;
	zip.m_pIO_opaque = &destFile;
	if (!mz_zip_writer_init(&zip, 0))
	{
		errOut = stdStr(LStr("LAUNCHER_ERR_EXPORT_INIT", "Could not initialize export archive."));
		return false;
	}

	const QByteArray metaBytes = QJsonDocument(serializeProfileToJson(profile, profFolder)).toJson(QJsonDocument::Indented);
	const QString metaFileName = QFileInfo(qStr(profile.filePath)).fileName().isEmpty()
		? QStringLiteral("profile.Uzdoomprofile")
		: QFileInfo(qStr(profile.filePath)).fileName();
	bool ok = mz_zip_writer_add_mem(
		&zip,
		metaFileName.toUtf8().constData(),
		metaBytes.constData(),
		static_cast<size_t>(metaBytes.size()),
		MZ_DEFAULT_COMPRESSION) != 0;
	if (!ok)
		errOut = stdStr(LStr("LAUNCHER_ERR_EXPORT_WRITE", "Failed writing file to export archive: %1").arg(metaFileName));

	const QString destAbs = normalizeSlashPath(QFileInfo(qStr(destZipPath)).absoluteFilePath());
	const QDir baseDir(profFolder);
	QDirIterator it(profFolder, QDir::Files | QDir::Hidden | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
	while (ok && it.hasNext())
	{
		const QString absFile = it.next();
		if (normalizeSlashPath(QFileInfo(absFile).absoluteFilePath()).compare(destAbs, launcherPathCaseSensitivity()) == 0)
			continue;
		QString relPath = baseDir.relativeFilePath(absFile).replace('\\', '/');
		if (relPath.compare(QStringLiteral("last_launch.log"), Qt::CaseInsensitive) == 0
			|| relPath.startsWith(QStringLiteral("logs/"), Qt::CaseInsensitive))
			continue;
		if (!relPath.contains('/')
			&& (relPath.endsWith(QStringLiteral(".uzdoomprofile"), Qt::CaseInsensitive)
				|| relPath.compare(metaFileName, Qt::CaseInsensitive) == 0))
			continue;
		QFile srcFile(absFile);
		if (!srcFile.open(QIODevice::ReadOnly)
			|| !mz_zip_writer_add_read_buf_callback(
				&zip,
				relPath.toUtf8().constData(),
				qfileZipReadCb,
				&srcFile,
				static_cast<mz_uint64>(srcFile.size()),
				nullptr,
				"",
				0,
				MZ_DEFAULT_COMPRESSION,
				nullptr,
				0,
				nullptr,
				0))
		{
			ok = false;
			errOut = stdStr(LStr("LAUNCHER_ERR_EXPORT_WRITE", "Failed writing file to export archive: %1").arg(relPath));
			break;
		}
	}

	if (ok && !mz_zip_writer_finalize_archive(&zip))
	{
		ok = false;
		if (errOut.empty())
			errOut = stdStr(LStr("LAUNCHER_ERR_EXPORT_FINALIZE", "Failed to finalize archive."));
	}
	mz_zip_writer_end(&zip);
	destFile.close();
	if (!ok)
		QFile::remove(qStr(destZipPath));
	return ok;
}

bool importProfileFromZip(const std::string& zipPath, Profile& outProfile, std::string& errOut)
{
	const QString baseName = QFileInfo(qStr(zipPath)).completeBaseName();
	const QString destFolder = allocateUniqueProfileFolder(stdStr(baseName));

	std::vector<QString> extractedFiles;
	if (!extractZipArchiveToDir(qStr(zipPath), destFolder, &extractedFiles, &errOut))
	{
		QDir(destFolder).removeRecursively();
		return false;
	}

	const Qt::CaseSensitivity cs = launcherPathCaseSensitivity();
	const QString cleanDestRoot = normalizeSlashPath(QFileInfo(destFolder).absoluteFilePath());
	QString foundRootProfile;
	QString foundNestedProfile;
	QString foundRootJson;
	for (const QString& outPath : extractedFiles)
	{
		const QString lower = outPath.toLower();
		const QString parentDir = normalizeSlashPath(QFileInfo(outPath).absolutePath());
		const bool isAtRoot = (parentDir.compare(cleanDestRoot, cs) == 0);
		if (lower.endsWith(".uzdoomprofile"))
		{
			if (isAtRoot && foundRootProfile.isEmpty())
				foundRootProfile = outPath;
			else if (foundNestedProfile.isEmpty())
				foundNestedProfile = outPath;
		}
		else if (isAtRoot && lower.endsWith(".json") && foundRootJson.isEmpty())
		{
			foundRootJson = outPath;
		}
	}
	const QString foundMeta = !foundRootProfile.isEmpty()
		? foundRootProfile
		: (!foundNestedProfile.isEmpty() ? foundNestedProfile : foundRootJson);

	if (foundMeta.isEmpty())
	{
		QDir(destFolder).removeRecursively();
		errOut = stdStr(LStr("LAUNCHER_ERR_IMPORT_NO_META", "No profile metadata found inside .uzdp archive."));
		return false;
	}

	QJsonObject rawMetaObj;
	{
		QFile checkMeta(foundMeta);
		const QJsonDocument doc = checkMeta.open(QIODevice::ReadOnly)
			? QJsonDocument::fromJson(checkMeta.readAll())
			: QJsonDocument();
		if (!doc.isObject())
		{
			QDir(destFolder).removeRecursively();
			errOut = stdStr(LStr("LAUNCHER_ERR_IMPORT_INVALID_META", "Profile metadata inside archive is invalid."));
			return false;
		}
		rawMetaObj = doc.object();
	}

	QString finalBaseDir = QFileInfo(destFolder).absoluteFilePath();
	QString finalMetaPath = foundMeta;
	const QString metaParent = QFileInfo(foundMeta).absolutePath();
	const QString normMetaParent = normalizeSlashPath(metaParent);
	if (normMetaParent.compare(cleanDestRoot, cs) != 0)
	{
		QString tempHoist = destFolder + QStringLiteral("_hoist");
		int hoistSuffix = 1;
		while (QFileInfo::exists(tempHoist))
			tempHoist = destFolder + QStringLiteral("_hoist_") + QString::number(++hoistSuffix);

		bool movedOut = QDir().rename(metaParent, tempHoist);
		if (!movedOut)
			movedOut = copyDirectoryRecursively(metaParent, tempHoist, false);

		if (!movedOut)
		{
			QDir(tempHoist).removeRecursively();
			QDir(destFolder).removeRecursively();
			errOut = stdStr(LStr("LAUNCHER_ERR_IMPORT_FLATTEN", "Failed to flatten nested profile directory inside .uzdp archive."));
			return false;
		}

		QDir(destFolder).removeRecursively();
		if (QDir().rename(tempHoist, destFolder))
		{
			finalBaseDir = QFileInfo(destFolder).absoluteFilePath();
		}
		else
		{
			finalBaseDir = QFileInfo(tempHoist).absoluteFilePath();
		}
		finalMetaPath = QDir(finalBaseDir).filePath(QFileInfo(foundMeta).fileName());
	}

	auto inferOldProfileDir = [&]() -> QString
	{
		const QString cleanFinalBase = normalizeSlashPath(finalBaseDir);
		const QString cleanExecDir = normalizeSlashPath(qStr(LauncherConst::EXEC_DIR));
		const QString cleanRootDir = normalizeSlashPath(qStr(LauncherConst::ROOT_DIR));
		const QString cleanProfileRoot = normalizeSlashPath(qStr(LauncherConst::PROFILE_DIR));

		auto isInsideFinalBase = [&](const QString& norm) -> bool
		{
			QString rel;
			return isPathInsideBase(norm, cleanFinalBase, rel);
		};

		auto parentIfLocalCandidate = [&](const QString& rawPath, const QString& expectedLeaf, bool requireExists) -> QString
		{
			const QString trimmed = rawPath.trimmed();
			if (trimmed.isEmpty())
				return {};
			const QString norm = normalizeSlashPath(trimmed);
			if (isInsideFinalBase(norm) || !isCrossPlatformAbsolute(norm))
				return {};
			const int lastSlash = norm.lastIndexOf(QLatin1Char('/'));
			if (lastSlash <= 0)
				return {};
			const QString leaf = norm.mid(lastSlash + 1);
			if (!expectedLeaf.isEmpty() && leaf.compare(expectedLeaf, Qt::CaseInsensitive) != 0)
				return {};
			const QString parent = norm.left(lastSlash);
			if (parent.isEmpty()
				|| (!cleanExecDir.isEmpty() && parent.compare(cleanExecDir, cs) == 0)
				|| (!cleanRootDir.isEmpty() && parent.compare(cleanRootDir, cs) == 0)
				|| (!cleanProfileRoot.isEmpty() && parent.compare(cleanProfileRoot, cs) == 0))
				return {};
			if (requireExists && !QFileInfo::exists(QDir(finalBaseDir).filePath(leaf)))
				return {};
			return parent;
		};

		if (const QString d = parentIfLocalCandidate(rawMetaObj["saveDirPath"].toString(), QStringLiteral("saves"), false); !d.isEmpty())
			return d;
		if (const QString d = parentIfLocalCandidate(rawMetaObj["screenshotDirPath"].toString(), QStringLiteral("screenshots"), false); !d.isEmpty())
			return d;
		if (const QString d = parentIfLocalCandidate(rawMetaObj["demoDirPath"].toString(), QStringLiteral("demos"), false); !d.isEmpty())
			return d;
		if (const QString d = parentIfLocalCandidate(rawMetaObj["configFilePath"].toString(), QStringLiteral("uzdoom.ini"), false); !d.isEmpty())
			return d;
		if (const QString d = parentIfLocalCandidate(rawMetaObj["configFilePath"].toString(), QString(), true); !d.isEmpty())
			return d;
		if (const QString d = parentIfLocalCandidate(rawMetaObj["coverImagePath"].toString(), QString(), true); !d.isEmpty())
			return d;
		return {};
	};
	const QString oldDir = inferOldProfileDir();

	parseProfileFromJsonObject(rawMetaObj, stdStr(finalMetaPath), outProfile);

	if (!oldDir.isEmpty()
		&& normalizeSlashPath(oldDir).compare(normalizeSlashPath(finalBaseDir), cs) != 0)
	{
		applyProfilePathMapping(outProfile, stdStr(oldDir), stdStr(finalBaseDir));
	}
	createDefaultDirectoryStructure(outProfile);
	outProfile.orderIndex = -1;
	if (!saveProfileToDisk(outProfile))
	{
		QDir(finalBaseDir).removeRecursively();
		errOut = stdStr(LStr("LAUNCHER_ERR_IMPORT_SAVE", "Failed to save imported profile."));
		return false;
	}
	return true;
}
