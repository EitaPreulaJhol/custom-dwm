#!/bin/sh
# The window menu (Alt+Space, Button3 on a title bar or a taskbar entry:
# floating, sticky, tag and task rows, close) and searching windows by
# typing in the overview (Mod+o) and the switcher (Alt+Tab). Exits non-zero
# on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1

export HOME=/tmp/menuhome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
OUT=/out/menu.txt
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
shown() { xwininfo -id "$1" 2>/dev/null | awk '/Map State:/ {print $3}'; }
active() { xdotool getactivewindow 2>/dev/null; }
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
menu() { # state of the menu window
	M=$(xdotool search --name '^dwm-menu$' 2>/dev/null | head -1)
	[ -n "$M" ] && shown "$M" || echo none
}
field() { # title field -> value from get_windows
	./dwm-msg get_windows | tr '}' '\n' | grep "\"title\":\"$1\"" \
		| sed "s/.*\"$2\":\([^,]*\).*/\1/"
}
desk() { xprop -root _NET_CURRENT_DESKTOP | sed 's/.*= *//'; }

A=$(open alpha)
B=$(open bravo)

# 1. Alt+Space: the menu for the focused window; Floating with the keys
key alt+space
check "Alt+Space opens the menu" IsViewable "$(menu)"
key Down
key Return
check "menu closed after an item" IsUnMapped "$(menu)"
check "Floating from the menu" true "$(field bravo floating)"
key alt+space
key Down
key Return
check "Floating again: tiled" false "$(field bravo floating)"

# 2. Escape and a click elsewhere close it
key alt+space
key Escape
check "Escape closes it" IsUnMapped "$(menu)"
key alt+space
xdotool mousemove 5 400 click 1
sleep 0.4
check "a click outside closes it" IsUnMapped "$(menu)"

# 3. the tag row: Down to it, Right to tag 3
key alt+space
key Down Down Down Down
key Right Right
key Return
check "sent to tag 3" 3 "$(field bravo tag)"
check "bravo left the screen" IsUnviewable "$(shown "$B")"

# 4. Button3 on a title bar: the menu at the pointer; Sticky with a click
xdotool mousemove 300 37 click 3
sleep 0.4
check "title Button3 opens the menu" IsViewable "$(menu)"
M=$(xdotool search --name '^dwm-menu$' | head -1)
MX=$(geom "$M" | cut -d, -f1)
MY=$(geom "$M" | sed 's/^[0-9]*,\([0-9]*\) .*/\1/')
check "menu at the pointer" "300,37" "$MX,$MY"
# rows are bh (18) + 2 apart from 4px in: row 3 is Sticky
xdotool mousemove $((MX + 40)) $((MY + 4 + 3 * 20 + 9)) click 1
sleep 0.4
check "Sticky from a click" true "$(field alpha sticky)"
# sticky floats it, centered: its title bar moved
G=$(geom "$A")
TX=$(($(echo "$G" | cut -d, -f1) + 20))
TY=$(($(echo "$G" | sed 's/^[0-9]*,\([0-9]*\) .*/\1/') - 9))
xdotool mousemove $TX $TY click 3
sleep 0.4
M=$(xdotool search --name '^dwm-menu$' | head -1)
MX=$(geom "$M" | cut -d, -f1)
MY=$(geom "$M" | sed 's/^[0-9]*,\([0-9]*\) .*/\1/')
xdotool mousemove $((MX + 40)) $((MY + 4 + 3 * 20 + 9)) click 1
sleep 0.4
check "Sticky off again" false "$(field alpha sticky)"
key super+space

# 5. Button3 on a taskbar entry (somewhere right of the tags)
x=320
while [ $x -lt 900 ]; do
	xdotool mousemove $x 9 click 3
	sleep 0.3
	[ "$(menu)" = IsViewable ] && break
	x=$((x + 40))
done
check "taskbar Button3 opens the menu" IsViewable "$(menu)"
M=$(xdotool search --name '^dwm-menu$' | head -1)
MX=$(geom "$M" | cut -d, -f1)
MY=$(geom "$M" | sed 's/^[0-9]*,\([0-9]*\) .*/\1/')
# row 7 is Close
xdotool mousemove $((MX + 40)) $((MY + 4 + 7 * 20 + 9)) click 1
sleep 0.6
check "Close from the menu" "" "$(xdotool search --name '^alpha$' 2>/dev/null)"

# 6. overview search: type, Return goes to the match on its tag
C=$(open charlie)
key super+o
xdotool type --delay 80 brav
sleep 0.3
key Return
sleep 0.3
check "overview search: bravo focused" "$B" "$(active)"
check "overview search: on tag 3" 2 "$(desk)"

# 7. Escape clears the search first, then closes
key super+o
xdotool type --delay 80 zzz
sleep 0.3
key Escape
OV=$(xdotool search --name '^dwm-overview$' | head -1)
check "Escape clears the search" IsViewable "$(shown "$OV")"
key Escape
check "second Escape closes" IsUnMapped "$(shown "$OV")"

# 8. Alt+Tab search: typed with Alt held
xdotool keydown alt key Tab
sleep 0.3
xdotool key c h a
sleep 0.3
xdotool keyup alt
sleep 0.5
check "Alt+Tab search: charlie" "$C" "$(active)"
check "Alt+Tab search: its tag" 0 "$(desk)"
kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"

echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
