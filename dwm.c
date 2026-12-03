/* See LICENSE file for copyright and license details.
 *
 * dynamic window manager is designed like any other X client as well. It is
 * driven through handling X events. In contrast to other X clients, a window
 * manager selects for SubstructureRedirectMask on the root window, to receive
 * events about window (dis-)appearance. Only one X connection at a time is
 * allowed to select for this event mask.
 *
 * The event handlers of dwm are organized in an array which is accessed
 * whenever a new event has been fetched. This allows event dispatching
 * in O(1) time.
 *
 * Each child of the root window is called a client, except windows which have
 * set the override_redirect flag. Clients are organized in a linked client
 * list on each monitor, the focus history is remembered through a stack list
 * on each monitor. Each client contains a bit array to indicate the tags of a
 * client.
 *
 * Keys and tagging rules are organized as arrays and defined in config.h.
 *
 * To understand everything else, start reading main().
 */
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <locale.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <sys/select.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xproto.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#ifdef XINERAMA
#include <X11/extensions/Xinerama.h>
#endif /* XINERAMA */
#ifdef PRESENT
#include <X11/extensions/Xpresent.h>
#endif /* PRESENT */
#include <X11/Xft/Xft.h>

#include "drw.h"
#include "icontheme.h"
#include "launcher.h"
#include "util.h"

/* macros */
#define BUTTONMASK              (ButtonPressMask|ButtonReleaseMask)
#define CLEANMASK(mask)         (mask & ~(numlockmask|LockMask) & (ShiftMask|ControlMask|Mod1Mask|Mod2Mask|Mod3Mask|Mod4Mask|Mod5Mask))
#define INTERSECT(x,y,w,h,m)    (MAX(0, MIN((x)+(w),(m)->wx+(m)->ww) - MAX((x),(m)->wx)) \
                               * MAX(0, MIN((y)+(h),(m)->wy+(m)->wh) - MAX((y),(m)->wy)))
/* ONVIEW: on the viewed tags of the active task, or sticky (listed in the
 * taskbar); ISVISIBLE: also not minimized, i.e. shown, tiled and focusable */
#define ONVIEW(C)               ((C)->issticky || ((cleaningup || (C)->task == seltask) \
                               && ((C)->tags & (C)->mon->tagset[(C)->mon->seltags])))
#define ISVISIBLE(C)            (ONVIEW(C) && (cleaningup || !(C)->minimized))
#define MOUSEMASK               (BUTTONMASK|PointerMotionMask)
#define VSYNCTIMEOUT            100 /* ms without a vblank before a drag stops waiting */
#define WIDTH(X)                ((X)->w)
#define HEIGHT(X)               ((X)->h)
#define TAGMASK                 ((1 << LENGTH(tags)) - 1)
#define NTAGS                   ((unsigned int)LENGTH(tags))
#define PT(T)                   ((unsigned int)seltask * NTAGS + (T)) /* per task x tag index */
#define MAXTASKS                12
#define TASKNAMELEN             64
#define TEXTW(X)                (textwidth(X) + lrpad)
#define TREE(M)                 ((M)->trees[PT(curtag(M))])
#define MAXBLOCKS               16 /* status blocks (statusblocks[] in config.h) */
#define WINNOMATCH              (-(1 << 30)) /* winscore(): no match (launcher's LNNOMATCH) */

/* restart state (see savestate()) */
#define STATEMAGIC1             0x64776d31L /* "dwm1": before tasks */
#define STATEMAGIC2             0x64776d32L /* "dwm2": with per-tag layouts */
#define STATEMAGIC              0x64776d33L /* "dwm3" */
#define TREEMAGIC               0x64777431L /* "dwt1": _DWM_TREE */
#define TREENODE                4  /* kind, children, fact, window or focused child */
#define STATEHEAD1              4  /* magic, ntags, nmons, selmon */
#define MONSTATE1               6  /* num, seltags, tagset[2], sel, showbar */
#define STATEHEAD               7  /* magic, ntags, nmons, selmon, ntasks, seltask, prevtask */
#define MONSTATE                2  /* num, showbar */
#define VIEWSTATE               4  /* per task: seltags, tagset[2], sel */
#define TAGSTATE                5  /* dwm1/dwm2 only: sellt, lt[2], mfact, nmaster */
#define CLIENTSTATE1            5  /* tags, mon, floating, cfact, order */
#define CLIENTSTATE2            6  /* ... plus task */
#define CLIENTSTATE             7  /* ... plus minimized */

/* _NET_WM_MOVERESIZE directions */
#define MOVERESIZE_SIZE_TOPLEFT      0
#define MOVERESIZE_SIZE_LEFT         7
#define MOVERESIZE_MOVE              8
#define MOVERESIZE_SIZE_KEYBOARD     9
#define MOVERESIZE_MOVE_KEYBOARD     10

#define SYSTEM_TRAY_REQUEST_DOCK    0
/* XEMBED messages */
#define XEMBED_EMBEDDED_NOTIFY      0
#define XEMBED_WINDOW_ACTIVATE      1
#define XEMBED_FOCUS_IN             4
#define XEMBED_MODALITY_ON         10
#define XEMBED_MAPPED              (1 << 0)
#define XEMBED_WINDOW_ACTIVATE      1
#define XEMBED_WINDOW_DEACTIVATE    2
#define VERSION_MAJOR               0
#define VERSION_MINOR               0
#define XEMBED_EMBEDDED_VERSION (VERSION_MAJOR << 16) | VERSION_MINOR

/* enums */
enum { CurNormal, CurResize, CurMove, CurResizeH, CurResizeV, CurLast }; /* cursor */
enum { SchemeNorm, SchemeSel, SchemeUrg, SchemeTagEmpty, SchemeTagOcc,
       SchemeSeparator, SchemeAccent, SchemeTask, SchemeTaskSel, SchemeTaskUrg,
       SchemeIcon, SchemeDot }; /* color schemes */
enum { NetSupported, NetWMName, NetWMState, NetWMCheck,
       NetSystemTray, NetSystemTrayOP, NetSystemTrayOrientation, NetSystemTrayOrientationHorz,
       NetWMFullscreen, NetActiveWindow, NetWMWindowType,
       NetWMWindowTypeDialog, NetClientList, NetDwmTab, NetWmIcon,
       NetWMDesktop, NetCurrentDesktop, NetNumberOfDesktops, NetDesktopNames,
       NetCloseWindow, NetWMMoveResize, NetFrameExtents, NetRequestFrameExtents,
       NetWMStateDemandsAttention, NetWMWindowTypeUtility, NetWMWindowTypeSplash,
       NetWMWindowTypeToolbar, NetWMWindowTypeNotification, NetWMStateHidden,
       NetWMStateSticky, NetWMWindowTypeDock, NetWMStrut, NetWMStrutPartial,
       NetWMPid, NetLast }; /* EWMH atoms */
enum { DwmClientState, DwmState, DwmTree, MotifWMHints, DwmSwallowed, DwmLast }; /* non-EWMH atoms */
enum { Manager, Xembed, XembedInfo, XLast }; /* Xembed atoms */
enum { WMProtocols, WMDelete, WMState, WMTakeFocus, WMChangeState, WMLast }; /* default atoms */
enum { ClkTaskCell, ClkTagBar, ClkTaskBar, ClkStatusText, ClkStatusBlock, ClkClientWin, ClkBorder, ClkTitleBar, ClkTab, ClkRootWin, ClkLast }; /* clicks */
enum { ModeNormal, ModeResize, ModeMove }; /* binding modes */
enum { DirLeft, DirDown, DirUp, DirRight }; /* directions */
enum { SplitH, SplitV, Stacked, Tabbed }; /* container layouts */
enum { RLeft = 1, RRight = 2, RTop = 4, RBottom = 8 }; /* resize anchors */

typedef union {
	int i;
	unsigned int ui;
	float f;
	const void *v;
} Arg;

typedef struct {
	unsigned int click;
	unsigned int mask;
	unsigned int button;
	void (*func)(const Arg *arg);
	const Arg arg;
} Button;

typedef struct Monitor Monitor;
typedef struct Client Client;
struct Client {
	char name[256];
	char class[128];
	char instance[128];
	float mina, maxa;
	int x, y, w, h;
	int oldx, oldy, oldw, oldh;
	int natx, naty, natw, nath; /* geometry requested when mapped */
	int basew, baseh, incw, inch, maxw, maxh, minw, minh, hintsvalid;
	int bw, oldbw;
	long savedstate[CLIENTSTATE]; /* last _DWM_CLIENT_STATE written */
	int statevalid;
	unsigned int tags;
	int task; /* index in tasknames */
	int minimized; /* hidden from its tags until restored (taskbar) */
	int isfixed, isfloating, isurgent, neverfocus, oldstate, isfullscreen;
	int issticky; /* floating, shown on every tag and task of its monitor */
	/* dropped on a screen edge (edge snapping): the floating geometry
	 * it had before, given back when it is dragged away */
	int snapped, snapx, snapy, snapw, snaph;
	pid_t pid; /* _NET_WM_PID, 0 when unknown */
	Client *swallowing; /* the terminal hidden while this window takes its place */
	int mapped; /* frame currently mapped by showhide() */
	int intab; /* tiled in a stacked/tabbed container: no own title bar */
	int tabhidden; /* tiled behind another tab of such a container */
	int notitle; /* _MOTIF_WM_HINTS: no decorations (client-side ones) */
	int th; /* title bar height currently applied (0 = none) */
	int titlemapped;
	long extents[4]; /* last _NET_FRAME_EXTENTS published */
	int argb; /* 32-bit client: the frame uses its visual */
	Colormap cmap; /* frame colormap for argb clients */
	uint32_t *icon; /* 16x16 premultiplied ARGB, NULL = no icon */
	/* taskbar cache: title truncated to taskcap px and the item width
	 * without the focus frame; taskcap < 0 = invalid */
	int taskcap, taskw;
	char tasktitle[320];
	Client *next;
	Client *snext;
	Monitor *mon;
	Window win;
	Window frame;
	Window title;
};

typedef struct {
	unsigned int mod;
	KeySym keysym;
	void (*func)(const Arg *);
	const Arg arg;
} Key;

/* i3 container tree: one per workspace (monitor x task x tag). Containers
 * split their area (SplitH/SplitV) or show one child below a strip of titles
 * (Stacked/Tabbed); leaves hold the tiled clients. Floating clients are not
 * in the tree. */
typedef struct Node Node;
struct Node {
	Node *parent, *first, *next; /* children in order */
	Node *focus;     /* child on the focus path (last focused) */
	int leaf;
	Client *c;       /* leaf: the client (NULL until bound after a restart) */
	Window win;      /* leaf: the client window */
	int layout;      /* container: SplitH, SplitV, Stacked or Tabbed */
	int lastsplit;   /* split layout that "layout toggle split" goes back to */
	float fact;      /* share of the parent's split */
	int present;     /* holds a shown tiled client (treepresent()) */
	int x, y, w, h;  /* area of the last layout */
	Window deco;     /* title strip of a Stacked/Tabbed container */
	int decomapped, decoh;
	int decox, decoy, decow; /* where the strip is */
	int decoclipped;       /* showtitlebar 0: strip cut down to decorects */
	XRectangle *decorects; /* the focused tab and the inactive tabs' icons */
	int ndecorects;
	unsigned int decogen;
	/* placeholder of a loaded layout (layouts.c): a leaf without client
	 * or window that the first window of this class and instance takes */
	char *swclass, *swinstance;
	double swexpire; /* time(NULL) after which it goes */
};

/* what a monitor shows inside one task, saved while another task is active */
typedef struct {
	unsigned int tagset[2];
	unsigned int seltags;
	Window sel;
} TaskView;

struct Monitor {
	Node **trees;          /* container tree per task x tag (PT()) */
	Node *stripnode;       /* showtitlebar 0: the one container showing a strip */
	unsigned int decogen;  /* layout pass, to unmap strips not shown */
	int num;
	int by;               /* bar geometry */
	int mx, my, mw, mh;   /* screen size */
	int wx, wy, ww, wh;   /* window area  */
	unsigned int seltags;
	TaskView taskview[MAXTASKS]; /* per task; the active one lives in tagset/seltags/sel */
	unsigned int tagset[2];
	int showbar;
	int topbar;
	Client *clients;
	Client *sel;
	Client *stack;
	Monitor *next;
	Window barwin;
	/* bar hit-testing caches, filled by drawbar() */
	int taskcellx[MAXTASKS + 1];
	int tagx[33];
	int statusx;
	int barw;
	int barwx, barwy, barww; /* barwin geometry last set by resizebarwin() */
	int taskn;
	int bardirty;          /* drawbarlater(): redraw before waiting */
	int blockx[MAXBLOCKS + 1]; /* status blocks drawn, left edges (status.c) */
	int blockidx[MAXBLOCKS]; /* ... and which block each one is */
	int blockn;
	int *taskx;            /* listcap entries */
	Client **taskclients;
	int listcap;
};

typedef struct {
	const char *class;
	const char *instance;
	const char *title;
	unsigned int tags;
	int isfloating;
	int monitor;
} Rule;

typedef struct {
	Window win;
	Client *icons;
} Systray;

/* a status block (statusblocks[] in config.h, status.c) */
typedef struct {
	const char *name;                     /* for dwm-msg block refresh */
	void (*func)(char *out, size_t size); /* built in, or NULL */
	const char *const *cmd;               /* else the first line this prints */
	int interval;                         /* seconds between refreshes, 0: on demand */
	const char *const *click;             /* run on a click, $BUTTON set; NULL: none */
} StatusBlock;

/* function declarations */
static void applyrules(Client *c);
static int applysizehints(Client *c, int *x, int *y, int *w, int *h, int interact);
static void arrange(Monitor *m);
static void arrangemon(Monitor *m);
static void attach(Client *c);
static void attachstack(Client *c);
static void buttonpress(XEvent *e);
static void centerclient(Client *c);
static void checkotherwm(void);
static void cleanup(void);
static void cleanupmon(Monitor *mon);
static void clientmessage(XEvent *e);
static void configure(Client *c);
static void configurenotify(XEvent *e);
static void configurerequest(XEvent *e);
static Monitor *createmon(void);
static unsigned int curtag(Monitor *m);
static void destroynotify(XEvent *e);
static void detach(Client *c);
static void detachstack(Client *c);
static Monitor *dirtomon(int dir);
static void drawbar(Monitor *m);
static void drawbars(void);
static void drawbarlater(Monitor *m);
static void drawbarsdirty(void);
static int drawmode(int x);
static int drawseparator(int x);
static int drawtag(Monitor *m, unsigned int i, int x, unsigned int occ, unsigned int urg);
static void drawclienttitles(Client *c);
static void drawtitle(Client *c, int focused);
static void drawtask(Monitor *m, Client *c, int *x, int cap, int fixw);
static void drawtasks(Monitor *m, int x, int right);
static void expose(XEvent *e);
static void focus(Client *c);
static void focusdir(const Arg *arg);
static void focusin(XEvent *e);
static void focusmode(const Arg *arg);
static void focusmon(const Arg *arg);
static void focusstack(const Arg *arg);
static void floatnatural(Client *c);
static void focustab(const Arg *arg);
static void taskdrag(const Arg *arg);
static Atom getatomprop(Client *c, Atom prop);
static int getrootptr(int *x, int *y);
static long getstate(Window w);
static unsigned int getsystraywidth();
static int gettextprop(Window w, Atom atom, char *text, unsigned int size);
static void grabbuttons(Client *c, int focused);
static void grabkeys(void);
static void keypress(XEvent *e);
static void killclient(const Arg *arg);
static void closeclient(Client *c);
static void manage(Window w, XWindowAttributes *wa, int adopt);
static void mappingnotify(XEvent *e);
static void maprequest(XEvent *e);
static int modekey(XEvent *e, KeySym keysym);
static void motionnotify(XEvent *e);
static void movedir(const Arg *arg);
static void movemouse(const Arg *arg);
static void dragmove(Client *c);
static Bool dragpred(Display *d, XEvent *ev, XPointer arg);
static void dragresize(Client *c, int anchor);
static void swapclients(Monitor *m, Client *a, Client *b);
static Client *nexttiled(Client *c);
static int outlineadd(XRectangle *rects, int n, int max, int x, int y, int w, int h);
static void outlinecreate(void);
static void outlinehide(void);
static int outlinerects(XRectangle *rects, int max, int width, int height,
	int containerw, const XRectangle *tab, int t);
static void outlineshape(int width, int height, int containerw, const XRectangle *tab);
static void outlineupdate(void);
static void place(Client *c, int x, int y, int w, int h);
static void grabmodekeys(int grab);
static void propertynotify(XEvent *e);
static void quit(const Arg *arg);
static void restart(const Arg *arg);
static void savestate(void);
static void loadstate(void);
static int readclientstate(Window w, long *st);
static Monitor *recttomon(int x, int y, int w, int h);
static void removesystrayicon(Client *i);
static void resize(Client *c, int x, int y, int w, int h, int interact);
static void resizebarwin(Monitor *m);
static void resizeclient(Client *c, int x, int y, int w, int h);
static void resizemouse(const Arg *arg);
static void resizerequest(XEvent *e);
static void restack(Monitor *m);
static void run(void);
static void scan(void);
static int sendevent(Window w, Atom proto, int m, long d0, long d1, long d2, long d3, long d4);
static void sendmon(Client *c, Monitor *m);
static void setclientstate(Client *c, long state);
static int taskwidth(Client *c, int cap);
static int textwidth(const char *s);
static void setfocus(Client *c);
static void setfullscreen(Client *c, int fullscreen);
static void setminimized(Client *c, int minimized);
static void setmode(const Arg *arg);
static void setup(void);
static void seturgent(Client *c, int urg);
static void showhide(Client *c);
static void spawn(const Arg *arg);
static Monitor *systraytomon(Monitor *m);
static void tag(const Arg *arg);
static void tagmon(const Arg *arg);
static void togglebar(const Arg *arg);
static void titleclick(const Arg *arg);
static void togglefullscr(const Arg *arg);
static void togglefloating(const Arg *arg);
static void togglesplit(const Arg *arg);
/* i3 container tree */
static void containerlayout(const Arg *arg);
static void decoclip(Node *n, int k, Node *vis);
static void drawdeco(Node *n);
static Node *stripowner(Monitor *m);
static void focusurgent(const Arg *arg);
static Node *leafof(Node *n, Client *c);
static Node *nodenew(int leaf);
static void nodefree(Node *n);
static void split(const Arg *arg);
static void treefocus(Client *c);
static void treeforget(Client *c);
static void treeprepare(Monitor *m);
static void treemove(Client *c, int dir);
static void treeswap(Monitor *m, Client *a, Client *b);
static Node *wintodeco(Window w, Monitor **mp);
static void loadtrees(void);
static int savetrees(void);
static void focusclient(Client *c);
static void overview(const Arg *arg);
static void ovclick(XButtonPressedEvent *ev);
static void ovclose(void);
static void ovdraw(void);
static void ovdrawthumbs(void);
static void ovkey(XEvent *e);
static void ovfilter(void);
/* IPC (ipc.c) */
static int ipcfds(fd_set *fds, int maxfd);
static void ipchandle(fd_set *fds);
static void ipcsetup(void);
static void ipccleanup(void);
static void ipcstatechanged(int treechanged);
static void ipcwindowevent(Client *c, const char *change);
static int compignore(XErrorEvent *ee);
static void compinit(void);
static void compcleanup(void);
static int compwants(XEvent *ev);
static int compdragevent(XEvent *ev, int keep);
static int compevent(XEvent *ev);
static void compfadein(Window w, int resume);
static void compslide(Window w, int x, int y, int ow, int oh, int animate);
static void compfadeout(Window w);
static int comptimeout(void);
static void comppaint(void);
static void compifevent(XEvent *ev, Bool (*pred)(Display *, XEvent *, XPointer));
static int compthumb(Window dst, Window w, int x, int y, int tw, int th);
static void compthumbdesk(Window dst, int sx, int sy, int sw, int sh, int x, int y, int w, int h);
static void compthumbclip(Window dst, int x, int y, int w, int h);
static const char *layoutname(int l);
static int taskarg(const char *s);
static void alttab(const Arg *arg);
static void applydynrules(Client *c, const char *class, const char *instance);
static void layoutclaim(Client *c);
static int placeholderlive(Node *n);
static void rulesload(void);
static const char *layoutsave(const char *name);
static const char *layoutload(const char *name);
static const char *layoutdelete(const char *name);
static const char *ruleadd(char *spec);
static const char *ruledel(const char *which);
static Node *decochild(Node *n, int x, int y);
static void decoshow(Monitor *m, Node *n, int x, int y, int w, int h);
static Node *nodefocusleaf(Node *n);
static Node *nodeneighbour(Node *n, int dir, int wrap);
static Node *nodewalk(Node *n);
static void treelayout(Monitor *m, Node *n, int x, int y, int w, int h);
static void freeicon(Client *c);
static void unfocus(Client *c, int setfocus);
static void unmanage(Client *c, int destroyed);
static void truncatechars(const char *src, char *dst, size_t dstsz, int maxchars);
static void truncatepx(const char *src, char *dst, size_t dstsz, int maxpx);
static void unmapnotify(XEvent *e);
static void updatebarpos(Monitor *m);
static void updatebars(void);
static void updateclass(Client *c);
static void updateicon(Client *c);
static void updateclientlist(void);
static int updategeom(void);
static void updatenumlockmask(void);
static void updatesizehints(Client *c);
static void updatestatus(void);
static void updatesystray(void);
static void updatesystrayicongeom(Client *i, int w, int h);
static void updatesystrayiconstate(Client *i, XPropertyEvent *ev);
static int updatetitle(Client *c);
static void updatewindowtype(Client *c);
static void updatewmhints(Client *c);
static void view(const Arg *arg);
static int vsyncdefer(Client *c, Time t);
static int vsyncdone(XEvent *ev);
static void vsyncinit(void);
static void vsyncreset(void);
static Client *wintoclient(Window w);
static Monitor *wintomon(Window w);
static Client *wintosystrayicon(Window w);
static int xerror(Display *d, XErrorEvent *ee);
static int xerrordummy(Display *d, XErrorEvent *ee);
static int xerrorstart(Display *d, XErrorEvent *ee);
/* tasks: groups of workspaces, each with its own tags 1..10 */
static void cycletask(const Arg *arg);
static void deltask(const Arg *arg);
static int drawtaskcell(Monitor *m, int i, int x, const unsigned int *occ);
static void initpertag(Monitor *m, unsigned int idx);
static void lasttask(const Arg *arg);
static void loadtasks(void);
static void movetotask(const Arg *arg);
static void newtask(const Arg *arg);
static void promptend(int commit);
static void promptkey(XEvent *e);
static void renametask(const Arg *arg);
static void taskcolorpick(const Arg *arg);
static void launcher(const Arg *arg);
static void lnkey(XEvent *e);
static void lnclick(XButtonPressedEvent *ev);
static void lndraw(void);
static void lncancel(void);
static void lncleanup(void);
static void lntaskcolorchanged(void);
static int spawnargv(char **argv, const char *dir, char *err, size_t errsz);
static void cpclick(XButtonPressedEvent *ev);
static void cpclose(void);
static void cpdraw(void);
static void cpkey(XEvent *e);
static void savetasks(void);
static void switchtask(int t);
static void taskinsert(int pos);
static void taskremove(int pos);
static void updatedesktops(void);
static void viewtask(const Arg *arg);
/* resize tiled windows with the mouse, the gaps between them too */
static void gapresize(const Arg *arg);
static void treedrag(Client *c, Node **pair);
static int treeedge(Node *n, int split, int fwd, Node **pair);
static int treegapat(Node *n, int x, int y, Node **pair);
/* i3 focus parent / focus child */
static void focusparent(const Arg *arg);
static void focuschild(const Arg *arg);
static Node *selcont(void);
static void contsend(Node *n, int task, unsigned int tagmask);
/* sticky windows */
static void togglesticky(const Arg *arg);
static void setsticky(Client *c, int sticky);
/* docks and their struts (_NET_WM_STRUT_PARTIAL) */
static int isdock(Window w);
static void dockadd(Window w);
static int dockremove(Window w);
static void dockstrut(Window w);
static void applystruts(Monitor *m);
/* floating windows dropped on a screen edge */
static int snaptarget(Client *c, int px, int py, int *x, int *y, int *w, int *h);
static void snapshow(int x, int y, int w, int h);
static void snaphide(void);
/* a terminal swallowed by the window it started */
static Client *swallowterm(Client *c);
static void swallow(Client *t, Client *c);
static void unswallow(Client *c);
static Client *wintoswallowed(Window w, Client **by);
static void swallowgone(Client *c, int destroyed);
static void swallowrestore(void);
static pid_t winpid(Window w);
static Client *mnclient(void);
static void taskmenu(const Arg *arg);
static void tabmenu(const Arg *arg);
/* window menu (menu.c) */
static void winmenu(const Arg *arg);
static void mnclick(XButtonPressedEvent *ev);
static void mnmotion(XMotionEvent *ev);
static void mnclose(void);
static void mndraw(void);
static void mnkey(XEvent *e);
/* searching windows (search.c) */
static int winscore(Client *c, const char *q);
static int querykey(XKeyEvent *ev, char *q, size_t size);
/* status blocks (status.c) */
static int blockfds(fd_set *fds, int maxfd);
static void blockhandle(fd_set *fds);
static int blocktimeout(void);
static int drawblocks(Monitor *m, int right);
static void blockclicked(int i, unsigned int button);
static void blockbattery(char *out, size_t size);
static void blocknet(char *out, size_t size);
static const char *blockrefresh(const char *name);
static void blocksetup(void);
static void blockcleanup(void);
static int spawnpipe(char *const argv[], const char *button, int *fd);

/* variables */
static Systray *systray = NULL;
static const char broken[] = "broken";
static char stext[256];
static int screen;
static int sw, sh;           /* X display screen geometry width, height */
static int bh;               /* bar height */
static int lrpad;            /* sum of left and right padding for text */
static int (*xerrorxlib)(Display *, XErrorEvent *);
static unsigned int numlockmask = 0;
static void (*handler[LASTEvent]) (XEvent *) = {
	[ButtonPress] = buttonpress,
	[ClientMessage] = clientmessage,
	[ConfigureRequest] = configurerequest,
	[ConfigureNotify] = configurenotify,
	[DestroyNotify] = destroynotify,
	[Expose] = expose,
	[FocusIn] = focusin,
	[KeyPress] = keypress,
	[MappingNotify] = mappingnotify,
	[MapRequest] = maprequest,
	[MotionNotify] = motionnotify,
	[PropertyNotify] = propertynotify,
	[ResizeRequest] = resizerequest,
	[UnmapNotify] = unmapnotify
};
static Atom wmatom[WMLast], netatom[NetLast], xatom[XLast], dwmatom[DwmLast];
static int running = 1;
static int restartwm;      /* re-exec after cleanup() */
static int cleaningup;     /* cleanup() runs: keep the saved state */
static int compon;         /* the built-in compositor runs (comp.c) */
static int stateready;     /* scan() finished: state may be saved */
static int mousedrag;      /* a mouse move/resize loop runs: no animation */
static int layoutpass;     /* arrange() runs: frames it moves slide */
static int thumbsdirty;    /* a window's image changed: redraw thumbnails */
static int viewswitch;     /* focus() after a tag switch: sticky windows last */
/* the compositor animates what dwm shows and hides (not while adopting
 * windows, cleaning up or following the pointer) */
#define ANIMATE                 (compon && stateready && !cleaningup && !mousedrag)
static char (*tasknames)[TASKNAMELEN];
static int ntasks = 0, seltask = 0, prevtask = 0;
static int renaming = -1;  /* task whose label is being edited in the bar */
/* taskbar entry being dragged: the bar cell under the pointer (ClkTaskCell
 * or ClkTagBar, index dropidx) on dropmon is framed */
static Monitor *dropmon;
static int dropclick = -1, dropidx;
/* per-task window border colour: the focus outline and the focused frame's
 * border of that task's windows; hex "" = the default (SchemeAccent) */
typedef struct {
	char hex[8];   /* "#rrggbb" or "" */
	Clr clr;
	int alloc;     /* clr allocated from hex */
} TaskColor;
static TaskColor taskcolors[MAXTASKS];
static char promptbuf[TASKNAMELEN];
static XIM xim;
static XIC xic;
static int sigpipe[2] = { -1, -1 };
static volatile sig_atomic_t pendingsig;
static int loadedselmon = -1;
static Window loadedsel[32]; /* focused client per monitor, from _DWM_STATE */
static int wmmode = ModeNormal;
static Cur *cursor[CurLast];
static Clr **scheme;
static Display *dpy;
static Drw *drw;
static Monitor *mons, *selmon;
static Window root, wmcheckwin;
/* focus outline: shaped, input-transparent window above the focused frame */
static Window outlinewin = None;
static int outlinemapped;
static int outlinex, outliney, outlinew, outlineh;
static int outlinetabvalid;
static XRectangle outlinetab;
/* task overview (overview()) */
static Window ovwin;
/* application launcher (launcher.c) */
static int lnactive;
static Window lnwin;
/* vblank pacing of interactive move/resize (Present extension) */
static int presentop = -1;      /* Present major opcode, -1: throttle instead */
static Window vsyncwin = None;  /* unmapped 1x1 window: its position picks the CRTC */
#ifdef PRESENT
static int vsyncx = -1, vsyncy = -1;
static unsigned int vsyncserial;
#endif /* PRESENT */
static int vsyncarmed;
static Time vsynclast;
static int ovactive, ovtask, ovtag, ovx, ovy, ovw, ovh;
static int ovlw, ovcw, ovicons; /* label column, cell width, icons per cell */
static int ovthh;               /* thumbnail height under each cell, 0: none */
static double ovthumbsdrawn;    /* nowms() of the last thumbnail redraw */
static char ovquery[64];        /* overview search, "" when not searching */
static Client **ovmatch;        /* the windows matching it, best first */
static int ovmatchn, ovmatchcap, ovmsel;
/* task colour picker (taskcolorpick()) */
static Window cpwin;
static int cpactive, cptask, cpsel, cpx, cpy, cpw, cph;
static char cpbuf[7];  /* hex digits typed */
static Clr *cppal;     /* taskpalette[], allocated on first use */
static unsigned long outlinepixel; /* current background of outlinewin */
/* focus parent: the container that has the focus instead of selmon->sel,
 * NULL when the window itself has it (see selcont()) */
static Node *selnode;
/* docks (panels with struts): not managed, their struts shrink the work area */
typedef struct {
	Window win;
	long strut[12]; /* _NET_WM_STRUT_PARTIAL: left right top bottom, then ranges */
} Dock;
static Dock *docks;
static int ndocks;
/* edge snapping: preview of where a dragged floating window would go */
static Window snapwin;
static int snapmapped;
/* window menu (menu.c) */
static int mnactive;
static Window mnwin;

/* configuration, allows nested code to access above variables */
#include "config.h"

/* compile-time check if all tags fit into an unsigned int bit array. */
struct NumTags { char limitexceeded[LENGTH(tags) > 31 ? -1 : 1]; };

/* function implementations */

/* Title bar height for c if it is (not) floating: none when they are off
 * (showtitlebar), when fullscreen, when the client draws its own
 * decorations, or when it is tiled in a stacked/tabbed container, whose
 * title strip shows it instead. */
static int
titlehfor(Client *c, int floating)
{
	if (!showtitlebar || c->isfullscreen || c->notitle || (!floating && c->intab))
		return 0;
	return titleheight;
}

static int
titleh(Client *c)
{
	return titlehfor(c, c->isfloating);
}

/* Room in m's taskbar/tab caches for every client on m (plus the end
 * marker of taskx). There is no fixed limit on the number of windows. */
static void
ensuremoncap(Monitor *m)
{
	Client *c;
	int n = 1;

	for (c = m->clients; c; c = c->next)
		n++;
	if (n <= m->listcap)
		return;
	n = MAX(n, 2 * m->listcap);
	n = MAX(n, 32);
	m->taskx = erealloc(m->taskx, n * sizeof *m->taskx);
	m->taskclients = erealloc(m->taskclients, n * sizeof *m->taskclients);
	m->listcap = n;
}

/* A scheme pixel for c's frame: opaque alpha on a 32-bit (argb) frame. */
static unsigned long
framepixel(Client *c, unsigned long pixel)
{
	return c->argb ? pixel | 0xff000000UL : pixel;
}

/* "#rrggbb" (the '#' optional) into out as "#rrggbb" in lower case. */
static int
parsecolor(const char *s, char out[8])
{
	int i;

	if (*s == '#')
		s++;
	for (i = 0; i < 6; i++)
		if (!isxdigit((unsigned char)s[i]))
			return 0;
	if (s[6])
		return 0;
	out[0] = '#';
	for (i = 0; i < 6; i++)
		out[i + 1] = (char)tolower((unsigned char)s[i]);
	out[7] = '\0';
	return 1;
}

/* Pixel of task t's border colour, or def when it has none. */
static unsigned long
taskpixel(int t, unsigned long def)
{
	TaskColor *tc;

	if (t < 0 || t >= ntasks || !taskcolors[t].hex[0])
		return def;
	tc = &taskcolors[t];
	if (!tc->alloc) {
		if (!XftColorAllocName(dpy, DefaultVisual(dpy, screen),
			DefaultColormap(dpy, screen), tc->hex, &tc->clr))
			return def;
		tc->alloc = 1;
	}
	return tc->clr.pixel;
}

static void
taskcolorfree(int t)
{
	if (taskcolors[t].alloc)
		drw_clr_free(drw, &taskcolors[t].clr);
	memset(&taskcolors[t], 0, sizeof taskcolors[t]);
}

/* The accent scheme with task t's colour as foreground: the frames of the
 * bar's active task, tag and taskbar entry. Only drw_rect() uses it. */
static void
setaccent(int t)
{
	static Clr scm[3];

	memcpy(scm, scheme[SchemeAccent], sizeof scm);
	scm[ColFg].pixel = taskpixel(t, scm[ColFg].pixel);
	drw_setscheme(drw, scm);
}

/* The focused border (SchemeSel) takes the colour of the client's task. */
static void
setframeborder(Client *c, int schemeidx)
{
	unsigned long px = scheme[schemeidx][ColBorder].pixel;

	if (schemeidx == SchemeSel)
		px = taskpixel(c->task, px);
	XSetWindowBorder(dpy, c->frame, framepixel(c, px));
}

static void
updatemotifhints(Client *c)
{
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *p = NULL;
	long *h;

	c->notitle = 0;
	if (XGetWindowProperty(dpy, c->win, dwmatom[MotifWMHints], 0, 5, False,
		AnyPropertyType, &type, &format, &n, &after, &p) != Success || !p)
		return;
	h = (long *)p;
	/* flags & MWM_HINTS_DECORATIONS, decorations without ALL or TITLE */
	if (format == 32 && n >= 3 && (h[0] & 2) && !(h[2] & (1 | 8)))
		c->notitle = 1;
	XFree(p);
}

/* _NET_WM_STATE as dwm maintains it: sticky, hidden, fullscreen and
 * demands-attention. */
static void
updatenetstate(Client *c)
{
	Atom st[4];
	int n = 0;

	if (c->issticky)
		st[n++] = netatom[NetWMStateSticky];
	if (c->minimized)
		st[n++] = netatom[NetWMStateHidden];
	if (c->isfullscreen)
		st[n++] = netatom[NetWMFullscreen];
	if (c->isurgent)
		st[n++] = netatom[NetWMStateDemandsAttention];
	XChangeProperty(dpy, c->win, netatom[NetWMState], XA_ATOM, 32,
		PropModeReplace, (unsigned char *)st, n);
}

/* Whether w's _NET_WM_STATE lists the atom a. */
static int
hasnetstate(Window w, Atom a)
{
	Atom type, *st;
	int format, found = 0;
	unsigned long n, after, i;
	unsigned char *p = NULL;

	if (XGetWindowProperty(dpy, w, netatom[NetWMState], 0, 32, False, XA_ATOM,
		&type, &format, &n, &after, &p) != Success || !p)
		return 0;
	st = (Atom *)p;
	if (format == 32)
		for (i = 0; i < n && !found; i++)
			found = st[i] == a;
	XFree(p);
	return found;
}

static void
setframeextents(Window w, int bw, int th, long *cache)
{
	long ext[4] = { bw, bw, bw + th, bw };

	if (cache && !memcmp(cache, ext, sizeof ext))
		return;
	if (cache)
		memcpy(cache, ext, sizeof ext);
	XChangeProperty(dpy, w, netatom[NetFrameExtents], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)ext, 4);
}

/* Monotonic clock in milliseconds. */
static double
nowms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1000.0 + ts.tv_nsec / 1e6;
}

void
applyrules(Client *c)
{
	const char *class, *instance;
	unsigned int i;
	const Rule *r;
	Monitor *m;

	/* rule matching */
	c->isfloating = 0;
	c->tags = 0;
	class    = c->class[0]    ? c->class    : broken;
	instance = c->instance[0] ? c->instance : broken;

	for (i = 0; i < LENGTH(rules); i++) {
		r = &rules[i];
		if ((!r->title || strstr(c->name, r->title))
		&& (!r->class || strstr(class, r->class))
		&& (!r->instance || strstr(instance, r->instance)))
		{
			c->isfloating = r->isfloating;
			c->tags |= r->tags;
			for (m = mons; m && m->num != r->monitor; m = m->next);
			if (m)
				c->mon = m;
		}
	}
	applydynrules(c, class, instance); /* "rule add" (layouts.c) */
	c->tags = c->tags & TAGMASK ? c->tags & TAGMASK : c->mon->tagset[c->mon->seltags];
}

void
updateclass(Client *c)
{
	XClassHint ch = { NULL, NULL };

	if (XGetClassHint(dpy, c->win, &ch)) {
		if (ch.res_class)
			snprintf(c->class, sizeof c->class, "%s", ch.res_class);
		if (ch.res_name)
			snprintf(c->instance, sizeof c->instance, "%s", ch.res_name);
	}
	if (ch.res_class)
		XFree(ch.res_class);
	if (ch.res_name)
		XFree(ch.res_name);
}

