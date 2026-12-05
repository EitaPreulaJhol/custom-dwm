#!/bin/sh
# Floating containers: Mod+space with a container focused (Mod+a) floats it
# whole (centred, its layout and windows kept), the tree keys act inside it,
# moving or dragging a window of it moves all of it, a new window opens in
# it, it survives a restart, Mod+space on it tiles it again, and on one of
# its windows tiles that window alone. Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1

export HOME=/tmp/floatconthome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
OUT=/out/floatcont.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
key() { xdotool key --clearmodifiers "$@"; sleep 0.3; }
msg() { ./dwm-msg "$@"; }
geom() { # window -> "x y w h" of the client window
	xwininfo -id "$1" | awk '/Absolute upper-left X/ {x=$4} /Absolute upper-left Y/ {y=$4}
		/Width:/ {w=$2} /Height:/ {h=$2} END {print x, y, w, h}'
}
gx() { geom "$1" | cut -d' ' -f1; }
gy() { geom "$1" | cut -d' ' -f2; }
gw() { geom "$1" | cut -d' ' -f3; }
shown() { xwininfo -id "$1" | awk '/Map State:/ {print $3}'; }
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
floats() { msg get_tree | sed -n 's/.*"floating_nodes":\(.*\)/\1/p'; }
infloats() { # window -> yes when it is in a floating container
	floats | grep -q "\"id\":$1[,}]" && echo yes || echo no
}
rect() { floats | sed -n 's/.*"rect":{"x":\([-0-9]*\),"y":\([-0-9]*\),"width":\([0-9]*\),"height":\([0-9]*\)}.*/\1 \2 \3 \4/p'; }

# Work area: 0,18 1366x750; gaps 10.
A=$(open aaa)
B=$(open bbb)
key super+v # B in a splitv container of its own
C=$(open ccc)
check "C under B" yes "$([ "$(gy "$C")" -gt "$(gy "$B")" ] && echo yes)"

# 1. focus parent + Mod+space: the splitv container floats
key super+a
key super+space
check "B floats" yes "$(infloats "$B")"
check "C floats" yes "$(infloats "$C")"
check "A stays tiled" no "$(infloats "$A")"
check "A fills the workspace" yes "$([ "$(gw "$A")" -gt 1300 ] && echo yes)"
set -- $(rect)
RX=$1 RY=$2 RW=$3 RH=$4
check "kept its width" 668 "$RW"
check "centred" "$(( (1366 - RW) / 2 ))" "$RX"
check "still split vertically" yes "$([ "$(gx "$B")" = "$(gx "$C")" ] && [ "$(gy "$C")" -gt "$(gy "$B")" ] && echo yes)"
check "B inside the rect" yes "$([ "$(gx "$B")" -ge "$RX" ] && [ "$(gy "$B")" -ge "$RY" ] && echo yes)"
check "above A" yes "$(xwininfo -id "$C" | grep -q IsViewable && echo yes)"

# 2. Mod+Shift+Left moves the whole container
xdotool windowactivate "$C" 2>/dev/null
sleep 0.3
BX=$(gx "$B")
key super+shift+Left
check "container moved" "$((RX - 10))" "$(rect | cut -d' ' -f1)"
check "B moved with it" "$((BX - 10))" "$(gx "$B")"

# 3. a new window opens in the focused floating container
D=$(open ddd)
check "D joins it" yes "$(infloats "$D")"
check "D in the container's column" "$(gx "$C")" "$(gx "$D")"

# 4. the layout keys act inside it: tabbed shows one window
key super+w
check "tabbed: D shown" IsViewable "$(shown "$D")"
check "tabbed: B hidden" IsUnviewable "$(shown "$B")"
check "tabbed: A still shown" IsViewable "$(shown "$A")"
key super+e # back to a split
check "split again: B shown" IsViewable "$(shown "$B")"

# 5. dragging a window of it moves all of it
set -- $(rect)
RX=$1 RY=$2
CX=$(($(gx "$C") + 20))
CY=$(($(gy "$C") + 20))
xdotool mousemove $CX $CY keydown super mousedown 1
sleep 0.2
xdotool mousemove $((CX + 30)) $((CY + 20))
sleep 0.2
xdotool mousemove $((CX + 60)) $((CY + 40))
sleep 0.2
xdotool mouseup 1 keyup super
sleep 0.4
check "dragged: container moved" "$((RX + 60)) $((RY + 40))" "$(rect | cut -d' ' -f1,2)"

# 6. kept across a restart
BEFORE=$(rect)
key super+shift+r
sleep 1
check "restart keeps the pid" yes "$(kill -0 $DWM_PID 2>/dev/null && echo yes)"
check "restart: same place" "$BEFORE" "$(rect)"
check "restart: B, C, D still in it" "yes yes yes" "$(infloats "$B") $(infloats "$C") $(infloats "$D")"
check "restart: A still tiled" no "$(infloats "$A")"

# 7. Mod+space on one window tiles it alone
xdotool windowactivate "$D" 2>/dev/null
sleep 0.3
key super+space
check "D tiled" no "$(infloats "$D")"
check "B still floats" yes "$(infloats "$B")"

# 8. focus parent + Mod+space on the floating container tiles it again
xdotool windowactivate "$B" 2>/dev/null
sleep 0.3
key super+a
key super+space
check "no floating container left" "" "$(floats)"
check "B tiled" no "$(infloats "$B")"
check "B and C keep their column" "$(gx "$B")" "$(gx "$C")"
check "A narrower again" yes "$([ "$(gw "$A")" -lt 1300 ] && echo yes)"

kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"
echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
