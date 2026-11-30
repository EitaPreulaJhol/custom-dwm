/* See LICENSE file for copyright and license details.
 *
 * Saved layouts and rules added at run time, included by dwm.c (like
 * ipc.c).
 *
 * Layouts (i3 append_layout). "layout save NAME" writes the tree of the
 * workspace on screen to ~/.dwm/layouts/NAME: its containers (layout and
 * share) and, for each window, its class, instance and the command line of
 * its process (_NET_WM_PID). "layout load NAME" puts that tree back into
 * the workspace on screen with a placeholder for each window, and starts
 * the commands. A window that maps with the class and instance of a
 * placeholder takes its place (on its workspace, whatever is on screen
 * then); a placeholder no window took within swallowtimeout seconds goes.
 * Placeholders hold no client, so the layout skips them until then.
 *
 * File format, one node per line in preorder after a "dwm-layout 1" line:
 *	DEPTH container LAYOUT FACT
 *	DEPTH window FACT :CLASS :INSTANCE [:ARG ...]
 * Fields are percent-encoded (bytes up to space, '%' and DEL as %XX) after
 * a ':' so an empty one is just ":".
 *
 * Rules (i3 for_window). "rule add class=X instance=Y title=Z tag=3
 * floating=yes task=work monitor=0" adds a rule applied after those of
 * config.h when a window opens: class, instance and title match as
 * substrings (as in config.h) and at least one is needed; tag takes tag
 * numbers (1,3 for both), task a task label or number. They are kept in
 * ~/.dwm/rules, one per line in the same form, and listed by get_rules. */

typedef struct {
	char class[128];
	char instance[128];
	char title[256];
	char task[TASKNAMELEN];
	unsigned int tags;
	int floating; /* -1: as config.h's rules leave it */
	int monitor;  /* -1: any */
} DynRule;

static DynRule *dynrules;
static int ndynrules;

/* ---- helpers ---------------------------------------------------------- */

static char *
xstrdup(const char *s)
{
	size_t n = strlen(s) + 1;

	return memcpy(ecalloc(1, n), s, n);
}

static int
dotpath(char *path, size_t size, const char *rel)
{
	const char *home = getenv("HOME");

	if (!home || !*home)
		return 0;
	return snprintf(path, size, "%s/.dwm/%s", home, rel) < (int)size;
}

static void
dotmkdir(const char *rel)
{
	char path[PATH_MAX];

	if (dotpath(path, sizeof path, ""))
		mkdir(path, 0755);
	if (rel && dotpath(path, sizeof path, rel))
		mkdir(path, 0755);
}

/* A layout name: letters, digits, '.', '_' and '-', not starting with '.'. */
static int
layoutnameok(const char *s)
{
	const char *p;

	if (!*s || *s == '.' || strlen(s) > 64)
		return 0;
	for (p = s; *p; p++)
		if (!isalnum((unsigned char)*p) && *p != '.' && *p != '_' && *p != '-')
			return 0;
	return 1;
}

static void
fieldput(FILE *f, const char *s)
{
	const unsigned char *p;

	fputs(" :", f);
	for (p = (const unsigned char *)s; *p; p++)
		if (*p <= ' ' || *p == '%' || *p == 0x7f)
			fprintf(f, "%%%02X", *p);
		else
			fputc(*p, f);
}

/* Decode a ":..." field in place; NULL if it is not one. */
static char *
fieldget(char *s)
{
	char *r, *w;
	unsigned int v;

	if (!s || *s != ':')
		return NULL;
	for (r = w = ++s; *r; r++) {
		if (*r == '%' && isxdigit((unsigned char)r[1]) && isxdigit((unsigned char)r[2])
		&& sscanf(r + 1, "%2x", &v) == 1 && v) {
			*w++ = (char)v;
			r += 2;
		} else
			*w++ = *r;
	}
	*w = '\0';
	return s;
}

