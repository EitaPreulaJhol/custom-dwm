/* See LICENSE file for copyright and license details.
 *
 * Searching windows by typing, included by dwm.c after launcher.c, whose
 * fuzzy matcher it uses: the overview (Mod+o) and the window switcher
 * (Alt+Tab) keep the windows whose title, class, instance or task match
 * what was typed, best match first. */

/* How well c matches the query q (UTF-8, compared in lower case): higher
 * is better, LNNOMATCH when it does not match; 0 for an empty query. */
static int
winscore(Client *c, const char *q)
{
	char hay[sizeof c->name + sizeof c->class + sizeof c->instance + TASKNAMELEN + 4];
	unsigned int *hq, *qq;
	int hl, ql, score;

	while (*q == ' ')
		q++;
	if (!*q)
		return 0;
	snprintf(hay, sizeof hay, "%s %s %s %s", c->name, c->class, c->instance,
		c->task >= 0 && c->task < ntasks ? tasknames[c->task] : "");
	hq = lncodepoints(hay, 1, &hl);
	qq = lncodepoints(q, 1, &ql);
	score = lnscore(hq, hl, qq, ql, LnFuzzy, NULL);
	free(hq);
	free(qq);
	return score;
}

/* Edit the query q (size bytes) with the key ev: a character is added,
 * BackSpace drops the last one, Ctrl+U empties it. 1 when it changed. */
static int
querykey(XKeyEvent *ev, char *q, size_t size)
{
	char buf[64];
	KeySym ksym = NoSymbol;
	XKeyEvent k = *ev;
	size_t len, cur = strlen(q);
	int n;

	/* the Alt of Alt+Tab is still held: read the key without it */
	k.state &= ~(Mod1Mask | Mod4Mask | ControlMask);
	n = XLookupString(&k, buf, sizeof buf - 1, &ksym, NULL);
	if (n < 0)
		n = 0;
	buf[n] = '\0';
	if ((ev->state & ControlMask) && (ksym == XK_u || ksym == XK_U)) {
		if (!cur)
			return 0;
		q[0] = '\0';
		return 1;
	}
	if (ksym == XK_BackSpace) {
		if (!cur)
			return 0;
		/* drop one UTF-8 character */
		while (cur > 0 && ((unsigned char)q[--cur] & 0xC0) == 0x80);
		q[cur] = '\0';
		return 1;
	}
	if (!n || (unsigned char)buf[0] < 0x20 || buf[0] == 0x7f)
		return 0;
	/* Latin-1 from XLookupString: as UTF-8 */
	if ((unsigned char)buf[0] >= 0x80 && n == 1) {
		buf[1] = (char)(0x80 | ((unsigned char)buf[0] & 0x3f));
		buf[0] = (char)(0xc0 | ((unsigned char)buf[0] >> 6));
		buf[2] = '\0';
	}
	len = strlen(buf);
	if (cur + len >= size)
		return 0;
	memcpy(q + cur, buf, len + 1);
	return 1;
}
