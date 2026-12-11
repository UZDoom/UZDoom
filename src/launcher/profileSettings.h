/*
** profileSettings.h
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

#include "flageditor.h"
#include "profile.h"

#include <QDialog>
#include <QHash>
#include <QSet>
#include <QString>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QTabBar;
class QTabWidget;
class QTimer;
class QWidget;

class ProfileSettingsDialog : public QDialog
{
	Q_OBJECT
public:
	enum class ActionResult
	{
		Cancelled = 0,
		Saved = 1,
		SavedAndPlay = 2,
		Cloned = 3,
		Deleted = 4
	};

	enum class Tab
	{
		General = 0,
		Launch = 1,
		Files = 2,
		Engine = 3,
		Advanced = 4,
		Logs = 5
	};

	explicit ProfileSettingsDialog(
		Profile& targetProfile,
		const std::vector<Profile>& profilesList,
		const std::string& launcherLanguage = {},
		QWidget* parent = nullptr,
		bool readOnly = false,
		Tab initialTab = Tab::General,
		const QString& initialLogPath = {});

	ActionResult actionResult() const { return action; }
	bool originalWasSaved() const { return savedOriginalOnClone; }
	const Profile& clonedProfile() const { return cloned; }
	bool isReadOnly() const { return readOnlyMode; }
	void showLogsTab(const QString& preferredLogPath = {});

public slots:
	void reject() override;

protected:
	void dragEnterEvent(QDragEnterEvent* event) override;
	void dropEvent(QDropEvent* event) override;

private slots:
	void onSaveAndReturn();
	void onSaveAndPlay();
	void onCloneProfile();
	void onExportProfile();
	void onDeleteProfile();
	void onTypeChanged(int index);
	void onLaunchModeChanged();
	void onOpenFlagEditor();
	void onAddModFiles();

private:
	QWidget* buildGeneralTab();
	QWidget* buildLaunchTab();
	QWidget* buildFilesTab();
	QWidget* buildOutputTab();
	QWidget* buildAdvancedTab();
	QWidget* buildLogsTab();

	void loadFromProfile();
	void writeToProfile(Profile& target) const;
	void saveToProfile();
	bool saveProfileChanges();
	void applyReadOnlyState();
	bool hasUnsavedChanges() const;
	void populateQuickIwadCombo();
	void syncQuickIwadFromPath(const QString& path);
	QString profileLogsDirPath() const;
	QString selectedSessionPath() const;
	QString selectedLogFilePath() const;
	void refreshLogView(const QString& preferredSessionPath = {}, bool preferCrashTab = false);
	void populateSessionFileTabs(bool preferCrashTab = false);
	void loadSelectedLogFile();
	void applyLogFilter();
	void onSaveSessionReport();
	void rebuildModList(const std::vector<std::string>& mods, int selectRow = -1);
	void appendModPath(const QString& filePath);
	bool commitPendingModCopies(Profile& target, const QString& targetProfFolder, bool updateDialogState);
	bool copyExternalCoverIntoFolder(Profile& target, const QString& profFolder, bool updateEditField);
	void syncCompatModeFromFlags();
	void updateFlagSummary();
	void updateCommandPreview();
	void syncGlobalIni(bool toGlobal);
	QString browsePath(const QString& caption, const QString& filter, const QString& current, bool directory = false);

	Profile& profile;
	Profile initialSnapshot;
	const std::vector<Profile>& allProfiles;
	std::string currentLauncherLanguage;
	ActionResult action = ActionResult::Cancelled;
	bool readOnlyMode = false;
	bool savedOriginalOnClone = false;
	bool loading = false;
	bool logsLoaded = false;
	Profile cloned;

	FlagEditorDialog::FlagValues flagValues;

	QLineEdit* editTitle = nullptr;
	QLineEdit* editAuthor = nullptr;
	QLineEdit* editReleaseDate = nullptr;
	QLineEdit* editCoverImage = nullptr;
	QComboBox* comboType = nullptr;
	QLineEdit* editIwadPath = nullptr;
	QComboBox* comboQuickIwad = nullptr;
	QWidget* pwadRowWidget = nullptr;
	QLineEdit* editPwadPath = nullptr;
	QPlainTextEdit* editDescription = nullptr;

	QRadioButton* radioNormal = nullptr;
	QRadioButton* radioMap = nullptr;
	QRadioButton* radioSavegame = nullptr;
	QRadioButton* radioDemoPlay = nullptr;
	QLineEdit* editMap = nullptr;
	QWidget* saveRowWidget = nullptr;
	QLineEdit* editSavegame = nullptr;
	QWidget* demoRowWidget = nullptr;
	QLineEdit* editDemoPlay = nullptr;
	QCheckBox* chkRecordDemo = nullptr;
	QLineEdit* editRecordDemo = nullptr;

	QComboBox* comboSkill = nullptr;
	QCheckBox* chkFast = nullptr;
	QCheckBox* chkRespawn = nullptr;
	QCheckBox* chkNoMonsters = nullptr;
	QCheckBox* chkMultiItems = nullptr;
	QCheckBox* chkPistolStart = nullptr;

	QLineEdit* editPlayerName = nullptr;
	QLineEdit* editPlayerClass = nullptr;
	QComboBox* comboPlayerGender = nullptr;
	QComboBox* comboWadLang = nullptr;

	QLineEdit* editRemoteAddr = nullptr;
	QSpinBox* spinRemotePort = nullptr;
	QSpinBox* spinRemoteTeam = nullptr;

	QSpinBox* spinHostPort = nullptr;
	QSpinBox* spinMaxPlayers = nullptr;
	QComboBox* comboTicRate = nullptr;
	QCheckBox* chkExtraTic = nullptr;
	QComboBox* comboGamemode = nullptr;
	QCheckBox* chkHostAltDM = nullptr;
	QSpinBox* spinHostTeam = nullptr;

	QComboBox* comboEngineComplevel = nullptr;
	QComboBox* comboCompatLevel = nullptr;
	QLabel* lblFlagSummary = nullptr;

	QLineEdit* editConfigFile = nullptr;
	QLineEdit* editSaveDir = nullptr;
	QLineEdit* editShotDir = nullptr;
	QLineEdit* editDemoDir = nullptr;
	QCheckBox* chkCopyModsToProfile = nullptr;
	QListWidget* listMods = nullptr;
	std::vector<std::string> modPaths;
	QSet<QString> disabledModKeys;
	QHash<QString, QString> pendingModCopies;

	QComboBox* comboFullscreen = nullptr;
	QComboBox* comboVsync = nullptr;
	QCheckBox* chkSupportWads = nullptr;
	QCheckBox* chkDisableAutoload = nullptr;
	QComboBox* comboDynLights = nullptr;
	QComboBox* comboShadowmaps = nullptr;
	QComboBox* comboFileLoadStrictness = nullptr;
	QComboBox* comboRenderingAPI = nullptr;
	QCheckBox* chkLights = nullptr;
	QCheckBox* chkBrightmaps = nullptr;
	QCheckBox* chkWidescreen = nullptr;

	QTabWidget* tabs = nullptr;
	QPlainTextEdit* editAppendArgs = nullptr;
	QComboBox* comboPreviewMode = nullptr;
	QPlainTextEdit* editCommandPreview = nullptr;
	QPushButton* btnCopyCommand = nullptr;

	QComboBox* comboLogFiles = nullptr;
	QTabBar* logFileTabs = nullptr;
	QCheckBox* chkLogProblemsOnly = nullptr;
	QLineEdit* editLogFilter = nullptr;
	QPlainTextEdit* editLogView = nullptr;
	QPushButton* btnCopyLog = nullptr;
	QPushButton* btnSaveSessionReport = nullptr;
	QPushButton* btnOpenLogsDir = nullptr;
	QPushButton* btnDeleteLog = nullptr;
	QPushButton* btnClearAllLogs = nullptr;
	QTimer* copyCmdTimer = nullptr;
	QTimer* copyLogTimer = nullptr;
	QString fullLogText;
	QStringList fullLogLines;
	std::vector<int> fullLogSeverities;
	bool currentLogIsBinary = false;
};