int
applysizehints(Client *c, int *x, int *y, int *w, int *h, int interact)
{
	int baseismin;
	Monitor *m = c->mon;
	int bw = c->bw;
	int th = titleh(c);
	int cw, ch;

	/* *w and *h are the frame's outer size (border + title + client). */
	cw = MAX(1, *w - 2 * bw);
	ch = MAX(1, *h - 2 * bw - th);

	if (interact) {
		if (*x > sw)
			*x = sw - *w;
		if (*y > sh)
			*y = sh - *h;
		if (*x + *w < 0)
			*x = 0;
		if (*y + *h < 0)
			*y = 0;
	} else {
		if (*x >= m->wx + m->ww)
			*x = m->wx + m->ww - *w;
		if (*y >= m->wy + m->wh)
			*y = m->wy + m->wh - *h;
		if (*x + *w <= m->wx)
			*x = m->wx;
		if (*y + *h <= m->wy)
			*y = m->wy;
	}

	if (resizehints || c->isfloating) {
		if (!c->hintsvalid)
			updatesizehints(c);
		/* see last two sentences in ICCCM 4.1.2.3 */
		baseismin = c->basew == c->minw && c->baseh == c->minh;
		if (!baseismin) { /* temporarily remove base dimensions */
			cw -= c->basew;
			ch -= c->baseh;
		}
		cw = MAX(1, cw);
		ch = MAX(1, ch);
		/* adjust for aspect limits */
		if (c->mina > 0 && c->maxa > 0) {
			if (c->maxa < (float)cw / ch)
				cw = ch * c->maxa + 0.5;
			else if (c->mina < (float)ch / cw)
				ch = cw * c->mina + 0.5;
		}
		if (baseismin) { /* increment calculation requires this */
			cw -= c->basew;
			ch -= c->baseh;
		}
		cw = MAX(1, cw);
		ch = MAX(1, ch);
		/* adjust for increment value */
		if (c->incw)
			cw -= cw % c->incw;
		if (c->inch)
			ch -= ch % c->inch;
		/* restore base dimensions */
		cw = MAX(cw + c->basew, c->minw);
		ch = MAX(ch + c->baseh, c->minh);
		if (c->maxw)
			cw = MIN(cw, c->maxw);
		if (c->maxh)
			ch = MIN(ch, c->maxh);
	}
	cw = MAX(1, cw);
	ch = MAX(1, ch);
	*w = cw + 2 * bw;
	*h = ch + 2 * bw + th;
	return *x != c->x || *y != c->y || *w != c->w || *h != c->h;
}

void
arrange(Monitor *m)
{
	layoutpass++;
	if (m) {
		treeprepare(m);
		showhide(m->stack);
	} else for (m = mons; m; m = m->next) {
		treeprepare(m);
		showhide(m->stack);
	}
	if (m) {
		arrangemon(m);
		restack(m);
	} else for (m = mons; m; m = m->next) {
		arrangemon(m);
		restack(m);
	}
	outlineupdate();
	layoutpass--;
	savestate();
}

/* Lay out the tiled clients of the workspace m shows with its tree, inside
 * the outer gaps, and unmap the title strips no longer shown. */
void
arrangemon(Monitor *m)
{
	Node *n;
	unsigned int i;

	if (cleaningup)
		return;
	m->decogen++;
	m->stripnode = stripowner(m);
	treelayout(m, TREE(m), m->wx + gappo, m->wy + gappo,
		m->ww - 2 * gappo, m->wh - 2 * gappo);
	for (i = 0; i < ntasks * NTAGS; i++)
		for (n = m->trees[i]; n; n = nodewalk(n))
			if (n->decomapped && n->decogen != m->decogen) {
				if (ANIMATE)
					compfadeout(n->deco);
				XUnmapWindow(dpy, n->deco);
				n->decomapped = 0;
			}
}

void
attach(Client *c)
{
	c->next = c->mon->clients;
	c->mon->clients = c;
}

void
attachstack(Client *c)
{
	c->snext = c->mon->stack;
	c->mon->stack = c;
}

/* What x (bar-local) is on in m's bar: a task cell (arg->i: the task), a
 * tag (arg->ui: its mask), a taskbar entry (arg->i: its index), the status
 * text, or nothing (ClkRootWin). */
static unsigned int
barclick(Monitor *m, int x, Arg *arg)
{
	unsigned int i;

	for (i = 0; i < (unsigned int)ntasks; i++)
		if (x >= m->taskcellx[i] && x < m->taskcellx[i + 1]) {
			arg->i = (int)i;
			return ClkTaskCell;
		}
	for (i = 0; i < LENGTH(tags); i++)
		if (x >= m->tagx[i] && x < m->tagx[i + 1]) {
			arg->ui = 1 << i;
			return ClkTagBar;
		}
	for (i = 0; i < (unsigned int)m->taskn; i++)
		if (x >= m->taskx[i] && x < m->taskx[i + 1]) {
			arg->i = (int)i;
			return ClkTaskBar;
		}
	for (i = 0; i < (unsigned int)m->blockn; i++)
		if (x >= m->blockx[i] && x < m->blockx[i + 1]) {
			arg->i = m->blockidx[i];
			return ClkStatusBlock;
		}
	if (m->statusx >= 0 && x >= m->statusx && x < m->barw)
		return ClkStatusText;
	return ClkRootWin;
}

void
buttonpress(XEvent *e)
{
	unsigned int i, click;
	Arg arg = {0};
	Client *c;
	Monitor *m;
	XButtonPressedEvent *ev = &e->xbutton;
	Node *n, *l;

	drawbarsdirty(); /* barclick() reads what drawbar() leaves */
	click = ClkRootWin;
	if (mnactive) {
		/* a click outside the window menu only closes it */
		if (ev->window == mnwin)
			mnclick(ev);
		else
			mnclose();
		return;
	}
	if (lnactive) {
		if (ev->window == lnwin) {
			lnclick(ev);
			return;
		}
		lncancel();
	}
	if (cpactive) {
		if (ev->window == cpwin) {
			cpclick(ev);
			return;
		}
		cpclose();
	}
	if (ovactive) {
		if (ev->window == ovwin) {
			ovclick(ev);
			return;
		}
		ovclose();
	}
	if (renaming >= 0)
		promptend(1);
	/* focus monitor if necessary */
	if ((m = wintomon(ev->window)) && m != selmon) {
		unfocus(selmon->sel, 1);
		selmon = m;
		focus(NULL);
	}
	if (ev->window == selmon->barwin) {
		click = barclick(selmon, ev->x, &arg);
		if (click == ClkStatusBlock) {
			blockclicked(arg.i, ev->button);
			return;
		}
	} else if ((n = wintodeco(ev->window, NULL))) {
		/* a title in a stacked/tabbed strip: that child's focused window */
		if ((n = decochild(n, ev->x, ev->y)) && (l = nodefocusleaf(n)) && l->c) {
			click = ClkTab;
			arg.v = l->c;
		}
	} else if ((c = wintoclient(ev->window))) {
		focus(c);
		restack(selmon);
		if (ev->window == c->title)
			click = ClkTitleBar;
		else if (ev->window == c->frame)
			click = ClkBorder;
		else {
			if (ev->window == c->win)
				XAllowEvents(dpy, ReplayPointer, CurrentTime);
			click = ClkClientWin;
		}
	}
	for (i = 0; i < LENGTH(buttons); i++)
		if (click == buttons[i].click && buttons[i].func && buttons[i].button == ev->button
		&& CLEANMASK(buttons[i].mask) == CLEANMASK(ev->state))
			buttons[i].func(click == ClkTaskCell || click == ClkTagBar || click == ClkTaskBar || click == ClkTab
				? &arg : &buttons[i].arg);
}

void
checkotherwm(void)
{
	xerrorxlib = XSetErrorHandler(xerrorstart);
	/* this causes an error if some other window manager is running */
	XSelectInput(dpy, DefaultRootWindow(dpy), SubstructureRedirectMask);
	XSync(dpy, False);
	XSetErrorHandler(xerror);
	XSync(dpy, False);
}

void
cleanup(void)
{
	Arg a = {.ui = ~0};
	Monitor *m;
	size_t i;

	cleaningup = 1; /* arrange() no longer lays out */
	ipccleanup();
	view(&a);
	for (m = mons; m; m = m->next)
		while (m->stack)
			unmanage(m->stack, 0);
	XUngrabKey(dpy, AnyKey, AnyModifier, root);
	while (mons)
		cleanupmon(mons);

	if (showsystray && systray) {
		XUnmapWindow(dpy, systray->win);
		XDestroyWindow(dpy, systray->win);
		free(systray);
	}

	lncleanup();
	blockcleanup();
	mnclose();
	if (mnwin)
		XDestroyWindow(dpy, mnwin);
	if (snapwin)
		XDestroyWindow(dpy, snapwin);
	free(docks);
	ovclose();
	if (ovwin)
		XDestroyWindow(dpy, ovwin);
	cpclose();
	if (cpwin)
		XDestroyWindow(dpy, cpwin);
	if (cppal)
		drw_scm_free(drw, cppal, LENGTH(taskpalette));
	for (i = 0; i < MAXTASKS; i++)
		taskcolorfree((int)i);
	if (outlinewin) {
		XDestroyWindow(dpy, outlinewin);
		outlinewin = None;
		outlinemapped = 0;
	}

	for (i = 0; i < CurLast; i++)
		drw_cur_free(drw, cursor[i]);
	for (i = 0; i < LENGTH(colors); i++)
		drw_scm_free(drw, scheme[i], 3);
	free(scheme);
	compcleanup();
	XDestroyWindow(dpy, wmcheckwin);
	if (vsyncwin)
		XDestroyWindow(dpy, vsyncwin);
	if (xic)
		XDestroyIC(xic);
	if (xim)
		XCloseIM(xim);
	free(tasknames);
	drw_free(drw);
	XSync(dpy, False);
	XSetInputFocus(dpy, PointerRoot, RevertToPointerRoot, CurrentTime);
	XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
}

void
cleanupmon(Monitor *mon)
{
	Monitor *m;
	size_t i;

	if (mon == mons)
		mons = mons->next;
	else {
		for (m = mons; m && m->next != mon; m = m->next);
		m->next = mon->next;
	}
	XUnmapWindow(dpy, mon->barwin);
	XDestroyWindow(dpy, mon->barwin);
	for (i = 0; i < MAXTASKS * NTAGS; i++)
		nodefree(mon->trees[i]);
	free(mon->trees);
	free(mon->taskx);
	free(mon->taskclients);
	free(mon);
}

void
clientmessage(XEvent *e)
{
	XWindowAttributes wa;
	XSetWindowAttributes swa;
	XClientMessageEvent *cme = &e->xclient;
	Client *c = wintoclient(cme->window);

	if (showsystray && systray && cme->window == systray->win
	&& cme->message_type == netatom[NetSystemTrayOP]) {
		/* add systray icons */
		if (cme->data.l[1] == SYSTEM_TRAY_REQUEST_DOCK) {
			if (!(c = (Client *)calloc(1, sizeof(Client))))
				die("fatal: could not malloc() %u bytes\n", sizeof(Client));
			if (!(c->win = cme->data.l[2])) {
				free(c);
				return;
			}
			c->mon = selmon;
			c->next = systray->icons;
			systray->icons = c;
			if (!XGetWindowAttributes(dpy, c->win, &wa)) {
				/* use sane defaults */
				wa.width = bh;
				wa.height = bh;
				wa.border_width = 0;
			}
			c->x = c->oldx = c->y = c->oldy = 0;
			c->w = c->oldw = wa.width;
			c->h = c->oldh = wa.height;
			c->oldbw = wa.border_width;
			c->bw = 0;
			c->isfloating = True;
			/* reuse tags field as mapped status */
			c->tags = 1;
			updatesizehints(c);
			updatesystrayicongeom(c, wa.width, wa.height);
			XAddToSaveSet(dpy, c->win);
			XSelectInput(dpy, c->win, StructureNotifyMask | PropertyChangeMask | ResizeRedirectMask);
			XReparentWindow(dpy, c->win, systray->win, 0, 0);
			/* use parents background color */
			swa.background_pixel  = scheme[SchemeNorm][ColBg].pixel;
			XChangeWindowAttributes(dpy, c->win, CWBackPixel, &swa);
			sendevent(c->win, netatom[Xembed], StructureNotifyMask, CurrentTime, XEMBED_EMBEDDED_NOTIFY, 0 , systray->win, XEMBED_EMBEDDED_VERSION);
			/* FIXME not sure if I have to send these events, too */
			sendevent(c->win, netatom[Xembed], StructureNotifyMask, CurrentTime, XEMBED_FOCUS_IN, 0 , systray->win, XEMBED_EMBEDDED_VERSION);
			sendevent(c->win, netatom[Xembed], StructureNotifyMask, CurrentTime, XEMBED_WINDOW_ACTIVATE, 0 , systray->win, XEMBED_EMBEDDED_VERSION);
			sendevent(c->win, netatom[Xembed], StructureNotifyMask, CurrentTime, XEMBED_MODALITY_ON, 0 , systray->win, XEMBED_EMBEDDED_VERSION);
			XSync(dpy, False);
			resizebarwin(selmon);
			updatesystray();
			setclientstate(c, NormalState);
		}
		return;
	}

	if (cme->message_type == netatom[NetRequestFrameExtents]) {
		/* asked before the window is mapped: the default frame */
		if (!c)
			setframeextents(cme->window, borderpx,
				showtitlebar ? titleheight : 0, NULL);
		return;
	}
	if (cme->message_type == netatom[NetCurrentDesktop]) {
		Arg a;

		/* desktop = task * NTAGS + tag. A pager asking for the current
		 * desktop must not trigger the back-and-forth of view(). */
		if (cme->data.l[0] >= 0 && cme->data.l[0] < (long)(ntasks * NTAGS)) {
			switchtask((int)(cme->data.l[0] / NTAGS));
			if ((1u << (cme->data.l[0] % NTAGS)) != selmon->tagset[selmon->seltags]) {
				a.ui = 1u << (cme->data.l[0] % NTAGS);
				view(&a);
			}
		}
		return;
	}
	if (!c)
		return;
	if (cme->message_type == netatom[NetWMDesktop]) {
		unsigned long d = (unsigned long)cme->data.l[0] & 0xFFFFFFFFUL;
		unsigned int newtags = d == 0xFFFFFFFFUL ? TAGMASK
			: d < ntasks * NTAGS ? 1u << (d % NTAGS) : 0;
		int newtask = d == 0xFFFFFFFFUL || d >= ntasks * NTAGS
			? c->task : (int)(d / NTAGS);

		if (newtags && (newtags != c->tags || newtask != c->task)) {
			c->tags = newtags;
			c->task = newtask;
			focus(NULL);
			arrange(c->mon);
		}
		return;
	}
	if (cme->message_type == netatom[NetCloseWindow]) {
		closeclient(c);
		return;
	}
	if (cme->message_type == netatom[NetWMMoveResize]) {
		long dir = cme->data.l[2];
		Arg a;

		if (c->isfullscreen || !ISVISIBLE(c))
			return;
		if (c != selmon->sel) {
			focus(c);
			restack(c->mon);
		}
		if (dir == MOVERESIZE_MOVE)
			dragmove(c);
		else if (dir >= MOVERESIZE_SIZE_TOPLEFT && dir <= MOVERESIZE_SIZE_LEFT) {
			static const int anchors[] = {
				RTop|RLeft, RTop, RTop|RRight, RRight,
				RBottom|RRight, RBottom, RBottom|RLeft, RLeft
			};
			dragresize(c, anchors[dir]);
		} else if (dir == MOVERESIZE_SIZE_KEYBOARD || dir == MOVERESIZE_MOVE_KEYBOARD) {
			a.i = dir == MOVERESIZE_SIZE_KEYBOARD ? ModeResize : ModeMove;
			if (wmmode != a.i)
				setmode(&a);
		}
		return;
	}
	if (cme->message_type == netatom[NetWMState]) {
		Atom a1 = (Atom)cme->data.l[1], a2 = (Atom)cme->data.l[2];

		if (a1 == netatom[NetWMStateSticky] || a2 == netatom[NetWMStateSticky])
			setsticky(c, cme->data.l[0] == 1
				|| (cme->data.l[0] == 2 && !c->issticky));
		if (a1 == netatom[NetWMStateHidden] || a2 == netatom[NetWMStateHidden])
			setminimized(c, cme->data.l[0] == 1
				|| (cme->data.l[0] == 2 && !c->minimized));
		if (a1 == netatom[NetWMFullscreen] || a2 == netatom[NetWMFullscreen])
			setfullscreen(c, (cme->data.l[0] == 1 /* _NET_WM_STATE_ADD    */
				|| (cme->data.l[0] == 2 /* _NET_WM_STATE_TOGGLE */ && !c->isfullscreen)));
		if (a1 == netatom[NetWMStateDemandsAttention]
		|| a2 == netatom[NetWMStateDemandsAttention]) {
			int urg = cme->data.l[0] == 1
				|| (cme->data.l[0] == 2 && !c->isurgent);

			/* the focused window never needs attention */
			if (urg != c->isurgent && !(urg && c == selmon->sel)) {
				seturgent(c, urg);
				drawbars();
			}
		}
	} else if (cme->message_type == netatom[NetActiveWindow]) {
		/* i3's focus_on_window_activation smart: focus a window that is
		 * on a visible tag, mark any other one urgent. */
		if (c == selmon->sel)
			return;
		if (ONVIEW(c) && c->minimized)
			setminimized(c, 0);
		else if (ISVISIBLE(c)) {
			focus(c);
			restack(c->mon);
		} else if (!c->isurgent)
			seturgent(c, 1);
	} else if (cme->message_type == wmatom[WMChangeState]) {
		/* ICCCM iconify request (a client's own minimize button) */
		if (cme->data.l[0] == IconicState)
			setminimized(c, 1);
	}
}

void
configure(Client *c)
{
	XConfigureEvent ce;
	int th = c->th;

	ce.type = ConfigureNotify;
	ce.display = dpy;
	ce.event = c->win;
	ce.window = c->win;
	ce.x = c->x + c->bw;
	ce.y = c->y + c->bw + th;
	ce.width = MAX(1, c->w - 2 * c->bw);
	ce.height = MAX(1, c->h - 2 * c->bw - th);
	ce.border_width = 0;
	ce.above = None;
	ce.override_redirect = False;
	XSendEvent(dpy, c->win, False, StructureNotifyMask, (XEvent *)&ce);
}

void
configurenotify(XEvent *e)
{
	Monitor *m;
	Client *c;
	XConfigureEvent *ev = &e->xconfigure;
	int dirty;

	/* TODO: updategeom handling sucks, needs to be simplified */
	if (ev->window == root) {
		if (ev->width <= 0 || ev->height <= 0)
			return;

		dirty = (sw != ev->width || sh != ev->height);
		sw = ev->width;
		sh = ev->height;
		if (updategeom() || dirty) {
			drw_resize(drw, sw, bh);
			updatebars();
			for (m = mons; m; m = m->next) {
				for (c = m->clients; c; c = c->next)
					if (c->isfullscreen)
						resizeclient(c, m->mx, m->my, m->mw, m->mh);
				resizebarwin(m);
			}
			focus(NULL);
			arrange(NULL);
		}
	}
}

void
configurerequest(XEvent *e)
{
	Client *c;
	XConfigureRequestEvent *ev = &e->xconfigurerequest;
	XWindowChanges wc;

	if ((c = wintoclient(ev->window))) {
		if (ev->window != c->win) {
			/* request from our own frame/title; ignore */
		} else if (c->isfloating) {
			int th = titleh(c);
			int cw = c->w - 2 * c->bw;
			int ch = c->h - 2 * c->bw - c->th;

			if (ev->value_mask & CWWidth)
				cw = ev->width;
			if (ev->value_mask & CWHeight)
				ch = ev->height;
			cw = MAX(1, cw);
			ch = MAX(1, ch);
			resize(c, c->x, c->y, cw + 2 * c->bw, ch + 2 * c->bw + th, 0);
			if (ev->value_mask & (CWX|CWY))
				configure(c);
		} else
			configure(c);
	} else {
		wc.x = ev->x;
		wc.y = ev->y;
		wc.width = ev->width;
		wc.height = ev->height;
		wc.border_width = ev->border_width;
		wc.sibling = ev->above;
		wc.stack_mode = ev->detail;
		XConfigureWindow(dpy, ev->window, ev->value_mask, &wc);
	}
	XSync(dpy, False);
}

Monitor *
createmon(void)
{
	Monitor *m;
	size_t i;

	m = ecalloc(1, sizeof(Monitor));
	m->tagset[0] = m->tagset[1] = 1;
	m->showbar = showbar;
	m->topbar = topbar;
	/* sized for MAXTASKS so adding or removing a task never reallocates */
	m->trees = ecalloc(MAXTASKS * NTAGS, sizeof *m->trees);
	for (i = 0; i < MAXTASKS * NTAGS; i++)
		initpertag(m, i);
	for (i = 0; i < MAXTASKS; i++)
		m->taskview[i].tagset[0] = m->taskview[i].tagset[1] = 1;
	return m;
}

/* An empty workspace tree for one task x tag slot. */
void
initpertag(Monitor *m, unsigned int idx)
{
	m->trees[idx] = nodenew(0);
	m->trees[idx]->layout = m->trees[idx]->lastsplit = defaultlayout;
}

unsigned int
curtag(Monitor *m)
{
	unsigned int i, tagset = m->tagset[m->seltags];

	for (i = 0; i < LENGTH(tags); i++)
		if (tagset & (1u << i))
			return i;
	return 0;
}

void
destroynotify(XEvent *e)
{
	Client *c;
	XDestroyWindowEvent *ev = &e->xdestroywindow;

	Client *by;

	if (dockremove(ev->window))
		return;
	if ((c = wintoswallowed(ev->window, &by))) {
		swallowgone(by, 1);
		return;
	}
	if ((c = wintoclient(ev->window)) && ev->window == c->win)
		unmanage(c, 1);
	else if ((c = wintosystrayicon(ev->window))) {
		removesystrayicon(c);
		resizebarwin(selmon);
		updatesystray();
	}
}

void
detach(Client *c)
{
	Client **tc;

	for (tc = &c->mon->clients; *tc && *tc != c; tc = &(*tc)->next);
	*tc = c->next;
}

void
detachstack(Client *c)
{
	Client **tc, *t;

	for (tc = &c->mon->stack; *tc && *tc != c; tc = &(*tc)->snext);
	*tc = c->snext;

	if (c == c->mon->sel) {
		for (t = c->mon->stack; t && !ISVISIBLE(t); t = t->snext);
		c->mon->sel = t;
	}
}

Monitor *
dirtomon(int dir)
{
	Monitor *m = NULL;

	if (dir > 0) {
		if (!(m = selmon->next))
			m = mons;
	} else if (selmon == mons)
		for (m = mons; m->next; m = m->next);
	else
		for (m = mons; m->next != selmon; m = m->next);
	return m;
}

/* Widths of the strings measured on every bar redraw (tag and task labels,
 * spaces, separators, titles), per fontset: Xft measures glyph by glyph
 * and drawbar() asks for the same strings again and again. Direct mapped
 * by hash; longer strings are measured each time. */
#define TWSLOTS 256
#define TWLEN   48
static struct {
	const Fnt *fonts;
	unsigned int hash;
	int w;
	char s[TWLEN];
} twcache[TWSLOTS];

static int
textwidth(const char *s)
{
	unsigned int h = 2166136261u;
	const char *p;
	int w, i;

	if (!s || !*s)
		return 0;
	for (p = s; *p; p++)
		h = (h ^ (unsigned char)*p) * 16777619u; /* FNV-1a */
	if (p - s >= TWLEN)
		return drw_fontset_getwidth(drw, s);
	i = h % TWSLOTS;
	if (twcache[i].fonts == drw->fonts && twcache[i].hash == h
	&& !strcmp(twcache[i].s, s))
		return twcache[i].w;
	w = drw_fontset_getwidth(drw, s);
	twcache[i].fonts = drw->fonts;
	twcache[i].hash = h;
	twcache[i].w = w;
	memcpy(twcache[i].s, s, p - s + 1);
	return w;
}

static size_t
utf8charlen(const unsigned char *s)
{
	if (s[0] < 0x80)
		return 1;
	if ((s[0] & 0xE0) == 0xC0)
		return 2;
	if ((s[0] & 0xF0) == 0xE0)
		return 3;
	if ((s[0] & 0xF8) == 0xF0)
		return 4;
	return 1;
}

/* Character-count truncation, exactly like taskbar.py's truncate(). */
void
truncatechars(const char *src, char *dst, size_t dstsz, int maxchars)
{
	static const char ellipsis[] = "\xe2\x80\xa6";
	size_t i = 0;
	int n = 0;

	if (!dstsz)
		return;
	/* maxchars counts the ellipsis too, like polybar's truncate(). */
	if (maxchars > 0)
		maxchars--;
	while (src[i] && n < maxchars) {
		size_t l = utf8charlen((const unsigned char *)src + i);
		if (i + l > dstsz - 1)
			break;
		i += l;
		n++;
	}
	if (!src[i]) {
		snprintf(dst, dstsz, "%s", src);
		return;
	}
	if (i + strlen(ellipsis) > dstsz - 1)
		i = dstsz - strlen(ellipsis) - 1;
	memcpy(dst, src, i);
	strcpy(dst + i, ellipsis);
}

/* Pixel-width truncation, like taskbar.py's truncate_px(). The prefix
 * width grows with its length, so the longest prefix that fits next to the
 * ellipsis is found by a binary search over the UTF-8 character boundaries
 * (O(log n) text measurements instead of one per character). */
void
truncatepx(const char *src, char *dst, size_t dstsz, int maxpx)
{
	static const char ellipsis[] = "\xe2\x80\xa6";
	char candidate[320];
	size_t bounds[320], nb = 0, i = 0, best = 0;
	int lo, hi, mid, ellw;

	if (!dstsz)
		return;
	if (maxpx <= 0 || textwidth(src) <= maxpx) {
		snprintf(dst, dstsz, "%s", src);
		return;
	}
	ellw = textwidth(ellipsis);
	while (src[i] && nb < LENGTH(bounds)) {
		size_t l = utf8charlen((const unsigned char *)src + i);
		if (i + l >= sizeof candidate)
			break;
		i += l;
		bounds[nb++] = i;
	}
	lo = 0;
	hi = (int)nb - 1;
	while (lo <= hi) {
		mid = (lo + hi) / 2;
		memcpy(candidate, src, bounds[mid]);
		candidate[bounds[mid]] = '\0';
		/* not textwidth(): the prefixes would only evict its entries */
		if ((int)drw_fontset_getwidth(drw, candidate) + ellw <= maxpx) {
			best = bounds[mid];
			lo = mid + 1;
		} else
			hi = mid - 1;
	}
	if (!best || best + strlen(ellipsis) > dstsz - 1) {
		dst[0] = '\0';
		return;
	}
	memcpy(dst, src, best);
	strcpy(dst + best, ellipsis);
}

static void
freeicon(Client *c)
{
	free(c->icon);
	c->icon = NULL;
	c->taskcap = -1;
}

/* Box-filter the chosen _NET_WM_ICON source down/up to 16x16 and
 * premultiply it.  Premultiplied pixels composite over the scheme
 * background without dark fringes on transparent icon corners. */
static void
scaleicon(const unsigned long *src, int srcw, int srch, uint32_t *dst)
{
	unsigned long p;
	unsigned long long sa, sr, sg, sb;
	unsigned int a, r, g, b, count;
	int x, y, sx, sy, x0, x1, y0, y1;

	if (srcw == ICONSIZE && srch == ICONSIZE) {
		for (y = 0; y < ICONSIZE; y++) {
			for (x = 0; x < ICONSIZE; x++) {
				p = src[y * srcw + x];
				a = (p >> 24) & 0xff;
				r = (p >> 16) & 0xff;
				g = (p >> 8) & 0xff;
				b = p & 0xff;
				dst[y * ICONSIZE + x] = (a << 24)
					| ((r * a / 255) << 16)
					| ((g * a / 255) << 8)
					| (b * a / 255);
			}
		}
		return;
	}
	for (y = 0; y < ICONSIZE; y++) {
		y0 = y * srch / ICONSIZE;
		y1 = (y + 1) * srch / ICONSIZE;
		if (y1 <= y0)
			y1 = y0 + 1;
		for (x = 0; x < ICONSIZE; x++) {
			x0 = x * srcw / ICONSIZE;
			x1 = (x + 1) * srcw / ICONSIZE;
			if (x1 <= x0)
				x1 = x0 + 1;
			sa = sr = sg = sb = 0;
			count = 0;
			for (sy = y0; sy < y1; sy++) {
				for (sx = x0; sx < x1; sx++) {
					p = src[sy * srcw + sx];
					a = (p >> 24) & 0xff;
					sa += a;
					sr += (unsigned long long)((p >> 16) & 0xff) * a;
					sg += (unsigned long long)((p >> 8) & 0xff) * a;
					sb += (unsigned long long)(p & 0xff) * a;
					count++;
				}
			}
			if (!count) {
				dst[y * ICONSIZE + x] = 0;
				continue;
			}
			a = sa / count;
			r = sr / ((unsigned long long)count * 255);
			g = sg / ((unsigned long long)count * 255);
			b = sb / ((unsigned long long)count * 255);
			dst[y * ICONSIZE + x] = (a << 24) | (r << 16) | (g << 8) | b;
		}
	}
}

static uint32_t *
readicon(Window w)
{
	Atom actual;
	int format, have = 0, bestgood = 0, bestw = 0, besth = 0;
	unsigned long i, n, after, best = 0, bestarea = 0, iw, ih, area;
	unsigned char *data = NULL;
	unsigned long *prop;
	uint32_t *icon;

	if (XGetWindowProperty(dpy, w, netatom[NetWmIcon], 0, 1 << 20,
			False, XA_CARDINAL, &actual, &format, &n, &after,
			&data) != Success)
		return NULL;
	if (!data || actual != XA_CARDINAL || format != 32 || after) {
		if (data)
			XFree(data);
		return NULL;
	}
	prop = (unsigned long *)data;
	for (i = 0; i + 2 <= n; ) {
		int good;

		iw = prop[i];
		ih = prop[i + 1];
		i += 2;
		if (!iw || !ih || iw > 512 || ih > 512)
			break;
		if (iw > (n - i) / ih)
			break;
		area = iw * ih;
		good = iw >= ICONSIZE && ih >= ICONSIZE;
		if (!have || (good && !bestgood)
		|| (good == bestgood && ((good && area < bestarea)
		|| (!good && area > bestarea)))) {
			best = i;
			bestw = iw;
			besth = ih;
			bestarea = area;
			bestgood = good;
			have = 1;
		}
		i += area;
	}
	if (!have) {
		XFree(data);
		return NULL;
	}
	icon = ecalloc(ICONSIZE * ICONSIZE, sizeof(uint32_t));
	scaleicon((const unsigned long *)(prop + best), bestw, besth, icon);
	XFree(data);
	return icon;
}

/* Theme icons by class/instance, looked up once per class: the lookup
 * touches the disk. A NULL icon is cached too. */
typedef struct ThemeIcon ThemeIcon;
struct ThemeIcon {
	char key[257];
	uint32_t *icon;
	ThemeIcon *next;
};
static ThemeIcon *themeicons;

static uint32_t *
themeicon(Client *c)
{
	ThemeIcon *t;
	unsigned long *argb;
	uint32_t *icon;
	char key[257];
	int w, h;

	if (!c->class[0] && !c->instance[0])
		return NULL;
	snprintf(key, sizeof key, "%s\n%s", c->class, c->instance);
	for (t = themeicons; t && strcmp(t->key, key); t = t->next);
	if (!t) {
		t = ecalloc(1, sizeof *t);
		snprintf(t->key, sizeof t->key, "%s", key);
		if ((argb = iconthemelookup(c->class, c->instance, &w, &h))) {
			t->icon = ecalloc(ICONSIZE * ICONSIZE, sizeof(uint32_t));
			scaleicon(argb, w, h, t->icon);
			free(argb);
		}
		t->next = themeicons;
		themeicons = t;
	}
	if (!t->icon)
		return NULL;
	icon = ecalloc(ICONSIZE * ICONSIZE, sizeof(uint32_t));
	memcpy(icon, t->icon, ICONSIZE * ICONSIZE * sizeof(uint32_t));
	return icon;
}

/* _NET_WM_ICON, or the icon theme's icon for the window class. */
static void
updateicon(Client *c)
{
	freeicon(c);
	if (!(c->icon = readicon(c->win)))
		c->icon = themeicon(c);
	c->taskcap = -1;
}


/* The selected cell's outline, barframe px thick, in the current scheme's
 * foreground (setaccent()). */
static void
drawbarframe(int x, int w)
{
	int t = MIN(barframe, MIN(w, bh) / 2);

	drw_rect(drw, x, 0, w, t, 1, 0);
	drw_rect(drw, x, bh - t, w, t, 1, 0);
	drw_rect(drw, x, 0, t, bh, 1, 0);
	drw_rect(drw, x + w - t, 0, t, bh, 1, 0);
}

/* Tag cell: " N" plus the occupied dot, with the orange frame when
 * selected (matches workspaces.py's styled()+framed() output). */
int
drawtag(Monitor *m, unsigned int i, int x, unsigned int occ, unsigned int urg)
{
	int selected = m->tagset[m->seltags] & (1 << i);
	int urgent = urg & (1 << i);
	int occupied = occ & (1 << i);
	int numw, dotw, w, tx;
	char num[32];

	snprintf(num, sizeof num, " %s", tags[i]);
	numw = textwidth(num);
	dotw = textwidth("\xc2\xb7");
	w = numw + dotw + (selected ? 2 * barframe : 0);

	if (selected) {
		drw_setscheme(drw, scheme[SchemeSel]);
		drw_rect(drw, x, 0, w, bh, 1, 1);
		tx = x + barframe;
	} else {
		tx = x;
		if (urgent) {
			drw_setscheme(drw, scheme[SchemeUrg]);
			drw_rect(drw, x, 0, w, bh, 1, 1);
		}
	}

	drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg
			: occupied ? SchemeTagOcc : SchemeTagEmpty]);
	drw_text(drw, tx, 0, numw, bh, 0, num, 0);

	if (occupied) {
		drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg : SchemeDot]);
		drw_text(drw, tx + numw, 0, dotw, bh, 0, "\xc2\xb7", 0);
	}

	if (selected) {
		setaccent(seltask);
		drawbarframe(x, w);
	}
	return w;
}

/* Task cell, left of the tags: same look as a tag cell, with the task's
 * label. occ[i] has bit 0 set when the task has windows, bit 1 when one of
 * them is urgent. The cell being renamed shows the edit buffer. */
int
drawtaskcell(Monitor *m, int i, int x, const unsigned int *occ)
{
	int editing = i == renaming && m == selmon;
	int selected = i == seltask || editing;
	int urgent = !editing && (occ[i] & 2);
	int occupied = !editing && (occ[i] & 1);
	int numw, dotw, w, tx;
	char label[TASKNAMELEN], text[TASKNAMELEN + 8];

	if (editing)
		snprintf(text, sizeof text, " %s_", promptbuf);
	else {
		truncatechars(tasknames[i], label, sizeof label, 16);
		snprintf(text, sizeof text, " %s", label);
	}
	numw = textwidth(text);
	dotw = textwidth("\xc2\xb7");
	w = numw + dotw + (selected ? 2 * barframe : 0);

	if (selected) {
		drw_setscheme(drw, scheme[SchemeSel]);
		drw_rect(drw, x, 0, w, bh, 1, 1);
		tx = x + barframe;
	} else {
		tx = x;
		if (urgent) {
			drw_setscheme(drw, scheme[SchemeUrg]);
			drw_rect(drw, x, 0, w, bh, 1, 1);
		}
	}

	drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg
			: occupied ? SchemeTagOcc : SchemeTagEmpty]);
	drw_text(drw, tx, 0, numw, bh, 0, text, 0);

	if (occupied) {
		drw_setscheme(drw, scheme[selected ? SchemeSel : urgent ? SchemeUrg : SchemeDot]);
		drw_text(drw, tx + numw, 0, dotw, bh, 0, "\xc2\xb7", 0);
	}

	if (selected) {
		setaccent(i);
		drawbarframe(x, w);
	}
	return w;
}

int
drawmode(int x)
{
	const char *mode = wmmode == ModeResize ? " resize " : " move ";
	int w = textwidth(mode);

	drw_setscheme(drw, scheme[SchemeSel]);
	drw_text(drw, x, 0, w, bh, 0, mode, 0);
	return x + w;
}

int
drawseparator(int x)
{
	int w = textwidth("|");

	x += 6;
	drw_setscheme(drw, scheme[SchemeSeparator]);
	drw_text(drw, x, 0, w, bh, 0, "|", 0);
	return x + w + 6;
}

/* Title bar of one client, drawn into the shared drw buffer and copied to
 * the frame's title window. i3: icon + left-aligned title. */
void
drawtitle(Client *c, int focused)
{
	char raw[512], title[512];
	int th = c->th;
	int tw, pad = 8, avail, textw, iconx, textx;
	unsigned int seltitle = c->isurgent ? SchemeUrg : focused ? SchemeSel : SchemeNorm;

	if (!c->title || th <= 0)
		return;
	tw = c->w - 2 * c->bw;
	if (tw <= 0)
		return;

	/* icon (when present) + text, no empty slot */
	truncatechars(c->name, raw, sizeof raw, 64);
	iconx = pad;
	textx = pad + (c->icon ? ICONSIZE + icongap : 0);
	avail = tw - textx - pad;
	if (avail < 1)
		title[0] = '\0';
	else if (textwidth(raw) > avail)
		truncatepx(raw, title, sizeof title, avail);
	else
		snprintf(title, sizeof title, "%s", raw);

	drw_setscheme(drw, scheme[seltitle]);
	drw_rect(drw, 0, 0, tw, th, 1, 1);
	if (c->icon)
		drw_icon(drw, iconx, (th - ICONSIZE) / 2, c->icon,
			&scheme[seltitle][ColBg]);
	textw = textwidth(title);
	if (textw)
		drw_text(drw, textx, 0, textw, th, 0, title, 0);
	drw_map(drw, c->title, 0, 0, tw, th);
}

/* Redraw whatever shows c's title: its own title bar, or the title strip of
 * the stacked/tabbed container it is tiled in. */
static void
drawclienttitles(Client *c)
{
	Node *l;

	if (!c->mon)
		return;
	if (!showtitlebar) {
		/* only the focused window has a title, in its container's strip */
		if (c->mon->stripnode && leafof(c->mon->stripnode, c))
			drawdeco(c->mon->stripnode);
		return;
	}
	if (!c->isfloating && c->intab && (l = leafof(TREE(c->mon), c))
	&& l->parent)
		drawdeco(l->parent);
	else
		drawtitle(c, c == c->mon->sel);
}

/* Taskbar title of c for a pixel budget (0 = no cap), cached per client:
 * drawbar() runs on every focus or title change and the fitting search
 * below asks for the same widths again and again. */
static const char *
tasktitle(Client *c, int cap)
{
	char raw[320];

	if (c->taskcap != cap) {
		truncatechars(c->name, raw, sizeof raw, 28);
		if (cap > 0)
			truncatepx(raw, c->tasktitle, sizeof c->tasktitle, cap);
		else
			snprintf(c->tasktitle, sizeof c->tasktitle, "%s", raw);
		c->taskw = textwidth(" ") + (c->icon ? ICONSIZE + icongap : 0)
			+ textwidth(c->tasktitle) + textwidth(" ");
		c->taskcap = cap;
	}
	return c->tasktitle;
}

/* Width of one taskbar item; cap is the title's pixel budget (0 = no cap). */
int
taskwidth(Client *c, int cap)
{
	tasktitle(c, cap);
	/* barframe px focus frame on each side */
	return c->taskw + (c == c->mon->sel ? 2 * barframe : 0);
}

/* Title budget of an item exactly w px wide: the focus frame is always
 * reserved, so focusing an item never changes where its title is cut. */
static int
fixedtaskcap(Client *c, int w)
{
	int cap = w - 2 * barframe - 2 * textwidth(" ") - (c->icon ? ICONSIZE + icongap : 0);

	return cap > 1 ? cap : 1;
}

