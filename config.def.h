/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - config.def.h: the configuration, compiled in.
 *
 * "make" copies this to config.h if there is none; edit that, rebuild and
 * restart (bmake && doas bmake install). Colors are 0xRRGGBB, keys are xkb
 * keysym names, MOD/ALT/CTRL/SHIFT combine with |, actions are listed in
 * commands.c and the last field is the optional argument. */

/* ---- palette: flat Plan 9 earth ---- */
#define RIOBACK  0x9b8271
#define BORDER   0x8c7a64
#define LTITLE   0x7e6249
#define TITLE    0x5a3d2b
#define PAPER    0xf5efe5
#define INK      0x5d534a
#define MENUHI   0x3d5e3d
#define MENUHTXT 0xecf1e9
#define SURVEY   0x4a3322      /* the trail and survey marks: dark earth ink */

#define MOD   SWC_MOD_LOGO      /* Super */
#define ALT   SWC_MOD_ALT
#define CTRL  SWC_MOD_CTRL
#define SHIFT SWC_MOD_SHIFT

static const struct cfg cfgdef = {
	/* frames: the thin double border around every window */
	.frame_inner = LTITLE,
	.frame_outer = TITLE,
	.rest_inner = RIOBACK,
	.rest_outer = BORDER,
	.inner_w = 1,
	.outer_w = 2,

	/* run prompt (bemenu) and resize picker colors */
	.menu_bg = PAPER,
	.menu_fg = INK,
	.menu_hl = MENUHI,
	.menu_hlfg = MENUHTXT,
	.font = "spleen 12",    /* pango name: "Spleen 12" is 8x16, "Spleen 18" 12x24 */

	/* pointer: Plan 9 style, drawn in these two colors */
	.cursor = 0x000000,
	.cursor_edge = PAPER,
	.cursor_size = 32,      /* multiples of 16 scale cleanly */
	.cursor_force = 1,      /* 1: this pointer everywhere, 0: programs pick */

	/* the plane */
	.zoom_pct = 125,        /* percent per zoom step */
	.open_pct = 60,         /* new windows open at this % of the screen */
	.gap = 12,              /* edge gap for maximize and halves */

	/* gliding: the plane coasts after a drag or a wheel scroll, windows slide after a push */
	.glide_drag = 650,    /* ms for the speed to fall to a third (150 stiff, 1500 slippery) */
	.glide_max = 6000,    /* speed limit, px/s */
	.glide_reach = 70,    /* %: how much of a screen of windows stays in view */
	.glide_snap = 12,     /* %: a coast ends on a window this near the middle of the screen; 0 = off */
	.glide_wheel = 900,   /* px/s added by one wheel notch (about 580 px of travel) */

	/* trails: the survey overview and the path of your attention */
	.trail_ink = SURVEY,  /* trail, grid and rulers */
	.trail_tab = LTITLE,  /* your tab rings */
	.trail_veil = 0x28f5efe5,   /* tint over the desktop in an overview; 0xAARRGGBB, alpha 0 = none, ff = solid */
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

	/* hop: focus the nearest window that way and glide onto it */
	{ MOD,                  "Left",   "hop", "left" },
	{ MOD,                  "Right",  "hop", "right" },
	{ MOD,                  "Up",     "hop", "up" },
	{ MOD,                  "Down",   "hop", "down" },
	{ MOD,                  "h",      "hop", "left" },
	{ MOD,                  "l",      "hop", "right" },
	{ MOD,                  "k",      "hop", "up" },
	{ MOD,                  "j",      "hop", "down" },

	/* push the focused window across the plane */
	{ MOD | ALT,            "Left",   "push", "left" },
	{ MOD | ALT,            "Right",  "push", "right" },
	{ MOD | ALT,            "Up",     "push", "up" },
	{ MOD | ALT,            "Down",   "push", "down" },

	/* the viewport: zoom, trails and tabs */
	{ MOD,                  "equal",  "zoom", "in" },
	{ MOD | SHIFT,          "plus",   "zoom", "in" },
	{ MOD,                  "minus",  "zoom", "out" },
	{ MOD,                  "0",      "zoom", "reset" },
	{ MOD,                  "c",      "center",   NULL },   /* center on the focused window */
	{ MOD,                  "grave",  "trail",   NULL },   /* the survey: every window and the trail between them */
	{ MOD | SHIFT,          "grave",  "link",    NULL },   /* link windows into tabs */
	{ MOD,                  "bracketright", "tabstep", "next" },   /* next tab */
	{ MOD,                  "bracketleft",  "tabstep", "prev" },   /* previous tab */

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

/* mouse buttons (rio numbering: 1 LEFT, 2 MIDDLE, 3 RIGHT; also SIDE, EXTRA) */
static const struct mouse mice[] = {
	{ MOD, LEFT,  "move",   NULL },   /* drag a window; release while moving to throw it */
	{ MOD, RIGHT, "resize", NULL },   /* pull the window's nearest corner */
	{ SHIFT, LEFT,   "trail",  NULL },  /* mouse 1 (rio numbering): the survey and its trail */
	{ SHIFT, MIDDLE, "link",   NULL },  /* mouse 2: link windows into tabs */
};

/* empty desktop: a drag grabs the plane and it coasts on release; a tap
 * without moving runs the action */
static const struct desk desks[] = {
	{ LEFT,   NULL },
	{ RIGHT,  "run" },
	{ MIDDLE, "trail" },
};

/* the wheel: zoom, step through the tabs (Shift+wheel), or scroll the plane:
 * Super+wheel up and down, Super+Alt+wheel sideways. Notches pile up and glide. */
static const struct { uint32_t mod; const char *kind; } wheels[] = {
	{ MOD | CTRL, "zoom" },
	{ SHIFT,      "tabs" },
	{ MOD,        "scroll" },
	{ MOD | ALT,  "hscroll" },
};
