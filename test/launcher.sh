#!/bin/sh
# The built-in launcher (launcher.c): .desktop scanning and filtering
# (NoDisplay, TryExec, OnlyShowIn, shadowed IDs, subdirectories, localized
# names, keywords), launching (field codes, Terminal=true, Path=), $PATH
# mode on Tab, dmenu mode through dwm-msg (print, --exec, typed text),
# editing keys and the wheel, geometry flags, the TOML config, themes and
# colour flags, the task colour on the selection's outline and the matched
# characters, Mod+d, cancelling, and a client that goes away.
# Exits non-zero on failure.
set -u

make -s clean all || exit 1
cc -O2 -o /tmp/setbg test/setbg.c -lX11 || exit 1

export HOME=/tmp/lnhome LANG=C.UTF-8 LC_ALL=C.UTF-8 LANGUAGE=pt_BR
export XDG_RUNTIME_DIR=/tmp/lnrun XDG_DATA_HOME=/tmp/lnhome/share
export XDG_DATA_DIRS=/tmp/lnsys XDG_CURRENT_DESKTOP=dwm XDG_CONFIG_HOME=/tmp/lnhome/config
export PATH="/tmp/lnbin:$PATH"
unset DWM_SOCKET LAUNCHER_CONFIG TERMINAL
rm -rf "$HOME" "$XDG_RUNTIME_DIR" /tmp/lnsys /tmp/lnbin /tmp/lnwork /tmp/ln-*
mkdir -p "$HOME/.dwm" "$XDG_RUNTIME_DIR" "$XDG_DATA_HOME/applications/vendor" \
	/tmp/lnsys/applications /tmp/lnbin /tmp/lnwork "$XDG_CONFIG_HOME"
chmod 700 "$XDG_RUNTIME_DIR"
APPS="$XDG_DATA_HOME/applications"

desktop() { # file, then the lines of the entry
	f=$1
	shift
	{ echo '[Desktop Entry]'; echo 'Type=Application'; for l in "$@"; do echo "$l"; done; } >"$f"
}
desktop "$APPS/alpha.desktop" 'Name=Alpha Writer' 'Keywords=wordprocessor;' \
	'Exec=sh -c "echo alpha > /tmp/ln-out"'
desktop "$APPS/term.desktop" 'Name=Term Job' 'Terminal=true' \
	'Exec=sh -c "echo %c > /tmp/ln-term"'
desktop "$APPS/hidden.desktop" 'Name=Hidden Thing' 'NoDisplay=true' 'Exec=true'
desktop "$APPS/kde.desktop" 'Name=Kde Only' 'OnlyShowIn=KDE;' 'Exec=true'
desktop "$APPS/notdwm.desktop" 'Name=Not Here' 'NotShowIn=GNOME;dwm;' 'Exec=true'
desktop "$APPS/try.desktop" 'Name=Missing Tool' 'TryExec=no-such-binary-xyz' 'Exec=true'
desktop "$APPS/calc.desktop" 'Name=Calculator' 'Name[pt_BR]=Calculadora' 'Exec=true'
desktop "$APPS/where.desktop" 'Name=Where Am I' 'Path=/tmp/lnwork' \
	'Exec=sh -c "pwd > /tmp/ln-cwd"'
desktop "$APPS/vendor/tool.desktop" 'Name=Vendor Tool' 'Exec=true'
desktop "$APPS/badexec.desktop" 'Name=Broken Quote' 'Exec=sh -c "oops'
# same desktop file ID lower in the list: shadowed by the one above
desktop /tmp/lnsys/applications/alpha.desktop 'Name=Shadowed Alpha' 'Exec=true'
desktop /tmp/lnsys/applications/sys.desktop 'Name=System Viewer' 'Exec=true'
printf '#!/bin/sh\ntouch /tmp/ln-cmd-ran\n' >/tmp/lnbin/ln-test-cmd
chmod 755 /tmp/lnbin/ln-test-cmd
printf 'not executable\n' >/tmp/lnbin/ln-test-noexec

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
trap 'kill $DWM_PID $SETBG_PID $XVFB_PID 2>/dev/null || true' EXIT INT TERM
sleep 0.5

