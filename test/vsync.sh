#!/bin/sh
# Move/resize by mouse paced to the vblank (Present) in Docker/Xvfb.
# Xvfb has no CRTC, so Present reports a fake vblank; the test reads its
# rate and checks that a fast drag moves the frame at most once per vblank,
# and that the last pointer position of a move/resize is never dropped.
set -eu

make -s clean all
cc -O2 -o /tmp/setbg test/setbg.c -lX11
cc -O2 -o /tmp/vsyncprobe test/vsyncprobe.c -lX11 -lXpresent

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
sleep 0.5
xmessage -name st-256color -title one -geometry 400x300+100+100 one >/dev/null 2>&1 & P1=$!
sleep 0.8
trap 'kill $P1 $DWM_PID $SETBG_PID $XVFB_PID 2>/dev/null || true' EXIT INT TERM

mkdir -p /out
OUT=/out/vsync.txt
: >"$OUT"
FAIL=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAIL=1; }

geom() {
	A=$(xdotool getactivewindow)
	X=$(xwininfo -id "$A" | awk '/Absolute upper-left X/ {print $4}')
	Y=$(xwininfo -id "$A" | awk '/Absolute upper-left Y/ {print $4}')
	W=$(xwininfo -id "$A" | awk '/Width:/ {print $2}')
	H=$(xwininfo -id "$A" | awk '/Height:/ {print $2}')
	echo "$1 $X,$Y ${W}x${H}" >>"$OUT"
}

# STEPS relative pointer moves of DX,DY, ~2.5ms apart, in one xdotool run
drag() {
	cmd=""
	i=0
	while [ $i -lt "$3" ]; do
		cmd="$cmd mousemove_relative -- $1 $2 sleep 0.0025"
		i=$((i + 1))
	done
	# shellcheck disable=SC2086
	xdotool $cmd
}

RATE=$(/tmp/vsyncprobe rate | awk '{print $2}')
echo "vblank rate ${RATE}Hz" >>"$OUT"
[ "${RATE:-0}" -gt 0 ] && pass "Present reports vblanks" || fail "Present reports no vblank"

xdotool key --clearmodifiers super+space
sleep 0.3
geom float
X0=$X Y0=$Y W0=$W H0=$H

# Move: 150 motions of +2,+1 within ~0.5-1s, far faster than the vblank.
xdotool mousemove $((X0 + W0 / 2)) $((Y0 + H0 / 2))
sleep 0.2
/tmp/vsyncprobe count "$A" 4000 >/tmp/vsync-move.txt &
PROBE=$!
until grep -q ready /tmp/vsync-move.txt 2>/dev/null; do sleep 0.05; done
xdotool keydown super mousedown 1
sleep 0.1
drag 2 1 150
xdotool mouseup 1 keyup super
wait $PROBE
cat /tmp/vsync-move.txt >>"$OUT"
geom moved
[ "$X" -eq $((X0 + 300)) ] && [ "$Y" -eq $((Y0 + 150)) ] \
	&& pass "move ends at the last pointer position" \
	|| fail "move ended at $X,$Y, expected $((X0 + 300)),$((Y0 + 150))"
MOVES=$(awk '/moves/ {print $2}' /tmp/vsync-move.txt)
SPAN=$(awk '/moves/ {print $4}' /tmp/vsync-move.txt)
# one move per vblank, plus the final one on release and some slack
MAX=$((SPAN * RATE / 1000 + 3))
[ "$MOVES" -le "$MAX" ] && [ "$MOVES" -ge 2 ] \
	&& pass "move paced: $MOVES moves in ${SPAN}ms (<= $MAX at ${RATE}Hz)" \
	|| fail "move not paced: $MOVES moves in ${SPAN}ms (max $MAX at ${RATE}Hz)"

# Resize from the bottom-right corner (dwm warps the pointer onto it):
# wider and shorter, so the pointer stays inside the 768px screen.
geom before-resize
X0=$X Y0=$Y W0=$W H0=$H
xdotool mousemove $((X0 + W0 - 20)) $((Y0 + H0 - 20))
sleep 0.2
/tmp/vsyncprobe count "$A" 4000 >/tmp/vsync-resize.txt &
PROBE=$!
until grep -q ready /tmp/vsync-resize.txt 2>/dev/null; do sleep 0.05; done
xdotool keydown super mousedown 3
sleep 0.1
drag 2 -1 60
xdotool mouseup 3 keyup super
wait $PROBE
cat /tmp/vsync-resize.txt >>"$OUT"
geom resized
[ "$W" -eq $((W0 + 120)) ] && [ "$H" -eq $((H0 - 60)) ] \
	&& pass "resize ends at the last pointer position" \
	|| fail "resize ended at ${W}x${H}, expected $((W0 + 120))x$((H0 - 60))"
MOVES=$(awk '/moves/ {print $2}' /tmp/vsync-resize.txt)
SPAN=$(awk '/moves/ {print $4}' /tmp/vsync-resize.txt)
MAX=$((SPAN * RATE / 1000 + 3))
[ "$MOVES" -le "$MAX" ] && [ "$MOVES" -ge 2 ] \
	&& pass "resize paced: $MOVES updates in ${SPAN}ms (<= $MAX at ${RATE}Hz)" \
	|| fail "resize not paced: $MOVES updates in ${SPAN}ms (max $MAX at ${RATE}Hz)"

kill -0 $DWM_PID 2>/dev/null && pass "dwm alive" || fail "dwm died"
cat "$OUT"
exit $FAIL
