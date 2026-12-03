/* See LICENSE file for copyright and license details.
 *
 * Window menu, included by dwm.c (like alttab.c).
 *
 * Button3 on a taskbar entry, a title bar or a tab, or the winmenu key
 * binding (the focused window), opens a small panel for one window: its
 * icon and title, then Minimize (Restore), Floating, Sticky, Fullscreen
 * with a check mark when on, a row of tags and a row of tasks to send it
 * to (the ones it is on framed), and Close. A click on an item or the
 * arrows plus Return run it; Escape or a click anywhere else closes the
 * panel. It takes the keyboard and the pointer while it is open. */

enum { MnHead, MnMin, MnFloat, MnSticky, MnFull, MnTag, MnTask, MnClose, MnLast };

static const int mnpad = 4, mnrowgap = 2;
static Client *mnc;              /* the window the menu is for */
static int mnx, mny, mnw, mnh;   /* panel geometry */
static int mnrow, mncol;         /* selection: item and cell (tag/task rows) */
static int mnlabelw;             /* "Tag"/"Task" column of the cell rows */
static int mncellx[MAXTASKS + 32 + 1]; /* cell edges of the row drawn last */

static Client *
mnclient(void)
{
	return mnactive ? mnc : NULL;
}

static int
mnrowy(int row)
{
	return mnpad + row * (bh + mnrowgap);
}

/* The row under panel position y, -1 for none. */
static int
mnrowat(int y)
{
	int r;

	for (r = 0; r < MnLast; r++)
		if (y >= mnrowy(r) && y < mnrowy(r) + bh)
			return r;
	return -1;
}

/* Number of cells of a cell row. */
static int
mncells(int row)
{
	return row == MnTag ? (int)NTAGS : row == MnTask ? ntasks : 0;
}

static void
mncelllabel(int row, int i, char *buf, size_t size)
{
	char label[TASKNAMELEN];

	if (row == MnTag)
		snprintf(buf, size, " %s ", tags[i]);
	else {
		truncatechars(tasknames[i], label, sizeof label, 12);
		snprintf(buf, size, " %s ", label);
	}
}

/* Edges of the cells of row into mncellx (panel coordinates). */
static void
mnlayoutcells(int row)
{
	char buf[TASKNAMELEN + 4];
	int i, n = mncells(row), x = mnpad + mnlabelw, w = 0;

	if (row == MnTag)
		for (i = 0; i < n; i++) {
			mncelllabel(row, i, buf, sizeof buf);
			w = MAX(w, textwidth(buf));
		}
	for (i = 0; i < n; i++) {
		mncellx[i] = x;
		if (row == MnTask) {
			mncelllabel(row, i, buf, sizeof buf);
			w = textwidth(buf);
		}
		x += w;
	}
	mncellx[n] = x;
}

static const char *
mnlabel(int row)
{
	switch (row) {
	case MnMin:    return mnc->minimized ? "Restore" : "Minimize";
	case MnFloat:  return "Floating";
	case MnSticky: return "Sticky";
	case MnFull:   return "Fullscreen";
	case MnTag:    return "Tag";
	case MnTask:   return "Task";
	case MnClose:  return "Close";
	}
	return "";
}

static int
mnchecked(int row)
{
	return (row == MnFloat && mnc->isfloating && !mnc->isfullscreen)
		|| (row == MnSticky && mnc->issticky)
		|| (row == MnFull && mnc->isfullscreen);
}

/* Fit the panel around its widest row, at x,y on m. */
static void
mngeometry(Monitor *m, int x, int y)
{
	int r, w = 0;

	mnlabelw = MAX(textwidth("Tag"), textwidth("Task")) + 2 * lrpad / 2 + 8;
	for (r = MnMin; r < MnLast; r++)
		if (r != MnTag && r != MnTask)
			w = MAX(w, textwidth("\xe2\x9c\x93 ") + textwidth(mnlabel(r)) + lrpad);
	mnlayoutcells(MnTag);
	w = MAX(w, mncellx[mncells(MnTag)] - mnpad);
	mnlayoutcells(MnTask);
	w = MAX(w, mncellx[mncells(MnTask)] - mnpad);
	w = MAX(w, 180);
	mnw = MIN(w + 2 * mnpad, m->ww);
	mnh = mnrowy(MnLast) - mnrowgap + mnpad;
	mnx = MAX(m->wx, MIN(x, m->wx + m->ww - mnw - 2));
	mny = MAX(m->wy, MIN(y, m->wy + m->wh - mnh - 2));
}

