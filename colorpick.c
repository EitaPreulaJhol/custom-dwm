/* See LICENSE file for copyright and license details.
 *
 * The task colour picker (Shift+Button3 on a task),
 * included by dwm.c (like ipc.c). */

/* ---- task colour picker -------------------------------------------------
 * Shift+Button3 on a task cell: a panel under it with the task's label and
 * colour, the swatches of taskpalette[] and a "default" button. A click on a
 * swatch (or the arrows plus Return) sets the border colour of the task's
 * windows; typing 6 hex digits sets any colour, Delete restores the default,
 * Escape or a click elsewhere closes it. */

static const int cppad = 6, cpgap = 4, cpcols = 8;

/* Set task t's border colour ("" = default), keep it in ~/.dwm/tasks and
 * repaint the focused border. */
static void
settaskcolor(int t, const char *hex)
{
	Client *c = selmon->sel;

	if (t < 0 || t >= ntasks || !strcmp(taskcolors[t].hex, hex))
		return;
	taskcolorfree(t);
	snprintf(taskcolors[t].hex, sizeof taskcolors[t].hex, "%s", hex);
	savetasks();
	if (c && c->task == t)
		setframeborder(c, c->isurgent ? SchemeUrg : SchemeSel);
	outlineupdate();
	drawbars();
	XSync(dpy, False);
}

static int
cpnpal(void)
{
	return (int)LENGTH(taskpalette);
}

static int
cprows(void)
{
	return (cpnpal() + cpcols - 1) / cpcols;
}

static int
cpcellw(void)
{
	return bh + 6;
}

/* y of row r (0: label, 1..cprows(): swatches, cprows() + 1: buttons) */
static int
cprowy(int r)
{
	return cppad + r * (bh + cpgap);
}

/* The colour Return would apply into out ("" = default); 0 while the typed
 * hex is incomplete. */
static int
cpchoice(char out[8])
{
	if (*cpbuf)
		return parsecolor(cpbuf, out);
	if (cpsel >= cpnpal()) {
		out[0] = '\0';
		return 1;
	}
	return parsecolor(taskpalette[cpsel], out);
}

static void
cpgeometry(void)
{
	Monitor *m = selmon;
	int x;

	cpw = 2 * cppad + cpcols * cpcellw() - (cpcellw() - bh - 2);
	cpw = MAX(cpw, 2 * cppad + textwidth(" default ") + 8 + textwidth("Return / Esc "));
	cph = cprowy(cprows() + 2) - cpgap + cppad;
	if (m->showbar && cptask < ntasks) {
		x = m->barwx + m->taskcellx[cptask];
		cpy = m->topbar ? m->barwy + bh : m->barwy - cph - 2;
	} else {
		x = m->wx + (m->ww - cpw) / 2;
		cpy = m->wy + (m->wh - cph) / 2;
	}
	cpx = MAX(m->mx, MIN(x, m->mx + m->mw - cpw - 2));
}

/* Pixel of "#rrggbb" ("" = the default accent) for the preview swatch. */
static unsigned long
cppixel(const char *hex)
{
	static Clr clr;
	static char last[8];
	static int alloc;

	if (!*hex)
		return scheme[SchemeAccent][ColFg].pixel;
	if (alloc && !strcmp(last, hex))
		return clr.pixel;
	if (alloc)
		drw_clr_free(drw, &clr);
	alloc = XftColorAllocName(dpy, DefaultVisual(dpy, screen),
		DefaultColormap(dpy, screen), hex, &clr);
	snprintf(last, sizeof last, "%s", hex);
	return alloc ? clr.pixel : scheme[SchemeAccent][ColFg].pixel;
}

static void
cpswatch(int x, int w, unsigned long pixel)
{
	XSetForeground(dpy, drw->gc, pixel);
	XFillRectangle(dpy, drw->drawable, drw->gc, x, 2, w, bh - 4);
}

static void
cpframe(int x, int w)
{
	drw_setscheme(drw, scheme[SchemeAccent]);
	drw_rect(drw, x, 0, w, bh, 0, 0);
}

