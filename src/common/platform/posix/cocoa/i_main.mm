/*
** i_main.mm
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2012-2018 Alexey Lysiuk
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

#include "i_common.h"
#include "s_soundinternal.h"

#include <csignal>
#include <cstdio>
#include <execinfo.h>
#include <fcntl.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <mach/mach.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/ucontext.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "c_console.h"
#include "c_cvars.h"
#include "cmdlib.h"
#include "engineerrors.h"
#include "i_interface.h"
#include "i_system.h"
#include "launcher/errorwindow.h"
#include "m_argv.h"
#include "printf.h"
#include "s_music.h"
#include "version.h"
#include "vm.h"
#include "zstring.h"

#define ZD_UNUSED(VARIABLE) ((void)(VARIABLE))

extern const char * const BACKEND = "Cocoa";

// ---------------------------------------------------------------------------

EXTERN_CVAR(Int,  vid_defwidth )
EXTERN_CVAR(Int,  vid_defheight)
EXTERN_CVAR(Bool, vid_vsync    )

int GameMain();
void SignalHandler(int signal);

// ---------------------------------------------------------------------------

static int s_cocoaQtModalDepth = 0;
static void (*s_cocoaQtQuitCallback)() = nullptr;

void I_CocoaSetQtModalActive(bool active)
{
	if (active)
		++s_cocoaQtModalDepth;
	else if (s_cocoaQtModalDepth > 0)
		--s_cocoaQtModalDepth;
}

void I_CocoaSetQtQuitCallback(void (*cb)())
{
	s_cocoaQtQuitCallback = cb;
}

void Mac_I_FatalError(const char* const message)
{
	extern void I_NetDone();
	extern std::string Mac_GetConsoleLog();
	I_NetDone();
	I_SetMainWindowVisible(false);
	S_StopMusic(true);

	if (CVMAbortException::stacktrace.IsNotEmpty())
	{
		Printf("%s", CVMAbortException::stacktrace.GetChars());
	}

	const char* sessionDir = getenv("UZDOOM_SESSION_LOG_DIR");
	if (sessionDir && sessionDir[0])
	{
		if (message && message[0])
		{
			fprintf(stderr, "\nExecution could not continue.\n%s\n", message);
			fflush(stderr);
		}
		return;
	}

	if (!batchrun)
	{
		I_CocoaSetQtModalActive(true);
		ErrorWindow::ExecModal(message ? message : "", Mac_GetConsoleLog());
		I_CocoaSetQtModalActive(false);
	}
	else if (message && message[0])
	{
		fprintf(stderr, "\nExecution could not continue.\n%s\n", message);
		fflush(stderr);
	}
}


static bool ReadSystemVersionFromPlist(NSOperatingSystemVersion& version)
{
#if MAC_OS_X_VERSION_MAX_ALLOWED < 110000
	// The version returned by macOS depends on the SDK which the software has been built against.
	// When built against the 10.15 SDK or earlier, Big Sur returns 10.16 for compatibility with previous numbering.
	// When built against the 11.0 SDK, it returns 11.0 for forward compatibility.
	// https://eclecticlight.co/2020/08/13/macos-version-numbering-isnt-so-simple/

	// It's impossible to load real SystemVersion.plist when linking with old SDK, i.e. when building for Intel CPU
	// Any attempt to read this file is redirected to SystemVersionCompat.plist silently
	// Workaround with the external process is needed in order to report correct macOS version

	const char *const plistPath = "/System/Library/CoreServices/SystemVersion.plist";
	struct stat dummy;

	if (stat(plistPath, &dummy) != 0)
		return false;

	char commandLine[1024] = {};
	snprintf(commandLine, sizeof commandLine, "defaults read %s ProductVersion", plistPath);

	FILE *const versionFile = popen(commandLine, "r");

	if (versionFile == nullptr)
		return false;

	NSOperatingSystemVersion plistVersion = {};
	char versionString[256] = {};

	if (fgets(versionString, sizeof versionString, versionFile))
	{
		plistVersion.majorVersion = atoi(versionString);

		if (const char *minorVersionString = strstr(versionString, "."))
		{
			minorVersionString++;
			plistVersion.minorVersion = atoi(minorVersionString);

			if (const char *patchVersionString = strstr(minorVersionString, "."))
			{
				patchVersionString++;
				plistVersion.patchVersion = atoi(patchVersionString);
			}
		}
	}

	fclose(versionFile);

	if (plistVersion.majorVersion != 0)
	{
		version = plistVersion;
		return true;
	}
#endif // MAC_OS_X_VERSION_MAX_ALLOWED < 110000

	return false;
}

FString sys_ostype;
FString I_DetectOS()
{
	NSOperatingSystemVersion version = {};

	if (!ReadSystemVersionFromPlist(version))
	{
		NSProcessInfo *const processInfo = [NSProcessInfo processInfo];

		if ([processInfo respondsToSelector:@selector(operatingSystemVersion)])
		{
			version = [processInfo operatingSystemVersion];
		}
	}

	const char* name = "Unknown version";

	switch (version.majorVersion)
	{
	case 10:
		switch (version.minorVersion)
		{
			case 12: name = "Sierra";      break;
			case 13: name = "High Sierra"; break;
			case 14: name = "Mojave";      break;
			case 15: name = "Catalina";    break;
			case 16: name = "Big Sur";     break;
		}
		break;
	case 11: name = "Big Sur";             break;
	case 12: name = "Monterey";            break;
	case 13: name = "Ventura";             break;
	case 14: name = "Sonoma";              break;
	case 15: name = "Sequoia";             break;
	case 26: name = "Tahoe";               break;
	case 27: name = "Golden Gate";         break;
	}

	char release[16] = "unknown";
	size_t size = sizeof release - 1;
	sysctlbyname("kern.osversion", release, &size, nullptr, 0);

	char model[64] = "Unknown Mac model";
	size = sizeof model - 1;
	sysctlbyname("hw.model", model, &size, nullptr, 0);

	const char* const architecture =
#ifdef __x86_64__
		"64-bit Intel";
#elif defined __aarch64__
		"64-bit ARM";
#else
		"Unknown";
#endif

	FString nicename = FStringf("%s running macOS %s %d.%d.%d (%s) %s", model, name,
		   int(version.majorVersion), int(version.minorVersion), int(version.patchVersion),
		   release, architecture);

	sys_ostype.Format("macOS %d.%d %s", int(version.majorVersion), int(version.minorVersion), name);

	return nicename;
}


FArgs* Args; // command line arguments


namespace
{

TArray<FString> s_argv;

int DoMain(int argc, char** argv)
{
	signal(SIGINT, SignalHandler);
	signal(SIGTERM, SignalHandler);
	// signal(SIGHUP, SignalHandler);
	// signal(SIGQUIT, SignalHandler);

	seteuid(getuid());

	// Set LC_NUMERIC environment variable in case some library decides to
	// clear the setlocale call at least this will be correct.
	// Note that the LANG environment variable is overridden by LC_*
	setenv("LC_NUMERIC", "C", 1);
	setlocale(LC_ALL, "C");

	Args = new FArgs(argc, argv);

	NSString* exePath = [[NSBundle mainBundle] executablePath];
	NSString* resourcePath = [[NSBundle mainBundle] resourcePath];

	// Check if Resources directory exists and contains our PK3 files
	// If so, use Resources as progdir (following macOS app bundle conventions)
	// Otherwise fall back to the MacOS directory (for development builds)
	if (resourcePath != nil)
	{
		NSString* basewadPath = [resourcePath stringByAppendingPathComponent:@"uzdoom.pk3"];
		if ([[NSFileManager defaultManager] fileExistsAtPath:basewadPath])
		{
			progdir = [resourcePath UTF8String];
		}
		else
		{
			progdir = [[exePath stringByDeletingLastPathComponent] UTF8String];
		}
	}
	else
	{
		progdir = [[exePath stringByDeletingLastPathComponent] UTF8String];
	}
	progdir += "/";

	return GameMain();
}

} // unnamed namespace


// ---------------------------------------------------------------------------


@interface ApplicationController : NSResponder<NSApplicationDelegate>
{
}

- (void)keyDown:(NSEvent*)theEvent;
- (void)keyUp:(NSEvent*)theEvent;

- (void)applicationDidBecomeActive:(NSNotification*)aNotification;
- (void)applicationWillResignActive:(NSNotification*)aNotification;

- (void)applicationDidFinishLaunching:(NSNotification*)aNotification;

- (BOOL)application:(NSApplication*)theApplication openFile:(NSString*)filename;

- (void)processEvents:(NSTimer*)timer;

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender;

- (void)sendExitEvent:(id)sender;

@end


ApplicationController* appCtrl;


@implementation ApplicationController

- (void)keyDown:(NSEvent*)theEvent
{
	// Empty but present to avoid playing of 'beep' alert sound

	ZD_UNUSED(theEvent);
}

- (void)keyUp:(NSEvent*)theEvent
{
	// Empty but present to avoid playing of 'beep' alert sound

	ZD_UNUSED(theEvent);
}


extern bool AppActive;

- (void)applicationDidBecomeActive:(NSNotification*)aNotification
{
	ZD_UNUSED(aNotification);

	if (GSnd)
		S_SetSoundPaused(1);

	AppActive = true;
}

- (void)applicationWillResignActive:(NSNotification*)aNotification
{
	ZD_UNUSED(aNotification);

	if (GSnd)
		S_SetSoundPaused(0);

	AppActive = false;
}


- (void)applicationDidFinishLaunching:(NSNotification*)aNotification
{
	// When starting from command line with real executable path, e.g. ZDoom.app/Contents/MacOS/ZDoom
	// application remains deactivated for an unknown reason.
	// The following call resolves this issue
	[NSApp activateIgnoringOtherApps:YES];

	// Setup timer for custom event loop

	NSTimer* timer = [NSTimer timerWithTimeInterval:0
											 target:self
										   selector:@selector(processEvents:)
										   userInfo:nil
											repeats:YES];
	[[NSRunLoop currentRunLoop] addTimer:timer
								 forMode:NSDefaultRunLoopMode];

	const size_t argc = s_argv.Size();
	TArray<char*> argv(argc + 1, true);

	for (size_t i = 0; i < argc; ++i)
	{
		argv[i] = s_argv[i].LockBuffer();
	}

	argv[argc] = nullptr;

	exit(DoMain(argc, &argv[0]));
}


- (BOOL)application:(NSApplication*)theApplication openFile:(NSString*)filename
{
	ZD_UNUSED(theApplication);

	// Some parameters from command line are passed to this function
	// These parameters need to be skipped to avoid duplication
	// Note: SDL has different approach to fix this issue, see the same method in SDLMain.m

	const char* const charFileName = [filename UTF8String];

	for (size_t i = 0, count = s_argv.Size(); i < count; ++i)
	{
		if (0 == strcmp(s_argv[i].GetChars(), charFileName))
		{
			return FALSE;
		}
	}

	bool iwad = false;

	if (const char* const extPos = strrchr(charFileName, '.'))
	{
		iwad = 0 == stricmp(extPos, ".iwad")
			|| 0 == stricmp(extPos, ".ipk3")
			|| 0 == stricmp(extPos, ".ipk7");
	}

	s_argv.Push(iwad ? "-iwad" : "-file");
	s_argv.Push(charFileName);

	return TRUE;
}


- (void)processEvents:(NSTimer*)timer
{
	ZD_UNUSED(timer);
	if (s_cocoaQtModalDepth > 0)
		return;

	NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];

	while (true)
	{
		NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny
											untilDate:[NSDate dateWithTimeIntervalSinceNow:0]
											   inMode:NSDefaultRunLoopMode
											  dequeue:YES];
		if (nil == event)
		{
			break;
		}

		I_ProcessEvent(event);

		[NSApp sendEvent:event];
	}

	[NSApp updateWindows];

	[pool release];
}

- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender
{
	if (s_cocoaQtModalDepth > 0)
	{
		if (s_cocoaQtQuitCallback)
			s_cocoaQtQuitCallback();
		return NSTerminateCancel;
	}
	[self sendExitEvent:sender];
	return NSTerminateLater;
}

- (void)sendExitEvent:(id)sender
{
	if (s_cocoaQtModalDepth > 0)
	{
		if (s_cocoaQtQuitCallback)
			s_cocoaQtQuitCallback();
		return;
	}
	throw CExitEvent(0);
}

@end


// ---------------------------------------------------------------------------


namespace
{

NSMenuItem* CreateApplicationMenu()
{
	NSMenu* menu = [NSMenu new];

	[menu addItemWithTitle:[@"About " stringByAppendingString:@GAMENAME]
					   action:@selector(orderFrontStandardAboutPanel:)
				keyEquivalent:@""];
	[menu addItem:[NSMenuItem separatorItem]];
	[menu addItemWithTitle:[@"Hide " stringByAppendingString:@GAMENAME]
					   action:@selector(hide:)
				keyEquivalent:@"h"];
	[[menu addItemWithTitle:@"Hide Others"
						action:@selector(hideOtherApplications:)
				 keyEquivalent:@"h"]
	 setKeyEquivalentModifierMask:NSEventModifierFlagOption | NSEventModifierFlagCommand];
	[menu addItemWithTitle:@"Show All"
					   action:@selector(unhideAllApplications:)
				keyEquivalent:@""];
	[menu addItem:[NSMenuItem separatorItem]];
	[menu addItemWithTitle:[@"Quit " stringByAppendingString:@GAMENAME]
					action:@selector(sendExitEvent:)
				keyEquivalent:@"q"];

	NSMenuItem* menuItem = [NSMenuItem new];
	[menuItem setSubmenu:menu];

	if ([NSApp respondsToSelector:@selector(setAppleMenu:)])
	{
		[NSApp performSelector:@selector(setAppleMenu:) withObject:menu];
	}

	return menuItem;
}

NSMenuItem* CreateEditMenu()
{
	NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Edit"];

	[menu addItemWithTitle:@"Undo"
						action:@selector(undo:)
				 keyEquivalent:@"z"];
	[menu addItemWithTitle:@"Redo"
						action:@selector(redo:)
				 keyEquivalent:@"Z"];
	[menu addItem:[NSMenuItem separatorItem]];
	[menu addItemWithTitle:@"Cut"
						action:@selector(cut:)
				 keyEquivalent:@"x"];
	[menu addItemWithTitle:@"Copy"
						action:@selector(copy:)
				 keyEquivalent:@"c"];
	[menu addItemWithTitle:@"Paste"
						action:@selector(paste:)
				 keyEquivalent:@"v"];
	[menu addItemWithTitle:@"Delete"
						action:@selector(delete:)
				 keyEquivalent:@""];
	[menu addItemWithTitle:@"Select All"
						action:@selector(selectAll:)
				 keyEquivalent:@"a"];

	NSMenuItem* menuItem = [NSMenuItem new];
	[menuItem setSubmenu:menu];

	return menuItem;
}

NSMenuItem* CreateWindowMenu()
{
	NSMenu* menu = [[NSMenu alloc] initWithTitle:@"Window"];
	[NSApp setWindowsMenu:menu];

	[menu addItemWithTitle:@"Minimize"
					action:@selector(performMiniaturize:)
			 keyEquivalent:@"m"];
	[menu addItemWithTitle:@"Zoom"
					action:@selector(performZoom:)
			 keyEquivalent:@""];
	[menu addItem:[NSMenuItem separatorItem]];
	[menu addItemWithTitle:@"Bring All to Front"
					action:@selector(arrangeInFront:)
			 keyEquivalent:@""];

	NSMenuItem* menuItem = [NSMenuItem new];
	[menuItem setSubmenu:menu];

	return menuItem;
}

void CreateMenu()
{
	NSMenu* menuBar = [NSMenu new];
	[menuBar addItem:CreateApplicationMenu()];
	[menuBar addItem:CreateEditMenu()];
	[menuBar addItem:CreateWindowMenu()];

	[NSApp setMainMenu:menuBar];
}

void ReleaseApplicationController()
{
	if (NULL != appCtrl)
	{
		[NSApp setDelegate:nil];
		[NSApp deactivate];

		[appCtrl release];
		appCtrl = NULL;
	}
}

bool s_crashIsTemp = false;
char s_crashExePath[PATH_MAX] = {};
char s_crashTempDir[PATH_MAX - 32] = {};
char s_crashReportPath[PATH_MAX] = {};
char s_crashLocalPath[PATH_MAX] = {};
char s_crashLogPath[PATH_MAX] = {};
char s_crashSysInfo[256] = {};
char s_crashLocalBuf[16384] = {};
char s_crashAltStack[131072];

void CrashWrite(int fd, const char* buf, size_t len)
{
	while (len > 0)
	{
		const ssize_t n = write(fd, buf, len);
		if (n <= 0) break;
		buf += n;
		len -= static_cast<size_t>(n);
	}
}

void CrashWriteStr(int fd, const char* s)
{
	size_t n = 0;
	while (s[n]) ++n;
	CrashWrite(fd, s, n);
}

void CrashWriteNum(int fd, uint64_t v, unsigned base, int minWidth = 1)
{
	static const char d[] = "0123456789abcdef";
	char buf[24];
	int pos = sizeof(buf);
	do { buf[--pos] = d[v % base]; v /= base; } while (v > 0 || static_cast<int>(sizeof(buf)) - pos < minWidth);
	CrashWrite(fd, buf + pos, sizeof(buf) - static_cast<size_t>(pos));
}

void CrashWriteRegs(int fd, const ucontext_t* uc)
{
	if (!uc || !uc->uc_mcontext) return;
	const auto& ss = uc->uc_mcontext->__ss;
	struct Reg { const char* name; uint64_t val; };
	auto writeRegs = [&](const Reg* regs, size_t n)
	{
		for (size_t i = 0; i < n; ++i)
		{
			CrashWriteStr(fd, regs[i].name);
			CrashWriteNum(fd, regs[i].val, 16, 16);
			if ((i % 3) == 2 || i + 1 == n) CrashWriteStr(fd, "\n");
		}
	};
	CrashWriteStr(fd, "\n* Registers\n");
#if defined(__x86_64__)
	const Reg regs[] = {
		{ "  RIP=", ss.__rip }, { "  RSP=", ss.__rsp }, { "  RBP=", ss.__rbp },
		{ "  RAX=", ss.__rax }, { "  RBX=", ss.__rbx }, { "  RCX=", ss.__rcx },
		{ "  RDX=", ss.__rdx }, { "  RSI=", ss.__rsi }, { "  RDI=", ss.__rdi },
		{ "   R8=", ss.__r8  }, { "   R9=", ss.__r9  }, { "  R10=", ss.__r10 },
		{ "  R11=", ss.__r11 }, { "  R12=", ss.__r12 }, { "  R13=", ss.__r13 },
		{ "  R14=", ss.__r14 }, { "  R15=", ss.__r15 }, { "  RFL=", ss.__rflags },
	};
	writeRegs(regs, sizeof(regs) / sizeof(regs[0]));
#elif defined(__arm64__) || defined(__aarch64__)
	const Reg regs[] = {
		{ "   PC=", ss.__pc }, { "   SP=", ss.__sp }, { "   LR=", ss.__lr },
		{ "   FP=", ss.__fp }, { " CPSR=", ss.__cpsr },
	};
	writeRegs(regs, sizeof(regs) / sizeof(regs[0]));
	for (int i = 0; i < 29; ++i)
	{
		char lbl[7] = { ' ', ' ', i < 10 ? ' ' : 'X', i < 10 ? 'X' : static_cast<char>('0' + i / 10), static_cast<char>('0' + i % 10), '=', '\0' };
		CrashWriteStr(fd, lbl);
		CrashWriteNum(fd, ss.__x[i], 16, 16);
		if ((i % 3) == 2 || i == 28) CrashWriteStr(fd, "\n");
	}
#endif
}

void CocoaCrashSignalHandler(int signum, siginfo_t* info, void* ctx)
{
	if (s_crashIsTemp && s_crashTempDir[0])
		mkdir(s_crashTempDir, 0700);

	if (const int fd = s_crashReportPath[0] ? open(s_crashReportPath, O_WRONLY | O_CREAT | O_TRUNC, 0644) : -1; fd >= 0)
	{
		const char* name = (signum == SIGSEGV) ? "Segmentation fault" : (signum == SIGBUS) ? "System BUS error"
			: (signum == SIGILL) ? "Illegal instruction" : (signum == SIGFPE) ? "FPU exception"
			: (signum == SIGABRT) ? "Abort trap" : "Fatal signal";
		CrashWriteStr(fd, "*** Fatal Error ***\n");
		CrashWriteStr(fd, name);
		CrashWriteStr(fd, " (signal ");
		CrashWriteNum(fd, static_cast<unsigned>(signum), 10);
		CrashWriteStr(fd, ")\n");
		if (info)
		{
			CrashWriteStr(fd, "Address: 0x");
			CrashWriteNum(fd, reinterpret_cast<uintptr_t>(info->si_addr), 16);
			CrashWriteStr(fd, "\n");
		}
		if (s_crashSysInfo[0])
		{
			CrashWriteStr(fd, "\nSystem: ");
			CrashWriteStr(fd, s_crashSysInfo);
			CrashWriteStr(fd, "\n");
		}
		CrashWriteStr(fd, "\n* Backtrace\n");
		void* frames[64];
		backtrace_symbols_fd(frames, backtrace(frames, 64), fd);
		CrashWriteRegs(fd, static_cast<const ucontext_t*>(ctx));
		close(fd);
	}

	if (s_crashLocalPath[0] && sysCallbacks.CrashInfo)
	{
		s_crashLocalBuf[0] = '\0';
		sysCallbacks.CrashInfo(s_crashLocalBuf, sizeof(s_crashLocalBuf), "\n");
		s_crashLocalBuf[sizeof(s_crashLocalBuf) - 1] = '\0';
		if (s_crashLocalBuf[0])
		{
			if (const int lfd = open(s_crashLocalPath, O_WRONLY | O_CREAT | O_TRUNC, 0644); lfd >= 0)
			{
				CrashWriteStr(lfd, s_crashLocalBuf);
				close(lfd);
			}
		}
	}

	if (s_crashIsTemp && s_crashLogPath[0])
	{
		extern const char* Mac_GetCrashConsoleLog(size_t* outLen);
		size_t logLen = 0;
		const char* logData = Mac_GetCrashConsoleLog(&logLen);
		if (logData && logLen > 0)
		{
			if (const int gfd = open(s_crashLogPath, O_WRONLY | O_CREAT | O_TRUNC, 0644); gfd >= 0)
			{
				CrashWrite(gfd, logData, logLen);
				close(gfd);
			}
		}
	}

	if (s_crashIsTemp && s_crashExePath[0] && fork() == 0)
	{
		execl(s_crashExePath, s_crashExePath, "--cocoa-crash-report", s_crashTempDir, nullptr);
		_exit(1);
	}
	_exit(128 + signum);
}

void RunCocoaCrashReportViewer(const char* reportDir)
{
	if (!reportDir || !reportDir[0]) return;
	NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];
	if (NSString* res = [[NSBundle mainBundle] resourcePath]; res && [[NSFileManager defaultManager] fileExistsAtPath:[res stringByAppendingPathComponent:@"uzdoom.pk3"]])
		progdir = [res UTF8String];
	else if (NSString* exe = [[NSBundle mainBundle] executablePath])
		progdir = [[exe stringByDeletingLastPathComponent] UTF8String];
	if (!progdir.IsEmpty() && progdir.Back() != '/') progdir += "/";

	ErrorWindow::ExecFromReportDir(QString::fromUtf8(reportDir));
	[pool release];
}

void InstallCocoaCrashHandlers(const char* argv0)
{
	uint32_t exeSize = sizeof(s_crashExePath);
	if (_NSGetExecutablePath(s_crashExePath, &exeSize) != 0 && argv0)
		snprintf(s_crashExePath, sizeof(s_crashExePath), "%s", argv0);

	const char* dir = getenv("UZDOOM_SESSION_LOG_DIR");
	if (!dir || !dir[0])
	{
		s_crashIsTemp = true;
		const char* tmp = getenv("TMPDIR");
		char tmpClean[PATH_MAX - 64];
		snprintf(tmpClean, sizeof(tmpClean), "%s", (tmp && tmp[0]) ? tmp : "/tmp");
		size_t n = strlen(tmpClean);
		while (n > 1 && tmpClean[n - 1] == '/') tmpClean[--n] = '\0';
		snprintf(s_crashTempDir, sizeof(s_crashTempDir), "%s/uzdoom-crash-%d", tmpClean, static_cast<int>(getpid()));
		dir = s_crashTempDir;
	}
	snprintf(s_crashReportPath, sizeof(s_crashReportPath), "%s/report.txt", dir);
	snprintf(s_crashLocalPath, sizeof(s_crashLocalPath), "%s/local.txt", dir);
	if (s_crashIsTemp)
		snprintf(s_crashLogPath, sizeof(s_crashLogPath), "%s/game.log", dir);

	struct utsname u{};
	if (uname(&u) == 0)
		snprintf(s_crashSysInfo, sizeof(s_crashSysInfo), "%s %s %s (%s)", u.sysname, u.release, u.machine, u.version);

	stack_t altss{};
	altss.ss_sp = s_crashAltStack;
	altss.ss_size = sizeof(s_crashAltStack);
	sigaltstack(&altss, nullptr);

	struct sigaction sa{};
	sa.sa_sigaction = CocoaCrashSignalHandler;
	sa.sa_flags = SA_RESETHAND | SA_NODEFER | SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);
	for (int s : { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT })
		sigaction(s, &sa, nullptr);
}

} // unnamed namespace


int main(int argc, char** argv)
{
	if (!isatty(STDOUT_FILENO))
	{
		setvbuf(stdout, nullptr, _IOLBF, 0);
	}

	if (argc == 3 && strcmp(argv[1], "--cocoa-crash-report") == 0)
	{
		RunCocoaCrashReportViewer(argv[2]);
		return EXIT_SUCCESS;
	}
	InstallCocoaCrashHandlers(argc > 0 ? argv[0] : nullptr);
	for (int i = 0; i < argc; ++i)
	{
		const char* const argument = argv[i];

#if _DEBUG
		if (0 == strcmp(argument, "-wait_for_debugger"))
		{
			NSAlert* alert = [[NSAlert alloc] init];
			[alert setMessageText:@GAMENAME];
			[alert setInformativeText:@"Waiting for debugger..."];
			[alert addButtonWithTitle:@"Continue"];
			[alert runModal];
		}
#endif // _DEBUG

		s_argv.Push(argument);
	}

	NSAutoreleasePool* pool = [[NSAutoreleasePool alloc] init];

	[NSApplication sharedApplication];

	// The following code isn't mandatory,
	// but it enables to run the application without a bundle
	if ([NSApp respondsToSelector:@selector(setActivationPolicy:)])
	{
		[NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
	}

	CreateMenu();

	atexit(ReleaseApplicationController);

	appCtrl = [ApplicationController new];
	[NSApp setDelegate:appCtrl];
	[NSApp run];

	[pool release];

	return EXIT_SUCCESS;
}