/* The command line of the process that owns c (_NET_WM_PID), as an argv
 * of n strings in one buffer to free; NULL when unknown. */
static char *
clientcmdline(Client *c, int *n)
{
	Atom type, pidatom = XInternAtom(dpy, "_NET_WM_PID", False);
	int fmt, fd;
	unsigned long nitems, extra;
	unsigned char *p = NULL;
	long pid = 0;
	char path[64], *buf;
	ssize_t len, r;
	int i;

	*n = 0;
	if (XGetWindowProperty(dpy, c->win, pidatom, 0, 1, False, XA_CARDINAL,
		&type, &fmt, &nitems, &extra, &p) == Success && p && nitems == 1)
		pid = *(long *)p;
	if (p)
		XFree(p);
	if (pid <= 0)
		return NULL;
	snprintf(path, sizeof path, "/proc/%ld/cmdline", pid);
	if ((fd = open(path, O_RDONLY)) < 0)
		return NULL;
	buf = ecalloc(1, 8192);
	for (len = 0; len < 8191 && (r = read(fd, buf + len, 8191 - len)) > 0; len += r);
	close(fd);
	if (len <= 0) {
		free(buf);
		return NULL;
	}
	buf[len] = '\0';
	for (i = 0; i < len; i++)
		if (!buf[i])
			(*n)++;
	if (buf[len - 1])
		(*n)++; /* cut short: the last argument has no NUL */
	return buf;
}

/* ---- layouts ---------------------------------------------------------- */

static int
nodehasclient(Node *n)
{
	Node *ch;

	if (n->leaf)
		return n->c != NULL;
	for (ch = n->first; ch; ch = ch->next)
		if (nodehasclient(ch))
			return 1;
	return 0;
}

static void
layoutwrite(FILE *f, Node *n, int depth)
{
	Node *ch;
	char *args, *a;
	int nargs, i;

	if (!nodehasclient(n))
		return;
	if (!n->leaf) {
		fprintf(f, "%d container %s %.3f\n", depth, layoutname(n->layout), n->fact);
		for (ch = n->first; ch; ch = ch->next)
			layoutwrite(f, ch, depth + 1);
		return;
	}
	fprintf(f, "%d window %.3f", depth, n->fact);
	fieldput(f, n->c->class);
	fieldput(f, n->c->instance);
	if ((args = clientcmdline(n->c, &nargs))) {
		for (a = args, i = 0; i < nargs; i++, a += strlen(a) + 1)
			fieldput(f, a);
		free(args);
	}
	fputc('\n', f);
}

/* Save the tree of the workspace on screen as `name`. */
static const char *
layoutsave(const char *name)
{
	char rel[96], path[PATH_MAX], tmp[PATH_MAX];
	FILE *f;
	int ok;

	if (!layoutnameok(name))
		return "layout names are letters, digits, '.', '_' and '-'";
	if (!nodehasclient(TREE(selmon)))
		return "no tiled window to save";
	snprintf(rel, sizeof rel, "layouts/%s", name);
	if (!dotpath(path, sizeof path, rel))
		return "no home directory";
	if (snprintf(tmp, sizeof tmp, "%s.%ld", path, (long)getpid()) >= (int)sizeof tmp)
		return "path too long";
	dotmkdir("layouts");
	if (!(f = fopen(tmp, "w")))
		return "cannot write the layout";
	fputs("dwm-layout 1\n", f);
	layoutwrite(f, TREE(selmon), 0);
	ok = !ferror(f);
	if (fclose(f) || !ok || rename(tmp, path) == -1) {
		unlink(tmp);
		return "cannot write the layout";
	}
	return NULL;
}

static void
layoutspawn(char **argv)
{
	Arg a;

	a.v = (const char **)argv;
	spawn(&a);
}

