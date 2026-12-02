#!/bin/sh
# showtitlebar = 0: no per-window title bar on tiled or floating windows
# (frame extents, client at the frame's top, no title window mapped); only
# the stacked/tabbed container holding the focus shows a strip, one line
# with the focused window's title, also across task switches. Builds a copy of the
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
cc -O2 -o /tmp/inputshape test/inputshape.c -lX11 -lXext || exit 1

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
absy() { info "$1" "Absolute upper-left Y:"; }
TH=18
# mapped title strips, and the geometry of the (first) mapped one
nstrips() {
	n=0
	for w in $(xdotool search --name '^dwm-tabs$' 2>/dev/null); do
		[ "$(info "$w" "Map State:")" = IsViewable ] && n=$((n + 1))
	done
	echo $n
}
strip() { # field
	for w in $(xdotool search --name '^dwm-tabs$' 2>/dev/null); do
		[ "$(info "$w" "Map State:")" = IsViewable ] && { info "$w" "$1"; return; }
	done
}
striph() { strip "Height:"; }
stripw() { strip "Width:"; }
stripwin() {
	for w in $(xdotool search --name '^dwm-tabs$' 2>/dev/null); do
		[ "$(info "$w" "Map State:")" = IsViewable ] && { echo "$w"; return; }
	done
}
# bounding shape of the strip as "x width" of its tab: the one rectangle
# of the top band ("" if none or several). The inactive tabs' lines,
# 2px tall above the focus outline, make a band of their own.
striptab() {
	/tmp/inputshape "$(stripwin)" | awk '/^rect/ && $3 == 0 {n++; r = $2 " " $4}
		END {if (n == 1) print r}'
}
# "x:width" of the inactive tabs' lines, in order
striplines() {
	/tmp/inputshape "$(stripwin)" | awk 'BEGIN {n = 0}
		/^rect/ && $3 == 0 {tab = $2}
		/^rect/ && $3 > 0 && $5 == 2 {x[n] = $2; w[n++] = $4}
		END {for (i = 0; i < n; i++) if (x[i] != tab) {printf "%s%s:%s", s, x[i], w[i]; s = " "}
			print ""}'
}
stripy() { strip "Absolute upper-left Y:"; }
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

# 4. stacked/tabbed: one strip of one line (the focused window's title),
#    only on the innermost container holding the focus
key super+w
check "tabbed: one strip" 1 "$(nstrips)"
check "tabbed: the strip is one line" "$TH" "$(striph)"
check "tabbed: no per-window title" "0, 0, 0, 0" "$(prop "$A" _NET_FRAME_EXTENTS)"
check "tabbed: the focused window right under the strip" \
	"$(($(stripy) + TH))" "$(absy "$(parent "$D")")"
# the strip is cut down to the focused window's tab, the last of 3
SW=$(stripw)
CW=$((SW / 3))
check "tabbed: the strip is only the focused tab" "$((2 * CW)) $((SW - 2 * CW))" "$(striptab)"
check "tabbed: a line across each other tab" "1:$((CW - 2)) $((CW + 1)):$((CW - 2))" "$(striplines)"
key super+Left
check "tabbed: the tab follows the focus" "$CW $CW" "$(striptab)"
check "tabbed: the lines follow the focus" "1:$((CW - 2)) $((2 * CW + 1)):$((SW - 2 * CW - 2))" "$(striplines)"
# a click on a line focuses that tab's window
SX=$(strip "Absolute upper-left X:")
# the line: 2px, right on top of the 2px outline at the bottom of the strip
xdotool mousemove --sync $((SX + 10)) $(($(stripy) + TH - 3)) click 1
sleep 0.3
xdotool mousemove 683 600
check "click on the first line: its tab focused" "0 $CW" "$(striptab)"
check "click on the first line: lines of the others" "$((CW + 1)):$((CW - 2)) $((2 * CW + 1)):$((SW - 2 * CW - 2))" "$(striplines)"
key super+Right
key super+Right
key super+s
check "stacked with 3 windows: still one line" "$TH" "$(striph)"
check "stacked: the whole strip" "0 $SW" "$(striptab)"
check "stacked: no lines" "" "$(striplines)"
key super+e
check "split: no strip" 0 "$(nstrips)"
# D and a new E in a tabbed container next to A and B
key super+v
E=$(spawn we ClassE)
key super+w
check "nested tabbed, focused: one strip" 1 "$(nstrips)"
TOPB=$(absy "$(parent "$B")")
key super+Left
check "to the other tab: still one strip" 1 "$(nstrips)"
key super+Left
check "focus out of the container: no strip" 0 "$(nstrips)"
check "focus out: the container's window gets the strip's height back" \
	"$TOPB" "$(absy "$(parent "$D")")"
key super+Right
check "focus back in: strip again" 1 "$(nstrips)"
check "focus back in: window under the strip" "$(($(stripy) + TH))" "$(absy "$(parent "$D")")"
# another task, without tabbed containers, and back
key super+n
key Escape
check "new task: no strip" 0 "$(nstrips)"
F=$(spawn wf ClassF)
check "new task with a window: no strip" 0 "$(nstrips)"
key ctrl+super+1
check "back in the first task: strip again" 1 "$(nstrips)"
key ctrl+super+2
check "second task again: no strip" 0 "$(nstrips)"
key ctrl+super+1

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
