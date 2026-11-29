/* Tags (workspaces) */
#ifndef PROGRESSIVE_ORBITAL_TAGS_H
#define PROGRESSIVE_ORBITAL_TAGS_H

#define TAG_ID_SPAN 100000

/* The view a tag starts with */
static void
tag_default_view(TagState *ts)
{
	cam_init(&ts->cam);
	ts->cam.cur.dist = cfg.camera_distance;
	ts->cam.cur.zoom = clampd(ts->cam.cur.zoom, cfg.zoom_min, cfg.zoom_max);
	ts->mode = ModeSpace;
	if (cfg.start_mode && !strcmp(cfg.start_mode, "orbital")) {
		ts->mode = ModeOrbital;
		ts->cam.cur.pitch = DEG2RAD(cfg.orbital_pitch);
		ts->cam.cur.yaw = DEG2RAD(cfg.orbital_yaw);
	}
	ts->cam.to = ts->cam.cur;
	ts->saved3d.dist = 0.0;
	ts->saved2d.dist = 0.0;
	ts->overview = false;
	ts->focus_body = NULL;
	ts->seen = false;
}

/* The state of tag `t`, created on first use together with its universe */
static TagState *
tag_ensure(Monitor *m, int t)
{
	TagState *ts;
	OrbitParams p;

	if (t < 0 || t >= CFG_MAX_TAGS)
		return NULL;
	ts = m->tags[t];
	if (ts && ts->uni)
		return ts;
	if (!ts) {
		if (!(ts = calloc(1, sizeof(*ts))))
			return NULL;
		tag_default_view(ts);
		m->tags[t] = ts;
	}
	if (!(ts->uni = calloc(1, sizeof(Universe))))
		return NULL;
	p = config_orbit_params(&cfg);
	uni_init(ts->uni, &p);
	ts->uni->next_id = 1 + t * TAG_ID_SPAN;
	return ts;
}

/* The live view goes back into the state of the tag that is shown */
static void
tag_save(Monitor *m)
{
	TagState *ts = m->tags[m->tag];

	if (!ts)
		return;
	ts->cam = m->cam;
	if (ts->cam.tweening) {
		ts->cam.cur = ts->cam.to;
		if (ts->cam.follow)
			ts->cam.cur.target = ts->cam.follow->pos;
		ts->cam.tweening = false;
	}
	ts->mode = m->mode;
	ts->saved3d = m->saved3d;
	ts->saved2d = m->saved2d;
	ts->overview = m->overview;
	ts->focus_body = m->focus_body;
}

/* Makes tag `t` the one that is shown */
static bool
tag_load(Monitor *m, int t)
{
	TagState *ts = tag_ensure(m, t);

	if (!ts)
		return false;
	m->tag = t;
	m->uni = ts->uni;
	m->cam = ts->cam;
	m->mode = ts->mode;
	m->saved3d = ts->saved3d;
	m->saved2d = ts->saved2d;
	m->overview = ts->overview;
	m->focus_body = ts->focus_body;
	m->attach_probe = NULL;
	m->pan_coast = false;
	return true;
}

static void
monitor_tags_init(Monitor *m)
{
	m->tag = 0;
	if (!tag_load(m, 0))
		die("progressive: out of memory");
	m->tags[0]->seen = true;
}

static void
monitor_tags_free(Monitor *m)
{
	int t;

	for (t = 0; t < CFG_MAX_TAGS; t++) {
		if (!m->tags[t])
			continue;
		if (m->tags[t]->uni) {
			uni_free(m->tags[t]->uni);
			free(m->tags[t]->uni);
		}
		free(m->tags[t]);
		m->tags[t] = NULL;
	}
	m->uni = NULL;
}

static int
tag_window_count(Monitor *m, int t)
{
	Client *c;
	int n = 0;

	wl_list_for_each(c, &clients, link)
		if (c->mon == m && c->tag == t && !client_is_unmanaged(c) && client_surface(c) &&
				client_surface(c)->mapped)
			n++;
	return n;
}

static bool
tag_urgent(Monitor *m, int t)
{
	Client *c;

	wl_list_for_each(c, &clients, link)
		if (c->mon == m && c->tag == t && c->isurgent && !client_is_unmanaged(c))
			return true;
	return false;
}

/* The window that has the focus on tag `t`: the most recent one */
static Client *
tag_focus_client(Monitor *m, int t)
{
	Client *c;

	wl_list_for_each(c, &fstack, flink)
		if (c->mon == m && c->tag == t && !client_is_unmanaged(c) && client_surface(c) &&
				client_surface(c)->mapped)
			return c;
	return NULL;
}

