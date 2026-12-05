#!/bin/sh
# Source audit: no network/telemetry primitives, no unexpected command
# executors, no URLs, no zero-width/bidi characters and no tracked binaries.
# It complements the Docker tests; these are heuristics, not a proof.
# Run from the repository root (the CI checkout); exits non-zero on failure.
set -u

cd "$(dirname "$0")/.." || exit 1

OUT=/tmp/audit.txt
: >"$OUT"
FAILS=0
pass() { echo "PASS $*" >>"$OUT"; }
fail() { echo "FAIL $*" >>"$OUT"; FAILS=$((FAILS + 1)); }

SRC="dwm.c bar.c mouse.c outline.c state.c tree.c deco.c treeresize.c swallow.c dock.c tasks.c overview.c colorpick.c floatcont.c sync.c ipc.c layouts.c alttab.c comp.c launcher.c menu.c search.c status.c icontheme.c drw.c util.c dwm-msg.c transient.c config.h"
SCRIPTS=$(find test integration -type f -name '*.sh' ! -name audit.sh)
SCRIPTS="$SCRIPTS .github/workflows/tests.yml"

nomatch() { # name regex files...
	if grep -nE "$2" $3 2>/dev/null; then
		fail "$1"
	else
		pass "$1"
	fi
}

# 1. No internet/DNS/library entry points in the code that runs as the WM.
nomatch "no internet/DNS APIs in the WM sources" \
	'\b(AF_INET6?|getaddrinfo|gethostby|inet_(addr|ntoa|pton)|res_query|SSL_)\b' \
	"$SRC"

# 2. Every socket is a Unix domain socket (the local IPC).
if grep -nE '\bsocket\(' *.c 2>/dev/null | grep -v 'AF_UNIX'; then
	fail "only AF_UNIX sockets"
else
	pass "only AF_UNIX sockets"
fi

# 3. No system()/popen()/dlopen()/ptrace() in the WM sources.
nomatch "no system()/popen()/dlopen()/ptrace()" \
	'\b(system|popen|dlopen|ptrace)\s*\(' "$SRC"

# 4. exec* only in dwm.c (spawn and restart); ipc.c reaches it through spawn().
if grep -nE '\bexec[lv]p?\s*\(' *.c 2>/dev/null | grep -v '^dwm\.c:'; then
	fail "exec* only in dwm.c"
else
	pass "exec* only in dwm.c"
fi

# 5. The only /bin/sh users are config.h (SHCMD/calendar) and ipc.c (exec).
if grep -nE '"/bin/sh"' $SRC 2>/dev/null | grep -vE '^(config\.h|ipc\.c):'; then
	fail "unexpected /bin/sh in the WM sources"
else
	pass "only the documented /bin/sh commands"
fi

# 6. No URLs in the WM sources, build files or CI.
nomatch "no URLs in the WM sources/CI" 'https?://' \
	"$SRC Makefile config.mk .github/workflows/tests.yml"

# 7. No downloaders or network clients in the test scripts or CI.
nomatch "no curl/wget/netcat/socat in tests/CI" \
	'\b(curl|wget|netcat|ncat|socat)\b' "$SCRIPTS"

# 8. No pull_request_target (it runs with the base repository's secrets).
nomatch "no pull_request_target in CI" 'pull_request_target' \
	".github/workflows/tests.yml"

# 9. No zero-width or bidi controls in source, tests or docs.
FILES=$(find . -path ./.git -prune -o -type f \
	\( -name '*.c' -o -name '*.h' -o -name '*.sh' -o -name '*.md' \
	-o -name '*.yml' \) -print)
if LC_ALL=C.UTF-8 grep -nP '[\x{200B}-\x{200F}\x{202A}-\x{202E}\x{2060}\x{FEFF}]' $FILES 2>/dev/null; then
	fail "no zero-width/bidi characters"
else
	pass "no zero-width/bidi characters"
fi

# 10. No binary files tracked in Git (source-driven builds only).
BIN=0
for f in $(git ls-files); do
	case "$(file -b --mime-type "$f")" in
	text/*|inode/x-empty) ;;
	*) fail "tracked binary: $f"; BIN=1 ;;
	esac
done
[ "$BIN" -eq 0 ] && pass "no tracked binary files"

echo "failures: $FAILS" >>"$OUT"
cat "$OUT"
[ "$FAILS" -eq 0 ]
