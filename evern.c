/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - evern.c: window and screen lifecycle, the plane and its viewports,
 * focus, frame colors and the event loop.
 *
 * Actions are in commands.c, bindings in config.c, the run prompt and picker
 * in menu.c. There is no tiling (because tiling is overrated and shit), also there is no IPC, D-Bus or status bar. */
#include <errno.h>
#include <signal.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <wayland-server-core.h>
#include <wayland-server-protocol.h>

#include "evern.h"
#include "util.h"

struct cfg cfg;
struct client *clients;
struct client *stack;
struct client *sel;
struct monitor *monitors;
struct monitor *selmon;
struct wl_display *display;

/* ---- plane <-> screen arithmetic ---- */

int
w2s(int v, int origin, int zoom)
{
	return (v - origin) * zoom / 100;
}

int
s2w(int v, int origin, int zoom)
{
	return v * 100 / zoom + origin;
}

/* Viewport size in plane units. */
void
viewsize(const struct monitor *m, int *w, int *h)
{
	*w = (int)m->scr->geometry.width * 100 / m->zoom;
	*h = (int)m->scr->geometry.height * 100 / m->zoom;
}

struct monitor *
monitorat(int index)
{
	struct monitor *m;

	for (m = monitors; m; m = m->next)
		if (m->index == index)
			return m;
	return NULL;
}

/* ---- client lists ---- */

bool
clientvalid(const struct client *c)
{
	const struct client *i;

	for (i = clients; i; i = i->next)
		if (i == c)
			return true;
	return false;
}

static void
attachstack(struct client *c)
{
	c->snext = stack;
	stack = c;
}

static void
detachstack(struct client *c)
{
	struct client **pp;

	for (pp = &stack; *pp && *pp != c; pp = &(*pp)->snext)
		;
	if (*pp)
		*pp = c->snext;
}

/* ---- the frames ---- */

void
applyframes(struct client *c)
{
	bool lit = (c == sel);

	if (c->fullscreen || c->picker) {
		swc_window_set_border(c->win, 0, 0, 0, 0);
		return;
	}
	swc_window_set_border(c->win,
	    lit ? cfg.frame_inner : cfg.rest_inner, (uint32_t)cfg.inner_w,
	    lit ? cfg.frame_outer : cfg.rest_outer, (uint32_t)cfg.outer_w);
}

/* ---- placement ---- */

/* Send a rectangle to swc only if it changed. Repeated identical configures
 * make clients like Firefox relayout and repaint. */
static void
setgeom(struct client *c, const struct swc_rectangle *r)
{
	if (c->haslast && c->last.x == r->x && c->last.y == r->y &&
	    c->last.width == r->width && c->last.height == r->height)
		return;
#ifdef HAVE_SETPOS
	/* position-only update (the plane moving): skip the resize so the client isn't
	 * reconfigured on every frame */
	if (c->haslast && c->last.width == r->width && c->last.height == r->height)
		swc_window_set_position(c->win, r->x, r->y);
	else
#endif
	swc_window_set_geometry(c->win, r);
	c->last = *r;
	c->haslast = true;
}

static void
setshown(struct client *c, bool show)
{
	if (show && c->hidden) {
		swc_window_show(c->win);
		c->hidden = false;
	} else if (!show && !c->hidden) {
		swc_window_hide(c->win);
		c->hidden = true;
	}
}

/* The client's frame rectangle on screen (absolute coordinates). */
void
client_rect(const struct client *c, struct swc_rectangle *r)
{
	const struct monitor *m = c->mon;
	struct swc_rectangle g = m->scr->geometry;

	r->x = g.x + w2s(c->wx, m->vx, m->zoom);
	r->y = g.y + w2s(c->wy, m->vy, m->zoom);
	r->width = (uint32_t)(c->ww * m->zoom / 100);
	r->height = (uint32_t)(c->wh * m->zoom / 100);
}

/* Place a client at its plane rectangle projected onto its monitor. Windows
 * entirely outside the viewport are hidden so swc doesn't composite them. */
void
place(struct client *c)
{
	const struct monitor *m = c->mon;
	struct swc_rectangle g, r, f;
	int bw, sx, sy, sw, sh;
	bool show;

	if (!m)
		return;
	g = m->scr->geometry;

	if (c->fullscreen) {
		setgeom(c, &g);
		setshown(c, true);
		return;
	}

	bw = cfg.inner_w + cfg.outer_w;
	client_rect(c, &f);
	sx = f.x;
	sy = f.y;
	sw = (int)f.width;
	sh = (int)f.height;

	show = sx < (int)g.x + (int)g.width && sx + sw > (int)g.x &&
	       sy < (int)g.y + (int)g.height && sy + sh > (int)g.y;
	if (show) {
		r.x = sx + bw;
		r.y = sy + bw;
		r.width = (uint32_t)clampi(sw - 2 * bw, 1, 1 << 16);
		r.height = (uint32_t)clampi(sh - 2 * bw, 1, 1 << 16);
		setgeom(c, &r);
	}
	setshown(c, show);
}