mkdir -p /out
OUT=/out/launcher.txt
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
msg() { ./dwm-msg "$@"; }
geom() { # window name -> "x y w h" (absolute), empty when not viewable
	xwininfo -name "$1" 2>/dev/null | awk '
		/Absolute upper-left X:/ {x = $4} /Absolute upper-left Y:/ {y = $4}
		/Width:/ {w = $2} /Height:/ {h = $2} /Map State:/ {m = $3}
		END {if (m == "IsViewable") print x, y, w, h}'
}
strip() { geom dwm-launcher; }
waitopen() {
	i=0
	while [ -z "$(strip)" ] && [ $i -lt 100 ]; do
		sleep 0.05
		i=$((i + 1))
	done
	sleep 0.15
}
waitclosed() {
	i=0
	while [ -n "$(strip)" ] && [ $i -lt 100 ]; do
		sleep 0.05
		i=$((i + 1))
	done
}
pixel() { # x y -> #RRGGBB on screen
	sleep 0.35 # the strip fades in (fadeduration)
	import -window root -crop "1x1+$1+$2" -depth 8 txt:- 2>/dev/null \
	| sed -n 's/.*\(#[0-9A-Fa-f]\{6\}\).*/\1/p' | head -1
}
count() { # colour x y w h -> pixels of exactly that colour in the box
	sleep 0.35
	import -window root -crop "$4x$5+$2+$3" -depth 8 txt:- 2>/dev/null \
	| grep -c "$1" || true
}
# run QUERY [flags...]: open "dwm-msg launcher flags", type QUERY, then
# the keys in $KEYS (default Return); the output in $R, exit code in $RC
KEYS=Return
run() {
	q=$1
	shift
	./dwm-msg launcher "$@" >/tmp/ln.out 2>/tmp/ln.err </dev/null &
	P=$!
	waitopen
	[ -n "$q" ] && xdotool type --delay 30 "$q"
	sleep 0.15
	xdotool key --delay 60 $KEYS
	wait $P
	RC=$?
	R=$(cat /tmp/ln.out)
	waitclosed
}
# dmenu ITEMS QUERY [flags...]
dmenu() {
	items=$1
	q=$2
	shift 2
	printf "$items" | ./dwm-msg launcher --dmenu "$@" >/tmp/ln.out 2>/tmp/ln.err &
	P=$!
	waitopen
	[ -n "$q" ] && xdotool type --delay 30 "$q"
	sleep 0.15
	xdotool key --delay 60 $KEYS
	wait $P
	RC=$?
	R=$(cat /tmp/ln.out)
	waitclosed
}

# 1. help, version, themes, errors (no strip)
R=$(msg launcher --help); RC=$?
check "--help exits 0" 0 "$RC"
has "--help text" "USAGE:" "$R"
check "--themes lists 14 themes" 14 "$(msg launcher --themes | wc -l)"
has "--themes has nord" "nord" "$(msg launcher --themes)"
has "--version" "dwm-launcher" "$(msg launcher -v)"
R=$(msg launcher --bogus 2>&1); RC=$?
check "unknown flag exits 2" 2 "$RC"
has "unknown flag message" "unknown option" "$R"
R=$(msg launcher --theme nope 2>&1); RC=$?
check "unknown theme exits 2" 2 "$RC"
R=$(msg launcher --height abc 2>&1); RC=$?
check "bad number exits 2" 2 "$RC"
check "no strip after errors" "" "$(strip)"
echo keep >"$HOME/keep"
# --dmenu=1: dmenu mode without dwm-msg adding its own stdin file
R=$(msg launcher --dmenu=1 --items "$HOME/keep" </dev/null 2>&1); RC=$?
check "an --items file not made by dwm-msg is refused" 2 "$RC"
check "and not removed" keep "$(cat "$HOME/keep" 2>/dev/null)"

