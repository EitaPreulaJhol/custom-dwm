/* See LICENSE file for copyright and license details.
 *
 * The i3 container tree of each workspace, focus parent / focus child,
 * and _DWM_TREE (kept across restarts),
 * included by dwm.c (like ipc.c). */

/* ---- i3 container tree ------------------------------------------------ */

Node *
nodenew(int leaf)
{
	Node *n = ecalloc(1, sizeof *n);

	n->leaf = leaf;
	n->layout = n->lastsplit = SplitH;
	n->fact = 1.0;
	return n;
}

void
nodefree(Node *n)
{
	Node *ch, *next;
	Monitor *m;

	if (!n)
		return;
	for (ch = n->first; ch; ch = next) {
		next = ch->next;
		nodefree(ch);
	}
	nodefree(n->floats);
	if (n->deco)
		XDestroyWindow(dpy, n->deco);
	free(n->decorects);
	free(n->swclass);
	free(n->swinstance);
	for (m = mons; m; m = m->next)
		if (m->stripnode == n)
			m->stripnode = NULL;
	if (selnode == n)
		selnode = NULL;
	free(n);
}

/* Next node of a preorder walk of the tree n belongs to (NULL at the end). */
static Node *
nodewalk(Node *n)
{
	if (n->first)
		return n->first;
	for (; n; n = n->parent)
		if (n->next)
			return n->next;
	return NULL;
}

static int
nodecount(Node *p, int presentonly)
{
	Node *ch;
	int k = 0;

	for (ch = p->first; ch; ch = ch->next)
		if (!presentonly || ch->present)
			k++;
	return k;
}

/* Insert n into p after sibling `after`, at the end when it is NULL. */
static void
nodeinsert(Node *p, Node *n, Node *after)
{
	Node **pp;

	n->parent = p;
	if (after) {
		n->next = after->next;
		after->next = n;
		return;
	}
	for (pp = &p->first; *pp; pp = &(*pp)->next);
	n->next = NULL;
	*pp = n;
}

static void
nodeinsertbefore(Node *p, Node *n, Node *before)
{
	Node **pp;

	n->parent = p;
	for (pp = &p->first; *pp && *pp != before; pp = &(*pp)->next);
	n->next = *pp;
	*pp = n;
}

/* Unlink n from its parent, whose focus moves to a neighbour. */
static void
nodeunlink(Node *n)
{
	Node **pp, *p = n->parent, *prev = NULL;

	if (!p)
		return;
	for (pp = &p->first; *pp && *pp != n; prev = *pp, pp = &(*pp)->next);
	if (*pp)
		*pp = n->next;
	if (p->focus == n)
		p->focus = n->next ? n->next : prev;
	n->parent = n->next = NULL;
}

/* Containers left empty go away, the workspace root stays. */
static void
nodeprune(Node *p)
{
	Node *up;

	while (p && p->parent && !p->first) {
		up = p->parent;
		nodeunlink(p);
		nodefree(p);
		p = up;
	}
}

static void
noderemove(Node *n)
{
	Node *p = n->parent;

	nodeunlink(n);
	nodefree(n);
	nodeprune(p);
}

/* Mean share of p's children: what a node joining p starts with. */
static float
nodemeanfact(Node *p)
{
	Node *ch;
	float total = 0;
	int k = 0;

	for (ch = p->first; ch; ch = ch->next, k++)
		total += ch->fact;
	return k && total > 0 ? total / k : 1.0;
}

Node *
leafof(Node *n, Client *c)
{
	Node *ch, *r;

	if (!n || !c)
		return NULL;
	if (n->leaf)
		return n->c == c ? n : NULL;
	for (ch = n->first; ch; ch = ch->next)
		if ((r = leafof(ch, c)))
			return r;
	return NULL;
}

/* The child of a stacked/tabbed container that is shown: the one on the
 * focus path, else the first one holding a shown window. */
