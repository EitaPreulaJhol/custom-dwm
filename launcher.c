/* See LICENSE file for copyright and license details.
 *
 * Application launcher (Mod+d), included by dwm.c like alttab.c: the
 * launcher-rs strip built into the WM. A horizontal strip across a monitor
 * edge with a prompt, the query and a row of items:
 *
 *  - the .desktop applications of the XDG data directories (Name,
 *    GenericName, Keywords and Categories are searched; NoDisplay, Hidden,
 *    TryExec, OnlyShowIn and NotShowIn are honoured; names are localized),
 *    with their icons, and on Tab the executables of $PATH;
 *  - "dwm-msg launcher --dmenu": the lines dwm-msg read from its stdin,
 *    the chosen one printed by dwm-msg (or run by the shell with --exec).
 *
 * The query matches by prefix, substring or fuzzy subsequence (scored and
 * sorted), with dmenu/readline editing keys. Matched characters and the
 * selection's outline take the active task's colour (taskcolors[], or
 * col_accent), unless the configuration sets highlight_fg or
 * selection_border. The configuration is launcherdefaults in config.h,
 * then the launcher-rs TOML file ($LAUNCHER_CONFIG,
 * $XDG_CONFIG_HOME/launcher-rs/config.toml, ~/.config/launcher-rs/config.toml
 * or --config), then the flags of "dwm-msg launcher"; colours set by any
 * of them win over the theme.
 *
 * Like the overview it is not a loop of its own: while it is open the
 * keyboard is grabbed and keypress()/buttonpress()/expose() hand it the
 * events. An IPC "launcher" command gets its reply when the strip closes.
 *
 * The strip is painted in two passes: the shapes (antialiased rounded
 * boxes and borders, icons) into a client-side buffer put into drw's
 * drawable, then the text over it with Xft, and the result copied to the
 * window.
 */
#include <math.h>
#include <wctype.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif /* __GLIBC__ */
#ifdef RANDR
#include <X11/extensions/Xrandr.h>
#endif /* RANDR */

#define LNQUERYMAX  1024
#define LNSTR       256

enum { LnTop, LnBottom };
enum { LnLeft, LnCenter, LnRight };
enum { LnPrefix, LnSubstring, LnFuzzy };
enum { LnApps, LnPaths };
/* item actions and outcomes (LnLine: a line typed at Mod+d, run by the
 * shell; LnShell: a dmenu --exec line, run by the shell as it is) */
enum { LnNone, LnQuit, LnPrint, LnShell, LnLine, LnCommand, LnApp };
/* colours, in the order of the theme palettes */
enum { CBg, CFg, CPrompt, CInput, CCursor, CPlaceholder, CSelBg, CSelFg,
       CScroll, CHighlight, CPanelBorder, CSelBorder, CInputBorder, CInputBg,
       CLast };

static const char *const lncolkeys[CLast] = {
	"bg", "fg", "prompt_fg", "input_fg", "cursor", "placeholder_fg",
	"selection_bg", "selection_fg", "scroll_fg", "highlight_fg",
	"panel_border", "selection_border", "input_border", "input_bg",
};

/* the default look (launcher-rs's, from dmenu.rasi); highlight_fg and
 * selection_border follow the task colour, input_bg is off */
static const char *const lndefcols[CLast] = {
	"#dedede", "#333333", "#333333", "#333333", "#333333", "#333333",
	"#c5c5c5", "#000000", "#333333", NULL, "#c5c5c5", NULL, "#c5c5c5", NULL,
};

typedef struct {
	const char *name;
	const char *c[13]; /* CBg .. CInputBorder */
} LnPalette;

static const LnPalette lnpalettes[] = {
	{ "catppuccin-mocha", { "#1e1e2e", "#cdd6f4", "#f9e2af", "#cdd6f4", "#f5e0dc",
		"#6c7086", "#89b4fa", "#1e1e2e", "#6c7086", "#fab387", "#11111b", "#45475a", "#45475a" } },
	{ "catppuccin-macchiato", { "#24273a", "#cad3f5", "#eed49f", "#cad3f5", "#f4dbd6",
		"#6e738d", "#8aadf4", "#24273a", "#6e738d", "#f5a97f", "#181926", "#494d64", "#494d64" } },
	{ "catppuccin-frappe", { "#303446", "#c6d0f5", "#e5c890", "#c6d0f5", "#f2d5cf",
		"#737994", "#8caaee", "#303446", "#737994", "#ef9f76", "#232634", "#51576d", "#51576d" } },
	{ "catppuccin-latte", { "#eff1f5", "#4c4f69", "#df8e1d", "#4c4f69", "#dc8a78",
		"#9ca0b0", "#1e66f5", "#eff1f5", "#9ca0b0", "#fe640b", "#dce0e8", "#bcc0cc", "#bcc0cc" } },
	{ "gruvbox-dark", { "#282828", "#ebdbb2", "#fabd2f", "#ebdbb2", "#fbf1c7",
		"#928374", "#458588", "#fbf1c7", "#928374", "#fe8019", "#1d2021", "#504945", "#504945" } },
	{ "gruvbox-light", { "#fbf1c7", "#3c3836", "#b57614", "#3c3836", "#af3a03",
		"#928374", "#458588", "#fbf1c7", "#928374", "#af3a03", "#d5c4a1", "#bdae93", "#bdae93" } },
	{ "nord", { "#2e3440", "#d8dee9", "#ebcb8b", "#eceff4", "#88c0d0",
		"#616e88", "#88c0d0", "#2e3440", "#4c566a", "#a3be8c", "#242933", "#434c5e", "#434c5e" } },
	{ "dracula", { "#282a36", "#f8f8f2", "#ffb86c", "#f8f8f2", "#f8f8f2",
		"#6272a4", "#bd93f9", "#282a36", "#6272a4", "#50fa7b", "#191a21", "#44475a", "#44475a" } },
	{ "tokyo-night", { "#1a1b26", "#c0caf5", "#e0af68", "#c0caf5", "#c0caf5",
		"#565f89", "#7aa2f7", "#1a1b26", "#565f89", "#9ece6a", "#16161e", "#292e42", "#292e42" } },
	{ "solarized-dark", { "#002b36", "#93a1a1", "#b58900", "#eee8d5", "#93a1a1",
		"#586e75", "#268bd2", "#fdf6e3", "#586e75", "#2aa198", "#001f27", "#073642", "#073642" } },
	{ "solarized-light", { "#fdf6e3", "#586e75", "#b58900", "#073642", "#586e75",
		"#93a1a1", "#268bd2", "#fdf6e3", "#93a1a1", "#cb4b16", "#eee8d5", "#eee8d5", "#eee8d5" } },
	{ "one-dark", { "#282c34", "#abb2bf", "#e5c07b", "#abb2bf", "#abb2bf",
		"#5c6370", "#61afef", "#282c34", "#5c6370", "#98c379", "#21252b", "#3e4451", "#3e4451" } },
	{ "rose-pine", { "#191724", "#e0def4", "#f6c177", "#e0def4", "#e0def4",
		"#6e6a86", "#c4a7e7", "#191724", "#6e6a86", "#9ccfd8", "#111019", "#26233a", "#26233a" } },
	{ "adwaita-dark", { "#242424", "#ffffff", "#78aeed", "#ffffff", "#ffffff",
		"#9a9a9a", "#3584e4", "#ffffff", "#9a9a9a", "#99c1f1", "#1b1b1b", "#5e5e5e", "#5e5e5e" } },
};

typedef struct {
	unsigned char r, g, b, a;
} LnColor;

/* the configuration in effect */
typedef struct {
	int edge, offset, height, margin, align;
	int haswidth, widthpct;
	double width;
	char monitor[128];
	char font[128];
	double font_size;
	int font_weight;
	char prompt[LNSTR];
	char placeholder[LNSTR];
	int hasplaceholder;
	char icon_theme[128];
	int icon_size, show_icons;
	char theme[64];
	LnColor col[CLast];
	int colset[CLast];   /* explicitly set: wins over the theme */
	int nohighlight;     /* highlight_fg = "none" */
	double panel_border_width, selection_border_width, selection_radius;
	double input_border_width, input_radius, icon_radius;
	double search_width;
	int searchpct;
	double cursor_width, padding, gap, item_gap, item_padding;
	int match_mode, case_sensitive, sort;
	char terminal[LNSTR];
	char termlist[LNSTR]; /* behavior.terminal_commands */
	char guilist[LNSTR];  /* behavior.gui_commands */
	int print_selection;
	char shell[LNSTR];
	char fallback_icon[128];
	int max_results;
	/* from the flags only */
	int dmenu, exec, promptset;
	char config[PATH_MAX];
	char items[PATH_MAX];
} LnConf;

/* a value of the TOML file or of a flag */
typedef struct {
	int t; /* 's' string, 'i' integer, 'f' float, 'b' boolean */
	const char *s;
	double n;
	int b;
} LnVal;

typedef struct {
	char *id, *source, *name, *exec, *icon, *path;
	int terminal;
} LnEntry;

typedef struct {
	char *label, *icon, *text; /* text: the shell line, command or printed text */
	int action, entry;
	unsigned int *hay, *lab; /* lowercased search text, label (code points) */
	int haylen, lablen;
} LnItem;

typedef struct {
	int index, score;
} LnMatch;

typedef struct {
	int index; /* into lnmatches */
	double x, w;
} LnCell;

typedef struct {
	char *name;
	int size;
	uint32_t *px; /* size x size 0xAARRGGBB, NULL: no such icon */
} LnIcon;

/* state of the open strip */
static LnConf lnc;
static int lnmode, lntabs, lnipcfd = -1; /* lnactive, lnwin: dwm.c */
static int lnx, lny, lnw, lnh;
static LnItem *lnitems, *lnalt;      /* current list, the other one (Tab) */
static int lnnitems, lnnalt, lnaltloaded;
static LnEntry *lnentries;
static int lnnentries;
static LnMatch *lnmatches;
static int lnnmatches, lnsel, lnoffset;
static char lnquery[LNQUERYMAX];
static size_t lncursor;              /* byte offset in lnquery */
static int *lnpos, lnnpos, lnposcap; /* highlighted positions, per cell */
static int lnposn;                   /* positions per cell: query length */
static int *lnposat;                 /* start in lnpos of each cell, -1 none */
static LnCell *lncells;
static int lnncells;
static double lnprompt_x, lnprompt_w, lninput_x, lninput_w, lnlist_x, lnlist_w;
static double lnlgutter, lnrgutter, lnpad_y, lncontent_h;
static int lnprevmore, lnnextmore;
static double lnlineh;
/* drawing */
static Fnt *lnfonts, *lnsavedfonts;
static char lnfontkey[256];
static XImage *lnimg;
static uint32_t *lnbuf;
static int lnimgshared;              /* lnimg->data is lnbuf (0x00RRGGBB) */
static XftColor lnxft[CLast];
static int lnxftok[CLast];
static XftColor lnaccentxft;
static int lnaccentok;
static LnColor lnaccent;   /* the active task's colour */
static LnIcon *lnicons;
static int lnnicons;
static char lniconkey[160];
/* $PATH executables, kept between openings while $PATH is the same */
static LnItem *lnpathitems;
static int lnnpathitems;
static char *lnpathkey;
static time_t lnpathmtime;

static void lnclose(int outcome, const char *text, const char *err);
static void lndraw(void);

/* ---- small helpers ---------------------------------------------------- */

static char *
lnstrdup(const char *s)
{
	size_t n = s ? strlen(s) : 0;
	char *d = ecalloc(1, n + 1);

	if (n)
		memcpy(d, s, n);
	return d;
}

static void
lncopy(char *dst, size_t sz, const char *src)
{
	snprintf(dst, sz, "%s", src ? src : "");
}

/* Decode one UTF-8 character of s into *cp; bytes used (invalid: U+FFFD, 1). */
static int
lnutf8(const char *s, unsigned int *cp)
{
	const unsigned char *u = (const unsigned char *)s;
	unsigned int c;
	int n, i;

	if (u[0] < 0x80) {
		*cp = u[0];
		return u[0] ? 1 : 0;
	}
	if ((u[0] & 0xe0) == 0xc0) {
		c = u[0] & 0x1f;
		n = 2;
	} else if ((u[0] & 0xf0) == 0xe0) {
		c = u[0] & 0x0f;
		n = 3;
	} else if ((u[0] & 0xf8) == 0xf0) {
		c = u[0] & 0x07;
		n = 4;
	} else {
		*cp = 0xfffd;
		return 1;
	}
	for (i = 1; i < n; i++) {
		if ((u[i] & 0xc0) != 0x80) {
			*cp = 0xfffd;
			return 1;
		}
		c = (c << 6) | (u[i] & 0x3f);
	}
	*cp = c;
	return n;
}

static int
lnpututf8(unsigned int c, char *out)
{
	if (c < 0x80) {
		out[0] = (char)c;
		return 1;
	} else if (c < 0x800) {
		out[0] = (char)(0xc0 | (c >> 6));
		out[1] = (char)(0x80 | (c & 0x3f));
		return 2;
	} else if (c < 0x10000) {
		out[0] = (char)(0xe0 | (c >> 12));
		out[1] = (char)(0x80 | ((c >> 6) & 0x3f));
		out[2] = (char)(0x80 | (c & 0x3f));
		return 3;
	}
	out[0] = (char)(0xf0 | (c >> 18));
	out[1] = (char)(0x80 | ((c >> 12) & 0x3f));
	out[2] = (char)(0x80 | ((c >> 6) & 0x3f));
	out[3] = (char)(0x80 | (c & 0x3f));
	return 4;
}

/* The code points of s, lowercased when lower; *n is their number. */
static unsigned int *
lncodepoints(const char *s, int lower, int *n)
{
	unsigned int *cp = ecalloc(strlen(s) + 1, sizeof *cp), c;
	int k = 0, l;

	while (*s && (l = lnutf8(s, &c))) {
		cp[k++] = lower ? (unsigned int)towlower((wint_t)c) : c;
		s += l;
	}
	*n = k;
	return cp;
}

static char *
lnlowerutf8(const char *s)
{
	char *out = ecalloc(4 * strlen(s) + 1, 1);
	unsigned int c;
	int k = 0, l;

	while (*s && (l = lnutf8(s, &c))) {
		k += lnpututf8((unsigned int)towlower((wint_t)c), out + k);
		s += l;
	}
	return out;
}

static int
lnisexec(const char *path)
{
	struct stat st;

	return !stat(path, &st) && S_ISREG(st.st_mode) && (st.st_mode & 0111);
}

/* TryExec: an absolute path, or a name found in $PATH. */
static int
lninpath(const char *prog)
{
	const char *p = getenv("PATH"), *e;
	char path[PATH_MAX];

	if (strchr(prog, '/'))
		return lnisexec(prog);
	for (; p && *p; p = *e ? e + 1 : e) {
		e = strchr(p, ':');
		if (!e)
			e = p + strlen(p);
		snprintf(path, sizeof path, "%.*s/%s", (int)(e - p), e == p ? "." : p, prog);
		if (lnisexec(path))
			return 1;
	}
	return 0;
}

/* ---- colours and configuration ---------------------------------------- */

static int
lnhex(int c)
{
	return isdigit(c) ? c - '0' : isxdigit(c) ? tolower(c) - 'a' + 10 : -1;
}

/* #rgb, #rgba, #rrggbb, #rrggbbaa, 0x..., black, white or transparent */
static int
lnparsecolor(const char *s, LnColor *c)
{
	unsigned char v[4] = { 0, 0, 0, 255 };
	size_t n, i;

	while (isspace((unsigned char)*s))
		s++;
	if (!strcasecmp(s, "black")) {
		*c = (LnColor){ 0, 0, 0, 255 };
		return 1;
	} else if (!strcasecmp(s, "white")) {
		*c = (LnColor){ 255, 255, 255, 255 };
		return 1;
	} else if (!strcasecmp(s, "transparent")) {
		*c = (LnColor){ 0, 0, 0, 0 };
		return 1;
	}
	if (*s == '#')
		s++;
	else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
		s += 2;
	else
		return 0;
	n = strlen(s);
	while (n && isspace((unsigned char)s[n - 1]))
		n--;
	for (i = 0; i < n; i++)
		if (lnhex((unsigned char)s[i]) < 0)
			return 0;
	if (n == 3 || n == 4) {
		for (i = 0; i < n; i++)
			v[i] = (unsigned char)(lnhex((unsigned char)s[i]) * 17);
	} else if (n == 6 || n == 8) {
		for (i = 0; i < n / 2; i++)
			v[i] = (unsigned char)(lnhex((unsigned char)s[2 * i]) * 16
				+ lnhex((unsigned char)s[2 * i + 1]));
	} else
		return 0;
	*c = (LnColor){ v[0], v[1], v[2], v[3] };
	return 1;
}

