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
	glide_zoom(selmon, z);
}

/* Center the viewport on the focused window. */
static void
a_center(const char *arg)
{
	(void)arg;
	glide_center(sel);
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
		glide_center(c);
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

/* hop left|right|up|down: focus the nearest window that way and glide the view
 * onto it. Nearness counts the sideways miss double, so a hop stays in its row
 * or column when there is one. */
static void
a_hop(const char *arg)
{
	struct client *c, *best = NULL;
	long fwd, perp, score, bs = 0, rx, ry, cx, cy;
	int dx = 0, dy = 0;

	if (!sel || !sel->mon || sel->fullscreen || !arg)
		return;
	if (is(arg, "left"))
		dx = -1;
	else if (is(arg, "right"))
		dx = 1;
	else if (is(arg, "up"))
		dy = -1;
	else if (is(arg, "down"))
		dy = 1;
	else
		return;
	cx = sel->wx + sel->ww / 2;
	cy = sel->wy + sel->wh / 2;
	for (c = clients; c; c = c->next) {
		if (c == sel || c->mon != sel->mon || c->native || c->picker || c->fullscreen)
			continue;
		rx = c->wx + c->ww / 2 - cx;
		ry = c->wy + c->wh / 2 - cy;
		fwd = rx * dx + ry * dy;
		perp = labs(rx * dy) + labs(ry * dx);
		if (fwd <= 0)
			continue;
		score = fwd + 2 * perp;
		if (!best || score < bs) {
			best = c;
			bs = score;
		}
	}
	if (best)
		glide_focus(best);
}

/* push left|right|up|down: throw the focused window; it slides to a stop. */
static void
a_push(const char *arg)
{
	double v = cfg.glide_max / 2.0;

	if (!sel || !sel->mon || sel->fullscreen || !arg)
		return;
	if (is(arg, "left"))
		glide_throw(sel, -v, 0);
	else if (is(arg, "right"))
		glide_throw(sel, v, 0);
	else if (is(arg, "up"))
		glide_throw(sel, 0, -v);
	else if (is(arg, "down"))
		glide_throw(sel, 0, v);
}

static void
a_trail(const char *arg)
{
	(void)arg;
	trail_open();
}

static void
a_link(const char *arg)
{
	(void)arg;
	link_open();
}

/* tabstep next|prev: fly to the next or previous tab */
static void
a_tabstep(const char *arg)
{
	tabs_step(arg && is(arg, "prev") ? -1 : 1);
}

/* Wheel: zoom, tabs, or scroll the plane. Wheel up is negative; one notch is
 * 120 units. Scrolling adds velocity, so a few notches build up and then glide
 * to a stop; "scroll" follows the wheel's own axis, "hscroll" always goes
 * sideways (for a mouse that has no horizontal wheel). */
void
wheel_apply(const char *kind, uint32_t axis, int32_t v120)
{
	struct monitor *m;
	double v;

	if (!selmon || !kind)
		return;
	if (is(kind, "scroll") || is(kind, "hscroll")) {
		m = pointer_monitor();
		v = (double)cfg.glide_wheel * v120 / 120.0;
		if (is(kind, "hscroll") || axis == 1)
			glide_nudge(m, v, 0);
		else
			glide_nudge(m, 0, v);
		return;
	}
	if (is(kind, "zoom"))
		a_zoom(v120 < 0 ? "in" : "out");
	else if (is(kind, "tabs"))
		a_tabstep(v120 < 0 ? "prev" : "next");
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
	{ "trail",      a_trail      },
	{ "hop",        a_hop        },
	{ "link",       a_link       },
	{ "tabstep",    a_tabstep    },
	{ "monitor",    a_monitor    },
	{ "send",       a_send       },
	{ "move",       a_move       },
	{ "resize",     a_resize     },
	{ "push",       a_push       },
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
