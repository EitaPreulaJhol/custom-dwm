/* See LICENSE file for copyright and license details.
 *
 * Text measuring, window icons, the bar and its taskbar (drawing,
 * clicks and dragging entries onto tags and tasks),
 * included by dwm.c (like ipc.c). */

/* Widths of the strings measured on every bar redraw (tag and task labels,
 * spaces, separators, titles), per fontset: Xft measures glyph by glyph
 * and drawbar() asks for the same strings again and again. Direct mapped
 * by hash; longer strings are measured each time. */
#define TWSLOTS 256
#define TWLEN   48
static struct {
	const Fnt *fonts;
	unsigned int hash;
	int w;
	char s[TWLEN];
} twcache[TWSLOTS];

static int
textwidth(const char *s)
{
	unsigned int h = 2166136261u;
	const char *p;
	int w, i;

	if (!s || !*s)
		return 0;
	for (p = s; *p; p++)
		h = (h ^ (unsigned char)*p) * 16777619u; /* FNV-1a */
	if (p - s >= TWLEN)
		return drw_fontset_getwidth(drw, s);
	i = h % TWSLOTS;
	if (twcache[i].fonts == drw->fonts && twcache[i].hash == h
	&& !strcmp(twcache[i].s, s))
		return twcache[i].w;
	w = drw_fontset_getwidth(drw, s);
	twcache[i].fonts = drw->fonts;
	twcache[i].hash = h;
	twcache[i].w = w;
	memcpy(twcache[i].s, s, p - s + 1);
	return w;
}

/* Length of the UTF-8 character at s: 1 for an invalid or cut sequence,
 * whose continuation bytes are only read while they are there (a cut one
 * ends at the NUL). */
static size_t
utf8charlen(const unsigned char *s)
{
	size_t l, i;

	if (s[0] < 0x80)
		return 1;
	if ((s[0] & 0xE0) == 0xC0)
		l = 2;
	else if ((s[0] & 0xF0) == 0xE0)
		l = 3;
	else if ((s[0] & 0xF8) == 0xF0)
		l = 4;
	else
		return 1;
	for (i = 1; i < l; i++)
		if ((s[i] & 0xC0) != 0x80)
			return 1;
	return l;
}

/* Character-count truncation, exactly like taskbar.py's truncate(). */
void
truncatechars(const char *src, char *dst, size_t dstsz, int maxchars)
{
	static const char ellipsis[] = "\xe2\x80\xa6";
	size_t i = 0;
	int n = 0;

	if (!dstsz)
		return;
	/* maxchars counts the ellipsis too, like polybar's truncate(). */
	if (maxchars > 0)
		maxchars--;
	while (src[i] && n < maxchars) {
		size_t l = utf8charlen((const unsigned char *)src + i);
		if (i + l > dstsz - 1)
			break;
		i += l;
		n++;
	}
	if (!src[i]) {
		snprintf(dst, dstsz, "%s", src);
		return;
	}
	if (dstsz < sizeof ellipsis) { /* no room even for the ellipsis */
		dst[0] = '\0';
		return;
	}
	if (i + strlen(ellipsis) > dstsz - 1) {
		i = dstsz - strlen(ellipsis) - 1;
		/* not in the middle of a character */
		while (i > 0 && ((unsigned char)src[i] & 0xC0) == 0x80)
			i--;
	}
	memcpy(dst, src, i);
	memcpy(dst + i, ellipsis, sizeof ellipsis);
}

/* Pixel-width truncation, like taskbar.py's truncate_px(). The prefix
 * width grows with its length, so the longest prefix that fits next to the
 * ellipsis is found by a binary search over the UTF-8 character boundaries
 * (O(log n) text measurements instead of one per character). */
