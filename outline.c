/* See LICENSE file for copyright and license details.
 *
 * The focus outline: a shaped, input-transparent overlay around the
 * focused frame,
 * included by dwm.c (like ipc.c). */

/* One outline edge, in overlay-local coordinates. */
static int
outlineadd(XRectangle *rects, int n, int max, int x, int y, int w, int h)
{
	if (w <= 0 || h <= 0 || n >= max)
		return n;
	if (x < 0 || y < 0 || x + w > SHRT_MAX || y + h > SHRT_MAX)
		return n;
	rects[n].x = x;
	rects[n].y = y;
	rects[n].width = w;
	rects[n].height = h;
	return n + 1;
}

/* Edges of the hollow outline relative to the overlay window. `containerw`
 * is the frame's outer width and `tab` is the focused tab relative to the
 * frame's outer rect (NULL for a plain frame). This is the same geometry as
 * i3-focus-outline's outline_rects(): the top edge stays high over the
 * focused tab and drops to the content top over the inactive tabs, with
 * vertical steps at the tab boundaries. */
static int
outlinerects(XRectangle *rects, int max, int width, int height,
	int containerw, const XRectangle *tab, int t)
{
	int n = 0, tableft, tabright, contenttop, lowery, lefttop, righttop;

	if (width <= 2 * t || height <= 2 * t)
		return 0;

	if (!tab) {
		n = outlineadd(rects, n, max, 0, 0, width, t);
		n = outlineadd(rects, n, max, 0, height - t, width, t);
		n = outlineadd(rects, n, max, 0, t, t, height - 2 * t);
		n = outlineadd(rects, n, max, width - t, t, t, height - 2 * t);
		return n;
	}

	contenttop = t + tab->y + tab->height;
	lowery = contenttop - t;
	tableft = t + tab->x;
	tabright = tableft + tab->width;

	/* Top edge over the focused tab. */
	n = outlineadd(rects, n, max, tableft, 0, tab->width, t);

	if (tab->x > 0) {
		/* Lowered top edge over the inactive tabs on the left and the
		 * step up to the focused tab. */
		n = outlineadd(rects, n, max, 0, lowery, tableft, t);
		n = outlineadd(rects, n, max, tableft - t, 0, t, contenttop);
	}
	if (tab->x + tab->width < containerw) {
		n = outlineadd(rects, n, max, tabright, 0, t, contenttop);
		n = outlineadd(rects, n, max, tabright, lowery,
			width - tabright, t);
	}

	/* The vertical edges start at the level of their adjacent top edge. */
	lefttop = (tab->x > 0) ? lowery : 0;
	righttop = (tab->x + tab->width < containerw) ? lowery : 0;
	n = outlineadd(rects, n, max, 0, lefttop, t, height - lefttop);
	n = outlineadd(rects, n, max, width - t, righttop, t, height - righttop);
	n = outlineadd(rects, n, max, 0, height - t, width, t);

	return n;
}

static void
outlineshape(int width, int height, int containerw, const XRectangle *tab)
{
	XRectangle rects[8];
	int n;

	n = outlinerects(rects, LENGTH(rects), width, height, containerw, tab,
		(int)outlinepx);
	XShapeCombineRectangles(dpy, outlinewin, ShapeBounding, 0, 0,
		rects, n, ShapeSet, Unsorted);
}

/* The box the outline surrounds for c: its frame, plus the title strip
 * above it when c is tiled in a stacked/tabbed container. For a tab, the
 * tab rectangle relative to the box is stored in *tab and 1 returned. */
static int
outlinebox(Client *c, int *x, int *y, int *w, int *h, XRectangle *tab)
{
	Node *l, *p, *ch;
	int k = 0, i = 0, cw;

	if ((p = selcont())) {
		/* focus parent: around the container */
		*x = p->x;
		*y = p->y;
		*w = p->w;
		*h = p->h;
		return 0;
	}
	*x = c->x;
	*y = c->y;
	*w = c->w;
	*h = c->h;
	if (!INTREE(c) || c->isfullscreen || !c->intab
	|| !(l = cleaf(c)) || !(p = l->parent) || !p->decomapped)
		return 0;
	*y = p->y;
	*h = c->y + c->h - p->y;
	/* showtitlebar 0: tabbed, the strip is cut down to this window's tab */
	if (p->layout != Tabbed || p->w < 1)
		return 0;
	for (ch = p->first; ch; ch = ch->next)
		if (ch->present) {
			if (ch == l)
				i = k;
			k++;
		}
	if (!k)
		return 0;
	cw = p->w / k;
	tab->x = i * cw + (p->x - c->x);
	tab->y = 0;
	tab->width = i == k - 1 ? p->w - i * cw : cw;
	tab->height = p->decoh;
	return 1;
}

