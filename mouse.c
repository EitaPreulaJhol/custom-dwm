/* See LICENSE file for copyright and license details.
 *
 * Moving and resizing windows with the mouse: title clicks, dragging,
 * edge snapping, resizing floating windows, and the vblank pacing of it all
 * (Present),
 * included by dwm.c (like ipc.c). */

void
titleclick(const Arg *arg)
{
	/* i3: dragging the title bar of a floating window moves it; a tiled
	 * window only needs the focus (Mod+drag is bound to movemouse). */
	if (selmon->sel && selmon->sel->isfloating && !selmon->sel->isfullscreen)
		movemouse(arg);
}

/* Wait for the drag's ButtonRelease; false when no button is held any more
 * (a _NET_WM_MOVERESIZE that arrived after a quick click). */
static int
buttonheld(void)
{
	int di;
	unsigned int mask;
	Window dummy;

	if (!XQueryPointer(dpy, root, &dummy, &dummy, &di, &di, &di, &di, &mask))
		return 0;
	return (mask & (Button1Mask|Button2Mask|Button3Mask|Button4Mask|Button5Mask)) != 0;
}

/* Tiled client under the root position x,y on m, other than c. */
static Client *
tiledat(Monitor *m, Client *c, int x, int y)
{
	Client *t;

	for (t = nexttiled(m->clients); t; t = nexttiled(t->next))
		if (t != c && !t->tabhidden
		&& x >= t->x && x < t->x + t->w && y >= t->y && y < t->y + t->h)
			return t;
	return NULL;
}

/* Drag c with the pointer. A floating window (or any window in the floating
 * layout) follows the pointer; a tiled one stays tiled and, on release,
 * swaps places with the tiled window under the pointer, or moves to the
 * monitor under it (i3 drag-to-reposition). The focus outline follows the
 * drop target while dragging. */
/* The events a move/resize drag handles; the rest wait in the queue. */
Bool
dragpred(Display *d, XEvent *ev, XPointer arg)
{
	(void)d;
	(void)arg;
	if (syncwants(ev))
		return True;
	switch (ev->type) {
	case ButtonPress:
	case ButtonRelease:
	case MotionNotify:
	case Expose:
	case ConfigureRequest:
	case MapRequest:
		return True;
	case GenericEvent:
		return (presentop >= 0 && ev->xcookie.extension == presentop)
			|| compwants(ev);
	}
	return compwants(ev);
}

void
dragmove(Client *c)
{
	int x, y, ocx, ocy, nx, ny, px = 0, py = 0, pending = 0, tiled;
	int snapped = 0, sx = 0, sy = 0, sw2 = 0, sh2 = 0;
	Client *t;
	Monitor *m;
	XEvent ev;

	if (!c || c->isfullscreen) /* no support moving fullscreen windows by mouse */
		return;
	if (c->infloat) { /* its floating container moves */
		floatdrag(c, 0);
		return;
	}
	restack(selmon);
	ocx = c->x;
	ocy = c->y;
	tiled = !c->isfloating;
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[CurMove]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!getrootptr(&x, &y) || !buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		switch(ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			continue;
		case MotionNotify:
			if (tiled)
				continue;
			px = ev.xmotion.x_root;
			py = ev.xmotion.y_root;
			pending = 1;
			if (vsyncdefer(c, ev.xmotion.time))
				continue;
			break;
		case GenericEvent:
			if (!vsyncdone(&ev))
				continue;
			break;
		case ButtonRelease: /* the final position is never dropped */
			break;
		default:
			continue;
		}
		if (pending) {
			pending = 0;
			/* dragged out of an edge snap: back to the size it had,
			 * the pointer at the same place across it */
			if (c->snapped) {
				c->snapped = 0;
				ocx = x - (x - c->x) * c->snapw / MAX(1, c->w);
				ocy = c->y;
				if (y - ocy >= c->snaph)
					ocy = y - c->snaph / 2;
				resizeclient(c, ocx, ocy, c->snapw, c->snaph);
			}
			nx = ocx + (px - x);
			ny = ocy + (py - y);
			if ((snapped = snaptarget(c, px, py, &sx, &sy, &sw2, &sh2)))
				snapshow(sx, sy, sw2, sh2);
			else
				snaphide();
			if (abs(selmon->wx - nx) < snap)
				nx = selmon->wx;
			else if (abs((selmon->wx + selmon->ww) - (nx + WIDTH(c))) < snap)
				nx = selmon->wx + selmon->ww - WIDTH(c);
			if (abs(selmon->wy - ny) < snap)
				ny = selmon->wy;
			else if (abs((selmon->wy + selmon->wh) - (ny + HEIGHT(c))) < snap)
				ny = selmon->wy + selmon->wh - HEIGHT(c);
			resize(c, nx, ny, c->w, c->h, 1);
		}
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	snaphide();
	if (snapped && !tiled && c->isfloating && !c->isfullscreen) {
		/* dropped on an edge: half, quarter or the whole work area */
		c->snapx = c->x;
		c->snapy = c->y;
		c->snapw = c->w;
		c->snaph = c->h;
		c->snapped = 1;
		layoutpass++; /* slides there */
		resizeclient(c, sx, sy, sw2, sh2);
		layoutpass--;
	}
	if (tiled) {
		x = ev.xbutton.x_root;
		y = ev.xbutton.y_root;
		m = recttomon(x, y, 1, 1);
		if (m != c->mon) {
			sendmon(c, m);
			selmon = m;
			focus(c);
			restack(m);
		} else if ((t = tiledat(m, c, x, y)))
			treeswap(m, c, t);
		return;
	}
	if ((m = recttomon(c->x, c->y, c->w, c->h)) != selmon) {
		sendmon(c, m);
		selmon = m;
		focus(NULL);
	}
}

