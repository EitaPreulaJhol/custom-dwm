/* Test helper: is the composite overlay window mapped?
 * Prints "mapped" or "unmapped" (a fullscreen window that bypasses dwm's
 * compositor unmaps it). Getting the overlay does not map it again. */
#include <stdio.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xcomposite.h>

int
main(void)
{
	Display *dpy;
	Window root, ov;
	XWindowAttributes wa;

	if (!(dpy = XOpenDisplay(NULL)))
		return 1;
	root = DefaultRootWindow(dpy);
	ov = XCompositeGetOverlayWindow(dpy, root);
	if (!XGetWindowAttributes(dpy, ov, &wa))
		return 1;
	puts(wa.map_state == IsViewable ? "mapped" : "unmapped");
	XCompositeReleaseOverlayWindow(dpy, root);
	XCloseDisplay(dpy);
	return 0;
}