static Node *
nodeshown(Node *n)
{
	Node *ch;

	if (n->focus && n->focus->parent == n && n->focus->present)
		return n->focus;
	for (ch = n->first; ch && !ch->present; ch = ch->next);
	return ch;
}

/* Down n's focus path to a leaf, through children with shown windows
 * (i3 con_descend_focused). */
static Node *
nodefocusleaf(Node *n)
{
	Node *ch;

	while (n && !n->leaf) {
		if (!(ch = nodeshown(n)))
			ch = n->focus && n->focus->parent == n ? n->focus : n->first;
		n = ch;
	}
	return n;
}

static int
dirhoriz(int dir)
{
	return dir == DirLeft || dir == DirRight;
}

/* Containers that are traversed left/right: tabs are side by side. */
static int
nodehoriz(Node *n)
{
	return n->layout == SplitH || n->layout == Tabbed;
}

static Node *
nodepresentsibling(Node *n, int fwd)
{
	Node *s, *best = NULL;

	if (fwd) {
		for (s = n->next; s && !s->present; s = s->next);
		return s;
	}
	for (s = n->parent->first; s && s != n; s = s->next)
		if (s->present)
			best = s;
	return best;
}

/* The node next to n in direction dir: in the nearest ancestor that is
 * laid out along dir and has one that way. With wrap, at the edge of the
 * workspace the other end of the outermost such container. */
static Node *
nodeneighbour(Node *n, int dir, int wrap)
{
	Node *s, *outer = NULL;
	int fwd = dir == DirRight || dir == DirDown;

	for (; n->parent && !n->isfloat; n = n->parent) {
		if (nodehoriz(n->parent) != dirhoriz(dir))
			continue;
		if ((s = nodepresentsibling(n, fwd)))
			return s;
		if (nodecount(n->parent, 1) > 1)
			outer = n->parent;
	}
	if (!wrap || !outer)
		return NULL;
	for (s = outer->first, n = NULL; s; s = s->next)
		if (s->present && (!fwd || !n)) {
			n = s;
			if (fwd)
				break;
		}
	return n;
}

/* Does c have a leaf in the tree of the workspace m shows? Minimized
 * windows keep their place; floating ones are not in the tree, except a
 * fullscreen window that was tiled. */
static int
treebelongs(Monitor *m, Client *c)
{
	return c->mon == m && c->task == seltask
		&& (c->tags & m->tagset[m->seltags])
		&& (c->isfullscreen ? !c->oldstate : !c->isfloating);
}

/* Bring the tree of the workspace m shows in line with its clients:
 * leaves of windows that left go, leaves restored by a restart get their
 * client, and new tiled windows open after the focused one, in its
 * container (i3). */
static void
treesync(Monitor *m)
{
	static Node **leaves;
	static int cap;
	Node *root = TREE(m), *n, *after;
	Client *c;
	int k = 0, i;

	for (n = root; n; n = nodewalk(n))
		if (n->leaf) {
			if (k >= cap) {
				cap = cap ? cap * 2 : 64;
				leaves = erealloc(leaves, cap * sizeof *leaves);
			}
			leaves[k++] = n;
		}
	for (i = 0; i < k; i++) {
		n = leaves[i];
		if (!n->c) {
			if ((c = wintoclient(n->win)) && c->win == n->win && !leafof(root, c))
				n->c = c;
			else if (!stateready && !c)
				continue; /* not adopted yet */
			else if (placeholderlive(n))
				continue; /* waits for its window */
			else {
				noderemove(n);
				continue;
			}
		}
		if (!treebelongs(m, n->c))
			noderemove(n);
	}
	after = m->sel ? leafof(root, m->sel) : NULL;
	if (!after && (after = nodefocusleaf(root)) && !after->leaf)
		after = NULL;
	for (c = m->clients; c; c = c->next) {
		if (!treebelongs(m, c) || leafof(root, c))
			continue;
		n = nodenew(1);
		n->c = c;
		n->win = c->win;
		if (!stateready) {
			/* scan() adopts windows without a saved tree (a dwm
			 * before the tree) last to first: keep their order */
			n->fact = nodemeanfact(root);
			nodeinsertbefore(root, n, root->first);
			continue;
		}
		if (after) {
			n->fact = nodemeanfact(after->parent);
			nodeinsert(after->parent, n, after);
		} else {
			n->fact = nodemeanfact(root);
			nodeinsert(root, n, NULL);
		}
		after = n;
	}
}

