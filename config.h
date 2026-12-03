/* dwm deployed with the look and controls of the reference i3 setup.
 * See LICENSE file for copyright and license details. */

/* appearance */
static const unsigned int borderpx  = 0;        /* border pixel of windows (i3: border normal 5) */
static const unsigned int outlinepx = 2;        /* focused-window outline thickness (0 disables) */
static const unsigned int snap      = 0;        /* snap pixel (0 = free movement, like i3) */
static const unsigned int systraypinning = 0;   /* 0: sloppy systray follows selected monitor, >0: pin systray to monitor X */
static const unsigned int systrayonleft = 0;    /* 0: systray in the right corner, >0: systray on left of status text */
static const unsigned int systrayspacing = 2;   /* systray spacing (i3/polybar reference: 2px) */
static const int systraypinningfailfirst = 1;   /* 1: if pinning fails, display systray on the first monitor */
static const int showsystray        = 1;        /* 0 means no systray */
static const int systrayicon         = 16;       /* tray icon size (polybar tray-maxsize) */
static const int showbar            = 1;        /* 0 means no bar */
static const int topbar             = 1;        /* 0 means bottom bar */
static const int barheight          = 18;       /* bar height in pixels (polybar theme.ini) */
static const int barframe           = 2;        /* outline of the selected task, tag and taskbar entry, in px */
static const int showtitlebar       = 1;        /* 0: no per-window title bar; stacked/tabbed show one line, on the focused container only */
static const int notabstrip         = 0;        /* showtitlebar 0: 1 also drops the stacked/tabbed strip, no title line at all */
static const int titleheight        = 18;       /* per-window title bar (i3 border normal) */
static const int taskitemw          = 180;      /* fixed width of each open-app item in the bar (0: fit the title) */
static const int icongap            = 6;        /* gap after the 16px app icon when shown */
static const int gappx              = 10;       /* gaps between windows (i3: gaps inner 10, outer 0) */
static const int gappo              = 10;       /* gaps around the monitor edge (uniform with inner) */
static const int floatmaxw          = 1310;     /* i3: floating_maximum_size 1310x710 */
static const int floatmaxh          = 710;
static const char *fonts[]          = { "Sans:pixelsize=12", "Symbols Nerd Font Mono:pixelsize=12" };
static const char col_bg[]          = "#DEDEDE"; /* bar background */
static const char col_fg[]          = "#333333"; /* bar text */
static const char col_selbg[]       = "#C5C5C5"; /* focused tag/task background */
static const char col_selfg[]       = "#000000";
static const char col_emptyfg[]     = "#A8A8A8"; /* empty tag */
static const char col_occfg[]       = "#3A3A3A"; /* occupied tag */
static const char col_taskfg[]      = "#555555"; /* unfocused task */
static const char col_iconfg[]      = "#767676"; /* +N overflow chip */
static const char col_sep[]         = "#B0B0B0"; /* separator "|" */
static const char col_accent[]      = "#FF8C00"; /* orange, 1px borders and focus outline */
static const char col_urgbg[]       = "#AAAAAA";
static const char col_unfocbw[]     = "#C5C5C5"; /* unfocused window border */
static const char col_focbw[]       = "#DEDEDE"; /* focused window border */
static const char *colors[][3]      = {
	/*                          fg          bg          border    */
	[SchemeNorm]      = { col_fg,      col_bg,     col_unfocbw },
	[SchemeSel]       = { col_selfg,   col_selbg,  col_focbw   },
	[SchemeUrg]       = { col_selfg,   col_urgbg,  col_urgbg   },
	[SchemeTagEmpty]  = { col_emptyfg, col_bg,     col_unfocbw },
	[SchemeTagOcc]    = { col_occfg,   col_bg,     col_unfocbw },
	[SchemeSeparator] = { col_sep,     col_bg,     col_bg      },
	[SchemeAccent]    = { col_accent,  col_bg,     col_accent  },
	[SchemeTask]      = { col_taskfg,  col_bg,     col_unfocbw },
	[SchemeTaskSel]   = { col_selfg,   col_selbg,  col_focbw   },
	[SchemeTaskUrg]   = { col_selfg,   col_urgbg,  col_urgbg   },
	[SchemeIcon]      = { col_iconfg,  col_bg,     col_unfocbw },
	[SchemeDot]       = { col_selfg,   col_bg,     col_bg      },
};

