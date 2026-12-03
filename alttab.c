/* See LICENSE file for copyright and license details.
 *
 * Window switcher (Alt+Tab), included by dwm.c (like ipc.c).
 *
 * Every window, most recently focused first (the monitors' focus stacks,
 * whatever task or tag it is on), in a row of thumbnails with its icon
 * and title under each. The binding's key moves the selection (Shift goes
 * back, so do Left/Right), releasing the binding's modifiers goes to the
 * selected window (focusclient(): its task and tag, restored if it was
 * minimized), Return does too and Escape or a click outside cancels. A
 * quick Alt+Tab, released before the panel shows, goes straight to the
 * previous window. With the compositor the thumbnails are the windows'
 * images, live, or the last one shown for those on other tags; without
 * it, a box with the icon. Typing (with Alt still held) keeps the
 * windows whose title, class, instance or task match, best first
 * (search.c); BackSpace edits the query.
 *
 * The switcher runs its own event loop like the mouse drags: it takes key
 * and button events, Expose, ConfigureRequest and MapRequest, and the
 * compositor's; unmaps and destroys wait in the queue, so no client in the
 * list is freed while it is open. */

static const int atpad = 10, atgap = 10;
static Window atwin;
static int atactive, atn, atsel, atfirst, atvis, atx, aty, atw, ath, atthw, atthh;
static Client **atclients;     /* the windows shown, atn of them */
static Client **atall;         /* every window, most recent first */
static int atalln, atcap;
static char atquery[64];       /* what was typed, "" for all */
static double atdrawn; /* when the thumbnails were last drawn */

/* Damage on w changes a thumbnail (not on the panels drawing them). */
static int
thumbsource(Window w)
{
	return w != ovwin && w != atwin;
}

static void
atgeometry(void)
{
	Monitor *m = selmon;
	int maxw = m->ww - 80;

	atthw = MAX(140, MIN(260, (maxw - 2 * atpad + atgap) / MAX(1, atn) - atgap));
	atvis = MAX(1, MIN(atn, (maxw - 2 * atpad + atgap) / (atthw + atgap)));
	atthh = atthw * m->mh / MAX(1, m->mw);
	atw = 2 * atpad + atvis * atthw + (atvis - 1) * atgap;
	ath = 2 * atpad + atthh + 4 + bh;
	if (atquery[0])
		ath += bh + 4; /* the query, under the labels */
	atx = m->wx + (m->ww - atw) / 2;
	aty = m->wy + (m->wh - ath) / 2;
}

static unsigned long
atpixel(int sch, int col)
{
	return scheme[sch][col].pixel;
}

/* The thumbnails (and the selection frame) of the items shown. */
static void
atdrawthumbs(void)
{
	Client *c;
	GC gc = drw->gc;
	int k, x, y, w, h, bw, bh2, sel;

	for (k = 0; k < atvis && atfirst + k < atn; k++) {
		c = atclients[atfirst + k];
		sel = atfirst + k == atsel;
		x = atpad + k * (atthw + atgap);
		y = atpad;
		/* the box, framed in the accent colour when selected */
		XSetForeground(dpy, gc, atpixel(sel ? SchemeAccent : SchemeNorm,
			sel ? ColFg : ColBg));
		XFillRectangle(dpy, atwin, gc, x - 3, y - 3, atthw + 6, atthh + 6);
		XSetForeground(dpy, gc, atpixel(SchemeNorm, ColBorder));
		XFillRectangle(dpy, atwin, gc, x, y, atthw, atthh);
		/* the window, its aspect kept, centred in the box */
		bw = c->w;
		bh2 = c->h;
		if (bw < 1 || bh2 < 1)
			continue;
		if ((long)bw * atthh > (long)bh2 * atthw) {
			w = atthw - 8;
			h = MAX(1, (int)((long)bh2 * w / bw));
		} else {
			h = atthh - 8;
			w = MAX(1, (int)((long)bw * h / bh2));
		}
		if (!compthumb(atwin, c->frame, x + (atthw - w) / 2, y + (atthh - h) / 2, w, h)) {
			XSetForeground(dpy, gc, atpixel(SchemeNorm, ColBg));
			XFillRectangle(dpy, atwin, gc, x + (atthw - w) / 2, y + (atthh - h) / 2, w, h);
			if (c->icon) {
				/* no image: the icon in the middle (drawn in drw,
				 * copied over) */
				drw_setscheme(drw, scheme[SchemeNorm]);
				drw_rect(drw, 0, 0, ICONSIZE, ICONSIZE, 1, 1);
				drw_icon(drw, 0, 0, c->icon, &scheme[SchemeNorm][ColBg]);
				XCopyArea(dpy, drw->drawable, atwin, gc, 0, 0, ICONSIZE, ICONSIZE,
					x + (atthw - ICONSIZE) / 2, y + (atthh - ICONSIZE) / 2);
			}
		}
	}
	atdrawn = nowms();
}

