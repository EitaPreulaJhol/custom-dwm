/* See LICENSE file for copyright and license details.
 *
 * Built-in compositor, included by dwm.c (like ipc.c).
 *
 * Every child of the root is redirected (XComposite, manual mode), so the
 * server draws windows into off-screen pixmaps and nothing reaches the
 * screen by itself. dwm keeps the root's children in stacking order
 * (CompWin, bottom to top, from the root's SubstructureNotify events),
 * collects what changed (XDamage on each window, plus the old and new place
 * of anything that maps, moves or goes away) in one region, and repaints
 * only that region with XRender: background, then each window bottom up
 * into a back buffer, then the back buffer onto the composite overlay
 * window, which takes no input.
 *
 * This is what lets windows fade: a new client's frame starts transparent
 * and reaches full opacity in fadeduration seconds; a closing one keeps
 * its last image (a "ghost" holding the frame's pixmap after the frame is
 * destroyed) and fades out over the new layout. A frame's background is
 * None while it is mapped, so a client that unmaps or destroys its window
 * does not wipe the image first.
 *
 * With vsync (config.h) and the Present extension, a frame does not go
 * straight to the overlay: it is copied into one of COMPBUFS pixmaps and
 * handed to the server with XPresentPixmap, which shows it at the next
 * vblank (a copy timed to the vblank, or a page flip). One frame is in
 * flight at a time: what changes meanwhile waits for its
 * PresentCompleteNotify and goes out with the next one, so the screen
 * updates once per refresh and never mid-scanout. Each buffer keeps the
 * region it missed while others were shown (stale) and catches up before
 * it is presented again; PresentIdleNotify says when the server is done
 * reading it.
 *
 * Without the extensions, or with another compositor running, compon
 * stays 0 and dwm draws as before. */

#ifdef COMPOSITOR
#include <time.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xrender.h>

#define COMPBUFS     3
#define COMPSTALL    0.1 /* s without PresentCompleteNotify: present anyway */

typedef struct CompWin CompWin;
struct CompWin {
	Window id;           /* None: a ghost, fading out after its window died */
	int x, y, w, h, bw;  /* w, h without the border */
	int viewable, inputonly, argb;
	Visual *visual;
	Damage damage;
	Pixmap pixmap;       /* the window's contents (named on demand) */
	Picture picture;
	XserverRegion shape; /* bounding shape in root coordinates, or None */
	double opacity, from, to, t0;
	int fading;
	CompWin *prev, *next; /* stacking order: compbottom ... comptop */
};

static CompWin *compbottom, *comptop;
static Window compoverlay;
static Picture compoverpict, compbackpict, comprootpict, compalphapict;
static Pixmap compbackpix, compalphapix;
static XserverRegion compdirty, compparts;
static int compdirtyset;
static int compw, comph;
static int compdamageev, compshapeev;
static int compops[4]; /* major opcodes whose errors are ignored */
static int comperrored;
static Atom comprootatoms[2];
static Atom compcmatom;
static XRenderColor compbgcolor;
static int compinflight; /* a presented frame is not on screen yet */
static double compsent;  /* when it was presented */
#ifdef PRESENT
static int compvsyncon;  /* frames go out with XPresentPixmap */
static int compresentop = -1;
static uint32_t compserial;
static struct {
	Pixmap pix;
	Picture pict;
	XserverRegion stale; /* changed since this buffer was last presented */
	int busy;            /* the server may still read it */
} compbufs[COMPBUFS];
#endif /* PRESENT */