/* tagging: i3 workspaces 1..10 */
static const char *tags[] = { "1", "2", "3", "4", "5", "6", "7", "8", "9", "10" };

/* tasks: groups of workspaces shown left of the tags, each with its own
 * tags 1..10. Created, renamed and removed at runtime (Mod+n, Mod+Shift+n,
 * Mod+Shift+Delete) and kept in ~/.dwm/tasks; this list is only used when
 * that file does not exist yet. */
static const char *deftasks[] = { "main" };

/* Shift+Button3 on a task opens a colour picker for the border of that
 * task's windows (focus outline and focused border) and the bar's frames
 * while it is active: these swatches, or any
 * #rrggbb typed in it; "default" goes back to col_accent. Kept in
 * ~/.dwm/tasks. */
static const char *taskpalette[] = {
	"#ff8c00", "#e53935", "#d81b60", "#8e24aa", "#5e35b1", "#3949ab", "#1e88e5", "#039be5",
	"#00acc1", "#00897b", "#43a047", "#7cb342", "#c0ca33", "#fdd835", "#6d4c41", "#546e7a",
};

/* application launcher (Mod+d; dwm-msg launcher [flags], see
 * dwm-msg launcher --help): launcher-rs built in. These are its defaults;
 * ~/.config/launcher-rs/config.toml (or $LAUNCHER_CONFIG) and the flags
 * override them. NULL colours come from the theme (or this look); matched
 * characters and the selection's outline take the active task's colour
 * (taskpalette above, col_accent by default) unless highlight_fg or
 * selection_border is set ("none" turns the highlight off). */
static const LauncherConfig launcherdefaults = {
	/* [bar] */
	.edge = "top", .offset = 0, .height = 18, .margin = 0,
	.width = "",                    /* "" = monitor width - 2 margin; "600" or "80%" */
	.align = "left",                /* left | center | right */
	/* [monitor]: focused | primary | pointer | RandR index | connector name */
	.monitor = "focused",
	/* [appearance] */
	.font = "Sans", .font_size = 12.0, .font_weight = 400,
	.prompt = "Run: ", .placeholder = NULL,
	.icon_theme = "",               /* "" = the GTK theme, then Adwaita/hicolor */
	.icon_size = 14, .show_icons = 1,
	/* [style] */
	.theme = "",                    /* see dwm-msg launcher --themes */
	.bg = NULL, .fg = NULL, .prompt_fg = NULL, .input_fg = NULL, .cursor = NULL,
	.placeholder_fg = NULL, .selection_bg = NULL, .selection_fg = NULL, .scroll_fg = NULL,
	.highlight_fg = NULL,           /* NULL: the task colour */
	.panel_border = NULL, .panel_border_width = 0.0,
	.selection_border = NULL,       /* NULL: the task colour */
	.selection_border_width = 1.0, .selection_radius = 0.0,
	.input_bg = NULL, .input_border = NULL, .input_border_width = 0.0, .input_radius = 0.0,
	.icon_radius = 0.0, .search_width = "120", .cursor_width = 1.5,
	.padding = 2.0, .gap = 0.0, .item_gap = 0.0, .item_padding = 10.0,
	/* [behavior] */
	.match_mode = "fuzzy",          /* prefix | substring | fuzzy */
	.case_sensitive = 0, .sort = 1,
	.terminal = "",                 /* "" = $TERMINAL, then a known terminal */
	.print_selection = 0,
	.shell = "/bin/sh",             /* dwm-msg launcher --dmenu --exec */
	.fallback_icon = "application-x-executable",
	.max_results = 0,
};