/* ---- edge snapping ------------------------------------------------------ */

/* Where a floating window dragged with the pointer at px,py would go when
 * dropped: the pointer on a screen edge gives that half of the work area,
 * near a corner a quarter, on the top edge all of it (inside the outer
 * gaps). 0 when it is not on an edge (or edgesnap is off). */
static int
snaptarget(Client *c, int px, int py, int *x, int *y, int *w, int *h)
{
	Monitor *m = recttomon(px, py, 1, 1);
	int zone = MAX(1, edgesnap), corner = 3 * titleheight;
	int col, row, nearl, nearr, neart, nearb, ax, ay, aw, ah, hw, hh;

	if (!edgesnap || !c->isfloating || c->isfullscreen)
		return 0;
	nearl = px < m->mx + corner;
	nearr = px >= m->mx + m->mw - corner;
	neart = py < m->my + corner;
	nearb = py >= m->my + m->mh - corner;
	/* col, row: -1 left/top half, 1 right/bottom half, 0 all of it */
	if (px < m->mx + zone || px >= m->mx + m->mw - zone) {
		col = px < m->mx + zone ? -1 : 1;
		row = neart ? -1 : nearb ? 1 : 0;
	} else if (py < m->my + zone) {
		row = nearl || nearr ? -1 : 0;
		col = nearl ? -1 : nearr ? 1 : 0;
	} else if (py >= m->my + m->mh - zone && (nearl || nearr)) {
		row = 1;
		col = nearl ? -1 : 1;
	} else
		return 0;
	ax = m->wx + gappo;
	ay = m->wy + gappo;
	aw = m->ww - 2 * gappo;
	ah = m->wh - 2 * gappo;
	hw = (aw - gappx) / 2;
	hh = (ah - gappx) / 2;
	*x = col > 0 ? ax + aw - hw : ax;
	*w = col ? hw : aw;
	*y = row > 0 ? ay + ah - hh : ay;
	*h = row ? hh : ah;
	return *w > 0 && *h > 0;
}

/* The preview of an edge snap: an outline in the accent colour (the
 * focused window's task colour), input-transparent like the focus one. */
static void
snapshow(int x, int y, int w, int h)
{
	static int sx, sy, sw, sh;
	XSetWindowAttributes swa;
	XRectangle r[4];
	int t = 3;
	unsigned long px = taskpixel(selmon->sel ? selmon->sel->task : seltask,
		scheme[SchemeAccent][ColFg].pixel);

	if (!snapwin) {
		swa.override_redirect = True;
		swa.background_pixel = px;
		swa.border_pixel = 0;
		swa.event_mask = NoEventMask;
		snapwin = XCreateWindow(dpy, root, x, y, w, h, 0, CopyFromParent,
			InputOutput, CopyFromParent,
			CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &swa);
		XShapeCombineRectangles(dpy, snapwin, ShapeInput, 0, 0, NULL, 0,
			ShapeSet, Unsorted);
		XStoreName(dpy, snapwin, "dwm-snap");
	}
	if (snapmapped && x == sx && y == sy && w == sw && h == sh)
		return;
	XSetWindowBackground(dpy, snapwin, px);
	XMoveResizeWindow(dpy, snapwin, x, y, w, h);
	r[0] = (XRectangle){ 0, 0, w, t };
	r[1] = (XRectangle){ 0, h - t, w, t };
	r[2] = (XRectangle){ 0, 0, t, h };
	r[3] = (XRectangle){ w - t, 0, t, h };
	XShapeCombineRectangles(dpy, snapwin, ShapeBounding, 0, 0, r, 4,
		ShapeSet, Unsorted);
	XClearWindow(dpy, snapwin);
	if (!snapmapped) {
		XMapRaised(dpy, snapwin);
		snapmapped = 1;
		if (compon && stateready)
			compfadein(snapwin, 1);
	} else
		XRaiseWindow(dpy, snapwin);
	sx = x;
	sy = y;
	sw = w;
	sh = h;
}