static const LnPalette *
lnfindtheme(const char *name)
{
	char t[64];
	size_t i;

	lncopy(t, sizeof t, name);
	for (i = strlen(t); i > 0 && isspace((unsigned char)t[i - 1]); i--)
		t[i - 1] = '\0';
	for (name = t; isspace((unsigned char)*name); name++);
	for (i = 0; i < LENGTH(lnpalettes); i++)
		if (!strcasecmp(lnpalettes[i].name, name))
			return &lnpalettes[i];
	return NULL;
}

static const char *
lnsetcolor(LnConf *c, int k, const char *s)
{
	static char err[160];

	if (k == CHighlight && !strcasecmp(s, "none")) {
		c->nohighlight = 1;
		c->colset[k] = 1;
		return NULL;
	}
	if (!lnparsecolor(s, &c->col[k])) {
		snprintf(err, sizeof err, "invalid color `%.40s` for `%s`: use #rrggbb, "
			"#rrggbbaa or #rgb", s, lncolkeys[k]);
		return err;
	}
	if (k == CHighlight)
		c->nohighlight = 0;
	c->colset[k] = 1;
	return NULL;
}

/* "120", 120 or "80%" */
static const char *
lnsetdim(const LnVal *v, double *out, int *pct, const char *key)
{
	static char err[128];
	char *end;
	double d;

	if (v->t == 'i' && v->n >= 0) {
		*out = v->n;
		*pct = 0;
		return NULL;
	}
	if (v->t == 'f' && v->n >= 0) {
		*out = floor(v->n + 0.5);
		*pct = 0;
		return NULL;
	}
	if (v->t == 's') {
		d = strtod(v->s, &end);
		while (isspace((unsigned char)*end))
			end++;
		if (end != v->s && *end == '%' && !end[1 + strspn(end + 1, " \t")] && d >= 0) {
			*out = d;
			*pct = 1;
			return NULL;
		}
		if (end != v->s && !*end && d >= 0 && d == floor(d)) {
			*out = d;
			*pct = 0;
			return NULL;
		}
	}
	snprintf(err, sizeof err, "invalid value for `%s`: use px or a percentage", key);
	return err;
}

static int
lnchoice(const char *s, const char *const *names, int n)
{
	char t[32];
	size_t i, k;

	for (; isspace((unsigned char)*s); s++);
	for (k = 0; s[k] && k + 1 < sizeof t; k++)
		t[k] = (char)tolower((unsigned char)s[k]);
	while (k && isspace((unsigned char)t[k - 1]))
		k--;
	t[k] = '\0';
	for (i = 0; i < (size_t)n; i++)
		if (!strcmp(t, names[i]))
			return (int)i;
	return -1;
}

static const char *const lnedges[] = { "top", "bottom" };
static const char *const lnaligns[] = { "left", "center", "right" };
static const char *const lnmodes[] = { "prefix", "substring", "fuzzy" };

/* Set [section] key = value; NULL, or the error. */
static const char *
lnset(LnConf *c, const char *sec, const char *key, const LnVal *v)
{
	static char err[256];
	int i, k;

#define WANT(T, what) do { if (v->t != (T) && !((T) == 'f' && v->t == 'i')) { \
	snprintf(err, sizeof err, "invalid type for `%s`: expected %s", key, what); \
	return err; } } while (0)
#define UINT(dst) do { WANT('i', "an integer"); if (v->n < 0) { \
	snprintf(err, sizeof err, "invalid value for `%s`: must not be negative", key); \
	return err; } if (v->n > INT_MAX) { \
	snprintf(err, sizeof err, "invalid value for `%s`: too large", key); \
	return err; } (dst) = (int)v->n; } while (0)
#define NUM(dst) do { WANT('f', "a number"); (dst) = v->n; } while (0)
#define STR(dst) do { WANT('s', "a string"); lncopy((dst), sizeof (dst), v->s); } while (0)
#define BOOL(dst) do { WANT('b', "a boolean"); (dst) = v->b; } while (0)
#define ENUM(dst, names) do { WANT('s', "a string"); \
	if ((i = lnchoice(v->s, names, LENGTH(names))) < 0) { \
		snprintf(err, sizeof err, "invalid value `%.40s` for `%s`", v->s, key); \
		return err; } (dst) = i; } while (0)
#define IS(s) (!strcmp(key, (s)))

	if (!strcmp(sec, "bar")) {
		if (IS("edge"))
			ENUM(c->edge, lnedges);
		else if (IS("offset"))
			UINT(c->offset);
		else if (IS("height"))
			UINT(c->height);
		else if (IS("margin"))
			UINT(c->margin);
		else if (IS("width")) {
			const char *e = lnsetdim(v, &c->width, &c->widthpct, key);

			if (e)
				return e;
			c->haswidth = 1;
		} else if (IS("align"))
			ENUM(c->align, lnaligns);
		else
			goto unknown;
	} else if (!strcmp(sec, "monitor")) {
		if (!IS("target"))
			goto unknown;
		if (v->t == 'i' && v->n >= 0)
			snprintf(c->monitor, sizeof c->monitor, "%d", (int)v->n);
		else {
			STR(c->monitor);
			if (!c->monitor[strspn(c->monitor, " \t")]) {
				snprintf(err, sizeof err, "invalid value for `target`: empty monitor");
				return err;
			}
		}
	} else if (!strcmp(sec, "appearance")) {
		if (IS("font"))
			STR(c->font);
		else if (IS("font_size"))
			NUM(c->font_size);
		else if (IS("font_weight"))
			UINT(c->font_weight);
		else if (IS("prompt"))
			STR(c->prompt);
		else if (IS("placeholder")) {
			STR(c->placeholder);
			c->hasplaceholder = 1;
		} else if (IS("icon_theme"))
			STR(c->icon_theme);
		else if (IS("icon_size"))
			UINT(c->icon_size);
		else if (IS("show_icons"))
			BOOL(c->show_icons);
		else
			goto unknown;
	} else if (!strcmp(sec, "style")) {
		for (k = 0; k < CLast; k++)
			if (IS(lncolkeys[k])) {
				WANT('s', "a color string");
				return lnsetcolor(c, k, v->s);
			}
		if (IS("theme")) {
			STR(c->theme);
			if (c->theme[strspn(c->theme, " \t")] && !lnfindtheme(c->theme)) {
				snprintf(err, sizeof err, "unknown theme `%.40s` (see --themes)", v->s);
				return err;
			}
		} else if (IS("panel_border_width"))
			NUM(c->panel_border_width);
		else if (IS("selection_border_width"))
			NUM(c->selection_border_width);
		else if (IS("selection_radius"))
			NUM(c->selection_radius);
		else if (IS("input_border_width"))
			NUM(c->input_border_width);
		else if (IS("input_radius"))
			NUM(c->input_radius);
		else if (IS("icon_radius"))
			NUM(c->icon_radius);
		else if (IS("search_width"))
			return lnsetdim(v, &c->search_width, &c->searchpct, key);
		else if (IS("cursor_width"))
			NUM(c->cursor_width);
		else if (IS("padding"))
			NUM(c->padding);
		else if (IS("gap"))
			NUM(c->gap);
		else if (IS("item_gap"))
			NUM(c->item_gap);
		else if (IS("item_padding"))
			NUM(c->item_padding);
		else
			goto unknown;
	} else if (!strcmp(sec, "behavior")) {
		if (IS("match_mode"))
			ENUM(c->match_mode, lnmodes);
		else if (IS("case_sensitive"))
			BOOL(c->case_sensitive);
		else if (IS("sort"))
			BOOL(c->sort);
		else if (IS("terminal"))
			STR(c->terminal);
		else if (IS("terminal_commands"))
			STR(c->termlist);
		else if (IS("gui_commands"))
			STR(c->guilist);
		else if (IS("print_selection"))
			BOOL(c->print_selection);
		else if (IS("shell"))
			STR(c->shell);
		else if (IS("fallback_icon"))
			STR(c->fallback_icon);
		else if (IS("max_results"))
			UINT(c->max_results);
		else
			goto unknown;
	} else {
		snprintf(err, sizeof err, "unknown section `[%.40s]`", sec);
		return err;
	}
	return NULL;
unknown:
	snprintf(err, sizeof err, "unknown field `%.40s` in `[%s]`", key, sec);
	return err;
#undef WANT
#undef UINT
#undef NUM
#undef STR
#undef BOOL
#undef ENUM
#undef IS
}

/* The defaults of launcher-rs, then launcherdefaults in config.h. */
static void
lndefaults(LnConf *c)
{
	const LauncherConfig *d = &launcherdefaults;
	const char *cols[CLast];
	LnVal v;
	int k;

	memset(c, 0, sizeof *c);
	for (k = 0; k < CLast; k++)
		if (lndefcols[k])
			lnparsecolor(lndefcols[k], &c->col[k]);
	c->edge = lnchoice(d->edge ? d->edge : "top", lnedges, 2) == LnBottom ? LnBottom : LnTop;
	c->offset = MAX(0, d->offset);
	c->height = d->height > 0 ? d->height : 18;
	c->margin = MAX(0, d->margin);
	if (d->width && *d->width) {
		v = (LnVal){ 's', d->width, 0, 0 };
		c->haswidth = !lnsetdim(&v, &c->width, &c->widthpct, "width");
	}
	k = lnchoice(d->align ? d->align : "left", lnaligns, 3);
	c->align = k < 0 ? LnLeft : k;
	lncopy(c->monitor, sizeof c->monitor, d->monitor && *d->monitor ? d->monitor : "focused");
	lncopy(c->font, sizeof c->font, d->font && *d->font ? d->font : "Sans");
	c->font_size = d->font_size > 0 ? d->font_size : 12.0;
	c->font_weight = d->font_weight > 0 ? d->font_weight : 400;
	lncopy(c->prompt, sizeof c->prompt, d->prompt ? d->prompt : "Run: ");
	if ((c->hasplaceholder = d->placeholder != NULL))
		lncopy(c->placeholder, sizeof c->placeholder, d->placeholder);
	lncopy(c->icon_theme, sizeof c->icon_theme, d->icon_theme);
	c->icon_size = d->icon_size > 0 ? d->icon_size : 14;
	c->show_icons = d->show_icons;
	lncopy(c->theme, sizeof c->theme, d->theme);
	cols[CBg] = d->bg;
	cols[CFg] = d->fg;
	cols[CPrompt] = d->prompt_fg;
	cols[CInput] = d->input_fg;
	cols[CCursor] = d->cursor;
	cols[CPlaceholder] = d->placeholder_fg;
	cols[CSelBg] = d->selection_bg;
	cols[CSelFg] = d->selection_fg;
	cols[CScroll] = d->scroll_fg;
	cols[CHighlight] = d->highlight_fg;
	cols[CPanelBorder] = d->panel_border;
	cols[CSelBorder] = d->selection_border;
	cols[CInputBorder] = d->input_border;
	cols[CInputBg] = d->input_bg;
	for (k = 0; k < CLast; k++)
		if (cols[k] && lnsetcolor(c, k, cols[k]))
			fprintf(stderr, "dwm: launcherdefaults: invalid colour '%s'\n", cols[k]);
	c->panel_border_width = d->panel_border_width;
	c->selection_border_width = d->selection_border_width;
	c->selection_radius = d->selection_radius;
	c->input_border_width = d->input_border_width;
	c->input_radius = d->input_radius;
	c->icon_radius = d->icon_radius;
	c->search_width = 120;
	if (d->search_width && *d->search_width) {
		v = (LnVal){ 's', d->search_width, 0, 0 };
		lnsetdim(&v, &c->search_width, &c->searchpct, "search_width");
	}
	c->cursor_width = d->cursor_width;
	c->padding = d->padding;
	c->gap = d->gap;
	c->item_gap = d->item_gap;
	c->item_padding = d->item_padding;
	k = lnchoice(d->match_mode ? d->match_mode : "fuzzy", lnmodes, 3);
	c->match_mode = k < 0 ? LnFuzzy : k;
	c->case_sensitive = d->case_sensitive;
	c->sort = d->sort;
	lncopy(c->terminal, sizeof c->terminal, d->terminal);
	lncopy(c->termlist, sizeof c->termlist, d->terminal_commands);
	lncopy(c->guilist, sizeof c->guilist, d->gui_commands);
	c->print_selection = d->print_selection;
	lncopy(c->shell, sizeof c->shell, d->shell && *d->shell ? d->shell : "sh");
	lncopy(c->fallback_icon, sizeof c->fallback_icon, d->fallback_icon);
	c->max_results = MAX(0, d->max_results);
}

/* ---- the TOML file ---------------------------------------------------- */

/* A basic "string" or 'literal' at *p into out; the end in *p. */
static int
lntomlstr(char **p, char *out, size_t sz)
{
	char *s = *p, q = *s++;
	unsigned int cp;
	size_t k = 0;
	int i, n, l;
	char u[4];

	while (*s && *s != q) {
		if (q == '"' && *s == '\\') {
			s++;
			switch (*s) {
			case 'b': cp = '\b'; break;
			case 't': cp = '\t'; break;
			case 'n': cp = '\n'; break;
			case 'f': cp = '\f'; break;
			case 'r': cp = '\r'; break;
			case 'e': cp = 0x1b; break;
			case '"': cp = '"'; break;
			case '\\': cp = '\\'; break;
			case 'u': case 'U':
				n = *s == 'u' ? 4 : 8;
				for (cp = 0, i = 1; i <= n; i++) {
					if (lnhex((unsigned char)s[i]) < 0)
						return 0;
					cp = cp * 16 + (unsigned int)lnhex((unsigned char)s[i]);
				}
				s += n;
				break;
			default:
				return 0;
			}
			s++;
			l = lnpututf8(cp, u);
			for (i = 0; i < l; i++)
				if (k + 1 < sz)
					out[k++] = u[i];
			continue;
		}
		if (k + 1 < sz)
			out[k++] = *s;
		s++;
	}
	if (*s != q)
		return 0;
	out[k] = '\0';
	*p = s + 1;
	return 1;
}

/* Read the launcher-rs config file into c; NULL or the error. */
static const char *
lnloadtoml(LnConf *c, const char *path)
{
	static char err[PATH_MAX + 320];
	char line[4096], sec[64] = "", key[64], sval[1024], *p, *e;
	char seen[64][96];
	int nseen = 0, lineno = 0, i;
	const char *r;
	LnVal v;
	FILE *f;

	if (!(f = fopen(path, "r"))) {
		snprintf(err, sizeof err, "could not read `%s`: %s", path, strerror(errno));
		return err;
	}
	while (fgets(line, sizeof line, f)) {
		lineno++;
		for (p = line; isspace((unsigned char)*p); p++);
		if (lineno == 1 && !strncmp(p, "\xef\xbb\xbf", 3))
			p += 3;
		if (!*p || *p == '#')
			continue;
		if (*p == '[') {
			if (p[1] == '[')
				goto syntax;
			for (p++; isspace((unsigned char)*p); p++);
			for (i = 0; *p && *p != ']' && !isspace((unsigned char)*p) && i < 63; p++)
				sec[i++] = *p;
			sec[i] = '\0';
			while (isspace((unsigned char)*p))
				p++;
			if (*p++ != ']' || !i)
				goto syntax;
			while (isspace((unsigned char)*p))
				p++;
			if (*p && *p != '#')
				goto syntax;
			if (strcmp(sec, "bar") && strcmp(sec, "monitor") && strcmp(sec, "appearance")
			&& strcmp(sec, "style") && strcmp(sec, "behavior")) {
				snprintf(err, sizeof err, "invalid config `%s`: unknown section `[%s]`",
					path, sec);
				goto fail;
			}
			continue;
		}
		if (*p == '"' || *p == '\'') {
			if (!lntomlstr(&p, key, sizeof key))
				goto syntax;
		} else {
			for (i = 0; (isalnum((unsigned char)*p) || *p == '_' || *p == '-') && i < 63; p++)
				key[i++] = *p;
			key[i] = '\0';
			if (!i)
				goto syntax;
		}
		while (isspace((unsigned char)*p))
			p++;
		if (*p++ != '=')
			goto syntax;
		while (isspace((unsigned char)*p))
			p++;
		memset(&v, 0, sizeof v);
		if (*p == '"' || *p == '\'') {
			if (!strncmp(p, "\"\"\"", 3) || !strncmp(p, "'''", 3)) {
				snprintf(err, sizeof err, "invalid config `%s`: line %d: multi-line "
					"strings are not supported", path, lineno);
				goto fail;
			}
			if (!lntomlstr(&p, sval, sizeof sval))
				goto syntax;
			v.t = 's';
			v.s = sval;
		} else if (!strncmp(p, "true", 4) && !isalnum((unsigned char)p[4])) {
			v.t = 'b';
			v.b = 1;
			p += 4;
		} else if (!strncmp(p, "false", 5) && !isalnum((unsigned char)p[5])) {
			v.t = 'b';
			p += 5;
		} else if (*p == '+' || *p == '-' || isdigit((unsigned char)*p)) {
			for (i = 0, e = p; *e && (isalnum((unsigned char)*e) || strchr("+-._", *e))
			&& i + 1 < (int)sizeof sval; e++)
				if (*e != '_')
					sval[i++] = *e;
			sval[i] = '\0';
			v.n = strtod(sval, &e);
			if (*e || !i)
				goto syntax;
			v.t = strpbrk(sval, ".eE") ? 'f' : 'i';
			for (; *p && (isalnum((unsigned char)*p) || strchr("+-._", *p)); p++);
		} else {
			snprintf(err, sizeof err, "invalid config `%s`: line %d: unsupported value "
				"for `%s`", path, lineno, key);
			goto fail;
		}
		while (isspace((unsigned char)*p))
			p++;
		if (*p && *p != '#')
			goto syntax;
		if (!*sec) {
			snprintf(err, sizeof err, "invalid config `%s`: unknown field `%s`", path, key);
			goto fail;
		}
		snprintf(line, sizeof line, "%s.%s", sec, key);
		for (i = 0; i < nseen; i++)
			if (!strcmp(seen[i], line)) {
				snprintf(err, sizeof err, "invalid config `%s`: line %d: duplicate key "
					"`%s`", path, lineno, key);
				goto fail;
			}
		if (nseen < (int)LENGTH(seen))
			lncopy(seen[nseen++], sizeof seen[0], line);
		if ((r = lnset(c, sec, key, &v))) {
			snprintf(err, sizeof err, "invalid config `%s`: line %d: %s", path, lineno, r);
			goto fail;
		}
	}
	fclose(f);
	return NULL;
syntax:
	snprintf(err, sizeof err, "invalid config `%s`: line %d: syntax error", path, lineno);
fail:
	fclose(f);
	return err;
}

