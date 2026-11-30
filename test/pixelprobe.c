/* Test helper: sample one root pixel every 10ms.
 *
 * usage: pixelprobe X Y MS
 * Prints "elapsed_ms rrggbb" per sample for MS milliseconds (what is on
 * screen: with dwm compositing, the overlay's contents). */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static double
now(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

int
main(int argc, char **argv)
{
	Display *dpy;
	XImage *img;
	double t0, t;
	int x, y, ms;

	if (argc < 4 || !(dpy = XOpenDisplay(NULL)))
		return 1;
	x = atoi(argv[1]);
	y = atoi(argv[2]);
	ms = atoi(argv[3]);
	t0 = now();
	while ((t = now() - t0) < ms) {
		if ((img = XGetImage(dpy, DefaultRootWindow(dpy), x, y, 1, 1, AllPlanes, ZPixmap))) {
			printf("%d %06lx\n", (int)t, XGetPixel(img, 0, 0) & 0xffffff);
			XDestroyImage(img);
		}
		fflush(stdout);
		usleep(10000);
	}
	return 0;
}
