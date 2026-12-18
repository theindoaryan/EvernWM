/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - menu.c: the run prompt and the overlays.
 *
 * Evern draws no text itself. The run prompt is bemenu-run. The trail
 * overview, linking, the resize picker and the tab strip are one client,
 * evernpick: a transparent window over the desktop (or a small one, for the
 * strip) that draws the survey marks, the trail and the rings and reports
 * clicks. Evern writes
 * the windows' screen rectangles to its stdin and reads its answers from a
 * pipe in the event loop, so the compositor never blocks. An overview first
 * zooms the real windows out to fit; closing it puts the view back. */
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <wayland-server-core.h>

#include "evern.h"
#include "util.h"

enum { OV_PICK, OV_TRAIL, OV_LINK, OV_STRIP };

static struct wl_event_source *src, *stimer;
static int rfd = -1, inw = -1, mode;   /* answers from the client; updates to it */
static pid_t ovpid;
static bool pickwait;            /* spawned, window not seen yet */
static struct swc_rectangle ovr; /* where the client's window goes */
static struct client *oc[MAXOV]; /* the windows the client was told about */
static int noc;
static struct monitor *svm;      /* the view an overview zoomed away from */
static int svz, svx, svy;
static bool saved;
static char buf[256], last[64];
static size_t blen;
static char dat[24576];          /* what the client is told */

static void
put(const char *fmt, ...)
{
	size_t at = strlen(dat);
	va_list ap;

	va_start(ap, fmt);
	if (at < sizeof(dat))
		vsnprintf(dat + at, sizeof(dat) - at, fmt, ap);
	va_end(ap);
}

/* a box for the client: a window's screen rectangle and a one-line ASCII title */
static void
box(int id, int x, int y, int w, int h, const char *title)
{
	char t[80], *p;

	snprintf(t, sizeof(t), "%.60s", title && *title ? title : "(untitled)");
	for (p = t; *p; p++)
		if (*p < 0x20 || *p > 0x7e)
			*p = ' ';
	put("win %d %d %d %d %d %s\n", id, x, y, w, h, t);
}

/* send dat, closed off with "end", to the client */
static void
send(int fd)
{
	size_t off = 0, len;

	put("end\n");
	for (len = strlen(dat); off < len; ) {
		ssize_t r = write(fd, dat + off, len - off);

		if (r <= 0)
			break;
		off += (size_t)r;
	}
}

/* put the view back as an overview found it */
static void
restore(void)
{
	if (saved)
		glide_view(svm, svz, svx, svy);
	saved = false;
}

/* drop the client at once; a late EOF event must not find old state */
static void
stop(void)
{
	if (src)
		wl_event_source_remove(src);
	src = NULL;
	if (rfd >= 0)
		close(rfd);
	if (inw >= 0)
		close(inw);
	rfd = inw = -1;
	if (ovpid > 0)
		kill(ovpid, SIGTERM);
	ovpid = 0;
	pickwait = false;
	restore();
}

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

/* fresh rings for the client, after a link changed */
static void
relink(void)
{
	if (inw < 0)
		return;
	dat[0] = '\0';
	put("reset\n");
	tabs_dump(oc, noc, dat + strlen(dat), sizeof(dat) - strlen(dat));
	send(inw);
}

/* One line from the client. */
static void
handle(char *line)
{
	int a = 0, b = 0;

	if (sscanf(line, "go %d", &a) == 1) {
		if (a >= 1 && a <= noc && clientvalid(oc[a - 1])) {
			restore();
			mode == OV_PICK ? drag_pull(oc[a - 1]) : glide_focus(oc[a - 1]);
		}
	} else if (sscanf(line, "link %d %d", &a, &b) == 2) {
		if (a >= 1 && a <= noc && b >= 1 && b <= noc &&
		    clientvalid(oc[a - 1]) && clientvalid(oc[b - 1]))
			tabs_toggle(oc[a - 1], oc[b - 1]);
		relink();
	}
}