static void
atdraw(void)
{
	Client *c;
	int k, x, sel, tw, iw;

	if (!atactive)
		return;
	if (atsel < atfirst)
		atfirst = atsel;
	if (atsel >= atfirst + atvis)
		atfirst = atsel - atvis + 1;
	XSetForeground(dpy, drw->gc, atpixel(SchemeNorm, ColBg));
	XFillRectangle(dpy, atwin, drw->gc, 0, 0, atw, ath);
	/* labels: icon and title under each thumbnail, in one row of drw */
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, atw, bh, 1, 1);
	for (k = 0; k < atvis && atfirst + k < atn; k++) {
		c = atclients[atfirst + k];
		sel = atfirst + k == atsel;
		x = atpad + k * (atthw + atgap);
		drw_setscheme(drw, scheme[sel ? SchemeSel : SchemeNorm]);
		drw_rect(drw, x, 0, atthw, bh, 1, 1);
		iw = 0;
		if (c->icon) {
			drw_icon(drw, x + 2, (bh - ICONSIZE) / 2, c->icon,
				&scheme[sel ? SchemeSel : SchemeNorm][ColBg]);
			iw = ICONSIZE + 4;
		}
		tw = atthw - iw - 2;
		if (tw > 0)
			drw_text(drw, x + 2 + iw, 0, tw, bh, 2, c->name, 0);
	}
	XCopyArea(dpy, drw->drawable, atwin, drw->gc, 0, 0, atw, bh, 0, atpad + atthh + 4);
	if (atquery[0]) {
		char text[sizeof atquery + 32];

		snprintf(text, sizeof text, "Search: %s_%s", atquery,
			atn ? "" : "   (no window matches)");
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_rect(drw, 0, 0, atw, bh, 1, 1);
		drw_text(drw, atpad, 0, atw - 2 * atpad, bh, 2, text, 0);
		XCopyArea(dpy, drw->drawable, atwin, drw->gc, 0, 0, atw, bh, 0,
			atpad + atthh + 4 + bh + 4);
	}
	atdrawthumbs();
	XSync(dpy, False);
}

static Bool
atpred(Display *d, XEvent *ev, XPointer arg)
{
	(void)d;
	(void)arg;
	switch (ev->type) {
	case KeyPress: case KeyRelease:
	case Expose: case ConfigureRequest: case MapRequest:
		return True;
	case ButtonPress:
		return True;
	}
	return compwants(ev);
}

/* The modifiers held now, among those a binding can use. */
static unsigned int
atheld(void)
{
	Window d1, d2;
	int di;
	unsigned int mask = 0;

	XQueryPointer(dpy, root, &d1, &d2, &di, &di, &di, &di, &mask);
	return mask & (Mod1Mask | Mod4Mask | ControlMask);
}

static void
atadd(Client *c)
{
	if (atalln >= atcap) {
		atcap = atcap ? atcap * 2 : 16;
		atall = erealloc(atall, atcap * sizeof *atall);
		atclients = erealloc(atclients, atcap * sizeof *atclients);
	}
	atall[atalln++] = c;
}

/* selmon's windows most recent first, then those of the other monitors */
static void
atlist(void)
{
	Monitor *m;
	Client *c;

	atalln = 0;
	for (c = selmon->stack; c; c = c->snext)
		atadd(c);
	for (m = mons; m; m = m->next)
		if (m != selmon)
			for (c = m->stack; c; c = c->snext)
				atadd(c);
}

/* atclients: the windows matching atquery, the best match first (most
 * recent first among equal ones), or all of them. */