# 2. which entries are listed (--print: the name, or the typed text)
run alpha --print
check "prints the selected app" "Alpha Writer" "$R"
check "exit 0 on a choice" 0 "$RC"
run wordproc --print
check "keywords are searched" "Alpha Writer" "$R"
run hiddenthing --print
check "NoDisplay entry not listed (typed text printed)" "hiddenthing" "$R"
run kdeonly --print
check "OnlyShowIn=KDE not listed" "kdeonly" "$R"
run nothere --print
check "NotShowIn=dwm not listed" "nothere" "$R"
run missingtool --print
check "failed TryExec not listed" "missingtool" "$R"
run shadowed --print
check "a shadowed desktop file ID is not listed" "shadowed" "$R"
run brokenquote --print
check "an unparsable Exec is not listed" "brokenquote" "$R"
run calculadora --print
check "localized Name[pt_BR]" "Calculadora" "$R"
run vendor --print
check "entries in subdirectories" "Vendor Tool" "$R"
run sysview --print
check "XDG_DATA_DIRS entries" "System Viewer" "$R"
KEYS=Escape
run alpha --print
KEYS=Return
check "Escape exits 1" 1 "$RC"
check "Escape prints nothing" "" "$R"
check "strip closed after Escape" "" "$(strip)"

# 3. matching modes and case
run "WRITER" --print
check "case-insensitive by default" "Alpha Writer" "$R"
run "WRITER" --print --case-sensitive
check "--case-sensitive" "WRITER" "$R"
run "awr" --print --match prefix
check "prefix mode is strict" "awr" "$R"
run "awr" --print
check "fuzzy subsequence" "Alpha Writer" "$R"
run "writer" --print --match substring
check "substring mode" "Alpha Writer" "$R"

# 4. launching: Exec, %c, Terminal=true, Path=
run alpha
sleep 0.3
check "Exec ran" alpha "$(cat /tmp/ln-out 2>/dev/null)"
check "launch exits 0 with no output" "0:" "$RC:$R"
run "term job" --terminal env
sleep 0.3
check "Terminal=true through the terminal, %c expanded" "Term Job" "$(cat /tmp/ln-term 2>/dev/null)"
run "where am"
sleep 0.3
check "Path= is the working directory" /tmp/lnwork "$(cat /tmp/ln-cwd 2>/dev/null)"

# 5. $PATH on Tab
./dwm-msg launcher --print >/tmp/ln.out 2>/dev/null </dev/null &
P=$!
waitopen
xdotool key Tab
xdotool type --delay 30 "ln-test-"
xdotool key Return
wait $P
check "Tab lists \$PATH executables" "ln-test-cmd" "$(cat /tmp/ln.out)"
# a $PATH command is no .desktop application: it runs in the terminal
./dwm-msg launcher --terminal env >/dev/null 2>&1 </dev/null &
P=$!
waitopen
xdotool key Tab
xdotool type --delay 30 "ln-test-cm"
xdotool key Return
wait $P
sleep 0.3
check "a \$PATH command runs" yes "$([ -e /tmp/ln-cmd-ran ] && echo yes || echo no)"
./dwm-msg launcher --print >/tmp/ln.out 2>/dev/null </dev/null &
P=$!
waitopen
xdotool key Tab
xdotool type --delay 30 "ln-test-noexec"
xdotool key Return
wait $P
check "non-executable files are not listed" "ln-test-noexec" "$(cat /tmp/ln.out)"
# the terminal is told to run it: the terminal logs its argv
printf '#!/bin/sh\necho "$*" >/tmp/ln-term-args\nexec "$@"\n' >/tmp/lnbin/ln-test-term
chmod 755 /tmp/lnbin/ln-test-term
./dwm-msg launcher --terminal "ln-test-term -e" >/dev/null 2>&1 </dev/null &
P=$!
waitopen
xdotool key Tab
xdotool type --delay 30 "ln-test-cm"
xdotool key Return
wait $P
sleep 0.3
check "a \$PATH command runs through the terminal" "-e ln-test-cmd" "$(cat /tmp/ln-term-args)"

