/* MIT License. Copyright (c) 2026 Sajid Vinayak Ramnarine. See LICENSE. */
/* Evern - config.c: registers the compiled-in config.h tables with swc.
 *
 * Nothing is read at run time. config_apply() registers every key, button and
 * wheel binding once at startup. Unknown action names and keysyms that xkb
 * can't resolve are reported and skipped. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <wayland-server-protocol.h>
#include <xkbcommon/xkbcommon.h>

#include "evern.h"
#include "util.h"

#define LEFT   0x110    /* evdev button codes */
#define RIGHT  0x111
#define MIDDLE 0x112
#define SIDE   0x113
#define EXTRA  0x114

struct key   { uint32_t mod; const char *key, *action, *arg; };
struct mouse { uint32_t mod, button; const char *action, *arg; };
struct desk  { uint32_t button; const char *tap; };

#include "config.h"

typedef void (*bindfn)(void *, uint32_t, uint32_t, uint32_t);

struct bind {
	actionfn fn;
	const char *arg;
};

static void
keyhandler(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	struct bind *b = data;

	(void)time;
	(void)value;
	if (state != WL_KEYBOARD_KEY_STATE_PRESSED)
		return;
	b->fn(b->arg);
}

static void
buttonhandler(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	struct bind *b = data;

	(void)time;
	if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
		drag_button(value);
		b->fn(b->arg);
	} else
		drag_end();
}

/* Plain button on the empty desktop: a drag grabs the plane (it coasts on
 * release), a tap runs the action, if any. */
static void
deskhandler(void *data, uint32_t time, uint32_t value, uint32_t state)
{
	struct bind *b = data;

	desk_button(b->fn, b->arg, time, value, state);
}

static void
wheelhandler(void *data, uint32_t time, uint32_t axis, int32_t v120)
{
	(void)time;
	wheel_apply((const char *)data, axis, v120);
}

static void
addbind(int type, uint32_t mod, uint32_t value, bindfn h,
    const char *action, const char *arg)
{
	const struct action *act = NULL;
	struct bind *b;

	if (action && !(act = findaction(action))) {
		warn("config.h: unknown action \"%s\"", action);
		return;
	}
	b = calloc(1, sizeof(*b));
	if (!b)
		die("out of memory");
	b->fn = act ? act->fn : NULL;
	b->arg = arg;
	if (swc_add_binding(type, mod, value, h, b) < 0)
		warn("swc refused a binding (%s)", action ? action : "desktop");
}

/* "c" with Shift is the keysym C; Shift+Tab arrives as ISO_Left_Tab. */
static xkb_keysym_t
keysym(const char *name, uint32_t *mod)
{
	char one[2] = { name[0], '\0' };
	xkb_keysym_t sym;

	if (name[0] && !name[1] && isalpha((unsigned char)name[0])) {
		if (isupper((unsigned char)name[0]))
			*mod |= SWC_MOD_SHIFT;
		else if (*mod & SWC_MOD_SHIFT)
			one[0] = (char)toupper((unsigned char)name[0]);
		name = one;
	}
	sym = xkb_keysym_from_name(name, XKB_KEYSYM_NO_FLAGS);
	if (!sym)
		sym = xkb_keysym_from_name(name, XKB_KEYSYM_CASE_INSENSITIVE);
	if (sym && (*mod & SWC_MOD_SHIFT) &&
	    sym == xkb_keysym_from_name("Tab", XKB_KEYSYM_NO_FLAGS))
		sym = xkb_keysym_from_name("ISO_Left_Tab", XKB_KEYSYM_NO_FLAGS);
	return sym;
}

void
cfg_defaults(void)
{
	cfg = cfgdef;
}

void
config_apply(void)
{
	uint32_t mod;
	xkb_keysym_t sym;
	size_t i;

	for (i = 0; i < LEN(keys); i++) {
		mod = keys[i].mod;
		sym = keysym(keys[i].key, &mod);
		if (!sym) {
			warn("config.h: unknown key \"%s\"", keys[i].key);
			continue;
		}
		addbind(SWC_BINDING_KEY, mod, sym, keyhandler, keys[i].action,
		    keys[i].arg);
	}
	for (i = 0; i < LEN(mice); i++)
		addbind(SWC_BINDING_BUTTON, mice[i].mod, mice[i].button,
		    buttonhandler, mice[i].action, mice[i].arg);
	for (i = 0; i < LEN(desks); i++)
		addbind(SWC_BINDING_BUTTON, 0, desks[i].button, deskhandler,
		    desks[i].tap, NULL);
	for (i = 0; i < LEN(wheels); i++)
		if (swc_add_axis_binding(wheels[i].mod, 0, wheelhandler, (void *)wheels[i].kind) < 0 ||
		    swc_add_axis_binding(wheels[i].mod, 1, wheelhandler, (void *)wheels[i].kind) < 0)
			warn("swc refused a wheel binding");

	for (i = 0; autostart[i]; i++)
		spawn_sh(autostart[i]);

	cursor_install();
}