/* Put layout `name` into the workspace on screen and start its programs. */
static const char *
layoutload(const char *name)
{
	char rel[96], path[PATH_MAX], line[8192], *tok[256], *save, *s;
	Node *stack[65] = { NULL }, *top = NULL, *n, *t, *ch, *next;
	FILE *f;
	int ntok, depth, l, i, lineno = 0, nwin = 0;
	char ***cmds = NULL;
	int ncmds = 0;
	const char *err = NULL;

	if (!layoutnameok(name))
		return "layout names are letters, digits, '.', '_' and '-'";
	snprintf(rel, sizeof rel, "layouts/%s", name);
	if (!dotpath(path, sizeof path, rel) || !(f = fopen(path, "r")))
		return "no such layout";
	while (!err && fgets(line, sizeof line, f)) {
		line[strcspn(line, "\n")] = '\0';
		if (lineno++ == 0) {
			if (strcmp(line, "dwm-layout 1"))
				err = "not a dwm layout";
			continue;
		}
		for (ntok = 0, s = strtok_r(line, " ", &save); s && ntok < 255;
		     s = strtok_r(NULL, " ", &save))
			tok[ntok++] = s;
		if (!ntok)
			continue;
		depth = atoi(tok[0]);
		if (ntok < 3 || depth < 0 || depth > 63 || (depth == 0) != !top
		|| (depth > 0 && !stack[depth - 1])) {
			err = "broken layout file";
			break;
		}
		if (!strcmp(tok[1], "container") && ntok >= 4) {
			n = nodenew(0);
			for (l = 0; l < 4 && strcmp(tok[2], layoutname(l)); l++);
			n->layout = l < 4 ? l : SplitH;
			n->lastsplit = n->layout == SplitV ? SplitV : SplitH;
			n->fact = atof(tok[3]) > 0 ? atof(tok[3]) : 1.0;
		} else if (!strcmp(tok[1], "window") && ntok >= 5
		&& fieldget(tok[3]) && fieldget(tok[4])) {
			n = nodenew(1);
			n->fact = atof(tok[2]) > 0 ? atof(tok[2]) : 1.0;
			n->swclass = xstrdup(tok[3] + 1);
			n->swinstance = xstrdup(tok[4] + 1);
			n->swexpire = (double)time(NULL) + swallowtimeout;
			nwin++;
			if (ntok > 5) {
				char **argv = ecalloc(ntok - 4, sizeof *argv);

				for (i = 5; i < ntok; i++)
					argv[i - 5] = xstrdup(fieldget(tok[i]) ? tok[i] + 1 : tok[i]);
				cmds = erealloc(cmds, (ncmds + 1) * sizeof *cmds);
				cmds[ncmds++] = argv;
			}
		} else {
			err = "broken layout file";
			break;
		}
		if (depth == 0) {
			if (n->leaf) { /* a lone window: wrap it */
				top = nodenew(0);
				top->layout = defaultlayout;
				nodeinsert(top, n, NULL);
			} else
				top = n;
		} else
			nodeinsert(stack[depth - 1], n, NULL);
		stack[depth] = n->leaf ? NULL : n;
		for (i = depth + 1; i < 65; i++)
			stack[i] = NULL;
	}
	fclose(f);
	if (!err && (!top || !nwin))
		err = "empty layout";
	if (err) {
		nodefree(top);
		for (i = 0; i < ncmds; i++) {
			char **a;
			for (a = cmds[i]; *a; a++)
				free(*a);
			free(cmds[i]);
		}
		free(cmds);
		return err;
	}
	/* an empty workspace takes the saved root as its own; else it
	 * joins the workspace as one more child (i3 append_layout) */
	t = TREE(selmon);
	if (!nodehasclient(t)) {
		while (t->first)
			noderemove(t->first);
		t->layout = top->layout;
		t->lastsplit = top->lastsplit;
		for (ch = top->first; ch; ch = next) {
			next = ch->next;
			nodeunlink(ch);
			nodeinsert(t, ch, NULL);
		}
		nodefree(top);
	} else {
		top->fact = nodemeanfact(t);
		nodeinsert(t, top, NULL);
	}
	for (i = 0; i < ncmds; i++) {
		char **a;

		if (ipcexec) /* with exec disabled, the windows are opened by hand */
			layoutspawn(cmds[i]);
		for (a = cmds[i]; *a; a++)
			free(*a);
		free(cmds[i]);
	}
	free(cmds);
	arrange(selmon);
	return NULL;
}

