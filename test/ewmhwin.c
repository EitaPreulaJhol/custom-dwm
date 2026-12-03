/* Test client with EWMH/Motif knobs.
 * usage: ewmhwin NAME CLASS [-motif] [-argb] [-type TYPE] [-wmdelete]
 *   -motif     _MOTIF_WM_HINTS without decorations (client-side ones)
 *   -argb      32-bit ARGB visual (half transparent red)
 *   -type T    _NET_WM_WINDOW_TYPE_T (UTILITY, SPLASH, ...)
 *   -pid       _NET_WM_PID (its command line is what a saved layout runs)
 *   -color RRGGBB  background instead of 3366cc
 *   -geom WxH+X+Y  size and place instead of 300x200+100+100
 *   -strut L R T B _NET_WM_STRUT_PARTIAL over whole edges (docks)
 *   -sticky    _NET_WM_STATE_STICKY before it is mapped
 *   -spawn CMD ARGS...  once mapped, run CMD as a child (the rest of the
 *              arguments): a terminal starting a program
 * The window title is NAME; it runs until killed or closed by the WM. */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <string.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

int
main(int argc, char *argv[])
{
	Display *dpy;
	Window w, root;
	XSetWindowAttributes swa;
	XVisualInfo vi;
	XClassHint ch;
	XEvent ev;
	Atom wmdelete;
	int i, motif = 0, argb = 0, pid = 0, depth, sticky = 0, gx = 100, gy = 100;
	unsigned int gw = 300, gh = 200;
	long strut[12] = { 0 };
	int hasstrut = 0;
	char **spawn = NULL;
	unsigned long color = 0x3366cc;
	const char *type = NULL;
	Visual *visual;
	unsigned long mask = CWBackPixel | CWBorderPixel | CWEventMask;

	if (argc < 3 || !(dpy = XOpenDisplay(NULL)))
		return 1;
	for (i = 3; i < argc; i++) {
		if (!strcmp(argv[i], "-motif"))
			motif = 1;
		else if (!strcmp(argv[i], "-argb"))
			argb = 1;
		else if (!strcmp(argv[i], "-type") && i + 1 < argc)
			type = argv[++i];
		else if (!strcmp(argv[i], "-pid"))
			pid = 1;
		else if (!strcmp(argv[i], "-color") && i + 1 < argc)
			color = strtoul(argv[++i], NULL, 16);
		else if (!strcmp(argv[i], "-geom") && i + 1 < argc)
			sscanf(argv[++i], "%ux%u+%d+%d", &gw, &gh, &gx, &gy);
		else if (!strcmp(argv[i], "-strut") && i + 4 < argc) {
			int k;

			for (k = 0; k < 4; k++)
				strut[k] = strtol(argv[++i], NULL, 10);
			hasstrut = 1;
		} else if (!strcmp(argv[i], "-sticky"))
			sticky = 1;
		else if (!strcmp(argv[i], "-spawn") && i + 1 < argc) {
			spawn = argv + i + 1;
			break;
		}
	}
	signal(SIGCHLD, SIG_IGN);
	root = DefaultRootWindow(dpy);
	depth = DefaultDepth(dpy, DefaultScreen(dpy));
	visual = DefaultVisual(dpy, DefaultScreen(dpy));
	swa.background_pixel = color;
	if (argb && XMatchVisualInfo(dpy, DefaultScreen(dpy), 32, TrueColor, &vi)) {
		depth = 32;
		visual = vi.visual;
		swa.colormap = XCreateColormap(dpy, root, visual, AllocNone);
		swa.background_pixel = 0x80800000; /* premultiplied 50% red */
		mask |= CWColormap;
	}
	swa.border_pixel = 0;
	swa.event_mask = ExposureMask | StructureNotifyMask;
	w = XCreateWindow(dpy, root, gx, gy, gw, gh, 0, depth, InputOutput,
		visual, mask, &swa);
	XStoreName(dpy, w, argv[1]);
	ch.res_name = argv[1];
	ch.res_class = argv[2];
	XSetClassHint(dpy, w, &ch);
	wmdelete = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	XSetWMProtocols(dpy, w, &wmdelete, 1);
	if (motif) {
		long hints[5] = { 2, 0, 0, 0, 0 };
		Atom a = XInternAtom(dpy, "_MOTIF_WM_HINTS", False);
		XChangeProperty(dpy, w, a, a, 32, PropModeReplace, (unsigned char *)hints, 5);
	}
	if (type) {
		char name[128];
		Atom t;
		snprintf(name, sizeof name, "_NET_WM_WINDOW_TYPE_%s", type);
		t = XInternAtom(dpy, name, False);
		XChangeProperty(dpy, w, XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False),
			XA_ATOM, 32, PropModeReplace, (unsigned char *)&t, 1);
	}
	if (pid) {
		long p = (long)getpid();
		XChangeProperty(dpy, w, XInternAtom(dpy, "_NET_WM_PID", False), XA_CARDINAL,
			32, PropModeReplace, (unsigned char *)&p, 1);
	}
	if (hasstrut) {
		int sw = DisplayWidth(dpy, DefaultScreen(dpy));
		int sh = DisplayHeight(dpy, DefaultScreen(dpy));

		strut[5] = strut[7] = sh - 1;
		strut[9] = strut[11] = sw - 1;
		XChangeProperty(dpy, w, XInternAtom(dpy, "_NET_WM_STRUT_PARTIAL", False),
			XA_CARDINAL, 32, PropModeReplace, (unsigned char *)strut, 12);
	}
	if (sticky) {
		Atom a = XInternAtom(dpy, "_NET_WM_STATE_STICKY", False);

		XChangeProperty(dpy, w, XInternAtom(dpy, "_NET_WM_STATE", False), XA_ATOM,
			32, PropModeReplace, (unsigned char *)&a, 1);
	}
	XMapWindow(dpy, w);
	if (spawn) {
		XSync(dpy, False);
		usleep(300000);
		if (fork() == 0) {
			close(ConnectionNumber(dpy));
			execvp(spawn[0], spawn);
			_exit(127);
		}
	}
	for (;;) {
		XNextEvent(dpy, &ev);
		if (ev.type == ClientMessage && (Atom)ev.xclient.data.l[0] == wmdelete)
			break;
	}
	XCloseDisplay(dpy);
	return 0;
}
