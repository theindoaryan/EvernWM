# Evern - a plain, earthy Wayland compositor on neuswc
# Builds with bmake or any make: bmake && doas bmake install
# See LICENSE file for copyright and license details.

VERSION = 0.1

PREFIX    = /usr/local
MANPREFIX = ${PREFIX}/share/man
SESSIONS  = ${PREFIX}/share/wayland-sessions

CC = clang

# gnuless: link with lld and compiler-rt instead of GNU ld and libgcc
LLVMFLAGS = -fuse-ld=lld --rtlib=compiler-rt

# pkg-config name of the neuswc library; change if your install names it
# differently (check: pkg-config --list-all | grep swc)
SWC_PC = swc
PKGS   = ${SWC_PC} wayland-server xkbcommon

# optional neuswc features, found by trial compile (see probe.sh)
FEATURES != sh probe.sh "${CC}" ${PKGS}

CPPFLAGS = -D_POSIX_C_SOURCE=200809L -DVERSION=\"${VERSION}\" ${FEATURES}
CFLAGS   = -std=c99 -pedantic -Wall -Wextra -Os `pkg-config --cflags ${PKGS}`
LDFLAGS  = ${LLVMFLAGS} `pkg-config --libs ${PKGS}`

SRC = evern.c commands.c config.c cursor.c drag.c glide.c tabs.c menu.c util.c
OBJ = ${SRC:.c=.o}

XDGXML != pkg-config --variable=pkgdatadir wayland-protocols
XDGXML := ${XDGXML}/stable/xdg-shell/xdg-shell.xml
PICKPKGS = wayland-client
PICKCFLAGS != pkg-config --cflags ${PICKPKGS}
PICKLIBS != pkg-config --libs ${PICKPKGS}

all: evern evernpick

xdg-shell-client-protocol.h:
	wayland-scanner client-header ${XDGXML} $@

xdg-shell-protocol.c:
	wayland-scanner private-code ${XDGXML} $@

evernpick: evernpick.c spleen16.h xdg-shell-client-protocol.h xdg-shell-protocol.c
	${CC} ${CPPFLAGS} -std=c99 -Wall -Wextra -Os ${PICKCFLAGS} -I. -o $@ evernpick.c xdg-shell-protocol.c ${PICKLIBS} -lm ${LLVMFLAGS}

.c.o:
	${CC} ${CPPFLAGS} ${CFLAGS} -c $<

${OBJ}: evern.h util.h
config.o: config.h

# your configuration: copied once from config.def.h, then yours to edit
config.h:
	cp config.def.h $@

evern: ${OBJ}
	${CC} -o $@ ${OBJ} ${LDFLAGS} -lm

clean:
	rm -f evern evernpick ${OBJ} xdg-shell-client-protocol.h xdg-shell-protocol.c

install: all
	mkdir -p ${DESTDIR}${PREFIX}/bin
	cp -f evern evernpick ${DESTDIR}${PREFIX}/bin
	chmod 755 ${DESTDIR}${PREFIX}/bin/evern ${DESTDIR}${PREFIX}/bin/evernpick
	mkdir -p ${DESTDIR}/etc/fonts/conf.d
	cp -f evern-fonts.conf ${DESTDIR}/etc/fonts/conf.d/99-evern-spleen.conf
	chmod 644 ${DESTDIR}/etc/fonts/conf.d/99-evern-spleen.conf
	-fc-cache -f
	mkdir -p ${DESTDIR}${MANPREFIX}/man1 ${DESTDIR}${MANPREFIX}/man7
	sed "s/VERSION/${VERSION}/g" < evern.1 > ${DESTDIR}${MANPREFIX}/man1/evern.1
	cp -f evern-trails.7 evern-linking.7 ${DESTDIR}${MANPREFIX}/man7
	-rm -f ${DESTDIR}${MANPREFIX}/man7/evern-branching.7
	chmod 644 ${DESTDIR}${MANPREFIX}/man1/evern.1 \
	    ${DESTDIR}${MANPREFIX}/man7/evern-trails.7 ${DESTDIR}${MANPREFIX}/man7/evern-linking.7
	mkdir -p ${DESTDIR}${SESSIONS}
	cp -f evern.desktop ${DESTDIR}${SESSIONS}
	chmod 644 ${DESTDIR}${SESSIONS}/evern.desktop

uninstall:
	rm -f ${DESTDIR}${PREFIX}/bin/evern ${DESTDIR}${PREFIX}/bin/evernpick
	rm -f ${DESTDIR}${MANPREFIX}/man1/evern.1 ${DESTDIR}${MANPREFIX}/man7/evern-trails.7 \
	    ${DESTDIR}${MANPREFIX}/man7/evern-branching.7 ${DESTDIR}${MANPREFIX}/man7/evern-linking.7
	rm -f ${DESTDIR}${SESSIONS}/evern.desktop

.PHONY: all clean install uninstall
