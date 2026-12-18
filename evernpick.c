/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - evernpick.c: the overlay client. Over the desktop it draws the
 * survey (a dotted plane grid with rulers, and a dashed box where your screen
 * was), the trail (the path your attention walked from window to window, as
 * marching dashes that fade with age by dithering, like rio's grey), the rings
 * of your tabs, and reports clicks. It also draws the tab strip.
 *
 * stdin, from evern, one line each, a batch ending with "end":
 *   head TEXT | win ID X Y W H TITLE (screen px; ID 1 is the newest window)
 *   view OX OY ZOOM (where the plane's origin is on this overlay, and the scale in %)
 *   home X Y W H (where the screen was) | trail N (draw the trail through the first N windows)
 *   ring N A B C ... (tab N and its windows) | reset (drop the rings)
 * Usage: evernpick MODE W H SEL BG FG HL HLFG INNER OUTER INK TAB INNERW OUTERW VEIL
 * MODE is go (click, press a digit, or arrows and Enter: prints "go ID"), link
 * (two clicks print "link A B") or strip (a small panel, click to print
 * "go ID"). INK is the survey and trail color. VEIL is the tint over the
 * desktop, aarrggbb. Esc or a right click closes. */
#include <math.h>
#include <poll.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "spleen16.h"

#define FW 8
#define FH 16
#define MAXN 64
#define MAXR 4
#define PI 3.14159265358979

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct wl_seat *seat;
static struct wl_surface *surf;
static struct wl_display *dpy;
static struct wl_buffer *wbuf[2];
static uint32_t *pix[2], *px;
static int busy[2];
static double bt[2];            /* when each buffer was sent */

static int W, H, sel, innerw, outerw, done = -1, configured, inited, dirty = 1;
static int linking, strip, linkfrom = -1, hover = -1, cur = -1, ptx, pty, stdin_open = 1;
static int vox, voy, vzoom = 100, hashome, hx, hy, hw, hh, trailn;
static uint32_t cbg, cfg_, chl, chlfg, cin, cout, cink, ctab, veil;
static char head[160], ib[8192];
static size_t il;
static double now, kick = -100;
static struct { int id, x, y, w, h; char title[64]; } nd[MAXN];
static struct { int num, n, m[8]; } rg[MAXR];
static int nn, nr;

static uint32_t
hex(const char *s)
{
	return 0xff000000u | (uint32_t)strtoul(s, NULL, 16);
}

static uint32_t
premul(const char *s)           /* aarrggbb with straight alpha */
{
	uint32_t v = (uint32_t)strtoul(s, NULL, 16), a = v >> 24;

	return a << 24 | ((v >> 16 & 255) * a / 255) << 16 |
	    ((v >> 8 & 255) * a / 255) << 8 | (v & 255) * a / 255;
}

static void
fill(int x, int y, int w, int h, uint32_t c)
{
	int i, j;

	for (j = y; j < y + h; j++)
		for (i = x; i < x + w; i++)
			if (i >= 0 && j >= 0 && i < W && j < H)
				px[j * W + i] = c;
}

static void
text(int x, int y, const char *s, uint32_t c)
{
	int r, b;

	for (; *s; s++, x += FW) {
		unsigned char ch = (unsigned char)*s;
		const unsigned char *g;

		if (ch < 0x20 || ch > 0x7e)
			ch = '?';
		g = sp_8x16 + (size_t)(ch - 0x20) * FH;
		for (r = 0; r < FH; r++)
			for (b = 0; b < FW; b++)
				if (g[r] & (0x80 >> b) && x + b >= 0 && x + b < W && y + r >= 0 && y + r < H)
					px[(y + r) * W + x + b] = c;
	}
}

static int
nodeat(int x, int y)
{
	int i;

	for (i = nn - 1; i >= 0; i--)
		if (x >= nd[i].x && x < nd[i].x + nd[i].w && y >= nd[i].y && y < nd[i].y + nd[i].h)
			return i;
	return -1;
}

/* Ink on the desktop: never drawn over a window, so the survey and the trail
 * run behind the windows, not across them. */
static void
dot(int x, int y, int t, uint32_t c)
{
	if (nodeat(x, y) < 0)
		fill(x - t / 2, y - t / 2, t, t, c);
}

static void
line(int x0, int y0, int x1, int y1, int t, uint32_t c)
{
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy, e2;

	for (;;) {
		dot(x0, y0, t, c);
		if (x0 == x1 && y0 == y1)
			break;
		e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

/* Plan 9 grey is dither: a 4x4 ordered pattern turns "how much" (0 to 16) into
 * which pixels get ink. */
static const unsigned char bayer[16] = {
	 0,  8,  2, 10,
	12,  4, 14,  6,
	 3, 11,  1,  9,
	15,  7, 13,  5,
};

static void
shade(int x, int y, int t, int lvl, uint32_t c)
{
	int i, j;

	if (nodeat(x, y) >= 0)
		return;
	for (j = y - t / 2; j < y - t / 2 + t; j++)
		for (i = x - t / 2; i < x - t / 2 + t; i++)
			if (bayer[(j & 3) * 4 + (i & 3)] < lvl && i >= 0 && j >= 0 && i < W && j < H)
				px[j * W + i] = c;
}

/* Text with a halo, for labels that sit straight on the desktop. */
static void
label(int x, int y, const char *s, uint32_t c)
{
	text(x - 1, y, s, cbg);
	text(x + 1, y, s, cbg);
	text(x, y - 1, s, cbg);
	text(x, y + 1, s, cbg);
	text(x, y, s, c);
}

/* How hard the rings are swaying: 1 at rest, a damped kick after a link. */
static double
boost(void)
{
	double d = now - kick;

	return d > 3 ? 1 : 1 + 2.2 * exp(-4 * d) * cos(16 * d);
}

/* The survey: a dotted grid of the plane, with a plus at every major line,
 * rulers along the top and left edges, and a mark where the plane's origin is.
 * It is drawn at the plane's real scale, so it tells you how far things are. */
static void
survey(void)
{
	static const int steps[] = { 100, 200, 250, 500, 1000, 2000, 2500, 5000, 10000, 20000, 50000 };
	double z = vzoom / 100.0;
	int step = steps[sizeof(steps) / sizeof(steps[0]) - 1], minor, k, i, j, x, y, n0, m0, tk;
	char t[16];

	for (k = 0; k < (int)(sizeof(steps) / sizeof(steps[0])); k++)
		if (steps[k] * z >= 110) {
			step = steps[k];
			break;
		}
	minor = step / 5;
	n0 = (int)floor((0 - vox) / z / minor);
	m0 = (int)floor((0 - voy) / z / minor);
	for (i = n0; (x = vox + (int)lround(i * minor * z)) < W; i++) {
		tk = i % 5 == 0 ? 10 : 5;
		fill(x, 0, 1, tk, cink);
		if (i % 5 == 0 && x >= 0 && x < W) {
			snprintf(t, sizeof(t), "%d", i * minor);
			label(x + 4, tk, t, cink);
		}
		for (j = m0; (y = voy + (int)lround(j * minor * z)) < H; j++) {
			if (i % 5 == 0 && j % 5 == 0) {         /* a major crossing: a plus */
				dot(x, y, 1, cink);
				for (k = 1; k <= 3; k++) {
					dot(x - k, y, 1, cink);
					dot(x + k, y, 1, cink);
					dot(x, y - k, 1, cink);
					dot(x, y + k, 1, cink);
				}
			} else {
				dot(x, y, 1, cink);
			}
		}
	}
	for (j = m0; (y = voy + (int)lround(j * minor * z)) < H; j++) {
		tk = j % 5 == 0 ? 10 : 5;
		fill(0, y, tk, 1, cink);
		if (j % 5 == 0 && y >= 0 && y < H) {
			snprintf(t, sizeof(t), "%d", j * minor);
			label(tk + 4, y + 3, t, cink);
		}
	}
	if (vox >= 8 && voy >= 8 && vox < W - 8 && voy < H - 8) {   /* the origin */
		for (k = -8; k <= 8; k++) {
			dot(vox + k, voy, 2, cink);
			dot(vox, voy + k, 2, cink);
		}
		if (nodeat(vox + 10, voy + 14) < 0)
			label(vox + 10, voy + 6, "0,0", cink);
	}
}

/* A dashed rectangle, the way rio shows a sweep: 6 on, 4 off, creeping. */
static void
dashed(int x, int y, int w, int h, uint32_t c)
{
	int o = (int)(now * 10) % 10, i;

	for (i = 0; i < w; i++)
		if ((i + o) % 10 < 6) {
			fill(x + i, y, 1, 2, c);
			fill(x + i, y + h - 2, 1, 2, c);
		}
	for (i = 0; i < h; i++)
		if ((i + o) % 10 < 6) {
			fill(x, y + i, 2, 1, c);
			fill(x + w - 2, y + i, 2, 1, c);
		}
}

static bool
inside(int i, double x, double y)
{
	return x >= nd[i].x && x < nd[i].x + nd[i].w && y >= nd[i].y && y < nd[i].y + nd[i].h;
}

/* One leg of the trail, from window a (older) to window b (newer): a shallow
 * arc whose dashes crawl toward b, fainter the older the leg, with an arrowhead
 * where it reaches b. Dashes are hidden behind windows like everything else. */
static void
leg(int a, int b, int lvl)
{
	double ax = nd[a].x + nd[a].w / 2.0, ay = nd[a].y + nd[a].h / 2.0;
	double bx = nd[b].x + nd[b].w / 2.0, by = nd[b].y + nd[b].h / 2.0;
	double dx = bx - ax, dy = by - ay, len = hypot(dx, dy), bow, cx, cy;
	double x, y, lx = ax, ly = ay, s = 0, u, ex = 0, ey = 0, tx = 0, ty = 0, ph;
	int n, i, found = 0, was = 0;

	if (len < 2)
		return;
	bow = len * 0.16 * ((a + b) & 1 ? 1 : -1);
	cx = (ax + bx) / 2 - dy / len * bow;
	cy = (ay + by) / 2 + dx / len * bow;
	n = (int)(len / 2) + 8;
	ph = now * 30;                                  /* the dashes' speed, px/s */
	for (i = 1; i <= n; i++) {
		u = (double)i / n;
		x = (1 - u) * (1 - u) * ax + 2 * u * (1 - u) * cx + u * u * bx;
		y = (1 - u) * (1 - u) * ay + 2 * u * (1 - u) * cy + u * u * by;
		s += hypot(x - lx, y - ly);
		if (fmod(s - ph + 4096.0, 16.0) < 9.0)
			shade((int)x, (int)y, lvl >= 12 ? 3 : 2, lvl, cink);
		if (!found && !was && inside(b, x, y)) {
			ex = lx; ey = ly; tx = x - lx; ty = y - ly;
			found = 1;
		}
		was = inside(b, x, y);
		lx = x;
		ly = y;
	}
	if (found && hypot(tx, ty) > 0) {               /* the arrowhead: two short strokes */
		double nx = tx / hypot(tx, ty), ny = ty / hypot(tx, ty);
		const double c0 = 0.866, s0 = 0.5;

		line((int)ex, (int)ey, (int)(ex - 9 * (nx * c0 - ny * s0)), (int)(ey - 9 * (ny * c0 + nx * s0)), 2, cink);
		line((int)ex, (int)ey, (int)(ex - 9 * (nx * c0 + ny * s0)), (int)(ey - 9 * (ny * c0 - nx * s0)), 2, cink);
	}
}

/* The trail through the newest windows: 1 is now, 2 is where you were before,
 * and so on. Each leg points toward the more recent window. */
static void
trail(void)
{
	int k = trailn < nn ? trailn : nn, i;

	for (i = 0; i + 1 < k; i++)
		leg(i + 1, i, k < 3 ? 16 : 16 - 11 * i / (k - 2));
}

/* A tab: a thin ring through its windows with a hub in the middle and a dot
 * orbiting at 14 degrees a second. */
static void
ring(int r)
{
	double cx = 0, cy = 0, rad = 0, a, rr, lx = 0, ly = 0, ph = r * 1.7, x, y;
	int i;

	for (i = 0; i < rg[r].n; i++) {
		cx += nd[rg[r].m[i]].x + nd[rg[r].m[i]].w / 2.0;
		cy += nd[rg[r].m[i]].y + nd[rg[r].m[i]].h / 2.0;
	}
	cx /= rg[r].n;
	cy /= rg[r].n;
	for (i = 0; i < rg[r].n; i++)
		rad += hypot(nd[rg[r].m[i]].x + nd[rg[r].m[i]].w / 2.0 - cx,
		    nd[rg[r].m[i]].y + nd[rg[r].m[i]].h / 2.0 - cy);
	rad = rad / rg[r].n < 30 ? 30 : rad / rg[r].n;
	for (i = 0; i <= 72; i++) {
		a = 2 * PI * i / 72;
		rr = rad + boost() * (2.5 * sin(5 * a + now * 0.7 + ph) + 1.5 * sin(3 * a - now * 0.5));
		x = cx + rr * cos(a);
		y = cy + rr * sin(a);
		if (i)
			line((int)lx, (int)ly, (int)x, (int)y, 2, ctab);
		lx = x;
		ly = y;
	}
	a = now * 0.2443 + ph;                                  /* the orbiting dot */
	fill((int)(cx + rad * cos(a)) - 3, (int)(cy + rad * sin(a)) - 3, 6, 6, ctab);
	fill((int)(cx + 3 * cos(now * 0.3 + ph)) - 3, (int)(cy + 3 * sin(now * 0.3 + ph)) - 3, 6, 6, ctab);
}

/* A framed label in the earth palette. */
static void
panel(int x, int y, int w, int h, uint32_t body, uint32_t edge)
{
	fill(x, y, w, h, edge);
	fill(x + outerw, y + outerw, w - 2 * outerw, h - 2 * outerw, cin);
	fill(x + innerw + outerw, y + innerw + outerw, w - 2 * (innerw + outerw),
	    h - 2 * (innerw + outerw), body);
}

static void
paint(void)
{
	int bw = innerw + outerw, i, j, w;
	char t[64];

	if (strip) {                    /* an opaque panel: the heading, then one box per app */
		panel(0, 0, W, H, cbg, cout);
		text(bw + 8, bw + 4, head, cfg_);
		for (i = 0; i < nn; i++) {
			uint32_t body = i == sel ? chl : cbg;

			panel(nd[i].x, nd[i].y, nd[i].w, nd[i].h, body, i == hover ? chl : cout);
			text(nd[i].x + bw + 8, nd[i].y + (nd[i].h - FH) / 2, nd[i].title,
			    body == chl ? chlfg : cfg_);
		}
		return;
	}
	fill(0, 0, W, H, veil);
	survey();
	if (trailn >= 2)
		trail();
	for (i = 0; i < nr; i++)
		if (rg[i].n >= 2)
			ring(i);
	for (i = 0; i < nn; i++)        /* outline the window under the pointer or the keyboard's choice, the focused one, the pending one */
		if (i == hover || i == cur || i == sel || i == linkfrom) {
			uint32_t c = i == hover || i == cur || i == linkfrom ? chl : cout;
			int t = i == linkfrom ? 4 : 3;

			fill(nd[i].x - 1, nd[i].y - 1, nd[i].w + 2, t, c);
			fill(nd[i].x - 1, nd[i].y + nd[i].h - t + 1, nd[i].w + 2, t, c);
			fill(nd[i].x - 1, nd[i].y - 1, t, nd[i].h + 2, c);
			fill(nd[i].x + nd[i].w - t + 1, nd[i].y - 1, t, nd[i].h + 2, c);
		}
	if (hashome) {                  /* where the screen was, and a tag for it */
		dashed(hx, hy, hw, hh, cink);
		w = 8 * 8 + 16;
		panel(hx + 6, hy + hh - 30, w, 24, cbg, cout);
		text(hx + 6 + 8, hy + hh - 30 + 4, "was here", cfg_);
	}
	for (i = 0; i < nn; i++) {      /* a number on every window: 1 is newest, and it is the key that goes there */
		uint32_t body = i == sel ? chl : cbg;

		snprintf(t, sizeof(t), "%d", nd[i].id);
		w = (int)strlen(t) * FW + 16;
		panel(nd[i].x + 6, nd[i].y + 6, w, 24, body, cout);
		text(nd[i].x + 6 + 8, nd[i].y + 6 + 4, t, body == chl ? chlfg : cfg_);
		for (j = 0; j < nr; j++) {  /* and the tab it is in, after it */
			int m;

			for (m = 0; m < rg[j].n; m++)
				if (rg[j].m[m] == i) {
					snprintf(t, sizeof(t), "T%d", rg[j].num);
					panel(nd[i].x + 6 + w + 4, nd[i].y + 6, 32, 24, cbg, cout);
					text(nd[i].x + 6 + w + 4 + 8, nd[i].y + 6 + 4, t, cfg_);
				}
		}
	}
	w = (int)strlen(head) * FW + 24;
	panel((W - w) / 2, 8, w, 30, cbg, cout);
	text((W - w) / 2 + 12, 8 + 7, head, cfg_);
}

static void
frame(void)
{
	/* a buffer the compositor has not released for 100 ms is taken back anyway */
	int b = !busy[0] ? 0 : !busy[1] ? 1 : now - bt[0] > 0.1 || now - bt[1] > 0.1 ? bt[0] < bt[1] ? 0 : 1 : -1;

	if (b < 0 || !configured || !inited)
		return;
	px = pix[b];
	paint();
	busy[b] = 1;
	bt[b] = now;
	wl_surface_attach(surf, wbuf[b], 0, 0);
	wl_surface_damage(surf, 0, 0, W, H);
	wl_surface_commit(surf);
	dirty = 0;
}

static void
buf_release(void *d, struct wl_buffer *b)
{
	(void)d;
	busy[b == wbuf[1]] = 0;
}

static const struct wl_buffer_listener bl = { buf_release };

static void
setup(void)
{
	char path[256];
	const char *run = getenv("XDG_RUNTIME_DIR");
	struct wl_shm_pool *pool;
	uint32_t *map;
	int fd, i, size = W * H * 4;

	snprintf(path, sizeof(path), "%s/evernpick-XXXXXX", run ? run : "/tmp");
	fd = mkstemp(path);
	if (fd < 0)
		exit(1);
	unlink(path);
	if (ftruncate(fd, 2 * size) < 0)
		exit(1);
	map = mmap(NULL, (size_t)(2 * size), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED)
		exit(1);
	pool = wl_shm_create_pool(shm, fd, 2 * size);
	for (i = 0; i < 2; i++) {
		pix[i] = map + (size_t)i * W * H;
		wbuf[i] = wl_shm_pool_create_buffer(pool, i * size, W, H, W * 4, WL_SHM_FORMAT_ARGB8888);
		wl_buffer_add_listener(wbuf[i], &bl, NULL);
	}
	wl_shm_pool_destroy(pool);
	close(fd);
}

/* A click (or a digit key) on window i, or on nothing (-1). */
static void
click(int i)
{
	if (i < 0) {
		if (!linking)
			done = 0;
		linkfrom = -1;
	} else if (!linking) {
		printf("go %d\n", nd[i].id);
		fflush(stdout);
		done = 1;
	} else if (linkfrom < 0 || linkfrom == i) {
		linkfrom = linkfrom == i ? -1 : i;
	} else {
		printf("link %d %d\n", nd[linkfrom].id, nd[i].id);
		fflush(stdout);
		linkfrom = -1;
	}
	dirty = 1;
}

/* Arrow keys: move the keyboard's choice to the nearest window that way, the
 * same rule as a hop. The first press starts from the focused window. */
static void
step(int dx, int dy)
{
	long rx, ry, fwd, perp, score, bs = 0, cx, cy;
	int i, best = -1;

	if (cur < 0 && sel >= 0 && sel < nn) {
		cur = sel;
		dirty = 1;
		return;
	}
	if (cur < 0)
		return;
	cx = nd[cur].x + nd[cur].w / 2;
	cy = nd[cur].y + nd[cur].h / 2;
	for (i = 0; i < nn; i++) {
		if (i == cur)
			continue;
		rx = nd[i].x + nd[i].w / 2 - cx;
		ry = nd[i].y + nd[i].h / 2 - cy;
		fwd = rx * dx + ry * dy;
		perp = labs(rx * dy) + labs(ry * dx);
		if (fwd <= 0)
			continue;
		score = fwd + 2 * perp;
		if (best < 0 || score < bs) {
			best = i;
			bs = score;
		}
	}
	if (best >= 0) {
		cur = best;
		dirty = 1;
	}
}

/* The listeners we have no use for. They are called with extra arguments,
 * which is harmless on every ABI Evern runs on. */
static void nop(void) {}
#define NOP ((void *)nop)

static void
kb_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st)
{
	(void)d; (void)k; (void)s; (void)t;
	if (st != WL_KEYBOARD_KEY_STATE_PRESSED)
		return;
	if (key == 1)
		done = 0;                                       /* Esc */
	else if (key >= 2 && key <= 10 && (int)key - 2 < nn)
		click((int)key - 2);                            /* 1..9 */
	else if (key == 105 || key == 35)
		step(-1, 0);                                    /* Left, h */
	else if (key == 106 || key == 38)
		step(1, 0);                                     /* Right, l */
	else if (key == 103 || key == 37)
		step(0, -1);                                    /* Up, k */
	else if (key == 108 || key == 36)
		step(0, 1);                                     /* Down, j */
	else if ((key == 28 || key == 96) && cur >= 0)
		click(cur);                                     /* Enter */
}

static const struct wl_keyboard_listener kbl = {
	NOP, NOP, NOP, kb_key, NOP, NOP
};

static void
pt_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	int h;

	(void)d; (void)p; (void)t;
	ptx = wl_fixed_to_int(x);
	pty = wl_fixed_to_int(y);
	h = nodeat(ptx, pty);
	if (h != hover) {
		hover = h;
		if (h >= 0)
			cur = h;
		dirty = 1;
	}
}

static void
pt_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st)
{
	(void)d; (void)p; (void)s; (void)t;
	if (st != WL_POINTER_BUTTON_STATE_PRESSED)
		return;
	if (b == 0x111)                                         /* right button */
		done = 0;
	else
		click(nodeat(ptx, pty));
}

static const struct wl_pointer_listener ptl = {
	.enter = NOP, .leave = NOP, .motion = pt_motion, .button = pt_button, .axis = NOP,
};

static void
seat_caps(void *d, struct wl_seat *s, uint32_t caps)
{
	(void)d;
	if (caps & WL_SEAT_CAPABILITY_KEYBOARD)
		wl_keyboard_add_listener(wl_seat_get_keyboard(s), &kbl, NULL);
	if (caps & WL_SEAT_CAPABILITY_POINTER)
		wl_pointer_add_listener(wl_seat_get_pointer(s), &ptl, NULL);
}

static const struct wl_seat_listener seatl = { seat_caps, NOP };

static void
wm_ping(void *d, struct xdg_wm_base *b, uint32_t s)
{
	(void)d;
	xdg_wm_base_pong(b, s);
}

static const struct xdg_wm_base_listener wml = { wm_ping };

static void
xs_configure(void *d, struct xdg_surface *x, uint32_t serial)
{
	(void)d;
	xdg_surface_ack_configure(x, serial);
	if (!configured) {
		configured = 1;
		setup();
	}
}

static const struct xdg_surface_listener xsl = { xs_configure };

static void
tl_close(void *d, struct xdg_toplevel *t)
{
	(void)d; (void)t;
	done = 0;
}

static const struct xdg_toplevel_listener tll = { .configure = NOP, .close = tl_close };

static void
reg_global(void *d, struct wl_registry *r, uint32_t name, const char *i, uint32_t v)
{
	(void)d;
	if (!strcmp(i, "wl_compositor"))
		comp = wl_registry_bind(r, name, &wl_compositor_interface, 1);
	else if (!strcmp(i, "wl_shm"))
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (!strcmp(i, "xdg_wm_base"))
		wm = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
	else if (!strcmp(i, "wl_seat"))
		seat = wl_registry_bind(r, name, &wl_seat_interface, v < 4 ? v : 4);
}

static const struct wl_registry_listener regl = { reg_global, NOP };

static void
handle(char *ln)
{
	int n, k;
	char *p;

	if (!strncmp(ln, "head ", 5)) {
		snprintf(head, sizeof(head), "%s", ln + 5);
	} else if (!strncmp(ln, "win ", 4) && nn < MAXN) {
		if (sscanf(ln + 4, "%d %d %d %d %d %n", &nd[nn].id, &nd[nn].x, &nd[nn].y,
		    &nd[nn].w, &nd[nn].h, &n) == 5) {
			snprintf(nd[nn].title, sizeof(nd[nn].title), "%s", ln + 4 + n);
			nn++;
		}
	} else if (!strncmp(ln, "view ", 5)) {
		sscanf(ln + 5, "%d %d %d", &vox, &voy, &vzoom);
		if (vzoom < 1)
			vzoom = 100;
	} else if (!strncmp(ln, "home ", 5)) {
		hashome = sscanf(ln + 5, "%d %d %d %d", &hx, &hy, &hw, &hh) == 4 && hw > 4 && hh > 4;
	} else if (!strncmp(ln, "trail ", 6)) {
		trailn = atoi(ln + 6);
	} else if (!strncmp(ln, "ring ", 5) && nr < MAXR) {
		rg[nr].n = 0;
		rg[nr].num = (int)strtol(ln + 5, &p, 10);
		while (rg[nr].n < 8 && (k = (int)strtol(p, &p, 10)) > 0 && k <= nn)
			rg[nr].m[rg[nr].n++] = k - 1;
		nr++;
	} else if (!strcmp(ln, "reset")) {
		nr = 0;
		kick = now;
	} else if (!strcmp(ln, "end")) {
		inited = 1;
		dirty = 1;
	}
}

/* Read what Evern has sent; a partial line waits for the rest. */
static void
pump(void)
{
	ssize_t r = read(0, ib + il, sizeof(ib) - 1 - il);
	char *nl;

	if (r == 0)
		stdin_open = 0;
	if (r <= 0)
		return;
	il += (size_t)r;
	ib[il] = '\0';
	while ((nl = strchr(ib, '\n'))) {
		*nl = '\0';
		handle(ib);
		memmove(ib, nl + 1, strlen(nl + 1) + 1);
	}
	il = strlen(ib);
}

static double
clock_s(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

int
main(int argc, char **argv)
{
	struct wl_registry *reg;
	struct xdg_surface *xs;
	struct xdg_toplevel *tl;
	struct pollfd pf[2];
	double last = 0;
	int ms;

	if (argc < 16)
		return 2;
	linking = !strcmp(argv[1], "link");
	strip = !strcmp(argv[1], "strip");
	W = atoi(argv[2]); H = atoi(argv[3]); sel = atoi(argv[4]);
	cbg = hex(argv[5]); cfg_ = hex(argv[6]); chl = hex(argv[7]);
	chlfg = hex(argv[8]); cin = hex(argv[9]); cout = hex(argv[10]);
	cink = hex(argv[11]); ctab = hex(argv[12]);
	innerw = atoi(argv[13]); outerw = atoi(argv[14]);
	veil = premul(argv[15]);
	fcntl(0, F_SETFL, O_NONBLOCK);

	dpy = wl_display_connect(NULL);
	if (!dpy)
		return 2;
	reg = wl_display_get_registry(dpy);
	wl_registry_add_listener(reg, &regl, NULL);
	wl_display_roundtrip(dpy);
	if (!comp || !shm || !wm)
		return 2;
	xdg_wm_base_add_listener(wm, &wml, NULL);
	if (seat)
		wl_seat_add_listener(seat, &seatl, NULL);
	surf = wl_compositor_create_surface(comp);
	xs = xdg_wm_base_get_xdg_surface(wm, surf);
	xdg_surface_add_listener(xs, &xsl, NULL);
	tl = xdg_surface_get_toplevel(xs);
	xdg_toplevel_add_listener(tl, &tll, NULL);
	xdg_toplevel_set_title(tl, "evernpick");
	xdg_toplevel_set_app_id(tl, "evernpick");
	xdg_toplevel_set_min_size(tl, W, H);
	xdg_toplevel_set_max_size(tl, W, H);
	wl_surface_commit(surf);

	while (done < 0) {
		now = clock_s();
		while (wl_display_prepare_read(dpy) != 0)
			wl_display_dispatch_pending(dpy);
		wl_display_flush(dpy);
		pf[0].fd = wl_display_get_fd(dpy);
		pf[0].events = POLLIN;
		pf[1].fd = stdin_open ? 0 : -1;
		pf[1].events = POLLIN;
		ms = (int)(1000 * (last + 0.033 - now));
		poll(pf, 2, strip && !dirty ? -1 : ms < 1 ? 1 : ms);
		if (pf[0].revents & POLLIN)
			wl_display_read_events(dpy);
		else
			wl_display_cancel_read(dpy);
		if (wl_display_dispatch_pending(dpy) < 0)
			break;
		if (pf[1].revents)
			pump();
		now = clock_s();
		if (now - last >= 0.033 && (!strip || dirty)) {
			frame();
			last = now;
		}
	}
	fflush(stdout);
	return done > 0 ? 0 : 1;
}
