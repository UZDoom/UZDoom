/*
** i_crash.cpp
**
** Gathers exception information, minidump, and stacktrace
**
**---------------------------------------------------------------------------
**
** Copyright 2002-2016 Marisa Heit
** Copyright 2006-2016 Christoph Oelckers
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

#pragma warning(disable:4996)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable:4091)
#endif
#include <dbghelp.h>
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#include "basics.h"
#include "cmdlib.h"
#include "i_mainwindow.h"
#include "launcher/errorwindow.h"
#include "version.h"
#include "zstring.h"

#ifdef __GNUC__
#define CRASH_TRY(code) do { code; } while (0)
#else
#define CRASH_TRY(code) __try { code; } __except (EXCEPTION_EXECUTE_HANDLER) {}
#endif

extern FString progdir;

struct ModuleEntry { uintptr_t Base, End; char Name[128]; };

EXCEPTION_POINTERS CrashPointers;

static WCHAR CachedSessionDir[4096], CachedExePath[4096], CachedTempDir[MAX_PATH];

static bool CrashCollected, TargetIsTemp, WroteMiniDump, WroteReport;
static HANDLE DbgProcess, DbgThread;
static DWORD DbgProcessID, DbgThreadID, CrashCode, PendingCustomSize;
static PVOID CrashAddress;
static const char* PendingCustomInfo;
static WCHAR TargetDir[4096], PathBuf[4200], CmdLineBuf[8400];
static char CrashSummary[512], FileBuf[4096];
static ModuleEntry Modules[512];
static size_t ModuleCount;

static void WriteFileAll (HANDLE f, const void* data, size_t size)
{
	size_t off = 0;
	while (off < size)
	{
		DWORD wrote = 0;
		const DWORD chunk = static_cast<DWORD>(size - off > 65536 ? 65536 : size - off);
		if (!WriteFile(f, static_cast<const uint8_t*>(data) + off, chunk, &wrote, NULL) || wrote == 0) break;
		off += wrote;
	}
}

static void WriteRawBytesToPath (const WCHAR* path, const void* data, size_t size)
{
	if (!path || !path[0] || !data || size == 0) return;
	HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return;
	WriteFileAll(f, data, size);
	FlushFileBuffers(f);
	CloseHandle(f);
}

struct CrashFileWriter
{
	HANDLE File;
	size_t Pos;

	bool Open (const WCHAR* path)
	{
		Pos = 0;
		File = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
		return File != INVALID_HANDLE_VALUE;
	}
	void Flush ()
	{
		if (File != INVALID_HANDLE_VALUE && Pos > 0) { WriteFileAll(File, FileBuf, Pos); Pos = 0; }
	}
	void Write (const char* data, size_t len)
	{
		if (File == INVALID_HANDLE_VALUE || !data) return;
		while (len > 0)
		{
			const size_t n = (len < sizeof(FileBuf) - Pos) ? len : (sizeof(FileBuf) - Pos);
			if (n > 0) { memcpy(FileBuf + Pos, data, n); Pos += n; data += n; len -= n; }
			if (Pos == sizeof(FileBuf)) Flush();
		}
	}
	void WriteStr (const char* s) { if (s) Write(s, strlen(s)); }
	void Printf (const char* fmt, ...)
	{
		char tmp[1024];
		va_list args;
		va_start(args, fmt);
		const int len = myvsnprintf(tmp, sizeof(tmp), fmt, args);
		va_end(args);
		if (len > 0) Write(tmp, static_cast<size_t>(len) < sizeof(tmp) ? static_cast<size_t>(len) : sizeof(tmp) - 1);
	}
	void Close ()
	{
		if (File != INVALID_HANDLE_VALUE) { Flush(); FlushFileBuffers(File); CloseHandle(File); File = INVALID_HANDLE_VALUE; }
	}
};

static bool SafeReadMemory (const void* base, void* buf, size_t len)
{
#ifdef __GNUC__
	if (IsBadReadPtr(base, len)) return false;
	memcpy(buf, base, len);
	return true;
#else
	__try { memcpy(buf, base, len); return true; }
	__except (EXCEPTION_EXECUTE_HANDLER) { return false; }
#endif
}

static const WCHAR* MakeTargetPath (const WCHAR* leaf)
{
	_snwprintf(PathBuf, countof(PathBuf), L"%ls\\%ls", TargetDir, leaf);
	PathBuf[countof(PathBuf) - 1] = L'\0';
	return PathBuf;
}

static void InitTargetDir ()
{
	TargetDir[0] = L'\0';
	TargetIsTemp = (CachedSessionDir[0] == L'\0');
	if (!TargetIsTemp)
	{
		wcsncpy(TargetDir, CachedSessionDir, countof(TargetDir) - 1);
		TargetDir[countof(TargetDir) - 1] = L'\0';
	}
	else
	{
		const WCHAR* tmp = CachedTempDir[0] ? CachedTempDir : L".";
		size_t tlen = wcslen(tmp);
		const bool hasSep = (tlen > 0 && (tmp[tlen - 1] == L'\\' || tmp[tlen - 1] == L'/'));
		_snwprintf(TargetDir, countof(TargetDir), hasSep ? L"%lsuzdoom_crash_%lu_%lu" : L"%ls\\uzdoom_crash_%lu_%lu",
			tmp, DbgProcessID, GetTickCount());
		TargetDir[countof(TargetDir) - 1] = L'\0';
	}
	CreateDirectoryW(TargetDir, NULL);
}

static const char* ExceptionCodeName (DWORD code)
{
	switch (code)
	{
	case EXCEPTION_ACCESS_VIOLATION:         return "Access Violation";
	case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:    return "Array Bounds Exceeded";
	case EXCEPTION_BREAKPOINT:               return "Breakpoint";
	case EXCEPTION_DATATYPE_MISALIGNMENT:    return "Data Type Misalignment";
	case EXCEPTION_FLT_DENORMAL_OPERAND:     return "Float: Denormal Operand";
	case EXCEPTION_FLT_DIVIDE_BY_ZERO:       return "Float: Divide By Zero";
	case EXCEPTION_FLT_INEXACT_RESULT:       return "Float: Inexact Result";
	case EXCEPTION_FLT_INVALID_OPERATION:    return "Float: Invalid Operation";
	case EXCEPTION_FLT_OVERFLOW:             return "Float: Overflow";
	case EXCEPTION_FLT_STACK_CHECK:          return "Float: Stack Check";
	case EXCEPTION_FLT_UNDERFLOW:            return "Float: Underflow";
	case EXCEPTION_ILLEGAL_INSTRUCTION:      return "Illegal Instruction";
	case EXCEPTION_IN_PAGE_ERROR:            return "In Page Error";
	case EXCEPTION_INT_DIVIDE_BY_ZERO:       return "Integer Divide By Zero";
	case EXCEPTION_INT_OVERFLOW:             return "Integer Overflow";
	case EXCEPTION_INVALID_DISPOSITION:      return "Invalid Disposition";
	case EXCEPTION_NONCONTINUABLE_EXCEPTION: return "Noncontinuable Exception";
	case EXCEPTION_PRIV_INSTRUCTION:         return "Privileged Instruction";
	case EXCEPTION_SINGLE_STEP:              return "Single Step";
	case EXCEPTION_STACK_OVERFLOW:           return "Stack Overflow";
	default:                                 return nullptr;
	}
}

static const ModuleEntry* FindModule (uintptr_t addr)
{
	for (size_t i = 0; i < ModuleCount; ++i)
		if (addr >= Modules[i].Base && addr < Modules[i].End) return &Modules[i];
	return nullptr;
}

static const char* ShortSourcePath (const char* path)
{
	if (!path) return "";
	if (const char* p = strstr(path, "\\src\\")) return p + 1;
	if (const char* p = strstr(path, "/src/")) return p + 1;
	const char* s1 = strrchr(path, '\\');
	const char* s2 = strrchr(path, '/');
	const char* slash = (s2 && (!s1 || s2 > s1)) ? s2 : s1;
	return slash ? slash + 1 : path;
}

static void CollectToolHelp ()
{
	ModuleCount = 0;
	HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE, 0);
	if (snap == INVALID_HANDLE_VALUE) return;

	MODULEENTRY32W me{ sizeof(me) };
	if (Module32FirstW(snap, &me))
	{
		do
		{
			if (ModuleCount >= countof(Modules)) break;
			ModuleEntry& dst = Modules[ModuleCount++];
			dst.Base = reinterpret_cast<uintptr_t>(me.modBaseAddr);
			dst.End = dst.Base + me.modBaseSize;
			if (WideCharToMultiByte(CP_UTF8, 0, me.szModule, -1, dst.Name, sizeof(dst.Name), NULL, NULL) <= 0)
				dst.Name[0] = '\0';
			else
				dst.Name[sizeof(dst.Name) - 1] = '\0';
		} while (Module32NextW(snap, &me));
	}
	CloseHandle(snap);
}

static void WriteCallStack (CrashFileWriter& out, const CONTEXT& origCtx)
{
	out.WriteStr("* Backtrace\r\n");

	SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
	const bool symReady = (SymInitialize(DbgProcess, NULL, TRUE) == TRUE);

	CONTEXT ctx = origCtx;
	STACKFRAME64 sf{};
#if defined(_M_X64) || defined(__x86_64__)
	const DWORD machine = IMAGE_FILE_MACHINE_AMD64;
	sf.AddrPC.Offset = ctx.Rip; sf.AddrFrame.Offset = ctx.Rbp; sf.AddrStack.Offset = ctx.Rsp;
#elif defined(_M_ARM64) || defined(__aarch64__)
	const DWORD machine = IMAGE_FILE_MACHINE_ARM64;
	sf.AddrPC.Offset = ctx.Pc; sf.AddrFrame.Offset = ctx.Fp; sf.AddrStack.Offset = ctx.Sp;
#elif defined(_M_IX86) || defined(__i386__)
	const DWORD machine = IMAGE_FILE_MACHINE_I386;
	sf.AddrPC.Offset = ctx.Eip; sf.AddrFrame.Offset = ctx.Ebp; sf.AddrStack.Offset = ctx.Esp;
#else
	const DWORD machine = 0;
#endif
	sf.AddrPC.Mode = sf.AddrFrame.Mode = sf.AddrStack.Mode = AddrModeFlat;

	alignas(SYMBOL_INFO) char symBuf[sizeof(SYMBOL_INFO) + 256];
	auto* sym = reinterpret_cast<SYMBOL_INFO*>(symBuf);

	for (int frame = 0; machine != 0 && frame < 64; ++frame)
	{
		if (!StackWalk64(machine, DbgProcess, DbgThread, &sf, &ctx, NULL,
			SymFunctionTableAccess64, SymGetModuleBase64, NULL) || sf.AddrPC.Offset == 0)
			break;

		const uintptr_t pc = static_cast<uintptr_t>(sf.AddrPC.Offset);
		const ModuleEntry* mod = FindModule(pc);
		const char* modName = (mod && mod->Name[0]) ? mod->Name : "<unknown>";

		DWORD64 disp = 0;
		memset(symBuf, 0, sizeof(symBuf));
		sym->SizeOfStruct = sizeof(SYMBOL_INFO);
		sym->MaxNameLen = 255;

		if (symReady && SymFromAddr(DbgProcess, sf.AddrPC.Offset, &disp, sym))
		{
			IMAGEHLP_LINE64 line{ sizeof(line) };
			DWORD lineDisp = 0;
			if (SymGetLineFromAddr64(DbgProcess, sf.AddrPC.Offset, &lineDisp, &line))
				out.Printf("  #%02d %p  %s!%s + 0x%llx  [%s:%lu]\r\n", frame, reinterpret_cast<void*>(pc),
					modName, sym->Name, static_cast<unsigned long long>(disp), ShortSourcePath(line.FileName), line.LineNumber);
			else
				out.Printf("  #%02d %p  %s!%s + 0x%llx\r\n", frame, reinterpret_cast<void*>(pc),
					modName, sym->Name, static_cast<unsigned long long>(disp));
		}
		else if (mod)
			out.Printf("  #%02d %p  %s+0x%llx\r\n", frame, reinterpret_cast<void*>(pc), modName, static_cast<unsigned long long>(pc - mod->Base));
		else
			out.Printf("  #%02d %p\r\n", frame, reinterpret_cast<void*>(pc));
	}

	if (symReady) SymCleanup(DbgProcess);
}

static void WriteMiniDumpFile ()
{
	if (!TargetDir[0]) return;
	const WCHAR* path = MakeTargetPath(L"minidump.mdmp");
	HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return;

	MINIDUMP_EXCEPTION_INFORMATION ex = { DbgThreadID, &CrashPointers, FALSE };
	const BOOL ok = MiniDumpWriteDump(DbgProcess, DbgProcessID, f, MiniDumpNormal, &ex, NULL, NULL);
	FlushFileBuffers(f);
	CloseHandle(f);
	if (ok) WroteMiniDump = true;
	else DeleteFileW(path);
}

static void WriteLocalInfoFile ()
{
	if (!TargetDir[0] || !PendingCustomInfo || PendingCustomSize == 0) return;
	HANDLE f = CreateFileW(MakeTargetPath(L"local.txt"), GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return;

	char buf[512];
	const char* src = PendingCustomInfo;
	for (DWORD rem = PendingCustomSize; rem > 0;)
	{
		const DWORD chunk = rem > sizeof(buf) ? static_cast<DWORD>(sizeof(buf)) : rem;
		if (!SafeReadMemory(src, buf, chunk))
		{
			char err[96];
			const int n = mysnprintf(err, sizeof(err), "Failed reading remaining %lu bytes\r\n", rem);
			if (n > 0) WriteFileAll(f, err, static_cast<size_t>(n));
			break;
		}
		WriteFileAll(f, buf, chunk);
		src += chunk;
		rem -= chunk;
	}
	FlushFileBuffers(f);
	CloseHandle(f);
}

static void AppendSummaryf (size_t& pos, const char* fmt, ...)
{
	if (pos + 1 >= sizeof(CrashSummary)) return;
	va_list args;
	va_start(args, fmt);
	const int n = myvsnprintf(CrashSummary + pos, sizeof(CrashSummary) - pos, fmt, args);
	va_end(args);
	if (n > 0) pos += static_cast<size_t>(n) < (sizeof(CrashSummary) - 1 - pos) ? static_cast<size_t>(n) : (sizeof(CrashSummary) - 1 - pos);
}

static void BuildAndWriteTextReport ()
{
	if (!TargetDir[0] || !CrashPointers.ExceptionRecord) return;
	CollectToolHelp();

	const EXCEPTION_RECORD* rec = CrashPointers.ExceptionRecord;
	size_t sumPos = 0;
	CrashSummary[0] = '\0';
	AppendSummaryf(sumPos, "Code: %08lX", rec->ExceptionCode);
	if (const char* exName = ExceptionCodeName(rec->ExceptionCode))
	{
		AppendSummaryf(sumPos, " (%s", exName);
		if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
			AppendSummaryf(sumPos, " - tried to %s address %p",
				rec->ExceptionInformation[0] ? "write" : "read", reinterpret_cast<void*>(rec->ExceptionInformation[1]));
		AppendSummaryf(sumPos, ")");
	}
	const uintptr_t crashPc = reinterpret_cast<uintptr_t>(rec->ExceptionAddress);
	if (const ModuleEntry* faultMod = FindModule(crashPc))
		AppendSummaryf(sumPos, "\r\nAddress: %p (%s+0x%llx)", rec->ExceptionAddress,
			faultMod->Name, static_cast<unsigned long long>(crashPc - faultMod->Base));
	else
		AppendSummaryf(sumPos, "\r\nAddress: %p", rec->ExceptionAddress);

	if (TargetIsTemp && CrashSummary[0])
		WriteRawBytesToPath(MakeTargetPath(L"summary.txt"), CrashSummary, strlen(CrashSummary));

	CrashFileWriter out{};
	if (!out.Open(MakeTargetPath(L"report.txt"))) return;

	OSVERSIONINFOA ver{ sizeof(ver) };
	GetVersionExA(&ver);
	out.Printf("*** Fatal Error ***\r\n%s\r\n", CrashSummary);
	if (rec->ExceptionFlags != 0)
		out.Printf("Flags: %08lX\r\n", rec->ExceptionFlags);
	out.Printf("\r\nSystem: Windows NT %lu.%lu Build %lu\r\n\r\n",
		ver.dwMajorVersion, ver.dwMinorVersion, ver.dwBuildNumber);
	out.Flush();
	WroteReport = true;

	if (const CONTEXT* c = CrashPointers.ContextRecord)
	{
#ifndef __GNUC__
		__try { WriteCallStack(out, *c); }
		__except (EXCEPTION_EXECUTE_HANDLER) { out.WriteStr("  <stackwalk aborted due to secondary fault>\r\n"); }
#else
		WriteCallStack(out, *c);
#endif
		out.WriteStr("\r\n* Registers\r\n");
#if defined(_M_X64) || defined(__x86_64__)
		out.Printf(
			"  RIP=%016llx  RSP=%016llx  RBP=%016llx\r\n"
			"  RAX=%016llx  RBX=%016llx  RCX=%016llx\r\n"
			"  RDX=%016llx  RSI=%016llx  RDI=%016llx\r\n"
			"   R8=%016llx   R9=%016llx  R10=%016llx\r\n"
			"  R11=%016llx  R12=%016llx  R13=%016llx\r\n"
			"  R14=%016llx  R15=%016llx\r\n",
			c->Rip, c->Rsp, c->Rbp, c->Rax, c->Rbx, c->Rcx, c->Rdx, c->Rsi, c->Rdi,
			c->R8, c->R9, c->R10, c->R11, c->R12, c->R13, c->R14, c->R15);
#elif defined(_M_ARM64) || defined(__aarch64__)
		out.Printf("   PC=%016llx   SP=%016llx   LR=%016llx\r\n   FP=%016llx CPSR=%08lx\r\n",
			c->Pc, c->Sp, c->Lr, c->Fp, c->Cpsr);
		for (int i = 0; i < 29; ++i)
			out.Printf("  %sX%d=%016llx%s", i < 10 ? " " : "", i, c->X[i], (i % 3 == 2 || i == 28) ? "\r\n" : "");
#elif defined(_M_IX86) || defined(__i386__)
		out.Printf(
			"  EIP=%08lx  ESP=%08lx  EBP=%08lx\r\n"
			"  EAX=%08lx  EBX=%08lx  ECX=%08lx  EDX=%08lx  ESI=%08lx  EDI=%08lx\r\n",
			c->Eip, c->Esp, c->Ebp, c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi);
#endif
	}

	out.Close();
}

static void WriteGameLogFile ()
{
	if (!TargetDir[0]) return;
	const WCHAR* path = MakeTargetPath(L"game.log");
	if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) return;

	HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
	if (f == INVALID_HANDLE_VALUE) return;
	mainwindow.GetLog([f](const void* data, uint32_t size, uint32_t& written) -> bool
	{
		DWORD tmp = 0;
		const BOOL ok = WriteFile(f, data, size, &tmp, NULL);
		written = tmp;
		return ok == TRUE;
	});
	FlushFileBuffers(f);
	CloseHandle(f);
}

static void CollectCrashInternal ()
{
	InitTargetDir();
	CRASH_TRY(WriteMiniDumpFile());
	CRASH_TRY(WriteLocalInfoFile());
	CRASH_TRY(BuildAndWriteTextReport());
	CRASH_TRY(WriteGameLogFile());
}

static DWORD WINAPI CollectCrashThreadProc (LPVOID) { CollectCrashInternal(); return 0; }

void InitCrashHandler ()
{
	DWORD len = GetEnvironmentVariableW(L"UZDOOM_SESSION_LOG_DIR", CachedSessionDir, countof(CachedSessionDir));
	if (len == 0 || len >= countof(CachedSessionDir)) CachedSessionDir[0] = L'\0';
	else while (len > 0 && (CachedSessionDir[len - 1] == L'\\' || CachedSessionDir[len - 1] == L'/')) CachedSessionDir[--len] = L'\0';

	const DWORD exeLen = GetModuleFileNameW(NULL, CachedExePath, countof(CachedExePath));
	if (exeLen == 0 || exeLen >= countof(CachedExePath)) CachedExePath[0] = L'\0';

	const DWORD tmpLen = GetTempPathW(countof(CachedTempDir), CachedTempDir);
	if (tmpLen == 0 || tmpLen >= countof(CachedTempDir)) wcscpy(CachedTempDir, L".\\");
}

void CreateCrashLog (const char* custominfo, DWORD customsize)
{
	if (CrashCollected) return;
	CrashCollected = true;

	DbgThreadID = GetCurrentThreadId();
	DbgProcessID = GetCurrentProcessId();
	DbgProcess = GetCurrentProcess();
	CrashCode = CrashPointers.ExceptionRecord ? CrashPointers.ExceptionRecord->ExceptionCode : 0;
	CrashAddress = CrashPointers.ExceptionRecord ? CrashPointers.ExceptionRecord->ExceptionAddress : nullptr;
	PendingCustomInfo = custominfo;
	PendingCustomSize = customsize;

	if (CrashCode == EXCEPTION_STACK_OVERFLOW)
	{
		HANDLE dupThread = NULL;
		DbgThread = DuplicateHandle(DbgProcess, GetCurrentThread(), DbgProcess, &dupThread, 0, FALSE, DUPLICATE_SAME_ACCESS)
			? dupThread : GetCurrentThread();
		if (HANDLE worker = CreateThread(NULL, 0, CollectCrashThreadProc, NULL, 0, NULL))
		{
			WaitForSingleObject(worker, 30000);
			CloseHandle(worker);
		}
		if (dupThread) CloseHandle(dupThread);
		DbgThread = NULL;
	}
	else
	{
		DbgThread = GetCurrentThread();
		CollectCrashInternal();
		DbgThread = NULL;
	}
}

void DisplayCrashLog ()
{
	if (!TargetIsTemp)
	{
		if (!WroteReport && TargetDir[0])
		{
			char fallback[256];
			const int n = mysnprintf(fallback, sizeof(fallback),
				GAMENAME " crashed without detailed diagnostics.\r\n\r\nCode: %08lX\r\nAddress: %p\r\n", CrashCode, CrashAddress);
			if (n > 0) WriteRawBytesToPath(MakeTargetPath(L"report.txt"), fallback, static_cast<size_t>(n));
		}
		return;
	}

	if (TargetDir[0] && CachedExePath[0] && (WroteReport || WroteMiniDump))
	{
		_snwprintf(CmdLineBuf, countof(CmdLineBuf), L"\"%ls\" --win32-crash-report \"%ls\"", CachedExePath, TargetDir);
		CmdLineBuf[countof(CmdLineBuf) - 1] = L'\0';
		STARTUPINFOW si{ sizeof(si) };
		PROCESS_INFORMATION pi{};
		if (CreateProcessW(CachedExePath, CmdLineBuf, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
		{
			CloseHandle(pi.hThread);
			CloseHandle(pi.hProcess);
			return;
		}
	}

	char msg[256];
	mysnprintf(msg, countof(msg), GAMENAME " crashed without detailed diagnostics.\n\nCode=%08lX\nAddr=%p", CrashCode, CrashAddress);
	MessageBoxA(NULL, msg, GAMENAME " Very Fatal Error", MB_OK | MB_ICONSTOP);
}

void RunCrashReportViewer (const wchar_t* reportDir)
{
	if (!reportDir || !reportDir[0]) return;

	WCHAR progbuff[1024];
	const DWORD len = GetModuleFileNameW(NULL, progbuff, countof(progbuff));
	if (len > 0 && len < countof(progbuff))
	{
		if (WCHAR* lastsep = wcsrchr(progbuff, L'\\')) lastsep[1] = L'\0';
		progdir = progbuff;
		FixPathSeperator(progdir);
	}

	ErrorWindow::ExecFromReportDir(QString::fromWCharArray(reportDir));
}