static void
tags_visibility(Monitor *m)
{
	Client *c, *fs = NULL;

	wl_list_for_each(c, &clients, link) {
		bool here, leaving;

		if (c->mon != m || client_is_unmanaged(c) || !c->scene)
			continue;
		here = c->tag == m->tag;
		leaving = m->tag_anim && c->tag == m->tag_prev && !here && tag_keeps_leaving(m);
		if (c->isfloat || c->isfullscreen || !c->body) {
			/* not placed by the world: they follow the shown tag at once */
			if (here != c->enabled && client_surface(c) && client_surface(c)->mapped) {
				c->enabled = here;
				wlr_scene_node_set_enabled(&c->scene->node, here);
			}
			if (here && c->enabled && !m->tag_anim)     /* back to its place after sliding in */
				wlr_scene_node_set_position(&c->scene->node, c->geom.x, c->geom.y);
		} else if (!here && !leaving) {
			client_hide_node(c);
		}
		if (c->type == XDGShell && client_surface(c) && client_surface(c)->mapped)
			client_set_suspended(c, !here && !leaving);
		if (here && c->isfullscreen && !fs && c == tag_focus_client(m, m->tag))
			fs = c;
	}
	wlr_scene_node_set_enabled(&m->fullscreen_bg->node, fs != NULL && !m->tag_anim);
}

static void
tag_anim_end(Monitor *m)
{
	if (!m->tag_anim)
		return;
	m->tag_anim = false;
	rings_destroy_out(m);
	wlr_scene_node_set_position(&m->space_tree->node, m->m.x, m->m.y);
	wlr_scene_node_set_position(&m->out_tree->node, m->m.x, m->m.y);
	tags_visibility(m);
	wake_monitor(m);
}

/* How far the two views slide apart */
static double
tag_slide_span(Monitor *m)
{
	double W = m->m.width, H = m->m.height, base = W * cfg.tag_slide_distance;
	double rmax_old = -1e30, lmin_old = 1e30, rmax_new = -1e30, lmin_new = 1e30, need;
	Client *c;

	if (!cfg.tag_slide_fullview)        /* each tag is cut to its own screen */
		return clampd(base, 1.0, 4.0 * W);

	wl_list_for_each(c, &clients, link) {
		double sx, sy, sc, depth, x0, x1, y0, y1;
		bool old, nw;

		if (c->mon != m || client_is_unmanaged(c))
			continue;
		old = c->tag == m->tag_prev && c->tag != m->tag;
		nw = c->tag == m->tag;
		if (!old && !nw)
			continue;
		if (c->body && !c->isfullscreen) {
			if (!world_project_cam(m, old ? &m->tag_prev_cam : &m->cam, c->body->pos, &sx, &sy,
					&sc, &depth))
				continue;
			x0 = sx - c->geom.width * sc / 2.0;
			x1 = sx + c->geom.width * sc / 2.0;
			y0 = sy - c->geom.height * sc / 2.0;
			y1 = sy + c->geom.height * sc / 2.0;
		} else if (nw && (c->isfloat || c->isfullscreen)) {
			x0 = c->geom.x - m->m.x;
			x1 = x0 + c->geom.width;
			y0 = c->geom.y - m->m.y;
			y1 = y0 + c->geom.height;
		} else {
			continue;
		}
		if (x1 < 0.0 || x0 > W || y1 < 0.0 || y0 > H)
			continue;
		if (old) {
			rmax_old = MAX(rmax_old, x1);
			lmin_old = MIN(lmin_old, x0);
		} else {
			rmax_new = MAX(rmax_new, x1);
			lmin_new = MIN(lmin_new, x0);
		}
	}
	/* leaving views go left when the new tag lies after */
	need = m->tag_dir > 0 ? rmax_old - lmin_new : rmax_new - lmin_old;
	if (need > -1e20 && need < 1e20)
		base = MAX(base, need + 8.0);
	return clampd(base, 1.0, 4.0 * W);
}

static void
tag_cancel_drag(Monitor *m)
{
	if (grabc && grabc->mon == m && cursor_mode == CurMove) {
		world_drag_end(grabc, mono_ms());
		cursor_mode = CurNormal;
		grabc = NULL;
		wlr_cursor_set_xcursor(cursor, cursor_mgr, "default");
	}
	m->attach_probe = NULL;
}

/* Puts the camera of a tag that has not been shown yet onto its windows */
static void
tag_center_on_windows(Monitor *m, double now)
{
	Body *b, *f;
	CamState to;

	if (!m->uni->n)
		return;
	b = m->uni->bodies[0];
	f = follow_target(m, b);
	to = m->cam.cur;
	to.zoom = system_fit_zoom(m, f);
	to.dist = cfg.camera_distance;
	cam_follow(&m->cam, f, now, 0.0, &to);
}

