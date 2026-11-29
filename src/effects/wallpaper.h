/* Wallpaper (rootimage) */
#ifndef PROGRESSIVE_EFFECTS_WALLPAPER_H
#define PROGRESSIVE_EFFECTS_WALLPAPER_H

#include <sys/stat.h>
#include "image_load.h"

enum { WpNone = 0, WpConfig = 1, WpIpc = 2 };

#define WP_MODE_ZOOM 0.08
#define WP_MODE_SHIFT 0.03

static struct wlr_buffer *wp_buf;
static struct wlr_buffer *wp_prev;      /* the one fading out behind it */
static char *wp_path;                   /* path of wp_buf */
static int wp_source = WpNone;
static time_t wp_mtime;
static off_t wp_fsize;
static double wp_t0;                    /* start of the running fade; 0 = none */

static void ipc_event_rootimage(void);

/* "~" and "~/x" become the home directory */
static void
wp_expand(const char *in, char *out, size_t cap)
{
	const char *home = getenv("HOME");

	if (in[0] == '~' && (in[1] == '\0' || in[1] == '/') && home && *home)
		snprintf(out, cap, "%s%s", home, in + 1);
	else
		snprintf(out, cap, "%s", in);
}

/* Longest image side worth keeping */
static int
wp_max_side(void)
{
	Monitor *m;
	int side = 0;

	wl_list_for_each(m, &mons, link)
		if (m->wlr_output->enabled)
			side = MAX(side, MAX(m->wlr_output->width, m->wlr_output->height));
	if (!side)
		return 3840;
	return (int)clampd(ceil(side * cfg.rootimage_zoom), 1280.0, 3840.0);
}

static struct wlr_buffer *
wp_make_buffer(LoadedImage *img)
{
	PixBuf *p = calloc(1, sizeof(*p));

	if (!p)
		return NULL;
	p->px = img->px;
	p->stride = (size_t)img->w * 4;
	wlr_buffer_init(&p->base, &pixbuf_impl, img->w, img->h);
	return &p->base;
}

static void
wp_drop_nodes(struct wlr_scene_buffer **n)
{
	if (*n) {
		wlr_scene_node_destroy(&(*n)->node);
		*n = NULL;
	}
}

static void
wp_settle(void)
{
	Monitor *m;

	if (wp_prev) {
		wlr_buffer_drop(wp_prev);
		wp_prev = NULL;
	}
	wp_t0 = 0.0;
	wl_list_for_each(m, &mons, link)
		wp_drop_nodes(&m->wp_old);
}

static void
wp_switch(struct wlr_buffer *nb, const char *path, int source, time_t mtime, off_t size, double now)
{
	Monitor *m;

	if (wp_prev)
		wp_settle();                  /* a fade in progress is finished at once */
	wp_prev = wp_buf;
	wp_buf = nb;
	free(wp_path);
	wp_path = nb && path ? strdup(path) : NULL;
	wp_source = nb ? source : WpNone;
	wp_mtime = mtime;
	wp_fsize = size;
	wl_list_for_each(m, &mons, link) {
		wp_drop_nodes(&m->wp_old);
		m->wp_old = m->wp_new;
		m->wp_new = NULL;
		if (nb && m->wp_tree)
			m->wp_new = wlr_scene_buffer_create(m->wp_tree, nb);
		m->wp_key[0] = 1e30;
		wake_monitor(m);
	}
	wp_t0 = now;                          /* the fade starts */
	if (cfg.animation_duration_color <= 0 || wl_list_empty(&mons))
		wp_settle();
	ipc_event_rootimage();
}

/* Loads `path` (already expanded) */
static bool
wp_load(const char *path, int source, char *err, size_t errlen, double now)
{
	LoadedImage img;
	struct wlr_buffer *nb;
	struct stat st;

	if (!image_load(path, wp_max_side(), &img, err, errlen))
		return false;
	if (stat(path, &st) != 0)
		memset(&st, 0, sizeof(st));
	if (!(nb = wp_make_buffer(&img))) {
		free(img.px);
		snprintf(err, errlen, "out of memory");
		return false;
	}
	wp_switch(nb, path, source, st.st_mtime, st.st_size, now);
	return true;
}

