/*
** crashcatcher.c
**
**
**
**---------------------------------------------------------------------------
**
** Copyright 2009-2016 Christoph Oelckers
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

#if defined(__linux__) && !defined(_GNU_SOURCE)
#define _GNU_SOURCE
#endif
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <sys/param.h>
#include <string.h>
#include <errno.h>
#include <signal.h>
#include <limits.h>
#if defined(__GLIBC__)
#include <execinfo.h>
#endif

#ifdef __linux__
#include <ucontext.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#ifndef PR_SET_PTRACER
#define PR_SET_PTRACER 0x59616d61
#endif
#elif defined (__APPLE__) || defined (BSD)
#include <signal.h>
#endif

int I_FileAvailable(const char* filename);
const char* I_GetCrashConsoleLog(size_t *out_len);
void I_ShowCrashReportWindow(const char *summary, const char *report_path, size_t report_len, const char *local_info, const char *game_log);

#define MAX_CRASH_GAME_LOG_BYTES 131072


static const char crash_switch[] = "--cc-handle-crash";

static const char fatal_err[] = "\n\n*** Fatal Error ***\n";
static const char pipe_err[] = "!!! Failed to create pipe\n";
static const char fork_err[] = "!!! Failed to fork debug process\n";
static const char exec_err[] = "!!! Failed to exec debug process\n";

static char argv0[PATH_MAX];

static char altstack[131072];


static struct {
	int signum;
	pid_t pid;
#ifdef __linux__
	pid_t tid;
#endif
	int has_siginfo;
	siginfo_t siginfo;
#ifdef __linux__
	int has_ucontext;
	ucontext_t ucontext;
#endif
	char buf[16384];
#if defined(__GLIBC__)
	char bt_buf[8192];
#endif
	size_t log_len;
} crash_info;


static const struct {
	const char *name;
	int signum;
} signals[] = {
	{ "Segmentation fault", SIGSEGV },
	{ "Illegal instruction", SIGILL },
	{ "FPU exception", SIGFPE },
	{ "System BUS error", SIGBUS },
	{ NULL, 0 }
};

static const struct {
	int code;
	const char *name;
} sigill_codes[] = {
#ifndef __FreeBSD__
	{ ILL_ILLOPC, "Illegal opcode" },
	{ ILL_ILLOPN, "Illegal operand" },
	{ ILL_ILLADR, "Illegal addressing mode" },
	{ ILL_ILLTRP, "Illegal trap" },
	{ ILL_PRVOPC, "Privileged opcode" },
	{ ILL_PRVREG, "Privileged register" },
	{ ILL_COPROC, "Coprocessor error" },
	{ ILL_BADSTK, "Internal stack error" },
#endif
	{ 0, NULL }
};

static const struct {
	int code;
	const char *name;
} sigfpe_codes[] = {
	{ FPE_INTDIV, "Integer divide by zero" },
	{ FPE_INTOVF, "Integer overflow" },
	{ FPE_FLTDIV, "Floating point divide by zero" },
	{ FPE_FLTOVF, "Floating point overflow" },
	{ FPE_FLTUND, "Floating point underflow" },
	{ FPE_FLTRES, "Floating point inexact result" },
	{ FPE_FLTINV, "Floating point invalid operation" },
	{ FPE_FLTSUB, "Subscript out of range" },
	{ 0, NULL }
};

static const struct {
	int code;
	const char *name;
} sigsegv_codes[] = {
#ifndef __FreeBSD__
	{ SEGV_MAPERR, "Address not mapped to object" },
	{ SEGV_ACCERR, "Invalid permissions for mapped object" },
#endif
	{ 0, NULL }
};

static const struct {
	int code;
	const char *name;
} sigbus_codes[] = {
#ifndef __FreeBSD__
	{ BUS_ADRALN, "Invalid address alignment" },
	{ BUS_ADRERR, "Non-existent physical address" },
	{ BUS_OBJERR, "Object specific hardware error" },
#endif
	{ 0, NULL }
};

static int (*cc_user_info)(char*, char*);
static int cc_handled_by_launcher = 0;


static int print_ucontext_registers(void)
{
#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))
	if (!crash_info.has_ucontext)
		return 0;

	printf("\n* Registers\n");
#if defined(__x86_64__)
	const greg_t *r = crash_info.ucontext.uc_mcontext.gregs;
	printf("  RIP=%016llx  RSP=%016llx  RBP=%016llx\n"
	       "  RAX=%016llx  RBX=%016llx  RCX=%016llx\n"
	       "  RDX=%016llx  RSI=%016llx  RDI=%016llx\n"
	       "   R8=%016llx   R9=%016llx  R10=%016llx\n"
	       "  R11=%016llx  R12=%016llx  R13=%016llx\n"
	       "  R14=%016llx  R15=%016llx  EFL=%016llx\n",
	       (unsigned long long)r[REG_RIP], (unsigned long long)r[REG_RSP], (unsigned long long)r[REG_RBP],
	       (unsigned long long)r[REG_RAX], (unsigned long long)r[REG_RBX], (unsigned long long)r[REG_RCX],
	       (unsigned long long)r[REG_RDX], (unsigned long long)r[REG_RSI], (unsigned long long)r[REG_RDI],
	       (unsigned long long)r[REG_R8],  (unsigned long long)r[REG_R9],  (unsigned long long)r[REG_R10],
	       (unsigned long long)r[REG_R11], (unsigned long long)r[REG_R12], (unsigned long long)r[REG_R13],
	       (unsigned long long)r[REG_R14], (unsigned long long)r[REG_R15], (unsigned long long)r[REG_EFL]);
#elif defined(__aarch64__)
	const mcontext_t *mc = &crash_info.ucontext.uc_mcontext;
	int i;
	printf("   PC=%016llx   SP=%016llx PSTATE=%016llx\n",
	       (unsigned long long)mc->pc, (unsigned long long)mc->sp, (unsigned long long)mc->pstate);
	for(i = 0; i < 31; ++i)
		printf("  %sX%d=%016llx%s", i < 10 ? " " : "", i, (unsigned long long)mc->regs[i],
		       (i % 3 == 2 || i == 30) ? "\n" : "");
#endif
	return 1;
#else
	return 0;
#endif
}

static void write_crashing_thread_backtrace(const char *bt, size_t bt_len)
{
	const char *end = bt + bt_len;
	const char *first_thread = NULL;
	const char *p = bt;

	while (p < end)
	{
		if ((p == bt || p[-1] == '\n') && (size_t)(end - p) >= 7 && strncmp(p, "Thread ", 7) == 0)
		{
			first_thread = p;
			break;
		}
		p++;
	}

	if (!first_thread)
	{
		fwrite(bt, 1, bt_len, stdout);
		return;
	}

	char tid_pat[32] = "";
	size_t pat_len = 0;
#ifdef __linux__
	if (crash_info.tid > 0)
	{
		snprintf(tid_pat, sizeof(tid_pat), "LWP %d", (int)crash_info.tid);
		pat_len = strlen(tid_pat);
	}
#endif

	const char *best_start = NULL, *best_end = NULL;
	const char *fallback_start = NULL, *fallback_end = NULL;
	p = first_thread;
	while (p < end)
	{
		const char *blk_start = p;
		const char *blk_end = end;
		const char *q = p + 7;
		while (q < end)
		{
			if (q[-1] == '\n' && (size_t)(end - q) >= 7 && strncmp(q, "Thread ", 7) == 0)
			{
				blk_end = q;
				break;
			}
			q++;
		}

		const char *hdr_nl = (const char *)memchr(blk_start, '\n', (size_t)(blk_end - blk_start));
		size_t hdr_len = hdr_nl ? (size_t)(hdr_nl - blk_start) : (size_t)(blk_end - blk_start);
		if (pat_len > 0 && hdr_len >= pat_len)
		{
			for (size_t i = 0; i + pat_len <= hdr_len; ++i)
			{
				if (memcmp(blk_start + i, tid_pat, pat_len) == 0)
				{
					char next = (i + pat_len < hdr_len) ? blk_start[i + pat_len] : '\0';
					if (!(next >= '0' && next <= '9'))
					{
						best_start = blk_start;
						best_end = blk_end;
						break;
					}
				}
			}
		}

		if (!fallback_start)
		{
			size_t blk_len = (size_t)(blk_end - blk_start);
			char *tmp = (char *)malloc(blk_len + 1);
			if (tmp)
			{
				memcpy(tmp, blk_start, blk_len);
				tmp[blk_len] = '\0';
				if (strstr(tmp, "<signal handler called>") || strstr(tmp, "crash_catcher"))
				{
					fallback_start = blk_start;
					fallback_end = blk_end;
				}
				free(tmp);
			}
		}

		if (best_start)
			break;
		p = blk_end;
	}

	const char *chosen_start = best_start ? best_start : fallback_start;
	const char *chosen_end = best_start ? best_end : fallback_end;
	if (chosen_start)
	{
		while (chosen_end > chosen_start + 1 && chosen_end[-1] == '\n' && chosen_end[-2] == '\n')
			--chosen_end;
		fwrite(chosen_start, 1, (size_t)(chosen_end - chosen_start), stdout);
		if (chosen_end > chosen_start && chosen_end[-1] != '\n')
			fputc('\n', stdout);
	}
	else
	{
		fwrite(bt, 1, bt_len, stdout);
	}
}

static int gdb_info(pid_t pid)
{
	char respfile[PATH_MAX];
	char cmd_buf[PATH_MAX + 96];
	const char *tmpdir = getenv("TMPDIR");
	FILE *f;
	int fd = -1;
	int ok = 0;
	int has_ucontext_regs = 0;

#if defined(__linux__) && (defined(__x86_64__) || defined(__aarch64__))
	has_ucontext_regs = crash_info.has_ucontext;
#endif

	// Create a temp file in a writable temp directory to put gdb commands into
	if (tmpdir && tmpdir[0])
	{
		snprintf(respfile, sizeof(respfile), "%s/uzdoom-gdb-respfile-XXXXXX", tmpdir);
		fd = mkstemp(respfile);
	}
	if (fd < 0)
	{
		snprintf(respfile, sizeof(respfile), "/tmp/uzdoom-gdb-respfile-XXXXXX");
		fd = mkstemp(respfile);
	}

	if(fd >= 0 && (f=fdopen(fd, "w")) != NULL)
	{
		fprintf(f, "set print thread-events off\n"
		           "attach %d\n"
		           "printf \"* Backtrace\\n\"\n"
		           "thread apply all backtrace\n", pid);
		if (!has_ucontext_regs)
		{
			fprintf(f, "printf \"\\n* Registers\\n\"\n"
			           "info registers\n");
		}
		fprintf(f, "detach\n"
		           "quit\n");
		fclose(f);

		// Run gdb and filter out attach/debuginfod boilerplate before * Backtrace.
		snprintf(cmd_buf, sizeof(cmd_buf), "DEBUGINFOD_URLS='' gdb -n --quiet --batch --command='%s' 2>/dev/null", respfile);
		FILE *pipe = popen(cmd_buf, "r");
		if (pipe)
		{
			char line[1024];
			char *out_buf = NULL;
			size_t out_len = 0, out_cap = 0;
			int capturing = 0;
			int saw_frame = 0;
			int at_line_start = 1;
			int skip_line = 0;

			while (fgets(line, sizeof(line), pipe))
			{
				size_t len = strlen(line);
				if (at_line_start)
				{
					skip_line = 0;
					if (!capturing)
					{
						if (strncmp(line, "* Backtrace", 11) == 0)
							capturing = 1;
						else
							skip_line = 1;
					}
					else
					{
						if (strncmp(line, "[Inferior ", 10) == 0 && strstr(line, "detached") != NULL)
							skip_line = 1;
						else if (line[0] == '#' && line[1] == '0' && (line[2] == ' ' || line[2] == '\t'))
							saw_frame = 1;
					}
				}
				if (capturing && !skip_line)
				{
					if (out_len + len + 1 > out_cap)
					{
						size_t new_cap = out_cap ? out_cap * 2 : 16384;
						while (new_cap < out_len + len + 1) new_cap *= 2;
						char *nb = (char *)realloc(out_buf, new_cap);
						if (!nb) break;
						out_buf = nb;
						out_cap = new_cap;
					}
					memcpy(out_buf + out_len, line, len);
					out_len += len;
					out_buf[out_len] = '\0';
				}
				at_line_start = (len > 0 && line[len - 1] == '\n');
			}

			int status = pclose(pipe);
			ok = (status != -1 && WIFEXITED(status) && WEXITSTATUS(status) == 0 && saw_frame && out_buf);
			if (ok)
			{
				const char *bt_start = strchr(out_buf, '\n');
				if (bt_start)
				{
					bt_start++;
					const char *regs_hdr = strstr(bt_start, "\n* Registers\n");
					size_t bt_len = regs_hdr ? (size_t)(regs_hdr - bt_start + 1) : (out_len - (size_t)(bt_start - out_buf));
					fputs("* Backtrace\n", stdout);
					write_crashing_thread_backtrace(bt_start, bt_len);
					if (has_ucontext_regs)
						print_ucontext_registers();
					else if (regs_hdr)
						fputs(regs_hdr, stdout);
				}
				else
				{
					fwrite(out_buf, 1, out_len, stdout);
					if (has_ucontext_regs)
						print_ucontext_registers();
				}
			}
			free(out_buf);
		}
		/* Clean up */
		remove(respfile);
	}
	else
	{
		/* Error creating temp file */
		if(fd >= 0)
		{
			close(fd);
			remove(respfile);
		}
		printf("!!! Could not create gdb command file\n");
	}
	fflush(stdout);
	return ok;
}

