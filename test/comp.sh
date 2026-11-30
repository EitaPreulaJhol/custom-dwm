#!/bin/sh
# Built-in compositor: dwm owns _NET_WM_CM_S0, a new window fades in from
# the desktop to its colour and a closed one fades back out, both within
# fadeduration (0.25s), frames go out once per vblank (Present), and the
# screen shows the windows once settled. Windows of a tag fade out and in
# when it is left and shown again, a window the layout shrinks slides to
# its new size (slideduration), and the overview popup fades in and out.
# A fullscreen window bypasses the compositor (the overlay is unmapped)
# until it leaves fullscreen.
# Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/ewmhwin test/ewmhwin.c -lX11 || exit 1
cc -O2 -o /tmp/pixelprobe test/pixelprobe.c -lX11 || exit 1
cc -O2 -o /tmp/rowprobe test/rowprobe.c -lX11 || exit 1
cc -O2 -o /tmp/overlaystate test/overlaystate.c -lX11 -lXcomposite || exit 1
cc -O2 -o /tmp/vsyncprobe test/vsyncprobe.c -lX11 -lXpresent || exit 1

export HOME=/tmp/comphome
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
OUT=/out/comp.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }

# ewmhwin is #3366cc on the #888888 desktop; the probe sits in the middle
# of the work area, where the first tiled window opens.
X=683
Y=400
WIN=3366cc
BG=888888
# samples: neither the start nor the end colour (a fade frame)
between() { awk -v a="$1" -v b="$2" '$2 != a && $2 != b' "$3" | wc -l; }
lastcol() { tail -1 "$1" | awk '{print $2}'; }

OWNER=$(cc -x c -o /tmp/cmowner - -lX11 <<'C' && /tmp/cmowner
#include <X11/Xlib.h>
#include <stdio.h>
int main(void) { Display *d = XOpenDisplay(NULL); if (!d) return 1;
printf("%lu\n", XGetSelectionOwner(d, XInternAtom(d, "_NET_WM_CM_S0", False))); return 0; }
C
)
if [ -n "$OWNER" ] && [ "$OWNER" != 0 ]; then pass "dwm owns _NET_WM_CM_S0"; else fail "no _NET_WM_CM_S0 owner"; fi

C=$(/tmp/pixelprobe $X $Y 1 | lastcol /dev/stdin)
[ "$C" = "$BG" ] && pass "desktop composited ($C)" || fail "desktop: expected $BG, got $C"

# fade in
/tmp/pixelprobe $X $Y 700 >/tmp/fadein.txt &
PP=$!
sleep 0.05
/tmp/ewmhwin fadewin fadewin >/dev/null 2>&1 &
APP=$!
wait $PP
N=$(between $BG $WIN /tmp/fadein.txt)
FIRST=$(awk -v w="$WIN" '$2 != "888888" {print $1; exit}' /tmp/fadein.txt)
FULL=$(awk -v w="$WIN" '$2 == w {print $1; exit}' /tmp/fadein.txt)
echo "fade in: $N intermediate samples, first change at ${FIRST}ms, opaque at ${FULL}ms" >>"$OUT"
[ "$N" -ge 3 ] && pass "fade in has intermediate frames ($N)" || fail "fade in: only $N intermediate samples"
[ "$(lastcol /tmp/fadein.txt)" = "$WIN" ] && pass "window opaque after the fade" || fail "fade in ends at $(lastcol /tmp/fadein.txt)"
# vsync: the compositor presents at most one frame per vblank, so a
# fade shows at most rate * fadeduration distinct colours (+ slack for
# the probe catching both sides of a vblank)
RATE=$(/tmp/vsyncprobe rate | awk '{print int($2 + 0.5)}')
D=$(awk -v a="$BG" -v b="$WIN" '$2 != a && $2 != b {print $2}' /tmp/fadein.txt | uniq | wc -l)
MAXD=$((RATE / 4 + 3))
echo "vblank ${RATE}Hz: $D distinct fade frames (max $MAXD)" >>"$OUT"
[ "$RATE" -gt 0 ] && [ "$D" -ge 3 ] && [ "$D" -le "$MAXD" ] \
	&& pass "fade frames paced to the vblank ($D at ${RATE}Hz)" \
	|| fail "fade frames not paced: $D distinct at ${RATE}Hz"