void
truncatepx(const char *src, char *dst, size_t dstsz, int maxpx)
{
	static const char ellipsis[] = "\xe2\x80\xa6";
	char candidate[320];
	size_t bounds[320], nb = 0, i = 0, best = 0;
	int lo, hi, mid, ellw;

	if (!dstsz)
		return;
	if (maxpx <= 0 || textwidth(src) <= maxpx) {
		snprintf(dst, dstsz, "%s", src);
		return;
	}
	ellw = textwidth(ellipsis);
	while (src[i] && nb < LENGTH(bounds)) {
		size_t l = utf8charlen((const unsigned char *)src + i);
		if (i + l >= sizeof candidate)
			break;
		i += l;
		bounds[nb++] = i;
	}
	lo = 0;
	hi = (int)nb - 1;
	while (lo <= hi) {
		mid = (lo + hi) / 2;
		memcpy(candidate, src, bounds[mid]);
		candidate[bounds[mid]] = '\0';
		/* not textwidth(): the prefixes would only evict its entries */
		if ((int)drw_fontset_getwidth(drw, candidate) + ellw <= maxpx) {
			best = bounds[mid];
			lo = mid + 1;
		} else
			hi = mid - 1;
	}
	if (!best || best + strlen(ellipsis) > dstsz - 1) {
		dst[0] = '\0';
		return;
	}
	memcpy(dst, src, best);
	memcpy(dst + best, ellipsis, sizeof ellipsis);
}

static void
freeicon(Client *c)
{
	free(c->icon);
	c->icon = NULL;
	c->taskcap = -1;
}

/* Box-filter the chosen _NET_WM_ICON source down/up to 16x16 and
 * premultiply it.  Premultiplied pixels composite over the scheme
 * background without dark fringes on transparent icon corners. */
static void
scaleicon(const unsigned long *src, int srcw, int srch, uint32_t *dst)
{
	unsigned long p;
	unsigned long long sa, sr, sg, sb;
	unsigned int a, r, g, b, count;
	int x, y, sx, sy, x0, x1, y0, y1;

	if (srcw == ICONSIZE && srch == ICONSIZE) {
		for (y = 0; y < ICONSIZE; y++) {
			for (x = 0; x < ICONSIZE; x++) {
				p = src[y * srcw + x];
				a = (p >> 24) & 0xff;
				r = (p >> 16) & 0xff;
				g = (p >> 8) & 0xff;
				b = p & 0xff;
				dst[y * ICONSIZE + x] = (a << 24)
					| ((r * a / 255) << 16)
					| ((g * a / 255) << 8)
					| (b * a / 255);
			}
		}
		return;
	}
	for (y = 0; y < ICONSIZE; y++) {
		y0 = y * srch / ICONSIZE;
		y1 = (y + 1) * srch / ICONSIZE;
		if (y1 <= y0)
			y1 = y0 + 1;
		for (x = 0; x < ICONSIZE; x++) {
			x0 = x * srcw / ICONSIZE;
			x1 = (x + 1) * srcw / ICONSIZE;
			if (x1 <= x0)
				x1 = x0 + 1;
			sa = sr = sg = sb = 0;
			count = 0;
			for (sy = y0; sy < y1; sy++) {
				for (sx = x0; sx < x1; sx++) {
					p = src[sy * srcw + sx];
					a = (p >> 24) & 0xff;
					sa += a;
					sr += (unsigned long long)((p >> 16) & 0xff) * a;
					sg += (unsigned long long)((p >> 8) & 0xff) * a;
					sb += (unsigned long long)(p & 0xff) * a;
					count++;
				}
			}
			if (!count) {
				dst[y * ICONSIZE + x] = 0;
				continue;
			}
			a = sa / count;
			r = sr / ((unsigned long long)count * 255);
			g = sg / ((unsigned long long)count * 255);
			b = sb / ((unsigned long long)count * 255);
			dst[y * ICONSIZE + x] = (a << 24) | (r << 16) | (g << 8) | b;
		}
	}
}