static const Rule rules[] = {
	/* xprop(1):
	 *	WM_CLASS(STRING) = instance, class
	 *	WM_NAME(STRING) = title
	 */
	/* class                   instance    title     tags mask   isfloating   monitor */
	{ "dwm-never-matches",     NULL,       NULL,     0,          0,           -1 },
	/* float only the exit confirmation dialog (xmessage -name dwm-exit) */
	{ NULL,                    "dwm-exit", NULL,     0,          1,           -1 },
	/* fixed-size keyring/GCR prompts must float from the start */
	{ "Gcr-prompter",          NULL,       NULL,     0,          1,           -1 },
	{ "Gnome-keyring-prompt",  NULL,       NULL,     0,          1,           -1 },
};

/* layout: every workspace (task x tag) has an i3 container tree */
static const int defaultlayout = SplitH; /* i3 default_orientation horizontal: SplitH, SplitV, Stacked or Tabbed */
static const int resizehints = 0;    /* 0 = exact tiling cells (consistent gaps) */
static const int lockfullscreen = 1; /* 1 will force focus on the fullscreen window */
static const int vsync = 1;          /* 1: the compositor shows each frame at the vblank (no tearing) and move/resize by mouse follow it (Present extension) */
static const int refreshrate = 120;  /* move/resize updates per second without vsync or Present */
static const int compositor = 1;     /* 1: built-in compositor (needs COMPOSITOR in config.mk); 0 leaves it to picom & co. */
static const double fadeduration = 0.25; /* seconds windows, popups, tab strips and the focus outline take to fade in when shown and out when hidden (0: no fade) */
static const double slideduration = 0.2; /* seconds a window takes to slide to where a layout change puts it (0: it jumps) */
static const char compbg[] = "#888888"; /* composited desktop colour when no wallpaper sets _XROOTPMAP_ID */
static const int unredirfullscreen = 1; /* 1: a window covering the whole screen (fullscreen game or video) bypasses the compositor: no extra copy, no added latency */
static const int ovthumbs = 1;       /* 1: the overview shows a live thumbnail of each workspace under its cell (needs the compositor) */
static const int swallowtimeout = 60; /* seconds a placeholder of a loaded layout (dwm-msg layout load) waits for its window */
static const int autobackandforth = 0; /* 1: Mod+N on the current tag goes back (i3 workspace_auto_back_and_forth) */
static const int taskbackandforth = 1; /* 1: Mod+Ctrl+N on the active task goes back to the previous task */
static const int ipcexec = 1; /* 1: allow the IPC "exec" command (dwm-msg exec) */
static const int edgesnap = 1; /* a floating window dropped with the pointer on a screen edge: half the work area, near a corner a quarter, top edge all of it (px of the edge that count; 0: off) */

/* window swallowing: a window started from one of these terminals (its
 * _NET_WM_PID descends from the terminal's) takes the terminal's place
 * until it closes; the terminal is hidden meanwhile. Class names, any case;
 * empty disables it. */
static const char *swallowterms[] = { "St", "st-256color", "Alacritty", "kitty", "XTerm",
	"UXTerm", "URxvt", "foot", "Xfce4-terminal", "Gnome-terminal", "konsole", "Lxterminal" };
static const char *noswallow[] = { "Xephyr", "Xmessage" }; /* never swallow for these */
static const int swallowfloating = 0; /* 1: floating windows (dialogs...) swallow too */

/* status blocks, left of the status text (the clock): built in
 * (blockbattery, blocknet) or the first line a command prints, refreshed
 * every interval seconds (0: only by dwm-msg block refresh NAME). A click
 * runs the block's click command with $BUTTON set (1 left, 2 middle,
 * 3 right, 4/5 wheel) and refreshes it. Empty blocks are not drawn. */