static double
compnow(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* Errors of the compositor's requests: a window can die at any time
 * between an event and the request that follows it. */
int
compignore(XErrorEvent *ee)
{
	int i;

	if (!compon)
		return 0;
	for (i = 0; i < 4; i++)
		if (compops[i] && ee->request_code == compops[i])
			return 1;
	return 0;
}

static int
comptraperror(Display *d, XErrorEvent *ee)
{
	(void)d;
	(void)ee;
	comperrored = 1;
	return 0;
}

static CompWin *
compfind(Window w)
{
	CompWin *cw;

	if (!w)
		return NULL;
	for (cw = comptop; cw; cw = cw->prev)
		if (cw->id == w)
			return cw;
	return NULL;
}

static void
compdirtyrect(int x, int y, int w, int h)
{
	XRectangle r;
	XserverRegion t;

	if (w <= 0 || h <= 0)
		return;
	r.x = x;
	r.y = y;
	r.width = w;
	r.height = h;
	t = XFixesCreateRegion(dpy, &r, 1);
	XFixesUnionRegion(dpy, compdirty, compdirty, t);
	XFixesDestroyRegion(dpy, t);
	compdirtyset = 1;
}

static void
compdirtyall(void)
{
	compdirtyrect(0, 0, compw, comph);
}

static void
compdirtywin(CompWin *cw)
{
	if (cw->viewable || !cw->id)
		compdirtyrect(cw->x, cw->y, cw->w + 2 * cw->bw, cw->h + 2 * cw->bw);
}

static void
compunbind(CompWin *cw)
{
	if (cw->picture)
		XRenderFreePicture(dpy, cw->picture);
	if (cw->pixmap)
		XFreePixmap(dpy, cw->pixmap);
	cw->picture = None;
	cw->pixmap = None;
}

/* The window's current pixmap and a picture of it; only while viewable. */
static int
compbind(CompWin *cw)
{
	XRenderPictFormat *fmt;
	XRenderPictureAttributes pa;

	if (cw->picture)
		return 1;
	if (!cw->id || !cw->viewable || cw->inputonly)
		return 0;
	if (!(fmt = XRenderFindVisualFormat(dpy, cw->visual)))
		return 0;
	cw->pixmap = XCompositeNameWindowPixmap(dpy, cw->id);
	pa.subwindow_mode = IncludeInferiors;
	cw->picture = XRenderCreatePicture(dpy, cw->pixmap, fmt, CPSubwindowMode, &pa);
	return 1;
}

static void
compshape(CompWin *cw)
{
	Bool bs, cs;
	int xbs, ybs, xcs, ycs;
	unsigned int wbs, hbs, wcs, hcs;

	if (cw->shape)
		XFixesDestroyRegion(dpy, cw->shape);
	cw->shape = None;
	if (!cw->id || cw->inputonly)
		return;
	if (!XShapeQueryExtents(dpy, cw->id, &bs, &xbs, &ybs, &wbs, &hbs,
		&cs, &xcs, &ycs, &wcs, &hcs) || !bs)
		return;
	cw->shape = XFixesCreateRegionFromWindow(dpy, cw->id, WindowRegionBounding);
	XFixesTranslateRegion(dpy, cw->shape, cw->x + cw->bw, cw->y + cw->bw);
}

static void
compunlink(CompWin *cw)
{
	if (cw->prev)
		cw->prev->next = cw->next;
	else
		compbottom = cw->next;
	if (cw->next)
		cw->next->prev = cw->prev;
	else
		comptop = cw->prev;
	cw->prev = cw->next = NULL;
}

/* Put cw right above `below` (NULL: at the bottom). */
static void
compinsert(CompWin *cw, CompWin *below)
{
	cw->prev = below;
	cw->next = below ? below->next : compbottom;
	if (cw->next)
		cw->next->prev = cw;
	else
		comptop = cw;
	if (below)
		below->next = cw;
	else
		compbottom = cw;
}

static CompWin *
compadd(Window w)
{
	XWindowAttributes wa;
	XRenderPictFormat *fmt;
	CompWin *cw = NULL;

	if (w == compoverlay || (cw = compfind(w)))
		return cw;
	if (!XGetWindowAttributes(dpy, w, &wa))
		return NULL;
	cw = ecalloc(1, sizeof(CompWin));
	cw->id = w;
	cw->x = wa.x;
	cw->y = wa.y;
	cw->w = wa.width;
	cw->h = wa.height;
	cw->bw = wa.border_width;
	cw->viewable = wa.map_state == IsViewable;
	cw->inputonly = wa.class == InputOnly;
	cw->visual = wa.visual;
	cw->opacity = 1.0;
	if (!cw->inputonly) {
		fmt = XRenderFindVisualFormat(dpy, wa.visual);
		cw->argb = fmt && fmt->type == PictTypeDirect && fmt->direct.alphaMask;
		cw->damage = XDamageCreate(dpy, w, XDamageReportNonEmpty);
		XShapeSelectInput(dpy, w, ShapeNotifyMask);
		compshape(cw);
	}
	compinsert(cw, comptop);
	compdirtywin(cw);
	return cw;
}

static void
compfree(CompWin *cw)
{
	compunlink(cw);
	compunbind(cw);
	if (cw->shape)
		XFixesDestroyRegion(dpy, cw->shape);
	free(cw);
}

/* The window w is gone (destroyed, or no longer a child of the root). */
static void
compremove(Window w, int destroyed)
{
	CompWin *cw;

	if (!(cw = compfind(w)))
		return;
	compdirtywin(cw);
	if (!destroyed && cw->damage)
		XDamageDestroy(dpy, cw->damage);
	compfree(cw);
}

static void
comploadroot(void)
{
	Atom type;
	int fmt, i;
	unsigned long n, extra;
	unsigned char *p = NULL;
	Pixmap pm = None;
	XRenderPictureAttributes pa;

	if (comprootpict)
		XRenderFreePicture(dpy, comprootpict);
	comprootpict = None;
	for (i = 0; i < 2 && !pm; i++) {
		if (XGetWindowProperty(dpy, root, comprootatoms[i], 0, 1, False,
			AnyPropertyType, &type, &fmt, &n, &extra, &p) == Success
		&& p && n == 1 && fmt == 32 && type == XA_PIXMAP)
			pm = *(Pixmap *)p;
		if (p)
			XFree(p);
		p = NULL;
	}
	if (!pm)
		return;
	pa.repeat = True;
	comprootpict = XRenderCreatePicture(dpy, pm,
		XRenderFindVisualFormat(dpy, DefaultVisual(dpy, screen)), CPRepeat, &pa);
}

static void
compbackbuffer(int w, int h)
{
	if (compbackpict)
		XRenderFreePicture(dpy, compbackpict);
	if (compbackpix)
		XFreePixmap(dpy, compbackpix);
	compw = w;
	comph = h;
	compbackpix = XCreatePixmap(dpy, root, w, h, DefaultDepth(dpy, screen));
	compbackpict = XRenderCreatePicture(dpy, compbackpix,
		XRenderFindVisualFormat(dpy, DefaultVisual(dpy, screen)), 0, NULL);
	compdirtyall();
#ifdef PRESENT
	{
		XRectangle r = { 0, 0, w, h };
		int i;

		for (i = 0; compvsyncon && i < COMPBUFS; i++) {
			if (compbufs[i].pict)
				XRenderFreePicture(dpy, compbufs[i].pict);
			if (compbufs[i].pix)
				XFreePixmap(dpy, compbufs[i].pix);
			if (compbufs[i].stale)
				XFixesDestroyRegion(dpy, compbufs[i].stale);
			compbufs[i].pix = XCreatePixmap(dpy, root, w, h, DefaultDepth(dpy, screen));
			compbufs[i].pict = XRenderCreatePicture(dpy, compbufs[i].pix,
				XRenderFindVisualFormat(dpy, DefaultVisual(dpy, screen)), 0, NULL);
			compbufs[i].stale = XFixesCreateRegion(dpy, &r, 1);
			compbufs[i].busy = 0;
		}
		compinflight = 0;
	}
#endif /* PRESENT */
}

void
compinit(void)
{
	int ev, err, major = 0, minor = 3, i;
	unsigned int n;
	char name[32];
	Window d1, d2, *wins = NULL;
	XserverRegion empty;
	XRenderPictureAttributes pa;
	XColor xc;
	int (*old)(Display *, XErrorEvent *);
	const char *exts[4] = { COMPOSITE_NAME, DAMAGE_NAME, XFIXES_NAME, RENDER_NAME };

	if (!compositor)
		return;
	if (!XCompositeQueryExtension(dpy, &ev, &err)
	|| !XCompositeQueryVersion(dpy, &major, &minor)
	|| (major == 0 && minor < 3)
	|| !XDamageQueryExtension(dpy, &compdamageev, &err)
	|| !XFixesQueryExtension(dpy, &ev, &err)
	|| !XRenderQueryExtension(dpy, &ev, &err)
	|| !XShapeQueryExtension(dpy, &compshapeev, &err)) {
		fprintf(stderr, "dwm: compositor: missing X extensions, not compositing\n");
		return;
	}
	major = 2;
	minor = 0;
	XFixesQueryVersion(dpy, &major, &minor);
	snprintf(name, sizeof name, "_NET_WM_CM_S%d", screen);
	compcmatom = XInternAtom(dpy, name, False);
	if (XGetSelectionOwner(dpy, compcmatom) != None) {
		fprintf(stderr, "dwm: compositor: another compositor is running\n");
		return;
	}
	XSync(dpy, False);
	comperrored = 0;
	old = XSetErrorHandler(comptraperror);
	XCompositeRedirectSubwindows(dpy, root, CompositeRedirectManual);
	XSync(dpy, False);
	XSetErrorHandler(old);
	if (comperrored) {
		fprintf(stderr, "dwm: compositor: cannot redirect the screen\n");
		return;
	}
	for (i = 0; i < 4; i++)
		if (!XQueryExtension(dpy, exts[i], &compops[i], &ev, &err))
			compops[i] = 0;
	XSetSelectionOwner(dpy, compcmatom, wmcheckwin, CurrentTime);
	comprootatoms[0] = XInternAtom(dpy, "_XROOTPMAP_ID", False);
	comprootatoms[1] = XInternAtom(dpy, "ESETROOT_PMAP_ID", False);
	if (XParseColor(dpy, DefaultColormap(dpy, screen), compbg, &xc)) {
		compbgcolor.red = xc.red;
		compbgcolor.green = xc.green;
		compbgcolor.blue = xc.blue;
	}
	compbgcolor.alpha = 0xffff;

	compoverlay = XCompositeGetOverlayWindow(dpy, root);
	empty = XFixesCreateRegion(dpy, NULL, 0);
	XFixesSetWindowShapeRegion(dpy, compoverlay, ShapeInput, 0, 0, empty);
	XFixesDestroyRegion(dpy, empty);
	XSelectInput(dpy, compoverlay, ExposureMask);
	pa.subwindow_mode = IncludeInferiors;
	compoverpict = XRenderCreatePicture(dpy, compoverlay,
		XRenderFindVisualFormat(dpy, DefaultVisual(dpy, screen)), CPSubwindowMode, &pa);

	compalphapix = XCreatePixmap(dpy, root, 1, 1, 8);
	pa.repeat = True;
	compalphapict = XRenderCreatePicture(dpy, compalphapix,
		XRenderFindStandardFormat(dpy, PictStandardA8), CPRepeat, &pa);

#ifdef PRESENT
	major = 1;
	minor = 0;
	if (vsync && XPresentQueryExtension(dpy, &compresentop, &ev, &err)
	&& XPresentQueryVersion(dpy, &major, &minor)) {
		XPresentSelectInput(dpy, compoverlay,
			PresentCompleteNotifyMask | PresentIdleNotifyMask);
		compvsyncon = 1;
	}
#endif /* PRESENT */

	compdirty = XFixesCreateRegion(dpy, NULL, 0);
	compparts = XFixesCreateRegion(dpy, NULL, 0);
	compon = 1;
	compbackbuffer(DisplayWidth(dpy, screen), DisplayHeight(dpy, screen));
	comploadroot();

	XGrabServer(dpy);
	if (XQueryTree(dpy, root, &d1, &d2, &wins, &n)) {
		for (i = 0; i < (int)n; i++)
			compadd(wins[i]);
		if (wins)
			XFree(wins);
	}
	XUngrabServer(dpy);
	comppaint();
}

void
compcleanup(void)
{
	int i;

	(void)i;
	if (!compon)
		return;
	while (compbottom) {
		if (compbottom->damage)
			XDamageDestroy(dpy, compbottom->damage);
		compfree(compbottom);
	}
	XFixesDestroyRegion(dpy, compdirty);
	XFixesDestroyRegion(dpy, compparts);
	if (comprootpict)
		XRenderFreePicture(dpy, comprootpict);
	XRenderFreePicture(dpy, compalphapict);
	XFreePixmap(dpy, compalphapix);
	XRenderFreePicture(dpy, compbackpict);
	XFreePixmap(dpy, compbackpix);
	XRenderFreePicture(dpy, compoverpict);
#ifdef PRESENT
	for (i = 0; compvsyncon && i < COMPBUFS; i++) {
		XRenderFreePicture(dpy, compbufs[i].pict);
		XFreePixmap(dpy, compbufs[i].pix);
		XFixesDestroyRegion(dpy, compbufs[i].stale);
		compbufs[i].pict = compbufs[i].pix = compbufs[i].stale = None;
	}
	compvsyncon = 0;
#endif /* PRESENT */
	XCompositeReleaseOverlayWindow(dpy, root);
	XCompositeUnredirectSubwindows(dpy, root, CompositeRedirectManual);
	XSetSelectionOwner(dpy, compcmatom, None, CurrentTime);
	XSync(dpy, False); /* errors of the above are still ignored */
	compon = 0;
}

/* Events the compositor needs during a mouse drag, which only takes a few
 * from the queue: they are of no use to dwm itself (configurenotify()
 * only looks at the root). */
int
compwants(XEvent *ev)
{
	if (!compon)
		return 0;
	if (ev->type == compdamageev + XDamageNotify
	|| ev->type == compshapeev + ShapeNotify)
		return 1;
	if (ev->type == ConfigureNotify)
		return ev->xconfigure.event == root && ev->xconfigure.window != root;
	if (ev->type == CirculateNotify)
		return ev->xcirculate.event == root;
	if (ev->type == Expose)
		return ev->xexpose.window == compoverlay;
#ifdef PRESENT
	/* ours or the drag's vblank: the cookie data cannot be read inside
	 * an XIfEvent() predicate, compdragevent() tells them apart */
	if (ev->type == GenericEvent)
		return compvsyncon && ev->xcookie.extension == compresentop;
#endif /* PRESENT */
	return 0;
}

#ifdef PRESENT
/* A Present event for the overlay: a frame reached the screen, or the
 * server is done with a buffer. Other Present events (vsyncwin) keep
 * their cookie data for vsyncdone(). */
static int
comppresentevent(XEvent *ev)
{
	XPresentCompleteNotifyEvent *ce;
	XPresentIdleNotifyEvent *ie;
	int i, ours = 0;

	if (!compvsyncon || ev->type != GenericEvent
	|| ev->xcookie.extension != compresentop)
		return 0;
	if (!ev->xcookie.data && !XGetEventData(dpy, &ev->xcookie))
		return 0;
	if (ev->xcookie.evtype == PresentCompleteNotify) {
		ce = ev->xcookie.data;
		if ((ours = ce->window == compoverlay) && ce->serial_number == compserial)
			compinflight = 0;
	} else if (ev->xcookie.evtype == PresentIdleNotify) {
		ie = ev->xcookie.data;
		if ((ours = ie->window == compoverlay))
			for (i = 0; i < COMPBUFS; i++)
				if (compbufs[i].pix == ie->pixmap)
					compbufs[i].busy = 0;
	}
	if (ours)
		XFreeEventData(dpy, &ev->xcookie);
	return ours;
}
#endif /* PRESENT */

/* In a mouse drag loop: 1 when ev was the compositor's (handled). A
 * Present event that is not keeps its data when keep is set (the drag's
 * vsyncdone() reads it), else it is dropped. */
int
compdragevent(XEvent *ev, int keep)
{
	if (!compon)
		return 0;
	if (ev->type == GenericEvent) {
		if (compevent(ev))
			return 1;
		if (!keep && ev->xcookie.data)
			XFreeEventData(dpy, &ev->xcookie);
		return 0;
	}
	if (!compwants(ev))
		return 0;
	compevent(ev);
	return 1;
}

/* Track ev; 1 when it was for the compositor only. */
int
compevent(XEvent *ev)
{
	CompWin *cw;

	if (!compon)
		return 0;
#ifdef PRESENT
	if (ev->type == GenericEvent)
		return comppresentevent(ev);
#endif /* PRESENT */
	if (ev->type == compdamageev + XDamageNotify) {
		XDamageNotifyEvent *de = (XDamageNotifyEvent *)ev;

		if ((cw = compfind(de->drawable))) {
			XDamageSubtract(dpy, de->damage, None, compparts);
			XFixesTranslateRegion(dpy, compparts, cw->x + cw->bw, cw->y + cw->bw);
			XFixesUnionRegion(dpy, compdirty, compdirty, compparts);
			compdirtyset = 1;
		} else
			XDamageSubtract(dpy, de->damage, None, None);
		return 1;
	}
	if (ev->type == compshapeev + ShapeNotify) {
		XShapeEvent *se = (XShapeEvent *)ev;

		if (se->kind == ShapeBounding && (cw = compfind(se->window))) {
			compdirtywin(cw);
			compshape(cw);
			compdirtywin(cw);
		}
		return 1;
	}
	switch (ev->type) {
	case CreateNotify:
		if (ev->xcreatewindow.parent == root)
			compadd(ev->xcreatewindow.window);
		break;
	case DestroyNotify:
		if (ev->xdestroywindow.event == root)
			compremove(ev->xdestroywindow.window, 1);
		break;
	case ReparentNotify:
		if (ev->xreparent.event != root)
			break;
		if (ev->xreparent.parent == root)
			compadd(ev->xreparent.window);
		else
			compremove(ev->xreparent.window, 0);
		break;
	case MapNotify:
		if (ev->xmap.event == root && (cw = compfind(ev->xmap.window))) {
			compunbind(cw); /* a new pixmap comes with each map */
			cw->viewable = 1;
			compshape(cw);
			compdirtywin(cw);
		}
		break;
	case UnmapNotify:
		if (ev->xunmap.event == root && (cw = compfind(ev->xunmap.window))) {
			compdirtywin(cw);
			cw->viewable = 0;
			compunbind(cw);
		}
		break;
	case ConfigureNotify: {
		XConfigureEvent *ce = &ev->xconfigure;
		CompWin *below = NULL;

		if (ce->event != root)
			break;
		if (ce->window == root) {
			compbackbuffer(ce->width, ce->height);
			break;
		}
		if (!(cw = compfind(ce->window)))
			break;
		compdirtywin(cw);
		if (cw->w != ce->width || cw->h != ce->height || cw->bw != ce->border_width)
			compunbind(cw);
		if (cw->shape)
			XFixesTranslateRegion(dpy, cw->shape,
				ce->x + ce->border_width - cw->x - cw->bw,
				ce->y + ce->border_width - cw->y - cw->bw);
		cw->x = ce->x;
		cw->y = ce->y;
		cw->w = ce->width;
		cw->h = ce->height;
		cw->bw = ce->border_width;
		/* `above` is the sibling right below; None puts it at the bottom.
		 * A sibling we do not know (the overlay) means the top. */
		if (!ce->above || ce->above == compoverlay || (below = compfind(ce->above))) {
			if (below != cw) {
				compunlink(cw);
				compinsert(cw, ce->above == compoverlay ? comptop : below);
			}
		}
		compdirtywin(cw);
		break;
	}
	case CirculateNotify:
		if (ev->xcirculate.event == root && (cw = compfind(ev->xcirculate.window))) {
			compunlink(cw);
			compinsert(cw, ev->xcirculate.place == PlaceOnTop ? comptop : NULL);
			compdirtywin(cw);
		}
		break;
	case PropertyNotify:
		if (ev->xproperty.window == root
		&& (ev->xproperty.atom == comprootatoms[0]
		|| ev->xproperty.atom == comprootatoms[1])) {
			comploadroot();
			compdirtyall();
		}
		break;
	case Expose:
		if (ev->xexpose.window == compoverlay) {
			compdirtyall();
			return 1;
		}
		break;
	}
	return 0;
}

/* A new frame: from transparent to opaque. */
void
compfadein(Window w)
{
	CompWin *cw;

	if (!compon || fadeduration <= 0 || !(cw = compadd(w)))
		return;
	cw->from = cw->opacity = 0.0;
	cw->to = 1.0;
	cw->t0 = compnow();
	cw->fading = 1;
	compdirtywin(cw);
}

/* A frame about to be destroyed: keep its image and fade it out. */
void
compfadeout(Window w)
{
	CompWin *cw;
	XWindowAttributes wa;

	if (!compon || fadeduration <= 0 || !(cw = compfind(w)))
		return;
	/* events not read yet may have moved or resized it */
	if (!XGetWindowAttributes(dpy, w, &wa) || wa.map_state != IsViewable)
		return;
	compdirtywin(cw);
	compunbind(cw);
	cw->x = wa.x;
	cw->y = wa.y;
	cw->w = wa.width;
	cw->h = wa.height;
	cw->bw = wa.border_width;
	cw->viewable = 1;
	compshape(cw);
	if (!compbind(cw))
		return;
	cw->id = None; /* its DestroyNotify no longer finds it */
	cw->damage = None; /* freed with the window */
	cw->from = cw->opacity;
	cw->to = 0.0;
	cw->t0 = compnow();
	cw->fading = 1;
	compdirtywin(cw);
}

/* Milliseconds until the next animation frame, -1 when nothing moves. */
int
comptimeout(void)
{
	CompWin *cw;

	int fading = 0;

	if (!compon)
		return -1;
	for (cw = compbottom; cw && !fading; cw = cw->next)
		fading = cw->fading;
	if (!fading && !compdirtyset)
		return -1;
	/* waiting for the vblank: its PresentCompleteNotify wakes us up,
	 * the timeout only covers one that never comes (monitor off) */
	if (compinflight)
		return MAX(1, (int)((compsent + COMPSTALL - compnow()) * 1000) + 1);
	return MAX(1, 1000 / refreshrate);
}

static void
companimate(double now)
{
	CompWin *cw, *next;
	double t;

	for (cw = compbottom; cw; cw = next) {
		next = cw->next;
		if (!cw->fading)
			continue;
		t = (now - cw->t0) / fadeduration;
		if (t >= 1.0) {
			cw->opacity = cw->to;
			cw->fading = 0;
		} else
			cw->opacity = cw->from + (cw->to - cw->from) * MAX(t, 0.0);
		compdirtywin(cw);
		if (!cw->fading && !cw->id)
			compfree(cw); /* the ghost has faded out */
	}
}

void
comppaint(void)
{
	CompWin *cw;
	XserverRegion clip = None;
	XRenderColor a = { 0, 0, 0, 0 };
	int op, b = -1;
	double now;

	if (!compon)
		return;
	(void)b;
	now = compnow();
	companimate(now);
	if (!compdirtyset)
		return;
#ifdef PRESENT
	if (compvsyncon) {
		int i;

		if (compinflight && now - compsent < COMPSTALL)
			return; /* the next frame goes after this vblank */
		compinflight = 0;
		for (i = 0; i < COMPBUFS && b < 0; i++)
			if (!compbufs[i].busy)
				b = i;
		if (b < 0) {
			if (now - compsent < COMPSTALL)
				return;
			for (i = 0; i < COMPBUFS; i++) /* lost IdleNotify */
				compbufs[i].busy = 0;
			b = 0;
		}
	}
#endif /* PRESENT */
	XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, compdirty);
	if (comprootpict)
		XRenderComposite(dpy, PictOpSrc, comprootpict, None, compbackpict,
			0, 0, 0, 0, 0, 0, compw, comph);
	else
		XRenderFillRectangle(dpy, PictOpSrc, compbackpict, &compbgcolor,
			0, 0, compw, comph);
	for (cw = compbottom; cw; cw = cw->next) {
		if ((!cw->viewable && cw->id) || cw->inputonly || cw->opacity <= 0.0
		|| cw->x >= compw || cw->y >= comph
		|| cw->x + cw->w + 2 * cw->bw <= 0 || cw->y + cw->h + 2 * cw->bw <= 0)
			continue;
		if (!compbind(cw))
			continue;
		if (cw->shape) {
			if (!clip)
				clip = XFixesCreateRegion(dpy, NULL, 0);
			XFixesIntersectRegion(dpy, clip, compdirty, cw->shape);
			XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, clip);
		}
		op = cw->argb || cw->opacity < 1.0 ? PictOpOver : PictOpSrc;
		if (cw->opacity < 1.0) {
			a.alpha = (unsigned short)(cw->opacity * 0xffff);
			XRenderFillRectangle(dpy, PictOpSrc, compalphapict, &a, 0, 0, 1, 1);
		}
		XRenderComposite(dpy, op, cw->picture,
			cw->opacity < 1.0 ? compalphapict : None, compbackpict,
			0, 0, 0, 0, cw->x, cw->y, cw->w + 2 * cw->bw, cw->h + 2 * cw->bw);
		if (cw->shape)
			XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, compdirty);
	}
	if (clip)
		XFixesDestroyRegion(dpy, clip);
