#!/bin/sh
# Per-task border colour: read from ~/.dwm/tasks, the focus outline of each
# task's windows and the bar's frames, the Shift+Button3 picker on a task
# cell (hex typed, a swatch clicked, Delete, Escape, a click elsewhere), the
# IPC taskcolor command and get_tasks, inserting/removing tasks and restart.
# Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1

export HOME=/tmp/colorhome LANG=C.UTF-8 LC_ALL=C.UTF-8
export XDG_RUNTIME_DIR=/tmp/colorrun
rm -rf "$HOME" "$XDG_RUNTIME_DIR"
mkdir -p "$HOME/.dwm" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
unset DWM_SOCKET
TASKS="$HOME/.dwm/tasks"
# a task with a colour, and a label with a tab but no valid colour after it
printf 'main\nwork\t#00FF00\nodd\tnot-a-colour\n' >"$TASKS"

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
OUT=/out/taskcolor.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
has() { # name needle haystack
	case "$3" in *"$2"*) pass "$1" ;; *) fail "$1: no '$2' in '$3'" ;; esac
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
msg() { ./dwm-msg "$@"; }
tasksfile() { tr '\n\t' ',=' <"$TASKS" 2>/dev/null; }
pixel() { # x y -> #RRGGBB on screen
	# dwm composites with vsync: a change reaches the screen at the next
	# vblank or the one after, not when dwm-msg returns
	sleep 0.05
	import -window root -crop "1x1+$1+$2" -depth 8 txt:- 2>/dev/null \
	| sed -n 's/.*\(#[0-9A-Fa-f]\{6\}\).*/\1/p' | head -1
}
geom() { # window name -> "x y w h" (absolute), empty when not viewable
	xwininfo -name "$1" 2>/dev/null | awk '
		/Absolute upper-left X:/ {x = $4} /Absolute upper-left Y:/ {y = $4}
		/Width:/ {w = $2} /Height:/ {h = $2} /Map State:/ {m = $3}
		END {if (m == "IsViewable") print x, y, w, h}'
}
# colour of the focus outline: the middle of its left edge
outline() {
	sleep 0.35 # it fades out and in (fadeduration) when it moves
	set -- $(geom dwm-focus-outline)
	[ $# -eq 4 ] && pixel "$1" $(($2 + $4 / 2)) || echo none
}
# runs of colour $1 (#RRGGBB) on the bar's top row: the frames of the
# active task cell, the viewed tag and the focused taskbar entry
barruns() {
	import -window root -crop 1366x1+0+0 -depth 8 txt:- 2>/dev/null \
	| awk -F'[,:]' -v c="$1" 'index($0, c) {x = $1 + 0; if (x != last + 1) n++; last = x}
		END {print n + 0}'
}
picker() { [ -n "$(geom dwm-colorpicker)" ] && echo open || echo closed; }
# Shift+Button3 at bar x (x 12: the first task cell)
pick() {
	xdotool mousemove --sync "$1" 9 keydown shift click 3 keyup shift
	sleep 0.4
	xdotool mousemove 683 500
	sleep 0.1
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

# 1. loaded from the file
T=$(msg get_tasks)
has "work colour loaded" '"name":"work","focused":false,"urgent":false,"windows":0,"color":"#00ff00"' "$T"
has "main has none" '"name":"main","focused":true,"urgent":false,"windows":0,"color":null' "$T"
has "a label with a tab and no colour is kept whole" '"name":"odd\u0009not-a-colour"' "$T"

# 2. the focus outline takes the colour of the focused window's task
W1=$(open one)
check "main: default accent outline" "#FF8C00" "$(outline)"
key ctrl+super+2
W2=$(open two)
check "work: green outline" "#00FF00" "$(outline)"
check "work: task, tag and entry frames green in the bar" 3 "$(barruns '#00FF00')"
check "work: no orange frame in the bar" 0 "$(barruns '#FF8C00')"
key ctrl+super+1
check "back in main: accent again" "#FF8C00" "$(outline)"
check "main: orange frames in the bar" 3 "$(barruns '#FF8C00')"

# 3. Shift+Button3 on the main cell opens the picker; a hex typed + Return
pick 12
check "picker open" open "$(picker)"
check "picker does not switch or rename" '"main"' "$(msg get_focused | sed -n 's/.*"task":\("[^"]*"\).*/\1/p')"
xdotool type --delay 40 "1E88E5"
sleep 0.2
key Return
check "picker closed after Return" closed "$(picker)"
check "main outline now blue" "#1E88E5" "$(outline)"
check "main: bar frames follow the new colour" 3 "$(barruns '#1E88E5')"
check "tasks file has the colour" "main=#1e88e5,work=#00ff00,odd=not-a-colour," "$(tasksfile)"

# 4. Escape keeps it; Delete goes back to the default
pick 12
xdotool type --delay 40 "123"
key Escape
check "Escape closes" closed "$(picker)"
check "Escape keeps the colour" "#1E88E5" "$(outline)"
pick 12
key Delete
check "Delete: default outline" "#FF8C00" "$(outline)"
check "Delete: bar frames orange again" 3 "$(barruns '#FF8C00')"
check "Delete: no colour in the file" "main,work=#00ff00,odd=not-a-colour," "$(tasksfile)"

# 5. a click on a swatch (2nd: #e53935), and arrows + Return (1st row, 3rd)
pick 12
set -- $(geom dwm-colorpicker)
PX=$1; PY=$2
check "2nd swatch drawn red" "#E53935" "$(pixel $((PX + 6 + 24 + 9)) $((PY + 6 + 22 + 9)))"
xdotool mousemove --sync $((PX + 6 + 24 + 9)) $((PY + 6 + 22 + 9)) click 1
sleep 0.4
check "swatch click closes" closed "$(picker)"
check "swatch colour applied" "#E53935" "$(outline)"
pick 12
key Right Right Down Up Return   # from the current (2nd) to the 4th of row 1
check "arrows + Return" "#8E24AA" "$(outline)"

# 6. a click elsewhere closes without a change
pick 12
xdotool mousemove --sync 683 500 click 1
sleep 0.3
check "outside click closes" closed "$(picker)"
check "outside click keeps the colour" "#8E24AA" "$(outline)"

# 7. IPC
check "ipc taskcolor by name" '{"success":true}' "$(msg taskcolor '#123456' work 2>&1)"
has "get_tasks shows it" '"name":"work","focused":false,"urgent":false,"windows":1,"color":"#123456"' "$(msg get_tasks)"
has "bad colour refused" "colour must be" "$(msg taskcolor blue 2>&1)"
has "unknown task refused" "no such task" "$(msg taskcolor '#000000' nope 2>&1)"
msg taskcolor default work >/dev/null
has "default clears it" '"name":"work","focused":false,"urgent":false,"windows":1,"color":null' "$(msg get_tasks)"
msg taskcolor 00aa00 work >/dev/null
check "ipc taskcolor without a task: the active one" '{"success":true}' "$(msg taskcolor '#aa00aa' 2>&1)"
check "active task (main) via ipc" "#AA00AA" "$(outline)"

# 8. colours follow their task when one is inserted or removed
msg newtask mid >/dev/null   # after main: main, mid, work, odd
T=$(msg get_tasks)
has "new task has no colour" '"name":"mid","focused":true,"urgent":false,"windows":0,"color":null' "$T"
has "work keeps its colour after an insert" '"name":"work","focused":false,"urgent":false,"windows":1,"color":"#00aa00"' "$T"
msg taskcolor '#abcdef' >/dev/null
msg task main >/dev/null
msg deltask >/dev/null      # main goes, its window to mid (now first)
T=$(msg get_tasks)
has "mid keeps its colour after a removal" '"name":"mid","focused":true,"urgent":false,"windows":1,"color":"#abcdef"' "$T"
has "work keeps its colour after a removal" '"name":"work","focused":false,"urgent":false,"windows":1,"color":"#00aa00"' "$T"
check "window of the removed task: new task's colour" "#ABCDEF" "$(outline)"
check "file after insert/remove" "mid=#abcdef,work=#00aa00,odd=not-a-colour," "$(tasksfile)"

# 9. restart keeps the colours (re-read from the file)
key super+shift+r
sleep 1
has "colour after restart" '"name":"work","focused":false,"urgent":false,"windows":1,"color":"#00aa00"' "$(msg get_tasks)"
check "outline after restart" "#ABCDEF" "$(outline)"
check "dwm alive" yes "$(kill -0 $DWM_PID 2>/dev/null && echo yes || echo no)"

import -window root /out/taskcolor-end.png 2>/dev/null || true
echo "fails: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
