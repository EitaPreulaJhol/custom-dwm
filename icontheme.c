/* See LICENSE file for copyright and license details.
 *
 * Icon theme lookup for clients without _NET_WM_ICON: a small subset of the
 * freedesktop icon theme spec. The icon name comes from the window class and
 * instance, directly or through the Icon= key of a matching .desktop file.
 * The current GTK icon theme (gtk-3.0 settings.ini) and the themes it
 * inherits are searched, then hicolor, then /usr/share/pixmaps. In each
 * theme a PNG (libpng) is preferred; otherwise an SVG (scalable or sized
 * directory) is rendered with nanosvg at the icon size. Absolute Icon=
 * paths are only accepted inside the XDG icon and pixmap directories, and
 * class/instance names with a slash are ignored.
 */
#ifdef ICONTHEME
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <png.h>

/* bundled third-party code: its C11 anonymous unions are fine */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#define NANOSVG_IMPLEMENTATION
#define NANOSVGRAST_IMPLEMENTATION
/* bundled as is: its own warnings are not ours */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "nanosvg/nanosvg.h"
#include "nanosvg/nanosvgrast.h"
#pragma GCC diagnostic pop
#pragma GCC diagnostic pop

#include "icontheme.h"
#include "util.h"

#define SVGSIZE    16  /* rendered at the size the bar and titles show */

#define MAXTHEMES  8
#define MAXBASES   12

static char bases[MAXBASES][1024];
static int nbases = -1;
static char themes[MAXTHEMES][128];
static int nthemes;

static const int sizes[] = { 16, 22, 24, 32, 48, 64, 96, 128, 256, 512 };
static const char *const categories[] = { "apps", "legacy" };

static void
addbase(const char *dir, const char *suffix)
{
	if (nbases >= MAXBASES || !dir || !*dir)
		return;
	snprintf(bases[nbases++], sizeof bases[0], "%s%s", dir, suffix);
}

/* XDG data directories that hold "icons" and "applications". */
static void
initbases(void)
{
	const char *home = getenv("HOME"), *data = getenv("XDG_DATA_HOME");
	const char *dirs = getenv("XDG_DATA_DIRS");
	char buf[1024], *tok, *save;

	nbases = 0;
	if (data && *data)
		addbase(data, "");
	else if (home) {
		snprintf(buf, sizeof buf, "%s/.local/share", home);
		addbase(buf, "");
	}
	snprintf(buf, sizeof buf, "%s", dirs && *dirs ? dirs : "/usr/local/share:/usr/share");
	for (tok = strtok_r(buf, ":", &save); tok; tok = strtok_r(NULL, ":", &save))
		addbase(tok, "");
}

static int
hastheme(const char *name)
{
	int i;

	for (i = 0; i < nthemes; i++)
		if (!strcmp(themes[i], name))
			return 1;
	return 0;
}

/* Value of `key=` in an ini-style file, or 0. */
static int
inivalue(const char *path, const char *key, char *out, size_t outsz)
{
	FILE *f;
	char line[1024], *v, *e;
	size_t kl = strlen(key);

	if (!(f = fopen(path, "r")))
		return 0;
	while (fgets(line, sizeof line, f)) {
		for (v = line; isspace((unsigned char)*v); v++);
		if (strncmp(v, key, kl))
			continue;
		v += kl;
		while (isspace((unsigned char)*v))
			v++;
		if (*v++ != '=')
			continue;
		while (isspace((unsigned char)*v))
			v++;
		for (e = v + strlen(v); e > v && isspace((unsigned char)e[-1]); e--);
		*e = '\0';
		if (*v == '"' && e > v + 1 && e[-1] == '"') {
			v++;
			e[-1] = '\0';
		}
		snprintf(out, outsz, "%s", v);
		fclose(f);
		return 1;
	}
	fclose(f);
	return 0;
}

