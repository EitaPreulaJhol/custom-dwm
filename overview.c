/* See LICENSE file for copyright and license details.
 *
 * The task overview (Mod+o),
 * included by dwm.c (like ipc.c). */

/* ---- task overview ------------------------------------------------------
 * A panel over the focused monitor with one row per task and one cell per
 * tag showing the icons of its windows, and under them the icon and title of
 * each window of the selected cell. Arrows move, Return
 * or a click goes there, 1..0 go to that tag of the selected task, Escape
 * or Mod+o closes it. Typing searches every window (search.c): the cells
 * keep the matching ones, the last line lists them, best first, the arrows
 * pick one and Return goes to it; Escape clears the search. */

static const int ovpad = 8, ovgap = 4;

/* Whether c is shown in the overview's cells: all of them, or while
 * searching those that match. */
static int
ovshows(Client *c)
{
	int i;

	if (!ovquery[0])
		return 1;
	for (i = 0; i < ovmatchn; i++)
		if (ovmatch[i] == c)
			return 1;
	return 0;
}

/* The selected cell follows the selected match. */
static void
ovfollow(void)
{
	Client *c;

	if (!ovquery[0] || !ovmatchn)
		return;
	c = ovmatch[ovmsel];
	ovtask = c->task;
	if ((c->tags & TAGMASK) != TAGMASK)
		ovtag = ffs((int)c->tags) - 1;
}

/* ovmatch: every window that matches ovquery, the best first. */
static void
ovfilter(void)
{
	static int *scores;
	static int scap;
	Monitor *m;
	Client *c;
	int j, sc;

	ovmatchn = ovmsel = 0;
	if (!ovquery[0])
		return;
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next) {
			if ((sc = winscore(c, ovquery)) == WINNOMATCH)
				continue;
			if (ovmatchn >= ovmatchcap) {
				ovmatchcap = ovmatchcap ? 2 * ovmatchcap : 16;
				ovmatch = erealloc(ovmatch, ovmatchcap * sizeof *ovmatch);
			}
			if (scap < ovmatchcap) {
				scap = ovmatchcap;
				scores = erealloc(scores, scap * sizeof *scores);
			}
			for (j = ovmatchn; j > 0 && scores[j - 1] < sc; j--) {
				scores[j] = scores[j - 1];
				ovmatch[j] = ovmatch[j - 1];
			}
			scores[j] = sc;
			ovmatch[j] = c;
			ovmatchn++;
		}
	ovfollow();
}

static int
ovrowh(void)
{
	return bh;
}

/* A task's row: the line of cells, then their thumbnails. */
static int
ovrowstep(void)
{
	return ovrowh() + (ovthh ? ovthh + 6 : 0);
}

/* Fit the panel on m: as many icons per cell as there is room for. */
static void
ovgeometry(Monitor *m)
{
	char label[TASKNAMELEN], text[TASKNAMELEN + 4];
	int t;

	ovlw = 0;
	for (t = 0; t < ntasks; t++) {
		truncatechars(tasknames[t], label, sizeof label, 16);
		snprintf(text, sizeof text, " %s ", label);
		ovlw = MAX(ovlw, textwidth(text) + 8);
	}
	for (ovicons = 6; ; ovicons--) {
		ovcw = textwidth(" 10 ") + ovicons * (ICONSIZE + 2) + textwidth("+99") + 6;
		ovw = 2 * ovpad + ovlw + (int)NTAGS * ovcw;
		if (ovw <= m->ww - 40 || ovicons == 1)
			break;
	}
	/* with the compositor, a thumbnail of the workspace under each
	 * cell, as wide as the cell, as tall as there is room for */
	ovthh = 0;
	if (ovthumbs && compon) {
		int h = (ovcw - 6) * m->mh / MAX(1, m->mw);
		int maxh = (m->wh - 40 - 2 * ovpad - ntasks * ovgap - ovrowh()) / MAX(1, ntasks)
			- ovrowh() - 6;

		if ((h = MIN(h, maxh)) >= 24)
			ovthh = h;
	}
	/* last line: the titles of the selected cell's windows */
	ovh = 2 * ovpad + ntasks * ovrowstep() + ntasks * ovgap + ovrowh();
	ovx = m->wx + (m->ww - ovw) / 2;
	ovy = m->wy + (m->wh - ovh) / 2;
}