void
arrange(struct monitor *m)
{
	struct client *c;

	if (!m)
		return;
	for (c = clients; c; c = c->next)
		if (c->mon == m && !c->native)
			place(c);
}

void
arrangeall(void)
{
	struct monitor *m;

	for (m = monitors; m; m = m->next)
		arrange(m);
}

/* True if the client lies entirely inside its monitor's viewport. */
bool
inview(const struct client *c)
{
	int vw, vh;

	if (!c->mon)
		return false;
	viewsize(c->mon, &vw, &vh);
	return c->wx >= c->mon->vx && c->wy >= c->mon->vy &&
	       c->wx + c->ww <= c->mon->vx + vw &&
	       c->wy + c->wh <= c->mon->vy + vh;
}

/* Clamp the viewport near the windows' bounding box so scrolling can't lose
 * them; branch_reach is the percentage of a screen of windows kept in view. */
void
clampview(const struct monitor *m, int *x, int *y)
{
	const struct client *c;
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0, vw, vh, lx, hx, ly, hy;
	bool any = false;

	for (c = clients; c; c = c->next) {
		if (c->mon != m || c->native || c->picker || c->pushed)
			continue;
		if (!any || c->wx < x0) x0 = c->wx;
		if (!any || c->wy < y0) y0 = c->wy;
		if (!any || c->wx + c->ww > x1) x1 = c->wx + c->ww;
		if (!any || c->wy + c->wh > y1) y1 = c->wy + c->wh;
		any = true;
	}
	if (!any)
		return;
	viewsize(m, &vw, &vh);
	lx = x0 - vw * (100 - cfg.branch_reach) / 100;
	hx = x1 - vw * cfg.branch_reach / 100;
	ly = y0 - vh * (100 - cfg.branch_reach) / 100;
	hy = y1 - vh * cfg.branch_reach / 100;
	*x = clampi(*x, lx, hx > lx ? hx : lx);
	*y = clampi(*y, ly, hy > ly ? hy : ly);
}

/* Move a client to monitor m, centered in that monitor's viewport. */
void
adopt(struct client *c, struct monitor *m)
{
	int vw, vh;

	c->mon = m;
	viewsize(m, &vw, &vh);
	c->wx = m->vx + vw / 2 - c->ww / 2;
	c->wy = m->vy + vh / 2 - c->wh / 2;
}

/* ---- focus ---- */

void
focus(struct client *c)
{
	struct client *old = sel;

	if (!c || !c->mon)
		for (c = stack; c && c->mon != selmon; c = c->snext)
			;
	if (c) {
		detachstack(c);
		attachstack(c);
		selmon = c->mon;
	}
	sel = c;

	if (old && old != c && clientvalid(old))
		applyframes(old);
	if (c) {
		applyframes(c);
		/* swc_window_focus(NULL) crashes neuswc */
		swc_window_focus(c->win);
	}
}

/* ---- window events ---- */

static void
initclient(struct client *c, struct monitor *m)
{
	struct swc_rectangle u = m->scr->usable_geometry;
	struct client *i;
	int n = 0, vw, vh, off;

	/* cascade only against windows in the current view, so an empty part of
	 * the plane opens its first window centered */
	viewsize(m, &vw, &vh);
	for (i = clients; i; i = i->next)
		if (i != c && i->mon == m && !i->native &&
		    i->wx < m->vx + vw && i->wx + i->ww > m->vx &&
		    i->wy < m->vy + vh && i->wy + i->wh > m->vy)
			n++;

	c->mon = m;
	c->ww = (int)u.width * cfg.open_pct / m->zoom;
	c->wh = (int)u.height * cfg.open_pct / m->zoom;
	off = (n % 6) * 30 * 100 / m->zoom;   /* cascade offset */
	c->wx = m->vx + vw / 2 - c->ww / 2 + off;
	c->wy = m->vy + vh / 2 - c->wh / 2 + off;
}

static void
window_destroy(void *data)
{
	struct client *c = data;
	struct client **pp;
	struct monitor *m = c->mon;

	drag_drop(c);
	tabs_forget(c);
	for (pp = &clients; *pp && *pp != c; pp = &(*pp)->next)
		;
	if (*pp)
		*pp = c->next;
	detachstack(c);
	if (sel == c)
		sel = NULL;
	free(c);

	focus(NULL);
	arrange(m);
}

static void
window_entered(void *data)
{
	struct client *c = data;

	/* Don't focus on enter while windows move under a still pointer: focus,
	 * frames and restacking feed back into each other and make windows jitter. */
	if (moving() || (pick_active() && !c->picker))
		return;
	if (c != sel && c->mon)
		focus(c);
}

static void
nop(void *data)
{
	(void)data;
}

static const struct swc_window_handler window_handler = {
	.destroy = window_destroy,
	.entered = window_entered,
	.move    = nop,   /* moves are handled in drag.c */
	.resize  = nop,
};

