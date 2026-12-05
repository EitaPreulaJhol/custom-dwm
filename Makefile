# dwm - dynamic window manager
# See LICENSE file for copyright and license details.

include config.mk

INSTALL ?= install
DESTDIR ?=

SRC = drw.c dwm.c icontheme.c util.c
OBJ = ${SRC:.c=.o}
# included by dwm.c (one translation unit)
INC = bar.c mouse.c outline.c state.c tree.c deco.c treeresize.c swallow.c dock.c tasks.c overview.c colorpick.c floatcont.c sync.c ipc.c layouts.c alttab.c comp.c launcher.c menu.c search.c status.c

all: dwm dwm-msg

.c.o:
	${CC} -c ${CFLAGS} $<

${OBJ}: config.mk
dwm.o: config.h drw.h icontheme.h launcher.h util.h ${INC}
icontheme.o: icontheme.h util.h nanosvg/nanosvg.h nanosvg/nanosvgrast.h
drw.o: drw.h util.h
util.o: util.h

dwm: ${OBJ}
	${CC} -o $@ ${OBJ} ${LDFLAGS}

dwm-msg: dwm-msg.c config.mk
	${CC} ${CFLAGS} -o $@ dwm-msg.c -L${X11LIB} -lX11

# libFuzzer harnesses (fuzz/fuzz.c), one binary per parser: run one with
#   fuzz/fuzz-desktop -max_total_time=60 fuzz/corpus/desktop
FUZZTARGETS = desktop toml flags rule tree kbd trunc
FUZZCC ?= clang
FUZZFLAGS = -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all

fuzz: ${FUZZTARGETS:%=fuzz/fuzz-%}

fuzz/fuzz-%: fuzz/fuzz.c dwm.c ${INC} drw.c drw.h icontheme.c icontheme.h util.c util.h config.h config.mk
	${FUZZCC} ${FUZZFLAGS} ${INCS} ${CPPFLAGS} -DFUZZ_$$(echo $* | tr a-z A-Z) \
		-o $@ fuzz/fuzz.c drw.c icontheme.c util.c ${LIBS}

clean:
	rm -f dwm dwm-msg ${OBJ} dwm-${VERSION}.tar.gz ${FUZZTARGETS:%=fuzz/fuzz-%}

dist: clean
	mkdir -p dwm-${VERSION}
	cp -R LICENSE Makefile README.md config.h config.mk\
		dwm.1 dwm-msg.1 drw.h icontheme.h launcher.h util.h ${INC} dwm-msg.c ${SRC} transient.c patches integration nanosvg \
		dwm-${VERSION}
	tar -cf dwm-${VERSION}.tar dwm-${VERSION}
	gzip dwm-${VERSION}.tar
	rm -rf dwm-${VERSION}

install: install-wm install-session

# Atomic replace: the running dwm keeps its old inode, so `make install`
# never fails with "Text file busy" and the current session is undisturbed.
install-wm: all
	${INSTALL} -d "${DESTDIR}${BINDIR}" "${DESTDIR}${MANPREFIX}/man1"
	tmp="${DESTDIR}${BINDIR}/dwm.$$$$"; \
	${INSTALL} -m 755 dwm "$${tmp}" && \
	mv -f "$${tmp}" "${DESTDIR}${BINDIR}/dwm"
	${INSTALL} -m 755 dwm-msg "${DESTDIR}${BINDIR}/dwm-msg"
	tmp="${DESTDIR}${MANPREFIX}/man1/dwm.1.$$$$"; \
	sed "s/VERSION/${VERSION}/g" < dwm.1 > "$${tmp}" && \
	chmod 644 "$${tmp}" && \
	mv -f "$${tmp}" "${DESTDIR}${MANPREFIX}/man1/dwm.1"
	sed "s/VERSION/${VERSION}/g" < dwm-msg.1 > "${DESTDIR}${MANPREFIX}/man1/dwm-msg.1"
	chmod 644 "${DESTDIR}${MANPREFIX}/man1/dwm-msg.1"

# Session files are per-user; skip them for root/system and DESTDIR installs.
install-session:
	@if [ -z "${DESTDIR}" ] && [ "$$(id -u)" -ne 0 ]; then \
		./integration/install.sh; \
	else \
		echo "Skipping per-user session files (run ./integration/install.sh as your user)."; \
	fi

install-local: install-wm

uninstall:
	rm -f "${DESTDIR}${BINDIR}/dwm" "${DESTDIR}${BINDIR}/dwm-msg" \
		"${DESTDIR}${MANPREFIX}/man1/dwm.1" "${DESTDIR}${MANPREFIX}/man1/dwm-msg.1"

.PHONY: all fuzz clean dist install install-wm install-session install-local uninstall
