/*
** netstartwindow.h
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

#include <QDialog>
#include <deque>
#include <exception>
#include <string>
#include <vector>

class QEventLoop;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QTimer;
class QToolButton;

class NetStartWindow : public QDialog
{
	Q_OBJECT
public:
	static void NetInit(const char* message, bool host);
	static void NetMessage(const char* message);
	static bool NetError(const char* message, bool host = false);
	static void AppendConsoleOutput(const char* text);
	static void StopConsoleCapture();
	static bool HadError();
	static void NetConnect(int client, const char* name, unsigned flags, int status);
	static void NetUpdate(int client, int status);
	static void NetDisconnect(int client);
	static void NetProgress(int cur, int limit);
	static void NetDone();
	static void NetClose();
	static bool ShouldStartNet();
	static int GetNetKickClient();
	static int GetNetBanClient();
	static bool NetLoop(bool (*timer_callback)(void*), void* userdata);

public slots:
	void reject() override;

protected:
	void closeEvent(QCloseEvent* event) override;

private slots:
	void onAbort();
	void onForceStart();
	void onCopyOutput();
	void onTimerTick();

private:
	explicit NetStartWindow(bool host, QWidget* parent = nullptr);
	~NetStartWindow() override;

	void ensureRowCount(int limit);
	void setRowActionsEnabled(int row, bool enabled);
	void updateRowStatus(int client, int status);
	void queueKick(int client);
	void queueBan(int client);
	void appendConsoleChunk(const QString& text);

	static NetStartWindow* Instance;
	static bool LastSessionHadError;

	bool hosting = false;
	bool shouldStart = false;
	bool exitReason = false;
	bool aborted = false;
	bool errorState = false;
	bool hostResponded = false;
	bool inCallback = false;
	int waitingTicks = 0;

	bool (*callback)(void*) = nullptr;
	void* userdata = nullptr;
	std::exception_ptr callbackException;

	std::deque<int> kickQueue;
	std::deque<int> banQueue;
	std::vector<QToolButton*> kickButtons;
	std::vector<QToolButton*> banButtons;

	QLabel* msgLabel = nullptr;
	QLabel* progressLabel = nullptr;
	QTableWidget* table = nullptr;
	QPlainTextEdit* consoleView = nullptr;
	QPushButton* btnCopyOutput = nullptr;
	QPushButton* btnAbort = nullptr;
	QPushButton* btnStart = nullptr;
	QTimer* timer = nullptr;
	QEventLoop* loop = nullptr;
};
