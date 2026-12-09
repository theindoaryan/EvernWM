/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - menu.c: the run prompt and the resize picker.
 *
 * Evern draws no text itself. The run prompt is bemenu-run with the earth
 * palette; the picker (Super+Shift+Tab, "resize which window?") is the small
 * evernpick client. Its answer comes back over a pipe watched by the event
 * loop, so the compositor never blocks. */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <wayland-server-core.h>

#include "evern.h"
#include "util.h"

static struct wl_event_source *src;
static int rfd = -1;
static bool pickwait;            /* spawned, window not seen yet */
static int pickw, pickh;
static struct client *pickc[9];
static int npick;
static char buf[128];
static size_t blen;

void
menu_run(void)
{
	char cmd[512];

	snprintf(cmd, sizeof(cmd),
	    "bemenu-run -p run -B 2 -H 30 --tb '#%06x' --tf '#%06x' --fb '#%06x' "
	    "--ff '#%06x' --nb '#%06x' --nf '#%06x' --hb '#%06x' --hf '#%06x' "
	    "--bdr '#%06x' --fn '%s'",
	    (unsigned)cfg.menu_hl, (unsigned)cfg.menu_hlfg,
	    (unsigned)cfg.menu_bg, (unsigned)cfg.menu_fg,
	    (unsigned)cfg.menu_bg, (unsigned)cfg.menu_fg,
	    (unsigned)cfg.menu_hl, (unsigned)cfg.menu_hlfg,
	    (unsigned)cfg.frame_outer, cfg.font);
	spawn_sh(cmd);
}

/* evernpick wrote a row number: start the corner pull for that window */
static void
finish(void)
{
	int n;

	wl_event_source_remove(src);
	src = NULL;
	pickwait = false;
	close(rfd);
	rfd = -1;
	buf[blen] = '\0';
	n = atoi(buf);
	blen = 0;
	if (n >= 1 && n <= npick && clientvalid(pickc[n - 1]))
		drag_pull(pickc[n - 1]);
}

static int
readable(int fd, uint32_t mask, void *data)
{
	ssize_t r;

	(void)mask;
	(void)data;
	r = read(fd, buf + blen, sizeof(buf) - 1 - blen);
	if (r > 0) {
		blen += (size_t)r;
		if (blen < sizeof(buf) - 1)
			return 0;
	} else if (r < 0 && (errno == EAGAIN || errno == EINTR)) {
		return 0;
	}
	finish();   /* EOF: evernpick has exited */
	return 0;
}

bool
pick_active(void)
{
	return pickwait || src;
}

/* Called for every new window to check whether it is the picker we just
 * spawned. The picker is centered, gets no frames (it draws its own) and is
 * never managed. */
bool
pick_claim(struct client *c)
{
	struct swc_rectangle u, r;

	if (!pickwait || !c->mon)
		return false;
	pickwait = false;
	c->native = c->picker = true;
	u = c->mon->scr->usable_geometry;
	r.width = (uint32_t)pickw;
	r.height = (uint32_t)pickh;
	r.x = u.x + (int32_t)(u.width - r.width) / 2;
	r.y = u.y + (int32_t)(u.height - r.height) / 2;
	swc_window_set_geometry(c->win, &r);
	swc_window_show(c->win);
	return true;
}

void
pick_open(void)
{
	static const char head[] = "resize which window?";
	char *argv[32], lab[9][80], num[5][16], col[6][8];
	struct client *c;
	int out[2], i, n = 0, tw, sel0 = 0, bw, k = 0;
	pid_t pid;

	if (src || pickwait)
		return;
	for (c = stack; c && n < 9; c = c->snext)
		if (!c->native && !c->picker && !c->fullscreen && c->mon)
			pickc[n++] = c;
	npick = n;
	if (n == 0)
		return;

	tw = (int)strlen(head);
	for (i = 0; i < n; i++) {
		const char *t = pickc[i]->win->title;

		snprintf(lab[i], sizeof(lab[i]), "%d  %.60s", i + 1,
		    t && *t ? t : "(untitled)");
		if ((int)strlen(lab[i]) > tw)
			tw = (int)strlen(lab[i]);
		if (pickc[i] == sel)
			sel0 = i;
	}
	bw = cfg.inner_w + cfg.outer_w;
	pickw = tw * 8 + 16 + 2 * bw;
	pickh = 24 * (n + 1) + 2 * bw;
	if (selmon && pickw > (int)selmon->scr->usable_geometry.width - 40)
		pickw = (int)selmon->scr->usable_geometry.width - 40;
	if (pipe(out) < 0)
		return;

	snprintf(num[0], 16, "%d", pickw);
	snprintf(num[1], 16, "%d", pickh);
	snprintf(num[2], 16, "%d", sel0);
	snprintf(num[3], 16, "%d", cfg.inner_w);
	snprintf(num[4], 16, "%d", cfg.outer_w);
	snprintf(col[0], 8, "%06x", (unsigned)cfg.menu_bg);
	snprintf(col[1], 8, "%06x", (unsigned)cfg.menu_fg);
	snprintf(col[2], 8, "%06x", (unsigned)cfg.menu_hl);
	snprintf(col[3], 8, "%06x", (unsigned)cfg.menu_hlfg);
	snprintf(col[4], 8, "%06x", (unsigned)cfg.frame_inner);
	snprintf(col[5], 8, "%06x", (unsigned)cfg.frame_outer);

	/* evernpick W H SEL BG FG HL HLFG INNER OUTER INNERW OUTERW HEAD ROW... */
	argv[k++] = "evernpick";
	for (i = 0; i < 3; i++)
		argv[k++] = num[i];
	for (i = 0; i < 6; i++)
		argv[k++] = col[i];
	argv[k++] = num[3];
	argv[k++] = num[4];
	argv[k++] = (char *)head;
	for (i = 0; i < n; i++)
		argv[k++] = lab[i];
	argv[k] = NULL;

	pid = fork();
	if (pid < 0) {
		warn("fork:");
		close(out[0]);
		close(out[1]);
		return;
	}
	if (pid == 0) {
		childprep();
		dup2(out[1], 1);
		close(out[0]);
		close(out[1]);
		execvp("evernpick", argv);
		_exit(1);
	}
	close(out[1]);
	pickwait = true;
	blen = 0;
	rfd = out[0];
	fcntl(rfd, F_SETFD, FD_CLOEXEC);
	fcntl(rfd, F_SETFL, O_NONBLOCK);
	src = wl_event_loop_add_fd(wl_display_get_event_loop(display), rfd,
	    WL_EVENT_READABLE, readable, NULL);
	if (!src) {
		close(rfd);
		rfd = -1;
		pickwait = false;
	}
}
