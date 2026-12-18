#!/bin/sh
# Evern - NixOS setup
#
# This shit builds neuwld, neuswc and Evern with an LLVM-only toolchain (clang, lld,
# compiler-rt, llvm binutils, bmake: no gcc, GNU ld or GNU make) inside a
# nix-shell and installs them under ~/.local. Then it writes
# /etc/nixos/evern.nix (groups, graphics, a setuid swc-launch wrapper, the
# Spleen font) and runs nixos-rebuild switch.
#
# Even though NixOS uses Gnu utilites I tried to make it gnu-less even if NixOS itself still ships glibc and a GNU userland so only the build is GNU-free.
#
# swc-launch is installed as a root-owned copy in /var/lib/evern and wrapped
# setuid by NixOS nothing in your home directory ever runs as root.
#
# Run from the repository root as your normal user (it calls sudo itself whereas the alpine script uses Doas):
#   sh scripts/nixos-setup.sh
#
# Needs NixOS 24.11 or newer with a channel-based /etc/nixos/configuration.nix.
set -eu

PREFIX=${PREFIX:-$HOME/.local}
BUILD=${XDG_CACHE_HOME:-$HOME/.cache}/evern-build
NIXOS_DIR=${NIXOS_DIR:-/etc/nixos}
NEUWLD_URL=https://git.sr.ht/~shrub900/neuwld
NEUSWC_URL=https://git.sr.ht/~shrub900/neuswc
ROOT=${ROOT:-$(pwd)}
SELF=$ROOT/scripts/nixos-setup.sh
export PREFIX BUILD ROOT

say() { printf '\033[38;5;137m==>\033[0m %s\n' "$*"; }
die() { echo "$*" >&2; exit 1; }

