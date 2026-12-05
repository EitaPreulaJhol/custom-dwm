/* See LICENSE file for copyright and license details.
 *
 * Status blocks, included by dwm.c (like ipc.c).
 *
 * statusblocks[] in config.h puts blocks left of the status text (the
 * clock that dwm-clock sets with xsetroot): each one is built in (battery:
 * read from /sys, no process; keyboard: the XKB layout in use, refreshed
 * when it changes) or the first line a command prints, refreshed
 * every `interval` seconds. Commands run in the
 * background: run() waits for their output with the X connection, so a
 * slow one never holds the bar up. A click on a block runs its click
 * command with $BUTTON set (1 left, 2 middle, 3 right, 4 and 5 the wheel)
 * and refreshes the block shortly after; `dwm-msg block refresh NAME`
 * refreshes one at once (after a volume key, say). An empty block is not
 * drawn. */

#define BLOCKTEXT 96
#define BLOCKKILL 10000 /* ms a block command may run before it is killed */

typedef struct {
	char text[BLOCKTEXT];  /* shown */
	char buf[BLOCKTEXT];   /* output read so far */
	size_t len;
	double due;            /* nowms() of the next refresh, 0: now */
	double started;        /* nowms() its command started */
	int fd;                /* its command's output, -1 when not running */
	pid_t pid;
} BlockState;

static BlockState blockstate[MAXBLOCKS];
static int xkbevent = -1; /* XKB event base, -1: no XKB */

static int
nblocks(void)
{
	return MIN((int)LENGTH(statusblocks), MAXBLOCKS);
}

/* Set block i's text (first line, control characters dropped); the bar
 * is redrawn when it changed. */
static void
blockset(int i, const char *s)
{
	char t[BLOCKTEXT];
	size_t k = 0;

	for (; *s && *s != '\n' && k + 1 < sizeof t; s++)
		if ((unsigned char)*s >= 0x20 && *s != 0x7f)
			t[k++] = *s;
	while (k && t[k - 1] == ' ')
		k--;
	t[k] = '\0';
	if (!strcmp(t, blockstate[i].text))
		return;
	memcpy(blockstate[i].text, t, k + 1);
	drawbarlater(selmon);
}

/* The first line of a small file into buf, "" when it cannot be read. */
static int
readline(const char *path, char *buf, size_t size)
{
	FILE *f;
	char *nl;

	buf[0] = '\0';
	if (!(f = fopen(path, "r")))
		return 0;
	if (!fgets(buf, (int)size, f))
		buf[0] = '\0';
	fclose(f);
	if ((nl = strchr(buf, '\n')))
		*nl = '\0';
	return buf[0] != '\0';
}

/* Built in: the charge of the batteries (BAT* in blockpowerdir), "+" when
 * charging; nothing without a battery. */
static void
blockbattery(char *out, size_t size)
{
	DIR *d;
	struct dirent *e;
	char path[PATH_MAX], v[64];
	int n = 0, sum = 0, charging = 0;

	out[0] = '\0';
	if (!(d = opendir(blockpowerdir)))
		return;
	while ((e = readdir(d))) {
		if (strncmp(e->d_name, "BAT", 3))
			continue;
		snprintf(path, sizeof path, "%s/%s/capacity", blockpowerdir, e->d_name);
		if (!readline(path, v, sizeof v))
			continue;
		sum += atoi(v);
		n++;
		snprintf(path, sizeof path, "%s/%s/status", blockpowerdir, e->d_name);
		if (readline(path, v, sizeof v) && !strcmp(v, "Charging"))
			charging = 1;
	}
	closedir(d);
	if (n)
		snprintf(out, size, "BAT %d%%%s", sum / n, charging ? "+" : "");
}

/* Is a part of the XKB symbols name (its file, before any "(variant)")
 * an option rather than a layout? */
static int
kbnotlayout(const char *s, size_t n)
{
	static const char *const opts[] = {
		"pc", "inet", "group", "compose", "ctrl", "altwin", "capslock",
		"caps", "terminate", "level3", "level5", "lv3", "lv5", "keypad",
		"kpdl", "nbsp", "srvr_ctrl", "shift", "eurosign", "rupeesign",
		"japan", "korean", "evdev", "mod_led", "typo", "numpad", "esperanto",
	};
	size_t i;

	for (i = 0; i < LENGTH(opts); i++)
		if (strlen(opts[i]) == n && !strncmp(opts[i], s, n))
			return 1;
	return 0;
}

/* The group (1 based) of a layout part of the XKB symbols name, ":N"
 * after its name and variant, 1 without; 0 when it is no layout. p..e is
 * the part, n the length of its name. */
static long
kbgroupof(const char *p, const char *e, size_t n)
{
	const char *v;
	char *end;
	long g;

	if (!n || kbnotlayout(p, n))
		return 0;
	if (!(v = memchr(p, ':', (size_t)(e - p))))
		return 1;
	g = strtol(v + 1, &end, 10);
	return end == v + 1 || g < 1 || g > 4 ? 0 : g; /* XKB has 4 groups */
}