/* The first config file that exists, or NULL. */
static const char *
lnconfigpath(void)
{
	static char path[PATH_MAX];
	const char *env = getenv("LAUNCHER_CONFIG"), *cfg = getenv("XDG_CONFIG_HOME");
	const char *home = getenv("HOME");
	struct stat st;

	if (env && *env && !stat(env, &st) && S_ISREG(st.st_mode))
		return env;
	if (cfg && *cfg) {
		snprintf(path, sizeof path, "%s/launcher-rs/config.toml", cfg);
		if (!stat(path, &st) && S_ISREG(st.st_mode))
			return path;
	}
	if (home) {
		snprintf(path, sizeof path, "%s/.config/launcher-rs/config.toml", home);
		if (!stat(path, &st) && S_ISREG(st.st_mode))
			return path;
	}
	return NULL;
}

/* ---- flags ("dwm-msg launcher ...") ----------------------------------- */

static const char lnhelp[] =
"dwm-msg launcher - dwm's application launcher strip (launcher-rs, built in)\n"
"\n"
"USAGE:\n"
"    dwm-msg launcher [OPTIONS]\n"
"\n"
"OPTIONS:\n"
"    -c, --config <FILE>        Path to the TOML config\n"
"        --theme <NAME>         Color theme (overrides the one from the config)\n"
"        --themes               List the available themes and exit\n"
"    -p, --prompt <TEXT>        Prompt text (default: \"Run: \")\n"
"    -b, --bottom               Place the strip at the bottom of the monitor\n"
"    -e, --edge <top|bottom>    Monitor edge\n"
"    -m, --monitor <TARGET>     focused | primary | pointer | INDEX | NAME\n"
"        --height <PX>          Strip height\n"
"        --margin <PX>          Outer horizontal margin\n"
"        --offset <PX>          Distance from the edge\n"
"        --width <PX|%>         Strip width\n"
"        --align <left|center|right>\n"
"    -fn, --font <FAMILY>       Font family\n"
"        --font-size <PX>       Font size\n"
"        --icon-size <PX>       Icon size\n"
"        --no-icons             Do not draw icons\n"
"        --terminal <CMD>       Terminal for entries with Terminal=true\n"
"        --case-sensitive       Case-sensitive search\n"
"        --match <prefix|substring|fuzzy>\n"
"    -d, --dmenu                Read items from stdin and print the selection\n"
"        --exec                 With --dmenu, run the selection through the shell\n"
"        --print                Print the selection instead of running it\n"
"    -i                         Alias for --ignore-case (default)\n"
"    -nb, --normal-bg <COLOR>   Normal background color\n"
"    -nf, --normal-fg <COLOR>   Normal text color\n"
"    -sb, --selected-bg <COLOR> Selected background color\n"
"    -sf, --selected-fg <COLOR> Selected text color\n"
"    -h, --help                 Show this help\n"
"    -v, --version              Show the version\n"
"\n"
"KEYS:\n"
"    Tab                        Switch between apps (.desktop) and $PATH commands\n"
"    Enter                      Run the selected item\n"
"    Esc                        Close\n"
"\n"
"RUNNING: a $PATH command, and a typed line when nothing matches, opens in\n"
"        the terminal unless a .desktop entry for the program says it is not\n"
"        a terminal application (behavior.terminal_commands and\n"
"        behavior.gui_commands force either way).\n"
"\n"
"COLORS: #rgb, #rrggbb or #rrggbbaa. Matched characters and the selection's\n"
"        outline follow the active task's colour unless highlight_fg or\n"
"        selection_border is set.\n"
"CONFIG: launcherdefaults in config.h, then $LAUNCHER_CONFIG,\n"
"        $XDG_CONFIG_HOME/launcher-rs/config.toml or\n"
"        ~/.config/launcher-rs/config.toml";

typedef struct {
	int help, version, themes;
	char warnings[512];
} LnFlags;

/* Apply the flags in argv to c (after the config file: --config and
 * --theme are taken first by lnparse()). NULL or the error. */
static const char *
lnflags(LnConf *c, LnFlags *fl, char **argv, int argc, int pass)
{
	static char err[320];
	char flag[64], *val, *inl;
	const char *r = NULL;
	LnVal v;
	int i;

	for (i = 0; i < argc; i++) {
		lncopy(flag, sizeof flag, argv[i]);
		inl = NULL;
		if (flag[0] == '-' && (val = strchr(flag, '='))) {
			*val = '\0';
			inl = strchr(argv[i], '=') + 1;
		}
#define IS(a) (!strcmp(flag, (a)))
#define NEXT() do { if (inl) val = inl; else if (i + 1 < argc) val = argv[++i]; else { \
	snprintf(err, sizeof err, "option `%s` requires a value", flag); return err; } } while (0)
#define SETV(sec, key, T) do { NEXT(); if (pass) { v = (LnVal){ 's', val, 0, 0 }; \
	if ((T) != 's') { char *e_; v.n = strtod(val, &e_); v.t = (T); \
		while (isspace((unsigned char)*e_)) e_++; \
		if (e_ == val || *e_ || ((T) == 'i' && v.n != floor(v.n))) { \
			snprintf(err, sizeof err, "invalid value for `%s`: `%s`", flag, val); \
			return err; } } \
	if ((r = lnset(c, (sec), (key), &v))) { \
		snprintf(err, sizeof err, "invalid value for `%s`: %s", flag, r); \
		return err; } } } while (0)
		if (IS("-h") || IS("--help"))
			fl->help = 1;
		else if (IS("-v") || IS("--version"))
			fl->version = 1;
		else if (IS("-c") || IS("--config")) {
			NEXT();
			if (!pass)
				lncopy(c->config, sizeof c->config, val);
		} else if (IS("--theme")) {
			NEXT();
			if (pass) {
				if (val[strspn(val, " \t")] && !lnfindtheme(val)) {
					snprintf(err, sizeof err, "unknown theme `%.40s` (see --themes)", val);
					return err;
				}
				lncopy(c->theme, sizeof c->theme, val);
			}
		} else if (IS("--themes") || IS("--list-themes"))
			fl->themes = 1;
		else if (IS("-p") || IS("--prompt")) {
			SETV("appearance", "prompt", 's');
			c->promptset = 1;
		} else if (IS("-b") || IS("--bottom")) {
			if (pass)
				c->edge = LnBottom;
		} else if (IS("-e") || IS("--edge"))
			SETV("bar", "edge", 's');
		else if (IS("-m") || IS("--monitor"))
			SETV("monitor", "target", 's');
		else if (IS("-fn") || IS("--font"))
			SETV("appearance", "font", 's');
		else if (IS("--font-size"))
			SETV("appearance", "font_size", 'f');
		else if (IS("--height"))
			SETV("bar", "height", 'i');
		else if (IS("--margin"))
			SETV("bar", "margin", 'i');
		else if (IS("--offset"))
			SETV("bar", "offset", 'i');
		else if (IS("--width"))
			SETV("bar", "width", 's');
		else if (IS("--align"))
			SETV("bar", "align", 's');
		else if (IS("--icon-size"))
			SETV("appearance", "icon_size", 'i');
		else if (IS("--no-icons")) {
			if (pass)
				c->show_icons = 0;
		} else if (IS("--terminal") || IS("--term"))
			SETV("behavior", "terminal", 's');
		else if (IS("-d") || IS("--dmenu"))
			c->dmenu = 1;
		else if (IS("--exec"))
			c->exec = 1;
		else if (IS("--print")) {
			if (pass)
				c->print_selection = 1;
		} else if (IS("--case-sensitive")) {
			if (pass)
				c->case_sensitive = 1;
		} else if (IS("-i") || IS("--ignore-case")) {
			if (pass)
				c->case_sensitive = 0;
		} else if (IS("--match"))
			SETV("behavior", "match_mode", 's');
		else if (IS("-nb") || IS("--normal-bg"))
			SETV("style", "bg", 's');
		else if (IS("-nf") || IS("--normal-fg"))
			SETV("style", "fg", 's');
		else if (IS("-sb") || IS("--selected-bg"))
			SETV("style", "selection_bg", 's');
		else if (IS("-sf") || IS("--selected-fg"))
			SETV("style", "selection_fg", 's');
		else if (IS("-l") || IS("--lines")) {
			NEXT();
			if (pass && !strstr(fl->warnings, "-l "))
				strncat(fl->warnings, "-l (vertical list) is not supported yet; using a "
					"single line\n", sizeof fl->warnings - strlen(fl->warnings) - 1);
		} else if (IS("-f")) {
			/* dmenu: grab the keyboard before reading stdin (always so here) */
		} else if (IS("-w") || IS("--embed")) {
			NEXT();
			if (pass && !strstr(fl->warnings, "-w "))
				strncat(fl->warnings, "-w (embedding) is not supported yet\n",
					sizeof fl->warnings - strlen(fl->warnings) - 1);
		} else if (IS("--items")) {
			/* internal: the file dwm-msg wrote stdin to */
			NEXT();
			if (!pass)
				lncopy(c->items, sizeof c->items, val);
		} else {
			snprintf(err, sizeof err, "unknown option `%.60s` (use --help)", flag);
			return err;
		}
#undef SETV
#undef NEXT
#undef IS
	}
	return NULL;
}

/* The theme's colours where none was set; highlight_fg and
 * selection_border stay with the task colour. */
static void
lnapplytheme(LnConf *c)
{
	const LnPalette *pal;
	int k;

	if ((pal = lnfindtheme(c->theme)))
		for (k = 0; k < CInputBg; k++)
			if (!c->colset[k] && k != CHighlight && k != CSelBorder)
				lnparsecolor(pal->c[k], &c->col[k]);
}

/* The configuration for these flags (argv may be empty: the keybinding):
 * defaults, the config file, the flags, then the theme under the colours
 * that were not set. NULL or the error. */
static const char *
lnparse(LnConf *c, LnFlags *fl, char **argv, int argc)
{
	static char err[PATH_MAX + 360];
	const char *r, *path;
	struct stat st;

	lndefaults(c);
	memset(fl, 0, sizeof *fl);
	if ((r = lnflags(c, fl, argv, argc, 0)))
		return r;
	if (fl->help || fl->version || fl->themes)
		return NULL;
	if (c->config[0]) {
		errno = 0;
		if (stat(c->config, &st) || !S_ISREG(st.st_mode)) {
			snprintf(err, sizeof err, "could not read `%s`: %s", c->config,
				errno ? strerror(errno) : "not a file");
			return err;
		}
		path = c->config;
	} else
		path = lnconfigpath();
	if (path && (r = lnloadtoml(c, path)))
		return r;
	if ((r = lnflags(c, fl, argv, argc, 1)))
		return r;
	if (c->dmenu && !c->promptset)
		c->prompt[0] = '\0';
	lnapplytheme(c);
	return NULL;
}

/* ---- .desktop entries ------------------------------------------------- */

typedef struct {
	char *k, *v;
} LnKV;

/* Language fallback chain: LANGUAGE, LC_ALL, LC_MESSAGES, LANG, each with
 * its base language ("pt_BR.UTF-8" -> pt_BR, pt). */
static char lnlocales[16][32];
static int nlnlocales;

static void
lnaddlocale(const char *raw, size_t n)
{
	char t[32], *u;
	int i;

	while (n && isspace((unsigned char)*raw)) {
		raw++;
		n--;
	}
	while (n && isspace((unsigned char)raw[n - 1]))
		n--;
	if (!n || n >= sizeof t)
		return;
	memcpy(t, raw, n);
	t[n] = '\0';
	if (!strcmp(t, "C") || !strcmp(t, "POSIX"))
		return;
	t[strcspn(t, ".")] = '\0';
	t[strcspn(t, "@")] = '\0';
	if (!*t)
		return;
	for (i = 0; i < nlnlocales && strcmp(lnlocales[i], t); i++);
	if (i == nlnlocales && nlnlocales < (int)LENGTH(lnlocales))
		lncopy(lnlocales[nlnlocales++], sizeof lnlocales[0], t);
	if ((u = strchr(t, '_'))) {
		*u = '\0';
		for (i = 0; i < nlnlocales && strcmp(lnlocales[i], t); i++);
		if (i == nlnlocales && nlnlocales < (int)LENGTH(lnlocales))
			lncopy(lnlocales[nlnlocales++], sizeof lnlocales[0], t);
	}
}

static void
lninitlocales(void)
{
	const char *vars[] = { "LC_ALL", "LC_MESSAGES", "LANG" }, *l, *e;
	size_t i;

	nlnlocales = 0;
	if ((l = getenv("LANGUAGE")))
		for (; *l; l = *e ? e + 1 : e) {
			e = strchr(l, ':');
			if (!e)
				e = l + strlen(l);
			lnaddlocale(l, (size_t)(e - l));
		}
	for (i = 0; i < LENGTH(vars); i++)
		if ((l = getenv(vars[i])))
			lnaddlocale(l, strlen(l));
}

static const char *
lnkv(LnKV *kv, int n, const char *k)
{
	int i;

	for (i = 0; i < n; i++)
		if (!strcmp(kv[i].k, k))
			return kv[i].v;
	return NULL;
}

/* \s \n \t \r \\ of string values */
static char *
lnunescape(const char *v)
{
	char *o = ecalloc(1, strlen(v) + 2), *d = o;

	for (; *v; v++) {
		if (*v != '\\') {
			*d++ = *v;
			continue;
		}
		switch (*++v) {
		case 's': *d++ = ' '; break;
		case 'n': *d++ = '\n'; break;
		case 't': *d++ = '\t'; break;
		case 'r': *d++ = '\r'; break;
		case '\\': *d++ = '\\'; break;
		case '\0': *d++ = '\\'; v--; break;
		default: *d++ = '\\'; *d++ = *v; break;
		}
	}
	*d = '\0';
	return o;
}

/* Key[locale] for the first locale that has it, else Key; unescaped. */
static char *
lnlocalized(LnKV *kv, int n, const char *base)
{
	char key[160];
	const char *v;
	int i;

	for (i = 0; i < nlnlocales; i++) {
		snprintf(key, sizeof key, "%.64s[%.31s]", base, lnlocales[i]);
		if ((v = lnkv(kv, n, key)) && *v)
			return lnunescape(v);
	}
	return (v = lnkv(kv, n, base)) ? lnunescape(v) : NULL;
}

static int
lnbool(const char *v)
{
	char t[8];
	size_t i;

	if (!v)
		return 0;
	while (isspace((unsigned char)*v))
		v++;
	for (i = 0; v[i] && !isspace((unsigned char)v[i]) && i + 1 < sizeof t; i++)
		t[i] = (char)tolower((unsigned char)v[i]);
	t[i] = '\0';
	return !strcmp(t, "true") || !strcmp(t, "1");
}

/* Split an Exec value into arguments (the spec's quoting): a NULL
 * terminated array (one allocation), or NULL when it does not parse. */
static char **
lntokenize(const char *exec)
{
	size_t n = strlen(exec);
	char **argv = ecalloc(1, (n / 2 + 2) * sizeof *argv + 2 * n + 2);
	char *cur = (char *)(argv + n / 2 + 2);
	int argc = 0, quoted = 0, token = 0;

#define START() do { if (!token) { argv[argc++] = cur; token = 1; } } while (0)
	for (; *exec; exec++) {
		if (*exec == '"') {
			START();
			quoted = !quoted;
		} else if (*exec == '\\' && quoted) {
			if (!*++exec)
				goto bad;
			START();
			if (!strchr("\"`$\\", *exec))
				*cur++ = '\\';
			*cur++ = *exec;
		} else if (*exec == '\\') {
			if (exec[1]) {
				START();
				*cur++ = *++exec;
			}
		} else if (isspace((unsigned char)*exec) && !quoted) {
			if (token) {
				*cur++ = '\0';
				token = 0;
			}
		} else {
			START();
			*cur++ = *exec;
		}
	}
#undef START
	if (quoted || !argc)
		goto bad;
	*cur = '\0';
	argv[argc] = NULL;
	return argv;
bad:
	free(argv);
	return NULL;
}