static void
cpdraw(void)
{
	char label[TASKNAMELEN], text[TASKNAMELEN + 8], hex[8];
	int r, i, x, cw = cpcellw(), npal = cpnpal(), ok, lw, bw;

	if (!cpactive)
		return;
	if (!cppal) {
		cppal = ecalloc(npal, sizeof *cppal);
		for (i = 0; i < npal; i++)
			drw_clr_create(drw, &cppal[i], taskpalette[i]);
	}
	XClearWindow(dpy, cpwin);
	/* label: the task and the colour that Return applies */
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, cpw, bh, 1, 1);
	truncatechars(tasknames[cptask], label, sizeof label, 16);
	snprintf(text, sizeof text, " %s ", label);
	lw = MAX(0, MIN(textwidth(text), cpw - 2 * cppad - 2 * bh - textwidth("#000000_")));
	drw_setscheme(drw, scheme[SchemeTaskSel]);
	drw_text(drw, cppad, 0, lw, bh, 0, text, 0);
	ok = cpchoice(hex);
	if (*cpbuf)
		snprintf(text, sizeof text, "#%s_", cpbuf);
	else
		snprintf(text, sizeof text, "%s", hex[0] ? hex : "default");
	x = cpw - cppad - textwidth(text);
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_text(drw, x, 0, textwidth(text), bh, 0, text, 0);
	if (ok)
		cpswatch(x - bh - 4, bh, cppixel(hex));
	XCopyArea(dpy, drw->drawable, cpwin, drw->gc, 0, 0, cpw, bh, 0, cprowy(0));
	/* swatches */
	for (r = 0; r < cprows(); r++) {
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_rect(drw, 0, 0, cpw, bh, 1, 1);
		for (i = r * cpcols; i < npal && i < (r + 1) * cpcols; i++) {
			x = cppad + (i % cpcols) * cw;
			cpswatch(x + 2, bh - 2, cppal[i].pixel);
			if (i == cpsel && !*cpbuf)
				cpframe(x, bh + 2);
			else if (parsecolor(taskpalette[i], hex)
			&& !strcmp(hex, taskcolors[cptask].hex)) {
				/* the current colour */
				drw_setscheme(drw, scheme[SchemeSel]);
				drw_rect(drw, x, 0, bh + 2, bh, 0, 0);
			}
		}
		XCopyArea(dpy, drw->drawable, cpwin, drw->gc, 0, 0, cpw, bh, 0, cprowy(r + 1));
	}
	/* buttons: default, and the keys */
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, cpw, bh, 1, 1);
	bw = textwidth(" default ") + 2;
	drw_setscheme(drw, scheme[cpsel >= npal && !*cpbuf ? SchemeSel
		: !taskcolors[cptask].hex[0] ? SchemeTaskSel : SchemeTask]);
	drw_text(drw, cppad + 1, 1, bw - 2, bh - 2, 0, " default ", 0);
	if (cpsel >= npal && !*cpbuf)
		cpframe(cppad, bw);
	drw_setscheme(drw, scheme[SchemeTagEmpty]);
	drw_text(drw, cpw - cppad - textwidth("Return / Esc"), 0,
		textwidth("Return / Esc"), bh, 0, "Return / Esc", 0);
	XCopyArea(dpy, drw->drawable, cpwin, drw->gc, 0, 0, cpw, bh, 0, cprowy(cprows() + 1));
	XSync(dpy, False);
}

static void
cpclose(void)
{
	if (!cpactive)
		return;
	cpactive = 0;
	if (ANIMATE)
		compfadeout(cpwin);
	XUnmapWindow(dpy, cpwin);
	XUngrabPointer(dpy, CurrentTime);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
}

static void
cpapply(const char *hex)
{
	int t = cptask;

	cpclose();
	settaskcolor(t, hex);
}

