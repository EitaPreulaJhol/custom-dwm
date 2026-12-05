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
#include <X11/XKBlib.h>
#include <X11/Xutil.h>
#include <X11/extensions/shape.h>
#include <X11/extensions/sync.h>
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
/* in the shown tree, or in a floating container: laid out by a tree */
#define INTREE(C)               (!(C)->isfloating || (C)->infloat)
#define MAXBLOCKS               16 /* status blocks (statusblocks[] in config.h) */
#define WINNOMATCH              (-(1 << 30)) /* winscore(): no match (launcher's LNNOMATCH) */

/* restart state (see savestate()) */
#define STATEMAGIC1             0x64776d31L /* "dwm1": before tasks */
#define STATEMAGIC2             0x64776d32L /* "dwm2": with per-tag layouts */
#define STATEMAGIC              0x64776d33L /* "dwm3" */
#define TREEMAGIC               0x64777431L /* "dwt1": _DWM_TREE */
#define TREENODE                4  /* kind, children, fact, window or focused child */
#define TREEFLOATS              0x10000L /* _DWM_TREE slot flag: floating containers */
#define TREEFLOATGEO            0x20000L /* ... and their places, TREENODE longs each */
#define FLOATMIN                60 /* smallest side of a floating container */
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
       NetWMPid, NetWMSyncRequest, NetWMSyncRequestCounter, NetLast }; /* EWMH atoms */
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
	int infloat; /* floating, in a floating container (floatcont.c) */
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
	/* _NET_WM_SYNC_REQUEST (sync.c): its counter, dwm's alarm on it, the
	 * last number sent, and whether (since when) it is still drawing */
	XSyncCounter synccounter;
	XSyncAlarm syncalarm;
	long long syncnext;
	int syncwait;
	double syncsent;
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
	/* floating containers (floatcont.c): a workspace root keeps them as
	 * the children of `floats`; each one is laid out in fx,fy,fw,fh */
	Node *floats;
	int isfloat;
	int fx, fy, fw, fh;
	unsigned int stackgen; /* restack(): already stacked this pass */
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
static void blockkeyboard(char *out, size_t size);
static int blockxkb(XEvent *ev);
/* floating containers (floatcont.c) */
static Node *treefloats(Node *root);
static Node *nodewalkin(Node *n, Node *top);
static Node *floatleaf(Client *c);
static Node *floatrootof(Node *n);
static Node *cleaf(Client *c);
static void floatsync(Monitor *m);
static void floatprepare(Monitor *m);
static void floatarrange(Monitor *m);
static void floatstack(Monitor *m, Client *c, XWindowChanges *wc, unsigned int gen);
static void floatcontainer(Node *n);
static void floatunfloat(Node *n);
static void floatdetach(Client *c);
static void floatmoveby(Client *c, int dx, int dy, int dw, int dh);
static void floatdrag(Client *c, int resizing);
/* _NET_WM_SYNC_REQUEST (sync.c) */
static void syncinit(void);
static void syncfree(Client *c);
static void updatesync(Client *c);
static void syncrequest(Client *c);
static int syncwaiting(Client *c);
static int syncbusy(Monitor *m);
static int syncwants(XEvent *ev);
static int syncevent(XEvent *ev);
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
	return titlehfor(c, c->isfloating && !c->infloat);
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
	int k;

	if (cleaningup)
		return;
	m->decogen++;
	m->stripnode = stripowner(m);
	treelayout(m, TREE(m), m->wx + gappo, m->wy + gappo,
		m->ww - 2 * gappo, m->wh - 2 * gappo);
	floatarrange(m);
	for (i = 0; i < ntasks * NTAGS; i++)
		for (k = 0; k < 2; k++)
			for (n = k ? m->trees[i]->floats : m->trees[i]; n; n = nodewalk(n))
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
		} else if (c->isfloating && !c->infloat) {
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
	if (INTREE(selmon->sel)) {
		/* through the tree; in a floating container, out of it to the
		 * other floating windows when it has nothing that way */
		if (((l = selcont()) || (l = cleaf(selmon->sel)))
		&& (n = nodeneighbour(l, arg->i, !selmon->sel->infloat))
		&& (l = nodefocusleaf(n)) && l->c) {
			focus(l->c);
			restack(selmon);
			return;
		}
		if (!selmon->sel->infloat)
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

	(void)arg;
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
		for (k = start; k <= (unsigned int)end; k++)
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

	(void)arg;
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
	updatesync(c);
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
		if (c->infloat) /* its floating container moves */
			floatmoveby(c, x - c->x, y - c->y, 0, 0);
		else
			resize(c, x, y, c->w, c->h, 1);
		return;
	}
	treemove(c, arg->i);
}

