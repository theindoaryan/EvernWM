/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - branch.c: moving the viewport and pushed windows.
 *
 * A released plane keeps its velocity, which decays exponentially
 * (branch_drag); branch_to() eases to a point with a damped spring instead.
 * A window released while moving is pushed and slows the same way. One timer
 * drives all of it and stops once everything is at rest. */
#include <math.h>
#include <time.h>
#include <wayland-server-core.h>

#include "evern.h"
#include "util.h"

static struct wl_event_source *src;
static uint64_t last;
static bool animating;

uint64_t
nowms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

bool
moving(void)
{
	return animating;
}

static double
capv(double v, double zoom)
{
	double cap = (double)cfg.branch_max * 100.0 / zoom;

	return v > cap ? cap : v < -cap ? -cap : v;
}

/* the plane: coast on its velocity, or ease toward a target */
static bool
plane(struct monitor *m, double dt)
{
	double minv = 12.0 * 100.0 / m->zoom, f;
	int cx, cy;

	if (!m->flow)
		return false;
	if (m->chase) {
		const double w = 7.0;

		m->dvx += (w * w * (m->tx - m->px) - 2 * w * m->dvx) * dt;
		m->dvy += (w * w * (m->ty - m->py) - 2 * w * m->dvy) * dt;
	} else {
		f = exp(-dt / ((double)cfg.branch_drag / 1000.0));
		m->dvx *= f;
		m->dvy *= f;
	}
	m->px += m->dvx * dt;
	m->py += m->dvy * dt;
	if (!m->chase) {      /* clamp so the plane can't coast past the windows */
		cx = (int)lround(m->px);
		cy = (int)lround(m->py);
		clampview(m, &cx, &cy);
		if (cx != (int)lround(m->px)) { m->px = cx; m->dvx = 0; }
		if (cy != (int)lround(m->py)) { m->py = cy; m->dvy = 0; }
	}
	m->vx = (int)lround(m->px);
	m->vy = (int)lround(m->py);
	if (fabs(m->dvx) < minv && fabs(m->dvy) < minv &&
	    (!m->chase || (fabs(m->tx - m->px) < 1 && fabs(m->ty - m->py) < 1))) {
		if (m->chase) {
			m->vx = m->tx;
			m->vy = m->ty;
		}
		m->flow = m->chase = false;
		m->dvx = m->dvy = 0;
		return false;
	}
	return true;
}

/* pushed window: keeps its release velocity and slows down */
static bool
ride(struct client *c, double dt)
{
	double f = exp(-dt / ((double)cfg.branch_drag / 1000.0));

	c->gvx *= f;
	c->gvy *= f;
	c->fpx += c->gvx * dt;
	c->fpy += c->gvy * dt;
	c->wx = (int)lround(c->fpx);
	c->wy = (int)lround(c->fpy);
	if (fabs(c->gvx) < 12.0 * 100.0 / c->mon->zoom &&
	    fabs(c->gvy) < 12.0 * 100.0 / c->mon->zoom)
		c->pushed = false;
	return c->pushed;
}

static int
tick(void *data)
{
	struct monitor *m;
	struct client *c;
	uint64_t t = nowms();
	double dt = (double)(t - last) / 1000.0;
	bool busy = drag_active();
	int ms = 16;            /* ~60 fps */

	(void)data;
	last = t;
	dt = dt > 0.05 ? 0.05 : dt < 0.001 ? 0.001 : dt;
	for (m = monitors; m; m = m->next) {
		busy |= plane(m, dt);
	}
	drag_follow();          /* a held window moves with the plane, without lag */
	for (c = clients; c; c = c->next) {
		if (!c->mon || c->native || c->picker || c->fullscreen)
			continue;
		if (c->pushed)
			busy |= ride(c, dt);
		place(c);
	}
	animating = busy;
	if (busy)
		wl_event_source_timer_update(src, ms > 4 ? ms : 4);
	return 0;
}

void
branch_kick(void)
{
	animating = true;
	if (!src)
		src = wl_event_loop_add_timer(
		    wl_display_get_event_loop(display), tick, NULL);
	if (src) {
		last = nowms();
		wl_event_source_timer_update(src, 4);
	}
}

