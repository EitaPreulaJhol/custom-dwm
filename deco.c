/* See LICENSE file for copyright and license details.
 *
 * Title strips of stacked and tabbed containers, and per-window title bars,
 * included by dwm.c (like ipc.c). */

/* showtitlebar 0: the stacked/tabbed container whose strip is shown on m,
 * the innermost one holding the focused window (none when m does not have
 * the focus or that window is not tiled, and never with notabstrip). */
static Node *
stripowner(Monitor *m)
{
	Client *c = m->sel;
	Node *p;

	if (showtitlebar || notabstrip || m != selmon || !c || !INTREE(c) || c->isfullscreen
	|| !ISVISIBLE(c))
		return NULL;
	for (p = cleaf(c); p && (p = p->parent); )
		if (p->layout == Stacked || p->layout == Tabbed)
			return p;
	return NULL;
}

/* Map (creating it if needed) and draw the title strip of n. */
static void
decoshow(Monitor *m, Node *n, int x, int y, int w, int h)
{
	XSetWindowAttributes wa;
	int moved = 0, oldh = n->decoh;

	n->decoh = h;
	if (h < 1)
		return; /* not shown: arrangemon() unmaps it */
	n->decogen = m->decogen;
	if (!n->deco) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		n->deco = XCreateWindow(dpy, root, x, y, w, h, 0,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWEventMask, &wa);
		XDefineCursor(dpy, n->deco, cursor[CurNormal]->cursor);
		XStoreName(dpy, n->deco, "dwm-tabs");
	} else {
		/* moved or resized: fades out there, in here */
		moved = n->decomapped && ANIMATE && (x != n->decox
			|| y != n->decoy || w != n->decow || h != oldh);
		if (moved)
			compfadeout(n->deco);
		XMoveResizeWindow(dpy, n->deco, x, y, w, h);
	}
	n->decox = x;
	n->decoy = y;
	n->decow = w;
	if (!n->decomapped) {
		XMapWindow(dpy, n->deco);
		n->decomapped = 1;
		if (ANIMATE)
			compfadein(n->deco, 1);
	} else if (moved)
		compfadein(n->deco, 0);
	drawdeco(n);
}

static int
nodeurgent(Node *n)
{
	Node *ch;

	if (n->leaf)
		return n->c && n->c->isurgent;
	for (ch = n->first; ch; ch = ch->next)
		if (ch->present && nodeurgent(ch))
			return 1;
	return 0;
}

/* i3's title of a container shown as a tab: its layout and the classes of
 * its windows, e.g. "V[st firefox]". */
static void
nodelabel(Node *n, char *buf, size_t size)
{
	static const char sym[] = { 'H', 'V', 'S', 'T' };
	Node *ch;
	size_t len;

	if (n->leaf) {
		snprintf(buf, size, "%s", n->c ? n->c->name : "");
		return;
	}
	len = snprintf(buf, size, "%c[", sym[n->layout & 3]);
	for (ch = n->first; ch && len + 2 < size; ch = ch->next) {
		if (!ch->present)
			continue;
		if (ch->leaf)
			len += snprintf(buf + len, size - len, "%s%s", len > 2 ? " " : "",
				ch->c && ch->c->class[0] ? ch->c->class : "?");
		else {
			if (len > 2 && len + 1 < size)
				buf[len++] = ' ';
			nodelabel(ch, buf + len, size - len);
			len += strlen(buf + len);
		}
	}
	if (len >= size - 1)
		len = size - 2;
	buf[len++] = ']';
	buf[len] = '\0';
}

/* Cell of child i of the k shown ones in n's strip, relative to the strip. */
static void
decocell(Node *n, int i, int k, int *x, int *y, int *w, int *h)
{
	int cw = n->w / MAX(k, 1);

	if (n->layout == Tabbed) {
		*x = i * cw;
		*y = 0;
		*w = i == k - 1 ? n->w - *x : cw;
		*h = n->decoh;
	} else {
		*x = 0;
		*y = i * titleheight;
		*w = n->w;
		*h = MIN(titleheight, n->decoh - *y);
	}
}