static void
snaphide(void)
{
	if (!snapmapped)
		return;
	if (compon && stateready)
		compfadeout(snapwin);
	XUnmapWindow(dpy, snapwin);
	snapmapped = 0;
}

void
movemouse(const Arg *arg)
{
	(void)arg;
	dragmove(selmon->sel);
}

void
resizemouse(const Arg *arg)
{
	(void)arg;
	dragresize(selmon->sel, 0);
}

/* Resize c with the pointer from `anchor` (RLeft|RTop...), or, when it is
 * 0, from the corner/edge nearest to the pointer. */
void
dragresize(Client *c, int anchor)
{
	int x, y, ocx, ocy, ocw, och, nx, ny, nw, nh, px, py;
	int offx = 0, offy = 0, given = anchor != 0, pending = 0;
	int dl, dr, dt, db, near_left, near_right, near_top, near_bottom, edges;
	Monitor *m;
	XEvent ev;

	if (!c)
		return;
	if (c->isfullscreen) /* no support resizing fullscreen windows by mouse */
		return;
	if (c->infloat) { /* its floating container is resized */
		floatdrag(c, 1);
		return;
	}
	c->snapped = 0; /* resized: its size is its own now */
	restack(selmon);
	ocx = c->x;
	ocy = c->y;
	ocw = c->w;
	och = c->h;
	if (!getrootptr(&x, &y))
		return;

	/* Which corner/edge did the pointer grab? A click on the 5px frame
	 * border is precise; a Mod+right drag inside the window uses the
	 * nearest corner. */
	dl = x - ocx;
	dr = ocx + ocw - 1 - x;
	dt = y - ocy;
	db = ocy + och - 1 - y;
	near_left = dl <= 10;
	near_right = dr <= 10;
	near_top = dt <= 10;
	near_bottom = db <= 10;
	edges = near_left + near_right + near_top + near_bottom;
	if (anchor) {
		/* given by _NET_WM_MOVERESIZE */
	} else if (edges >= 2) {
		anchor = (near_left ? RLeft : RRight) | (near_top ? RTop : RBottom);
	} else if (edges == 1) {
		anchor = near_left ? RLeft : near_right ? RRight : near_top ? RTop : RBottom;
	} else {
		anchor = (x < ocx + ocw / 2 ? RLeft : RRight)
			| (y < ocy + och / 2 ? RTop : RBottom);
	}

	/* A tiled window keeps tiling: the dragged edges are the borders
	 * between its branch and the neighbours in the nearest containers
	 * split that way (i3), which move with the pointer. */
	if (!c->isfloating) {
		Node *l = leafof(TREE(c->mon), c), *pair[4] = { NULL };

		if (!l)
			return;
		if (anchor & (RLeft | RRight))
			treeedge(l, SplitH, (anchor & RRight) != 0, pair);
		if (anchor & (RTop | RBottom))
			treeedge(l, SplitV, (anchor & RBottom) != 0, pair + 2);
		if (!pair[0] && !pair[2])
			return;
		if (!given) {
			nx = !pair[0] ? x : anchor & RLeft ? ocx : ocx + ocw - 1;
			ny = !pair[2] ? y : anchor & RTop ? ocy : ocy + och - 1;
			XWarpPointer(dpy, None, root, 0, 0, 0, 0, nx, ny);
		}
		treedrag(c, pair);
		return;
	}

	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[CurResize]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}

	/* The moving edges follow the pointer at their current offset. A
	 * dwm binding puts the pointer on the grabbed corner/edge first; a
	 * client's _NET_WM_MOVERESIZE keeps it where the client's drag began. */
	nx = x;
	ny = y;
	if (anchor & RLeft)
		nx = ocx;
	else if (anchor & RRight)
		nx = ocx + ocw - 1;
	if (anchor & RTop)
		ny = ocy;
	else if (anchor & RBottom)
		ny = ocy + och - 1;
	if (given) {
		offx = nx - x;
		offy = ny - y;
	} else
		XWarpPointer(dpy, None, root, 0, 0, 0, 0, nx, ny);

	px = py = 0;
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		if (syncevent(&ev)) {
			/* the window drew its last size: the next one can go,
			 * unless a vblank is still to come */
			if (vsyncarmed)
				continue;
		} else switch(ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			continue;
		case MotionNotify:
			px = ev.xmotion.x_root + offx;
			py = ev.xmotion.y_root + offy;
			pending = 1;
			if (vsyncdefer(c, ev.xmotion.time))
				continue;
			break;
		case GenericEvent:
			if (!vsyncdone(&ev))
				continue;
			break;
		case ButtonRelease: /* the final size is never dropped */
			break;
		default:
			continue;
		}
		/* still drawing the last size: this one waits for its alarm */
		if (pending && ev.type != ButtonRelease && syncwaiting(c))
			continue;
		if (pending) {
			pending = 0;
			nx = ocx;
			ny = ocy;
			nw = ocw;
			nh = och;
			if (anchor & RLeft) {
				nx = px;
				nw = ocx + ocw - nx;
			} else if (anchor & RRight) {
				nw = px - ocx + 1;
			}
			if (anchor & RTop) {
				ny = py;
				nh = ocy + och - ny;
			} else if (anchor & RBottom) {
				nh = py - ocy + 1;
			}
			if (nw < 1)
				nw = 1;
			if (nh < 1)
				nh = 1;
			/* Keep the fixed edge fixed when the moving edge crosses it. */
			if (nw < 2 * c->bw + 1) {
				if (anchor & RLeft)
					nx = ocx + ocw - (2 * c->bw + 1);
				nw = 2 * c->bw + 1;
			}
			if (nh < 2 * c->bw + c->th + 1) {
				if (anchor & RTop)
					ny = ocy + och - (2 * c->bw + c->th + 1);
				nh = 2 * c->bw + c->th + 1;
			}
			resize(c, nx, ny, nw, nh, 1);
		}
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	while (XCheckMaskEvent(dpy, EnterWindowMask, &ev));
	if ((m = recttomon(c->x, c->y, c->w, c->h)) != selmon) {
		sendmon(c, m);
		selmon = m;
		focus(NULL);
	}
}

