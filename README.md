# Evern

A plain, earthy Wayland compositor on [neuswc](https://git.sr.ht/~shrub900/neuswc).
Small on purpose: C99, no D-Bus, no PipeWire, no status bar, no tiling.

The desktop is one **endless plane**. Windows go where you put them; each
monitor looks at the plane through a viewport you glide across and zoom. Every
window wears **frames**: a thin inner border and a wider outer one in flat
earth tones, a strong tan when focused and pale dust when resting.

Version 0.1.

## Install (Alpine, gnuless)

Pure LLVM on musl (clang, lld, compiler-rt); no gcc, no GNU binutils.

```sh
sh scripts/alpine-setup.sh
```

That installs the dependencies (including `bemenu`, `pulseaudio` and `mandoc`),
builds neuwld and neuswc, then Evern with `bmake`, and installs with `doas`.
For later changes to Evern itself:

```sh
bmake && doas bmake install
```

Start from a TTY:

```sh
swc-launch evern
```

Docs: `man evern`.

## Configuration: `config.h`

Compiled in, like dwm. The first `bmake` copies `config.def.h` to `config.h`;
edit that, then `bmake && doas bmake install` and restart Evern. It holds
colors, frame widths, gliding, keys, mouse, wheel and programs to start with
the session:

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

Gliding is the plane's inertia plus a damped lag on every window.

Mouse, rio style: drag the empty desktop with the left button and the plane
follows the pointer exactly; release while moving and it keeps going, slowing
to a stop. Windows lag behind their position (big ones more), sway sideways,
overshoot slightly and settle exactly on their plane coordinates.
Super+Left drags a window; release it while moving and it keeps its velocity,
curving as it goes. Super+Right pulls a window's nearest corner. A tap on the
empty desktop runs the run prompt (right button) or overview (middle).
Super+Ctrl+wheel zooms. Hold a window while gliding and it travels with you.

Feel, in `config.h`: `glide_drag` (ms for the speed to fall to a third), `glide_swirl`
(percent of sideways sway on windows; 0 is a plain glide), `glide_max`.

## Status bar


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