static void
addtheme(const char *name, int depth)
{
	char path[1280], inherits[512], *tok, *save;
	int i;

	if (!name || !*name || depth > 4 || nthemes >= MAXTHEMES || hastheme(name))
		return;
	snprintf(themes[nthemes++], sizeof themes[0], "%s", name);
	for (i = 0; i < nbases; i++) {
		snprintf(path, sizeof path, "%s/icons/%s/index.theme", bases[i], name);
		if (inivalue(path, "Inherits", inherits, sizeof inherits)) {
			for (tok = strtok_r(inherits, ",", &save); tok;
			     tok = strtok_r(NULL, ",", &save))
				addtheme(tok, depth + 1);
			break;
		}
	}
}

static void
initthemes(void)
{
	const char *home = getenv("HOME"), *cfg = getenv("XDG_CONFIG_HOME");
	char path[1024], name[128];

	initbases();
	if (cfg && *cfg)
		snprintf(path, sizeof path, "%s/gtk-3.0/settings.ini", cfg);
	else
		snprintf(path, sizeof path, "%s/.config/gtk-3.0/settings.ini", home ? home : "");
	if (inivalue(path, "gtk-icon-theme-name", name, sizeof name))
		addtheme(name, 0);
	addtheme("hicolor", 0);
}

/* Decode a PNG into 0xAARRGGBB longs (the _NET_WM_ICON layout). */
static unsigned long *
loadpng(const char *path, int *w, int *h)
{
	png_image img;
	unsigned char *buf;
	unsigned long *argb;
	size_t i, n;

	memset(&img, 0, sizeof img);
	img.version = PNG_IMAGE_VERSION;
	if (!png_image_begin_read_from_file(&img, path))
		return NULL;
	if (!img.width || !img.height || img.width > 1024 || img.height > 1024) {
		png_image_free(&img);
		return NULL;
	}
	img.format = PNG_FORMAT_ARGB;
	buf = malloc(PNG_IMAGE_SIZE(img));
	if (!buf) {
		png_image_free(&img);
		return NULL;
	}
	if (!png_image_finish_read(&img, NULL, buf, 0, NULL)) {
		free(buf);
		return NULL;
	}
	n = (size_t)img.width * img.height;
	argb = ecalloc(n, sizeof *argb);
	for (i = 0; i < n; i++)
		argb[i] = ((unsigned long)buf[i * 4] << 24)
			| ((unsigned long)buf[i * 4 + 1] << 16)
			| ((unsigned long)buf[i * 4 + 2] << 8)
			| buf[i * 4 + 3];
	free(buf);
	*w = img.width;
	*h = img.height;
	return argb;
}

/* Render an SVG into a size x size square (aspect kept, centered) as
 * 0xAARRGGBB longs. */
static unsigned long *
loadsvgsize(const char *path, int size, int *w, int *h)
{
	NSVGimage *img;
	NSVGrasterizer *rast;
	unsigned char *buf;
	unsigned long *argb = NULL;
	float scale, iw, ih;
	int i, n = size * size;

	if (!(img = nsvgParseFromFile(path, "px", 96.0f)))
		return NULL;
	iw = img->width;
	ih = img->height;
	if (iw <= 0 || ih <= 0 || !(rast = nsvgCreateRasterizer())) {
		nsvgDelete(img);
		return NULL;
	}
	scale = size / (iw > ih ? iw : ih);
	buf = ecalloc(n, 4);
	nsvgRasterize(rast, img, (size - iw * scale) / 2, (size - ih * scale) / 2,
		scale, buf, size, size, size * 4);
	nsvgDeleteRasterizer(rast);
	nsvgDelete(img);
	for (i = 0; i < n && !buf[i * 4 + 3]; i++);
	if (i < n) { /* not fully transparent (unsupported content) */
		argb = ecalloc(n, sizeof *argb);
		for (i = 0; i < n; i++)
			argb[i] = ((unsigned long)buf[i * 4 + 3] << 24)
				| ((unsigned long)buf[i * 4] << 16)
				| ((unsigned long)buf[i * 4 + 1] << 8)
				| buf[i * 4 + 2];
		*w = *h = size;
	}
	free(buf);
	return argb;
}

static unsigned long *
loadsvg(const char *path, int *w, int *h)
{
	return loadsvgsize(path, SVGSIZE, w, h);
}