static void
atfilter(void)
{
	static int *scores;
	static int scap;
	int i, j, sc;

	if (scap < atcap) {
		scap = atcap;
		scores = erealloc(scores, scap * sizeof *scores);
	}
	for (atn = i = 0; i < atalln; i++) {
		if ((sc = winscore(atall[i], atquery)) == WINNOMATCH)
			continue;
		/* insertion: stable for equal scores */
		for (j = atn; j > 0 && scores[j - 1] < sc; j--) {
			scores[j] = scores[j - 1];
			atclients[j] = atclients[j - 1];
		}
		scores[j] = sc;
		atclients[j] = atall[i];
		atn++;
	}
}

void
alttab(const Arg *arg)
{
	XSetWindowAttributes wa;
	XEvent ev;
	KeySym ks;
	unsigned int held;
	int i, done = 0, go = 0, k;

	if (ovactive)
		ovclose();
	cpclose();
	lncancel();
	mnclose();
	atquery[0] = '\0';
	atlist();
	atfilter();
	if (!atn)
		return;
	atsel = atn > 1 ? (arg->i < 0 ? atn - 1 : 1) : 0;
	/* Alt+Tab tapped and released before we got here: no panel */
	if (!(held = atheld())) {
		focusclient(atclients[atsel]);
		return;
	}
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	atgeometry();
	atfirst = 0;
	if (!atwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.border_pixel = scheme[SchemeAccent][ColFg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		atwin = XCreateWindow(dpy, root, atx, aty, atw, ath, 1,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask, &wa);
		XDefineCursor(dpy, atwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, atwin, "dwm-alttab");
	} else
		XMoveResizeWindow(dpy, atwin, atx, aty, atw, ath);
	atactive = 1;
	XMapRaised(dpy, atwin);
	if (ANIMATE)
		compfadein(atwin, 1);
	atdraw();
	/* released while the panel was coming up */
	if (!(atheld() & held))
		done = go = 1;
	while (!done) {
		compifevent(&ev, atpred);
		if (compdragevent(&ev, 0))
			goto thumbs;
		switch (ev.type) {
		case ConfigureRequest:
		case MapRequest:
			handler[ev.type](&ev);
			break;
		case Expose:
			if (ev.xexpose.window == atwin) {
				if (!ev.xexpose.count)
					atdraw();
			} else
				handler[ev.type](&ev);
			break;
		case KeyPress:
			ks = XKeycodeToKeysym(dpy, (KeyCode)ev.xkey.keycode, 0);
			if (ks == XK_Escape)
				done = 1;
			else if (ks == XK_Return || ks == XK_KP_Enter)
				done = go = atn > 0;
			else if (ks == XK_Tab || ks == XK_ISO_Left_Tab || ks == XK_Right || ks == XK_Left) {
				if (!atn)
					break;
				k = (ks == XK_Left || ev.xkey.state & ShiftMask) ? -1 : 1;
				atsel = (atsel + k + atn) % atn;
				atdraw();
			} else if (querykey(&ev.xkey, atquery, sizeof atquery)) {
				/* search: the best match is selected */
				atfilter();
				atsel = 0;
				atfirst = 0;
				atgeometry();
				XMoveResizeWindow(dpy, atwin, atx, aty, atw, ath);
				atdraw();
			}
			break;
		case KeyRelease:
			if (!(atheld() & held))
				done = 1, go = atn > 0;
			break;
		case ButtonPress:
			done = 1;
			if (ev.xbutton.window == atwin && ev.xbutton.y >= atpad - 3) {
				k = (ev.xbutton.x - atpad) / (atthw + atgap);
				if (ev.xbutton.x >= atpad && k >= 0 && k < atvis && atfirst + k < atn) {
					atsel = atfirst + k;
					go = 1;
				}
			}
			break;
		}
thumbs:
		/* live thumbnails, at most 30 times a second */
		if (thumbsdirty && !done && atn && nowms() - atdrawn >= 33) {
			thumbsdirty = 0;
			atdrawthumbs();
		}
	}
	atactive = 0;
	if (ANIMATE)
		compfadeout(atwin);
	XUnmapWindow(dpy, atwin);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
	if (go)
		focusclient(atclients[atsel]);
}
