/* See LICENSE file for copyright and license details.
 *
 * Swallowing: a window started from a terminal takes its place,
 * included by dwm.c (like ipc.c). */

/* ---- swallowing ------------------------------------------------------- */

/* _NET_WM_PID of w, 0 when it has none. */
static pid_t
winpid(Window w)
{
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *p = NULL;
	pid_t pid = 0;

	if (XGetWindowProperty(dpy, w, netatom[NetWMPid], 0, 1, False, XA_CARDINAL,
		&type, &format, &n, &after, &p) == Success && p) {
		if (format == 32 && n == 1)
			pid = (pid_t)*(long *)p;
		XFree(p);
	}
	return pid;
}

/* The parent of process pid (from /proc), 0 when unknown. */
static pid_t
parentpid(pid_t pid)
{
	char path[64], buf[512], *s;
	FILE *f;
	size_t n;
	int ppid = 0;

	snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
	if (!(f = fopen(path, "r")))
		return 0;
	n = fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	buf[n] = '\0';
	/* pid (comm) state ppid ...: comm may hold spaces and parentheses */
	if (!(s = strrchr(buf, ')')) || sscanf(s + 1, " %*c %d", &ppid) != 1)
		return 0;
	return (pid_t)ppid;
}

/* Whether process pid descends from process anc. */
static int
descends(pid_t pid, pid_t anc)
{
	int i;

	for (i = 0; i < 64 && pid > 1; i++)
		if ((pid = parentpid(pid)) == anc)
			return 1;
	return 0;
}

static int
classin(const char *class, const char *const *list, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!strcasecmp(class, list[i]))
			return 1;
	return 0;
}

/* The terminal (swallowterms[]) whose process started the new window c,
 * which then takes its place; NULL when c is not swallowing anything:
 * terminals, noswallow[] classes, floating windows (unless
 * swallowfloating) and windows without _NET_WM_PID keep to themselves. */
Client *
swallowterm(Client *c)
{
	Monitor *m;
	Client *t;

	if (!c->pid || !LENGTH(swallowterms) || (c->isfloating && !swallowfloating)
	|| c->issticky || classin(c->class, swallowterms, LENGTH(swallowterms))
	|| classin(c->class, noswallow, LENGTH(noswallow)))
		return NULL;
	for (m = mons; m; m = m->next)
		for (t = m->stack; t; t = t->snext)
			if (t != c && t->pid && !t->swallowing && !t->isfullscreen
			&& classin(t->class, swallowterms, LENGTH(swallowterms))
			&& descends(c->pid, t->pid))
				return t;
	return NULL;
}

/* The leaf of c in any workspace tree of its monitor. */
static Node *
clientleaf(Client *c)
{
	unsigned int i;
	Node *l;

	for (i = 0; c->mon && i < MAXTASKS * NTAGS; i++)
		if ((l = leafof(c->mon->trees[i], c)))
			return l;
	return NULL;
}

/* c takes the place of the terminal t, which is hidden (out of the
 * client lists, the taskbar and the switcher) until c goes. */
void
swallow(Client *t, Client *c)
{
	Node *lt = clientleaf(t);

	if (lt) {
		if (!c->isfloating && !clientleaf(c)) {
			lt->c = c;
			lt->win = c->win;
		} else
			noderemove(lt);
	}
	if (t->isfloating && c->isfloating && !c->isfullscreen)
		resize(c, t->x, t->y, t->w, t->h, 0);
	c->swallowing = t;
	if (t == mnclient())
		mnclose();
	detach(t);
	detachstack(t);
	if (selmon->sel == t)
		selmon->sel = NULL;
	if (t->mapped) {
		if (ANIMATE)
			compfadeout(t->frame);
		XUnmapWindow(dpy, t->frame);
		t->mapped = 0;
	}
	setclientstate(t, IconicState);
	XChangeProperty(dpy, c->win, dwmatom[DwmSwallowed], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *)&t->win, 1);
	updateclientlist();
}

/* c goes: the terminal it swallowed is back, in c's place. */
void
unswallow(Client *c)
{
	Client *t = c->swallowing;
	Node *l;

	if (!t)
		return;
	c->swallowing = NULL;
	t->mon = c->mon;
	t->tags = c->tags;
	t->task = c->task;
	t->minimized = 0;
	if ((l = clientleaf(c))) {
		l->c = t;
		l->win = t->win;
		t->isfloating = 0;
	}
	attach(t);
	attachstack(t);
	setclientstate(t, NormalState);
	updatetitle(t);
}

/* The hidden terminal swallowed by c went away on its own. */
void
swallowgone(Client *c, int destroyed)
{
	Client *t = c->swallowing;

	c->swallowing = NULL;
	if (!destroyed)
		XDeleteProperty(dpy, c->win, dwmatom[DwmSwallowed]);
	t->mon = c->mon;
	t->task = c->task;
	t->tags = c->tags;
	attach(t);
	attachstack(t);
	unmanage(t, destroyed);
}

/* The hidden terminal w and, in *by, the window that swallowed it. */
Client *
wintoswallowed(Window w, Client **by)
{
	Monitor *m;
	Client *c;

	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->swallowing && c->swallowing->win == w) {
				*by = c;
				return c->swallowing;
			}
	return NULL;
}

/* After a restart: windows that had swallowed a terminal (_DWM_SWALLOWED)
 * hide it again. */
static void
swallowrestore(void)
{
	Monitor *m;
	Client *c, *t, *next;
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *p;
	Window w;

	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = next) {
			next = c->next;
			p = NULL;
			if (XGetWindowProperty(dpy, c->win, dwmatom[DwmSwallowed], 0, 1, False,
				XA_WINDOW, &type, &format, &n, &after, &p) != Success || !p)
				continue;
			w = format == 32 && n == 1 ? *(Window *)p : None;
			XFree(p);
			if ((t = wintoclient(w)) && t->win == w && t != c && !t->swallowing
			&& !c->swallowing) {
				if (t == next)
					next = t->next;
				swallow(t, c);
			}
		}
}
