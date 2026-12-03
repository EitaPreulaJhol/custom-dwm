#!/bin/sh
# Window swallowing: a window started from a terminal (swallowterms[]; its
# _NET_WM_PID descends from the terminal's) takes the terminal's place, the
# terminal comes back when it closes, across a restart too; other windows
# and terminals that went away are handled. Builds a copy of the sources
# with the test terminal's class in swallowterms[], so the checkout is left
# as is. Exits non-zero on failure.
set -u

rm -rf /tmp/swallowsrc
mkdir -p /tmp/swallowsrc
cp -r /src/. /tmp/swallowsrc/
cd /tmp/swallowsrc
sed -i 's/^\(static const char \*swallowterms\[\] = { \)/\1"SwTerm", /' config.h
grep -q '"SwTerm"' config.h || { echo "swallowterms not found in config.h"; exit 1; }
make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/ewmhwin test/ewmhwin.c -lX11 || exit 1

export HOME=/tmp/swallowhome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
PATH="/tmp/swallowsrc:$PATH"
./dwm >/tmp/dwm.log 2>&1 &
DWM_PID=$!
PIDS=
trap 'kill $PIDS $DWM_PID $SETBG_PID $XVFB_PID 2>/dev/null || true; pkill -f /tmp/ewmhwin 2>/dev/null' EXIT INT TERM
sleep 0.5

mkdir -p /out
OUT=/out/swallow.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
geom() {
	xwininfo -id "$1" | awk '/Absolute upper-left X/ {x=$4} /Absolute upper-left Y/ {y=$4}
		/Width:/ {w=$2} /Height:/ {h=$2} END {print x "," y " " w "x" h}'
}
shown() { xwininfo -id "$1" 2>/dev/null | awk '/Map State:/ {print $3}'; }
active() { xdotool getactivewindow 2>/dev/null; }
waitwin() { # title -> id
	i=0
	while [ $i -lt 80 ]; do
		W=$(xdotool search --name "^$1\$" 2>/dev/null | head -1)
		[ -n "$W" ] && break
		sleep 0.05
		i=$((i + 1))
	done
	sleep 0.4
	echo "$W"
}
inlist() { xprop -root _NET_CLIENT_LIST | grep -ci "$(printf '0x%x' "$1")"; }
titles() { ./dwm-msg get_windows | tr '}' '\n' | sed -n 's/.*"title":"\([^"]*\)".*/\1/p' | sort | tr '\n' ' '; }

# 1. a terminal next to another window
/tmp/ewmhwin other Other -pid >/dev/null 2>&1 &
PIDS="$PIDS $!"
O=$(waitwin other)
/tmp/ewmhwin term SwTerm -pid -spawn sh -c 'sleep 1.5; exec /tmp/ewmhwin child Child -pid' >/dev/null 2>&1 &
TPID=$!
PIDS="$PIDS $TPID"
T=$(waitwin term)
TG=$(geom "$T")
check "terminal on the right" "688,46 668x712" "$TG"

# 2. the program it started takes its place
C=$(waitwin child)
sleep 0.3
check "child where the terminal was" "$TG" "$(geom "$C")"
check "terminal hidden" IsUnviewable "$(shown "$T")"
check "terminal out of the client list" 0 "$(inlist "$T")"
check "IPC lists the child, not the terminal" "child other " "$(titles)"
check "IPC: child swallowed the terminal" "$T" \
	"$(./dwm-msg get_windows | tr '}' '\n' | grep '"title":"child"' | sed 's/.*"swallowed":\([0-9]*\).*/\1/')"
check "other untouched" "10,46 668x712" "$(geom "$O")"

# 3. kept across a restart
./dwm-msg restart >/dev/null
sleep 1.5
check "after restart: child in place" "$TG" "$(geom "$C")"
check "after restart: terminal hidden" IsUnviewable "$(shown "$T")"
check "after restart: terminal out of the list" 0 "$(inlist "$T")"

# 4. the child closes: the terminal is back, in its place, focused
xdotool windowclose "$C" 2>/dev/null
sleep 0.8
check "terminal back" IsViewable "$(shown "$T")"
check "terminal at its place" "$TG" "$(geom "$T")"
check "terminal focused" "$T" "$(active)"
check "terminal listed again" 1 "$(inlist "$T")"

# 5. a window that does not descend from it does not swallow
/tmp/ewmhwin stranger Stranger -pid >/dev/null 2>&1 &
PIDS="$PIDS $!"
S=$(waitwin stranger)
check "stranger tiles next to them" IsViewable "$(shown "$T")"
xdotool windowclose "$S" 2>/dev/null
sleep 0.5

# 6. a terminal that dies while hidden: its child closes, nothing comes back
/tmp/ewmhwin term2 SwTerm -pid -spawn sh -c 'sleep 1.5; exec /tmp/ewmhwin child2 Child -pid' >/dev/null 2>&1 &
T2PID=$!
T2=$(waitwin term2)
C2=$(waitwin child2)
sleep 0.3
check "second terminal hidden" IsUnviewable "$(shown "$T2")"
kill "$T2PID"
sleep 0.5
check "dead terminal: child stays" IsViewable "$(shown "$C2")"
xdotool windowclose "$C2" 2>/dev/null
sleep 0.5
check "dead terminal: nothing back" "other term " "$(titles)"
kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"

echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