/* Each ';'-separated value of a list, trimmed and unescaped, appended to
 * out with a space before it. */
static void
lnaddlist(char **out, size_t *len, const char *list)
{
	const char *p, *e;
	char tmp[512], *u;
	size_t n;

	for (p = list; p && *p; p = *e ? e + 1 : e) {
		e = strchr(p, ';');
		if (!e)
			e = p + strlen(p);
		while (p < e && isspace((unsigned char)*p))
			p++;
		n = (size_t)(e - p);
		while (n && isspace((unsigned char)p[n - 1]))
			n--;
		if (!n || n >= sizeof tmp)
			continue;
		memcpy(tmp, p, n);
		tmp[n] = '\0';
		u = lnunescape(tmp);
		n = strlen(u);
		*out = erealloc(*out, *len + n + 2);
		(*out)[(*len)++] = ' ';
		memcpy(*out + *len, u, n + 1);
		*len += n;
		free(u);
	}
}

/* Whether a list (OnlyShowIn/NotShowIn) names one of the current desktops. */
static int
lnlisthas(const char *list, char **desk, int ndesk)
{
	const char *p, *e;
	size_t n;
	int i;

	for (p = list; p && *p; p = *e ? e + 1 : e) {
		e = strchr(p, ';');
		if (!e)
			e = p + strlen(p);
		while (p < e && isspace((unsigned char)*p))
			p++;
		n = (size_t)(e - p);
		while (n && isspace((unsigned char)p[n - 1]))
			n--;
		for (i = 0; n && i < ndesk; i++)
			if (strlen(desk[i]) == n && !strncasecmp(desk[i], p, n))
				return 1;
	}
	return 0;
}

typedef struct {
	char *name;
	int ok;
} LnTry;

/* Parse one .desktop file into *e and its search text; 0 when it is not
 * an application to list. */
static int
lnparsedesktop(const char *path, const char *id, char **desk, int ndesk,
	LnTry **tries, int *ntries, LnEntry *e, char **search)
{
	FILE *f;
	char *buf = NULL, *line, *next, *t, *k, *v, *s, *name;
	LnKV *kv = NULL;
	char **argv;
	const char *x;
	size_t len, n;
	int nkv = 0, cap = 0, group = 0, seen = 0, ok = 0, i;
	long sz;

	if (!(f = fopen(path, "r")))
		return 0;
	if (fseek(f, 0, SEEK_END) || (sz = ftell(f)) < 0 || sz > (1 << 20)
	|| fseek(f, 0, SEEK_SET)) {
		fclose(f);
		return 0;
	}
	buf = ecalloc(1, (size_t)sz + 1);
	n = fread(buf, 1, (size_t)sz, f);
	buf[n] = '\0';
	fclose(f);
	for (line = buf; line && *line; line = next) {
		if ((next = strchr(line, '\n')))
			*next++ = '\0';
		if ((n = strlen(line)) && line[n - 1] == '\r')
			line[--n] = '\0';
		for (t = line; isspace((unsigned char)*t); t++);
		if (!*t || *t == '#')
			continue;
		n = strlen(t);
		while (n && isspace((unsigned char)t[n - 1]))
			n--;
		if (*t == '[' && t[n - 1] == ']') {
			group = n == 15 && !strncmp(t, "[Desktop Entry]", 15);
			seen |= group;
			continue;
		}
		if (!group || !(v = strchr(line, '=')))
			continue;
		*v++ = '\0';
		for (k = line; isspace((unsigned char)*k); k++);
		for (n = strlen(k); n && isspace((unsigned char)k[n - 1]); n--)
			k[n - 1] = '\0';
		if (!*k || lnkv(kv, nkv, k))
			continue; /* later duplicates are ignored */
		while (isspace((unsigned char)*v))
			v++;
		if (nkv == cap) {
			cap = cap ? cap * 2 : 32;
			kv = erealloc(kv, cap * sizeof *kv);
		}
		kv[nkv].k = k;
		kv[nkv++].v = v;
	}
	if (!seen)
		goto out;
	x = lnkv(kv, nkv, "Type");
	if (x && strcmp(x, "Application"))
		goto out;
	if (lnbool(lnkv(kv, nkv, "NoDisplay")) || lnbool(lnkv(kv, nkv, "Hidden")))
		goto out;
	name = lnlocalized(kv, nkv, "Name");
	if (!name || !*name || !(x = lnkv(kv, nkv, "Exec")) || !(argv = lntokenize(x))) {
		free(name);
		goto out;
	}
	free(argv);
	if ((x = lnkv(kv, nkv, "TryExec")) && *x) {
		for (i = 0; i < *ntries && strcmp((*tries)[i].name, x); i++);
		if (i == *ntries) {
			*tries = erealloc(*tries, (*ntries + 1) * sizeof **tries);
			(*tries)[i].name = lnstrdup(x);
			(*tries)[i].ok = lninpath(x);
			(*ntries)++;
		}
		if (!(*tries)[i].ok) {
			free(name);
			goto out;
		}
	}
	if (ndesk && (((x = lnkv(kv, nkv, "OnlyShowIn")) && *x && !lnlisthas(x, desk, ndesk))
	|| ((x = lnkv(kv, nkv, "NotShowIn")) && *x && lnlisthas(x, desk, ndesk)))) {
		free(name);
		goto out;
	}
	memset(e, 0, sizeof *e);
	e->id = lnstrdup(id);
	e->source = lnstrdup(path);
	e->name = name;
	e->exec = lnstrdup(lnkv(kv, nkv, "Exec"));
	if ((x = lnkv(kv, nkv, "Icon")) && *x)
		e->icon = lnstrdup(x);
	if ((x = lnkv(kv, nkv, "Path")) && *x)
		e->path = lnstrdup(x);
	e->terminal = lnbool(lnkv(kv, nkv, "Terminal"));
	/* Name GenericName Keywords Categories, lowercased by the caller */
	s = lnstrdup(name);
	len = strlen(s);
	if ((t = lnlocalized(kv, nkv, "GenericName")) && *t) {
		size_t tl = strlen(t);

		s = erealloc(s, len + tl + 2);
		s[len++] = ' ';
		memcpy(s + len, t, tl + 1);
		len += tl;
	}
	free(t);
	/* Keywords is a localized list: pick the raw value, split it after */
	for (i = 0, x = NULL; i < nlnlocales && !x; i++) {
		char key[64];

		snprintf(key, sizeof key, "Keywords[%.31s]", lnlocales[i]);
		if ((x = lnkv(kv, nkv, key)) && !*x)
			x = NULL;
	}
	lnaddlist(&s, &len, x ? x : lnkv(kv, nkv, "Keywords"));
	lnaddlist(&s, &len, lnkv(kv, nkv, "Categories"));
	*search = s;
	ok = 1;
out:
	free(kv);
	free(buf);
	return ok;
}

typedef struct {
	char *path, *id;
} LnFile;

static void
lncollect(const char *root, const char *dir, int depth, LnFile **files, int *n, int *cap)
{
	DIR *d;
	struct dirent *de;
	struct stat st;
	char path[PATH_MAX], *id, *p;
	size_t rl = strlen(root), l;

	if (depth > 4 || !(d = opendir(dir)))
		return;
	while ((de = readdir(d))) {
		if (de->d_name[0] == '.')
			continue;
		if (snprintf(path, sizeof path, "%s/%s", dir, de->d_name) >= (int)sizeof path)
			continue;
		if (stat(path, &st))
			continue; /* follows links: packages link their files here */
		if (S_ISDIR(st.st_mode)) {
			lncollect(root, path, depth + 1, files, n, cap);
			continue;
		}
		l = strlen(de->d_name);
		if (!S_ISREG(st.st_mode) || l < 8 || strcmp(de->d_name + l - 8, ".desktop"))
			continue;
		id = lnstrdup(path + rl + 1);
		id[strlen(id) - 8] = '\0';
		for (p = id; *p; p++)
			if (*p == '/')
				*p = '-';
		if (*n == *cap) {
			*cap = *cap ? *cap * 2 : 64;
			*files = erealloc(*files, *cap * sizeof **files);
		}
		(*files)[*n].path = lnstrdup(path);
		(*files)[(*n)++].id = id;
	}
	closedir(d);
}

static int
lnfilecmp(const void *a, const void *b)
{
	return strcmp(((const LnFile *)a)->path, ((const LnFile *)b)->path);
}

static void
lnadddir(char ***dirs, int *n, const char *dir)
{
	int i;

	for (i = 0; i < *n; i++)
		if (!strcmp((*dirs)[i], dir))
			return;
	*dirs = erealloc(*dirs, (*n + 1) * sizeof **dirs);
	(*dirs)[(*n)++] = lnstrdup(dir);
}

/* the sort key of the entries: lowercased name, then id */
static char **lnsortkeys;

static int
lnentrycmp(const void *a, const void *b)
{
	int i = *(const int *)a, j = *(const int *)b, r;

	if ((r = strcmp(lnsortkeys[i], lnsortkeys[j])))
		return r;
	return strcmp(lnentries[i].id, lnentries[j].id);
}

static void
lnfreeitems(LnItem *it, int n)
{
	int i;

	for (i = 0; i < n; i++) {
		free(it[i].label);
		free(it[i].icon);
		free(it[i].text);
		free(it[i].hay);
		free(it[i].lab);
	}
	free(it);
}

static void
lnfreeentries(void)
{
	int i;

	for (i = 0; i < lnnentries; i++) {
		free(lnentries[i].id);
		free(lnentries[i].source);
		free(lnentries[i].name);
		free(lnentries[i].exec);
		free(lnentries[i].icon);
		free(lnentries[i].path);
	}
	free(lnentries);
	lnentries = NULL;
	lnnentries = 0;
}

static void
lnsetitem(LnItem *it, const char *label, const char *search, const char *icon)
{
	char *low;

	memset(it, 0, sizeof *it);
	it->label = lnstrdup(label);
	it->icon = icon ? lnstrdup(icon) : NULL;
	low = lnlowerutf8(search);
	it->hay = lncodepoints(low, 0, &it->haylen);
	free(low);
	it->lab = lncodepoints(label, 0, &it->lablen);
}

/* The applications of the XDG data directories, into lnentries and
 * lnitems (first directory wins for a desktop file ID). */
static void
lnscanapps(void)
{
	const char *home = getenv("HOME"), *data = getenv("XDG_DATA_HOME");
	const char *dirs = getenv("XDG_DATA_DIRS"), *cur = getenv("XDG_CURRENT_DESKTOP");
	char buf[PATH_MAX], *list, *tok, *save, **dl = NULL, **desk = NULL, **ids = NULL;
	char **search = NULL;
	LnFile *files = NULL;
	LnTry *tries = NULL;
	int ndl = 0, ndesk = 0, nfiles, fcap, i, j, k, nids = 0, ntries = 0, *order;
	LnEntry e;
	struct stat st;

	lninitlocales();
	if (data && *data)
		snprintf(buf, sizeof buf, "%s/applications", data);
	else
		snprintf(buf, sizeof buf, "%s/.local/share/applications", home ? home : "");
	if ((data && *data) || home)
		lnadddir(&dl, &ndl, buf);
	list = lnstrdup(dirs && *dirs ? dirs : "/usr/local/share:/usr/share");
	for (tok = strtok_r(list, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
		snprintf(buf, sizeof buf, "%s/applications", tok);
		lnadddir(&dl, &ndl, buf);
	}
	free(list);
	/* flatpak exports, often missing from XDG_DATA_DIRS */
	if (home) {
		snprintf(buf, sizeof buf, "%s/.local/share/flatpak/exports/share/applications", home);
		lnadddir(&dl, &ndl, buf);
		snprintf(buf, sizeof buf, "%s/.local/share/applications", home);
		lnadddir(&dl, &ndl, buf);
	}
	lnadddir(&dl, &ndl, "/var/lib/flatpak/exports/share/applications");
	if (cur && *cur) {
		list = lnstrdup(cur);
		for (tok = strtok_r(list, ":", &save); tok; tok = strtok_r(NULL, ":", &save)) {
			while (isspace((unsigned char)*tok))
				tok++;
			if (!*tok)
				continue;
			desk = erealloc(desk, (ndesk + 1) * sizeof *desk);
			desk[ndesk++] = lnstrdup(tok);
		}
		free(list);
	}
	lnfreeentries();
	for (i = 0; i < ndl; i++) {
		if (stat(dl[i], &st) || !S_ISDIR(st.st_mode))
			continue;
		files = NULL;
		nfiles = fcap = 0;
		lncollect(dl[i], dl[i], 0, &files, &nfiles, &fcap);
		if (nfiles) /* qsort(NULL, 0) is undefined */
			qsort(files, nfiles, sizeof *files, lnfilecmp);
		for (j = 0; j < nfiles; j++) {
			for (k = 0; k < nids && strcmp(ids[k], files[j].id); k++);
			if (k == nids) {
				ids = erealloc(ids, (nids + 1) * sizeof *ids);
				ids[nids++] = lnstrdup(files[j].id);
				search = erealloc(search, (lnnentries + 1) * sizeof *search);
				if (lnparsedesktop(files[j].path, files[j].id, desk, ndesk, &tries,
					&ntries, &e, &search[lnnentries])) {
					lnentries = erealloc(lnentries, (lnnentries + 1) * sizeof *lnentries);
					lnentries[lnnentries++] = e;
				}
			}
			free(files[j].path);
			free(files[j].id);
		}
		free(files);
	}
	/* sort by lowercased name, then id; the items follow the entries */
	order = ecalloc(lnnentries + 1, sizeof *order);
	lnsortkeys = ecalloc(lnnentries + 1, sizeof *lnsortkeys);
	for (i = 0; i < lnnentries; i++) {
		order[i] = i;
		lnsortkeys[i] = lnlowerutf8(lnentries[i].name);
	}
	qsort(order, lnnentries, sizeof *order, lnentrycmp);
	lnitems = ecalloc(lnnentries + 1, sizeof *lnitems);
	lnnitems = lnnentries;
	for (i = 0; i < lnnentries; i++) {
		LnEntry *en = &lnentries[order[i]];

		lnsetitem(&lnitems[i], en->name, search[order[i]], en->icon);
		lnitems[i].action = LnApp;
		lnitems[i].entry = order[i];
	}
	for (i = 0; i < lnnentries; i++) {
		free(lnsortkeys[i]);
		free(search[i]);
	}
	free(lnsortkeys);
	lnsortkeys = NULL;
	free(search);
	free(order);
	for (i = 0; i < nids; i++)
		free(ids[i]);
	free(ids);
	for (i = 0; i < ntries; i++)
		free(tries[i].name);
	free(tries);
	for (i = 0; i < ndl; i++)
		free(dl[i]);
	free(dl);
	for (i = 0; i < ndesk; i++)
		free(desk[i]);
	free(desk);
}

typedef struct {
	char *name, *low;
	int dir;
	char *path;
} LnExe;

static int
lnexecmp(const void *a, const void *b)
{
	const LnExe *x = a, *y = b;
	int r = strcmp(x->name, y->name);

	return r ? r : x->dir - y->dir;
}

static int
lnexelabelcmp(const void *a, const void *b)
{
	const LnExe *x = *(LnExe *const *)a, *y = *(LnExe *const *)b;
	int r = strcmp(x->low, y->low);

	return r ? r : strcmp(x->name, y->name);
}

/* The newest change of a $PATH directory (new or removed programs). */
static time_t
lnpathstamp(const char *path)
{
	char *list = lnstrdup(path), *tok, *save;
	struct stat st;
	time_t t = 0;

	for (tok = strtok_r(list, ":", &save); tok; tok = strtok_r(NULL, ":", &save))
		if (!stat(tok, &st) && st.st_mtime > t)
			t = st.st_mtime;
	free(list);
	return t;
}

/* Every executable of $PATH (the first directory wins), sorted by name;
 * kept while $PATH and its directories do not change. */
static void
lnscanpath(void)
{
	const char *path = getenv("PATH");
	char *list, *tok, *save, full[PATH_MAX];
	LnExe *ex = NULL, **keep = NULL;
	int n = 0, cap = 0, nkeep = 0, dir = 0, i;
	DIR *d;
	struct dirent *de;
	struct stat st;
	time_t stamp;

	if (!path)
		path = "";
	stamp = lnpathstamp(path);
	if (lnpathkey && !strcmp(lnpathkey, path) && stamp == lnpathmtime)
		return;
	lnfreeitems(lnpathitems, lnnpathitems);
	lnpathitems = NULL;
	lnnpathitems = 0;
	free(lnpathkey);
	lnpathkey = lnstrdup(path);
	lnpathmtime = stamp;
	list = lnstrdup(path);
	for (tok = strtok_r(list, ":", &save); tok; tok = strtok_r(NULL, ":", &save), dir++) {
		if (!(d = opendir(tok)))
			continue;
		while ((de = readdir(d))) {
			if (de->d_name[0] == '.')
				continue;
#ifdef _DIRENT_HAVE_D_TYPE
			if (de->d_type == DT_DIR)
				continue;
#endif
			if (snprintf(full, sizeof full, "%s/%s", tok, de->d_name) >= (int)sizeof full)
				continue;
			if (n == cap) {
				cap = cap ? cap * 2 : 1024;
				ex = erealloc(ex, cap * sizeof *ex);
			}
			ex[n].name = lnstrdup(de->d_name);
			ex[n].path = lnstrdup(full);
			ex[n].low = NULL;
			ex[n++].dir = dir;
		}
		closedir(d);
	}
	free(list);
	qsort(ex, n, sizeof *ex, lnexecmp);
	keep = ecalloc(n + 1, sizeof *keep);
	for (i = 0; i < n; i++) {
		/* a name already taken by an earlier directory */
		if (nkeep && !strcmp(keep[nkeep - 1]->name, ex[i].name))
			continue;
		if (stat(ex[i].path, &st) || !S_ISREG(st.st_mode) || !(st.st_mode & 0111))
			continue;
		ex[i].low = lnlowerutf8(ex[i].name);
		keep[nkeep++] = &ex[i];
	}
	qsort(keep, nkeep, sizeof *keep, lnexelabelcmp);
	lnpathitems = ecalloc(nkeep + 1, sizeof *lnpathitems);
	for (i = 0; i < nkeep; i++) {
		lnsetitem(&lnpathitems[i], keep[i]->name, keep[i]->name, NULL);
		lnpathitems[i].action = LnCommand;
		lnpathitems[i].text = lnstrdup(keep[i]->name);
	}
	lnnpathitems = nkeep;
	for (i = 0; i < n; i++) {
		free(ex[i].name);
		free(ex[i].path);
		free(ex[i].low);
	}
	free(ex);
	free(keep);
}

/* Only a file dwm-msg made (dwm-launcher-* right next to the IPC socket,
 * in its private directory) is read and removed: an IPC client must not
 * get other files deleted. */
static int
lnitemsok(const char *path)
{
	const char *base = strrchr(path, '/'), *sock = strrchr(ipcpath, '/');

	if (!base || !sock || strncmp(base + 1, "dwm-launcher-", 13) || strchr(base + 1, '/'))
		return 0;
	return base - path == sock - ipcpath && !strncmp(path, ipcpath, (size_t)(sock - ipcpath));
}

/* dmenu mode: the lines of the file dwm-msg wrote its stdin to. The file
 * must be ours and a regular file; it is removed once read. */
static const char *
lnreaditems(const char *path, int exec)
{
	static char err[PATH_MAX + 64];
	struct stat st;
	char *buf, *line, *next;
	size_t n, len;
	int fd, cap = 0;
	ssize_t r;

	if (!lnitemsok(path)) {
		snprintf(err, sizeof err, "not a dwm-msg stdin file: %s", path);
		return err;
	}
	if ((fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC)) < 0) {
		snprintf(err, sizeof err, "could not read stdin (%s): %s", path, strerror(errno));
		return err;
	}
	if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != getuid()) {
		close(fd);
		snprintf(err, sizeof err, "could not read stdin (%s)", path);
		return err;
	}
	buf = ecalloc(1, (size_t)st.st_size + 1);
	for (len = 0; len < (size_t)st.st_size; len += (size_t)r)
		if ((r = read(fd, buf + len, (size_t)st.st_size - len)) <= 0)
			break;
	close(fd);
	unlink(path);
	buf[len] = '\0';
	lnitems = NULL;
	lnnitems = 0;
	for (line = buf; line && *line; line = next) {
		if ((next = strchr(line, '\n')))
			*next++ = '\0';
		while ((n = strlen(line)) && (line[n - 1] == '\r' || line[n - 1] == '\n'))
			line[n - 1] = '\0';
		if (!*line)
			continue;
		if (lnnitems == cap) {
			cap = cap ? cap * 2 : 256;
			lnitems = erealloc(lnitems, cap * sizeof *lnitems);
		}
		lnsetitem(&lnitems[lnnitems], line, line, NULL);
		lnitems[lnnitems].action = exec ? LnShell : LnPrint;
		lnitems[lnnitems++].text = lnstrdup(line);
	}
	free(buf);
	return NULL;
}