static const char *
layoutdelete(const char *name)
{
	char rel[96], path[PATH_MAX];

	if (!layoutnameok(name))
		return "layout names are letters, digits, '.', '_' and '-'";
	snprintf(rel, sizeof rel, "layouts/%s", name);
	if (!dotpath(path, sizeof path, rel) || unlink(path) == -1)
		return "no such layout";
	return NULL;
}

static int
placeholder(Node *n)
{
	return n->leaf && !n->c && !n->win && n->swclass;
}

static int
placeholderlive(Node *n)
{
	return placeholder(n) && (double)time(NULL) < n->swexpire;
}

/* A window that opens: the first live placeholder with its class and
 * instance takes it, on that placeholder's workspace. */
static void
layoutclaim(Client *c)
{
	Monitor *m;
	Node *n;
	unsigned int i;

	for (m = mons; m; m = m->next)
		for (i = 0; i < ntasks * NTAGS; i++)
			for (n = m->trees[i]; n; n = nodewalk(n))
				if (placeholderlive(n) && !strcmp(n->swclass, c->class)
				&& !strcmp(n->swinstance, c->instance)) {
					n->win = c->win; /* treesync() binds it */
					c->mon = m;
					c->task = (int)(i / NTAGS);
					c->tags = 1u << (i % NTAGS);
					c->isfloating = 0;
					return;
				}
}

/* ---- rules ------------------------------------------------------------ */

/* Next "key=value" of s (value maybe "quoted", \" and \\ inside); NULL at
 * the end. s moves past it. */
static char *
ruletoken(char **s, char **val)
{
	char *k, *r, *w;

	while (**s == ' ' || **s == '\t')
		(*s)++;
	if (!**s)
		return NULL;
	k = *s;
	while (**s && **s != '=' && **s != ' ' && **s != '\t')
		(*s)++;
	if (**s != '=') {
		*val = NULL;
		if (**s)
			*(*s)++ = '\0';
		return k;
	}
	*(*s)++ = '\0';
	*val = w = r = *s;
	if (*r == '"') {
		for (r++; *r && *r != '"'; r++) {
			if (*r == '\\' && (r[1] == '"' || r[1] == '\\'))
				r++;
			*w++ = *r;
		}
		if (*r == '"')
			r++;
	} else
		for (; *r && *r != ' ' && *r != '\t'; r++)
			*w++ = *r;
	*s = *r ? r + 1 : r;
	*w = '\0';
	return k;
}