static int
readable(int fd, uint32_t mask, void *data)
{
	ssize_t r;
	char *nl;

	(void)mask;
	(void)data;
	r = read(fd, buf + blen, sizeof(buf) - 1 - blen);
	if (r < 0 && (errno == EAGAIN || errno == EINTR))
		return 0;
	if (r > 0)
		blen += (size_t)r;
	buf[blen] = '\0';
	while ((nl = strchr(buf, '\n'))) {
		*nl = '\0';
		if (mode == OV_PICK)            /* applied once the client is gone */
			snprintf(last, sizeof(last), "%s", buf);
		else
			handle(buf);
		memmove(buf, nl + 1, strlen(nl + 1) + 1);
	}
	blen = strlen(buf) >= sizeof(buf) - 1 ? 0 : strlen(buf);
	if (r <= 0) {                           /* EOF: the client has exited */
		ovpid = 0;
		stop();
		if (last[0])
			handle(last);
		last[0] = '\0';
	}
	return 0;
}

/* A strip does not block anything; the others do. */
bool
pick_active(void)
{
	return (pickwait || src) && mode != OV_STRIP;
}

/* Called for every new window to check whether it is the client we just
 * spawned. It gets no frames (it draws its own) and is never managed. */
bool
pick_claim(struct client *c)
{
	if (!pickwait || !c->mon)
		return false;
	pickwait = false;
	c->native = c->picker = true;
	swc_window_set_geometry(c->win, &ovr);
	swc_window_show(c->win);
	return true;
}

/* Start evernpick on the rectangle ovr; dat is what it shows. */
static bool
overlay(int m, int sel0)
{
	char *argv[24], num[5][16], col[8][8];
	const uint32_t rgb[8] = { cfg.menu_bg, cfg.menu_fg, cfg.menu_hl, cfg.menu_hlfg,
	    cfg.frame_inner, cfg.frame_outer, cfg.trail_ink, cfg.trail_tab };
	char veil[9];
	int in[2], out[2], i, k = 0;
	pid_t pid;

	if (pipe(in) < 0)
		return false;
	if (pipe(out) < 0) {
		close(in[0]);
		close(in[1]);
		return false;
	}
	mode = m;
	snprintf(num[0], 16, "%d", (int)ovr.width);
	snprintf(num[1], 16, "%d", (int)ovr.height);
	snprintf(num[2], 16, "%d", sel0);
	snprintf(num[3], 16, "%d", cfg.inner_w);
	snprintf(num[4], 16, "%d", cfg.outer_w);
	for (i = 0; i < 8; i++)
		snprintf(col[i], 8, "%06x", (unsigned)rgb[i]);
	snprintf(veil, sizeof(veil), "%08x", (unsigned)cfg.trail_veil);

	/* evernpick MODE W H SEL BG FG HL HLFG INNER OUTER LINK TAB INNERW OUTERW VEIL */
	argv[k++] = "evernpick";
	argv[k++] = m == OV_LINK ? "link" : m == OV_STRIP ? "strip" : "go";
	for (i = 0; i < 3; i++)
		argv[k++] = num[i];
	for (i = 0; i < 8; i++)
		argv[k++] = col[i];
	argv[k++] = num[3];
	argv[k++] = num[4];
	argv[k++] = veil;
	argv[k] = NULL;

	pid = fork();
	if (pid < 0) {
		warn("fork:");
		close(in[0]); close(in[1]); close(out[0]); close(out[1]);
		return false;
	}
	if (pid == 0) {
		childprep();
		dup2(in[0], 0);
		dup2(out[1], 1);
		close(in[0]); close(in[1]); close(out[0]); close(out[1]);
		execvp("evernpick", argv);
		_exit(1);
	}
	close(in[0]);
	close(out[1]);
	signal(SIGPIPE, SIG_IGN);       /* the client may exit before it reads everything */
	send(in[1]);
	if (m == OV_LINK) {             /* linking sends updates; the others are done */
		inw = in[1];
		fcntl(inw, F_SETFD, FD_CLOEXEC);
		fcntl(inw, F_SETFL, O_NONBLOCK);
	} else {
		close(in[1]);
	}
	ovpid = pid;
	pickwait = true;
	blen = 0;
	last[0] = '\0';
	rfd = out[0];
	fcntl(rfd, F_SETFD, FD_CLOEXEC);
	fcntl(rfd, F_SETFL, O_NONBLOCK);
	src = wl_event_loop_add_fd(wl_display_get_event_loop(display), rfd,
	    WL_EVENT_READABLE, readable, NULL);
	if (!src)
		stop();
	return src != NULL;
}