/* showtitlebar 0, tabbed: the line that stands for an inactive tab, along
 * the bottom of the tab's cell i of k, right on top of the focus outline
 * (drawn over the strip's bottom) and 1px short of each side so that neighbouring
 * tabs stay apart; 0 when the cell is too small for it. */
#define TABLINEH 2
static int
tabline(Node *n, int i, int k, XRectangle *r)
{
	int x, y, w, h;

	decocell(n, i, k, &x, &y, &w, &h);
	y = h - TABLINEH - (int)outlinepx;
	if (w < 3 || y < 0)
		return 0;
	r->x = x + 1;
	r->y = y;
	r->width = w - 2;
	r->height = TABLINEH;
	return 1;
}

/* showtitlebar 0: a tabbed strip is only the focused window's tab, at its
 * place among the tabs, plus a thin line for every other tab; the
 * rest of the strip is cut away (the outline steps down around the focused
 * tab). Every other strip is whole. */
static void
decoclip(Node *n, int k, Node *vis)
{
	XRectangle *r = NULL;
	Node *ch;
	int i = 0, nr = 0, x, y, w, h, clip = !showtitlebar && n->layout == Tabbed && k > 1;

	if (clip) {
		r = ecalloc(k, sizeof *r);
		for (ch = n->first; ch; ch = ch->next) {
			if (!ch->present)
				continue;
			if (ch == vis) {
				decocell(n, i, k, &x, &y, &w, &h);
				r[nr].x = x;
				r[nr].width = w;
				r[nr++].height = h;
			} else if (tabline(n, i, k, &r[nr]))
				nr++;
			i++;
		}
	}
	if (clip == n->decoclipped && (!clip || (nr == n->ndecorects
	&& !memcmp(r, n->decorects, nr * sizeof *r)))) {
		free(r);
		return;
	}
	if (clip)
		XShapeCombineRectangles(dpy, n->deco, ShapeBounding, 0, 0, r, nr,
			ShapeSet, Unsorted);
	else
		XShapeCombineMask(dpy, n->deco, ShapeBounding, 0, 0, None, ShapeSet);
	n->decoclipped = clip;
	free(n->decorects);
	n->decorects = r;
	n->ndecorects = nr;
}

/* Draw the line r of the inactive tab ch (tabline()): grey, or in the
 * urgent colour when a window in it is urgent. */
static void
drawtabline(Node *n, Node *ch, XRectangle *r)
{
	drw_setscheme(drw, scheme[nodeurgent(ch) ? SchemeUrg : SchemeTagEmpty]);
	drw_rect(drw, 0, 0, r->width, r->height, 1, 0);
	XCopyArea(dpy, drw->drawable, n->deco, drw->gc, 0, 0, r->width,
		r->height, r->x, r->y);
}

/* The title strip of a stacked/tabbed container: one cell per child with
 * a shown window (icon and title, or the container summary), the shown
 * child highlighted. */