static uint32_t *
readicon(Window w)
{
	Atom actual;
	int format, have = 0, bestgood = 0, bestw = 0, besth = 0;
	unsigned long i, n, after, best = 0, bestarea = 0, iw, ih, area;
	unsigned char *data = NULL;
	unsigned long *prop;
	uint32_t *icon;

	if (XGetWindowProperty(dpy, w, netatom[NetWmIcon], 0, 1 << 20,
			False, XA_CARDINAL, &actual, &format, &n, &after,
			&data) != Success)
		return NULL;
	if (!data || actual != XA_CARDINAL || format != 32 || after) {
		if (data)
			XFree(data);
		return NULL;
	}
	prop = (unsigned long *)data;
	for (i = 0; i + 2 <= n; ) {
		int good;

		iw = prop[i];
		ih = prop[i + 1];
		i += 2;
		if (!iw || !ih || iw > 512 || ih > 512)
			break;
		if (iw > (n - i) / ih)
			break;
		area = iw * ih;
		good = iw >= ICONSIZE && ih >= ICONSIZE;
		if (!have || (good && !bestgood)
		|| (good == bestgood && ((good && area < bestarea)
		|| (!good && area > bestarea)))) {
			best = i;
			bestw = iw;
			besth = ih;
			bestarea = area;
			bestgood = good;
			have = 1;
		}
		i += area;
	}
	if (!have) {
		XFree(data);
		return NULL;
	}
	icon = ecalloc(ICONSIZE * ICONSIZE, sizeof(uint32_t));
	scaleicon((const unsigned long *)(prop + best), bestw, besth, icon);
	XFree(data);
	return icon;
}

/* Theme icons by class/instance, looked up once per class: the lookup
 * touches the disk. A NULL icon is cached too. */
typedef struct ThemeIcon ThemeIcon;
struct ThemeIcon {
	char key[257];
	uint32_t *icon;
	ThemeIcon *next;
};
static ThemeIcon *themeicons;

static uint32_t *
themeicon(Client *c)
{
	ThemeIcon *t;
	unsigned long *argb;
	uint32_t *icon;
	char key[257];
	int w, h;

	if (!c->class[0] && !c->instance[0])
		return NULL;
	snprintf(key, sizeof key, "%s\n%s", c->class, c->instance);
	for (t = themeicons; t && strcmp(t->key, key); t = t->next);
	if (!t) {
		t = ecalloc(1, sizeof *t);
		snprintf(t->key, sizeof t->key, "%s", key);
		if ((argb = iconthemelookup(c->class, c->instance, &w, &h))) {
			t->icon = ecalloc(ICONSIZE * ICONSIZE, sizeof(uint32_t));
			scaleicon(argb, w, h, t->icon);
			free(argb);
		}
		t->next = themeicons;
		themeicons = t;
	}
	if (!t->icon)
		return NULL;
	icon = ecalloc(ICONSIZE * ICONSIZE, sizeof(uint32_t));
	memcpy(icon, t->icon, ICONSIZE * ICONSIZE * sizeof(uint32_t));
	return icon;
}

/* _NET_WM_ICON, or the icon theme's icon for the window class. */
static void
updateicon(Client *c)
{
	freeicon(c);
	if (!(c->icon = readicon(c->win)))
		c->icon = themeicon(c);
	c->taskcap = -1;
}


/* The selected cell's outline, barframe px thick, in the current scheme's
 * foreground (setaccent()). */
static void
drawbarframe(int x, int w)
{
	int t = MIN(barframe, MIN(w, bh) / 2);

	drw_rect(drw, x, 0, w, t, 1, 0);
	drw_rect(drw, x, bh - t, w, t, 1, 0);
	drw_rect(drw, x, 0, t, bh, 1, 0);
	drw_rect(drw, x + w - t, 0, t, bh, 1, 0);
}

/* Tag cell: " N" plus the occupied dot, with the orange frame when
 * selected (matches workspaces.py's styled()+framed() output). */
