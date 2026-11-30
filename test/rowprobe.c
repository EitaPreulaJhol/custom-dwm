/* Test helper: sample one screen row every ms.
 *
 * usage: rowprobe Y MS X0 X1 COLOR
 * Prints "elapsed_ms n" per change: n pixels of the row from X0 to X1 are
 * COLOR (rrggbb, give or take 3 per channel: blending and scaling round),
 * e.g. how much of a stretch a window covers while it slides. */
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

static int
near(unsigned long a, unsigned long b)
{
	int i, d;

	for (i = 0; i < 24; i += 8) {
		d = (int)((a >> i) & 0xff) - (int)((b >> i) & 0xff);
		if (d > 3 || d < -3)
			return 0;
	}
	return 1;
}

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
	int y, ms, x0, x1, x, n, last = -1;
	unsigned long col;

	if (argc < 6 || !(dpy = XOpenDisplay(NULL)))
		return 1;
	y = atoi(argv[1]);
	ms = atoi(argv[2]);
	x0 = atoi(argv[3]);
	x1 = atoi(argv[4]);
	col = strtoul(argv[5], NULL, 16);
	t0 = now();
	while ((t = now() - t0) < ms) {
		if ((img = XGetImage(dpy, DefaultRootWindow(dpy), x0, y, x1 - x0, 1, AllPlanes, ZPixmap))) {
			for (n = 0, x = 0; x < x1 - x0; x++)
				n += near(XGetPixel(img, x, 0) & 0xffffff, col);
			XDestroyImage(img);
			if (n != last)
				printf("%d %d\n", (int)t, n);
			last = n;
		}
		fflush(stdout);
		usleep(1000);
	}
	return 0;
}