/* ---- matching --------------------------------------------------------- */

/* a character after which a word starts */
static int
lnboundary(unsigned int c)
{
	return iswspace((wint_t)c) || (c < 128 && c && strchr("-_./:([+@", (int)c));
}

/* Score of hay against q (n code points), -2^30 when it does not match;
 * the matched indices into pos when given. */
#define LNNOMATCH (-(1 << 30))
static int
lnscore(const unsigned int *hay, int hl, const unsigned int *q, int n, int mode, int *pos)
{
	int i, j, k, score = 0, prev = -1, found;

	if (mode == LnPrefix) {
		if (hl < n)
			return LNNOMATCH;
		for (i = 0; i < n; i++)
			if (hay[i] != q[i])
				return LNNOMATCH;
		if (pos)
			for (i = 0; i < n; i++)
				pos[i] = i;
		return 2000 - (hl - n);
	}
	if (mode == LnSubstring) {
		for (i = 0; i + n <= hl; i++) {
			for (j = 0; j < n && hay[i + j] == q[j]; j++);
			if (j == n)
				break;
		}
		if (i + n > hl)
			return LNNOMATCH;
		score = 1000 - i * 3 - (hl - n);
		if (i == 0)
			score += 500;
		else if (lnboundary(hay[i - 1]))
			score += 250;
		if (pos)
			for (j = 0; j < n; j++)
				pos[j] = i + j;
		return score;
	}
	/* fuzzy: greedy subsequence */
	if (!n)
		return 0;
	for (k = 0, i = 0; k < n; k++) {
		for (; i < hl && hay[i] != q[k]; i++);
		if (i >= hl)
			return LNNOMATCH;
		found = i++;
		if (pos)
			pos[k] = found;
		score += 20;
		if (found == 0 || lnboundary(hay[found - 1]))
			score += 30;
		if (prev >= 0)
			score += found == prev + 1 ? 25 : -MIN(found - prev - 1, 20);
		if (k == 0 && found == 0)
			score += 40;
		prev = found;
	}
	score -= MAX(hl - n, 0) / 2;
	return score;
}

/* the query as code points (lowercased unless case-sensitive); NULL when
 * it is blank (everything matches) */
static unsigned int *
lnqueryq(int *n)
{
	const char *p;
	unsigned int c;
	int l;

	for (p = lnquery; *p && (l = lnutf8(p, &c)) && iswspace((wint_t)c); p += l);
	if (!*p) {
		*n = 0;
		return NULL;
	}
	return lncodepoints(lnquery, !lnc.case_sensitive, n);
}

static int
lnmatchcmp(const void *a, const void *b)
{
	const LnMatch *x = a, *y = b;

	if (x->score != y->score)
		return x->score > y->score ? -1 : 1;
	return x->index - y->index; /* stable: the list's order */
}

static void
lnfilter(void)
{
	unsigned int *q;
	int n, i, s, max = lnc.max_results ? lnc.max_results : INT_MAX;
	LnItem *it;

	free(lnmatches);
	lnmatches = ecalloc(lnnitems + 1, sizeof *lnmatches);
	lnnmatches = 0;
	q = lnqueryq(&n);
	for (i = 0; i < lnnitems; i++) {
		it = &lnitems[i];
		if (!q)
			s = 0;
		else if ((s = lnc.case_sensitive ? lnscore(it->lab, it->lablen, q, n, lnc.match_mode, NULL)
			: lnscore(it->hay, it->haylen, q, n, lnc.match_mode, NULL)) == LNNOMATCH)
			continue;
		lnmatches[lnnmatches].index = i;
		lnmatches[lnnmatches++].score = s;
	}
	if (q && lnc.sort)
		qsort(lnmatches, lnnmatches, sizeof *lnmatches, lnmatchcmp);
	lnnmatches = MIN(lnnmatches, max);
	free(q);
	if (!lnnmatches)
		lnsel = lnoffset = 0;
	else {
		lnsel = MIN(lnsel, lnnmatches - 1);
		lnoffset = MIN(lnoffset, lnsel);
	}
}

/* ---- text and layout -------------------------------------------------- */

/* drw draws with the launcher's fonts between these */
static void
lnfontbegin(void)
{
	lnsavedfonts = drw->fonts;
	if (lnfonts)
		drw_setfontset(drw, lnfonts);
}

static void
lnfontend(void)
{
	drw_setfontset(drw, lnsavedfonts);
}

/* font, size and weight (fontconfig takes the OpenType weight scale),
 * then dwm's fonts for the glyphs it lacks */
static void
lnloadfonts(void)
{
	char key[256], pat[256];
	const char *names[8];
	Fnt *saved = drw->fonts;
	size_t i, n = 0;

	snprintf(key, sizeof key, "%s|%g|%d", lnc.font, lnc.font_size, lnc.font_weight);
	if (lnfonts && !strcmp(key, lnfontkey))
		return;
	if (lnfonts) {
		drw_fontset_free(lnfonts);
		/* textwidth() keys its cache by fontset address, which the
		 * new set may reuse */
		memset(twcache, 0, sizeof twcache);
	}
	snprintf(pat, sizeof pat, "%s:pixelsize=%g:weight=%d", lnc.font,
		MAX(6.0, lnc.font_size), (int)FcWeightFromOpenType(MAX(100, MIN(1000, lnc.font_weight))));
	names[n++] = pat;
	for (i = 0; i < LENGTH(fonts) && n < LENGTH(names); i++)
		names[n++] = fonts[i];
	lnfonts = drw_fontset_create(drw, names, n);
	drw_setfontset(drw, saved);
	lncopy(lnfontkey, sizeof lnfontkey, key);
}

static double
lntextw(const char *s)
{
	return s && *s ? (double)drw_fontset_getwidth(drw, s) : 0.0;
}

/* width of the first n bytes of s */
static double
lntextwn(const char *s, size_t n)
{
	char buf[LNQUERYMAX + 8];

	if (!n)
		return 0.0;
	n = MIN(n, sizeof buf - 1);
	memcpy(buf, s, n);
	buf[n] = '\0';
	return lntextw(buf);
}

static double
lnresolve(double v, int pct, double total)
{
	return pct ? floor(total * v / 100.0 + 0.5) : v;
}

static int
lnshowicons(void)
{
	/* $PATH has none; dmenu lines get the fallback icon, like launcher-rs */
	return lnc.show_icons && lnmode == LnApps;
}

static double
lniconsize(void)
{
	return MIN(MAX(1.0, (double)lnc.icon_size), MAX(1.0, lncontent_h));
}

/* The cells from match `offset` on that fit from x in width. */
static int
lnbuildcells(int offset, double x, double width, double base, double gap, LnCell *out)
{
	double cx = x, w;
	int i, n = 0;

	for (i = offset; i < lnnmatches; i++) {
		w = base + lntextw(lnitems[lnmatches[i].index].label);
		if (n && cx + w > x + width)
			break;
		out[n].index = i;
		out[n].x = cx;
		out[n++].w = w;
		cx += w + gap;
		if (cx >= x + width)
			break;
	}
	return n;
}

/* Lay out the visible cells, keeping the selection in view. */
static void
lnviewport(int *offset, double x, double width, double base, double gap)
{
	double used, w;
	int first;

	lnncells = 0;
	if (!lnnmatches || width <= 1.0 || lnsel >= lnnmatches) {
		*offset = MIN(*offset, MAX(lnnmatches - 1, 0));
		return;
	}
	lnncells = lnbuildcells(*offset, x, width, base, gap, lncells);
	if (lnsel >= *offset + lnncells) {
		/* the selection is past the view: end the view with it */
		first = lnsel;
		used = base + lntextw(lnitems[lnmatches[first].index].label);
		while (first > 0) {
			w = base + lntextw(lnitems[lnmatches[first - 1].index].label) + gap;
			if (used + w > width)
				break;
			used += w;
			first--;
		}
		*offset = first;
		lnncells = lnbuildcells(*offset, x, width, base, gap, lncells);
	}
}

static void
lnrelayout(void)
{
	double width = lnw, height = lnh, pad = MAX(0.0, lnc.padding), gap = MAX(0.0, lnc.gap);
	double avail, maxin, input, base, igap, gutter, wl, wr, iconsz;
	unsigned int *q;
	int offset, len = lnnmatches, pass, more, nq, i, k, *pos;
	LnItem *it;

	lnprompt_w = lnc.prompt[0] ? lntextw(lnc.prompt) : 0.0;
	avail = MAX(1.0, width - 2.0 * pad);
	maxin = MAX(60.0, avail - lnprompt_w - (lnprompt_w > 0 ? gap : 0) - gap - 48.0);
	input = MIN(MAX(lnresolve(lnc.search_width, lnc.searchpct, width), 60.0), maxin);
	lnprompt_x = pad;
	lninput_x = pad + lnprompt_w + (lnprompt_w > 0 ? gap : 0);
	lninput_w = input;
	lnlist_x = lninput_x + input + gap;
	if (lnlist_x > width - 48.0)
		lnlist_x = MAX(width - 48.0, pad);
	lnlist_w = MAX(0.0, width - pad - lnlist_x);
	lnpad_y = MIN(MAX(0.0, lnc.padding), MAX(0.0, (height - lnlineh) / 2.0));
	lncontent_h = MAX(0.0, height - 2.0 * lnpad_y);
	iconsz = lniconsize();
	base = 2.0 * lnc.item_padding + (lnshowicons() ? iconsz + gap : 0.0);
	igap = MAX(0.0, lnc.item_gap);
	offset = len ? MIN(lnoffset, len - 1) : 0;
	if (len && lnsel < offset)
		offset = lnsel;
	gutter = len ? MAX(lntextw("<") + 8.0, 14.0) : 0.0;
	free(lncells);
	lncells = ecalloc(len + 1, sizeof *lncells);
	lnncells = 0;
	wl = wr = 0.0;
	if (len && lnlist_w > 1.0 && lnsel < len) {
		/* again when the < > hints or the offset change */
		for (pass = 0; pass < 3; pass++) {
			wl = offset > 0 ? gutter : 0.0;
			lnviewport(&offset, lnlist_x + wl, MAX(0.0, lnlist_w - wl - wr), base, igap);
			more = lnncells && lncells[lnncells - 1].index + 1 < len;
			if (fabs((offset > 0 ? gutter : 0.0) - wl) < 0.5
			&& fabs((more ? gutter : 0.0) - wr) < 0.5) {
				wr = more ? gutter : 0.0;
				break;
			}
			wr = more ? gutter : 0.0;
		}
		wl = offset > 0 ? gutter : 0.0;
	}
	lnoffset = offset;
	lnlgutter = wl;
	lnrgutter = wr;
	lnprevmore = offset > 0;
	lnnextmore = lnncells && lncells[lnncells - 1].index + 1 < len;
	/* the highlighted characters of the cells drawn */
	free(lnposat);
	lnposat = ecalloc(lnncells + 1, sizeof *lnposat);
	lnnpos = 0;
	q = lnqueryq(&nq);
	lnposn = nq;
	for (i = 0; i < lnncells; i++) {
		lnposat[i] = -1;
		if (!q)
			continue;
		it = &lnitems[lnmatches[lncells[i].index].index];
		if (lnnpos + nq > lnposcap) {
			lnposcap = MAX(2 * lnposcap, lnnpos + nq + 64);
			lnpos = erealloc(lnpos, lnposcap * sizeof *lnpos);
		}
		pos = lnpos + lnnpos;
		k = lnc.case_sensitive ? lnscore(it->lab, it->lablen, q, nq, lnc.match_mode, pos)
			: lnscore(it->hay, it->haylen, q, nq, lnc.match_mode, pos);
		if (k != LNNOMATCH) {
			lnposat[i] = lnnpos;
			lnnpos += nq;
		}
	}
	free(q);
}

/* ---- editing ---------------------------------------------------------- */

static size_t
lnprevchar(size_t at)
{
	while (at > 0 && ((unsigned char)lnquery[--at] & 0xc0) == 0x80);
	return at;
}

static size_t
lnnextchar(size_t at)
{
	size_t len = strlen(lnquery);

	if (at >= len)
		return len;
	for (at++; at < len && ((unsigned char)lnquery[at] & 0xc0) == 0x80; at++);
	return at;
}

static int
lnisword(size_t at)
{
	unsigned int c;

	lnutf8(lnquery + at, &c);
	return iswalnum((wint_t)c) || c == '_';
}

