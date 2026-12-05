/* syncwin NAME DELAYMS LOG: a window that takes _NET_WM_SYNC_REQUEST. It
 * lists the protocol, names an XSync counter, and answers each request
 * DELAYMS after it came (as if it took that long to draw). LOG gets one
 * line per event:
 *	sync N        a request for number N
 *	overlap N     a request that came while the last was not answered
 *	configure W H a new size
 *	ack N         the counter set to N
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/select.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/sync.h>

static double
nowms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int
main(int argc, char *argv[])
{
	Display *dpy;
	Window w;
	XEvent ev;
	XSyncCounter counter;
	XSyncValue v;
	XClassHint ch = { "syncwin", "Syncwin" };
	Atom protocols[2], syncreq, counteratom, wmprotocols;
	FILE *log;
	double delay, due = -1;
	long long want = 0;
	int evb, erb, major, minor, width = 300, height = 200, fd;
	unsigned long cid;

	if (argc != 4) {
		fputs("usage: syncwin NAME DELAYMS LOG\n", stderr);
		return 2;
	}
	delay = atof(argv[2]);
	if (!(log = fopen(argv[3], "w")) || !(dpy = XOpenDisplay(NULL)))
		return 1;
	setvbuf(log, NULL, _IOLBF, 0);
	if (!XSyncQueryExtension(dpy, &evb, &erb) || !XSyncInitialize(dpy, &major, &minor))
		return 1;
	wmprotocols = XInternAtom(dpy, "WM_PROTOCOLS", False);
	syncreq = XInternAtom(dpy, "_NET_WM_SYNC_REQUEST", False);
	counteratom = XInternAtom(dpy, "_NET_WM_SYNC_REQUEST_COUNTER", False);
	w = XCreateSimpleWindow(dpy, DefaultRootWindow(dpy), 0, 0, width, height, 0, 0, 0xffffff);
	XStoreName(dpy, w, argv[1]);
	XSetClassHint(dpy, w, &ch);
	protocols[0] = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	protocols[1] = syncreq;
	XSetWMProtocols(dpy, w, protocols, 2);
	XSyncIntToValue(&v, 0);
	counter = XSyncCreateCounter(dpy, v);
	cid = counter;
	XChangeProperty(dpy, w, counteratom, XA_CARDINAL, 32, PropModeReplace,
		(unsigned char *)&cid, 1);
	XSelectInput(dpy, w, StructureNotifyMask);
	XMapWindow(dpy, w);
	XFlush(dpy);
	fd = ConnectionNumber(dpy);
	for (;;) {
		while (XPending(dpy)) {
			XNextEvent(dpy, &ev);
			if (ev.type == ClientMessage && ev.xclient.message_type == wmprotocols
			&& (Atom)ev.xclient.data.l[0] == syncreq) {
				long long n = (long long)(unsigned long)(ev.xclient.data.l[2] & 0xffffffff)
					| (long long)ev.xclient.data.l[3] << 32;

				if (due >= 0)
					fprintf(log, "overlap %lld\n", n);
				fprintf(log, "sync %lld\n", n);
				want = n;
				due = nowms() + delay;
			} else if (ev.type == ClientMessage) {
				return 0; /* WM_DELETE_WINDOW */
			} else if (ev.type == ConfigureNotify
			&& (ev.xconfigure.width != width || ev.xconfigure.height != height)) {
				width = ev.xconfigure.width;
				height = ev.xconfigure.height;
				fprintf(log, "configure %d %d\n", width, height);
			} else if (ev.type == DestroyNotify) {
				return 0;
			}
		}
		if (due >= 0 && nowms() >= due) {
			XSyncIntsToValue(&v, (unsigned int)(want & 0xffffffff), (int)(want >> 32));
			XSyncSetCounter(dpy, counter, v);
			XFlush(dpy);
			fprintf(log, "ack %lld\n", want);
			due = -1;
		}
		{
			fd_set fds;
			struct timeval tv = { 0, 5000 };

			FD_ZERO(&fds);
			FD_SET(fd, &fds);
			select(fd + 1, &fds, NULL, NULL, &tv);
		}
	}
}
