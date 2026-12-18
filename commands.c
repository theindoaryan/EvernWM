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
	branch_zoom(selmon, z);
}

/* Center the viewport on the focused window. */
static void
a_center(const char *arg)
{
	(void)arg;
	branch_center(sel);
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
		branch_center(c);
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

/* push left|right|up|down: throw the focused window; it slides to a stop. */
static void
a_push(const char *arg)
{
	double v = cfg.branch_max / 2.0;

	if (!sel || !sel->mon || sel->fullscreen || !arg)
		return;
	if (is(arg, "left"))
		branch_throw(sel, -v, 0);
	else if (is(arg, "right"))
		branch_throw(sel, v, 0);
	else if (is(arg, "up"))
		branch_throw(sel, 0, -v);
	else if (is(arg, "down"))
		branch_throw(sel, 0, v);
}

static void
a_branch(const char *arg)
{
	(void)arg;
	branch_open();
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

/* Wheel zoom. Wheel up is negative; one notch is 120 units. */
void
wheel_apply(const char *kind, uint32_t axis, int32_t v120)
{
	(void)axis;
	if (!selmon || !kind)
		return;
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
	{ "branch",     a_branch     },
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
