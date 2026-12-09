/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - util.c: helpers shared by all files. */
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "util.h"

static void
vreport(const char *fmt, va_list ap)
{
	fputs("evern: ", stderr);
	vfprintf(stderr, fmt, ap);

	/* a trailing colon appends strerror(errno), as in dwm */
	if (fmt[0] && fmt[strlen(fmt) - 1] == ':') {
		fputc(' ', stderr);
		perror(NULL);
	} else {
		fputc('\n', stderr);
	}
}

void
die(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vreport(fmt, ap);
	va_end(ap);
	exit(1);
}

void
warn(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vreport(fmt, ap);
	va_end(ap);
}

int
clampi(int v, int lo, int hi)
{
	if (v < lo)
		return lo;
	if (v > hi)
		return hi;
	return v;
}

/* First thing a forked child does: restore default SIGCHLD handling and
 * clear the signal mask the compositor set up. */
void
childprep(void)
{
	struct sigaction sa;
	sigset_t none;

	setsid();
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = 0;
	sa.sa_handler = SIG_DFL;
	sigaction(SIGCHLD, &sa, NULL);
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);   /* the signalfd setup blocks signals; unblock them for the child */
}

/* Run a shell command line detached from the compositor. */
void
spawn_sh(const char *cmd)
{
	pid_t pid;

	if (!cmd || !*cmd)
		return;
	pid = fork();
	if (pid < 0) {
		warn("fork:");
		return;
	}
	if (pid > 0)
		return;

	childprep();
	execl("/bin/sh", "sh", "-c", cmd, (char *)NULL);
	_exit(1);
}
