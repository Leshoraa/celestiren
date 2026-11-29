#define _GNU_SOURCE
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include "../ipc/proto.h"

#define TIMEOUT_MS 3000
#define CFG_TAGS_MAX 32
#define IPC_BUF 70000

static void
die(const char *fmt, ...)
{
	va_list ap;

	fputs("progressivectl: ", stderr);
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

static void
usage(void)
{
	puts("progressivectl - inspect and control Progressive\n"
	"\n"
	"Usage: progressivectl <command> [arguments]\n"
	"\n"
	"Information\n"
	"  ping                         check that the compositor answers\n"
	"  state                        mode, focus, keyboard layout, outputs (JSON)\n"
	"  list                         all windows with their orbital role (JSON)\n"
	"\n"
	"Control\n"
	"  mode [space|orbital|toggle]  switch 2D / 3D (default: toggle)\n"
	"  focus <id|next|prev|parent|child>\n"
	"  detach [id]                  satellite -> independent planet\n"
	"  star [id]                    planet <-> star (individual orbits)\n"
	"  planetary [id]               swap places with the centre (SUPER+SHIFT+P); again to undo\n"
	"  planetstack <1|-1>           next / previous window of the system becomes the planet\n"
	"  kill [id]                    close a window\n"
	"  camera <center|reset|zoom-in|zoom-out>\n"
	"  camera fly <forward|back|left|right|up|down>\n"
	"  camera rotate <left|right|up|down>\n"
	"  orbits <show|hide|toggle>\n"
	"  speed <degrees-per-second>   satellite rotation speed\n"
	"  set-tag <n|next|prev>        show tag n (1..tags) on the current monitor (alias of view)\n"
	"  sendtag <n> [id]             move a window (default: the focused one) to tag n\n"
	"  set-rootimage <path|none>    wallpaper (JPEG, PNG, BMP, GIF; ~ works); a bad file is not\n"
	"                               applied. Until the config is reloaded; none = the configured one\n"
	"  rootimage                    the wallpaper that is shown (JSON)\n"
	"  kblayout                     next keyboard layout (alias: set-kblayout)\n"
	"  quit                         exit the compositor\n"
	"\n"
	"Events (until interrupted). The current state is printed first, then every change.\n"
	"  watch [focus|mode|kblayout|impact|window|monitor|tag|rootimage|all]... [get-<key>]...\n"
	"  watch-focus | watch-mode | watch-kblayout | watch-impact | watch-window |\n"
	"  watch-monitor | watch-rootimage | watch-all   each followed by optional get-<key>...\n"
	"  watch-tag [n]                             like the others; with n only tag n (1..tags)\n"
	"\n"
	"  Without get-<key> every event is one JSON line. With one or more get-<key> only\n"
	"  those values are printed as plain text, one line per event, tab-separated; an\n"
	"  empty line when the value is null or missing. Examples:\n"
	"    progressivectl watch-focus get-appid      appid of the focused window\n"
	"    progressivectl watch-focus get-title      its title\n"
	"    progressivectl watch-mode get-mode        space | orbital\n"
	"    progressivectl watch-kblayout get-name    active keyboard layout\n"
	"    progressivectl watch-tag 3 get-active     true | false whenever tag 3 is (un)shown\n"
	"    progressivectl watch-tag get-tag get-active get-windows\n"
	"    progressivectl watch-rootimage get-path   the wallpaper path\n"
	"  Keys: focus/window: id appid title monitor tag role parent x y z width height focused\n"
	"  fullscreen (window also: kind); mode: mode monitor; kblayout: name; impact: a b\n"
	"  speed freed; monitor: name x y width height mode; tag: monitor tag tags active urgent\n"
	"  windows mode zoom (and the focused window of the tag: id appid title ...);\n"
	"  rootimage: path source (config|ipc|none) active.\n"
	"\n"
	"Low level\n"
	"  raw <line>                   send a PIPC/1 line as is\n"
	"\n"
	"Options\n"
	"  -s <path>                    socket path (default: $PROGRESSIVE_SOCKET or\n"
	"                               $XDG_RUNTIME_DIR/progressive-$WAYLAND_DISPLAY.sock)");
}

static int
connect_server(const char *path)
{
	struct sockaddr_un addr;
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);

	if (fd < 0)
		die("socket: %s", strerror(errno));
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	if (strlen(path) >= sizeof(addr.sun_path))
		die("socket path too long");
	strcpy(addr.sun_path, path);
	if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0)
		die("cannot connect to %s: %s (is Progressive running?)", path, strerror(errno));
	return fd;
}

static void
send_line(int fd, const char *line)
{
	char buf[PIPC_LINE_MAX];
	size_t len = strlen(line), off = 0;

	if (len + 2 > sizeof(buf))
		die("command too long");
	memcpy(buf, line, len);
	buf[len++] = '\n';
	while (off < len) {
		ssize_t n = send(fd, buf + off, len - off, MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			die("send: %s", strerror(errno));
		}
		off += (size_t)n;
	}
}