static int
treepresent(Node *n)
{
	Node *ch;

	if (n->leaf)
		return n->present = n->c && ISVISIBLE(n->c)
			&& (n->c->infloat ? !n->c->isfullscreen : !n->c->isfloating);
	n->present = 0;
	for (ch = n->first; ch; ch = ch->next)
		if (treepresent(ch))
			n->present = 1;
	return n->present;
}

static void
treeshow(Node *n, int shown, int intab)
{
	Node *ch, *vis = NULL;
	int strip = n->layout == Stacked || n->layout == Tabbed;

	if (n->leaf) {
		if (n->c) {
			n->c->tabhidden = !shown;
			n->c->intab = intab;
		}
		return;
	}
	if (strip)
		vis = nodeshown(n);
	for (ch = n->first; ch; ch = ch->next)
		treeshow(ch, shown && (!strip || ch == vis), strip);
}

/* Before showhide(): sync the shown workspace's tree and mark the tiled
 * windows hidden behind other tabs and those without own title bar. */
void
treeprepare(Monitor *m)
{
	if (cleaningup)
		return;
	floatsync(m);
	treesync(m);
	/* the focused window may have joined the tree just now: it must be
	 * the shown tab of its containers */
	if (m->sel)
		treefocus(m->sel);
	treepresent(TREE(m));
	treeshow(TREE(m), 1, 0);
	floatprepare(m);
}

/* Lay out n in x,y,w,h (outer rectangle, gaps between the children of a
 * split). A stacked/tabbed container puts its title strip on top and the
 * shown child under it, without a gap: the strip is that child's title. */
static void
treelayout(Monitor *m, Node *n, int x, int y, int w, int h)
{
	Node *ch;
	int k = 0, i, pos, end, sz, avail, horiz, sh;
	float total = 0;

	n->x = x;
	n->y = y;
	n->w = w;
	n->h = h;
	if (!n->present || w < 1 || h < 1)
		return;
	if (n->leaf) {
		place(n->c, x, y, w, h);
		return;
	}
	if (n->layout == SplitH || n->layout == SplitV) {
		for (ch = n->first; ch; ch = ch->next)
			if (ch->present) {
				k++;
				total += ch->fact;
			}
		if (total <= 0)
			total = 1;
		horiz = n->layout == SplitH;
		avail = (horiz ? w : h) - (k - 1) * gappx;
		pos = horiz ? x : y;
		end = horiz ? x + w : y + h;
		for (i = 0, ch = n->first; ch; ch = ch->next) {
			if (!ch->present)
				continue;
			sz = i == k - 1 ? end - pos : (int)(avail * ch->fact / total);
			if (horiz)
				treelayout(m, ch, pos, y, sz, h);
			else
				treelayout(m, ch, x, pos, w, sz);
			pos += sz + gappx;
			i++;
		}
		return;
	}
	k = nodecount(n, 1);
	if (!showtitlebar)
		/* one line with the focused window, in its container only */
		sh = n == m->stripnode ? titleheight : 0;
	else
		sh = titleheight * (n->layout == Stacked ? k : 1);
	sh = MIN(sh, h - 1);
	decoshow(m, n, x, y, w, sh);
	treelayout(m, nodeshown(n), x, y + sh, w, h - sh);
}

/* Point the focus path of the shown tree at c. */
void
treefocus(Client *c)
{
	Node *n;

	if (cleaningup || !c->mon || !INTREE(c) || !(n = cleaf(c)))
		return;
	for (; n->parent; n = n->parent)
		n->parent->focus = n;
}

