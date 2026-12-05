# dwm version
VERSION = 6.8

# Customize below to fit your system

# paths (per-user by default; make install PREFIX=/usr/local for system-wide)
PREFIX ?= ${HOME}/.local
BINDIR ?= ${PREFIX}/bin
MANPREFIX ?= ${PREFIX}/share/man

X11INC = /usr/X11R6/include
X11LIB = /usr/X11R6/lib

# Xinerama, comment if you don't want it
XINERAMALIBS  = -lXinerama
XINERAMAFLAGS = -DXINERAMA

# freetype
FREETYPELIBS = -lfontconfig -lXft
FREETYPEINC = /usr/include/freetype2
# OpenBSD (uncomment)
#FREETYPEINC = ${X11INC}/freetype2
#MANPREFIX = ${PREFIX}/man

# Icon theme lookup for windows without _NET_WM_ICON (libpng for PNG icons,
# the bundled nanosvg for SVG ones), comment to build without it
ICONTHEMELIBS  = -lpng -lm
ICONTHEMEFLAGS = -DICONTHEME

# vblank-paced move/resize by mouse (Present extension), comment to build
# without it; dwm then throttles at refreshrate (config.h)
PRESENTLIBS  = -lXpresent
PRESENTFLAGS = -DPRESENT

# built-in compositor with window fades (Composite, Damage, XFixes, Render),
# comment to build without it
COMPOSITORLIBS  = -lXcomposite -lXdamage -lXfixes -lXrender
COMPOSITORFLAGS = -DCOMPOSITOR

# the launcher's monitor targets "primary" and connector names (RandR 1.5),
# comment to build without it; dwm's monitors are used instead
RANDRLIBS  = -lXrandr
RANDRFLAGS = -DRANDR

# sanitizers, empty by default; the CI's sanitize jobs build with
#   make SANFLAGS="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g"
# (or set SANFLAGS in the environment: the tests rebuild with it too)
SANFLAGS ?=

# includes and libs
INCS = -I${X11INC} -I${FREETYPEINC}
LIBS = -L${X11LIB} -lX11 -lXext ${XINERAMALIBS} ${FREETYPELIBS} ${ICONTHEMELIBS} ${PRESENTLIBS} ${COMPOSITORLIBS} ${RANDRLIBS} -lm

# flags
CPPFLAGS = -D_DEFAULT_SOURCE -D_BSD_SOURCE -D_XOPEN_SOURCE=700L -DVERSION=\"${VERSION}\" ${XINERAMAFLAGS} ${ICONTHEMEFLAGS} ${PRESENTFLAGS} ${COMPOSITORFLAGS} ${RANDRFLAGS}
#CFLAGS   = -g -std=c99 -pedantic -Wall -O0 ${INCS} ${CPPFLAGS}
CFLAGS   = -std=c99 -pedantic -Wall -Wextra -Wno-deprecated-declarations -Os ${INCS} ${CPPFLAGS} ${SANFLAGS}
LDFLAGS  = ${LIBS} ${SANFLAGS}

# Solaris
#CFLAGS = -fast ${INCS} -DVERSION=\"${VERSION}\"
#LDFLAGS = ${LIBS}

# compiler and linker
CC = cc
