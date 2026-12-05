/* See LICENSE file for copyright and license details.
 *
 * Tasks: groups of workspaces, ~/.dwm/tasks, and the bar prompt that
 * names them,
 * included by dwm.c (like ipc.c). */

/* ~/.dwm/tasks: one task label per line, read at startup. */
static int
taskspath(char *path, size_t size, const char *suffix)
{
	const char *home = getenv("HOME");

	if (!home || !*home)
		return 0;
	return snprintf(path, size, "%s/.dwm/tasks%s", home, suffix) < (int)size;
}

/* Copy a label, cut at a UTF-8 character boundary. */
static void
copytaskname(char *dst, const char *src)
{
	size_t n = strlen(src);

	if (n > TASKNAMELEN - 1) {
		n = TASKNAMELEN - 1;
		while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80)
			n--;
	}
	memcpy(dst, src, n);
	dst[n] = '\0';
}

void
loadtasks(void)
{
	char path[PATH_MAX], line[256], hex[8], *tab;
	FILE *f;
	size_t l;
	unsigned int i;

	tasknames = ecalloc(MAXTASKS, sizeof *tasknames);
	memset(taskcolors, 0, sizeof taskcolors);
	ntasks = 0;
	if (taskspath(path, sizeof path, "") && (f = fopen(path, "r"))) {
		while (ntasks < MAXTASKS && fgets(line, sizeof line, f)) {
			l = strcspn(line, "\r\n");
			line[l] = '\0';
			/* "label<TAB>#rrggbb": the task's border colour */
			hex[0] = '\0';
			if ((tab = strrchr(line, '\t')) && parsecolor(tab + 1, hex))
				*tab = '\0';
			else
				hex[0] = '\0';
			if (*line) {
				memcpy(taskcolors[ntasks].hex, hex, sizeof hex);
				copytaskname(tasknames[ntasks++], line);
			}
		}
		fclose(f);
	}
	for (i = 0; !ntasks && i < LENGTH(deftasks) && i < MAXTASKS; i++)
		copytaskname(tasknames[i], deftasks[i]);
	if (!ntasks)
		ntasks = i;
	if (!ntasks)
		copytaskname(tasknames[ntasks++], "1");
	seltask = prevtask = 0;
}

/* Written atomically so a crash never leaves a half file. */
void
savetasks(void)
{
	char path[PATH_MAX], tmp[PATH_MAX], suffix[32], *slash;
	FILE *f;
	int i, ok;

	snprintf(suffix, sizeof suffix, ".%ld", (long)getpid());
	if (!taskspath(path, sizeof path, "") || !taskspath(tmp, sizeof tmp, suffix))
		return;
	if ((slash = strrchr(path, '/'))) {
		*slash = '\0';
		mkdir(path, 0755);
		*slash = '/';
	}
	if (!(f = fopen(tmp, "w"))) {
		fprintf(stderr, "dwm: cannot write %s: %s\n", tmp, strerror(errno));
		return;
	}
	for (i = 0; i < ntasks; i++)
		fprintf(f, "%s%s%s\n", tasknames[i], taskcolors[i].hex[0] ? "\t" : "",
			taskcolors[i].hex);
	ok = !ferror(f);
	if (fclose(f) || !ok || rename(tmp, path) == -1) {
		fprintf(stderr, "dwm: cannot write %s: %s\n", path, strerror(errno));
		unlink(tmp);
	}
}

/* EWMH desktops: every tag of every task, desktop = task * NTAGS + tag,
 * named "<task>:<tag>". */
void
updatedesktops(void)
{
	long ndesk = ntasks * NTAGS;
	size_t size = ndesk * (TASKNAMELEN + 16), len = 0;
	char *names = ecalloc(1, size);
	int t;
	unsigned int i;

	XChangeProperty(dpy, root, netatom[NetNumberOfDesktops], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)&ndesk, 1);
	for (t = 0; t < ntasks; t++)
		for (i = 0; i < NTAGS; i++)
			len += snprintf(names + len, size - len, "%s:%s", tasknames[t], tags[i]) + 1;
	XChangeProperty(dpy, root, netatom[NetDesktopNames],
		XInternAtom(dpy, "UTF8_STRING", False), 8,
		PropModeReplace, (unsigned char *)names, len);
	free(names);
}

/* Make task t the active one on every monitor. Each monitor keeps, per
 * task, its viewed tags and its focused window. */
