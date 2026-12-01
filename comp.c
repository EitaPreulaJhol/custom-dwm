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
 * This is what lets windows fade: a frame, popup, tab strip or the focus
 * outline that appears starts transparent and reaches full opacity in
 * fadeduration seconds; one that goes away (closed, on another tag,
 * minimized, or moved, for the outline and strips) leaves a "ghost", a copy
 * of its last image that fades out where it was while the window itself
 * goes on. A frame's background is None while it is mapped, so a client
 * that unmaps or destroys its window does not wipe the image first.
 *
 * Frames that the layout moves or resizes slide there in slideduration
 * seconds: the window is drawn at a rectangle going from where it was shown
 * to its new place, its current image scaled to that size.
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
 * A window that covers the whole screen on its own (fullscreen, opaque,
 * nothing above it, nothing animating) is left to the server for as long
 * as that lasts (unredirfullscreen): redirection is turned off and the
 * overlay unmapped, so a game or a video goes to the screen without the
 * extra copy and the frame of latency.
 *
 * A window keeps its last image after it is unmapped (the named pixmap
 * outlives the mapping): the overview and the window switcher draw it
 * scaled (compthumb()) for windows on other tags and tasks.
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
#define COMPUNREDIR  0.2 /* s a window covers the screen before it bypasses us */

typedef struct CompWin CompWin;
struct CompWin {
	Window id;           /* None: a ghost, fading out where its window was */
	Window origin;       /* a ghost's window */
	int x, y, w, h, bw;  /* w, h without the border */
	int viewable, inputonly, argb, depth;
	Visual *visual;
	Damage damage;
	Pixmap pixmap;       /* the window's contents (named on demand) */
	Picture picture;
	int pw, ph;          /* size of pixmap */
	Pixmap lastpix;      /* while unmapped: its image when it was mapped */
	Picture lastpict;
	int lpw, lph;
	XserverRegion shape; /* bounding shape in root coordinates, or None */
	int shaped;          /* has a bounding shape: -1 not asked yet, then
	                      * kept up to date by ShapeNotify */
	int geomfresh;       /* x..bw just read from the server: compbind()
	                      * need not ask the pixmap's size */
	XserverRegion under; /* comppaint(): what of it to paint once the
	                      * opaque windows are (not covered by them) */
	int blend;           /* comppaint(): painted in the bottom-up pass */
	double opacity, from, to, t0;
	int fading;
	int sliding;         /* shown at a rectangle going from s* to d* */
	int fresh;           /* shown in this pass: placed, not slid */
	int sx, sy, sw, sh, dx, dy, dw, dh; /* outer rectangles */
	double st0, sprog;
	CompWin *prev, *next; /* stacking order: compbottom ... comptop */
};

static CompWin *compbottom, *comptop;
static Window compoverlay;
static Picture compoverpict, compbackpict, comprootpict, compalphapict;
static Pixmap compbackpix, compalphapix;
static XserverRegion compdirty, compparts;
static XserverRegion comprect, compleft; /* scratch: a rectangle, what is
                                          * left to paint in comppaint() */
static int compdirtyset;
static int compw, comph;
static int compdamageev, compshapeev;
static int compops[4]; /* major opcodes whose errors are ignored */
static int comperrored;
static Atom comprootatoms[2];
static Atom compcmatom;
static XRenderColor compbgcolor;
static int compinflight; /* a presented frame is not on screen yet */
static int compunredir;  /* a fullscreen window bypasses the compositor */
static double compcover; /* since when one could, 0: none can */
static Window compthumbdst; /* the window compthumbpict draws into */
static Picture compthumbpict;

static void compredirect(int on);
static double compsent;  /* when it was presented */
static double compframe; /* when the last frame was painted */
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

/* Frames are timed by refreshrate, not by the vblank: without it,
 * comppaint() would paint after every batch of events (some 200 times a
 * second while windows fade), far more than the screen shows. */