static const char blockpowerdir[] = "/sys/class/power_supply"; /* blockbattery: BAT* in here */
static const char blocknetdir[] = "/sys/class/net";             /* blocknet: interfaces */
static const char blockwireless[] = "/proc/net/wireless";       /* blocknet: link quality */
static const char *volumecmd[]  = { "dwm-volume", NULL };          /* integration/dwm-volume */
static const char *volumeclick[] = { "dwm-volume", "click", NULL };
static const char *netclick[]   = { "nm-connection-editor", NULL };
static const StatusBlock statusblocks[] = {
	/* name       built in       command     interval  click */
	{ "volume",   NULL,          volumecmd,  5,        volumeclick },
	{ "network",  blocknet,      NULL,       5,        netclick },
	{ "battery",  blockbattery,  NULL,       30,       NULL },
};


/* key definitions */
#define MODKEY Mod4Mask
#define TAGKEYS(KEY,TAG) \
	{ MODKEY,                       KEY,      view,           {.ui = 1 << TAG} }, \
	{ MODKEY|ShiftMask,             KEY,      tag,            {.ui = 1 << TAG} },
#define TASKKEYS(KEY,TASK) \
	{ MODKEY|ControlMask,           KEY,      viewtask,       {.i = TASK} }, \
	{ MODKEY|Mod1Mask|ShiftMask,    KEY,      movetotask,     {.i = TASK} },

/* helper for spawning shell commands in the pre dwm-5.0 fashion */
#define SHCMD(cmd) { .v = (const char*[]){ "/bin/sh", "-c", cmd, NULL } }

/* commands */
static const char *termcmd[]  = { "st", NULL };
static const char *filecmd[]  = { "pcmanfm", NULL };
static const char *shotcmd[]  = { "flameshot", "gui", NULL };
static const char *exitcmd[]  = { "dwm-exit", NULL };
static const char *calendarcmd[] = { "/bin/sh", "-c",
	"$HOME/.config/polybar/scripts/toggle-calendar.sh", NULL };

