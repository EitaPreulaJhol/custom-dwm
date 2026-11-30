#!/bin/sh
# Drag a taskbar entry onto a tag (that workspace of its task) or a task
# cell (that task, same tag); the cell under the pointer is framed while
# dragging. A click without a drag still focuses/minimizes, a drop off the
# cells does nothing. Exits non-zero on failure.
set -u

make -s clean all
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/clientmsg test/clientmsg.c -lX11 || exit 1

export HOME=/tmp/draghome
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
OUT=/out/taskdrag.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
ROOT=$(xwininfo -root | awk '/Window id:/ {print $4}')
shown() { xwininfo -id "$1" | awk '/Map State:/ {print $3}'; }
geom() { # absolute client geometry
	xwininfo -id "$1" | awk '/Absolute upper-left X/ {x=$4} /Absolute upper-left Y/ {y=$4}
		/Width:/ {w=$2} /Height:/ {h=$2} END {print x "," y " " w "x" h}'
}
active() { xdotool getactivewindow 2>/dev/null; }
wmstate() { xprop -id "$1" WM_STATE 2>/dev/null | awk '/window state:/ {print $3}'; }
hidden() { xprop -id "$1" -notype _NET_WM_STATE | grep -q _NET_WM_STATE_HIDDEN && echo yes || echo no; }
open() { # title [geometry] -> window id
	xmessage -name "$1" -title "$1" -geometry "${2:-300x200+100+100}" "$1" >/dev/null 2>&1 &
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
desk() { xprop -id "$1" -notype _NET_WM_DESKTOP 2>/dev/null | sed -n 's/.* = //p'; }
curdesk() { xprop -root -notype _NET_CURRENT_DESKTOP | sed -n 's/.* = //p'; }
activate() { /tmp/clientmsg "$1" _NET_ACTIVE_WINDOW 2 0 0; sleep 0.4; }
# runs of orange (#FF8C00) pixels on the bar's top row, "start-end" each:
# the active task cell, the viewed tag, the focused entry (+ drop frame)
runs() {
	import -window root -crop 1366x1+0+0 txt:- 2>/dev/null \
	| awk -F'[,:]' '/DarkOrange/ {x = $1 + 0; if (x != last + 1) { if (n++) printf "%d-%d ", start, last; start = x } last = x}
		END {if (n) printf "%d-%d\n", start, last}'
}
run() { echo "$1" | tr ' ' '\n' | sed -n "${2}p"; } # runs N -> start-end
mid() { echo $(( (${1%-*} + ${1#*-}) / 2 )); }
end() { echo "${1#*-}"; }
press() { xdotool mousemove --sync "$1" 9 mousedown 1; sleep 0.1; }
moveto() { xdotool mousemove --sync "$1" "${2:-9}"; sleep 0.3; }
release() { xdotool mouseup 1; sleep 0.4; xdotool mousemove 683 400; sleep 0.2; }
drag() { press "$1"; moveto $(($1 + 12)); moveto "$2" "${3:-9}"; release; }
clickbar() { xdotool mousemove --sync "$1" 9 click 1; sleep 0.4; xdotool mousemove 683 400; }

# a second task, then back to main:1
key super+n
xdotool type --delay 30 "work"
key Return
key ctrl+super+1
check "on main:1" 0 "$(curdesk)"

A=$(open one)
B=$(open two)
activate "$B"
R=$(runs)
echo "runs: $R" >>"$OUT"
TASKEND=$(end "$(run "$R" 1)")
TAGEND=$(end "$(run "$R" 2)")
XB=$(mid "$(run "$R" 3)")
TAG2=$((TAGEND + 6))
WORK=$((TASKEND + 10))

# 1. dragging two's entry over tag 2 frames it; dropping moves two there
press "$XB"
moveto $((XB + 12))
moveto "$TAG2"
DR=$(runs)
echo "while dragging: $DR" >>"$OUT"
# tag 2's frame continues tag 1's: the second run now reaches past TAG2
check "hovered tag framed" yes "$([ "$(end "$(run "$DR" 2)")" -gt "$TAG2" ] && echo yes || echo no)"
release
check "two on main:2" 1 "$(desk "$B")"
check "two hidden" IsUnviewable "$(shown "$B")"
check "still on main:1" 0 "$(curdesk)"
check "one focused" "$A" "$(active)"
check "frame gone after the drop" "$(echo "$R" | wc -w)" "$(runs | wc -w)"

# 2. dropping one's entry on the work task: work:1
XA=$(mid "$(run "$(runs)" 3)")
drag "$XA" "$WORK"
check "one on work:1" 10 "$(desk "$A")"
check "one hidden" IsUnviewable "$(shown "$A")"
check "still on main:1 after the task drop" 0 "$(curdesk)"

# 3. a drop off the cells (the desktop) changes nothing
C=$(open three)
activate "$C"
XC=$(mid "$(run "$(runs)" 3)")
drag "$XC" 683 400
check "three stays on main:1" 0 "$(desk "$C")"
check "three still shown" IsViewable "$(shown "$C")"

# 4. a plain click still minimizes the focused entry and restores it
clickbar "$XC"
check "click minimizes three" IsUnviewable "$(shown "$C")"
clickbar "$XC"
check "click restores three" IsViewable "$(shown "$C")"
check "three focused" "$C" "$(active)"

# 5. the moved windows are where they were dropped
key super+2
check "two shown on main:2" IsViewable "$(shown "$B")"
key ctrl+super+2
check "one shown on work:1" IsViewable "$(shown "$A")"

cat /tmp/dwm.log >>"$OUT"
echo "failures: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