/* fixw > 0: the item is exactly fixw px wide (taskitemw), cap is ignored */
void
drawtask(Monitor *m, Client *c, int *x, int cap, int fixw)
{
	int focused = c == m->sel;
	int urgent = c->isurgent;
	int w, x0 = *x, tx;
	int seltask = urgent ? SchemeTaskUrg : focused ? SchemeTaskSel
		: c->minimized ? SchemeTagEmpty : SchemeTask; /* minimized: dimmed */
	const char *title;

	if (fixw > 0)
		cap = fixedtaskcap(c, fixw);
	title = tasktitle(c, cap);
	w = fixw > 0 ? fixw : taskwidth(c, cap);

	if (focused || urgent) {
		drw_setscheme(drw, scheme[seltask]);
		drw_rect(drw, x0, 0, w, bh, 1, 1);
	}

	tx = x0 + (focused ? barframe : 0);
	drw_setscheme(drw, scheme[seltask]);
	drw_text(drw, tx, 0, textwidth(" "), bh, 0, " ", 0);
	tx += textwidth(" ");
	if (c->icon) {
		drw_icon(drw, tx, (bh - ICONSIZE) / 2, c->icon,
			&scheme[seltask][ColBg]);
		tx += ICONSIZE + icongap;
	}
	drw_text(drw, tx, 0, textwidth(title), bh, 0, title, 0);
	tx += textwidth(title);
	drw_text(drw, tx, 0, textwidth(" "), bh, 0, " ", 0);

	if (focused) {
		setaccent(c->task);
		drawbarframe(x0, w);
	}
	*x = x0 + w;
}

void
drawtasks(Monitor *m, int x, int right)
{
	Client *c, **list;
	Node *t;
	int n = 0, shown, i, j, ntree, avail, total, sepw, cap = 0, hidden = 0, fixw = 0;
	int minpx = 56;

	m->taskn = 0;
	ensuremoncap(m);
	list = m->taskclients;
	/* Same order as on screen: the tiled windows as the container tree
	 * lays them out, then the rest (floating, other viewed tags) in
	 * client-list order. */
	for (t = TREE(m); t; t = nodewalk(t))
		if (t->leaf && (c = t->c) && c->mon == m && ONVIEW(c))
			list[n++] = c;
	ntree = n;
	for (c = m->clients; c; c = c->next) {
		if (!ONVIEW(c))
			continue;
		for (j = 0; j < ntree && list[j] != c; j++)
			;
		if (j == ntree)
			list[n++] = c;
	}
	if (!n)
		return;

	sepw = textwidth("  |  ");
	avail = right - x;
	if (avail <= 0)
		return;

	if (taskitemw > 0) {
		/* Fixed-width items: shrink them all evenly when they don't fit,
		 * and past the minimum drop items behind a +N chip. */
		int minw = minpx + 2 * barframe + 2 * textwidth(" ") + ICONSIZE + icongap;

		fixw = taskitemw;
		if (n * fixw + (n - 1) * sepw > avail)
			fixw = (avail - (n - 1) * sepw) / n;
		if (fixw < minw) {
			shown = n;
			while (shown > 0) {
				char chip[32];
				int t = shown * minw + (shown - 1) * sepw;
				if (shown < n) {
					snprintf(chip, sizeof chip, "+%d", n - shown);
					t += sepw + textwidth(chip);
				}
				if (t <= avail)
					break;
				shown--;
			}
			if (!shown)
				return;
			hidden = n - shown;
			n = shown;
			fixw = minw;
		}
		goto draw;
	}

	total = (n - 1) * sepw;
	for (i = 0; i < n; i++)
		total += taskwidth(list[i], 0);

	if (total > avail) {
		int lo = minpx, hi = 400, best = -1;

		while (lo <= hi) {
			int mid = (lo + hi) / 2, t = (n - 1) * sepw;
			for (i = 0; i < n; i++)
				t += taskwidth(list[i], mid);
			if (t <= avail) {
				best = mid;
				lo = mid + 1;
			} else
				hi = mid - 1;
		}
		if (best >= minpx)
			cap = best;
		else {
			/* Not even minimum titles fit: drop items and show a +N chip. */
			shown = n;
			while (shown > 0) {
				char chip[32];
				int t = (shown - 1) * sepw;
				for (i = 0; i < shown; i++)
					t += taskwidth(list[i], minpx);
				if (shown < n) {
					snprintf(chip, sizeof chip, "+%d", n - shown);
					t += sepw + textwidth(chip);
				}
				if (t <= avail)
					break;
				shown--;
			}
			if (!shown)
				return;
			hidden = n - shown;
			n = shown;
			cap = minpx;
		}
	}

draw:
	shown = n;
	for (i = 0; i < shown; i++) {
		m->taskx[i] = x;
		drawtask(m, list[i], &x, cap, fixw);
		m->taskn = i + 1;
		if (i + 1 < shown || hidden) {
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_text(drw, x, 0, sepw, bh, 0, "  |  ", 0);
			x += sepw;
		}
	}
	/* Right edge of the last task, used by buttonpress' hit test. */
	m->taskx[shown] = x;
	if (hidden) {
		char chip[32];
		snprintf(chip, sizeof chip, "+%d", hidden);
		drw_setscheme(drw, scheme[SchemeIcon]);
		drw_text(drw, x, 0, textwidth(chip), bh, 0, chip, 0);
	}
}

void
drawbar(Monitor *m)
{
	int x, tw = 0, traysw = 0, barw, right;
	unsigned int i, occ = 0, urg = 0, taskocc[MAXTASKS] = {0};
	Client *c;
	Monitor *om;

	m->bardirty = 0;
	if (!m->showbar)
		return;

	if (showsystray && systray && m == systraytomon(m) && !systrayonleft)
		traysw = getsystraywidth();
	resizebarwin(m);
	barw = m->ww - traysw;
	if (barw < 0)
		barw = 0;
	m->barw = barw;
	m->statusx = -1;

	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, barw, bh, 1, 1);

	/* a task is marked occupied/urgent from any monitor */
	for (om = mons; om; om = om->next)
		for (c = om->clients; c; c = c->next)
			if (c->task >= 0 && c->task < MAXTASKS)
				taskocc[c->task] |= c->isurgent ? 3 : 1;
	for (c = m->clients; c; c = c->next) {
		if (c->task != seltask)
			continue;
		/* A window on every tag (e.g. Chrome's screen-sharing indicator,
		 * which asks for _NET_WM_DESKTOP 0xFFFFFFFF) says nothing about
		 * which tags are in use: don't mark them all occupied. */
		if ((c->tags & TAGMASK) != TAGMASK)
			occ |= c->tags;
		if (c->isurgent)
			urg |= c->tags;
	}

	/* Status text (date), left of the systray, and the status blocks
	 * left of it, drawn first so tags can overdraw them, like stock dwm;
	 * the taskbar ends before them. */
	m->blockn = 0;
	right = barw;
	if (m == selmon) {
		tw = textwidth(stext);
		x = barw - tw - 4;
		if (x < 0)
			x = 0;
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_text(drw, x, 0, tw + 8, bh, 0, stext, 0);
		m->statusx = x;
		right = drawblocks(m, x);
		if (m->blockn)
			right -= 6;
	}

	x = 0;
	for (i = 0; i < (unsigned int)ntasks; i++) {
		m->taskcellx[i] = x;
		x += drawtaskcell(m, i, x, taskocc);
	}
	m->taskcellx[ntasks] = x;
	x = drawseparator(x);

	for (i = 0; i < LENGTH(tags); i++) {
		m->tagx[i] = x;
		x += drawtag(m, i, x, occ, urg);
	}
	m->tagx[LENGTH(tags)] = x;
	if (m == dropmon && (dropclick == ClkTaskCell || dropclick == ClkTagBar)) {
		int x0 = dropclick == ClkTaskCell ? m->taskcellx[dropidx] : m->tagx[dropidx];
		int x1 = dropclick == ClkTaskCell ? m->taskcellx[dropidx + 1] : m->tagx[dropidx + 1];

		setaccent(dropclick == ClkTaskCell ? dropidx : seltask);
		drw_rect(drw, x0, 0, x1 - x0, bh, 0, 0);
		drw_rect(drw, x0 + 1, 1, x1 - x0 - 2, bh - 2, 0, 0);
	}

	if (wmmode != ModeNormal)
		x = drawmode(x);
	x = drawseparator(x);

	drawtasks(m, x, right);

	drw_map(drw, m->barwin, 0, 0, barw, bh);
}

/* Redraw m's bar once the queued events are handled: a burst of title,
 * icon or status changes costs one redraw, not one per event. */
void
drawbarlater(Monitor *m)
{
	if (m)
		m->bardirty = 1;
}

void
drawbarsdirty(void)
{
	Monitor *m;

	for (m = mons; m; m = m->next)
		if (m->bardirty)
			drawbar(m);
}

void
drawbars(void)
{
	Monitor *m;

	for (m = mons; m; m = m->next)
		drawbar(m);
	ovdraw();
	/* the launcher's highlight follows the active task's colour */
	lntaskcolorchanged();
}

void
expose(XEvent *e)
{
	Client *c;
	Monitor *m;
	Node *n;
	XExposeEvent *ev = &e->xexpose;

	if (ev->count != 0)
		return;
	if (mnactive && ev->window == mnwin)
		mndraw();
	else if (lnactive && ev->window == lnwin)
		lndraw();
	else if (ovactive && ev->window == ovwin)
		ovdraw();
	else if (cpactive && ev->window == cpwin)
		cpdraw();
	else if ((c = wintoclient(ev->window)) && ev->window == c->title)
		drawtitle(c, c == selmon->sel);
	else if ((n = wintodeco(ev->window, NULL)))
		drawdeco(n);
	else if ((m = wintomon(ev->window))) {
		drawbar(m);
		if (m == selmon)
			updatesystray();
	}
}

void
focus(Client *c)
{
	Monitor *m;

	if (!c || !ISVISIBLE(c)) {
		/* a sticky window follows every tag: after a tag or task
		 * switch it takes the focus only when nothing else can */
		for (c = selmon->stack; c && (!ISVISIBLE(c) || (viewswitch && c->issticky));
		     c = c->snext);
		if (!c)
			for (c = selmon->stack; c && !ISVISIBLE(c); c = c->snext);
	}
	if (c != selmon->sel)
		selnode = NULL; /* focus parent ends with the window */
	if (selmon->sel && selmon->sel != c)
		unfocus(selmon->sel, 0);
	if (c) {
		if (c->mon != selmon)
			selmon = c->mon;
		if (c->isurgent)
			seturgent(c, 0);
		detachstack(c);
		attachstack(c);
		grabbuttons(c, 1);
		setframeborder(c, c->isurgent ? SchemeUrg : SchemeSel);
		selmon->sel = c;
		/* the focus path of the tree leads to c: a tab behind others
		 * becomes the shown one */
		treefocus(c);
		/* XSetInputFocus fails with BadMatch on a window that is not
		 * viewable, and hidden clients have their frame unmapped (another
		 * tag, another tab). Map it before giving it the keyboard, or the
		 * focus falls back to PointerRoot once the old frame is hidden. */
		if (!c->mapped)
			arrange(c->mon);
		setfocus(c);
	} else {
		selmon->sel = NULL;
		XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
		XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
	}
	drawbars();
	if (c)
		drawtitle(c, 1);
	/* showtitlebar 0: the strip follows the focus between containers and
	 * monitors, and shows the focused window's title */
	if (!showtitlebar) {
		for (m = mons; m; m = m->next)
			if (stripowner(m) != m->stripnode)
				arrange(m);
		if (selmon->stripnode)
			drawdeco(selmon->stripnode);
	}
	outlineupdate();
	savestate();
}

/* i3 "focus left/down/up/right". A tiled window moves through the tree:
 * the nearest container split that way (tabbed counts as horizontal,
 * stacked as vertical) with a window on that side, then down its focus
 * path; at the edge it wraps around (focus_wrapping yes). A floating one
 * goes to the nearest floating window that way. */
void
focusdir(const Arg *arg)
{
	Client *c, *best = NULL;
	Node *l, *n;
	int sx, sy, bestscore = 0;

	if (!selmon->sel)
		return;
	if (!selmon->sel->isfloating) {
		if (!(l = selcont()) && !(l = leafof(TREE(selmon), selmon->sel)))
			return;
		if (!(n = nodeneighbour(l, arg->i, 1)) || !(l = nodefocusleaf(n)) || !l->c)
			return;
		focus(l->c);
		restack(selmon);
		return;
	}

	sx = selmon->sel->x + selmon->sel->w / 2;
	sy = selmon->sel->y + selmon->sel->h / 2;
	for (c = selmon->clients; c; c = c->next) {
		int cx, cy, dx, dy, maind, orth, score;

		if (c == selmon->sel || !ISVISIBLE(c) || !c->isfloating)
			continue;
		cx = c->x + c->w / 2;
		cy = c->y + c->h / 2;
		dx = cx - sx;
		dy = cy - sy;
		switch (arg->i) {
		case DirLeft:  if (dx >= 0) continue; maind = -dx; orth = abs(dy); break;
		case DirRight: if (dx <= 0) continue; maind = dx;  orth = abs(dy); break;
		case DirUp:    if (dy >= 0) continue; maind = -dy; orth = abs(dx); break;
		default:       if (dy <= 0) continue; maind = dy;  orth = abs(dx); break;
		}
		score = maind + 2 * orth;
		if (!best || score < bestscore) {
			best = c;
			bestscore = score;
		}
	}
	if (best) {
		focus(best);
		restack(selmon);
	}
}

void
focusmode(const Arg *arg)
{
	Client *c, *cur = selmon->sel;

	if (!cur)
		return;
	for (c = selmon->stack; c; c = c->snext)
		if (c != cur && ISVISIBLE(c) && c->isfloating != cur->isfloating)
			break;
	if (c) {
		focus(c);
		restack(selmon);
	}
}

/* The client of taskbar entry i on selmon, if it is still there. */
static Client *
taskentry(int i)
{
	Client *c, *t;

	if (i < 0 || i >= selmon->taskn || !(c = selmon->taskclients[i]))
		return NULL;
	for (t = selmon->clients; t && t != c; t = t->next);
	return t && ONVIEW(c) ? c : NULL;
}

/* like a Windows taskbar: the focused window minimizes, a minimized one
 * comes back, any other one gets the focus */
static void
taskactivate(Client *c)
{
	if (c->minimized)
		setminimized(c, 0);
	else if (c == selmon->sel)
		setminimized(c, 1);
	else {
		focus(c);
		restack(selmon);
	}
}

static int buttonheld(void);

/* The events a taskbar drag handles; the rest wait in the queue, so the
 * dragged client cannot be unmanaged under it. */
static Bool
taskdragpred(Display *d, XEvent *ev, XPointer arg)
{
	(void)d;
	(void)arg;
	return ev->type == ButtonPress || ev->type == ButtonRelease
		|| ev->type == MotionNotify || ev->type == Expose
		|| ev->type == ConfigureRequest || ev->type == MapRequest
		|| compwants(ev);
}

/* The bar cell under the root position x,y: a task cell or a tag, with the
 * monitor whose bar it is in *mp; ClkRootWin for anything else. */
static int
dropat(int x, int y, Monitor **mp, int *idx)
{
	Monitor *m;
	Arg a = {0};
	unsigned int click, i;

	for (m = mons; m; m = m->next) {
		if (!m->showbar || x < m->barwx || x >= m->barwx + m->barww
		|| y < m->barwy || y >= m->barwy + bh)
			continue;
		click = barclick(m, x - m->barwx, &a);
		if (click == ClkTaskCell)
			*idx = a.i;
		else if (click == ClkTagBar)
			for (i = 0, *idx = 0; i < LENGTH(tags); i++)
				if (a.ui == 1u << i)
					*idx = (int)i;
		if (click == ClkTaskCell || click == ClkTagBar) {
			*mp = m;
			return click;
		}
	}
	*mp = NULL;
	return ClkRootWin;
}

/* Button1 on a taskbar entry. A click is taskactivate(); a drag carries the
 * window to the cell it is dropped on: a tag sends it to that workspace of
 * its task, a task cell to that task (same tags). The bar of another
 * monitor takes it to that monitor too. */
void
taskdrag(const Arg *arg)
{
	int x0, y0, x, y, dragging = 0, click, idx = 0, task;
	unsigned int tags;
	Client *c;
	Monitor *m, *om;
	XEvent ev;

	if (!(c = taskentry(arg->i)))
		return;
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[CurNormal]->cursor, CurrentTime) != GrabSuccess) {
		taskactivate(c);
		return;
	}
	if (!getrootptr(&x0, &y0) || !buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		taskactivate(c);
		return;
	}
	do {
		compifevent(&ev, taskdragpred);
		if (compdragevent(&ev, 0))
			continue;
		switch (ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			break;
		case MotionNotify:
			x = ev.xmotion.x_root;
			y = ev.xmotion.y_root;
			if (!dragging) {
				if (abs(x - x0) < 5 && abs(y - y0) < 5)
					break;
				dragging = 1;
				XChangeActivePointerGrab(dpy, MOUSEMASK,
					cursor[CurMove]->cursor, CurrentTime);
			}
			om = dropmon;
			click = dropat(x, y, &m, &idx);
			if (m != om || click != dropclick || idx != dropidx) {
				dropmon = m;
				dropclick = click;
				dropidx = idx;
				if (om && om != m)
					drawbar(om);
				if (m)
					drawbar(m);
			}
			break;
		}
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	om = dropmon;
	dropmon = NULL;
	dropclick = -1;
	if (om)
		drawbar(om);
	if (!dragging) {
		taskactivate(c);
		return;
	}
	click = dropat(ev.xbutton.x_root, ev.xbutton.y_root, &m, &idx);
	if (click == ClkRootWin)
		return;
	task = click == ClkTaskCell ? idx : c->task;
	tags = click == ClkTagBar ? 1u << idx : c->tags;
	if (m != c->mon)
		sendmon(c, m);
	if (task == c->task && tags == c->tags)
		return;
	c->task = task;
	c->tags = tags;
	focus(NULL);
	arrange(NULL);
}

/* Minimize: hide the window, the layout goes on without it. Restore: it
 * comes back in its place in the window order (floating windows with
 * their geometry, fullscreen ones still fullscreen) and gets the focus. */
void
setminimized(Client *c, int minimized)
{
	minimized = minimized ? 1 : 0;
	if (c->minimized == minimized)
		return;
	c->minimized = minimized;
	setclientstate(c, minimized ? IconicState : NormalState);
	updatenetstate(c);
	if (minimized) {
		if (c->mon->sel == c && c->mon != selmon) {
			Client *s;

			for (s = c->mon->stack; s && !ISVISIBLE(s); s = s->snext);
			c->mon->sel = s;
		}
		focus(NULL);
		arrange(c->mon);
	} else if (ISVISIBLE(c)) {
		focus(c);
		arrange(c->mon);
		restack(c->mon);
	} else {
		arrange(c->mon);
		drawbars();
	}
	savestate();
}

/* A click on a title in a stacked/tabbed strip (arg->v: the client). */
void
focustab(const Arg *arg)
{
	Client *c = (Client *)arg->v;

	if (!c || !ISVISIBLE(c))
		return;
	focus(c);
	restack(selmon);
}

/* there are some broken focus acquiring clients needing extra handling */
void
focusin(XEvent *e)
{
	XFocusChangeEvent *ev = &e->xfocus;

	if (selmon->sel && ev->window != selmon->sel->win)
		setfocus(selmon->sel);
}

void
focusmon(const Arg *arg)
{
	Monitor *m;

	if (!mons->next)
		return;
	if ((m = dirtomon(arg->i)) == selmon)
		return;
	unfocus(selmon->sel, 0);
	selmon = m;
	focus(NULL);
}

void
focusstack(const Arg *arg)
{
	Client *c = NULL, *i;

	if (!selmon->sel || (selmon->sel->isfullscreen && lockfullscreen))
		return;
	if (arg->i > 0) {
		for (c = selmon->sel->next; c && !ISVISIBLE(c); c = c->next);
		if (!c)
			for (c = selmon->clients; c && !ISVISIBLE(c); c = c->next);
	} else {
		for (i = selmon->clients; i != selmon->sel; i = i->next)
			if (ISVISIBLE(i))
				c = i;
		if (!c)
			for (; i; i = i->next)
				if (ISVISIBLE(i))
					c = i;
	}
	if (c) {
		focus(c);
		restack(selmon);
	}
}

/* Put c back at the size the client requested when it was mapped, like i3's
 * floating_enable(): the tiled cell is usually larger than
 * floating_maximum_size, so keeping it left no room to grow in resize mode.
 * The window is centered on its monitor's work area rather than put back at
 * the position it asked for. */
void
floatnatural(Client *c)
{
	Monitor *m = c->mon;
	int x, y, w = c->natw, h = c->nath;

	c->snapped = 0;
	if (w <= 0 || h <= 0) {
		w = c->w;
		h = c->h;
	}
	w = MIN(MIN(w, floatmaxw), m->ww);
	h = MIN(MIN(h, floatmaxh), m->wh);
	x = m->wx + (m->ww - w) / 2;
	y = m->wy + (m->wh - h) / 2;
	resize(c, x, y, w, h, 0);
	/* resize() applies the size hints: re-center at the final size */
	x = m->wx + (m->ww - c->w) / 2;
	y = m->wy + (m->wh - c->h) / 2;
	if (x != c->x || y != c->y)
		resize(c, x, y, c->w, c->h, 0);
}

/* Center c on its monitor's work area. Windows that do not tile always open
 * here, so the position the client asked for is ignored. The size comes from
 * the size hints (a fixed-size prompt must be centered at its hinted size) and
 * resize() may clamp it further; re-center after it ran to keep the final
 * geometry centered. */
void
centerclient(Client *c)
{
	Monitor *m = c->mon;
	int w = c->w, h = c->h, x = c->x, y = c->y;

	if (!m)
		return;
	applysizehints(c, &x, &y, &w, &h, 0);
	w = MIN(w, m->ww);
	h = MIN(h, m->wh);
	x = m->wx + (m->ww - w) / 2;
	y = m->wy + (m->wh - h) / 2;
	resize(c, x, y, w, h, 0);
	x = m->wx + (m->ww - c->w) / 2;
	y = m->wy + (m->wh - c->h) / 2;
	if (x != c->x || y != c->y)
		resize(c, x, y, c->w, c->h, 0);
}

Atom
getatomprop(Client *c, Atom prop)
{
	int format;
	unsigned long nitems, dl;
	unsigned char *p = NULL;
	Atom da, atom = None;

	/* FIXME getatomprop should return the number of items and a pointer to
	 * the stored data instead of this workaround */
	Atom req = XA_ATOM;
	if (prop == xatom[XembedInfo])
		req = xatom[XembedInfo];

	if (XGetWindowProperty(dpy, c->win, prop, 0L, sizeof atom, False, req,
		&da, &format, &nitems, &dl, &p) == Success && p) {
		if (nitems > 0 && format == 32)
			atom = *(long *)p;
		if (da == xatom[XembedInfo] && nitems == 2 && format == 32)
			atom = ((long *)p)[1];
		XFree(p);
	}
	return atom;
}

unsigned int
getsystraywidth()
{
	unsigned int w = 0;
	Client *i;
	if(showsystray && systray)
		for(i = systray->icons; i; w += i->w + systrayspacing, i = i->next) ;
	return w ? w + systrayspacing : 1;
}

int
getrootptr(int *x, int *y)
{
	int di;
	unsigned int dui;
	Window dummy;

	return XQueryPointer(dpy, root, &dummy, &dummy, x, y, &di, &di, &dui);
}

long
getstate(Window w)
{
	int format;
	long result = -1;
	unsigned char *p = NULL;
	unsigned long n, extra;
	Atom real;

	if (XGetWindowProperty(dpy, w, wmatom[WMState], 0L, 2L, False, wmatom[WMState],
		&real, &format, &n, &extra, &p) != Success)
		return -1;
	if (n != 0 && format == 32)
		result = *(long *)p;
	XFree(p);
	return result;
}

int
gettextprop(Window w, Atom atom, char *text, unsigned int size)
{
	char **list = NULL;
	int n;
	XTextProperty name;

	if (!text || size == 0)
		return 0;
	text[0] = '\0';
	if (!XGetTextProperty(dpy, w, &name, atom) || !name.nitems)
		return 0;
	if (name.encoding == XA_STRING) {
		snprintf(text, size, "%s", (char *)name.value);
	} else if (XmbTextPropertyToTextList(dpy, &name, &list, &n) >= Success) {
		if (n > 0 && *list)
			snprintf(text, size, "%s", *list);
		XFreeStringList(list);
	}
	XFree(name.value);
	return 1;
}

void
grabbuttons(Client *c, int focused)
{
	/* numlockmask: read by grabkeys() at startup and on MappingNotify,
	 * not here (a round trip on every focus change) */
	{
		unsigned int i, j;
		unsigned int modifiers[] = { 0, LockMask, numlockmask, numlockmask|LockMask };
		XUngrabButton(dpy, AnyButton, AnyModifier, c->win);
		if (!focused)
			XGrabButton(dpy, AnyButton, AnyModifier, c->win, False,
				BUTTONMASK, GrabModeSync, GrabModeSync, None, None);
		for (i = 0; i < LENGTH(buttons); i++)
			if (buttons[i].click == ClkClientWin)
				for (j = 0; j < LENGTH(modifiers); j++)
					XGrabButton(dpy, buttons[i].button,
						buttons[i].mask | modifiers[j],
						c->win, False, BUTTONMASK,
						GrabModeAsync, GrabModeSync, None, None);
	}
}

void
grabkeys(void)
{
	updatenumlockmask();
	{
		unsigned int i, j, k;
		unsigned int modifiers[] = { 0, LockMask, numlockmask, numlockmask|LockMask };
		int start, end, skip;
		KeySym *syms;

		XUngrabKey(dpy, AnyKey, AnyModifier, root);
		XDisplayKeycodes(dpy, &start, &end);
		syms = XGetKeyboardMapping(dpy, start, end - start + 1, &skip);
		if (!syms)
			return;
		for (k = start; k <= end; k++)
			for (i = 0; i < LENGTH(keys); i++)
				/* skip modifier codes, we do that ourselves */
				if (keys[i].keysym == syms[(k - start) * skip])
					for (j = 0; j < LENGTH(modifiers); j++)
						XGrabKey(dpy, k,
							 keys[i].mod | modifiers[j],
							 root, True,
							 GrabModeAsync, GrabModeAsync);
		XFree(syms);
	}
}

#ifdef XINERAMA
static int
isuniquegeom(XineramaScreenInfo *unique, size_t n, XineramaScreenInfo *info)
{
	while (n--)
		if (unique[n].x_org == info->x_org && unique[n].y_org == info->y_org
		&& unique[n].width == info->width && unique[n].height == info->height)
			return 0;
	return 1;
}
#endif /* XINERAMA */

void
keypress(XEvent *e)
{
	unsigned int i;
	KeySym keysym;
	XKeyEvent *ev;

	drawbarsdirty(); /* bindings may read the bar's layout */
	if (mnactive) {
		mnkey(e);
		return;
	}
	if (lnactive) {
		lnkey(e);
		return;
	}
	if (cpactive) {
		cpkey(e);
		return;
	}
	if (ovactive) {
		ovkey(e);
		return;
	}
	if (renaming >= 0) {
		promptkey(e);
		return;
	}
	ev = &e->xkey;
	keysym = XKeycodeToKeysym(dpy, (KeyCode)ev->keycode, 0);
	if (wmmode != ModeNormal && modekey(e, keysym))
		return;
	for (i = 0; i < LENGTH(keys); i++)
		if (keysym == keys[i].keysym
		&& CLEANMASK(keys[i].mod) == CLEANMASK(ev->state)
		&& keys[i].func)
			keys[i].func(&(keys[i].arg));
}

void
closeclient(Client *c)
{
	if (!c)
		return;
	if (!sendevent(c->win, wmatom[WMDelete], NoEventMask, wmatom[WMDelete], CurrentTime, 0 , 0, 0)) {
		XGrabServer(dpy);
		XSetErrorHandler(xerrordummy);
		XSetCloseDownMode(dpy, DestroyAll);
		XKillClient(dpy, c->win);
		XSync(dpy, False);
		XSetErrorHandler(xerror);
		XUngrabServer(dpy);
	}
}

void
killclient(const Arg *arg)
{
	Node *n, *t;

	/* focus parent: every window of the container */
	if ((n = selcont())) {
		for (t = n; t; ) {
			if (t->leaf && t->c)
				closeclient(t->c);
			/* preorder walk inside n */
			if (t->first)
				t = t->first;
			else {
				while (t != n && !t->next)
					t = t->parent;
				t = t == n ? NULL : t->next;
			}
		}
		return;
	}
	closeclient(selmon->sel);
}

void
manage(Window w, XWindowAttributes *wa, int adopt)
{
	Client *c, *t = NULL, *term = NULL;
	Window trans = None;
	XSetWindowAttributes fwa, twa;
	int th, depth = DefaultDepth(dpy, screen);
	Visual *visual = DefaultVisual(dpy, screen);
	unsigned long fmask = CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask;
	long st[CLIENTSTATE];

	c = ecalloc(1, sizeof(Client));
	c->win = w;
	c->taskcap = -1;
	c->extents[0] = -1; /* nothing published yet */
	c->oldbw = wa->border_width;
	c->bw = borderpx;

	updatetitle(c);
	updateclass(c);
	updateicon(c);
	c->pid = winpid(w);
	if (XGetTransientForHint(dpy, w, &trans) && (t = wintoclient(trans))) {
		c->mon = t->mon;
		c->tags = t->tags;
		c->task = t->task;
	} else {
		c->mon = selmon;
		c->task = seltask;
		applyrules(c);
		if (!adopt)
			layoutclaim(c); /* a placeholder of a loaded layout */
	}
	updatewindowtype(c);
	/* dwm restart: the previous instance left tags, monitor, floating
	 * state and size factor on the window. */
	if (adopt && readclientstate(w, st)) {
		Monitor *m;

		if (st[0] & TAGMASK)
			c->tags = st[0] & TAGMASK;
		for (m = mons; m && m->num != st[1]; m = m->next);
		if (m) {
			c->mon = m;
			if (!(c->tags & TAGMASK))
				c->tags = m->tagset[m->seltags];
		}
		c->isfloating = st[2] ? 1 : 0;
		c->task = st[5] >= 0 && st[5] < ntasks ? (int)st[5] : 0;
		c->minimized = st[6] ? 1 : 0;
	}
	/* sticky (EWMH, also kept across a restart): floating on every tag */
	if (hasnetstate(w, netatom[NetWMStateSticky]))
		c->issticky = c->isfloating = 1;
	/* started from a terminal: it takes the terminal's place */
	if (!adopt && trans == None && (term = swallowterm(c))) {
		c->mon = term->mon;
		c->tags = term->tags;
		c->task = term->task;
	}
	updatemotifhints(c);
	updatesizehints(c);
	th = titlehfor(c, c->isfloating || trans != None || c->isfixed);
	c->th = th;

	/* The frame is the layout unit: X border + title bar + client. */
	c->x = c->oldx = wa->x + wa->border_width - borderpx;
	c->y = c->oldy = wa->y + wa->border_width - borderpx - th;
	c->w = c->oldw = wa->width + 2 * borderpx;
	c->h = c->oldh = wa->height + 2 * borderpx + th;
	if (c->isfloating) {
		c->w = MIN(c->w, floatmaxw);
		c->h = MIN(c->h, floatmaxh);
	}
	if (c->x + c->w > c->mon->wx + c->mon->ww)
		c->x = c->mon->wx + c->mon->ww - c->w;
	if (c->y + c->h > c->mon->wy + c->mon->wh)
		c->y = c->mon->wy + c->mon->wh - c->h;
	c->x = MAX(c->x, c->mon->wx);
	c->y = MAX(c->y, c->mon->wy);
	/* i3 floats a window at the geometry it asked for when it was mapped,
	 * not at the tiled cell it happened to occupy. */
	c->natx = c->x;
	c->naty = c->y;
	c->natw = c->w;
	c->nath = c->h;

	/* A 32-bit (ARGB) client keeps its alpha channel only inside a frame
	 * of the same depth and visual; everything else uses the defaults. */
	if (wa->depth == 32 && wa->visual) {
		c->argb = 1;
		depth = 32;
		visual = wa->visual;
		c->cmap = XCreateColormap(dpy, root, visual, AllocNone);
		fwa.colormap = c->cmap;
		fmask |= CWColormap;
	}
	fwa.override_redirect = True;
	fwa.background_pixel = framepixel(c, scheme[SchemeNorm][ColBorder].pixel);
	fwa.border_pixel = framepixel(c, scheme[SchemeNorm][ColBorder].pixel);
	fwa.event_mask = ButtonPressMask|SubstructureRedirectMask;
	c->frame = XCreateWindow(dpy, root, c->x, c->y,
		c->w - 2 * c->bw, c->h - 2 * c->bw, c->bw,
		depth, InputOutput, visual, fmask, &fwa);

	/* The title bar is drawn by drw at the default depth. */
	twa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
	twa.border_pixel = 0;
	twa.colormap = DefaultColormap(dpy, screen);
	twa.event_mask = ButtonPressMask|ExposureMask;
	c->title = XCreateWindow(dpy, c->frame, 0, 0, c->w - 2 * c->bw,
		MAX(th, 1), 0, DefaultDepth(dpy, screen), InputOutput,
		DefaultVisual(dpy, screen),
		CWBackPixel|CWBorderPixel|CWColormap|CWEventMask, &twa);
	XDefineCursor(dpy, c->title, cursor[CurNormal]->cursor);

	XAddToSaveSet(dpy, w);
	XReparentWindow(dpy, w, c->frame, 0, th);
	XSetWindowBorderWidth(dpy, w, 0);
	XMoveResizeWindow(dpy, w, 0, th, wa->width, wa->height);
	XSelectInput(dpy, w, EnterWindowMask|FocusChangeMask|PropertyChangeMask|StructureNotifyMask);
	grabbuttons(c, 0);

	updatesizehints(c);
	updatewmhints(c);
	if (!c->isfloating)
		c->isfloating = c->oldstate = trans != None || c->isfixed;
	/* A window that does not tile opens centered, whatever position it asked
	 * for. scan() adopts already placed clients on restart: leave them. */
	if (!adopt && !c->isfullscreen && c->isfloating)
		centerclient(c);
	/* Clients that map already fullscreen (players, games): the frame
	 * exists now, so setfullscreen() can cover the monitor. */
	if (getatomprop(c, netatom[NetWMState]) == netatom[NetWMFullscreen])
		setfullscreen(c, 1);
	if (c->isfloating)
		XRaiseWindow(dpy, c->frame);

	attach(c);
	attachstack(c);
	XChangeProperty(dpy, root, netatom[NetClientList], XA_WINDOW, 32, PropModeAppend,
		(unsigned char *) &(c->win), 1);
	setclientstate(c, c->minimized ? IconicState : NormalState);
	if (c->minimized)
		updatenetstate(c);
	if (c->mon == selmon)
		unfocus(selmon->sel, 0);
	c->mon->sel = c;
	if (term)
		swallow(term, c);

	XMapWindow(dpy, c->win);
	if (c->th > 0 && !c->isfullscreen) {
		XMapWindow(dpy, c->title);
		c->titlemapped = 1;
	}
	setframeextents(c->win, c->bw, c->th, c->extents);
	arrange(c->mon); /* showhide() fades the frame in */
	drawtitle(c, c == selmon->sel);
	focus(NULL);
	ipcwindowevent(c, "new");
}

void
mappingnotify(XEvent *e)
{
	XMappingEvent *ev = &e->xmapping;

	XRefreshKeyboardMapping(ev);
	/* grabkeys() also reads numlockmask again, which grabbuttons() uses */
	if (ev->request == MappingKeyboard || ev->request == MappingModifier)
		grabkeys();
}

void
maprequest(XEvent *e)
{
	static XWindowAttributes wa;
	XMapRequestEvent *ev = &e->xmaprequest;

	Client *i;
	if ((i = wintosystrayicon(ev->window))) {
		sendevent(i->win, netatom[Xembed], StructureNotifyMask, CurrentTime, XEMBED_WINDOW_ACTIVATE, 0, systray->win, XEMBED_EMBEDDED_VERSION);
		resizebarwin(selmon);
		updatesystray();
	}

	if (!XGetWindowAttributes(dpy, ev->window, &wa) || wa.override_redirect)
		return;
	if (wintoclient(ev->window))
		return;
	if (isdock(ev->window))
		dockadd(ev->window); /* a panel: not managed */
	else
		manage(ev->window, &wa, 0);
}

void
motionnotify(XEvent *e)
{
	static Monitor *mon = NULL;
	Monitor *m;
	XMotionEvent *ev = &e->xmotion;

	static int rootcur = CurNormal;
	Node *pair[4] = { NULL };
	int cur;

	if (mnactive && ev->window == mnwin) {
		mnmotion(ev);
		return;
	}
	if (ev->window != root)
		return;
	if ((m = recttomon(ev->x_root, ev->y_root, 1, 1)) != mon && mon) {
		unfocus(selmon->sel, 1);
		selmon = m;
		focus(NULL);
	}
	mon = m;
	/* over a gap between tiled windows: the arrow of gapresize() */
	cur = !treegapat(TREE(m), ev->x_root, ev->y_root, pair) ? CurNormal
		: pair[0] ? CurResizeH : CurResizeV;
	if (cur != rootcur) {
		XDefineCursor(dpy, root, cursor[cur]->cursor);
		rootcur = cur;
	}
}

/* Swap two nodes in the tiling order list. */
void
swapclients(Monitor *m, Client *a, Client *b)
{
	Client **pa, **pb, *anext, *bnext;

	if (a == b)
		return;
	for (pa = &m->clients; *pa && *pa != a; pa = &(*pa)->next);
	for (pb = &m->clients; *pb && *pb != b; pb = &(*pb)->next);
	if (!*pa || !*pb)
		return;
	if (a->next == b) {
		*pa = b;
		a->next = b->next;
		b->next = a;
	} else if (b->next == a) {
		*pb = a;
		b->next = a->next;
		a->next = b;
	} else {
		anext = a->next;
		bnext = b->next;
		*pa = b;
		b->next = anext;
		*pb = a;
		a->next = bnext;
	}
}

/* i3 "move left/down/up/right": a floating window moves by 10px, a tiled
 * one through the tree (treemove()). */
void
movedir(const Arg *arg)
{
	Client *c;

	if (!selmon->sel)
		return;
	c = selmon->sel;
	if (c->isfloating) {
		int x = c->x, y = c->y;

		switch (arg->i) {
		case DirLeft:  x -= 10; break;
		case DirRight: x += 10; break;
		case DirUp:    y -= 10; break;
		default:       y += 10; break;
		}
		resize(c, x, y, c->w, c->h, 1);
		return;
	}
	treemove(c, arg->i);
}

void
titleclick(const Arg *arg)
{
	/* i3: dragging the title bar of a floating window moves it; a tiled
	 * window only needs the focus (Mod+drag is bound to movemouse). */
	if (selmon->sel && selmon->sel->isfloating && !selmon->sel->isfullscreen)
		movemouse(arg);
}

/* Wait for the drag's ButtonRelease; false when no button is held any more
 * (a _NET_WM_MOVERESIZE that arrived after a quick click). */