static void
lnwordmove(int dir)
{
	size_t at = lncursor, len = strlen(lnquery), p;

	if (dir < 0) {
		while (at > 0 && !lnisword(p = lnprevchar(at)))
			at = p;
		while (at > 0 && lnisword(p = lnprevchar(at)))
			at = p;
	} else {
		while (at < len && lnisword(at))
			at = lnnextchar(at);
		while (at < len && !lnisword(at))
			at = lnnextchar(at);
	}
	lncursor = at;
}

static int
lndelete(size_t start, size_t end)
{
	size_t len = strlen(lnquery);

	if (start >= end || end > len)
		return 0;
	memmove(lnquery + start, lnquery + end, len - end + 1);
	if (lncursor >= end)
		lncursor -= end - start;
	else if (lncursor > start)
		lncursor = start;
	lnsel = lnoffset = 0;
	lnfilter();
	return 1;
}

static int
lninsert(const char *s)
{
	size_t len = strlen(lnquery), n = strlen(s);

	if (!n || len + n >= sizeof lnquery)
		return 0;
	memmove(lnquery + lncursor + n, lnquery + lncursor, len - lncursor + 1);
	memcpy(lnquery + lncursor, s, n);
	lncursor += n;
	lnsel = lnoffset = 0;
	lnfilter();
	return 1;
}

static int
lnmovesel(int delta)
{
	int next;

	if (!lnnmatches)
		return 0;
	next = MAX(0, MIN(lnnmatches - 1, lnsel + delta));
	if (next == lnsel)
		return 0;
	lnsel = next;
	return 1;
}

/* Tab: apps <-> $PATH (scanned on the first use) */
static int
lntogglemode(void)
{
	LnItem *t;
	int i, n;

	if (!lntabs)
		return 0;
	if (!lnaltloaded) {
		lnscanpath();
		lnalt = ecalloc(lnnpathitems + 1, sizeof *lnalt);
		for (i = 0; i < lnnpathitems; i++) {
			lnsetitem(&lnalt[i], lnpathitems[i].label, lnpathitems[i].label, NULL);
			lnalt[i].action = LnCommand;
			lnalt[i].text = lnstrdup(lnpathitems[i].text);
		}
		lnnalt = lnnpathitems;
		lnaltloaded = 1;
		if (!lnnalt) {
			lntabs = 0;
			return 0;
		}
	}
	t = lnitems;
	lnitems = lnalt;
	lnalt = t;
	n = lnnitems;
	lnnitems = lnnalt;
	lnnalt = n;
	lnmode = lnmode == LnApps ? LnPaths : LnApps;
	lnsel = lnoffset = 0;
	lnfilter();
	return 1;
}

/* Enter or a click on the selection */
static void
lnactivate(void)
{
	LnItem *it;
	const char *p;

	if (lnnmatches && lnsel < lnnmatches) {
		it = &lnitems[lnmatches[lnsel].index];
		if (it->action == LnApp) {
			char idx[16];

			snprintf(idx, sizeof idx, "%d", it->entry);
			lnclose(LnApp, idx, NULL);
		} else
			lnclose(it->action, it->text, NULL);
		return;
	}
	for (p = lnquery; isspace((unsigned char)*p); p++);
	if (*p)
		/* nothing matches: what was typed is the command, run by the
		 * shell (an IPC client gets it printed instead) */
		lnclose(lnipcfd < 0 && !lnc.print_selection ? LnLine : LnPrint, lnquery, NULL);
}

static int
lnkeyiscmd(KeySym base, unsigned int state)
{
	unsigned int i;

	for (i = 0; i < LENGTH(keys); i++)
		if (keys[i].func == launcher && keys[i].keysym == base
		&& CLEANMASK(keys[i].mod) == CLEANMASK(state))
			return 1;
	return 0;
}

static void
lnkey(XEvent *e)
{
	XKeyEvent *ev = &e->xkey;
	char buf[64];
	KeySym ks = NoSymbol, base;
	Status status;
	unsigned int state = CLEANMASK(ev->state);
	int n, ctrl = state & ControlMask, alt = state & Mod1Mask, logo = state & Mod4Mask;
	int redraw = 0, c;

	if (XFilterEvent(e, None))
		return;
	if (xic)
		n = Xutf8LookupString(xic, ev, buf, sizeof buf - 1, &ks, &status);
	else
		n = XLookupString(ev, buf, sizeof buf - 1, &ks, NULL);
	buf[MAX(n, 0)] = '\0';
	base = XKeycodeToKeysym(dpy, (KeyCode)ev->keycode, 0);
	if (IsModifierKey(ks) || IsModifierKey(base))
		return;
	/* the binding that opened it closes it */
	if (lnkeyiscmd(base, ev->state)) {
		lnclose(LnQuit, NULL, NULL);
		return;
	}
	c = base >= XK_a && base <= XK_z ? (int)(base - XK_a + 'a') : 0;
	if (ctrl) {
		if (base == XK_Left || base == XK_KP_Left) {
			lnwordmove(-1);
			goto draw;
		} else if (base == XK_Right || base == XK_KP_Right) {
			lnwordmove(1);
			goto draw;
		}
		switch (c) {
		case 'a': lncursor = 0; goto draw;
		case 'e': lncursor = strlen(lnquery); goto draw;
		case 'b': lncursor = lnprevchar(lncursor); goto draw;
		case 'f': lncursor = lnnextchar(lncursor); goto draw;
		case 'h': redraw = lndelete(lnprevchar(lncursor), lncursor); goto out;
		case 'd': redraw = lndelete(lncursor, lnnextchar(lncursor)); goto out;
		case 'u': redraw = lndelete(0, lncursor); goto out;
		case 'k': redraw = lndelete(lncursor, strlen(lnquery)); goto out;
		case 'w': {
			size_t end = lncursor;

			lnwordmove(-1);
			redraw = lndelete(lncursor, end) || lncursor != end;
			goto out;
		}
		case 'n': case 'j': redraw = lnmovesel(1); goto out;
		case 'p': redraw = lnmovesel(-1); goto out;
		}
	}
	if (alt && (c == 'b' || c == 'f')) {
		lnwordmove(c == 'b' ? -1 : 1);
		goto draw;
	}
	switch (ks) {
	case XK_Escape:
		lnclose(LnQuit, NULL, NULL);
		return;
	case XK_Return: case XK_KP_Enter:
		lnactivate();
		return;
	case XK_BackSpace:
		redraw = lncursor > 0 && lndelete(lnprevchar(lncursor), lncursor);
		break;
	case XK_Delete: case XK_KP_Delete:
		redraw = lndelete(lncursor, lnnextchar(lncursor));
		break;
	case XK_Left: case XK_KP_Left: case XK_Up: case XK_KP_Up:
		redraw = lnmovesel(-1);
		break;
	case XK_Right: case XK_KP_Right: case XK_Down: case XK_KP_Down:
		redraw = lnmovesel(1);
		break;
	case XK_Home: case XK_KP_Home:
		/* like dmenu: at the start already, go to the first item */
		if (lncursor == 0 && lnsel != 0)
			lnsel = 0;
		else
			lncursor = 0;
		redraw = 1;
		break;
	case XK_End: case XK_KP_End:
		if (lncursor == strlen(lnquery) && lnnmatches)
			lnsel = lnnmatches - 1;
		else
			lncursor = strlen(lnquery);
		redraw = 1;
		break;
	case XK_Prior: case XK_KP_Prior:
		redraw = lnmovesel(-10);
		break;
	case XK_Next: case XK_KP_Next:
		redraw = lnmovesel(10);
		break;
	case XK_Tab: case XK_KP_Tab: case XK_ISO_Left_Tab:
		redraw = lntogglemode();
		break;
	default:
		if (!ctrl && !alt && !logo && n > 0 && (unsigned char)buf[0] >= 0x20
		&& buf[0] != 0x7f)
			redraw = lninsert(buf);
		break;
	}
out:
	if (redraw)
		lndraw();
	return;
draw:
	lndraw();
}

/* Button1 selects a cell, or runs it when it is selected; the wheel moves. */
static void
lnclick(XButtonPressedEvent *ev)
{
	int i;

	if (ev->button == Button4 || ev->button == Button5) {
		if (lnmovesel(ev->button == Button4 ? -1 : 1))
			lndraw();
		return;
	}
	if (ev->button != Button1)
		return;
	for (i = 0; i < lnncells; i++)
		if (ev->x >= lncells[i].x && ev->x < lncells[i].x + lncells[i].w) {
			if (lncells[i].index == lnsel)
				lnactivate();
			else {
				lnsel = lncells[i].index;
				lndraw();
			}
			return;
		}
}

/* ---- painting --------------------------------------------------------- */

static void
lnblend(int x, int y, LnColor c, double cov)
{
	uint32_t *p, v;
	unsigned int a, r, g, b;

	if (x < 0 || y < 0 || x >= lnw || y >= lnh || cov <= 0.0)
		return;
	a = (unsigned int)(c.a * MIN(cov, 1.0) + 0.5);
	if (!a)
		return;
	p = &lnbuf[y * lnw + x];
	v = *p;
	r = (c.r * a + ((v >> 16) & 0xff) * (255 - a)) / 255;
	g = (c.g * a + ((v >> 8) & 0xff) * (255 - a)) / 255;
	b = (c.b * a + (v & 0xff) * (255 - a)) / 255;
	*p = (r << 16) | (g << 8) | b;
}

/* coverage of the pixel centred on (px, py) by a rounded box */
static double
lncov(double px, double py, double x, double y, double w, double h, double r)
{
	double qx, qy, ox, oy, d;

	if (w <= 0 || h <= 0)
		return 0.0;
	qx = fabs(px - (x + w / 2)) - (w / 2 - r);
	qy = fabs(py - (y + h / 2)) - (h / 2 - r);
	ox = MAX(qx, 0.0);
	oy = MAX(qy, 0.0);
	d = sqrt(ox * ox + oy * oy) + MIN(MAX(qx, qy), 0.0) - r;
	return MAX(0.0, MIN(1.0, 0.5 - d));
}

/* lncov() without the square root where the pixel is fully inside: its
 * centre half a pixel in from the edges and outside the corner squares
 * (where lncov() gives exactly 1 as well) */
static double
lncovfast(double px, double py, double x, double y, double w, double h, double r)
{
	if (px >= x + 0.5 && px <= x + w - 0.5 && py >= y + 0.5 && py <= y + h - 0.5
	&& ((px >= x + r && px <= x + w - r) || (py >= y + r && py <= y + h - r)))
		return 1.0;
	return lncov(px, py, x, y, w, h, r);
}

static double
lnradius(double r, double w, double h)
{
	r = MAX(0.0, MIN(r, MIN(w, h) / 2));
	return r <= 0.5 ? 0.0 : r;
}

static void
lnfillrounded(double x, double y, double w, double h, double r, LnColor c)
{
	int px, py;

	if (w <= 0 || h <= 0 || !c.a)
		return;
	r = lnradius(r, w, h);
	for (py = (int)floor(y); py < (int)ceil(y + h); py++)
		for (px = (int)floor(x); px < (int)ceil(x + w); px++)
			lnblend(px, py, c, lncovfast(px + 0.5, py + 0.5, x, y, w, h, r));
}

/* a border of width bw inside the box (the stroke of the box inset by
 * bw / 2, like tiny-skia) */
static void
lnstrokerounded(double x, double y, double w, double h, double r, double bw, LnColor c)
{
	double pr, ro, ri, cv;
	int px, py;

	bw = MAX(0.0, bw);
	if (bw <= 0 || w <= bw || h <= bw || !c.a)
		return;
	pr = lnradius(r - bw / 2, w - bw, h - bw);
	ro = pr > 0 ? pr + bw / 2 : 0.0;
	ri = pr > 0 ? MAX(pr - bw / 2, 0.0) : 0.0;
	for (py = (int)floor(y); py < (int)ceil(y + h); py++)
		for (px = (int)floor(x); px < (int)ceil(x + w); px++) {
			cv = lncovfast(px + 0.5, py + 0.5, x, y, w, h, ro)
				- lncovfast(px + 0.5, py + 0.5, x + bw, y + bw, w - 2 * bw, h - 2 * bw, ri);
			lnblend(px, py, c, cv);
		}
}

/* not antialiased: the pixels whose centres are inside */
static void
lnfillrect(double x, double y, double w, double h, LnColor c)
{
	int px, py, x0 = (int)floor(x + 0.5), y0 = (int)floor(y + 0.5);
	int x1 = (int)floor(x + w + 0.5), y1 = (int)floor(y + h + 0.5);

	if (x1 <= x0)
		x1 = x0 + 1;
	for (py = y0; py < y1; py++)
		for (px = x0; px < x1; px++)
			lnblend(px, py, c, 1.0);
}

/* src (sw x sh, 0xAARRGGBB, straight alpha) into a size x size square,
 * aspect kept and centred: averaged when it shrinks, bilinear when it
 * grows */
static uint32_t *
lnscale(const unsigned long *src, int sw, int sh, int size)
{
	uint32_t *dst = ecalloc((size_t)size * size, sizeof *dst);
	double sc = MIN((double)size / sw, (double)size / sh), fx, fy, acc[4], wsum, wx, wy;
	int dw = MAX(1, (int)floor(sw * sc + 0.5)), dh = MAX(1, (int)floor(sh * sc + 0.5));
	int ox = (size - dw) / 2, oy = (size - dh) / 2, x, y, sx, sy, sx0, sx1, sy0, sy1, k;
	unsigned long p;
	double a;

	for (y = 0; y < dh; y++)
		for (x = 0; x < dw; x++) {
			acc[0] = acc[1] = acc[2] = acc[3] = wsum = 0;
			if (sc < 1.0) {
				sx0 = x * sw / dw;
				sx1 = MAX(sx0 + 1, (x + 1) * sw / dw);
				sy0 = y * sh / dh;
				sy1 = MAX(sy0 + 1, (y + 1) * sh / dh);
				for (sy = sy0; sy < sy1 && sy < sh; sy++)
					for (sx = sx0; sx < sx1 && sx < sw; sx++) {
						p = src[sy * sw + sx];
						a = (double)((p >> 24) & 0xff);
						acc[0] += a;
						acc[1] += ((p >> 16) & 0xff) * a;
						acc[2] += ((p >> 8) & 0xff) * a;
						acc[3] += (p & 0xff) * a;
						wsum += 1;
					}
			} else {
				fx = MAX(0.0, (x + 0.5) / sc - 0.5);
				fy = MAX(0.0, (y + 0.5) / sc - 0.5);
				sx0 = MIN((int)fx, sw - 1);
				sy0 = MIN((int)fy, sh - 1);
				for (k = 0; k < 4; k++) {
					sx = MIN(sx0 + (k & 1), sw - 1);
					sy = MIN(sy0 + (k >> 1), sh - 1);
					wx = (k & 1) ? fx - sx0 : 1 - (fx - sx0);
					wy = (k >> 1) ? fy - sy0 : 1 - (fy - sy0);
					p = src[sy * sw + sx];
					a = (double)((p >> 24) & 0xff) * wx * wy;
					acc[0] += a;
					acc[1] += ((p >> 16) & 0xff) * a;
					acc[2] += ((p >> 8) & 0xff) * a;
					acc[3] += (p & 0xff) * a;
					wsum += wx * wy;
				}
			}
			if (wsum <= 0 || acc[0] <= 0)
				continue;
			dst[(oy + y) * size + ox + x] = ((uint32_t)(acc[0] / wsum + 0.5) << 24)
				| ((uint32_t)(acc[1] / acc[0] + 0.5) << 16)
				| ((uint32_t)(acc[2] / acc[0] + 0.5) << 8)
				| (uint32_t)(acc[3] / acc[0] + 0.5);
		}
	return dst;
}

/* The icon `name` at size px, cached (also when there is none). */
static uint32_t *
lnicon(const char *name, int size)
{
	unsigned long *argb;
	char key[160];
	int i, w, h;

	if (!name || !*name)
		return NULL;
	snprintf(key, sizeof key, "%d|%s", size, lnc.icon_theme);
	if (strcmp(key, lniconkey)) {
		for (i = 0; i < lnnicons; i++) {
			free(lnicons[i].name);
			free(lnicons[i].px);
		}
		free(lnicons);
		lnicons = NULL;
		lnnicons = 0;
		lncopy(lniconkey, sizeof lniconkey, key);
	}
	for (i = 0; i < lnnicons; i++)
		if (!strcmp(lnicons[i].name, name))
			return lnicons[i].px;
	lnicons = erealloc(lnicons, (lnnicons + 1) * sizeof *lnicons);
	lnicons[lnnicons].name = lnstrdup(name);
	lnicons[lnnicons].size = size;
	lnicons[lnnicons].px = NULL;
	if ((argb = iconthemeicon(name, lnc.icon_theme, size, &w, &h))) {
		lnicons[lnnicons].px = lnscale(argb, w, h, size);
		free(argb);
	}
	return lnicons[lnnicons++].px;
}