/* c is going away or to another monitor: drop it from every tree. */
void
treeforget(Client *c)
{
	Monitor *m;
	Node *n;
	unsigned int i;

	for (m = mons; m; m = m->next)
		for (i = 0; i < MAXTASKS * NTAGS; i++) {
			while (m->trees[i] && (n = leafof(m->trees[i], c)))
				noderemove(n);
			while (m->trees[i] && m->trees[i]->floats
			&& (n = leafof(m->trees[i]->floats, c)))
				noderemove(n);
		}
	c->infloat = 0;
}

/* Swap two tiled windows of the shown workspace (drag to reposition). */
void
treeswap(Monitor *m, Client *a, Client *b)
{
	Node *la = leafof(TREE(m), a), *lb = leafof(TREE(m), b);

	if (!la || !lb)
		return;
	la->c = b;
	la->win = b->win;
	lb->c = a;
	lb->win = a->win;
	swapclients(m, a, b);
	treefocus(selmon->sel);
	arrange(m);
}

/* i3 "move <dir>" of a tiled window. In a container laid out along dir it
 * trades places with its neighbour, or enters the neighbouring container;
 * at the edge it leaves its container for the nearest ancestor laid out
 * along dir. Without one the workspace becomes split along dir. */
void
treemove(Client *c, int dir)
{
	Monitor *m = c->mon;
	Node *root = TREE(m), *l, *p, *s, *t, *n, *k;
	int fwd = dir == DirRight || dir == DirDown, horiz = dirhoriz(dir);

	/* focus parent: the container moves, with everything in it */
	l = c == selmon->sel && selcont() ? selnode : leafof(root, c);

	if (!l)
		return;
	p = l->parent;
	if (nodehoriz(p) == horiz && (s = nodepresentsibling(l, fwd))) {
		nodeunlink(l);
		if (s->leaf) {
			if (fwd)
				nodeinsert(p, l, s);
			else
				nodeinsertbefore(p, l, s);
		} else {
			/* into the container: next to its window nearest to us
			 * along dir, else its focused one */
			for (t = s; !t->leaf; ) {
				if (nodehoriz(t) == horiz) {
					n = NULL;
					for (k = t->first; k; k = k->next)
						if (k->present && (!fwd || !n)) {
							n = k;
							if (fwd)
								break;
						}
					t = n ? n : t->first;
				} else
					t = nodeshown(t) ? nodeshown(t) : t->first;
			}
			l->fact = nodemeanfact(t->parent);
			if (nodehoriz(t->parent) == horiz && fwd)
				nodeinsertbefore(t->parent, l, t);
			else
				nodeinsert(t->parent, l, t);
			nodeprune(p);
		}
	} else {
		for (n = p; n->parent && nodehoriz(n->parent) != horiz; n = n->parent);
		if (n->parent) {
			k = n->parent;
			nodeunlink(l);
			l->fact = nodemeanfact(k);
			if (fwd)
				nodeinsert(k, l, n);
			else
				nodeinsertbefore(k, l, n);
			nodeprune(p);
		} else {
			/* n is the root, laid out across dir */
			if (p == root && !root->first->next)
				return;
			nodeunlink(l);
			nodeprune(p);
			k = nodenew(0);
			k->layout = root->layout;
			k->lastsplit = root->lastsplit;
			while ((t = root->first)) {
				nodeunlink(t);
				nodeinsert(k, t, NULL);
			}
			k->focus = k->first;
			root->layout = root->lastsplit = horiz ? SplitH : SplitV;
			l->fact = 1.0;
			if (fwd) {
				nodeinsert(root, k, NULL);
				nodeinsert(root, l, NULL);
			} else {
				nodeinsert(root, l, NULL);
				nodeinsert(root, k, NULL);
			}
		}
	}
	treefocus(c);
	arrange(m);
}

