/* See LICENSE file for copyright and license details.
 *
 * dwm-msg: send a command to dwm's IPC socket and print the reply (one line
 * of JSON). "subscribe <events>" keeps printing the events. The socket is
 * -s, else $DWM_SOCKET, else the _DWM_IPC_SOCKET property on the root
 * window of $DISPLAY.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>

static void
usage(void)
{
	fputs("usage: dwm-msg [-s socket] command [args...]\n"
	      "  e.g. dwm-msg get_tree, dwm-msg focus left, dwm-msg subscribe focus tag\n"
	      "       dwm-msg launcher [--help | flags], ls | dwm-msg launcher --dmenu\n",
	      stderr);
	exit(2);
}

/* _DWM_IPC_SOCKET on the root window, or NULL. */
static char *
rootsocket(void)
{
	Display *dpy;
	Atom type;
	int format;
	unsigned long n, after;
	unsigned char *p = NULL;
	char *path = NULL;

	if (!(dpy = XOpenDisplay(NULL)))
		return NULL;
	if (XGetWindowProperty(dpy, DefaultRootWindow(dpy),
		XInternAtom(dpy, "_DWM_IPC_SOCKET", True), 0, 1024, False, AnyPropertyType,
		&type, &format, &n, &after, &p) == Success && p) {
		if (format == 8 && n > 0 && (path = malloc(n + 1))) {
			memcpy(path, p, n);
			path[n] = '\0';
		}
		XFree(p);
	}
	XCloseDisplay(dpy);
	return path;
}

/* Append s to the command as one "quoted" argument (the launcher's flags
 * may hold spaces). */
static char *
addarg(char *cmd, size_t *len, const char *s)
{
	char *c = realloc(cmd, *len + 2 * strlen(s) + 4);

	if (!c)
		exit(1);
	c[(*len)++] = ' ';
	c[(*len)++] = '"';
	for (; *s; s++) {
		if (*s == '"' || *s == '\\' || *s == '\n' || *s == '\t') {
			c[(*len)++] = '\\';
			c[(*len)++] = *s == '\n' ? 'n' : *s == '\t' ? 't' : *s;
		} else
			c[(*len)++] = *s;
	}
	c[(*len)++] = '"';
	c[*len] = '\0';
	return c;
}

/* The JSON string value of "key" in obj, decoded (malloc'd), or NULL. */
static char *
jsonstr(const char *obj, const char *key)
{
	char pat[64], *out, *d;
	const char *p;
	unsigned int cp, lo;

	snprintf(pat, sizeof pat, "\"%s\":\"", key);
	if (!(p = strstr(obj, pat)) || !(out = d = malloc(strlen(p) + 1)))
		return NULL;
	for (p += strlen(pat); *p && *p != '"'; p++) {
		if (*p != '\\') {
			*d++ = *p;
			continue;
		}
		switch (*++p) {
		case 'n': *d++ = '\n'; break;
		case 't': *d++ = '\t'; break;
		case 'r': *d++ = '\r'; break;
		case 'b': *d++ = '\b'; break;
		case 'f': *d++ = '\f'; break;
		case 'u':
			if (sscanf(p + 1, "%4x", &cp) != 1)
				break;
			p += 4;
			if (cp >= 0xd800 && cp < 0xdc00 && p[1] == '\\' && p[2] == 'u'
			&& sscanf(p + 3, "%4x", &lo) == 1) {
				cp = 0x10000 + ((cp - 0xd800) << 10) + (lo - 0xdc00);
				p += 6;
			}
			if (cp < 0x80)
				*d++ = (char)cp;
			else if (cp < 0x800) {
				*d++ = (char)(0xc0 | (cp >> 6));
				*d++ = (char)(0x80 | (cp & 0x3f));
			} else if (cp < 0x10000) {
				*d++ = (char)(0xe0 | (cp >> 12));
				*d++ = (char)(0x80 | ((cp >> 6) & 0x3f));
				*d++ = (char)(0x80 | (cp & 0x3f));
			} else {
				*d++ = (char)(0xf0 | (cp >> 18));
				*d++ = (char)(0x80 | ((cp >> 12) & 0x3f));
				*d++ = (char)(0x80 | ((cp >> 6) & 0x3f));
				*d++ = (char)(0x80 | (cp & 0x3f));
			}
			break;
		case '\0':
			p--;
			break;
		default:
			*d++ = *p;
			break;
		}
	}
	*d = '\0';
	return out;
}

/* --dmenu: stdin into a file next to the socket (dwm's private
 * directory), which dwm reads and removes. */
static int
stdinfile(const char *sock, char *path, size_t sz)
{
	const char *slash = strrchr(sock, '/');
	char buf[65536];
	ssize_t r, w, k;
	int fd;

	if (!slash || snprintf(path, sz, "%.*s/dwm-launcher-XXXXXX", (int)(slash - sock), sock)
	>= (int)sz) {
		fputs("dwm-msg: launcher: the socket path is too long\n", stderr);
		return -1;
	}
	if ((fd = mkstemp(path)) < 0) {
		fprintf(stderr, "dwm-msg: %s: %s\n", path, strerror(errno));
		return -1;
	}
	while ((r = read(0, buf, sizeof buf)) != 0) {
		if (r < 0) {
			if (errno == EINTR)
				continue;
			perror("dwm-msg: could not read stdin");
			close(fd);
			unlink(path);
			return -1;
		}
		for (k = 0; k < r; k += w)
			if ((w = write(fd, buf + k, r - k)) <= 0) {
				perror("dwm-msg: write");
				close(fd);
				unlink(path);
				return -1;
			}
	}
	close(fd);
	return 0;
}

