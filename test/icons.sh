#!/bin/sh
# Real _NET_WM_ICON test in Docker/Xvfb: 16/32/64px sources, transparent
# corners, blank fallback, live update and delete, taskbar, title bar and the
# tabbed tab strip. Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/iconwin test/iconwin.c -lX11 || exit 1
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
PIDS=
trap 'kill $PIDS "$DWM_PID" "$SETBG_PID" "$XVFB_PID" 2>/dev/null || true' EXIT INT TERM
sleep 0.6

mkdir -p /out
OUT=/out/icons.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
same_or_not() { [ "$1" = "$2" ] && echo same || echo different; }
alive() { # pid: running, not a zombie
	s=$(ps -o stat= -p "$1" 2>/dev/null | tr -d ' ')
	[ -n "$s" ] && [ "${s#Z}" = "$s" ]
}

# Frame geometry of a client, given its name: "x y w h" (the client is
# inside the frame).
geom() {
	case "$1" in
	0x*) w=$1 ;;
	*) w=$(xdotool search --name "^$1$" 2>/dev/null | head -1) ;;
	esac
	[ -n "$w" ] || { echo ""; return; }
	f=$(/tmp/parent "$w" 2>/dev/null) || { echo ""; return; }
	xwininfo -id "$f" 2>/dev/null | awk '
		/Absolute upper-left X/ {x=$4}
		/Absolute upper-left Y/ {y=$4}
		/Width:/ {w=$2}
		/Height:/ {h=$2}
		END {print x, y, w, h}'
}

framecheck() { # name
	check "$1 frame found" yes "$([ -n "$(geom "$1")" ] && echo yes || echo no)"
}

pixel() { # x y -> #RRGGBB
	import -window root -crop "1x1+$1+$2" -depth 8 txt:- 2>/dev/null \
		| sed -n 's/.*\(#[0-9A-Fa-f]\{6\}\).*/\1/p' | head -1
}

