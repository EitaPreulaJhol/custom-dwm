#!/bin/sh
# Resizing tiled windows with the mouse (Mod+Button3 on a window drags its
# border with the neighbour, Button1 on the gap between two windows drags
# that gap) and i3's focus parent/child (the outline around the container,
# layout, move, send to a tag and close acting on all of it). Exits non-zero
# on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1

export HOME=/tmp/treeresizehome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
OUT=/out/treeresize.txt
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
outline() {
	W=$(xdotool search --name '^dwm-focus-outline$' 2>/dev/null | head -1)
	[ -n "$W" ] && [ "$(shown "$W")" = IsViewable ] && geom "$W"
}
open() { # title -> window id
	xmessage -name "$1" -title "$1" -geometry 300x200+100+100 "$1" >/dev/null 2>&1 &
	PIDS="$PIDS $!"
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
gone() { # window id -> yes when it no longer exists
	xwininfo -id "$1" >/dev/null 2>&1 && echo no || echo yes
}
contfocused() { ./dwm-msg get_tree | grep -c '"focused":true,"nodes"'; }

# Work area 10,28 1346x730 inside the outer gaps; 18px title bars.

# 1. Mod+Button3 near B's left edge drags the border between A and B
A=$(open aaa)
B=$(open bbb)
check "A left half" "10,46 668x712" "$(geom "$A")"
check "B right half" "688,46 668x712" "$(geom "$B")"
xdotool mousemove 690 300 keydown super mousedown 3
sleep 0.2
xdotool mousemove 800 300
sleep 0.1
xdotool mousemove 900 300
sleep 0.2
xdotool mouseup 3 keyup super
sleep 0.4
check "B tiled after the drag" false \
	"$(./dwm-msg get_windows | tr '}' '\n' | grep '"title":"bbb"' | sed 's/.*"floating":\([a-z]*\).*/\1/')"
check "A grew to the pointer" "10,46 885x712" "$(geom "$A")"
check "B shrank" "905,46 451x712" "$(geom "$B")"

# 2. Button1 on the gap between them drags it
xdotool mousemove 900 300 mousedown 1
sleep 0.2
xdotool mousemove 700 300
sleep 0.1
xdotool mousemove 600 300
sleep 0.2
xdotool mouseup 1
sleep 0.4
check "gap drag: A" "10,46 585x712" "$(geom "$A")"
check "gap drag: B" "605,46 751x712" "$(geom "$B")"

# 3. a gap between rows (split v on B, C below it)
xdotool mousemove 900 300 click 1
sleep 0.2
key super+v
C=$(open ccc)
check "B top right" "605,46 751x342" "$(geom "$B")"
check "C bottom right" "605,416 751x342" "$(geom "$C")"
xdotool mousemove 900 393 mousedown 1
sleep 0.2
xdotool mousemove 900 450
sleep 0.1
xdotool mousemove 900 500
sleep 0.2
xdotool mouseup 1
sleep 0.4
check "row gap drag: B" "605,46 751x449" "$(geom "$B")"
check "row gap drag: C" "605,523 751x235" "$(geom "$C")"
check "row gap drag: A untouched" "10,46 585x712" "$(geom "$A")"

# 4. focus parent: the column of B and C has the focus
check "C focused" "$C" "$(active)"
check "C outlined" "603,503 755x257" "$(outline)"
key super+a
check "focus parent: a container in the tree" 1 "$(contfocused)"
check "focus parent: outline around the column" "603,26 755x734" "$(outline)"
key super+a
check "focus parent stops below the workspace" 1 "$(contfocused)"
key super+shift+a
check "focus child: back to the window" 0 "$(contfocused)"
check "focus child: outline on C" "603,503 755x257" "$(outline)"

# 5. a layout key acts on the focused container
key super+a
key super+w
check "column tabbed: C shown" IsViewable "$(shown "$C")"
check "column tabbed: B hidden" IsUnviewable "$(shown "$B")"
key super+e
check "toggle split: B back" IsViewable "$(shown "$B")"
check "still the container" 1 "$(contfocused)"

# 6. move: the whole column goes left of A
key super+shift+Left
check "moved column: B on the left" "10" "$(geom "$B" | cut -d, -f1)"
check "moved column: C under B" "10" "$(geom "$C" | cut -d, -f1)"
check "moved column: A on the right" "yes" "$([ "$(geom "$A" | cut -d, -f1)" -gt 600 ] && echo yes)"

# 7. send the column to tag 3, as it is
key super+shift+3
check "A alone on tag 1" "10,46 1346x712" "$(geom "$A")"
check "B left with it" IsUnviewable "$(shown "$B")"
key super+3
check "tag 3: B on top" "10,46 1346x" "$(geom "$B" | sed 's/[0-9]*$//')"
check "tag 3: C below" "10" "$(geom "$C" | cut -d, -f1)"
check "tag 3: still split v" "yes" "$([ "$(geom "$C" | sed 's/.*,\([0-9]*\) .*/\1/')" -gt 300 ] && echo yes)"

# 8. close the container: both windows
key super+a
key super+q
sleep 0.5
check "close container: B gone" yes "$(gone "$B")"
check "close container: C gone" yes "$(gone "$C")"
key super+1
check "A still there" "10,46 1346x712" "$(geom "$A")"

# 9. a tiled window alone has no border to drag: nothing happens
xdotool mousemove 15 300 keydown super mousedown 3
sleep 0.2
xdotool mousemove 300 300
sleep 0.2
xdotool mouseup 3 keyup super
sleep 0.3
check "alone: no change" "10,46 1346x712" "$(geom "$A")"
kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"

echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