/* The short name of the layout of XKB group `group` (0 based) in the
 * symbols name of a keymap, "pc+us+br(abnt2):2+inet(evdev)" (group 0: us,
 * 1: br), uppercased into out; "" when it has none. A group past the last
 * layout wraps around, as XKB does with the keys (a locked group 1 kept
 * after setxkbmap loads a single layout is that layout). */
static void
kblayout(const char *sym, int group, char *out, size_t size)
{
	const char *p, *e;
	size_t n, i;
	long g, ngroups = 0;

	if (!size)
		return;
	out[0] = '\0';
	if (!sym || group < 0)
		return;
	for (p = sym; *p; p = *e ? e + 1 : e) {
		e = p + strcspn(p, "+|");
		ngroups = MAX(ngroups, kbgroupof(p, e, strcspn(p, "(:+|")));
	}
	if (!ngroups)
		return;
	group = (int)(group % ngroups);
	for (p = sym; *p; p = *e ? e + 1 : e) {
		e = p + strcspn(p, "+|");
		n = strcspn(p, "(:+|");
		if ((g = kbgroupof(p, e, n)) != group + 1)
			continue;
		if (n >= size)
			n = size - 1;
		for (i = 0; i < n; i++)
			out[i] = (char)toupper((unsigned char)p[i]);
		out[n] = '\0';
		return;
	}
}

/* Built in: the keyboard layout in use (the XKB group's layout, "US",
 * "BR"); nothing without XKB. Refreshed when the layout changes. */
static void
blockkeyboard(char *out, size_t size)
{
	XkbStateRec st;
	XkbDescPtr kb;
	char *sym;

	out[0] = '\0';
	if (xkbevent < 0 || XkbGetState(dpy, XkbUseCoreKbd, &st) != Success)
		return;
	if (!(kb = XkbAllocKeyboard()))
		return;
	if (XkbGetNames(dpy, XkbSymbolsNameMask, kb) == Success
	&& kb->names && kb->names->symbols
	&& (sym = XGetAtomName(dpy, kb->names->symbols))) {
		kblayout(sym, st.group, out, size);
		XFree(sym);
	}
	XkbFreeKeyboard(kb, 0, True);
}

/* Listen to XKB for layout changes: a group switch, or a new keymap
 * (setxkbmap). */
static void
blockxkbsetup(void)
{
	int op, err, maj = XkbMajorVersion, min = XkbMinorVersion;
	unsigned long names = XkbNewKeyboardNotifyMask | XkbNamesNotifyMask;

	if (!XkbQueryExtension(dpy, &op, &xkbevent, &err, &maj, &min)) {
		xkbevent = -1;
		return;
	}
	XkbSelectEvents(dpy, XkbUseCoreKbd, names, names);
	XkbSelectEventDetails(dpy, XkbUseCoreKbd, XkbStateNotify,
		XkbGroupStateMask, XkbGroupStateMask);
}

/* An XKB event refreshes the keyboard blocks; 1 when ev was one. */
int
blockxkb(XEvent *ev)
{
	int i;

	if (xkbevent < 0 || ev->type != xkbevent)
		return 0;
	for (i = 0; i < nblocks(); i++)
		if (statusblocks[i].func == blockkeyboard)
			blockstate[i].due = 0;
	return 1;
}

/* Stop block i's command (it ran too long, or dwm is going). */
static void
blockstop(int i)
{
	BlockState *b = &blockstate[i];

	if (b->fd < 0)
		return;
	close(b->fd);
	b->fd = -1;
	if (b->pid > 0)
		kill(b->pid, SIGKILL);
	b->pid = 0;
}

/* Refresh block i: a built-in one at once, a command one starts. */
static void
blockrun(int i)
{
	const StatusBlock *sb = &statusblocks[i];
	BlockState *b = &blockstate[i];
	char text[BLOCKTEXT];
	double now = nowms();

	b->due = sb->interval > 0 ? now + sb->interval * 1000.0 : -1;
	if (sb->func) {
		sb->func(text, sizeof text);
		blockset(i, text);
		return;
	}
	if (!sb->cmd || b->fd >= 0)
		return; /* still running: its output comes */
	b->len = 0;
	if ((b->pid = spawnpipe((char *const *)sb->cmd, NULL, &b->fd)) <= 0) {
		b->fd = -1;
		b->pid = 0;
		return;
	}
	b->started = now;
}

void
blocksetup(void)
{
	int i;

	for (i = 0; i < MAXBLOCKS; i++) {
		blockstate[i].fd = -1;
		blockstate[i].due = 0;
	}
	blockxkbsetup();
}

void
blockcleanup(void)
{
	int i;

	for (i = 0; i < MAXBLOCKS; i++)
		blockstop(i);
}