#ifdef PRESENT
#define COMPTIMED   (!compvsyncon && refreshrate > 0)
#else
#define COMPTIMED   (refreshrate > 0)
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

	if (w <= 0 || h <= 0)
		return;
	r.x = x;
	r.y = y;
	r.width = w;
	r.height = h;
	XFixesSetRegion(dpy, comprect, &r, 1);
	XFixesUnionRegion(dpy, compdirty, compdirty, comprect);
	compdirtyset = 1;
}

static void
compdirtyall(void)
{
	compdirtyrect(0, 0, compw, comph);
}

/* Ease out: fast at first, settling at the end. */
static double
compease(double t)
{
	t = 1.0 - t;
	return 1.0 - t * t * t;
}

/* The outer rectangle cw is shown at: its own, or one of its slide. */
static void
compdisp(CompWin *cw, int *x, int *y, int *w, int *h)
{
	double e;

	if (!cw->sliding) {
		*x = cw->x;
		*y = cw->y;
		*w = cw->w + 2 * cw->bw;
		*h = cw->h + 2 * cw->bw;
		return;
	}
	e = compease(cw->sprog);
	*x = cw->sx + (int)((cw->dx - cw->sx) * e + (cw->dx > cw->sx ? 0.5 : -0.5));
	*y = cw->sy + (int)((cw->dy - cw->sy) * e + (cw->dy > cw->sy ? 0.5 : -0.5));
	*w = MAX(1, cw->sw + (int)((cw->dw - cw->sw) * e + (cw->dw > cw->sw ? 0.5 : -0.5)));
	*h = MAX(1, cw->sh + (int)((cw->dh - cw->sh) * e + (cw->dh > cw->sh ? 0.5 : -0.5)));
}

static void
compdirtywin(CompWin *cw)
{
	int x, y, w, h;

	if (cw->viewable || !cw->id) {
		compdisp(cw, &x, &y, &w, &h);
		compdirtyrect(x, y, w, h);
	}
}

