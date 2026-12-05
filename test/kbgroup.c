/* kbgroup N: lock the core keyboard's XKB group to N (0 based), as a
 * layout switch key would. */
#include <stdio.h>
#include <stdlib.h>
#include <X11/Xlib.h>
#include <X11/XKBlib.h>

int
main(int argc, char *argv[])
{
	Display *dpy;

	if (argc != 2) {
		fputs("usage: kbgroup N\n", stderr);
		return 2;
	}
	if (!(dpy = XkbOpenDisplay(NULL, NULL, NULL, NULL, NULL, NULL))) {
		fputs("kbgroup: no display with XKB\n", stderr);
		return 1;
	}
	if (!XkbLockGroup(dpy, XkbUseCoreKbd, (unsigned int)atoi(argv[1])))
		return 1;
	XSync(dpy, False);
	XCloseDisplay(dpy);
	return 0;
}
