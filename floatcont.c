/* See LICENSE file for copyright and license details.
 *
 * Floating containers (i3's floating toggle on a focused container),
 * included by dwm.c (like ipc.c).
 *
 * Mod+space with a container focused (Mod+a) floats the whole container:
 * it leaves the workspace tree with its layout and children and is laid
 * out in a rectangle of its own above the tiled windows (its size, at most
 * floatmaxw x floatmaxh, centred on the work area). Its windows are
 * floating (c->isfloating) and members (c->infloat): split, layout, focus,
 * focus parent and resize mode act inside it like in the tree, while
 * dragging, moving or resizing any of them (mouse, move mode, Mod+Shift+
 * arrows) moves or resizes the whole container. A new window opens in it
 * while one of its windows has the focus. Mod+space on the container puts
 * it back into the tree, after the focused tiled window; on one of its
 * windows it tiles that window alone.
 *
 * Each workspace root keeps its floating containers as the children of
 * root->floats, a holder without parent: a container left empty is pruned
 * and the holder stays, and they go with the root when tasks are added or
 * removed and across restarts (_DWM_TREE). */

/* The holder of the floating containers of the workspace tree root. */
static Node *
treefloats(Node *root)
{
	if (!root->floats)
		root->floats = nodenew(0);
	return root->floats;
}

/* Next node of a preorder walk of the subtree top (NULL past its end). */
static Node *
nodewalkin(Node *n, Node *top)
{
	if (n->first)
		return n->first;
	for (; n && n != top; n = n->parent)
		if (n->next)
			return n->next;
	return NULL;
}

/* The leaf of a member of a floating container, wherever it is. */
Node *
floatleaf(Client *c)
{
	unsigned int i;
	Node *l;

	if (!c || !c->infloat || !c->mon)
		return NULL;
	for (i = 0; i < MAXTASKS * NTAGS; i++)
		if (c->mon->trees[i] && c->mon->trees[i]->floats
		&& (l = leafof(c->mon->trees[i]->floats, c)))
			return l;
	return NULL;
}

/* The floating container n is in (n itself when it is one), or NULL. */
Node *
floatrootof(Node *n)
{
	for (; n && !n->isfloat; n = n->parent);
	return n;
}

/* The leaf of c in the tree that lays it out: its floating container's,
 * or the shown workspace's. */
Node *
cleaf(Client *c)
{
	if (!c || !c->mon)
		return NULL;
	return c->infloat ? floatleaf(c) : leafof(TREE(c->mon), c);
}

/* Is c a member of a floating container of the workspace m shows? */
static int
floatbelongs(Monitor *m, Client *c)
{
	return c->mon == m && c->task == seltask
		&& (c->tags & m->tagset[m->seltags])
		&& c->infloat && c->isfloating && !c->issticky;
}

/* The floating containers' side of treesync(): leaves of windows that
 * left (or were tiled, moved to another workspace, made sticky) go, and
 * their windows are plain floating ones again; leaves restored by a
 * restart get their window; a new tiled window of the workspace joins the
 * floating container of the window focused before it, after that one. */
void
floatsync(Monitor *m)
{
	static Node **leaves;
	static int cap;
	Node *h = TREE(m)->floats, *n, *after;
	Client *c, *s;
	int k = 0, i;

	if (!h)
		return;
	for (n = h; n; n = nodewalkin(n, h))
		if (n->leaf) {
			if (k >= cap) {
				cap = cap ? cap * 2 : 32;
				leaves = erealloc(leaves, cap * sizeof *leaves);
			}
			leaves[k++] = n;
		}
	for (i = 0; i < k; i++) {
		n = leaves[i];
		if (!n->c) {
			if ((c = wintoclient(n->win)) && c->win == n->win && !c->infloat) {
				n->c = c;
				c->infloat = 1;
			} else if (!stateready && !c)
				continue; /* not adopted yet */
			else {
				noderemove(n);
				continue;
			}
		}
		if (!floatbelongs(m, c = n->c)) {
			noderemove(n);
			c->infloat = 0;
		}
	}
	if (!stateready || !h->first)
		return;
	for (c = m->clients; c; c = c->next) {
		if (!treebelongs(m, c) || leafof(TREE(m), c))
			continue;
		/* the window focused before c (focus already went to c) */
		for (s = m->stack; s; s = s->snext)
			if (s != c && ISVISIBLE(s)
			&& !(treebelongs(m, s) && !leafof(TREE(m), s)))
				break;
		if (!s || !s->infloat || !(after = leafof(h, s)))
			continue;
		n = nodenew(1);
		n->c = c;
		n->win = c->win;
		n->fact = nodemeanfact(after->parent);
		nodeinsert(after->parent, n, after);
		c->isfloating = 1;
		c->infloat = 1;
	}
}