static const Key keys[] = {
	/* modifier                     key        function        argument */
	/* i3: $mod+Return exec st */
	{ MODKEY,                       XK_Return, spawn,          {.v = termcmd } },
	/* i3: $mod+f exec pcmanfm */
	{ MODKEY,                       XK_f,      spawn,          {.v = filecmd } },
	/* i3: $mod+Shift+s exec flameshot gui */
	{ MODKEY|ShiftMask,             XK_s,      spawn,          {.v = shotcmd } },
	/* i3: $mod+q kill */
	{ MODKEY,                       XK_q,      killclient,     {0} },
	/* i3: $mod+d exec launcher-rs (built in: launcher.c) */
	{ MODKEY,                       XK_d,      launcher,       {0} },
	/* i3: $mod+arrows focus left/down/up/right */
	{ MODKEY,                       XK_Left,   focusdir,       {.i = DirLeft } },
	{ MODKEY,                       XK_Down,   focusdir,       {.i = DirDown } },
	{ MODKEY,                       XK_Up,     focusdir,       {.i = DirUp } },
	{ MODKEY,                       XK_Right,  focusdir,       {.i = DirRight } },
	/* i3: $mod+Shift+arrows move left/down/up/right */
	{ MODKEY|ShiftMask,             XK_Left,   movedir,        {.i = DirLeft } },
	{ MODKEY|ShiftMask,             XK_Down,   movedir,        {.i = DirDown } },
	{ MODKEY|ShiftMask,             XK_Up,     movedir,        {.i = DirUp } },
	{ MODKEY|ShiftMask,             XK_Right,  movedir,        {.i = DirRight } },
	/* i3: $mod+h / $mod+v split h / split v */
	{ MODKEY,                       XK_h,      split,          {.i = SplitH } },
	{ MODKEY,                       XK_v,      split,          {.i = SplitV } },
	/* i3: focus parent / focus child ($mod+a; Mod+d is the launcher) */
	{ MODKEY,                       XK_a,      focusparent,    {0} },
	{ MODKEY|ShiftMask,             XK_a,      focuschild,     {0} },
	/* sticky: on every tag and task of the monitor (floating) */
	{ MODKEY,                       XK_p,      togglesticky,   {0} },
	/* window menu of the focused window (Alt+Space, like most desktops) */
	{ Mod1Mask,                     XK_space,  winmenu,        {.i = 0} },
	/* i3: $mod+Shift+f fullscreen toggle */
	{ MODKEY|ShiftMask,             XK_f,      togglefullscr,  {0} },
	/* i3: $mod+s / $mod+w / $mod+e layout stacking / tabbed / toggle split */
	{ MODKEY,                       XK_s,      containerlayout, {.i = Stacked } },
	{ MODKEY,                       XK_w,      containerlayout, {.i = Tabbed } },
	{ MODKEY,                       XK_e,      togglesplit,    {0} },
	/* i3: [urgent=latest] focus, on any task or tag */
	{ MODKEY,                       XK_u,      focusurgent,    {0} },
	/* i3: $mod+space floating toggle */
	{ MODKEY,                       XK_space,  togglefloating, {0} },
	/* i3: $mod+Shift+space focus mode_toggle */
	{ MODKEY|ShiftMask,             XK_space,  focusmode,      {0} },
	/* i3: $mod+r / $mod+m binding modes */
	{ MODKEY,                       XK_r,      setmode,        {.i = ModeResize } },
	{ MODKEY,                       XK_m,      setmode,        {.i = ModeMove } },
	/* i3: $mod+Shift+c reload, $mod+Shift+r restart (dwm re-execs itself,
	 * keeping tags, layouts, order and focus) */
	{ MODKEY|ShiftMask,             XK_c,      restart,        {0} },
	{ MODKEY|ShiftMask,             XK_r,      restart,        {0} },
	/* i3: $mod+Shift+e exit (confirmation dialog) */
	{ MODKEY|ShiftMask,             XK_e,      spawn,          {.v = exitcmd } },
	/* i3: $mod+1..0 and $mod+Shift+1..0 (10 tags) */
	TAGKEYS(                        XK_1,                      0)
	TAGKEYS(                        XK_2,                      1)
	TAGKEYS(                        XK_3,                      2)
	TAGKEYS(                        XK_4,                      3)
	TAGKEYS(                        XK_5,                      4)
	TAGKEYS(                        XK_6,                      5)
	TAGKEYS(                        XK_7,                      6)
	TAGKEYS(                        XK_8,                      7)
	TAGKEYS(                        XK_9,                      8)
	TAGKEYS(                        XK_0,                      9)
	/* tasks: Mod+Ctrl+1..0 view task N, Mod+Alt+Shift+1..0 move the window */
	TASKKEYS(                       XK_1,                      0)
	TASKKEYS(                       XK_2,                      1)
	TASKKEYS(                       XK_3,                      2)
	TASKKEYS(                       XK_4,                      3)
	TASKKEYS(                       XK_5,                      4)
	TASKKEYS(                       XK_6,                      5)
	TASKKEYS(                       XK_7,                      6)
	TASKKEYS(                       XK_8,                      7)
	TASKKEYS(                       XK_9,                      8)
	TASKKEYS(                       XK_0,                      9)
	/* Mod+F1..F12 move the focused window to task 1..12 */
	{ MODKEY,                       XK_F1,    movetotask,     {.i = 0} },
	{ MODKEY,                       XK_F2,    movetotask,     {.i = 1} },
	{ MODKEY,                       XK_F3,    movetotask,     {.i = 2} },
	{ MODKEY,                       XK_F4,    movetotask,     {.i = 3} },
	{ MODKEY,                       XK_F5,    movetotask,     {.i = 4} },
	{ MODKEY,                       XK_F6,    movetotask,     {.i = 5} },
	{ MODKEY,                       XK_F7,    movetotask,     {.i = 6} },
	{ MODKEY,                       XK_F8,    movetotask,     {.i = 7} },
	{ MODKEY,                       XK_F9,    movetotask,     {.i = 8} },
	{ MODKEY,                       XK_F10,   movetotask,     {.i = 9} },
	{ MODKEY,                       XK_F11,   movetotask,     {.i = 10} },
	{ MODKEY,                       XK_F12,   movetotask,     {.i = 11} },
	{ MODKEY,                       XK_Prior,  cycletask,      {.i = -1 } },
	{ MODKEY,                       XK_Next,   cycletask,      {.i = +1 } },
	{ MODKEY,                       XK_grave,  lasttask,       {0} },
	{ MODKEY,                       XK_n,      newtask,        {0} },
	/* overview of every task and its tags */
	{ MODKEY,                       XK_o,      overview,       {0} },
	{ MODKEY|ShiftMask,             XK_n,      renametask,     {.i = -1 } },
	{ MODKEY|ShiftMask,             XK_Delete, deltask,        {0} },
	/* i3: $mod+Tab workspace back_and_forth */
	{ MODKEY,                       XK_Tab,    view,           {0} },
	/* window switcher: every window, most recent first, with thumbnails */
	{ Mod1Mask,                     XK_Tab,    alttab,         {.i = +1 } },
	{ Mod1Mask|ShiftMask,           XK_Tab,    alttab,         {.i = -1 } },
	/* dwm extensions kept out of the way */
	{ MODKEY,                       XK_j,      focusstack,     {.i = +1 } },
	{ MODKEY,                       XK_k,      focusstack,     {.i = -1 } },
	{ MODKEY,                       XK_b,      togglebar,      {0} },
	{ MODKEY,                       XK_comma,  focusmon,       {.i = -1 } },
	{ MODKEY,                       XK_period, focusmon,       {.i = +1 } },
	{ MODKEY|ShiftMask,             XK_comma,  tagmon,         {.i = -1 } },
	{ MODKEY|ShiftMask,             XK_period, tagmon,         {.i = +1 } },
};