if [ -n "$FIRST" ] && [ -n "$FULL" ] && [ $((FULL - FIRST)) -ge 150 ] && [ $((FULL - FIRST)) -le 450 ]; then
	pass "fade in lasts ~0.25s ($((FULL - FIRST))ms)"
else
	fail "fade in duration: first=$FIRST full=$FULL"
fi

# fade out (the client destroys its window: the frame keeps its image)
sleep 0.3
/tmp/pixelprobe $X $Y 700 >/tmp/fadeout.txt &
PP=$!
sleep 0.05
kill $APP
wait $PP
N=$(between $WIN $BG /tmp/fadeout.txt)
echo "fade out: $N intermediate samples" >>"$OUT"
[ "$N" -ge 3 ] && pass "fade out has intermediate frames ($N)" || fail "fade out: only $N intermediate samples"
[ "$(lastcol /tmp/fadeout.txt)" = "$BG" ] && pass "desktop back after the fade" || fail "fade out ends at $(lastcol /tmp/fadeout.txt)"

# fade out of a window dwm closes (Mod+q, no WM_DELETE: XKillClient)
/tmp/ewmhwin fadewin2 fadewin2 >/dev/null 2>&1 &
sleep 0.6
C=$(/tmp/pixelprobe $X $Y 1 | lastcol /dev/stdin)
[ "$C" = "$WIN" ] && pass "second window shown" || fail "second window: got $C"
/tmp/pixelprobe $X $Y 700 >/tmp/fadeout2.txt &
PP=$!
sleep 0.05
xdotool key --clearmodifiers super+q
wait $PP
N=$(between $WIN $BG /tmp/fadeout2.txt)
[ "$N" -ge 3 ] && pass "Mod+q fades out ($N)" || fail "Mod+q fade out: only $N intermediate samples"
[ "$(lastcol /tmp/fadeout2.txt)" = "$BG" ] && pass "desktop back after Mod+q" || fail "Mod+q ends at $(lastcol /tmp/fadeout2.txt)"

# two tiled windows: both on screen after the fades
/tmp/ewmhwin left left >/dev/null 2>&1 &
sleep 0.5
/tmp/ewmhwin right right >/dev/null 2>&1 &
RIGHT=$!
sleep 0.6
L=$(/tmp/pixelprobe 340 400 1 | lastcol /dev/stdin)
R=$(/tmp/pixelprobe 1020 400 1 | lastcol /dev/stdin)
[ "$L" = "$WIN" ] && [ "$R" = "$WIN" ] && pass "two tiled windows painted" || fail "tiled: left=$L right=$R"
/tmp/pixelprobe 340 400 600 >/tmp/tagout.txt &
PP=$!
sleep 0.05
xdotool key --clearmodifiers super+2
wait $PP
N=$(between $WIN $BG /tmp/tagout.txt)
[ "$N" -ge 3 ] && pass "leaving the tag fades its windows out ($N)" || fail "tag fade out: only $N intermediate samples"
[ "$(lastcol /tmp/tagout.txt)" = "$BG" ] && pass "empty tag shows the desktop" || fail "tag 2: got $(lastcol /tmp/tagout.txt)"
/tmp/pixelprobe 340 400 600 >/tmp/tagin.txt &
PP=$!
sleep 0.05
xdotool key --clearmodifiers super+1
wait $PP
N=$(between $BG $WIN /tmp/tagin.txt)
[ "$N" -ge 3 ] && pass "showing the tag fades its windows in ($N)" || fail "tag fade in: only $N intermediate samples"
[ "$(lastcol /tmp/tagin.txt)" = "$WIN" ] && pass "windows back on tag 1" || fail "tag 1 again: got $(lastcol /tmp/tagin.txt)"