static void
ovdrawframe(int x, int w, int h)
{
	drw_setscheme(drw, scheme[SchemeAccent]);
	drw_rect(drw, x, 0, w, 1, 1, 0);
	drw_rect(drw, x, h - 1, w, 1, 1, 0);
	drw_rect(drw, x, 0, 1, h, 1, 0);
	drw_rect(drw, x + w - 1, 0, 1, h, 1, 0);
}

/* Under each cell, the workspace as it looks: the desktop and its
 * windows (tiled, then floating, then fullscreen) at their place, scaled;
 * their live image, or the last one for a workspace not on screen. The
 * selected cell is framed in the accent colour, the one on screen like
 * the selected label. */
static void
ovdrawthumbs(void)
{
	Monitor *m;
	Client *c;
	GC gc = drw->gc;
	unsigned int bit;
	int t, i, x, y, w = ovcw - 6, h = ovthh, pass, cx, cy, cw, ch, cur;

	if (!ovactive || !ovthh)
		return;
	for (t = 0; t < ntasks; t++)
		for (i = 0; i < (int)NTAGS; i++) {
			bit = 1u << i;
			x = ovpad + ovlw + i * ovcw + 2;
			y = ovpad + t * (ovrowstep() + ovgap) + ovrowh() + 3;
			cur = t == seltask && (selmon->tagset[selmon->seltags] & bit);
			XSetForeground(dpy, gc, t == ovtask && i == ovtag
				? scheme[SchemeAccent][ColFg].pixel
				: cur ? scheme[SchemeSel][ColBg].pixel
				: scheme[SchemeNorm][ColBorder].pixel);
			XFillRectangle(dpy, ovwin, gc, x - 2, y - 2, w + 4, h + 4);
			compthumbdesk(ovwin, selmon->mx, selmon->my, selmon->mw, selmon->mh,
				x, y, w, h);
			compthumbclip(ovwin, x, y, w, h);
			for (pass = 0; pass < 3; pass++)
				for (m = mons; m; m = m->next)
					for (c = m->clients; c; c = c->next) {
						if (c->task != t || !(c->tags & bit) || c->minimized
						|| (c->tags & TAGMASK) == TAGMASK)
							continue;
						if (pass != (c->isfullscreen ? 2 : c->isfloating ? 1 : 0)
						|| (pass == 0 && c->tabhidden))
							continue;
						cx = x + (c->x - m->mx) * w / MAX(1, m->mw);
						cy = y + (c->y - m->my) * h / MAX(1, m->mh);
						cw = MAX(1, c->w * w / MAX(1, m->mw));
						ch = MAX(1, c->h * h / MAX(1, m->mh));
						if (compthumb(ovwin, c->frame, cx, cy, cw, ch))
							continue;
						/* never shown since dwm started: a box */
						cw = MIN(cx + cw, x + w) - MAX(cx, x);
						ch = MIN(cy + ch, y + h) - MAX(cy, y);
						if (cw > 0 && ch > 0) {
							XSetForeground(dpy, gc, scheme[SchemeNorm][ColBg].pixel);
							XFillRectangle(dpy, ovwin, gc, MAX(cx, x), MAX(cy, y), cw, ch);
						}
					}
			compthumbclip(ovwin, 0, 0, 0, 0);
		}
	ovthumbsdrawn = nowms();
	thumbsdirty = 0;
}

/* Below the rows, one label (icon and title) for each window of the
 * selected cell, side by side, the focused one highlighted. */