static void
lndrawicon(const uint32_t *px, int x, int y, int size)
{
	int i, j;
	uint32_t p;

	for (j = 0; j < size; j++)
		for (i = 0; i < size; i++) {
			p = px[j * size + i];
			if (p >> 24)
				lnblend(x + i, y + j, (LnColor){ (p >> 16) & 0xff, (p >> 8) & 0xff,
					p & 0xff, 255 }, (p >> 24) / 255.0);
		}
}

/* shift and width of a channel mask of the default visual */
typedef struct {
	unsigned long mask;
	int shift, bits;
} LnChan;
static LnChan lnchans[3];
static int lnchansok;

static void
lnchaninit(void)
{
	Visual *v = DefaultVisual(dpy, screen);
	unsigned long masks[3] = { v->red_mask, v->green_mask, v->blue_mask }, m;
	int i;

	for (i = 0; i < 3; i++) {
		lnchans[i].mask = m = masks[i];
		lnchans[i].shift = lnchans[i].bits = 0;
		while (m && !(m & 1)) {
			m >>= 1;
			lnchans[i].shift++;
		}
		while (m & 1) {
			m >>= 1;
			lnchans[i].bits++;
		}
	}
	lnchansok = 1;
}

static unsigned long
lnchan(unsigned int c, const LnChan *ch)
{
	if (!ch->mask)
		return 0;
	return ((unsigned long)(ch->bits >= 8 ? c << (ch->bits - 8) : c >> (8 - ch->bits))
		<< ch->shift) & ch->mask;
}

static unsigned long
lnpixel(uint32_t rgb)
{
	if (!lnchansok)
		lnchaninit();
	return lnchan((rgb >> 16) & 0xff, &lnchans[0]) | lnchan((rgb >> 8) & 0xff, &lnchans[1])
		| lnchan(rgb & 0xff, &lnchans[2]);
}

/* lnbuf's 0x00RRGGBB words are already the image's pixels: a 32 bpp
 * x8r8g8b8 visual in the host's byte order (the usual 24-bit TrueColor) */
static int
lnnativeimage(const XImage *img)
{
	const uint32_t one = 1;
	int host = *(const unsigned char *)&one ? LSBFirst : MSBFirst;

	return img->bits_per_pixel == 32 && img->byte_order == host
		&& img->red_mask == 0xff0000 && img->green_mask == 0xff00
		&& img->blue_mask == 0xff && img->bytes_per_line == lnw * 4;
}

static XftColor *
lnxftcolor(int k)
{
	XRenderColor rc;
	LnColor c;

	if (k == CHighlight && !lnc.colset[CHighlight]) {
		if (!lnaccentok) {
			c = lnaccent;
			rc = (XRenderColor){ c.r * 257, c.g * 257, c.b * 257, 0xffff };
			lnaccentok = XftColorAllocValue(dpy, DefaultVisual(dpy, screen),
				DefaultColormap(dpy, screen), &rc, &lnaccentxft);
		}
		return lnaccentok ? &lnaccentxft : NULL;
	}
	if (!lnxftok[k]) {
		c = lnc.col[k];
		/* Render colours are premultiplied */
		rc = (XRenderColor){ (unsigned short)(c.r * c.a * 257 / 255),
			(unsigned short)(c.g * c.a * 257 / 255),
			(unsigned short)(c.b * c.a * 257 / 255), (unsigned short)(c.a * 257) };
		lnxftok[k] = XftColorAllocValue(dpy, DefaultVisual(dpy, screen),
			DefaultColormap(dpy, screen), &rc, &lnxft[k]);
	}
	return lnxftok[k] ? &lnxft[k] : NULL;
}

static void
lnfreecolors(void)
{
	int k;

	for (k = 0; k < CLast; k++)
		if (lnxftok[k]) {
			XftColorFree(dpy, DefaultVisual(dpy, screen), DefaultColormap(dpy, screen), &lnxft[k]);
			lnxftok[k] = 0;
		}
	if (lnaccentok) {
		XftColorFree(dpy, DefaultVisual(dpy, screen), DefaultColormap(dpy, screen), &lnaccentxft);
		lnaccentok = 0;
	}
}

static void
lntext(double x, int y, int h, const char *s, XftColor *fg)
{
	int ix = (int)floor(x + 0.5);

	if (s && *s && fg && ix < lnw)
		drw_text_fg(drw, ix, y, lnw - ix, h, s, fg);
}

/* the selection's outline and highlighted characters: set, or the active
 * task's colour */
static LnColor
lnselborder(void)
{
	return lnc.colset[CSelBorder] ? lnc.col[CSelBorder] : lnaccent;
}

static void
lndraw(void)
{
	double adv[LNQUERYMAX + 1], avail, x, iconsz, ch, coff, lx, w;
	size_t bnd[LNQUERYMAX + 1], vs, ve;
	int nb, i, k, y, sz, si, ei, sel, hl, cs, cp, run, l;

	char buf[LNQUERYMAX + 8], letter[8];
	unsigned int c;
	LnItem *it;
	uint32_t *icon;
	XftColor *fg, *hlc;
	const int *pos;

	if (!lnactive)
		return;
	lnfontbegin();
	lnrelayout();
	/* the part of the query that fits, keeping the cursor in it */
	for (nb = 0, vs = 0; ; ) {
		bnd[nb] = vs;
		adv[nb++] = lntextwn(lnquery, vs);
		if (!lnquery[vs] || nb > LNQUERYMAX)
			break;
		vs = lnnextchar(vs);
	}
	avail = MAX(1.0, lninput_w - 6.0);
	for (ei = 0; ei < nb && bnd[ei] != lncursor; ei++);
	if (ei == nb)
		ei = nb - 1;
	for (si = 0; si < ei && adv[ei] - adv[si] > avail; si++);
	for (k = nb - 1; k > si && adv[k] - adv[si] > avail; k--);
	k = MAX(k, ei);
	vs = bnd[si];
	ve = bnd[k];
	coff = MIN(adv[ei] - adv[si], MAX(0.0, lninput_w - 2.0));

	/* shapes */
	for (i = 0; i < lnw * lnh; i++)
		lnbuf[i] = ((uint32_t)lnc.col[CBg].r << 16) | ((uint32_t)lnc.col[CBg].g << 8)
			| lnc.col[CBg].b;
	if (lnc.colset[CInputBg] || lnc.input_border_width > 0) {
		x = MAX(lninput_x - lnc.gap * 0.5, MAX(0.0, lnc.padding));
		w = MAX(0.0, lnlist_x - lnc.gap * 0.5 - x);
		if (lnc.colset[CInputBg])
			lnfillrounded(x, lnpad_y, w, lncontent_h, lnc.input_radius, lnc.col[CInputBg]);
		if (lnc.input_border_width > 0)
			lnstrokerounded(x, lnpad_y, w, lncontent_h, lnc.input_radius,
				lnc.input_border_width, lnc.col[CInputBorder]);
	}
	ch = MIN(MAX(6.0, lnc.font_size) * 1.05, (double)lnh);
	lnfillrect(lninput_x + coff, (lnh - ch) / 2, MAX(0.5, lnc.cursor_width), ch, lnc.col[CCursor]);
	iconsz = lniconsize();
	sz = MAX(1, (int)floor(iconsz + 0.5));
	for (i = 0; i < lnncells; i++) {
		it = &lnitems[lnmatches[lncells[i].index].index];
		if (lncells[i].index == lnsel) {
			lnfillrounded(lncells[i].x, lnpad_y, lncells[i].w, lncontent_h,
				lnc.selection_radius, lnc.col[CSelBg]);
			if (lnc.selection_border_width > 0)
				lnstrokerounded(lncells[i].x, lnpad_y, lncells[i].w, lncontent_h,
					lnc.selection_radius, lnc.selection_border_width, lnselborder());
		}
		if (!lnshowicons())
			continue;
		x = lncells[i].x + lnc.item_padding;
		y = (int)floor((lnh - sz) / 2.0 + 0.5);
		if ((icon = lnicon(it->icon, sz)) || (icon = lnicon(lnc.fallback_icon, sz)))
			lndrawicon(icon, (int)floor(x + 0.5), y, sz);
		else {
			LnColor pc = lnc.col[CPlaceholder];

			pc.a = 48;
			lnfillrounded(x, (lnh - iconsz) / 2, iconsz, iconsz, lnc.icon_radius, pc);
		}
	}
	if (lnc.panel_border_width > 0)
		lnstrokerounded(0, 0, lnw, lnh, 0, lnc.panel_border_width, lnc.col[CPanelBorder]);
	if (!lnimgshared)
		for (y = 0; y < lnh; y++)
			for (i = 0; i < lnw; i++)
				XPutPixel(lnimg, i, y, lnpixel(lnbuf[y * lnw + i]));
	XPutImage(dpy, drw->drawable, drw->gc, lnimg, 0, 0, 0, 0, lnw, lnh);

	/* text */
	if (lnc.prompt[0])
		lntext(lnprompt_x, 0, lnh, lnc.prompt, lnxftcolor(CPrompt));
	if (!lnquery[0] && lnc.hasplaceholder)
		lntext(lninput_x, 0, lnh, lnc.placeholder, lnxftcolor(CPlaceholder));
	else if (ve > vs) {
		memcpy(buf, lnquery + vs, ve - vs);
		buf[ve - vs] = '\0';
		lntext(lninput_x, 0, lnh, buf, lnxftcolor(CInput));
	}
	for (i = 0; i < lnncells; i++) {
		it = &lnitems[lnmatches[lncells[i].index].index];
		sel = lncells[i].index == lnsel;
		fg = lnxftcolor(sel ? CSelFg : CFg);
		lx = lncells[i].x + lnc.item_padding;
		if (lnshowicons()) {
			if (!lnicon(it->icon, sz) && !lnicon(lnc.fallback_icon, sz) && it->label[0]) {
				/* the placeholder's letter */
				lnutf8(it->label, &c);
				l = lnpututf8((unsigned int)towupper((wint_t)c), letter);
				letter[l] = '\0';
				w = lntextw(letter);
				lntext(lx + (iconsz - w) / 2, (int)floor((lnh - iconsz) / 2),
					(int)floor(iconsz + 0.5), letter, lnxftcolor(CPlaceholder));
			}
			lx += iconsz + MAX(0.0, lnc.gap);
		}
		hlc = lnc.nohighlight ? NULL : lnxftcolor(CHighlight);
		hl = lnposat[i] >= 0 && hlc && hlc->pixel != fg->pixel;
		if (!hl) {
			lntext(lx, 0, lnh, it->label, fg);
			continue;
		}
		/* runs of plain and highlighted characters */
		pos = lnpos + lnposat[i];
		for (cs = 0, cp = 0; it->label[cs]; ) {
			int j, start = cs, ishl;

			for (j = 0, run = 0; j < lnposn; j++)
				run |= pos[j] == cp;
			while (it->label[cs]) {
				for (j = 0, ishl = 0; j < lnposn; j++)
					ishl |= pos[j] == cp;
				if (ishl != run)
					break;
				cs += lnutf8(it->label + cs, &c);
				cp++;
			}
			memcpy(buf, it->label + start, MIN((size_t)(cs - start), sizeof buf - 1));
			buf[MIN((size_t)(cs - start), sizeof buf - 1)] = '\0';
			lntext(lx + lntextwn(it->label, (size_t)start), 0, lnh, buf, run ? hlc : fg);
		}
	}
	if (lnprevmore)
		lntext(lnlist_x + (lnlgutter - lntextw("<")) / 2, 0, lnh, "<", lnxftcolor(CScroll));
	if (lnnextmore)
		lntext(lnlist_x + lnlist_w - lnrgutter + (lnrgutter - lntextw(">")) / 2, 0, lnh, ">",
			lnxftcolor(CScroll));
	XCopyArea(dpy, drw->drawable, lnwin, drw->gc, 0, 0, lnw, lnh, 0, 0);
	XSync(dpy, False);
	lnfontend();
}

/* ---- monitor and window ----------------------------------------------- */

/* The monitor of target: focused (dwm's selected monitor), pointer,
 * primary, a RandR monitor index or its connector name (an unknown name:
 * primary). */
static void
lnmonitorrect(const char *target, int *x, int *y, int *w, int *h)
{
	Monitor *m = selmon;
	char *end;
	long idx;
	int px, py, ok = 0;
#ifdef RANDR
	XRRMonitorInfo *mi;
	char *name;
	int n, i, pick = -1, ev, er;
#endif /* RANDR */

	*x = m->mx;
	*y = m->my;
	*w = m->mw;
	*h = m->mh;
	if (!strcasecmp(target, "focused"))
		return;
	if (!strcasecmp(target, "pointer") || !strcasecmp(target, "mouse")) {
		if (getrootptr(&px, &py)) {
			m = recttomon(px, py, 1, 1);
			*x = m->mx;
			*y = m->my;
			*w = m->mw;
			*h = m->mh;
			return;
		}
		target = "primary";
	}
	idx = strtol(target, &end, 10);
	if (end == target || *end || idx < 0)
		idx = -1;
#ifdef RANDR
	if (XRRQueryExtension(dpy, &ev, &er)
	&& (mi = XRRGetMonitors(dpy, root, True, &n)) && n > 0) {
		if (idx >= 0)
			pick = (int)MIN(idx, n - 1);
		else if (strcasecmp(target, "primary"))
			for (i = 0; i < n && pick < 0; i++)
				if ((name = XGetAtomName(dpy, mi[i].name))) {
					if (!strcasecmp(name, target))
						pick = i;
					XFree(name);
				}
		for (i = 0; i < n && pick < 0; i++)
			if (mi[i].primary)
				pick = i;
		if (pick < 0)
			pick = 0;
		*x = mi[pick].x;
		*y = mi[pick].y;
		*w = mi[pick].width;
		*h = mi[pick].height;
		ok = 1;
		XRRFreeMonitors(mi);
	}
#endif /* RANDR */
	if (ok)
		return;
	/* without RandR: dwm's monitors (the first one is the primary) */
	for (m = mons; m && idx > 0 && m->next; m = m->next, idx--);
	*x = m->mx;
	*y = m->my;
	*w = m->mw;
	*h = m->mh;
}

static void
lngeometry(void)
{
	int mx, my, mw, mh, usable;

	lnmonitorrect(lnc.monitor, &mx, &my, &mw, &mh);
	lnh = MAX(1, MIN(lnc.height, mh));
	usable = MAX(1, mw - 2 * lnc.margin);
	lnw = lnc.haswidth ? (int)lnresolve(lnc.width, lnc.widthpct, mw) : usable;
	lnw = MAX(1, MIN(lnw, usable));
	lnx = mx + (lnc.align == LnLeft ? lnc.margin
		: lnc.align == LnCenter ? (mw - lnw) / 2 : mw - lnw - lnc.margin);
	lny = lnc.edge == LnTop ? my + lnc.offset : my + mh - lnh - lnc.offset;
	lnw = MIN(lnw, (int)drw->w);
	lnh = MIN(lnh, (int)drw->h);
}

/* the active task's colour, or col_accent */
static LnColor
lntaskcolor(void)
{
	LnColor c = { 0xff, 0x8c, 0x00, 0xff };

	if (seltask >= 0 && seltask < ntasks && taskcolors[seltask].hex[0])
		lnparsecolor(taskcolors[seltask].hex, &c);
	else
		lnparsecolor(col_accent, &c);
	return c;
}

/* The task's colour changed (or the active task) while it is open. */
static void
lntaskcolorchanged(void)
{
	LnColor c;

	if (!lnactive)
		return;
	c = lntaskcolor();
	if (!memcmp(&c, &lnaccent, sizeof c))
		return;
	lnaccent = c;
	if (lnaccentok) {
		XftColorFree(dpy, DefaultVisual(dpy, screen), DefaultColormap(dpy, screen), &lnaccentxft);
		lnaccentok = 0;
	}
	lndraw();
}

static void
lnfreestate(void)
{
	lnfreeitems(lnitems, lnnitems);
	lnfreeitems(lnalt, lnnalt);
	lnitems = lnalt = NULL;
	lnnitems = lnnalt = 0;
	lnfreeentries();
	free(lnmatches);
	lnmatches = NULL;
	lnnmatches = 0;
	free(lncells);
	lncells = NULL;
	lnncells = 0;
	free(lnposat);
	lnposat = NULL;
	free(lnbuf);
	lnbuf = NULL;
	if (lnimg) {
		if (lnimgshared)
			lnimg->data = NULL; /* lnbuf, freed above */
		XDestroyImage(lnimg);
		lnimg = NULL;
	}
	lnimgshared = 0;
	lnfreecolors();
}

