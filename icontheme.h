/* See LICENSE file for copyright and license details. */

/* Icon for a window class/instance from the icon theme, as 0xAARRGGBB
 * pixels (w x h, caller frees), or NULL. Without ICONTHEME it always
 * returns NULL. */
unsigned long *iconthemelookup(const char *class, const char *instance, int *w, int *h);

/* Icon `name` (an icon theme name or an absolute .png/.svg path) for the
 * launcher, near size x size (SVGs rendered at that size), from `theme`
 * (empty: the GTK theme, then Adwaita) and the themes it inherits, then
 * hicolor and the pixmap directories; as iconthemelookup(). */
unsigned long *iconthemeicon(const char *name, const char *theme, int size, int *w, int *h);
