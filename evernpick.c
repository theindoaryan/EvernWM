/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - evernpick.c: the overlay client. Over the desktop it draws the
 * branches between windows and the rings of your tabs, with a little
 * controlled motion, and reports clicks. It also draws the tab strip.
 *
 * stdin, from evern, one line each, a batch ending with "end":
 *   head TEXT | win ID X Y W H TITLE (screen px) | edge A B (a branch)
 *   ring N A B C ... (tab N and its windows) | reset (drop edges and rings)
 * Usage: evernpick MODE W H SEL BG FG HL HLFG INNER OUTER LINK TAB INNERW OUTERW VEIL
 * MODE is go (click or press a digit: prints "go ID"), link (two clicks print
 * "link A B") or strip (a small panel, click to print "go ID"). VEIL is the
 * tint over the desktop, aarrggbb. Esc or a right click closes. */
#include <math.h>
#include <poll.h>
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
static int linking, strip, linkfrom = -1, hover = -1, ptx, pty, stdin_open = 1;
static uint32_t cbg, cfg_, chl, chlfg, cin, cout, clink, ctab, veil;
static char head[160], ib[8192];
static size_t il;
static double now, kick = -100;
static struct { int id, x, y, w, h; char title[64]; } nd[MAXN];
static struct { int a, b; } ed[MAXN];
static struct { int num, n, m[8]; } rg[MAXR];
static int nn, ne, nr;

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

/* A branch pixel: not drawn over a window, so the branches run behind them. */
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

/* How hard the branches are swaying: 1 at rest, a damped kick after a link. */
static double
boost(void)
{
	double d = now - kick;

	return d > 3 ? 1 : 1 + 2.2 * exp(-4 * d) * cos(16 * d);
}

/* A branch a little zig-zagged and swayed, pinned at both ends. */
static void
curve(double ax, double ay, double bx, double by, double ph, uint32_t c, int t)
{
	double dx = bx - ax, dy = by - ay, len = hypot(dx, dy), amp, s, off, u;
	double lx = ax, ly = ay, x, y;
	int i;

	if (len < 1)
		return;
	amp = len * 0.05;
	amp = (amp < 3 ? 3 : amp > 11 ? 11 : amp) * boost();
	for (i = 1; i <= 28; i++) {
		s = i / 28.0;
		u = fmod(s * 4 + ph, 2.0);
		off = amp * sin(PI * s) * (0.55 * sin(7.85 * s + ph + now * 0.9) +
		    0.45 * (fabs(u - 1.0) * 2 - 1));
		x = ax + dx * s - dy / len * off;
		y = ay + dy * s + dx / len * off;
		line((int)lx, (int)ly, (int)x, (int)y, t, c);
		lx = x;
		ly = y;
	}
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
	for (i = 0; i < ne; i++)
		curve(nd[ed[i].a].x + nd[ed[i].a].w / 2, nd[ed[i].a].y + nd[ed[i].a].h / 2,
		    nd[ed[i].b].x + nd[ed[i].b].w / 2, nd[ed[i].b].y + nd[ed[i].b].h / 2,
		    (ed[i].a * 7 + ed[i].b * 3) % 11 * 0.6, clink, 2);
	for (i = 0; i < nr; i++)
		if (rg[i].n >= 2)
			ring(i);
	for (i = 0; i < nn; i++)        /* outline the window under the pointer, the focused one, the pending one */
		if (i == hover || i == sel || i == linkfrom) {
			uint32_t c = i == hover || i == linkfrom ? chl : cout;
			int t = i == linkfrom ? 4 : 3;

			fill(nd[i].x - 1, nd[i].y - 1, nd[i].w + 2, t, c);
			fill(nd[i].x - 1, nd[i].y + nd[i].h - t + 1, nd[i].w + 2, t, c);
			fill(nd[i].x - 1, nd[i].y - 1, t, nd[i].h + 2, c);
			fill(nd[i].x + nd[i].w - t + 1, nd[i].y - 1, t, nd[i].h + 2, c);
		}
	for (i = 0; i < nr; i++)        /* the tab number on each of its windows */
		for (j = 0; j < rg[i].n; j++) {
			snprintf(t, sizeof(t), "%d", rg[i].num);
			panel(nd[rg[i].m[j]].x + 6, nd[rg[i].m[j]].y + 6, 24, 24, cbg, cout);
			text(nd[rg[i].m[j]].x + 6 + 8, nd[rg[i].m[j]].y + 6 + 4, t, cfg_);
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
	int a, b, n, k;
	char *p;

	if (!strncmp(ln, "head ", 5)) {
		snprintf(head, sizeof(head), "%s", ln + 5);
	} else if (!strncmp(ln, "win ", 4) && nn < MAXN) {
		if (sscanf(ln + 4, "%d %d %d %d %d %n", &nd[nn].id, &nd[nn].x, &nd[nn].y,
		    &nd[nn].w, &nd[nn].h, &n) == 5) {
			snprintf(nd[nn].title, sizeof(nd[nn].title), "%s", ln + 4 + n);
			nn++;
		}
	} else if (!strncmp(ln, "edge ", 5) && ne < MAXN) {
		if (sscanf(ln + 5, "%d %d", &a, &b) == 2 && a >= 1 && b >= 1 && a <= nn && b <= nn) {
			ed[ne].a = a - 1;
			ed[ne++].b = b - 1;
		}
	} else if (!strncmp(ln, "ring ", 5) && nr < MAXR) {
		rg[nr].n = 0;
		rg[nr].num = (int)strtol(ln + 5, &p, 10);
		while (rg[nr].n < 8 && (k = (int)strtol(p, &p, 10)) > 0 && k <= nn)
			rg[nr].m[rg[nr].n++] = k - 1;
		nr++;
	} else if (!strcmp(ln, "reset")) {
		ne = nr = 0;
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
	clink = hex(argv[11]); ctab = hex(argv[12]);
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