/* Open the strip with c; NULL, or why it did not open. */
static const char *
lnopen(const LnConf *c, int ipcfd)
{
	static char err[PATH_MAX + 64];
	XSetWindowAttributes wa;
	const char *r;
	int i;

	if (lnactive)
		return "the launcher is already open";
	ovclose();
	cpclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	lnc = *c;
	lnitems = lnalt = NULL;
	lnnitems = lnnalt = 0;
	if (lnc.dmenu) {
		if (lnc.items[0] && (r = lnreaditems(lnc.items, lnc.exec))) {
			lncopy(err, sizeof err, r);
			return err;
		}
	} else
		lnscanapps();
	lntabs = !lnc.dmenu;
	lnaltloaded = 0;
	lnmode = LnApps;
	lngeometry();
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200) {
		lnfreestate();
		return "could not grab the keyboard";
	}
	if (!lnwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		lnwin = XCreateWindow(dpy, root, lnx, lny, lnw, lnh, 0,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWEventMask, &wa);
		XDefineCursor(dpy, lnwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, lnwin, "dwm-launcher");
		XSetClassHint(dpy, lnwin, &(XClassHint){ "dwm-launcher", "dwm-launcher" });
	} else
		XMoveResizeWindow(dpy, lnwin, lnx, lny, lnw, lnh);
	XSetWindowBackground(dpy, lnwin, lnpixel(((uint32_t)lnc.col[CBg].r << 16)
		| ((uint32_t)lnc.col[CBg].g << 8) | lnc.col[CBg].b));
	lnbuf = ecalloc((size_t)lnw * lnh, sizeof *lnbuf);
	lnimg = XCreateImage(dpy, DefaultVisual(dpy, screen), DefaultDepth(dpy, screen),
		ZPixmap, 0, NULL, lnw, lnh, 32, 0);
	/* the image shows lnbuf as it is when the formats agree: no second
	 * buffer and no conversion pixel by pixel */
	if ((lnimgshared = lnnativeimage(lnimg)))
		lnimg->data = (char *)lnbuf;
	else
		lnimg->data = ecalloc((size_t)lnimg->bytes_per_line, lnh);
	lnloadfonts();
	lnlineh = ceil(MAX(6.0, lnc.font_size) * 1.35);
	lnaccent = lntaskcolor();
	lnquery[0] = '\0';
	lncursor = 0;
	lnsel = lnoffset = 0;
	lnfilter();
	lnipcfd = ipcfd;
	lnactive = 1;
	XMapRaised(dpy, lnwin);
	if (ANIMATE)
		compfadein(lnwin, 1);
	lndraw();
	return NULL;
}

/* ---- running the choice ----------------------------------------------- */

static char **
lnsplit(const char *s, int *n)
{
	char *copy = lnstrdup(s), *tok, *save, **v = NULL;

	*n = 0;
	for (tok = strtok_r(copy, " \t\n", &save); tok; tok = strtok_r(NULL, " \t\n", &save)) {
		v = erealloc(v, (*n + 2) * sizeof *v);
		v[(*n)++] = lnstrdup(tok);
		v[*n] = NULL;
	}
	free(copy);
	return v;
}

static void
lnfreev(char **v)
{
	char **p;

	for (p = v; p && *p; p++)
		free(*p);
	free(v);
}

/* the terminal for Terminal=true: behavior.terminal, $TERMINAL, or the
 * first known one in $PATH */
static char **
lnterminal(int *n)
{
	static const char *const known[] = {
		"x-terminal-emulator -e", "alacritty -e", "kitty", "foot",
		"wezterm start --", "urxvt -e", "st -e", "xterm -e",
	};
	const char *t = getenv("TERMINAL");
	char **v;
	size_t i;

	if (lnc.terminal[strspn(lnc.terminal, " \t")])
		return lnsplit(lnc.terminal, n);
	if (t && t[strspn(t, " \t")])
		return lnsplit(t, n);
	for (i = 0; i < LENGTH(known); i++) {
		v = lnsplit(known[i], n);
		if (*n && lninpath(v[0]))
			return v;
		lnfreev(v);
	}
	*n = 0;
	return NULL;
}

/* Is name one of the words of the space separated list (a path in it
 * matches by its last component)? */
static int
lnlisted(const char *list, const char *name)
{
	const char *p = list, *e, *b;
	size_t n;

	if (!list || !*list || !name || !*name)
		return 0;
	n = strlen(name);
	for (; *p; p = e) {
		while (isspace((unsigned char)*p))
			p++;
		for (e = p; *e && !isspace((unsigned char)*e); e++);
		for (b = e; b > p && b[-1] != '/'; b--);
		if ((size_t)(e - b) == n && !strncmp(b, name, n))
			return 1;
	}
	return 0;
}

/* The first word of a shell line or of an Exec: the program, no directory. */
static void
lncmdbase(const char *s, char *out, size_t sz)
{
	const char *b, *e;

	out[0] = '\0';
	if (!s)
		return;
	while (isspace((unsigned char)*s))
		s++;
	for (e = s; *e && !isspace((unsigned char)*e); e++);
	for (b = e; b > s && b[-1] != '/'; b--);
	if (e > b)
		snprintf(out, sz, "%.*s", (int)(e - b), b);
}

/* 1 when running the command line cmd has to open a terminal first: the
 * Terminal= field of the .desktop entry for the same program; without one
 * it is no GUI application the launcher knows, and a terminal is what a
 * command of $PATH (or a typed line) most likely wants.
 * behavior.terminal_commands and behavior.gui_commands win over both. */
static int
lnwantsterminal(const char *cmd)
{
	char base[PATH_MAX], exec[PATH_MAX];
	int i;

	lncmdbase(cmd, base, sizeof base);
	if (!base[0])
		return 0;
	if (lnlisted(lnc.termlist, base))
		return 1;
	if (lnlisted(lnc.guilist, base))
		return 0;
	for (i = 0; i < lnnentries; i++) {
		lncmdbase(lnentries[i].exec, exec, sizeof exec);
		if (!strcmp(exec, base))
			return lnentries[i].terminal;
	}
	return 1;
}

/* argv with the configuration's terminal in front (a console program):
 * argv is freed; NULL and *err when there is no terminal. */
static char **
lninterminal(char **argv, int n, const char **err)
{
	char **term, **v;
	int nt, i;

	if (!(term = lnterminal(&nt))) {
		*err = "no terminal found; set `behavior.terminal` in the config";
		return NULL;
	}
	v = ecalloc((size_t)(nt + n + 1), sizeof *v);
	for (i = 0; i < nt; i++)
		v[i] = term[i];
	for (i = 0; i < n; i++)
		v[nt + i] = argv[i];
	free(term);
	free(argv);
	return v;
}

static void
lnpush(char ***v, int *n, const char *s)
{
	*v = erealloc(*v, (*n + 2) * sizeof **v);
	(*v)[(*n)++] = lnstrdup(s);
	(*v)[*n] = NULL;
}

/* Exec of entry e with its field codes expanded (no files or URLs are
 * passed: %f %F %u %U and the deprecated codes go), in a terminal when
 * Terminal=true. NULL and *err when it cannot. */
static char **
lnbuildexec(const LnEntry *e, const char **err)
{
	static char msg[256];
	char **tok, **v = NULL, **term, *x;
	const char *a, *p;
	size_t len;
	int n = 0, nt, i, skip;

	if (!(tok = lntokenize(e->exec))) {
		snprintf(msg, sizeof msg, "invalid Exec in `%s`", e->source);
		*err = msg;
		return NULL;
	}
	for (i = 0; tok[i]; i++) {
		a = tok[i];
		if (!strcmp(a, "%i")) {
			if (e->icon) {
				lnpush(&v, &n, "--icon");
				lnpush(&v, &n, e->icon);
			}
			continue;
		}
		x = ecalloc(1, strlen(a) + strlen(e->name) + strlen(e->source) + 1);
		len = 0;
		skip = 0;
		for (p = a; *p; p++) {
			if (*p != '%') {
				x[len++] = *p;
				continue;
			}
			if (!*++p) {
				x[len++] = '%';
				break;
			}
			switch (*p) {
			case '%':
				x[len++] = '%';
				break;
			case 'f': case 'F': case 'u': case 'U': case 'd': case 'D':
			case 'n': case 'N': case 'v': case 'm': case 'x': case 'X':
				if (!len)
					skip = 1;
				break;
			case 'c':
			case 'k': {
				const char *s = *p == 'c' ? e->name : e->source;
				size_t sl = strlen(s);

				/* room for s, the rest of the token (each other
				 * byte adds at most one) and the NUL */
				x = erealloc(x, len + sl + strlen(p + 1) + 1);
				memcpy(x + len, s, sl);
				len += sl;
				break;
			}
			case 'i':
				if (e->icon) {
					lnpush(&v, &n, "--icon");
					lnpush(&v, &n, e->icon);
				}
				break;
			default:
				break; /* unknown codes are removed */
			}
		}
		x[len] = '\0';
		if (!skip)
			lnpush(&v, &n, x);
		free(x);
	}
	free(tok);
	if (!n) {
		snprintf(msg, sizeof msg, "`%s` produced no command", e->name);
		*err = msg;
		free(v);
		return NULL;
	}
	if (e->terminal) {
		if (!(term = lnterminal(&nt))) {
			*err = "no terminal found; set `behavior.terminal` in the config";
			lnfreev(v);
			return NULL;
		}
		term = erealloc(term, (nt + n + 1) * sizeof *term);
		for (i = 0; i < n; i++)
			term[nt + i] = v[i];
		term[nt + n] = NULL;
		free(v);
		v = term;
	}
	return v;
}

static void
lnreply(Str *b, const char *output, const char *err, int cancelled)
{
	sprintfs(b, "{\"success\":%s", output || (!err && !cancelled) ? "true" : "false");
	if (output) {
		sputs(b, ",\"output\":");
		sjson(b, output);
	}
	if (err) {
		sputs(b, ",\"error\":");
		sjson(b, err);
	}
	if (cancelled)
		sputs(b, ",\"cancelled\":true");
	sputs(b, "}");
}

static char lnwarnings[512];

/* Close the strip and do what was chosen: outcome LnQuit (cancelled),
 * LnPrint, LnShell, LnLine, LnCommand or LnApp (text: the entry index); err
 * closes it with an error. The IPC client that opened it gets the reply. */
static void
lnclose(int outcome, const char *text, const char *err)
{
	Str b = {0};
	char **argv = NULL, spawnerr[256];
	const char *out = NULL, *dir = NULL;
	LnEntry *e;
	struct stat st;
	int fd = lnipcfd, i, cancelled = 0;

	if (!lnactive)
		return;
	lnactive = 0;
	lnipcfd = -1;
	if (ANIMATE)
		compfadeout(lnwin);
	XUnmapWindow(dpy, lnwin);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
	spawnerr[0] = '\0';
	switch (err ? LnNone : outcome) {
	case LnQuit:
		cancelled = 1;
		break;
	case LnPrint:
		out = text;
		break;
	case LnShell:
	case LnLine:
		argv = ecalloc(4, sizeof *argv);
		argv[0] = lnstrdup(lnc.shell);
		argv[1] = lnstrdup("-c");
		argv[2] = lnstrdup(text);
		/* a line typed at Mod+d opens a terminal for a console program;
		 * a dmenu --exec line runs as it is */
		if (outcome == LnLine && lnwantsterminal(text))
			argv = lninterminal(argv, 3, &err);
		break;
	case LnCommand:
		if (lnc.print_selection)
			out = text;
		else {
			int n = 0;

			lnpush(&argv, &n, text);
			if (lnwantsterminal(text))
				argv = lninterminal(argv, n, &err);
		}
		break;
	case LnApp:
		i = atoi(text);
		if (i < 0 || i >= lnnentries) {
			err = "the selected .desktop entry no longer exists";
			break;
		}
		e = &lnentries[i];
		if (!(argv = lnbuildexec(e, &err)))
			break;
		if (lnc.print_selection) {
			out = e->name;
			lnfreev(argv);
			argv = NULL;
		} else if (e->path && !stat(e->path, &st) && S_ISDIR(st.st_mode))
			dir = e->path;
		break;
	}
	if (argv && spawnargv(argv, dir, spawnerr, sizeof spawnerr) < 0)
		err = spawnerr;
	if (fd >= 0) {
		lnreply(&b, out, err, cancelled);
		if (lnwarnings[0]) {
			b.len--; /* the closing brace */
			sputs(&b, ",\"warnings\":");
			sjson(&b, lnwarnings);
			sputs(&b, "}");
		}
		sputs(&b, "\n");
		for (i = 0; i < nipcclients && ipcclients[i].fd != fd; i++);
		if (i < nipcclients)
			ipcsend(i, b.s, b.len);
		free(b.s);
	} else if (err)
		fprintf(stderr, "dwm: launcher: %s\n", err);
	else if (out) {
		printf("%s\n", out);
		fflush(stdout);
	}
	lnwarnings[0] = '\0';
	lnfreev(argv);
	lnfreestate();
#ifdef __GLIBC__
	/* the entries and items of the scan are gone: give their pages back
	 * instead of keeping them in the heap until the next opening */
	malloc_trim(0);
#endif /* __GLIBC__ */
}

static void
lncancel(void)
{
	lnclose(LnQuit, NULL, NULL);
}

/* The IPC client that waits for the launcher is gone. */
static void
lnipcgone(int fd)
{
	if (lnactive && fd == lnipcfd) {
		lnipcfd = -1;
		lncancel();
	}
}

/* ---- entry points ----------------------------------------------------- */

/* Mod+d: open it with the defaults and the config file; close it when it
 * is open. */
void
launcher(const Arg *arg)
{
	LnConf c;
	LnFlags fl;
	const char *err;

	(void)arg;
	if (lnactive) {
		lncancel();
		return;
	}
	lnwarnings[0] = '\0';
	if ((err = lnparse(&c, &fl, NULL, 0))) {
		/* a broken config file must not leave Mod+d dead */
		fprintf(stderr, "dwm: launcher: %s; using the defaults\n", err);
		lndefaults(&c);
		lnapplytheme(&c);
	}
	if ((err = lnopen(&c, -1)))
		fprintf(stderr, "dwm: launcher: %s\n", err);
}

/* Split "a \"b c\" d" (dwm-msg quotes every argument) into argv. */
static int
lnargs(char *s, char **argv, int max)
{
	int argc = 0;
	char *d;

	while (argc < max) {
		while (isspace((unsigned char)*s))
			s++;
		if (!*s)
			break;
		argv[argc++] = d = s;
		if (*s == '"') {
			for (s++; *s && *s != '"'; s++) {
				if (*s == '\\' && s[1]) {
					s++;
					*d++ = *s == 'n' ? '\n' : *s == 't' ? '\t' : *s;
				} else
					*d++ = *s;
			}
			if (*s)
				s++;
		} else
			while (*s && !isspace((unsigned char)*s))
				*d++ = *s++;
		if (*s)
			s++;
		*d = '\0';
	}
	return argc;
}

/* IPC "launcher [flags]": the help, version or themes at once; otherwise
 * the strip opens and the reply waits for it to close (ipcdefer). */
static const char *
lnipc(char *line, Str *data)
{
	static char err[400];
	char *argv[96];
	const char *r;
	LnConf c;
	LnFlags fl;
	Str t = {0};
	size_t i;
	int argc = lnargs(line, argv, LENGTH(argv));

	if ((r = lnparse(&c, &fl, argv, argc))) {
		if (c.items[0] && lnitemsok(c.items))
			unlink(c.items);
		snprintf(err, sizeof err, "%s", r);
		return err;
	}
	if (fl.help || fl.version || fl.themes) {
		if (c.items[0] && lnitemsok(c.items))
			unlink(c.items);
		if (fl.help)
			sputs(&t, lnhelp);
		else if (fl.version)
			sputs(&t, "dwm-launcher " VERSION);
		else
			for (i = 0; i < LENGTH(lnpalettes); i++) {
				if (i)
					sputs(&t, "\n");
				sputs(&t, lnpalettes[i].name);
			}
		lnreply(data, t.s, NULL, 0);
		free(t.s);
		return NULL;
	}
	lncopy(lnwarnings, sizeof lnwarnings, fl.warnings);
	if (lnwarnings[0])
		lnwarnings[strlen(lnwarnings) - 1] = '\0';
	if ((r = lnopen(&c, ipccurfd))) {
		if (c.items[0] && lnitemsok(c.items))
			unlink(c.items);
		lnwarnings[0] = '\0';
		snprintf(err, sizeof err, "%s", r);
		return err;
	}
	return ipcdefer;
}

static void
lncleanup(void)
{
	int i;

	lncancel();
	if (lnwin)
		XDestroyWindow(dpy, lnwin);
	lnwin = None;
	if (lnfonts)
		drw_fontset_free(lnfonts);
	lnfonts = NULL;
	for (i = 0; i < lnnicons; i++) {
		free(lnicons[i].name);
		free(lnicons[i].px);
	}
	free(lnicons);
	lnicons = NULL;
	lnnicons = 0;
	lnfreeitems(lnpathitems, lnnpathitems);
	lnpathitems = NULL;
	lnnpathitems = 0;
	free(lnpathkey);
	lnpathkey = NULL;
	free(lnpos);
	lnpos = NULL;
	lnposcap = 0;
}
