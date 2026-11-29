#!/bin/sh
# End-to-end session test: dwm-session + autostart + in-place restart + exit
# dialog. Runs inside dwm-test:local with the repository at /src.
set -u

export HOME=/tmp/dwmhome
rm -rf "$HOME"
mkdir -p "$HOME"
cd /src
./integration/install.sh >/tmp/install.log 2>&1 || exit 1
export PATH="$HOME/.local/bin:/src:$PATH"

cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/parent test/parent.c -lX11 || exit 1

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
CLIENT_PID=
dwm-session >/tmp/session.log 2>&1 &
SESSION_PID=$!
trap 'kill $CLIENT_PID "$SETBG_PID" "$XVFB_PID" "$SESSION_PID" 2>/dev/null || true; pkill -x dwm 2>/dev/null || true; pkill -x dwm-clock 2>/dev/null || true' EXIT INT TERM
sleep 1.2

xmessage -name 'firefox' -title 'Mozilla Firefox' -geometry 500x300+50+50 \
	'hello' >/dev/null 2>&1 &
CLIENT_PID=$!
sleep 0.8

mkdir -p /out
OUT=/out/session.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
same_or_not() { [ "$1" = "$2" ] && echo same || echo different; }
# A process is gone when ps has no entry for it (or a zombie entry only).
stopped() {
	s=$(ps -o stat= -p "$1" 2>/dev/null | tr -d ' ')
	[ -z "$s" ] || [ "${s#Z}" != "$s" ]
}
desk() { xprop -id "$1" -notype _NET_WM_DESKTOP 2>/dev/null | sed 's/.* = //'; }

CLIENT=$(xdotool search --name '^Mozilla Firefox$' | head -1)
check "client window found" yes "$([ -n "$CLIENT" ] && echo yes || echo no)"
ROOT=$(xwininfo -root | awk '/Window id:/ {print $4}')
FRAME1=$(/tmp/parent "$CLIENT" 2>/dev/null)
check "client reparented into a frame" different "$(same_or_not "$FRAME1" "$ROOT")"

DWM_PID1=$(pgrep -x dwm | head -1)
check "dwm started" yes "$([ -n "$DWM_PID1" ] && echo yes || echo no)"
echo "dwm pid before restart: ${DWM_PID1:-none}" >>"$OUT"
import -window root /out/session1.png

# $mod+Shift+r restarts dwm in place: same process (re-exec), new frame, the
# client and its tag survive.
xdotool key --clearmodifiers super+shift+r
i=0
while [ "$(/tmp/parent "$CLIENT" 2>/dev/null)" = "$FRAME1" ] && [ $i -lt 30 ]; do
	sleep 0.1
	i=$((i + 1))
done
sleep 0.3
FRAME2=$(/tmp/parent "$CLIENT" 2>/dev/null)
DWM_PID2=$(pgrep -x dwm | head -1)
echo "dwm pid after restart: ${DWM_PID2:-none}" >>"$OUT"
check "restart keeps the dwm pid" "$DWM_PID1" "$DWM_PID2"
check "restart recreates the frame" different "$(same_or_not "$FRAME1" "$FRAME2")"
check "client still mapped" "IsViewable" \
	"$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Map State:/ {print $3}')"
check "client still on tag 1" 0 "$(desk "$CLIENT")"
import -window root /out/session2.png

# $mod+Shift+e opens the floating confirmation dialog.
xdotool key --clearmodifiers super+shift+e
i=0
while [ -z "$(xdotool search --name '^dwm-exit$' 2>/dev/null | head -1)" ] && [ $i -lt 30 ]; do
	sleep 0.1
	i=$((i + 1))
done
DLG=$(xdotool search --name '^dwm-exit$' | head -1)
check "exit dialog shown" yes "$([ -n "$DLG" ] && echo yes || echo no)"
import -window root /out/exit-dialog.png
xwininfo -root -tree >/out/session-tree.txt 2>&1

# Click the "Yes" button (the default is "No"). xdotool reports the client
# position with a title-bar offset, so use xwininfo's absolute coordinates.
DX=$(xwininfo -id "$DLG" 2>/dev/null | awk '/Absolute upper-left X/ {print $4}')
DY=$(xwininfo -id "$DLG" 2>/dev/null | awk '/Absolute upper-left Y/ {print $4}')
xdotool mousemove $((DX + 17)) $((DY + 37)) click 1

i=0
while pgrep -x dwm >/dev/null && [ $i -lt 30 ]; do
	sleep 0.1
	i=$((i + 1))
done
sleep 0.3
check "dwm stopped" "" "$(pgrep -x dwm || true)"

i=0
while ! stopped "$SESSION_PID" && [ $i -lt 30 ]; do
	sleep 0.1
	i=$((i + 1))
done
check "dwm-session stopped" yes "$(stopped "$SESSION_PID" && echo yes || echo no)"
check "exit flag cleaned" no "$([ -f "$HOME/.dwm/exit" ] && echo yes || echo no)"

# The client is handed back to the root window instead of dying with dwm.
check "client survived" "IsViewable" \
	"$(xwininfo -id "$CLIENT" 2>/dev/null | awk '/Map State:/ {print $3}')"
PARENT=$(xwininfo -id "$CLIENT" -tree 2>/dev/null | awk '/Parent window id:/ {print $4}')
check "client reparented to root" "$ROOT" "$PARENT"

tail -n 20 /tmp/session.log >>"$OUT" 2>/dev/null || true
echo "failures: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
