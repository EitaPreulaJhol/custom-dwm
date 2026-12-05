/* See LICENSE file for copyright and license details.
 *
 * libFuzzer harnesses for the parsers that read what other programs or
 * files give dwm. dwm is one translation unit with static functions, so
 * this file includes it (its main renamed) and calls them directly; one
 * binary per target, chosen with -DFUZZ_<TARGET> (see `make fuzz`):
 *
 *	desktop   a .desktop file (lnparsedesktop), then its Exec expanded
 *	          into a command line (lnbuildexec)
 *	toml      the launcher-rs config file (lnloadtoml)
 *	flags     dwm-msg launcher flags, one per line (lnflags)
 *	rule      a run-time rule (ruleparse, then ruleformat)
 *	tree      _DWM_TREE nodes, as read back at a restart (treeparse)
 *	kbd       an XKB symbols name and group (kblayout)
 *	trunc     a title cut to a number of characters (truncatechars)
 *
 * None of them talks to the X server: dpy stays NULL. */

#define main dwm_main
#include "../dwm.c"
#undef main

#include <stdint.h>

/* A file with the input, for the parsers that read one. */
static const char *
fuzzfile(const uint8_t *data, size_t size)
{
	static char path[64];
	static int fd = -1;

	if (fd < 0) {
		snprintf(path, sizeof path, "/tmp/dwm-fuzz-%d", (int)getpid());
		if ((fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0600)) < 0)
			abort();
	}
	if (ftruncate(fd, 0) < 0 || pwrite(fd, data, size, 0) != (ssize_t)size)
		abort();
	return path;
}

/* The input as a string. */
static char *
fuzzstr(const uint8_t *data, size_t size)
{
	char *s = malloc(size + 1);

	if (!s)
		abort();
	memcpy(s, data, size);
	s[size] = '\0';
	return s;
}

int
LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
#if defined(FUZZ_DESKTOP)
	static char *desk[] = { "dwm", "GNOME" };
	LnTry *tries = NULL;
	LnEntry e;
	char *search = NULL, **argv;
	const char *err = NULL;
	int ntries = 0, i;

	if (size > 1 << 16)
		return 0;
	memset(&e, 0, sizeof e);
	if (lnparsedesktop(fuzzfile(data, size), "fuzz.desktop", desk, 2,
		&tries, &ntries, &e, &search)) {
		if ((argv = lnbuildexec(&e, &err)))
			lnfreev(argv);
		free(e.id);
		free(e.source);
		free(e.name);
		free(e.exec);
		free(e.icon);
		free(e.path);
		free(search);
	}
	for (i = 0; i < ntries; i++)
		free(tries[i].name);
	free(tries);
#elif defined(FUZZ_TOML)
	LnConf c;

	if (size > 1 << 16)
		return 0;
	lndefaults(&c);
	lnloadtoml(&c, fuzzfile(data, size));
#elif defined(FUZZ_FLAGS)
	LnConf c;
	LnFlags fl;
	char *s = fuzzstr(data, size), *p, *argv[64];
	int argc = 0;

	for (p = s; argc < 64; ) {
		argv[argc++] = p;
		if (!(p = strchr(p, '\n')))
			break;
		*p++ = '\0';
	}
	lndefaults(&c);
	memset(&fl, 0, sizeof fl);
	if (!lnflags(&c, &fl, argv, argc, 0))
		lnflags(&c, &fl, argv, argc, 1);
	free(s);
#elif defined(FUZZ_RULE)
	DynRule r;
	Str b = { 0 };
	char *s = fuzzstr(data, size);

	memset(&r, 0, sizeof r);
	if (!ruleparse(s, &r))
		ruleformat(&b, &r);
	free(b.s);
	free(s);
#elif defined(FUZZ_TREE)
	unsigned long n = size / sizeof(long), k = 0;
	long *v = malloc(n * sizeof *v + 1), left = (long)(n / TREENODE);
	Node *t;

	memcpy(v, data, n * sizeof *v);
	if ((t = treeparse(v, n, &k, &left, 0)))
		nodefree(t);
	free(v);
#elif defined(FUZZ_KBD)
	char out[32], *s;

	if (!size)
		return 0;
	s = fuzzstr(data + 1, size - 1);
	kblayout(s, data[0] % 8, out, sizeof out);
	if (strlen(out) >= sizeof out)
		abort();
	free(s);
#elif defined(FUZZ_TRUNC)
	char dst[64], *s;

	if (size < 2)
		return 0;
	s = fuzzstr(data + 2, size - 2);
	truncatechars(s, dst, 1 + data[0] % sizeof dst, data[1] % 80);
	if (strlen(dst) >= sizeof dst)
		abort();
	free(s);
#else
#error "define one FUZZ_<TARGET>"
#endif
	return 0;
}