icon() { # client -> the 16px icon center in its 18px title bar
	set -- $(geom "$1")
	[ $# -eq 4 ] || { echo ""; return; }
	pixel $(($1 + 16)) $(($2 + 9))
}

titlecrop() { # client name -> the 18px title bar as WxH+X+Y
	set -- $(geom "$1")
	[ $# -eq 4 ] || { echo "1x1+0+0"; return; }
	echo "${3}x18+${1}+${2}"
}

hasnocrop() { # name color geometry
	if import -window root -crop "$3" -depth 8 txt:- 2>/dev/null \
		| sed -n 's/.*\(#[0-9A-Fa-f]\{6\}\).*/\1/p' \
		| grep -qi "^$2$"; then
		fail "$1: $2 is still in $3"
	else
		pass "$1"
	fi
}

hasbar() { # name color
	import -window root -crop 1366x18+0+0 -depth 8 txt:- 2>/dev/null \
		| sed -n 's/.*\(#[0-9A-Fa-f]\{6\}\).*/\1/p' \
		| grep -qi "^$2$" && pass "$1" || fail "$1: $2 is not in the bar"
}

hascrop() { # name color geometry
	import -window root -crop "$3" -depth 8 txt:- 2>/dev/null \
		| sed -n 's/.*\(#[0-9A-Fa-f]\{6\}\).*/\1/p' \
		| grep -qi "^$2$" && pass "$1" || fail "$1: $2 is not in $3"
}

/tmp/iconwin red IconTest '#D00000' 64 >/tmp/iconwin-red.log 2>&1 &
RED_PID=$!; PIDS="$PIDS $RED_PID"
sleep 0.35
/tmp/iconwin green IconTest '#00A000' 32 >/tmp/iconwin-green.log 2>&1 &
GREEN_PID=$!; PIDS="$PIDS $GREEN_PID"
sleep 0.35
/tmp/iconwin blue IconTest '#0000D0' 16 >/tmp/iconwin-blue.log 2>&1 &
BLUE_PID=$!; PIDS="$PIDS $BLUE_PID"
sleep 0.5

framecheck red
framecheck green
framecheck blue
check "64px red icon in the title" "#D00000" "$(icon red)"
check "32px green icon in the title" "#00A000" "$(icon green)"
check "16px blue icon in the title" "#0000D0" "$(icon blue)"
hasbar "red icon in the taskbar" "#D00000"
hasbar "green icon in the taskbar" "#00A000"
hasbar "blue icon in the taskbar" "#0000D0"
import -window root /out/icons-tile.png

# A client that never publishes an icon gets no icon slot: its title text
# starts at the left edge, and its would-be icon color must not appear.
/tmp/iconwin blank IconTest '#555555' 0 >/tmp/iconwin-blank.log 2>&1 &
BLANK_PID=$!; PIDS="$PIDS $BLANK_PID"
sleep 0.6
framecheck blank
hasnocrop "blank title has no icon" "#555555" "$(titlecrop blank)"
import -window root /out/icons-blank.png

# Live property change after 2s (red -> green), then deletion after 2s.
/tmp/iconwin update IconTest '#D00000' 32 2 change >/tmp/iconwin-update.log 2>&1 &
UPDATE_PID=$!; PIDS="$PIDS $UPDATE_PID"
sleep 0.5
framecheck update
check "live icon before the change" "#D00000" "$(icon update)"
import -window root /out/icons-update-before.png
sleep 2.4
check "live icon after the change" "#00C000" "$(icon update)"
hasbar "updated icon in the taskbar" "#00C000"
import -window root /out/icons-update-after.png

/tmp/iconwin gone IconTest '#0000D0' 32 2 delete >/tmp/iconwin-gone.log 2>&1 &
GONE_PID=$!; PIDS="$PIDS $GONE_PID"
sleep 0.5
framecheck gone
check "icon before the delete" "#0000D0" "$(icon gone)"
import -window root /out/icons-delete-before.png
sleep 2.4
hasnocrop "deleted icon is gone from the title" "#0000D0" "$(titlecrop gone)"
import -window root /out/icons-delete-after.png

# Tabbed: the shared strip keeps each client's icon, the active tab and the
# input focus stay together, and Mod+Right switches both.
xdotool key --clearmodifiers super+w
sleep 0.7
A=$(xdotool getactivewindow)
A_FOCUS=$(xdotool getwindowfocus)
check "tab focus follows the active tab" "$A" "$A_FOCUS"
TAB=$(xdotool search --name '^dwm-tabs$' | head -1)
check "shared tab strip found" yes "$([ -n "$TAB" ] && echo yes || echo no)"
TX=$(xwininfo -id "$TAB" 2>/dev/null | awk '/Absolute upper-left X/ {print $4}')
TY=$(xwininfo -id "$TAB" 2>/dev/null | awk '/Absolute upper-left Y/ {print $4}')
TW=$(xwininfo -id "$TAB" 2>/dev/null | awk '/Width:/ {print $2}')
TH=$(xwininfo -id "$TAB" 2>/dev/null | awk '/Height:/ {print $2}')
hascrop "red icon in the tab strip" "#D00000" "${TW}x${TH}+${TX}+${TY}"
hascrop "green icon in the tab strip" "#00A000" "${TW}x${TH}+${TX}+${TY}"
hascrop "blue icon in the tab strip" "#0000D0" "${TW}x${TH}+${TX}+${TY}"
import -window root /out/icons-tabs.png

xdotool key --clearmodifiers super+Right
sleep 0.5
A2=$(xdotool getactivewindow)
A2_FOCUS=$(xdotool getwindowfocus)
check "Mod+Right switches the active tab" different "$(same_or_not "$A2" "$A")"
check "tab focus follows after switching" "$A2" "$A2_FOCUS"
import -window root /out/icons-tabs2.png

check "dwm still running" yes "$(alive "$DWM_PID" && echo yes || echo no)"
xwininfo -root -tree >/out/icons-tree.txt 2>&1
cat /tmp/dwm.log >>"$OUT" 2>/dev/null || true
echo "failures: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