int
drawtag(Monitor *m, unsigned int i, int x, unsigned int occ, unsigned int urg)
{
	int selected = m->tagset[m->seltags] & (1 << i);
	int urgent = urg & (1 << i);
	int occupied = occ & (1 << i);
	int numw, dotw, w, tx;
	char num[32];

	snprintf(num, sizeof num, " %s", tags[i]);
	numw = textwidth(num);
	dotw = textwidth("\xc2\xb7");
	w = numw + dotw + (selected ? 2 * barframe : 0);

	if (selected) {
		drw_setscheme(drw, scheme[SchemeSel]);
		drw_rect(drw, x, 0, w, bh, 1, 1);
		tx = x + barframe;
	} else {
		tx = x;
		if (urgent) {
			drw_setscheme(drw, scheme[SchemeUrg]);
			drw_rect(drw, x, 0, w, bh, 1, 1);
		}
	}

	drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg
			: occupied ? SchemeTagOcc : SchemeTagEmpty]);
	drw_text(drw, tx, 0, numw, bh, 0, num, 0);

	if (occupied) {
		drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg : SchemeDot]);
		drw_text(drw, tx + numw, 0, dotw, bh, 0, "\xc2\xb7", 0);
	}

	if (selected) {
		setaccent(seltask);
		drawbarframe(x, w);
	}
	return w;
}

/* Task cell, left of the tags: same look as a tag cell, with the task's
 * label. occ[i] has bit 0 set when the task has windows, bit 1 when one of
 * them is urgent. The cell being renamed shows the edit buffer. */
int
drawtaskcell(Monitor *m, int i, int x, const unsigned int *occ)
{
	int editing = i == renaming && m == selmon;
	int selected = i == seltask || editing;
	int urgent = !editing && (occ[i] & 2);
	int occupied = !editing && (occ[i] & 1);
	int numw, dotw, w, tx;
	char label[TASKNAMELEN], text[TASKNAMELEN + 8];

	if (editing)
		snprintf(text, sizeof text, " %s_", promptbuf);
	else {
		truncatechars(tasknames[i], label, sizeof label, 16);
		snprintf(text, sizeof text, " %s", label);
	}
	numw = textwidth(text);
	dotw = textwidth("\xc2\xb7");
	w = numw + dotw + (selected ? 2 * barframe : 0);

	if (selected) {
		drw_setscheme(drw, scheme[SchemeSel]);
		drw_rect(drw, x, 0, w, bh, 1, 1);
		tx = x + barframe;
	} else {
		tx = x;
		if (urgent) {
			drw_setscheme(drw, scheme[SchemeUrg]);
			drw_rect(drw, x, 0, w, bh, 1, 1);
		}
	}

	drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg
			: occupied ? SchemeTagOcc : SchemeTagEmpty]);
	drw_text(drw, tx, 0, numw, bh, 0, text, 0);

	if (occupied) {
		drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg : SchemeDot]);
		drw_text(drw, tx + numw, 0, dotw, bh, 0, "\xc2\xb7", 0);
	}

	if (selected) {
		setaccent(i);
		drawbarframe(x, w);
	}
	return w;
}

int
drawmode(int x)
{
	const char *mode = wmmode == ModeResize ? " resize " : " move ";
	int w = textwidth(mode);

	drw_setscheme(drw, scheme[SchemeSel]);
	drw_text(drw, x, 0, w, bh, 0, mode, 0);
	return x + w;
}

int
drawseparator(int x)
{
	int w = textwidth("|");

	x += 6;
	drw_setscheme(drw, scheme[SchemeSeparator]);
	drw_text(drw, x, 0, w, bh, 0, "|", 0);
	return x + w + 6;
}

/* Title bar of one client, drawn into the shared drw buffer and copied to
 * the frame's title window. i3: icon + left-aligned title. */
void
drawtitle(Client *c, int focused)
{
	char raw[512], title[512];
	int th = c->th;
	int tw, pad = 8, avail, textw, iconx, textx;
	unsigned int seltitle = c->isurgent ? SchemeUrg : focused ? SchemeSel : SchemeNorm;

	if (!c->title || th <= 0)
		return;
	tw = c->w - 2 * c->bw;
	if (tw <= 0)
		return;

	/* icon (when present) + text, no empty slot */
	truncatechars(c->name, raw, sizeof raw, 64);
	iconx = pad;
	textx = pad + (c->icon ? ICONSIZE + icongap : 0);
	avail = tw - textx - pad;
	if (avail < 1)
		title[0] = '\0';
	else if (textwidth(raw) > avail)
		truncatepx(raw, title, sizeof title, avail);
	else
		snprintf(title, sizeof title, "%s", raw);

	drw_setscheme(drw, scheme[seltitle]);
	drw_rect(drw, 0, 0, tw, th, 1, 1);
	if (c->icon)
		drw_icon(drw, iconx, (th - ICONSIZE) / 2, c->icon,
			&scheme[seltitle][ColBg]);
	textw = textwidth(title);
	if (textw)
		drw_text(drw, textx, 0, textw, th, 0, title, 0);
	drw_map(drw, c->title, 0, 0, tw, th);
}