static const char *
ruleparse(char *s, DynRule *r)
{
	char *k, *v, *p, *end;
	long n;

	memset(r, 0, sizeof *r);
	r->floating = -1;
	r->monitor = -1;
	while ((k = ruletoken(&s, &v))) {
		if (!v)
			return "rules are key=value";
		if (!strcmp(k, "class"))
			snprintf(r->class, sizeof r->class, "%s", v);
		else if (!strcmp(k, "instance"))
			snprintf(r->instance, sizeof r->instance, "%s", v);
		else if (!strcmp(k, "title"))
			snprintf(r->title, sizeof r->title, "%s", v);
		else if (!strcmp(k, "task"))
			snprintf(r->task, sizeof r->task, "%s", v);
		else if (!strcmp(k, "tag")) {
			for (p = v; *p; p = *end ? end + 1 : end) {
				n = strtol(p, &end, 10);
				if (end == p || n < 1 || n > (long)NTAGS || (*end && *end != ','))
					return "tag takes tag numbers, e.g. tag=2 or tag=1,3";
				r->tags |= 1u << (n - 1);
			}
		} else if (!strcmp(k, "floating")) {
			if (!strcmp(v, "yes") || !strcmp(v, "true") || !strcmp(v, "1"))
				r->floating = 1;
			else if (!strcmp(v, "no") || !strcmp(v, "false") || !strcmp(v, "0"))
				r->floating = 0;
			else
				return "floating is yes or no";
		} else if (!strcmp(k, "monitor")) {
			n = strtol(v, &end, 10);
			if (!*v || *end || n < 0)
				return "monitor takes a monitor number";
			r->monitor = (int)n;
		} else
			return "unknown rule key (class, instance, title, tag, floating, task, monitor)";
	}
	if (!r->class[0] && !r->instance[0] && !r->title[0])
		return "a rule needs class, instance or title";
	return NULL;
}

static void
rulequote(Str *b, const char *key, const char *v)
{
	const char *p;

	sputs(b, b->len ? " " : "");
	sputs(b, key);
	sputs(b, "=\"");
	for (p = v; *p; p++) {
		if (*p == '"' || *p == '\\')
			sputn(b, "\\", 1);
		sputn(b, p, 1);
	}
	sputs(b, "\"");
}

/* The rule in the form "rule add" takes. */
static void
ruleformat(Str *b, const DynRule *r)
{
	unsigned int i;
	int first = 1;

	if (r->class[0])
		rulequote(b, "class", r->class);
	if (r->instance[0])
		rulequote(b, "instance", r->instance);
	if (r->title[0])
		rulequote(b, "title", r->title);
	if (r->tags) {
		sputs(b, " tag=");
		for (i = 0; i < NTAGS; i++)
			if (r->tags & (1u << i)) {
				sprintfs(b, "%s%u", first ? "" : ",", i + 1);
				first = 0;
			}
	}
	if (r->floating >= 0)
		sputs(b, r->floating ? " floating=yes" : " floating=no");
	if (r->task[0])
		rulequote(b, "task", r->task);
	if (r->monitor >= 0)
		sprintfs(b, " monitor=%d", r->monitor);
}

static void
rulessave(void)
{
	char path[PATH_MAX], tmp[PATH_MAX];
	FILE *f;
	Str b = { 0 };
	int i, ok;

	if (!dotpath(path, sizeof path, "rules"))
		return;
	if (snprintf(tmp, sizeof tmp, "%s.%ld", path, (long)getpid()) >= (int)sizeof tmp)
		return;
	dotmkdir(NULL);
	if (!(f = fopen(tmp, "w"))) {
		fprintf(stderr, "dwm: cannot write %s: %s\n", tmp, strerror(errno));
		return;
	}
	for (i = 0; i < ndynrules; i++) {
		b.len = 0;
		ruleformat(&b, &dynrules[i]);
		fprintf(f, "%s\n", b.s ? b.s : "");
	}
	free(b.s);
	ok = !ferror(f);
	if (fclose(f) || !ok || rename(tmp, path) == -1) {
		fprintf(stderr, "dwm: cannot write %s: %s\n", path, strerror(errno));
		unlink(tmp);
	}
}

static const char *
ruleadd(char *spec)
{
	DynRule r;
	const char *err;

	if ((err = ruleparse(spec, &r)))
		return err;
	dynrules = erealloc(dynrules, (ndynrules + 1) * sizeof *dynrules);
	dynrules[ndynrules++] = r;
	rulessave();
	return NULL;
}

static const char *
ruledel(const char *which)
{
	char *end;
	long i = strtol(which, &end, 10);

	if (!strcmp(which, "all")) {
		ndynrules = 0;
		rulessave();
		return NULL;
	}
	if (!*which || *end || i < 1 || i > ndynrules)
		return "no such rule";
	memmove(&dynrules[i - 1], &dynrules[i], (ndynrules - i) * sizeof *dynrules);
	ndynrules--;
	rulessave();
	return NULL;
}