static unsigned long *
loadfile(const char *path, int svg, int *w, int *h)
{
	if (access(path, R_OK))
		return NULL;
	return svg ? loadsvg(path, w, h) : loadpng(path, w, h);
}

/* An absolute Icon= path must stay inside an XDG icon or pixmap directory:
 * WM_CLASS/instance can also reach findicon(), and a client must not make
 * dwm read arbitrary files. */
static int
iconpath(const char *path)
{
	char base[PATH_MAX];
	const char *p;
	size_t len;
	unsigned int b;

	if (!path || path[0] != '/')
		return 0;
	for (b = 0; b < (unsigned int)nbases; b++) {
		if (!realpath(bases[b], base))
			continue;
		len = strlen(base);
		while (len > 1 && base[len - 1] == '/')
			len--;
		if (strncmp(path, base, len) || path[len] != '/')
			continue;
		p = path + len;
		if (!strncmp(p, "/icons/", 7) || !strncmp(p, "/pixmaps/", 9))
			return 1;
	}
	return 0;
}

static unsigned long *
findicon(const char *name, int allowabs, int *w, int *h)
{
	char path[1536], resolved[PATH_MAX];
	const char *ext;
	unsigned long *p;
	unsigned int b, t, s, k;

	if (!name || !*name || strchr(name, '/')) {
		if (!allowabs || !name || name[0] != '/' || !(ext = strrchr(name, '.')))
			return NULL;
		if (strcmp(ext, ".png") && strcmp(ext, ".svg"))
			return NULL;
		if (!realpath(name, resolved) || !iconpath(resolved))
			return NULL;
		return loadfile(resolved, !strcmp(ext, ".svg"), w, h);
	}
	for (t = 0; t < (unsigned int)nthemes; t++) {
		for (s = 0; s < LENGTH(sizes); s++)
			for (b = 0; b < (unsigned int)nbases; b++)
				for (k = 0; k < LENGTH(categories); k++) {
					snprintf(path, sizeof path, "%s/icons/%s/%dx%d/%s/%s.png",
						bases[b], themes[t], sizes[s], sizes[s],
						categories[k], name);
					if ((p = loadfile(path, 0, w, h)))
						return p;
				}
		/* SVG-only themes (Papirus, Adwaita, ...): scalable first,
		 * then the sized directories that hold SVGs */
		for (b = 0; b < (unsigned int)nbases; b++)
			for (k = 0; k < LENGTH(categories); k++) {
				snprintf(path, sizeof path, "%s/icons/%s/scalable/%s/%s.svg",
					bases[b], themes[t], categories[k], name);
				if ((p = loadfile(path, 1, w, h)))
					return p;
				for (s = 0; s < LENGTH(sizes); s++) {
					snprintf(path, sizeof path, "%s/icons/%s/%dx%d/%s/%s.svg",
						bases[b], themes[t], sizes[s], sizes[s],
						categories[k], name);
					if ((p = loadfile(path, 1, w, h)))
						return p;
				}
			}
	}
	for (b = 0; b < (unsigned int)nbases; b++) {
		snprintf(path, sizeof path, "%s/pixmaps/%s.png", bases[b], name);
		if ((p = loadfile(path, 0, w, h)))
			return p;
		snprintf(path, sizeof path, "%s/pixmaps/%s.svg", bases[b], name);
		if ((p = loadfile(path, 1, w, h)))
			return p;
	}
	return NULL;
}

/* A class or instance with a slash could escape the applications/ and
 * icons/ path lookups; skip it. */
static int
validname(const char *s)
{
	return s && *s && !strchr(s, '/');
}

/* Icon= of <name>.desktop in the XDG applications directories. */
static int
desktopicon(const char *name, char *out, size_t outsz)
{
	char path[1536];
	int b;

	for (b = 0; b < nbases; b++) {
		snprintf(path, sizeof path, "%s/applications/%s.desktop", bases[b], name);
		if (inivalue(path, "Icon", out, outsz))
			return 1;
	}
	return 0;
}

