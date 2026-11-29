#!/bin/sh
# Fixed-size GCR-like prompt in Docker/Xvfb: the WM must float it, center it
# at the hinted size (939x111 client, 18px title, no X border), keep it
# visible and stay responsive. Exits non-zero on failure.
#   FIXED_CLASS=Gcr-prompter  (a rule floats it)
#   FIXED_CLASS=Test-fixed    (only the isfixed/hints path floats it)
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/fixeddialog test/fixeddialog.c -lX11 || exit 1
cc -O2 -o /tmp/parent test/parent.c -lX11 || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1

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
DIALOG_PID=
trap 'kill $DIALOG_PID "$DWM_PID" "$SETBG_PID" "$XVFB_PID" 2>/dev/null || true' EXIT INT TERM
sleep 0.6

CLASS="${FIXED_CLASS:-Gcr-prompter}"
/tmp/fixeddialog "$CLASS" >/tmp/fixed.log 2>&1 &
DIALOG_PID=$!
sleep 1.2

mkdir -p /out
OUT=/out/fixed.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
alive() { # pid: running, not a zombie
	s=$(ps -o stat= -p "$1" 2>/dev/null | tr -d ' ')
	[ -n "$s" ] && [ "${s#Z}" = "$s" ]
}

CLIENT=$(xdotool search --class "^${CLASS}$" | head -1)
check "client window found" yes "$([ -n "$CLIENT" ] && echo yes || echo no)"
FRAME=$(/tmp/parent "$CLIENT" 2>/dev/null)
check "frame parent found" yes "$([ -n "$FRAME" ] && echo yes || echo no)"

CX=$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Absolute upper-left X/ {print $4}')
CY=$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Absolute upper-left Y/ {print $4}')
CW=$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Width:/ {print $2}')
CH=$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Height:/ {print $2}')
FX=$(xwininfo -id "$FRAME" 2>/dev/null | awk '/Absolute upper-left X/ {print $4}')
FY=$(xwininfo -id "$FRAME" 2>/dev/null | awk '/Absolute upper-left Y/ {print $4}')
FW=$(xwininfo -id "$FRAME" 2>/dev/null | awk '/Width:/ {print $2}')
FH=$(xwininfo -id "$FRAME" 2>/dev/null | awk '/Height:/ {print $2}')
FB=$(xwininfo -id "$FRAME" 2>/dev/null | awk '/Border width/ {print $3}')
FW=${FW:-0}; FH=${FH:-0}; FB=${FB:-0}
OW=$((FW + 2 * FB))
OH=$((FH + 2 * FB))
echo "$CLASS client=$CX,$CY ${CW}x${CH} frame=$FX,$FY ${FW}x${FH} bw=$FB" >>"$OUT"

# The hinted 939x111 client gets an 18px title and no X border, centered on
# the 1366x768 screen below the 18px bar: frame 939x129 at (213,328).
check "client size follows the hints" "939x111" "${CW}x${CH}"
check "frame outer size adds the title bar" "939x129" "${OW}x${OH}"
check "frame centered" "213,328" "${FX},${FY}"
check "no X border" "0" "$FB"
check "client visible" "IsViewable" \
	"$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Map State:/ {print $3}')"

# The WM must still respond after managing the fixed-size client.
xdotool key --clearmodifiers super+2
sleep 0.2
xdotool key --clearmodifiers super+1
sleep 0.2
check "dwm still running" yes "$(alive "$DWM_PID" && echo yes || echo no)"
check "client still visible" "IsViewable" \
	"$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Map State:/ {print $3}')"

import -window root "/out/fixed-$CLASS.png"
xwininfo -root -tree >"/out/fixed-$CLASS-tree.txt" 2>&1
cat /tmp/dwm.log >>"$OUT" 2>/dev/null || true
echo "failures: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