static void sys_info(void)
{
#ifdef __unix__
	system("echo \"System: `uname -a`\"");
	putchar('\n');
	fflush(stdout);
#endif
}


static size_t safe_write(int fd, const void *buf, size_t len)
{
	size_t ret = 0;
	while(ret < len)
	{
		ssize_t rem;
		if((rem=write(fd, (const char*)buf+ret, len-ret)) == -1)
		{
			if(errno == EINTR)
				continue;
			break;
		}
		ret += rem;
	}
	return ret;
}

static void crash_catcher(int signum, siginfo_t *siginfo, void *context)
{
	//ucontext_t *ucontext = (ucontext_t*)context;
	pid_t dbg_pid;
	int fd[2];

	/* Make sure the effective uid is the real uid */
	if(getuid() != geteuid())
	{
		raise(signum);
		return;
	}

	if(!cc_handled_by_launcher)
		safe_write(STDERR_FILENO, fatal_err, sizeof(fatal_err)-1);
	if(pipe(fd) == -1)
	{
		safe_write(STDERR_FILENO, pipe_err, sizeof(pipe_err)-1);
		raise(signum);
		return;
	}

	crash_info.signum = signum;
	crash_info.pid = getpid();
#ifdef __linux__
	crash_info.tid = (pid_t)syscall(SYS_gettid);
#endif
	crash_info.has_siginfo = !!siginfo;
	if(siginfo)
		crash_info.siginfo = *siginfo;
#ifdef __linux__
	crash_info.has_ucontext = !!context;
	if(context)
		crash_info.ucontext = *(const ucontext_t*)context;
#else
	(void)context;
#endif
	crash_info.buf[0] = '\0';
	if(cc_user_info)
		cc_user_info(crash_info.buf, crash_info.buf+sizeof(crash_info.buf));

	const char *log_ptr = NULL;
	size_t log_len = 0;
	if(!cc_handled_by_launcher)
	{
		log_ptr = I_GetCrashConsoleLog(&log_len);
		if(!log_ptr)
			log_len = 0;
		else if(log_len > MAX_CRASH_GAME_LOG_BYTES)
			log_len = MAX_CRASH_GAME_LOG_BYTES;
	}
	crash_info.log_len = log_len;

#if defined(__GLIBC__)
	crash_info.bt_buf[0] = '\0';
	{
		int btp[2];
		if(pipe(btp) == 0)
		{
			void *frames[64];
			int nframes = backtrace(frames, 64);
			fcntl(btp[1], F_SETFL, O_NONBLOCK);
			backtrace_symbols_fd(frames, nframes, btp[1]);
			close(btp[1]);
			ssize_t got = read(btp[0], crash_info.bt_buf, sizeof(crash_info.bt_buf) - 1);
			if(got > 0)
				crash_info.bt_buf[got] = '\0';
			close(btp[0]);
		}
	}
#endif

	/* Fork off to start a crash handler */
	switch((dbg_pid=fork()))
	{
		/* Error */
		case -1:
			safe_write(STDERR_FILENO, fork_err, sizeof(fork_err)-1);
			raise(signum);
			return;

		case 0:
			dup2(fd[0], STDIN_FILENO);
			close(fd[0]);
			close(fd[1]);

			execl(argv0, argv0, crash_switch, NULL);

			safe_write(STDERR_FILENO, exec_err, sizeof(exec_err)-1);
			_exit(1);

		default:
#ifdef __linux__
			prctl(PR_SET_PTRACER, dbg_pid, 0, 0, 0);
#endif
			safe_write(fd[1], &crash_info, sizeof(crash_info));
			if(log_ptr && log_len > 0)
				safe_write(fd[1], log_ptr, log_len);
			close(fd[0]);
			close(fd[1]);

			/* Wait; we'll be killed when gdb is done */
			do {
				int status;
				if(waitpid(dbg_pid, &status, 0) == dbg_pid &&
				   (WIFEXITED(status) || WIFSIGNALED(status)))
				{
					/* The debug process died before it could kill us */
					raise(signum);
					break;
				}
			} while(1);
	}
}