# 6. dmenu mode
dmenu 'one\ntwo\nthree\n' tw -p 'Pick: '
check "dmenu prints the choice" two "$R"
check "dmenu exit 0" 0 "$RC"
dmenu 'one\ntwo\nthree\n' zzz
check "dmenu prints typed text without a match" zzz "$R"
KEYS="Down Down Return"
dmenu 'one\ntwo\nthree\n' ""
check "arrows move the selection" three "$R"
KEYS="End Return"
dmenu 'one\ntwo\nthree\n' ""
check "End twice: the last item" three "$R"
KEYS="ctrl+u t h Return"
dmenu 'one\ntwo\nthree\n' xx
check "Ctrl+U clears the query" three "$R"
KEYS="ctrl+w ctrl+w o n Return"
dmenu 'one\ntwo\nthree\n' "xx yy"
check "Ctrl+W deletes a word" one "$R"
KEYS="BackSpace BackSpace Return"
dmenu 'apple\nbanana\n' "banxx"
check "BackSpace" banana "$R"
KEYS=Escape
dmenu 'one\ntwo\n' ""
check "dmenu Escape exits 1" 1 "$RC"
KEYS=Return
printf 'touch /tmp/ln-exec\n' | ./dwm-msg launcher -d --exec >/dev/null 2>&1 &
P=$!
waitopen
xdotool key Return
wait $P
sleep 0.3
check "--exec runs the line through the shell" yes "$([ -e /tmp/ln-exec ] && echo yes || echo no)"
# the wheel over the strip
printf 'one\ntwo\nthree\n' | ./dwm-msg launcher -d >/tmp/ln.out 2>/dev/null &
P=$!
waitopen
xdotool mousemove 900 8 click 5
sleep 0.1
xdotool key Return
wait $P
check "the wheel moves the selection" two "$(cat /tmp/ln.out)"
# a long list keeps the selection visible (scrolls)
seq 1 300 | sed 's/^/item-/' | ./dwm-msg launcher -d >/tmp/ln.out 2>/dev/null &
P=$!
waitopen
xdotool key --delay 20 Next Next Next Next Next Next Next Next Next Next Return
wait $P
check "PageDown x10 in a long list" item-101 "$(cat /tmp/ln.out)"
R=$(printf 'a\n' | ./dwm-msg launcher -d -l 10 --print </dev/null 2>&1 >/dev/null &
	sleep 0.6; xdotool key Escape; wait)
has "-l warns" "not supported" "$R"
waitclosed

# 7. geometry
./dwm-msg launcher >/dev/null 2>&1 </dev/null &
P=$!
waitopen
check "default: the top edge, the whole width, 18px" "0 0 1366 18" "$(strip)"
xdotool key Escape
wait $P
waitclosed
./dwm-msg launcher -b --width 50% --align center >/dev/null 2>&1 </dev/null &
P=$!
waitopen
check "bottom, 50% wide, centred" "341 750 683 18" "$(strip)"
xdotool key Escape
wait $P
waitclosed
./dwm-msg launcher --offset 24 --margin 10 --height 30 --align right --width 400 \
	>/dev/null 2>&1 </dev/null &
P=$!
waitopen
check "offset, margin, height, right" "956 24 400 30" "$(strip)"
xdotool key Escape
wait $P
waitclosed

# 8. the TOML config file
mkdir -p "$XDG_CONFIG_HOME/launcher-rs"
cat >"$XDG_CONFIG_HOME/launcher-rs/config.toml" <<'EOF'
# a comment
[bar]
edge = "bottom"
height = 24   # trailing comment
width = "50%"
align = "center"

[style]
theme = "nord"
bg = "#102030"

