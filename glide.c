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

#define WAKE_MAX 170.0      /* maximum lag behind the nominal position, screen px (soft cap) */
#define ZETA     0.62       /* underdamped: a little overshoot before settling */

static struct wl_event_source *src;
static uint64_t last;
static double flowt;        /* animation time in seconds; drives the sway */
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
	double a = cfg.glide_swirl / 100.0 * 0.9 *
	    sin(flowt * 0.8 + c->fpx * 0.002 + c->fpy * 0.003) * dt;
	double vx = c->gvx * cos(a) - c->gvy * sin(a);
	double vy = c->gvx * sin(a) + c->gvy * cos(a);

	c->gvx = vx * f;
	c->gvy = vy * f;
	c->fpx += c->gvx * dt;
	c->fpy += c->gvy * dt;
	c->wx = (int)lround(c->fpx);
	c->wy = (int)lround(c->fpy);
	if (fabs(c->gvx) < 12.0 * 100.0 / c->mon->zoom &&
	    fabs(c->gvy) < 12.0 * 100.0 / c->mon->zoom)
		c->gliding = false;
	return c->gliding;
}

/* window follower: a spring toward the window's nominal screen position, */
static bool
wake(struct client *c, double dt)
{
	const struct monitor *m = c->mon;
	double sx = (c->wx - m->vx) * m->zoom / 100.0;
	double sy = (c->wy - m->vy) * m->zoom / 100.0;
	double w = 13.0 - 7.0 * fmin(1.0, (double)c->ww * c->wh / 1.0e6);
	double k, vx, vy, ox, oy, n;

	if (!c->wet) {
		c->dx = c->sx = sx;
		c->dy = c->sy = sy;
		c->dvx = c->dvy = 0;
		c->wet = true;
	}
	vx = (sx - c->sx) / dt;
	vy = (sy - c->sy) / dt;
	c->sx = sx;
	c->sy = sy;
	vx = vx > 12000 ? 12000 : vx < -12000 ? -12000 : vx;
	vy = vy > 12000 ? 12000 : vy < -12000 ? -12000 : vy;
	k = cfg.glide_swirl / 100.0 * 0.3 * w *
	    sin(flowt * 1.7 + c->wx * 0.003 + c->wy * 0.005);
	c->dvx += (w * w * (sx - c->dx) - 2 * ZETA * w * c->dvx - k * vy) * dt;
	c->dvy += (w * w * (sy - c->dy) - 2 * ZETA * w * c->dvy + k * vx) * dt;
	c->dx += c->dvx * dt;
	c->dy += c->dvy * dt;
	ox = c->dx - sx;
	oy = c->dy - sy;
	n = hypot(ox, oy);
	if (n > 4 * WAKE_MAX) {         /* hard limit on how far a window can lag */
		c->dx = sx + ox * 4 * WAKE_MAX / n;
		c->dy = sy + oy * 4 * WAKE_MAX / n;
	}
	if (n > 0.01) {                 /* soft-cap large lags */
		double f = WAKE_MAX * tanh(n / WAKE_MAX) / n;

		ox *= f;
		oy *= f;
	}
	if (n < 0.35 && fabs(c->dvx) < 4 && fabs(c->dvy) < 4 &&
	    fabs(vx) < 4 && fabs(vy) < 4) {   /* at rest: snap to the exact position */
		c->dx = sx;
		c->dy = sy;
		c->dvx = c->dvy = c->ox = c->oy = 0;
		return false;
	}
	c->ox = ox;
	c->oy = oy;
	return true;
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
	flowt += dt;
	for (m = monitors; m; m = m->next) {
		busy |= plane(m, dt);
	}
	drag_follow();          /* a held window moves with the plane, without lag */
	for (c = clients; c; c = c->next) {
		if (!c->mon || c->native || c->picker || c->fullscreen)
			continue;
		if (c->gliding)
			busy |= ride(c, dt);
		busy |= wake(c, dt);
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
