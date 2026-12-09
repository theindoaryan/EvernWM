/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - commands.c: the actions that keys, buttons and the wheel can run.
 *
 * Each action takes one optional string argument, so config.h can bind any
 * action to any input. Most change state and then call arrange(). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server-core.h>

#include "evern.h"
#include "util.h"

static bool is(const char *arg, const char *word)
{
	return arg && !strcmp(arg, word);
}

/* ---- running things ---- */

static void
a_spawn(const char *arg)
{
	spawn_sh(arg);
}

static void
a_run(const char *arg)
{
	(void)arg;
	menu_run();
}

static void
a_pick(const char *arg)
{
	(void)arg;
	pick_open();
}

static void
a_kill(const char *arg)
{
	(void)arg;
	if (sel)
		swc_window_close(sel->win);
}

static void
a_quit(const char *arg)
{
	(void)arg;
	wl_display_terminate(display);
}

/* ---- the viewport ---- */

/* Zoom about the screen center, resizing and moving windows to match.
 * neuswc can't scale a buffer a client has already drawn. */
static void
setzoom(struct monitor *m, int z)
{
	int cx, cy, vw, vh;

	z = clampi(z, ZOOM_MIN, ZOOM_MAX);
	if (!m || z == m->zoom)
		return;
	viewsize(m, &vw, &vh);
	cx = m->vx + vw / 2;
	cy = m->vy + vh / 2;
	m->zoom = z;
	viewsize(m, &vw, &vh);
	glide_stop(m);
	m->vx = m->tx = cx - vw / 2;
	m->vy = m->ty = cy - vh / 2;
	arrange(m);
}

static void
a_zoom(const char *arg)
{
	int z;

	if (!selmon || !arg)
		return;
	z = selmon->zoom;
	if (is(arg, "in")) {
		z = z * cfg.zoom_pct / 100;
		if (z == selmon->zoom)
			z++;
	} else if (is(arg, "out")) {
		z = z * 100 / cfg.zoom_pct;
		if (z == selmon->zoom)
			z--;
	} else if (is(arg, "reset")) {
		z = 100;
	} else {
		return;
	}
	setzoom(selmon, z);
}

/* Center the viewport on the focused window. */
static void
a_center(const char *arg)
{
	int vw, vh;

	(void)arg;
	if (!sel || !sel->mon)
		return;
	viewsize(sel->mon, &vw, &vh);
	glide_to(sel->mon, sel->wx + sel->ww / 2 - vw / 2,
	    sel->wy + sel->wh / 2 - vh / 2);
}

/* overview: zoom out until every window fits */
static struct {
	bool on;
	struct monitor *m;
	struct client *from;
	int vx, vy, zoom;
} ov;

static void
a_overview(const char *arg)
{
	struct monitor *m = selmon;
	struct client *c;
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0, vw, vh, z;
	bool any = false;

	(void)arg;
	if (ov.on) {
		m = ov.m;
		ov.on = false;
		if (!m)
			return;
		if (sel && sel != ov.from && sel->mon == m) {
			setzoom(m, 100);
			a_center(NULL);
		} else {
			setzoom(m, ov.zoom);
			glide_to(m, ov.vx, ov.vy);
		}
		return;
	}
	if (!m)
		return;
	for (c = clients; c; c = c->next) {
		if (c->mon != m || c->native || c->picker)
			continue;
		if (!any || c->wx < x0) x0 = c->wx;
		if (!any || c->wy < y0) y0 = c->wy;
		if (!any || c->wx + c->ww > x1) x1 = c->wx + c->ww;
		if (!any || c->wy + c->wh > y1) y1 = c->wy + c->wh;
		any = true;
	}
	if (!any)
		return;
	ov.on = true;
	ov.m = m;
	ov.from = sel;
	ov.vx = m->vx;
	ov.vy = m->vy;
	ov.zoom = m->zoom;
	x0 -= 40; y0 -= 40; x1 += 40; y1 += 40;
	z = (int)m->scr->geometry.width * 100 / (x1 - x0);
	if ((int)m->scr->geometry.height * 100 / (y1 - y0) < z)
		z = (int)m->scr->geometry.height * 100 / (y1 - y0);
	setzoom(m, clampi(z, ZOOM_MIN, 100));
	viewsize(m, &vw, &vh);
	glide_to(m, (x0 + x1) / 2 - vw / 2, (y0 + y1) / 2 - vh / 2);
}

/* home: viewport to the plane origin at 100% zoom */
static void
a_home(const char *arg)
{
	struct monitor *m = selmon;
	int vw, vh;

	(void)arg;
	if (!m)
		return;
	ov.on = false;
	setzoom(m, 100);
	viewsize(m, &vw, &vh);
	glide_to(m, -vw / 2, -vh / 2);
}

/* ---- focus ---- */

