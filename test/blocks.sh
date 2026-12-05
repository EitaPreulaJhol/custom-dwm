#!/bin/sh
# Status blocks: the built-in battery block (read from a fake /sys), the
# built-in keyboard layout block (XKB) and a command block the test adds, refreshes by interval and by dwm-msg, and
# clicks running the block's command with $BUTTON. Builds a copy of the
# sources pointing the blocks at the fakes, so the checkout is left as is.
# Exits non-zero on failure.
set -u

rm -rf /tmp/blockssrc
mkdir -p /tmp/blockssrc
cp -r /src/. /tmp/blockssrc/
cd /tmp/blockssrc
sed -i -e 's|"/sys/class/power_supply"|"/tmp/fake/power"|' \
	-e 's|^static const StatusBlock statusblocks\[\] = {|static const char *volcmd[] = { "/tmp/fake/vol.sh", NULL };\nstatic const char *volclick[] = { "/tmp/fake/vol.sh", "click", NULL };\n&|' \
	-e 's|^\t{ "battery",  blockbattery,  NULL,       30,       NULL },|&\n\t{ "volume",   NULL,          volcmd,     5,        volclick },|' config.h
grep -q 'volclick' config.h || { echo "statusblocks not found in config.h"; exit 1; }
make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/kbgroup test/kbgroup.c -lX11 || exit 1

rm -rf /tmp/fake
mkdir -p /tmp/fake/power/BAT0 /tmp/fake/power/AC
echo 80 >/tmp/fake/power/BAT0/capacity
echo Charging >/tmp/fake/power/BAT0/status
echo 40 >/tmp/fake/vol
: >/tmp/fake/mute
: >/tmp/fake/clicks
cat >/tmp/fake/vol.sh <<'V'
#!/bin/sh
if [ "${1:-}" = click ]; then
	echo "$BUTTON" >>/tmp/fake/clicks
	case "$BUTTON" in
	1) [ -s /tmp/fake/mute ] && : >/tmp/fake/mute || echo 1 >/tmp/fake/mute ;;
	4) echo $(($(cat /tmp/fake/vol) + 5)) >/tmp/fake/vol ;;
	esac
	exit 0
fi
printf 'VOL %s%%%s\nsecond line\n' "$(cat /tmp/fake/vol)" "$([ -s /tmp/fake/mute ] && echo ' muted')"
V
chmod +x /tmp/fake/vol.sh

export HOME=/tmp/blockshome LANG=C.UTF-8 LC_ALL=C.UTF-8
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
trap 'kill $DWM_PID $SETBG_PID $XVFB_PID 2>/dev/null || true' EXIT INT TERM
sleep 1

mkdir -p /out
OUT=/out/blocks.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { # name expected actual
	if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi
}
block() { # name field -> value
	./dwm-msg get_blocks | tr '}' '\n' | grep "\"name\":\"$1\"" \
		| sed "s/.*\"$2\":\(\"[^\"]*\"\|[-0-9]*\).*/\1/" | tr -d '"'
}

# 1. what each block shows
check "volume: the command's first line" "VOL 40%" "$(block volume text)"
check "battery: charge, charging" "BAT 80%+" "$(block battery text)"
check "blocks drawn on the bar" yes "$([ "$(block volume x)" -gt 0 ] && echo yes)"
check "in order: battery, volume" yes \
	"$([ "$(block battery x)" -lt "$(block volume x)" ] && echo yes)"

# 2. dwm-msg block refresh
echo 55 >/tmp/fake/power/BAT0/capacity
echo Discharging >/tmp/fake/power/BAT0/status
./dwm-msg block refresh battery >/dev/null
sleep 0.3
check "refreshed by dwm-msg" "BAT 55%" "$(block battery text)"
check "unknown block" yes "$(./dwm-msg block refresh nope 2>&1 | grep -q 'no such block' && echo yes)"

# 3. the command block refreshes by itself (every 5 seconds)
echo 45 >/tmp/fake/vol
sleep 5.5
check "interval refresh: the command runs again" "VOL 45%" "$(block volume text)"

# 4. a click runs the block's command with $BUTTON, then refreshes it
echo 40 >/tmp/fake/vol
./dwm-msg block refresh volume >/dev/null
sleep 0.3
X=$(($(block volume x) + 10))
xdotool mousemove $X 9 click 1
sleep 0.8
check "click: \$BUTTON 1" "1" "$(tr '\n' ' ' </tmp/fake/clicks | sed 's/ $//')"
check "click: refreshed" "VOL 40% muted" "$(block volume text)"
xdotool mousemove $X 9 click 4
sleep 0.8
check "wheel: \$BUTTON 4" "1 4" "$(tr '\n' ' ' </tmp/fake/clicks | sed 's/ $//')"
check "wheel: louder" "VOL 45% muted" "$(block volume text)"

# 5. the keyboard layout: the group's layout, again when it changes
setxkbmap -layout us,br -variant ,abnt2
sleep 0.3
check "keyboard: first group" "US" "$(block keyboard text)"
/tmp/kbgroup 1
sleep 0.3
check "keyboard: group switch" "BR" "$(block keyboard text)"
setxkbmap -layout de
sleep 0.3
check "keyboard: new keymap" "DE" "$(block keyboard text)"
check "keyboard: drawn" yes "$([ "$(block keyboard x)" -gt 0 ] && echo yes)"

# 6. a battery that goes away hides its block
rm -rf /tmp/fake/power/BAT0
./dwm-msg block refresh all >/dev/null
sleep 0.3
check "no battery: empty" "" "$(block battery text)"
check "no battery: not drawn" "-1" "$(block battery x)"
kill -0 "$DWM_PID" 2>/dev/null && pass "dwm alive" || fail "dwm died"

echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