static void
ovdrawtitles(void)
{
	Monitor *m;
	Client *c;
	int n = 0, k = 0, x, w, lw, iw, sel, rh = ovrowh();
	unsigned int bit = 1u << ovtag;
	char text[sizeof ovquery + 16];

	w = ovw - 2 * ovpad;
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, ovw, rh, 1, 1);
	if (ovquery[0]) {
		/* searching: the query, then the matches side by side */
		snprintf(text, sizeof text, "Search: %s_", ovquery);
		lw = MIN(textwidth(text) + 8, w / 3);
		drw_setscheme(drw, scheme[SchemeTask]);
		drw_text(drw, ovpad, 0, lw, rh, 2, text, 0);
		x = ovpad + lw;
		w -= lw;
		if (!ovmatchn)
			drw_text(drw, x, 0, w, rh, 2, "(no window matches)", 0);
		for (k = 0; k < ovmatchn; k++) {
			c = ovmatch[k];
			n = x + k * w / ovmatchn;
			lw = x + (k + 1) * w / ovmatchn - n - (k + 1 < ovmatchn ? ovgap : 0);
			if (lw <= 4)
				continue;
			sel = k == ovmsel;
			drw_setscheme(drw, scheme[sel ? SchemeSel : SchemeNorm]);
			drw_rect(drw, n, 0, lw, rh, 1, 1);
			iw = 0;
			if (c->icon && lw > ICONSIZE + 4) {
				drw_icon(drw, n + 2, (rh - ICONSIZE) / 2, c->icon,
					&scheme[sel ? SchemeSel : SchemeNorm][ColBg]);
				iw = ICONSIZE + 4;
			}
			if (lw - iw - 2 > 0)
				drw_text(drw, n + 2 + iw, 0, lw - iw - 2, rh, 2, c->name, 0);
		}
		XCopyArea(dpy, drw->drawable, ovwin, drw->gc, 0, 0, ovw, rh,
			0, ovpad + ntasks * (ovrowstep() + ovgap));
		return;
	}
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->task == ovtask && (c->tags & bit) && (c->tags & TAGMASK) != TAGMASK)
				n++;
	if (!n)
		drw_text(drw, ovpad, 0, w, rh, 2, "(empty)", 0);
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next) {
			if (c->task != ovtask || !(c->tags & bit) || (c->tags & TAGMASK) == TAGMASK)
				continue;
			x = ovpad + k * w / n;
			lw = (k + 1) * w / n - k * w / n - (k + 1 < n ? ovgap : 0);
			k++;
			if (lw <= 4)
				continue;
			sel = c == c->mon->sel && c->tags & c->mon->tagset[c->mon->seltags];
			drw_setscheme(drw, scheme[sel ? SchemeSel : SchemeNorm]);
			drw_rect(drw, x, 0, lw, rh, 1, 1);
			iw = 0;
			if (c->icon && lw > ICONSIZE + 4) {
				drw_icon(drw, x + 2, (rh - ICONSIZE) / 2, c->icon,
					&scheme[sel ? SchemeSel : SchemeNorm][ColBg]);
				iw = ICONSIZE + 4;
			}
			if (lw - iw - 2 > 0)
				drw_text(drw, x + 2 + iw, 0, lw - iw - 2, rh, 2, c->name, 0);
		}
	XCopyArea(dpy, drw->drawable, ovwin, drw->gc, 0, 0, ovw, rh,
		0, ovpad + ntasks * (ovrowstep() + ovgap));
}