#ifdef PRESENT
	if (b >= 0) {
		int i;

		for (i = 0; i < COMPBUFS; i++)
			XFixesUnionRegion(dpy, compbufs[i].stale, compbufs[i].stale, compdirty);
		/* A source picture's clip applies too: with compdirty still set
		 * on the back buffer, only this frame's region would reach the
		 * buffer and what it missed while others were shown would stay
		 * old, which a page flip puts on screen every few frames. */
		XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, None);
		XFixesSetPictureClipRegion(dpy, compbufs[b].pict, 0, 0, compbufs[b].stale);
		XRenderComposite(dpy, PictOpSrc, compbackpict, None, compbufs[b].pict,
			0, 0, 0, 0, 0, 0, compw, comph);
		XFixesSetRegion(dpy, compbufs[b].stale, NULL, 0);
		/* target_msc 0, divisor 0: the next vblank, never torn */
		XPresentPixmap(dpy, compoverlay, compbufs[b].pix, ++compserial,
			None, compdirty, 0, 0, None, None, None, PresentOptionNone,
			0, 0, 0, NULL, 0);
		compbufs[b].busy = 1;
		compinflight = 1;
		compsent = now;
	} else
#endif /* PRESENT */
	{
		XFixesSetPictureClipRegion(dpy, compoverpict, 0, 0, compdirty);
		XRenderComposite(dpy, PictOpSrc, compbackpict, None, compoverpict,
			0, 0, 0, 0, 0, 0, compw, comph);
	}
	XFixesSetRegion(dpy, compdirty, NULL, 0);
	compdirtyset = 0;
	XFlush(dpy);
}