void
switchtask(int t)
{
	Monitor *m;
	Client *c;
	TaskView *tv;

	if (t < 0 || t >= ntasks || t == seltask)
		return;
	if (selmon->sel)
		unfocus(selmon->sel, 0);
	for (m = mons; m; m = m->next) {
		tv = &m->taskview[seltask];
		tv->tagset[0] = m->tagset[0];
		tv->tagset[1] = m->tagset[1];
		tv->seltags = m->seltags;
		tv->sel = m->sel ? m->sel->win : 0;
	}
	prevtask = seltask;
	seltask = t;
	for (m = mons; m; m = m->next) {
		tv = &m->taskview[t];
		m->tagset[0] = tv->tagset[0];
		m->tagset[1] = tv->tagset[1];
		m->seltags = tv->seltags;
		c = tv->sel ? wintoclient(tv->sel) : NULL;
		if (!c || c->mon != m || !ISVISIBLE(c)) {
			/* sticky windows only when nothing else is there */
			for (c = m->stack; c && (!ISVISIBLE(c) || c->issticky); c = c->snext);
			if (!c)
				for (c = m->stack; c && !ISVISIBLE(c); c = c->snext);
		}
		if (c) {
			detachstack(c);
			attachstack(c);
		}
		m->sel = c;
	}
	arrange(NULL);
	focus(selmon->sel);
}

void
viewtask(const Arg *arg)
{
	if (arg->i == seltask) {
		/* the active task again: back and forth, like the tags */
		if (taskbackandforth && prevtask != seltask)
			switchtask(prevtask);
		return;
	}
	switchtask(arg->i);
}

void
cycletask(const Arg *arg)
{
	switchtask(((seltask + arg->i) % ntasks + ntasks) % ntasks);
}

void
lasttask(const Arg *arg)
{
	(void)arg;
	switchtask(prevtask);
}

/* Move the focused window to another task, keeping its tags. */
void
movetotask(const Arg *arg)
{
	Client *c = selmon->sel;
	Node *n;

	if (!c || arg->i < 0 || arg->i >= ntasks || arg->i == c->task)
		return;
	if ((n = selcont())) {
		contsend(n, arg->i, c->tags);
		return;
	}
	setsticky(c, 0);
	c->task = arg->i;
	focus(NULL);
	arrange(c->mon);
}

/* Open a task slot at pos: later tasks, their windows and per-task state
 * move up by one. */
void
taskinsert(int pos)
{
	Monitor *m;
	Client *c;
	unsigned int from = pos * NTAGS, cnt = (ntasks - pos) * NTAGS, i;

	cpclose();
	memmove(tasknames + pos + 1, tasknames + pos, (ntasks - pos) * sizeof *tasknames);
	memmove(taskcolors + pos + 1, taskcolors + pos, (ntasks - pos) * sizeof *taskcolors);
	memset(&taskcolors[pos], 0, sizeof taskcolors[pos]);
	for (m = mons; m; m = m->next) {
		memmove(m->taskview + pos + 1, m->taskview + pos,
			(ntasks - pos) * sizeof *m->taskview);
		memset(&m->taskview[pos], 0, sizeof m->taskview[pos]);
		m->taskview[pos].tagset[0] = m->taskview[pos].tagset[1] = 1;
		/* the slots past the last task hold empty trees */
		for (i = 0; i < NTAGS; i++)
			nodefree(m->trees[ntasks * NTAGS + i]);
		memmove(m->trees + from + NTAGS, m->trees + from, cnt * sizeof *m->trees);
		for (i = 0; i < NTAGS; i++)
			initpertag(m, from + i);
		for (c = m->clients; c; c = c->next)
			if (c->task >= pos)
				c->task++;
	}
	ntasks++;
	if (seltask >= pos)
		seltask++;
	if (prevtask >= pos)
		prevtask++;
}

/* Close the slot of task pos, which must have no windows and not be the
 * active task. */
void
taskremove(int pos)
{
	Monitor *m;
	Client *c;
	unsigned int from = pos * NTAGS, cnt = (ntasks - pos - 1) * NTAGS, i;

	cpclose();
	memmove(tasknames + pos, tasknames + pos + 1, (ntasks - pos - 1) * sizeof *tasknames);
	taskcolorfree(pos);
	memmove(taskcolors + pos, taskcolors + pos + 1, (ntasks - pos - 1) * sizeof *taskcolors);
	memset(&taskcolors[ntasks - 1], 0, sizeof taskcolors[ntasks - 1]);
	for (m = mons; m; m = m->next) {
		memmove(m->taskview + pos, m->taskview + pos + 1,
			(ntasks - pos - 1) * sizeof *m->taskview);
		for (i = 0; i < NTAGS; i++)
			nodefree(m->trees[from + i]);
		memmove(m->trees + from, m->trees + from + NTAGS, cnt * sizeof *m->trees);
		for (i = 0; i < NTAGS; i++)
			initpertag(m, (ntasks - 1) * NTAGS + i);
		memset(&m->taskview[ntasks - 1], 0, sizeof m->taskview[ntasks - 1]);
		m->taskview[ntasks - 1].tagset[0] = m->taskview[ntasks - 1].tagset[1] = 1;
		for (c = m->clients; c; c = c->next)
			if (c->task > pos)
				c->task--;
	}
	ntasks--;
	if (seltask > pos)
		seltask--;
	if (prevtask > pos)
		prevtask--;
	else if (prevtask == pos)
		prevtask = seltask;
}