/* i3 "split h/v" (arg->i: SplitH or SplitV): the next window opens next
 * to the focused one along that direction. A window alone in a split
 * container only changes the container's direction; otherwise it gets a
 * container of its own. */
void
split(const Arg *arg)
{
	Client *c = selmon->sel;
	Node *l, *p, *k;

	if (!c || !INTREE(c) || c->isfullscreen || !(l = cleaf(c)))
		return;
	p = l->parent;
	if (nodecount(p, 0) == 1 && (p->layout == SplitH || p->layout == SplitV)) {
		p->layout = p->lastsplit = arg->i;
	} else {
		k = nodenew(0);
		k->layout = k->lastsplit = arg->i;
		k->fact = l->fact;
		nodeinsertbefore(p, k, l);
		nodeunlink(l);
		l->fact = 1.0;
		nodeinsert(k, l, NULL);
	}
	treefocus(c);
	arrange(selmon);
}

/* The container that "layout ..." changes: the focused window's, or the
 * workspace when nothing tiled has the focus. */
static Node *
layouttarget(void)
{
	Node *l;

	if ((l = selcont()))
		return l; /* focus parent: that container */
	if (selmon->sel && INTREE(selmon->sel) && !selmon->sel->isfullscreen
	&& (l = cleaf(selmon->sel)))
		return l->parent;
	return TREE(selmon);
}

/* i3 "layout stacking/tabbed/splith/splitv" (arg->i). */
void
containerlayout(const Arg *arg)
{
	Node *p = layouttarget();

	p->layout = arg->i;
	if (arg->i == SplitH || arg->i == SplitV)
		p->lastsplit = arg->i;
	arrange(selmon);
}

/* i3 "layout toggle split": splith <-> splitv; stacked or tabbed go back
 * to the split they had. */
void
togglesplit(const Arg *arg)
{
	Node *p = layouttarget();

	(void)arg;
	if (p->layout == SplitH || p->layout == SplitV)
		p->layout = p->layout == SplitH ? SplitV : SplitH;
	else
		p->layout = p->lastsplit;
	p->lastsplit = p->layout;
	arrange(selmon);
}

/* ---- i3 focus parent / focus child ------------------------------------- */

/* The container that has the focus (focus parent), or NULL when the
 * focused window itself has it. selnode is only taken while it is still
 * an ancestor of the focused tiled window (never the workspace itself). */
static Node *
selcont(void)
{
	Client *c = selmon ? selmon->sel : NULL;
	Node *n;

	if (!selnode)
		return NULL;
	if (c && INTREE(c) && !c->isfullscreen)
		for (n = cleaf(c); n && n->parent; n = n->parent)
			if (n == selnode)
				return n;
	selnode = NULL;
	return NULL;
}

/* After the focus moved between levels: outline, strips, IPC. */
static void
focuslevel(void)
{
	outlineupdate();
	drawbars();
	ipcstatechanged(0);
}

/* i3 "focus parent": the container of the focused window (or of the
 * focused container) gets the focus; moving, closing or sending it to a
 * tag or task then acts on all of it. The workspace itself is not taken. */
void
focusparent(const Arg *arg)
{
	Client *c = selmon->sel;
	Node *n;

	(void)arg;
	if (!c || !INTREE(c) || c->isfullscreen)
		return;
	if (!(n = selcont()) && !(n = cleaf(c)))
		return;
	if (!n->parent || !n->parent->parent)
		return;
	selnode = n->parent;
	focuslevel();
}

/* i3 "focus child": one level down the focus path, to the window. */
void
focuschild(const Arg *arg)
{
	Node *n, *cur;

	(void)arg;
	if (!(cur = selcont()))
		return;
	for (n = cleaf(selmon->sel); n && n->parent != cur; n = n->parent);
	selnode = n && !n->leaf ? n : NULL;
	focuslevel();
}

/* Send the container n of the shown workspace to tag `tags` of task
 * `task`, as it is (i3 "move container to workspace"). */