/* The configured rootimage is applied (or removed) */
static void
wallpaper_apply_config(double now)
{
	char path[PATH_MAX], err[512];
	struct stat st;

	if (!cfg.rootimage || !*cfg.rootimage) {
		if (wp_source != WpNone)
			wp_switch(NULL, NULL, WpNone, 0, 0, now);
		return;
	}
	wp_expand(cfg.rootimage, path, sizeof(path));
	if (wp_source == WpConfig && wp_path && !strcmp(wp_path, path) && stat(path, &st) == 0 &&
			st.st_mtime == wp_mtime && st.st_size == wp_fsize)
		return;                       /* already shown, the file did not change */
	if (!wp_load(path, WpConfig, err, sizeof(err), now)) {
		fprintf(stderr, "progressive: rootimage not applied: %s\n", err);
		ipc_last_error_set(err);
	}
}

/* `progressivectl set-rootimage` */
static bool
wallpaper_ipc_set(const char *arg, char *err, size_t errlen, double now)
{
	char path[PATH_MAX];

	if (!arg || !*arg || !strcmp(arg, "none") || !strcmp(arg, "clear")) {
		wallpaper_apply_config(now);
		return true;
	}
	wp_expand(arg, path, sizeof(path));
	return wp_load(path, WpIpc, err, errlen, now);
}

static void
wallpaper_apply_layers(Monitor *m)
{
	if (!m->star_tree || !m->wp_tree)
		return;
	if (cfg.rootimage_stars_visible)
		wlr_scene_node_place_above(&m->star_tree->node, &m->wp_tree->node);
	else
		wlr_scene_node_place_below(&m->star_tree->node, &m->wp_tree->node);
}

static void
wallpaper_mon_init(Monitor *m)
{
	m->wp_tree = wlr_scene_tree_create(layers[LyrBg]);   /* created after star_tree */
	if (wp_buf)
		m->wp_new = wlr_scene_buffer_create(m->wp_tree, wp_buf);
	if (wp_prev)
		m->wp_old = wlr_scene_buffer_create(m->wp_tree, wp_prev);
	if (m->wp_old && m->wp_new)
		wlr_scene_node_place_below(&m->wp_old->node, &m->wp_new->node);
	m->wp_key[0] = 1e30;
	wallpaper_apply_layers(m);
}

static void
wallpaper_mon_destroy(Monitor *m)
{
	if (m->wp_tree)
		wlr_scene_node_destroy(&m->wp_tree->node);      /* its buffers go with it */
	m->wp_tree = NULL;
	m->wp_new = m->wp_old = NULL;
}

static void
wallpaper_cleanup(void)
{
	if (wp_prev)
		wlr_buffer_drop(wp_prev);
	if (wp_buf)
		wlr_buffer_drop(wp_buf);
	wp_prev = wp_buf = NULL;
	free(wp_path);
	wp_path = NULL;
}

static double
wp_soft(double v, double lim)
{
	return lim > 1e-6 ? lim * tanh(v / lim) : 0.0;
}

static void
wp_place(Monitor *m, struct wlr_scene_buffer *n, struct wlr_buffer *buf, double mag,
		double raw_x, double raw_y, float alpha)
{
	double W = m->m.width, H = m->m.height;
	double iw = buf->width, ih = buf->height;
	double s0 = MAX(W / iw, H / ih) * mag;          /* output pixels per image pixel */
	struct wlr_fbox box;

	box.width = MIN(iw, W / s0);
	box.height = MIN(ih, H / s0);
	/* raw_x / raw_y are shifts in output pixels */
	box.x = (iw - box.width) / 2.0 + wp_soft(raw_x / s0, (iw - box.width) / 2.0);
	box.y = (ih - box.height) / 2.0 + wp_soft(raw_y / s0, (ih - box.height) / 2.0);
	box.x = clampd(box.x, 0.0, iw - box.width);
	box.y = clampd(box.y, 0.0, ih - box.height);
	wlr_scene_buffer_set_source_box(n, &box);
	wlr_scene_buffer_set_dest_size(n, m->m.width, m->m.height);
	wlr_scene_buffer_set_opacity(n, alpha);
	wlr_scene_node_set_enabled(&n->node, alpha > 0.002f);
}

