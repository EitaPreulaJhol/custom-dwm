/* See LICENSE file for copyright and license details.
 *
 * Docks: panels (_NET_WM_WINDOW_TYPE_DOCK) and their struts,
 * included by dwm.c (like ipc.c). */

/* ---- docks ------------------------------------------------------------ */

/* A panel (polybar, plank, ...): _NET_WM_WINDOW_TYPE_DOCK. dwm does not
 * frame or tile it; it stays where it put itself, above the windows, and
 * its struts are kept out of the work area of the monitors they reach. */
static int
isdock(Window w)
{
	Atom type, *a;
	int format, dock = 0;
	unsigned long n, after;
	unsigned char *p = NULL;

	if (XGetWindowProperty(dpy, w, netatom[NetWMWindowType], 0, 16, False, XA_ATOM,
		&type, &format, &n, &after, &p) != Success || !p)
		return 0;
	a = (Atom *)p;
	dock = format == 32 && n > 0 && a[0] == netatom[NetWMWindowTypeDock];
	XFree(p);
	return dock;
}

static Dock *
wintodock(Window w)
{
	int i;

	for (i = 0; i < ndocks; i++)
		if (docks[i].win == w)
			return &docks[i];
	return NULL;
}

/* Read w's _NET_WM_STRUT_PARTIAL, or the older _NET_WM_STRUT (whole
 * edges), into its Dock. */
static void
dockstrut(Window w)
{
	Dock *d = wintodock(w);
	Atom type;
	int format, i;
	unsigned long n, after;
	unsigned char *p = NULL;
	long *v;

	if (!d)
		return;
	memset(d->strut, 0, sizeof d->strut);
	if (XGetWindowProperty(dpy, w, netatom[NetWMStrutPartial], 0, 12, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p
	&& format == 32 && n == 12) {
		v = (long *)p;
		for (i = 0; i < 12; i++)
			d->strut[i] = v[i];
		XFree(p);
		return;
	}
	if (p)
		XFree(p);
	p = NULL;
	if (XGetWindowProperty(dpy, w, netatom[NetWMStrut], 0, 4, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p
	&& format == 32 && n == 4) {
		v = (long *)p;
		for (i = 0; i < 4; i++)
			d->strut[i] = v[i];
		d->strut[5] = d->strut[7] = sh - 1;
		d->strut[9] = d->strut[11] = sw - 1;
	}
	if (p)
		XFree(p);
}

/* The work area of every monitor again, after a dock came, went or
 * changed its struts. */
static void
updatestruts(void)
{
	Monitor *m;

	for (m = mons; m; m = m->next) {
		updatebarpos(m);
		resizebarwin(m);
	}
	if (stateready) {
		updatesystray();
		arrange(NULL);
	}
}

void
dockadd(Window w)
{
	if (!wintodock(w)) {
		docks = erealloc(docks, (ndocks + 1) * sizeof *docks);
		memset(&docks[ndocks], 0, sizeof *docks);
		docks[ndocks++].win = w;
		XSelectInput(dpy, w, PropertyChangeMask | StructureNotifyMask);
	}
	dockstrut(w);
	XMapRaised(dpy, w);
	updatestruts();
}

/* 1 when w was a dock (unmapped or gone): its struts no longer count. */
int
dockremove(Window w)
{
	Dock *d = wintodock(w);

	if (!d)
		return 0;
	*d = docks[--ndocks];
	updatestruts();
	return 1;
}

/* Shrink m's work area (wx, wy, ww, wh) by the struts that reach it: a
 * strut is measured from the edge of the screen and only covers the
 * stretch of that edge its range gives. */
void
applystruts(Monitor *m)
{
	int i, l = 0, r = 0, t = 0, b = 0;
	long *s;

	for (i = 0; i < ndocks; i++) {
		s = docks[i].strut;
		if (s[0] > 0 && s[4] <= m->my + m->mh - 1 && s[5] >= m->my)
			l = MAX(l, (int)(s[0] - m->mx));
		if (s[1] > 0 && s[6] <= m->my + m->mh - 1 && s[7] >= m->my)
			r = MAX(r, (int)(m->mx + m->mw - (sw - s[1])));
		if (s[2] > 0 && s[8] <= m->mx + m->mw - 1 && s[9] >= m->mx)
			t = MAX(t, (int)(s[2] - m->my));
		if (s[3] > 0 && s[10] <= m->mx + m->mw - 1 && s[11] >= m->mx)
			b = MAX(b, (int)(m->my + m->mh - (sh - s[3])));
	}
	/* a strut never takes more than half the monitor */
	l = MIN(MAX(l, 0), m->mw / 2);
	r = MIN(MAX(r, 0), m->mw / 2);
	t = MIN(MAX(t, 0), m->mh / 2);
	b = MIN(MAX(b, 0), m->mh / 2);
	m->wx += l;
	m->ww -= l + r;
	m->wy += t;
	m->wh -= t + b;
}