/* The running commands' outputs into fds; the highest fd. */
int
blockfds(fd_set *fds, int maxfd)
{
	int i;

	for (i = 0; i < nblocks(); i++)
		if (blockstate[i].fd >= 0) {
			FD_SET(blockstate[i].fd, fds);
			maxfd = MAX(maxfd, blockstate[i].fd);
		}
	return maxfd;
}

/* Milliseconds until a block is due (or a command overruns), -1: none. */
int
blocktimeout(void)
{
	double now = nowms(), t, best = -1;
	int i;

	for (i = 0; i < nblocks(); i++) {
		if (blockstate[i].fd >= 0)
			t = blockstate[i].started + BLOCKKILL;
		else if (blockstate[i].due >= 0)
			t = blockstate[i].due;
		else
			continue;
		if (best < 0 || t < best)
			best = t;
	}
	if (best < 0)
		return -1;
	return best <= now ? 0 : (int)(best - now) + 1;
}

/* Read what the commands printed (a block shows its first line once its
 * command ends), stop the ones that ran too long, start those due. */
void
blockhandle(fd_set *fds)
{
	BlockState *b;
	double now = nowms();
	ssize_t r;
	char tmp[256];
	int i;

	for (i = 0; i < nblocks(); i++) {
		b = &blockstate[i];
		if (b->fd >= 0 && fds && FD_ISSET(b->fd, fds)) {
			while ((r = read(b->fd, tmp, sizeof tmp)) > 0) {
				size_t k = MIN((size_t)r, sizeof b->buf - 1 - b->len);

				memcpy(b->buf + b->len, tmp, k);
				b->len += k;
			}
			if (r == 0 || (r < 0 && errno != EAGAIN && errno != EINTR)) {
				close(b->fd);
				b->fd = -1;
				b->pid = 0;
				b->buf[b->len] = '\0';
				blockset(i, b->buf);
			}
		}
		if (b->fd >= 0 && now - b->started > BLOCKKILL)
			blockstop(i);
		if (b->fd < 0 && b->due >= 0 && b->due <= now)
			blockrun(i);
	}
}

/* Draw the blocks with text on m's bar, right-aligned to `right`, each one
 * followed by a separator; their places go to m->blockx for barclick().
 * The left edge of the first one. */
int
drawblocks(Monitor *m, int right)
{
	char text[BLOCKTEXT + 4];
	int i, k, n = 0, x = right, w[MAXBLOCKS], sepw = textwidth("|") + 12;

	m->blockn = 0;
	for (i = 0; i < nblocks(); i++)
		if (blockstate[i].text[0]) {
			snprintf(text, sizeof text, " %.*s ", BLOCKTEXT - 1, blockstate[i].text);
			w[i] = textwidth(text);
			x -= w[i] + sepw;
			n++;
		}
	if (!n)
		return right;
	x = MAX(x, 0);
	for (i = 0, k = 0; i < nblocks(); i++) {
		if (!blockstate[i].text[0])
			continue;
		m->blockx[k] = x;
		m->blockidx[k++] = i;
		snprintf(text, sizeof text, " %.*s ", BLOCKTEXT - 1, blockstate[i].text);
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_text(drw, x, 0, w[i], bh, 0, text, 0);
		x = drawseparator(x + w[i]);
	}
	m->blockx[k] = x;
	m->blockn = k;
	return m->blockx[0];
}

/* Button `button` on block i: its click command, with $BUTTON, then a
 * refresh once that had a moment to act. */
static void
blockclicked(int i, unsigned int button)
{
	const StatusBlock *sb;
	char b[4];

	if (i < 0 || i >= nblocks())
		return;
	sb = &statusblocks[i];
	if (!sb->click)
		return;
	snprintf(b, sizeof b, "%u", button);
	spawnpipe((char *const *)sb->click, b, NULL);
	blockstate[i].due = nowms() + 150;
}

/* IPC "block refresh NAME|all". */
const char *
blockrefresh(const char *name)
{
	int i, found = 0;

	for (i = 0; i < nblocks(); i++)
		if (!strcmp(name, "all") || !strcmp(name, statusblocks[i].name)) {
			blockstate[i].due = 0;
			found = 1;
		}
	return found ? NULL : "no such block";
}

/* IPC get_blocks: [{"name":..,"text":..,"x":..,"width":..}, ...], x and
 * width on the focused monitor's bar (-1 and 0 when not drawn). */
static void
blocksjson(Str *b)
{
	int i, k, x, w;

	sputs(b, "[");
	for (i = 0; i < nblocks(); i++) {
		x = -1;
		w = 0;
		for (k = 0; k < selmon->blockn; k++)
			if (selmon->blockidx[k] == i) {
				x = selmon->barwx + selmon->blockx[k];
				w = selmon->blockx[k + 1] - selmon->blockx[k];
			}
		sputs(b, i ? ",{\"name\":" : "{\"name\":");
		sjson(b, statusblocks[i].name);
		sputs(b, ",\"text\":");
		sjson(b, blockstate[i].text);
		sprintfs(b, ",\"x\":%d,\"width\":%d}", x, w);
	}
	sputs(b, "]");
}
