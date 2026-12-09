/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - config.def.h: the configuration, compiled in.
 *
 * "make" copies this file to config.h if there is none. Edit config.h, then
 * rebuild and restart:  bmake && doas bmake install
 *
 * Colors are 0xRRGGBB. Key names are xkb keysym names (Return, Tab, comma,
 * XF86AudioMute ...). MOD, ALT, CTRL and SHIFT combine with |.
 * Actions are the names listed in commands.c;
 * the last field is the optional argument. Add DBL to a key's modifiers to
 * make it fire on a double tap (second press within 500 ms). */

/* ---- palette: flat Plan 9 earth ---- */
#define SAND     0xe2d5c3
#define TAN      0x9c8467
#define STONE    0xd8cfc0
#define DUST     0xb9ad9a
#define PAPER    0xf5efe5
#define INK      0x5d534a
#define MOSS     0x7fa189
#define DEEPMOSS 0x2f3b33
#define WHITE    0xffffff

#define MOD   SWC_MOD_LOGO      /* Super */
#define ALT   SWC_MOD_ALT
#define CTRL  SWC_MOD_CTRL
#define SHIFT SWC_MOD_SHIFT

static const struct cfg cfgdef = {
	/* frames: the thin double border around every window */
	.frame_inner = SAND,
	.frame_outer = TAN,
	.rest_inner = STONE,
	.rest_outer = DUST,
	.inner_w = 1,
	.outer_w = 2,

	/* run prompt (bemenu) and resize picker colors */
	.menu_bg = PAPER,
	.menu_fg = INK,
	.menu_hl = MOSS,
	.menu_hlfg = DEEPMOSS,
	.font = "spleen 12",    /* pango name: "Spleen 12" is 8x16, "Spleen 18" 12x24 */

	/* pointer: Plan 9 style, drawn in these two colors */
	.cursor = 0x000000,
	.cursor_edge = WHITE,
	.cursor_size = 32,      /* multiples of 16 scale cleanly */
	.cursor_force = 1,      /* 1: this pointer everywhere, 0: programs pick */

	/* the plane */
	.zoom_pct = 125,        /* percent per zoom step */
	.open_pct = 60,         /* new windows open at this % of the screen */
	.gap = 12,              /* edge gap for maximize and halves */

	/* gliding */
	.glide_drag = 650,     /* ms for the speed to fall to a third (150 stiff, 1500 slippery) */
	.glide_swirl = 100,    /* percent: sway strength on windows (0 = none) */
	.glide_max = 6000,     /* speed limit, px/s */
	.glide_reach = 70,     /* %: how much of a screen of windows stays in view */
};

/* run once, when Evern starts */
static const char *const autostart[] = {
	/* "plumbar", */
	/* "pulseaudio --start", */
	NULL
};

/* keys: modifiers, key, action, argument */
static const struct key keys[] = {
	/* programs */
	{ MOD,                  "Return", "spawn", "foot -o main.font=spleen:pixelsize=16 -o main.dpi-aware=no" },
	{ MOD,                  "p",      "run",   NULL },
	{ MOD | SHIFT,          "Tab",    "pick",  NULL },   /* "resize which window?" */

	/* windows */
	{ MOD | SHIFT,          "c",      "kill",       NULL },
	{ MOD,                  "f",      "fullscreen", NULL },
	{ MOD,                  "Tab",    "focus", "next" },
	{ MOD | ALT,            "Tab",    "focus", "prev" },
	{ MOD | CTRL,           "Left",   "move_by", "-40 0" },
	{ MOD | CTRL,           "Right",  "move_by", "40 0" },
	{ MOD | CTRL,           "Up",     "move_by", "0 -40" },
	{ MOD | CTRL,           "Down",   "move_by", "0 40" },
	{ MOD | CTRL | SHIFT,   "Left",   "size_by", "-40 0" },
	{ MOD | CTRL | SHIFT,   "Right",  "size_by", "40 0" },
	{ MOD | CTRL | SHIFT,   "Up",     "size_by", "0 -40" },
	{ MOD | CTRL | SHIFT,   "Down",   "size_by", "0 40" },

	/* the viewport: gliding, zoom */
	{ MOD | ALT,            "Left",   "glide", "left" },
	{ MOD | ALT,            "Right",  "glide", "right" },
	{ MOD | ALT,            "Up",     "glide", "up" },
	{ MOD | ALT,            "Down",   "glide", "down" },
	{ MOD,                  "equal",  "zoom", "in" },
	{ MOD | SHIFT,          "plus",   "zoom", "in" },
	{ MOD,                  "minus",  "zoom", "out" },
	{ MOD,                  "0",      "zoom", "reset" },
	{ MOD,                  "c",      "center",   NULL },   /* center on the focused window */
	{ MOD,                  "grave",  "overview", NULL },   /* overview; press again to fly to the selected window */
	{ MOD,                  "BackSpace", "home",  NULL },   /* viewport to the origin */

	/* monitors */
	{ MOD,                  "comma",   "monitor", "prev" },
	{ MOD,                  "period",  "monitor", "next" },
	{ MOD | SHIFT,          "less",    "send",    "prev" },
	{ MOD | SHIFT,          "greater", "send",    "next" },

	/* session */
	{ MOD | SHIFT,          "q",      "quit", NULL },

	/* volume: no built-in handling, call pactl
	{ 0, "XF86AudioRaiseVolume", "spawn", "pactl set-sink-volume @DEFAULT_SINK@ +5%" },
	{ 0, "XF86AudioLowerVolume", "spawn", "pactl set-sink-volume @DEFAULT_SINK@ -5%" },
	{ 0, "XF86AudioMute",        "spawn", "pactl set-sink-mute @DEFAULT_SINK@ toggle" },
	*/
};

/* mouse buttons (rio style): LEFT, MIDDLE, RIGHT, SIDE, EXTRA */
static const struct mouse mice[] = {
	{ MOD, LEFT,  "move",   NULL },   /* drag a window; release while moving to throw it */
	{ MOD, RIGHT, "resize", NULL },   /* pull the window's nearest corner */
};

/* empty desktop: a drag grabs the plane and it glides on release; a tap
 * without moving runs the action */
static const struct desk desks[] = {
	{ LEFT,   NULL },
	{ RIGHT,  "run" },
	{ MIDDLE, "overview" },
};

/* modifiers for wheel-zoom */
static const uint32_t wheels[] = { MOD | CTRL };