static void write_plain_console_log(FILE *out, const char *log)
{
	if(!out || !log)
		return;
	const unsigned char *p = (const unsigned char *)log;
	while(*p)
	{
		if(*p == 0x1c)
		{
			++p;
			if(*p == '[')
			{
				++p;
				while(*p && *p != ']')
					++p;
				if(*p == ']')
					++p;
			}
			else if(*p)
			{
				++p;
			}
			continue;
		}
		if(*p == 0x1d || *p == 0x1f)
		{
			fputc('-', out);
			++p;
			continue;
		}
		if(*p == 0x1e)
		{
			fputc('=', out);
			++p;
			continue;
		}
		fputc(*p++, out);
	}
}

static void crash_handler(const char *logfile)
{
	const char *sigdesc = "";
	int i;

	if(fread(&crash_info, sizeof(crash_info), 1, stdin) != 1)
	{
		fprintf(stderr, "!!! Failed to retrieve info from crashed process\n");
		exit(1);
	}

	char *game_log = NULL;
	if(crash_info.log_len > 0)
	{
		size_t want = crash_info.log_len;
		if(want > MAX_CRASH_GAME_LOG_BYTES)
			want = MAX_CRASH_GAME_LOG_BYTES;
		game_log = (char *)malloc(want + 1);
		if(game_log)
		{
			size_t got = fread(game_log, 1, want, stdin);
			game_log[got] = '\0';
		}
	}

	/* Get the signal description */
	for(i = 0;signals[i].name;++i)
	{
		if(signals[i].signum == crash_info.signum)
		{
			sigdesc = signals[i].name;
			break;
		}
	}

	if(crash_info.has_siginfo)
	{
		switch(crash_info.signum)
		{
			case SIGSEGV:
				for(i = 0;sigsegv_codes[i].name;++i)
				{
					if(sigsegv_codes[i].code == crash_info.siginfo.si_code)
					{
						sigdesc = sigsegv_codes[i].name;
						break;
					}
				}
				break;

			case SIGFPE:
				for(i = 0;sigfpe_codes[i].name;++i)
				{
					if(sigfpe_codes[i].code == crash_info.siginfo.si_code)
					{
						sigdesc = sigfpe_codes[i].name;
						break;
					}
				}
				break;

			case SIGILL:
				for(i = 0;sigill_codes[i].name;++i)
				{
					if(sigill_codes[i].code == crash_info.siginfo.si_code)
					{
						sigdesc = sigill_codes[i].name;
						break;
					}
				}
				break;

			case SIGBUS:
				for(i = 0;sigbus_codes[i].name;++i)
				{
					if(sigbus_codes[i].code == crash_info.siginfo.si_code)
					{
						sigdesc = sigbus_codes[i].name;
						break;
					}
				}
				break;
		}
	}
	const char *session_dir = getenv("UZDOOM_SESSION_LOG_DIR");
	const int handled_by_launcher = (session_dir && session_dir[0]);
	if(!handled_by_launcher)
	{
		fprintf(stderr, "%s (signal %i)\n", sigdesc, crash_info.signum);
		if(crash_info.has_siginfo)
			fprintf(stderr, "Address: %p\n", crash_info.siginfo.si_addr);
		fputc('\n', stderr);
	}
	char session_report[PATH_MAX];
	char session_local[PATH_MAX];
	const char *target_log = logfile;
	if(handled_by_launcher)
	{
		snprintf(session_report, sizeof(session_report), "%s/report.txt", session_dir);
		snprintf(session_local, sizeof(session_local), "%s/local.txt", session_dir);
		target_log = session_report;
	}

	if(target_log)
	{
		/* Create crash log file and redirect shell output to it */
		if(freopen(target_log, "w", stdout) != stdout)
		{
			fprintf(stderr, "!!! Could not create %s following signal\n", target_log);
			exit(1);
		}
		if(!handled_by_launcher)
		{
			fprintf(stderr, "Generating %s and killing process %d, please wait...\n", target_log, crash_info.pid);
			fflush(stderr);
		}

		printf("*** Fatal Error ***\n"
		       "%s (signal %i)\n", sigdesc, crash_info.signum);
		if(crash_info.has_siginfo)
			printf("Address: %p\n", crash_info.siginfo.si_addr);
		fputc('\n', stdout);
		fflush(stdout);
	}

	sys_info();

	crash_info.buf[sizeof(crash_info.buf)-1] = '\0';
	if(handled_by_launcher && crash_info.buf[0])
	{
		FILE *lf = fopen(session_local, "w");
		if(lf)
		{
			fputs(crash_info.buf, lf);
			fclose(lf);
		}
	}

	if(crash_info.pid > 0)
	{
		const int has_gdb = I_FileAvailable("gdb");
		int gdb_ok = 0;
		if(has_gdb)
		{
			gdb_ok = gdb_info(crash_info.pid);
		}
		if(!gdb_ok)
		{
			printf(has_gdb ? "* Backtrace (fallback)\n" : "* Backtrace (gdb not installed)\n");
#if defined(__GLIBC__)
			crash_info.bt_buf[sizeof(crash_info.bt_buf)-1] = '\0';
			if(crash_info.bt_buf[0])
				printf("%s", crash_info.bt_buf);
			else
				printf("No backtrace frames captured.\n");
#else
			printf("Install gdb to capture a full stacktrace.\n");
#endif
			print_ucontext_registers();
		}
		fflush(stdout);
		kill(crash_info.pid, SIGKILL);
	}

	if(logfile && !handled_by_launcher)
	{
		size_t report_len = 0;
		fflush(stdout);
		{
			long pos = ftell(stdout);
			if(pos > 0)
				report_len = (size_t)pos;
		}

		if(crash_info.buf[0])
		{
			fputs("\n* Local Info\n", stdout);
			fputs(crash_info.buf, stdout);
			if(crash_info.buf[strlen(crash_info.buf) - 1] != '\n')
				fputc('\n', stdout);
		}
		if(game_log && game_log[0])
		{
			fputs("\n* Console Log\n", stdout);
			write_plain_console_log(stdout, game_log);
			if(game_log[strlen(game_log) - 1] != '\n')
				fputc('\n', stdout);
		}
		fflush(stdout);

		char summary[256];
		if(freopen("/dev/null", "w", stdout)) {}
		if(crash_info.has_siginfo)
			snprintf(summary, sizeof(summary), "%s (signal %i)\nAddress: %p", sigdesc, crash_info.signum, crash_info.siginfo.si_addr);
		else
			snprintf(summary, sizeof(summary), "%s (signal %i)", sigdesc, crash_info.signum);
		I_ShowCrashReportWindow(summary, logfile, report_len, crash_info.buf, game_log);
	}
	free(game_log);
	exit(0);
}

