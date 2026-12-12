/*
** profileSettings.cpp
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

#include "profileSettings.h"
#include "const.h"
#include "flageditor.h"
#include "loader.h"
#include "custom/theme.h"

#include "doomdef.h"
#include "findfile.h"

#include <QAbstractButton>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QMimeData>
#include <QPalette>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSyntaxHighlighter>
#include <QTabBar>
#include <QTabWidget>
#include <QTextCharFormat>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <miniz.h>

namespace
{
	QString formatSessionBytes(qint64 sz)
	{
		if (sz < 1024) return QString("%1 B").arg(sz);
		if (sz < 1024 * 1024) return QString("%1 KB").arg((sz + 1023) / 1024);
		return QString("%1 MB").arg(QString::number(static_cast<double>(sz) / (1024.0 * 1024.0), 'f', 1));
	}

	bool isCrashArtifact(const QFileInfo& fi)
	{
		const QString suf = fi.suffix().toLower();
		return fi.fileName().compare(QStringLiteral("report.txt"), Qt::CaseInsensitive) == 0
			|| suf == QStringLiteral("mdmp") || suf == QStringLiteral("dmp");
	}

	void removeSessionPath(const QString& path)
	{
		const QFileInfo fi(path);
		if (path.isEmpty() || !fi.exists()) return;
		if (fi.isDir()) QDir(path).removeRecursively();
		else QFile::remove(path);
	}

	struct SessionFileMeta { int priority; QString label; bool isReport; };
	SessionFileMeta describeSessionFile(const QFileInfo& fi)
	{
		const QString fn = fi.fileName().toLower();
		const QString suf = fi.suffix().toLower();
		if (fn == QStringLiteral("game.log")) return {0, LStr("LAUNCHER_LOG_TAB_GAME", "Game Log"), false};
		if (fn == QStringLiteral("report.txt")) return {1, LStr("LAUNCHER_LOG_TAB_STACKTRACE", "Stacktrace"), true};
		if (fn == QStringLiteral("local.txt")) return {2, LStr("LAUNCHER_LOG_TAB_LOCAL", "Local Info"), false};
		if (suf == QStringLiteral("mdmp") || suf == QStringLiteral("dmp")) return {3, LStr("LAUNCHER_LOG_TAB_MINIDUMP", "Minidump"), false};
		return {suf == QStringLiteral("log") ? 0 : 4, fi.fileName(), false};
	}

	QString formatBinaryPreview(QFile& f)
	{
		const qint64 total = f.size();
		const QByteArray sample = f.read(std::min<qint64>(total, 4096));
		if (sample.isEmpty())
			return LStr("LAUNCHER_LOG_BINARY_EMPTY", "(Empty binary file)");

		QString out = QString("Hex preview (first %1 of %2 bytes):\n").arg(sample.size()).arg(total);
		for (int off = 0; off < sample.size(); off += 16)
		{
			QString hex, ascii;
			for (int j = 0; j < 16; ++j)
			{
				if (off + j < sample.size())
				{
					const unsigned char b = static_cast<unsigned char>(sample[off + j]);
					hex += QString("%1 ").arg(b, 2, 16, QLatin1Char('0'));
					ascii += (b >= 32 && b <= 126) ? QChar(b) : QLatin1Char('.');
				}
				else { hex += QStringLiteral("   "); ascii += QLatin1Char(' '); }
				if (j == 7) hex += QLatin1Char(' ');
			}
			out += QString("%1  %2 |%3|\n").arg(off, 8, 16, QLatin1Char('0')).arg(hex, ascii);
		}
		return out;
	}

	QWidget* createPathBrowseRow(QLineEdit* edit, QPushButton* btn, QWidget* parent, QPushButton* extraBtn = nullptr)
	{
		QWidget* w = new QWidget(parent);
		QHBoxLayout* h = new QHBoxLayout(w);
		h->setContentsMargins(0, 0, 0, 0);
		h->setSpacing(4);
		h->addWidget(edit, 1);
		btn->setFixedWidth(32);
		h->addWidget(btn);
		if (extraBtn)
			h->addWidget(extraBtn);
		return w;
	}

	QString quoteAdditionalArg(const QString& arg)
	{
		if (!arg.isEmpty() && !arg.contains(' ') && !arg.contains('\t') && !arg.contains('"'))
			return arg;
		QString escaped = arg;
		escaped.replace('"', QStringLiteral("\"\"\""));
		return '"' + escaped + '"';
	}

	bool isSupportedModDropFile(const QString& path)
	{
		const QFileInfo fi(path);
		if (!fi.exists() || !fi.isFile())
			return false;
		static const QSet<QString> exts = {
			"wad", "pwad", "pk3", "ipk3", "pk7", "ipk7", "deh", "bex", "zip", "7z"
		};
		return exts.contains(fi.suffix().toLower());
	}

	bool isSupportedImageDropFile(const QString& path)
	{
		const QFileInfo fi(path);
		if (!fi.exists() || !fi.isFile())
			return false;
		static const QSet<QString> exts = {"png", "jpg", "jpeg", "webp", "bmp"};
		return exts.contains(fi.suffix().toLower());
	}

	QString switchForAdditionalFile(const QString& path)
	{
		const QString ext = QFileInfo(path).suffix().toLower();
		if (ext == "deh")
			return QStringLiteral("-deh");
		if (ext == "bex")
			return QStringLiteral("-bex");
		if (ext == "cfg")
			return QStringLiteral("+exec");
		if (ext == "lmp")
			return QStringLiteral("-playdemo");
		return QStringLiteral("-file");
	}

	QString trailingFileTakingSwitch(const QString& text)
	{
		const QStringList tokens = QProcess::splitCommand(text.trimmed());
		if (tokens.isEmpty())
			return {};
		const QString last = tokens.last().toLower();
		static const QSet<QString> switches = {
			"-file", "-deh", "-bex", "-iwad", "-config", "-loadgame",
			"-playdemo", "-record", "-exec", "+exec", "-savedir", "-shotdir"
		};
		return switches.contains(last) ? last : QString();
	}
}

ProfileSettingsDialog::ProfileSettingsDialog(
	Profile& targetProfile,
	const std::vector<Profile>& profilesList,
	const std::string& launcherLanguage,
	QWidget* parent,
	bool readOnly,
	Tab initialTab,
	const QString& initialLogPath)
	: QDialog(parent)
	, profile(targetProfile)
	, allProfiles(profilesList)
	, currentLauncherLanguage(launcherLanguage)
	, readOnlyMode(readOnly)
{
	setWindowTitle(readOnlyMode
		? QString("%1 — %2 (%3)").arg(
			LStr("LAUNCHER_PROFILE_SETTINGS", "Profile Settings"),
			qStr(profile.title),
			LStr("LAUNCHER_VIEW_ONLY", "View Only"))
		: LStr("LAUNCHER_PROFILE_SETTINGS", "Profile Settings"));
	setAcceptDrops(!readOnlyMode);
	setMinimumSize(820, 680);
	resize(900, 760);

	QVBoxLayout* mainLayout = new QVBoxLayout(this);

	tabs = new QTabWidget(this);
	tabs->addTab(buildGeneralTab(), LStr("PICKER_GENERAL", "General"));
	tabs->addTab(buildLaunchTab(), LStr("LAUNCHER_TAB_LAUNCH", "Launch"));
	tabs->addTab(buildFilesTab(), LStr("LAUNCHER_TAB_FILES", "Files"));
	tabs->addTab(buildOutputTab(), LStr("LAUNCHER_TAB_ENGINE", "Engine"));
	tabs->addTab(buildAdvancedTab(), LStr("LAUNCHER_TAB_ADVANCED", "Advanced"));
	tabs->addTab(buildLogsTab(), LStr("LAUNCHER_TAB_LOGS", "Logs"));
	connect(tabs, &QTabWidget::currentChanged, this, [this](int index)
	{
		if (loading)
			return;
		if (index == 4)
			updateCommandPreview();
		if (index == tabs->count() - 1)
		{
			refreshLogView();
			logsLoaded = true;
		}
	});
	mainLayout->addWidget(tabs, 1);

	QHBoxLayout* bottomBar = new QHBoxLayout();
	const bool isSavedProfile = !profile.filePath.empty();
	std::vector<QPushButton*> bottomButtons;

	if (!readOnlyMode)
	{
		QPushButton* btnClone = new QPushButton(LStr("LAUNCHER_CLONE_PROFILE", "Clone Profile") + QStringLiteral("..."), this);
		connect(btnClone, &QPushButton::clicked, this, &ProfileSettingsDialog::onCloneProfile);
		btnClone->setEnabled(isSavedProfile);
		bottomBar->addWidget(btnClone);
		bottomButtons.push_back(btnClone);
	}

	QPushButton* btnExport = new QPushButton(LStr("LAUNCHER_EXPORT_PROFILE", "Export Profile") + QStringLiteral("..."), this);
	connect(btnExport, &QPushButton::clicked, this, &ProfileSettingsDialog::onExportProfile);
	btnExport->setEnabled(isSavedProfile);
	bottomBar->addWidget(btnExport);
	bottomButtons.push_back(btnExport);

	if (!readOnlyMode)
	{
		QPushButton* btnDelete = new QPushButton(LStr("LAUNCHER_DELETE_PROFILE", "Delete Profile") + QStringLiteral("..."), this);
		connect(btnDelete, &QPushButton::clicked, this, &ProfileSettingsDialog::onDeleteProfile);
		btnDelete->setEnabled(isSavedProfile);
		bottomBar->addWidget(btnDelete);
		bottomButtons.push_back(btnDelete);
	}

	bottomBar->addStretch();

	if (readOnlyMode)
	{
		QPushButton* btnClose = new QPushButton(LStr("ACTION_CLOSE", "Close"), this);
		btnClose->setDefault(true);
		btnClose->setMinimumWidth(110);
		connect(btnClose, &QPushButton::clicked, this, &QDialog::reject);
		bottomBar->addWidget(btnClose);
		bottomButtons.push_back(btnClose);
	}
	else
	{
		QPushButton* btnCancel = new QPushButton(LStr("OPTVAL_CANCEL", "Cancel"), this);
		connect(btnCancel, &QPushButton::clicked, this, &QDialog::reject);
		bottomBar->addWidget(btnCancel);
		bottomButtons.push_back(btnCancel);

		QPushButton* btnSave = new QPushButton(LStr("LAUNCHER_SAVE", "Save"), this);
		btnSave->setDefault(true);
		btnSave->setMinimumWidth(100);
		connect(btnSave, &QPushButton::clicked, this, &ProfileSettingsDialog::onSaveAndReturn);
		bottomBar->addWidget(btnSave);
		bottomButtons.push_back(btnSave);

		QPushButton* btnSaveAndPlay = new QPushButton(LStr("LAUNCHER_SAVE_AND_PLAY", "Save and Play"), this);
		btnSaveAndPlay->setProperty("launcherRole", "primary");
		btnSaveAndPlay->setMinimumWidth(125);
		connect(btnSaveAndPlay, &QPushButton::clicked, this, &ProfileSettingsDialog::onSaveAndPlay);
		bottomBar->addWidget(btnSaveAndPlay);
		bottomButtons.push_back(btnSaveAndPlay);
	}

	int bottomBtnHeight = 0;
	for (QPushButton* b : bottomButtons)
		bottomBtnHeight = std::max(bottomBtnHeight, b->sizeHint().height());
	for (QPushButton* b : bottomButtons)
		b->setFixedHeight(bottomBtnHeight);

	mainLayout->addLayout(bottomBar);

	loadFromProfile();
	if (readOnlyMode)
		applyReadOnlyState();

	if (initialTab == Tab::Logs)
		showLogsTab(initialLogPath);
	else if (initialTab != Tab::General)
		tabs->setCurrentIndex(static_cast<int>(initialTab));
}

QWidget* ProfileSettingsDialog::buildGeneralTab()
{
	QWidget* tab = new QWidget(this);
	QVBoxLayout* vbox = new QVBoxLayout(tab);

	QHBoxLayout* topSplit = new QHBoxLayout();

	QFormLayout* leftForm = new QFormLayout();
	leftForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	editTitle = new QLineEdit(tab);
	editAuthor = new QLineEdit(tab);
	editReleaseDate = new QLineEdit(tab);
	editReleaseDate->setPlaceholderText("DD-MM-YYYY");
	editCoverImage = new QLineEdit(tab);
	QPushButton* btnCover = new QPushButton("...", tab);
	connect(btnCover, &QPushButton::clicked, this, [this]()
	{
		const QString filter = QString("%1 (*.png *.jpg *.jpeg *.webp *.bmp);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_IMAGES", "Images"), LStr("FILEPICKER_ANY", "All Files"));
		const QString p = browsePath(LStr("LAUNCHER_SELECT_COVER", "Select Cover Image"), filter, editCoverImage->text());
		if (!p.isEmpty())
			editCoverImage->setText(p);
	});

	leftForm->addRow(LStr("LAUNCHER_TITLE", "Title:"), editTitle);
	leftForm->addRow(LStr("LAUNCHER_AUTHOR", "Author:"), editAuthor);
	leftForm->addRow(LStr("LAUNCHER_RELEASE_DATE", "Release Date:"), editReleaseDate);
	leftForm->addRow(LStr("LAUNCHER_COVER_IMAGE", "Cover Image:"), createPathBrowseRow(editCoverImage, btnCover, tab));

	QFormLayout* rightForm = new QFormLayout();
	rightForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	comboType = new QComboBox(tab);
	comboType->addItem("IWAD", true);
	comboType->addItem("PWAD", false);
	connect(comboType, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &ProfileSettingsDialog::onTypeChanged);

	comboQuickIwad = new QComboBox(tab);
	comboQuickIwad->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	comboQuickIwad->setMinimumContentsLength(16);
	populateQuickIwadCombo();

	editIwadPath = new QLineEdit(tab);
	QPushButton* btnIwad = new QPushButton("...", tab);
	auto browseForIwad = [this]()
	{
		const QString filter = QString("%1 (*.wad *.iwad *.ipk3 *.ipk7);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_IWAD", "Doom WAD/PK3"), LStr("FILEPICKER_ANY", "All Files"));
		const QString p = browsePath(LStr("LAUNCHER_SELECT_IWAD_TITLE", "Select IWAD"), filter, editIwadPath->text());
		if (!p.isEmpty())
			editIwadPath->setText(p);
	};
	connect(btnIwad, &QPushButton::clicked, this, browseForIwad);
	connect(comboQuickIwad, QOverload<int>::of(&QComboBox::activated), this, [this, browseForIwad](int index)
	{
		const QString data = comboQuickIwad->itemData(index).toString();
		if (data == QStringLiteral("__browse__"))
		{
			browseForIwad();
			syncQuickIwadFromPath(editIwadPath->text());
			return;
		}
		if (!data.isEmpty() && data != QStringLiteral("__custom__"))
		{
			editIwadPath->setText(data);
		}
	});
	connect(editIwadPath, &QLineEdit::textChanged, this, [this](const QString& text)
	{
		if (loading)
			return;
		syncQuickIwadFromPath(text);
		updateCommandPreview();
	});

	editPwadPath = new QLineEdit(tab);
	QPushButton* btnPwad = new QPushButton("...", tab);
	connect(btnPwad, &QPushButton::clicked, this, [this]()
	{
		const QString filter = QString("%1 (*.wad *.pwad *.pk3 *.pk7 *.deh *.bex);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_DOOM_FILES", "Doom Files"), LStr("FILEPICKER_ANY", "All Files"));
		const QString p = browsePath(LStr("LAUNCHER_SELECT_PWAD_TITLE", "Select PWAD"), filter, editPwadPath->text());
		if (!p.isEmpty())
			editPwadPath->setText(p);
	});
	pwadRowWidget = createPathBrowseRow(editPwadPath, btnPwad, tab);

	rightForm->addRow(LStr("LAUNCHER_TYPE", "Type:"), comboType);
	rightForm->addRow(LStr("LAUNCHER_DETECTED_IWAD", "Detected IWAD:"), comboQuickIwad);
	rightForm->addRow(LStr("LAUNCHER_ASSOC_IWAD", "IWAD Path:"), createPathBrowseRow(editIwadPath, btnIwad, tab));
	rightForm->addRow(LStr("LAUNCHER_ASSOC_PWAD", "PWAD Path:"), pwadRowWidget);

	topSplit->addLayout(leftForm, 1);
	topSplit->addSpacing(16);
	topSplit->addLayout(rightForm, 1);
	vbox->addLayout(topSplit);

	vbox->addWidget(new QLabel(LStr("LAUNCHER_DESCRIPTION", "Description:"), tab));
	editDescription = new QPlainTextEdit(tab);
	editDescription->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	vbox->addWidget(editDescription, 1);

	return tab;
}

QWidget* ProfileSettingsDialog::buildLaunchTab()
{
	QWidget* tab = new QWidget(this);
	QHBoxLayout* columns = new QHBoxLayout(tab);

	QVBoxLayout* leftCol = new QVBoxLayout();

	QGroupBox* grpMode = new QGroupBox(LStr("LAUNCHER_LAUNCH_MODE", "Launch Mode"), tab);
	grpMode->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QGridLayout* modeGrid = new QGridLayout(grpMode);
	QButtonGroup* modeGroup = new QButtonGroup(grpMode);

	radioNormal = new QRadioButton(LStr("OPTVAL_NORMAL", "Normal"), grpMode);
	radioMap = new QRadioButton(LStr("OPTVAL_MAP", "Map"), grpMode);
	radioSavegame = new QRadioButton(LStr("LAUNCHER_MODE_SAVE", "Savegame"), grpMode);
	radioDemoPlay = new QRadioButton(LStr("LAUNCHER_MODE_DEMO", "Demo Playback"), grpMode);

	for (QRadioButton* r : {radioNormal, radioMap, radioSavegame, radioDemoPlay})
	{
		modeGroup->addButton(r);
		connect(r, &QRadioButton::toggled, this, &ProfileSettingsDialog::onLaunchModeChanged);
	}

	editMap = new QLineEdit(grpMode);
	editMap->setPlaceholderText(LStr("LAUNCHER_MAP_PLACEHOLDER", "MAP01, E1M1 etc."));

	editSavegame = new QLineEdit(grpMode);
	QPushButton* btnSave = new QPushButton("...", grpMode);
	connect(btnSave, &QPushButton::clicked, this, [this]()
	{
		const QString profDir = profile.filePath.empty() ? QString() : QFileInfo(qStr(profile.filePath)).absolutePath();
		const QString resolvedSaveDir = expandProfilePathTokens(editSaveDir->text(), profDir);
		const QString curSave = editSavegame->text().trimmed();
		const QString startDir = curSave.isEmpty()
			? resolvedSaveDir
			: expandProfilePathTokens(curSave, resolvedSaveDir.isEmpty() ? profDir : resolvedSaveDir);
		const QString filter = QString("%1 (*.zds);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_SAVES", "Savegames"), LStr("FILEPICKER_ANY", "All Files"));
		const QString p = browsePath(LStr("LAUNCHER_SELECT_SAVE_TITLE", "Select Savegame"), filter, startDir);
		if (!p.isEmpty())
		{
			QString displayed = p;
			if (!resolvedSaveDir.isEmpty())
			{
				const QString cleanDir = normalizeSlashPath(QFileInfo(resolvedSaveDir).absoluteFilePath());
				const QString cleanFile = normalizeSlashPath(QFileInfo(p).absoluteFilePath());
				const QString prefix = cleanDir.endsWith('/') ? cleanDir : (cleanDir + '/');
				if (cleanFile.startsWith(prefix, launcherPathCaseSensitivity()))
					displayed = QDir(cleanDir).relativeFilePath(cleanFile).replace('\\', '/');
			}
			editSavegame->setText(displayed);
		}
	});

	editDemoPlay = new QLineEdit(grpMode);
	QPushButton* btnDemo = new QPushButton("...", grpMode);
	connect(btnDemo, &QPushButton::clicked, this, [this]()
	{
		const QString profDir = profile.filePath.empty() ? QString() : QFileInfo(qStr(profile.filePath)).absolutePath();
		const QString resolvedDemoDir = expandProfilePathTokens(editDemoDir->text(), profDir);
		const QString curDemo = editDemoPlay->text().trimmed();
		const QString startDir = curDemo.isEmpty()
			? resolvedDemoDir
			: expandProfilePathTokens(curDemo, resolvedDemoDir.isEmpty() ? profDir : resolvedDemoDir);
		const QString filter = QString("%1 (*.lmp);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_DEMOS", "Demos"), LStr("FILEPICKER_ANY", "All Files"));
		const QString p = browsePath(LStr("LAUNCHER_SELECT_DEMO_TITLE", "Select Demo"), filter, startDir);
		if (!p.isEmpty())
			editDemoPlay->setText(p);
	});

	chkRecordDemo = new QCheckBox(LStr("LAUNCHER_RECORD_DEMO", "Record Demo:"), grpMode);
	editRecordDemo = new QLineEdit(grpMode);
	editRecordDemo->setPlaceholderText(LStr("LAUNCHER_RECORD_DEMO_PLACEHOLDER", "demo1"));
	connect(chkRecordDemo, &QCheckBox::toggled, editRecordDemo, &QWidget::setEnabled);

	saveRowWidget = createPathBrowseRow(editSavegame, btnSave, grpMode);
	demoRowWidget = createPathBrowseRow(editDemoPlay, btnDemo, grpMode);

	modeGrid->addWidget(radioNormal, 0, 0);
	modeGrid->addWidget(radioMap, 1, 0);
	modeGrid->addWidget(editMap, 1, 1);
	modeGrid->addWidget(radioSavegame, 2, 0);
	modeGrid->addWidget(saveRowWidget, 2, 1);
	modeGrid->addWidget(radioDemoPlay, 3, 0);
	modeGrid->addWidget(demoRowWidget, 3, 1);
	modeGrid->addWidget(chkRecordDemo, 4, 0);
	modeGrid->addWidget(editRecordDemo, 4, 1);
	leftCol->addWidget(grpMode);

	QGroupBox* grpDiff = new QGroupBox(LStr("MNU_SKILL", "Difficulty"), tab);
	grpDiff->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QVBoxLayout* diffLayout = new QVBoxLayout(grpDiff);

	QHBoxLayout* skillRow = new QHBoxLayout();
	skillRow->addWidget(new QLabel(LStr("LAUNCHER_SKILL", "Skill:"), grpDiff));
	comboSkill = new QComboBox(grpDiff);
	comboSkill->addItem(LStr("OPTVAL_DEFAULT", "Default"), 0);
	comboSkill->addItem("1 - " + LStr("SKILL_BABY", "I'm too young to die"), 1);
	comboSkill->addItem("2 - " + LStr("SKILL_EASY", "Hey, not too rough"), 2);
	comboSkill->addItem("3 - " + LStr("SKILL_NORMAL", "Hurt me plenty"), 3);
	comboSkill->addItem("4 - " + LStr("SKILL_HARD", "Ultra-Violence"), 4);
	comboSkill->addItem("5 - " + LStr("SKILL_NIGHTMARE", "Nightmare!"), 5);
	skillRow->addWidget(comboSkill, 1);
	diffLayout->addLayout(skillRow);
	diffLayout->addSpacing(4);

	chkFast = new QCheckBox(LStr("GMPLYMNU_FASTMONSTERS", "Fast Monsters"), grpDiff);
	chkRespawn = new QCheckBox(LStr("GMPLYMNU_MONSTERSRESPAWN", "Respawn Monsters"), grpDiff);
	chkNoMonsters = new QCheckBox(LStr("GMPLYMNU_NOMONSTERS", "No Monsters"), grpDiff);
	chkMultiItems = new QCheckBox(LStr("GMPLYMNU_ALWAYSSPAWNMULTI", "Allow Multiplayer Items"), grpDiff);
	chkPistolStart = new QCheckBox(LStr("GMPLYMNU_PISTOLSTART", "Pistol start every map"), grpDiff);
	chkPistolStart->setToolTip(LStr("LAUNCHER_PISTOL_START_TIP", "Reset player inventory at every level transition (DF3_PISTOL_START / sv_pistolstart). Separate from 'Restart level on death'."));

	connect(chkFast, &QCheckBox::toggled, this, [this](bool on)
	{
		if (on) flagValues.dmflags |= DF_FAST_MONSTERS; else flagValues.dmflags &= ~DF_FAST_MONSTERS;
		updateFlagSummary();
	});
	connect(chkRespawn, &QCheckBox::toggled, this, [this](bool on)
	{
		if (on) flagValues.dmflags |= DF_MONSTERS_RESPAWN; else flagValues.dmflags &= ~DF_MONSTERS_RESPAWN;
		updateFlagSummary();
	});
	connect(chkNoMonsters, &QCheckBox::toggled, this, [this](bool on)
	{
		if (on) flagValues.dmflags |= DF_NO_MONSTERS; else flagValues.dmflags &= ~DF_NO_MONSTERS;
		updateFlagSummary();
	});
	connect(chkMultiItems, &QCheckBox::toggled, this, [this](bool on)
	{
		if (on) flagValues.dmflags2 |= DF2_ALWAYS_SPAWN_MULTI; else flagValues.dmflags2 &= ~DF2_ALWAYS_SPAWN_MULTI;
		updateFlagSummary();
	});
	connect(chkPistolStart, &QCheckBox::toggled, this, [this](bool on)
	{
		if (on) flagValues.dmflags3 |= DF3_PISTOL_START; else flagValues.dmflags3 &= ~DF3_PISTOL_START;
		updateFlagSummary();
	});

	for (QCheckBox* c : {chkFast, chkRespawn, chkNoMonsters, chkMultiItems, chkPistolStart})
		diffLayout->addWidget(c);
	leftCol->addWidget(grpDiff);

	QGroupBox* grpPlayer = new QGroupBox(LStr("OPTVAL_PLAYER", "Player"), tab);
	grpPlayer->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QFormLayout* playerForm = new QFormLayout(grpPlayer);
	playerForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	editPlayerName = new QLineEdit(grpPlayer);
	editPlayerClass = new QLineEdit(grpPlayer);
	comboPlayerGender = new QComboBox(grpPlayer);
	comboPlayerGender->addItems({LStr("OPTVAL_DEFAULT", "Default"), LStr("OPTVAL_MALE", "Male"), LStr("OPTVAL_FEMALE", "Female"), LStr("OPTVAL_NEUTRAL", "Neutral")});

	comboWadLang = new QComboBox(grpPlayer);
	comboWadLang->addItem(LStr("LAUNCHER_INGAME_OPTION", "In-Game Option"), "default");
	for (const auto& lang : getLauncherLanguages())
		comboWadLang->addItem(lang.name, lang.code);

	playerForm->addRow(ensureTrailingColon(LStr("PLYRMNU_NAME", "Name")), editPlayerName);
	playerForm->addRow(ensureTrailingColon(LStr("PICKER_PLAYERCLASS", "Player Class")), editPlayerClass);
	playerForm->addRow(ensureTrailingColon(LStr("PLYRMNU_PLAYERGENDER", "Gender")), comboPlayerGender);
	playerForm->addRow(ensureTrailingColon(LStr("OPTMNU_LANGUAGE", "Language")), comboWadLang);
	leftCol->addWidget(grpPlayer);
	leftCol->addStretch();

	QVBoxLayout* rightCol = new QVBoxLayout();

	QGroupBox* grpRemote = new QGroupBox(LStr("LAUNCHER_JOIN_MP", "Join Multiplayer"), tab);
	grpRemote->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QFormLayout* remoteForm = new QFormLayout(grpRemote);
	remoteForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	editRemoteAddr = new QLineEdit(grpRemote);
	editRemoteAddr->setPlaceholderText("127.0.0.1");
	spinRemotePort = new QSpinBox(grpRemote);
	spinRemotePort->setRange(0, 65535);
	spinRemotePort->setSpecialValueText(LStr("PICKER_PORTHINT", "Default 5029"));
	spinRemoteTeam = new QSpinBox(grpRemote);
	spinRemoteTeam->setRange(0, 255);
	spinRemoteTeam->setToolTip(LStr("PICKER_TEAMHINT", "255 = Random"));

	remoteForm->addRow(ensureTrailingColon(LStr("PICKER_IP", "Host IP:")), editRemoteAddr);
	remoteForm->addRow(ensureTrailingColon(LStr("PICKER_PORT", "Host Port:")), spinRemotePort);
	remoteForm->addRow(ensureTrailingColon(LStr("PICKER_TEAM", "Team #:")), spinRemoteTeam);
	rightCol->addWidget(grpRemote);

	QGroupBox* grpHost = new QGroupBox(LStr("LAUNCHER_HOST_MP", "Host Multiplayer"), tab);
	grpHost->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QFormLayout* hostForm = new QFormLayout(grpHost);
	hostForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	spinHostPort = new QSpinBox(grpHost);
	spinHostPort->setRange(0, 65535);
	spinHostPort->setSpecialValueText(LStr("PICKER_PORTHINT", "Default 5029"));
	spinMaxPlayers = new QSpinBox(grpHost);
	spinMaxPlayers->setRange(1, 64);

	comboTicRate = new QComboBox(grpHost);
	comboTicRate->addItems({"35 Hz", "17.5 Hz", "11.6 Hz"});
	chkExtraTic = new QCheckBox(LStr("LAUNCHER_EXTRA_TIC", "Extra Tic"), grpHost);
	chkExtraTic->setToolTip(LStr("LAUNCHER_EXTRA_TIC_TIP", "Send an extra tic with each network packet to reduce lag spikes (-extratic)."));

	comboGamemode = new QComboBox(grpHost);
	comboGamemode->addItem(LStr("OPTVAL_NONE", "None"));
	comboGamemode->addItem(LStr("PICKER_COOP", "Co-op"));
	comboGamemode->addItem(LStr("PICKER_DM", "Deathmatch"));
	comboGamemode->addItem(LStr("PICKER_TDM", "Team Deathmatch"));

	chkHostAltDM = new QCheckBox(LStr("PICKER_ALTDM", "Alt Deathmatch"), grpHost);

	spinHostTeam = new QSpinBox(grpHost);
	spinHostTeam->setRange(0, 255);
	spinHostTeam->setToolTip(LStr("PICKER_TEAMHINT", "255 = Random"));
	connect(comboGamemode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx)
	{
		const bool isDM = (idx == 2 || idx == 3);
		chkHostAltDM->setEnabled(isDM);
		if (!isDM)
			chkHostAltDM->setChecked(false);
		spinHostTeam->setEnabled(idx == 3);
	});

	int dropdownHeight = 0;
	for (const QComboBox* combo : {comboTicRate, comboGamemode})
		dropdownHeight = std::max(dropdownHeight, combo->sizeHint().height());
	for (QSpinBox* spin : {spinRemotePort, spinRemoteTeam, spinHostPort, spinMaxPlayers, spinHostTeam})
		spin->setMinimumHeight(dropdownHeight);

	hostForm->addRow(ensureTrailingColon(LStr("PICKER_PORT", "Host Port:")), spinHostPort);
	hostForm->addRow(ensureTrailingColon(LStr("PICKER_PLAYERS", "Max Players:")), spinMaxPlayers);
	hostForm->addRow(ensureTrailingColon(LStr("PICKER_NETRATE", "Packet Ticrate:")), comboTicRate);
	hostForm->addRow(QString(), chkExtraTic);
	hostForm->addRow(ensureTrailingColon(LStr("PICKER_GAMEMODE", "Game Mode:")), comboGamemode);
	hostForm->addRow(QString(), chkHostAltDM);
	hostForm->addRow(ensureTrailingColon(LStr("PICKER_TEAM", "Team #:")), spinHostTeam);
	rightCol->addWidget(grpHost);

	QGroupBox* grpCompat = new QGroupBox(LStr("LAUNCHER_COMPAT_AND_FLAGS", "Compatibility and Flags"), tab);
	grpCompat->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QVBoxLayout* compatLayout = new QVBoxLayout(grpCompat);
	QFormLayout* compatForm = new QFormLayout();
	compatForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

	comboEngineComplevel = new QComboBox(grpCompat);
	for (const EngineComplevelInfo& cl : getEngineComplevels())
		comboEngineComplevel->addItem(cl.label, cl.value);
	comboEngineComplevel->setToolTip(LStr("LAUNCHER_COMPLEVEL_TIP", "Sets UZDoom's -complevel parameter (applies Doom-only MAPINFO compatibility defaults per map; does not modify compatflags CVARs)."));

	QWidget* compatModeRow = new QWidget(grpCompat);
	QHBoxLayout* compRow = new QHBoxLayout(compatModeRow);
	compRow->setContentsMargins(0, 0, 0, 0);
	comboCompatLevel = new QComboBox(compatModeRow);
	for (const CompatModeInfo& cm : getCompatModes())
		comboCompatLevel->addItem(cm.label, cm.id);
	comboCompatLevel->setToolTip(LStr("LAUNCHER_COMPATMODE_TIP", "Selects a compatibility mode preset (-compatmode), updating compatflags and compatflags2."));
	connect(comboCompatLevel, QOverload<int>::of(&QComboBox::activated), this, [this](int index)
	{
		const int id = comboCompatLevel->itemData(index).toInt();
		if (id < 0)
			return;
		CompatModeInfo info;
		if (findCompatModeById(id, info))
		{
			flagValues.compatflags = info.compatflags;
			flagValues.compatflags2 = info.compatflags2;
			syncCompatModeFromFlags();
			updateFlagSummary();
		}
	});
	QPushButton* btnMoreFlags = new QPushButton(LStr("LAUNCHER_MORE", "More..."), compatModeRow);
	connect(btnMoreFlags, &QPushButton::clicked, this, &ProfileSettingsDialog::onOpenFlagEditor);
	compRow->addWidget(comboCompatLevel, 1);
	compRow->addWidget(btnMoreFlags);

	compatForm->addRow(LStr("LAUNCHER_COMPLEVEL", "Complevel:"), comboEngineComplevel);
	compatForm->addRow(ensureTrailingColon(LStr("CMPTMNU_MODE", "Compatibility mode")), compatModeRow);
	compatLayout->addLayout(compatForm);

	lblFlagSummary = new QLabel(grpCompat);
	lblFlagSummary->setWordWrap(true);
	compatLayout->addWidget(lblFlagSummary);
	rightCol->addWidget(grpCompat);
	rightCol->addStretch();

	columns->addLayout(leftCol, 1);
	columns->addSpacing(12);
	columns->addLayout(rightCol, 1);
	return tab;
}

QWidget* ProfileSettingsDialog::buildFilesTab()
{
	QWidget* tab = new QWidget(this);
	QVBoxLayout* vbox = new QVBoxLayout(tab);

	QFormLayout* pathsForm = new QFormLayout();
	pathsForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	editConfigFile = new QLineEdit(tab);
	editConfigFile->setPlaceholderText(LStr("LAUNCHER_GLOBAL_INI_PLACEHOLDER", "Leave empty to use Global INI"));
	connect(editConfigFile, &QLineEdit::textChanged, editConfigFile, [this](const QString& text)
	{
		editConfigFile->setToolTip(text.trimmed());
	});
	QPushButton* btnCfg = new QPushButton("...", tab);
	connect(btnCfg, &QPushButton::clicked, this, [this]()
	{
		const QString filter = QString("%1 (*.ini);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_CONFIG", "Config"), LStr("FILEPICKER_ANY", "All Files"));
		const QString p = browsePath(LStr("LAUNCHER_SELECT_CONFIG_TITLE", "Select Config File"), filter, editConfigFile->text());
		if (!p.isEmpty()) editConfigFile->setText(p);
	});
	QPushButton* btnOpenCfg = new QPushButton(LStr("LAUNCHER_INI_MENU", "INI"), tab);
	btnOpenCfg->setProperty("viewOnlyAllowed", true);
	QMenu* iniMenu = new QMenu(btnOpenCfg);
	QAction* actOpenIni = iniMenu->addAction(LStr("LAUNCHER_OPEN_INI", "Open INI"));
	iniMenu->addSeparator();
	QAction* actImportIni = iniMenu->addAction(LStr("LAUNCHER_IMPORT_GLOBAL_INI", "Import from Global INI"));
	QAction* actExportIni = iniMenu->addAction(LStr("LAUNCHER_EXPORT_GLOBAL_INI", "Export to Global INI"));
	connect(iniMenu, &QMenu::aboutToShow, this, [this, actOpenIni, actImportIni, actExportIni]()
	{
		bool usesGlobal = false;
		resolveProfileIniPath(editConfigFile->text(), qStr(profile.filePath), &usesGlobal);
		const bool canSync = !readOnlyMode && !usesGlobal && !getGlobalConfigIniPath().isEmpty();
		actOpenIni->setText(usesGlobal
			? LStr("LAUNCHER_OPEN_PROFILE_GLOBAL_INI", "Open INI File (Global)")
			: LStr("LAUNCHER_OPEN_INI", "Open INI"));
		actImportIni->setEnabled(canSync);
		actExportIni->setEnabled(canSync);
	});
	connect(actOpenIni, &QAction::triggered, this, [this]()
	{
		bool usesGlobal = false;
		const QString resolved = resolveProfileIniPath(editConfigFile->text(), qStr(profile.filePath), &usesGlobal);
		openLauncherIniFile(resolved, usesGlobal, this);
	});
	connect(actImportIni, &QAction::triggered, this, [this]() { syncGlobalIni(false); });
	connect(actExportIni, &QAction::triggered, this, [this]() { syncGlobalIni(true); });
	btnOpenCfg->setMenu(iniMenu);

	auto makeOpenDirButton = [&](QLineEdit* dirEdit, const QString& labelName) -> QPushButton*
	{
		connect(dirEdit, &QLineEdit::textChanged, dirEdit, [dirEdit](const QString& text)
		{
			dirEdit->setToolTip(text.trimmed());
		});
		QPushButton* btnOpen = new QPushButton(LStr("LAUNCHER_OPEN", "Open"), tab);
		btnOpen->setProperty("viewOnlyAllowed", true);
		connect(btnOpen, &QPushButton::clicked, this, [this, dirEdit, labelName]()
		{
			const QString dirPath = dirEdit->text().trimmed();
			if (dirPath.isEmpty())
			{
				QMessageBox::information(this, LStr("LAUNCHER_OPEN_FOLDER", "Open Folder"),
					LStr("LAUNCHER_NO_DIR_PATH_MSG", "No %1 path is configured for this profile yet.").arg(labelName));
				return;
			}
			const QString profDir = profile.filePath.empty() ? QString() : QFileInfo(qStr(profile.filePath)).absolutePath();
			const QString absDir = QFileInfo(expandProfilePathTokens(dirPath, profDir)).absoluteFilePath();
			if (!QFileInfo::exists(absDir) && !QDir().mkpath(absDir))
			{
				QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"),
					LStr("LAUNCHER_CREATE_DIR_ERR", "Could not create folder:\n%1").arg(QDir::toNativeSeparators(absDir)));
				return;
			}
			QDesktopServices::openUrl(QUrl::fromLocalFile(absDir));
		});
		return btnOpen;
	};

	editSaveDir = new QLineEdit(tab);
	QPushButton* btnSaveDir = new QPushButton("...", tab);
	connect(btnSaveDir, &QPushButton::clicked, this, [this]()
	{
		const QString p = browsePath(LStr("LAUNCHER_SELECT_SAVE_DIR", "Select Save Directory"), {}, editSaveDir->text(), true);
		if (!p.isEmpty()) editSaveDir->setText(p);
	});
	QPushButton* btnOpenSaveDir = makeOpenDirButton(editSaveDir, LStr("LAUNCHER_SAVE_DIR_NAME", "save directory"));

	editShotDir = new QLineEdit(tab);
	QPushButton* btnShotDir = new QPushButton("...", tab);
	connect(btnShotDir, &QPushButton::clicked, this, [this]()
	{
		const QString p = browsePath(LStr("LAUNCHER_SELECT_SHOT_DIR", "Select Screenshot Directory"), {}, editShotDir->text(), true);
		if (!p.isEmpty()) editShotDir->setText(p);
	});
	QPushButton* btnOpenShotDir = makeOpenDirButton(editShotDir, LStr("LAUNCHER_SHOT_DIR_NAME", "screenshot directory"));

	editDemoDir = new QLineEdit(tab);
	QPushButton* btnDemoDir = new QPushButton("...", tab);
	connect(btnDemoDir, &QPushButton::clicked, this, [this]()
	{
		const QString p = browsePath(LStr("LAUNCHER_SELECT_DEMO_DIR", "Select Demo Directory"), {}, editDemoDir->text(), true);
		if (!p.isEmpty()) editDemoDir->setText(p);
	});
	QPushButton* btnOpenDemoDir = makeOpenDirButton(editDemoDir, LStr("LAUNCHER_DEMO_DIR_NAME", "demo directory"));

	int openBtnWidth = btnOpenCfg->sizeHint().width();
	for (QPushButton* b : {btnOpenSaveDir, btnOpenShotDir, btnOpenDemoDir})
		openBtnWidth = std::max(openBtnWidth, b->sizeHint().width());
	for (QPushButton* b : {btnOpenCfg, btnOpenSaveDir, btnOpenShotDir, btnOpenDemoDir})
		b->setFixedWidth(openBtnWidth);

	pathsForm->addRow(LStr("LAUNCHER_CONFIG_FILE", "Config File:"), createPathBrowseRow(editConfigFile, btnCfg, tab, btnOpenCfg));
	pathsForm->addRow(LStr("LAUNCHER_SAVE_DIR", "Save Directory:"), createPathBrowseRow(editSaveDir, btnSaveDir, tab, btnOpenSaveDir));
	pathsForm->addRow(LStr("LAUNCHER_SHOT_DIR", "Screenshot Directory:"), createPathBrowseRow(editShotDir, btnShotDir, tab, btnOpenShotDir));
	pathsForm->addRow(LStr("LAUNCHER_DEMO_DIR", "Demo Directory:"), createPathBrowseRow(editDemoDir, btnDemoDir, tab, btnOpenDemoDir));
	vbox->addLayout(pathsForm);

	QHBoxLayout* modsHeader = new QHBoxLayout();
	QLabel* lblMods = new QLabel(LStr("LAUNCHER_MODS", "Mods"), tab);
	QFont f = lblMods->font();
	f.setBold(true);
	lblMods->setFont(f);
	lblMods->setContentsMargins(0, 0, 0, std::max(2, lblMods->fontMetrics().descent()));
	modsHeader->addWidget(lblMods, 0, Qt::AlignVCenter);

	chkCopyModsToProfile = new QCheckBox(LStr("LAUNCHER_COPY_MODS", "Copy added mods to profile"), tab);
	chkCopyModsToProfile->setToolTip(LStr("LAUNCHER_COPY_MODS_TIP",
		"When enabled, added mods are copied into this profile's mods/ folder.\nWhen disabled, mods are referenced from their original location without copying."));
	modsHeader->addSpacing(12);
	modsHeader->addWidget(chkCopyModsToProfile, 0, Qt::AlignVCenter);
	modsHeader->addStretch();

	QPushButton* btnAddMod = new QPushButton("+ " + LStr("LAUNCHER_ADD_MOD", "Add Mod File"), tab);
	btnAddMod->setMinimumSize(160, 32);
	connect(btnAddMod, &QPushButton::clicked, this, &ProfileSettingsDialog::onAddModFiles);
	modsHeader->addWidget(btnAddMod, 0, Qt::AlignVCenter);
	vbox->addLayout(modsHeader);

	listMods = new QListWidget(tab);
	listMods->setSelectionMode(QAbstractItemView::SingleSelection);
	listMods->setAlternatingRowColors(true);
	listMods->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	vbox->addWidget(listMods, 1);

	return tab;
}

QWidget* ProfileSettingsDialog::buildOutputTab()
{
	QWidget* tab = new QWidget(this);
	QHBoxLayout* cols = new QHBoxLayout(tab);

	auto makeTriStateCombo = [](QWidget* parent) -> QComboBox*
	{
		auto* combo = new QComboBox(parent);
		combo->addItem(LStr("LAUNCHER_INGAME_OPTION", "In-Game Option"), -1);
		combo->addItem(LStr("OPTVAL_ON", "On"), 1);
		combo->addItem(LStr("OPTVAL_OFF", "Off"), 0);
		return combo;
	};

	QVBoxLayout* leftCol = new QVBoxLayout();
	QGroupBox* grpGen = new QGroupBox(LStr("PICKER_GENERAL", "General"), tab);
	grpGen->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QVBoxLayout* genBox = new QVBoxLayout(grpGen);

	QFormLayout* genForm = new QFormLayout();
	genForm->setContentsMargins(0, 0, 0, 0);
	comboFullscreen = makeTriStateCombo(grpGen);
	comboVsync = makeTriStateCombo(grpGen);
	comboFileLoadStrictness = new QComboBox(grpGen);
	comboFileLoadStrictness->addItem(LStr("LAUNCHER_INHERIT_INI", "From INI"), -1);
	comboFileLoadStrictness->addItem(LStr("OPTVAL_DEFAULT", "Default"), REQUIRE_DEFAULT);
	comboFileLoadStrictness->addItem(LStr("OPTVAL_LAX", "Lax"), REQUIRE_NONE);
	comboFileLoadStrictness->addItem(LStr("OPTVAL_STRICT", "Strict"), REQUIRE_ALL);
	genForm->addRow(ensureTrailingColon(LStr("VIDMNU_FULLSCREEN", "Fullscreen")), comboFullscreen);
	genForm->addRow(ensureTrailingColon(LStr("DSPLYMNU_VSYNC", "Vertical Sync")), comboVsync);
	genForm->addRow(ensureTrailingColon(LStr("PICKER_FILELOADING", "File Loading")), comboFileLoadStrictness);
	genBox->addLayout(genForm);

	genBox->addSpacing(6);
	chkSupportWads = new QCheckBox(LStr("PICKER_SUPPORTWADS", "Load Support WADs"), grpGen);
	chkSupportWads->setToolTip(LStr("LAUNCHER_SUPPORTWADS_TIP", "Loads optional ID24 support resources (id24res.wad) when available, adding Legacy of Rust / ID24 weapons and assets. Automatically disabled in multiplayer."));
	chkDisableAutoload = new QCheckBox(LStr("PICKER_NOAUTOLOAD", "Disable Autoload"), grpGen);
	chkDisableAutoload->setToolTip(LStr("LAUNCHER_NOAUTOLOAD_TIP", "Skips Global.Autoload, per-IWAD autoload sections, zvox.wad, and skins/ (-noautoload). Extra Graphics on the right are controlled separately."));
	for (QCheckBox* c : {chkSupportWads, chkDisableAutoload})
		genBox->addWidget(c);

	leftCol->addWidget(grpGen);
	leftCol->addStretch();

	QVBoxLayout* rightCol = new QVBoxLayout();

	QGroupBox* grpApi = new QGroupBox(LStr("PICKER_PREFERBACKEND", "Rendering API"), tab);
	grpApi->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QVBoxLayout* apiBox = new QVBoxLayout(grpApi);
	comboRenderingAPI = new QComboBox(grpApi);
	comboRenderingAPI->addItem(LStr("LAUNCHER_INGAME_OPTION", "In-Game Option"), -1);
	comboRenderingAPI->addItem(LStr("OPTVAL_VULKAN", "Vulkan"), 1);
	comboRenderingAPI->addItem(LStr("OPTVAL_OPENGL", "OpenGL"), 0);
	comboRenderingAPI->addItem(LStr("OPTVAL_OPENGLES", "OpenGL ES"), 2);
	apiBox->addWidget(comboRenderingAPI);

	QGroupBox* grpExtra = new QGroupBox(LStr("PICKER_EXTRA", "Extra Graphics"), tab);
	grpExtra->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	QVBoxLayout* extraBox = new QVBoxLayout(grpExtra);
	chkLights = new QCheckBox(LStr("PICKER_LIGHTS", "Lights"), grpExtra);
	chkBrightmaps = new QCheckBox(LStr("PICKER_BRIGHTMAPS", "Brightmaps"), grpExtra);
	chkWidescreen = new QCheckBox(LStr("PICKER_WIDESCREEN", "Widescreen"), grpExtra);
	for (QCheckBox* c : {chkLights, chkBrightmaps, chkWidescreen})
		extraBox->addWidget(c);

	QFormLayout* extraForm = new QFormLayout();
	extraForm->setContentsMargins(0, 6, 0, 0);
	comboDynLights = makeTriStateCombo(grpExtra);
	comboShadowmaps = makeTriStateCombo(grpExtra);
	extraForm->addRow(ensureTrailingColon(LStr("GLLIGHTMNU_LIGHTSENABLED", "Dynamic Lights")), comboDynLights);
	extraForm->addRow(ensureTrailingColon(LStr("GLLIGHTMNU_LIGHTSHADOWMAP", "Enable Shadowmaps")), comboShadowmaps);
	extraBox->addLayout(extraForm);

	rightCol->addWidget(grpApi);
	rightCol->addWidget(grpExtra);
	rightCol->addStretch();

	cols->addLayout(leftCol, 1);
	cols->addSpacing(12);
	cols->addLayout(rightCol, 1);
	return tab;
}

QWidget* ProfileSettingsDialog::buildAdvancedTab()
{
	QWidget* tab = new QWidget(this);
	QVBoxLayout* vbox = new QVBoxLayout(tab);

	QHBoxLayout* appendHeader = new QHBoxLayout();
	appendHeader->addWidget(new QLabel(ensureTrailingColon(LStr("PICKER_ADDPARM", "Additional Parameters:")), tab));
	appendHeader->addStretch();
	QPushButton* btnBrowseAppend = new QPushButton(LStr("LAUNCHER_SELECT_FILE", "Select File..."), tab);
	btnBrowseAppend->setToolTip(LStr("LAUNCHER_SELECT_FILE_TIP", "Pick file(s) and append them to Additional Parameters (auto-adds -file / -deh / +exec / -playdemo when no switch precedes them)."));
	connect(btnBrowseAppend, &QPushButton::clicked, this, [this]()
	{
		const QString startDir = profile.filePath.empty()
			? qStr(LauncherConst::EXEC_DIR)
			: QFileInfo(qStr(profile.filePath)).absolutePath();
		const QString filter = QString("%1 (*.wad *.iwad *.pwad *.pk3 *.pk7 *.ipk3 *.ipk7 *.deh *.bex *.cfg *.lmp);;%2 (*.*)")
			.arg(LStr("LAUNCHER_FILTER_DOOM_FILES", "Doom Files"), LStr("FILEPICKER_ANY", "All Files"));
		const QStringList picked = QFileDialog::getOpenFileNames(
			this,
			LStr("LAUNCHER_SELECT_APPEND_FILES", "Select File(s) for Additional Parameters"),
			startDir,
			filter);
		if (picked.isEmpty())
			return;
		QString current = editAppendArgs->toPlainText();
		const QString trailingSwitch = trailingFileTakingSwitch(current);
		QStringList tokens;
		for (int i = 0; i < picked.size(); ++i)
		{
			const QString& p = picked[i];
			const QString desiredSwitch = switchForAdditionalFile(p);
			const bool canReuseTrailing = (i == 0 && !trailingSwitch.isEmpty())
				|| (trailingSwitch == QStringLiteral("-file") && desiredSwitch == QStringLiteral("-file"));
			if (!canReuseTrailing)
				tokens << desiredSwitch;
			tokens << quoteAdditionalArg(p);
		}
		if (!current.trimmed().isEmpty() && !current.endsWith(' ') && !current.endsWith('\n'))
			current += ' ';
		current += tokens.join(' ');
		editAppendArgs->setPlainText(current);
	});
	appendHeader->addWidget(btnBrowseAppend);
	vbox->addLayout(appendHeader);

	editAppendArgs = new QPlainTextEdit(tab);
	editAppendArgs->setFixedHeight(100);
	editAppendArgs->setPlaceholderText(LStr("LAUNCHER_APPEND_ARGS_PLACEHOLDER", "Parameters appended after profile options..."));
	connect(editAppendArgs, &QPlainTextEdit::textChanged, this, [this]()
	{
		if (!loading)
			updateCommandPreview();
	});
	vbox->addWidget(editAppendArgs);

	vbox->addSpacing(8);

	QGroupBox* grpCmd = new QGroupBox(LStr("LAUNCHER_COMMAND_PREVIEW", "Launch Command Preview"), tab);
	QVBoxLayout* cmdLayout = new QVBoxLayout(grpCmd);

	QHBoxLayout* cmdTopRow = new QHBoxLayout();
	cmdTopRow->addWidget(new QLabel(LStr("LAUNCHER_PREVIEW_MODE", "Mode:"), grpCmd));
	comboPreviewMode = new QComboBox(grpCmd);
	comboPreviewMode->setProperty("viewOnlyAllowed", true);
	comboPreviewMode->addItem(LStr("PICKER_PLAY", "Play Game"), static_cast<int>(LaunchTargetMode::Single));
	comboPreviewMode->addItem(LStr("PICKER_PLAYHOST", "Host Game"), static_cast<int>(LaunchTargetMode::Host));
	comboPreviewMode->addItem(LStr("PICKER_PLAYJOIN", "Join Game"), static_cast<int>(LaunchTargetMode::Join));
	connect(comboPreviewMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int)
	{
		if (!loading)
			updateCommandPreview();
	});
	cmdTopRow->addWidget(comboPreviewMode);
	cmdTopRow->addStretch();

	copyCmdTimer = new QTimer(this);
	copyCmdTimer->setSingleShot(true);
	connect(copyCmdTimer, &QTimer::timeout, this, [this]()
	{
		if (btnCopyCommand)
			btnCopyCommand->setText(LStr("ACTION_COPYTOCLIPBOARD", "Copy to Clipboard"));
	});

	btnCopyCommand = new QPushButton(LStr("ACTION_COPYTOCLIPBOARD", "Copy to Clipboard"), grpCmd);
	btnCopyCommand->setProperty("viewOnlyAllowed", true);
	connect(btnCopyCommand, &QPushButton::clicked, this, [this]()
	{
		updateCommandPreview();
		if (QClipboard* cb = QApplication::clipboard())
			cb->setText(editCommandPreview->toPlainText());
		btnCopyCommand->setText(LStr("LAUNCHER_COPIED", "Copied!"));
		copyCmdTimer->start(1400);
	});
	cmdTopRow->addWidget(btnCopyCommand);
	cmdLayout->addLayout(cmdTopRow);

	editCommandPreview = new QPlainTextEdit(grpCmd);
	editCommandPreview->setReadOnly(true);
	editCommandPreview->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	editCommandPreview->setMinimumHeight(110);
	cmdLayout->addWidget(editCommandPreview, 1);

	vbox->addWidget(grpCmd, 1);

	return tab;
}

QWidget* ProfileSettingsDialog::buildLogsTab()
{
	QWidget* tab = new QWidget(this);
	QVBoxLayout* vbox = new QVBoxLayout(tab);

	QHBoxLayout* topRow = new QHBoxLayout();
	topRow->addWidget(new QLabel(LStr("LAUNCHER_LOG_SESSION", "Session:"), tab));
	comboLogFiles = new QComboBox(tab);
	comboLogFiles->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	comboLogFiles->setMinimumContentsLength(24);
	connect(comboLogFiles, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int)
	{
		populateSessionFileTabs(false);
	});
	topRow->addWidget(comboLogFiles, 1);

	chkLogProblemsOnly = new QCheckBox(LStr("LAUNCHER_LOG_PROBLEMS_ONLY", "Errors / Warnings"), tab);
	connect(chkLogProblemsOnly, &QCheckBox::toggled, this, &ProfileSettingsDialog::applyLogFilter);
	topRow->addWidget(chkLogProblemsOnly);

	editLogFilter = new QLineEdit(tab);
	editLogFilter->setClearButtonEnabled(true);
	editLogFilter->setPlaceholderText(LStr("LAUNCHER_LOG_FILTER", "Filter log lines..."));
	editLogFilter->setFixedWidth(210);
	connect(editLogFilter, &QLineEdit::textChanged, this, &ProfileSettingsDialog::applyLogFilter);
	topRow->addWidget(editLogFilter);
	vbox->addLayout(topRow);

	QVBoxLayout* viewerLayout = new QVBoxLayout();
	viewerLayout->setContentsMargins(0, 0, 0, 0);
	viewerLayout->setSpacing(0);

	logFileTabs = new QTabBar(tab);
	logFileTabs->setExpanding(false);
	logFileTabs->setDrawBase(false);
	logFileTabs->setUsesScrollButtons(true);
	logFileTabs->setVisible(false);
	connect(logFileTabs, &QTabBar::currentChanged, this, [this](int)
	{
		loadSelectedLogFile();
	});
	viewerLayout->addWidget(logFileTabs);

	editLogView = new QPlainTextEdit(tab);
	editLogView->setReadOnly(true);
	editLogView->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	editLogView->setPlaceholderText(LStr("LAUNCHER_LOG_EMPTY", "No launch logs recorded for this profile yet.\nLaunch this profile to capture UZDoom's console output here."));
	attachLauncherLogHighlighter(editLogView);
	viewerLayout->addWidget(editLogView, 1);

	vbox->addLayout(viewerLayout, 1);

	QHBoxLayout* btnRow = new QHBoxLayout();
	QPushButton* btnRefreshLog = new QPushButton(LStr("LAUNCHER_REFRESH", "Refresh"), tab);
	connect(btnRefreshLog, &QPushButton::clicked, this, [this]() { refreshLogView(); });
	btnRow->addWidget(btnRefreshLog);

	copyLogTimer = new QTimer(this);
	copyLogTimer->setSingleShot(true);
	connect(copyLogTimer, &QTimer::timeout, this, [this]()
	{
		if (btnCopyLog)
			btnCopyLog->setText(LStr("ACTION_COPYTOCLIPBOARD", "Copy to Clipboard"));
	});

	btnCopyLog = new QPushButton(LStr("ACTION_COPYTOCLIPBOARD", "Copy to Clipboard"), tab);
	connect(btnCopyLog, &QPushButton::clicked, this, [this]()
	{
		if (QClipboard* cb = QApplication::clipboard())
			cb->setText(editLogView->toPlainText());
		btnCopyLog->setText(LStr("LAUNCHER_COPIED", "Copied!"));
		copyLogTimer->start(1400);
	});
	btnRow->addWidget(btnCopyLog);

	btnSaveSessionReport = new QPushButton(LStr("LAUNCHER_EXPORT_SESSION_ZIP", "Export ZIP..."), tab);
	connect(btnSaveSessionReport, &QPushButton::clicked, this, &ProfileSettingsDialog::onSaveSessionReport);
	btnRow->addWidget(btnSaveSessionReport);

	btnOpenLogsDir = new QPushButton(LStr("LAUNCHER_OPEN_LOGS_DIR", "Open Session Folder"), tab);
	connect(btnOpenLogsDir, &QPushButton::clicked, this, [this]()
	{
		const QString sessionPath = selectedSessionPath();
		const QFileInfo sfi(sessionPath);
		if (!sessionPath.isEmpty() && sfi.exists() && sfi.isDir())
		{
			QDesktopServices::openUrl(QUrl::fromLocalFile(sessionPath));
			return;
		}
		const QString dir = profileLogsDirPath();
		if (!dir.isEmpty())
		{
			QDir().mkpath(dir);
			QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
		}
	});
	btnRow->addWidget(btnOpenLogsDir);

	btnRow->addStretch();

	btnDeleteLog = new QPushButton(LStr("LAUNCHER_DELETE_SESSION", "Delete Session"), tab);
	connect(btnDeleteLog, &QPushButton::clicked, this, [this]()
	{
		removeSessionPath(selectedSessionPath());
		refreshLogView();
	});
	btnRow->addWidget(btnDeleteLog);

	btnClearAllLogs = new QPushButton(LStr("LAUNCHER_CLEAR_ALL", "Clear All"), tab);
	connect(btnClearAllLogs, &QPushButton::clicked, this, [this]()
	{
		if (!comboLogFiles || comboLogFiles->count() == 0)
			return;
		if (QMessageBox::question(this, LStr("LAUNCHER_CLEAR_ALL_LOGS", "Clear All Logs"),
			LStr("LAUNCHER_CLEAR_ALL_LOGS_MSG", "Delete all recorded launch sessions for this profile?"),
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
			return;
		for (int i = 0; i < comboLogFiles->count(); ++i)
			removeSessionPath(comboLogFiles->itemData(i).toString());
		refreshLogView();
	});
	btnRow->addWidget(btnClearAllLogs);

	vbox->addLayout(btnRow);
	return tab;
}

void ProfileSettingsDialog::populateQuickIwadCombo()
{
	if (!comboQuickIwad)
		return;

	const QSignalBlocker blocker(comboQuickIwad);
	comboQuickIwad->clear();

	struct IwadEntry
	{
		QString label;
		QString path;
	};
	std::vector<IwadEntry> entries;
	QSet<QString> seenPaths;

	auto addCandidate = [&](const QString& title, const QString& path)
	{
		const QString trimmed = path.trimmed();
		if (trimmed.isEmpty())
			return;
		const QString key = normalizePathKey(trimmed);
		if (seenPaths.contains(key))
			return;
		seenPaths.insert(key);

		const QString fileName = QFileInfo(trimmed).fileName();
		const QString label = title.isEmpty()
			? fileName
			: (fileName.isEmpty() ? title : QString("%1  [%2]").arg(title, fileName));
		entries.push_back({label, trimmed});
	};

	for (const Profile& p : allProfiles)
	{
		if (p.isIWAD && !p.iwadPath.empty())
			addCandidate(qStr(p.title), qStr(p.iwadPath));
	}
	for (const DiscoveredIWad& w : g_discoveredEngineIWads)
	{
		if (!w.path.empty())
			addCandidate(qStr(w.name), qStr(w.path));
	}

	std::sort(entries.begin(), entries.end(), [](const IwadEntry& a, const IwadEntry& b)
	{
		return a.label.compare(b.label, Qt::CaseInsensitive) < 0;
	});

	for (const IwadEntry& e : entries)
	{
		comboQuickIwad->addItem(e.label, e.path);
		comboQuickIwad->setItemData(comboQuickIwad->count() - 1, e.path, Qt::ToolTipRole);
	}

	comboQuickIwad->addItem(LStr("OPTVAL_CUSTOM", "Custom"), QStringLiteral("__custom__"));
	comboQuickIwad->addItem(LStr("LAUNCHER_BROWSE_IWAD", "Browse..."), QStringLiteral("__browse__"));
}

void ProfileSettingsDialog::syncQuickIwadFromPath(const QString& path)
{
	if (!comboQuickIwad)
		return;

	const QSignalBlocker blocker(comboQuickIwad);
	const QString trimmed = path.trimmed();
	const QString targetKey = trimmed.isEmpty() ? QString() : normalizePathKey(trimmed);
	const int customIdx = comboQuickIwad->findData(QStringLiteral("__custom__"));

	if (!targetKey.isEmpty())
	{
		for (int i = 0; i < comboQuickIwad->count(); ++i)
		{
			const QString itemPath = comboQuickIwad->itemData(i).toString();
			if (itemPath == QStringLiteral("__custom__") || itemPath == QStringLiteral("__browse__"))
				continue;
			if (normalizePathKey(itemPath) == targetKey)
			{
				comboQuickIwad->setCurrentIndex(i);
				if (customIdx >= 0)
					comboQuickIwad->setItemText(customIdx, LStr("OPTVAL_CUSTOM", "Custom"));
				return;
			}
		}
	}

	if (customIdx >= 0)
	{
		if (trimmed.isEmpty())
		{
			comboQuickIwad->setItemText(customIdx, QString("(%1)").arg(LStr("OPTVAL_NONE", "None")));
		}
		else
		{
			const QString fn = QFileInfo(trimmed).fileName();
			comboQuickIwad->setItemText(customIdx, fn.isEmpty()
				? LStr("OPTVAL_CUSTOM", "Custom")
				: QString("%1 (%2)").arg(LStr("OPTVAL_CUSTOM", "Custom"), fn));
		}
		comboQuickIwad->setCurrentIndex(customIdx);
	}
}

QString ProfileSettingsDialog::profileLogsDirPath() const
{
	if (profile.filePath.empty())
		return {};
	return QDir(QFileInfo(qStr(profile.filePath)).absolutePath()).filePath(QStringLiteral("logs"));
}

QString ProfileSettingsDialog::selectedSessionPath() const
{
	if (!comboLogFiles || comboLogFiles->currentIndex() < 0)
		return {};
	return comboLogFiles->currentData().toString();
}

QString ProfileSettingsDialog::selectedLogFilePath() const
{
	if (logFileTabs && logFileTabs->currentIndex() >= 0)
	{
		const QString tabPath = logFileTabs->tabData(logFileTabs->currentIndex()).toString();
		if (!tabPath.isEmpty())
			return tabPath;
	}
	const QString sessionPath = selectedSessionPath();
	if (!sessionPath.isEmpty() && QFileInfo(sessionPath).isFile())
		return sessionPath;
	return {};
}

void ProfileSettingsDialog::showLogsTab(const QString& preferredLogPath)
{
	if (!tabs)
		return;
	{
		const QSignalBlocker blocker(tabs);
		tabs->setCurrentIndex(static_cast<int>(Tab::Logs));
	}
	refreshLogView(preferredLogPath, true);
	if (editLogView)
	{
		if (QScrollBar* sb = editLogView->verticalScrollBar())
		{
			const QString activeFile = QFileInfo(selectedLogFilePath()).fileName().toLower();
			const bool scrollTop = currentLogIsBinary
				|| activeFile == QStringLiteral("report.txt")
				|| activeFile == QStringLiteral("local.txt");
			sb->setValue(scrollTop ? 0 : sb->maximum());
		}
	}
	logsLoaded = true;
}

void ProfileSettingsDialog::refreshLogView(const QString& preferredSessionPath, bool preferCrashTab)
{
	if (!comboLogFiles || !editLogView)
		return;

	const QString prevSelected = preferredSessionPath.isEmpty()
		? selectedSessionPath()
		: QFileInfo(preferredSessionPath).absoluteFilePath();

	struct SessionEntry
	{
		QFileInfo info;
		int sessionNum = -1;
		QDateTime timestamp;
		qint64 totalSize = 0;
		bool hasCrash = false;
	};

	static const QRegularExpression reSessionDir(
		QStringLiteral("^session_(\\d+)_(\\d{4}-\\d{2}-\\d{2}_\\d{2}-\\d{2}-\\d{2})"),
		QRegularExpression::CaseInsensitiveOption);

	auto makeEntry = [](const QFileInfo& fi) -> SessionEntry
	{
		SessionEntry e{fi};
		if (fi.isDir())
		{
			if (const auto m = reSessionDir.match(fi.fileName()); m.hasMatch())
			{
				e.sessionNum = m.captured(1).toInt();
				e.timestamp = QDateTime::fromString(m.captured(2), QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
			}
			for (const QFileInfo& cf : QDir(fi.absoluteFilePath()).entryInfoList(QDir::Files))
			{
				e.totalSize += cf.size();
				if (isCrashArtifact(cf))
					e.hasCrash = true;
			}
		}
		else
		{
			e.totalSize = fi.size();
			e.timestamp = QDateTime::fromString(fi.completeBaseName().left(19), QStringLiteral("yyyy-MM-dd_HH-mm-ss"));
		}
		if (!e.timestamp.isValid())
			e.timestamp = fi.lastModified();
		return e;
	};

	std::vector<SessionEntry> sessions;
	const QString logsDirPath = profileLogsDirPath();
	if (!logsDirPath.isEmpty() && QFileInfo::exists(logsDirPath))
	{
		for (const QFileInfo& fi : QDir(logsDirPath).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot))
		{
			if ((fi.isDir() && !QDir(fi.absoluteFilePath()).entryInfoList(QDir::Files).isEmpty())
				|| (fi.isFile() && fi.suffix().compare(QStringLiteral("log"), Qt::CaseInsensitive) == 0))
			{
				sessions.push_back(makeEntry(fi));
			}
		}
	}
	if (!profile.filePath.empty())
	{
		const QFileInfo legacyLog(QDir(QFileInfo(qStr(profile.filePath)).absolutePath()).filePath(QStringLiteral("last_launch.log")));
		if (legacyLog.isFile())
			sessions.push_back(makeEntry(legacyLog));
	}

	std::sort(sessions.begin(), sessions.end(), [](const SessionEntry& a, const SessionEntry& b)
	{
		if (a.timestamp.isValid() && b.timestamp.isValid() && a.timestamp != b.timestamp) return a.timestamp > b.timestamp;
		if (a.sessionNum != b.sessionNum) return a.sessionNum > b.sessionNum;
		return a.info.fileName().compare(b.info.fileName(), Qt::CaseInsensitive) > 0;
	});

	if (btnOpenLogsDir) btnOpenLogsDir->setEnabled(!logsDirPath.isEmpty());
	{
		const QSignalBlocker blocker(comboLogFiles);
		comboLogFiles->clear();
		if (sessions.empty())
		{
			comboLogFiles->addItem(LStr("LAUNCHER_LOG_NONE", "(No launch sessions recorded yet)"), QString());
			comboLogFiles->setEnabled(false);
		}
		else
		{
			comboLogFiles->setEnabled(true);
			int restoreIdx = 0;
			const QString prevParent = prevSelected.isEmpty() ? QString() : QFileInfo(prevSelected).absolutePath();
			for (int i = 0; i < static_cast<int>(sessions.size()); ++i)
			{
				const SessionEntry& s = sessions[static_cast<size_t>(i)];
				const QString absPath = s.info.absoluteFilePath();
				const QString timeLabel = s.timestamp.isValid()
					? s.timestamp.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
					: s.info.fileName();
				QString label = QString("%1 (%2)").arg(timeLabel, formatSessionBytes(s.totalSize));
				if (s.hasCrash)
					label += QString(" [%1]").arg(LStr("LAUNCHER_LOG_CRASH_TAG", "Crash"));
				if (i == 0)
					label += QString(" [%1]").arg(LStr("LAUNCHER_LOG_LATEST", "Latest"));

				comboLogFiles->addItem(label, absPath);
				comboLogFiles->setItemData(i, QDir::toNativeSeparators(absPath), Qt::ToolTipRole);
				if (!prevSelected.isEmpty() && (absPath.compare(prevSelected, launcherPathCaseSensitivity()) == 0
					|| (s.info.isDir() && absPath.compare(prevParent, launcherPathCaseSensitivity()) == 0)))
				{
					restoreIdx = i;
				}
			}
			comboLogFiles->setCurrentIndex(restoreIdx);
		}
	}

	if (btnClearAllLogs) btnClearAllLogs->setEnabled(!readOnlyMode && !sessions.empty());
	populateSessionFileTabs(preferCrashTab);
}

void ProfileSettingsDialog::populateSessionFileTabs(bool preferCrashTab)
{
	if (!logFileTabs)
	{
		loadSelectedLogFile();
		return;
	}

	const QString prevFile = (logFileTabs->currentIndex() >= 0)
		? QFileInfo(logFileTabs->tabData(logFileTabs->currentIndex()).toString()).fileName()
		: QString();

	{
		const QSignalBlocker blocker(logFileTabs);
		while (logFileTabs->count() > 0)
			logFileTabs->removeTab(0);

		const QString sessionPath = selectedSessionPath();
		const QFileInfo sfi(sessionPath);
		QFileInfoList files;
		if (sfi.isDir())
			files = QDir(sessionPath).entryInfoList(QDir::Files);
		else if (sfi.isFile())
			files.append(sfi);

		std::sort(files.begin(), files.end(), [](const QFileInfo& a, const QFileInfo& b)
		{
			const int pa = describeSessionFile(a).priority;
			const int pb = describeSessionFile(b).priority;
			return pa != pb ? pa < pb : a.fileName().compare(b.fileName(), Qt::CaseInsensitive) < 0;
		});

		int selectIdx = 0, crashIdx = -1, prevIdx = -1;
		const QColor errColor = getActiveLauncherTheme().palette.logErrorFg;
		for (const QFileInfo& fi : files)
		{
			const SessionFileMeta meta = sfi.isDir()
				? describeSessionFile(fi)
				: SessionFileMeta{0, LStr("LAUNCHER_LOG_TAB_GAME", "Game Log"), false};
			const int idx = logFileTabs->addTab(meta.label);
			logFileTabs->setTabData(idx, fi.absoluteFilePath());
			logFileTabs->setTabToolTip(idx, QString("%1 (%2)").arg(QDir::toNativeSeparators(fi.absoluteFilePath()), formatSessionBytes(fi.size())));
			if (meta.isReport)
			{
				crashIdx = idx;
				logFileTabs->setTabTextColor(idx, errColor);
			}
			if (!prevFile.isEmpty() && fi.fileName().compare(prevFile, Qt::CaseInsensitive) == 0)
				prevIdx = idx;
		}

		if (preferCrashTab && crashIdx >= 0) selectIdx = crashIdx;
		else if (prevIdx >= 0) selectIdx = prevIdx;

		const bool anyTabs = logFileTabs->count() > 0;
		if (anyTabs) logFileTabs->setCurrentIndex(selectIdx);
		logFileTabs->setVisible(anyTabs);
	}

	loadSelectedLogFile();
}

void ProfileSettingsDialog::loadSelectedLogFile()
{
	if (!editLogView)
		return;

	auto updateProblemsBadge = [this](int errors, int warnings)
	{
		if (!chkLogProblemsOnly) return;
		const QString base = LStr("LAUNCHER_LOG_PROBLEMS_ONLY", "Errors / Warnings");
		const int total = errors + warnings;
		chkLogProblemsOnly->setText(total > 0 ? QString("%1 (%2)").arg(base).arg(total) : base);
		chkLogProblemsOnly->setToolTip(total > 0
			? LStr("LAUNCHER_LOG_PROBLEMS_COUNT_TIP", "Errors: %1, Warnings: %2").arg(errors).arg(warnings)
			: QString());
	};

	auto setNonTextState = [&](const QString& text, bool asPlaceholder, bool canCopy, bool binaryFlag)
	{
		currentLogIsBinary = binaryFlag;
		fullLogText.clear();
		fullLogLines.clear();
		fullLogSeverities.clear();
		if (asPlaceholder) { editLogView->setPlaceholderText(text); editLogView->clear(); }
		else editLogView->setPlainText(text);
		updateProblemsBadge(0, 0);
		if (chkLogProblemsOnly) chkLogProblemsOnly->setEnabled(false);
		if (editLogFilter) editLogFilter->setEnabled(false);
		if (btnCopyLog) btnCopyLog->setEnabled(canCopy);
	};

	const QString sessionPath = selectedSessionPath();
	const bool hasSession = !sessionPath.isEmpty() && QFileInfo::exists(sessionPath);
	const QString logPath = selectedLogFilePath();
	const QFileInfo fi(logPath);

	if (btnDeleteLog) btnDeleteLog->setEnabled(!readOnlyMode && hasSession);
	if (btnSaveSessionReport) btnSaveSessionReport->setEnabled(hasSession && logFileTabs && logFileTabs->count() > 0);

	if (logPath.isEmpty() || !fi.isFile())
	{
		setNonTextState(LStr("LAUNCHER_LOG_EMPTY", "No launch logs recorded for this profile yet.\nLaunch this profile to capture UZDoom's console output here."), true, false, false);
		return;
	}

	QFile f(logPath);
	if (!f.open(QIODevice::ReadOnly))
	{
		setNonTextState(LStr("LAUNCHER_LOG_READ_ERR", "Unable to read selected log file."), false, false, false);
		return;
	}

	const qint64 totalSize = f.size();
	const QString suf = fi.suffix().toLower();
	const bool isBinary = (suf == QStringLiteral("mdmp") || suf == QStringLiteral("dmp") || suf == QStringLiteral("bin") || suf == QStringLiteral("zip"))
		|| (totalSize > 0 && f.peek(std::min<qint64>(totalSize, 1024)).contains('\0'));

	if (isBinary)
	{
		setNonTextState(formatBinaryPreview(f), false, true, true);
		return;
	}

	currentLogIsBinary = false;
	constexpr qint64 kMaxPreviewBytes = 512 * 1024;
	QString prefixNotice;
	QByteArray raw;
	if (totalSize > kMaxPreviewBytes)
	{
		f.seek(totalSize - kMaxPreviewBytes);
		raw = f.readAll();
		if (const int nlPos = raw.indexOf('\n'); nlPos >= 0 && nlPos + 1 < raw.size())
			raw = raw.mid(nlPos + 1);
		prefixNotice = LStr("LAUNCHER_LOG_TRUNCATED_NOTICE", "[Showing last %1 KB of %2 KB — click 'Open Session Folder' to view full file]\n\n")
			.arg(kMaxPreviewBytes / 1024).arg((totalSize + 1023) / 1024);
	}
	else
	{
		raw = f.readAll();
	}

	fullLogText = prefixNotice + QString::fromUtf8(raw);
	fullLogLines = fullLogText.split('\n');
	fullLogSeverities.clear();
	fullLogSeverities.reserve(static_cast<size_t>(fullLogLines.size()));

	int errors = 0, warnings = 0;
	for (const QString& line : fullLogLines)
	{
		const LogLineSeverity sev = classifyLogLine(line);
		fullLogSeverities.push_back(static_cast<int>(sev));
		if (sev == LogLineSeverity::Error) ++errors;
		else if (sev == LogLineSeverity::Warning) ++warnings;
	}
	updateProblemsBadge(errors, warnings);

	const bool hasText = !fullLogText.trimmed().isEmpty();
	if (chkLogProblemsOnly) chkLogProblemsOnly->setEnabled(hasText);
	if (editLogFilter) editLogFilter->setEnabled(hasText);
	if (btnCopyLog) btnCopyLog->setEnabled(hasText);
	applyLogFilter();
}

void ProfileSettingsDialog::applyLogFilter()
{
	if (!editLogView || currentLogIsBinary)
		return;

	if (fullLogText.trimmed().isEmpty())
	{
		editLogView->setPlaceholderText(LStr("LAUNCHER_LOG_EMPTY", "No launch logs recorded for this profile yet.\nLaunch this profile to capture UZDoom's console output here."));
		editLogView->clear();
		if (btnCopyLog) btnCopyLog->setEnabled(false);
		return;
	}

	const QString needle = editLogFilter ? editLogFilter->text().trimmed() : QString();
	const bool problemsOnly = chkLogProblemsOnly && chkLogProblemsOnly->isChecked();
	if (needle.isEmpty() && !problemsOnly)
	{
		editLogView->setPlainText(fullLogText);
		if (btnCopyLog) btnCopyLog->setEnabled(true);
		return;
	}

	QStringList matched;
	for (int i = 0; i < fullLogLines.size(); ++i)
	{
		if (problemsOnly)
		{
			const LogLineSeverity sev = (static_cast<size_t>(i) < fullLogSeverities.size())
				? static_cast<LogLineSeverity>(fullLogSeverities[static_cast<size_t>(i)])
				: LogLineSeverity::Normal;
			if (sev != LogLineSeverity::Error && sev != LogLineSeverity::Warning)
				continue;
		}
		if (!needle.isEmpty() && !fullLogLines[i].contains(needle, Qt::CaseInsensitive))
			continue;
		matched << fullLogLines[i];
	}
	if (matched.isEmpty())
	{
		editLogView->setPlaceholderText(problemsOnly && needle.isEmpty()
			? LStr("LAUNCHER_LOG_NO_PROBLEMS", "No errors or warnings found in this file.")
			: LStr("LAUNCHER_LOG_NO_MATCHES", "No lines match the current filter."));
		editLogView->clear();
		if (btnCopyLog) btnCopyLog->setEnabled(false);
		return;
	}
	const QString filtered = matched.join('\n');
	editLogView->setPlainText(filtered);
	if (btnCopyLog) btnCopyLog->setEnabled(!filtered.trimmed().isEmpty());
}

void ProfileSettingsDialog::onSaveSessionReport()
{
	const QFileInfo sfi(selectedSessionPath());
	if (!sfi.exists())
		return;

	const QFileInfoList files = sfi.isDir()
		? QDir(sfi.absoluteFilePath()).entryInfoList(QDir::Files, QDir::Name)
		: QFileInfoList{sfi};
	if (files.isEmpty())
		return;

	const bool hasCrash = std::any_of(files.begin(), files.end(), isCrashArtifact);
	const QString base = sfi.isDir() ? sfi.fileName() : sfi.completeBaseName();
	const QString defaultZip = QString("%1%2.zip").arg(hasCrash ? QStringLiteral("CrashReport_") : QString(), base.isEmpty() ? QStringLiteral("session") : base);
	QString outPath = QFileDialog::getSaveFileName(this, LStr("LAUNCHER_EXPORT_SESSION_ZIP_TITLE", "Export Session ZIP"), QDir::home().filePath(defaultZip),
		QString("%1 (*.zip);;%2 (*.*)").arg(LStr("FILEPICKER_REPORTS", "Crash Reports"), LStr("FILEPICKER_ANY", "All Files")));
	if (outPath.isEmpty())
		return;
	if (QFileInfo(outPath).suffix().isEmpty())
		outPath += QStringLiteral(".zip");

	mz_zip_archive zip{};
	void* buf = nullptr;
	size_t bufSize = 0;
	bool ok = mz_zip_writer_init_heap(&zip, 0, 1024 * 1024);
	for (const QFileInfo& fi : files)
	{
		if (!ok) break;
		QFile src(fi.absoluteFilePath());
		if (!src.open(QIODevice::ReadOnly)) continue;
		const QByteArray bytes = src.readAll();
		const QByteArray name = fi.fileName().toUtf8();
		ok = mz_zip_writer_add_mem(&zip, name.constData(), bytes.constData(), static_cast<size_t>(bytes.size()), MZ_DEFAULT_COMPRESSION);
	}
	if (ok) ok = mz_zip_writer_finalize_heap_archive(&zip, &buf, &bufSize) && buf != nullptr;
	mz_zip_writer_end(&zip);

	QFile outFile(outPath);
	const bool wrote = ok && outFile.open(QIODevice::WriteOnly)
		&& outFile.write(static_cast<const char*>(buf), static_cast<qint64>(bufSize)) == static_cast<qint64>(bufSize);
	if (buf) mz_free(buf);
	if (!wrote)
		QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"), LStr("ERROR_ARCHIVE_WRITE", "Could not write archive to selected destination."));
}

void ProfileSettingsDialog::loadFromProfile()
{
	loading = true;

	editTitle->setText(qStr(profile.title));
	editAuthor->setText(qStr(profile.author));
	editReleaseDate->setText(qStr(profile.releaseDate));
	editCoverImage->setText(qStr(profile.coverImagePath));
	comboType->setCurrentIndex(profile.isIWAD ? 0 : 1);
	editIwadPath->setText(qStr(profile.iwadPath));
	syncQuickIwadFromPath(editIwadPath->text());
	editPwadPath->setText(qStr(profile.pwadPath));
	editDescription->setPlainText(qStr(profile.description));
	onTypeChanged(comboType->currentIndex());

	switch (profile.launchParameters)
	{
	case 1: radioMap->setChecked(true); break;
	case 2: radioSavegame->setChecked(true); break;
	case 3: radioDemoPlay->setChecked(true); break;
	default: radioNormal->setChecked(true); break;
	}
	editMap->setText(qStr(profile.selectedLaunchMap));
	editSavegame->setText(qStr(profile.selectedLaunchSave));
	editDemoPlay->setText(qStr(profile.selectedLaunchDemoPlayback));
	chkRecordDemo->setChecked(profile.recordDemo);
	editRecordDemo->setText(qStr(profile.selectedLaunchDemoRecord));
	onLaunchModeChanged();

	comboSkill->setCurrentIndex(std::clamp(profile.difficulty, 0, comboSkill->count() - 1));

	editPlayerName->setText(qStr(profile.playerName));
	editPlayerClass->setText(qStr(profile.playerClass));
	comboPlayerGender->setCurrentIndex(std::clamp(profile.playerGender, 0, 3));
	{
		const QString wadLang = qStr(profile.wadLanguage);
		int langIdx = comboWadLang->findData(wadLang);
		if (langIdx < 0 && !wadLang.isEmpty())
		{
			comboWadLang->addItem(wadLang, wadLang);
			langIdx = comboWadLang->count() - 1;
		}
		comboWadLang->setCurrentIndex(langIdx >= 0 ? langIdx : 0);
	}

	editRemoteAddr->setText(qStr(profile.remoteAddress));
	spinRemotePort->setValue(std::clamp(profile.remotePort, 0, 65535));
	spinRemoteTeam->setValue(std::clamp(profile.remoteTeam, 0, 255));

	spinHostPort->setValue(std::clamp(profile.hostPort, 0, 65535));
	spinMaxPlayers->setValue(std::clamp(profile.maxPlayers, 1, 64));
	comboTicRate->setCurrentIndex(std::clamp(profile.hostTicRate, 0, 2));
	chkExtraTic->setChecked(profile.hostExtraTic);
	const int gm = std::clamp(profile.hostGamemode, 0, 3);
	comboGamemode->setCurrentIndex(gm);
	chkHostAltDM->setEnabled(gm == 2 || gm == 3);
	chkHostAltDM->setChecked((gm == 2 || gm == 3) && profile.hostAltDeathmatch);
	spinHostTeam->setValue(std::clamp(profile.hostTeam, 0, 255));
	spinHostTeam->setEnabled(gm == 3);

	{
		const QString clVal = qStr(profile.complevel);
		int clIdx = comboEngineComplevel->findData(clVal);
		if (clIdx < 0 && !clVal.isEmpty())
		{
			comboEngineComplevel->addItem(QString("%1 (%2)").arg(LStr("OPTVAL_CUSTOM", "Custom"), clVal), clVal);
			clIdx = comboEngineComplevel->count() - 1;
		}
		comboEngineComplevel->setCurrentIndex(clIdx >= 0 ? clIdx : 0);
	}

	flagValues.alwaysApplyDMFlags = profile.alwaysApplyDMFlags;
	flagValues.alwaysApplyCompatFlags = profile.alwaysApplyCompatFlags;
	flagValues.dmflags = profile.dmflags;
	flagValues.dmflags2 = profile.dmflags2;
	flagValues.dmflags3 = profile.dmflags3;
	if (profile.fastMonsters)
		flagValues.dmflags |= DF_FAST_MONSTERS;
	if (profile.respawnMonsters)
		flagValues.dmflags |= DF_MONSTERS_RESPAWN;
	if (profile.noMonsters)
		flagValues.dmflags |= DF_NO_MONSTERS;
	if (profile.allowMultiplayerItems)
		flagValues.dmflags2 |= DF2_ALWAYS_SPAWN_MULTI;
	if (profile.pistolStartAllLevels)
		flagValues.dmflags3 |= DF3_PISTOL_START;

	{
		const QSignalBlocker b1(chkFast);
		const QSignalBlocker b2(chkRespawn);
		const QSignalBlocker b3(chkNoMonsters);
		const QSignalBlocker b4(chkMultiItems);
		const QSignalBlocker b5(chkPistolStart);
		chkFast->setChecked((flagValues.dmflags & DF_FAST_MONSTERS) != 0);
		chkRespawn->setChecked((flagValues.dmflags & DF_MONSTERS_RESPAWN) != 0);
		chkNoMonsters->setChecked((flagValues.dmflags & DF_NO_MONSTERS) != 0);
		chkMultiItems->setChecked((flagValues.dmflags2 & DF2_ALWAYS_SPAWN_MULTI) != 0);
		chkPistolStart->setChecked((flagValues.dmflags3 & DF3_PISTOL_START) != 0);
	}

	flagValues.compatflags = profile.compatflags;
	flagValues.compatflags2 = profile.compatflags2;
	syncCompatModeFromFlags();
	updateFlagSummary();

	editConfigFile->setText(qStr(profile.configFilePath));
	editSaveDir->setText(qStr(profile.saveDirPath));
	editShotDir->setText(qStr(profile.screenshotDirPath));
	editDemoDir->setText(qStr(profile.demoDirPath));
	if (chkCopyModsToProfile)
		chkCopyModsToProfile->setChecked(profile.copyModsToProfile);
	disabledModKeys.clear();
	for (const auto& dm : profile.disabledMods)
	{
		if (!dm.empty())
			disabledModKeys.insert(normalizePathKey(qStr(dm)));
	}
	rebuildModList(profile.mods);

	auto selectComboByData = [](QComboBox* combo, int val)
	{
		const int idx = combo->findData(val);
		combo->setCurrentIndex(idx >= 0 ? idx : 0);
	};

	selectComboByData(comboFullscreen, profile.fullscreen);
	selectComboByData(comboVsync, profile.vsync);
	chkSupportWads->setChecked(profile.loadSupportWads);
	chkDisableAutoload->setChecked(profile.disableAutoload);
	selectComboByData(comboDynLights, profile.enableDynLights);
	selectComboByData(comboShadowmaps, profile.enableShadowmaps);
	{
		const int targetStrict = profile.fileLoadStrictness;
		int strictIdx = comboFileLoadStrictness->findData(targetStrict);
		if (strictIdx < 0)
		{
			comboFileLoadStrictness->addItem(LStr("OPTVAL_CUSTOM", "Custom"), targetStrict);
			strictIdx = comboFileLoadStrictness->count() - 1;
		}
		comboFileLoadStrictness->setCurrentIndex(strictIdx);
	}
	selectComboByData(comboRenderingAPI, profile.renderingAPI);

	chkLights->setChecked(profile.extraLights);
	chkBrightmaps->setChecked(profile.extraBrightmaps);
	chkWidescreen->setChecked(profile.extraWidescreen);

	editAppendArgs->setPlainText(qStr(profile.appendAdditionalParameters));

	loading = false;
	initialSnapshot = profile;
	writeToProfile(initialSnapshot);
}

void ProfileSettingsDialog::writeToProfile(Profile& target) const
{
	target.title = stdStr(editTitle->text().trimmed().isEmpty() ? LStr("LAUNCHER_NEW_PROFILE", "New Profile") : editTitle->text().trimmed());
	target.author = stdStr(editAuthor->text().trimmed());
	target.releaseDate = normalizeReleaseDate(stdStr(editReleaseDate->text().trimmed()));
	target.coverImagePath = stdStr(editCoverImage->text().trimmed());
	target.isIWAD = comboType->currentData().toBool();
	target.iwadPath = stdStr(editIwadPath->text().trimmed());
	target.pwadPath = stdStr(editPwadPath->text().trimmed());
	target.description = stdStr(editDescription->toPlainText());

	if (radioMap->isChecked())
		target.launchParameters = 1;
	else if (radioSavegame->isChecked())
		target.launchParameters = 2;
	else if (radioDemoPlay->isChecked())
		target.launchParameters = 3;
	else
		target.launchParameters = 0;

	target.selectedLaunchMap = stdStr(editMap->text().trimmed());
	target.selectedLaunchSave = stdStr(editSavegame->text().trimmed());
	target.selectedLaunchDemoPlayback = stdStr(editDemoPlay->text().trimmed());
	target.recordDemo = chkRecordDemo->isChecked();
	target.selectedLaunchDemoRecord = stdStr(editRecordDemo->text().trimmed());

	target.difficulty = comboSkill->currentData().toInt();
	target.fastMonsters = chkFast->isChecked();
	target.respawnMonsters = chkRespawn->isChecked();
	target.noMonsters = chkNoMonsters->isChecked();
	target.allowMultiplayerItems = chkMultiItems->isChecked();
	target.pistolStartAllLevels = chkPistolStart->isChecked();

	target.playerName = stdStr(editPlayerName->text().trimmed());
	target.playerClass = stdStr(editPlayerClass->text().trimmed());
	target.playerGender = comboPlayerGender->currentIndex();
	target.wadLanguage = stdStr(comboWadLang->currentData().toString());

	target.remoteAddress = stdStr(editRemoteAddr->text().trimmed());
	target.remotePort = spinRemotePort->value();
	target.remoteTeam = spinRemoteTeam->value();

	target.hostPort = spinHostPort->value();
	target.maxPlayers = spinMaxPlayers->value();
	target.hostTicRate = comboTicRate->currentIndex();
	target.hostExtraTic = chkExtraTic->isChecked();
	target.hostGamemode = comboGamemode->currentIndex();
	target.hostAltDeathmatch = chkHostAltDM->isEnabled() && chkHostAltDM->isChecked();
	target.hostTeam = spinHostTeam->value();

	target.complevel = stdStr(comboEngineComplevel->currentData().toString());
	target.compatLevel = comboCompatLevel->currentData().toInt();
	target.alwaysApplyDMFlags = flagValues.alwaysApplyDMFlags;
	target.alwaysApplyCompatFlags = flagValues.alwaysApplyCompatFlags;
	target.dmflags = flagValues.dmflags;
	target.dmflags2 = flagValues.dmflags2;
	target.dmflags3 = flagValues.dmflags3;
	target.compatflags = flagValues.compatflags;
	target.compatflags2 = flagValues.compatflags2;

	target.configFilePath = stdStr(editConfigFile->text().trimmed());
	target.saveDirPath = stdStr(editSaveDir->text().trimmed());
	target.screenshotDirPath = stdStr(editShotDir->text().trimmed());
	target.demoDirPath = stdStr(editDemoDir->text().trimmed());
	target.copyModsToProfile = chkCopyModsToProfile ? chkCopyModsToProfile->isChecked() : true;
	target.mods = modPaths;
	target.disabledMods.clear();
	for (const auto& m : modPaths)
	{
		if (disabledModKeys.contains(normalizePathKey(qStr(m))))
			target.disabledMods.push_back(m);
	}

	target.fullscreen = comboFullscreen->currentData().toInt();
	target.vsync = comboVsync->currentData().toInt();
	target.loadSupportWads = chkSupportWads->isChecked();
	target.disableAutoload = chkDisableAutoload->isChecked();
	target.enableDynLights = comboDynLights->currentData().toInt();
	target.enableShadowmaps = comboShadowmaps->currentData().toInt();
	target.fileLoadStrictness = comboFileLoadStrictness->currentData().toInt();
	target.renderingAPI = comboRenderingAPI->currentData().toInt();
	target.extraLights = chkLights->isChecked();
	target.extraBrightmaps = chkBrightmaps->isChecked();
	target.extraWidescreen = chkWidescreen->isChecked();

	target.appendAdditionalParameters = stdStr(editAppendArgs->toPlainText().trimmed());
}

void ProfileSettingsDialog::saveToProfile()
{
	writeToProfile(profile);
}

bool ProfileSettingsDialog::hasUnsavedChanges() const
{
	Profile current = profile;
	writeToProfile(current);
	return !(current == initialSnapshot);
}

void ProfileSettingsDialog::reject()
{
	if (!readOnlyMode && action == ActionResult::Cancelled && hasUnsavedChanges())
	{
		QMessageBox box(this);
		box.setIcon(QMessageBox::Question);
		box.setWindowTitle(LStr("LAUNCHER_UNSAVED_TITLE", "Unsaved Changes"));
		box.setText(LStr("LAUNCHER_UNSAVED_MSG", "You have unsaved changes to this profile. Discard them?"));
		QPushButton* btnDiscard = box.addButton(LStr("LAUNCHER_DISCARD", "Discard"), QMessageBox::DestructiveRole);
		QPushButton* btnKeepEditing = box.addButton(LStr("OPTVAL_CANCEL", "Cancel"), QMessageBox::RejectRole);
		box.setDefaultButton(btnKeepEditing);
		box.exec();
		if (box.clickedButton() != btnDiscard)
			return;
	}
	QDialog::reject();
}

void ProfileSettingsDialog::rebuildModList(const std::vector<std::string>& mods, int selectRow)
{
	if (&modPaths != &mods)
		modPaths = mods;
	listMods->setUpdatesEnabled(false);
	listMods->clear();

	const QColor iconColor = palette().color(QPalette::ButtonText);
	const QIcon delIcon = makeLauncherIcon("delete", iconColor, 14);
	const QIcon upIcon = makeLauncherIcon("up", iconColor, 14);
	const QIcon downIcon = makeLauncherIcon("down", iconColor, 14);
	for (int row = 0; row < static_cast<int>(modPaths.size()); ++row)
	{
		const QString fullPath = qStr(modPaths[row]);
		const QString modKey = normalizePathKey(fullPath);
		const bool isEnabled = !disabledModKeys.contains(modKey);
		const bool fileExists = QFileInfo::exists(fullPath);
		const QString fileName = QFileInfo(fullPath).fileName();
		const QString baseName = fileName.isEmpty() ? fullPath : fileName;
		const QString displayText = fileExists ? baseName : (baseName + QStringLiteral("  ") + LStr("LAUNCHER_MISSING_BADGE", "[Missing]"));
		const QString tipText = fileExists ? fullPath : LStr("LAUNCHER_MISSING_FILE_TIP", "Missing file:\n%1").arg(fullPath);

		QListWidgetItem* item = new QListWidgetItem(listMods);
		item->setToolTip(tipText);

		QWidget* rowWidget = new QWidget(listMods);
		QHBoxLayout* h = new QHBoxLayout(rowWidget);
		h->setContentsMargins(6, 2, 6, 2);
		h->setSpacing(6);

		QCheckBox* chkEnabled = new QCheckBox(rowWidget);
		chkEnabled->setChecked(isEnabled);
		if (readOnlyMode)
			chkEnabled->setEnabled(false);

		QLabel* lbl = new QLabel(displayText, rowWidget);
		lbl->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		lbl->setToolTip(tipText);
		lbl->setEnabled(isEnabled);
		if (!fileExists)
		{
			QPalette lp = lbl->palette();
			lp.setColor(QPalette::WindowText, palette().color(QPalette::BrightText));
			lbl->setPalette(lp);
		}

		connect(chkEnabled, &QCheckBox::toggled, this, [this, modKey, lbl](bool on)
		{
			if (on)
				disabledModKeys.remove(modKey);
			else
				disabledModKeys.insert(modKey);
			lbl->setEnabled(on);
			updateCommandPreview();
		});

		h->addWidget(chkEnabled);
		h->addWidget(lbl, 1);

		QToolButton* btnDel = new QToolButton(rowWidget);
		btnDel->setIcon(delIcon);
		btnDel->setToolTip(LStr("LAUNCHER_REMOVE_MOD", "Remove Mod"));
		btnDel->setToolButtonStyle(Qt::ToolButtonIconOnly);
		btnDel->setAutoRaise(true);
		if (readOnlyMode)
			btnDel->setEnabled(false);
		connect(btnDel, &QToolButton::clicked, this, [this, row, modKey]()
		{
			if (readOnlyMode || row < 0 || row >= static_cast<int>(modPaths.size()))
				return;
			disabledModKeys.remove(modKey);
			pendingModCopies.remove(modKey);
			modPaths.erase(modPaths.begin() + row);
			const int nextRow = std::min(row, static_cast<int>(modPaths.size()) - 1);
			QMetaObject::invokeMethod(this, [this, nextRow]() {
				rebuildModList(modPaths, nextRow);
				updateCommandPreview();
			}, Qt::QueuedConnection);
		});

		QToolButton* btnUp = new QToolButton(rowWidget);
		btnUp->setIcon(upIcon);
		btnUp->setToolTip(LStr("LAUNCHER_MOVE_UP", "Move Up"));
		btnUp->setEnabled(!readOnlyMode && row > 0);
		btnUp->setAutoRaise(true);
		connect(btnUp, &QToolButton::clicked, this, [this, row]()
		{
			if (!readOnlyMode && row > 0 && row < static_cast<int>(modPaths.size()))
			{
				std::swap(modPaths[row], modPaths[row - 1]);
				QMetaObject::invokeMethod(this, [this, row]() {
					rebuildModList(modPaths, row - 1);
					updateCommandPreview();
				}, Qt::QueuedConnection);
			}
		});

		QToolButton* btnDown = new QToolButton(rowWidget);
		btnDown->setIcon(downIcon);
		btnDown->setToolTip(LStr("LAUNCHER_MOVE_DOWN", "Move Down"));
		btnDown->setEnabled(!readOnlyMode && row + 1 < static_cast<int>(modPaths.size()));
		btnDown->setAutoRaise(true);
		connect(btnDown, &QToolButton::clicked, this, [this, row]()
		{
			if (!readOnlyMode && row >= 0 && row + 1 < static_cast<int>(modPaths.size()))
			{
				std::swap(modPaths[row], modPaths[row + 1]);
				QMetaObject::invokeMethod(this, [this, row]() {
					rebuildModList(modPaths, row + 1);
					updateCommandPreview();
				}, Qt::QueuedConnection);
			}
		});

		h->addWidget(btnDel);
		h->addWidget(btnUp);
		h->addWidget(btnDown);

		item->setSizeHint(QSize(0, std::max(30, rowWidget->sizeHint().height())));
		listMods->addItem(item);
		listMods->setItemWidget(item, rowWidget);
	}

	if (selectRow >= 0 && selectRow < listMods->count())
		listMods->setCurrentRow(selectRow);
	listMods->setUpdatesEnabled(true);
}

void ProfileSettingsDialog::appendModPath(const QString& filePath)
{
	if (filePath.isEmpty())
		return;

	QString finalPath = QFileInfo(filePath).absoluteFilePath();
	if (finalPath.isEmpty())
		finalPath = filePath;

	const bool copyToProfile = chkCopyModsToProfile ? chkCopyModsToProfile->isChecked() : true;
	if (copyToProfile)
	{
		const bool hasProfileDir = !profile.filePath.empty();
		const QString srcAbs = finalPath;
		const QString fileName = QFileInfo(srcAbs).fileName();
		const QString destAbs = hasProfileDir
			? QFileInfo(QDir(QFileInfo(qStr(profile.filePath)).absolutePath() + "/mods").filePath(fileName)).absoluteFilePath()
			: fileName;
		const QString srcKey = normalizePathKey(srcAbs);
		const QString destKey = normalizePathKey(destAbs);
		if (!fileName.isEmpty() && (!hasProfileDir || srcKey != destKey))
		{
			QString queuedSrcKey;
			QString queuedSrcPath;
			for (auto it = pendingModCopies.constBegin(); it != pendingModCopies.constEnd(); ++it)
			{
				if (normalizePathKey(it.value()) == destKey && it.key() != srcKey)
				{
					queuedSrcKey = it.key();
					for (const std::string& existing : modPaths)
					{
						if (normalizePathKey(qStr(existing)) == queuedSrcKey)
						{
							queuedSrcPath = qStr(existing);
							break;
						}
					}
					break;
				}
			}

			auto clearPendingForDest = [&]()
			{
				for (auto it = pendingModCopies.begin(); it != pendingModCopies.end();)
				{
					if (normalizePathKey(it.value()) == destKey)
						it = pendingModCopies.erase(it);
					else
						++it;
				}
			};

			const bool existsOnDisk = hasProfileDir && QFile::exists(destAbs);
			const bool hasConflict = existsOnDisk || !queuedSrcKey.isEmpty();
			if (!hasConflict)
			{
				pendingModCopies[srcKey] = destAbs;
				finalPath = srcAbs;
			}
			else
			{
				const QString existingComparePath = !queuedSrcPath.isEmpty() ? queuedSrcPath : destAbs;
				const std::string srcMd5 = calculateFileMD5(stdStr(srcAbs));
				const std::string existingMd5 = calculateFileMD5(stdStr(existingComparePath));
				if (!srcMd5.empty() && srcMd5 == existingMd5)
				{
					if (!queuedSrcPath.isEmpty())
					{
						finalPath = queuedSrcPath;
					}
					else
					{
						clearPendingForDest();
						finalPath = destAbs;
					}
				}
				else
				{
					QMessageBox box(this);
					box.setIcon(QMessageBox::Question);
					box.setWindowTitle(LStr("LAUNCHER_MOD_EXISTS_TITLE", "Mod Already Exists"));
					box.setText(!queuedSrcPath.isEmpty()
						? LStr("LAUNCHER_MOD_EXISTS_QUEUED_MSG", "A different file named '%1' is already queued to be copied into this profile's mods folder.\n\nReplace it with the selected file?").arg(QFileInfo(filePath).fileName())
						: LStr("LAUNCHER_MOD_EXISTS_MSG", "A different file named '%1' already exists in this profile's mods folder.\n\nOverwrite it with the selected file?").arg(QFileInfo(filePath).fileName()));
					QPushButton* btnOverwrite = box.addButton(LStr("LAUNCHER_OVERWRITE", "Overwrite"), QMessageBox::AcceptRole);
					QPushButton* btnKeep = box.addButton(LStr("LAUNCHER_KEEP_EXISTING", "Keep Existing"), QMessageBox::NoRole);
					box.addButton(QMessageBox::Cancel);
					box.setDefaultButton(btnOverwrite);
					box.exec();

					if (box.clickedButton() == btnOverwrite)
					{
						clearPendingForDest();
						modPaths.erase(std::remove_if(modPaths.begin(), modPaths.end(), [&](const std::string& existing)
						{
							const QString k = normalizePathKey(qStr(existing));
							return k == destKey || (!queuedSrcKey.isEmpty() && k == queuedSrcKey);
						}), modPaths.end());
						disabledModKeys.remove(destKey);
						if (!queuedSrcKey.isEmpty())
							disabledModKeys.remove(queuedSrcKey);
						pendingModCopies[srcKey] = destAbs;
						finalPath = srcAbs;
					}
					else if (box.clickedButton() == btnKeep)
					{
						if (!queuedSrcPath.isEmpty())
						{
							finalPath = queuedSrcPath;
						}
						else
						{
							clearPendingForDest();
							finalPath = destAbs;
						}
					}
					else
					{
						return;
					}
				}
			}
		}
	}

	const std::string addedStd = stdStr(finalPath);
	const QString addedKey = normalizePathKey(finalPath);
	int existingRow = -1;
	for (int i = 0; i < static_cast<int>(modPaths.size()); ++i)
	{
		if (normalizePathKey(qStr(modPaths[i])) == addedKey)
		{
			existingRow = i;
			break;
		}
	}
	if (existingRow < 0)
	{
		modPaths.push_back(addedStd);
		existingRow = static_cast<int>(modPaths.size()) - 1;
	}
	disabledModKeys.remove(addedKey);
	rebuildModList(modPaths, existingRow);
	updateCommandPreview();
}

bool ProfileSettingsDialog::commitPendingModCopies(Profile& target, const QString& targetProfFolder, bool updateDialogState)
{
	if (pendingModCopies.isEmpty() || targetProfFolder.isEmpty())
		return true;

	const QDir modsDir(QDir(targetProfFolder).filePath(QStringLiteral("mods")));
	modsDir.mkpath(".");

	bool allOk = true;
	QHash<QString, QString> committedPaths;
	for (std::string& modPath : target.mods)
	{
		const QString srcQ = qStr(modPath);
		const QString srcKey = normalizePathKey(srcQ);
		const auto it = pendingModCopies.constFind(srcKey);
		if (it == pendingModCopies.constEnd())
			continue;

		const QString destAbs = QFileInfo(modsDir.filePath(QFileInfo(it.value()).fileName())).absoluteFilePath();
		const bool existedBefore = QFileInfo::exists(destAbs);
		if (!atomicReplaceFile(srcQ, destAbs))
		{
			allOk = false;
			QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"),
				existedBefore
					? LStr("LAUNCHER_MOD_OVERWRITE_PROFILE_ERR", "Could not overwrite '%1' in the profile's mods folder.").arg(QFileInfo(destAbs).fileName())
					: LStr("LAUNCHER_MOD_COPY_PROFILE_ERR", "Could not copy '%1' into the profile's mods folder.").arg(QFileInfo(destAbs).fileName()));
			continue;
		}
		modPath = stdStr(destAbs);
		committedPaths[srcKey] = destAbs;
	}

	if (!committedPaths.isEmpty())
	{
		std::vector<std::string> deduped;
		QSet<QString> seen;
		for (const std::string& m : target.mods)
		{
			const QString key = normalizePathKey(qStr(m));
			if (!seen.contains(key))
			{
				seen.insert(key);
				deduped.push_back(m);
			}
		}
		target.mods = std::move(deduped);

		for (std::string& dm : target.disabledMods)
		{
			const auto it = committedPaths.constFind(normalizePathKey(qStr(dm)));
			if (it != committedPaths.constEnd())
				dm = stdStr(it.value());
		}

		if (updateDialogState)
		{
			for (auto it = committedPaths.constBegin(); it != committedPaths.constEnd(); ++it)
				pendingModCopies.remove(it.key());
			disabledModKeys.clear();
			for (const std::string& dm : target.disabledMods)
			{
				if (!dm.empty())
					disabledModKeys.insert(normalizePathKey(qStr(dm)));
			}
			rebuildModList(target.mods);
		}
	}
	return allOk;
}

bool ProfileSettingsDialog::copyExternalCoverIntoFolder(Profile& target, const QString& profFolder, bool updateEditField)
{
	if (target.coverImagePath.empty() || profFolder.isEmpty())
		return true;

	const QString cleanProf = normalizeSlashPath(QFileInfo(profFolder).absoluteFilePath());
	const QString covPath = expandProfilePathTokens(qStr(target.coverImagePath), cleanProf);
	const QFileInfo covFi(covPath);
	if (!covFi.exists() || !covFi.isFile())
		return true;

	const QString profPrefix = cleanProf.endsWith('/') ? cleanProf : (cleanProf + '/');
	const QString covAbs = normalizeSlashPath(covFi.absoluteFilePath());
	if (!covAbs.startsWith(profPrefix, launcherPathCaseSensitivity()))
	{
		QDir().mkpath(cleanProf);
		const QString ext = covFi.suffix().isEmpty() ? QStringLiteral("png") : covFi.suffix().toLower();
		const QString destCover = QDir(cleanProf).filePath(QStringLiteral("custom_cover.") + ext);
		if (!atomicReplaceFile(covAbs, destCover))
			return false;
		const QString destKey = normalizePathKey(destCover);
		for (const QFileInfo& oldCov : QDir(cleanProf).entryInfoList({QStringLiteral("custom_cover.*")}, QDir::Files))
		{
			if (normalizePathKey(oldCov.absoluteFilePath()) != destKey)
				QFile::remove(oldCov.absoluteFilePath());
		}
		target.coverImagePath = stdStr(destCover);
		target.coverChecked = true;
		if (updateEditField && editCoverImage)
			editCoverImage->setText(destCover);
	}
	else
	{
		target.coverImagePath = stdStr(covAbs);
		target.coverChecked = true;
	}
	return true;
}

void ProfileSettingsDialog::syncCompatModeFromFlags()
{
	if (!comboCompatLevel)
		return;
	const QSignalBlocker blocker(comboCompatLevel);
	const int customIdx = comboCompatLevel->findData(-1);
	const int matchedId = findMatchingCompatModeId(flagValues.compatflags, flagValues.compatflags2);
	if (matchedId >= 0)
	{
		if (customIdx >= 0)
			comboCompatLevel->removeItem(customIdx);
		const int idx = comboCompatLevel->findData(matchedId);
		comboCompatLevel->setCurrentIndex(idx >= 0 ? idx : 0);
	}
	else
	{
		int targetIdx = customIdx;
		if (targetIdx < 0)
		{
			comboCompatLevel->addItem(LStr("OPTVAL_CUSTOM", "Custom"), -1);
			targetIdx = comboCompatLevel->count() - 1;
		}
		comboCompatLevel->setCurrentIndex(targetIdx);
	}
}

void ProfileSettingsDialog::updateFlagSummary()
{
	if (!lblFlagSummary)
		return;
	lblFlagSummary->setText(QString("dmflags: %1 | dmflags2: %2 | dmflags3: %3\ncompatflags: %4 | compatflags2: %5")
		.arg(flagValues.dmflags).arg(flagValues.dmflags2).arg(flagValues.dmflags3)
		.arg(flagValues.compatflags).arg(flagValues.compatflags2));
}

void ProfileSettingsDialog::updateCommandPreview()
{
	if (loading || !editCommandPreview || !comboPreviewMode)
		return;
	if (tabs && tabs->currentIndex() != 4)
		return;

	Profile preview = profile;
	writeToProfile(preview);
	const LaunchTargetMode mode = static_cast<LaunchTargetMode>(comboPreviewMode->currentData().toInt());
	const QString exe = quoteLauncherArg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath()));
	const QString args = QString::fromStdString(preview.giveLaunchCommand(mode, currentLauncherLanguage));
	editCommandPreview->setPlainText(args.isEmpty() ? exe : (exe + " " + args));
}

QString ProfileSettingsDialog::browsePath(const QString& caption, const QString& filter, const QString& current, bool directory)
{
	const QString profDir = profile.filePath.empty()
		? qStr(LauncherConst::PROFILE_DIR)
		: QFileInfo(qStr(profile.filePath)).absolutePath();
	QString startDir;
	if (current.trimmed().isEmpty())
	{
		startDir = profDir;
	}
	else
	{
		const QString expanded = expandProfilePathTokens(current, profDir);
		const QFileInfo fi(expanded);
		if ((directory || fi.isDir()) && fi.exists())
			startDir = fi.absoluteFilePath();
		else
			startDir = fi.absolutePath();
	}
	if (directory)
		return QFileDialog::getExistingDirectory(this, caption, startDir);
	return QFileDialog::getOpenFileName(this, caption, startDir, filter);
}

void ProfileSettingsDialog::onTypeChanged(int)
{
	const bool isIwad = comboType->currentData().toBool();
	if (pwadRowWidget)
		pwadRowWidget->setEnabled(!isIwad);
}

void ProfileSettingsDialog::onLaunchModeChanged()
{
	const bool demoPlayback = radioDemoPlay->isChecked();
	editMap->setEnabled(radioMap->isChecked());
	if (saveRowWidget)
		saveRowWidget->setEnabled(radioSavegame->isChecked());
	if (demoRowWidget)
		demoRowWidget->setEnabled(demoPlayback);
	if (chkRecordDemo)
		chkRecordDemo->setEnabled(!demoPlayback);
	if (editRecordDemo)
		editRecordDemo->setEnabled(!demoPlayback && chkRecordDemo->isChecked());
}

void ProfileSettingsDialog::onOpenFlagEditor()
{
	FlagEditorDialog dlg(flagValues, this);
	if (dlg.exec() == QDialog::Accepted)
	{
		flagValues = dlg.values();

		{
			const QSignalBlocker b1(chkFast);
			const QSignalBlocker b2(chkRespawn);
			const QSignalBlocker b3(chkNoMonsters);
			const QSignalBlocker b4(chkMultiItems);
			const QSignalBlocker b5(chkPistolStart);
			chkFast->setChecked((flagValues.dmflags & DF_FAST_MONSTERS) != 0);
			chkRespawn->setChecked((flagValues.dmflags & DF_MONSTERS_RESPAWN) != 0);
			chkNoMonsters->setChecked((flagValues.dmflags & DF_NO_MONSTERS) != 0);
			chkMultiItems->setChecked((flagValues.dmflags2 & DF2_ALWAYS_SPAWN_MULTI) != 0);
			chkPistolStart->setChecked((flagValues.dmflags3 & DF3_PISTOL_START) != 0);
		}
		syncCompatModeFromFlags();
		updateFlagSummary();
		updateCommandPreview();
	}
}

void ProfileSettingsDialog::onAddModFiles()
{
	const QString startDir = profile.filePath.empty()
		? qStr(LauncherConst::PROFILE_DIR)
		: QFileInfo(qStr(profile.filePath)).absolutePath();
	const QString filter = QString("%1 (*.wad *.pwad *.pk3 *.pk7 *.ipk3 *.ipk7 *.zip *.7z *.deh *.bex);;%2 (*.*)")
		.arg(LStr("LAUNCHER_FILTER_DOOM_MODS", "Doom Mods"), LStr("FILEPICKER_ANY", "All Files"));
	const QStringList files = QFileDialog::getOpenFileNames(this, LStr("LAUNCHER_ADD_MOD", "Add Mod File"), startDir, filter);
	for (const QString& f : files)
		appendModPath(f);
}

void ProfileSettingsDialog::applyReadOnlyState()
{
	for (int i = 0; i < static_cast<int>(Tab::Logs); ++i)
	{
		QWidget* page = tabs->widget(i);
		if (!page)
			continue;
		for (QLineEdit* edit : page->findChildren<QLineEdit*>())
			edit->setReadOnly(true);
		for (QPlainTextEdit* plain : page->findChildren<QPlainTextEdit*>())
			plain->setReadOnly(true);
		for (QComboBox* combo : page->findChildren<QComboBox*>())
		{
			if (!combo->property("viewOnlyAllowed").toBool())
				combo->setEnabled(false);
		}
		for (QSpinBox* spin : page->findChildren<QSpinBox*>())
			spin->setEnabled(false);
		for (QAbstractButton* btn : page->findChildren<QAbstractButton*>())
		{
			if (!btn->property("viewOnlyAllowed").toBool())
				btn->setEnabled(false);
		}
	}
	if (btnDeleteLog) btnDeleteLog->setEnabled(false);
	if (btnClearAllLogs) btnClearAllLogs->setEnabled(false);
}

bool ProfileSettingsDialog::saveProfileChanges()
{
	if (readOnlyMode)
		return false;

	Profile candidate = profile;
	writeToProfile(candidate);

	const bool createdNewDir = candidate.filePath.empty();
	if (createdNewDir)
		createDefaultDirectoryStructure(candidate);

	const QString profFolder = QFileInfo(qStr(candidate.filePath)).absolutePath();
	if (candidate.copyModsToProfile && !pendingModCopies.isEmpty())
	{
		if (!commitPendingModCopies(candidate, profFolder, !createdNewDir))
		{
			if (createdNewDir && !profFolder.isEmpty())
				QDir(profFolder).removeRecursively();
			return false;
		}
	}
	else if (!candidate.copyModsToProfile)
	{
		pendingModCopies.clear();
	}

	copyExternalCoverIntoFolder(candidate, profFolder, !createdNewDir);
	if (candidate.coverImagePath.empty() || !QFileInfo::exists(qStr(candidate.coverImagePath)))
	{
		candidate.coverChecked = false;
		tryExtractCoverForProfile(candidate);
	}
	if (!saveProfileToDisk(candidate))
	{
		if (createdNewDir && !profFolder.isEmpty())
			QDir(profFolder).removeRecursively();
		QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"), LStr("LAUNCHER_SAVE_FAILED_MSG", "Failed to save profile to disk."));
		return false;
	}
	profile = std::move(candidate);
	return true;
}

void ProfileSettingsDialog::onSaveAndReturn()
{
	if (!saveProfileChanges())
		return;
	action = ActionResult::Saved;
	accept();
}

void ProfileSettingsDialog::onSaveAndPlay()
{
	if (!saveProfileChanges())
		return;
	action = ActionResult::SavedAndPlay;
	accept();
}

void ProfileSettingsDialog::onCloneProfile()
{
	bool saveOriginalFirst = false;
	if (hasUnsavedChanges())
	{
		QMessageBox box(this);
		box.setIcon(QMessageBox::Question);
		box.setWindowTitle(LStr("LAUNCHER_UNSAVED_TITLE", "Unsaved Changes"));
		box.setText(LStr("LAUNCHER_CLONE_UNSAVED_MSG", "This profile has unsaved changes. Save changes to the original profile before cloning, or only apply them to the clone?"));
		QPushButton* btnSaveAndClone = box.addButton(LStr("LAUNCHER_SAVE_AND_CLONE", "Save Original and Clone"), QMessageBox::AcceptRole);
		QPushButton* btnCloneDraft = box.addButton(LStr("LAUNCHER_CLONE_DRAFT_ONLY", "Clone Draft Only"), QMessageBox::ActionRole);
		box.addButton(QMessageBox::Cancel);
		box.setDefaultButton(btnSaveAndClone);
		box.exec();
		if (box.clickedButton() == btnSaveAndClone)
			saveOriginalFirst = true;
		else if (box.clickedButton() != btnCloneDraft)
			return;
	}

	Profile draft = profile;
	writeToProfile(draft);

	bool ok = false;
	const QString suggested = qStr(draft.title) + " " + LStr("LAUNCHER_COPY_SUFFIX", "(Copy)");
	const QString title = QInputDialog::getText(this, LStr("LAUNCHER_CLONE_PROFILE", "Clone Profile"),
		LStr("LAUNCHER_CLONE_PROMPT", "New profile title:"), QLineEdit::Normal, suggested, &ok);
	if (!ok || title.trimmed().isEmpty())
		return;

	if (saveOriginalFirst)
	{
		const QString origFolder = profile.filePath.empty() ? QString() : QFileInfo(qStr(profile.filePath)).absolutePath();
		if (draft.copyModsToProfile && !pendingModCopies.isEmpty() && !origFolder.isEmpty())
		{
			if (!commitPendingModCopies(draft, origFolder, true))
				return;
		}
		copyExternalCoverIntoFolder(draft, origFolder, true);
		if (!saveProfileToDisk(draft))
		{
			QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"), LStr("LAUNCHER_SAVE_FAILED_MSG", "Failed to save profile to disk."));
			return;
		}
		profile = draft;
		savedOriginalOnClone = true;
	}

	if (!cloneProfile(draft, stdStr(title.trimmed()), cloned))
	{
		QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"), LStr("LAUNCHER_CLONE_FAILED_DIR_MSG", "Failed to clone profile directory."));
		return;
	}
	bool needsResave = false;
	const QString clonedFolder = QFileInfo(qStr(cloned.filePath)).absolutePath();
	if (cloned.copyModsToProfile && !pendingModCopies.isEmpty() && !clonedFolder.isEmpty())
	{
		commitPendingModCopies(cloned, clonedFolder, false);
		needsResave = true;
	}
	const std::string prevCover = cloned.coverImagePath;
	copyExternalCoverIntoFolder(cloned, clonedFolder, false);
	if (cloned.coverImagePath != prevCover)
		needsResave = true;
	if (needsResave)
		saveProfileToDisk(cloned);
	action = ActionResult::Cloned;
	accept();
}

void ProfileSettingsDialog::onExportProfile()
{
	Profile draft = profile;
	writeToProfile(draft);

	const QString defaultFile = QDir::home().filePath(qStr(sanitizeFolderName(draft.title)) + ".uzdp");
	const QString filter = QString("%1 (*.uzdp)").arg(LStr("LAUNCHER_FILTER_UZDP", "UZDoom Profile Archive"));
	QString dest = QFileDialog::getSaveFileName(this, LStr("LAUNCHER_EXPORT_PROFILE", "Export Profile"), defaultFile, filter);
	if (dest.isEmpty())
		return;
	if (QFileInfo(dest).suffix().isEmpty())
		dest += QStringLiteral(".uzdp");

	if (draft.copyModsToProfile && !pendingModCopies.isEmpty() && !profile.filePath.empty())
	{
		const auto reply = QMessageBox::question(
			this,
			LStr("LAUNCHER_EXPORT_PROFILE", "Export Profile"),
			LStr("LAUNCHER_EXPORT_COMMIT_MODS_MSG",
				"You have newly added mod(s) queued to be copied into this profile.\n\nCopy them into the profile folder now so they are included in the exported archive?"),
			QMessageBox::Yes | QMessageBox::No | QMessageBox::Cancel,
			QMessageBox::Yes);
		if (reply == QMessageBox::Cancel)
			return;
		if (reply == QMessageBox::Yes)
		{
			const QString profFolder = QFileInfo(qStr(profile.filePath)).absolutePath();
			if (!commitPendingModCopies(draft, profFolder, true))
				return;
		}
	}

	std::string err;
	const bool exported = exportProfileToZip(draft, stdStr(dest), err);

	if (!exported)
		QMessageBox::warning(this, LStr("LAUNCHER_EXPORT_FAILED_TITLE", "Export Failed"), qStr(err));
	else
		QMessageBox::information(this, LStr("LAUNCHER_EXPORT_COMPLETE_TITLE", "Export Complete"), LStr("LAUNCHER_EXPORT_COMPLETE_MSG", "Exported profile to:\n%1").arg(dest));
}

void ProfileSettingsDialog::onDeleteProfile()
{
	const QMessageBox::StandardButton reply = QMessageBox::warning(this,
		LStr("LAUNCHER_DELETE_PROFILE", "Delete Profile"),
		LStr("LAUNCHER_DELETE_PROFILE_SETTINGS_MSG", "Delete profile '%1' and all its local saves/configs/mods?").arg(qStr(profile.title)),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (reply != QMessageBox::Yes)
		return;

	if (!deleteProfileDirectory(profile))
	{
		QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"), LStr("LAUNCHER_DELETE_PROFILE_FAILED", "Failed to remove profile directory."));
		return;
	}
	action = ActionResult::Deleted;
	accept();
}

void ProfileSettingsDialog::dragEnterEvent(QDragEnterEvent* event)
{
	if (readOnlyMode || !event->mimeData() || !event->mimeData()->hasUrls())
		return;
	const int curTab = tabs ? tabs->currentIndex() : -1;
	const bool onGeneralTab = (curTab == 0);
	const bool onFilesTab = (curTab == 2);
	for (const QUrl& u : event->mimeData()->urls())
	{
		if (!u.isLocalFile())
			continue;
		const QString local = u.toLocalFile();
		if ((onFilesTab && isSupportedModDropFile(local)) || (onGeneralTab && isSupportedImageDropFile(local)))
		{
			event->acceptProposedAction();
			return;
		}
	}
}

void ProfileSettingsDialog::dropEvent(QDropEvent* event)
{
	if (readOnlyMode || !event->mimeData() || !event->mimeData()->hasUrls())
		return;
	const int curTab = tabs ? tabs->currentIndex() : -1;
	const bool onGeneralTab = (curTab == 0);
	const bool onFilesTab = (curTab == 2);
	bool accepted = false;
	for (const QUrl& u : event->mimeData()->urls())
	{
		if (!u.isLocalFile())
			continue;
		const QString local = u.toLocalFile();
		if (onGeneralTab && isSupportedImageDropFile(local))
		{
			editCoverImage->setText(local);
			accepted = true;
		}
		else if (onFilesTab && isSupportedModDropFile(local))
		{
			appendModPath(local);
			accepted = true;
		}
	}
	if (accepted)
		event->acceptProposedAction();
}

void ProfileSettingsDialog::syncGlobalIni(bool toGlobal)
{
	bool usesGlobal = false;
	const QString profileIni = resolveProfileIniPath(editConfigFile->text(), qStr(profile.filePath), &usesGlobal);
	QString globalIni = getGlobalConfigIniPath();
	if (usesGlobal || profileIni.isEmpty() || globalIni.isEmpty())
		return;

	const QString title = toGlobal
		? LStr("LAUNCHER_EXPORT_GLOBAL_INI", "Export to Global INI")
		: LStr("LAUNCHER_IMPORT_GLOBAL_INI", "Import from Global INI");
	const QString& src = toGlobal ? profileIni : globalIni;
	const QString& dst = toGlobal ? globalIni : profileIni;

	if (!QFileInfo(src).isFile())
	{
		if (toGlobal)
		{
			QMessageBox::information(this, title,
				LStr("LAUNCHER_EXPORT_PROFILE_MISSING_MSG",
					"Profile INI file does not exist yet:\n%1\n\nLaunch this profile once or create the INI file before exporting.")
					.arg(QDir::toNativeSeparators(profileIni)));
			return;
		}
		if (QMessageBox::question(this, title,
				LStr("LAUNCHER_IMPORT_GLOBAL_MISSING_MSG",
					"Global INI file does not exist on disk yet:\n%1\n\nGenerate UZDoom's default Global INI first and import it?")
					.arg(QDir::toNativeSeparators(globalIni)),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes)
			return;
		if (!ensureGlobalConfigIniExists(&globalIni))
		{
			QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"),
				LStr("LAUNCHER_CREATE_INI_ERR", "Could not create INI file at:\n%1")
					.arg(QDir::toNativeSeparators(globalIni)));
			return;
		}
	}

	if (QFileInfo::exists(dst))
	{
		const QString prompt = toGlobal
			? LStr("LAUNCHER_EXPORT_GLOBAL_OVERWRITE_MSG", "Overwrite the Global INI file with this profile's INI?\n\nFrom:\n%1\n\nTo:\n%2")
			: LStr("LAUNCHER_IMPORT_GLOBAL_OVERWRITE_MSG", "Overwrite this profile's INI file with the Global INI?\n\nFrom:\n%1\n\nTo:\n%2");
		if (QMessageBox::question(this, title,
				prompt.arg(QDir::toNativeSeparators(src), QDir::toNativeSeparators(dst)),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
			return;
	}

	if (!QDir().mkpath(QFileInfo(dst).absolutePath()) || !atomicReplaceFile(src, dst))
	{
		const QString err = toGlobal
			? LStr("LAUNCHER_EXPORT_GLOBAL_INI_ERR", "Failed to copy profile INI to Global INI:\n%1")
			: LStr("LAUNCHER_IMPORT_GLOBAL_INI_ERR", "Failed to copy Global INI to:\n%1");
		QMessageBox::warning(this, LStr("LAUNCHER_ERROR", "Error"), err.arg(QDir::toNativeSeparators(dst)));
		return;
	}

	const QString okMsg = toGlobal
		? LStr("LAUNCHER_EXPORT_GLOBAL_INI_OK", "Exported profile INI to Global INI:\n%1")
		: LStr("LAUNCHER_IMPORT_GLOBAL_INI_OK", "Imported Global INI into:\n%1");
	QMessageBox::information(this, title, okMsg.arg(QDir::toNativeSeparators(dst)));
}