# the overview popup (Mod+o) fades in and out over the windows
xdotool key --clearmodifiers super+o
sleep 0.4
OV=$(/tmp/pixelprobe 340 400 1 | lastcol /dev/stdin)
xdotool key --clearmodifiers Escape
sleep 0.4
if [ "$OV" != "$WIN" ]; then
	/tmp/pixelprobe 340 400 600 >/tmp/ovin.txt &
	PP=$!
	sleep 0.05
	xdotool key --clearmodifiers super+o
	wait $PP
	N=$(between $WIN $OV /tmp/ovin.txt)
	[ "$N" -ge 3 ] && pass "overview fades in ($N)" || fail "overview fade in: only $N intermediate samples"
	/tmp/pixelprobe 340 400 600 >/tmp/ovout.txt &
	PP=$!
	sleep 0.05
	xdotool key --clearmodifiers Escape
	wait $PP
	N=$(between $OV $WIN /tmp/ovout.txt)
	[ "$N" -ge 3 ] && pass "overview fades out ($N)" || fail "overview fade out: only $N intermediate samples"
	[ "$(lastcol /tmp/ovout.txt)" = "$WIN" ] && pass "windows back after the overview" || fail "after overview: got $(lastcol /tmp/ovout.txt)"
else
	fail "overview not shown at 340,400"
fi

# the right window closes: the left one (focused, so the outline is not in
# the way) slides from the half to the full width while the other fades
# out; of the stretch the right one covered (700-1340, 640 pixels), the left
# one covers less at first and all of it at the end. Without the slide it
# would cover it all at once, under the fading ghost.
./dwm-msg focus left >/dev/null
sleep 0.4
/tmp/rowprobe $Y 700 700 1340 $WIN >/tmp/slide.txt &
PP=$!
sleep 0.05
kill $RIGHT
wait $PP
MIN=$(awk 'NR > 1 {print $2}' /tmp/slide.txt | sort -n | head -1)
LAST=$(tail -1 /tmp/slide.txt | awk '{print $2}')
STEPS=$(awk 'NR > 1 && $2 > 20 && $2 < 620' /tmp/slide.txt | wc -l)
echo "slide: least covered $MIN, $STEPS steps between, ends at $LAST" >>"$OUT"
[ -n "$MIN" ] && [ "$MIN" -lt 600 ] && [ "$STEPS" -ge 3 ] && pass "layout change slides ($STEPS steps)" \
	|| fail "slide: least covered ${MIN:-none}, $STEPS steps"
[ "$LAST" -ge 635 ] && pass "slide ends at the full width ($LAST)" || fail "slide ends covering $LAST"

# fullscreen: the window goes to the screen without us, and back
/tmp/ewmhwin fsw fsw >/dev/null 2>&1 &
sleep 0.6
S=$(/tmp/overlaystate)
[ "$S" = mapped ] && pass "overlay mapped while compositing" || fail "overlay before fullscreen: $S"
./dwm-msg fullscreen >/dev/null
sleep 0.6
S=$(/tmp/overlaystate)
C=$(/tmp/pixelprobe 20 20 1 | lastcol /dev/stdin)
[ "$S" = unmapped ] && pass "fullscreen window bypasses the compositor" || fail "fullscreen: overlay $S"
[ "$C" = "$WIN" ] && pass "fullscreen window on screen by itself" || fail "fullscreen: got $C at 20,20"
./dwm-msg fullscreen >/dev/null
sleep 0.6
S=$(/tmp/overlaystate)
C=$(/tmp/pixelprobe 5 400 1 | lastcol /dev/stdin)
[ "$S" = mapped ] && pass "compositing again after fullscreen" || fail "after fullscreen: overlay $S"
[ "$C" = "$BG" ] && pass "desktop composited again ($C)" || fail "after fullscreen: got $C at 5,400"

kill -0 $DWM_PID 2>/dev/null && pass "dwm alive" || fail "dwm died"
grep -i "error\|composit" /tmp/dwm.log >>"$OUT" 2>/dev/null
echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ $FAILS -eq 0 ]