static int
buttonheld(void)
{
	int di;
	unsigned int mask;
	Window dummy;

	if (!XQueryPointer(dpy, root, &dummy, &dummy, &di, &di, &di, &di, &mask))
		return 0;
	return (mask & (Button1Mask|Button2Mask|Button3Mask|Button4Mask|Button5Mask)) != 0;
}

/* Tiled client under the root position x,y on m, other than c. */
static Client *
tiledat(Monitor *m, Client *c, int x, int y)
{
	Client *t;

	for (t = nexttiled(m->clients); t; t = nexttiled(t->next))
		if (t != c && !t->tabhidden
		&& x >= t->x && x < t->x + t->w && y >= t->y && y < t->y + t->h)
			return t;
	return NULL;
}

/* Drag c with the pointer. A floating window (or any window in the floating
 * layout) follows the pointer; a tiled one stays tiled and, on release,
 * swaps places with the tiled window under the pointer, or moves to the
 * monitor under it (i3 drag-to-reposition). The focus outline follows the
 * drop target while dragging. */
/* The events a move/resize drag handles; the rest wait in the queue. */
Bool
dragpred(Display *d, XEvent *ev, XPointer arg)
{
	(void)d;
	(void)arg;
	switch (ev->type) {
	case ButtonPress:
	case ButtonRelease:
	case MotionNotify:
	case Expose:
	case ConfigureRequest:
	case MapRequest:
		return True;
	case GenericEvent:
		return (presentop >= 0 && ev->xcookie.extension == presentop)
			|| compwants(ev);
	}
	return compwants(ev);
}

void
dragmove(Client *c)
{
	int x, y, ocx, ocy, nx, ny, px = 0, py = 0, pending = 0, tiled;
	int snapped = 0, sx = 0, sy = 0, sw2 = 0, sh2 = 0;
	Client *t;
	Monitor *m;
	XEvent ev;

	if (!c || c->isfullscreen) /* no support moving fullscreen windows by mouse */
		return;
	restack(selmon);
	ocx = c->x;
	ocy = c->y;
	tiled = !c->isfloating;
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[CurMove]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!getrootptr(&x, &y) || !buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		switch(ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			continue;
		case MotionNotify:
			if (tiled)
				continue;
			px = ev.xmotion.x_root;
			py = ev.xmotion.y_root;
			pending = 1;
			if (vsyncdefer(c, ev.xmotion.time))
				continue;
			break;
		case GenericEvent:
			if (!vsyncdone(&ev))
				continue;
			break;
		case ButtonRelease: /* the final position is never dropped */
			break;
		default:
			continue;
		}
		if (pending) {
			pending = 0;
			/* dragged out of an edge snap: back to the size it had,
			 * the pointer at the same place across it */
			if (c->snapped) {
				c->snapped = 0;
				ocx = x - (x - c->x) * c->snapw / MAX(1, c->w);
				ocy = c->y;
				if (y - ocy >= c->snaph)
					ocy = y - c->snaph / 2;
				resizeclient(c, ocx, ocy, c->snapw, c->snaph);
			}
			nx = ocx + (px - x);
			ny = ocy + (py - y);
			if ((snapped = snaptarget(c, px, py, &sx, &sy, &sw2, &sh2)))
				snapshow(sx, sy, sw2, sh2);
			else
				snaphide();
			if (abs(selmon->wx - nx) < snap)
				nx = selmon->wx;
			else if (abs((selmon->wx + selmon->ww) - (nx + WIDTH(c))) < snap)
				nx = selmon->wx + selmon->ww - WIDTH(c);
			if (abs(selmon->wy - ny) < snap)
				ny = selmon->wy;
			else if (abs((selmon->wy + selmon->wh) - (ny + HEIGHT(c))) < snap)
				ny = selmon->wy + selmon->wh - HEIGHT(c);
			resize(c, nx, ny, c->w, c->h, 1);
		}
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	snaphide();
	if (snapped && !tiled && c->isfloating && !c->isfullscreen) {
		/* dropped on an edge: half, quarter or the whole work area */
		c->snapx = c->x;
		c->snapy = c->y;
		c->snapw = c->w;
		c->snaph = c->h;
		c->snapped = 1;
		layoutpass++; /* slides there */
		resizeclient(c, sx, sy, sw2, sh2);
		layoutpass--;
	}
	if (tiled) {
		x = ev.xbutton.x_root;
		y = ev.xbutton.y_root;
		m = recttomon(x, y, 1, 1);
		if (m != c->mon) {
			sendmon(c, m);
			selmon = m;
			focus(c);
			restack(m);
		} else if ((t = tiledat(m, c, x, y)))
			treeswap(m, c, t);
		return;
	}
	if ((m = recttomon(c->x, c->y, c->w, c->h)) != selmon) {
		sendmon(c, m);
		selmon = m;
		focus(NULL);
	}
}

/* ---- edge snapping ------------------------------------------------------ */

/* Where a floating window dragged with the pointer at px,py would go when
 * dropped: the pointer on a screen edge gives that half of the work area,
 * near a corner a quarter, on the top edge all of it (inside the outer
 * gaps). 0 when it is not on an edge (or edgesnap is off). */
static int
snaptarget(Client *c, int px, int py, int *x, int *y, int *w, int *h)
{
	Monitor *m = recttomon(px, py, 1, 1);
	int zone = MAX(1, edgesnap), corner = 3 * titleheight;
	int col, row, nearl, nearr, neart, nearb, ax, ay, aw, ah, hw, hh;

	if (!edgesnap || !c->isfloating || c->isfullscreen)
		return 0;
	nearl = px < m->mx + corner;
	nearr = px >= m->mx + m->mw - corner;
	neart = py < m->my + corner;
	nearb = py >= m->my + m->mh - corner;
	/* col, row: -1 left/top half, 1 right/bottom half, 0 all of it */
	if (px < m->mx + zone || px >= m->mx + m->mw - zone) {
		col = px < m->mx + zone ? -1 : 1;
		row = neart ? -1 : nearb ? 1 : 0;
	} else if (py < m->my + zone) {
		row = nearl || nearr ? -1 : 0;
		col = nearl ? -1 : nearr ? 1 : 0;
	} else if (py >= m->my + m->mh - zone && (nearl || nearr)) {
		row = 1;
		col = nearl ? -1 : 1;
	} else
		return 0;
	ax = m->wx + gappo;
	ay = m->wy + gappo;
	aw = m->ww - 2 * gappo;
	ah = m->wh - 2 * gappo;
	hw = (aw - gappx) / 2;
	hh = (ah - gappx) / 2;
	*x = col > 0 ? ax + aw - hw : ax;
	*w = col ? hw : aw;
	*y = row > 0 ? ay + ah - hh : ay;
	*h = row ? hh : ah;
	return *w > 0 && *h > 0;
}

/* The preview of an edge snap: an outline in the accent colour (the
 * focused window's task colour), input-transparent like the focus one. */
static void
snapshow(int x, int y, int w, int h)
{
	static int sx, sy, sw, sh;
	XSetWindowAttributes swa;
	XRectangle r[4];
	int t = 3;
	unsigned long px = taskpixel(selmon->sel ? selmon->sel->task : seltask,
		scheme[SchemeAccent][ColFg].pixel);

	if (!snapwin) {
		swa.override_redirect = True;
		swa.background_pixel = px;
		swa.border_pixel = 0;
		swa.event_mask = NoEventMask;
		snapwin = XCreateWindow(dpy, root, x, y, w, h, 0, CopyFromParent,
			InputOutput, CopyFromParent,
			CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &swa);
		XShapeCombineRectangles(dpy, snapwin, ShapeInput, 0, 0, NULL, 0,
			ShapeSet, Unsorted);
		XStoreName(dpy, snapwin, "dwm-snap");
	}
	if (snapmapped && x == sx && y == sy && w == sw && h == sh)
		return;
	XSetWindowBackground(dpy, snapwin, px);
	XMoveResizeWindow(dpy, snapwin, x, y, w, h);
	r[0] = (XRectangle){ 0, 0, w, t };
	r[1] = (XRectangle){ 0, h - t, w, t };
	r[2] = (XRectangle){ 0, 0, t, h };
	r[3] = (XRectangle){ w - t, 0, t, h };
	XShapeCombineRectangles(dpy, snapwin, ShapeBounding, 0, 0, r, 4,
		ShapeSet, Unsorted);
	XClearWindow(dpy, snapwin);
	if (!snapmapped) {
		XMapRaised(dpy, snapwin);
		snapmapped = 1;
		if (compon && stateready)
			compfadein(snapwin, 1);
	} else
		XRaiseWindow(dpy, snapwin);
	sx = x;
	sy = y;
	sw = w;
	sh = h;
}

static void
snaphide(void)
{
	if (!snapmapped)
		return;
	if (compon && stateready)
		compfadeout(snapwin);
	XUnmapWindow(dpy, snapwin);
	snapmapped = 0;
}

void
movemouse(const Arg *arg)
{
	dragmove(selmon->sel);
}

Client *
nexttiled(Client *c)
{
	for (; c && (c->isfloating || !ISVISIBLE(c)); c = c->next);
	return c;
}

/* One outline edge, in overlay-local coordinates. */
static int
outlineadd(XRectangle *rects, int n, int max, int x, int y, int w, int h)
{
	if (w <= 0 || h <= 0 || n >= max)
		return n;
	if (x < 0 || y < 0 || x + w > SHRT_MAX || y + h > SHRT_MAX)
		return n;
	rects[n].x = x;
	rects[n].y = y;
	rects[n].width = w;
	rects[n].height = h;
	return n + 1;
}

/* Edges of the hollow outline relative to the overlay window. `containerw`
 * is the frame's outer width and `tab` is the focused tab relative to the
 * frame's outer rect (NULL for a plain frame). This is the same geometry as
 * i3-focus-outline's outline_rects(): the top edge stays high over the
 * focused tab and drops to the content top over the inactive tabs, with
 * vertical steps at the tab boundaries. */
static int
outlinerects(XRectangle *rects, int max, int width, int height,
	int containerw, const XRectangle *tab, int t)
{
	int n = 0, tableft, tabright, contenttop, lowery, lefttop, righttop;

	if (width <= 2 * t || height <= 2 * t)
		return 0;

	if (!tab) {
		n = outlineadd(rects, n, max, 0, 0, width, t);
		n = outlineadd(rects, n, max, 0, height - t, width, t);
		n = outlineadd(rects, n, max, 0, t, t, height - 2 * t);
		n = outlineadd(rects, n, max, width - t, t, t, height - 2 * t);
		return n;
	}

	contenttop = t + tab->y + tab->height;
	lowery = contenttop - t;
	tableft = t + tab->x;
	tabright = tableft + tab->width;

	/* Top edge over the focused tab. */
	n = outlineadd(rects, n, max, tableft, 0, tab->width, t);

	if (tab->x > 0) {
		/* Lowered top edge over the inactive tabs on the left and the
		 * step up to the focused tab. */
		n = outlineadd(rects, n, max, 0, lowery, tableft, t);
		n = outlineadd(rects, n, max, tableft - t, 0, t, contenttop);
	}
	if (tab->x + tab->width < containerw) {
		n = outlineadd(rects, n, max, tabright, 0, t, contenttop);
		n = outlineadd(rects, n, max, tabright, lowery,
			width - tabright, t);
	}

	/* The vertical edges start at the level of their adjacent top edge. */
	lefttop = (tab->x > 0) ? lowery : 0;
	righttop = (tab->x + tab->width < containerw) ? lowery : 0;
	n = outlineadd(rects, n, max, 0, lefttop, t, height - lefttop);
	n = outlineadd(rects, n, max, width - t, righttop, t, height - righttop);
	n = outlineadd(rects, n, max, 0, height - t, width, t);

	return n;
}

static void
outlineshape(int width, int height, int containerw, const XRectangle *tab)
{
	XRectangle rects[8];
	int n;

	n = outlinerects(rects, LENGTH(rects), width, height, containerw, tab,
		(int)outlinepx);
	XShapeCombineRectangles(dpy, outlinewin, ShapeBounding, 0, 0,
		rects, n, ShapeSet, Unsorted);
}

/* The box the outline surrounds for c: its frame, plus the title strip
 * above it when c is tiled in a stacked/tabbed container. For a tab, the
 * tab rectangle relative to the box is stored in *tab and 1 returned. */
static int
outlinebox(Client *c, int *x, int *y, int *w, int *h, XRectangle *tab)
{
	Node *l, *p, *ch;
	int k = 0, i = 0, cw;

	if ((p = selcont())) {
		/* focus parent: around the container */
		*x = p->x;
		*y = p->y;
		*w = p->w;
		*h = p->h;
		return 0;
	}
	*x = c->x;
	*y = c->y;
	*w = c->w;
	*h = c->h;
	if (c->isfloating || c->isfullscreen || !c->intab
	|| !(l = leafof(TREE(c->mon), c)) || !(p = l->parent) || !p->decomapped)
		return 0;
	*y = p->y;
	*h = c->y + c->h - p->y;
	/* showtitlebar 0: tabbed, the strip is cut down to this window's tab */
	if (p->layout != Tabbed || p->w < 1)
		return 0;
	for (ch = p->first; ch; ch = ch->next)
		if (ch->present) {
			if (ch == l)
				i = k;
			k++;
		}
	if (!k)
		return 0;
	cw = p->w / k;
	tab->x = i * cw + (p->x - c->x);
	tab->y = 0;
	tab->width = i == k - 1 ? p->w - i * cw : cw;
	tab->height = p->decoh;
	return 1;
}

static void
outlinecreate(void)
{
	XSetWindowAttributes swa;
	int major = 0, minor = 0, eventbase, errorbase;

	if (!outlinepx)
		return;
	if (!XShapeQueryExtension(dpy, &eventbase, &errorbase)) {
		fprintf(stderr, "dwm: XShape missing, focus outline disabled\n");
		return;
	}
	if (!XShapeQueryVersion(dpy, &major, &minor)
	|| major < 1 || (major == 1 && minor < 1)) {
		fprintf(stderr, "dwm: XShape 1.1 (ShapeInput) missing, focus outline disabled\n");
		return;
	}

	swa.override_redirect = True;
	swa.background_pixel = outlinepixel = scheme[SchemeAccent][ColFg].pixel;
	swa.border_pixel = 0;
	swa.event_mask = NoEventMask;
	outlinewin = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, CopyFromParent,
		InputOutput, CopyFromParent,
		CWOverrideRedirect | CWBackPixel | CWBorderPixel | CWEventMask, &swa);
	if (!outlinewin) {
		fprintf(stderr, "dwm: could not create the focus outline window\n");
		return;
	}
	/* Empty input shape: clicks go through the outline to the frame. */
	XShapeCombineRectangles(dpy, outlinewin, ShapeInput, 0, 0, NULL, 0,
		ShapeSet, Unsorted);
	XStoreName(dpy, outlinewin, "dwm-focus-outline");
}

static void
outlinehide(void)
{
	if (outlinewin && outlinemapped) {
		if (ANIMATE)
			compfadeout(outlinewin);
		XUnmapWindow(dpy, outlinewin);
		outlinemapped = 0;
	}
	outlinetabvalid = 0;
}

/* Keep the outline around selmon->sel: its frame's outer rect plus the tab
 * notch, hidden while the client is fullscreen. Only the width of the frame
 * is used, so this works on every monitor and while moving/resizing. */
static void
outlineupdate(void)
{
	XWindowChanges wc;
	XRectangle tab;
	Client *c;
	int hastab, moved = 0, t = (int)outlinepx;
	int x, y, w, h, bx, by, bw, bht;
	unsigned long px;

	if (!outlinewin)
		return;
	c = selmon ? selmon->sel : NULL;
	if (!c || !c->mapped || !ISVISIBLE(c) || c->isfullscreen) {
		outlinehide();
		return;
	}
	/* the colour of the focused window's task */
	px = taskpixel(c->task, scheme[SchemeAccent][ColFg].pixel);
	if (px != outlinepixel) {
		XSetWindowBackground(dpy, outlinewin, px);
		XClearWindow(dpy, outlinewin);
		outlinepixel = px;
	}
	hastab = outlinebox(c, &bx, &by, &bw, &bht, &tab);
	if (bw < 1 || bht < 1 || bw + 2 * t > SHRT_MAX || bht + 2 * t > SHRT_MAX) {
		outlinehide();
		return;
	}

	x = bx - t;
	y = by - t;
	w = bw + 2 * t;
	h = bht + 2 * t;

	if (!outlinemapped || x != outlinex || y != outliney
	|| w != outlinew || h != outlineh || hastab != outlinetabvalid
	|| (hastab && (tab.x != outlinetab.x || tab.y != outlinetab.y
	|| tab.width != outlinetab.width || tab.height != outlinetab.height))) {
		/* moved to another window or reshaped: fades out there, in here */
		moved = outlinemapped && ANIMATE;
		if (moved)
			compfadeout(outlinewin);
		XMoveResizeWindow(dpy, outlinewin, x, y, w, h);
		outlineshape(w, h, bw, hastab ? &tab : NULL);
		outlinex = x;
		outliney = y;
		outlinew = w;
		outlineh = h;
		outlinetabvalid = hastab;
		if (hastab)
			outlinetab = tab;
	}

	if (!outlinemapped) {
		XMapWindow(dpy, outlinewin);
		outlinemapped = 1;
		if (ANIMATE)
			compfadein(outlinewin, 1);
	} else if (moved)
		compfadein(outlinewin, 0);

	/* Stack immediately above the focused frame, so floating windows,
	 * menus and notifications stacked higher stay visible. */
	wc.sibling = c->frame;
	wc.stack_mode = Above;
	XConfigureWindow(dpy, outlinewin, CWSibling | CWStackMode, &wc);
}

void
propertynotify(XEvent *e)
{
	Client *c;
	Window trans;
	XPropertyEvent *ev = &e->xproperty;

	if ((c = wintosystrayicon(ev->window))) {
		if (ev->atom == XA_WM_NORMAL_HINTS) {
			updatesizehints(c);
			updatesystrayicongeom(c, c->w, c->h);
		}
		else
			updatesystrayiconstate(c, ev);
		resizebarwin(selmon);
		updatesystray();
	}

	if ((ev->window == root) && (ev->atom == XA_WM_NAME))
		updatestatus();
	else if ((ev->atom == netatom[NetWMStrutPartial] || ev->atom == netatom[NetWMStrut])
	&& dockremove(ev->window))
		dockadd(ev->window); /* its struts changed */
	else if ((c = wintoclient(ev->window)) && ev->atom == netatom[NetWmIcon]) {
		updateicon(c); /* deleted: the theme icon, if any */
		drawclienttitles(c);
		drawbarlater(c->mon);
	}
	else if (ev->state == PropertyDelete)
		return; /* ignore */
	else if ((c = wintoclient(ev->window))) {
		switch(ev->atom) {
		default: break;
		case XA_WM_TRANSIENT_FOR:
			if (!c->isfloating && (XGetTransientForHint(dpy, c->win, &trans)) &&
				(c->isfloating = (wintoclient(trans)) != NULL))
				arrange(c->mon);
			break;
		case XA_WM_NORMAL_HINTS:
			c->hintsvalid = 0;
			updatesizehints(c);
			/* GCR/gnome-keyring prompts advertise a fixed size after
			 * mapping. A tiled cell is then smaller than the client and
			 * clips the bottom buttons. Float fixed-size windows and
			 * center them at the hinted size. */
			if (c->isfixed) {
				int fw = MIN(c->minw + 2 * c->bw, c->mon->ww);
				int fh = MIN(c->minh + 2 * c->bw + titlehfor(c, 1), c->mon->wh);

				if (!c->isfloating) {
					c->isfloating = 1;
					centerclient(c);
					arrange(c->mon);
				} else if (c->w != fw || c->h != fh) {
					centerclient(c);
					arrange(c->mon);
				}
			}
			break;
		case XA_WM_HINTS:
			updatewmhints(c);
			setframeborder(c, c->isurgent ? SchemeUrg
				: c == selmon->sel ? SchemeSel : SchemeNorm);
			drawclienttitles(c);
			drawbars();
			break;
		}
		/* toolkits set WM_NAME and _NET_WM_NAME together: the second
		 * reads the same title and redraws nothing */
		if ((ev->atom == XA_WM_NAME || ev->atom == netatom[NetWMName])
		&& updatetitle(c)) {
			drawbarlater(c->mon);
			ovdraw();
		}
		if (ev->atom == XA_WM_CLASS) {
			updateclass(c);
			updateicon(c);
			drawclienttitles(c);
			drawbarlater(c->mon);
		}
		if (ev->atom == netatom[NetWMWindowType])
			updatewindowtype(c);
		if (ev->atom == dwmatom[MotifWMHints]) {
			int old = c->notitle;

			updatemotifhints(c);
			if (old != c->notitle) {
				resize(c, c->x, c->y, c->w, c->h, 0);
				arrange(c->mon);
			}
		}
	}
}

void
quit(const Arg *arg)
{
	running = 0;
}

/* Leave run(), clean up (clients go back to the root with their state saved
 * in properties) and exec the dwm binary again: a freshly installed one is
 * picked up through PATH. */
void
restart(const Arg *arg)
{
	restartwm = 1;
	running = 0;
}

/* _DWM_CLIENT_STATE and the EWMH _NET_WM_DESKTOP of one client. Both are
 * kept up to date (not only at restart) so even a crashed dwm can be
 * restored by the next one. */
static void
setclientprops(Client *c, long order)
{
	long st[CLIENTSTATE], desk;

	st[0] = c->tags;
	st[1] = c->mon->num;
	st[2] = c->isfullscreen ? c->oldstate : c->isfloating;
	st[3] = 1000; /* was the tiling share before the container tree */
	st[4] = order;
	st[5] = c->task;
	st[6] = c->minimized;
	/* sticky changes only _NET_WM_DESKTOP: rewrite both */
	st[3] = c->issticky ? 1001 : 1000;
	if (c->statevalid && !memcmp(st, c->savedstate, sizeof st))
		return;
	memcpy(c->savedstate, st, sizeof st);
	c->statevalid = 1;
	XChangeProperty(dpy, c->win, dwmatom[DwmClientState], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)st, CLIENTSTATE);
	desk = (c->tags & TAGMASK) == TAGMASK || c->issticky ? 0xFFFFFFFFL
		: (long)(c->task * NTAGS + ffs((int)c->tags) - 1);
	XChangeProperty(dpy, c->win, netatom[NetWMDesktop], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)&desk, 1);
}

static int
readclientstate(Window w, long *st)
{
	Atom type;
	int format, ok = 0;
	unsigned long n, after;
	unsigned char *p = NULL;

	if (XGetWindowProperty(dpy, w, dwmatom[DwmClientState], 0, CLIENTSTATE,
		False, XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p) {
		/* older dwm: CLIENTSTATE1 without task (0), CLIENTSTATE2
		 * without minimized (0) */
		if (type == XA_CARDINAL && format == 32
		&& (n == CLIENTSTATE || n == CLIENTSTATE2 || n == CLIENTSTATE1)) {
			memset(st, 0, CLIENTSTATE * sizeof(long));
			memcpy(st, p, n * sizeof(long));
			ok = 1;
		}
		XFree(p);
	}
	return ok;
}

/* What monitor m shows inside task t: live for the active task. */
static TaskView
taskviewof(Monitor *m, int t)
{
	TaskView tv;

	if (t != seltask)
		return m->taskview[t];
	tv.tagset[0] = m->tagset[0];
	tv.tagset[1] = m->tagset[1];
	tv.seltags = m->seltags;
	tv.sel = m->sel ? m->sel->win : 0;
	return tv;
}

/* Tasks, monitor tags, layouts, factors and the focused clients on the root
 * window (_DWM_STATE), client tags/task/floating/order on each client, plus
 * the EWMH desktop properties. Only changed values are written. The task
 * labels live in ~/.dwm/tasks (savetasks()). */
void
savestate(void)
{
	static long *prev;
	static size_t prevn;
	static long prevdesk = -1;
	Monitor *m;
	Client *c;
	TaskView tv;
	long *buf, order, desk;
	size_t n, k, nmons = 0;
	int task, treechanged;

	if (!stateready || cleaningup || !selmon)
		return;
	for (m = mons; m; m = m->next)
		nmons++;
	n = STATEHEAD + nmons * (MONSTATE + ntasks * VIEWSTATE);
	buf = ecalloc(n, sizeof(long));
	buf[0] = STATEMAGIC;
	buf[1] = NTAGS;
	buf[2] = nmons;
	buf[3] = selmon->num;
	buf[4] = ntasks;
	buf[5] = seltask;
	buf[6] = prevtask;
	k = STATEHEAD;
	for (m = mons; m; m = m->next) {
		buf[k++] = m->num;
		buf[k++] = m->showbar;
		for (task = 0; task < ntasks; task++) {
			tv = taskviewof(m, task);
			buf[k++] = tv.seltags;
			buf[k++] = tv.tagset[0];
			buf[k++] = tv.tagset[1];
			buf[k++] = (long)tv.sel;
		}
		for (order = 0, c = m->clients; c; c = c->next, order++)
			setclientprops(c, order);
	}
	if (n != prevn || memcmp(buf, prev, n * sizeof(long))) {
		XChangeProperty(dpy, root, dwmatom[DwmState], XA_CARDINAL, 32,
			PropModeReplace, (unsigned char *)buf, n);
		free(prev);
		prev = buf;
		prevn = n;
	} else
		free(buf);
	treechanged = savetrees();
	desk = seltask * NTAGS + curtag(selmon);
	if (desk != prevdesk) {
		XChangeProperty(dpy, root, netatom[NetCurrentDesktop], XA_CARDINAL, 32,
			PropModeReplace, (unsigned char *)&desk, 1);
		prevdesk = desk;
	}
	ipcstatechanged(treechanged);
}

/* A tag's layout from a dwm before the container tree (dwm1/dwm2 state):
 * the layout it showed becomes the layout of its workspace tree. The old
 * layouts were tile, tilev, monocle, tabbed and floating. */
static void
loadtagstate(Monitor *m, unsigned int idx, const long *st)
{
	static const int map[] = { SplitH, SplitV, Stacked, Tabbed, SplitH };
	long l = st[1 + (st[0] & 1)];

	if (l >= 0 && l < (long)LENGTH(map) && m->trees[idx]) {
		m->trees[idx]->layout = map[l];
		if (map[l] == SplitH || map[l] == SplitV)
			m->trees[idx]->lastsplit = map[l];
	}
}

static void
loadview(TaskView *tv, long seltags, long tagset0, long tagset1, long sel)
{
	tv->seltags = seltags & 1;
	if (tagset0 & TAGMASK)
		tv->tagset[0] = tagset0 & TAGMASK;
	if (tagset1 & TAGMASK)
		tv->tagset[1] = tagset1 & TAGMASK;
	tv->sel = (Window)sel;
}

/* Apply _DWM_STATE to the monitors before scan() adopts the clients. The
 * "dwm1" state of a dwm without tasks is read as task 0. */
void
loadstate(void)
{
	Atom type;
	int format, task, savedtasks, v1, tagstate;
	unsigned long n, after, k, monlen, head;
	unsigned char *p = NULL;
	long *st, nmons, i;
	unsigned int t;
	Monitor *m;

	if (XGetWindowProperty(dpy, root, dwmatom[DwmState], 0, 1 << 20, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) != Success || !p)
		return;
	st = (long *)p;
	if (type != XA_CARDINAL || format != 32 || n < STATEHEAD1
	|| (st[0] != STATEMAGIC && st[0] != STATEMAGIC2 && st[0] != STATEMAGIC1)
	|| st[1] != (long)NTAGS
	|| (st[0] != STATEMAGIC1 && (n < STATEHEAD || st[4] < 1 || st[4] > MAXTASKS))) {
		XFree(p);
		return;
	}
	v1 = st[0] == STATEMAGIC1;
	tagstate = st[0] == STATEMAGIC ? 0 : TAGSTATE; /* dwm3: in _DWM_TREE */
	nmons = st[2];
	loadedselmon = (int)st[3];
	savedtasks = v1 ? 1 : (int)st[4];
	head = v1 ? STATEHEAD1 : STATEHEAD;
	monlen = v1 ? MONSTATE1 + TAGSTATE * NTAGS
		: MONSTATE + savedtasks * (VIEWSTATE + tagstate * NTAGS);
	if (!v1) {
		seltask = st[5] >= 0 && st[5] < ntasks ? (int)st[5] : 0;
		prevtask = st[6] >= 0 && st[6] < ntasks ? (int)st[6] : seltask;
	}
	k = head;
	for (i = 0; i < nmons && k + monlen <= n; i++, k += monlen) {
		for (m = mons; m && m->num != st[k]; m = m->next);
		if (!m)
			continue;
		if (v1) {
			loadview(&m->taskview[0], st[k + 1], st[k + 2], st[k + 3], st[k + 4]);
			m->showbar = st[k + 5] ? 1 : 0;
			for (t = 0; t < NTAGS; t++)
				loadtagstate(m, t, st + k + MONSTATE1 + t * TAGSTATE);
		} else {
			const long *vs = st + k + MONSTATE;
			const long *ts = vs + savedtasks * VIEWSTATE;

			m->showbar = st[k + 1] ? 1 : 0;
			for (task = 0; task < savedtasks && task < ntasks; task++) {
				loadview(&m->taskview[task], vs[task * VIEWSTATE],
					vs[task * VIEWSTATE + 1], vs[task * VIEWSTATE + 2],
					vs[task * VIEWSTATE + 3]);
				for (t = 0; tagstate && t < NTAGS; t++)
					loadtagstate(m, task * NTAGS + t,
						ts + (task * NTAGS + t) * TAGSTATE);
			}
		}
		/* the active task's view is the monitor's live state */
		m->tagset[0] = m->taskview[seltask].tagset[0];
		m->tagset[1] = m->taskview[seltask].tagset[1];
		m->seltags = m->taskview[seltask].seltags;
		if (m->num >= 0 && m->num < (int)LENGTH(loadedsel))
			loadedsel[m->num] = m->taskview[seltask].sel;
		updatebarpos(m);
	}
	XFree(p);
}

/* After scan(): give the focus back to the clients focused before. */
static void
restorefocus(void)
{
	Monitor *m;
	Client *c;

	for (m = mons; m; m = m->next) {
		if (m->num < 0 || m->num >= (int)LENGTH(loadedsel) || !loadedsel[m->num])
			continue;
		if ((c = wintoclient(loadedsel[m->num])) && c->mon == m && ISVISIBLE(c)) {
			detachstack(c);
			attachstack(c);
			m->sel = c;
		}
	}
	for (m = mons; m && m->num != loadedselmon; m = m->next);
	if (m)
		selmon = m;
	focus(selmon->sel);
	arrange(NULL);
}

Monitor *
recttomon(int x, int y, int w, int h)
{
	Monitor *m, *r = selmon;
	int a, area = 0;

	for (m = mons; m; m = m->next)
		if ((a = INTERSECT(x, y, w, h, m)) > area) {
			area = a;
			r = m;
		}
	return r;
}

void
removesystrayicon(Client *i)
{
	Client **ii;

	if (!showsystray || !systray || !i)
		return;
	for (ii = &systray->icons; *ii && *ii != i; ii = &(*ii)->next);
	if (*ii)
		*ii = i->next;
	free(i);
}

void
resize(Client *c, int x, int y, int w, int h, int interact)
{
	/* A pure move (same size) must not re-apply size hints or the floating
	 * maximum: doing so made the first mouse motion snap/resize the window.
	 * Keep only the "do not lose the window off-screen" clamp. */
	if (titleh(c) != c->th) {
		/* the title bar appears/disappears (layout, floating, motif
		 * hints): keep the client size, the frame absorbs the change */
		if (w == c->w && h == c->h)
			h += titleh(c) - c->th;
		if (applysizehints(c, &x, &y, &w, &h, interact) || titleh(c) != c->th)
			resizeclient(c, x, y, w, h);
		return;
	}
	if (w == c->w && h == c->h) {
		if (interact) {
			if (x > sw)
				x = sw - w;
			if (y > sh)
				y = sh - h;
			if (x + w < 0)
				x = 0;
			if (y + h < 0)
				y = 0;
		}
		if (x != c->x || y != c->y)
			resizeclient(c, x, y, w, h);
		return;
	}
	/* Limit growth to the floating maximum, but only while the window is
	 * still within it: a window that is already larger (a tiled cell that
	 * was just floated) must not be shrunk by the first resize, and must
	 * stay resizable beyond the maximum. */
	if (c->isfloating && !c->isfullscreen) {
		if (c->w <= floatmaxw)
			w = MIN(w, floatmaxw);
		if (c->h <= floatmaxh)
			h = MIN(h, floatmaxh);
	}
	if (applysizehints(c, &x, &y, &w, &h, interact))
		resizeclient(c, x, y, w, h);
}

void
resizebarwin(Monitor *m) {
	unsigned int w = m->ww;
	if (showsystray && systray && m == systraytomon(m) && !systrayonleft)
		w -= getsystraywidth();
	/* drawbar() calls this on every redraw: only move when it changed */
	if (m->barwx == m->wx && m->barwy == m->by && m->barww == (int)w)
		return;
	m->barwx = m->wx;
	m->barwy = m->by;
	m->barww = (int)w;
	XMoveResizeWindow(dpy, m->barwin, m->wx, m->by, w, bh);
}

void
resizeclient(Client *c, int x, int y, int w, int h)
{
	XWindowChanges wc;
	int th = titleh(c);
	int fw = MAX(1, w - 2 * c->bw);
	int fh = MAX(1, h - 2 * c->bw);
	int cw = fw;
	int ch = MAX(1, fh - th);
	int redraw = (w != c->w || h != c->h || th != c->th);

	c->oldx = c->x; c->x = wc.x = x;
	c->oldy = c->y; c->y = wc.y = y;
	c->oldw = c->w; c->w = wc.width = w;
	c->oldh = c->h; c->h = h;
	wc.width = fw;
	wc.height = fh;
	wc.border_width = c->bw;
	/* a layout change slides the frame there; the mouse moves it at once */
	compslide(c->frame, x, y, w, h, ANIMATE && layoutpass);
	XConfigureWindow(dpy, c->frame, CWX|CWY|CWWidth|CWHeight|CWBorderWidth, &wc);
	c->th = th;
	if (th > 0 && c->title) {
		XMoveResizeWindow(dpy, c->title, 0, 0, fw, th);
		if (!c->titlemapped) {
			XMapWindow(dpy, c->title);
			c->titlemapped = 1;
		}
		if (redraw)
			drawtitle(c, c == selmon->sel);
	} else if (c->title && c->titlemapped) {
		XUnmapWindow(dpy, c->title);
		c->titlemapped = 0;
	}
	XMoveResizeWindow(dpy, c->win, 0, th, cw, ch);
	setframeextents(c->win, c->bw, th, c->extents);
	configure(c);
	/* a drag waits for the server at each step (back-pressure); a layout
	 * pass does not need a round trip per window */
	if (mousedrag)
		XSync(dpy, False);
	if (c == selmon->sel)
		outlineupdate();
}

void
resizerequest(XEvent *e)
{
	XResizeRequestEvent *ev = &e->xresizerequest;
	Client *i;

	if ((i = wintosystrayicon(ev->window))) {
		updatesystrayicongeom(i, ev->width, ev->height);
		resizebarwin(selmon);
		updatesystray();
	}
}

void
resizemouse(const Arg *arg)
{
	dragresize(selmon->sel, 0);
}

/* Resize c with the pointer from `anchor` (RLeft|RTop...), or, when it is
 * 0, from the corner/edge nearest to the pointer. */
void
dragresize(Client *c, int anchor)
{
	int x, y, ocx, ocy, ocw, och, nx, ny, nw, nh, px, py;
	int offx = 0, offy = 0, given = anchor != 0, pending = 0;
	int dl, dr, dt, db, near_left, near_right, near_top, near_bottom, edges;
	Monitor *m;
	XEvent ev;

	if (!c)
		return;
	if (c->isfullscreen) /* no support resizing fullscreen windows by mouse */
		return;
	c->snapped = 0; /* resized: its size is its own now */
	restack(selmon);
	ocx = c->x;
	ocy = c->y;
	ocw = c->w;
	och = c->h;
	if (!getrootptr(&x, &y))
		return;

	/* Which corner/edge did the pointer grab? A click on the 5px frame
	 * border is precise; a Mod+right drag inside the window uses the
	 * nearest corner. */
	dl = x - ocx;
	dr = ocx + ocw - 1 - x;
	dt = y - ocy;
	db = ocy + och - 1 - y;
	near_left = dl <= 10;
	near_right = dr <= 10;
	near_top = dt <= 10;
	near_bottom = db <= 10;
	edges = near_left + near_right + near_top + near_bottom;
	if (anchor) {
		/* given by _NET_WM_MOVERESIZE */
	} else if (edges >= 2) {
		anchor = (near_left ? RLeft : RRight) | (near_top ? RTop : RBottom);
	} else if (edges == 1) {
		anchor = near_left ? RLeft : near_right ? RRight : near_top ? RTop : RBottom;
	} else {
		anchor = (x < ocx + ocw / 2 ? RLeft : RRight)
			| (y < ocy + och / 2 ? RTop : RBottom);
	}

	/* A tiled window keeps tiling: the dragged edges are the borders
	 * between its branch and the neighbours in the nearest containers
	 * split that way (i3), which move with the pointer. */
	if (!c->isfloating) {
		Node *l = leafof(TREE(c->mon), c), *pair[4] = { NULL };

		if (!l)
			return;
		if (anchor & (RLeft | RRight))
			treeedge(l, SplitH, (anchor & RRight) != 0, pair);
		if (anchor & (RTop | RBottom))
			treeedge(l, SplitV, (anchor & RBottom) != 0, pair + 2);
		if (!pair[0] && !pair[2])
			return;
		if (!given) {
			nx = !pair[0] ? x : anchor & RLeft ? ocx : ocx + ocw - 1;
			ny = !pair[2] ? y : anchor & RTop ? ocy : ocy + och - 1;
			XWarpPointer(dpy, None, root, 0, 0, 0, 0, nx, ny);
		}
		treedrag(c, pair);
		return;
	}

	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[CurResize]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}

	/* The moving edges follow the pointer at their current offset. A
	 * dwm binding puts the pointer on the grabbed corner/edge first; a
	 * client's _NET_WM_MOVERESIZE keeps it where the client's drag began. */
	nx = x;
	ny = y;
	if (anchor & RLeft)
		nx = ocx;
	else if (anchor & RRight)
		nx = ocx + ocw - 1;
	if (anchor & RTop)
		ny = ocy;
	else if (anchor & RBottom)
		ny = ocy + och - 1;
	if (given) {
		offx = nx - x;
		offy = ny - y;
	} else
		XWarpPointer(dpy, None, root, 0, 0, 0, 0, nx, ny);

	px = py = 0;
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		switch(ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			continue;
		case MotionNotify:
			px = ev.xmotion.x_root + offx;
			py = ev.xmotion.y_root + offy;
			pending = 1;
			if (vsyncdefer(c, ev.xmotion.time))
				continue;
			break;
		case GenericEvent:
			if (!vsyncdone(&ev))
				continue;
			break;
		case ButtonRelease: /* the final size is never dropped */
			break;
		default:
			continue;
		}
		if (pending) {
			pending = 0;
			nx = ocx;
			ny = ocy;
			nw = ocw;
			nh = och;
			if (anchor & RLeft) {
				nx = px;
				nw = ocx + ocw - nx;
			} else if (anchor & RRight) {
				nw = px - ocx + 1;
			}
			if (anchor & RTop) {
				ny = py;
				nh = ocy + och - ny;
			} else if (anchor & RBottom) {
				nh = py - ocy + 1;
			}
			if (nw < 1)
				nw = 1;
			if (nh < 1)
				nh = 1;
			/* Keep the fixed edge fixed when the moving edge crosses it. */
			if (nw < 2 * c->bw + 1) {
				if (anchor & RLeft)
					nx = ocx + ocw - (2 * c->bw + 1);
				nw = 2 * c->bw + 1;
			}
			if (nh < 2 * c->bw + c->th + 1) {
				if (anchor & RTop)
					ny = ocy + och - (2 * c->bw + c->th + 1);
				nh = 2 * c->bw + c->th + 1;
			}
			resize(c, nx, ny, nw, nh, 1);
		}
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	while (XCheckMaskEvent(dpy, EnterWindowMask, &ev));
	if ((m = recttomon(c->x, c->y, c->w, c->h)) != selmon) {
		sendmon(c, m);
		selmon = m;
		focus(NULL);
	}
}