/* Keeps the wallpaper of a monitor in step with the fade and the camera */
static bool
wallpaper_frame(Monitor *m, double now)
{
	double p = 1.0, e = 1.0, key[12];
	float a_new = 1.0f, a_old = 1.0f;
	double tx, tz, yaw, pitch, zoom, t, mag, k, raw_x, raw_y, zs, pulse = 0.0;
	bool fading = wp_t0 > 0.0, switching = false;

	if (!m->wp_tree || (!m->wp_new && !m->wp_old))
		return false;
	if (fading) {
		p = (now - wp_t0) / (double)MAX(1, cfg.animation_duration_color);
		if (p >= 1.0) {
			wp_settle();
			fading = false;
			p = 1.0;
		}
		e = curve_eval(&cfg.animation_curve_color, clampd(p, 0.0, 1.0));
	}
	if (fading) {
		if (m->wp_new && m->wp_old) {
			a_new = (float)clampd(e, 0.0, 1.0);
			a_old = 1.0f;
		} else if (m->wp_new) {
			a_new = (float)clampd(e, 0.0, 1.0);
		} else {
			a_old = (float)clampd(1.0 - e, 0.0, 1.0);
		}
	}
	if (cfg.rootimage_animations && m->mode_dur > 0.0 && now >= m->mode_t0 && now - m->mode_t0 < m->mode_dur) {
		double q = clampd((now - m->mode_t0) / m->mode_dur, 0.0, 1.0);

		pulse = sin(M_PI * clampd(curve_eval(&cfg.animation_curve_mode, q), 0.0, 1.0));
		switching = true;
	}
	tag_blend_view(m, now, &tx, &tz, &yaw, &pitch, &zoom);
	key[0] = a_new; key[1] = a_old; key[2] = tx; key[3] = tz; key[4] = yaw; key[5] = pitch;
	key[6] = zoom; key[7] = m->m.width; key[8] = m->m.height;
	key[9] = cfg.rootimage_animations ? 1.0 : 0.0;
	key[10] = pulse;
	key[11] = m->mode_dir;
	if (!memcmp(key, m->wp_key, sizeof(key)))
		return fading || switching;
	memcpy(m->wp_key, key, sizeof(key));

	if (cfg.zoom_max > cfg.zoom_min * 1.0001)
		t = clampd(log(MAX(zoom, 1e-6) / cfg.zoom_min) / log(cfg.zoom_max / cfg.zoom_min), 0.0, 1.0);
	else
		t = 0.0;
	mag = lerpd(1.0, cfg.rootimage_zoom, t);
	zs = zoom * cfg.rootimage_pan;
	k = sin(pitch);
	raw_x = zs * (tx * cos(yaw) - tz * sin(yaw)) + yaw * m->m.width * 0.3 * cfg.rootimage_pan;
	raw_y = zs * (tz * cos(yaw) + tx * sin(yaw)) * k +
		(pitch - M_PI / 2.0) * m->m.height * 0.3 * cfg.rootimage_pan;
	if (!cfg.rootimage_animations) {                /* static picture: no zoom, no shift */
		mag = 1.0;
		raw_x = raw_y = 0.0;
	}
	mag *= 1.0 + WP_MODE_ZOOM * pulse;
	raw_x += m->mode_dir * m->m.width * WP_MODE_SHIFT * pulse;
	raw_y -= m->mode_dir * m->m.height * WP_MODE_SHIFT * pulse;
	if (m->wp_new)
		wp_place(m, m->wp_new, wp_buf, mag, raw_x, raw_y, a_new);
	if (m->wp_old)
		wp_place(m, m->wp_old, wp_prev, mag, raw_x, raw_y, a_old);
	return fading || switching;
}

#endif