static void
mndrawrow(int r)
{
	char buf[TASKNAMELEN + 4], title[512];
	int w = mnw - 2 * mnpad, sel = r == mnrow, i, n, cx, cw, cur, iw = 0;

	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, w, bh, 1, 1);
	if (r == MnHead) {
		drw_setscheme(drw, scheme[SchemeSel]);
		drw_rect(drw, 0, 0, w, bh, 1, 1);
		if (mnc->icon) {
			drw_icon(drw, 4, (bh - ICONSIZE) / 2, mnc->icon, &scheme[SchemeSel][ColBg]);
			iw = ICONSIZE + icongap;
		}
		truncatepx(mnc->name, title, sizeof title, MAX(1, w - 8 - iw));
		drw_text(drw, 4 + iw, 0, w - 4 - iw, bh, 0, title, 0);
	} else if (r == MnTag || r == MnTask) {
		drw_setscheme(drw, scheme[SchemeTask]);
		drw_text(drw, 0, 0, mnlabelw, bh, lrpad / 2, mnlabel(r), 0);
		mnlayoutcells(r);
		n = mncells(r);
		for (i = 0; i < n; i++) {
			cx = mncellx[i] - mnpad;
			cw = mncellx[i + 1] - mncellx[i];
			if (cx + cw > w)
				break;
			cur = r == MnTag ? (mnc->tags & (1u << i)) != 0 : mnc->task == i;
			mncelllabel(r, i, buf, sizeof buf);
			drw_setscheme(drw, scheme[sel && i == mncol ? SchemeSel
				: cur ? SchemeTagOcc : SchemeTagEmpty]);
			drw_text(drw, cx, 0, cw, bh, 0, buf, 0);
			if (cur) {
				setaccent(mnc->task);
				drw_rect(drw, cx, 0, cw, bh, 0, 0);
			}
		}
	} else {
		if (sel) {
			drw_setscheme(drw, scheme[SchemeSel]);
			drw_rect(drw, 0, 0, w, bh, 1, 1);
		}
		snprintf(buf, sizeof buf, "%s", mnchecked(r) ? "\xe2\x9c\x93" : "");
		drw_text(drw, 0, 0, lrpad, bh, lrpad / 4, buf, 0);
		drw_text(drw, lrpad, 0, w - lrpad, bh, 2, mnlabel(r), 0);
		if (r == MnClose) {
			/* apart from the others */
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_rect(drw, 0, 0, w, 1, 1, 0);
		}
	}
	XCopyArea(dpy, drw->drawable, mnwin, drw->gc, 0, 0, w, bh, mnpad, mnrowy(r));
}

void
mndraw(void)
{
	int r;

	if (!mnactive)
		return;
	for (r = 0; r < MnLast; r++)
		mndrawrow(r);
	XSync(dpy, False);
}

void
mnclose(void)
{
	if (!mnactive)
		return;
	mnactive = 0;
	mnc = NULL;
	if (ANIMATE)
		compfadeout(mnwin);
	XUnmapWindow(dpy, mnwin);
	XUngrabPointer(dpy, CurrentTime);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
}

/* Open the menu for c with its top-left corner at x,y. */
static void
mnopen(Client *c, int x, int y)
{
	XSetWindowAttributes wa;
	int i;

	if (!c)
		return;
	lncancel();
	cpclose();
	ovclose();
	mnclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	mnc = c;
	mngeometry(c->mon, x, y);
	if (!mnwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.border_pixel = scheme[SchemeAccent][ColFg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask|PointerMotionMask;
		mnwin = XCreateWindow(dpy, root, mnx, mny, mnw, mnh, 1,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask, &wa);
		XDefineCursor(dpy, mnwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, mnwin, "dwm-menu");
	} else
		XMoveResizeWindow(dpy, mnwin, mnx, mny, mnw, mnh);
	XSetWindowBorder(dpy, mnwin, taskpixel(c->task, scheme[SchemeAccent][ColFg].pixel));
	/* the key or button that opened it may still be held: retry briefly */
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200) {
		mnc = NULL;
		return;
	}
	XGrabPointer(dpy, mnwin, True, ButtonPressMask|PointerMotionMask,
		GrabModeAsync, GrabModeAsync, None, cursor[CurNormal]->cursor, CurrentTime);
	mnrow = MnMin;
	mncol = 0;
	mnactive = 1;
	XMapRaised(dpy, mnwin);
	if (ANIMATE)
		compfadein(mnwin, 1);
	mndraw();
}

/* Key binding (arg->i 0: at the focused window) or Button3 on its title
 * bar (arg->i 1: at the pointer). */