static void
lower(const char *src, char *dst, size_t dstsz)
{
	size_t i;

	for (i = 0; src[i] && i + 1 < dstsz; i++)
		dst[i] = tolower((unsigned char)src[i]);
	dst[i] = '\0';
}

unsigned long *
iconthemelookup(const char *class, const char *instance, int *w, int *h)
{
	char names[4][128], icon[256];
	unsigned long *p;
	int i, n = 0;

	if (nbases < 0)
		initthemes();
	if (validname(class)) {
		lower(class, names[n], sizeof names[0]);
		n++;
	}
	if (validname(instance)) {
		lower(instance, names[n], sizeof names[0]);
		n++;
	}
	if (validname(class))
		snprintf(names[n++], sizeof names[0], "%s", class);
	if (validname(instance))
		snprintf(names[n++], sizeof names[0], "%s", instance);
	for (i = 0; i < n; i++)
		if (desktopicon(names[i], icon, sizeof icon)
		&& (p = findicon(icon, 1, w, h)))
			return p;
	for (i = 0; i < n; i++)
		if ((p = findicon(names[i], 0, w, h)))
			return p;
	return NULL;
}

/* Icons by name for the launcher (launcher.c), at a given size: the
 * freedesktop lookup with each theme's index.theme. The theme is the
 * given one, or the GTK one, then Adwaita; then the themes they inherit,
 * hicolor, and the pixmap directories. In each theme the directories of
 * Context=Applications come first, then those whose size fits, then the
 * nearest larger and the nearest smaller ones. SVGs are rendered at the
 * size asked for. */
#define MAXLNDIRS  512

typedef struct {
	char path[96];   /* directory inside the theme */
	int size, min, max, type, apps; /* type: 0 fixed, 1 scalable, 2 threshold */
	long rank;
} LnDir;

typedef struct {
	char name[128];
	LnDir *dirs;
	int ndirs;
} LnTheme;

static LnTheme lnthemes[MAXTHEMES];
static int nlnthemes, lnsize = -1;
static char lnthemename[128] = "\001";
static char lnbases[MAXBASES + 2][1024];
static int nlnbases;

/* The themed index.theme of `name` in the first base that has one. */
static FILE *
lnindex(const char *name)
{
	char path[1280];
	FILE *f;
	int i;

	for (i = 0; i < nlnbases; i++) {
		snprintf(path, sizeof path, "%.1000s/%.127s/index.theme", lnbases[i], name);
		if ((f = fopen(path, "r")))
			return f;
	}
	return NULL;
}

static int
lndirrank(const LnDir *d, int size)
{
	int dist;

	if (d->type == 1)
		dist = size < d->min ? d->min - size : size > d->max ? size - d->max : 0;
	else if (d->type == 2)
		dist = size < d->min ? d->min - size : size > d->max ? size - d->max : 0;
	else
		dist = d->size > size ? d->size - size : size - d->size;
	/* exact, then larger (scaled down), then smaller (scaled up) */
	return (d->apps ? 0 : 1 << 24) + (dist ? 1 << 20 : 0)
		+ (d->size >= size || d->type == 1 ? dist : (1 << 16) + dist);
}

static int
lndircmp(const void *a, const void *b)
{
	const LnDir *x = a, *y = b;

	return x->rank < y->rank ? -1 : x->rank > y->rank;
}