static void
rulesload(void)
{
	char path[PATH_MAX], line[1024];
	FILE *f;
	DynRule r;

	if (!dotpath(path, sizeof path, "rules") || !(f = fopen(path, "r")))
		return;
	while (fgets(line, sizeof line, f)) {
		line[strcspn(line, "\n")] = '\0';
		if (!line[0] || line[0] == '#')
			continue;
		if (ruleparse(line, &r)) {
			fprintf(stderr, "dwm: ~/.dwm/rules: skipping a broken rule\n");
			continue;
		}
		dynrules = erealloc(dynrules, (ndynrules + 1) * sizeof *dynrules);
		dynrules[ndynrules++] = r;
	}
	fclose(f);
}

/* After config.h's rules: the ones added at run time, in order. */
static void
applydynrules(Client *c, const char *class, const char *instance)
{
	const DynRule *r;
	Monitor *m;
	int i, t;

	for (i = 0; i < ndynrules; i++) {
		r = &dynrules[i];
		if ((r->title[0] && !strstr(c->name, r->title))
		|| (r->class[0] && !strstr(class, r->class))
		|| (r->instance[0] && !strstr(instance, r->instance)))
			continue;
		if (r->floating >= 0)
			c->isfloating = r->floating;
		c->tags |= r->tags;
		if (r->monitor >= 0) {
			for (m = mons; m && m->num != r->monitor; m = m->next);
			if (m)
				c->mon = m;
		}
		if (r->task[0] && (t = taskarg(r->task)) >= 0)
			c->task = t;
	}
}

/* ---- IPC -------------------------------------------------------------- */

/* get_layouts: the names saved with "layout save", sorted. */
static void
layoutsjson(Str *b)
{
	char path[PATH_MAX];
	struct dirent **ents;
	int k, nent, first = 1;

	sputs(b, "[");
	if (dotpath(path, sizeof path, "layouts")
	&& (nent = scandir(path, &ents, NULL, alphasort)) >= 0) {
		for (k = 0; k < nent; k++) {
			/* not the temporary NAME.PID files of a save */
			if (layoutnameok(ents[k]->d_name) && !strchr(ents[k]->d_name, '.')) {
				if (!first)
					sputs(b, ",");
				first = 0;
				sjson(b, ents[k]->d_name);
			}
			free(ents[k]);
		}
		free(ents);
	}
	sputs(b, "]");
}

/* get_rules: those added with "rule add", numbered for "rule del". */
static void
rulesjson(Str *b)
{
	Str spec = { 0 };
	DynRule *r;
	unsigned int i;
	int n, first;

	sputs(b, "[");
	for (n = 0; n < ndynrules; n++) {
		r = &dynrules[n];
		sprintfs(b, "%s{\"index\":%d,\"class\":", n ? "," : "", n + 1);
		sjson(b, r->class);
		sputs(b, ",\"instance\":");
		sjson(b, r->instance);
		sputs(b, ",\"title\":");
		sjson(b, r->title);
		sputs(b, ",\"tags\":[");
		for (i = 0, first = 1; i < NTAGS; i++)
			if (r->tags & (1u << i)) {
				sprintfs(b, "%s%u", first ? "" : ",", i + 1);
				first = 0;
			}
		sprintfs(b, "],\"floating\":%s,\"task\":",
			r->floating < 0 ? "null" : r->floating ? "true" : "false");
		sjson(b, r->task);
		sprintfs(b, ",\"monitor\":%d,\"rule\":", r->monitor);
		spec.len = 0;
		ruleformat(&spec, r);
		sjson(b, spec.s ? spec.s : "");
		sputs(b, "}");
	}
	free(spec.s);
	sputs(b, "]");
}
