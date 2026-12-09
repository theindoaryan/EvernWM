/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - drag.c: mouse move, resize, pan and wheel zoom.
 *
 * If neuswc runs the drag, Evern never learns where the window ended up and
 * has to guess afterwards, which caused jitter. So the drag is done here:
 * while a button is held, an 8 ms timer polls the pointer
 * (swc_cursor_position) and computes where the window, or the whole plane,
 * belongs. Everything is in plane coordinates, so moving the plane while
 * holding a window carries the window along under the pointer.
 *
 * The picker's corner pull reuses this: the pointer is warped to the corner
 * first, and Enter, a click or Esc ends it. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wayland-server-core.h>
#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>
#include <swc.h>

#include "evern.h"
#include "util.h"

#define MINSIZE 80      /* minimum window size, plane units */
#define TICK 8          /* ms between pointer polls */
#define BTN_LEFT_ 0x110

static struct {
	int kind;
	struct client *c;
	struct monitor *m;
	int sx0, sy0;               /* pointer position (screen) at drag start */
	int wpx0, wpy0;             /* plane point under the pointer at drag start */
	int wx0, wy0, ww0, wh0;     /* window rectangle at drag start */
	int vx0, vy0;               /* viewport at drag start */
	bool left, top;             /* edges being resized */
	bool pull;                  /* picker mode: ends on Enter, click or Esc */
} d;

static struct wl_event_source *timer;

/* A drag ends when its button is released. Releasing the modifier first
 * would otherwise leave the grab stuck, so a catcher binding ends it on any
 * release of the drag's button. */
static uint32_t lastbtn;      /* button that started the drag */
static uint32_t catching;     /* button the catcher is registered for, or 0 */
static bool pulling;          /* picker pull: no catcher */

void
drag_button(uint32_t button)
{
	lastbtn = button;
}

static void
relhandler(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data; (void)time; (void)value;
	if (state != WL_POINTER_BUTTON_STATE_PRESSED)
		drag_end();
}

static void
uncatch(void)
{
	if (catching)
		swc_remove_binding(SWC_BINDING_BUTTON, SWC_MOD_ANY, catching);
	catching = 0;
}

/* pointer positions from about the last 100 ms, to estimate release speed */
#define SMP 16
static struct { uint64_t t; int x, y; } smp[SMP];
static int nsmp, sidx;

static void
sample(int x, int y)
{
	uint64_t t = nowms();

	if (nsmp && smp[(sidx + SMP - 1) % SMP].t == t)
		return;
	smp[sidx].t = t;
	smp[sidx].x = x;
	smp[sidx].y = y;
	sidx = (sidx + 1) % SMP;
	if (nsmp < SMP)
		nsmp++;
}

/* Pointer speed in screen px/s; false if it had stopped. */
static bool
velocity(double *vx, double *vy)
{
	int newest = (sidx + SMP - 1) % SMP, old = newest, i;
	double dt;

	if (nsmp < 2 || nowms() - smp[newest].t > 80)
		return false;
	for (i = 1; i < nsmp; i++) {
		int k = (newest + SMP - i) % SMP;

		if (smp[newest].t - smp[k].t > 100)
			break;
		old = k;
	}
	if (old == newest)
		return false;
	dt = (double)(smp[newest].t - smp[old].t) / 1000.0;
	if (dt < 0.016)
		return false;
	*vx = (smp[newest].x - smp[old].x) / dt;
	*vy = (smp[newest].y - smp[old].y) / dt;
	return true;
}

bool
drag_active(void)
{
	return d.kind != DRAG_NONE;
}

static bool
pointer(int *x, int *y)
{
	int32_t fx, fy;

	if (!swc_cursor_position(&fx, &fy))
		return false;
	*x = fx / 256;
	*y = fy / 256;
	return true;
}

static struct monitor *monitorunder(int x, int y);

struct monitor *
pointer_monitor(void)
{
	int x, y;

	return pointer(&x, &y) ? monitorunder(x, y) : selmon;
}

static struct monitor *
monitorunder(int x, int y)
{
	struct monitor *m;

	for (m = monitors; m; m = m->next) {
		const struct swc_rectangle *g = &m->scr->geometry;

		if (x >= g->x && y >= g->y && x < g->x + (int)g->width &&
		    y < g->y + (int)g->height)
			return m;
	}
	return selmon;
}

/* A docked panel (the bar) isn't a window, so swc_window_at finds nothing
 * there; test against the screen's usable area instead. */