/* Redraw whatever shows c's title: its own title bar, or the title strip of
 * the stacked/tabbed container it is tiled in. */
static void
drawclienttitles(Client *c)
{
	Node *l;

	if (!c->mon)
		return;
	if (!showtitlebar) {
		/* only the focused window has a title, in its container's strip */
		if (c->mon->stripnode && leafof(c->mon->stripnode, c))
			drawdeco(c->mon->stripnode);
		return;
	}
	if (INTREE(c) && c->intab && (l = cleaf(c))
	&& l->parent)
		drawdeco(l->parent);
	else
		drawtitle(c, c == c->mon->sel);
}

/* Taskbar title of c for a pixel budget (0 = no cap), cached per client:
 * drawbar() runs on every focus or title change and the fitting search
 * below asks for the same widths again and again. */
static const char *
tasktitle(Client *c, int cap)
{
	char raw[320];

	if (c->taskcap != cap) {
		truncatechars(c->name, raw, sizeof raw, 28);
		if (cap > 0)
			truncatepx(raw, c->tasktitle, sizeof c->tasktitle, cap);
		else
			snprintf(c->tasktitle, sizeof c->tasktitle, "%s", raw);
		c->taskw = textwidth(" ") + (c->icon ? ICONSIZE + icongap : 0)
			+ textwidth(c->tasktitle) + textwidth(" ");
		c->taskcap = cap;
	}
	return c->tasktitle;
}

/* Width of one taskbar item; cap is the title's pixel budget (0 = no cap). */
int
taskwidth(Client *c, int cap)
{
	tasktitle(c, cap);
	/* barframe px focus frame on each side */
	return c->taskw + (c == c->mon->sel ? 2 * barframe : 0);
}

/* Title budget of an item exactly w px wide: the focus frame is always
 * reserved, so focusing an item never changes where its title is cut. */
static int
fixedtaskcap(Client *c, int w)
{
	int cap = w - 2 * barframe - 2 * textwidth(" ") - (c->icon ? ICONSIZE + icongap : 0);

	return cap > 1 ? cap : 1;
}

/* fixw > 0: the item is exactly fixw px wide (taskitemw), cap is ignored */
void
drawtask(Monitor *m, Client *c, int *x, int cap, int fixw)
{
	int focused = c == m->sel;
	int urgent = c->isurgent;
	int w, x0 = *x, tx;
	int seltask = urgent ? SchemeTaskUrg : focused ? SchemeTaskSel
		: c->minimized ? SchemeTagEmpty : SchemeTask; /* minimized: dimmed */
	const char *title;

	if (fixw > 0)
		cap = fixedtaskcap(c, fixw);
	title = tasktitle(c, cap);
	w = fixw > 0 ? fixw : taskwidth(c, cap);

	if (focused || urgent) {
		drw_setscheme(drw, scheme[seltask]);
		drw_rect(drw, x0, 0, w, bh, 1, 1);
	}

	tx = x0 + (focused ? barframe : 0);
	drw_setscheme(drw, scheme[seltask]);
	drw_text(drw, tx, 0, textwidth(" "), bh, 0, " ", 0);
	tx += textwidth(" ");
	if (c->icon) {
		drw_icon(drw, tx, (bh - ICONSIZE) / 2, c->icon,
			&scheme[seltask][ColBg]);
		tx += ICONSIZE + icongap;
	}
	drw_text(drw, tx, 0, textwidth(title), bh, 0, title, 0);
	tx += textwidth(title);
	drw_text(drw, tx, 0, textwidth(" "), bh, 0, " ", 0);

	if (focused) {
		setaccent(c->task);
		drawbarframe(x0, w);
	}
	*x = x0 + w;
}