static void
lnaddtheme(const char *name, int depth, int size)
{
	char line[2048], section[160], inherits[512] = "", *k, *v, *e, *tok, *save;
	LnTheme *t;
	LnDir *d = NULL;
	FILE *f;
	int i, scale = 1;

	if (!name || !*name || depth > 6 || nlnthemes >= MAXTHEMES)
		return;
	for (i = 0; i < nlnthemes; i++)
		if (!strcmp(lnthemes[i].name, name))
			return;
	if (!(f = lnindex(name)) && strcmp(name, "hicolor"))
		return;
	t = &lnthemes[nlnthemes++];
	memset(t, 0, sizeof *t);
	snprintf(t->name, sizeof t->name, "%s", name);
	section[0] = '\0';
	while (f && fgets(line, sizeof line, f)) {
		for (k = line; isspace((unsigned char)*k); k++);
		for (e = k + strlen(k); e > k && isspace((unsigned char)e[-1]); e--);
		*e = '\0';
		if (*k == '[' && e > k && e[-1] == ']') {
			if (d && scale != 1)
				t->ndirs--; /* HiDPI copies are not used */
			e[-1] = '\0';
			snprintf(section, sizeof section, "%s", k + 1);
			d = NULL;
			scale = 1;
			if (strcmp(section, "Icon Theme") && t->ndirs < MAXLNDIRS
			&& strlen(section) < sizeof d->path) {
				if (!t->dirs)
					t->dirs = ecalloc(MAXLNDIRS, sizeof *t->dirs);
				d = &t->dirs[t->ndirs++];
				snprintf(d->path, sizeof d->path, "%.95s", section);
				d->type = 2;
				d->min = d->max = d->size = 0;
			}
			continue;
		}
		if (!(v = strchr(k, '=')))
			continue;
		for (e = v; e > k && isspace((unsigned char)e[-1]); e--);
		*e = '\0';
		for (v++; isspace((unsigned char)*v); v++);
		if (!strcmp(section, "Icon Theme")) {
			if (!strcmp(k, "Inherits"))
				snprintf(inherits, sizeof inherits, "%s", v);
			continue;
		}
		if (!d)
			continue;
		if (!strcmp(k, "Size"))
			d->size = atoi(v);
		else if (!strcmp(k, "MinSize"))
			d->min = atoi(v);
		else if (!strcmp(k, "MaxSize"))
			d->max = atoi(v);
		else if (!strcmp(k, "Threshold"))
			d->min = -atoi(v) - 1; /* resolved below */
		else if (!strcmp(k, "Scale"))
			scale = atoi(v);
		else if (!strcmp(k, "Type"))
			d->type = !strcmp(v, "Fixed") ? 0 : !strcmp(v, "Scalable") ? 1 : 2;
		else if (!strcmp(k, "Context"))
			d->apps = !strcmp(v, "Applications");
	}
	if (d && scale != 1)
		t->ndirs--;
	if (f)
		fclose(f);
	for (i = 0; i < t->ndirs; i++) {
		d = &t->dirs[i];
		if (d->type == 1) {
			if (d->min <= 0)
				d->min = d->size;
			if (d->max <= 0)
				d->max = d->size;
		} else if (d->type == 2) {
			int th = d->min < 0 ? -d->min - 1 : 2;

			d->min = d->size - th;
			d->max = d->size + th;
		}
		d->rank = lndirrank(d, size);
	}
	if (t->ndirs)
		qsort(t->dirs, t->ndirs, sizeof *t->dirs, lndircmp);
	for (tok = strtok_r(inherits, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
		while (isspace((unsigned char)*tok))
			tok++;
		lnaddtheme(tok, depth + 1, size);
	}
}

static void
lnfreethemes(void)
{
	int i;

	for (i = 0; i < nlnthemes; i++)
		free(lnthemes[i].dirs);
	nlnthemes = 0;
}

static void
lninit(const char *theme, int size)
{
	const char *home = getenv("HOME"), *cfg = getenv("XDG_CONFIG_HOME");
	char path[1280], name[128] = "";
	int i;

	if (!theme)
		theme = "";
	if (lnsize == size && !strcmp(lnthemename, theme))
		return;
	lnfreethemes();
	if (nbases < 0)
		initbases();
	nlnbases = 0;
	if (home)
		snprintf(lnbases[nlnbases++], sizeof lnbases[0], "%.1000s/.icons", home);
	for (i = 0; i < nbases; i++)
		snprintf(lnbases[nlnbases++], sizeof lnbases[0], "%.1000s/icons", bases[i]);
	lnsize = size;
	snprintf(lnthemename, sizeof lnthemename, "%s", theme);
	if (*theme)
		lnaddtheme(theme, 0, size);
	else {
		if (cfg && *cfg)
			snprintf(path, sizeof path, "%s/gtk-3.0/settings.ini", cfg);
		else
			snprintf(path, sizeof path, "%s/.config/gtk-3.0/settings.ini", home ? home : "");
		if (inivalue(path, "gtk-icon-theme-name", name, sizeof name))
			lnaddtheme(name, 0, size);
		lnaddtheme("Adwaita", 0, size);
	}
	lnaddtheme("hicolor", 0, size);
}

static unsigned long *
lnload(const char *path, int svg, int size, int *w, int *h)
{
	if (access(path, R_OK))
		return NULL;
	return svg ? loadsvgsize(path, size, w, h) : loadpng(path, w, h);
}

unsigned long *
iconthemeicon(const char *name, const char *theme, int size, int *w, int *h)
{
	char base[256], path[1600];
	const char *ext;
	unsigned long *p;
	int t, i, b, n;

	if (!name || !*name || size < 1 || size > 512)
		return NULL;
	lninit(theme, size);
	if (name[0] == '/') {
		ext = strrchr(name, '.');
		if (!ext || (strcmp(ext, ".png") && strcmp(ext, ".svg")))
			return NULL;
		return lnload(name, !strcmp(ext, ".svg"), size, w, h);
	}
	if (strchr(name, '/'))
		return NULL;
	snprintf(base, sizeof base, "%s", name);
	n = strlen(base);
	if (n > 4 && (!strcmp(base + n - 4, ".png") || !strcmp(base + n - 4, ".svg")
	|| !strcmp(base + n - 4, ".xpm")))
		base[n - 4] = '\0';
	for (t = 0; t < nlnthemes; t++) {
		for (i = 0; i < lnthemes[t].ndirs; i++)
			for (b = 0; b < nlnbases; b++) {
				snprintf(path, sizeof path, "%.1000s/%.127s/%.95s/%.255s.png", lnbases[b],
					lnthemes[t].name, lnthemes[t].dirs[i].path, base);
				if ((p = lnload(path, 0, size, w, h)))
					return p;
				snprintf(path, sizeof path, "%.1000s/%.127s/%.95s/%.255s.svg", lnbases[b],
					lnthemes[t].name, lnthemes[t].dirs[i].path, base);
				if ((p = lnload(path, 1, size, w, h)))
					return p;
			}
		/* hicolor without an index.theme: the usual layout */
		if (!lnthemes[t].ndirs)
			for (b = 0; b < nlnbases; b++)
				for (i = 0; i < (int)LENGTH(sizes); i++) {
					snprintf(path, sizeof path, "%.1000s/%.127s/%dx%d/apps/%.255s.png",
						lnbases[b], lnthemes[t].name, sizes[i], sizes[i], base);
					if ((p = lnload(path, 0, size, w, h)))
						return p;
				}
	}
	/* unthemed: ~/.icons, $XDG_DATA_DIRS/pixmaps, /usr/share/pixmaps */
	for (b = 0; b < nlnbases + nbases + 1; b++) {
		if (b < nlnbases)
			snprintf(path, sizeof path, "%.1000s/%.255s", lnbases[b], base);
		else if (b < nlnbases + nbases)
			snprintf(path, sizeof path, "%.1000s/pixmaps/%.255s", bases[b - nlnbases], base);
		else
			snprintf(path, sizeof path, "/usr/share/pixmaps/%.255s", base);
		n = strlen(path);
		if (n + 5 >= (int)sizeof path)
			continue;
		memcpy(path + n, ".png", 5);
		if ((p = lnload(path, 0, size, w, h)))
			return p;
		memcpy(path + n, ".svg", 5);
		if ((p = lnload(path, 1, size, w, h)))
			return p;
	}
	return NULL;
}
#else /* ICONTHEME */
#include <stddef.h>
#include "icontheme.h"

unsigned long *
iconthemelookup(const char *class, const char *instance, int *w, int *h)
{
	(void)class;
	(void)instance;
	(void)w;
	(void)h;
	return NULL;
}

unsigned long *
iconthemeicon(const char *name, const char *theme, int size, int *w, int *h)
{
	(void)name;
	(void)theme;
	(void)size;
	(void)w;
	(void)h;
	return NULL;
}
#endif /* ICONTHEME */
