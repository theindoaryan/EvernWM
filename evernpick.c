/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - evernpick.c: the "resize which window?" panel.
 *
 * A small Wayland client spawned by evern. It draws a double frame border, a
 * heading, a rule and one numbered row per window, with the current choice
 * highlighted. Pick by clicking a row, pressing its number, or Up/Down and
 * Enter; Esc cancels.
 *
 * Usage (filled in by evern):
 *   evernpick W H SEL BG FG HL HLFG INNER OUTER INNERW OUTERW HEAD ROW...
 * Prints the chosen row number (1-based) on stdout and exits 0, or prints
 * nothing and exits 1 on cancel. Colors are rrggbb. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>
#include "xdg-shell-client-protocol.h"
#include "spleen16.h"

#define FW 8
#define FH 16
#define ROWH (FH + 8)

static struct wl_compositor *comp;
static struct wl_shm *shm;
static struct xdg_wm_base *wm;
static struct wl_seat *seat;
static struct wl_surface *surf;
static struct wl_display *dpy;

static int W, H, sel, nrows, innerw, outerw, done = -1;
static uint32_t cbg, cfg_, chl, chlfg, cin, cout;
static const char *head;
static char **rows;
static uint32_t *px;
static int configured;

static uint32_t
hex(const char *s)
{
	return 0xff000000u | (uint32_t)strtoul(s, NULL, 16);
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
				if (g[r] & (0x80 >> b) && x + b < W && y + r < H)
					px[(y + r) * W + x + b] = c;
	}
}

static void
paint(void)
{
	int bw = innerw + outerw, cx = bw, cy = bw, cw = W - 2 * bw, i;

	fill(0, 0, W, H, cout);                                    /* outer frame */
	fill(outerw, outerw, W - 2 * outerw, H - 2 * outerw, cin); /* inner frame */
	fill(cx, cy, cw, H - 2 * bw, cbg);
	text(cx + 8, cy + (ROWH - FH) / 2, head, cfg_);
	fill(cx, cy + ROWH - 1, cw, 1, cfg_);
	for (i = 0; i < nrows; i++) {
		int y = cy + ROWH * (i + 1);

		if (i == sel)
			fill(cx, y, cw, ROWH, chl);
		text(cx + 8, y + (ROWH - FH) / 2, rows[i], i == sel ? chlfg : cfg_);
	}
}