/* Shift+Button3 on a task cell (arg->i), or the active task (arg->i < 0). */
void
taskcolorpick(const Arg *arg)
{
	XSetWindowAttributes wa;
	char hex[8];
	int i, t = arg->i < 0 ? seltask : arg->i;

	lncancel();
	if (t >= ntasks)
		return;
	if (cpactive) {
		cpclose();
		if (t == cptask)
			return;
	}
	ovclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	cptask = t;
	cpgeometry();
	if (!cpwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.border_pixel = scheme[SchemeAccent][ColFg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		cpwin = XCreateWindow(dpy, root, cpx, cpy, cpw, cph, 1,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask, &wa);
		XDefineCursor(dpy, cpwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, cpwin, "dwm-colorpicker");
	} else
		XMoveResizeWindow(dpy, cpwin, cpx, cpy, cpw, cph);
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	/* start on the current colour */
	cpsel = cpnpal();
	for (i = 0; taskcolors[t].hex[0] && i < cpnpal(); i++)
		if (parsecolor(taskpalette[i], hex) && !strcmp(hex, taskcolors[t].hex)) {
			cpsel = i;
			break;
		}
	cpbuf[0] = '\0';
	cpactive = 1;
	XMapRaised(dpy, cpwin);
	if (ANIMATE)
		compfadein(cpwin, 1);
	/* like a menu: a click on another client closes it (dwm's own windows,
	 * the panel and the bars, still get theirs) */
	XGrabPointer(dpy, root, True, ButtonPressMask, GrabModeAsync, GrabModeAsync,
		None, cursor[CurNormal]->cursor, CurrentTime);
	cpdraw();
}

static void
cpkey(XEvent *e)
{
	char buf[8], hex[8];
	KeySym ks = NoSymbol;
	int n, npal = cpnpal(), lastrow = (npal - 1) / cpcols * cpcols;
	size_t len = strlen(cpbuf);

	n = XLookupString(&e->xkey, buf, sizeof buf - 1, &ks, NULL);
	if (CLEANMASK(e->xkey.state) & ~ShiftMask)
		return;
	switch (ks) {
	case XK_Escape:
		cpclose();
		return;
	case XK_Return: case XK_KP_Enter: case XK_space:
		if (cpchoice(hex))
			cpapply(hex);
		return;
	case XK_Delete:
		cpapply("");
		return;
	case XK_BackSpace:
		if (len)
			cpbuf[len - 1] = '\0';
		break;
	case XK_Left: case XK_j:
		cpsel = (cpsel + npal) % (npal + 1);
		cpbuf[0] = '\0';
		break;
	case XK_Right: case XK_semicolon:
		cpsel = (cpsel + 1) % (npal + 1);
		cpbuf[0] = '\0';
		break;
	case XK_Up: case XK_l:
		cpsel = cpsel >= npal ? lastrow : cpsel >= cpcols ? cpsel - cpcols : npal;
		cpbuf[0] = '\0';
		break;
	case XK_Down: case XK_k: case XK_Tab:
		cpsel = cpsel >= npal ? 0 : cpsel + cpcols < npal ? cpsel + cpcols : npal;
		cpbuf[0] = '\0';
		break;
	default:
		if (n != 1 || !isxdigit((unsigned char)buf[0]) || len >= 6)
			return;
		cpbuf[len] = (char)tolower((unsigned char)buf[0]);
		cpbuf[len + 1] = '\0';
		break;
	}
	cpdraw();
}

/* A click in the panel: a swatch or the default button applies it. */
static void
cpclick(XButtonPressedEvent *ev)
{
	char hex[8];
	int r, i, cw = cpcellw();

	if (ev->button != Button1 && ev->button != Button3)
		return;
	if (ev->y < cppad || (ev->y - cppad) % (bh + cpgap) >= bh)
		return;
	r = (ev->y - cppad) / (bh + cpgap);
	if (r >= 1 && r <= cprows()) {
		if (ev->x < cppad || (ev->x - cppad) % cw >= bh + 2)
			return;
		i = (r - 1) * cpcols + (ev->x - cppad) / cw;
		if ((ev->x - cppad) / cw < cpcols && i < cpnpal()
		&& parsecolor(taskpalette[i], hex))
			cpapply(hex);
	} else if (r == cprows() + 1 && ev->x >= cppad
	&& ev->x < cppad + textwidth(" default ") + 2)
		cpapply("");
}