void
restack(Monitor *m)
{
	Client *c;
	XEvent ev;
	XWindowChanges wc;
	Node *n;

	drawbar(m);
	if (m->sel) {
		if (m->sel->isfullscreen) {
			/* Fullscreen must cover the bar. */
			XRaiseWindow(dpy, m->sel->frame);
		} else {
			/* Tiled group: directly below the bar, in stack order,
			 * then the title strips of stacked/tabbed containers
			 * (the focus outline sits right above the focused frame
			 * and must cover the edge of its strip). */
			wc.stack_mode = Below;
			wc.sibling = m->barwin;
			for (c = m->stack; c; c = c->snext)
				if (!c->isfloating && ISVISIBLE(c)) {
					XConfigureWindow(dpy, c->frame, CWSibling|CWStackMode, &wc);
					wc.sibling = c->frame;
				}
			for (n = TREE(m); n; n = nodewalk(n))
				if (n->decomapped) {
					XConfigureWindow(dpy, n->deco, CWSibling|CWStackMode, &wc);
					wc.sibling = n->deco;
				}
			/* Floating group: above the tiled group, below the bar;
			 * the selected window on top. */
			wc.stack_mode = Below;
			wc.sibling = m->barwin;
			for (c = m->stack; c; c = c->snext)
				if (c != m->sel && ISVISIBLE(c) && c->isfloating) {
					XConfigureWindow(dpy, c->frame, CWSibling|CWStackMode, &wc);
					wc.sibling = c->frame;
				}
			if (m->sel->isfloating) {
				wc.sibling = m->barwin;
				wc.stack_mode = Below;
				XConfigureWindow(dpy, m->sel->frame, CWSibling|CWStackMode, &wc);
			}
		}
	}
	XSync(dpy, False);
	while (XCheckMaskEvent(dpy, EnterWindowMask, &ev));
	outlineupdate();
}

/* SIGHUP restarts dwm in place, SIGTERM/SIGINT quit through cleanup(), so
 * clients are reparented back to the root and keep their state. The handler
 * only records the signal and wakes run() through a self-pipe. */
static void
sighandler(int sig)
{
	int saved = errno;

	pendingsig = sig;
	if (sigpipe[1] != -1 && write(sigpipe[1], "", 1) == -1) {
		/* pipe full: a wake-up is already pending */
	}
	errno = saved;
}

static void
handlesignals(void)
{
	int sig = pendingsig;

	pendingsig = 0;
	if (sig == SIGHUP)
		restart(NULL);
	else if (sig == SIGTERM || sig == SIGINT)
		quit(NULL);
}

void
run(void)
{
	XEvent ev;
	fd_set fds;
	char buf[64];
	int xfd = ConnectionNumber(dpy), maxfd, ms, thumbwait, bms;
	struct timeval tv;

	/* main event loop */
	XSync(dpy, False);
	maxfd = MAX(xfd, sigpipe[0]);
	while (running) {
		while (running && XPending(dpy)) {
			XNextEvent(dpy, &ev);
			if (compevent(&ev))
				continue;
			if (ev.type < LASTEvent && handler[ev.type])
				handler[ev.type](&ev); /* call handler */
			/* a Present event the compositor read but did not take */
			if (ev.type == GenericEvent && ev.xcookie.data)
				XFreeEventData(dpy, &ev.xcookie);
		}
		if (pendingsig)
			handlesignals();
		if (!running)
			break;
		drawbarsdirty();
		/* everything queued is handled: refresh the overview's
		 * thumbnails (30 times a second at most), show it, then wait
		 * for more (or the next frame of a fade) */
		thumbwait = -1;
		if (ovactive && thumbsdirty && ovthh) {
			if ((thumbwait = 33 - (int)(nowms() - ovthumbsdrawn)) <= 0) {
				ovdrawthumbs();
				thumbwait = -1;
			}
		}
		comppaint();
		if (XPending(dpy))
			continue;
		ms = comptimeout();
		if (thumbwait > 0 && (ms < 0 || thumbwait < ms))
			ms = thumbwait;
		if ((bms = blocktimeout()) >= 0 && (ms < 0 || bms < ms))
			ms = bms;
		tv.tv_sec = ms / 1000;
		tv.tv_usec = (ms % 1000) * 1000;
		FD_ZERO(&fds);
		FD_SET(xfd, &fds);
		if (sigpipe[0] != -1)
			FD_SET(sigpipe[0], &fds);
		if (select(blockfds(&fds, ipcfds(&fds, maxfd)) + 1, &fds, NULL, NULL,
			ms >= 0 ? &tv : NULL) == -1) {
			if (errno == EINTR)
				continue;
			die("dwm: select:");
		}
		blockhandle(&fds); /* status blocks: output, and those due */
		if (sigpipe[0] != -1 && FD_ISSET(sigpipe[0], &fds))
			while (read(sigpipe[0], buf, sizeof buf) > 0);
		/* commands may queue X events: the loop reads them before the
		 * next select() */
		ipchandle(&fds);
	}
}

void
scan(void)
{
	unsigned int i, num;
	Window d1, d2, *wins = NULL;
	XWindowAttributes wa;

	if (XQueryTree(dpy, root, &d1, &d2, &wins, &num)) {
		Window *cand = ecalloc(num ? num : 1, sizeof(Window));
		long *order = ecalloc(num ? num : 1, sizeof(long)), st[CLIENTSTATE], to;
		unsigned int n = 0, j;
		Window tw;

		for (i = 0; i < num; i++) {
			if (!XGetWindowAttributes(dpy, wins[i], &wa)
			|| wa.override_redirect || XGetTransientForHint(dpy, wins[i], &d1))
				continue;
			if (wa.map_state == IsViewable && isdock(wins[i])) {
				dockadd(wins[i]);
				continue;
			}
			/* A previous reparenting WM may leave a NormalState client
			 * unmapped when its frame was destroyed (dwm restart). Manage
			 * it so it gets a frame/title and is mapped again. */
			if (wa.map_state == IsViewable || getstate(wins[i]) == IconicState
			|| getstate(wins[i]) == NormalState) {
				cand[n] = wins[i];
				order[n++] = readclientstate(wins[i], st) ? st[4] : LONG_MAX;
			}
		}
		/* attach() prepends, so manage the last client of the saved order
		 * first; clients without a saved order go to the end. */
		for (i = 1; i < n; i++)
			for (j = i; j > 0 && order[j - 1] < order[j]; j--) {
				to = order[j]; order[j] = order[j - 1]; order[j - 1] = to;
				tw = cand[j]; cand[j] = cand[j - 1]; cand[j - 1] = tw;
			}
		for (i = 0; i < n; i++)
			if (XGetWindowAttributes(dpy, cand[i], &wa))
				manage(cand[i], &wa, 1);
		free(cand);
		free(order);
		for (i = 0; i < num; i++) { /* now the transients */
			if (!XGetWindowAttributes(dpy, wins[i], &wa))
				continue;
			if (XGetTransientForHint(dpy, wins[i], &d1)
			&& (wa.map_state == IsViewable || getstate(wins[i]) == IconicState
			|| getstate(wins[i]) == NormalState))
				manage(wins[i], &wa, 1);
		}
		if (wins)
			XFree(wins);
	}
}

void
sendmon(Client *c, Monitor *m)
{
	if (c->mon == m)
		return;
	unfocus(c, 1);
	treeforget(c);
	detach(c);
	detachstack(c);
	c->mon = m;
	c->tags = m->tagset[m->seltags]; /* assign tags of target monitor */
	attach(c);
	attachstack(c);
	if (c->isfullscreen)
		resizeclient(c, m->mx, m->my, m->mw, m->mh);
	focus(NULL);
	arrange(NULL);
}

void
setclientstate(Client *c, long state)
{
	long data[] = { state, None };

	XChangeProperty(dpy, c->win, wmatom[WMState], wmatom[WMState], 32,
		PropModeReplace, (unsigned char *)data, 2);
}

int
sendevent(Window w, Atom proto, int mask, long d0, long d1, long d2, long d3, long d4)
{
	int n;
	Atom *protocols, mt;
	int exists = 0;
	XEvent ev;

	if (proto == wmatom[WMTakeFocus] || proto == wmatom[WMDelete]) {
		mt = wmatom[WMProtocols];
		if (XGetWMProtocols(dpy, w, &protocols, &n)) {
			while (!exists && n--)
				exists = protocols[n] == proto;
			XFree(protocols);
		}
	}
	else {
		exists = True;
		mt = proto;
	}

	if (exists) {
		ev.type = ClientMessage;
		ev.xclient.window = w;
		ev.xclient.message_type = mt;
		ev.xclient.format = 32;
		ev.xclient.data.l[0] = d0;
		ev.xclient.data.l[1] = d1;
		ev.xclient.data.l[2] = d2;
		ev.xclient.data.l[3] = d3;
		ev.xclient.data.l[4] = d4;
		XSendEvent(dpy, w, False, mask, &ev);
	}
	return exists;
}

void
setfocus(Client *c)
{
	if (!c->neverfocus)
		XSetInputFocus(dpy, c->win, RevertToPointerRoot, CurrentTime);
	XChangeProperty(dpy, root, netatom[NetActiveWindow], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *)&c->win, 1);
	sendevent(c->win, wmatom[WMTakeFocus], NoEventMask, wmatom[WMTakeFocus], CurrentTime, 0, 0, 0);
}

void
setfullscreen(Client *c, int fullscreen)
{
	if (fullscreen && !c->isfullscreen) {
		c->isfullscreen = 1;
		updatenetstate(c);
		c->oldstate = c->isfloating;
		c->oldbw = c->bw;
		c->bw = 0;
		c->isfloating = 1;
		XSetWindowBorderWidth(dpy, c->frame, 0);
		resizeclient(c, c->mon->mx, c->mon->my, c->mon->mw, c->mon->mh);
		XRaiseWindow(dpy, c->frame);
	} else if (!fullscreen && c->isfullscreen) {
		c->isfullscreen = 0;
		updatenetstate(c);
		c->isfloating = c->oldstate;
		c->bw = c->oldbw;
		XSetWindowBorderWidth(dpy, c->frame, c->bw);
		c->x = c->oldx;
		c->y = c->oldy;
		c->w = c->oldw;
		c->h = c->oldh;
		resizeclient(c, c->x, c->y, c->w, c->h);
		drawtitle(c, c == selmon->sel);
		arrange(c->mon);
	}
	if (c == selmon->sel)
		outlineupdate();
}

void
setmode(const Arg *arg)
{
	int newmode = (wmmode == arg->i) ? ModeNormal : arg->i;

	if (wmmode == ModeNormal && newmode != ModeNormal)
		grabmodekeys(1);
	else if (wmmode != ModeNormal && newmode == ModeNormal)
		grabmodekeys(0);
	wmmode = newmode;
	drawbars();
	savestate(); /* the mode event */
}

/* While a mode is active, bare arrows/Return/Escape are passive grabs on the
 * root; otherwise the focused client receives them and the mode never sees
 * them.  Shift is grabbed for the 50px move step, and the lock bits keep the
 * grabs working with CapsLock/NumLock. */
static void
grabmodekeys(int grab)
{
	static const KeySym syms[] = {
		XK_Left, XK_Right, XK_Up, XK_Down,
		XK_j, XK_k, XK_l, XK_semicolon,
		XK_Escape, XK_Return
	};
	unsigned int mods[] = {
		0, ShiftMask, LockMask, numlockmask,
		LockMask | numlockmask,
		ShiftMask | LockMask,
		ShiftMask | numlockmask,
		ShiftMask | LockMask | numlockmask
	};
	unsigned int i, j;
	KeyCode code;

	for (i = 0; i < LENGTH(syms); i++) {
		if (!(code = XKeysymToKeycode(dpy, syms[i])))
			continue;
		for (j = 0; j < LENGTH(mods); j++) {
			if (grab)
				XGrabKey(dpy, code, mods[j], root, True,
					GrabModeAsync, GrabModeAsync);
			else
				XUngrabKey(dpy, code, mods[j], root);
		}
	}
	XSync(dpy, False);
}

/* i3's "resize grow/shrink width/height" for a tiled window: the nearest
 * container split that way (SplitH for the width, SplitV for the height)
 * with another window in it gives the window's branch 2 percentage points
 * more or less of it; the others keep their proportions. */
static void
resizetiled(Client *c, int dw, int dh)
{
	Node *n, *p, *ch;
	int split = dw ? SplitH : SplitV, dir = dw ? dw : dh, k;
	float total, share, rest;

	if (!(n = leafof(TREE(c->mon), c)))
		return;
	for (; n->parent; n = n->parent) {
		p = n->parent;
		if (p->layout != split)
			continue;
		for (k = 0, total = 0, ch = p->first; ch; ch = ch->next)
			if (ch->present) {
				k++;
				total += ch->fact;
			}
		if (k >= 2)
			break;
	}
	if (!n->parent || total <= 0)
		return;
	rest = total - n->fact;
	share = n->fact / total + 0.02f * dir;
	share = MAX(0.05f, MIN(0.95f, share));
	n->fact = MAX(0.01f, MIN(100.0f, share * rest / (1 - share)));
	arrange(c->mon);
}

int
modekey(XEvent *e, KeySym keysym)
{
	Client *c = selmon->sel;
	int shift = (e->xkey.state & ShiftMask) != 0;
	int step = 10;
	Arg a;

	if (keysym == XK_Escape || keysym == XK_Return
	|| (keysym == XK_r && CLEANMASK(e->xkey.state) == MODKEY)
	|| (keysym == XK_m && CLEANMASK(e->xkey.state) == MODKEY)) {
		wmmode = ModeNormal;
		grabmodekeys(0);
		drawbars();
		savestate();
		return 1;
	}
	if (!c)
		return 1;

	if (wmmode == ModeResize) {
		if (c->isfullscreen)
			return 1;
		if (c->isfloating) {
			int x = c->x, y = c->y, w = c->w, h = c->h;

			switch (keysym) {
			case XK_Left:  case XK_j: w = MAX(1, w - step); break;
			case XK_Right: case XK_semicolon: w = MAX(1, w + step); break;
			case XK_Up:    case XK_l: h = MAX(1, h - step); break;
			case XK_Down:  case XK_k: h = MAX(1, h + step); break;
			default: return 1;
			}
			resize(c, x, y, w, h, 1);
		} else {
			switch (keysym) {
			case XK_Left:  case XK_j: resizetiled(c, -1, 0); break;
			case XK_Right: case XK_semicolon: resizetiled(c, 1, 0); break;
			case XK_Up:    case XK_l: resizetiled(c, 0, -1); break;
			case XK_Down:  case XK_k: resizetiled(c, 0, 1); break;
			default: return 1;
			}
		}
		drawbars();
		return 1;
	}

	if (wmmode == ModeMove) {
		if (keysym != XK_Left && keysym != XK_Right && keysym != XK_Up && keysym != XK_Down)
			return 1;
		if (shift)
			step = 50;
		if (c->isfloating) {
			int x = c->x, y = c->y;

			switch (keysym) {
			case XK_Left:  x -= step; break;
			case XK_Right: x += step; break;
			case XK_Up:    y -= step; break;
			default:       y += step; break;
			}
			resize(c, x, y, c->w, c->h, 1);
		} else {
			a.i = keysym == XK_Left ? DirLeft : keysym == XK_Right ? DirRight
				: keysym == XK_Up ? DirUp : DirDown;
			movedir(&a);
		}
		return 1;
	}
	return 1;
}

void
setup(void)
{
	int i;
	XSetWindowAttributes wa;
	Atom utf8string;
	struct sigaction sa;

	/* do not transform children into zombies when they terminate */
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_NOCLDSTOP | SA_NOCLDWAIT | SA_RESTART;
	sa.sa_handler = SIG_IGN;
	sigaction(SIGCHLD, &sa, NULL);

	/* clean up any zombies (inherited from .xinitrc etc) immediately */
	while (waitpid(-1, NULL, WNOHANG) > 0);

	/* SIGHUP restarts, SIGTERM/SIGINT quit cleanly (see sighandler()) */
	if (pipe(sigpipe) == -1)
		die("dwm: pipe:");
	for (i = 0; i < 2; i++) {
		fcntl(sigpipe[i], F_SETFD, FD_CLOEXEC);
		fcntl(sigpipe[i], F_SETFL, fcntl(sigpipe[i], F_GETFL) | O_NONBLOCK);
	}
	sigemptyset(&sa.sa_mask);
	sa.sa_flags = SA_RESTART;
	sa.sa_handler = sighandler;
	sigaction(SIGHUP, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);

	/* task labels (~/.dwm/tasks), before the monitors are created */
	loadtasks();
	rulesload();

	/* init screen */
	screen = DefaultScreen(dpy);
	sw = DisplayWidth(dpy, screen);
	sh = DisplayHeight(dpy, screen);
	root = RootWindow(dpy, screen);
	drw = drw_create(dpy, screen, root, sw, sh);
	if (!drw_fontset_create(drw, fonts, LENGTH(fonts)))
		die("no fonts could be loaded.");
	lrpad = drw->fonts->h;
	bh = MAX(barheight, drw->fonts->h + 2);
	updategeom();
	/* init atoms */
	utf8string = XInternAtom(dpy, "UTF8_STRING", False);
	wmatom[WMProtocols] = XInternAtom(dpy, "WM_PROTOCOLS", False);
	wmatom[WMDelete] = XInternAtom(dpy, "WM_DELETE_WINDOW", False);
	wmatom[WMState] = XInternAtom(dpy, "WM_STATE", False);
	wmatom[WMTakeFocus] = XInternAtom(dpy, "WM_TAKE_FOCUS", False);
	wmatom[WMChangeState] = XInternAtom(dpy, "WM_CHANGE_STATE", False);
	netatom[NetActiveWindow] = XInternAtom(dpy, "_NET_ACTIVE_WINDOW", False);
	netatom[NetSupported] = XInternAtom(dpy, "_NET_SUPPORTED", False);
	netatom[NetSystemTray] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_S0", False);
	netatom[NetSystemTrayOP] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_OPCODE", False);
	netatom[NetSystemTrayOrientation] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_ORIENTATION", False);
	netatom[NetSystemTrayOrientationHorz] = XInternAtom(dpy, "_NET_SYSTEM_TRAY_ORIENTATION_HORZ", False);
	netatom[NetWMName] = XInternAtom(dpy, "_NET_WM_NAME", False);
	netatom[NetWMState] = XInternAtom(dpy, "_NET_WM_STATE", False);
	netatom[NetWMCheck] = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False);
	netatom[NetWMFullscreen] = XInternAtom(dpy, "_NET_WM_STATE_FULLSCREEN", False);
	netatom[NetWMWindowType] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE", False);
	netatom[NetWMWindowTypeDialog] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DIALOG", False);
	netatom[NetClientList] = XInternAtom(dpy, "_NET_CLIENT_LIST", False);
	netatom[NetDwmTab] = XInternAtom(dpy, "_DWM_TAB", False);
	netatom[NetWmIcon] = XInternAtom(dpy, "_NET_WM_ICON", False);
	netatom[NetWMDesktop] = XInternAtom(dpy, "_NET_WM_DESKTOP", False);
	netatom[NetCurrentDesktop] = XInternAtom(dpy, "_NET_CURRENT_DESKTOP", False);
	netatom[NetNumberOfDesktops] = XInternAtom(dpy, "_NET_NUMBER_OF_DESKTOPS", False);
	netatom[NetDesktopNames] = XInternAtom(dpy, "_NET_DESKTOP_NAMES", False);
	netatom[NetCloseWindow] = XInternAtom(dpy, "_NET_CLOSE_WINDOW", False);
	netatom[NetWMMoveResize] = XInternAtom(dpy, "_NET_WM_MOVERESIZE", False);
	netatom[NetFrameExtents] = XInternAtom(dpy, "_NET_FRAME_EXTENTS", False);
	netatom[NetRequestFrameExtents] = XInternAtom(dpy, "_NET_REQUEST_FRAME_EXTENTS", False);
	netatom[NetWMStateDemandsAttention] = XInternAtom(dpy, "_NET_WM_STATE_DEMANDS_ATTENTION", False);
	netatom[NetWMStateHidden] = XInternAtom(dpy, "_NET_WM_STATE_HIDDEN", False);
	netatom[NetWMWindowTypeUtility] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_UTILITY", False);
	netatom[NetWMWindowTypeSplash] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_SPLASH", False);
	netatom[NetWMWindowTypeToolbar] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_TOOLBAR", False);
	netatom[NetWMWindowTypeNotification] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_NOTIFICATION", False);
	netatom[NetWMStateSticky] = XInternAtom(dpy, "_NET_WM_STATE_STICKY", False);
	netatom[NetWMWindowTypeDock] = XInternAtom(dpy, "_NET_WM_WINDOW_TYPE_DOCK", False);
	netatom[NetWMStrut] = XInternAtom(dpy, "_NET_WM_STRUT", False);
	netatom[NetWMStrutPartial] = XInternAtom(dpy, "_NET_WM_STRUT_PARTIAL", False);
	netatom[NetWMPid] = XInternAtom(dpy, "_NET_WM_PID", False);
	dwmatom[DwmSwallowed] = XInternAtom(dpy, "_DWM_SWALLOWED", False);
	dwmatom[MotifWMHints] = XInternAtom(dpy, "_MOTIF_WM_HINTS", False);
	dwmatom[DwmClientState] = XInternAtom(dpy, "_DWM_CLIENT_STATE", False);
	dwmatom[DwmState] = XInternAtom(dpy, "_DWM_STATE", False);
	dwmatom[DwmTree] = XInternAtom(dpy, "_DWM_TREE", False);
	xatom[Manager] = XInternAtom(dpy, "MANAGER", False);
	xatom[Xembed] = XInternAtom(dpy, "_XEMBED", False);
	xatom[XembedInfo] = XInternAtom(dpy, "_XEMBED_INFO", False);
	/* init cursors */
	cursor[CurNormal] = drw_cur_create(drw, XC_left_ptr);
	cursor[CurResize] = drw_cur_create(drw, XC_sizing);
	cursor[CurMove] = drw_cur_create(drw, XC_fleur);
	cursor[CurResizeH] = drw_cur_create(drw, XC_sb_h_double_arrow);
	cursor[CurResizeV] = drw_cur_create(drw, XC_sb_v_double_arrow);
	/* init appearance */
	scheme = ecalloc(LENGTH(colors), sizeof(Clr *));
	for (i = 0; i < LENGTH(colors); i++)
		scheme[i] = drw_scm_create(drw, colors[i], 3);
	/* monitors' tags and workspace trees from a previous dwm (restart) */
	loadstate();
	loadtrees();
	/* init focus outline */
	outlinecreate();
	/* init system tray */
	updatesystray();
	/* init bars */
	updatebars();
	updatestatus();
	updatesystray(); /* again, now above the bars */
	/* supporting window for NetWMCheck */
	vsyncinit();
	wmcheckwin = XCreateSimpleWindow(dpy, root, 0, 0, 1, 1, 0, 0, 0);
	XChangeProperty(dpy, wmcheckwin, netatom[NetWMCheck], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *) &wmcheckwin, 1);
	XChangeProperty(dpy, wmcheckwin, netatom[NetWMName], utf8string, 8,
		PropModeReplace, (unsigned char *) "dwm", 3);
	/* the session scripts signal this pid (restart/exit) */
	{
		long pid = getpid();

		XChangeProperty(dpy, wmcheckwin, XInternAtom(dpy, "_NET_WM_PID", False),
			XA_CARDINAL, 32, PropModeReplace, (unsigned char *)&pid, 1);
	}
	XChangeProperty(dpy, root, netatom[NetWMCheck], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *) &wmcheckwin, 1);
	/* the compositor owns _NET_WM_CM_Sn through wmcheckwin */
	compinit();
	/* EWMH support per view */
	XChangeProperty(dpy, root, netatom[NetSupported], XA_ATOM, 32,
		PropModeReplace, (unsigned char *) netatom, NetLast);
	XDeleteProperty(dpy, root, netatom[NetClientList]);
	/* EWMH desktops: one per tag of every task */
	updatedesktops();
	/* input method for the task label prompt (dead keys, UTF-8) */
	if (XSetLocaleModifiers("") && (xim = XOpenIM(dpy, NULL, NULL, NULL)))
		xic = XCreateIC(xim, XNInputStyle, XIMPreeditNothing | XIMStatusNothing,
			XNClientWindow, root, XNFocusWindow, root, NULL);
	/* select events */
	wa.cursor = cursor[CurNormal]->cursor;
	wa.event_mask = SubstructureRedirectMask|SubstructureNotifyMask
		|ButtonPressMask|PointerMotionMask|EnterWindowMask
		|LeaveWindowMask|StructureNotifyMask|PropertyChangeMask;
	XChangeWindowAttributes(dpy, root, CWEventMask|CWCursor, &wa);
	XSelectInput(dpy, root, wa.event_mask);
	grabkeys();
	ipcsetup();
	focus(NULL);
}

void
seturgent(Client *c, int urg)
{
	XWMHints *wmh;

	c->isurgent = urg;
	/* i3's client.urgent border, but keep the focused border on the selection. */
	if (c->frame) {
		int focused = c == selmon->sel;

		setframeborder(c, urg ? SchemeUrg : focused ? SchemeSel : SchemeNorm);
		drawclienttitles(c);
	}
	updatenetstate(c);
	/* a client without WM_HINTS (EWMH demands-attention) gets them, so
	 * pagers that only read the ICCCM urgency see it too */
	if (!(wmh = XGetWMHints(dpy, c->win)) && !(wmh = XAllocWMHints()))
		return;
	wmh->flags = urg ? (wmh->flags | XUrgencyHint) : (wmh->flags & ~XUrgencyHint);
	XSetWMHints(dpy, c->win, wmh);
	XFree(wmh);
}

void
showhide(Client *c)
{
	if (!c)
		return;
	/* a tiled window behind another tab of its container stays hidden */
	if (ISVISIBLE(c) && (c->isfloating || !c->tabhidden)) {
		/* show clients top down */
		XMoveResizeWindow(dpy, c->frame, c->x, c->y,
			c->w - 2 * c->bw, c->h - 2 * c->bw);
		/* Composited, the map paints the frame's background once, then
		 * it is None: a client that unmaps or destroys its window leaves
		 * its last image in the frame for the fade-out. */
		if (compon && !c->mapped)
			XSetWindowBackground(dpy, c->frame,
				framepixel(c, scheme[SchemeNorm][ColBorder].pixel));
		XMapWindow(dpy, c->frame);
		if (compon)
			XSetWindowBackgroundPixmap(dpy, c->frame, None);
		/* opened, its tag shown, restored, or its tab selected */
		if (!c->mapped && ANIMATE)
			compfadein(c->frame, 1);
		if (!c->mapped) {
			/* The client window stays mapped; when its frame is
			 * remapped the server may not send it an Expose, so the
			 * framebuffer could keep the previous tab/tag image.
			 * Clear and force a full repaint. */
			c->mapped = 1;
			XClearArea(dpy, c->win, 0, 0, 0, 0, True);
		}
		drawtitle(c, c == selmon->sel);
		if (c->isfloating && !c->isfullscreen)
			resize(c, c->x, c->y, c->w, c->h, 0);
		showhide(c->snext);
	} else {
		/* hide clients bottom up */
		showhide(c->snext);
		if (c->mapped) {
			if (ANIMATE)
				compfadeout(c->frame);
			XUnmapWindow(dpy, c->frame);
			c->mapped = 0;
		}
	}
}

void
spawn(const Arg *arg)
{
	struct sigaction sa;
	pid_t pid;

	if ((pid = fork()) == -1) {
		fprintf(stderr, "dwm: fork failed: %s\n", strerror(errno));
		return;
	}
	if (pid == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		setsid();

		sigemptyset(&sa.sa_mask);
		sa.sa_flags = 0;
		sa.sa_handler = SIG_DFL;
		sigaction(SIGCHLD, &sa, NULL);

		execvp(((char **)arg->v)[0], (char **)arg->v);
		die("dwm: execvp '%s' failed:", ((char **)arg->v)[0]);
	}
}

/* Run argv detached (status blocks): stdin on /dev/null, $BUTTON set when
 * button is given, stdout into a non-blocking pipe whose read end goes to
 * *fd, or to /dev/null when fd is NULL. Its pid, -1 when it could not
 * start. */
static int
spawnpipe(char *const argv[], const char *button, int *fd)
{
	struct sigaction sa;
	pid_t pid;
	int p[2] = { -1, -1 }, null;

	if (fd && pipe(p) < 0)
		return -1;
	if ((pid = fork()) == -1) {
		if (fd) {
			close(p[0]);
			close(p[1]);
		}
		return -1;
	}
	if (pid == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		setsid();
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = 0;
		sa.sa_handler = SIG_DFL;
		sigaction(SIGCHLD, &sa, NULL);
		if ((null = open("/dev/null", O_RDWR)) >= 0) {
			dup2(null, 0);
			if (!fd)
				dup2(null, 1);
		}
		if (fd) {
			dup2(p[1], 1);
			close(p[0]);
			close(p[1]);
		}
		if (null > 2)
			close(null);
		if (button)
			setenv("BUTTON", button, 1);
		execvp(argv[0], argv);
		_exit(127);
	}
	if (fd) {
		close(p[1]);
		fcntl(p[0], F_SETFD, FD_CLOEXEC);
		fcntl(p[0], F_SETFL, fcntl(p[0], F_GETFL) | O_NONBLOCK);
		*fd = p[0];
	}
	return pid;
}

/* Run argv detached (its own session), in dir when given, with stdin,
 * stdout and stderr on /dev/null (the launcher). -1 and err when it could
 * not run: the child reports a failed exec through a close-on-exec pipe. */
static int
spawnargv(char **argv, const char *dir, char *err, size_t errsz)
{
	struct sigaction sa;
	pid_t pid;
	int p[2], e = 0, fd;
	ssize_t r;

	if (pipe(p) < 0) {
		snprintf(err, errsz, "could not run `%s`: %s", argv[0], strerror(errno));
		return -1;
	}
	fcntl(p[0], F_SETFD, FD_CLOEXEC);
	fcntl(p[1], F_SETFD, FD_CLOEXEC);
	if ((pid = fork()) == -1) {
		close(p[0]);
		close(p[1]);
		snprintf(err, errsz, "could not run `%s`: %s", argv[0], strerror(errno));
		return -1;
	}
	if (pid == 0) {
		if (dpy)
			close(ConnectionNumber(dpy));
		close(p[0]);
		setsid();
		sigemptyset(&sa.sa_mask);
		sa.sa_flags = 0;
		sa.sa_handler = SIG_DFL;
		sigaction(SIGCHLD, &sa, NULL);
		if ((fd = open("/dev/null", O_RDWR)) >= 0) {
			dup2(fd, 0);
			dup2(fd, 1);
			dup2(fd, 2);
			if (fd > 2)
				close(fd);
		}
		if (dir && chdir(dir) < 0)
			; /* run it where we are, like launcher-rs */
		execvp(argv[0], argv);
		e = errno;
		if (write(p[1], &e, sizeof e) < 0)
			_exit(127);
		_exit(127);
	}
	close(p[1]);
	while ((r = read(p[0], &e, sizeof e)) < 0 && errno == EINTR);
	close(p[0]);
	if (r == (ssize_t)sizeof e) {
		snprintf(err, errsz, "could not run `%s`: %s", argv[0], strerror(e));
		return -1;
	}
	return 0;
}

void
tag(const Arg *arg)
{
	Node *n;

	if (selmon->sel && arg->ui & TAGMASK && (n = selcont())) {
		contsend(n, seltask, arg->ui & TAGMASK);
		return;
	}
	if (selmon->sel && arg->ui & TAGMASK) {
		setsticky(selmon->sel, 0);
		selmon->sel->tags = arg->ui & TAGMASK;
		focus(NULL);
		arrange(selmon);
	}
}

void
tagmon(const Arg *arg)
{
	if (!selmon->sel || !mons->next)
		return;
	sendmon(selmon->sel, dirtomon(arg->i));
}

/* Place a client inside an outer rectangle (border included). This is the
 * unit the i3 gaps are measured in. */
void
place(Client *c, int x, int y, int w, int h)
{
	int bw = c->bw;

	if (w < 2 * bw + 1)
		w = 2 * bw + 1;
	if (h < 2 * bw + 1)
		h = 2 * bw + 1;
	resize(c, x, y, w, h, 0);
}

/* ---- i3 container tree ------------------------------------------------ */

Node *
nodenew(int leaf)
{
	Node *n = ecalloc(1, sizeof *n);

	n->leaf = leaf;
	n->layout = n->lastsplit = SplitH;
	n->fact = 1.0;
	return n;
}

void
nodefree(Node *n)
{
	Node *ch, *next;
	Monitor *m;

	if (!n)
		return;
	for (ch = n->first; ch; ch = next) {
		next = ch->next;
		nodefree(ch);
	}
	if (n->deco)
		XDestroyWindow(dpy, n->deco);
	free(n->decorects);
	free(n->swclass);
	free(n->swinstance);
	for (m = mons; m; m = m->next)
		if (m->stripnode == n)
			m->stripnode = NULL;
	if (selnode == n)
		selnode = NULL;
	free(n);
}

/* Next node of a preorder walk of the tree n belongs to (NULL at the end). */
static Node *
nodewalk(Node *n)
{
	if (n->first)
		return n->first;
	for (; n; n = n->parent)
		if (n->next)
			return n->next;
	return NULL;
}

static int
nodecount(Node *p, int presentonly)
{
	Node *ch;
	int k = 0;

	for (ch = p->first; ch; ch = ch->next)
		if (!presentonly || ch->present)
			k++;
	return k;
}

/* Insert n into p after sibling `after`, at the end when it is NULL. */
static void
nodeinsert(Node *p, Node *n, Node *after)
{
	Node **pp;

	n->parent = p;
	if (after) {
		n->next = after->next;
		after->next = n;
		return;
	}
	for (pp = &p->first; *pp; pp = &(*pp)->next);
	n->next = NULL;
	*pp = n;
}

static void
nodeinsertbefore(Node *p, Node *n, Node *before)
{
	Node **pp;

	n->parent = p;
	for (pp = &p->first; *pp && *pp != before; pp = &(*pp)->next);
	n->next = *pp;
	*pp = n;
}

/* Unlink n from its parent, whose focus moves to a neighbour. */
static void
nodeunlink(Node *n)
{
	Node **pp, *p = n->parent, *prev = NULL;

	if (!p)
		return;
	for (pp = &p->first; *pp && *pp != n; prev = *pp, pp = &(*pp)->next);
	if (*pp)
		*pp = n->next;
	if (p->focus == n)
		p->focus = n->next ? n->next : prev;
	n->parent = n->next = NULL;
}

/* Containers left empty go away, the workspace root stays. */
static void
nodeprune(Node *p)
{
	Node *up;

	while (p && p->parent && !p->first) {
		up = p->parent;
		nodeunlink(p);
		nodefree(p);
		p = up;
	}
}

static void
noderemove(Node *n)
{
	Node *p = n->parent;

	nodeunlink(n);
	nodefree(n);
	nodeprune(p);
}

/* Mean share of p's children: what a node joining p starts with. */
static float
nodemeanfact(Node *p)
{
	Node *ch;
	float total = 0;
	int k = 0;

	for (ch = p->first; ch; ch = ch->next, k++)
		total += ch->fact;
	return k && total > 0 ? total / k : 1.0;
}

Node *
leafof(Node *n, Client *c)
{
	Node *ch, *r;

	if (!n || !c)
		return NULL;
	if (n->leaf)
		return n->c == c ? n : NULL;
	for (ch = n->first; ch; ch = ch->next)
		if ((r = leafof(ch, c)))
			return r;
	return NULL;
}

/* The child of a stacked/tabbed container that is shown: the one on the
 * focus path, else the first one holding a shown window. */
static Node *
nodeshown(Node *n)
{
	Node *ch;

	if (n->focus && n->focus->parent == n && n->focus->present)
		return n->focus;
	for (ch = n->first; ch && !ch->present; ch = ch->next);
	return ch;
}

/* Down n's focus path to a leaf, through children with shown windows
 * (i3 con_descend_focused). */
static Node *
nodefocusleaf(Node *n)
{
	Node *ch;

	while (n && !n->leaf) {
		if (!(ch = nodeshown(n)))
			ch = n->focus && n->focus->parent == n ? n->focus : n->first;
		n = ch;
	}
	return n;
}

static int
dirhoriz(int dir)
{
	return dir == DirLeft || dir == DirRight;
}

/* Containers that are traversed left/right: tabs are side by side. */
static int
nodehoriz(Node *n)
{
	return n->layout == SplitH || n->layout == Tabbed;
}

static Node *
nodepresentsibling(Node *n, int fwd)
{
	Node *s, *best = NULL;

	if (fwd) {
		for (s = n->next; s && !s->present; s = s->next);
		return s;
	}
	for (s = n->parent->first; s && s != n; s = s->next)
		if (s->present)
			best = s;
	return best;
}

/* The node next to n in direction dir: in the nearest ancestor that is
 * laid out along dir and has one that way. With wrap, at the edge of the
 * workspace the other end of the outermost such container. */
static Node *
nodeneighbour(Node *n, int dir, int wrap)
{
	Node *s, *outer = NULL;
	int fwd = dir == DirRight || dir == DirDown;

	for (; n->parent; n = n->parent) {
		if (nodehoriz(n->parent) != dirhoriz(dir))
			continue;
		if ((s = nodepresentsibling(n, fwd)))
			return s;
		if (nodecount(n->parent, 1) > 1)
			outer = n->parent;
	}
	if (!wrap || !outer)
		return NULL;
	for (s = outer->first, n = NULL; s; s = s->next)
		if (s->present && (!fwd || !n)) {
			n = s;
			if (fwd)
				break;
		}
	return n;
}

/* Does c have a leaf in the tree of the workspace m shows? Minimized
 * windows keep their place; floating ones are not in the tree, except a
 * fullscreen window that was tiled. */
static int
treebelongs(Monitor *m, Client *c)
{
	return c->mon == m && c->task == seltask
		&& (c->tags & m->tagset[m->seltags])
		&& (c->isfullscreen ? !c->oldstate : !c->isfloating);
}