void
drawtasks(Monitor *m, int x, int right)
{
	Client *c, **list;
	Node *t;
	int n = 0, shown, i, j, ntree, avail, total, sepw, cap = 0, hidden = 0, fixw = 0;
	int minpx = 56;

	m->taskn = 0;
	ensuremoncap(m);
	list = m->taskclients;
	/* Same order as on screen: the tiled windows as the container tree
	 * lays them out, then the rest (floating, other viewed tags) in
	 * client-list order. */
	for (t = TREE(m); t; t = nodewalk(t))
		if (t->leaf && (c = t->c) && c->mon == m && ONVIEW(c))
			list[n++] = c;
	ntree = n;
	for (c = m->clients; c; c = c->next) {
		if (!ONVIEW(c))
			continue;
		for (j = 0; j < ntree && list[j] != c; j++)
			;
		if (j == ntree)
			list[n++] = c;
	}
	if (!n)
		return;

	sepw = textwidth("  |  ");
	avail = right - x;
	if (avail <= 0)
		return;

	if (taskitemw > 0) {
		/* Fixed-width items: shrink them all evenly when they don't fit,
		 * and past the minimum drop items behind a +N chip. */
		int minw = minpx + 2 * barframe + 2 * textwidth(" ") + ICONSIZE + icongap;

		fixw = taskitemw;
		if (n * fixw + (n - 1) * sepw > avail)
			fixw = (avail - (n - 1) * sepw) / n;
		if (fixw < minw) {
			shown = n;
			while (shown > 0) {
				char chip[32];
				int t = shown * minw + (shown - 1) * sepw;
				if (shown < n) {
					snprintf(chip, sizeof chip, "+%d", n - shown);
					t += sepw + textwidth(chip);
				}
				if (t <= avail)
					break;
				shown--;
			}
			if (!shown)
				return;
			hidden = n - shown;
			n = shown;
			fixw = minw;
		}
		goto draw;
	}

	total = (n - 1) * sepw;
	for (i = 0; i < n; i++)
		total += taskwidth(list[i], 0);

	if (total > avail) {
		int lo = minpx, hi = 400, best = -1;

		while (lo <= hi) {
			int mid = (lo + hi) / 2, t = (n - 1) * sepw;
			for (i = 0; i < n; i++)
				t += taskwidth(list[i], mid);
			if (t <= avail) {
				best = mid;
				lo = mid + 1;
			} else
				hi = mid - 1;
		}
		if (best >= minpx)
			cap = best;
		else {
			/* Not even minimum titles fit: drop items and show a +N chip. */
			shown = n;
			while (shown > 0) {
				char chip[32];
				int t = (shown - 1) * sepw;
				for (i = 0; i < shown; i++)
					t += taskwidth(list[i], minpx);
				if (shown < n) {
					snprintf(chip, sizeof chip, "+%d", n - shown);
					t += sepw + textwidth(chip);
				}
				if (t <= avail)
					break;
				shown--;
			}
			if (!shown)
				return;
			hidden = n - shown;
			n = shown;
			cap = minpx;
		}
	}

draw:
	shown = n;
	for (i = 0; i < shown; i++) {
		m->taskx[i] = x;
		drawtask(m, list[i], &x, cap, fixw);
		m->taskn = i + 1;
		if (i + 1 < shown || hidden) {
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_text(drw, x, 0, sepw, bh, 0, "  |  ", 0);
			x += sepw;
		}
	}
	/* Right edge of the last task, used by buttonpress' hit test. */
	m->taskx[shown] = x;
	if (hidden) {
		char chip[32];
		snprintf(chip, sizeof chip, "+%d", hidden);
		drw_setscheme(drw, scheme[SchemeIcon]);
		drw_text(drw, x, 0, textwidth(chip), bh, 0, chip, 0);
	}
}

