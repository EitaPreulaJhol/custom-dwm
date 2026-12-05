/* See LICENSE file for copyright and license details.
 *
 * _NET_WM_SYNC_REQUEST, included by dwm.c (like ipc.c).
 *
 * A client that lists _NET_WM_SYNC_REQUEST in WM_PROTOCOLS and names an
 * XSync counter in _NET_WM_SYNC_REQUEST_COUNTER gets a sync request (a
 * number) before each change of its size; it sets the counter to that
 * number once it has drawn the new size. An alarm on the counter tells dwm
 * so. A drag that resizes windows sends no new size to a window that has
 * not drawn the last one yet (or not for SYNCTIMEOUT ms), so the window
 * keeps up with the pointer instead of lagging behind a queue of sizes it
 * no longer needs, and it is never shown half drawn for long. */

#define SYNCTIMEOUT 100 /* ms a drag waits for a window to draw its last size */

static int syncevbase = -1; /* XSync event base, -1: no XSync */

void
syncinit(void)
{
	int err, major, minor;

	if (!XSyncQueryExtension(dpy, &syncevbase, &err)
	|| !XSyncInitialize(dpy, &major, &minor))
		syncevbase = -1;
}

static long long
syncvalue(XSyncValue v)
{
	return (long long)XSyncValueHigh32(v) << 32 | XSyncValueLow32(v);
}

/* Drop c's alarm (dwm owns it, so this works after the window is gone). */
void
syncfree(Client *c)
{
	if (c->syncalarm)
		XSyncDestroyAlarm(dpy, c->syncalarm);
	c->syncalarm = None;
	c->synccounter = None;
	c->syncwait = 0;
}

/* The counter c names when its WM_PROTOCOLS has _NET_WM_SYNC_REQUEST,
 * None otherwise. */
static XSyncCounter
synccounterof(Client *c)
{
	Atom *protocols, type;
	unsigned long n, after;
	unsigned char *p = NULL;
	XSyncCounter counter = None;
	int i, np, format, has = 0;

	if (XGetWMProtocols(dpy, c->win, &protocols, &np)) {
		for (i = 0; i < np && !has; i++)
			has = protocols[i] == netatom[NetWMSyncRequest];
		XFree(protocols);
	}
	if (!has)
		return None;
	if (XGetWindowProperty(dpy, c->win, netatom[NetWMSyncRequestCounter], 0, 2,
		False, XA_CARDINAL, &type, &format, &n, &after, &p) == Success && p) {
		/* the first one; a second is the extended (frame) counter */
		if (type == XA_CARDINAL && format == 32 && n >= 1)
			counter = (XSyncCounter)((unsigned long *)p)[0];
		XFree(p);
	}
	return counter;
}

/* (Re)read whether c takes sync requests, at map and when WM_PROTOCOLS or
 * _NET_WM_SYNC_REQUEST_COUNTER change, and set up the alarm on its
 * counter. A counter that does not exist leaves c without. */
void
updatesync(Client *c)
{
	XSyncCounter counter;
	XSyncAlarmAttributes a;
	XSyncValue v;
	int ok;

	if (syncevbase < 0)
		return;
	counter = synccounterof(c);
	if (counter == c->synccounter)
		return;
	syncfree(c);
	if (!counter)
		return;
	/* a stale counter id is a BadCounter error, not a reason to exit */
	XSync(dpy, False);
	XSetErrorHandler(xerrordummy);
	ok = XSyncQueryCounter(dpy, counter, &v);
	XSync(dpy, False);
	XSetErrorHandler(xerror);
	if (!ok)
		return;
	c->synccounter = counter;
	c->syncnext = syncvalue(v);
	a.trigger.counter = counter;
	a.trigger.value_type = XSyncAbsolute;
	a.trigger.test_type = XSyncPositiveComparison;
	XSyncIntsToValue(&a.trigger.wait_value,
		(unsigned int)((c->syncnext + 1) & 0xffffffff), (int)((c->syncnext + 1) >> 32));
	XSyncIntToValue(&a.delta, 0);
	a.events = True;
	c->syncalarm = XSyncCreateAlarm(dpy, XSyncCACounter | XSyncCAValueType
		| XSyncCAValue | XSyncCATestType | XSyncCADelta | XSyncCAEvents, &a);
}

/* Before c's window changes size: the next number, sent to the client,
 * and the alarm set to go off when the counter reaches it. */
void
syncrequest(Client *c)
{
	XSyncAlarmAttributes a;
	long long v;

	if (!c->synccounter || !c->syncalarm)
		return;
	v = ++c->syncnext;
	sendevent(c->win, wmatom[WMProtocols], NoEventMask,
		netatom[NetWMSyncRequest], CurrentTime,
		(long)(v & 0xffffffff), (long)(v >> 32), 0);
	XSyncIntsToValue(&a.trigger.wait_value, (unsigned int)(v & 0xffffffff), (int)(v >> 32));
	XSyncChangeAlarm(dpy, c->syncalarm, XSyncCAValue, &a);
	c->syncwait = 1;
	c->syncsent = nowms();
}

/* Is c still drawing the last size it was given (and not for too long)? */
int
syncwaiting(Client *c)
{
	return c && c->syncwait && nowms() - c->syncsent < SYNCTIMEOUT;
}

/* Is a window shown on m still drawing its last size? */
int
syncbusy(Monitor *m)
{
	Client *c;

	for (c = m->clients; c; c = c->next)
		if (ISVISIBLE(c) && syncwaiting(c))
			return 1;
	return 0;
}

/* Is ev an alarm of ours? (A drag takes them too.) */
int
syncwants(XEvent *ev)
{
	return syncevbase >= 0 && ev->type == syncevbase + XSyncAlarmNotify;
}

/* An alarm: the client drew the size it was sent. 1 when ev was one. */
int
syncevent(XEvent *ev)
{
	XSyncAlarmNotifyEvent *ae = (XSyncAlarmNotifyEvent *)ev;
	Client *c;
	Monitor *m;

	if (!syncwants(ev))
		return 0;
	for (m = mons; m; m = m->next)
		for (c = m->clients; c; c = c->next)
			if (c->syncalarm == ae->alarm) {
				if (syncvalue(ae->counter_value) >= c->syncnext)
					c->syncwait = 0;
				return 1;
			}
	return 1;
}