static void
ovdraw(void)
{
	Monitor *m;
	Client *c;
	char label[TASKNAMELEN], text[TASKNAMELEN + 8], letter[8];
	int t, i, x, n, shown, cur, urg, occ, rh = ovrowh(), numw, lsch;
	unsigned int bit;

	if (!ovactive)
		return;
	XClearWindow(dpy, ovwin);
	for (t = 0; t < ntasks; t++) {
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_rect(drw, 0, 0, ovw, rh, 1, 1);
		/* task label */
		for (urg = 0, m = mons; m; m = m->next)
			for (c = m->clients; c; c = c->next)
				urg |= c->task == t && c->isurgent;
		truncatechars(tasknames[t], label, sizeof label, 16);
		snprintf(text, sizeof text, " %s ", label);
		lsch = urg ? SchemeTaskUrg : t == seltask ? SchemeTaskSel : SchemeTask;
		drw_setscheme(drw, scheme[lsch]);
		drw_rect(drw, ovpad, 0, ovlw - 8, rh, 1, 1);
		drw_text(drw, ovpad, 0, ovlw - 8, rh, 0, text, 0);
		/* tag cells */
		for (i = 0; i < (int)NTAGS; i++) {
			bit = 1u << i;
			x = ovpad + ovlw + i * ovcw;
			n = urg = 0;
			for (m = mons; m; m = m->next)
				for (c = m->clients; c; c = c->next)
					if (c->task == t && (c->tags & bit) && (c->tags & TAGMASK) != TAGMASK
					&& ovshows(c)) {
						n++;
						urg |= c->isurgent;
					}
			occ = n > 0;
			cur = t == seltask && (selmon->tagset[selmon->seltags] & bit);
			if (t == ovtask && i == ovtag) {
				drw_setscheme(drw, scheme[SchemeSel]);
				drw_rect(drw, x, 0, ovcw - 2, rh, 1, 1);
			} else if (urg) {
				drw_setscheme(drw, scheme[SchemeUrg]);
				drw_rect(drw, x, 0, ovcw - 2, rh, 1, 1);
			}
			snprintf(text, sizeof text, " %s ", tags[i]);
			numw = textwidth(text);
			drw_setscheme(drw, scheme[t == ovtask && i == ovtag ? SchemeSel
				: urg ? SchemeUrg : occ ? SchemeTagOcc : SchemeTagEmpty]);
			drw_text(drw, x + 1, 0, numw, rh, 0, text, 0);
			shown = 0;
			for (m = mons; m && shown <= ovicons; m = m->next)
				for (c = m->clients; c && shown <= ovicons; c = c->next) {
					if (c->task != t || !(c->tags & bit) || (c->tags & TAGMASK) == TAGMASK
					|| !ovshows(c))
						continue;
					if (shown == ovicons) {
						shown++;
						break;
					}
					if (c->icon)
						drw_icon(drw, x + 1 + numw + shown * (ICONSIZE + 2),
							(rh - ICONSIZE) / 2, c->icon,
							&scheme[t == ovtask && i == ovtag ? SchemeSel
							: urg ? SchemeUrg : SchemeNorm][ColBg]);
					else {
						/* no icon: the first letter of the class */
						snprintf(letter, sizeof letter, "%c",
							c->class[0] ? c->class[0] : '?');
						drw_text(drw, x + 1 + numw + shown * (ICONSIZE + 2),
							0, ICONSIZE, rh, 4, letter, 0);
					}
					shown++;
				}
			if (n > ovicons) {
				snprintf(text, sizeof text, "+%d", n - ovicons);
				drw_setscheme(drw, scheme[SchemeIcon]);
				drw_text(drw, x + 1 + numw + ovicons * (ICONSIZE + 2), 0,
					textwidth(text), rh, 0, text, 0);
			}
			if (cur)
				ovdrawframe(x, ovcw - 2, rh);
		}
		XCopyArea(dpy, drw->drawable, ovwin, drw->gc, 0, 0, ovw, rh,
			0, ovpad + t * (ovrowstep() + ovgap));
	}
	ovdrawtitles();
	ovdrawthumbs();
	XSync(dpy, False);
}

static void
ovclose(void)
{
	if (!ovactive)
		return;
	ovactive = 0;
	if (ANIMATE)
		compfadeout(ovwin);
	XUnmapWindow(dpy, ovwin);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
}

/* Show tag `tag` of task `task` and close the overview. */
static void
ovgo(int task, int tag)
{
	Arg a;

	ovclose();
	if (task < 0 || task >= ntasks || tag < 0 || tag >= (int)NTAGS)
		return;
	switchtask(task);
	if (selmon->tagset[selmon->seltags] != (1u << tag)) {
		a.ui = 1u << tag;
		view(&a);
	}
}