/* XIfEvent() for the mouse drag loops: while no event the drag wants is
 * queued, show what changed and keep fades going. */
void
compifevent(XEvent *ev, Bool (*pred)(Display *, XEvent *, XPointer))
{
	fd_set fds;
	struct timeval tv;
	int ms, fd = ConnectionNumber(dpy);

	if (!compon) {
		XIfEvent(dpy, ev, pred, NULL);
		return;
	}
	while (!XCheckIfEvent(dpy, ev, pred, NULL)) {
		comppaint();
		ms = comptimeout();
		tv.tv_sec = ms / 1000;
		tv.tv_usec = (ms % 1000) * 1000;
		FD_ZERO(&fds);
		FD_SET(fd, &fds);
		select(fd + 1, &fds, NULL, NULL, ms >= 0 ? &tv : NULL);
	}
}

#else /* !COMPOSITOR */

int compignore(XErrorEvent *ee) { (void)ee; return 0; }
void compinit(void) {}
void compcleanup(void) {}
int compwants(XEvent *ev) { (void)ev; return 0; }
int compdragevent(XEvent *ev, int keep) { (void)ev; (void)keep; return 0; }
int compevent(XEvent *ev) { (void)ev; return 0; }
void compfadein(Window w) { (void)w; }
void compfadeout(Window w) { (void)w; }
int comptimeout(void) { return -1; }
void comppaint(void) {}
void compifevent(XEvent *ev, Bool (*pred)(Display *, XEvent *, XPointer)) { XIfEvent(dpy, ev, pred, NULL); }

#endif /* COMPOSITOR */
