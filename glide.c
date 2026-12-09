/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - glide.c: gliding, i.e. plane inertia and window lag.
 *
 * Releasing the plane while it moves gives it a velocity that decays
 * exponentially (glide_drag). Windows follow their plane position through a
 * damped spring: they lag behind, sway sideways by glide_swirl, overshoot
 * slightly and settle exactly on their plane coordinates. A thrown window
 * keeps its release velocity and is bent by the same sway field. One timer
 * drives everything and stops once all of it is at rest. */
#include <math.h>
#include <time.h>
#include <wayland-server-core.h>

#include "evern.h"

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
gliding(void)
{
	return animating;
}

static double
capv(double v, double zoom)
{
	double cap = (double)cfg.glide_max * 100.0 / zoom;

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
		f = exp(-dt / ((double)cfg.glide_drag / 1000.0));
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

/* thrown window: keeps its velocity and is bent by the sway field */
static bool
ride(struct client *c, double dt)
{
	double f = exp(-dt / ((double)cfg.glide_drag / 1000.0));

	c->gvx *= f;
	c->gvy *= f;
	c->fpx += c->gvx * dt;
	c->fpy += c->gvy * dt;
	c->wx = (int)lround(c->fpx);
	c->wy = (int)lround(c->fpy);
	if (fabs(c->gvx) < 12.0 * 100.0 / c->mon->zoom &&
	    fabs(c->gvy) < 12.0 * 100.0 / c->mon->zoom)
		c->gliding = false;
	return c->gliding;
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
		if (c->gliding)
			busy |= ride(c, dt);
		place(c);
	}
	animating = busy;
	if (busy)
		wl_event_source_timer_update(src, ms > 4 ? ms : 4);
	return 0;
}

void
glide_kick(void)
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
glide_stop(struct monitor *m)
{
	m->flow = m->chase = false;
	m->dvx = m->dvy = 0;
	m->tx = m->vx;
	m->ty = m->vy;
}

/* The plane was released while moving; velocity in screen px/s. */
void
glide_fling(struct monitor *m, double vx, double vy)
{
	if (!m)
		return;
	m->px = m->vx;
	m->py = m->vy;
	m->chase = false;
	m->flow = true;
	m->dvx = capv(vx * 100.0 / m->zoom, m->zoom);
	m->dvy = capv(vy * 100.0 / m->zoom, m->zoom);
	glide_kick();
}

/* A window was released while moving; velocity in screen px/s. */
void
glide_throw(struct client *c, double vx, double vy)
{
	if (!c || !c->mon)
		return;
	c->fpx = c->wx;
	c->fpy = c->wy;
	c->gvx = capv(vx * 100.0 / c->mon->zoom, c->mon->zoom);
	c->gvy = capv(vy * 100.0 / c->mon->zoom, c->mon->zoom);
	c->gliding = true;
	glide_kick();
}

/* Ease the viewport to a point on the plane. */
void
glide_to(struct monitor *m, int x, int y)
{
	if (!m)
		return;
	m->px = m->vx;
	m->py = m->vy;
	m->tx = x;
	m->ty = y;
	m->chase = m->flow = true;
	glide_kick();
}
