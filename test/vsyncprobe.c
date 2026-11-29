/* vblank pacing probe for test/vsync.sh.
 *
 *   vsyncprobe rate
 *     prints the vblank rate (Hz) the X server reports through Present
 *   vsyncprobe count WIN MS
 *     watches the frame (parent) of client WIN for MS milliseconds and
 *     prints "moves N span MS": how many ConfigureNotify changed the frame
 *     geometry, and the time between the first and the last one */
#include <X11/Xlib.h>
#include <X11/extensions/Xpresent.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static long
nowms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static int
rate(Display *dpy)
{
	int op, ev, err, n = 0;
	unsigned long long msc0 = 0, ust0 = 0, msc = 0, ust = 0;
	Window w;
	XEvent e;
	XPresentCompleteNotifyEvent *ce;

	if (!XPresentQueryExtension(dpy, &op, &ev, &err)) {
		puts("rate 0");
		return 1;
	}
	w = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, 1, 1, 0, 0, 0);
	XPresentSelectInput(dpy, w, PresentCompleteNotifyMask);
	while (n < 31) {
		XPresentNotifyMSC(dpy, w, n, 0, 1, 0);
		do {
			XNextEvent(dpy, &e);
		} while (e.type != GenericEvent || e.xcookie.extension != op);
		if (!XGetEventData(dpy, &e.xcookie))
			continue;
		ce = e.xcookie.data;
		if (e.xcookie.evtype == PresentCompleteNotify) {
			if (n == 0) {
				msc0 = ce->msc;
				ust0 = ce->ust;
			}
			msc = ce->msc;
			ust = ce->ust;
			n++;
		}
		XFreeEventData(dpy, &e.xcookie);
	}
	printf("rate %.0f\n", ust > ust0 ? (msc - msc0) * 1e6 / (ust - ust0) : 0.0);
	return 0;
}

static int
count(Display *dpy, Window win, long ms)
{
	Window r, parent, *kids;
	unsigned int nk;
	XEvent e;
	struct pollfd pfd;
	long end, first = -1, last = -1;
	int moves = 0, px = -99999, py = -99999, pw = -1, ph = -1;

	if (!XQueryTree(dpy, win, &r, &parent, &kids, &nk))
		return 1;
	if (kids)
		XFree(kids);
	XSelectInput(dpy, parent, StructureNotifyMask);
	XSync(dpy, False);
	puts("ready");
	fflush(stdout);
	pfd.fd = ConnectionNumber(dpy);
	pfd.events = POLLIN;
	end = nowms() + ms;
	while (nowms() < end) {
		if (!XPending(dpy)) {
			poll(&pfd, 1, 10);
			continue;
		}
		XNextEvent(dpy, &e);
		if (e.type != ConfigureNotify || e.xconfigure.window != parent)
			continue;
		if (e.xconfigure.x == px && e.xconfigure.y == py
		&& e.xconfigure.width == pw && e.xconfigure.height == ph)
			continue;
		px = e.xconfigure.x;
		py = e.xconfigure.y;
		pw = e.xconfigure.width;
		ph = e.xconfigure.height;
		last = nowms();
		if (first < 0)
			first = last;
		moves++;
	}
	printf("moves %d span %ld\n", moves, first < 0 ? 0 : last - first);
	return 0;
}

int
main(int argc, char **argv)
{
	Display *dpy;

	if (argc < 2 || !(dpy = XOpenDisplay(NULL)))
		return 1;
	if (!strcmp(argv[1], "rate"))
		return rate(dpy);
	if (!strcmp(argv[1], "count") && argc == 4)
		return count(dpy, strtoul(argv[2], NULL, 0), atol(argv[3]));
	return 1;
}
