#!/bin/sh
# _NET_WM_SYNC_REQUEST: dwm advertises it, sends a request before each new
# size of a window that takes it, and a mouse resize of a window still
# drawing its last size (a slow client) waits for it instead of piling up
# sizes. Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/syncwin test/syncwin.c -lX11 -lXext || exit 1

export HOME=/tmp/synchome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
OUT=/out/sync.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
open() { # title delay log -> window id
	/tmp/syncwin "$1" "$2" "$3" >/dev/null 2>&1 &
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
# Every new size must come after a request not yet used by another size.
ordered() { # log -> yes
	awk '/^sync/ {s = 1} /^configure/ {if (!s) bad = 1; s = 0} END {print bad ? "no" : "yes"}' "$1"
}

# 1. advertised
check "_NET_SUPPORTED has _NET_WM_SYNC_REQUEST" yes \
	"$(xprop -root _NET_SUPPORTED | grep -q '_NET_WM_SYNC_REQUEST\b' && echo yes)"

# 2. a tiled window gets a request before each new size
A=$(open synca 0 /tmp/synca.log)
check "first size requested" yes "$([ "$(grep -c '^sync' /tmp/synca.log)" -ge 1 ] && echo yes)"
check "first size after its request" yes "$(ordered /tmp/synca.log)"
N=$(grep -c '^configure' /tmp/synca.log)
B=$(open syncb 0 /tmp/syncb.log)
check "split: A resized" yes "$([ "$(grep -c '^configure' /tmp/synca.log)" -gt "$N" ] && echo yes)"
check "split: every size after a request" yes "$(ordered /tmp/synca.log)"
check "answered: no overlap" 0 "$(grep -c '^overlap' /tmp/synca.log)"
xdotool windowkill "$B" 2>/dev/null
sleep 0.4

# 3. a slow client (80 ms per size) resized with the mouse: no new size
# before it drew the last one, and the drag still ends at the pointer
C=$(open syncc 80 /tmp/syncc.log)
xdotool windowactivate "$C" 2>/dev/null
key super+space # floating, centred
GEO=$(xwininfo -id "$C" | awk '/Absolute upper-left X/ {x=$4} /Absolute upper-left Y/ {y=$4}
	/Width:/ {w=$2} /Height:/ {h=$2} END {print x, y, w, h}')
set -- $GEO
X=$(($1 + $3 - 5))
Y=$(($2 + $4 - 5))
L=$(wc -l </tmp/syncc.log)
xdotool mousemove $X $Y keydown super mousedown 3
sleep 0.2
i=0
while [ $i -lt 40 ]; do
	xdotool mousemove $((X + i * 4)) $((Y + i * 3))
	sleep 0.02
	i=$((i + 1))
done
sleep 0.2
xdotool mouseup 3 keyup super
sleep 0.5
tail -n +$((L + 1)) /tmp/syncc.log >/tmp/syncc.drag # the drag's lines
check "drag: no request before the last was answered" 0 "$(grep -c '^overlap' /tmp/syncc.drag)"
check "drag: every size after a request" yes "$(ordered /tmp/syncc.drag)"
NC=$(grep -c '^configure' /tmp/syncc.drag)
check "drag: resized in several steps" yes "$([ "$NC" -ge 3 ] && echo yes)"
check "drag: fewer sizes than motions (it waited)" yes "$([ "$NC" -lt 40 ] && echo yes)"
W2=$(xwininfo -id "$C" | awk '/Width:/ {print $2}')
check "drag: ends at the pointer" yes "$([ "$W2" -ge $(($3 + 150)) ] && echo yes)"

kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"
echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