void
drawbar(Monitor *m)
{
	int x, tw = 0, traysw = 0, barw, right;
	unsigned int i, occ = 0, urg = 0, taskocc[MAXTASKS] = {0};
	Client *c;
	Monitor *om;

	m->bardirty = 0;
	if (!m->showbar)
		return;

	if (showsystray && systray && m == systraytomon(m) && !systrayonleft)
		traysw = getsystraywidth();
	resizebarwin(m);
	barw = m->ww - traysw;
	if (barw < 0)
		barw = 0;
	m->barw = barw;
	m->statusx = -1;

	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, barw, bh, 1, 1);

	/* a task is marked occupied/urgent from any monitor */
	for (om = mons; om; om = om->next)
		for (c = om->clients; c; c = c->next)
			if (c->task >= 0 && c->task < MAXTASKS)
				taskocc[c->task] |= c->isurgent ? 3 : 1;
	for (c = m->clients; c; c = c->next) {
		if (c->task != seltask)
			continue;
		/* A window on every tag (e.g. Chrome's screen-sharing indicator,
		 * which asks for _NET_WM_DESKTOP 0xFFFFFFFF) says nothing about
		 * which tags are in use: don't mark them all occupied. */
		if ((c->tags & TAGMASK) != TAGMASK)
			occ |= c->tags;
		if (c->isurgent)
			urg |= c->tags;
	}

	/* Status text (date), left of the systray, and the status blocks
	 * left of it, drawn first so tags can overdraw them, like stock dwm;
	 * the taskbar ends before them. */
	m->blockn = 0;
	right = barw;
	if (m == selmon) {
		tw = textwidth(stext);
		x = barw - tw - 4;
		if (x < 0)
			x = 0;
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_text(drw, x, 0, tw + 8, bh, 0, stext, 0);
		m->statusx = x;
		right = drawblocks(m, x);
		if (m->blockn)
			right -= 6;
	}

	x = 0;
	for (i = 0; i < (unsigned int)ntasks; i++) {
		m->taskcellx[i] = x;
		x += drawtaskcell(m, i, x, taskocc);
	}
	m->taskcellx[ntasks] = x;
	x = drawseparator(x);

	for (i = 0; i < LENGTH(tags); i++) {
		m->tagx[i] = x;
		x += drawtag(m, i, x, occ, urg);
	}
	m->tagx[LENGTH(tags)] = x;
	if (m == dropmon && (dropclick == ClkTaskCell || dropclick == ClkTagBar)) {
		int x0 = dropclick == ClkTaskCell ? m->taskcellx[dropidx] : m->tagx[dropidx];
		int x1 = dropclick == ClkTaskCell ? m->taskcellx[dropidx + 1] : m->tagx[dropidx + 1];

		setaccent(dropclick == ClkTaskCell ? dropidx : seltask);
		drw_rect(drw, x0, 0, x1 - x0, bh, 0, 0);
		drw_rect(drw, x0 + 1, 1, x1 - x0 - 2, bh - 2, 0, 0);
	}

	if (wmmode != ModeNormal)
		x = drawmode(x);
	x = drawseparator(x);

	drawtasks(m, x, right);

	drw_map(drw, m->barwin, 0, 0, barw, bh);
}

/* Redraw m's bar once the queued events are handled: a burst of title,
 * icon or status changes costs one redraw, not one per event. */
void
drawbarlater(Monitor *m)
{
	if (m)
		m->bardirty = 1;
}

void
drawbarsdirty(void)
{
	Monitor *m;

	for (m = mons; m; m = m->next)
		if (m->bardirty)
			drawbar(m);
}

void
drawbars(void)
{
	Monitor *m;

	for (m = mons; m; m = m->next)
		drawbar(m);
	ovdraw();
	/* the launcher's highlight follows the active task's colour */
	lntaskcolorchanged();
}

/* The client of taskbar entry i on selmon, if it is still there. */
static Client *
taskentry(int i)
{
	Client *c, *t;

	if (i < 0 || i >= selmon->taskn || !(c = selmon->taskclients[i]))
		return NULL;
	for (t = selmon->clients; t && t != c; t = t->next);
	return t && ONVIEW(c) ? c : NULL;
}