static void
complastfree(CompWin *cw)
{
	if (cw->lastpict)
		XRenderFreePicture(dpy, cw->lastpict);
	if (cw->lastpix)
		XFreePixmap(dpy, cw->lastpix);
	cw->lastpict = None;
	cw->lastpix = None;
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
	Window r;
	int i;
	unsigned int pw, ph, u;

	if (!(fmt = XRenderFindVisualFormat(dpy, cw->visual)))
		return 0;
	cw->pixmap = XCompositeNameWindowPixmap(dpy, cw->id);
	/* the server may have resized the window already (its ConfigureNotify
	 * not read yet): a slide scales by the size the pixmap really has.
	 * Not asked when the geometry was read from the server just now. */
	if (cw->geomfresh) {
		cw->pw = cw->w + 2 * cw->bw;
		cw->ph = cw->h + 2 * cw->bw;
	} else if (XGetGeometry(dpy, cw->pixmap, &r, &i, &i, &pw, &ph, &u, &u)) {
		cw->pw = pw;
		cw->ph = ph;
	} else {
		cw->pw = cw->w + 2 * cw->bw;
		cw->ph = cw->h + 2 * cw->bw;
	}
	cw->geomfresh = 0;
	pa.subwindow_mode = IncludeInferiors;
	cw->picture = XRenderCreatePicture(dpy, cw->pixmap, fmt, CPSubwindowMode, &pa);
	XRenderSetPictureFilter(dpy, cw->picture, FilterBilinear, NULL, 0);
	complastfree(cw); /* the live image replaces it */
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
	/* asked once (a round trip); ShapeNotify tells of changes after */
	if (cw->shaped < 0)
		cw->shaped = XShapeQueryExtents(dpy, cw->id, &bs, &xbs, &ybs, &wbs, &hbs,
			&cs, &xcs, &ycs, &wcs, &hcs) && bs;
	if (!cw->shaped)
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
	cw->depth = wa.depth;
	cw->opacity = 1.0;
	cw->shaped = -1;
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
	complastfree(cw);
	if (cw->shape)
		XFixesDestroyRegion(dpy, cw->shape);
	if (cw->under)
		XFixesDestroyRegion(dpy, cw->under);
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
	comprect = XFixesCreateRegion(dpy, NULL, 0);
	compleft = XFixesCreateRegion(dpy, NULL, 0);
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
	if (compthumbpict)
		XRenderFreePicture(dpy, compthumbpict);
	compthumbpict = None;
	compthumbdst = None;
	XFixesDestroyRegion(dpy, compdirty);
	XFixesDestroyRegion(dpy, compparts);
	XFixesDestroyRegion(dpy, comprect);
	XFixesDestroyRegion(dpy, compleft);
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

		if (thumbsource(de->drawable))
			thumbsdirty = 1;
		if ((cw = compfind(de->drawable)) && cw->sliding) {
			XDamageSubtract(dpy, de->damage, None, None);
			compdirtywin(cw); /* shown scaled elsewhere */
		} else if (cw) {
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
			cw->shaped = se->shaped;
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
			/* keep the image for the thumbnails */
			if (cw->picture) {
				complastfree(cw);
				cw->lastpix = cw->pixmap;
				cw->lastpict = cw->picture;
				cw->lpw = cw->pw;
				cw->lph = cw->ph;
				cw->pixmap = None;
				cw->picture = None;
			}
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
		cw->geomfresh = 0; /* the event may be older than what was read */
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

/* A copy of what cw shows now, fading out where it is: cw (viewable, bound)
 * goes on by itself. */
static void
compghost(CompWin *cw)
{
	CompWin *g;
	XRenderPictFormat *fmt;

	if (!(fmt = XRenderFindVisualFormat(dpy, cw->visual)))
		return;
	g = ecalloc(1, sizeof(CompWin));
	*g = *cw;
	g->id = None;
	g->origin = cw->id;
	g->damage = None;
	g->under = None;
	g->prev = g->next = NULL;
	g->pixmap = XCreatePixmap(dpy, root, cw->pw, cw->ph, cw->depth);
	g->picture = XRenderCreatePicture(dpy, g->pixmap, fmt, 0, NULL);
	XRenderSetPictureFilter(dpy, g->picture, FilterBilinear, NULL, 0);
	XRenderComposite(dpy, PictOpSrc, cw->picture, None, g->picture,
		0, 0, 0, 0, 0, 0, cw->pw, cw->ph);
	if (cw->shape) {
		g->shape = XFixesCreateRegion(dpy, NULL, 0);
		XFixesCopyRegion(dpy, g->shape, cw->shape);
	}
	g->from = cw->opacity;
	g->to = 0.0;
	g->t0 = compnow();
	g->fading = 1;
	compinsert(g, cw);
	compdirtywin(g);
}

/* w appears (mapped, or shown at a new place): from transparent to
 * opaque. With resume, a ghost of w still fading out is taken back: w
 * goes on from that ghost's opacity (a tag shown again right away). */
void
compfadein(Window w, int resume)
{
	CompWin *cw, *g;
	XWindowAttributes wa;
	double from = 0.0;

	if (!compon || !(cw = compadd(w)))
		return;
	/* just mapped: its MapNotify may wait in the queue for long (a
	 * switcher or drag loop only takes the events it handles) */
	if (!cw->viewable && XGetWindowAttributes(dpy, w, &wa)
	&& wa.map_state == IsViewable) {
		compunbind(cw);
		cw->x = wa.x;
		cw->y = wa.y;
		cw->w = wa.width;
		cw->h = wa.height;
		cw->bw = wa.border_width;
		cw->viewable = 1;
		cw->geomfresh = 1;
		compshape(cw);
	}
	cw->fresh = 1; /* the layout that follows puts it in place */
	if (fadeduration <= 0)
		return;
	for (g = compbottom; resume && g; g = g->next)
		if (!g->id && g->origin == w && g->fading && g->to == 0.0) {
			from = g->opacity;
			compdirtywin(g);
			compfree(g);
			break;
		}
	cw->from = cw->opacity = from;
	cw->to = 1.0;
	cw->t0 = compnow();
	cw->fading = 1;
	compdirtywin(cw);
}

/* w is about to go away (unmapped or destroyed) or to move: leave a ghost
 * of its current image fading out where it is. */
void
compfadeout(Window w)
{
	CompWin *cw;
	XWindowAttributes wa;

	if (!compon || fadeduration <= 0 || !(cw = compfind(w)))
		return;
	/* a fullscreen window had the screen to itself: take it back, the
	 * server copies the windows' contents into their pixmaps again */
	if (compunredir)
		compredirect(1);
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
	cw->geomfresh = 1;
	compshape(cw);
	if (!compbind(cw))
		return;
	compghost(cw);
	compdirtywin(cw);
}

/* The layout moves or resizes w to the outer rectangle x, y, ow, oh: with
 * animate, it slides there from where it is shown; else a slide stops. */
void
compslide(Window w, int x, int y, int ow, int oh, int animate)
{
	CompWin *cw;
	int fx, fy, fw, fh;

	if (!compon || !(cw = compfind(w)))
		return;
	if (!animate || slideduration <= 0 || !cw->viewable || cw->fresh) {
		if (cw->sliding) {
			compdirtywin(cw);
			cw->sliding = 0;
		}
		return;
	}
	if (cw->sliding && cw->dx == x && cw->dy == y && cw->dw == ow && cw->dh == oh)
		return; /* already on its way there */
	compdisp(cw, &fx, &fy, &fw, &fh);
	if (fx == x && fy == y && fw == ow && fh == oh) {
		cw->sliding = 0;
		return;
	}
	compdirtywin(cw);
	cw->sx = fx;
	cw->sy = fy;
	cw->sw = fw;
	cw->sh = fh;
	cw->dx = x;
	cw->dy = y;
	cw->dw = ow;
	cw->dh = oh;
	cw->st0 = compnow();
	cw->sprog = 0.0;
	cw->sliding = 1;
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
		fading = cw->fading || cw->sliding;
	if (!fading && !compdirtyset) {
		/* a window covering the screen bypasses us after a moment */
		if (compcover > 0 && !compunredir)
			return MAX(1, (int)((compcover + COMPUNREDIR - compnow()) * 1000) + 1);
		return -1;
	}
	/* waiting for the vblank: its PresentCompleteNotify wakes us up,
	 * the timeout only covers one that never comes (monitor off) */
	if (compinflight)
		return MAX(1, (int)((compsent + COMPSTALL - compnow()) * 1000) + 1);
	if (COMPTIMED)
		return MAX(1, (int)((compframe + 1.0 / refreshrate - compnow()) * 1000) + 1);
	return MAX(1, 1000 / MAX(1, refreshrate));
}

static void
companimate(double now)
{
	CompWin *cw, *next;
	double t;

	for (cw = compbottom; cw; cw = next) {
		next = cw->next;
		cw->fresh = 0; /* the pass that showed it is over */
		if (cw->sliding) {
			compdirtywin(cw);
			t = (now - cw->st0) / slideduration;
			if (t >= 1.0)
				cw->sliding = 0;
			else
				cw->sprog = MAX(t, 0.0);
			compdirtywin(cw);
		}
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

/* The window that covers the whole screen on its own, if one does: the
 * topmost one shown, opaque, unshaped and not animating, with nothing
 * fading or sliding anywhere. */
static CompWin *
compcoverwin(void)
{
	CompWin *cw;

	for (cw = compbottom; cw; cw = cw->next)
		if (cw->fading || cw->sliding || !cw->id)
			return NULL;
	for (cw = comptop; cw; cw = cw->prev)
		if (cw->viewable && !cw->inputonly)
			break;
	if (!cw || cw->argb || cw->shape || cw->opacity < 1.0
	|| cw->x > 0 || cw->y > 0
	|| cw->x + cw->w + 2 * cw->bw < compw || cw->y + cw->h + 2 * cw->bw < comph)
		return NULL;
	return cw;
}

static void
compredirect(int on)
{
	CompWin *cw;

	if (on == !compunredir)
		return;
	if (!on) {
		XCompositeUnredirectSubwindows(dpy, root, CompositeRedirectManual);
		XUnmapWindow(dpy, compoverlay);
		/* the pixmaps are no longer the windows' contents */
		for (cw = compbottom; cw; cw = cw->next)
			if (cw->id)
				compunbind(cw);
		compunredir = 1;
		return;
	}
	XCompositeRedirectSubwindows(dpy, root, CompositeRedirectManual);
	XMapWindow(dpy, compoverlay);
	compunredir = 0;
	compcover = 0;
	thumbsdirty = 1; /* images can be read again */
#ifdef PRESENT
	{
		XRectangle r = { 0, 0, compw, comph };
		int i;

		for (i = 0; compvsyncon && i < COMPBUFS; i++) {
			XFixesSetRegion(dpy, compbufs[i].stale, &r, 1);
			compbufs[i].busy = 0;
		}
		compinflight = 0;
	}
#endif /* PRESENT */
	compdirtyall();
}

/* Leave a window that covers the screen to the server (after it did for
 * COMPUNREDIR), take the screen back as soon as it does not. */
static int
compbypass(double now)
{
	if (!unredirfullscreen)
		return 0;
	if (!compcoverwin()) {
		compcover = 0;
		compredirect(1);
		return 0;
	}
	if (compunredir)
		return 1;
	if (compcover <= 0)
		compcover = now;
	if (now - compcover < COMPUNREDIR)
		return 0;
	compredirect(0);
	return 1;
}

void
comppaint(void)
{
	CompWin *cw;
	XRenderColor a = { 0, 0, 0, 0 };
	int op, b = -1, dx, dy, dw, dh, scaled;
	double now;

	if (!compon)
		return;
	(void)b;
	now = compnow();
	companimate(now);
	if (compbypass(now)) {
		/* nothing of ours is on screen */
		XFixesSetRegion(dpy, compdirty, NULL, 0);
		compdirtyset = 0;
		return;
	}
	if (!compdirtyset)
		return;
	if (COMPTIMED && now - compframe < 1.0 / refreshrate)
		return; /* comptimeout() wakes us up for the next frame */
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
	/* Top down, the opaque windows (unscaled, unshaped, not fading, no
	 * alpha) are painted with what is left of the dirty region and take
	 * their rectangle out of it: nothing below them is painted there.
	 * The others keep what was left above them (under) and are blended
	 * bottom up over the background, which gets what is left at the end. */
	XFixesCopyRegion(dpy, compleft, compdirty);
	for (cw = comptop; cw; cw = cw->prev) {
		cw->blend = 0;
		if ((!cw->viewable && cw->id) || cw->inputonly || cw->opacity <= 0.0)
			continue;
		compdisp(cw, &dx, &dy, &dw, &dh);
		if (dx >= compw || dy >= comph || dx + dw <= 0 || dy + dh <= 0)
			continue;
		if (!compbind(cw))
			continue;
		if (!cw->id || cw->argb || cw->shape || cw->opacity < 1.0
		|| dw != cw->pw || dh != cw->ph) {
			if (!cw->under)
				cw->under = XFixesCreateRegion(dpy, NULL, 0);
			XFixesCopyRegion(dpy, cw->under, compleft);
			cw->blend = 1;
			continue;
		}
		XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, compleft);
		XRenderComposite(dpy, PictOpSrc, cw->picture, None, compbackpict,
			0, 0, 0, 0, dx, dy, dw, dh);
		{
			XRectangle r = { dx, dy, dw, dh };

			XFixesSetRegion(dpy, comprect, &r, 1);
			XFixesSubtractRegion(dpy, compleft, compleft, comprect);
		}
	}
	XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, compleft);
	if (comprootpict)
		XRenderComposite(dpy, PictOpSrc, comprootpict, None, compbackpict,
			0, 0, 0, 0, 0, 0, compw, comph);
	else
		XRenderFillRectangle(dpy, PictOpSrc, compbackpict, &compbgcolor,
			0, 0, compw, comph);
	for (cw = compbottom; cw; cw = cw->next) {
		if (!cw->blend)
			continue;
		cw->blend = 0;
		compdisp(cw, &dx, &dy, &dw, &dh);
		/* sliding: the shape is where the window is, not where it is
		 * shown (frames are not shaped) */
		scaled = dw != cw->pw || dh != cw->ph;
		if (scaled) {
			XTransform xf = {{
				{ XDoubleToFixed((double)cw->pw / dw), 0, 0 },
				{ 0, XDoubleToFixed((double)cw->ph / dh), 0 },
				{ 0, 0, XDoubleToFixed(1.0) } }};

			XRenderSetPictureTransform(dpy, cw->picture, &xf);
		}
		if (cw->shape && !cw->sliding)
			XFixesIntersectRegion(dpy, cw->under, cw->under, cw->shape);
		XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, cw->under);
		op = cw->argb || cw->opacity < 1.0 ? PictOpOver : PictOpSrc;
		if (cw->opacity < 1.0) {
			a.alpha = (unsigned short)(cw->opacity * 0xffff);
			XRenderFillRectangle(dpy, PictOpSrc, compalphapict, &a, 0, 0, 1, 1);
		}
		XRenderComposite(dpy, op, cw->picture,
			cw->opacity < 1.0 ? compalphapict : None, compbackpict,
			0, 0, 0, 0, dx, dy, dw, dh);
		if (scaled) {
			XTransform id = {{
				{ XDoubleToFixed(1.0), 0, 0 },
				{ 0, XDoubleToFixed(1.0), 0 },
				{ 0, 0, XDoubleToFixed(1.0) } }};

			XRenderSetPictureTransform(dpy, cw->picture, &id);
		}
	}
	/* as a source below, the back buffer's clip applies too */
	XFixesSetPictureClipRegion(dpy, compbackpict, 0, 0, compdirty);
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
	compframe = now;
	XFlush(dpy);
}

static Picture
compthumbtarget(Window dst)
{
	XWindowAttributes wa;
	XRenderPictFormat *fmt;

	if (dst == compthumbdst && compthumbpict)
		return compthumbpict;
	if (compthumbpict)
		XRenderFreePicture(dpy, compthumbpict);
	compthumbpict = None;
	compthumbdst = None;
	if (!XGetWindowAttributes(dpy, dst, &wa)
	|| !(fmt = XRenderFindVisualFormat(dpy, wa.visual)))
		return None;
	compthumbpict = XRenderCreatePicture(dpy, dst, fmt, 0, NULL);
	compthumbdst = dst;
	return compthumbpict;
}

static void
compscaled(Picture src, int sw, int sh, int op, Picture dst, int x, int y, int w, int h)
{
	XTransform xf = {{
		{ XDoubleToFixed((double)sw / w), 0, 0 },
		{ 0, XDoubleToFixed((double)sh / h), 0 },
		{ 0, 0, XDoubleToFixed(1.0) } }};
	XTransform id = {{
		{ XDoubleToFixed(1.0), 0, 0 },
		{ 0, XDoubleToFixed(1.0), 0 },
		{ 0, 0, XDoubleToFixed(1.0) } }};

	if (w < 1 || h < 1 || sw < 1 || sh < 1)
		return;
	XRenderSetPictureTransform(dpy, src, &xf);
	XRenderComposite(dpy, op, src, None, dst, 0, 0, 0, 0, x, y, w, h);
	XRenderSetPictureTransform(dpy, src, &id);
}

/* Draw window w's image (live, or the last one it showed) into dst,
 * scaled to x, y, tw, th. 0: there is none (never shown since dwm
 * started, or no compositor). */
int
compthumb(Window dst, Window w, int x, int y, int tw, int th)
{
	CompWin *cw;
	Picture d;

	if (!compon || compunredir || !(cw = compfind(w)) || !(d = compthumbtarget(dst)))
		return 0;
	if (cw->viewable && compbind(cw))
		compscaled(cw->picture, cw->pw, cw->ph, cw->argb ? PictOpOver : PictOpSrc,
			d, x, y, tw, th);
	else if (cw->lastpict)
		compscaled(cw->lastpict, cw->lpw, cw->lph, cw->argb ? PictOpOver : PictOpSrc,
			d, x, y, tw, th);
	else
		return 0;
	return 1;
}

/* Keep what compthumb() draws into dst inside x, y, w, h (w 0: no limit). */
void
compthumbclip(Window dst, int x, int y, int w, int h)
{
	Picture d;
	XRectangle r = { x, y, w, h };

	if (!compon || !(d = compthumbtarget(dst)))
		return;
	if (w > 0 && h > 0)
		XRenderSetPictureClipRectangles(dpy, d, 0, 0, &r, 1);
	else
		XFixesSetPictureClipRegion(dpy, d, 0, 0, None);
}

/* The desktop (wallpaper or compbg) of the screen area sx, sy, sw, sh,
 * scaled into dst at x, y, w, h. */
void
compthumbdesk(Window dst, int sx, int sy, int sw, int sh, int x, int y, int w, int h)
{
	Picture d;
	XTransform xf = {{
		{ XDoubleToFixed((double)sw / MAX(1, w)), 0, XDoubleToFixed(sx) },
		{ 0, XDoubleToFixed((double)sh / MAX(1, h)), XDoubleToFixed(sy) },
		{ 0, 0, XDoubleToFixed(1.0) } }};
	XTransform id = {{
		{ XDoubleToFixed(1.0), 0, 0 },
		{ 0, XDoubleToFixed(1.0), 0 },
		{ 0, 0, XDoubleToFixed(1.0) } }};

	if (!compon || !(d = compthumbtarget(dst)))
		return;
	if (!comprootpict) {
		XRenderFillRectangle(dpy, PictOpSrc, d, &compbgcolor, x, y, w, h);
		return;
	}
	XRenderSetPictureTransform(dpy, comprootpict, &xf);
	XRenderComposite(dpy, PictOpSrc, comprootpict, None, d, 0, 0, 0, 0, x, y, w, h);
	XRenderSetPictureTransform(dpy, comprootpict, &id);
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
void compfadein(Window w, int resume) { (void)w; (void)resume; }
void compslide(Window w, int x, int y, int ow, int oh, int animate) { (void)w; (void)x; (void)y; (void)ow; (void)oh; (void)animate; }
void compfadeout(Window w) { (void)w; }
void compthumbclip(Window dst, int x, int y, int w, int h) { (void)dst; (void)x; (void)y; (void)w; (void)h; }
int compthumb(Window dst, Window w, int x, int y, int tw, int th) { (void)dst; (void)w; (void)x; (void)y; (void)tw; (void)th; return 0; }
void compthumbdesk(Window dst, int sx, int sy, int sw, int sh, int x, int y, int w, int h) { (void)dst; (void)sx; (void)sy; (void)sw; (void)sh; (void)x; (void)y; (void)w; (void)h; }
int comptimeout(void) { return -1; }
void comppaint(void) {}
void compifevent(XEvent *ev, Bool (*pred)(Display *, XEvent *, XPointer)) { XIfEvent(dpy, ev, pred, NULL); }

#endif /* COMPOSITOR */