/* Bring the tree of the workspace m shows in line with its clients:
 * leaves of windows that left go, leaves restored by a restart get their
 * client, and new tiled windows open after the focused one, in its
 * container (i3). */
static void
treesync(Monitor *m)
{
	static Node **leaves;
	static int cap;
	Node *root = TREE(m), *n, *after;
	Client *c;
	int k = 0, i;

	for (n = root; n; n = nodewalk(n))
		if (n->leaf) {
			if (k >= cap) {
				cap = cap ? cap * 2 : 64;
				leaves = erealloc(leaves, cap * sizeof *leaves);
			}
			leaves[k++] = n;
		}
	for (i = 0; i < k; i++) {
		n = leaves[i];
		if (!n->c) {
			if ((c = wintoclient(n->win)) && c->win == n->win && !leafof(root, c))
				n->c = c;
			else if (!stateready && !c)
				continue; /* not adopted yet */
			else if (placeholderlive(n))
				continue; /* waits for its window */
			else {
				noderemove(n);
				continue;
			}
		}
		if (!treebelongs(m, n->c))
			noderemove(n);
	}
	after = m->sel ? leafof(root, m->sel) : NULL;
	if (!after && (after = nodefocusleaf(root)) && !after->leaf)
		after = NULL;
	for (c = m->clients; c; c = c->next) {
		if (!treebelongs(m, c) || leafof(root, c))
			continue;
		n = nodenew(1);
		n->c = c;
		n->win = c->win;
		if (!stateready) {
			/* scan() adopts windows without a saved tree (a dwm
			 * before the tree) last to first: keep their order */
			n->fact = nodemeanfact(root);
			nodeinsertbefore(root, n, root->first);
			continue;
		}
		if (after) {
			n->fact = nodemeanfact(after->parent);
			nodeinsert(after->parent, n, after);
		} else {
			n->fact = nodemeanfact(root);
			nodeinsert(root, n, NULL);
		}
		after = n;
	}
}

static int
treepresent(Node *n)
{
	Node *ch;

	if (n->leaf)
		return n->present = n->c && ISVISIBLE(n->c) && !n->c->isfloating;
	n->present = 0;
	for (ch = n->first; ch; ch = ch->next)
		if (treepresent(ch))
			n->present = 1;
	return n->present;
}

static void
treeshow(Node *n, int shown, int intab)
{
	Node *ch, *vis = NULL;
	int strip = n->layout == Stacked || n->layout == Tabbed;

	if (n->leaf) {
		if (n->c) {
			n->c->tabhidden = !shown;
			n->c->intab = intab;
		}
		return;
	}
	if (strip)
		vis = nodeshown(n);
	for (ch = n->first; ch; ch = ch->next)
		treeshow(ch, shown && (!strip || ch == vis), strip);
}

/* Before showhide(): sync the shown workspace's tree and mark the tiled
 * windows hidden behind other tabs and those without own title bar. */
void
treeprepare(Monitor *m)
{
	if (cleaningup)
		return;
	treesync(m);
	/* the focused window may have joined the tree just now: it must be
	 * the shown tab of its containers */
	if (m->sel)
		treefocus(m->sel);
	treepresent(TREE(m));
	treeshow(TREE(m), 1, 0);
}

/* Lay out n in x,y,w,h (outer rectangle, gaps between the children of a
 * split). A stacked/tabbed container puts its title strip on top and the
 * shown child under it, without a gap: the strip is that child's title. */
static void
treelayout(Monitor *m, Node *n, int x, int y, int w, int h)
{
	Node *ch;
	int k = 0, i, pos, end, sz, avail, horiz, sh;
	float total = 0;

	n->x = x;
	n->y = y;
	n->w = w;
	n->h = h;
	if (!n->present || w < 1 || h < 1)
		return;
	if (n->leaf) {
		place(n->c, x, y, w, h);
		return;
	}
	if (n->layout == SplitH || n->layout == SplitV) {
		for (ch = n->first; ch; ch = ch->next)
			if (ch->present) {
				k++;
				total += ch->fact;
			}
		if (total <= 0)
			total = 1;
		horiz = n->layout == SplitH;
		avail = (horiz ? w : h) - (k - 1) * gappx;
		pos = horiz ? x : y;
		end = horiz ? x + w : y + h;
		for (i = 0, ch = n->first; ch; ch = ch->next) {
			if (!ch->present)
				continue;
			sz = i == k - 1 ? end - pos : (int)(avail * ch->fact / total);
			if (horiz)
				treelayout(m, ch, pos, y, sz, h);
			else
				treelayout(m, ch, x, pos, w, sz);
			pos += sz + gappx;
			i++;
		}
		return;
	}
	k = nodecount(n, 1);
	if (!showtitlebar)
		/* one line with the focused window, in its container only */
		sh = n == m->stripnode ? titleheight : 0;
	else
		sh = titleheight * (n->layout == Stacked ? k : 1);
	sh = MIN(sh, h - 1);
	decoshow(m, n, x, y, w, sh);
	treelayout(m, nodeshown(n), x, y + sh, w, h - sh);
}

/* showtitlebar 0: the stacked/tabbed container whose strip is shown on m,
 * the innermost one holding the focused window (none when m does not have
 * the focus or that window is not tiled, and never with notabstrip). */
static Node *
stripowner(Monitor *m)
{
	Client *c = m->sel;
	Node *p;

	if (showtitlebar || notabstrip || m != selmon || !c || c->isfloating || c->isfullscreen
	|| !ISVISIBLE(c))
		return NULL;
	for (p = leafof(TREE(m), c); p && (p = p->parent); )
		if (p->layout == Stacked || p->layout == Tabbed)
			return p;
	return NULL;
}

/* Map (creating it if needed) and draw the title strip of n. */
static void
decoshow(Monitor *m, Node *n, int x, int y, int w, int h)
{
	XSetWindowAttributes wa;
	int moved = 0, oldh = n->decoh;

	n->decoh = h;
	if (h < 1)
		return; /* not shown: arrangemon() unmaps it */
	n->decogen = m->decogen;
	if (!n->deco) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		n->deco = XCreateWindow(dpy, root, x, y, w, h, 0,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWEventMask, &wa);
		XDefineCursor(dpy, n->deco, cursor[CurNormal]->cursor);
		XStoreName(dpy, n->deco, "dwm-tabs");
	} else {
		/* moved or resized: fades out there, in here */
		moved = n->decomapped && ANIMATE && (x != n->decox
			|| y != n->decoy || w != n->decow || h != oldh);
		if (moved)
			compfadeout(n->deco);
		XMoveResizeWindow(dpy, n->deco, x, y, w, h);
	}
	n->decox = x;
	n->decoy = y;
	n->decow = w;
	if (!n->decomapped) {
		XMapWindow(dpy, n->deco);
		n->decomapped = 1;
		if (ANIMATE)
			compfadein(n->deco, 1);
	} else if (moved)
		compfadein(n->deco, 0);
	drawdeco(n);
}

static int
nodeurgent(Node *n)
{
	Node *ch;

	if (n->leaf)
		return n->c && n->c->isurgent;
	for (ch = n->first; ch; ch = ch->next)
		if (ch->present && nodeurgent(ch))
			return 1;
	return 0;
}

/* i3's title of a container shown as a tab: its layout and the classes of
 * its windows, e.g. "V[st firefox]". */
static void
nodelabel(Node *n, char *buf, size_t size)
{
	static const char sym[] = { 'H', 'V', 'S', 'T' };
	Node *ch;
	size_t len;

	if (n->leaf) {
		snprintf(buf, size, "%s", n->c ? n->c->name : "");
		return;
	}
	len = snprintf(buf, size, "%c[", sym[n->layout & 3]);
	for (ch = n->first; ch && len + 2 < size; ch = ch->next) {
		if (!ch->present)
			continue;
		if (ch->leaf)
			len += snprintf(buf + len, size - len, "%s%s", len > 2 ? " " : "",
				ch->c && ch->c->class[0] ? ch->c->class : "?");
		else {
			if (len > 2 && len + 1 < size)
				buf[len++] = ' ';
			nodelabel(ch, buf + len, size - len);
			len += strlen(buf + len);
		}
	}
	if (len >= size - 1)
		len = size - 2;
	buf[len++] = ']';
	buf[len] = '\0';
}

/* Cell of child i of the k shown ones in n's strip, relative to the strip. */
static void
decocell(Node *n, int i, int k, int *x, int *y, int *w, int *h)
{
	int cw = n->w / MAX(k, 1);

	if (n->layout == Tabbed) {
		*x = i * cw;
		*y = 0;
		*w = i == k - 1 ? n->w - *x : cw;
		*h = n->decoh;
	} else {
		*x = 0;
		*y = i * titleheight;
		*w = n->w;
		*h = MIN(titleheight, n->decoh - *y);
	}
}

/* showtitlebar 0, tabbed: the line that stands for an inactive tab, along
 * the bottom of the tab's cell i of k, right on top of the focus outline
 * (drawn over the strip's bottom) and 1px short of each side so that neighbouring
 * tabs stay apart; 0 when the cell is too small for it. */
#define TABLINEH 2
static int
tabline(Node *n, int i, int k, XRectangle *r)
{
	int x, y, w, h;

	decocell(n, i, k, &x, &y, &w, &h);
	y = h - TABLINEH - (int)outlinepx;
	if (w < 3 || y < 0)
		return 0;
	r->x = x + 1;
	r->y = y;
	r->width = w - 2;
	r->height = TABLINEH;
	return 1;
}

/* showtitlebar 0: a tabbed strip is only the focused window's tab, at its
 * place among the tabs, plus a thin line for every other tab; the
 * rest of the strip is cut away (the outline steps down around the focused
 * tab). Every other strip is whole. */
static void
decoclip(Node *n, int k, Node *vis)
{
	XRectangle *r = NULL;
	Node *ch;
	int i = 0, nr = 0, x, y, w, h, clip = !showtitlebar && n->layout == Tabbed && k > 1;

	if (clip) {
		r = ecalloc(k, sizeof *r);
		for (ch = n->first; ch; ch = ch->next) {
			if (!ch->present)
				continue;
			if (ch == vis) {
				decocell(n, i, k, &x, &y, &w, &h);
				r[nr].x = x;
				r[nr].width = w;
				r[nr++].height = h;
			} else if (tabline(n, i, k, &r[nr]))
				nr++;
			i++;
		}
	}
	if (clip == n->decoclipped && (!clip || (nr == n->ndecorects
	&& !memcmp(r, n->decorects, nr * sizeof *r)))) {
		free(r);
		return;
	}
	if (clip)
		XShapeCombineRectangles(dpy, n->deco, ShapeBounding, 0, 0, r, nr,
			ShapeSet, Unsorted);
	else
		XShapeCombineMask(dpy, n->deco, ShapeBounding, 0, 0, None, ShapeSet);
	n->decoclipped = clip;
	free(n->decorects);
	n->decorects = r;
	n->ndecorects = nr;
}

/* Draw the line r of the inactive tab ch (tabline()): grey, or in the
 * urgent colour when a window in it is urgent. */
static void
drawtabline(Node *n, Node *ch, XRectangle *r)
{
	drw_setscheme(drw, scheme[nodeurgent(ch) ? SchemeUrg : SchemeTagEmpty]);
	drw_rect(drw, 0, 0, r->width, r->height, 1, 0);
	XCopyArea(dpy, drw->drawable, n->deco, drw->gc, 0, 0, r->width,
		r->height, r->x, r->y);
}

/* The title strip of a stacked/tabbed container: one cell per child with
 * a shown window (icon and title, or the container summary), the shown
 * child highlighted. */
void
drawdeco(Node *n)
{
	Node *ch, *vis;
	char label[512], raw[512], title[512];
	int k, i, cx, cy, cw, chh, narrow, textx, avail, textw, schemeidx;
	Client *c;

	if (!n || !n->deco || !n->decomapped || n->leaf)
		return;
	if (!(k = nodecount(n, 1)))
		return;
	vis = nodeshown(n);
	decoclip(n, k, vis);
	for (i = 0, ch = n->first; ch; ch = ch->next) {
		if (!ch->present)
			continue;
		if (!showtitlebar) {
			/* one cell: the focused window's, as its own tab when tabbed
			 * (decoclip() cut the strip down to it), and a line for
			 * each other tab */
			if (ch != vis) {
				XRectangle r;

				if (n->layout == Tabbed && k > 1 && tabline(n, i, k, &r))
					drawtabline(n, ch, &r);
				i++;
				continue;
			}
			if (n->layout == Tabbed)
				decocell(n, i, k, &cx, &cy, &cw, &chh);
			else {
				cx = cy = 0;
				cw = n->w;
				chh = n->decoh;
			}
		} else
			decocell(n, i, k, &cx, &cy, &cw, &chh);
		if (cw < 1 || chh < 1) {
			i++;
			continue;
		}
		c = !showtitlebar ? selmon->sel : ch->leaf ? ch->c : NULL;
		schemeidx = !showtitlebar ? SchemeSel /* the focused window */
			: nodeurgent(ch) ? SchemeUrg : ch == vis ? SchemeSel : SchemeNorm;
		drw_setscheme(drw, scheme[schemeidx]);
		drw_rect(drw, 0, 0, cw, chh, 1, 1);
		if (!showtitlebar)
			; /* one cell, no separator */
		else if (n->layout == Tabbed && i > 0) {
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_rect(drw, 0, 0, 1, chh, 1, 0);
		} else if (n->layout == Stacked && i > 0) {
			drw_setscheme(drw, scheme[SchemeSeparator]);
			drw_rect(drw, 0, 0, cw, 1, 1, 0);
		}
		if (!showtitlebar)
			snprintf(label, sizeof label, "%s", c ? c->name : "");
		else
			nodelabel(ch, label, sizeof label);
		truncatechars(label, raw, sizeof raw, 64);
		narrow = !c || !c->icon || cw < 6 + ICONSIZE + icongap + 2 + 6;
		textx = narrow ? 6 : 6 + ICONSIZE + icongap;
		avail = cw - textx - 6;
		if (avail < 1)
			title[0] = '\0';
		else if (textwidth(raw) > avail)
			truncatepx(raw, title, sizeof title, avail);
		else
			snprintf(title, sizeof title, "%s", raw);
		if (!narrow)
			drw_icon(drw, 6, (chh - ICONSIZE) / 2, c->icon,
				&scheme[schemeidx][ColBg]);
		if ((textw = textwidth(title))) {
			drw_setscheme(drw, scheme[schemeidx]);
			drw_text(drw, textx, 0, textw, chh, 0, title, 0);
		}
		XCopyArea(dpy, drw->drawable, n->deco, drw->gc, 0, 0, cw, chh, cx, cy);
		i++;
	}
}

/* The child whose cell in n's strip holds x,y (strip coordinates). */
static Node *
decochild(Node *n, int x, int y)
{
	Node *ch;
	int k = nodecount(n, 1), i = 0, cx, cy, cw, chh;

	if (!showtitlebar) {
		/* one cell (or tab): the focused window's, and the lines of
		 * the other tabs */
		XRectangle r;

		if (n->layout == Tabbed && k > 1)
			for (ch = n->first; ch; ch = ch->next) {
				if (!ch->present)
					continue;
				if (ch != nodeshown(n) && tabline(n, i, k, &r)
				&& x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height)
					return ch;
				i++;
			}
		return x >= 0 && x < n->w && y >= 0 && y < n->decoh ? nodeshown(n) : NULL;
	}
	for (ch = n->first; ch; ch = ch->next) {
		if (!ch->present)
			continue;
		decocell(n, i++, k, &cx, &cy, &cw, &chh);
		if (x >= cx && x < cx + cw && y >= cy && y < cy + chh)
			return ch;
	}
	return NULL;
}

/* The container whose title strip is w, in the shown workspaces. */
Node *
wintodeco(Window w, Monitor **mp)
{
	Monitor *m;
	Node *n;

	if (!w)
		return NULL;
	for (m = mons; m; m = m->next)
		for (n = TREE(m); n; n = nodewalk(n))
			if (n->deco == w) {
				if (mp)
					*mp = m;
				return n;
			}
	return NULL;
}

/* Point the focus path of the shown tree at c. */
void
treefocus(Client *c)
{
	Node *n;

	if (cleaningup || !c->mon || c->isfloating || !(n = leafof(TREE(c->mon), c)))
		return;
	for (; n->parent; n = n->parent)
		n->parent->focus = n;
}

/* c is going away or to another monitor: drop it from every tree. */
void
treeforget(Client *c)
{
	Monitor *m;
	Node *n;
	unsigned int i;

	for (m = mons; m; m = m->next)
		for (i = 0; i < MAXTASKS * NTAGS; i++)
			while (m->trees[i] && (n = leafof(m->trees[i], c)))
				noderemove(n);
}

/* Swap two tiled windows of the shown workspace (drag to reposition). */
void
treeswap(Monitor *m, Client *a, Client *b)
{
	Node *la = leafof(TREE(m), a), *lb = leafof(TREE(m), b);

	if (!la || !lb)
		return;
	la->c = b;
	la->win = b->win;
	lb->c = a;
	lb->win = a->win;
	swapclients(m, a, b);
	treefocus(selmon->sel);
	arrange(m);
}

/* i3 "move <dir>" of a tiled window. In a container laid out along dir it
 * trades places with its neighbour, or enters the neighbouring container;
 * at the edge it leaves its container for the nearest ancestor laid out
 * along dir. Without one the workspace becomes split along dir. */
void
treemove(Client *c, int dir)
{
	Monitor *m = c->mon;
	Node *root = TREE(m), *l, *p, *s, *t, *n, *k;
	int fwd = dir == DirRight || dir == DirDown, horiz = dirhoriz(dir);

	/* focus parent: the container moves, with everything in it */
	l = c == selmon->sel && selcont() ? selnode : leafof(root, c);

	if (!l)
		return;
	p = l->parent;
	if (nodehoriz(p) == horiz && (s = nodepresentsibling(l, fwd))) {
		nodeunlink(l);
		if (s->leaf) {
			if (fwd)
				nodeinsert(p, l, s);
			else
				nodeinsertbefore(p, l, s);
		} else {
			/* into the container: next to its window nearest to us
			 * along dir, else its focused one */
			for (t = s; !t->leaf; ) {
				if (nodehoriz(t) == horiz) {
					n = NULL;
					for (k = t->first; k; k = k->next)
						if (k->present && (!fwd || !n)) {
							n = k;
							if (fwd)
								break;
						}
					t = n ? n : t->first;
				} else
					t = nodeshown(t) ? nodeshown(t) : t->first;
			}
			l->fact = nodemeanfact(t->parent);
			if (nodehoriz(t->parent) == horiz && fwd)
				nodeinsertbefore(t->parent, l, t);
			else
				nodeinsert(t->parent, l, t);
			nodeprune(p);
		}
	} else {
		for (n = p; n->parent && nodehoriz(n->parent) != horiz; n = n->parent);
		if (n->parent) {
			k = n->parent;
			nodeunlink(l);
			l->fact = nodemeanfact(k);
			if (fwd)
				nodeinsert(k, l, n);
			else
				nodeinsertbefore(k, l, n);
			nodeprune(p);
		} else {
			/* n is the root, laid out across dir */
			if (p == root && !root->first->next)
				return;
			nodeunlink(l);
			nodeprune(p);
			k = nodenew(0);
			k->layout = root->layout;
			k->lastsplit = root->lastsplit;
			while ((t = root->first)) {
				nodeunlink(t);
				nodeinsert(k, t, NULL);
			}
			k->focus = k->first;
			root->layout = root->lastsplit = horiz ? SplitH : SplitV;
			l->fact = 1.0;
			if (fwd) {
				nodeinsert(root, k, NULL);
				nodeinsert(root, l, NULL);
			} else {
				nodeinsert(root, l, NULL);
				nodeinsert(root, k, NULL);
			}
		}
	}
	treefocus(c);
	arrange(m);
}

/* i3 "split h/v" (arg->i: SplitH or SplitV): the next window opens next
 * to the focused one along that direction. A window alone in a split
 * container only changes the container's direction; otherwise it gets a
 * container of its own. */
void
split(const Arg *arg)
{
	Client *c = selmon->sel;
	Node *l, *p, *k;

	if (!c || c->isfloating || !(l = leafof(TREE(selmon), c)))
		return;
	p = l->parent;
	if (nodecount(p, 0) == 1 && (p->layout == SplitH || p->layout == SplitV)) {
		p->layout = p->lastsplit = arg->i;
	} else {
		k = nodenew(0);
		k->layout = k->lastsplit = arg->i;
		k->fact = l->fact;
		nodeinsertbefore(p, k, l);
		nodeunlink(l);
		l->fact = 1.0;
		nodeinsert(k, l, NULL);
	}
	treefocus(c);
	arrange(selmon);
}

/* The container that "layout ..." changes: the focused window's, or the
 * workspace when nothing tiled has the focus. */
static Node *
layouttarget(void)
{
	Node *l;

	if ((l = selcont()))
		return l; /* focus parent: that container */
	if (selmon->sel && !selmon->sel->isfloating
	&& (l = leafof(TREE(selmon), selmon->sel)))
		return l->parent;
	return TREE(selmon);
}

/* i3 "layout stacking/tabbed/splith/splitv" (arg->i). */
void
containerlayout(const Arg *arg)
{
	Node *p = layouttarget();

	p->layout = arg->i;
	if (arg->i == SplitH || arg->i == SplitV)
		p->lastsplit = arg->i;
	arrange(selmon);
}

/* i3 "layout toggle split": splith <-> splitv; stacked or tabbed go back
 * to the split they had. */
void
togglesplit(const Arg *arg)
{
	Node *p = layouttarget();

	(void)arg;
	if (p->layout == SplitH || p->layout == SplitV)
		p->layout = p->layout == SplitH ? SplitV : SplitH;
	else
		p->layout = p->lastsplit;
	p->lastsplit = p->layout;
	arrange(selmon);
}

/* ---- i3 focus parent / focus child ------------------------------------- */

/* The container that has the focus (focus parent), or NULL when the
 * focused window itself has it. selnode is only taken while it is still
 * an ancestor of the focused tiled window (never the workspace itself). */
static Node *
selcont(void)
{
	Client *c = selmon ? selmon->sel : NULL;
	Node *n;

	if (!selnode)
		return NULL;
	if (c && !c->isfloating && !c->isfullscreen)
		for (n = leafof(TREE(selmon), c); n && n->parent; n = n->parent)
			if (n == selnode)
				return n;
	selnode = NULL;
	return NULL;
}

/* After the focus moved between levels: outline, strips, IPC. */
static void
focuslevel(void)
{
	outlineupdate();
	drawbars();
	ipcstatechanged(0);
}

/* i3 "focus parent": the container of the focused window (or of the
 * focused container) gets the focus; moving, closing or sending it to a
 * tag or task then acts on all of it. The workspace itself is not taken. */
void
focusparent(const Arg *arg)
{
	Client *c = selmon->sel;
	Node *n;

	(void)arg;
	if (!c || c->isfloating || c->isfullscreen)
		return;
	if (!(n = selcont()) && !(n = leafof(TREE(selmon), c)))
		return;
	if (!n->parent || !n->parent->parent)
		return;
	selnode = n->parent;
	focuslevel();
}

/* i3 "focus child": one level down the focus path, to the window. */
void
focuschild(const Arg *arg)
{
	Node *n, *cur;

	(void)arg;
	if (!(cur = selcont()))
		return;
	for (n = leafof(TREE(selmon), selmon->sel); n && n->parent != cur; n = n->parent);
	selnode = n && !n->leaf ? n : NULL;
	focuslevel();
}

/* Send the container n of the shown workspace to tag `tags` of task
 * `task`, as it is (i3 "move container to workspace"). */
void
contsend(Node *n, int task, unsigned int tagmask)
{
	Monitor *m = selmon;
	Node *p = n->parent, *dst, *t;
	unsigned int tag = (unsigned int)ffs((int)(tagmask & TAGMASK)) - 1;

	if (!(tagmask & TAGMASK) || task < 0 || task >= ntasks
	|| (dst = m->trees[task * NTAGS + tag]) == TREE(m))
		return;
	nodeunlink(n);
	nodeprune(p);
	for (t = n; t; t = nodewalk(t))
		if (t->leaf && t->c) {
			setsticky(t->c, 0);
			t->c->tags = 1u << tag;
			t->c->task = task;
		}
	n->fact = dst->first ? nodemeanfact(dst) : 1.0;
	nodeinsert(dst, n, NULL);
	selnode = NULL;
	focus(NULL);
	arrange(m);
}

/* ---- resizing tiled windows with the mouse ---------------------------- */

#define TREEDRAGMIN 40 /* px a branch keeps at least while its border is dragged */

/* The border of n's branch on side fwd (right/bottom, else left/top) in
 * the nearest container split along `split` with a window that way: the
 * two branches on either side of it, first one first, into pair[0..1]. */
static int
treeedge(Node *n, int split, int fwd, Node **pair)
{
	Node *s;

	for (; n->parent; n = n->parent) {
		if (n->parent->layout != split || !(s = nodepresentsibling(n, fwd)))
			continue;
		pair[0] = fwd ? n : s;
		pair[1] = fwd ? s : n;
		return 1;
	}
	return 0;
}

/* The gap under the root position x,y in the tree n lays out: the two
 * branches on either side of it, the innermost ones, into pair[0..1] for a
 * gap between columns (SplitH) or pair[2..3] between rows (SplitV). */
static int
treegapat(Node *n, int x, int y, Node **pair)
{
	Node *ch, *next;
	int horiz;

	while (n && !n->leaf && n->present
	&& x >= n->x && x < n->x + n->w && y >= n->y && y < n->y + n->h) {
		if (n->layout == Stacked || n->layout == Tabbed) {
			n = nodeshown(n);
			continue;
		}
		horiz = n->layout == SplitH;
		for (ch = n->first; ch; ch = ch->next) {
			if (!ch->present)
				continue;
			if (x >= ch->x && x < ch->x + ch->w && y >= ch->y && y < ch->y + ch->h)
				break;
			if (!(next = nodepresentsibling(ch, 1)))
				continue;
			if (horiz ? x >= ch->x + ch->w && x < next->x
			          : y >= ch->y + ch->h && y < next->y) {
				pair[horiz ? 0 : 2] = ch;
				pair[horiz ? 1 : 3] = next;
				return 1;
			}
		}
		n = ch;
	}
	return 0;
}

/* Drag the borders of pair (see dragresize(), gapresize()): each one
 * follows the pointer, the two branches beside it share their room as it
 * goes and the rest of the container keeps its size. c picks the monitor
 * the drag is paced to. */
static void
treedrag(Client *c, Node **pair)
{
	Monitor *m = c->mon;
	XEvent ev;
	int px = 0, py = 0, pending = 0, i, pos, total, sz, start[2] = { 0 }, end[2] = { 0 };
	float facts[2] = { 0 };
	int cur = pair[0] && pair[2] ? CurResize : pair[0] ? CurResizeH : CurResizeV;
	Node *a, *b;

	for (i = 0; i < 2; i++) {
		if (!(a = pair[2 * i]))
			continue;
		b = pair[2 * i + 1];
		start[i] = i ? a->y : a->x;
		end[i] = i ? b->y + b->h : b->x + b->w;
		facts[i] = a->fact + b->fact;
	}
	if (XGrabPointer(dpy, root, False, MOUSEMASK, GrabModeAsync, GrabModeAsync,
		None, cursor[cur]->cursor, CurrentTime) != GrabSuccess)
		return;
	if (!buttonheld()) {
		XUngrabPointer(dpy, CurrentTime);
		return;
	}
	vsyncreset();
	mousedrag = 1;
	do {
		compifevent(&ev, dragpred);
		if (compdragevent(&ev, 1))
			continue;
		switch (ev.type) {
		case ConfigureRequest:
		case Expose:
		case MapRequest:
			handler[ev.type](&ev);
			continue;
		case MotionNotify:
			px = ev.xmotion.x_root;
			py = ev.xmotion.y_root;
			pending = 1;
			if (vsyncdefer(c, ev.xmotion.time))
				continue;
			break;
		case GenericEvent:
			if (!vsyncdone(&ev))
				continue;
			break;
		case ButtonRelease:
			break;
		default:
			continue;
		}
		if (!pending)
			continue;
		pending = 0;
		for (i = 0; i < 2; i++) {
			if (!(a = pair[2 * i]))
				continue;
			b = pair[2 * i + 1];
			total = end[i] - start[i] - gappx;
			if (total < 2 * TREEDRAGMIN || facts[i] <= 0)
				continue;
			pos = i ? py : px;
			sz = pos - start[i] - gappx / 2;
			sz = MAX(TREEDRAGMIN, MIN(total - TREEDRAGMIN, sz));
			a->fact = facts[i] * sz / total;
			b->fact = facts[i] - a->fact;
		}
		arrange(m);
	} while (ev.type != ButtonRelease);
	XUngrabPointer(dpy, CurrentTime);
	mousedrag = 0;
	arrange(m);
}

/* Button1 on the desktop between two tiled windows: drag that gap. */
void
gapresize(const Arg *arg)
{
	Node *pair[4] = { NULL }, *l;
	int x, y;

	(void)arg;
	if (!getrootptr(&x, &y) || !treegapat(TREE(selmon), x, y, pair))
		return;
	l = nodefocusleaf(pair[0] ? pair[0] : pair[2]);
	if (!l || !l->c)
		return;
	treedrag(l->c, pair);
}

/* _DWM_TREE: every non-empty workspace tree, so a restart (or a crash)
 * keeps the containers. Per tree: monitor, task x tag slot, node count,
 * then the nodes in preorder, TREENODE longs each: kind (0 leaf, else
 * 1 + layout + 4 * lastsplit), children, fact * 1000, and the window of a
 * leaf or the index of the focused child of a container. */
static int
savetrees(void)
{
	static long *prev;
	static size_t prevn;
	long *buf = NULL;
	size_t n = 2, cap = 0, head;
	Monitor *m;
	Node *t, *ch;
	unsigned int i;
	long count = 0, nodes, fi;

#define PUSH(V) do { if (n >= cap) { cap = cap ? cap * 2 : 256; \
	buf = erealloc(buf, cap * sizeof *buf); } buf[n++] = (V); } while (0)
	cap = 256;
	buf = ecalloc(cap, sizeof *buf);
	for (m = mons; m; m = m->next)
		for (i = 0; i < ntasks * NTAGS; i++) {
			t = m->trees[i];
			if (!t->first && t->layout == defaultlayout)
				continue;
			PUSH(m->num);
			PUSH((long)i);
			head = n;
			PUSH(0);
			for (nodes = 0; t; t = nodewalk(t), nodes++) {
				PUSH(t->leaf ? 0 : 1 + t->layout + 4 * t->lastsplit);
				PUSH(nodecount(t, 0));
				PUSH((long)(t->fact * 1000 + 0.5));
				if (t->leaf)
					fi = (long)(t->c ? t->c->win : t->win);
				else
					for (fi = -1, ch = t->first; ch; ch = ch->next)
						if (fi++, ch == t->focus)
							break;
				if (!t->leaf && !t->focus)
					fi = -1;
				PUSH(fi);
			}
			buf[head] = nodes;
			count++;
		}
#undef PUSH
	buf[0] = TREEMAGIC;
	buf[1] = count;
	if (n != prevn || memcmp(buf, prev, n * sizeof *buf)) {
		XChangeProperty(dpy, root, dwmatom[DwmTree], XA_CARDINAL, 32,
			PropModeReplace, (unsigned char *)buf, n);
		free(prev);
		prev = buf;
		prevn = n;
		return 1;
	}
	free(buf);
	return 0;
}

static Node *
treeparse(const long *v, unsigned long n, unsigned long *k, long *left, int depth)
{
	Node *node, *ch;
	long kind, nch, fact, x, i;

	if (*left <= 0 || *k + TREENODE > n || depth > 64)
		return NULL;
	kind = v[*k];
	nch = v[*k + 1];
	fact = v[*k + 2];
	x = v[*k + 3];
	*k += TREENODE;
	(*left)--;
	node = nodenew(kind == 0);
	node->fact = fact >= 10 && fact <= 100000 ? fact / 1000.0 : 1.0;
	if (node->leaf) {
		node->win = (Window)x;
		return node;
	}
	node->layout = (kind - 1) & 3;
	node->lastsplit = ((kind - 1) >> 2) == SplitV ? SplitV : SplitH;
	for (i = 0; i < nch; i++) {
		if (!(ch = treeparse(v, n, k, left, depth + 1)))
			break;
		nodeinsert(node, ch, NULL);
		if (i == x)
			node->focus = ch;
	}
	return node;
}

/* Rebuild the trees from _DWM_TREE; their leaves get their clients as
 * scan() adopts the windows (treesync()). */
void
loadtrees(void)
{
	Atom type;
	int format;
	unsigned long n, after, k = 2;
	unsigned char *p = NULL;
	long *v, count, e, nodes, idx;
	Monitor *m;
	Node *t;

	if (XGetWindowProperty(dpy, root, dwmatom[DwmTree], 0, 1 << 22, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) != Success || !p)
		return;
	v = (long *)p;
	if (type != XA_CARDINAL || format != 32 || n < 2 || v[0] != TREEMAGIC) {
		XFree(p);
		return;
	}
	count = v[1];
	for (e = 0; e < count && k + 3 <= n; e++) {
		for (m = mons; m && m->num != v[k]; m = m->next);
		idx = v[k + 1];
		nodes = v[k + 2];
		k += 3;
		if (nodes < 1 || k + nodes * TREENODE > n)
			break;
		if (!m || idx < 0 || idx >= ntasks * NTAGS || v[k] == 0) {
			k += nodes * TREENODE;
			continue;
		}
		if ((t = treeparse(v, n, &k, &nodes, 0))) {
			nodefree(m->trees[idx]);
			m->trees[idx] = t;
		}
		k += nodes * TREENODE; /* whatever the parser did not take */
	}
	XFree(p);
}

/* i3 "[urgent=latest] focus": the urgent window, wherever it is. */
void
focusurgent(const Arg *arg)
{
	Monitor *m;
	Client *c, *u = NULL;

	(void)arg;
	for (m = mons; m && !u; m = m->next)
		for (c = m->stack; c && !u; c = c->snext)
			if (c->isurgent)
				u = c;
	if (u)
		focusclient(u);
}

/* Focus u wherever it is: its task, monitor and tag are shown and a
 * minimized window is restored. */
void
focusclient(Client *u)
{
	Arg a;

	if (u->task != seltask)
		switchtask(u->task);
	if (u->mon != selmon) {
		unfocus(selmon->sel, 0);
		selmon = u->mon;
	}
	if (!(u->tags & selmon->tagset[selmon->seltags])) {
		a.ui = 1u << (ffs((int)u->tags) - 1);
		view(&a);
	}
	if (u->minimized)
		setminimized(u, 0);
	focus(u);
	restack(selmon);
}

void
togglebar(const Arg *arg)
{
	selmon->showbar = !selmon->showbar;
	updatebarpos(selmon);
	resizebarwin(selmon);
	if (showsystray && systray) {
		XWindowChanges wc;
		if (!selmon->showbar)
			wc.y = -bh;
		else if (selmon->showbar) {
			wc.y = 0;
			if (!selmon->topbar)
				wc.y = selmon->mh - bh;
		}
		XConfigureWindow(dpy, systray->win, CWY, &wc);
	}
	arrange(selmon);
}

void
togglefloating(const Arg *arg)
{
	if (!selmon->sel)
		return;
	if (selmon->sel->isfullscreen) /* no support for fullscreen windows */
		return;
	selnode = NULL;
	/* only floating windows are sticky */
	if (selmon->sel->isfloating && !selmon->sel->isfixed)
		setsticky(selmon->sel, 0);
	selmon->sel->isfloating = !selmon->sel->isfloating || selmon->sel->isfixed;
	if (selmon->sel->isfloating)
		floatnatural(selmon->sel);
	arrange(selmon);
}

/* Pin the focused window on every tag and task of its monitor (floating
 * it), or unpin it onto the workspace shown. */
void
togglesticky(const Arg *arg)
{
	(void)arg;
	if (selmon->sel)
		setsticky(selmon->sel, !selmon->sel->issticky);
}

void
setsticky(Client *c, int sticky)
{
	sticky = sticky ? 1 : 0;
	if (c->issticky == sticky)
		return;
	if (sticky && !c->isfloating && !c->isfullscreen) {
		if (c == selmon->sel)
			selnode = NULL;
		c->isfloating = 1;
		floatnatural(c);
	}
	c->issticky = sticky;
	if (!sticky && !ONVIEW(c) && c->mon) {
		/* left on the workspace where it is seen */
		c->task = seltask;
		c->tags = c->mon->tagset[c->mon->seltags];
	}
	updatenetstate(c);
	arrange(c->mon);
	drawbars();
}

void
togglefullscr(const Arg *arg)
{
	selnode = NULL;
	if (selmon->sel)
		setfullscreen(selmon->sel, !selmon->sel->isfullscreen);
}

void
unfocus(Client *c, int setfocus)
{
	if (!c)
		return;
	grabbuttons(c, 0);
	setframeborder(c, c->isurgent ? SchemeUrg : SchemeNorm);
	drawtitle(c, 0);
	if (setfocus) {
		XSetInputFocus(dpy, root, RevertToPointerRoot, CurrentTime);
		XDeleteProperty(dpy, root, netatom[NetActiveWindow]);
	}
}

void
unmanage(Client *c, int destroyed)
{
	Monitor *m = c->mon;
	Window frame = c->frame;
	Client *back = c->swallowing;
	int hadfocus = c == selmon->sel;

	if (!cleaningup) {
		ipcwindowevent(c, "close");
		if (c->mapped)
			compfadeout(frame);
	}
	if (c == mnclient())
		mnclose();
	/* a swallowed terminal comes back in its place */
	unswallow(c);
	if (!destroyed && !cleaningup)
		XDeleteProperty(dpy, c->win, dwmatom[DwmSwallowed]);
	treeforget(c);
	detach(c);
	detachstack(c);
	if (m->sel == c)
		m->sel = NULL;
	if (ovactive && ovquery[0])
		ovfilter(); /* the overview's search must not keep it */
	if (!destroyed) {
		int rx, ry;
		Window child;
		XWindowAttributes wa;

		XGrabServer(dpy); /* avoid race conditions */
		XSetErrorHandler(xerrordummy);
		if (XGetWindowAttributes(dpy, c->win, &wa)
		&& XTranslateCoordinates(dpy, c->win, root, 0, 0, &rx, &ry, &child)) {
			XReparentWindow(dpy, c->win, root, rx - c->oldbw, ry - c->oldbw);
			XSetWindowBorderWidth(dpy, c->win, c->oldbw);
		}
		XRemoveFromSaveSet(dpy, c->win);
		XSelectInput(dpy, c->win, NoEventMask);
		/* EWMH: remove _NET_WM_DESKTOP when the window is withdrawn,
		 * keep it when the WM shuts down (restart restores from it). */
		if (!cleaningup) {
			XDeleteProperty(dpy, c->win, netatom[NetWMDesktop]);
			XDeleteProperty(dpy, c->win, dwmatom[DwmClientState]);
		}
		XUngrabButton(dpy, AnyButton, AnyModifier, c->win);
		setclientstate(c, WithdrawnState);
		XSync(dpy, False);
		XSetErrorHandler(xerror);
		XUngrabServer(dpy);
	}
	if (frame)
		XDestroyWindow(dpy, frame);
	if (c->cmap)
		XFreeColormap(dpy, c->cmap);
	freeicon(c);
	free(c);
	focus(hadfocus && back && !cleaningup ? back : NULL);
	updateclientlist();
	arrange(m);
}