void
drawdeco(Node *n)
{
	Node *ch, *vis;
	char label[512], raw[512], title[512];
	int k, i, cx, cy, cw, chh, narrow, textx, avail, textw, schemeidx;
	Client *c;

	if (!n || !n->deco || !n->decomapped || n->leaf)
		return;
	if (!(k = nodecount(n, 1)))
		return;
	vis = nodeshown(n);
	decoclip(n, k, vis);
	for (i = 0, ch = n->first; ch; ch = ch->next) {
		if (!ch->present)
			continue;
		if (!showtitlebar) {
			/* one cell: the focused window's, as its own tab when tabbed
			 * (decoclip() cut the strip down to it), and a line for
			 * each other tab */
			if (ch != vis) {
				XRectangle r;

				if (n->layout == Tabbed && k > 1 && tabline(n, i, k, &r))
					drawtabline(n, ch, &r);
				i++;
				continue;
			}
			if (n->layout == Tabbed)
				decocell(n, i, k, &cx, &cy, &cw, &chh);
			else {
				cx = cy = 0;
				cw = n->w;
				chh = n->decoh;
			}
		} else
			decocell(n, i, k, &cx, &cy, &cw, &chh);
		if (cw < 1 || chh < 1) {
			i++;
			continue;
		}
		c = !showtitlebar ? selmon->sel : ch->leaf ? ch->c : NULL;
		schemeidx = !showtitlebar ? SchemeSel /* the focused window */
			: nodeurgent(ch) ? SchemeUrg : ch == vis ? SchemeSel : SchemeNorm;
		drw_setscheme(drw, scheme[schemeidx]);
		drw_rect(drw, 0, 0, cw, chh, 1, 1);
		if (!showtitlebar)
			; /* one cell, no separator */
		else if (n->layout == Tabbed && i > 0) {
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_rect(drw, 0, 0, 1, chh, 1, 0);
		} else if (n->layout == Stacked && i > 0) {
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_rect(drw, 0, 0, cw, 1, 1, 0);
		}
		if (!showtitlebar)
			snprintf(label, sizeof label, "%s", c ? c->name : "");
		else
			nodelabel(ch, label, sizeof label);
		truncatechars(label, raw, sizeof raw, 64);
		narrow = !c || !c->icon || cw < 6 + ICONSIZE + icongap + 2 + 6;
		textx = narrow ? 6 : 6 + ICONSIZE + icongap;
		avail = cw - textx - 6;
		if (avail < 1)
			title[0] = '\0';
		else if (textwidth(raw) > avail)
			truncatepx(raw, title, sizeof title, avail);
		else
			snprintf(title, sizeof title, "%s", raw);
		if (!narrow)
			drw_icon(drw, 6, (chh - ICONSIZE) / 2, c->icon,
				&scheme[schemeidx][ColBg]);
		if ((textw = textwidth(title))) {
			drw_setscheme(drw, scheme[schemeidx]);
			drw_text(drw, textx, 0, textw, chh, 0, title, 0);
		}
		XCopyArea(dpy, drw->drawable, n->deco, drw->gc, 0, 0, cw, chh, cx, cy);
		i++;
	}
}

/* The child whose cell in n's strip holds x,y (strip coordinates). */
static Node *
decochild(Node *n, int x, int y)
{
	Node *ch;
	int k = nodecount(n, 1), i = 0, cx, cy, cw, chh;

	if (!showtitlebar) {
		/* one cell (or tab): the focused window's, and the lines of
		 * the other tabs */
		XRectangle r;

		if (n->layout == Tabbed && k > 1)
			for (ch = n->first; ch; ch = ch->next) {
				if (!ch->present)
					continue;
				if (ch != nodeshown(n) && tabline(n, i, k, &r)
				&& x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height)
					return ch;
				i++;
			}
		return x >= 0 && x < n->w && y >= 0 && y < n->decoh ? nodeshown(n) : NULL;
	}
	for (ch = n->first; ch; ch = ch->next) {
		if (!ch->present)
			continue;
		decocell(n, i++, k, &cx, &cy, &cw, &chh);
		if (x >= cx && x < cx + cw && y >= cy && y < cy + chh)
			return ch;
	}
	return NULL;
}

/* The container whose title strip is w, in the shown workspaces. */
Node *
wintodeco(Window w, Monitor **mp)
{
	Monitor *m;
	Node *n;
	int k;

	if (!w)
		return NULL;
	for (m = mons; m; m = m->next)
		for (k = 0; k < 2; k++)
			for (n = k ? TREE(m)->floats : TREE(m); n; n = nodewalk(n))
				if (n->deco == w) {
					if (mp)
						*mp = m;
					return n;
				}
	return NULL;
}