void
winmenu(const Arg *arg)
{
	Client *c = selmon->sel;
	int x, y;

	if (!c)
		return;
	if (arg->i && getrootptr(&x, &y))
		mnopen(c, x, y);
	else
		mnopen(c, c->isfullscreen ? c->mon->wx + 20 : c->x + 10,
			c->isfullscreen ? c->mon->wy + 20 : c->y + 10);
}

/* Button3 on taskbar entry arg->i. */
static void
taskmenu(const Arg *arg)
{
	Client *c = taskentry(arg->i);
	int x, y;

	if (c && getrootptr(&x, &y))
		mnopen(c, x, y - 1);
}

/* Button3 on a tab or stacked row (arg->v: its window). */
static void
tabmenu(const Arg *arg)
{
	Client *c = (Client *)arg->v;
	int x, y;

	if (c && getrootptr(&x, &y))
		mnopen(c, x, y);
}

/* Run item row (cell col of the tag and task rows) for the menu's window. */
static void
mnrun(int row, int col)
{
	Client *c = mnc;

	mnclose();
	if (!c)
		return;
	switch (row) {
	case MnMin:
		setminimized(c, !c->minimized);
		break;
	case MnFloat:
		if (c->isfullscreen)
			break;
		if (c->isfloating && !c->isfixed)
			setsticky(c, 0);
		if (c == selmon->sel)
			selnode = NULL;
		c->isfloating = !c->isfloating || c->isfixed;
		if (c->isfloating)
			floatnatural(c);
		arrange(c->mon);
		break;
	case MnSticky:
		setsticky(c, !c->issticky);
		break;
	case MnFull:
		if (!ISVISIBLE(c))
			focusclient(c);
		setfullscreen(c, !c->isfullscreen);
		break;
	case MnTag:
		if (col < 0 || col >= (int)NTAGS)
			break;
		setsticky(c, 0);
		c->tags = 1u << col;
		focus(NULL);
		arrange(c->mon);
		break;
	case MnTask:
		if (col < 0 || col >= ntasks || col == c->task)
			break;
		setsticky(c, 0);
		c->task = col;
		focus(NULL);
		arrange(c->mon);
		break;
	case MnClose:
		closeclient(c);
		break;
	}
	drawbars();
}

/* The cell of row under panel position x, -1 for none. */
static int
mncellat(int row, int x)
{
	int i, n = mncells(row);

	mnlayoutcells(row);
	for (i = 0; i < n; i++)
		if (x >= mncellx[i] && x < mncellx[i + 1])
			return i;
	return -1;
}

void
mnclick(XButtonPressedEvent *ev)
{
	int r;

	if (ev->x < 0 || ev->y < 0 || ev->x >= mnw || ev->y >= mnh
	|| (r = mnrowat(ev->y)) <= MnHead) {
		if (ev->x < 0 || ev->y < 0 || ev->x >= mnw || ev->y >= mnh)
			mnclose(); /* outside: the grab reports it here */
		return;
	}
	if (ev->button != Button1 && ev->button != Button3)
		return;
	if (r == MnTag || r == MnTask) {
		if ((mncol = mncellat(r, ev->x)) >= 0)
			mnrun(r, mncol);
		return;
	}
	mnrun(r, 0);
}

void
mnmotion(XMotionEvent *ev)
{
	int r = mnrowat(ev->y), col = mncol;

	if (ev->x < 0 || ev->x >= mnw || r <= MnHead)
		return;
	if (r == MnTag || r == MnTask) {
		if ((col = mncellat(r, ev->x)) < 0)
			return;
	}
	if (r != mnrow || col != mncol) {
		mnrow = r;
		mncol = col;
		mndraw();
	}
}

void
mnkey(XEvent *e)
{
	KeySym ks = XKeycodeToKeysym(dpy, (KeyCode)e->xkey.keycode, 0);
	int n;

	switch (ks) {
	case XK_Escape:
		mnclose();
		return;
	case XK_Return: case XK_KP_Enter: case XK_space:
		mnrun(mnrow, mncol);
		return;
	case XK_Up:
		mnrow = mnrow <= MnMin ? MnLast - 1 : mnrow - 1;
		break;
	case XK_Down: case XK_Tab:
		mnrow = mnrow >= MnLast - 1 ? MnMin : mnrow + 1;
		break;
	case XK_Left: case XK_Right:
		if (!(n = mncells(mnrow)))
			return;
		mncol = (mncol + (ks == XK_Left ? n - 1 : 1)) % n;
		break;
	default:
		return;
	}
	if (mncol >= mncells(mnrow) && mncells(mnrow))
		mncol = mncells(mnrow) - 1;
	mndraw();
}