static bool
onpanel(int x, int y)
{
	const struct monitor *m = monitorunder(x, y);
	const struct swc_rectangle *u;

	if (!m)
		return false;
	u = &m->scr->usable_geometry;
	return x < u->x || y < u->y || x >= u->x + (int)u->width ||
	    y >= u->y + (int)u->height;
}

/* Move the dragged object to match the pointer immediately. */
void
drag_follow(void)
{
	int px, py, wpx, wpy, dx, dy;
	const struct swc_rectangle *g;

	if (d.kind == DRAG_NONE || !d.m || !pointer(&px, &py))
		return;
	g = &d.m->scr->geometry;
	sample(px, py);

	if (d.kind == DRAG_PAN) {
		d.m->vx = d.vx0 - (px - d.sx0) * 100 / d.m->zoom;
		d.m->vy = d.vy0 - (py - d.sy0) * 100 / d.m->zoom;
		clampview(d.m, &d.m->vx, &d.m->vy);
		d.m->tx = d.m->vx;
		d.m->ty = d.m->vy;
		return;
	}
	if (!d.c || !clientvalid(d.c) || !d.c->mon)
		return;

	wpx = s2w(px - g->x, d.m->vx, d.m->zoom);
	wpy = s2w(py - g->y, d.m->vy, d.m->zoom);
	dx = wpx - d.wpx0;
	dy = wpy - d.wpy0;

	if (d.kind == DRAG_MOVE) {
		d.c->wx = d.wx0 + dx;
		d.c->wy = d.wy0 + dy;
	} else {
		int w, h;

		w = d.left ? d.ww0 - dx : d.ww0 + dx;
		h = d.top ? d.wh0 - dy : d.wh0 + dy;
		if (w < MINSIZE)
			w = MINSIZE;
		if (h < MINSIZE)
			h = MINSIZE;
		d.c->ww = w;
		d.c->wh = h;
		d.c->wx = d.left ? d.wx0 + d.ww0 - w : d.wx0;
		d.c->wy = d.top ? d.wy0 + d.wh0 - h : d.wy0;
	}
	place(d.c);
}

static int
tick(void *data)
{
	(void)data;
	if (d.kind == DRAG_NONE)
		return 0;
	drag_follow();
	wl_event_source_timer_update(timer, TICK);
	return 0;
}

static struct client *
clientfor(const struct swc_window *w)
{
	struct client *c;

	for (c = clients; c; c = c->next)
		if (c->win == w)
			return c;
	return NULL;
}

static void
start(int kind, struct client *c, struct monitor *m, int px, int py)
{
	const struct swc_rectangle *g = &m->scr->geometry;

	nsmp = sidx = 0;
	sample(px, py);
	if (kind == DRAG_PAN)       /* grabbing the plane cancels any coasting */
		glide_stop(m);
	d.kind = kind;
	d.c = c;
	d.m = m;
	d.sx0 = px;
	d.sy0 = py;
	d.vx0 = m->vx;
	d.vy0 = m->vy;
	d.wpx0 = s2w(px - g->x, m->vx, m->zoom);
	d.wpy0 = s2w(py - g->y, m->vy, m->zoom);
	if (c) {
		d.wx0 = c->wx; d.wy0 = c->wy; d.ww0 = c->ww; d.wh0 = c->wh;
		d.left = d.wpx0 < c->wx + c->ww / 2;
		d.top = d.wpy0 < c->wy + c->wh / 2;
	}
	swc_set_cursor(kind == DRAG_SIZE ? SWC_CURSOR_BOX :
	    kind == DRAG_PAN ? SWC_CURSOR_CROSS : SWC_CURSOR_DEFAULT);
	uncatch();
	if (!pulling && kind != DRAG_PAN && lastbtn &&
	    swc_add_binding(SWC_BINDING_BUTTON, SWC_MOD_ANY, lastbtn, relhandler,
	        NULL) == 0)
		catching = lastbtn;
	if (!timer)
		timer = wl_event_loop_add_timer(wl_display_get_event_loop(display),
		    tick, NULL);
	if (timer)
		wl_event_source_timer_update(timer, TICK);
	glide_kick();
}

/* Button press with the matching modifiers: start a drag. */
void
drag_begin(int kind)
{
	int px, py;
	struct monitor *m;
	struct client *c = NULL;

	if (d.kind != DRAG_NONE || !pointer(&px, &py))
		return;
	m = monitorunder(px, py);
	if (!m)
		return;
	if (kind != DRAG_PAN) {
		c = clientfor(swc_window_at(px, py));
		if (!c || c->native || c->picker || c->fullscreen)
			return;
		focus(c);
		c->gliding = false;     /* grabbing a window cancels its throw */
	}
	start(kind, c, m, px, py);
}