static void
draw(void)
{
	char path[256];
	const char *run = getenv("XDG_RUNTIME_DIR");
	struct wl_shm_pool *pool;
	struct wl_buffer *buf;
	int fd, size = W * H * 4;

	snprintf(path, sizeof(path), "%s/evernpick-XXXXXX", run ? run : "/tmp");
	fd = mkstemp(path);
	if (fd < 0)
		exit(1);
	unlink(path);
	if (ftruncate(fd, size) < 0)
		exit(1);
	px = mmap(NULL, (size_t)size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (px == MAP_FAILED)
		exit(1);
	paint();
	pool = wl_shm_create_pool(shm, fd, size);
	buf = wl_shm_pool_create_buffer(pool, 0, W, H, W * 4, WL_SHM_FORMAT_XRGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);
	wl_surface_attach(surf, buf, 0, 0);
	wl_surface_damage(surf, 0, 0, W, H);
	wl_surface_commit(surf);
}

static void
redraw(void)
{
	paint();
	wl_surface_damage(surf, 0, 0, W, H);
	wl_surface_commit(surf);
}

static void
choose(int i)
{
	if (i >= 0 && i < nrows)
		done = i + 1;
}

/* ---- keyboard: raw evdev codes, no xkb needed ---- */
static void kb_keymap(void *d, struct wl_keyboard *k, uint32_t f, int32_t fd, uint32_t s)
{ (void)d; (void)k; (void)f; (void)s; close(fd); }
static void kb_enter(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *su, struct wl_array *a)
{ (void)d; (void)k; (void)s; (void)su; (void)a; }
static void kb_leave(void *d, struct wl_keyboard *k, uint32_t s, struct wl_surface *su)
{ (void)d; (void)k; (void)s; (void)su; }
static void kb_mods(void *d, struct wl_keyboard *k, uint32_t s, uint32_t a, uint32_t b, uint32_t c, uint32_t e)
{ (void)d; (void)k; (void)s; (void)a; (void)b; (void)c; (void)e; }
static void kb_repeat(void *d, struct wl_keyboard *k, int32_t r, int32_t t)
{ (void)d; (void)k; (void)r; (void)t; }

static void
kb_key(void *d, struct wl_keyboard *k, uint32_t s, uint32_t t, uint32_t key, uint32_t st)
{
	(void)d; (void)k; (void)s; (void)t;
	if (st != WL_KEYBOARD_KEY_STATE_PRESSED)
		return;
	if (key == 1)
		done = 0;                          /* Esc */
	else if (key >= 2 && key <= 10)
		choose((int)key - 2);              /* 1..9 */
	else if (key == 28 || key == 57)
		choose(sel);                       /* Enter, space */
	else if (key == 108 || key == 36 || key == 15) {   /* down, j, tab */
		sel = (sel + 1) % nrows;
		redraw();
	} else if (key == 103 || key == 37) {              /* up, k */
		sel = (sel + nrows - 1) % nrows;
		redraw();
	}
}

static const struct wl_keyboard_listener kbl = {
	kb_keymap, kb_enter, kb_leave, kb_key, kb_mods, kb_repeat
};

/* ---- pointer ---- */
static int
rowat(wl_fixed_t fy)
{
	int y = wl_fixed_to_int(fy) - (innerw + outerw) - ROWH;

	return y < 0 ? -1 : y / ROWH;
}

static void pt_enter(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *su, wl_fixed_t x, wl_fixed_t y)
{ (void)d; (void)p; (void)s; (void)su; (void)x; (void)y; }
static void pt_leave(void *d, struct wl_pointer *p, uint32_t s, struct wl_surface *su)
{ (void)d; (void)p; (void)s; (void)su; }
static void pt_axis(void *d, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v)
{ (void)d; (void)p; (void)t; (void)a; (void)v; }

static int lasty;

static void
pt_motion(void *d, struct wl_pointer *p, uint32_t t, wl_fixed_t x, wl_fixed_t y)
{
	int r = rowat(y);

	(void)d; (void)p; (void)t; (void)x;
	lasty = r;
	if (r >= 0 && r < nrows && r != sel) {
		sel = r;
		redraw();
	}
}

static void
pt_button(void *d, struct wl_pointer *p, uint32_t s, uint32_t t, uint32_t b, uint32_t st)
{
	(void)d; (void)p; (void)s; (void)t; (void)b;
	if (st == WL_POINTER_BUTTON_STATE_PRESSED)
		choose(lasty);
}

static const struct wl_pointer_listener ptl = {
	.enter = pt_enter, .leave = pt_leave, .motion = pt_motion,
	.button = pt_button, .axis = pt_axis,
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

static void seat_name(void *d, struct wl_seat *s, const char *n)
{ (void)d; (void)s; (void)n; }

static const struct wl_seat_listener seatl = { seat_caps, seat_name };

/* ---- shell ---- */
static void wm_ping(void *d, struct xdg_wm_base *b, uint32_t s)
{ (void)d; xdg_wm_base_pong(b, s); }
static const struct xdg_wm_base_listener wml = { wm_ping };

static void
xs_configure(void *d, struct xdg_surface *x, uint32_t serial)
{
	(void)d;
	xdg_surface_ack_configure(x, serial);
	if (!configured) {
		configured = 1;
		draw();
	}
}
static const struct xdg_surface_listener xsl = { xs_configure };

static void tl_conf(void *d, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *s)
{ (void)d; (void)t; (void)w; (void)h; (void)s; }
static void tl_close(void *d, struct xdg_toplevel *t)
{ (void)d; (void)t; done = 0; }
static const struct xdg_toplevel_listener tll = { .configure = tl_conf, .close = tl_close };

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
static void reg_remove(void *d, struct wl_registry *r, uint32_t n)
{ (void)d; (void)r; (void)n; }
static const struct wl_registry_listener regl = { reg_global, reg_remove };

int
main(int argc, char **argv)
{
	struct wl_registry *reg;
	struct xdg_surface *xs;
	struct xdg_toplevel *tl;

	if (argc < 14)
		return 2;
	W = atoi(argv[1]); H = atoi(argv[2]); sel = atoi(argv[3]);
	cbg = hex(argv[4]); cfg_ = hex(argv[5]); chl = hex(argv[6]);
	chlfg = hex(argv[7]); cin = hex(argv[8]); cout = hex(argv[9]);
	innerw = atoi(argv[10]); outerw = atoi(argv[11]);
	head = argv[12];
	rows = argv + 13;
	nrows = argc - 13;
	if (sel < 0 || sel >= nrows)
		sel = 0;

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

	while (done < 0 && wl_display_dispatch(dpy) != -1)
		;
	if (done > 0)
		printf("%d\n", done);
	fflush(stdout);
	return done > 0 ? 0 : 1;
}
