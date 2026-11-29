/* Automatic config reload */
#ifndef PROGRESSIVE_CONFIG_CONFIG_WATCH_H
#define PROGRESSIVE_CONFIG_CONFIG_WATCH_H

#include <sys/inotify.h>

#define CFGWATCH_DEBOUNCE_MS 150
#define CFGWATCH_MAX 8

static int cfgw_fd = -1;
static struct wl_event_source *cfgw_src;
static struct wl_event_source *cfgw_timer;
static int cfgw_wd[CFGWATCH_MAX];
static char *cfgw_name[CFGWATCH_MAX];
static int cfgw_n;

static int
cfgw_timer_tick(void *data)
{
	(void)data;
	reload_config();
	return 0;
}

static bool
cfgw_matches(int wd, const char *name)
{
	int i;

	for (i = 0; i < cfgw_n; i++)
		if (cfgw_wd[i] == wd && !strcmp(cfgw_name[i], name))
			return true;
	return false;
}

static int
cfgw_readable(int fd, uint32_t mask, void *data)
{
	char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
	ssize_t n;
	bool matched = false;

	(void)data;
	if (!(mask & WL_EVENT_READABLE))
		return 0;
	while ((n = read(fd, buf, sizeof(buf))) > 0) {
		char *p;

		for (p = buf; p < buf + n;) {
			struct inotify_event *ev = (struct inotify_event *)p;

			if ((ev->mask & (IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE)) && ev->len > 0 &&
					cfgw_matches(ev->wd, ev->name))
				matched = true;
			p += sizeof(struct inotify_event) + ev->len;
		}
	}
	if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)
		fprintf(stderr, "progressive: config watch: read failed: %s\n", strerror(errno));
	if (matched && cfgw_timer)
		wl_event_source_timer_update(cfgw_timer, CFGWATCH_DEBOUNCE_MS);
	return 0;
}

static void
cfgw_add(const char *path)
{
	char dir[PATH_MAX];
	const char *slash = strrchr(path, '/');
	size_t dlen;
	char *name;
	int wd;

	if (!slash || !slash[1] || cfgw_n >= CFGWATCH_MAX)
		return;
	dlen = slash == path ? 1 : (size_t)(slash - path);
	if (dlen >= sizeof(dir))
		return;
	memcpy(dir, path, dlen);
	dir[dlen] = '\0';

	wd = inotify_add_watch(cfgw_fd, dir, IN_CLOSE_WRITE | IN_MOVED_TO | IN_CREATE);
	if (wd < 0) {
		fprintf(stderr, "progressive: config watch: cannot watch %s: %s\n", dir, strerror(errno));
		return;
	}
	if (cfgw_matches(wd, slash + 1))
		return;
	if (!(name = strdup(slash + 1)))
		return;
	cfgw_wd[cfgw_n] = wd;
	cfgw_name[cfgw_n++] = name;
}

/* Also watches where a symbolic link (dotfile managers) really points */
static void
cfgw_add_file(const char *path)
{
	char cur[PATH_MAX], target[PATH_MAX], next[PATH_MAX];
	const char *slash;
	ssize_t n;
	int hops;

	cfgw_add(path);
	if (strlen(path) >= sizeof(cur))
		return;
	strcpy(cur, path);
	for (hops = 0; hops < 8; hops++) {
		n = readlink(cur, target, sizeof(target) - 1);
		if (n <= 0)
			return;                 /* not a link (or unreadable) */
		target[n] = '\0';
		if (target[0] == '/') {
			if (strlen(target) >= sizeof(next))
				return;
			strcpy(next, target);
		} else {
			slash = strrchr(cur, '/');
			if (!slash || (size_t)(slash - cur) + 1 + strlen(target) >= sizeof(next))
				return;
			memcpy(next, cur, (size_t)(slash - cur) + 1);
			strcpy(next + (slash - cur) + 1, target);
		}
		cfgw_add(next);
		strcpy(cur, next);
	}
}

static void
config_watch_stop(void)
{
	int i;

	if (cfgw_src) {
		wl_event_source_remove(cfgw_src);
		cfgw_src = NULL;
	}
	if (cfgw_timer) {
		wl_event_source_remove(cfgw_timer);
		cfgw_timer = NULL;
	}
	if (cfgw_fd >= 0) {
		close(cfgw_fd);
		cfgw_fd = -1;
	}
	for (i = 0; i < cfgw_n; i++) {
		free(cfgw_name[i]);
		cfgw_name[i] = NULL;
	}
	cfgw_n = 0;
}

static void
config_watch_init(void)
{
	cfgw_fd = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
	if (cfgw_fd < 0) {
		fprintf(stderr, "progressive: config watch: inotify_init1 failed: %s, "
			"the config will not reload automatically\n", strerror(errno));
		return;
	}
	if (config_user_path)
		cfgw_add_file(config_user_path);
	cfgw_add_file(DEFAULT_CONFIG_PATH);
	if (cfgw_n == 0)
		goto fail;
	cfgw_timer = wl_event_loop_add_timer(event_loop, cfgw_timer_tick, NULL);
	if (!cfgw_timer)
		goto fail;
	cfgw_src = wl_event_loop_add_fd(event_loop, cfgw_fd, WL_EVENT_READABLE, cfgw_readable, NULL);
	if (!cfgw_src)
		goto fail;
	return;

fail:
	fprintf(stderr, "progressive: config watch: setup failed, "
		"the config will not reload automatically\n");
	config_watch_stop();
}

#endif
