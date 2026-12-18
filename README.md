# EvernWM (Evern)

Evern is a plain, minimal Wayland compositor on [neuswc](https://git.sr.ht/~shrub900/neuswc). I chose Neuswc because Wlroots is too systemd-centric and is just shit in my opinion.
Evern aims to be small  on purpose, avoiding the architectural bloat/slop Xorg carries. EvernWM is C99, and doesn't pull in extra bloat like Dbus, pipewire etc. 

The desktop is one endless canvas like HevelWM. Windows go where you put them and they float each
monitor looks at the desktop through a viewport so you scroll across, zoom, hop between windows and glide there. Every
window wears frames similar to Plan9 Rio's colour borders which is  a thin inner border and a wider outer one in pale
earthy beige tones. It is recolorable though, but that beige-like color is the defaults for now.

Evern Version 0.1 (Might do updates when I have more time outside of School)

## Install (Alpine, gnuless)

It is pure LLVM on musl (clang, lld, compiler-rt) it doesn't use binutils or any other GNU shit. This may be good for purists who are against GNU.

```sh
sh scripts/alpine-setup.sh
```

That installs the dependencies (including `bemenu`, `pulseaudio` and `mandoc`),
builds neuwld and neuswc, then Evern with `bmake`, and installs with `doas`.
For later changes to Evern itself. It is intended for Alpine Linux users (Like me LOL) but other users who use other linux distros can pull in the dependencies and compile it using bmake of course.

Note: Also I added a NixOS install script for NixOS users (This project hasn't even got popular and yet I am doing this shit)

```sh
bmake && doas bmake install
```

Start Evern from a TTY:

```sh
swc-launch evern
```

Docs (Not currently finished, for now users can just read this manpage) : `man evern`.

## Configuration: `config.h`

Configuration is compiled in, like dwm, I like the idea of editing a config in C just like DWM but I kind of dislike DWM for using X11. The first `bmake` copies `config.def.h` to `config.h`;
edit that, then `bmake && doas bmake install` and restart Evern. It holds
colors, frame widths, gliding, trails, keys, mouse, wheel and programs to start with
the session via defaults.

```c
{ MOD,         "Return", "spawn", "foot" },
{ MOD | SHIFT, "c",      "kill",  NULL },
```

A key or action name that does not exist is reported at startup and skipped.
There is no reload: change `config.h`, rebuild and restart.

## Keys (defaults, Super)

| Keys | Action |
| --- | --- |
| Return / p | terminal / run prompt (bemenu) |
| Shift+Tab | "resize which window?" picker (from NAIL): click a window on the map |
| arrows / h j k l | **hop**: focus the nearest window that way and glide onto it |
| wheel / Alt+wheel | **scroll** the plane up and down / sideways; notches pile up and glide |
| Alt + arrows | **push** the focused window; it slides to a stop |
| = / - / 0 | zoom in / out / reset |
| c | center the viewport on the focused window |
| grave | **trails**: the survey of every window on the plane, and the path you walked |
| Shift+grave | **linking**: link windows into tabs |
| ] and [ | next and previous tab |
| Tab, Alt+Tab | focus next / previous |
| f, Shift+c | fullscreen, close |
| , . and Shift+, Shift+. | focus / send window to another monitor |
| Shift+q | quit |

## Gliding and trails

Gliding is how you move around the desktop, and linking (below) is how you
group windows on it. Both have man pages: `man evern-trails` and
`man evern-linking`.

**Gliding.** Mouse is rio styled: drag the empty desktop with the left button and
the plane follows the pointer exactly; release while moving and it keeps going,
slowing to a stop. If it is nearly stopped with a window near the middle of the
screen, it eases the last bit and settles with that window centered (scroll
snap, `glide_snap`). Super+wheel scrolls the plane, Super+Alt+wheel sideways,
and every notch adds speed so a few in a row pile up and then glide.
Super+Left drags a window; release it while moving and it is pushed: it slides
across the plane and stops. Super+Alt+arrows push the focused window.
Super+Right pulls a window's nearest corner. Super+Ctrl+wheel zooms.

**Hopping.** Super+arrows (or h j k l) focus the nearest window in that direction
and glide the view onto it. A hop keeps to its row or column when there is one.

**Trails** (Shift+Mouse1, Super+grave, or a middle tap on the empty desktop). The
real windows zoom out to fit, and the survey is drawn over the desktop in the
same earth palette:

- a dotted grid of the plane at its real scale, with rulers along the top and
  left edges naming the plane coordinates, and a `0,0` mark at the origin;
- a number on every window for how recently you used it (1 is now), which is
  also the key that goes there;
- the trail: an arc from each window to the one you used after it, in dashes
  that crawl toward the newer window and fade with age by dithering, like
  rio's grey;
- a dashed box, the way rio shows a sweep, where your screen was
  ("was here").

Click a window, press its number, or use arrows and Enter: the view goes back to
where it was and glides to that window. Esc or a right click puts the view back.
Windows you pushed far away are on it too.

## Linking

Linking goes with trails, for treating the infinite desktop as a workspace.
Shift+Mouse2 (or Super+Shift+grave) opens the same survey with no trail:
click one window and then another to link them into a ring, click the same pair
again to unlink. A ring of linked windows is a **tab**, drawn as a thin ring
with a hub and a dot orbiting it, and each of its windows wears its tab number
(`T1`) beside its own number.
At most four tabs (1 to 4, in the order you made them), eight windows each.

Shift+wheel (or Super+] and Super+[) steps to the next or previous tab: the view
eases to frame it and a small Plan 9 styled floating strip lists its apps.
Click an app in the strip to focus it; it closes by itself after three seconds.
Links live in memory only; they are gone when Evern quits.

The motion is controlled on purpose: trail dashes crawl at 30 px a second, a
ring turns at 14 degrees a second (progressive's default), and a link kicks the
rings once so they settle back like a damped spring.

Feel and colors, in `config.h`: `glide_drag` (ms for the speed to fall to a
third), `glide_max`, `glide_reach`, `glide_snap` (0 turns snapping off),
`glide_wheel` (speed per wheel notch), `trail_ink` (trail, grid, rulers),
`trail_tab` (your rings) and `trail_veil` (the tint over the desktop in the
survey, 0xAARRGGBB). The survey is drawn by `evernpick` as a window over the
desktop, so neuswc has to blend its alpha; if it hides the desktop instead, set
`trail_veil` to a solid color. Shift+click is taken by Evern, so programs do not
see it; change the modifier in the `mice` table if you need it.

## Status bar
-No status bar yet. I am currently developing one but I have to catch up on school anyways. But the Bar will be a separate project you can install on top of Evern or any other Wayland window managers (will be free of wlr-layer-shell btw)

## Limitations

- Gliding animates at a fixed 60 frames a second.
- Zoom resizes and repositions windows; it cannot scale what a client has
  already drawn, and it steps rather than animates.

## The pointer

Plan 9's rio arrow, black with a white edge, drawn by neuswc itself in the
`cursor` and `cursor_edge` colors. With `cursor_force = 1` (the default) it is
shown over every program; with 0, programs choose their own.

## Fonts

`bmake install` adds `/etc/fonts/conf.d/99-evern-spleen.conf`, making Spleen
the `monospace` font (terminals) while browsers keep their own fonts. Check
with `fc-match monospace` (should say spleen).

## License

MIT. Copyright (c) 2026 Sajid Vinayak Ramnarine.

Third-party material, each under its own notice in the file that carries it:
the arrow, sweep cross and box pointer shapes in `cursor.c` come from 9wm
(David Hogan and contributors, MIT), and `spleen16.h` holds bitmaps from
Spleen (Frederic Cambus, BSD 2-clause).
