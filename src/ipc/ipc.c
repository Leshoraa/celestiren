#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include "ipc.h"

static void
set_cloexec_nonblock(int fd)
{
	int fl = fcntl(fd, F_GETFD);
	if (fl >= 0)
		fcntl(fd, F_SETFD, fl | FD_CLOEXEC);
	fl = fcntl(fd, F_GETFL);
	if (fl >= 0)
		fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

int
ipc_open(IpcServer *s, const char *path, IpcHandler handle, void *ud)
{
	struct sockaddr_un addr;
	mode_t old;

	memset(s, 0, sizeof(*s));
	s->listen_fd = -1;
	if (!path || strlen(path) >= sizeof(addr.sun_path) || strlen(path) >= sizeof(s->path))
		return -1;
	s->handle = handle;
	s->ud = ud;
	snprintf(s->path, sizeof(s->path), "%s", path);

	s->listen_fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s->listen_fd < 0)
		return -1;
	set_cloexec_nonblock(s->listen_fd);
	memset(&addr, 0, sizeof(addr));
	addr.sun_family = AF_UNIX;
	snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", path);

	/* Remove a stale socket, but never a live one */
	if (connect(s->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) == 0) {
		close(s->listen_fd);
		s->listen_fd = -1;
		return -1;
	}
	unlink(path);
	old = umask(0177);
	if (bind(s->listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
			listen(s->listen_fd, 8) < 0) {
		umask(old);
		close(s->listen_fd);
		s->listen_fd = -1;
		return -1;
	}
	umask(old);
	chmod(path, 0600);
	return s->listen_fd;
}

void
ipc_close(IpcServer *s)
{
	int i;

	for (i = 0; i < IPC_MAX_CLIENTS; i++) {
		if (s->clients[i]) {
			close(s->clients[i]->fd);
			free(s->clients[i]);
			s->clients[i] = NULL;
		}
	}
	if (s->listen_fd >= 0) {
		close(s->listen_fd);
		unlink(s->path);
		s->listen_fd = -1;
	}
}

IpcClient *
ipc_accept(IpcServer *s)
{
	struct ucred cred;
	socklen_t cl = sizeof(cred);
	int fd, i;
	IpcClient *c;

	fd = accept(s->listen_fd, NULL, NULL);
	if (fd < 0)
		return NULL;
	set_cloexec_nonblock(fd);
	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &cred, &cl) < 0 || cred.uid != geteuid()) {
		close(fd);
		return NULL;
	}
	for (i = 0; i < IPC_MAX_CLIENTS; i++)
		if (!s->clients[i])
			break;
	if (i == IPC_MAX_CLIENTS || !(c = calloc(1, sizeof(*c)))) {
		close(fd);
		return NULL;
	}
	c->fd = fd;
	s->clients[i] = c;
	return c;
}

void
ipc_client_close(IpcServer *s, IpcClient *c)
{
	int i;

	for (i = 0; i < IPC_MAX_CLIENTS; i++) {
		if (s->clients[i] == c) {
			s->clients[i] = NULL;
			break;
		}
	}
	close(c->fd);
	free(c);
}

static bool
send_all(int fd, const char *data, size_t len)
{
	while (len) {
		ssize_t n = send(fd, data, len, MSG_NOSIGNAL | MSG_DONTWAIT);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			return false; /* includes EAGAIN */
		}
		data += n;
		len -= (size_t)n;
	}
	return true;
}

static bool
reply(IpcClient *c, const char *json)
{
	return send_all(c->fd, json, strlen(json)) && send_all(c->fd, "\n", 1);
}

bool
ipc_client_send(IpcClient *c, const char *json)
{
	return reply(c, json);
}

static bool
run_line(IpcServer *s, IpcClient *c, char *line)
{
	char *p = line;

	while (*p == ' ' || *p == '\t')
		p++;
	if (!*p)
		return true;
	if (!strncmp(p, "watch", 5) && (p[5] == 0 || p[5] == ' ')) {
		unsigned topics = 0;
		char *tok, *save = NULL;
		for (tok = strtok_r(p + 5, " ", &save); tok; tok = strtok_r(NULL, " ", &save)) {
			unsigned t = pipc_topic_from_name(tok);
			if (!t)
				return reply(c, "{\"ok\":false,\"error\":\"unknown topic (focus mode kblayout impact window monitor tag rootimage all)\"}");
			topics |= t;
		}
		c->topics = topics ? topics : PIPC_T_ALL;
		if (!reply(c, "{\"ok\":true,\"watching\":true}"))
			return false;
		return s->on_watch ? s->on_watch(s->ud, c, c->topics) : true;
	}
	s->out[0] = 0;
	s->handle(s->ud, p, s->out, sizeof(s->out));
	if (!s->out[0])
		snprintf(s->out, sizeof(s->out), "{\"ok\":false,\"error\":\"no response\"}");
	return reply(c, s->out);
}

bool
ipc_client_read(IpcServer *s, IpcClient *c)
{
	for (;;) {
		ssize_t n = recv(c->fd, c->buf + c->len, sizeof(c->buf) - 1 - c->len, MSG_DONTWAIT);
		char *nl;

		if (n == 0)
			return false;
		if (n < 0)
			return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
		c->len += (size_t)n;
		c->buf[c->len] = 0;
		while ((nl = memchr(c->buf, '\n', c->len))) {
			size_t linelen = (size_t)(nl - c->buf);
			*nl = 0;
			if (c->overflow)
				c->overflow = false;  /* tail of an over-long line: ignore */
			else if (linelen > 0 && !run_line(s, c, c->buf))
				return false;
			c->len -= linelen + 1;
			memmove(c->buf, nl + 1, c->len);
			c->buf[c->len] = 0;
		}
		if (c->len >= sizeof(c->buf) - 1) {
			c->len = 0;
			c->overflow = true;
			if (!reply(c, "{\"ok\":false,\"error\":\"line too long\"}"))
				return false;
		}
	}
}

void
ipc_broadcast(IpcServer *s, unsigned topic, const char *json, void (*drop)(IpcClient *))
{
	int i;

	for (i = 0; i < IPC_MAX_CLIENTS; i++) {
		IpcClient *c = s->clients[i];
		if (!c || !(c->topics & topic))
			continue;
		if (!reply(c, json)) {
			if (drop)
				drop(c);
			ipc_client_close(s, c);
		}
	}
}