void
contsend(Node *n, int task, unsigned int tagmask)
{
	Monitor *m = selmon;
	Node *p = n->parent, *dst, *t;
	unsigned int tag = (unsigned int)ffs((int)(tagmask & TAGMASK)) - 1;

	if (!(tagmask & TAGMASK) || task < 0 || task >= ntasks
	|| (dst = m->trees[task * NTAGS + tag]) == TREE(m))
		return;
	nodeunlink(n);
	nodeprune(p);
	for (t = n; t; t = nodewalk(t)) /* n is alone now */
		if (t->leaf && t->c) {
			setsticky(t->c, 0);
			t->c->tags = 1u << tag;
			t->c->task = task;
			/* a part of a floating container is tiled there */
			if (!n->isfloat && t->c->infloat) {
				t->c->infloat = 0;
				t->c->isfloating = 0;
			}
		}
	if (n->isfloat) {
		/* a floating container stays one, where it was on screen */
		nodeinsert(treefloats(dst), n, NULL);
		selnode = NULL;
		focus(NULL);
		arrange(m);
		return;
	}
	n->fact = dst->first ? nodemeanfact(dst) : 1.0;
	nodeinsert(dst, n, NULL);
	selnode = NULL;
	focus(NULL);
	arrange(m);
}

/* _DWM_TREE: every non-empty workspace tree, so a restart (or a crash)
 * keeps the containers. Per tree: monitor, task x tag slot, node count,
 * then the nodes in preorder, TREENODE longs each: kind (0 leaf, else
 * 1 + layout + 4 * lastsplit), children, fact * 1000, and the window of a
 * leaf or the index of the focused child of a container. */
static int
savetrees(void)
{
	static long *prev;
	static size_t prevn;
	long *buf = NULL;
	size_t n = 2, cap = 0, head;
	Monitor *m;
	Node *t, *ch;
	unsigned int i;
	long count = 0, nodes, fi;
	int part;

#define PUSH(V) do { if (n >= cap) { cap = cap ? cap * 2 : 256; \
	buf = erealloc(buf, cap * sizeof *buf); } buf[n++] = (V); } while (0)
	cap = 256;
	buf = ecalloc(cap, sizeof *buf);
	for (m = mons; m; m = m->next)
		for (i = 0; i < ntasks * NTAGS; i++)
		for (part = 0; part < 3; part++) {
			t = m->trees[i];
			if (part == 0 && !t->first && t->layout == defaultlayout)
				continue;
			if (part > 0 && !(t = t->floats ? t->floats : NULL))
				break;
			if (part > 0 && !t->first)
				break;
			PUSH(m->num);
			PUSH((long)i | (part == 1 ? TREEFLOATS : part == 2 ? TREEFLOATGEO : 0));
			head = n;
			PUSH(0);
			if (part == 2) {
				/* where each floating container is, in order */
				for (nodes = 0, ch = t->first; ch; ch = ch->next, nodes++) {
					PUSH(ch->fx);
					PUSH(ch->fy);
					PUSH(ch->fw);
					PUSH(ch->fh);
				}
				buf[head] = nodes;
				count++;
				continue;
			}
			for (nodes = 0; t; t = nodewalk(t), nodes++) {
				PUSH(t->leaf ? 0 : 1 + t->layout + 4 * t->lastsplit);
				PUSH(nodecount(t, 0));
				PUSH((long)(t->fact * 1000 + 0.5));
				if (t->leaf)
					fi = (long)(t->c ? t->c->win : t->win);
				else
					for (fi = -1, ch = t->first; ch; ch = ch->next)
						if (fi++, ch == t->focus)
							break;
				if (!t->leaf && !t->focus)
					fi = -1;
				PUSH(fi);
			}
			buf[head] = nodes;
			count++;
		}