static struct client *
cycle(int dir)
{
	struct client *c = NULL, *i;

	if (!sel)
		return NULL;
	if (dir > 0) {
		for (c = sel->next; c && c->mon != selmon; c = c->next)
			;
		if (!c)
			for (c = clients; c && c != sel && c->mon != selmon; c = c->next)
				;
	} else {
		for (i = clients; i && i != sel; i = i->next)
			if (i->mon == selmon)
				c = i;
		if (!c)
			for (; i; i = i->next)
				if (i->mon == selmon)
					c = i;
	}
	return c;
}

/* focus next | prev */
static void
a_focus(const char *arg)
{
	struct client *c = cycle(is(arg, "prev") ? -1 : 1);

	if (!c)
		return;
	focus(c);
	if (!inview(c))
		a_center(NULL);
}

/* ---- window state ---- */

static void
a_fullscreen(const char *arg)
{
	(void)arg;
	if (!sel)
		return;
	sel->fullscreen = !sel->fullscreen;
	applyframes(sel);
	arrange(sel->mon);
}

static void
a_move_by(const char *arg)
{
	int dx = 0, dy = 0;

	if (!sel || !arg || sscanf(arg, "%d %d", &dx, &dy) != 2 || sel->fullscreen)
		return;
	sel->wx += dx * 100 / sel->mon->zoom;
	sel->wy += dy * 100 / sel->mon->zoom;
	arrange(sel->mon);
}

static void
a_size_by(const char *arg)
{
	int dw = 0, dh = 0;

	if (!sel || !arg || sscanf(arg, "%d %d", &dw, &dh) != 2 || sel->fullscreen)
		return;
	sel->ww = clampi(sel->ww + dw * 100 / sel->mon->zoom, 120, 1 << 16);
	sel->wh = clampi(sel->wh + dh * 100 / sel->mon->zoom, 90, 1 << 16);
	arrange(sel->mon);
}

/* ---- monitors ---- */

static void
a_monitor(const char *arg)
{
	struct monitor *m = NULL;

	if (!monitors || !selmon)
		return;
	if (!arg || is(arg, "next")) {
		m = selmon->next ? selmon->next : monitors;
	} else if (is(arg, "prev")) {
		for (m = monitors; m->next && m->next != selmon; m = m->next)
			;
	} else {
		m = monitorat(atoi(arg));
	}
	if (m && m != selmon) {
		selmon = m;
		focus(NULL);
	}
}

static void
a_send(const char *arg)
{
	struct monitor *m, *old;

	if (!sel || !monitors || sel->fullscreen)
		return;
	if (is(arg, "prev")) {
		for (m = monitors; m->next && m->next != sel->mon; m = m->next)
			;
	} else {
		m = sel->mon->next ? sel->mon->next : monitors;
	}
	if (m == sel->mon)
		return;
	old = sel->mon;
	adopt(sel, m);
	arrange(old);
	arrange(m);
	selmon = m;
}

/* ---- mouse: drag.c does the work; these only start it ---- */

static void
a_move(const char *arg)
{
	(void)arg;
	drag_begin(DRAG_MOVE);
}

static void
a_resize(const char *arg)
{
	(void)arg;
	drag_begin(DRAG_SIZE);
}

/* glide left|right|up|down: kick the plane that way; it keeps coasting. */
static void
a_glide(const char *arg)
{
	double v = cfg.glide_max / 2.0;

	if (!selmon || !arg)
		return;
	if (is(arg, "left"))
		glide_fling(selmon, -v, 0);
	else if (is(arg, "right"))
		glide_fling(selmon, v, 0);
	else if (is(arg, "up"))
		glide_fling(selmon, 0, -v);
	else if (is(arg, "down"))
		glide_fling(selmon, 0, v);
}

/* Wheel zoom. Wheel up is negative; one notch is 120 units. */
void
wheel_apply(const char *kind, uint32_t axis, int32_t v120)
{
	(void)axis;
	if (!selmon || !kind)
		return;
	if (is(kind, "zoom"))
		a_zoom(v120 < 0 ? "in" : "out");
}

/* ---- action table: the names config.h can use ---- */

static const struct action actions[] = {
	{ "spawn",      a_spawn      },
	{ "run",        a_run        },
	{ "pick",       a_pick       },
	{ "kill",       a_kill       },
	{ "quit",       a_quit       },
	{ "focus",      a_focus      },
	{ "fullscreen", a_fullscreen },
	{ "zoom",       a_zoom       },
	{ "center",     a_center     },
	{ "overview",   a_overview   },
	{ "home",       a_home       },
	{ "move_by",    a_move_by    },
	{ "size_by",    a_size_by    },
	{ "monitor",    a_monitor    },
	{ "send",       a_send       },
	{ "move",       a_move       },
	{ "resize",     a_resize     },
	{ "glide",     a_glide     },
};

const struct action *
findaction(const char *name)
{
	size_t i;

	for (i = 0; i < LEN(actions); i++)
		if (!strcmp(actions[i].name, name))
			return &actions[i];
	return NULL;
}