Client *
nexttiled(Client *c)
{
	for (; c && (c->isfloating || !ISVISIBLE(c)); c = c->next);
	return c;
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
	else if ((ev->atom == wmatom[WMProtocols] || ev->atom == netatom[NetWMSyncRequestCounter])
	&& (c = wintoclient(ev->window)))
		updatesync(c);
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
	(void)arg;
	running = 0;
}

/* Leave run(), clean up (clients go back to the root with their state saved
 * in properties) and exec the dwm binary again: a freshly installed one is
 * picked up through PATH. */
void
restart(const Arg *arg)
{
	(void)arg;
	restartwm = 1;
	running = 0;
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
	if (c->isfloating && !c->infloat && !c->isfullscreen) {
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
	if (redraw)
		syncrequest(c); /* before the client hears of its new size */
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
restack(Monitor *m)
{
	static unsigned int stackgen;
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
			 * the selected window (or its floating container) on
			 * top, each floating container in one piece. */
			wc.stack_mode = Below;
			wc.sibling = m->barwin;
			stackgen++;
			if (m->sel->isfloating)
				floatstack(m, m->sel, &wc, stackgen);
			for (c = m->stack; c; c = c->snext)
				if (c != m->sel && ISVISIBLE(c) && c->isfloating)
					floatstack(m, c, &wc, stackgen);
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
			if (compevent(&ev) || blockxkb(&ev) || syncevent(&ev))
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
	float total = 0, share, rest;

	if (!(n = cleaf(c)))
		return;
	for (; n->parent && !n->isfloat; n = n->parent) {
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
	if (!n->parent || n->isfloat || total <= 0)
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
			if (c->infloat) /* its floating container */
				floatmoveby(c, 0, 0, w - c->w, h - c->h);
			else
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
			if (c->infloat)
				floatmoveby(c, x - c->x, y - c->y, 0, 0);
			else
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
	netatom[NetWMSyncRequest] = XInternAtom(dpy, "_NET_WM_SYNC_REQUEST", False);
	netatom[NetWMSyncRequestCounter] = XInternAtom(dpy, "_NET_WM_SYNC_REQUEST_COUNTER", False);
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
	for (i = 0; i < (int)LENGTH(colors); i++)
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
	syncinit();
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
	if (ISVISIBLE(c) && ((c->isfloating && !c->infloat) || !c->tabhidden)) {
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
		if (c->isfloating && !c->infloat && !c->isfullscreen)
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
		if (dir && chdir(dir) < 0) {
			/* run it where we are, like launcher-rs */
		}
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
	(void)arg;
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
	Node *n;

	(void)arg;
	if (!selmon->sel)
		return;
	if (selmon->sel->isfullscreen) /* no support for fullscreen windows */
		return;
	/* focus parent: the whole container floats, or is tiled again */
	if ((n = selcont())) {
		if (selmon->sel->infloat)
			floatunfloat(n);
		else
			floatcontainer(n);
		return;
	}
	/* a window of a floating container is tiled alone */
	if (selmon->sel->infloat && (n = floatleaf(selmon->sel))) {
		floatunfloat(n);
		return;
	}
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
	if (!selmon->sel)
		return;
	if (selmon->sel->infloat)
		floatdetach(selmon->sel); /* sticky on its own */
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
	(void)arg;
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
	syncfree(c);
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
		for (j = 0; j < (unsigned int)modmap->max_keypermod; j++)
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
		snprintf(stext, sizeof stext, "%s", "dwm-"VERSION);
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
		snprintf(c->name, sizeof c->name, "%s", broken);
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
	(void)d; (void)ee;
	return 0;
}

/* Startup Error handler to check if another window manager
 * is already running. */
int
xerrorstart(Display *d, XErrorEvent *ee)
{
	(void)d; (void)ee;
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
	for(i = 1, t = mons; t && t->next && i < (int)systraypinning; i++, t = t->next) ;
	if(systraypinningfailfirst && n < (int)systraypinning)
		return mons;
	return t;
}

#include "bar.c"
#include "mouse.c"
#include "outline.c"
#include "state.c"
#include "tree.c"
#include "deco.c"
#include "treeresize.c"
#include "swallow.c"
#include "dock.c"
#include "tasks.c"
#include "overview.c"
#include "colorpick.c"
#include "floatcont.c"
#include "sync.c"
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
