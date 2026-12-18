/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - evern.h: shared types and the few globals.
 *
 * The desktop is one unbounded plane. Windows have a rectangle in plane
 * ("world") units; each monitor shows it through a viewport (origin plus zoom
 * percentage). Nothing is tiled. */
#ifndef EVERN_H
#define EVERN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <swc.h>

#ifndef VERSION
#define VERSION "0.1"
#endif

#define ZOOM_MIN  25
#define ZOOM_MAX  400
#define MAXOV     48        /* windows shown in an overview */

struct monitor;

struct client {
	struct swc_window *win;
	struct monitor *mon;
	struct client *next;    /* creation order, newest first */
	struct client *snext;   /* focus order, most recent first */
	int wx, wy, ww, wh;     /* world rectangle, frames included */
	bool fullscreen;
	bool hidden;            /* hidden from swc */
	bool native;            /* dialog: keeps its own position */
	bool haslast;           /* last rectangle sent to swc */
	bool picker;            /* the resize picker: never managed */
	bool pushed;            /* thrown: moving on its release velocity */
	double fpx, fpy, gvx, gvy;  /* exact position and velocity while thrown */
	struct swc_rectangle last;
};

struct monitor {
	struct swc_screen *scr;
	struct monitor *next;
	int index;
	int vx, vy;             /* world coordinate at the screen's top-left */
	int tx, ty;             /* where the viewport is easing to */
	int zoom;               /* percent, 100 = actual size */
	/* the plane keeps moving after release */
	double px, py;          /* exact viewport position during animation */
	double dvx, dvy;        /* velocity, plane units per second */
	bool flow, chase;       /* animating: easing to (tx, ty) instead of coasting */
};

/* Everything config.h can change. Colors are 0xRRGGBB. */
struct cfg {
	uint32_t frame_inner, frame_outer, rest_inner, rest_outer;
	uint32_t menu_bg, menu_fg, menu_hl, menu_hlfg;
	uint32_t cursor, cursor_edge;
	int inner_w, outer_w, gap;
	int zoom_pct, open_pct;
	int glide_drag;        /* ms for the plane's speed to fall to a third */
	int glide_max;         /* px/s ceiling */
	int glide_reach;       /* percent of a screen of windows kept in view */
	int glide_snap;        /* percent of a screen: a coast ends on a window this close; 0 = off */
	int glide_wheel;       /* px/s added to the plane by one notch of the scroll wheel */
	uint32_t trail_ink, trail_tab;   /* the trail and survey marks, and your tab rings */
	uint32_t trail_veil;             /* tint over the desktop in an overview, 0xAARRGGBB */
	int cursor_size;
	int cursor_force;       /* 1: the Plan 9 pointer everywhere, 0: let clients choose */
	char font[64];          /* pango name for the menu, e.g. "Spleen 12" */
};

typedef void (*actionfn)(const char *arg);
struct action {
	const char *name;
	actionfn fn;
};

extern struct cfg cfg;
extern struct client *clients;
extern struct client *stack;
extern struct client *sel;
extern struct monitor *monitors;
extern struct monitor *selmon;
extern struct wl_display *display;

/* ---- evern.c: lifecycle, plane, focus ---- */
bool clientvalid(const struct client *c);
void applyframes(struct client *c);
void arrange(struct monitor *m);
void arrangeall(void);
void focus(struct client *c);
void viewsize(const struct monitor *m, int *w, int *h);
void client_rect(const struct client *c, struct swc_rectangle *r);
bool inview(const struct client *c);
void place(struct client *c);
int w2s(int v, int origin, int zoom);
int s2w(int v, int origin, int zoom);
void clampview(const struct monitor *m, int *x, int *y);
void adopt(struct client *c, struct monitor *m);
struct monitor *pointer_monitor(void);
struct monitor *monitorat(int index);
bool pick_claim(struct client *c);
bool pick_active(void);
void pick_open(void);

/* ---- glide.c: moving the viewport (coasting, easing, snapping) and pushed windows ---- */
uint64_t nowms(void);
bool moving(void);
void glide_kick(void);
void glide_stop(struct monitor *m);
void glide_fling(struct monitor *m, double vx, double vy);
void glide_nudge(struct monitor *m, double vx, double vy);   /* add velocity: kinetic scrolling */
void glide_throw(struct client *c, double vx, double vy);
void glide_to(struct monitor *m, int x, int y);
void glide_zoom(struct monitor *m, int z);
void glide_center(struct client *c);     /* ease the view onto a window */
void glide_focus(struct client *c);      /* focus it, then center on it */
void glide_view(struct monitor *m, int zoom, int vx, int vy);   /* jump, no easing */
void glide_fit(struct client **cl, int n, bool jump);   /* zoom out and move to frame these windows */

/* ---- commands.c: the actions ---- */
const struct action *findaction(const char *name);
void wheel_apply(const char *kind, uint32_t axis, int32_t v120);

/* ---- drag.c: mouse move, resize, pan; the picker's corner pull ---- */
enum { DRAG_NONE, DRAG_MOVE, DRAG_SIZE, DRAG_PAN };
bool drag_active(void);
void drag_begin(int kind);
void drag_end(void);
void drag_drop(const struct client *c);
void drag_follow(void);
void drag_pull(struct client *c);
void drag_button(uint32_t button);
void desk_button(actionfn tap, const char *arg, uint32_t time, uint32_t value, uint32_t state);

/* ---- config.c: config.h, compiled in ---- */
void cfg_defaults(void);
void config_apply(void);

/* ---- cursor.c: the Plan 9 style cursor ---- */
void cursor_install(void);

/* ---- menu.c: run prompt and the overlay client (picker, trails, tabs) ---- */
void menu_run(void);
void trail_open(void);      /* Shift+Mouse1: the survey, with the trail you walked */
void link_open(void);       /* Shift+Mouse2: link windows into tabs */
void strip_open(struct client **cl, int n, int cur, int tab, int ntabs);

/* ---- tabs.c: window links and tabs ---- */
void tabs_forget(struct client *c);
bool tabs_toggle(struct client *a, struct client *b);
size_t tabs_dump(struct client **cl, int n, char *out, size_t len);
void tabs_step(int dir);

#endif