/* Reads one line into buf */
static int
read_line(int fd, char *buf, size_t cap, size_t *have, int timeout_ms, char *line, size_t linecap)
{
	for (;;) {
		char *nl = memchr(buf, '\n', *have);
		if (nl) {
			size_t n = (size_t)(nl - buf);
			if (n >= linecap)
				n = linecap - 1;
			memcpy(line, buf, n);
			line[n] = 0;
			*have -= (size_t)(nl - buf) + 1;
			memmove(buf, nl + 1, *have);
			return 0;
		}
		if (*have >= cap) {
			*have = 0; /* absurdly long line: drop it */
			continue;
		}
		{
			struct pollfd pfd = { fd, POLLIN, 0 };
			int r = poll(&pfd, 1, timeout_ms);
			ssize_t n;
			if (r == 0)
				return -2;
			if (r < 0) {
				if (errno == EINTR)
					continue;
				die("poll: %s", strerror(errno));
			}
			n = recv(fd, buf + *have, cap - *have, 0);
			if (n == 0)
				return -1;
			if (n < 0) {
				if (errno == EINTR)
					continue;
				die("recv: %s", strerror(errno));
			}
			*have += (size_t)n;
		}
	}
}

static int
request(const char *path, const char *line)
{
	static char buf[IPC_BUF], out[IPC_BUF];
	size_t have = 0;
	int fd = connect_server(path), r;

	send_line(fd, line);
	r = read_line(fd, buf, sizeof(buf), &have, TIMEOUT_MS, out, sizeof(out));
	close(fd);
	if (r == -2)
		die("timed out waiting for the compositor");
	if (r < 0)
		die("connection closed");
	puts(out);
	return strstr(out, "\"ok\":true") ? 0 : 1;
}

static int
valid_key(const char *k)
{
	if (!*k)
		return 0;
	for (; *k; k++)
		if (!((*k >= 'a' && *k <= 'z') || (*k >= '0' && *k <= '9') || *k == '_'))
			return 0;
	return 1;
}

static int
watch(const char *path, const char *topics, char **keys, int nkeys, int tagfilter)
{
	static char buf[IPC_BUF], line[IPC_BUF];
	size_t have = 0;
	char cmd[256];
	int fd = connect_server(path);

	snprintf(cmd, sizeof(cmd), "watch %s", topics);
	send_line(fd, cmd);
	for (;;) {
		int r = read_line(fd, buf, sizeof(buf), &have, -1, line, sizeof(line));
		if (r == -1)
			return 0;
		if (r != 0)
			continue;
		if (strstr(line, "\"ok\":false")) {
			fputs(line, stderr);
			fputc('\n', stderr);
			return 1;
		}
		if (strstr(line, "\"watching\":true"))
			continue;
		if (tagfilter > 0 && strstr(line, "\"event\":\"tag\"")) {
			char tv[16];

			pipc_json_get(line, "tag", tv, sizeof(tv));
			if (atoi(tv) != tagfilter)
				continue;
		}
		if (nkeys == 0) {
			puts(line);
		} else {
			int i;

			for (i = 0; i < nkeys; i++) {
				char val[1024], *p;

				pipc_json_get(line, keys[i], val, sizeof(val));
				for (p = val; *p; p++)   /* keep one event on one line */
					if (*p == '\n' || *p == '\r' || *p == '\t')
						*p = ' ';
				if (i)
					putchar('\t');
				fputs(val, stdout);
			}
			putchar('\n');
		}
		fflush(stdout);
	}
}

static void
join(char *dst, size_t cap, int argc, char **argv, int from)
{
	int i;

	dst[0] = 0;
	for (i = from; i < argc; i++) {
		if (strpbrk(argv[i], "\r\n"))
			die("arguments must not contain newlines");
		if (strlen(dst) + strlen(argv[i]) + 2 >= cap)
			die("command too long");
		if (i > from)
			strcat(dst, " ");
		strcat(dst, argv[i]);
	}
}

static int
one_of(const char *s, const char *list)
{
	size_t n = strlen(s);
	const char *p = list;

	while (*p) {
		const char *e = strchr(p, ' ');
		size_t l = e ? (size_t)(e - p) : strlen(p);
		if (l == n && !strncmp(p, s, n))
			return 1;
		if (!e)
			break;
		p = e + 1;
	}
	return 0;
}