/* "dwm-msg launcher ...": like launcher-rs, print what was chosen (or the
 * help, version, themes) and exit 0, 1 when cancelled, 2 on an error. */
static int
launcher(int fd, const char *items)
{
	char *line = NULL, *out, *s;
	size_t len = 0, cap = 0;
	ssize_t r;
	int status;

	for (;;) {
		if (len + 4096 > cap && !(line = realloc(line, cap = 2 * cap + 8192)))
			return 2;
		r = read(fd, line + len, cap - len - 1);
		if (r < 0 && errno == EINTR)
			continue;
		if (r <= 0)
			break;
		len += r;
		line[len] = '\0';
		if (memchr(line, '\n', len))
			break;
	}
	if (items[0])
		unlink(items);
	if (!len) {
		fputs("dwm-msg: no reply\n", stderr);
		return 2;
	}
	line[len] = '\0';
	if ((s = jsonstr(line, "warnings"))) {
		for (out = strtok(s, "\n"); out; out = strtok(NULL, "\n"))
			fprintf(stderr, "launcher: %s\n", out);
		free(s);
	}
	if ((out = jsonstr(line, "output"))) {
		printf("%s\n", out);
		free(out);
	}
	if (strstr(line, "\"success\":true"))
		status = 0;
	else if (strstr(line, "\"cancelled\":true"))
		status = 1;
	else {
		s = jsonstr(line, "error");
		fprintf(stderr, "dwm-msg: launcher: %s\n", s ? s : "failed");
		free(s);
		status = 2;
	}
	free(line);
	return status;
}

int
main(int argc, char *argv[])
{
	struct sockaddr_un sa;
	char *path = NULL, *cmd, buf[65536], items[256] = "";
	size_t len = 0, cap;
	ssize_t r;
	int fd, i, k, subscribe, status = 0, gotreply = 0, linestart = 1, islauncher, dmenu = 0;
	FILE *in;

	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-s") && i + 1 < argc)
			path = argv[++i];
		else
			usage();
	}
	if (i >= argc)
		usage();
	if (!path && (path = getenv("DWM_SOCKET")) && !*path)
		path = NULL;
	if (!path && !(path = rootsocket())) {
		fputs("dwm-msg: no dwm IPC socket (is dwm running on $DISPLAY?)\n", stderr);
		return 1;
	}

	islauncher = !strcmp(argv[i], "launcher");
	if (islauncher) {
		/* each flag quoted; --dmenu sends stdin through a file */
		if (!(cmd = malloc(16)))
			return 1;
		len = sizeof "launcher" - 1;
		memcpy(cmd, "launcher", len + 1);
		for (k = i + 1; k < argc; k++) {
			if (!strcmp(argv[k], "-d") || !strcmp(argv[k], "--dmenu"))
				dmenu = 1;
			if (!strcmp(argv[k], "-h") || !strcmp(argv[k], "--help")
			|| !strcmp(argv[k], "-v") || !strcmp(argv[k], "--version")
			|| !strcmp(argv[k], "--themes") || !strcmp(argv[k], "--list-themes"))
				dmenu = -1;
			cmd = addarg(cmd, &len, argv[k]);
		}
		if (dmenu > 0) {
			if (stdinfile(path, items, sizeof items) < 0)
				return 2;
			cmd = addarg(cmd, &len, "--items");
			cmd = addarg(cmd, &len, items);
		}
		if (!(cmd = realloc(cmd, len + 2)))
			return 1;
		cmd[len] = '\n';
		cmd[len + 1] = '\0';
	} else {
		/* the command: the remaining arguments joined by spaces */
		for (cap = 2, subscribe = i; subscribe < argc; subscribe++)
			cap += strlen(argv[subscribe]) + 1;
		if (!(cmd = malloc(cap)))
			return 1;
		for (len = 0, subscribe = i; subscribe < argc; subscribe++) {
			size_t al = strlen(argv[subscribe]);

			if (subscribe > i)
				cmd[len++] = ' ';
			memcpy(cmd + len, argv[subscribe], al);
			len += al;
		}
		cmd[len++] = '\n';
		cmd[len] = '\0';
	}
	subscribe = !strncmp(cmd, "subscribe", 9);

	if ((fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0) {
		perror("dwm-msg: socket");
		return 1;
	}
	memset(&sa, 0, sizeof sa);
	sa.sun_family = AF_UNIX;
	snprintf(sa.sun_path, sizeof sa.sun_path, "%s", path);
	if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
		fprintf(stderr, "dwm-msg: %s: %s\n", path, strerror(errno));
		if (items[0])
			unlink(items);
		return islauncher ? 2 : 1;
	}
	for (len = strlen(cmd), cap = 0; cap < len; cap += r)
		if ((r = write(fd, cmd + cap, len - cap)) <= 0) {
			perror("dwm-msg: write");
			if (items[0])
				unlink(items);
			return islauncher ? 2 : 1;
		}
	if (islauncher)
		return launcher(fd, items);
	if (!(in = fdopen(fd, "r")))
		return 1;
	/* the reply, then (subscribe) the events, one line each */
	while (fgets(buf, sizeof buf, in)) {
		fputs(buf, stdout);
		fflush(stdout);
		if (!gotreply && linestart && !strncmp(buf, "{\"success\":false", 16))
			status = 1;
		/* a long reply comes in several pieces */
		linestart = strchr(buf, '\n') != NULL;
		if (!gotreply && linestart) {
			gotreply = 1;
			if (!subscribe || status)
				break;
		}
	}
	if (!gotreply) {
		fputs("dwm-msg: no reply\n", stderr);
		status = 1;
	}
	return status;
}
