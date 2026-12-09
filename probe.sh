#!/bin/sh
# probe.sh CC PKG...
# Emits -D flags for optional neuswc features by trial-compiling a call
# against the installed swc.h. A feature whose call doesn't compile is left
# out of the build.
cc=$1
shift
cflags=$(pkg-config --cflags "$@" 2>/dev/null)
tmp=$(mktemp -d) || exit 0
trap 'rm -rf "$tmp"' EXIT

cat >"$tmp/getgeom.c" <<'EOF'
#include <swc.h>
void f(struct swc_window *w)
{
	struct swc_rectangle r;
	swc_window_get_geometry(w, &r);
	(void)r;
}
EOF
$cc $cflags -fsyntax-only -Werror=implicit-function-declaration \
	"$tmp/getgeom.c" >/dev/null 2>&1 && printf '%s ' -DHAVE_GETGEOM

cat >"$tmp/setpos.c" <<'EOF'
#include <swc.h>
void f(struct swc_window *w)
{
	swc_window_set_position(w, 1, 2);
}
EOF
$cc $cflags -fsyntax-only -Werror=implicit-function-declaration \
	"$tmp/setpos.c" >/dev/null 2>&1 && printf '%s ' -DHAVE_SETPOS
exit 0