void
unmapnotify(XEvent *e)
{
	Client *c;
	XUnmapEvent *ev = &e->xunmap;

	Client *by;

	if (dockremove(ev->window))
		return;
	if ((c = wintoswallowed(ev->window, &by))) {
		/* the hidden terminal withdrew its window */
		if (!ev->send_event && ev->event == c->win)
			swallowgone(by, 0);
		return;
	}
	if ((c = wintoclient(ev->window))) {
		if (ev->window != c->win)
			return; /* frame/title unmapped by showhide or fullscreen */
		/* Once reparented, the client's own unmaps are reported on its
		 * StructureNotifyMask (event == win). An unmap reported to the
		 * root comes from XReparentWindow adopting a mapped window
		 * (scan() on restart) and must not unmanage it. A time-based
		 * grace here used to keep windows that withdraw quickly as
		 * empty, focused ghost frames. */
		if (!ev->send_event && ev->event != c->win)
			return;
		if (ev->send_event)
			setclientstate(c, WithdrawnState);
		else
			unmanage(c, 0);
	}
	else if ((c = wintosystrayicon(ev->window))) {
		/* KLUDGE! sometimes icons occasionally unmap their windows, but do
		 * _not_ destroy them. We map those windows back */
		XMapRaised(dpy, c->win);
		updatesystray();
	}
}

void
updatebars(void)
{
	unsigned int w;
	Monitor *m;
	XSetWindowAttributes wa = {
		.override_redirect = True,
		.background_pixmap = ParentRelative,
		.event_mask = ButtonPressMask|ExposureMask
	};
	XClassHint ch = {"dwm", "dwm"};
	for (m = mons; m; m = m->next) {
		if (m->barwin)
			continue;
		w = m->ww;
		if (showsystray && systray && m == systraytomon(m) && !systrayonleft)
			w -= getsystraywidth();
		m->barwin = XCreateWindow(dpy, root, m->wx, m->by, w, bh, 0, DefaultDepth(dpy, screen),
				CopyFromParent, DefaultVisual(dpy, screen),
				CWOverrideRedirect|CWBackPixmap|CWEventMask, &wa);
		XDefineCursor(dpy, m->barwin, cursor[CurNormal]->cursor);
		if (showsystray && systray && m == systraytomon(m))
			XMapRaised(dpy, systray->win);
		XMapRaised(dpy, m->barwin);
		XSetClassHint(dpy, m->barwin, &ch);
	}
}

void
updatebarpos(Monitor *m)
{
	m->wx = m->mx;
	m->ww = m->mw;
	m->wy = m->my;
	m->wh = m->mh;
	applystruts(m); /* docks' reserved edges */
	if (m->showbar) {
		m->wh -= bh;
		m->by = m->topbar ? m->wy : m->wy + m->wh;
		m->wy = m->topbar ? m->wy + bh : m->wy;
	} else
		m->by = -bh;
}

/* ---- swallowing ------------------------------------------------------- */

/* _NET_WM_PID of w, 0 when it has none. */
static pid_t
winpid(Window w)
{
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *p = NULL;
	pid_t pid = 0;

	if (XGetWindowProperty(dpy, w, netatom[NetWMPid], 0, 1, False, XA_CARDINAL,
		&type, &format, &n, &after, &p) == Success && p) {
		if (format == 32 && n == 1)
			pid = (pid_t)*(long *)p;
		XFree(p);
	}
	return pid;
}

/* The parent of process pid (from /proc), 0 when unknown. */
static pid_t
parentpid(pid_t pid)
{
	char path[64], buf[512], *s;
	FILE *f;
	size_t n;
	int ppid = 0;

	snprintf(path, sizeof path, "/proc/%d/stat", (int)pid);
	if (!(f = fopen(path, "r")))
		return 0;
	n = fread(buf, 1, sizeof buf - 1, f);
	fclose(f);
	buf[n] = '\0';
	/* pid (comm) state ppid ...: comm may hold spaces and parentheses */
	if (!(s = strrchr(buf, ')')) || sscanf(s + 1, " %*c %d", &ppid) != 1)
		return 0;
	return (pid_t)ppid;
}

/* Whether process pid descends from process anc. */
static int
descends(pid_t pid, pid_t anc)
{
	int i;

	for (i = 0; i < 64 && pid > 1; i++)
		if ((pid = parentpid(pid)) == anc)
			return 1;
	return 0;
}

static int
classin(const char *class, const char *const *list, size_t n)
{
	size_t i;

	for (i = 0; i < n; i++)
		if (!strcasecmp(class, list[i]))
			return 1;
	return 0;
}

/* The terminal (swallowterms[]) whose process started the new window c,
 * which then takes its place; NULL when c is not swallowing anything:
 * terminals, noswallow[] classes, floating windows (unless
 * swallowfloating) and windows without _NET_WM_PID keep to themselves. */
Client *
swallowterm(Client *c)
{
	Monitor *m;
	Client *t;

	if (!c->pid || !LENGTH(swallowterms) || (c->isfloating && !swallowfloating)
	|| c->issticky || classin(c->class, swallowterms, LENGTH(swallowterms))
	|| classin(c->class, noswallow, LENGTH(noswallow)))
		return NULL;
	for (m = mons; m; m = m->next)
		for (t = m->stack; t; t = t->snext)
			if (t != c && t->pid && !t->swallowing && !t->isfullscreen
			&& classin(t->class, swallowterms, LENGTH(swallowterms))
			&& descends(c->pid, t->pid))
				return t;
	return NULL;
}

/* The leaf of c in any workspace tree of its monitor. */
static Node *
clientleaf(Client *c)
{
	unsigned int i;
	Node *l;

	for (i = 0; c->mon && i < MAXTASKS * NTAGS; i++)
		if ((l = leafof(c->mon->trees[i], c)))
			return l;
	return NULL;
}

/* c takes the place of the terminal t, which is hidden (out of the
 * client lists, the taskbar and the switcher) until c goes. */
void
swallow(Client *t, Client *c)
{
	Node *lt = clientleaf(t);

	if (lt) {
		if (!c->isfloating && !clientleaf(c)) {
			lt->c = c;
			lt->win = c->win;
		} else
			noderemove(lt);
	}
	if (t->isfloating && c->isfloating && !c->isfullscreen)
		resize(c, t->x, t->y, t->w, t->h, 0);
	c->swallowing = t;
	if (t == mnclient())
		mnclose();
	detach(t);
	detachstack(t);
	if (selmon->sel == t)
		selmon->sel = NULL;
	if (t->mapped) {
		if (ANIMATE)
			compfadeout(t->frame);
		XUnmapWindow(dpy, t->frame);
		t->mapped = 0;
	}
	setclientstate(t, IconicState);
	XChangeProperty(dpy, c->win, dwmatom[DwmSwallowed], XA_WINDOW, 32,
		PropModeReplace, (unsigned char *)&t->win, 1);
	updateclientlist();
}

/* c goes: the terminal it swallowed is back, in c's place. */
void
unswallow(Client *c)
{
	Client *t = c->swallowing;
	Node *l;

	if (!t)
		return;
	c->swallowing = NULL;
	t->mon = c->mon;
	t->tags = c->tags;
	t->task = c->task;
	t->minimized = 0;
	if ((l = clientleaf(c))) {
		l->c = t;
		l->win = t->win;
		t->isfloating = 0;
	}
	attach(t);
	attachstack(t);
	setclientstate(t, NormalState);
	updatetitle(t);
}

/* The hidden terminal swallowed by c went away on its own. */
void
swallowgone(Client *c, int destroyed)
{
	Client *t = c->swallowing;

	c->swallowing = NULL;
	if (!destroyed)
		XDeleteProperty(dpy, c->win, dwmatom[DwmSwallowed]);
	t->mon = c->mon;
	t->task = c->task;
	t->tags = c->tags;
	attach(t);
	attachstack(t);
	unmanage(t, destroyed);
}

/* The hidden terminal w and, in *by, the window that swallowed it. */
Client *
wintoswallowed(Window w, Client **by)
{
	Monitor *m;
	Client *c;

	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->swallowing && c->swallowing->win == w) {
				*by = c;
				return c->swallowing;
			}
	return NULL;
}

/* After a restart: windows that had swallowed a terminal (_DWM_SWALLOWED)
 * hide it again. */
static void
swallowrestore(void)
{
	Monitor *m;
	Client *c, *t, *next;
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *p;
	Window w;

	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = next) {
			next = c->next;
			p = NULL;
			if (XGetWindowProperty(dpy, c->win, dwmatom[DwmSwallowed], 0, 1, False,
				XA_WINDOW, &type, &format, &n, &after, &p) != Success || !p)
				continue;
			w = format == 32 && n == 1 ? *(Window *)p : None;
			XFree(p);
			if ((t = wintoclient(w)) && t->win == w && t != c && !t->swallowing
			&& !c->swallowing) {
				if (t == next)
					next = t->next;
				swallow(t, c);
			}
		}
}

/* ---- docks ------------------------------------------------------------ */

/* A panel (polybar, plank, ...): _NET_WM_WINDOW_TYPE_DOCK. dwm does not
 * frame or tile it; it stays where it put itself, above the windows, and
 * its struts are kept out of the work area of the monitors they reach. */
static int
isdock(Window w)
{
	Atom type, *a;
	int format, dock = 0;
	unsigned long n, after;
	unsigned char *p = NULL;

	if (XGetWindowProperty(dpy, w, netatom[NetWMWindowType], 0, 16, False, XA_ATOM,
		&type, &format, &n, &after, &p) != Success || !p)
		return 0;
	a = (Atom *)p;
	dock = format == 32 && n > 0 && a[0] == netatom[NetWMWindowTypeDock];
	XFree(p);
	return dock;
}

static Dock *
wintodock(Window w)
{
	int i;

	for (i = 0; i < ndocks; i++)
		if (docks[i].win == w)
			return &docks[i];
	return NULL;
}

/* Read w's _NET_WM_STRUT_PARTIAL, or the older _NET_WM_STRUT (whole
 * edges), into its Dock. */
static void
dockstrut(Window w)
{
	Dock *d = wintodock(w);
	Atom type;
	int format, i;
	unsigned long n, after;
	unsigned char *p = NULL;
	long *v;

	if (!d)
		return;
	memset(d->strut, 0, sizeof d->strut);
	if (XGetWindowProperty(dpy, w, netatom[NetWMStrutPartial], 0, 12, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p
	&& format == 32 && n == 12) {
		v = (long *)p;
		for (i = 0; i < 12; i++)
			d->strut[i] = v[i];
		XFree(p);
		return;
	}
	if (p)
		XFree(p);
	p = NULL;
	if (XGetWindowProperty(dpy, w, netatom[NetWMStrut], 0, 4, False,
		XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p
	&& format == 32 && n == 4) {
		v = (long *)p;
		for (i = 0; i < 4; i++)
			d->strut[i] = v[i];
		d->strut[5] = d->strut[7] = sh - 1;
		d->strut[9] = d->strut[11] = sw - 1;
	}
	if (p)
		XFree(p);
}

/* The work area of every monitor again, after a dock came, went or
 * changed its struts. */
static void
updatestruts(void)
{
	Monitor *m;

	for (m = mons; m; m = m->next) {
		updatebarpos(m);
		resizebarwin(m);
	}
	if (stateready) {
		updatesystray();
		arrange(NULL);
	}
}

void
dockadd(Window w)
{
	if (!wintodock(w)) {
		docks = erealloc(docks, (ndocks + 1) * sizeof *docks);
		memset(&docks[ndocks], 0, sizeof *docks);
		docks[ndocks++].win = w;
		XSelectInput(dpy, w, PropertyChangeMask | StructureNotifyMask);
	}
	dockstrut(w);
	XMapRaised(dpy, w);
	updatestruts();
}

/* 1 when w was a dock (unmapped or gone): its struts no longer count. */
int
dockremove(Window w)
{
	Dock *d = wintodock(w);

	if (!d)
		return 0;
	*d = docks[--ndocks];
	updatestruts();
	return 1;
}

/* Shrink m's work area (wx, wy, ww, wh) by the struts that reach it: a
 * strut is measured from the edge of the screen and only covers the
 * stretch of that edge its range gives. */
void
applystruts(Monitor *m)
{
	int i, l = 0, r = 0, t = 0, b = 0;
	long *s;

	for (i = 0; i < ndocks; i++) {
		s = docks[i].strut;
		if (s[0] > 0 && s[4] <= m->my + m->mh - 1 && s[5] >= m->my)
			l = MAX(l, (int)(s[0] - m->mx));
		if (s[1] > 0 && s[6] <= m->my + m->mh - 1 && s[7] >= m->my)
			r = MAX(r, (int)(m->mx + m->mw - (sw - s[1])));
		if (s[2] > 0 && s[8] <= m->mx + m->mw - 1 && s[9] >= m->mx)
			t = MAX(t, (int)(s[2] - m->my));
		if (s[3] > 0 && s[10] <= m->mx + m->mw - 1 && s[11] >= m->mx)
			b = MAX(b, (int)(m->my + m->mh - (sh - s[3])));
	}
	/* a strut never takes more than half the monitor */
	l = MIN(MAX(l, 0), m->mw / 2);
	r = MIN(MAX(r, 0), m->mw / 2);
	t = MIN(MAX(t, 0), m->mh / 2);
	b = MIN(MAX(b, 0), m->mh / 2);
	m->wx += l;
	m->ww -= l + r;
	m->wy += t;
	m->wh -= t + b;
}

void
updateclientlist(void)
{
	Client *c;
	Monitor *m;

	XDeleteProperty(dpy, root, netatom[NetClientList]);
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			XChangeProperty(dpy, root, netatom[NetClientList],
				XA_WINDOW, 32, PropModeAppend,
				(unsigned char *) &(c->win), 1);
}

int
updategeom(void)
{
	int dirty = 0;

#ifdef XINERAMA
	if (XineramaIsActive(dpy)) {
		int i, j, n, nn;
		Client *c;
		Monitor *m;
		XineramaScreenInfo *info = XineramaQueryScreens(dpy, &nn);
		XineramaScreenInfo *unique = NULL;

		for (n = 0, m = mons; m; m = m->next, n++);
		/* only consider unique geometries as separate screens */
		unique = ecalloc(nn, sizeof(XineramaScreenInfo));
		for (i = 0, j = 0; i < nn; i++)
			if (isuniquegeom(unique, j, &info[i]))
				memcpy(&unique[j++], &info[i], sizeof(XineramaScreenInfo));
		XFree(info);
		nn = j;

		/* new monitors if nn > n */
		for (i = n; i < nn; i++) {
			for (m = mons; m && m->next; m = m->next);
			if (m)
				m->next = createmon();
			else
				mons = createmon();
		}
		for (i = 0, m = mons; i < nn && m; m = m->next, i++)
			if (i >= n
			|| unique[i].x_org != m->mx || unique[i].y_org != m->my
			|| unique[i].width != m->mw || unique[i].height != m->mh)
			{
				dirty = 1;
				m->num = i;
				m->mx = m->wx = unique[i].x_org;
				m->my = m->wy = unique[i].y_org;
				m->mw = m->ww = unique[i].width;
				m->mh = m->wh = unique[i].height;
				updatebarpos(m);
			}
		/* removed monitors if n > nn */
		for (i = nn; i < n; i++) {
			for (m = mons; m && m->next; m = m->next);
			while ((c = m->clients)) {
				dirty = 1;
				m->clients = c->next;
				detachstack(c);
				c->mon = mons;
				attach(c);
				attachstack(c);
			}
			if (m == selmon)
				selmon = mons;
			cleanupmon(m);
		}
		free(unique);
	} else
#endif /* XINERAMA */
	{ /* default monitor setup */
		if (!mons)
			mons = createmon();
		if (mons->mw != sw || mons->mh != sh) {
			dirty = 1;
			mons->mw = mons->ww = sw;
			mons->mh = mons->wh = sh;
			updatebarpos(mons);
		}
	}
	if (dirty) {
		selmon = mons;
		selmon = wintomon(root);
	}
	return dirty;
}

void
updatenumlockmask(void)
{
	unsigned int i, j;
	XModifierKeymap *modmap;

	numlockmask = 0;
	if (!(modmap = XGetModifierMapping(dpy)))
		return;
	for (i = 0; i < 8; i++)
		for (j = 0; j < modmap->max_keypermod; j++)
			if (modmap->modifiermap[i * modmap->max_keypermod + j]
				== XKeysymToKeycode(dpy, XK_Num_Lock))
				numlockmask = (1 << i);
	XFreeModifiermap(modmap);
}

void
updatesizehints(Client *c)
{
	long msize;
	XSizeHints size;

	if (!XGetWMNormalHints(dpy, c->win, &size, &msize))
		/* size is uninitialized, ensure that size.flags aren't used */
		size.flags = PSize;
	if (size.flags & PBaseSize) {
		c->basew = MAX(0, size.base_width);
		c->baseh = MAX(0, size.base_height);
	} else if (size.flags & PMinSize) {
		c->basew = MAX(0, size.min_width);
		c->baseh = MAX(0, size.min_height);
	} else
		c->basew = c->baseh = 0;
	if (size.flags & PResizeInc) {
		c->incw = MAX(0, size.width_inc);
		c->inch = MAX(0, size.height_inc);
	} else
		c->incw = c->inch = 0;
	if (size.flags & PMaxSize) {
		c->maxw = MAX(0, size.max_width);
		c->maxh = MAX(0, size.max_height);
	} else
		c->maxw = c->maxh = 0;
	if (size.flags & PMinSize) {
		c->minw = MAX(0, size.min_width);
		c->minh = MAX(0, size.min_height);
	} else if (size.flags & PBaseSize) {
		c->minw = MAX(0, size.base_width);
		c->minh = MAX(0, size.base_height);
	} else
		c->minw = c->minh = 0;
	if ((size.flags & PAspect) && size.min_aspect.x > 0 && size.max_aspect.y > 0) {
		c->mina = (float)size.min_aspect.y / size.min_aspect.x;
		c->maxa = (float)size.max_aspect.x / size.max_aspect.y;
	} else
		c->maxa = c->mina = 0.0;
	c->isfixed = (c->maxw && c->maxh && c->maxw == c->minw && c->maxh == c->minh);
	c->hintsvalid = 1;
}

void
updatestatus(void)
{
	char old[sizeof stext];

	memcpy(old, stext, sizeof old);
	if (!gettextprop(root, XA_WM_NAME, stext, sizeof(stext)))
		strcpy(stext, "dwm-"VERSION);
	if (!strcmp(old, stext)) /* a clock that sets the same text */
		return;
	drawbarlater(selmon);
	/* only a tray left of the status moves with its width */
	if (systrayonleft)
		updatesystray();
}


void
updatesystrayicongeom(Client *i, int w, int h)
{
	if (!i)
		return;
	/* polybar's tray-maxsize is 16px; dwm's applysizehints() would force
	 * the icon up to bh (20px), so scale it here without that floor. */
	i->h = systrayicon;
	if (w == h)
		i->w = systrayicon;
	else if (h > 0)
		i->w = (int)((float)systrayicon * ((float)w / (float)h));
	else
		i->w = systrayicon;
	if (i->w < 1)
		i->w = 1;
}

void
updatesystrayiconstate(Client *i, XPropertyEvent *ev)
{
	long flags;
	int code = 0;

	if (!showsystray || !systray || !i || ev->atom != xatom[XembedInfo] ||
			!(flags = getatomprop(i, xatom[XembedInfo])))
		return;

	if (flags & XEMBED_MAPPED && !i->tags) {
		i->tags = 1;
		code = XEMBED_WINDOW_ACTIVATE;
		XMapRaised(dpy, i->win);
		setclientstate(i, NormalState);
	}
	else if (!(flags & XEMBED_MAPPED) && i->tags) {
		i->tags = 0;
		code = XEMBED_WINDOW_DEACTIVATE;
		XUnmapWindow(dpy, i->win);
		setclientstate(i, WithdrawnState);
	}
	else
		return;
	sendevent(i->win, xatom[Xembed], StructureNotifyMask, CurrentTime, code, 0,
			systray->win, XEMBED_EMBEDDED_VERSION);
}

void
updatesystray(void)
{
	XSetWindowAttributes wa;
	XWindowChanges wc;
	Client *i;
	Monitor *m = systraytomon(NULL);
	unsigned int x = m->wx + m->ww; /* the bar's right end (docks' struts) */
	unsigned int stextw = TEXTW(stext) - lrpad + systrayspacing;
	unsigned int w = 1;

	if (!showsystray)
		return;
	if (systrayonleft)
		x -= stextw + lrpad / 2;
	if (!systray) {
		/* init systray */
		if (!(systray = (Systray *)calloc(1, sizeof(Systray))))
			die("fatal: could not malloc() %u bytes\n", sizeof(Systray));
		systray->win = XCreateSimpleWindow(dpy, root, x, m->by, w, bh, 0, 0, scheme[SchemeSel][ColBg].pixel);
		wa.event_mask        = ButtonPressMask | ExposureMask;
		wa.override_redirect = True;
		wa.background_pixel  = scheme[SchemeNorm][ColBg].pixel;
		XSelectInput(dpy, systray->win, SubstructureNotifyMask);
		XChangeProperty(dpy, systray->win, netatom[NetSystemTrayOrientation], XA_CARDINAL, 32,
				PropModeReplace, (unsigned char *)&netatom[NetSystemTrayOrientationHorz], 1);
		XChangeWindowAttributes(dpy, systray->win, CWEventMask|CWOverrideRedirect|CWBackPixel, &wa);
		XMapRaised(dpy, systray->win);
		XSetSelectionOwner(dpy, netatom[NetSystemTray], systray->win, CurrentTime);
		if (XGetSelectionOwner(dpy, netatom[NetSystemTray]) == systray->win) {
			sendevent(root, xatom[Manager], StructureNotifyMask, CurrentTime, netatom[NetSystemTray], systray->win, 0, 0);
			XSync(dpy, False);
		}
		else {
			fprintf(stderr, "dwm: unable to obtain system tray.\n");
			XDestroyWindow(dpy, systray->win);
			free(systray);
			systray = NULL;
			return;
		}
	}
	for (w = 0, i = systray->icons; i; i = i->next) {
		/* make sure the background color stays the same */
		wa.background_pixel  = scheme[SchemeNorm][ColBg].pixel;
		XChangeWindowAttributes(dpy, i->win, CWBackPixel, &wa);
		XMapRaised(dpy, i->win);
		w += systrayspacing;
		i->x = w;
		XMoveResizeWindow(dpy, i->win, i->x,
			i->h < bh ? (bh - i->h) / 2 : 0, i->w, i->h);
		w += i->w;
		if (i->mon != m)
			i->mon = m;
	}
	w = w ? w + systrayspacing : 1;
	x -= w;
	XMoveResizeWindow(dpy, systray->win, x, m->by, w, bh);
	wc.x = x; wc.y = m->by; wc.width = w; wc.height = bh;
	wc.stack_mode = Above; wc.sibling = m->barwin;
	XConfigureWindow(dpy, systray->win, CWX|CWY|CWWidth|CWHeight|CWSibling|CWStackMode, &wc);
	XMapWindow(dpy, systray->win);
	XMapSubwindows(dpy, systray->win);
	/* redraw background */
	XSetForeground(dpy, drw->gc, scheme[SchemeNorm][ColBg].pixel);
	XFillRectangle(dpy, systray->win, drw->gc, 0, 0, w, bh);
}

/* 1 when the title changed (and its title bar was redrawn) */
int
updatetitle(Client *c)
{
	char old[sizeof c->name];

	memcpy(old, c->name, sizeof old);
	if (!gettextprop(c->win, netatom[NetWMName], c->name, sizeof c->name))
		gettextprop(c->win, XA_WM_NAME, c->name, sizeof c->name);
	if (c->name[0] == '\0') /* hack to mark broken clients */
		strcpy(c->name, broken);
	if (!strcmp(old, c->name))
		return 0;
	c->taskcap = -1;
	if (c->title) {
		drawclienttitles(c);
		ipcwindowevent(c, "title");
	}
	return 1;
}

void
updatewindowtype(Client *c)
{
	Atom state = getatomprop(c, netatom[NetWMState]);
	Atom wtype = getatomprop(c, netatom[NetWMWindowType]);

	/* manage() calls this before the frame exists; it applies the
	 * fullscreen state itself once the client is reparented. */
	if (c->frame && state == netatom[NetWMFullscreen])
		setfullscreen(c, 1);
	if (wtype == netatom[NetWMWindowTypeDialog]
	|| wtype == netatom[NetWMWindowTypeUtility]
	|| wtype == netatom[NetWMWindowTypeSplash]
	|| wtype == netatom[NetWMWindowTypeToolbar]
	|| wtype == netatom[NetWMWindowTypeNotification])
		c->isfloating = 1;
}

void
updatewmhints(Client *c)
{
	XWMHints *wmh;

	if ((wmh = XGetWMHints(dpy, c->win))) {
		if (c == selmon->sel && wmh->flags & XUrgencyHint) {
			wmh->flags &= ~XUrgencyHint;
			XSetWMHints(dpy, c->win, wmh);
		} else
			c->isurgent = (wmh->flags & XUrgencyHint) ? 1 : 0;
		if (wmh->flags & InputHint)
			c->neverfocus = !wmh->input;
		else
			c->neverfocus = 0;
		XFree(wmh);
	}
}

/* ~/.dwm/tasks: one task label per line, read at startup. */
static int
taskspath(char *path, size_t size, const char *suffix)
{
	const char *home = getenv("HOME");

	if (!home || !*home)
		return 0;
	return snprintf(path, size, "%s/.dwm/tasks%s", home, suffix) < (int)size;
}

/* Copy a label, cut at a UTF-8 character boundary. */
static void
copytaskname(char *dst, const char *src)
{
	size_t n = strlen(src);

	if (n > TASKNAMELEN - 1) {
		n = TASKNAMELEN - 1;
		while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80)
			n--;
	}
	memcpy(dst, src, n);
	dst[n] = '\0';
}

void
loadtasks(void)
{
	char path[PATH_MAX], line[256], hex[8], *tab;
	FILE *f;
	size_t l;
	unsigned int i;

	tasknames = ecalloc(MAXTASKS, sizeof *tasknames);
	memset(taskcolors, 0, sizeof taskcolors);
	ntasks = 0;
	if (taskspath(path, sizeof path, "") && (f = fopen(path, "r"))) {
		while (ntasks < MAXTASKS && fgets(line, sizeof line, f)) {
			l = strcspn(line, "\r\n");
			line[l] = '\0';
			/* "label<TAB>#rrggbb": the task's border colour */
			hex[0] = '\0';
			if ((tab = strrchr(line, '\t')) && parsecolor(tab + 1, hex))
				*tab = '\0';
			else
				hex[0] = '\0';
			if (*line) {
				memcpy(taskcolors[ntasks].hex, hex, sizeof hex);
				copytaskname(tasknames[ntasks++], line);
			}
		}
		fclose(f);
	}
	for (i = 0; !ntasks && i < LENGTH(deftasks) && i < MAXTASKS; i++)
		copytaskname(tasknames[i], deftasks[i]);
	if (!ntasks)
		ntasks = i;
	if (!ntasks)
		copytaskname(tasknames[ntasks++], "1");
	seltask = prevtask = 0;
}

/* Written atomically so a crash never leaves a half file. */
void
savetasks(void)
{
	char path[PATH_MAX], tmp[PATH_MAX], suffix[32], *slash;
	FILE *f;
	int i, ok;

	snprintf(suffix, sizeof suffix, ".%ld", (long)getpid());
	if (!taskspath(path, sizeof path, "") || !taskspath(tmp, sizeof tmp, suffix))
		return;
	if ((slash = strrchr(path, '/'))) {
		*slash = '\0';
		mkdir(path, 0755);
		*slash = '/';
	}
	if (!(f = fopen(tmp, "w"))) {
		fprintf(stderr, "dwm: cannot write %s: %s\n", tmp, strerror(errno));
		return;
	}
	for (i = 0; i < ntasks; i++)
		fprintf(f, "%s%s%s\n", tasknames[i], taskcolors[i].hex[0] ? "\t" : "",
			taskcolors[i].hex);
	ok = !ferror(f);
	if (fclose(f) || !ok || rename(tmp, path) == -1) {
		fprintf(stderr, "dwm: cannot write %s: %s\n", path, strerror(errno));
		unlink(tmp);
	}
}

/* EWMH desktops: every tag of every task, desktop = task * NTAGS + tag,
 * named "<task>:<tag>". */
void
updatedesktops(void)
{
	long ndesk = ntasks * NTAGS;
	size_t size = ndesk * (TASKNAMELEN + 16), len = 0;
	char *names = ecalloc(1, size);
	int t;
	unsigned int i;

	XChangeProperty(dpy, root, netatom[NetNumberOfDesktops], XA_CARDINAL, 32,
		PropModeReplace, (unsigned char *)&ndesk, 1);
	for (t = 0; t < ntasks; t++)
		for (i = 0; i < NTAGS; i++)
			len += snprintf(names + len, size - len, "%s:%s", tasknames[t], tags[i]) + 1;
	XChangeProperty(dpy, root, netatom[NetDesktopNames],
		XInternAtom(dpy, "UTF8_STRING", False), 8,
		PropModeReplace, (unsigned char *)names, len);
	free(names);
}

/* Make task t the active one on every monitor. Each monitor keeps, per
 * task, its viewed tags and its focused window. */
void
switchtask(int t)
{
	Monitor *m;
	Client *c;
	TaskView *tv;

	if (t < 0 || t >= ntasks || t == seltask)
		return;
	if (selmon->sel)
		unfocus(selmon->sel, 0);
	for (m = mons; m; m = m->next) {
		tv = &m->taskview[seltask];
		tv->tagset[0] = m->tagset[0];
		tv->tagset[1] = m->tagset[1];
		tv->seltags = m->seltags;
		tv->sel = m->sel ? m->sel->win : 0;
	}
	prevtask = seltask;
	seltask = t;
	for (m = mons; m; m = m->next) {
		tv = &m->taskview[t];
		m->tagset[0] = tv->tagset[0];
		m->tagset[1] = tv->tagset[1];
		m->seltags = tv->seltags;
		c = tv->sel ? wintoclient(tv->sel) : NULL;
		if (!c || c->mon != m || !ISVISIBLE(c)) {
			/* sticky windows only when nothing else is there */
			for (c = m->stack; c && (!ISVISIBLE(c) || c->issticky); c = c->snext);
			if (!c)
				for (c = m->stack; c && !ISVISIBLE(c); c = c->snext);
		}
		if (c) {
			detachstack(c);
			attachstack(c);
		}
		m->sel = c;
	}
	arrange(NULL);
	focus(selmon->sel);
}

void
viewtask(const Arg *arg)
{
	if (arg->i == seltask) {
		/* the active task again: back and forth, like the tags */
		if (taskbackandforth && prevtask != seltask)
			switchtask(prevtask);
		return;
	}
	switchtask(arg->i);
}

void
cycletask(const Arg *arg)
{
	switchtask(((seltask + arg->i) % ntasks + ntasks) % ntasks);
}

void
lasttask(const Arg *arg)
{
	(void)arg;
	switchtask(prevtask);
}

/* Move the focused window to another task, keeping its tags. */
void
movetotask(const Arg *arg)
{
	Client *c = selmon->sel;
	Node *n;

	if (!c || arg->i < 0 || arg->i >= ntasks || arg->i == c->task)
		return;
	if ((n = selcont())) {
		contsend(n, arg->i, c->tags);
		return;
	}
	setsticky(c, 0);
	c->task = arg->i;
	focus(NULL);
	arrange(c->mon);
}

/* Open a task slot at pos: later tasks, their windows and per-task state
 * move up by one. */
void
taskinsert(int pos)
{
	Monitor *m;
	Client *c;
	unsigned int from = pos * NTAGS, cnt = (ntasks - pos) * NTAGS, i;

	cpclose();
	memmove(tasknames + pos + 1, tasknames + pos, (ntasks - pos) * sizeof *tasknames);
	memmove(taskcolors + pos + 1, taskcolors + pos, (ntasks - pos) * sizeof *taskcolors);
	memset(&taskcolors[pos], 0, sizeof taskcolors[pos]);
	for (m = mons; m; m = m->next) {
		memmove(m->taskview + pos + 1, m->taskview + pos,
			(ntasks - pos) * sizeof *m->taskview);
		memset(&m->taskview[pos], 0, sizeof m->taskview[pos]);
		m->taskview[pos].tagset[0] = m->taskview[pos].tagset[1] = 1;
		/* the slots past the last task hold empty trees */
		for (i = 0; i < NTAGS; i++)
			nodefree(m->trees[ntasks * NTAGS + i]);
		memmove(m->trees + from + NTAGS, m->trees + from, cnt * sizeof *m->trees);
		for (i = 0; i < NTAGS; i++)
			initpertag(m, from + i);
		for (c = m->clients; c; c = c->next)
			if (c->task >= pos)
				c->task++;
	}
	ntasks++;
	if (seltask >= pos)
		seltask++;
	if (prevtask >= pos)
		prevtask++;
}

/* Close the slot of task pos, which must have no windows and not be the
 * active task. */
void
taskremove(int pos)
{
	Monitor *m;
	Client *c;
	unsigned int from = pos * NTAGS, cnt = (ntasks - pos - 1) * NTAGS, i;

	cpclose();
	memmove(tasknames + pos, tasknames + pos + 1, (ntasks - pos - 1) * sizeof *tasknames);
	taskcolorfree(pos);
	memmove(taskcolors + pos, taskcolors + pos + 1, (ntasks - pos - 1) * sizeof *taskcolors);
	memset(&taskcolors[ntasks - 1], 0, sizeof taskcolors[ntasks - 1]);
	for (m = mons; m; m = m->next) {
		memmove(m->taskview + pos, m->taskview + pos + 1,
			(ntasks - pos - 1) * sizeof *m->taskview);
		for (i = 0; i < NTAGS; i++)
			nodefree(m->trees[from + i]);
		memmove(m->trees + from, m->trees + from + NTAGS, cnt * sizeof *m->trees);
		for (i = 0; i < NTAGS; i++)
			initpertag(m, (ntasks - 1) * NTAGS + i);
		memset(&m->taskview[ntasks - 1], 0, sizeof m->taskview[ntasks - 1]);
		m->taskview[ntasks - 1].tagset[0] = m->taskview[ntasks - 1].tagset[1] = 1;
		for (c = m->clients; c; c = c->next)
			if (c->task > pos)
				c->task--;
	}
	ntasks--;
	if (seltask > pos)
		seltask--;
	if (prevtask > pos)
		prevtask--;
	else if (prevtask == pos)
		prevtask = seltask;
}

/* A new task right after the active one, named with the lowest free
 * number; the bar then asks for its label (Escape keeps the number). */
void
newtask(const Arg *arg)
{
	char name[16];
	int n, t, used, pos = seltask + 1;

	(void)arg;
	if (ntasks >= MAXTASKS)
		return;
	for (n = 1; ; n++) {
		snprintf(name, sizeof name, "%d", n);
		for (used = 0, t = 0; t < ntasks && !used; t++)
			used = !strcmp(tasknames[t], name);
		if (!used)
			break;
	}
	taskinsert(pos);
	copytaskname(tasknames[pos], name);
	savetasks();
	updatedesktops();
	switchtask(pos);
	renametask(&(Arg){ .i = pos });
}

/* Remove the active task; its windows go, with their tags, to the
 * neighbouring task, which becomes the active one. */
void
deltask(const Arg *arg)
{
	Monitor *m;
	Client *c;
	int t = seltask, dest = seltask > 0 ? seltask - 1 : 1;

	(void)arg;
	if (ntasks <= 1)
		return;
	switchtask(dest);
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->task == t)
				c->task = dest;
	taskremove(t);
	savetasks();
	updatedesktops();
	arrange(NULL);
	focus(NULL);
}

/* Edit a task's label in place, in its bar cell; the keyboard is grabbed
 * until Return (keep, empty = unchanged) or Escape (cancel). */
void
renametask(const Arg *arg)
{
	int t = arg->i < 0 ? seltask : arg->i, i;

	if (t >= ntasks)
		return;
	cpclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	/* the key that started the prompt may still be held: retry briefly */
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	renaming = t;
	promptbuf[0] = '\0';
	if (xic)
		XSetICFocus(xic);
	drawbars();
}

void
promptend(int commit)
{
	char *s = promptbuf, *e;

	if (renaming < 0)
		return;
	/* trim the label */
	while (*s == ' ')
		s++;
	for (e = s + strlen(s); e > s && e[-1] == ' '; e--);
	*e = '\0';
	if (commit && *s && renaming < ntasks && strcmp(tasknames[renaming], s)) {
		copytaskname(tasknames[renaming], s);
		savetasks();
		updatedesktops();
	}
	renaming = -1;
	promptbuf[0] = '\0';
	if (xic)
		XUnsetICFocus(xic);
	XUngrabKeyboard(dpy, CurrentTime);
	drawbars();
}

void
promptkey(XEvent *e)
{
	XKeyEvent *ev = &e->xkey;
	char buf[64];
	KeySym ksym = NoSymbol;
	Status status;
	size_t len, cur;
	int n;

	if (XFilterEvent(e, None))
		return;
	if (xic)
		n = Xutf8LookupString(xic, ev, buf, sizeof buf - 1, &ksym, &status);
	else
		n = XLookupString(ev, buf, sizeof buf - 1, &ksym, NULL);
	if (n < 0)
		n = 0;
	buf[n] = '\0';
	cur = strlen(promptbuf);
	if (ev->state & ControlMask) {
		if (ksym == XK_u || ksym == XK_U)
			promptbuf[0] = '\0';
		else if (ksym == XK_g || ksym == XK_bracketleft)
			promptend(0);
		else if (ksym == XK_m || ksym == XK_j)
			promptend(1);
		else
			return;
		drawbars();
		return;
	}
	switch (ksym) {
	case XK_Return:
	case XK_KP_Enter:
		promptend(1);
		return;
	case XK_Escape:
		promptend(0);
		return;
	case XK_BackSpace:
		/* drop one UTF-8 character */
		while (cur > 0 && ((unsigned char)promptbuf[--cur] & 0xC0) == 0x80);
		promptbuf[cur] = '\0';
		break;
	default:
		if (!n || (unsigned char)buf[0] < 0x20 || buf[0] == 0x7f)
			return;
		len = strlen(buf);
		if (cur + len > TASKNAMELEN - 1)
			return;
		memcpy(promptbuf + cur, buf, len + 1);
		break;
	}
	drawbars();
}

void
view(const Arg *arg)
{
	if ((arg->ui & TAGMASK) == selmon->tagset[selmon->seltags]) {
		/* i3 workspace_auto_back_and_forth: selecting the current tag
		 * again goes back to the previous one, like Mod+Tab. */
		if (!autobackandforth || !(arg->ui & TAGMASK)
		|| selmon->tagset[selmon->seltags ^ 1] == selmon->tagset[selmon->seltags])
			return;
		selmon->seltags ^= 1;
		viewswitch = 1;
		focus(NULL);
		viewswitch = 0;
		arrange(selmon);
		return;
	}
	selmon->seltags ^= 1; /* toggle sel tagset */
	if (arg->ui & TAGMASK)
		selmon->tagset[selmon->seltags] = arg->ui & TAGMASK;
	viewswitch = 1;
	focus(NULL);
	viewswitch = 0;
	arrange(selmon);
}