/* like a Windows taskbar: the focused window minimizes, a minimized one
 * comes back, any other one gets the focus */
static void
taskactivate(Client *c)
{
	if (c->minimized)
		setminimized(c, 0);
	else if (c == selmon->sel)
		setminimized(c, 1);
	else {
		focus(c);
		restack(selmon);
	}
}

static int buttonheld(void);

/* The events a taskbar drag handles; the rest wait in the queue, so the
 * dragged client cannot be unmanaged under it. */
static Bool
taskdragpred(Display *d, XEvent *ev, XPointer arg)
{
	(void)d;
	(void)arg;
	return ev->type == ButtonPress || ev->type == ButtonRelease
		|| ev->type == MotionNotify || ev->type == Expose
		|| ev->type == ConfigureRequest || ev->type == MapRequest
		|| compwants(ev);
}

/* The bar cell under the root position x,y: a task cell or a tag, with the
 * monitor whose bar it is in *mp; ClkRootWin for anything else. */
static int
dropat(int x, int y, Monitor **mp, int *idx)
{
	Monitor *m;
	Arg a = {0};
	unsigned int click, i;

	for (m = mons; m; m = m->next) {
		if (!m->showbar || x < m->barwx || x >= m->barwx + m->barww
		|| y < m->barwy || y >= m->barwy + bh)
			continue;
		click = barclick(m, x - m->barwx, &a);
		if (click == ClkTaskCell)
			*idx = a.i;
		else if (click == ClkTagBar)
			for (i = 0, *idx = 0; i < LENGTH(tags); i++)
				if (a.ui == 1u << i)
					*idx = (int)i;
		if (click == ClkTaskCell || click == ClkTagBar) {
			*mp = m;
			return click;
		}
	}
	*mp = NULL;
	return ClkRootWin;
}

/* Button1 on a taskbar entry. A click is taskactivate(); a drag carries the
 * window to the cell it is dropped on: a tag sends it to that workspace of
 * its task, a task cell to that task (same tags). The bar of another
 * monitor takes it to that monitor too. */
void
taskdrag(const Arg *arg)
{
	int x0, y0, x, y, dragging = 0, click, idx = 0, task;
	unsigned int tags;
	Client *c;
	Monitor *m, *om;
	XEvent ev;

	if (!(c = taskentry(arg->i)))
		return;
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[CurNormal]->cursor, CurrentTime) != GrabSuccess) {
		taskactivate(c);
		return;
	}
	if (!getrootptr(&x0, &y0) || !buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		taskactivate(c);
		return;
	}
	do {
		compifevent(&ev, taskdragpred);
		if (compdragevent(&ev, 0))
			continue;
		switch (ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			break;
		case MotionNotify:
			x = ev.xmotion.x_root;
			y = ev.xmotion.y_root;
			if (!dragging) {
				if (abs(x - x0) < 5 && abs(y - y0) < 5)
					break;
				dragging = 1;
				XChangeActivePointerGrab(dpy, MOUSEMASK,
					cursor[CurMove]->cursor, CurrentTime);
			}
			om = dropmon;
			click = dropat(x, y, &m, &idx);
			if (m != om || click != dropclick || idx != dropidx) {
				dropmon = m;
				dropclick = click;
				dropidx = idx;
				if (om && om != m)
					drawbar(om);
				if (m)
					drawbar(m);
			}
			break;
		}
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	om = dropmon;
	dropmon = NULL;
	dropclick = -1;
	if (om)
		drawbar(om);
	if (!dragging) {
		taskactivate(c);
		return;
	}
	click = dropat(ev.xbutton.x_root, ev.xbutton.y_root, &m, &idx);
	if (click == ClkRootWin)
		return;
	task = click == ClkTaskCell ? idx : c->task;
	tags = click == ClkTagBar ? 1u << idx : c->tags;
	if (m != c->mon)
		sendmon(c, m);
	if (task == c->task && tags == c->tags)
		return;
	c->task = task;
	c->tags = tags;
	focus(NULL);
	arrange(NULL);
}