/* A new task right after the active one, named with the lowest free
 * number; the bar then asks for its label (Escape keeps the number). */
void
newtask(const Arg *arg)
{
	char name[16];
	int n, t, used, pos = seltask + 1;

	(void)arg;
	if (ntasks >= MAXTASKS)
		return;
	for (n = 1; ; n++) {
		snprintf(name, sizeof name, "%d", n);
		for (used = 0, t = 0; t < ntasks && !used; t++)
			used = !strcmp(tasknames[t], name);
		if (!used)
			break;
	}
	taskinsert(pos);
	copytaskname(tasknames[pos], name);
	savetasks();
	updatedesktops();
	switchtask(pos);
	renametask(&(Arg){ .i = pos });
}

/* Remove the active task; its windows go, with their tags, to the
 * neighbouring task, which becomes the active one. */
void
deltask(const Arg *arg)
{
	Monitor *m;
	Client *c;
	int t = seltask, dest = seltask > 0 ? seltask - 1 : 1;

	(void)arg;
	if (ntasks <= 1)
		return;
	switchtask(dest);
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->task == t)
				c->task = dest;
	taskremove(t);
	savetasks();
	updatedesktops();
	arrange(NULL);
	focus(NULL);
}

/* Edit a task's label in place, in its bar cell; the keyboard is grabbed
 * until Return (keep, empty = unchanged) or Escape (cancel). */
void
renametask(const Arg *arg)
{
	int t = arg->i < 0 ? seltask : arg->i, i;

	if (t >= ntasks)
		return;
	cpclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	/* the key that started the prompt may still be held: retry briefly */
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	renaming = t;
	promptbuf[0] = '\0';
	if (xic)
		XSetICFocus(xic);
	drawbars();
}

void
promptend(int commit)
{
	char *s = promptbuf, *e;

	if (renaming < 0)
		return;
	/* trim the label */
	while (*s == ' ')
		s++;
	for (e = s + strlen(s); e > s && e[-1] == ' '; e--);
	*e = '\0';
	if (commit && *s && renaming < ntasks && strcmp(tasknames[renaming], s)) {
		copytaskname(tasknames[renaming], s);
		savetasks();
		updatedesktops();
	}
	renaming = -1;
	promptbuf[0] = '\0';
	if (xic)
		XUnsetICFocus(xic);
	XUngrabKeyboard(dpy, CurrentTime);
	drawbars();
}

void
promptkey(XEvent *e)
{
	XKeyEvent *ev = &e->xkey;
	char buf[64];
	KeySym ksym = NoSymbol;
	Status status;
	size_t len, cur;
	int n;

	if (XFilterEvent(e, None))
		return;
	if (xic)
		n = Xutf8LookupString(xic, ev, buf, sizeof buf - 1, &ksym, &status);
	else
		n = XLookupString(ev, buf, sizeof buf - 1, &ksym, NULL);
	if (n < 0)
		n = 0;
	buf[n] = '\0';
	cur = strlen(promptbuf);
	if (ev->state & ControlMask) {
		if (ksym == XK_u || ksym == XK_U)
			promptbuf[0] = '\0';
		else if (ksym == XK_g || ksym == XK_bracketleft)
			promptend(0);
		else if (ksym == XK_m || ksym == XK_j)
			promptend(1);
		else
			return;
		drawbars();
		return;
	}
	switch (ksym) {
	case XK_Return:
	case XK_KP_Enter:
		promptend(1);
		return;
	case XK_Escape:
		promptend(0);
		return;
	case XK_BackSpace:
		/* drop one UTF-8 character */
		while (cur > 0 && ((unsigned char)promptbuf[--cur] & 0xC0) == 0x80);
		promptbuf[cur] = '\0';
		break;
	default:
		if (!n || (unsigned char)buf[0] < 0x20 || buf[0] == 0x7f)
			return;
		len = strlen(buf);
		if (cur + len > TASKNAMELEN - 1)
			return;
		memcpy(promptbuf + cur, buf, len + 1);
		break;
	}
	drawbars();
}
