/*
** launcherMainWindow.h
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

#include "loader.h"
#include "profile.h"

#include <QElapsedTimer>
#include <QImage>
#include <QMainWindow>
#include <QPixmap>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <atomic>
#include <functional>
#include <memory>
#include <vector>

class QAction;
class QActionGroup;
class QComboBox;
class QDragEnterEvent;
class QDropEvent;
class QCloseEvent;
class QLabel;
class QLineEdit;
class QMenu;
class QProcess;
class QPushButton;
class QSplitter;
class QTableWidget;
class QTextEdit;
class QThread;
class LauncherBannerWidget;
class LauncherUpdater;
class ProfileSettingsDialog;

class LauncherMainWindow : public QMainWindow
{
	Q_OBJECT
public:
	explicit LauncherMainWindow(
		const LauncherConfig& initialConfig,
		std::vector<Profile> initialProfiles,
		bool showUpcomingNotes = false,
		const std::string& prideColors = {},
		float prideMix = 0.0f,
		bool prideFromCmdLine = false,
		QStringList forwardedArgs = {},
		QWidget* parent = nullptr);
	~LauncherMainWindow() override;

	const LauncherConfig& config() const { return launcherConfig; }
	bool bannerWasChanged() const { return bannerChanged; }
	bool languageWasChanged() const { return languageChanged && !languageSyncedInis.contains(QStringLiteral("__global_ini__")); }
	const QString& lastLaunchedIwadPath() const { return lastLaunchedIwad; }
	std::function<void(QWidget*)> makeUpdateCheckCallback();
	void setShowReleaseNotes(bool show);
	void startStartupIWadDetection();
	void startStartupUpdateCheck();
	void applyBannerSelection(const std::string& rawId, QImage preloadedCustom = {});
	void syncBannerMenuState();
	void onBannerTriggered(QAction* action);

protected:
	bool eventFilter(QObject* watched, QEvent* event) override;
	void dragEnterEvent(QDragEnterEvent* event) override;
	void dropEvent(QDropEvent* event) override;
	void closeEvent(QCloseEvent* event) override;

private slots:
	void onPlayClicked();
	void onStopGameClicked();
	void onJoinClicked();
	void onHostClicked();
	void onProfileSettingsClicked();
	void onMoveUpClicked();
	void onMoveDownClicked();

	void onAddGameFiles();
	void onCreateBlankProfile();
	void onRefreshProfiles();
	void onOpenLauncherFolder();
	void onOpenExecFolder();
	void onOpenGlobalIni();
	void onOpenSelectedProfileFolder();
	void onOpenSelectedProfileIni();
	void onToggleSelectedFavorite();
	void onCloneSelectedProfile();
	void onExportSelectedProfile();
	void onDeleteSelectedProfile();

	void onAboutClicked();
	void onFilterTextChanged(const QString& text);
	void onFilterCategoryChanged(int index);
	void onHeaderSectionClicked(int logicalIndex);
	void onTableCellClicked(int row, int column);
	void onSelectionChanged();
	void onTableContextMenu(const QPoint& pos);

	void onLanguageTriggered(QAction* action);
	void onThemeTriggered(QAction* action);
	void onToggleHideWhilePlaying(bool checked);
	void onToggleDontAskAgain(bool checked);
#ifdef HAS_UPDATER
	void onUpdaterModeTriggered(QAction* action);
	void onUpdaterIntervalTriggered(QAction* action);
#endif

private:
	void buildUi();
	void rebuildMenus();
	void rebuildThemeMenu();
	void refreshThemeVisuals();
	void retranslateUi(bool refreshContent = true);
#ifdef HAS_UPDATER
	void updateUpdaterMenuState();
#endif
	void refreshTable(int selectProfileIndex = -1);
	void updateTableRow(int tableRow, int profileIdx);
	void updateDetailsPane();
	void updateCoverPixmapScale();
	void updatePlayButtonState();
	void updateButtonStates();
	void applyFilter();
	void syncSortIndicator();
	std::vector<int> buildDisplayOrder() const;
	int profileIndexForTableRow(int tableRow) const;
	int tableRowForProfileIndex(int profileIdx) const;
	bool canMoveSelectedBy(int delta) const;

	int selectedProfileIndex() const;
	int findProfileIndexByPath(const std::string& profilePath) const;
	int resolveLastSelectedProfileIndex() const;
	void rememberSelectedProfile(int profileIdx);
	void selectProfileIndex(int profileIdx, bool updateLastSelected = true);
	void moveSelectedProfile(int delta);
	void handleImportedFiles(const QStringList& localPaths);
	void openSettingsForIndex(int profileIdx, int initialTab = 0, const QString& initialLogPath = {});
	void launchProfile(LaunchTargetMode mode);
	void cleanupFailedLaunch(bool showErrorDialog);
	void recordRunningSessionPlaytime(bool updateUi = true, bool exitedNormally = true);
	void appendLaunchLogFooter(const QString& footerLine);
	void setRunningState(bool running, const QString& title = {});
	void updateStatusRunLabel();
	void cancelIWadAutoDetect();
	void startIWadAutoDetect();
	void onIWadScanFinished(const std::vector<DiscoveredIWadCandidate>& candidates);

	LauncherConfig launcherConfig;
	std::vector<Profile> profiles;
	bool showUpcomingReleaseNotes = false;
	bool bannerChanged = false;
	bool languageChanged = false;
	QSet<QString> languageSyncedInis;
	QString lastLaunchedIwad;
	QStringList forwardedStartupArgs;
	QMenu* bannerMenu = nullptr;
	QMenu* bannerUnicolorMenu = nullptr;
	QMenu* bannerPrideMenu = nullptr;
	QMenu* bannerGradientMenu = nullptr;
	QActionGroup* bannerGroup = nullptr;
	std::string prideBannerColors;
	float prideBannerMix = 0.0f;
	LauncherBannerWidget* prideBannerWidget = nullptr;

	QComboBox* filterCategoryCombo = nullptr;
	QLineEdit* searchEdit = nullptr;

	QMenu* addMenu = nullptr;
	QMenu* prefMenu = nullptr;
	QAction* actAbout = nullptr;
	QMenu* langMenu = nullptr;
	QMenu* themeMenu = nullptr;
	QActionGroup* langGroup = nullptr;
	QActionGroup* themeGroup = nullptr;

	QAction* actAddFile = nullptr;
	QAction* actCreateBlank = nullptr;
	QAction* actOpenLauncherDir = nullptr;
	QAction* actOpenExecDir = nullptr;
	QAction* actOpenGlobalIni = nullptr;
	QAction* actQuit = nullptr;
	QAction* actHideWhilePlaying = nullptr;
	QAction* actDontAskAgain = nullptr;
#ifdef HAS_UPDATER
	std::unique_ptr<LauncherUpdater> updater;
	QMenu* updaterMenu = nullptr;
	QMenu* updaterModeMenu = nullptr;
	QMenu* updaterIntervalMenu = nullptr;
	QActionGroup* updaterModeGroup = nullptr;
	QActionGroup* updaterIntervalGroup = nullptr;
#endif

	QSplitter* verticalSplitter = nullptr;
	QTableWidget* table = nullptr;
	QPushButton* btnPlay = nullptr;
	QPushButton* btnJoin = nullptr;
	QPushButton* btnHost = nullptr;
	QPushButton* btnSettings = nullptr;
	QPushButton* btnMoveUp = nullptr;
	QPushButton* btnMoveDown = nullptr;
	QPushButton* btnRefresh = nullptr;

	QLabel* coverLabel = nullptr;
	QTextEdit* descView = nullptr;
	QPixmap cachedCoverPixmap;
	std::string cachedCoverPath;
	bool usingFallbackCover = false;

	QLabel* statusCountLabel = nullptr;
	QLabel* statusRunLabel = nullptr;
	QString runningProfileTitle;
	bool scanningIWads = false;

	QProcess* gameProcess = nullptr;
	int runningProfileIndex = -1;
	bool stoppedByUser = false;
	QString activeSessionDirPath;
	QString activeLogFilePath;
	QElapsedTimer playTimer;
	bool wasHiddenForLaunch = false;
	bool wasMaximizedBeforeHide = false;
	QPointer<ProfileSettingsDialog> activeSettingsDialog;
	int activeSettingsProfileIndex = -1;

	QPointer<QThread> detectThread;
	std::shared_ptr<std::atomic<bool>> detectCancel;
};