# Everything that compiles runs here inside the nix-shell.
build() {
    cd "$ROOT"

    
    export CC=clang
    export CC_LD=lld
    export AR=llvm-ar NM=llvm-nm RANLIB=llvm-ranlib STRIP=llvm-strip OBJCOPY=llvm-objcopy 
    t=$(mktemp -d)
    printf 'int main(void) { return 0; }\n' > "$t/t.c"
    if clang --rtlib=compiler-rt -fuse-ld=lld -o "$t/t" "$t/t.c" >/dev/null 2>&1; then
        RTLIB=--rtlib=compiler-rt
        say "runtime: compiler-rt"
    else
        RTLIB=
        say "compiler-rt does not link here; using the default runtime"
    fi
    rm -rf "$t"

    # nothing here is in /usr/lib, so bake the rpath into what we build
    export LDFLAGS="$RTLIB -Wl,-rpath,$PREFIX/lib ${LDFLAGS:-}"
    PKG_CONFIG_PATH=$PREFIX/lib/pkgconfig:$PREFIX/lib64/pkgconfig:${PKG_CONFIG_PATH:-}
    export PKG_CONFIG_PATH

    mkdir -p "$BUILD"

    say "building neuwld"
    fetch "$NEUWLD_URL" "$BUILD/neuwld"
    configure "$BUILD/neuwld" "$BUILD/build-neuwld"
    meson compile -C "$BUILD/build-neuwld"
    meson install -C "$BUILD/build-neuwld"

    say "building neuswc"
    fetch "$NEUSWC_URL" "$BUILD/neuswc"
    configure "$BUILD/neuswc" "$BUILD/build-neuswc" \
        -Dinput=libinput -Dxwayland=disabled -Dextra=true -Dexample=false
    meson compile -C "$BUILD/build-neuswc"
    meson install -C "$BUILD/build-neuswc"

    say "building Evern"
    # A config.h from before trails (branching, or the first gliding) no longer
    # compiles: its branch_* settings are now glide_* and trail_*. Keep it as
    # config.h.old and start again from config.def.h.
    if [ -f config.h ] && ! grep -q 'glide_snap' config.h; then
        say "config.h is from before trails; saving it as config.h.old (branch_* is now glide_* and trail_*)"
        mv config.h config.h.old
    fi
    bmake clean
    bmake PREFIX="$PREFIX" LLVMFLAGS="-fuse-ld=lld $RTLIB -Wl,-rpath,$PREFIX/lib"
    # /etc is read-only on NixOS, so install into a staging dir and copy only
    # what belongs under $PREFIX; the font config goes in evern.nix instead.
    stage=$BUILD/stage
    rm -rf "$stage"
    bmake PREFIX="$PREFIX" DESTDIR="$stage" LLVMFLAGS="-fuse-ld=lld $RTLIB -Wl,-rpath,$PREFIX/lib" install
    mkdir -p "$PREFIX"
    cp -Rf "$stage$PREFIX/." "$PREFIX/"
    # branching is gone: its man page was replaced by evern-trails(7)
    rm -f "$PREFIX/share/man/man7/evern-branching.7"

    # EVERN_RPATH_ALL: lld leaves out Nix's library paths, so give every
    # installed binary the /nix/store directory of each library it cannot find.
    for f in "$PREFIX"/bin/evern "$PREFIX"/bin/evernpick "$PREFIX"/bin/swc-launch \
             "$PREFIX"/bin/swcsnap "$PREFIX"/lib/libswc.so* "$PREFIX"/lib64/libswc.so* \
             "$PREFIX"/lib/libneuwld*.so* "$PREFIX"/lib64/libneuwld*.so*; do
        [ -f "$f" ] && [ ! -L "$f" ] || continue
        rp=$(patchelf --print-rpath "$f" 2>/dev/null) || continue
        add=
        for lib in $(ldd "$f" 2>&1 | sed -n 's/^[[:space:]]*\(lib[^ ]*\) => not found.*/\1/p'); do
            name=${lib#lib}
            name=${name%%.so*}
            cands="$(pkg-config --variable=libdir "$name" 2>/dev/null || true) $(pkg-config --variable=libdir "lib$name" 2>/dev/null || true) $(env | sed -n 's/^NIX_LDFLAGS[^=]*=//p')"
            for d in $cands; do
                d=${d#-L}
                case $d in
                /nix/store/*)
                    if [ -e "$d/$lib" ]; then
                        case ":$rp:$add:" in *":$d:"*) ;; *) add=${add:+$add:}$d ;; esac
                        break
                    fi
                    ;;
                esac
            done
        done
        if [ -n "$add" ]; then
            patchelf --set-rpath "${rp:+$rp:}$add" "$f"
        fi
    done

    # evern-fix10: bake the Nix store library dirs into what we installed
    say "fixing rpaths"
    D=
    for t in ${NIX_LDFLAGS:-}; do
        case $t in
            -L/nix/store/*)
                d=${t#-L}
                [ -d "$d" ] || continue
                case ":$D:" in *":$d:"*) ;; *) D=${D:+$D:}$d ;; esac ;;
        esac
    done
    for p in wayland-server libdrm libdrm_intel libdrm_nouveau libinput xkbcommon pixman-1 libudev fontconfig freetype2; do
        d=$(pkg-config --variable=libdir "$p" 2>/dev/null) || continue
        [ -d "$d" ] || continue
        case ":$D:" in *":$d:"*) ;; *) D=${D:+$D:}$d ;; esac
    done
    RP="$PREFIX/lib:$D"
    FIXFILES=$(find "$PREFIX" -type f \( -name evern -o -name evernpick -o -name 'libswc.so*' -o -name 'libneuwld.so*' \))
    for f in $FIXFILES; do
        patchelf --force-rpath --set-rpath "$RP" "$f"
        echo "patched $f"
    done
    for f in $FIXFILES; do
        if ldd "$f" 2>&1 | grep 'not found'; then
            echo "still missing libraries in $f" >&2
            echo "rpath was: $RP" >&2
            exit 1
        fi
    done

    # swc-launch will run as root, so a copy of it must not search a directory
    # you can write to: keep only the /nix/store entries of its rpath.
    say "preparing swc-launch for the setuid wrapper"
    cp "$PREFIX/bin/swc-launch" "$BUILD/swc-launch.safe"
    rp=$(patchelf --print-rpath "$BUILD/swc-launch.safe")
    keep=
    oldifs=$IFS
    IFS=:
    for d in $rp; do
        case $d in /nix/store/*) keep=${keep:+$keep:}$d ;; esac
    done
    IFS=$oldifs
    # EVERN_RPATH_FIX: lld skips Nix's automatic rpath entries, so add the
    # /nix/store directory of every library ldd cannot find. Candidates come
    # from pkg-config and from the -L paths of the nix-shell.
    for lib in $(ldd "$BUILD/swc-launch.safe" 2>&1 | sed -n 's/^[[:space:]]*\(lib[^ ]*\) => not found.*/\1/p'); do
        name=${lib#lib}
        name=${name%%.so*}
        cands="$(pkg-config --variable=libdir "$name" 2>/dev/null || true) $(env | sed -n 's/^NIX_LDFLAGS[^=]*=//p')"
        for d in $cands; do
            d=${d#-L}
            case $d in
            /nix/store/*)
                if [ -e "$d/$lib" ]; then
                    case ":$keep:" in *":$d:"*) ;; *) keep=${keep:+$keep:}$d ;; esac
                    break
                fi
                ;;
            esac
        done
    done
    patchelf --set-rpath "$keep" "$BUILD/swc-launch.safe"
    if command -v ldd >/dev/null 2>&1 && ldd "$BUILD/swc-launch.safe" 2>&1 | grep -q 'not found'; then
        die "swc-launch needs a library that is not in the Nix store; cannot make a safe wrapper"
    fi
}

# configure srcdir builddir [options...]: meson setup, with the log tail on failure
configure() {
    src=$1; bld=$2; shift 2
    rm -rf "$bld"
    if ! meson setup "$bld" "$src" --prefix="$PREFIX" "$@"; then
        echo "---- meson failed; last log lines ----" >&2
        tail -n 25 "$bld/meson-logs/meson-log.txt" >&2
        exit 1
    fi
}

# fetch url dir
fetch() {
    if [ -d "$2/.git" ]; then git -C "$2" pull --ff-only; else git clone --depth 1 "$1" "$2"; fi
}

module() {
    cat <<NIX
# Written by Evern's scripts/nixos-setup.sh. Safe to delete if you drop Evern.
{ pkgs, lib, ... }:
{
  hardware.graphics.enable = true;
  users.users.$USER.extraGroups = [ "input" "video" ];

  # swc-launch has to be setuid root to open the DRM and input devices. The
  # source is a root-owned copy, not the file in your home directory.
  security.wrappers.swc-launch = {
    setuid = true;
    owner = "root";
    group = "root";
    source = "\${/var/lib/evern/swc-launch}";
  };

  fonts.packages = [ pkgs.spleen ];
  fonts.fontconfig.allowBitmaps = lib.mkForce true;
  fonts.fontconfig.defaultFonts.monospace = lib.mkForce [ "Spleen" ];
  fonts.fontconfig.localConf = ''
    <?xml version="1.0"?>
    <!DOCTYPE fontconfig SYSTEM "urn:fontconfig:fonts.dtd">
    <fontconfig>
    <selectfont>
      <acceptfont>
        <pattern><patelt name="family"><string>spleen</string></patelt></pattern>
      </acceptfont>
    </selectfont>
    <alias binding="same">
      <family>monospace</family>
      <prefer><family>spleen</family></prefer>
    </alias>
    </fontconfig>
  '';

  # The libraries Evern and neuswc were linked against. Listing them here keeps
  # nix-collect-garbage from deleting what the binaries in $PREFIX need.
  environment.systemPackages = with pkgs; [
    foot bemenu
    wayland libdrm libinput libxkbcommon pixman udev fontconfig freetype
  ];
}
NIX
}

if [ "${1:-}" = build ]; then
    build
    exit 0
fi

[ -f "$ROOT/evern.c" ] || die "run this from the Evern repository root"
command -v nixos-rebuild >/dev/null 2>&1 || die "this is not NixOS (nixos-rebuild not found)"
command -v nix-shell >/dev/null 2>&1 || die "nix-shell not found"
if command -v sudo >/dev/null 2>&1; then SUDO=sudo
elif command -v doas >/dev/null 2>&1; then SUDO=doas
else die "need sudo or doas"; fi
USER=$(id -un)

v=$(nixos-version)
major=${v%%.*}
rest=${v#*.}
minor=${rest%%.*}
minor=${minor%%[!0-9]*}
case $major in *[!0-9]*|'') major=99;; esac
case $minor in ''|*[!0-9]*) minor=0;; esac
if [ "$major" -lt 24 ] || { [ "$major" -eq 24 ] && [ "$minor" -lt 11 ]; }; then
    die "NixOS 24.11 or newer is required (found $v)"
fi

mkdir -p "$BUILD"
cat > "$BUILD/shell.nix" <<'NIX'
{ pkgs ? import <nixpkgs> {} }:
(pkgs.mkShell.override { stdenv = pkgs.llvmPackages.stdenv; }) {
  nativeBuildInputs = with pkgs; [
    llvmPackages.lld llvmPackages.llvm
    meson ninja pkg-config git bmake wayland-scanner patchelf
  ];
  buildInputs = with pkgs; [
    wayland wayland-protocols libdrm libinput libxkbcommon pixman udev
    fontconfig freetype llvmPackages.compiler-rt
  ];
}
NIX

say "building inside nix-shell (this takes a few minutes)"
nix-shell "$BUILD/shell.nix" --run "sh '$SELF' build"

[ -f "$BUILD/swc-launch.safe" ] || die "build finished but swc-launch is missing"

say "installing the root-owned swc-launch copy"
$SUDO install -d -m 755 /var/lib/evern
$SUDO install -m 755 "$BUILD/swc-launch.safe" /var/lib/evern/swc-launch

# ~/.local/bin goes last: the setuid wrapper in /run/wrappers/bin must win.
for f in "$HOME/.profile" "$HOME/.bash_profile"; do
    [ "$f" = "$HOME/.profile" ] || [ -f "$f" ] || continue
    grep -qs '# evern' "$f" || printf '\n# evern\ncase ":$PATH:" in *":%s/bin:"*) ;; *) PATH="$PATH:%s/bin" ;; esac\nexport PATH\n' "$PREFIX" "$PREFIX" >> "$f"
done

say "writing $NIXOS_DIR/evern.nix"
module | $SUDO tee "$NIXOS_DIR/evern.nix" >/dev/null

if [ -e "$NIXOS_DIR/flake.nix" ]; then
    say "this system uses flakes: add ./evern.nix to your host's modules, then run"
    say "  sudo nixos-rebuild switch --flake $NIXOS_DIR#<host>"
    exit 0
fi

if ! grep -qs 'evern\.nix' "$NIXOS_DIR/configuration.nix"; then
    [ -e "$NIXOS_DIR/configuration.nix.bak-evern" ] || \
        $SUDO cp "$NIXOS_DIR/configuration.nix" "$NIXOS_DIR/configuration.nix.bak-evern"
    $SUDO sed -i 's|\./hardware-configuration\.nix|./hardware-configuration.nix ./evern.nix|' "$NIXOS_DIR/configuration.nix"
    grep -qs 'evern\.nix' "$NIXOS_DIR/configuration.nix" || \
        die "could not edit configuration.nix; add ./evern.nix to its imports, then run: sudo nixos-rebuild switch"
fi

say "running nixos-rebuild switch"
$SUDO nixos-rebuild switch

say "log out and back in (or reboot) so the new groups apply, then from a TTY run:  swc-launch evern"
say "read the docs:  man evern"
