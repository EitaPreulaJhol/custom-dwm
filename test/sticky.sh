#!/bin/sh
# Sticky windows (Mod+p, _NET_WM_STATE_STICKY: floating on every tag, kept
# across a restart), edge snapping of floating windows dropped on a screen
# edge (halves, quarters, maximized, back to their size when dragged away)
# and docks (_NET_WM_WINDOW_TYPE_DOCK: not managed, their struts kept out of
# the work area). Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/ewmhwin test/ewmhwin.c -lX11 || exit 1

export HOME=/tmp/stickyhome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
cd /src
./dwm >/tmp/dwm.log 2>&1 &
DWM_PID=$!
PIDS=
trap 'kill $PIDS $DWM_PID $SETBG_PID $XVFB_PID 2>/dev/null || true' EXIT INT TERM
sleep 0.5

mkdir -p /out
OUT=/out/sticky.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
geom() {
	xwininfo -id "$1" | awk '/Absolute upper-left X/ {x=$4} /Absolute upper-left Y/ {y=$4}
		/Width:/ {w=$2} /Height:/ {h=$2} END {print x "," y " " w "x" h}'
}
shown() { xwininfo -id "$1" | awk '/Map State:/ {print $3}'; }
active() { xdotool getactivewindow 2>/dev/null; }
waitwin() { # title -> id
	i=0
	while [ $i -lt 60 ]; do
		W=$(xdotool search --name "^$1\$" 2>/dev/null | head -1)
		[ -n "$W" ] && break
		sleep 0.05
		i=$((i + 1))
	done
	sleep 0.4
	echo "$W"
}
open() { # title [ewmhwin options] -> window id
	t=$1
	shift
	/tmp/ewmhwin "$t" Test "$@" >/dev/null 2>&1 &
	PIDS="$PIDS $!"
	waitwin "$t"
}
netstate() { xprop -id "$1" _NET_WM_STATE | sed 's/.*= *//'; }
desktop() { xprop -id "$1" _NET_WM_DESKTOP | sed 's/.*= *//'; }
inlist() { xprop -root _NET_CLIENT_LIST | grep -ci "$(printf '0x%x' "$1")"; }

# 1. Mod+p: A floats and is sticky
A=$(open aaa)
key super+p
check "sticky state" "_NET_WM_STATE_STICKY" "$(netstate "$A")"
check "sticky desktop: all" "4294967295" "$(desktop "$A")"
check "sticky floats" true \
	"$(./dwm-msg get_focused | sed 's/.*"floating":\([a-z]*\).*/\1/')"
check "IPC sticky" true "$(./dwm-msg get_focused | sed 's/.*"sticky":\([a-z]*\).*/\1/')"

# 2. on every tag; another window keeps the focus after a tag switch
key super+2
check "tag 2: A shown" IsViewable "$(shown "$A")"
check "tag 2: A focused (nothing else there)" "$A" "$(active)"
B=$(open bbb)
check "B focused" "$B" "$(active)"
key super+1
check "tag 1: A shown" IsViewable "$(shown "$A")"
check "tag 1: B hidden" IsUnviewable "$(shown "$B")"
key super+2
check "back on tag 2: B focused, not A" "$B" "$(active)"

# 3. a client asking for sticky before it maps
S=$(open sss -sticky)
key super+3
check "requested sticky shown on tag 3" IsViewable "$(shown "$S")"

# 4. kept across a restart
./dwm-msg restart >/dev/null
sleep 1.5
check "after restart: A sticky" "_NET_WM_STATE_STICKY" "$(netstate "$A")"
check "after restart: A shown on tag 3" IsViewable "$(shown "$A")"
key super+4
check "after restart: A on tag 4 too" IsViewable "$(shown "$A")"

# 5. Mod+p again: A stays on the workspace shown (tag 4), only there
xdotool windowactivate "$A" 2>/dev/null
sleep 0.3
key super+p
check "unsticky: no state" "" "$(netstate "$A")"
check "unsticky: on tag 4" "3" "$(desktop "$A")"
key super+1
check "unsticky: hidden on tag 1" IsUnviewable "$(shown "$A")"
xdotool windowkill "$S" 2>/dev/null
sleep 0.3