/* Switches the monitor to tag `t` (0-based) */
static void
tag_view(Monitor *m, int t, double now)
{
	TagState *nt;
	const char *type = cfg.animation_type_tag;
	bool was_seen, animate, mode_changed;
	int old;
	Client *c, *f;

	if (!m || !m->wlr_output->enabled || t < 0 || t >= cfg.tags || t == m->tag)
		return;
	if (!(nt = tag_ensure(m, t)))
		return;
	tag_cancel_drag(m);
	if (m->tag_anim)
		tag_anim_end(m);
	old = m->tag;
	if (cfg.animation_duration_tag > 0 && !locked && !strcmp(type, "slide") && !cfg.tag_slide_fullview)
		rings_cut_to_screen(m, now);
	m->tag_prev_cam = m->cam;
	m->tag_prev_cam.follow = NULL;
	m->tag_prev_cam.tweening = false;
	tag_save(m);
	was_seen = nt->seen;
	mode_changed = nt->mode != m->mode;
	if (!tag_load(m, t))
		return;
	nt->seen = true;
	animate = cfg.animation_duration_tag > 0 && strcmp(type, "none") && !locked;
	m->tag_prev = old;
	m->tag_dir = t > old ? 1 : -1;
	m->tag_t0 = now;
	m->tag_anim = animate;
	/* the orbits of the old tag go with its windows */
	rings_move_out(m);
	m->rings_born_full = !animate || !strcmp(type, "slide");   /* else the orbits fade in */
	if (!animate || !tag_keeps_leaving(m))
		rings_destroy_out(m);
	if (animate && (!strcmp(type, "zoom") || !strcmp(type, "fade"))) {
		wl_list_for_each(c, &clients, link)
			if (c->mon == m && c->tag == t && c->body && !c->isfullscreen && !c->isfloat) {
				c->born_ms = now;
				c->born_tag = !strcmp(type, "fade");
			}
	}
	wl_list_for_each(c, &clients, link)
		if (c->mon == m && c->tag == t && c->body)
			c->k_dirty = true;
	if (!was_seen)
		tag_center_on_windows(m, now);
	if (animate)
		m->tag_span = tag_slide_span(m);     /* after the view of the new tag is final */
	tags_visibility(m);
	selmon = m;
	f = tag_focus_client(m, t);
	focusclient(f, 1);
	if (mode_changed)
		ipc_event_mode(m);
	ipc_event_tags(m);
	ext_workspace_update(m);
	motionnotify(0, NULL, 0, 0, 0, 0);
	wake_monitor(m);
}

/* Moves a window to tag `t` (0-based) */
static void
tag_send(Client *c, int t, double now)
{
	Monitor *m = c ? c->mon : NULL;

	if (!m || client_is_unmanaged(c) || t < 0 || t >= cfg.tags || t == c->tag)
		return;
	if (!tag_ensure(m, t))
		return;
	if (c == grabc)
		tag_cancel_drag(m);
	if (c->isfullscreen)
		setfullscreen(c, 0);
	if (c->body)
		world_detach_client(c);
	c->tag = t;
	if (!c->isfloat)
		world_attach_client(c, now);
	c->k_dirty = true;
	tags_visibility(m);
	if (m->tag_anim && c->tag != m->tag && c->tag != m->tag_prev)
		client_hide_node(c);
	focusclient(tag_focus_client(m, m->tag), 1);
	ipc_event_tags(m);
	ext_workspace_update(m);
	wake_monitor(m);
}

/* The tag count of the configuration changed */
static void
tags_apply_config(void)
{
	Monitor *m;
	Client *c;
	int t;

	wl_list_for_each(m, &mons, link) {
		if (!m->uni)
			continue;
		if (m->tag >= cfg.tags) {
			if (m->tag_anim)
				tag_anim_end(m);
			tag_view(m, cfg.tags - 1, mono_ms());
		}
		if (m->tag_anim && m->tag_prev >= cfg.tags)
			tag_anim_end(m);
	}
	wl_list_for_each(c, &clients, link) {
		if (c->tag < cfg.tags || !c->mon || client_is_unmanaged(c))
			continue;
		if (c->mon->tag_anim)
			tag_anim_end(c->mon);
		tag_send(c, cfg.tags - 1, mono_ms());
	}
	wl_list_for_each(m, &mons, link) {
		for (t = cfg.tags; t < CFG_MAX_TAGS; t++) {
			if (!m->tags[t])
				continue;
			if (m->tags[t]->uni) {
				uni_free(m->tags[t]->uni);
				free(m->tags[t]->uni);
			}
			free(m->tags[t]);
			m->tags[t] = NULL;
		}
		ext_workspace_update(m);
		ipc_event_tags(m);
	}
}

#endif