void
branch_stop(struct monitor *m)
{
	m->flow = m->chase = false;
	m->dvx = m->dvy = 0;
	m->tx = m->vx;
	m->ty = m->vy;
}

/* The plane was released while moving; velocity in screen px/s. */
void
branch_fling(struct monitor *m, double vx, double vy)
{
	if (!m)
		return;
	m->px = m->vx;
	m->py = m->vy;
	m->chase = false;
	m->flow = true;
	m->dvx = capv(vx * 100.0 / m->zoom, m->zoom);
	m->dvy = capv(vy * 100.0 / m->zoom, m->zoom);
	branch_kick();
}

/* A window was released while moving; velocity in screen px/s. */
void
branch_throw(struct client *c, double vx, double vy)
{
	if (!c || !c->mon)
		return;
	c->fpx = c->wx;
	c->fpy = c->wy;
	c->gvx = capv(vx * 100.0 / c->mon->zoom, c->mon->zoom);
	c->gvy = capv(vy * 100.0 / c->mon->zoom, c->mon->zoom);
	c->pushed = true;
	branch_kick();
}

/* Ease the viewport to a point on the plane. */
void
branch_to(struct monitor *m, int x, int y)
{
	if (!m)
		return;
	m->px = m->vx;
	m->py = m->vy;
	m->tx = x;
	m->ty = y;
	m->chase = m->flow = true;
	branch_kick();
}

/* Zoom about the screen center, resizing and moving windows to match.
 * neuswc can't scale a buffer a client has already drawn. */
void
branch_zoom(struct monitor *m, int z)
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
	branch_stop(m);
	m->vx = m->tx = cx - vw / 2;
	m->vy = m->ty = cy - vh / 2;
	arrange(m);
}

void
branch_center(struct client *c)
{
	int vw, vh;

	if (!c || !c->mon)
		return;
	viewsize(c->mon, &vw, &vh);
	branch_to(c->mon, c->wx + c->ww / 2 - vw / 2, c->wy + c->wh / 2 - vh / 2);
}

void
branch_focus(struct client *c)
{
	if (!c)
		return;
	focus(c);
	branch_center(c);
}

/* Set the viewport at once, without easing. */
void
branch_view(struct monitor *m, int zoom, int vx, int vy)
{
	if (!m)
		return;
	branch_stop(m);
	m->zoom = clampi(zoom, ZOOM_MIN, ZOOM_MAX);
	m->vx = m->tx = vx;
	m->vy = m->ty = vy;
	arrange(m);
}

/* Zoom out (never in past 100%) so that all of these windows fit, and move
 * there: at once if jump, else eased. */
void
branch_fit(struct client **cl, int n, bool jump)
{
	struct monitor *m = n ? cl[0]->mon : NULL;
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0, vw, vh, z, i;

	if (!m)
		return;
	for (i = 0; i < n; i++) {
		if (!i || cl[i]->wx < x0) x0 = cl[i]->wx;
		if (!i || cl[i]->wy < y0) y0 = cl[i]->wy;
		if (!i || cl[i]->wx + cl[i]->ww > x1) x1 = cl[i]->wx + cl[i]->ww;
		if (!i || cl[i]->wy + cl[i]->wh > y1) y1 = cl[i]->wy + cl[i]->wh;
	}
	x0 -= 60; y0 -= 60; x1 += 60; y1 += 60;
	z = (int)m->scr->geometry.width * 100 / (x1 - x0);
	if ((int)m->scr->geometry.height * 100 / (y1 - y0) < z)
		z = (int)m->scr->geometry.height * 100 / (y1 - y0);
	z = clampi(z, ZOOM_MIN, 100);
	vw = (int)m->scr->geometry.width * 100 / z;
	vh = (int)m->scr->geometry.height * 100 / z;
	if (jump) {
		branch_view(m, z, (x0 + x1) / 2 - vw / 2, (y0 + y1) / 2 - vh / 2);
		return;
	}
	branch_zoom(m, z);
	viewsize(m, &vw, &vh);
	branch_to(m, (x0 + x1) / 2 - vw / 2, (y0 + y1) / 2 - vh / 2);
}