# 6. edge snapping: a floating window dropped on the left edge
F=$(open fff -type UTILITY)
G=$(geom "$F")
FX=$(echo "$G" | cut -d, -f1)
FY=$(echo "$G" | sed 's/^[0-9]*,\([0-9]*\) .*/\1/')
check "floating at its size" "300x200" "$(echo "$G" | cut -d' ' -f2)"
drag() { # from x y via ... to x y (Button1 on the title bar)
	xdotool mousemove "$1" "$2" mousedown 1
	sleep 0.2
	shift 2
	while [ $# -gt 2 ]; do
		xdotool mousemove "$1" "$2"
		sleep 0.1
		shift 2
	done
	xdotool mousemove "$1" "$2"
	sleep 0.3
}
drag $((FX + 50)) $((FY - 9)) 300 300 100 300 0 300
SNAP=$(xdotool search --name '^dwm-snap$' 2>/dev/null | head -1)
check "preview while on the edge" "10,28 668x730" "$([ -n "$SNAP" ] && geom "$SNAP")"
xdotool mouseup 1
sleep 0.5
check "preview gone" IsUnMapped "$([ -n "$SNAP" ] && shown "$SNAP")"
check "left half" "10,46 668x712" "$(geom "$F")"

# 7. dragged away: back to its own size, under the pointer
drag 300 37 400 300 500 300
xdotool mouseup 1
sleep 0.4
check "restored size" "300x200" "$(geom "$F" | cut -d' ' -f2)"
G=$(geom "$F")
FX=$(echo "$G" | cut -d, -f1)
FY=$(echo "$G" | sed 's/^[0-9]*,\([0-9]*\) .*/\1/')
check "restored under the pointer" yes \
	"$([ "$FX" -le 500 ] && [ $((FX + 300)) -gt 500 ] && echo yes)"

# 8. top edge: the whole work area; top-left corner: a quarter
drag $((FX + 50)) $((FY - 9)) 683 200 683 0
xdotool mouseup 1
sleep 0.4
check "top edge: maximized" "10,46 1346x712" "$(geom "$F")"
drag 300 37 300 300 0 300 0 0
xdotool mouseup 1
sleep 0.4
check "corner: top-left quarter" "10,46 668x342" "$(geom "$F")"
drag 300 37 600 300 1365 760
xdotool mouseup 1
sleep 0.4
check "corner: bottom-right quarter" "688,416 668x342" "$(geom "$F")"
drag 900 407 700 300 700 767
xdotool mouseup 1
sleep 0.4
check "bottom edge alone: no snap" "300x200" "$(geom "$F" | cut -d' ' -f2)"
xdotool windowkill "$F" 2>/dev/null
sleep 0.3

# 9. docks: not managed, their struts shrink the work area
key super+2
check "B alone" "10,46 1346x712" "$(geom "$B")"
D=$(open dock -type DOCK -geom 1366x30+0+738 -strut 0 0 0 30)
check "dock not framed" "0,738 1366x30" "$(geom "$D")"
check "dock not in the client list" 0 "$(inlist "$D")"
check "bottom strut: B shorter" "10,46 1346x682" "$(geom "$B")"
xdotool windowkill "$D" 2>/dev/null
sleep 0.5
check "dock gone: B back" "10,46 1346x712" "$(geom "$B")"
L=$(open ldock -type DOCK -geom 40x768+0+0 -strut 40 0 0 0)
check "left strut: B moved" "50,46 1306x712" "$(geom "$B")"
BAR=$(xdotool search --class '^dwm$' 2>/dev/null | head -1)
check "left strut: bar moved too" "40" "$(geom "$BAR" | cut -d, -f1)"
xdotool windowkill "$L" 2>/dev/null
sleep 0.5
check "left dock gone" "10,46 1346x712" "$(geom "$B")"
kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"

echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