/* treeprepare() for the floating containers: which windows are shown,
 * which are behind another tab. */
void
floatprepare(Monitor *m)
{
	Node *f;

	if (!TREE(m)->floats)
		return;
	for (f = TREE(m)->floats->first; f; f = f->next) {
		treepresent(f);
		treeshow(f, 1, 0);
	}
}

/* Lay out each floating container of the workspace m shows in its own
 * rectangle (after the tiled windows: arrangemon()). */
void
floatarrange(Monitor *m)
{
	Node *f;

	if (!TREE(m)->floats)
		return;
	for (f = TREE(m)->floats->first; f; f = f->next)
		if (f->present)
			treelayout(m, f, f->fx, f->fy, f->fw, f->fh);
}

/* restack(): the floating window c below wc->sibling; a member brings its
 * whole container along (its title strips on top, then its windows), once
 * per pass `gen`. */
void
floatstack(Monitor *m, Client *c, XWindowChanges *wc, unsigned int gen)
{
	Node *f, *n;

	(void)m;
	if (!c->infloat || !(f = floatrootof(floatleaf(c)))) {
		XConfigureWindow(dpy, c->frame, CWSibling|CWStackMode, wc);
		wc->sibling = c->frame;
		return;
	}
	if (f->stackgen == gen)
		return;
	f->stackgen = gen;
	for (n = f; n; n = nodewalkin(n, f))
		if (!n->leaf && n->decomapped) {
			XConfigureWindow(dpy, n->deco, CWSibling|CWStackMode, wc);
			wc->sibling = n->deco;
		}
	/* the focused window first: the outline sits right above it */
	if ((n = leafof(f, selmon->sel)) && ISVISIBLE(n->c)) {
		XConfigureWindow(dpy, n->c->frame, CWSibling|CWStackMode, wc);
		wc->sibling = n->c->frame;
	}
	for (n = f; n; n = nodewalkin(n, f))
		if (n->leaf && n->c && n->c != selmon->sel && ISVISIBLE(n->c)) {
			XConfigureWindow(dpy, n->c->frame, CWSibling|CWStackMode, wc);
			wc->sibling = n->c->frame;
		}
}

/* Float the container n of the shown tree: out of the tree with its
 * children, its size (at most floatmaxw x floatmaxh), centred. */
void
floatcontainer(Node *n)
{
	Monitor *m = selmon;
	Node *p = n->parent, *t;
	int w = n->w, h = n->h;

	if (!p || n->leaf)
		return;
	nodeunlink(n);
	nodeprune(p);
	if (w < FLOATMIN || h < FLOATMIN) {
		w = m->ww / 2;
		h = m->wh / 2;
	}
	if (floatmaxw > 0)
		w = MIN(w, floatmaxw);
	if (floatmaxh > 0)
		h = MIN(h, floatmaxh);
	w = MIN(w, m->ww - 2 * gappo);
	h = MIN(h, m->wh - 2 * gappo);
	n->isfloat = 1;
	n->fact = 1.0;
	n->fw = w;
	n->fh = h;
	n->fx = m->wx + (m->ww - w) / 2;
	n->fy = m->wy + (m->wh - h) / 2;
	nodeinsert(treefloats(TREE(m)), n, NULL);
	for (t = n; t; t = nodewalkin(t, n))
		if (t->leaf && t->c) {
			t->c->isfloating = 1;
			t->c->infloat = 1;
			t->c->snapped = 0;
		}
	selnode = n;
	arrange(m);
}

