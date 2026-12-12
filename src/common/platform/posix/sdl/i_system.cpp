/*
** i_system.cpp
**
** Main startup code
**
**---------------------------------------------------------------------------
**
** Copyright 1999-2016 Marisa Heit
** Copyright 2011-2020 Christoph Oelckers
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

#include <SDL2/SDL.h>

#include <dirent.h>
#include <fcntl.h>
#include <fnmatch.h>
#include <fstream>
#include <iterator>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifdef __linux__
#include <asm/unistd.h>
#include <linux/perf_event.h>
#include <sys/mman.h>
#endif

#if defined(__sun) || defined(__sun__)
#include <termios.h>
#endif

#include "c_cvars.h"
#include "hardware.h"
#include "i_interface.h"
#include "palutil.h"
#include "printf.h"
#include "s_music.h"
#include "st_start.h"
#include "v_font.h"
#include "vm.h"
#include "launcher/errorwindow.h"
#include "launcher/starter.h"

double PerfToSec, PerfToMillisec;
CVAR(String, queryiwad_key, "shift", CVAR_GLOBALCONFIG | CVAR_ARCHIVE);
CVAR(Bool, con_printansi, true, CVAR_GLOBALCONFIG|CVAR_ARCHIVE);
CVAR(Bool, con_4bitansi, false, CVAR_GLOBALCONFIG|CVAR_ARCHIVE);
EXTERN_CVAR(Bool, longsavemessages)

extern FStartupScreen *StartWindow;

static TArray<FString> g_AllPrintOutput;
static char g_CrashLogBuf[131072];
static volatile sig_atomic_t g_CrashLogLen = 0;

extern "C" const char* I_GetCrashConsoleLog(size_t* outLen)
{
	if (outLen)
	{
		const sig_atomic_t len = g_CrashLogLen;
		*outLen = (len > 0) ? static_cast<size_t>(len) : 0;
	}
	return g_CrashLogBuf;
}

void I_SetIWADInfo()
{
}

extern "C" int I_FileAvailable(const char* filename)
{
	FString cmd = "which {0} >/dev/null 2>&1";
	cmd.Substitute("{0}", filename);

	if (FILE* f = popen(cmd.GetChars(), "r"))
	{
		int status = pclose(f);
		return WIFEXITED(status) && WEXITSTATUS(status) == 0;
	}

	return 0;
}

//
// I_Error
//

static bool g_QueueRestart = false;

bool SDL_I_CheckForRestart(void)
{
	bool ret = g_QueueRestart;
	g_QueueRestart = false;
	return ret;
}

#if defined(__unix__) || defined(__APPLE__)
void Unix_I_FatalError(const char* errortext)
{
	extern void I_NetDone();
	I_NetDone();

	I_ShutdownGraphics();
	S_StopMusic(true);

	if (CVMAbortException::stacktrace.IsNotEmpty())
	{
		Printf("%s", CVMAbortException::stacktrace.GetChars());
	}

	const char* sessionDir = getenv("UZDOOM_SESSION_LOG_DIR");
	const bool supervisedByLauncher = (sessionDir && sessionDir[0]);
	if (!batchrun && !supervisedByLauncher)
	{
		size_t totalsize = 0;
		for (const FString& line : g_AllPrintOutput)
			totalsize += line.Len();

		std::string alltext;
		alltext.reserve(totalsize);
		for (const FString& line : g_AllPrintOutput)
			alltext.append(line.GetChars(), line.Len());

		g_QueueRestart = ErrorWindow::ExecModal(errortext, alltext);
	}
	else if (errortext && errortext[0])
	{
		printf("\nExecution could not continue.\n%s\n", errortext);
		fflush(stdout);
	}
}
#endif


extern "C" void I_ShowCrashReportWindow(const char* summary, const char* reportPath, size_t reportLen, const char* localInfo, const char* gameLog)
{
#if defined(__unix__) && !defined(__APPLE__)
	const char* disp = getenv("DISPLAY");
	const char* wayland = getenv("WAYLAND_DISPLAY");
	const char* qpa = getenv("QT_QPA_PLATFORM");
	if ((!disp || !disp[0]) && (!wayland || !wayland[0]) && (!qpa || !qpa[0]))
		return;
#endif
	std::string report;
	if (reportPath && reportPath[0])
	{
		std::ifstream in(reportPath, std::ios::binary);
		if (in)
		{
			if (reportLen > 0)
			{
				report.resize(reportLen);
				in.read(&report[0], static_cast<std::streamsize>(reportLen));
				report.resize(static_cast<size_t>(in.gcount()));
			}
			else
			{
				report.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
			}
		}
	}
	std::string local = (localInfo && localInfo[0]) ? std::string(localInfo) : std::string();
	std::string log = (gameLog && gameLog[0]) ? std::string(gameLog) : std::string();
	ErrorWindow::ExecModal((summary && summary[0]) ? summary : "Fatal crash", log, {}, report, local);
}

void I_ShowFatalError(const char *message)
{
#if defined(__unix__) || defined(__APPLE__)
	Unix_I_FatalError(message);
#else
	// ???
#endif
}

bool PerfAvailable;

void CalculateCPUSpeed()
{
	PerfAvailable = false;
	PerfToMillisec = PerfToSec = 0.;
#ifdef __aarch64__
	// [MK] on aarch64 rather than having to calculate cpu speed, there is
	// already an independent frequency for the perf timer
	uint64_t frq;
	asm volatile("mrs %0, cntfrq_el0":"=r"(frq));
	PerfAvailable = true;
	PerfToSec = 1./frq;
	PerfToMillisec = PerfToSec*1000.;
#elif defined(__linux__)
	// [MK] read from perf values if we can
	struct perf_event_attr pe;
	memset(&pe,0,sizeof(struct perf_event_attr));
	pe.type = PERF_TYPE_HARDWARE;
	pe.size = sizeof(struct perf_event_attr);
	pe.config = PERF_COUNT_HW_INSTRUCTIONS;
	pe.disabled = 1;
	pe.exclude_kernel = 1;
	pe.exclude_hv = 1;
	int fd = syscall(__NR_perf_event_open, &pe, 0, -1, -1, 0);
	if (fd == -1)
	{
		return;
	}
	void *addr = mmap(nullptr, 4096, PROT_READ, MAP_SHARED, fd, 0);
	if (addr == nullptr)
	{
		close(fd);
		return;
	}
	struct perf_event_mmap_page *pc = (struct perf_event_mmap_page *)addr;
	if (pc->cap_user_time != 1)
	{
		close(fd);
		return;
	}
	double mhz = (1000LU << pc->time_shift) / (double)pc->time_mult;
	PerfAvailable = true;
	PerfToSec = .000001/mhz;
	PerfToMillisec = PerfToSec*1000.;
	if (!batchrun) Printf("CPU speed: %.0f MHz\n", mhz);
	close(fd);
#endif
}

void CleanProgressBar()
{
	if (!isatty(STDOUT_FILENO)) return;
	struct winsize sizeOfWindow;
	ioctl(STDOUT_FILENO, TIOCGWINSZ, &sizeOfWindow);
	fprintf(stdout,"\0337\033[%d;%dH\033[0J\0338",sizeOfWindow.ws_row, 0);
	fflush(stdout);
}

static int ProgressBarCurPos, ProgressBarMaxPos;
static bool ProgressBarComplete;

void RedrawProgressBar(int CurPos, int MaxPos)
{
	if (!isatty(STDOUT_FILENO)) return;

	if (ProgressBarComplete && CurPos >= MaxPos) return;
	ProgressBarComplete = CurPos >= MaxPos; // draw once

	CleanProgressBar();
	struct winsize sizeOfWindow;
	ioctl(STDOUT_FILENO, TIOCGWINSZ, &sizeOfWindow);
	int windowColClamped = std::min((int)sizeOfWindow.ws_col, 512);
	double progVal = std::clamp((double)CurPos / (double)MaxPos,0.0,1.0);
	int curProgVal = std::clamp(int(windowColClamped * progVal),0,windowColClamped);

	char progressBuffer[512];
	memset(progressBuffer,'.',512);
	progressBuffer[windowColClamped - 1] = 0;
	int lengthOfStr = 0;

	while (curProgVal-- > 0)
	{
		progressBuffer[lengthOfStr++] = '=';
		if (lengthOfStr >= windowColClamped - 1) break;
	}
	fprintf(stdout, "\0337\033[%d;%dH\033[2K[%s\033[%d;%dH]\0338", sizeOfWindow.ws_row, 0, progressBuffer, sizeOfWindow.ws_row, windowColClamped);
	fflush(stdout);
	ProgressBarCurPos = CurPos;
	ProgressBarMaxPos = MaxPos;
}

void I_PrintStr(const char *cp)
{
	g_AllPrintOutput.Push(cp);
	if (cp && cp[0])
	{
		const size_t cur = (g_CrashLogLen > 0) ? static_cast<size_t>(g_CrashLogLen) : 0;
		const size_t cap = sizeof(g_CrashLogBuf) - 1;
		if (cur < cap)
		{
			const size_t len = strlen(cp);
			const size_t n = std::min(len, cap - cur);
			memcpy(g_CrashLogBuf + cur, cp, n);
			g_CrashLogBuf[cur + n] = '\0';
			g_CrashLogLen = static_cast<sig_atomic_t>(cur + n);
		}
	}

	const char * srcp = cp;
	FString printData = "";
	bool terminal = isatty(STDOUT_FILENO);

	while (*srcp != 0)
	{
		if (*srcp == 0x1c && con_printansi && terminal)
		{
			srcp += 1;
			const uint8_t* scratch = (const uint8_t*)srcp; // GCC does not like direct casting of the parameter.
			EColorRange range = V_ParseFontColor(scratch, CR_UNTRANSLATED, CR_YELLOW);
			srcp = (char*)scratch;
			if (range != CR_UNDEFINED)
			{
				PalEntry color = V_LogColorFromColorRange(range);
				if (con_4bitansi)
				{
					float h, s, v, r, g, b;
					int attrib = 0;

					RGBtoHSV(color.r / 255.f, color.g / 255.f, color.b / 255.f, &h, &s, &v);
					if (s != 0)
					{ // color
						HSVtoRGB(&r, &g, &b, h, 1, 1);
						if (r == 1)  attrib  = 0x1;
						if (g == 1)  attrib |= 0x2;
						if (b == 1)  attrib |= 0x4;
						if (v > 0.6) attrib |= 0x8;
					}
					else
					{ // gray
						     if (v < 0.33) attrib = 0x8;
						else if (v < 0.90) attrib = 0x7;
						else			   attrib = 0xF;
					}

					printData.AppendFormat("\033[%um",((attrib & 0x8) ? 90 : 30) + (attrib & 0x7));
				}
				else printData.AppendFormat("\033[38;2;%u;%u;%um",color.r,color.g,color.b);
			}
		}
		else if (*srcp != 0x1c && *srcp != 0x1d && *srcp != 0x1e && *srcp != 0x1f)
		{
			printData += *srcp++;
		}
		else
		{
			if (srcp[1] != 0) srcp += 2;
			else break;
		}
	}

	if (StartWindow) CleanProgressBar();
	fputs(printData.GetChars(),stdout);
	if (terminal) fputs("\033[0m",stdout);
	fflush(stdout);
	if (StartWindow) RedrawProgressBar(ProgressBarCurPos,ProgressBarMaxPos);
}

bool HoldingQueryKey(const char* key)
{
	int code = 0;

	if (!stricmp(key, "shift"))
		code = SDL_SCANCODE_LSHIFT;
	else if (!stricmp(key, "control") || !stricmp(key, "ctrl"))
		code = SDL_SCANCODE_LCTRL;

	if (!code) return false;

	auto window = SDL_CreateWindow(
		"HoldingQueryKey",
		SDL_WINDOWPOS_UNDEFINED,
		SDL_WINDOWPOS_UNDEFINED,
		1, 1,
		SDL_WINDOW_HIDDEN
	);

	if (!window) return false;

	SDL_PumpEvents();

	auto keys = SDL_GetKeyboardState(nullptr);
	bool state = (code == SDL_SCANCODE_LCTRL && (keys[SDL_SCANCODE_LCTRL] || keys[SDL_SCANCODE_RCTRL]))
		|| (code == SDL_SCANCODE_LSHIFT && (keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT]));

	SDL_DestroyWindow(window);

	return state;
}

bool I_PickIWad (bool showwin, FStartupSelectionInfo& info)
{
	if (!showwin)
	{
		return true;
	}

	return Starter::ExecModal(info);
}

void I_PutInClipboard (const char *str)
{
	SDL_SetClipboardText(str);
}

FString I_GetFromClipboard (bool use_primary_selection)
{
	if(char *ret = SDL_GetClipboardText())
	{
		FString text(ret);
		SDL_free(ret);
		return text;
	}
	return "";
}

FString I_GetCWD()
{
	char* curdir = getcwd(NULL,0);
	if (!curdir)
	{
		return "";
	}
	FString ret(curdir);
	free(curdir);
	return ret;
}

bool I_ChDir(const char* path)
{
	return chdir(path) == 0;
}

// Return a random seed, preferably one with lots of entropy.
unsigned int I_MakeRNGSeed()
{
	unsigned int seed;
	int file;

	// Try reading from /dev/urandom first, then /dev/random, then
	// if all else fails, use a crappy seed from time().
	seed = time(NULL);
	file = open("/dev/urandom", O_RDONLY);
	if (file < 0)
	{
		file = open("/dev/random", O_RDONLY);
	}
	if (file >= 0)
	{
		read(file, &seed, sizeof(seed));
		close(file);
	}
	return seed;
}

void I_OpenShellFolder(const char* infolder)
{
	char* curdir = getcwd(NULL,0);

	if (!chdir(infolder))
	{
		if (longsavemessages)
			Printf("Opening folder: %s\n", infolder);

#ifdef __HAIKU__
		std::system("open .");
#else
		std::system("xdg-open .");
#endif

		chdir(curdir);
	}
	else
	{
		if (longsavemessages)
			Printf("Unable to open directory '%s\n", infolder);
		else
			Printf("Unable to open requested directory\n");
	}
	free(curdir);
}
