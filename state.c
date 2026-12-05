/* See LICENSE file for copyright and license details.
 *
 * Restart state: every client's tags, monitor, floating geometry and
 * order, the viewed tags and the focus, kept in window properties all the
 * time so even a crashed dwm is restored,
 * included by dwm.c (like ipc.c). */

/* _DWM_CLIENT_STATE and the EWMH _NET_WM_DESKTOP of one client. Both are
 * kept up to date (not only at restart) so even a crashed dwm can be
 * restored by the next one. */
static void
setclientprops(Client *c, long order)
{
	long st[CLIENTSTATE], desk;

	st[0] = c->tags;
	st[1] = c->mon->num;
	st[2] = c->isfullscreen ? c->oldstate : c->isfloating;
	st[3] = 1000; /* was the tiling share before the container tree */
	st[4] = order;
	st[5] = c->task;
	st[6] = c->minimized;
	/* sticky changes only _NET_WM_DESKTOP: rewrite both */
	st[3] = c->issticky ? 1001 : 1000;
	if (c->statevalid && !memcmp(st, c->savedstate, sizeof st))
		return;
	memcpy(c->savedstate, st, sizeof st);
	c->statevalid = 1;
	XChangeProperty(dpy, c->win, dwmatom[DwmClientState], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)st, CLIENTSTATE);
	desk = (c->tags & TAGMASK) == TAGMASK || c->issticky ? 0xFFFFFFFFL
		: (long)(c->task * NTAGS + ffs((int)c->tags) - 1);
	XChangeProperty(dpy, c->win, netatom[NetWMDesktop], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)&desk, 1);
}

