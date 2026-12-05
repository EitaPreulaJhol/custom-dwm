/* See LICENSE file for copyright and license details.
 *
 * Resizing tiled windows and the gaps between them with the mouse,
 * included by dwm.c (like ipc.c). */

/* ---- resizing tiled windows with the mouse ---------------------------- */

#define TREEDRAGMIN 40 /* px a branch keeps at least while its border is dragged */

/* The border of n's branch on side fwd (right/bottom, else left/top) in
 * the nearest container split along `split` with a window that way: the
 * two branches on either side of it, first one first, into pair[0..1]. */
static int
treeedge(Node *n, int split, int fwd, Node **pair)
{
	Node *s;

	for (; n->parent; n = n->parent) {
		if (n->parent->layout != split || !(s = nodepresentsibling(n, fwd)))
			continue;
		pair[0] = fwd ? n : s;
		pair[1] = fwd ? s : n;
		return 1;
	}
	return 0;
}

/* The gap under the root position x,y in the tree n lays out: the two
 * branches on either side of it, the innermost ones, into pair[0..1] for a
 * gap between columns (SplitH) or pair[2..3] between rows (SplitV). */
static int
treegapat(Node *n, int x, int y, Node **pair)
{
	Node *ch, *next;
	int horiz;

	while (n && !n->leaf && n->present
	&& x >= n->x && x < n->x + n->w && y >= n->y && y < n->y + n->h) {
		if (n->layout == Stacked || n->layout == Tabbed) {
			n = nodeshown(n);
			continue;
		}
		horiz = n->layout == SplitH;
		for (ch = n->first; ch; ch = ch->next) {
			if (!ch->present)
				continue;
			if (x >= ch->x && x < ch->x + ch->w && y >= ch->y && y < ch->y + ch->h)
				break;
			if (!(next = nodepresentsibling(ch, 1)))
				continue;
			if (horiz ? x >= ch->x + ch->w && x < next->x
			          : y >= ch->y + ch->h && y < next->y) {
				pair[horiz ? 0 : 2] = ch;
				pair[horiz ? 1 : 3] = next;
				return 1;
			}
		}
		n = ch;
	}
	return 0;
}

/* Drag the borders of pair (see dragresize(), gapresize()): each one
 * follows the pointer, the two branches beside it share their room as it
 * goes and the rest of the container keeps its size. c picks the monitor
 * the drag is paced to. */
static void
treedrag(Client *c, Node **pair)
{
	Monitor *m = c->mon;
	XEvent ev;
	int px = 0, py = 0, pending = 0, i, pos, total, sz, start[2] = { 0 }, end[2] = { 0 };
	float facts[2] = { 0 };
	int cur = pair[0] && pair[2] ? CurResize : pair[0] ? CurResizeH : CurResizeV;
	Node *a, *b;

	for (i = 0; i < 2; i++) {
		if (!(a = pair[2 * i]))
			continue;
		b = pair[2 * i + 1];
		start[i] = i ? a->y : a->x;
		end[i] = i ? b->y + b->h : b->x + b->w;
		facts[i] = a->fact + b->fact;
	}
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[cur]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		if (syncevent(&ev)) {
			/* a window drew its last size (see dragresize) */
			if (vsyncarmed)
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
		case ButtonRelease:
			break;
		default:
			continue;
		}
		if (!pending || (ev.type != ButtonRelease && syncbusy(m)))
			continue;
		pending = 0;
		for (i = 0; i < 2; i++) {
			if (!(a = pair[2 * i]))
				continue;
			b = pair[2 * i + 1];
			total = end[i] - start[i] - gappx;
			if (total < 2 * TREEDRAGMIN || facts[i] <= 0)
				continue;
			pos = i ? py : px;
			sz = pos - start[i] - gappx / 2;
			sz = MAX(TREEDRAGMIN, MIN(total - TREEDRAGMIN, sz));
			a->fact = facts[i] * sz / total;
			b->fact = facts[i] - a->fact;
		}
		arrange(m);
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	arrange(m);
}

/* Button1 on the desktop between two tiled windows: drag that gap. */
void
gapresize(const Arg *arg)
{
	Node *pair[4] = { NULL }, *l;
	int x, y;

	(void)arg;
	if (!getrootptr(&x, &y) || !treegapat(TREE(selmon), x, y, pair))
		return;
	l = nodefocusleaf(pair[0] ? pair[0] : pair[2]);
	if (!l || !l->c)
		return;
	treedrag(l->c, pair);
}