/* Interactive move/resize follows the monitor's vblank: each pointer
 * motion only records the new geometry, and it is applied when the X
 * server reports the next vblank (PresentCompleteNotify for a
 * PresentNotifyMSC request). The request goes to vsyncwin, an unmapped
 * 1x1 window moved to the centre of the monitor holding the client, so
 * the server picks that monitor's CRTC. Without Present the geometry is
 * applied at most refreshrate times per second instead. */
void
vsyncinit(void)
{
#ifdef PRESENT
	int ev, err, major = 1, minor = 0;
	XSetWindowAttributes wa;

	presentop = -1;
	if (!vsync || !XPresentQueryExtension(dpy, &presentop, &ev, &err)
	|| !XPresentQueryVersion(dpy, &major, &minor)) {
		presentop = -1;
		return;
	}
	wa.override_redirect = True;
	vsyncwin = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, CopyFromParent,
		InputOutput, CopyFromParent, CWOverrideRedirect, &wa);
	XPresentSelectInput(dpy, vsyncwin, PresentCompleteNotifyMask);
#endif /* PRESENT */
}

/* A new drag: forget the vblank requested by the previous one (its late
 * CompleteNotify no longer matches vsyncserial). */
void
vsyncreset(void)
{
	vsyncarmed = 0;
	vsynclast = 0;
}

/* Called with the time of each pointer motion of a drag: returns 1 to
 * hold the new geometry until vsyncdone(), 0 to apply it now. */
int
vsyncdefer(Client *c, Time t)
{
#ifdef PRESENT
	Monitor *m;
	int x, y;

	if (presentop >= 0) {
		if (vsyncarmed && t - vsynclast < VSYNCTIMEOUT)
			return 1;
		m = recttomon(c->x, c->y, c->w, c->h);
		x = m->mx + m->mw / 2;
		y = m->my + m->mh / 2;
		if (x != vsyncx || y != vsyncy) {
			XMoveWindow(dpy, vsyncwin, x, y);
			vsyncx = x;
			vsyncy = y;
		}
		/* divisor 1, remainder 0: the first vblank after the current one */
		XPresentNotifyMSC(dpy, vsyncwin, ++vsyncserial, 0, 1, 0);
		vsynclast = t;
		if (vsyncarmed) /* the last vblank never came (CRTC off?) */
			return 0;
		vsyncarmed = 1;
		return 1;
	}
#endif /* PRESENT */
	if (t - vsynclast <= (Time)(1000 / refreshrate))
		return 1;
	vsynclast = t;
	return 0;
}

/* Whether ev is the vblank the current drag waits for. */
int
vsyncdone(XEvent *ev)
{
#ifdef PRESENT
	XPresentCompleteNotifyEvent *ce;
	int ours = 0;

	if (presentop < 0 || ev->type != GenericEvent
	|| ev->xcookie.extension != presentop
	|| (!ev->xcookie.data && !XGetEventData(dpy, &ev->xcookie)))
		return 0;
	ce = ev->xcookie.data;
	if (ev->xcookie.evtype == PresentCompleteNotify
	&& vsyncarmed && ce->serial_number == vsyncserial) {
		vsyncarmed = 0;
		ours = 1;
	}
	XFreeEventData(dpy, &ev->xcookie);
	return ours;
#else
	(void)ev;
	return 0;
#endif /* PRESENT */
}
