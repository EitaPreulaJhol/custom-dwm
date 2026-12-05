/* See LICENSE file for copyright and license details.
 *
 * Built-in application launcher (launcher.c): the defaults config.h gives
 * it. Every field has the meaning of the launcher-rs key of the same name
 * (sections [bar], [monitor], [appearance], [style], [behavior]); the TOML
 * file and the flags of "dwm-msg launcher" override them. A NULL colour is
 * not set: it comes from the theme (or the default look), and for
 * highlight_fg and selection_border from the active task's colour. */

typedef struct {
	/* [bar] */
	const char *edge;          /* "top" or "bottom" */
	int offset;                /* distance from the edge, px */
	int height;                /* strip height, px */
	int margin;                /* outer horizontal margin, px */
	const char *width;         /* "" (monitor width - 2 margin), "600" or "80%" */
	const char *align;         /* "left", "center" or "right" */
	/* [monitor] */
	const char *monitor;       /* focused, primary, pointer, index or connector name */
	/* [appearance] */
	const char *font;          /* font family */
	double font_size;          /* px */
	int font_weight;           /* 100..900 (400 normal, 700 bold) */
	const char *prompt;
	const char *placeholder;   /* hint while the query is empty, NULL: none */
	const char *icon_theme;    /* "" = GTK theme, then Adwaita/hicolor */
	int icon_size;             /* px */
	int show_icons;
	/* [style] */
	const char *theme;         /* built-in theme name, "" = the default look */
	const char *bg, *fg, *prompt_fg, *input_fg, *cursor, *placeholder_fg;
	const char *selection_bg, *selection_fg, *scroll_fg;
	const char *highlight_fg;  /* NULL: the active task's colour; "none": off */
	const char *panel_border;
	double panel_border_width;
	const char *selection_border; /* NULL: the active task's colour */
	double selection_border_width;
	double selection_radius;
	const char *input_bg;      /* NULL: no input box background */
	const char *input_border;
	double input_border_width;
	double input_radius;
	double icon_radius;
	const char *search_width;  /* "120" or "10%" */
	double cursor_width;
	double padding;
	double gap;
	double item_gap;
	double item_padding;
	/* [behavior] */
	const char *match_mode;    /* "prefix", "substring" or "fuzzy" */
	int case_sensitive;
	int sort;
	const char *terminal;      /* "" = $TERMINAL, then a known terminal */
	const char *terminal_commands; /* space separated: run these in the terminal */
	const char *gui_commands;  /* space separated: never do */
	int print_selection;
	const char *shell;         /* for "dwm-msg launcher --dmenu --exec" */
	const char *fallback_icon;
	int max_results;           /* 0 = no limit */
} LauncherConfig;
