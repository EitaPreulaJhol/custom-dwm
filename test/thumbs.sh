#!/bin/sh
# Thumbnails: the overview (Mod+o) shows each workspace's windows under its
# cell, also those of a tag not on screen (their last image), and the
# window switcher (Alt+Tab) lists every window most recent first: a quick
# Alt+Tab goes to the previous one (on another tag), holding Alt shows the
# panel with the thumbnails, Tab moves, releasing Alt goes, Escape cancels.
# Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/ewmhwin test/ewmhwin.c -lX11 || exit 1

export HOME=/tmp/thumbshome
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
OUT=/out/thumbs.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
msg() { ./dwm-msg "$@"; }

# pixels of colour $2 (RRGGBB) inside the window named $1 (a panel)
count() {
	set -- "$(xdotool search --onlyvisible --name "^$1\$" getwindowgeometry --shell 2>/dev/null | tr '\n' ' ')" "$2"
	[ -n "$1" ] || { echo 0; return; }
	eval "$1"
	import -window root -crop "${WIDTH}x${HEIGHT}+${X}+${Y}" -depth 8 txt:- 2>/dev/null \
	| awk -v c="#$(echo "$2" | tr a-f A-F)" 'index($0, c) {n++} END {print n + 0}'
}
focused() { msg get_focused | sed -n 's/.*"title":"\([^"]*\)".*/\1/p'; }
curtag() { msg get_tags | tr '}' '\n' | sed -n 's/.*"num":\([0-9]*\),.*"focused":true.*/\1/p'; }

# blue on tag 1, red on tag 2 (shown once, then left)
xdotool key --clearmodifiers super+2
sleep 0.3
/tmp/ewmhwin redwin redwin -color cc3333 >/dev/null 2>&1 &
sleep 0.6
xdotool key --clearmodifiers super+1
sleep 0.3
/tmp/ewmhwin bluewin bluewin >/dev/null 2>&1 &
sleep 0.8

# 1. overview thumbnails
xdotool key --clearmodifiers super+o
sleep 0.5
B=$(count dwm-overview 3366cc)
R=$(count dwm-overview cc3333)
echo "overview: $B blue, $R red pixels" >>"$OUT"
[ "$B" -gt 100 ] && pass "overview shows the window on screen ($B)" || fail "overview: $B blue pixels"
[ "$R" -gt 100 ] && pass "overview shows the window of the other tag ($R)" || fail "overview: $R red pixels"
xdotool key --clearmodifiers Escape
sleep 0.4

# 2. a quick Alt+Tab: the previous window, on its tag
[ "$(focused)" = bluewin ] || fail "setup: focused $(focused)"
xdotool key --clearmodifiers alt+Tab
sleep 0.4
[ "$(focused)" = redwin ] && pass "Alt+Tab goes to the previous window" || fail "Alt+Tab: focused $(focused)"
[ "$(curtag)" = 2 ] && pass "Alt+Tab shows its tag" || fail "Alt+Tab: tag $(curtag)"

# 3. hold Alt: the panel, both thumbnails; Tab twice comes back round,
# releasing Alt stays
xdotool keydown alt key Tab
sleep 0.5
B=$(count dwm-alttab 3366cc)
R=$(count dwm-alttab cc3333)
echo "switcher: $B blue, $R red pixels" >>"$OUT"
[ "$B" -gt 100 ] && [ "$R" -gt 100 ] && pass "switcher shows both thumbnails" || fail "switcher: blue $B red $R"
xdotool key Tab
sleep 0.2
xdotool keyup alt
sleep 0.5
[ "$(focused)" = redwin ] && pass "Tab round the list, release: the same window" || fail "round: focused $(focused)"
[ -z "$(xdotool search --onlyvisible --name '^dwm-alttab$' 2>/dev/null)" ] && pass "switcher closed" || fail "switcher still shown"

# 4. Escape cancels
xdotool keydown alt key Tab
sleep 0.3
xdotool key Escape
xdotool keyup alt
sleep 0.4
[ "$(focused)" = redwin ] && pass "Escape keeps the focus" || fail "Escape: focused $(focused)"

# 5. hold, release on the other one
xdotool keydown alt key Tab
sleep 0.3
xdotool keyup alt
sleep 0.5
[ "$(focused)" = bluewin ] && pass "release goes to the selected window" || fail "release: focused $(focused)"
[ "$(curtag)" = 1 ] && pass "and to its tag" || fail "release: tag $(curtag)"

kill -0 $DWM_PID 2>/dev/null && pass "dwm alive" || fail "dwm died"
echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ $FAILS -eq 0 ]
