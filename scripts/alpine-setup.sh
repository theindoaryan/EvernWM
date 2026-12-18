#!/bin/sh
# Evern - Alpine Linux setup
#
# Installs the build dependencies, builds neuwld and neuswc from source,
# then builds and installs Evern with bmake and clang.
#
# Run from the repository root, as your normal user (it calls doas itself):
#   sh scripts/alpine-setup.sh
#
# Needs doas configured, e.g. in /etc/doas.d/doas.conf:
#   permit persist :wheel
set -eu

PREFIX=${PREFIX:-/usr/local}
BUILD=${XDG_CACHE_HOME:-$HOME/.cache}/evern-build
NEUWLD_URL=https://git.sr.ht/~shrub900/neuwld
NEUSWC_URL=https://git.sr.ht/~shrub900/neuswc
ROOT=$(pwd)

say() { printf '\033[38;5;179m==>\033[0m %s\n' "$*"; }

[ -f "$ROOT/evern.c" ] || { echo "run this from the Evern repository root" >&2; exit 1; }
command -v doas >/dev/null 2>&1 || { echo "doas is required (apk add doas)" >&2; exit 1; }

# Make doas remember the password, or every doas call below prompts again.
say "setting doas to remember your password (persist)"
doas sh -c 'conf=/etc/doas.d/doas.conf; [ -d /etc/doas.d ] || conf=/etc/doas.conf; grep -q "^permit.*persist" "$conf" 2>/dev/null || echo "permit persist :wheel" >> "$conf"' || say "could not set doas persist; you will be asked for your password more than once"

say "installing packages"
doas apk add --no-cache \
	bmake clang lld llvm compiler-rt musl-dev linux-headers git pkgconf meson samurai \
	wayland-dev wayland-protocols libdrm-dev libinput-dev \
	libxkbcommon-dev pixman-dev eudev-dev fontconfig-dev freetype-dev \
	foot bemenu pulseaudio pulseaudio-alsa pulseaudio-utils mandoc \
	eudev udev-init-scripts udev-init-scripts-openrc xkeyboard-config

# Input without dbus: libinput finds keyboards and mice through udev, so udevd
# must be running; your user needs the input and video groups, and swc-launch
# needs setuid root. One doas call, and failures are shown, not hidden.
say "setting up input (udev, groups)"
doas sh -s "$(id -un)" <<'INPUT'
user=$1
warn() { echo "warning: $*" >&2; }
setup-devd udev || warn "setup-devd udev failed"
for svc in udev udev-trigger udev-settle; do
rc-update add "$svc" sysinit || warn "rc-update add $svc failed"
rc-service "$svc" start || warn "rc-service $svc start failed"
done
rc-update add udev-postmount default || warn "rc-update add udev-postmount failed"
rc-service udev-postmount start || warn "rc-service udev-postmount start failed"
udevadm trigger --action=add || warn "udevadm trigger failed"
udevadm settle || warn "udevadm settle failed"
for grp in input video; do
if getent group "$grp" >/dev/null 2>&1; then
addgroup "$user" "$grp" || warn "addgroup $user $grp failed"
fi
done
INPUT

# Gnuless toolchain: clang + lld + compiler-rt + llvm binutils, on musl.
# No gcc, no GNU ld, no libgcc.
# Linker choices go in CC_LD / LDFLAGS, never inside CC: clang warns about
# link-only flags on compile-only runs, and meson's -Werror feature probes
# then fail for every single flag.
export CC=clang
export CC_LD=lld
export LDFLAGS="--rtlib=compiler-rt ${LDFLAGS:-}"
export AR=llvm-ar NM=llvm-nm RANLIB=llvm-ranlib STRIP=llvm-strip OBJCOPY=llvm-objcopy

say "installing the Spleen font"
doas apk add --no-cache font-spleen || \
	echo "font-spleen is not in your repositories; the run prompt will use a default font" >&2
doas fc-cache -f >/dev/null 2>&1 || true
if ! fc-list | grep -qi spleen; then
	say "font-spleen package missing; building Spleen from source"
	doas apk add --no-cache bdftopcf mkfontscale >/dev/null 2>&1 || true
	SP=$(mktemp -d)
	if git clone --depth 1 https://github.com/fcambus/spleen "$SP/spleen"; then
		doas mkdir -p /usr/local/share/fonts/spleen
		for b in "$SP"/spleen/spleen-*.bdf; do
			bdftopcf -t "$b" | gzip -9 | doas tee "/usr/local/share/fonts/spleen/$(basename "${b%.bdf}").pcf.gz" >/dev/null
		done
		doas sh -c 'cd /usr/local/share/fonts/spleen && mkfontscale && mkfontdir' >/dev/null 2>&1 || true
	else
		echo "could not fetch Spleen; terminals will fall back to another font" >&2
	fi
	rm -rf "$SP"
fi

PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig:$PREFIX/lib64/pkgconfig:${PKG_CONFIG_PATH:-}
export PKG_CONFIG_PATH

# configure(): run meson setup; on failure print the log tail and the
# meson.build lines around the likely error.
configure() { # srcdir builddir [options...]
	src=$1; bld=$2; shift 2
	rm -rf "$bld"
	if ! meson setup "$bld" "$src" --prefix="$PREFIX" "$@"; then
		echo "---- meson failed; last log lines ----" >&2
		tail -n 25 "$bld/meson-logs/meson-log.txt" >&2
		echo "---- first 20 lines of $src/meson.build around the error ----" >&2
		sed -n '100,125p' "$src/meson.build" >&2
		exit 1
	fi
}

fetch() { # url dir
	if [ -d "$2/.git" ]; then git -C "$2" pull --ff-only; else git clone --depth 1 "$1" "$2"; fi
}

mkdir -p "$BUILD"

say "building neuwld"
fetch "$NEUWLD_URL" "$BUILD/neuwld"
configure "$BUILD/neuwld" "$BUILD/build-neuwld"
meson compile -C "$BUILD/build-neuwld"
doas meson install -C "$BUILD/build-neuwld"

say "building neuswc"
fetch "$NEUSWC_URL" "$BUILD/neuswc"
configure "$BUILD/neuswc" "$BUILD/build-neuswc" \
	-Dinput=libinput -Dxwayland=disabled -Dextra=true -Dexample=false
meson compile -C "$BUILD/build-neuswc"
doas meson install -C "$BUILD/build-neuswc"

say "building Evern"
cd "$ROOT"
# A config.h from before trails (branching, or the first gliding) no longer
# compiles: its branch_* settings are now glide_* and trail_*. Keep it as
# config.h.old and start again from config.def.h.
if [ -f config.h ] && ! grep -q 'glide_snap' config.h; then
	say "config.h is from before trails; saving it as config.h.old (branch_* is now glide_* and trail_*)"
	mv config.h config.h.old
fi
bmake clean
bmake
doas bmake install

if [ -f "$PREFIX/bin/swc-launch" ] && [ ! -u "$PREFIX/bin/swc-launch" ]; then
	doas chmod u+s "$PREFIX/bin/swc-launch"
fi

say "setting up man pages (mandoc)"
if ! grep -qs '/usr/local/share/man' /etc/man.conf 2>/dev/null; then
	doas sh -c 'echo "manpath /usr/local/share/man" >> /etc/man.conf'
fi
doas makewhatis /usr/local/share/man 2>/dev/null || true

say "log out and back in (or reboot) so the new groups apply, then from a TTY run:  swc-launch evern"
say "read the docs:  man evern"