/* Tile n, a floating container or a part of one (a window alone): into
 * the shown tree after the focused tiled window, in its container. */
void
floatunfloat(Node *n)
{
	Monitor *m = selmon;
	Node *p = n->parent, *root = TREE(m), *after, *t;

	nodeunlink(n);
	nodeprune(p); /* the floating container goes when it is left empty */
	n->isfloat = 0;
	for (t = n; t; t = nodewalkin(t, n))
		if (t->leaf && t->c) {
			t->c->isfloating = 0;
			t->c->infloat = 0;
		}
	if ((after = nodefocusleaf(root)) && after->leaf && after->parent) {
		n->fact = nodemeanfact(after->parent);
		nodeinsert(after->parent, n, after);
	} else {
		n->fact = nodemeanfact(root);
		nodeinsert(root, n, NULL);
	}
	selnode = n->leaf ? NULL : n;
	if (n->leaf && n->c)
		treefocus(n->c);
	arrange(m);
}

/* c leaves its floating container as a plain floating window, where it is
 * (made sticky, say). */
void
floatdetach(Client *c)
{
	Node *l = floatleaf(c);

	if (l)
		noderemove(l);
	c->infloat = 0;
}

/* Move the floating container of member c by dx,dy and grow it by dw,dh
 * (move and resize modes, Mod+Shift+arrows). */
void
floatmoveby(Client *c, int dx, int dy, int dw, int dh)
{
	Node *f = floatrootof(floatleaf(c));

	if (!f)
		return;
	f->fx += dx;
	f->fy += dy;
	f->fw = MAX(FLOATMIN, f->fw + dw);
	f->fh = MAX(FLOATMIN, f->fh + dh);
	if (f->present)
		treelayout(c->mon, f, f->fx, f->fy, f->fw, f->fh);
	outlineupdate();
	savestate();
}

/* Move (resizing 0) or resize the floating container of member c with the
 * pointer; a resize moves the edges nearest to it. */
void
floatdrag(Client *c, int resizing)
{
	Node *f = floatrootof(floatleaf(c));
	Monitor *m = c->mon;
	int x, y, px = 0, py = 0, pending = 0, ox, oy, ow, oh, left, top, dx, dy;
	XEvent ev;

	if (!f)
		return;
	restack(m);
	ox = f->fx;
	oy = f->fy;
	ow = f->fw;
	oh = f->fh;
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[resizing ? CurResize : CurMove]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!getrootptr(&x, &y) || !buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}
	left = x < ox + ow / 2;
	top = y < oy + oh / 2;
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		if (syncevent(&ev)) {
			if (vsyncarmed) /* see dragresize() */
				continue;
		} else switch (ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			continue;
		case MotionNotify:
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
		case ButtonRelease: /* the final geometry is never dropped */
			break;
		default:
			continue;
		}
		if (!pending || (ev.type != ButtonRelease && syncbusy(m)))
			continue;
		pending = 0;
		dx = px - x;
		dy = py - y;
		if (!resizing) {
			f->fx = ox + dx;
			f->fy = oy + dy;
		} else {
			f->fw = MAX(FLOATMIN, left ? ow - dx : ow + dx);
			f->fh = MAX(FLOATMIN, top ? oh - dy : oh + dy);
			f->fx = left ? ox + ow - f->fw : ox;
			f->fy = top ? oy + oh - f->fh : oy;
		}
		if (f->present)
			treelayout(m, f, f->fx, f->fy, f->fw, f->fh);
		outlineupdate();
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	while (XCheckMaskEvent(dpy, EnterWindowMask, &ev));
	savestate();
}