void
drag_end(void)
{
	double vx, vy;

	if (d.kind == DRAG_NONE || d.pull)
		return;
	uncatch();
	if (velocity(&vx, &vy)) {   /* released while moving: hand the velocity to glide.c */
		if (d.kind == DRAG_PAN && d.m)
			glide_fling(d.m, -vx, -vy);
		else if (d.kind == DRAG_MOVE && d.c && clientvalid(d.c))
			glide_throw(d.c, vx, vy);
	}
	d.kind = DRAG_NONE;
	d.c = NULL;
	swc_set_cursor(SWC_CURSOR_DEFAULT);
}

void
drag_drop(const struct client *c)
{
	if (d.c == c) {
		uncatch();
		d.kind = DRAG_NONE;
		d.c = NULL;
		d.pull = false;
		swc_set_cursor(SWC_CURSOR_DEFAULT);
	}
}

/* ---- picker step two: pull the corner ---- */

static void
pull_finish(bool keep)
{
	if (!d.pull)
		return;
	if (!keep && d.c && clientvalid(d.c)) {
		d.c->wx = d.wx0; d.c->wy = d.wy0;
		d.c->ww = d.ww0; d.c->wh = d.wh0;
		place(d.c);
	}
	d.pull = false;
	swc_remove_binding(SWC_BINDING_KEY, SWC_MOD_ANY, XKB_KEY_Return);
	swc_remove_binding(SWC_BINDING_KEY, SWC_MOD_ANY, XKB_KEY_Escape);
	swc_remove_binding(SWC_BINDING_BUTTON, SWC_MOD_ANY, BTN_LEFT_);
	d.kind = DRAG_NONE;
	d.c = NULL;
	swc_set_cursor(SWC_CURSOR_DEFAULT);
}

static void
pull_key(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data; (void)time;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED)
		return;
	pull_finish(value == XKB_KEY_Return);
}

static void
pull_button(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	(void)data; (void)time; (void)value;
	if (state == WL_POINTER_BUTTON_STATE_PRESSED)
		pull_finish(true);
}

/* Picker corner pull: warp the pointer to the window's corner; moving it
 * resizes, Enter or a click keeps the new size, Esc restores the old one. */
void
drag_pull(struct client *c)
{
	struct monitor *m;
	const struct swc_rectangle *g;
	int px, py;

	if (!c || !clientvalid(c) || !c->mon || d.kind != DRAG_NONE)
		return;
	m = c->mon;
	g = &m->scr->geometry;
	px = g->x + w2s(c->wx + c->ww, m->vx, m->zoom);
	py = g->y + w2s(c->wy + c->wh, m->vy, m->zoom);
	focus(c);
	swc_cursor_set_position(px * 256, py * 256);

	pulling = true;
	start(DRAG_SIZE, c, m, px, py);
	pulling = false;
	d.left = d.top = false;       /* always the bottom-right corner */
	d.pull = true;
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_ANY, XKB_KEY_Return, pull_key, NULL);
	swc_add_binding(SWC_BINDING_KEY, SWC_MOD_ANY, XKB_KEY_Escape, pull_key, NULL);
	swc_add_binding(SWC_BINDING_BUTTON, SWC_MOD_ANY, BTN_LEFT_, pull_button, NULL);
}

/* ---- the desktop itself: a plain button on empty space ---- */

void
desk_button(actionfn tap, const char *arg, uint32_t time, uint32_t value,
    uint32_t state)
{
	static bool fwd, down;
	static int x0, y0;
	int x, y;

	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
		/* A click while a window is still held would register as a click on that
		 * window (it is under the pointer), so release it instead. */
		if (d.kind != DRAG_NONE && !d.pull) {
			drag_end();
			fwd = false;
			down = false;
			if (tap)
				tap(arg);
			return;
		}
		drag_button(value);
		if (!pointer(&x, &y) || swc_window_at(x, y) || onpanel(x, y)) {
			fwd = true;
			swc_pointer_send_button(time, value, state);
			return;
		}
		fwd = false;
		down = true;
		x0 = x;
		y0 = y;
		drag_begin(DRAG_PAN);
		return;
	}
	if (fwd) {
		fwd = false;
		swc_pointer_send_button(time, value, state);
		return;
	}
	if (!down)
		return;
	down = false;
	if (!pointer(&x, &y)) {
		x = x0;
		y = y0;
	}
	{
		bool moved = abs(x - x0) > 4 || abs(y - y0) > 4;

		drag_end();
		if (!moved && tap)
			tap(arg);
	}
}