void
overview(const Arg *arg)
{
	XSetWindowAttributes wa;
	int i;

	(void)arg;
	lncancel();
	if (ovactive) {
		ovclose();
		return;
	}
	cpclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	ovgeometry(selmon);
	if (!ovwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.border_pixel = scheme[SchemeAccent][ColFg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		ovwin = XCreateWindow(dpy, root, ovx, ovy, ovw, ovh, 1,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask, &wa);
		XDefineCursor(dpy, ovwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, ovwin, "dwm-overview");
	} else
		XMoveResizeWindow(dpy, ovwin, ovx, ovy, ovw, ovh);
	/* the key that opened it may still be held: retry briefly */
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	ovtask = seltask;
	ovtag = (int)curtag(selmon);
	ovquery[0] = '\0';
	ovmatchn = 0;
	ovactive = 1;
	XMapRaised(dpy, ovwin);
	if (ANIMATE)
		compfadein(ovwin, 1);
	ovdraw();
}

static void
ovkey(XEvent *e)
{
	KeySym ks = XKeycodeToKeysym(dpy, (KeyCode)e->xkey.keycode, 0);
	unsigned int mods = CLEANMASK(e->xkey.state) & ~ShiftMask;

	/* with a modifier only Mod+o (close) means something here */
	if (mods && !(ks == XK_o && mods == MODKEY))
		return;
	if (ks == XK_Escape && ovquery[0]) {
		ovquery[0] = '\0';
		ovfilter();
		ovdraw();
		return;
	}
	if (ovquery[0] && !mods) {
		Client *c;

		switch (ks) {
		case XK_Return: case XK_KP_Enter:
			if (ovmatchn) {
				c = ovmatch[ovmsel];
				ovclose();
				focusclient(c);
			}
			return;
		case XK_Left: case XK_Up: case XK_ISO_Left_Tab:
			if (ovmatchn)
				ovmsel = (ovmsel + ovmatchn - 1) % ovmatchn;
			break;
		case XK_Right: case XK_Down: case XK_Tab:
			if (ovmatchn)
				ovmsel = (ovmsel + 1) % ovmatchn;
			break;
		default:
			if (!querykey(&e->xkey, ovquery, sizeof ovquery))
				return;
			ovfilter();
			break;
		}
		ovfollow();
		ovdraw();
		return;
	}
	switch (ks) {
	case XK_Escape:
		ovclose();
		return;
	case XK_o:
		if (mods == MODKEY)
			ovclose();
		return;
	case XK_Return: case XK_KP_Enter: case XK_space:
		ovgo(ovtask, ovtag);
		return;
	case XK_Left:
		ovtag = (ovtag + NTAGS - 1) % NTAGS;
		break;
	case XK_Right:
		ovtag = (ovtag + 1) % NTAGS;
		break;
	case XK_Up:
		ovtask = (ovtask + ntasks - 1) % ntasks;
		break;
	case XK_Down: case XK_Tab:
		ovtask = (ovtask + 1) % ntasks;
		break;
	default:
		if (ks >= XK_1 && ks <= XK_9)
			ovgo(ovtask, (int)(ks - XK_1));
		else if (ks == XK_0)
			ovgo(ovtask, 9);
		else if (!mods && querykey(&e->xkey, ovquery, sizeof ovquery)) {
			/* typing starts a search */
			ovfilter();
			ovdraw();
		}
		return;
	}
	ovdraw();
}

/* A click in the panel: go to the cell under it. */
static void
ovclick(XButtonPressedEvent *ev)
{
	int step = ovrowstep(), t, i;

	t = (ev->y - ovpad) / (step + ovgap);
	i = (ev->x - ovpad - ovlw) / ovcw;
	if (ev->y < ovpad || ev->x < ovpad + ovlw || t < 0 || t >= ntasks
	|| i < 0 || i >= (int)NTAGS || (ev->y - ovpad) % (step + ovgap) >= step)
		return;
	ovgo(t, i);
}
