#!/bin/sh
# Saved layouts and rules added at run time (dwm-msg).
# layout save/load: the tree of a workspace with its windows' commands
# (_NET_WM_PID) is saved; loading it into an empty workspace starts them
# again and each window takes its place. A placeholder waits for a window
# of its class, also when that window opens on another tag.
# rule add/del: a rule sends a window to a tag, floats it, puts it on a
# task; rules are kept in ~/.dwm/rules and listed by get_rules.
# Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1
cc -O2 -o /tmp/ewmhwin test/ewmhwin.c -lX11 || exit 1

export HOME=/tmp/layoutshome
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
OUT=/out/layouts.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }
check() { if [ "$2" = "$3" ]; then pass "$1"; else fail "$1: expected '$2', got '$3'"; fi; }
has() { case "$3" in *"$2"*) pass "$1" ;; *) fail "$1: no '$2' in '$3'" ;; esac; }
msg() { ./dwm-msg "$@"; }
OK='{"success":true}'
# the classes in the tree on screen, in order, with the containers
shape() { msg get_tree | sed 's/"placeholder":true,"class":"[A-Za-z]*"/"placeholder":true/g' | grep -o '"layout":"[a-z]*"\|"class":"[A-Za-z]*"\|"placeholder":true' | tr '\n' ' '; }

# ---- layouts -----------------------------------------------------------
xdotool key --clearmodifiers super+5
sleep 0.3
/tmp/ewmhwin la LayA -pid >/dev/null 2>&1 &
sleep 0.5
/tmp/ewmhwin lb LayB -pid >/dev/null 2>&1 &
sleep 0.5
check "split v" "$OK" "$(msg split v)"
/tmp/ewmhwin lc LayC -pid >/dev/null 2>&1 &
sleep 0.6
BEFORE=$(shape)
echo "tree: $BEFORE" >>"$OUT"
has "built: A | (B / C)" '"layout":"splith" "class":"LayA" "layout":"splitv" "class":"LayB" "class":"LayC"' "$BEFORE"
check "layout save" "$OK" "$(msg layout save work)"
has "get_layouts lists it" '"work"' "$(msg get_layouts)"
grep -q '^2 window .* :LayB :lb :/tmp/ewmhwin :lb :LayB :-pid$' "$HOME/.dwm/layouts/work" \
	&& pass "file has class, instance and command" || fail "layout file: $(cat "$HOME/.dwm/layouts/work" | tr '\n' '|')"
check "bad name refused" '{"success":false,"error":"layout names are letters, digits, '"'"'.'"'"', '"'"'_'"'"' and '"'"'-'"'"'"}' \
	"$(msg layout save ../x)"

pkill -x ewmhwin
sleep 0.8
check "workspace empty" '"layout":"splith"' "$(shape | tr -d ' ')"
check "layout load" "$OK" "$(msg layout load work)"
sleep 1.2
AFTER=$(shape)
echo "loaded: $AFTER" >>"$OUT"
check "programs started and in their places" "$BEFORE" "$AFTER"
has "no error for an unknown one" "no such layout" "$(msg layout load nope)"

# a placeholder (no command): it waits, a window of its class takes it,
# even one that opens while another tag is on screen
pkill -x ewmhwin
sleep 0.8
cat >"$HOME/.dwm/layouts/ghost" <<'L'
dwm-layout 1
0 container splitv 1.000
1 window 1.000 :Ghost :g1
1 window 1.000 :Ghost :g2
L
check "load placeholders" "$OK" "$(msg layout load ghost)"
has "placeholders in the tree" '"layout":"splitv" "placeholder":true "placeholder":true' "$(shape)"
/tmp/ewmhwin g1 Ghost >/dev/null 2>&1 &
sleep 0.5
has "first window takes its place" '"layout":"splitv" "class":"Ghost" "placeholder":true' "$(shape)"
xdotool key --clearmodifiers super+6
sleep 0.3
/tmp/ewmhwin g2 Ghost >/dev/null 2>&1 &
sleep 0.5
has "a window opening on another tag goes to its place" '"title":"g2","class":"Ghost","instance":"g2","task":"main","tasknum":1,"tag":5' "$(msg get_windows)"
xdotool key --clearmodifiers super+5
sleep 0.3
has "both in the loaded container" '"layout":"splitv" "class":"Ghost" "class":"Ghost"' "$(shape)"
check "layout delete" "$OK" "$(msg layout delete ghost)"
check "get_layouts after delete" '["work"]' "$(msg get_layouts)"
pkill -x ewmhwin
sleep 0.5

# ---- rules ------------------------------------------------------------
xdotool key --clearmodifiers super+1
sleep 0.3
check "rule add" "$OK" "$(msg rule add class=RuleCls tag=3 floating=yes)"
check "rule add, quoted title" "$OK" "$(msg rule add 'title="two words"' tag=4)"
has "rule needs a match" "a rule needs class, instance or title" "$(msg rule add tag=2)"
has "unknown key" "unknown rule key" "$(msg rule add class=X colour=red)"
R=$(msg get_rules)
has "get_rules: first" '{"index":1,"class":"RuleCls","instance":"","title":"","tags":[3],"floating":true' "$R"
has "get_rules: quoted" '"title":"two words","tags":[4]' "$R"
check "kept in ~/.dwm/rules" 'class="RuleCls" tag=3 floating=yes|title="two words" tag=4|' "$(tr '\n' '|' <"$HOME/.dwm/rules")"
/tmp/ewmhwin rw RuleCls >/dev/null 2>&1 &
sleep 0.5
has "rule: tag and floating" '"class":"RuleCls","instance":"rw","task":"main","tasknum":1,"tag":3,"monitor":0,"floating":true' "$(msg get_windows)"
/tmp/ewmhwin "two words here" Titled >/dev/null 2>&1 &
sleep 0.5
has "rule by title" '"title":"two words here","class":"Titled","instance":"two words here","task":"main","tasknum":1,"tag":4' "$(msg get_windows)"
msg newtask work >/dev/null
msg task main >/dev/null
check "rule with a task" "$OK" "$(msg rule add class=TaskCls task=work)"
/tmp/ewmhwin tw TaskCls >/dev/null 2>&1 &
sleep 0.5
has "rule: task" '"class":"TaskCls","instance":"tw","task":"work"' "$(msg get_windows)"
check "rule del" "$OK" "$(msg rule del 1)"
has "renumbered" '{"index":1,"class":"","instance":"","title":"two words"' "$(msg get_rules)"
has "no such rule" "no such rule" "$(msg rule del 9)"
check "rule del all" "$OK" "$(msg rule del all)"
check "none left" "[]" "$(msg get_rules)"

kill -0 $DWM_PID 2>/dev/null && pass "dwm alive" || fail "dwm died"
echo "FAILS=$FAILS" >>"$OUT"
cat "$OUT"
[ $FAILS -eq 0 ]