Client *
wintoclient(Window w)
{
	Client *c;
	Monitor *m;

	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->win == w || c->frame == w || c->title == w)
				return c;
	return NULL;
}

Client *
wintosystrayicon(Window w) {
	Client *i = NULL;

	if (!showsystray || !systray || !w)
		return i;
	for (i = systray->icons; i && i->win != w; i = i->next) ;
	return i;
}

Monitor *
wintomon(Window w)
{
	int x, y;
	Client *c;
	Monitor *m;

	if (w == root && getrootptr(&x, &y))
		return recttomon(x, y, 1, 1);
	for (m = mons; m; m = m->next)
		if (w == m->barwin)
			return m;
	if ((c = wintoclient(w)))
		return c->mon;
	if (wintodeco(w, &m))
		return m;
	return selmon;
}

/* Interactive move/resize follows the monitor's vblank: each pointer
 * motion only records the new geometry, and it is applied when the X
 * server reports the next vblank (PresentCompleteNotify for a
 * PresentNotifyMSC request). The request goes to vsyncwin, an unmapped
 * 1x1 window moved to the centre of the monitor holding the client, so
 * the server picks that monitor's CRTC. Without Present the geometry is
 * applied at most refreshrate times per second instead. */
void
vsyncinit(void)
{
#ifdef PRESENT
	int ev, err, major = 1, minor = 0;
	XSetWindowAttributes wa;

	presentop = -1;
	if (!vsync || !XPresentQueryExtension(dpy, &presentop, &ev, &err)
	|| !XPresentQueryVersion(dpy, &major, &minor)) {
		presentop = -1;
		return;
	}
	wa.override_redirect = True;
	vsyncwin = XCreateWindow(dpy, root, 0, 0, 1, 1, 0, CopyFromParent,
		InputOutput, CopyFromParent, CWOverrideRedirect, &wa);
	XPresentSelectInput(dpy, vsyncwin, PresentCompleteNotifyMask);
#endif /* PRESENT */
}

/* A new drag: forget the vblank requested by the previous one (its late
 * CompleteNotify no longer matches vsyncserial). */
void
vsyncreset(void)
{
	vsyncarmed = 0;
	vsynclast = 0;
}

/* Called with the time of each pointer motion of a drag: returns 1 to
 * hold the new geometry until vsyncdone(), 0 to apply it now. */
int
vsyncdefer(Client *c, Time t)
{
#ifdef PRESENT
	Monitor *m;
	int x, y;

	if (presentop >= 0) {
		if (vsyncarmed && t - vsynclast < VSYNCTIMEOUT)
			return 1;
		m = recttomon(c->x, c->y, c->w, c->h);
		x = m->mx + m->mw / 2;
		y = m->my + m->mh / 2;
		if (x != vsyncx || y != vsyncy) {
			XMoveWindow(dpy, vsyncwin, x, y);
			vsyncx = x;
			vsyncy = y;
		}
		/* divisor 1, remainder 0: the first vblank after the current one */
		XPresentNotifyMSC(dpy, vsyncwin, ++vsyncserial, 0, 1, 0);
		vsynclast = t;
		if (vsyncarmed) /* the last vblank never came (CRTC off?) */
			return 0;
		vsyncarmed = 1;
		return 1;
	}
#endif /* PRESENT */
	if (t - vsynclast <= (Time)(1000 / refreshrate))
		return 1;
	vsynclast = t;
	return 0;
}

/* Whether ev is the vblank the current drag waits for. */
int
vsyncdone(XEvent *ev)
{
#ifdef PRESENT
	XPresentCompleteNotifyEvent *ce;
	int ours = 0;

	if (presentop < 0 || ev->type != GenericEvent
	|| ev->xcookie.extension != presentop
	|| (!ev->xcookie.data && !XGetEventData(dpy, &ev->xcookie)))
		return 0;
	ce = ev->xcookie.data;
	if (ev->xcookie.evtype == PresentCompleteNotify
	&& vsyncarmed && ce->serial_number == vsyncserial) {
		vsyncarmed = 0;
		ours = 1;
	}
	XFreeEventData(dpy, &ev->xcookie);
	return ours;
#else
	(void)ev;
	return 0;
#endif /* PRESENT */
}

/* There's no way to check accesses to destroyed windows, thus those cases are
 * ignored (especially on UnmapNotify's). Other types of errors call Xlibs
 * default error handler, which may call exit. */
int
xerror(Display *d, XErrorEvent *ee)
{
	if (ee->error_code == BadWindow
	|| (ee->request_code == X_SetInputFocus && ee->error_code == BadMatch)
	|| (ee->request_code == X_PolyText8 && ee->error_code == BadDrawable)
	|| (ee->request_code == X_PolyFillRectangle && ee->error_code == BadDrawable)
	|| (ee->request_code == X_PolySegment && ee->error_code == BadDrawable)
	|| (ee->request_code == X_ConfigureWindow && ee->error_code == BadMatch)
	|| (ee->request_code == X_GrabButton && ee->error_code == BadAccess)
	|| (ee->request_code == X_GrabKey && ee->error_code == BadAccess)
	|| (ee->request_code == X_CopyArea && ee->error_code == BadDrawable)
	|| (ee->request_code == X_GetGeometry && ee->error_code == BadDrawable)
	|| compignore(ee))
		return 0;
	fprintf(stderr, "dwm: fatal error: request code=%d, error code=%d\n",
		ee->request_code, ee->error_code);
	return xerrorxlib(d, ee); /* may call exit */
}

int
xerrordummy(Display *d, XErrorEvent *ee)
{
	return 0;
}

/* Startup Error handler to check if another window manager
 * is already running. */
int
xerrorstart(Display *d, XErrorEvent *ee)
{
	die("dwm: another window manager is already running");
	return -1;
}

Monitor *
systraytomon(Monitor *m) {
	Monitor *t;
	int i, n;
	if(!systraypinning) {
		if(!m)
			return selmon;
		return m == selmon ? m : NULL;
	}
	for(n = 1, t = mons; t && t->next; n++, t = t->next) ;
	for(i = 1, t = mons; t && t->next && i < systraypinning; i++, t = t->next) ;
	if(systraypinningfailfirst && n < systraypinning)
		return mons;
	return t;
}

/* ---- task overview ------------------------------------------------------
 * A panel over the focused monitor with one row per task and one cell per
 * tag showing the icons of its windows, and under them the icon and title of
 * each window of the selected cell. Arrows move, Return
 * or a click goes there, 1..0 go to that tag of the selected task, Escape
 * or Mod+o closes it. Typing searches every window (search.c): the cells
 * keep the matching ones, the last line lists them, best first, the arrows
 * pick one and Return goes to it; Escape clears the search. */

static const int ovpad = 8, ovgap = 4;

/* Whether c is shown in the overview's cells: all of them, or while
 * searching those that match. */
static int
ovshows(Client *c)
{
	int i;

	if (!ovquery[0])
		return 1;
	for (i = 0; i < ovmatchn; i++)
		if (ovmatch[i] == c)
			return 1;
	return 0;
}

/* The selected cell follows the selected match. */
static void
ovfollow(void)
{
	Client *c;

	if (!ovquery[0] || !ovmatchn)
		return;
	c = ovmatch[ovmsel];
	ovtask = c->task;
	if ((c->tags & TAGMASK) != TAGMASK)
		ovtag = ffs((int)c->tags) - 1;
}

/* ovmatch: every window that matches ovquery, the best first. */
static void
ovfilter(void)
{
	static int *scores;
	static int scap;
	Monitor *m;
	Client *c;
	int j, sc;

	ovmatchn = ovmsel = 0;
	if (!ovquery[0])
		return;
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next) {
			if ((sc = winscore(c, ovquery)) == WINNOMATCH)
				continue;
			if (ovmatchn >= ovmatchcap) {
				ovmatchcap = ovmatchcap ? 2 * ovmatchcap : 16;
				ovmatch = erealloc(ovmatch, ovmatchcap * sizeof *ovmatch);
			}
			if (scap < ovmatchcap) {
				scap = ovmatchcap;
				scores = erealloc(scores, scap * sizeof *scores);
			}
			for (j = ovmatchn; j > 0 && scores[j - 1] < sc; j--) {
				scores[j] = scores[j - 1];
				ovmatch[j] = ovmatch[j - 1];
			}
			scores[j] = sc;
			ovmatch[j] = c;
			ovmatchn++;
		}
	ovfollow();
}

static int
ovrowh(void)
{
	return bh;
}

/* A task's row: the line of cells, then their thumbnails. */
static int
ovrowstep(void)
{
	return ovrowh() + (ovthh ? ovthh + 6 : 0);
}

/* Fit the panel on m: as many icons per cell as there is room for. */
static void
ovgeometry(Monitor *m)
{
	char label[TASKNAMELEN], text[TASKNAMELEN + 4];
	int t;

	ovlw = 0;
	for (t = 0; t < ntasks; t++) {
		truncatechars(tasknames[t], label, sizeof label, 16);
		snprintf(text, sizeof text, " %s ", label);
		ovlw = MAX(ovlw, textwidth(text) + 8);
	}
	for (ovicons = 6; ; ovicons--) {
		ovcw = textwidth(" 10 ") + ovicons * (ICONSIZE + 2) + textwidth("+99") + 6;
		ovw = 2 * ovpad + ovlw + (int)NTAGS * ovcw;
		if (ovw <= m->ww - 40 || ovicons == 1)
			break;
	}
	/* with the compositor, a thumbnail of the workspace under each
	 * cell, as wide as the cell, as tall as there is room for */
	ovthh = 0;
	if (ovthumbs && compon) {
		int h = (ovcw - 6) * m->mh / MAX(1, m->mw);
		int maxh = (m->wh - 40 - 2 * ovpad - ntasks * ovgap - ovrowh()) / MAX(1, ntasks)
			- ovrowh() - 6;

		if ((h = MIN(h, maxh)) >= 24)
			ovthh = h;
	}
	/* last line: the titles of the selected cell's windows */
	ovh = 2 * ovpad + ntasks * ovrowstep() + ntasks * ovgap + ovrowh();
	ovx = m->wx + (m->ww - ovw) / 2;
	ovy = m->wy + (m->wh - ovh) / 2;
}

static void
ovdrawframe(int x, int w, int h)
{
	drw_setscheme(drw, scheme[SchemeAccent]);
	drw_rect(drw, x, 0, w, 1, 1, 0);
	drw_rect(drw, x, h - 1, w, 1, 1, 0);
	drw_rect(drw, x, 0, 1, h, 1, 0);
	drw_rect(drw, x + w - 1, 0, 1, h, 1, 0);
}

/* Under each cell, the workspace as it looks: the desktop and its
 * windows (tiled, then floating, then fullscreen) at their place, scaled;
 * their live image, or the last one for a workspace not on screen. The
 * selected cell is framed in the accent colour, the one on screen like
 * the selected label. */
static void
ovdrawthumbs(void)
{
	Monitor *m;
	Client *c;
	GC gc = drw->gc;
	unsigned int bit;
	int t, i, x, y, w = ovcw - 6, h = ovthh, pass, cx, cy, cw, ch, cur;

	if (!ovactive || !ovthh)
		return;
	for (t = 0; t < ntasks; t++)
		for (i = 0; i < (int)NTAGS; i++) {
			bit = 1u << i;
			x = ovpad + ovlw + i * ovcw + 2;
			y = ovpad + t * (ovrowstep() + ovgap) + ovrowh() + 3;
			cur = t == seltask && (selmon->tagset[selmon->seltags] & bit);
			XSetForeground(dpy, gc, t == ovtask && i == ovtag
				? scheme[SchemeAccent][ColFg].pixel
				: cur ? scheme[SchemeSel][ColBg].pixel
				: scheme[SchemeNorm][ColBorder].pixel);
			XFillRectangle(dpy, ovwin, gc, x - 2, y - 2, w + 4, h + 4);
			compthumbdesk(ovwin, selmon->mx, selmon->my, selmon->mw, selmon->mh,
				x, y, w, h);
			compthumbclip(ovwin, x, y, w, h);
			for (pass = 0; pass < 3; pass++)
				for (m = mons; m; m = m->next)
					for (c = m->clients; c; c = c->next) {
						if (c->task != t || !(c->tags & bit) || c->minimized
						|| (c->tags & TAGMASK) == TAGMASK)
							continue;
						if (pass != (c->isfullscreen ? 2 : c->isfloating ? 1 : 0)
						|| (pass == 0 && c->tabhidden))
							continue;
						cx = x + (c->x - m->mx) * w / MAX(1, m->mw);
						cy = y + (c->y - m->my) * h / MAX(1, m->mh);
						cw = MAX(1, c->w * w / MAX(1, m->mw));
						ch = MAX(1, c->h * h / MAX(1, m->mh));
						if (compthumb(ovwin, c->frame, cx, cy, cw, ch))
							continue;
						/* never shown since dwm started: a box */
						cw = MIN(cx + cw, x + w) - MAX(cx, x);
						ch = MIN(cy + ch, y + h) - MAX(cy, y);
						if (cw > 0 && ch > 0) {
							XSetForeground(dpy, gc, scheme[SchemeNorm][ColBg].pixel);
							XFillRectangle(dpy, ovwin, gc, MAX(cx, x), MAX(cy, y), cw, ch);
						}
					}
			compthumbclip(ovwin, 0, 0, 0, 0);
		}
	ovthumbsdrawn = nowms();
	thumbsdirty = 0;
}

/* Below the rows, one label (icon and title) for each window of the
 * selected cell, side by side, the focused one highlighted. */
static void
ovdrawtitles(void)
{
	Monitor *m;
	Client *c;
	int n = 0, k = 0, x, w, lw, iw, sel, rh = ovrowh();
	unsigned int bit = 1u << ovtag;
	char text[sizeof ovquery + 16];

	w = ovw - 2 * ovpad;
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, ovw, rh, 1, 1);
	if (ovquery[0]) {
		/* searching: the query, then the matches side by side */
		snprintf(text, sizeof text, "Search: %s_", ovquery);
		lw = MIN(textwidth(text) + 8, w / 3);
		drw_setscheme(drw, scheme[SchemeTask]);
		drw_text(drw, ovpad, 0, lw, rh, 2, text, 0);
		x = ovpad + lw;
		w -= lw;
		if (!ovmatchn)
			drw_text(drw, x, 0, w, rh, 2, "(no window matches)", 0);
		for (k = 0; k < ovmatchn; k++) {
			c = ovmatch[k];
			n = x + k * w / ovmatchn;
			lw = x + (k + 1) * w / ovmatchn - n - (k + 1 < ovmatchn ? ovgap : 0);
			if (lw <= 4)
				continue;
			sel = k == ovmsel;
			drw_setscheme(drw, scheme[sel ? SchemeSel : SchemeNorm]);
			drw_rect(drw, n, 0, lw, rh, 1, 1);
			iw = 0;
			if (c->icon && lw > ICONSIZE + 4) {
				drw_icon(drw, n + 2, (rh - ICONSIZE) / 2, c->icon,
					&scheme[sel ? SchemeSel : SchemeNorm][ColBg]);
				iw = ICONSIZE + 4;
			}
			if (lw - iw - 2 > 0)
				drw_text(drw, n + 2 + iw, 0, lw - iw - 2, rh, 2, c->name, 0);
		}
		XCopyArea(dpy, drw->drawable, ovwin, drw->gc, 0, 0, ovw, rh,
			0, ovpad + ntasks * (ovrowstep() + ovgap));
		return;
	}
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->task == ovtask && (c->tags & bit) && (c->tags & TAGMASK) != TAGMASK)
				n++;
	if (!n)
		drw_text(drw, ovpad, 0, w, rh, 2, "(empty)", 0);
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next) {
			if (c->task != ovtask || !(c->tags & bit) || (c->tags & TAGMASK) == TAGMASK)
				continue;
			x = ovpad + k * w / n;
			lw = (k + 1) * w / n - k * w / n - (k + 1 < n ? ovgap : 0);
			k++;
			if (lw <= 4)
				continue;
			sel = c == c->mon->sel && c->tags & c->mon->tagset[c->mon->seltags];
			drw_setscheme(drw, scheme[sel ? SchemeSel : SchemeNorm]);
			drw_rect(drw, x, 0, lw, rh, 1, 1);
			iw = 0;
			if (c->icon && lw > ICONSIZE + 4) {
				drw_icon(drw, x + 2, (rh - ICONSIZE) / 2, c->icon,
					&scheme[sel ? SchemeSel : SchemeNorm][ColBg]);
				iw = ICONSIZE + 4;
			}
			if (lw - iw - 2 > 0)
				drw_text(drw, x + 2 + iw, 0, lw - iw - 2, rh, 2, c->name, 0);
		}
	XCopyArea(dpy, drw->drawable, ovwin, drw->gc, 0, 0, ovw, rh,
		0, ovpad + ntasks * (ovrowstep() + ovgap));
}

static void
ovdraw(void)
{
	Monitor *m;
	Client *c;
	char label[TASKNAMELEN], text[TASKNAMELEN + 8], letter[8];
	int t, i, x, n, shown, cur, urg, occ, rh = ovrowh(), numw, lsch;
	unsigned int bit;

	if (!ovactive)
		return;
	XClearWindow(dpy, ovwin);
	for (t = 0; t < ntasks; t++) {
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_rect(drw, 0, 0, ovw, rh, 1, 1);
		/* task label */
		for (urg = 0, m = mons; m; m = m->next)
			for (c = m->clients; c; c = c->next)
				urg |= c->task == t && c->isurgent;
		truncatechars(tasknames[t], label, sizeof label, 16);
		snprintf(text, sizeof text, " %s ", label);
		lsch = urg ? SchemeTaskUrg : t == seltask ? SchemeTaskSel : SchemeTask;
		drw_setscheme(drw, scheme[lsch]);
		drw_rect(drw, ovpad, 0, ovlw - 8, rh, 1, 1);
		drw_text(drw, ovpad, 0, ovlw - 8, rh, 0, text, 0);
		/* tag cells */
		for (i = 0; i < (int)NTAGS; i++) {
			bit = 1u << i;
			x = ovpad + ovlw + i * ovcw;
			n = urg = 0;
			for (m = mons; m; m = m->next)
				for (c = m->clients; c; c = c->next)
					if (c->task == t && (c->tags & bit) && (c->tags & TAGMASK) != TAGMASK
					&& ovshows(c)) {
						n++;
						urg |= c->isurgent;
					}
			occ = n > 0;
			cur = t == seltask && (selmon->tagset[selmon->seltags] & bit);
			if (t == ovtask && i == ovtag) {
				drw_setscheme(drw, scheme[SchemeSel]);
				drw_rect(drw, x, 0, ovcw - 2, rh, 1, 1);
			} else if (urg) {
				drw_setscheme(drw, scheme[SchemeUrg]);
				drw_rect(drw, x, 0, ovcw - 2, rh, 1, 1);
			}
			snprintf(text, sizeof text, " %s ", tags[i]);
			numw = textwidth(text);
			drw_setscheme(drw, scheme[t == ovtask && i == ovtag ? SchemeSel
				: urg ? SchemeUrg : occ ? SchemeTagOcc : SchemeTagEmpty]);
			drw_text(drw, x + 1, 0, numw, rh, 0, text, 0);
			shown = 0;
			for (m = mons; m && shown <= ovicons; m = m->next)
				for (c = m->clients; c && shown <= ovicons; c = c->next) {
					if (c->task != t || !(c->tags & bit) || (c->tags & TAGMASK) == TAGMASK
					|| !ovshows(c))
						continue;
					if (shown == ovicons) {
						shown++;
						break;
					}
					if (c->icon)
						drw_icon(drw, x + 1 + numw + shown * (ICONSIZE + 2),
							(rh - ICONSIZE) / 2, c->icon,
							&scheme[t == ovtask && i == ovtag ? SchemeSel
							: urg ? SchemeUrg : SchemeNorm][ColBg]);
					else {
						/* no icon: the first letter of the class */
						snprintf(letter, sizeof letter, "%c",
							c->class[0] ? c->class[0] : '?');
						drw_text(drw, x + 1 + numw + shown * (ICONSIZE + 2),
							0, ICONSIZE, rh, 4, letter, 0);
					}
					shown++;
				}
			if (n > ovicons) {
				snprintf(text, sizeof text, "+%d", n - ovicons);
				drw_setscheme(drw, scheme[SchemeIcon]);
				drw_text(drw, x + 1 + numw + ovicons * (ICONSIZE + 2), 0,
					textwidth(text), rh, 0, text, 0);
			}
			if (cur)
				ovdrawframe(x, ovcw - 2, rh);
		}
		XCopyArea(dpy, drw->drawable, ovwin, drw->gc, 0, 0, ovw, rh,
			0, ovpad + t * (ovrowstep() + ovgap));
	}
	ovdrawtitles();
	ovdrawthumbs();
	XSync(dpy, False);
}

static void
ovclose(void)
{
	if (!ovactive)
		return;
	ovactive = 0;
	if (ANIMATE)
		compfadeout(ovwin);
	XUnmapWindow(dpy, ovwin);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
}

/* Show tag `tag` of task `task` and close the overview. */
static void
ovgo(int task, int tag)
{
	Arg a;

	ovclose();
	if (task < 0 || task >= ntasks || tag < 0 || tag >= (int)NTAGS)
		return;
	switchtask(task);
	if (selmon->tagset[selmon->seltags] != (1u << tag)) {
		a.ui = 1u << tag;
		view(&a);
	}
}

void
overview(const Arg *arg)
{
	XSetWindowAttributes wa;
	int i;

	(void)arg;
	lncancel();
	if (ovactive) {
		ovclose();
		return;
	}
	cpclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	ovgeometry(selmon);
	if (!ovwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.border_pixel = scheme[SchemeAccent][ColFg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		ovwin = XCreateWindow(dpy, root, ovx, ovy, ovw, ovh, 1,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask, &wa);
		XDefineCursor(dpy, ovwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, ovwin, "dwm-overview");
	} else
		XMoveResizeWindow(dpy, ovwin, ovx, ovy, ovw, ovh);
	/* the key that opened it may still be held: retry briefly */
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	ovtask = seltask;
	ovtag = (int)curtag(selmon);
	ovquery[0] = '\0';
	ovmatchn = 0;
	ovactive = 1;
	XMapRaised(dpy, ovwin);
	if (ANIMATE)
		compfadein(ovwin, 1);
	ovdraw();
}

static void
ovkey(XEvent *e)
{
	KeySym ks = XKeycodeToKeysym(dpy, (KeyCode)e->xkey.keycode, 0);
	unsigned int mods = CLEANMASK(e->xkey.state) & ~ShiftMask;

	/* with a modifier only Mod+o (close) means something here */
	if (mods && !(ks == XK_o && mods == MODKEY))
		return;
	if (ks == XK_Escape && ovquery[0]) {
		ovquery[0] = '\0';
		ovfilter();
		ovdraw();
		return;
	}
	if (ovquery[0] && !mods) {
		Client *c;

		switch (ks) {
		case XK_Return: case XK_KP_Enter:
			if (ovmatchn) {
				c = ovmatch[ovmsel];
				ovclose();
				focusclient(c);
			}
			return;
		case XK_Left: case XK_Up: case XK_ISO_Left_Tab:
			if (ovmatchn)
				ovmsel = (ovmsel + ovmatchn - 1) % ovmatchn;
			break;
		case XK_Right: case XK_Down: case XK_Tab:
			if (ovmatchn)
				ovmsel = (ovmsel + 1) % ovmatchn;
			break;
		default:
			if (!querykey(&e->xkey, ovquery, sizeof ovquery))
				return;
			ovfilter();
			break;
		}
		ovfollow();
		ovdraw();
		return;
	}
	switch (ks) {
	case XK_Escape:
		ovclose();
		return;
	case XK_o:
		if (mods == MODKEY)
			ovclose();
		return;
	case XK_Return: case XK_KP_Enter: case XK_space:
		ovgo(ovtask, ovtag);
		return;
	case XK_Left:
		ovtag = (ovtag + NTAGS - 1) % NTAGS;
		break;
	case XK_Right:
		ovtag = (ovtag + 1) % NTAGS;
		break;
	case XK_Up:
		ovtask = (ovtask + ntasks - 1) % ntasks;
		break;
	case XK_Down: case XK_Tab:
		ovtask = (ovtask + 1) % ntasks;
		break;
	default:
		if (ks >= XK_1 && ks <= XK_9)
			ovgo(ovtask, (int)(ks - XK_1));
		else if (ks == XK_0)
			ovgo(ovtask, 9);
		else if (!mods && querykey(&e->xkey, ovquery, sizeof ovquery)) {
			/* typing starts a search */
			ovfilter();
			ovdraw();
		}
		return;
	}
	ovdraw();
}

/* A click in the panel: go to the cell under it. */
static void
ovclick(XButtonPressedEvent *ev)
{
	int step = ovrowstep(), t, i;

	t = (ev->y - ovpad) / (step + ovgap);
	i = (ev->x - ovpad - ovlw) / ovcw;
	if (ev->y < ovpad || ev->x < ovpad + ovlw || t < 0 || t >= ntasks
	|| i < 0 || i >= (int)NTAGS || (ev->y - ovpad) % (step + ovgap) >= step)
		return;
	ovgo(t, i);
}

/* ---- task colour picker -------------------------------------------------
 * Shift+Button3 on a task cell: a panel under it with the task's label and
 * colour, the swatches of taskpalette[] and a "default" button. A click on a
 * swatch (or the arrows plus Return) sets the border colour of the task's
 * windows; typing 6 hex digits sets any colour, Delete restores the default,
 * Escape or a click elsewhere closes it. */

static const int cppad = 6, cpgap = 4, cpcols = 8;

/* Set task t's border colour ("" = default), keep it in ~/.dwm/tasks and
 * repaint the focused border. */
static void
settaskcolor(int t, const char *hex)
{
	Client *c = selmon->sel;

	if (t < 0 || t >= ntasks || !strcmp(taskcolors[t].hex, hex))
		return;
	taskcolorfree(t);
	snprintf(taskcolors[t].hex, sizeof taskcolors[t].hex, "%s", hex);
	savetasks();
	if (c && c->task == t)
		setframeborder(c, c->isurgent ? SchemeUrg : SchemeSel);
	outlineupdate();
	drawbars();
	XSync(dpy, False);
}

static int
cpnpal(void)
{
	return (int)LENGTH(taskpalette);
}

static int
cprows(void)
{
	return (cpnpal() + cpcols - 1) / cpcols;
}

static int
cpcellw(void)
{
	return bh + 6;
}

/* y of row r (0: label, 1..cprows(): swatches, cprows() + 1: buttons) */
static int
cprowy(int r)
{
	return cppad + r * (bh + cpgap);
}

/* The colour Return would apply into out ("" = default); 0 while the typed
 * hex is incomplete. */
static int
cpchoice(char out[8])
{
	if (*cpbuf)
		return parsecolor(cpbuf, out);
	if (cpsel >= cpnpal()) {
		out[0] = '\0';
		return 1;
	}
	return parsecolor(taskpalette[cpsel], out);
}

static void
cpgeometry(void)
{
	Monitor *m = selmon;
	int x;

	cpw = 2 * cppad + cpcols * cpcellw() - (cpcellw() - bh - 2);
	cpw = MAX(cpw, 2 * cppad + textwidth(" default ") + 8 + textwidth("Return / Esc "));
	cph = cprowy(cprows() + 2) - cpgap + cppad;
	if (m->showbar && cptask < ntasks) {
		x = m->barwx + m->taskcellx[cptask];
		cpy = m->topbar ? m->barwy + bh : m->barwy - cph - 2;
	} else {
		x = m->wx + (m->ww - cpw) / 2;
		cpy = m->wy + (m->wh - cph) / 2;
	}
	cpx = MAX(m->mx, MIN(x, m->mx + m->mw - cpw - 2));
}

/* Pixel of "#rrggbb" ("" = the default accent) for the preview swatch. */
static unsigned long
cppixel(const char *hex)
{
	static Clr clr;
	static char last[8];
	static int alloc;

	if (!*hex)
		return scheme[SchemeAccent][ColFg].pixel;
	if (alloc && !strcmp(last, hex))
		return clr.pixel;
	if (alloc)
		drw_clr_free(drw, &clr);
	alloc = XftColorAllocName(dpy, DefaultVisual(dpy, screen),
		DefaultColormap(dpy, screen), hex, &clr);
	snprintf(last, sizeof last, "%s", hex);
	return alloc ? clr.pixel : scheme[SchemeAccent][ColFg].pixel;
}

static void
cpswatch(int x, int w, unsigned long pixel)
{
	XSetForeground(dpy, drw->gc, pixel);
	XFillRectangle(dpy, drw->drawable, drw->gc, x, 2, w, bh - 4);
}

static void
cpframe(int x, int w)
{
	drw_setscheme(drw, scheme[SchemeAccent]);
	drw_rect(drw, x, 0, w, bh, 0, 0);
}

static void
cpdraw(void)
{
	char label[TASKNAMELEN], text[TASKNAMELEN + 8], hex[8];
	int r, i, x, cw = cpcellw(), npal = cpnpal(), ok, lw, bw;

	if (!cpactive)
		return;
	if (!cppal) {
		cppal = ecalloc(npal, sizeof *cppal);
		for (i = 0; i < npal; i++)
			drw_clr_create(drw, &cppal[i], taskpalette[i]);
	}
	XClearWindow(dpy, cpwin);
	/* label: the task and the colour that Return applies */
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, cpw, bh, 1, 1);
	truncatechars(tasknames[cptask], label, sizeof label, 16);
	snprintf(text, sizeof text, " %s ", label);
	lw = MAX(0, MIN(textwidth(text), cpw - 2 * cppad - 2 * bh - textwidth("#000000_")));
	drw_setscheme(drw, scheme[SchemeTaskSel]);
	drw_text(drw, cppad, 0, lw, bh, 0, text, 0);
	ok = cpchoice(hex);
	if (*cpbuf)
		snprintf(text, sizeof text, "#%s_", cpbuf);
	else
		snprintf(text, sizeof text, "%s", hex[0] ? hex : "default");
	x = cpw - cppad - textwidth(text);
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_text(drw, x, 0, textwidth(text), bh, 0, text, 0);
	if (ok)
		cpswatch(x - bh - 4, bh, cppixel(hex));
	XCopyArea(dpy, drw->drawable, cpwin, drw->gc, 0, 0, cpw, bh, 0, cprowy(0));
	/* swatches */
	for (r = 0; r < cprows(); r++) {
		drw_setscheme(drw, scheme[SchemeNorm]);
		drw_rect(drw, 0, 0, cpw, bh, 1, 1);
		for (i = r * cpcols; i < npal && i < (r + 1) * cpcols; i++) {
			x = cppad + (i % cpcols) * cw;
			cpswatch(x + 2, bh - 2, cppal[i].pixel);
			if (i == cpsel && !*cpbuf)
				cpframe(x, bh + 2);
			else if (parsecolor(taskpalette[i], hex)
			&& !strcmp(hex, taskcolors[cptask].hex)) {
				/* the current colour */
				drw_setscheme(drw, scheme[SchemeSel]);
				drw_rect(drw, x, 0, bh + 2, bh, 0, 0);
			}
		}
		XCopyArea(dpy, drw->drawable, cpwin, drw->gc, 0, 0, cpw, bh, 0, cprowy(r + 1));
	}
	/* buttons: default, and the keys */
	drw_setscheme(drw, scheme[SchemeNorm]);
	drw_rect(drw, 0, 0, cpw, bh, 1, 1);
	bw = textwidth(" default ") + 2;
	drw_setscheme(drw, scheme[cpsel >= npal && !*cpbuf ? SchemeSel
		: !taskcolors[cptask].hex[0] ? SchemeTaskSel : SchemeTask]);
	drw_text(drw, cppad + 1, 1, bw - 2, bh - 2, 0, " default ", 0);
	if (cpsel >= npal && !*cpbuf)
		cpframe(cppad, bw);
	drw_setscheme(drw, scheme[SchemeTagEmpty]);
	drw_text(drw, cpw - cppad - textwidth("Return / Esc"), 0,
		textwidth("Return / Esc"), bh, 0, "Return / Esc", 0);
	XCopyArea(dpy, drw->drawable, cpwin, drw->gc, 0, 0, cpw, bh, 0, cprowy(cprows() + 1));
	XSync(dpy, False);
}

static void
cpclose(void)
{
	if (!cpactive)
		return;
	cpactive = 0;
	if (ANIMATE)
		compfadeout(cpwin);
	XUnmapWindow(dpy, cpwin);
	XUngrabPointer(dpy, CurrentTime);
	XUngrabKeyboard(dpy, CurrentTime);
	XSync(dpy, False);
}

static void
cpapply(const char *hex)
{
	int t = cptask;

	cpclose();
	settaskcolor(t, hex);
}

/* Shift+Button3 on a task cell (arg->i), or the active task (arg->i < 0). */
void
taskcolorpick(const Arg *arg)
{
	XSetWindowAttributes wa;
	char hex[8];
	int i, t = arg->i < 0 ? seltask : arg->i;

	lncancel();
	if (t >= ntasks)
		return;
	if (cpactive) {
		cpclose();
		if (t == cptask)
			return;
	}
	ovclose();
	if (renaming >= 0)
		promptend(0);
	if (wmmode != ModeNormal)
		setmode(&(Arg){ .i = wmmode });
	cptask = t;
	cpgeometry();
	if (!cpwin) {
		wa.override_redirect = True;
		wa.background_pixel = scheme[SchemeNorm][ColBg].pixel;
		wa.border_pixel = scheme[SchemeAccent][ColFg].pixel;
		wa.event_mask = ButtonPressMask|ExposureMask;
		cpwin = XCreateWindow(dpy, root, cpx, cpy, cpw, cph, 1,
			DefaultDepth(dpy, screen), CopyFromParent, DefaultVisual(dpy, screen),
			CWOverrideRedirect|CWBackPixel|CWBorderPixel|CWEventMask, &wa);
		XDefineCursor(dpy, cpwin, cursor[CurNormal]->cursor);
		XStoreName(dpy, cpwin, "dwm-colorpicker");
	} else
		XMoveResizeWindow(dpy, cpwin, cpx, cpy, cpw, cph);
	for (i = 0; i < 200; i++) {
		if (XGrabKeyboard(dpy, root, False, GrabModeAsync, GrabModeAsync,
			CurrentTime) == GrabSuccess)
			break;
		usleep(1000);
	}
	if (i == 200)
		return;
	/* start on the current colour */
	cpsel = cpnpal();
	for (i = 0; taskcolors[t].hex[0] && i < cpnpal(); i++)
		if (parsecolor(taskpalette[i], hex) && !strcmp(hex, taskcolors[t].hex)) {
			cpsel = i;
			break;
		}
	cpbuf[0] = '\0';
	cpactive = 1;
	XMapRaised(dpy, cpwin);
	if (ANIMATE)
		compfadein(cpwin, 1);
	/* like a menu: a click on another client closes it (dwm's own windows,
	 * the panel and the bars, still get theirs) */
	XGrabPointer(dpy, root, True, ButtonPressMask, GrabModeAsync, GrabModeAsync,
		None, cursor[CurNormal]->cursor, CurrentTime);
	cpdraw();
}

static void
cpkey(XEvent *e)
{
	char buf[8], hex[8];
	KeySym ks = NoSymbol;
	int n, npal = cpnpal(), lastrow = (npal - 1) / cpcols * cpcols;
	size_t len = strlen(cpbuf);

	n = XLookupString(&e->xkey, buf, sizeof buf - 1, &ks, NULL);
	if (CLEANMASK(e->xkey.state) & ~ShiftMask)
		return;
	switch (ks) {
	case XK_Escape:
		cpclose();
		return;
	case XK_Return: case XK_KP_Enter: case XK_space:
		if (cpchoice(hex))
			cpapply(hex);
		return;
	case XK_Delete:
		cpapply("");
		return;
	case XK_BackSpace:
		if (len)
			cpbuf[len - 1] = '\0';
		break;
	case XK_Left: case XK_j:
		cpsel = (cpsel + npal) % (npal + 1);
		cpbuf[0] = '\0';
		break;
	case XK_Right: case XK_semicolon:
		cpsel = (cpsel + 1) % (npal + 1);
		cpbuf[0] = '\0';
		break;
	case XK_Up: case XK_l:
		cpsel = cpsel >= npal ? lastrow : cpsel >= cpcols ? cpsel - cpcols : npal;
		cpbuf[0] = '\0';
		break;
	case XK_Down: case XK_k: case XK_Tab:
		cpsel = cpsel >= npal ? 0 : cpsel + cpcols < npal ? cpsel + cpcols : npal;
		cpbuf[0] = '\0';
		break;
	default:
		if (n != 1 || !isxdigit((unsigned char)buf[0]) || len >= 6)
			return;
		cpbuf[len] = (char)tolower((unsigned char)buf[0]);
		cpbuf[len + 1] = '\0';
		break;
	}
	cpdraw();
}

/* A click in the panel: a swatch or the default button applies it. */
static void
cpclick(XButtonPressedEvent *ev)
{
	char hex[8];
	int r, i, cw = cpcellw();

	if (ev->button != Button1 && ev->button != Button3)
		return;
	if (ev->y < cppad || (ev->y - cppad) % (bh + cpgap) >= bh)
		return;
	r = (ev->y - cppad) / (bh + cpgap);
	if (r >= 1 && r <= cprows()) {
		if (ev->x < cppad || (ev->x - cppad) % cw >= bh + 2)
			return;
		i = (r - 1) * cpcols + (ev->x - cppad) / cw;
		if ((ev->x - cppad) / cw < cpcols && i < cpnpal()
		&& parsecolor(taskpalette[i], hex))
			cpapply(hex);
	} else if (r == cprows() + 1 && ev->x >= cppad
	&& ev->x < cppad + textwidth(" default ") + 2)
		cpapply("");
}

#include "ipc.c"
#include "layouts.c"
#include "alttab.c"
#include "comp.c"
#include "launcher.c"
#include "menu.c"
#include "search.c"
#include "status.c"

int
main(int argc, char *argv[])
{
	if (argc == 2 && !strcmp("-v", argv[1]))
		die("dwm-"VERSION);
	else if (argc != 1)
		die("usage: dwm [-v]");
	if (!setlocale(LC_CTYPE, "") || !XSupportsLocale())
		fputs("warning: no locale support\n", stderr);
	if (!(dpy = XOpenDisplay(NULL)))
		die("dwm: cannot open display");
	checkotherwm();
	setup();
#ifdef __OpenBSD__
	if (pledge("stdio rpath proc exec", NULL) == -1)
		die("pledge");
#endif /* __OpenBSD__ */
	scan();
	swallowrestore();
	stateready = 1;
	restorefocus();
	blocksetup();
	run();
	cleanup();
	XCloseDisplay(dpy);
	if (restartwm) {
		execvp(argv[0], argv);
		die("dwm: restart: execvp '%s' failed:", argv[0]);
	}
	return EXIT_SUCCESS;
}
