/*
** loader.cpp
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

#include "loader.h"
#include "const.h"

#include "resourcefile.h"

#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QMutex>
#include <QMutexLocker>
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <memory>
#include <unordered_set>

namespace
{
	struct CachedMd5Entry
	{
		qint64 size = -1;
		qint64 mtimeMs = 0;
		std::string md5;
	};

	QMutex& md5CacheMutex()
	{
		static QMutex mutex;
		return mutex;
	}

	QHash<QString, CachedMd5Entry>& md5Cache()
	{
		static QHash<QString, CachedMd5Entry> cache;
		return cache;
	}

	QString normLower(const std::string& s)
	{
		return normalizePathKey(qStr(s));
	}

	const std::string& primaryGameFileOf(const Profile& p)
	{
		static const std::string kEmpty;
		if (p.isIWAD)
			return p.iwadPath;
		if (!p.pwadPath.empty())
			return p.pwadPath;
		if (p.mods.size() == 1)
			return p.mods[0];
		return kEmpty;
	}

	bool hasGameFilePath(const std::vector<Profile>& profiles, const std::string& path)
	{
		const QString target = normLower(path);
		for (const auto& p : profiles)
		{
			const std::string& primary = primaryGameFileOf(p);
			if (!primary.empty() && normLower(primary) == target)
				return true;
		}
		return false;
	}

	bool hasGameFilePathOrHash(const std::vector<Profile>& profiles, const std::string& path, const std::string& md5)
	{
		if (hasGameFilePath(profiles, path))
			return true;
		if (md5.empty())
			return false;

		const QFileInfo targetInfo(qStr(path));
		const qint64 targetSize = targetInfo.exists() ? targetInfo.size() : -1;

		for (const auto& p : profiles)
		{
			const std::string& primary = primaryGameFileOf(p);
			if (primary.empty())
				continue;
			if (targetSize >= 0)
			{
				const QFileInfo existingInfo(qStr(primary));
				if (!existingInfo.exists() || existingInfo.size() != targetSize)
					continue;
			}
			if (calculateFileMD5(primary) == md5)
				return true;
		}
		return false;
	}

	bool hasExtension(const QString& path, const QStringList& exts)
	{
		const QString lower = path.toLower();
		for (const auto& ext : exts)
		{
			if (lower.endsWith(ext))
				return true;
		}
		return false;
	}

	bool isSupportedSidecarTextFile(const QString& fileName)
	{
		const QString lower = fileName.toLower();
		if (lower.endsWith(QStringLiteral(".txt")) || lower.endsWith(QStringLiteral(".md")))
			return true;
		if (lower == QStringLiteral("readme") || lower == QStringLiteral("read_me") || lower == QStringLiteral("read-me"))
			return true;
		return false;
	}

	QString decodeTextFileBytes(const QByteArray& raw)
	{
		const QString utf8 = QString::fromUtf8(raw);
		if (utf8.contains(QChar(0xFFFD)))
			return QString::fromLatin1(raw);
		return utf8;
	}

	void enrichFromTxtSidecar(const QString& filePath, Profile& prof, bool allowAnyFallback, bool overwriteTitle = true, const QString& extraSearchDir = {})
	{
		const QFileInfo fi(filePath);
		const QString stem = fi.completeBaseName().toLower();

		QStringList searchDirs;
		const QString primaryDir = fi.absolutePath();
		if (!primaryDir.isEmpty())
			searchDirs << primaryDir;
		if (!extraSearchDir.isEmpty() && normalizePathKey(extraSearchDir) != normalizePathKey(primaryDir))
			searchDirs << extraSearchDir;

		QString chosen;
		for (const QString& dirPath : searchDirs)
		{
			const QDir dir(dirPath);
			QStringList txtCandidates;
			for (const QString& entry : dir.entryList(QDir::Files))
			{
				if (isSupportedSidecarTextFile(entry))
					txtCandidates << entry;
			}
			if (txtCandidates.isEmpty())
				continue;

			std::sort(txtCandidates.begin(), txtCandidates.end(), [](const QString& a, const QString& b)
			{
				return a.compare(b, Qt::CaseInsensitive) < 0;
			});

			for (const QString& c : txtCandidates)
			{
				if (QFileInfo(c).completeBaseName().toLower() == stem)
				{
					chosen = dir.filePath(c);
					break;
				}
			}
			if (!chosen.isEmpty())
				break;
			if (allowAnyFallback && chosen.isEmpty())
				chosen = dir.filePath(txtCandidates.first());
		}

		if (chosen.isEmpty())
			return;

		QFile tf(chosen);
		if (!tf.open(QIODevice::ReadOnly))
			return;

		const QString text = decodeTextFileBytes(tf.read(65536)).replace(QStringLiteral("\r\n"), QStringLiteral("\n")).replace(QLatin1Char('\r'), QLatin1Char('\n'));
		auto matchField = [&](const QString& pattern) -> QString
		{
			QRegularExpression re(pattern, QRegularExpression::CaseInsensitiveOption | QRegularExpression::MultilineOption);
			QRegularExpressionMatch m = re.match(text);
			return m.hasMatch() ? m.captured(1).trimmed() : QString();
		};

		const QString title = matchField(QStringLiteral("^[ \\t]*Title[ \\t]*:[ \\t]*([^\\r\\n]+)$"));
		const QString author = matchField(QStringLiteral("^[ \\t]*Authors?[ \\t]*:[ \\t]*([^\\r\\n]+)$"));
		const QString releaseDate = matchField(QStringLiteral("^[ \\t]*Release[ \\t]+date[ \\t]*:[ \\t]*([^\\r\\n]+)$"));
		if (overwriteTitle && !title.isEmpty())
			prof.title = stdStr(title);
		if (!author.isEmpty())
			prof.author = stdStr(author);
		if (!releaseDate.isEmpty())
			prof.releaseDate = normalizeReleaseDate(stdStr(releaseDate));
		if (prof.description.empty() && !text.trimmed().isEmpty())
			prof.description = stdStr(text.left(16000).trimmed());
	}

	uint16_t readLE16(const uint8_t* p)
	{
		return static_cast<uint16_t>(p[0] | (static_cast<uint16_t>(p[1]) << 8));
	}

	uint32_t readLE32(const uint8_t* p)
	{
		return static_cast<uint32_t>(p[0])
			| (static_cast<uint32_t>(p[1]) << 8)
			| (static_cast<uint32_t>(p[2]) << 16)
			| (static_cast<uint32_t>(p[3]) << 24);
	}

	constexpr uint8_t kDefaultDoomPlaypal[768] = {
		  0,   0,   0,  31,  23,  11,  23,  15,   7,  75,  75,  75,
		255, 255, 255,  27,  27,  27,  19,  19,  19,  11,  11,  11,
		  7,   7,   7,  47,  55,  31,  35,  43,  15,  23,  31,   7,
		 15,  23,   0,  79,  59,  43,  71,  51,  35,  63,  43,  27,
		255, 183, 183, 247, 171, 171, 243, 163, 163, 235, 151, 151,
		231, 143, 143, 223, 135, 135, 219, 123, 123, 211, 115, 115,
		203, 107, 107, 199,  99,  99, 191,  91,  91, 187,  87,  87,
		179,  79,  79, 175,  71,  71, 167,  63,  63, 163,  59,  59,
		155,  51,  51, 151,  47,  47, 143,  43,  43, 139,  35,  35,
		131,  31,  31, 127,  27,  27, 119,  23,  23, 115,  19,  19,
		107,  15,  15, 103,  11,  11,  95,   7,   7,  91,   7,   7,
		 83,   7,   7,  79,   0,   0,  71,   0,   0,  67,   0,   0,
		255, 235, 223, 255, 227, 211, 255, 219, 199, 255, 211, 187,
		255, 207, 179, 255, 199, 167, 255, 191, 155, 255, 187, 147,
		255, 179, 131, 247, 171, 123, 239, 163, 115, 231, 155, 107,
		223, 147,  99, 215, 139,  91, 207, 131,  83, 203, 127,  79,
		191, 123,  75, 179, 115,  71, 171, 111,  67, 163, 107,  63,
		155,  99,  59, 143,  95,  55, 135,  87,  51, 127,  83,  47,
		119,  79,  43, 107,  71,  39,  95,  67,  35,  83,  63,  31,
		 75,  55,  27,  63,  47,  23,  51,  43,  19,  43,  35,  15,
		239, 239, 239, 231, 231, 231, 223, 223, 223, 219, 219, 219,
		211, 211, 211, 203, 203, 203, 199, 199, 199, 191, 191, 191,
		183, 183, 183, 179, 179, 179, 171, 171, 171, 167, 167, 167,
		159, 159, 159, 151, 151, 151, 147, 147, 147, 139, 139, 139,
		131, 131, 131, 127, 127, 127, 119, 119, 119, 111, 111, 111,
		107, 107, 107,  99,  99,  99,  91,  91,  91,  87,  87,  87,
		 79,  79,  79,  71,  71,  71,  67,  67,  67,  59,  59,  59,
		 55,  55,  55,  47,  47,  47,  39,  39,  39,  35,  35,  35,
		119, 255, 111, 111, 239, 103, 103, 223,  95,  95, 207,  87,
		 91, 191,  79,  83, 175,  71,  75, 159,  63,  67, 147,  55,
		 63, 131,  47,  55, 115,  43,  47,  99,  35,  39,  83,  27,
		 31,  67,  23,  23,  51,  15,  19,  35,  11,  11,  23,   7,
		191, 167, 143, 183, 159, 135, 175, 151, 127, 167, 143, 119,
		159, 135, 111, 155, 127, 107, 147, 123,  99, 139, 115,  91,
		131, 107,  87, 123,  99,  79, 119,  95,  75, 111,  87,  67,
		103,  83,  63,  95,  75,  55,  87,  67,  51,  83,  63,  47,
		159, 131,  99, 143, 119,  83, 131, 107,  75, 119,  95,  63,
		103,  83,  51,  91,  71,  43,  79,  59,  35,  67,  51,  27,
		123, 127,  99, 111, 115,  87, 103, 107,  79,  91,  99,  71,
		 83,  87,  59,  71,  79,  51,  63,  71,  43,  55,  63,  39,
		255, 255, 115, 235, 219,  87, 215, 187,  67, 195, 155,  47,
		175, 123,  31, 155,  91,  19, 135,  67,   7, 115,  43,   0,
		255, 255, 255, 255, 219, 219, 255, 187, 187, 255, 155, 155,
		255, 123, 123, 255,  95,  95, 255,  63,  63, 255,  31,  31,
		255,   0,   0, 239,   0,   0, 227,   0,   0, 215,   0,   0,
		203,   0,   0, 191,   0,   0, 179,   0,   0, 167,   0,   0,
		155,   0,   0, 139,   0,   0, 127,   0,   0, 115,   0,   0,
		103,   0,   0,  91,   0,   0,  79,   0,   0,  67,   0,   0,
		231, 231, 255, 199, 199, 255, 171, 171, 255, 143, 143, 255,
		115, 115, 255,  83,  83, 255,  55,  55, 255,  27,  27, 255,
		  0,   0, 255,   0,   0, 227,   0,   0, 203,   0,   0, 179,
		  0,   0, 155,   0,   0, 131,   0,   0, 107,   0,   0,  83,
		255, 255, 255, 255, 235, 219, 255, 215, 187, 255, 199, 155,
		255, 179, 123, 255, 163,  91, 255, 143,  59, 255, 127,  27,
		243, 115,  23, 235, 111,  15, 223, 103,  15, 215,  95,  11,
		203,  87,   7, 195,  79,   0, 183,  71,   0, 175,  67,   0,
		255, 255, 255, 255, 255, 215, 255, 255, 179, 255, 255, 143,
		255, 255, 107, 255, 255,  71, 255, 255,  35, 255, 255,   0,
		167,  63,   0, 159,  55,   0, 147,  47,   0, 135,  35,   0,
		 79,  59,  39,  67,  47,  27,  55,  35,  19,  47,  27,  11,
		  0,   0,  83,   0,   0,  71,   0,   0,  59,   0,   0,  47,
		  0,   0,  35,   0,   0,  23,   0,   0,  11,   0,   0,   0,
		255, 159,  67, 255, 231,  75, 255, 123, 255, 255,   0, 255,
		207,   0, 207, 159,   0, 155, 111,   0, 107, 167, 107, 107,
	};

	bool isResourceContainerCandidate(const QString& filePath)
	{
		if (filePath.isEmpty())
			return false;
		const QString lower = filePath.toLower();
		if (hasExtension(lower, {".deh", ".bex", ".cfg", ".txt", ".ini", ".lmp"}))
			return false;
		return QFileInfo::exists(filePath) && QFileInfo(filePath).isFile();
	}

	QImage applyDoomAspectCorrection(QImage img)
	{
		if (img.isNull())
			return img;
		if (img.width() == 320 && img.height() == 200)
		{
			const QImage integerUpscaled = img.scaled(1600, 1200, Qt::IgnoreAspectRatio, Qt::FastTransformation);
			return integerUpscaled.scaled(640, 480, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		}
		if (img.width() == 640 && img.height() == 400)
			return img.scaled(640, 480, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		return img;
	}

	QImage decodeDoomPatchOrRaw(const QByteArray& data, const uint8_t palette[768])
	{
		if (data.isEmpty())
			return {};

		QImage stdImg = QImage::fromData(reinterpret_cast<const uchar*>(data.constData()), data.size());
		if (!stdImg.isNull() && stdImg.width() > 0 && stdImg.height() > 0)
			return applyDoomAspectCorrection(stdImg);

		if (data.size() >= 13)
		{
			const auto* raw = reinterpret_cast<const uint8_t*>(data.constData());
			const uint32_t totalLen = static_cast<uint32_t>(data.size());
			const int width = readLE16(raw);
			const int height = readLE16(raw + 2);
			const int leftOffset = static_cast<int16_t>(readLE16(raw + 4));
			const int topOffset = static_cast<int16_t>(readLE16(raw + 6));
			const uint32_t minHeaderSize = static_cast<uint32_t>(width) * 4u + 8u;

			if (width > 0 && width <= 2048 && height > 0 && height <= 2048
				&& std::abs(leftOffset) < 4096 && std::abs(topOffset) < 4096
				&& minHeaderSize < totalLen)
			{
				bool validColumns = true;
				for (int x = 0; x < width; ++x)
				{
					const uint32_t colOfs = readLE32(raw + 8 + static_cast<size_t>(x) * 4);
					if (colOfs < minHeaderSize || colOfs >= totalLen)
					{
						validColumns = false;
						break;
					}
				}

				if (validColumns)
				{
					QImage img(width, height, QImage::Format_ARGB32);
					img.fill(qRgba(0, 0, 0, 255));

					for (int x = 0; x < width; ++x)
					{
						uint32_t colOfs = readLE32(raw + 8 + static_cast<size_t>(x) * 4);
						int top = -1;
						int safety = 0;
						while (colOfs + 1 <= totalLen && safety++ < 4096)
						{
							const uint8_t topdelta = raw[colOfs];
							if (topdelta == 0xFF)
								break;
							if (colOfs + 3 > totalLen)
								break;
							const uint8_t length = raw[colOfs + 1];
							if (topdelta <= top)
								top += topdelta;
							else
								top = topdelta;

							const uint32_t pixelStart = colOfs + 3;
							if (pixelStart + length > totalLen)
								break;

							for (int i = 0; i < length; ++i)
							{
								const int y = top + i;
								if (y >= 0 && y < height)
								{
									const uint8_t idx = raw[pixelStart + i];
									reinterpret_cast<QRgb*>(img.scanLine(y))[x] = qRgba(
										palette[idx * 3 + 0],
										palette[idx * 3 + 1],
										palette[idx * 3 + 2],
										255);
								}
							}
							colOfs += static_cast<uint32_t>(length) + 4u;
						}
					}
					return applyDoomAspectCorrection(img);
				}
			}
		}

		if (data.size() == 64000)
		{
			const auto* raw = reinterpret_cast<const uint8_t*>(data.constData());
			QImage img(320, 200, QImage::Format_ARGB32);
			for (int y = 0; y < 200; ++y)
			{
				auto* row = reinterpret_cast<QRgb*>(img.scanLine(y));
				for (int x = 0; x < 320; ++x)
				{
					const uint8_t idx = raw[y * 320 + x];
					row[x] = qRgba(palette[idx * 3 + 0], palette[idx * 3 + 1], palette[idx * 3 + 2], 255);
				}
			}
			return applyDoomAspectCorrection(img);
		}

		return {};
	}

	struct ContainerScanResult
	{
		bool hasPalette = false;
		uint8_t palette[768] = {};
		QByteArray titleBytes;
	};

	ContainerScanResult scanResourceContainerForCoverAndPalette(const QString& filePath, bool needPalette, bool needTitle)
	{
		ContainerScanResult result;
		if (!isResourceContainerCandidate(filePath) || (!needPalette && !needTitle))
			return result;

		try
		{
			const QByteArray pathUtf8 = filePath.toUtf8();
			std::unique_ptr<FileSys::FResourceFile> rf(FileSys::FResourceFile::OpenResourceFile(pathUtf8.constData(), true));
			if (!rf)
				return result;

			static constexpr const char* kTitleLumps[] = {
				"TITLEPIC", "DMENUPIC", "TITLE", "INTERPIC", "BOSSBACK", "CREDIT"
			};
			constexpr size_t kNumTitleLumps = std::size(kTitleLumps);
			constexpr size_t kMaxImageBytes = 16 * 1024 * 1024;

			int bestPlaypalIdx = -1;
			bool playpalIsRoot = false;
			std::array<int, kNumTitleLumps> bestTitleIdx;
			bestTitleIdx.fill(-1);
			int fallbackImageIdx = -1;

			const uint32_t count = rf->EntryCountU();
			for (uint32_t i = 0; i < count; ++i)
			{
				const char* rawName = rf->getName(i);
				const size_t len = rf->Length(i);
				if (!rawName || !*rawName || len == 0)
					continue;

				QString entryPath = QString::fromUtf8(rawName).replace('\\', '/');
				const QFileInfo entryFi(entryPath);
				const QString base = entryFi.completeBaseName();
				const QString dirPrefix = entryFi.path().toLower();
				const bool isRootDir = (dirPrefix.isEmpty() || dirPrefix == QStringLiteral("."));

				if (needPalette && len >= 768 && len <= 65536 && base.compare(QStringLiteral("playpal"), Qt::CaseInsensitive) == 0)
				{
					if (isRootDir || !playpalIsRoot)
					{
						bestPlaypalIdx = static_cast<int>(i);
						if (isRootDir)
							playpalIsRoot = true;
					}
				}

				if (needTitle && len <= kMaxImageBytes)
				{
					const bool allowedDir = isRootDir
						|| dirPrefix.startsWith(QStringLiteral("graphics"))
						|| dirPrefix.startsWith(QStringLiteral("hires"));
					if (allowedDir)
					{
						for (size_t k = 0; k < kNumTitleLumps; ++k)
						{
							if (base.compare(QLatin1String(kTitleLumps[k]), Qt::CaseInsensitive) == 0)
							{
								bestTitleIdx[k] = static_cast<int>(i);
								break;
							}
						}
					}
					if (fallbackImageIdx < 0)
					{
						const QString lower = entryPath.toLower();
						if ((lower.contains(QStringLiteral("cover")) || lower.contains(QStringLiteral("banner")) || lower.contains(QStringLiteral("titlepic")))
							&& hasExtension(lower, {".png", ".jpg", ".jpeg", ".webp"}))
						{
							fallbackImageIdx = static_cast<int>(i);
						}
					}
				}
			}

			if (needPalette && bestPlaypalIdx >= 0)
			{
				const FileSys::FileData pal = rf->Read(static_cast<uint32_t>(bestPlaypalIdx));
				if (pal.size() >= 768)
				{
					std::memcpy(result.palette, pal.data(), 768);
					result.hasPalette = true;
				}
			}

			if (needTitle)
			{
				for (size_t k = 0; k < kNumTitleLumps; ++k)
				{
					if (bestTitleIdx[k] >= 0)
					{
						const FileSys::FileData data = rf->Read(static_cast<uint32_t>(bestTitleIdx[k]));
						if (data.size() > 0)
						{
							result.titleBytes = QByteArray(data.string(), static_cast<int>(data.size()));
							break;
						}
					}
				}
				if (result.titleBytes.isEmpty() && fallbackImageIdx >= 0)
				{
					const FileSys::FileData data = rf->Read(static_cast<uint32_t>(fallbackImageIdx));
					if (data.size() > 0)
						result.titleBytes = QByteArray(data.string(), static_cast<int>(data.size()));
				}
			}
		}
		catch (...)
		{
		}

		return result;
	}

	bool archiveContainsRunnableEntry(const QString& archivePath, std::string* errOut)
	{
		try
		{
			const QByteArray pathUtf8 = archivePath.toUtf8();
			std::unique_ptr<FileSys::FResourceFile> rf(FileSys::FResourceFile::OpenResourceFile(pathUtf8.constData(), true));
			if (!rf)
			{
				if (errOut)
					*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_OPEN", "Failed to open archive."));
				return false;
			}
			const uint32_t count = rf->EntryCountU();
			if (count == 0)
			{
				if (errOut)
					*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_EMPTY", "Archive is empty."));
				return false;
			}
			for (uint32_t i = 0; i < count; ++i)
			{
				const char* rawName = rf->getName(i);
				if (!rawName || !*rawName)
					continue;
				const QString lower = QString::fromUtf8(rawName).toLower();
				if (hasExtension(lower, {".wad", ".iwad", ".pwad", ".pk3", ".ipk3", ".pk7", ".ipk7", ".deh", ".bex"}))
					return true;
			}
			if (errOut)
				*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_NO_RUNNABLE", "Archive does not contain a runnable WAD, PK3, PK7, DEH, or BEX file."));
			return false;
		}
		catch (const std::exception& ex)
		{
			if (errOut)
				*errOut = ex.what();
			return false;
		}
		catch (...)
		{
			if (errOut)
				*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_OPEN", "Failed to open archive."));
			return false;
		}
	}

	bool extract7zArchiveToDir(const QString& archivePath, const QString& destDir, std::string* errOut)
	{
		try
		{
			const QByteArray pathUtf8 = archivePath.toUtf8();
			std::unique_ptr<FileSys::FResourceFile> rf(FileSys::FResourceFile::OpenResourceFile(pathUtf8.constData(), true));
			if (!rf)
			{
				if (errOut)
					*errOut = stdStr(LStr("LAUNCHER_ERR_7Z_INVALID", "Invalid or corrupted 7z archive."));
				return false;
			}

			const uint32_t numFiles = rf->EntryCountU();
			if (numFiles == 0)
			{
				if (errOut)
					*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_EMPTY", "Archive is empty."));
				return false;
			}

			const QString cleanDest = normalizeSlashPath(QFileInfo(destDir).absoluteFilePath());
			const QString destPrefix = cleanDest.endsWith('/') ? cleanDest : (cleanDest + '/');
			const Qt::CaseSensitivity cs = launcherPathCaseSensitivity();
			QDir().mkpath(cleanDest);

			for (uint32_t i = 0; i < numFiles; ++i)
			{
				const char* rawName = rf->getName(i);
				if (!rawName || !*rawName)
					continue;
				QString entryName = QString::fromUtf8(rawName).replace('\\', '/');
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

				QDir().mkpath(QFileInfo(outPath).absolutePath());
				const FileSys::FileData data = rf->Read(i);
				QFile outFile(outPath);
				if (!outFile.open(QIODevice::WriteOnly | QIODevice::Truncate)
					|| (data.size() > 0 && outFile.write(data.string(), static_cast<qint64>(data.size())) != static_cast<qint64>(data.size())))
				{
					if (errOut)
						*errOut = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_ENTRY", "Failed to extract archive entry: %1").arg(entryName));
					return false;
				}
			}
			return true;
		}
		catch (const std::exception& ex)
		{
			if (errOut)
				*errOut = ex.what();
			return false;
		}
		catch (...)
		{
			if (errOut)
				*errOut = stdStr(LStr("LAUNCHER_ERR_7Z_EXTRACT", "Failed to extract 7z archive."));
			return false;
		}
	}

	bool extractArchiveToDir(const QString& archivePath, const QString& destDir, std::string* errOut)
	{
		const QString lower = archivePath.toLower();
		if (lower.endsWith(QStringLiteral(".zip")))
			return extractZipArchiveToDir(archivePath, destDir, nullptr, errOut);
		if (lower.endsWith(QStringLiteral(".7z")))
			return extract7zArchiveToDir(archivePath, destDir, errOut);

		if (errOut)
			*errOut = stdStr(LStr("LAUNCHER_ERR_UNSUPPORTED_ARCHIVE", "Unsupported archive format."));
		return false;
	}

	bool checkIsIWADFileWithoutDb(const std::string& path)
	{
		if (hasExtension(qStr(path), {".ipk3", ".ipk7", ".iwad"}))
			return true;

		const QString lower = normLower(path);
		for (const auto& w : g_discoveredEngineIWads)
		{
			if (normLower(w.path) == lower)
				return true;
		}

		return isWadHeaderIWAD(path);
	}
}

std::string calculateFileMD5(const std::string& filepath)
{
	const QString qPath = qStr(filepath);
	const QFileInfo fi(qPath);
	if (!fi.exists() || !fi.isFile())
		return {};

	const QString cacheKey = normLower(stdStr(fi.absoluteFilePath()));
	const qint64 fileSize = fi.size();
	const qint64 mtimeMs = fi.lastModified().isValid() ? fi.lastModified().toMSecsSinceEpoch() : 0;

	{
		QMutexLocker lock(&md5CacheMutex());
		const auto it = md5Cache().constFind(cacheKey);
		if (it != md5Cache().constEnd() && it->size == fileSize && it->mtimeMs == mtimeMs)
			return it->md5;
	}

	QFile f(qPath);
	if (!f.open(QIODevice::ReadOnly))
		return {};

	QCryptographicHash hash(QCryptographicHash::Md5);
	if (!hash.addData(&f))
		return {};
	const std::string md5 = hash.result().toHex().toLower().toStdString();

	{
		QMutexLocker lock(&md5CacheMutex());
		md5Cache().insert(cacheKey, CachedMd5Entry{fileSize, mtimeMs, md5});
	}
	return md5;
}

bool isWadHeaderIWAD(const std::string& filepath)
{
	QFile f(qStr(filepath));
	if (!f.open(QIODevice::ReadOnly))
		return false;
	char magic[4] = {};
	if (f.read(magic, 4) != 4)
		return false;
	return std::memcmp(magic, "IWAD", 4) == 0;
}

bool tryExtractCoverForProfile(Profile& prof)
{
	prof.coverChecked = true;
	if (!prof.coverImagePath.empty() && QFileInfo::exists(qStr(prof.coverImagePath)))
		return true;
	if (prof.filePath.empty())
		return false;

	const QString profFolder = QFileInfo(qStr(prof.filePath)).absolutePath();
	if (profFolder.isEmpty())
		return false;

	QStringList sources;
	QSet<QString> seenSources;
	auto addSource = [&](const std::string& pathStd)
	{
		if (pathStd.empty())
			return;
		const QString p = qStr(pathStd);
		const QString key = normalizePathKey(p);
		if (!seenSources.contains(key))
		{
			seenSources.insert(key);
			sources << p;
		}
	};

	if (!prof.isIWAD)
		addSource(prof.pwadPath);
	for (int i = static_cast<int>(prof.mods.size()) - 1; i >= 0; --i)
		addSource(prof.mods[i]);
	addSource(prof.iwadPath);

	uint8_t palette[768] = {};
	std::memcpy(palette, kDefaultDoomPlaypal, 768);
	bool foundPalette = false;
	QByteArray foundTitleBytes;

	for (const QString& src : sources)
	{
		if (foundPalette && !foundTitleBytes.isEmpty())
			break;
		const ContainerScanResult scan = scanResourceContainerForCoverAndPalette(src, !foundPalette, foundTitleBytes.isEmpty());
		if (!foundPalette && scan.hasPalette)
		{
			std::memcpy(palette, scan.palette, 768);
			foundPalette = true;
		}
		if (foundTitleBytes.isEmpty() && !scan.titleBytes.isEmpty())
			foundTitleBytes = scan.titleBytes;
	}

	if (!foundTitleBytes.isEmpty() && !foundPalette)
	{
		for (const auto& w : g_discoveredEngineIWads)
		{
			const QString p = qStr(w.path);
			if (seenSources.contains(normalizePathKey(p)))
				continue;
			const ContainerScanResult scan = scanResourceContainerForCoverAndPalette(p, true, false);
			if (scan.hasPalette)
			{
				std::memcpy(palette, scan.palette, 768);
				foundPalette = true;
				break;
			}
		}
	}

	if (foundTitleBytes.isEmpty())
		return false;

	const QImage img = decodeDoomPatchOrRaw(foundTitleBytes, palette);
	if (img.isNull())
		return false;

	QDir().mkpath(profFolder);
	const QString outPath = QDir(profFolder).filePath(QStringLiteral("cover.png"));
	if (img.save(outPath, "PNG"))
	{
		prof.coverImagePath = stdStr(outPath);
		return true;
	}
	return false;
}

ImportOutcome importGameFileIntoProfiles(const std::string& filePath, const std::vector<Profile>& existingProfiles, int orderIndex)
{
	ImportOutcome out;
	const QFileInfo fi(qStr(filePath));
	if (!fi.exists() || !fi.isFile())
	{
		out.status = ImportResult::UnsupportedFile;
		out.message = stdStr(LStr("LAUNCHER_ERR_FILE_NOT_FOUND", "Selected file does not exist."));
		return out;
	}

	const QString lower = fi.fileName().toLower();
	if (lower.endsWith(QStringLiteral(".uzdp")))
	{
		Profile imported;
		std::string err;
		if (!importProfileFromZip(filePath, imported, err))
		{
			out.status = ImportResult::ExtractionFailed;
			out.message = err;
			return out;
		}
		if (orderIndex >= 0)
		{
			imported.orderIndex = orderIndex;
			saveProfileToDisk(imported);
		}
		out.status = ImportResult::Success;
		out.createdProfile = std::move(imported);
		return out;
	}

	if (hasExtension(lower, {".zip", ".7z"}))
	{
		std::string checkErr;
		if (!archiveContainsRunnableEntry(fi.absoluteFilePath(), &checkErr))
		{
			out.status = ImportResult::UnsupportedFile;
			out.message = checkErr;
			return out;
		}

		Profile prof;
		prof.title = stdStr(fi.completeBaseName());
		if (orderIndex >= 0)
			prof.orderIndex = orderIndex;
		createDefaultDirectoryStructure(prof);
		const QString profFolder = QFileInfo(qStr(prof.filePath)).absolutePath();
		const QString extractDir = QDir(profFolder).filePath(QStringLiteral("content"));
		QDir().mkpath(extractDir);

		std::string extractErr;
		if (!extractArchiveToDir(fi.absoluteFilePath(), extractDir, &extractErr))
		{
			QDir(profFolder).removeRecursively();
			out.status = ImportResult::ExtractionFailed;
			out.message = extractErr.empty()
				? stdStr(LStr("LAUNCHER_ERR_ARCHIVE_EXTRACT", "Failed to extract archive."))
				: extractErr;
			return out;
		}

		QStringList extractedAll;
		QDirIterator it(extractDir, QDir::Files | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
		while (it.hasNext())
			extractedAll << it.next();

		const QDir extractQDir(extractDir);
		QStringList runnableCandidates;
		QStringList dehCandidates;
		for (const QString& f : extractedAll)
		{
			const QString fl = f.toLower();
			if (hasExtension(fl, {".wad", ".iwad", ".pwad", ".pk3", ".ipk3", ".pk7", ".ipk7"}))
				runnableCandidates << f;
			else if (hasExtension(fl, {".deh", ".bex"}))
				dehCandidates << f;
		}

		if (runnableCandidates.isEmpty() && dehCandidates.isEmpty())
		{
			QDir(profFolder).removeRecursively();
			out.status = ImportResult::UnsupportedFile;
			out.message = stdStr(LStr("LAUNCHER_ERR_ARCHIVE_NO_RUNNABLE", "Archive does not contain a runnable WAD, PK3, PK7, DEH, or BEX file."));
			return out;
		}

		std::sort(runnableCandidates.begin(), runnableCandidates.end(), [&](const QString& a, const QString& b)
		{
			const bool iwadA = checkIsIWADFileWithoutDb(stdStr(a));
			const bool iwadB = checkIsIWADFileWithoutDb(stdStr(b));
			if (iwadA != iwadB)
				return iwadA;
			const int depthA = extractQDir.relativeFilePath(a).replace('\\', '/').count('/');
			const int depthB = extractQDir.relativeFilePath(b).replace('\\', '/').count('/');
			if (depthA != depthB)
				return depthA < depthB;
			const qint64 sizeA = QFileInfo(a).size();
			const qint64 sizeB = QFileInfo(b).size();
			if (sizeA != sizeB)
				return sizeA > sizeB;
			return a.compare(b, Qt::CaseInsensitive) < 0;
		});
		std::sort(dehCandidates.begin(), dehCandidates.end(), [](const QString& a, const QString& b)
		{
			return a.compare(b, Qt::CaseInsensitive) < 0;
		});

		QString primaryFile;
		QStringList extraMods;
		if (!runnableCandidates.isEmpty())
		{
			primaryFile = runnableCandidates.first();
			for (int i = 1; i < runnableCandidates.size(); ++i)
				extraMods << runnableCandidates[i];
		}
		extraMods << dehCandidates;

		if (!primaryFile.isEmpty())
		{
			const std::string primaryStd = stdStr(primaryFile);
			const std::string md5Std = calculateFileMD5(primaryStd);
			if (hasGameFilePathOrHash(existingProfiles, primaryStd, md5Std))
			{
				QDir(profFolder).removeRecursively();
				out.status = ImportResult::DuplicateProfile;
				out.message = stdStr(LStr("LAUNCHER_ERR_DUPLICATE_PROFILE", "A profile for this file already exists."));
				return out;
			}

			const auto& db = getWadDatabase();
			if (auto dbIt = db.find(md5Std); dbIt != db.end())
			{
				prof.title = dbIt->second.title;
				prof.author = dbIt->second.author;
				prof.releaseDate = dbIt->second.releaseDate;
				prof.isIWAD = dbIt->second.isIWAD;
			}
			else
			{
				prof.isIWAD = checkIsIWADFileWithoutDb(primaryStd);
				const QFileInfo primaryFi(primaryFile);
				if (primaryFi.lastModified().isValid())
					prof.releaseDate = stdStr(primaryFi.lastModified().date().toString(QStringLiteral("dd-MM-yyyy")));
				enrichFromTxtSidecar(primaryFile, prof, true, true, extractDir);
			}

			if (prof.isIWAD)
			{
				prof.iwadPath = primaryStd;
			}
			else
			{
				prof.pwadPath = primaryStd;
				prof.iwadPath = findBestDefaultIWADPath(existingProfiles);
			}
		}
		else
		{
			if (extraMods.size() == 1)
			{
				const std::string soleModStd = stdStr(extraMods.first());
				const std::string soleMd5 = calculateFileMD5(soleModStd);
				if (hasGameFilePathOrHash(existingProfiles, soleModStd, soleMd5))
				{
					QDir(profFolder).removeRecursively();
					out.status = ImportResult::DuplicateProfile;
					out.message = stdStr(LStr("LAUNCHER_ERR_DUPLICATE_PROFILE", "A profile for this file already exists."));
					return out;
				}
			}
			prof.isIWAD = false;
			prof.iwadPath = findBestDefaultIWADPath(existingProfiles);
			enrichFromTxtSidecar(extraMods.first(), prof, true, true, extractDir);
		}

		for (const auto& m : extraMods)
			prof.mods.push_back(stdStr(m));

		tryExtractCoverForProfile(prof);
		if (!saveProfileToDisk(prof))
		{
			QDir(profFolder).removeRecursively();
			out.status = ImportResult::ExtractionFailed;
			out.message = stdStr(LStr("LAUNCHER_ERR_IMPORT_SAVE", "Failed to save imported profile."));
			return out;
		}
		out.status = ImportResult::Success;
		out.createdProfile = std::move(prof);
		return out;
	}

	if (!hasExtension(lower, {".wad", ".iwad", ".pwad", ".pk3", ".ipk3", ".pk7", ".ipk7", ".deh", ".bex"}))
	{
		out.status = ImportResult::UnsupportedFile;
		out.message = stdStr(LStr("LAUNCHER_ERR_UNSUPPORTED_FILE", "Unsupported file type. Select a WAD, PK3, PK7, DEH, BEX, ZIP, 7Z, or UZDP file."));
		return out;
	}

	const std::string absFilePath = stdStr(fi.absoluteFilePath());
	const std::string md5 = calculateFileMD5(absFilePath);
	if (hasGameFilePathOrHash(existingProfiles, absFilePath, md5))
	{
		out.status = ImportResult::DuplicateProfile;
		out.message = stdStr(LStr("LAUNCHER_ERR_DUPLICATE_PROFILE", "A profile for this file already exists."));
		return out;
	}

	Profile prof;
	if (orderIndex >= 0)
		prof.orderIndex = orderIndex;
	const auto& db = getWadDatabase();
	if (auto dbIt = db.find(md5); dbIt != db.end())
	{
		prof.title = dbIt->second.title;
		prof.author = dbIt->second.author;
		prof.releaseDate = dbIt->second.releaseDate;
		prof.isIWAD = dbIt->second.isIWAD;
	}
	else
	{
		prof.title = stdStr(fi.completeBaseName());
		prof.isIWAD = checkIsIWADFileWithoutDb(absFilePath);
		bool matchedEngineIwadName = false;
		for (const auto& w : g_discoveredEngineIWads)
		{
			if (normLower(w.path) == normLower(absFilePath) && !w.name.empty())
			{
				prof.title = w.name;
				matchedEngineIwadName = true;
				break;
			}
		}
		if (fi.birthTime().isValid())
			prof.releaseDate = stdStr(fi.birthTime().date().toString(QStringLiteral("dd-MM-yyyy")));
		else if (fi.lastModified().isValid())
			prof.releaseDate = stdStr(fi.lastModified().date().toString(QStringLiteral("dd-MM-yyyy")));
		enrichFromTxtSidecar(fi.absoluteFilePath(), prof, false, !matchedEngineIwadName);
	}

	createDefaultDirectoryStructure(prof);
	const QString profFolder = QFileInfo(qStr(prof.filePath)).absolutePath();
	QString storedPath = fi.absoluteFilePath();

	if (!prof.isIWAD && !normLower(absFilePath).startsWith(normLower(LauncherConst::PROFILE_DIR) + "/"))
	{
		const QString copyTarget = QDir(profFolder).filePath(fi.fileName());
		if (QFile::copy(fi.absoluteFilePath(), copyTarget))
			storedPath = copyTarget;
	}

	if (prof.isIWAD)
	{
		prof.iwadPath = stdStr(storedPath);
	}
	else
	{
		if (hasExtension(lower, {".deh", ".bex"}))
			prof.mods.push_back(stdStr(storedPath));
		else
			prof.pwadPath = stdStr(storedPath);
		prof.iwadPath = findBestDefaultIWADPath(existingProfiles);
	}

	tryExtractCoverForProfile(prof);
	if (!saveProfileToDisk(prof))
	{
		QDir(profFolder).removeRecursively();
		out.status = ImportResult::ExtractionFailed;
		out.message = stdStr(LStr("LAUNCHER_ERR_IMPORT_SAVE", "Failed to save imported profile."));
		return out;
	}
	out.status = ImportResult::Success;
	out.createdProfile = std::move(prof);
	return out;
}

namespace
{
	std::unordered_set<std::string> buildExistingIwadHashSet(const std::vector<Profile>& profiles)
	{
		std::unordered_set<std::string> hashes;
		hashes.reserve(profiles.size());
		for (const auto& existing : profiles)
		{
			if (!existing.isIWAD || existing.iwadPath.empty())
				continue;
			const std::string h = calculateFileMD5(existing.iwadPath);
			if (!h.empty())
				hashes.insert(h);
		}
		return hashes;
	}
}

std::vector<DiscoveredIWadCandidate> scanUnregisteredIWADs(
	const std::vector<Profile>& existingProfiles,
	const std::vector<DiscoveredIWad>& engineIWads,
	const std::vector<std::string>& extraScanDirs,
	const std::atomic<bool>* cancelFlag)
{
	std::vector<DiscoveredIWadCandidate> discovered;

	QSet<QString> knownPaths;
	knownPaths.reserve(static_cast<int>(existingProfiles.size()));
	for (const auto& p : existingProfiles)
	{
		const std::string& primary = p.isIWAD ? p.iwadPath : p.pwadPath;
		if (!primary.empty())
			knownPaths.insert(normLower(primary));
	}

	QSet<QString> seenCandidatePaths;
	std::unordered_set<std::string> existingHashes;
	bool hashesBuilt = false;
	const auto& db = getWadDatabase();

	auto considerPath = [&](const QString& candidatePath, const std::string& engineName)
	{
		if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
			return;

		const QFileInfo fi(candidatePath);
		if (!fi.exists() || !fi.isFile())
			return;

		const QString absQ = fi.absoluteFilePath();
		const std::string absStd = stdStr(absQ);
		const QString normAbs = normLower(absStd);

		if (knownPaths.contains(normAbs) || seenCandidatePaths.contains(normAbs))
			return;
		seenCandidatePaths.insert(normAbs);

		const QString lowerName = fi.fileName().toLower();
		const bool cheapLooksLikeIWad = !engineName.empty()
			|| lowerName.endsWith(QStringLiteral(".iwad"))
			|| lowerName.endsWith(QStringLiteral(".ipk3"))
			|| lowerName.endsWith(QStringLiteral(".ipk7"))
			|| isWadHeaderIWAD(absStd);
		if (!cheapLooksLikeIWad)
			return;

		const std::string md5 = calculateFileMD5(absStd);
		const auto dbIt = db.find(md5);
		if (dbIt != db.end() && !dbIt->second.isIWAD)
			return;

		if (!md5.empty())
		{
			if (!hashesBuilt)
			{
				existingHashes = buildExistingIwadHashSet(existingProfiles);
				hashesBuilt = true;
			}
			if (existingHashes.count(md5) > 0)
				return;
			existingHashes.insert(md5);
		}

		DiscoveredIWadCandidate cand;
		cand.absPath = absStd;
		cand.md5 = md5;
		if (dbIt != db.end())
		{
			cand.title = dbIt->second.title;
			cand.author = dbIt->second.author;
			cand.releaseDate = dbIt->second.releaseDate;
		}
		else
		{
			cand.title = !engineName.empty() ? engineName : stdStr(fi.completeBaseName());
			cand.author = "Unknown";
			if (fi.lastModified().isValid())
				cand.releaseDate = stdStr(fi.lastModified().date().toString(QStringLiteral("dd-MM-yyyy")));
		}
		discovered.push_back(std::move(cand));
	};

	for (const auto& w : engineIWads)
		considerPath(qStr(w.path), w.name);

	for (const auto& dirStd : extraScanDirs)
	{
		if (cancelFlag && cancelFlag->load(std::memory_order_relaxed))
			break;
		const QString dirPath = qStr(dirStd);
		if (dirPath.isEmpty() || !QFileInfo::exists(dirPath))
			continue;
		const QDir dir(dirPath);
		const QStringList entries = dir.entryList(QDir::Files);
		for (const QString& file : entries)
		{
			const QString lowerFile = file.toLower();
			if (hasExtension(lowerFile, {".wad", ".ipk3", ".ipk7", ".iwad"}))
				considerPath(dir.filePath(file), {});
		}
	}

	return discovered;
}

int commitDiscoveredIWADs(std::vector<Profile>& profiles, const std::vector<DiscoveredIWadCandidate>& candidates)
{
	if (candidates.empty())
		return 0;

	std::unordered_set<std::string> existingHashes = buildExistingIwadHashSet(profiles);
	int addedCount = 0;

	for (const auto& cand : candidates)
	{
		if (cand.absPath.empty() || hasGameFilePath(profiles, cand.absPath))
			continue;
		if (!cand.md5.empty() && existingHashes.count(cand.md5) > 0)
			continue;

		Profile prof;
		prof.title = cand.title;
		prof.author = cand.author;
		prof.releaseDate = cand.releaseDate;
		prof.isIWAD = true;
		prof.iwadPath = cand.absPath;
		prof.orderIndex = static_cast<int>(profiles.size());
		createDefaultDirectoryStructure(prof);
		const QString profFolder = QFileInfo(qStr(prof.filePath)).absolutePath();
		tryExtractCoverForProfile(prof);
		if (saveProfileToDisk(prof))
		{
			if (!cand.md5.empty())
				existingHashes.insert(cand.md5);
			profiles.push_back(std::move(prof));
			++addedCount;
		}
		else if (!profFolder.isEmpty())
		{
			QDir(profFolder).removeRecursively();
		}
	}

	return addedCount;
}
