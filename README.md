# EvernWM (Evern)

Evern is a plain, minimal Wayland compositor on [neuswc](https://git.sr.ht/~shrub900/neuswc). I chose Neuswc because Wlroots is too systemd-centric and is just shit in my opinion.
Evern aims to be small  on purpose, avoiding the architectural bloat/slop Xorg carries. EvernWM is C99, and doesn't pull in extra bloat like Dbus, pipewire etc. 

The desktop is one endless canvas like HevelWM. Windows go where you put them and they float each
monitor looks at the desktop through a viewport so you glide across and zoom. Every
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
colors, frame widths, gliding, keys, mouse, wheel and programs to start with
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
| Shift+Tab | "resize which window?" picker (from NAIL) |
| Alt + arrows | **glide**: kick the plane; it keeps going and slows to a stop |
| = / - / 0 | zoom in / out / reset |
| c | center the viewport on the focused window |
| grave | overview: zoom out to every window; press again to fly to the one you picked |
| BackSpace | home: back to the plane origin |
| Tab, Alt+Tab | focus next / previous |
| Ctrl+arrows (+Shift) | move (resize) the window by keyboard |
| f, Shift+c | fullscreen, close |
| , . and Shift+, Shift+. | focus / send window to another monitor |
| Shift+q | quit |

## Gliding

Gliding is the desktop inertia on every window.

Mouse is rio styled: You drag the empty desktop with the left button and the plane
follows the pointer exactly; release while moving and it keeps going, slowing
to a stop. Windows lag behind their position (big ones more, yes it was intended), sway sideways,
overshoot slightly and settle exactly on their plane coordinates.
Super+Left drags a window; release it while moving and it keeps its velocity,
curving as it goes. Super+Right pulls a window's nearest corner. A tap on the
empty desktop runs the run prompt (right button) or overview (middle).
Super+Ctrl+wheel zooms. Hold a window while gliding and it travels with you.

Feel, in `config.h`: `glide_drag` (ms for the speed to fall to a third), `glide_swirl`
(percent of sideways sway on windows; 0 is a plain glide), `glide_max`.

## Status bar
-No status bar yet. I am currently developing one but I have to catch up on school anyways. But the Bar will be a separate project you can install on top of Evern or any other Wayland window managers (will be free of wlr-layer-shell btw)

## Limitations

- Gliding animates at a fixed 60 frames a second.
- Zoom resizes and repositions windows; it cannot scale what a client has
  already drawn, and it steps rather than glides.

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