#undef PUSH
	buf[0] = TREEMAGIC;
	buf[1] = count;
	if (n != prevn || memcmp(buf, prev, n * sizeof *buf)) {
		XChangeProperty(dpy, root, dwmatom[DwmTree], XA_CARDINAL, 32,
			PropModeReplace, (unsigned char *)buf, n);
		free(prev);
		prev = buf;
		prevn = n;
		return 1;
	}
	free(buf);
	return 0;
}

static Node *
treeparse(const long *v, unsigned long n, unsigned long *k, long *left, int depth)
{
	Node *node, *ch;
	long kind, nch, fact, x, i;

	if (*left <= 0 || *k + TREENODE > n || depth > 64)
		return NULL;
	kind = v[*k];
	nch = v[*k + 1];
	fact = v[*k + 2];
	x = v[*k + 3];
	*k += TREENODE;
	(*left)--;
	if (kind < 0 || kind > 1 + 3 + 4 * SplitV)
		return NULL; /* not a node this dwm writes */
	node = nodenew(kind == 0);
	node->fact = fact >= 10 && fact <= 100000 ? fact / 1000.0 : 1.0;
	if (node->leaf) {
		node->win = (Window)x;
		return node;
	}
	node->layout = (kind - 1) & 3;
	node->lastsplit = ((kind - 1) >> 2) == SplitV ? SplitV : SplitH;
	for (i = 0; i < nch; i++) {
		if (!(ch = treeparse(v, n, k, left, depth + 1)))
			break;
		nodeinsert(node, ch, NULL);
		if (i == x)
			node->focus = ch;
	}
	return node;
}

/* Rebuild the trees from _DWM_TREE; their leaves get their clients as
 * scan() adopts the windows (treesync()). */
void
loadtrees(void)
{
	Atom type;
	int format;
	unsigned long n, after, k = 2;
	unsigned char *p = NULL;
	long *v, count, e, nodes, idx;
	Monitor *m;
	Node *t, *ch;
	int part;

	if (XGetWindowProperty(dpy, root, dwmatom[DwmTree], 0, 1 << 22, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) != Success || !p)
		return;
	v = (long *)p;
	if (type != XA_CARDINAL || format != 32 || n < 2 || v[0] != TREEMAGIC) {
		XFree(p);
		return;
	}
	count = v[1];
	for (e = 0; e < count && k + 3 <= n; e++) {
		for (m = mons; m && m->num != v[k]; m = m->next);
		idx = v[k + 1];
		nodes = v[k + 2];
		k += 3;
		part = idx & TREEFLOATS ? 1 : idx & TREEFLOATGEO ? 2 : 0;
		idx &= ~(TREEFLOATS | TREEFLOATGEO);
		if (nodes < 1 || nodes > (long)((n - k) / TREENODE))
			break;
		if (!m || idx < 0 || idx >= ntasks * NTAGS || (part < 2 && v[k] == 0)) {
			k += nodes * TREENODE;
			continue;
		}
		if (part == 2) {
			/* the floating containers' places (after them) */
			for (t = m->trees[idx]->floats ? m->trees[idx]->floats->first : NULL;
			     t && nodes > 0; t = t->next, nodes--, k += TREENODE) {
				t->fx = (int)v[k];
				t->fy = (int)v[k + 1];
				t->fw = MAX(FLOATMIN, (int)v[k + 2]);
				t->fh = MAX(FLOATMIN, (int)v[k + 3]);
			}
			k += nodes * TREENODE;
			continue;
		}
		if ((t = treeparse(v, n, &k, &nodes, 0))) {
			if (part == 1) {
				/* the holder of the floating containers */
				nodefree(m->trees[idx]->floats);
				m->trees[idx]->floats = t;
				for (ch = t->first; ch; ch = ch->next)
					ch->isfloat = 1;
			} else {
				/* keep the floating containers already read */
				t->floats = m->trees[idx]->floats;
				m->trees[idx]->floats = NULL;
				nodefree(m->trees[idx]);
				m->trees[idx] = t;
			}
		}
		k += nodes * TREENODE; /* whatever the parser did not take */
	}
	XFree(p);
}