static void
new_window(struct swc_window *w)
{
	struct client *c = calloc(1, sizeof(*c));

	if (!c) {
		warn("calloc:");
		return;
	}
	c->win = w;
	c->hidden = true;               /* shown by the first place() */
	c->native = (w->parent != NULL);   /* transient windows (dialogs) keep their own position */
	if (selmon)
		initclient(c, selmon);
	if (pick_claim(c)) {
		c->hidden = false;
	} else if (c->native) {
		swc_window_show(w);
		c->hidden = false;
	}

	if (!c->native)
		swc_window_set_tiled(w);   /* Evern controls size and position */
	swc_window_set_handler(w, &window_handler, c);
	c->next = clients;
	clients = c;
	attachstack(c);

	applyframes(c);
	arrange(c->mon);
	focus(c);
}

/* ---- screen events ---- */

static void
screen_destroy(void *data)
{
	struct monitor *m = data, **pp;
	struct client *c;

	for (pp = &monitors; *pp && *pp != m; pp = &(*pp)->next)
		;
	if (*pp)
		*pp = m->next;
	if (selmon == m)
		selmon = monitors;

	/* move windows to the remaining screen; with none left they wait for the next */
	for (c = clients; c; c = c->next) {
		if (c->mon != m)
			continue;
		if (selmon)
			adopt(c, selmon);
		else
			c->mon = NULL;
	}
	free(m);
	arrangeall();
	focus(NULL);
}

static void
screen_usable_changed(void *data)
{
	arrange(data);
}

static void
screen_entered(void *data)
{
	selmon = data;
}

static const struct swc_screen_handler screen_handler = {
	.destroy                 = screen_destroy,
	.usable_geometry_changed = screen_usable_changed,
	.entered                 = screen_entered,
};

static void
new_screen(struct swc_screen *s)
{
	struct monitor *m = calloc(1, sizeof(*m)), **pp;
	struct client *c;
	int idx = 0;

	if (!m) {
		warn("calloc:");
		return;
	}
	for (pp = &monitors; *pp; pp = &(*pp)->next)
		idx++;
	*pp = m;

	m->scr = s;
	m->index = idx;
	m->zoom = 100;
	fprintf(stderr, "evern: screen %d %dx%d\n", idx,
	    (int)s->geometry.width, (int)s->geometry.height);

	swc_screen_set_handler(s, &screen_handler, m);
	if (!selmon)
		selmon = m;

	for (c = clients; c; c = c->next)
		if (!c->mon) {
			initclient(c, m);
			c->hidden = true;
		}
	arrange(m);
	focus(NULL);
}

static const struct swc_manager manager = {
	.new_screen = new_screen,
	.new_window = new_window,
};

/* ---- process helpers ---- */

static int
onsignal(int sig, void *data)
{
	(void)data;
	fprintf(stderr, "evern: caught signal %d, shutting down\n", sig);
	wl_display_terminate(display);
	return 0;
}

static void
setupsignals(void)
{
	struct sigaction sa;
	struct wl_event_loop *loop = wl_display_get_event_loop(display);

	/* children are never waited on, so let the kernel reap them */
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_NOCLDSTOP | SA_NOCLDWAIT | SA_RESTART;
	sa.sa_handler = SIG_DFL;
	sigaction(SIGCHLD, &sa, NULL);

	wl_event_loop_add_signal(loop, SIGINT, onsignal, NULL);
	wl_event_loop_add_signal(loop, SIGTERM, onsignal, NULL);
}

/* Wayland needs a private, writable runtime directory. swc-launch runs as
 * root, so XDG_RUNTIME_DIR may be unset or unusable; fall back to
 * /tmp/evern-UID. */
static void
runtimedir(void)
{
	const char *env = getenv("XDG_RUNTIME_DIR");
	char path[64];
	struct stat st;

	if (env && *env && access(env, R_OK | W_OK | X_OK) == 0)
		return;

	snprintf(path, sizeof(path), "/tmp/evern-%u", (unsigned)getuid());
	if (mkdir(path, 0700) < 0 && errno != EEXIST)
		die("cannot create %s:", path);
	if (lstat(path, &st) < 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid())
		die("%s exists but is not a directory of yours", path);
	if (st.st_mode & 077)
		chmod(path, 0700);
	setenv("XDG_RUNTIME_DIR", path, 1);
}

int
main(int argc, char *argv[])
{
	const char *socket;

	if (argc == 2 && !strcmp(argv[1], "-v")) {
		puts("evern " VERSION);
		return 0;
	}
	if (argc != 1)
		die("usage: evern [-v]");
	runtimedir();

	cfg_defaults();

	display = wl_display_create();
	if (!display)
		die("cannot create wayland display");
	socket = wl_display_add_socket_auto(display);
	if (!socket)
		die("cannot open a wayland socket");

	setupsignals();
	if (!swc_initialize(display, NULL, &manager))
		die("cannot initialize neuswc (start with: swc-launch evern)");

	setenv("WAYLAND_DISPLAY", socket, 1);
	setenv("MOZ_ENABLE_WAYLAND", "1", 0);   /* no XWayland, so Firefox has to use its Wayland backend */
	config_apply();

	wl_display_run(display);

	swc_finalize();
	wl_display_destroy(display);
	return 0;
}