/* button definitions */
/* click can be ClkTaskCell, ClkTagBar, ClkTaskBar, ClkStatusText, ClkClientWin, or ClkRootWin
 * (a status block runs its own click command, see statusblocks) */
static const Button buttons[] = {
	/* click                event mask      button          function        argument */
	{ ClkTaskCell,          0,              Button1,        viewtask,       {0} },
	{ ClkTaskCell,          MODKEY,         Button1,        movetotask,     {0} },
	{ ClkTaskCell,          0,              Button3,        renametask,     {0} },
	{ ClkTaskCell,          ShiftMask,      Button3,        taskcolorpick,  {0} },
	{ ClkTagBar,            0,              Button1,        view,           {0} },
	{ ClkTaskBar,           0,              Button1,        taskdrag,       {0} },
	{ ClkTaskBar,           0,              Button3,        taskmenu,       {0} },
	{ ClkStatusText,        0,              Button1,        spawn,          {.v = calendarcmd } },
	{ ClkBorder,           0,              Button3,        resizemouse,    {0} },
	{ ClkBorder,           MODKEY,         Button1,        movemouse,      {0} },
	{ ClkBorder,           MODKEY,         Button3,        resizemouse,    {0} },
	{ ClkBorder,           0,              Button2,        togglefloating, {0} },
	{ ClkTab,              0,              Button1,        focustab,       {0} },
	{ ClkTab,              0,              Button3,        tabmenu,        {0} },
	{ ClkTitleBar,         0,              Button1,        titleclick,     {0} },
	{ ClkTitleBar,         0,              Button3,        winmenu,        {.i = 1} },
	{ ClkTitleBar,          MODKEY,         Button1,        movemouse,      {0} },
	{ ClkTitleBar,          0,              Button2,        togglefloating, {0} },
	{ ClkTitleBar,          MODKEY,         Button3,        resizemouse,    {0} },
	{ ClkClientWin,         MODKEY,         Button1,        movemouse,      {0} },
	{ ClkClientWin,         MODKEY,         Button2,        togglefloating, {0} },
	{ ClkClientWin,         MODKEY,         Button3,        resizemouse,    {0} },
	/* the desktop between two tiled windows: drag that gap */
	{ ClkRootWin,           0,              Button1,        gapresize,      {0} },
};
