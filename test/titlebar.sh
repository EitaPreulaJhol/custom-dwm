#!/bin/sh
# showtitlebar = 0: no per-window title bar on tiled or floating windows
# (frame extents, client at the frame's top, no title window mapped), while
# stacked/tabbed containers keep their title strip. Builds a copy of the
# sources with the option off, so the checkout is left as is.
# Exits non-zero on failure.
set -u

rm -rf /tmp/notitle
mkdir -p /tmp/notitle
cp -r /src/. /tmp/notitle/
cd /tmp/notitle
sed -i 's/^\(static const int showtitlebar *= *\)1;/\10;/' config.h
grep -q '^static const int showtitlebar *= *0;' config.h || { echo "showtitlebar not found in config.h"; exit 1; }
make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/ewmhwin test/ewmhwin.c -lX11 || exit 1
cc -O2 -o /tmp/clientmsg test/clientmsg.c -lX11 || exit 1

export HOME=/tmp/titlehome
rm -rf "$HOME"
mkdir -p "$HOME"

DISPLAY_NUM="${DISPLAY_NUM:-99}"
export DISPLAY=":${DISPLAY_NUM}"
rm -f "/tmp/.X${DISPLAY_NUM}-lock" "/tmp/.X11-unix/X${DISPLAY_NUM}"
Xvfb ":${DISPLAY_NUM}" -screen 0 1366x768x24 -dpi 92 -nolisten tcp >/tmp/xvfb.log 2>&1 &
XVFB_PID=$!
i=0
while [ ! -S "/tmp/.X11-unix/X${DISPLAY_NUM}" ] && [ $i -lt 200 ]; do
	sleep 0.025
	i=$((i + 1))
done

/tmp/setbg '#888888' &
SETBG_PID=$!
./dwm >/tmp/dwm.log 2>&1 &
DWM_PID=$!
trap 'pkill -x ewmhwin; kill $DWM_PID $SETBG_PID $XVFB_PID 2>/dev/null || true' EXIT INT TERM
sleep 0.5

mkdir -p /out
OUT=/out/titlebar.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
spawn() { # name class [opts] -> window id
	/tmp/ewmhwin "$@" >/dev/null 2>&1 &
	i=0
	while [ $i -lt 50 ]; do
		W=$(xdotool search --name "^$1\$" 2>/dev/null | head -1)
		[ -n "$W" ] && break
		sleep 0.05
		i=$((i + 1))
	done
	sleep 0.3
	echo "$W"
}
prop() { xprop -id "$1" -notype "$2" 2>/dev/null | sed -n 's/^[^=]*= *//p'; }
parent() { xwininfo -id "$1" -tree | awk '/Parent window id:/ {print $4}'; }
info() { xwininfo -id "$1" | awk -v k="$2" 'index($0, k) {print $NF}'; }
# mapped children of a frame other than the client (a title bar)
titles() { # client
	F=$(parent "$1")
	n=0
	for w in $(xwininfo -id "$F" -children | awk '/^ +0x/ {print $1}'); do
		[ "$w" = "$(printf '0x%x' "$1")" ] && continue
		[ "$(info "$w" "Map State:")" = IsViewable ] && n=$((n + 1))
	done
	echo $n
}
tabstrip() {
	for w in $(xdotool search --name '^dwm-tabs$' 2>/dev/null); do
		[ "$(info "$w" "Map State:")" = IsViewable ] && { echo yes; return; }
	done
	echo no
}
noframe() { # client: frame and client have the same height
	[ "$(info "$(parent "$1")" "Height:")" = "$(info "$1" "Height:")" ] && echo yes || echo no
}

# 1. a tiled window: no title bar at all
A=$(spawn wa ClassA)
check "tiled: no title extents" "0, 0, 0, 0" "$(prop "$A" _NET_FRAME_EXTENTS)"
check "tiled: client at frame top" 0 "$(info "$A" "Relative upper-left Y:")"
check "tiled: frame as tall as the client" yes "$(noframe "$A")"
check "tiled: no title window mapped" 0 "$(titles "$A")"

# 2. a second tiled one, and the focused/unfocused switch keeps it so
B=$(spawn wb ClassB)
key super+Left
check "unfocused tiled: still no title" 0 "$(titles "$B")"
check "focused tiled: still no title" 0 "$(titles "$A")"

# 3. a floating window (dialog type) and Mod+space
D=$(spawn wd ClassD -type DIALOG)
check "floating: no title extents" "0, 0, 0, 0" "$(prop "$D" _NET_FRAME_EXTENTS)"
check "floating: client at frame top" 0 "$(info "$D" "Relative upper-left Y:")"
check "floating: no title window mapped" 0 "$(titles "$D")"
key super+space
check "toggled to tiled: no title" "0, 0, 0, 0" "$(prop "$D" _NET_FRAME_EXTENTS)"
key super+space
check "toggled back to floating: no title" "0, 0, 0, 0" "$(prop "$D" _NET_FRAME_EXTENTS)"
key super+space

# 4. tabbed containers keep their title strip
key super+w
check "tabbed: title strip shown" yes "$(tabstrip)"
check "tabbed: no per-window title" "0, 0, 0, 0" "$(prop "$A" _NET_FRAME_EXTENTS)"
key super+e
check "splith: no strip" no "$(tabstrip)"

# 5. _NET_REQUEST_FRAME_EXTENTS before mapping: no title in the estimate
ROOT=$(xwininfo -root | awk '/Window id:/ {print $4}')
/tmp/clientmsg "$ROOT" _NET_REQUEST_FRAME_EXTENTS
sleep 0.2
check "requested extents: no title" "0, 0, 0, 0" "$(prop "$ROOT" _NET_FRAME_EXTENTS)"

check "focus outline shown" IsViewable "$(xwininfo -name dwm-focus-outline | awk '/Map State:/ {print $3}')"
check "dwm alive" yes "$(kill -0 $DWM_PID 2>/dev/null && echo yes || echo no)"

import -window root /out/titlebar-end.png 2>/dev/null || true
echo "fails: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