static int
readclientstate(Window w, long *st)
{
	Atom type;
	int format, ok = 0;
	unsigned long n, after;
	unsigned char *p = NULL;

	if (XGetWindowProperty(dpy, w, dwmatom[DwmClientState], 0, CLIENTSTATE,
		False, XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p) {
		/* older dwm: CLIENTSTATE1 without task (0), CLIENTSTATE2
		 * without minimized (0) */
		if (type == XA_CARDINAL && format == 32
		&& (n == CLIENTSTATE || n == CLIENTSTATE2 || n == CLIENTSTATE1)) {
			memset(st, 0, CLIENTSTATE * sizeof(long));
			memcpy(st, p, n * sizeof(long));
			ok = 1;
		}
		XFree(p);
	}
	return ok;
}

/* What monitor m shows inside task t: live for the active task. */
static TaskView
taskviewof(Monitor *m, int t)
{
	TaskView tv;

	if (t != seltask)
		return m->taskview[t];
	tv.tagset[0] = m->tagset[0];
	tv.tagset[1] = m->tagset[1];
	tv.seltags = m->seltags;
	tv.sel = m->sel ? m->sel->win : 0;
	return tv;
}

/* Tasks, monitor tags, layouts, factors and the focused clients on the root
 * window (_DWM_STATE), client tags/task/floating/order on each client, plus
 * the EWMH desktop properties. Only changed values are written. The task
 * labels live in ~/.dwm/tasks (savetasks()). */
void
savestate(void)
{
	static long *prev;
	static size_t prevn;
	static long prevdesk = -1;
	Monitor *m;
	Client *c;
	TaskView tv;
	long *buf, order, desk;
	size_t n, k, nmons = 0;
	int task, treechanged;

	if (!stateready || cleaningup || !selmon)
		return;
	for (m = mons; m; m = m->next)
		nmons++;
	n = STATEHEAD + nmons * (MONSTATE + ntasks * VIEWSTATE);
	buf = ecalloc(n, sizeof(long));
	buf[0] = STATEMAGIC;
	buf[1] = NTAGS;
	buf[2] = nmons;
	buf[3] = selmon->num;
	buf[4] = ntasks;
	buf[5] = seltask;
	buf[6] = prevtask;
	k = STATEHEAD;
	for (m = mons; m; m = m->next) {
		buf[k++] = m->num;
		buf[k++] = m->showbar;
		for (task = 0; task < ntasks; task++) {
			tv = taskviewof(m, task);
			buf[k++] = tv.seltags;
			buf[k++] = tv.tagset[0];
			buf[k++] = tv.tagset[1];
			buf[k++] = (long)tv.sel;
		}
		for (order = 0, c = m->clients; c; c = c->next, order++)
			setclientprops(c, order);
	}
	if (n != prevn || memcmp(buf, prev, n * sizeof(long))) {
		XChangeProperty(dpy, root, dwmatom[DwmState], XA_CARDINAL, 32,
			PropModeReplace, (unsigned char *)buf, n);
		free(prev);
		prev = buf;
		prevn = n;
	} else
		free(buf);
	treechanged = savetrees();
	desk = seltask * NTAGS + curtag(selmon);
	if (desk != prevdesk) {
		XChangeProperty(dpy, root, netatom[NetCurrentDesktop], XA_CARDINAL, 32,
			PropModeReplace, (unsigned char *)&desk, 1);
		prevdesk = desk;
	}
	ipcstatechanged(treechanged);
}

/* A tag's layout from a dwm before the container tree (dwm1/dwm2 state):
 * the layout it showed becomes the layout of its workspace tree. The old
 * layouts were tile, tilev, monocle, tabbed and floating. */
static void
loadtagstate(Monitor *m, unsigned int idx, const long *st)
{
	static const int map[] = { SplitH, SplitV, Stacked, Tabbed, SplitH };
	long l = st[1 + (st[0] & 1)];

	if (l >= 0 && l < (long)LENGTH(map) && m->trees[idx]) {
		m->trees[idx]->layout = map[l];
		if (map[l] == SplitH || map[l] == SplitV)
			m->trees[idx]->lastsplit = map[l];
	}
}

static void
loadview(TaskView *tv, long seltags, long tagset0, long tagset1, long sel)
{
	tv->seltags = seltags & 1;
	if (tagset0 & TAGMASK)
		tv->tagset[0] = tagset0 & TAGMASK;
	if (tagset1 & TAGMASK)
		tv->tagset[1] = tagset1 & TAGMASK;
	tv->sel = (Window)sel;
}

/* Apply _DWM_STATE to the monitors before scan() adopts the clients. The
 * "dwm1" state of a dwm without tasks is read as task 0. */
void
loadstate(void)
{
	Atom type;
	int format, task, savedtasks, v1, tagstate;
	unsigned long n, after, k, monlen, head;
	unsigned char *p = NULL;
	long *st, nmons, i;
	unsigned int t;
	Monitor *m;

	if (XGetWindowProperty(dpy, root, dwmatom[DwmState], 0, 1 << 20, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) != Success || !p)
		return;
	st = (long *)p;
	if (type != XA_CARDINAL || format != 32 || n < STATEHEAD1
	|| (st[0] != STATEMAGIC && st[0] != STATEMAGIC2 && st[0] != STATEMAGIC1)
	|| st[1] != (long)NTAGS
	|| (st[0] != STATEMAGIC1 && (n < STATEHEAD || st[4] < 1 || st[4] > MAXTASKS))) {
		XFree(p);
		return;
	}
	v1 = st[0] == STATEMAGIC1;
	tagstate = st[0] == STATEMAGIC ? 0 : TAGSTATE; /* dwm3: in _DWM_TREE */
	nmons = st[2];
	loadedselmon = (int)st[3];
	savedtasks = v1 ? 1 : (int)st[4];
	head = v1 ? STATEHEAD1 : STATEHEAD;
	monlen = v1 ? MONSTATE1 + TAGSTATE * NTAGS
		: MONSTATE + savedtasks * (VIEWSTATE + tagstate * NTAGS);
	if (!v1) {
		seltask = st[5] >= 0 && st[5] < ntasks ? (int)st[5] : 0;
		prevtask = st[6] >= 0 && st[6] < ntasks ? (int)st[6] : seltask;
	}
	k = head;
	for (i = 0; i < nmons && k + monlen <= n; i++, k += monlen) {
		for (m = mons; m && m->num != st[k]; m = m->next);
		if (!m)
			continue;
		if (v1) {
			loadview(&m->taskview[0], st[k + 1], st[k + 2], st[k + 3], st[k + 4]);
			m->showbar = st[k + 5] ? 1 : 0;
			for (t = 0; t < NTAGS; t++)
				loadtagstate(m, t, st + k + MONSTATE1 + t * TAGSTATE);
		} else {
			const long *vs = st + k + MONSTATE;
			const long *ts = vs + savedtasks * VIEWSTATE;

			m->showbar = st[k + 1] ? 1 : 0;
			for (task = 0; task < savedtasks && task < ntasks; task++) {
				loadview(&m->taskview[task], vs[task * VIEWSTATE],
					vs[task * VIEWSTATE + 1], vs[task * VIEWSTATE + 2],
					vs[task * VIEWSTATE + 3]);
				for (t = 0; tagstate && t < NTAGS; t++)
					loadtagstate(m, task * NTAGS + t,
						ts + (task * NTAGS + t) * TAGSTATE);
			}
		}
		/* the active task's view is the monitor's live state */
		m->tagset[0] = m->taskview[seltask].tagset[0];
		m->tagset[1] = m->taskview[seltask].tagset[1];
		m->seltags = m->taskview[seltask].seltags;
		if (m->num >= 0 && m->num < (int)LENGTH(loadedsel))
			loadedsel[m->num] = m->taskview[seltask].sel;
		updatebarpos(m);
	}
	XFree(p);
}

/* After scan(): give the focus back to the clients focused before. */
static void
restorefocus(void)
{
	Monitor *m;
	Client *c;

	for (m = mons; m; m = m->next) {
		if (m->num < 0 || m->num >= (int)LENGTH(loadedsel) || !loadedsel[m->num])
			continue;
		if ((c = wintoclient(loadedsel[m->num])) && c->mon == m && ISVISIBLE(c)) {
			detachstack(c);
			attachstack(c);
			m->sel = c;
		}
	}
	for (m = mons; m && m->num != loadedselmon; m = m->next);
	if (m)
		selmon = m;
	focus(selmon->sel);
	arrange(NULL);
}