int cc_install_handlers(int argc, char **argv, int num_signals, int *signals, const char *logfile, int (*user_info)(char*, char*))
{
	struct sigaction sa;
	stack_t altss;
	int retval;

	if(argc == 2 && strcmp(argv[1], crash_switch) == 0)
		crash_handler(logfile);

	cc_user_info = user_info;
	{
		const char *session_dir = getenv("UZDOOM_SESSION_LOG_DIR");
		cc_handled_by_launcher = (session_dir && session_dir[0]);
	}

	if(argv[0][0] == '/')
		snprintf(argv0, sizeof(argv0), "%s", argv[0]);
	else
	{
		getcwd(argv0, sizeof(argv0));
		retval = strlen(argv0);
		snprintf(argv0+retval, sizeof(argv0)-retval, "/%s", argv[0]);
	}

	/* Set an alternate signal stack so SIGSEGVs caused by stack overflows
	 * still run */
	altss.ss_sp = altstack;
	altss.ss_flags = 0;
	altss.ss_size = sizeof(altstack);
	sigaltstack(&altss, NULL);

	memset(&sa, 0, sizeof(sa));
	sa.sa_sigaction = crash_catcher;
	sa.sa_flags = SA_RESETHAND | SA_NODEFER | SA_SIGINFO | SA_ONSTACK;
	sigemptyset(&sa.sa_mask);

	retval = 0;
	while(num_signals--)
	{
		if((*signals != SIGSEGV && *signals != SIGILL && *signals != SIGFPE &&
		    *signals != SIGBUS) || sigaction(*signals, &sa, NULL) == -1)
		{
			*signals = 0;
			retval = -1;
		}
		++signals;
	}
	return retval;
}