static void
outlinecreate(void)
{
	XSetWindowAttributes swa;
	int major = 0, minor = 0, eventbase, errorbase;

	if (!outlinepx)
		return;
	if (!XShapeQueryExtension(dpy, &eventbase, &errorbase)) {
		fprintf(stderr, "dwm: XShape missing, focus outline disabled\n");
		return;
	}
	if (!XShapeQueryVersion(dpy, &major, &minor)
	|| major < 1 || (major == 1 && minor < 1)) {
		fprintf(stderr, "dwm: XShape 1.1 (ShapeInput) missing, focus outline disabled\n");
		return;
	}

	swa.override_redirect = True;
	swa.background_pixel = outlinepixel = scheme[SchemeAccent][ColFg].pixel;
	swa.border_pixel = 0;
	swa.event_mask = NoEventMask;
	outlinewin = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, CopyFromParent,
		InputOutput, CopyFromParent,
		CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &swa);
	if (!outlinewin) {
		fprintf(stderr, "dwm: could not create the focus outline window\n");
		return;
	}
	/* Empty input shape: clicks go through the outline to the frame. */
	XShapeCombineRectangles(dpy, outlinewin, ShapeInput, 0, 0, NULL, 0,
		ShapeSet, Unsorted);
	XStoreName(dpy, outlinewin, "dwm-focus-outline");
}

static void
outlinehide(void)
{
	if (outlinewin && outlinemapped) {
		if (ANIMATE)
			compfadeout(outlinewin);
		XUnmapWindow(dpy, outlinewin);
		outlinemapped = 0;
	}
	outlinetabvalid = 0;
}

/* Keep the outline around selmon->sel: its frame's outer rect plus the tab
 * notch, hidden while the client is fullscreen. Only the width of the frame
 * is used, so this works on every monitor and while moving/resizing. */
static void
outlineupdate(void)
{
	XWindowChanges wc;
	XRectangle tab;
	Client *c;
	int hastab, moved = 0, t = (int)outlinepx;
	int x, y, w, h, bx, by, bw, bht;
	unsigned long px;

	if (!outlinewin)
		return;
	c = selmon ? selmon->sel : NULL;
	if (!c || !c->mapped || !ISVISIBLE(c) || c->isfullscreen) {
		outlinehide();
		return;
	}
	/* the colour of the focused window's task */
	px = taskpixel(c->task, scheme[SchemeAccent][ColFg].pixel);
	if (px != outlinepixel) {
		XSetWindowBackground(dpy, outlinewin, px);
		XClearWindow(dpy, outlinewin);
		outlinepixel = px;
	}
	hastab = outlinebox(c, &bx, &by, &bw, &bht, &tab);
	if (bw < 1 || bht < 1 || bw + 2 * t > SHRT_MAX || bht + 2 * t > SHRT_MAX) {
		outlinehide();
		return;
	}

	x = bx - t;
	y = by - t;
	w = bw + 2 * t;
	h = bht + 2 * t;

	if (!outlinemapped || x != outlinex || y != outliney
	|| w != outlinew || h != outlineh || hastab != outlinetabvalid
	|| (hastab && (tab.x != outlinetab.x || tab.y != outlinetab.y
	|| tab.width != outlinetab.width || tab.height != outlinetab.height))) {
		/* moved to another window or reshaped: fades out there, in here */
		moved = outlinemapped && ANIMATE;
		if (moved)
			compfadeout(outlinewin);
		XMoveResizeWindow(dpy, outlinewin, x, y, w, h);
		outlineshape(w, h, bw, hastab ? &tab : NULL);
		outlinex = x;
		outliney = y;
		outlinew = w;
		outlineh = h;
		outlinetabvalid = hastab;
		if (hastab)
			outlinetab = tab;
	}

	if (!outlinemapped) {
		XMapWindow(dpy, outlinewin);
		outlinemapped = 1;
		if (ANIMATE)
			compfadein(outlinewin, 1);
	} else if (moved)
		compfadein(outlinewin, 0);

	/* Stack immediately above the focused frame, so floating windows,
	 * menus and notifications stacked higher stay visible. */
	wc.sibling = c->frame;
	wc.stack_mode = Above;
	XConfigureWindow(dpy, outlinewin, CWSibling | CWStackMode, &wc);
}