[appearance]
prompt = 'Go: '
EOF
./dwm-msg launcher >/dev/null 2>&1 </dev/null &
P=$!
waitopen
check "config file geometry" "341 744 683 24" "$(strip)"
check "explicit bg wins over the theme" "#102030" "$(pixel 1020 750)"
xdotool key Escape
wait $P
waitclosed
./dwm-msg launcher --height 40 -nb '#445566' >/dev/null 2>&1 </dev/null &
P=$!
waitopen
check "flags win over the file" "341 728 683 40" "$(strip)"
check "-nb sets the background" "#445566" "$(pixel 1020 735)"
xdotool key Escape
wait $P
waitclosed
printf '[bar]\nheigth = 3\n' >"$XDG_CONFIG_HOME/launcher-rs/config.toml"
R=$(msg launcher 2>&1); RC=$?
check "unknown key exits 2" 2 "$RC"
has "unknown key named" "unknown field \`heigth\`" "$R"
# Mod+d with a broken file still opens, with the defaults
xdotool key super+d
waitopen
check "Mod+d opens despite a broken file" "0 0 1366 18" "$(strip)"
xdotool key super+d
waitclosed
check "Mod+d again closes it" "" "$(strip)"
has "the broken file is logged" "unknown field" "$(cat /tmp/dwm.log)"
printf '[style]\ntheme = "nord"\n' >"$XDG_CONFIG_HOME/launcher-rs/config.toml"
xdotool key super+d
waitopen
check "theme from the file" "#2E3440" "$(pixel 1360 5)"
xdotool key Escape
waitclosed
check "Escape closes the Mod+d strip" "" "$(strip)"
rm -f "$XDG_CONFIG_HOME/launcher-rs/config.toml"

# 9. the selection's outline and the matched characters take the task's colour
dmopen() {
	printf 'alpha\nbeta\ngamma\n' | ./dwm-msg launcher -d --height 30 "$@" >/dev/null 2>&1 &
	P=$!
	waitopen
}
dmopen
check "default task colour: orange outline" yes \
	"$([ "$(count '#FF8C00' 0 2 1366 1)" -gt 20 ] && echo yes || echo no)"
xdotool key Escape
wait $P
waitclosed
msg taskcolor '#00ff00' >/dev/null
dmopen
check "green task: green outline" yes \
	"$([ "$(count '#00FF00' 0 2 1366 1)" -gt 20 ] && echo yes || echo no)"
check "green task: no orange" 0 "$(count '#FF8C00' 0 0 1366 30)"
# inside the outline: only the matched characters can be green
G0=$(count '#00FF00' 0 4 1366 22)
xdotool type --delay 30 "alp"
G1=$(count '#00FF00' 0 4 1366 22)
check "matched characters in the task colour" yes \
	"$([ "$G1" -gt "$G0" ] && echo yes || echo no)"
msg taskcolor '#0000ff' >/dev/null
check "a new task colour while open" yes \
	"$([ "$(count '#0000FF' 0 2 1366 1)" -gt 20 ] && echo yes || echo no)"
xdotool key Escape
wait $P
waitclosed
printf '[style]\nselection_border = "#ff0000"\n' >"$XDG_CONFIG_HOME/launcher-rs/config.toml"
dmopen
check "selection_border set in the file wins" yes \
	"$([ "$(count '#FF0000' 0 2 1366 1)" -gt 20 ] && echo yes || echo no)"
xdotool key Escape
wait $P
waitclosed
rm -f "$XDG_CONFIG_HOME/launcher-rs/config.toml"
msg taskcolor '' >/dev/null

# 10. one strip at a time, a client that goes away, other popups
dmopen
R=$(msg launcher --print 2>&1); RC=$?
check "a second launcher: exit 2" 2 "$RC"
has "a second launcher: already open" "already open" "$R"
kill $P
wait $P 2>/dev/null
waitclosed
check "the strip closes when its client goes" "" "$(strip)"
dmopen
msg overview >/dev/null
wait $P
RC=$?
check "the overview cancels it" 1 "$RC"
check "strip closed for the overview" "" "$(strip)"
xdotool key Escape
sleep 0.3
check "no temporary files left" "" "$(ls "$XDG_RUNTIME_DIR" | grep dwm-launcher || true)"
check "dwm alive" yes "$(kill -0 $DWM_PID 2>/dev/null && echo yes || echo no)"

import -window root /out/launcher-end.png 2>/dev/null || true
echo "fails: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