/* The windows on the current monitor zoomed out to fit, each at its place on
 * the real desktop, numbered by how recently you used them; the client draws
 * the survey marks over them: where the plane's origin and scale are, where
 * the screen was ("home"), and, for the trail, the walk from window to window. */
static void
map_open(int m, const char *head)
{
	struct swc_rectangle r, u, g;
	struct client *c;
	int i, sel0 = 0, hx, hy, hw, hh;

	if (pick_active() || !selmon)
		return;
	stop();
	for (noc = 0, c = stack; c && noc < MAXOV; c = c->snext)
		if (c->mon == selmon && !c->native && !c->picker && !c->fullscreen)
			oc[noc++] = c;
	if (!noc)
		return;
	svm = selmon;
	svz = svm->zoom;
	svx = svm->vx;
	svy = svm->vy;
	saved = true;
	glide_fit(oc, noc, true);
	ovr = u = selmon->scr->usable_geometry;
	g = selmon->scr->geometry;
	dat[0] = '\0';
	put("head %s\n", head);
	/* where the plane's origin is on the overlay, and its scale */
	put("view %d %d %d\n", g.x - u.x + w2s(0, selmon->vx, selmon->zoom),
	    g.y - u.y + w2s(0, selmon->vy, selmon->zoom), selmon->zoom);
	/* the screen as it was before the overview zoomed out */
	hx = g.x - u.x + w2s(svx, selmon->vx, selmon->zoom);
	hy = g.y - u.y + w2s(svy, selmon->vy, selmon->zoom);
	hw = (int)g.width * 100 / svz * selmon->zoom / 100;
	hh = (int)g.height * 100 / svz * selmon->zoom / 100;
	put("home %d %d %d %d\n", hx, hy, hw, hh);
	for (i = 0; i < noc; i++) {
		client_rect(oc[i], &r);
		box(i + 1, r.x - u.x, r.y - u.y, (int)r.width, (int)r.height, oc[i]->win->title);
		if (oc[i] == sel)
			sel0 = i;
	}
	if (m == OV_TRAIL)
		put("trail %d\n", noc);
	tabs_dump(oc, noc, dat + strlen(dat), sizeof(dat) - strlen(dat));
	if (!overlay(m, sel0))
		restore();
}

void
trail_open(void)
{
	map_open(OV_TRAIL, "trails: click a window or press its number, Esc closes");
}

void
link_open(void)
{
	map_open(OV_LINK, "linking: click two windows to link or unlink them, Esc when done");
}

void
pick_open(void)
{
	map_open(OV_PICK, "resize which window? click one, Esc cancels");
}

static int
strip_timeout(void *data)
{
	(void)data;
	if (mode == OV_STRIP)
		stop();
	return 0;
}

/* A small floating window naming the apps in a tab; it closes by itself. */
void
strip_open(struct client **cl, int n, int cur, int tab, int ntabs)
{
	struct swc_rectangle u;
	char label[48];
	int i, x = 8, w, bw = cfg.inner_w + cfg.outer_w;

	if (!selmon || pick_active())
		return;
	stop();
	dat[0] = '\0';
	put("head tab %d of %d\n", tab, ntabs);
	for (noc = 0, i = 0; i < n && noc < MAXOV; i++, noc++) {
		oc[noc] = cl[i];
		snprintf(label, sizeof(label), "%d  %.20s", i + 1, cl[i]->win->title);
		w = (int)strlen(label) * 8 + 2 * bw + 16;
		box(i + 1, x, 40, w, 30, label);
		x += w + 8;
	}
	u = selmon->scr->usable_geometry;
	ovr.width = (uint32_t)(x + 4);
	ovr.height = 80;
	ovr.x = u.x + ((int)u.width - (int)ovr.width) / 2;
	ovr.y = u.y + 14;
	if (!overlay(OV_STRIP, cur))
		return;
	if (!stimer)
		stimer = wl_event_loop_add_timer(wl_display_get_event_loop(display), strip_timeout, NULL);
	if (stimer)
		wl_event_source_timer_update(stimer, 3000);
}