int
main(int argc, char **argv)
{
	char path[128], line[PIPC_LINE_MAX];
	const char *sock = NULL, *cmd;
	int i = 1;

	signal(SIGPIPE, SIG_IGN);
	if (argc > 2 && !strcmp(argv[1], "-s")) {
		sock = argv[2];
		i = 3;
	}
	if (i >= argc) {
		usage();
		return 1;
	}
	cmd = argv[i];
	if (!strcmp(cmd, "help") || !strcmp(cmd, "-h") || !strcmp(cmd, "--help")) {
		usage();
		return 0;
	}
	if (!sock) {
		if (pipc_socket_path(path, sizeof(path), NULL) < 0)
			die("cannot determine the socket path (XDG_RUNTIME_DIR unset?)");
		sock = path;
	}

	if (!strcmp(cmd, "set-kblayout"))
		cmd = "kblayout";
	if (!strcmp(cmd, "set-tag"))
		cmd = "view";
	if (!strcmp(cmd, "set-rootimage"))
		cmd = "rootimage";
	argv[i] = (char *)cmd;      /* the request is built from argv */

	if (!strncmp(cmd, "watch", 5)) {
		char topics[128] = "", *keys[16];
		int nkeys = 0, k, tagfilter = 0;

		if (strcmp(cmd, "watch") && !(cmd[5] == '-' &&
				one_of(cmd + 6, "focus mode kblayout impact window monitor tag rootimage all")))
			die("unknown command '%s' (try 'progressivectl help')", cmd);
		if (cmd[5] == '-')
			snprintf(topics, sizeof(topics), "%s", cmd + 6);
		for (k = i + 1; k < argc; k++) {
			if (!strncmp(argv[k], "get-", 4)) {
				if (nkeys == 16 || !valid_key(argv[k] + 4))
					die("bad value name '%s' (use get-<key>, for example get-title)", argv[k]);
				keys[nkeys++] = argv[k] + 4;
			} else if (!strcmp(cmd, "watch-tag") && !tagfilter && strspn(argv[k], "0123456789") == strlen(argv[k]) &&
					*argv[k] && atoi(argv[k]) >= 1 && atoi(argv[k]) <= CFG_TAGS_MAX) {
				tagfilter = atoi(argv[k]);
			} else if (!strcmp(cmd, "watch")) {
				if (strlen(topics) + strlen(argv[k]) + 2 >= sizeof(topics))
					die("too many topics");
				if (topics[0])
					strcat(topics, " ");
				strcat(topics, argv[k]);
			} else {
				die("unexpected argument '%s' (after %s only get-<key> is allowed)", argv[k], cmd);
			}
		}
		return watch(sock, topics, keys, nkeys, tagfilter);
	}

	if (!strcmp(cmd, "raw")) {
		if (i + 1 >= argc)
			die("usage: progressivectl raw <line>");
		join(line, sizeof(line), argc, argv, i + 1);
		return request(sock, line);
	}

	if (!one_of(cmd, "ping state list mode focus detach star planetary planetstack kill camera orbits speed kblayout view sendtag rootimage quit"))
		die("unknown command '%s' (try 'progressivectl help')", cmd);

	/* light argument validation; the compositor validates again */
	if (!strcmp(cmd, "focus") && i + 1 >= argc)
		die("usage: progressivectl focus <id|next|prev|parent|child>");
	if (!strcmp(cmd, "view") && i + 1 >= argc)
		die("usage: progressivectl set-tag <n|next|prev>");
	if (!strcmp(cmd, "sendtag") && i + 1 >= argc)
		die("usage: progressivectl sendtag <n> [window-id]");
	if (!strcmp(cmd, "rootimage") && i + 1 < argc && argv[i + 1][0] != '/' && argv[i + 1][0] != '~' &&
			strcmp(argv[i + 1], "none") && strcmp(argv[i + 1], "clear")) {
		/* the compositor does not run in our directory: send an absolute path */
		char cwd[PIPC_LINE_MAX / 2], rest[PIPC_LINE_MAX / 2], full[PIPC_LINE_MAX];

		if (!getcwd(cwd, sizeof(cwd)))
			die("cannot determine the current directory: %s", strerror(errno));
		join(rest, sizeof(rest), argc, argv, i + 1);
		if (snprintf(full, sizeof(full), "rootimage %s/%s", cwd, rest) >= (int)sizeof(full))
			die("path too long");
		return request(sock, full);
	}
	if (!strcmp(cmd, "planetstack") && (i + 1 >= argc || !one_of(argv[i + 1], "1 +1 -1")))
		die("usage: progressivectl planetstack <1|-1>");
	if (!strcmp(cmd, "speed") && i + 1 >= argc)
		die("usage: progressivectl speed <degrees-per-second>");
	if (!strcmp(cmd, "orbits") && (i + 1 >= argc || !one_of(argv[i + 1], "show hide toggle")))
		die("usage: progressivectl orbits <show|hide|toggle>");
	if (!strcmp(cmd, "camera") && i + 1 >= argc)
		die("usage: progressivectl camera <center|reset|zoom-in|zoom-out|fly <dir>|rotate <dir>>");
	if (!strcmp(cmd, "mode") && i + 1 < argc && !one_of(argv[i + 1], "space orbital toggle 2d 3d"))
		die("usage: progressivectl mode [space|orbital|toggle]");

	join(line, sizeof(line), argc, argv, i);
	return request(sock, line);
}
