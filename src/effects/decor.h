/* Window decorations (SceneFX) */
#ifndef PROGRESSIVE_EFFECTS_DECOR_H
#define PROGRESSIVE_EFFECTS_DECOR_H

/* A ring (frame) of the window */
static void
decor_ring(struct wlr_scene_rect *ring, int x, int y, int w, int h, int thickness,
		int radius, int inner_radius, bool enabled, int vx0, int vx1)
{
	struct clipped_region clip;
	int rx0, rx1, hx0, hx1;
	bool cut;

	if (!ring)
		return;
	if (!enabled || thickness <= 0 || w <= 0 || h <= 0) {
		wlr_scene_node_set_enabled(&ring->node, 0);
		return;
	}
	rx0 = MAX(x, vx0);
	rx1 = MIN(x + w, vx1);
	if (rx1 <= rx0) {
		wlr_scene_node_set_enabled(&ring->node, 0);
		return;
	}
	cut = rx0 != x || rx1 != x + w;
	hx0 = MAX(x + thickness, vx0);
	hx1 = MIN(x + w - thickness, vx1);
	wlr_scene_node_set_enabled(&ring->node, 1);
	wlr_scene_node_set_position(&ring->node, rx0, y);
	wlr_scene_rect_set_size(ring, rx1 - rx0, h);
	wlr_scene_rect_set_corner_radius(ring, cut ? 0 : MAX(0, radius));
	clip = (struct clipped_region){ .corners = corner_radii_all(cut ? 0 : MAX(0, inner_radius)),
		.area = { hx0 - rx0, thickness, MAX(0, hx1 - hx0), MAX(0, h - 2 * thickness) } };
	wlr_scene_rect_set_clipped_region(ring, clip);
}

static int
ring_radius(int R, int inset)
{
	return R > 0 ? MAX(0, R - inset) : 0;
}

static void
decor_init(Client *c)
{
	c->border = wlr_scene_rect_create(c->scene, 0, 0, cfg.bordercolor);
	c->borders = wlr_scene_rect_create(c->scene, 0, 0, cfg.borderscolor);
	c->bordere = wlr_scene_rect_create(c->scene, 0, 0, cfg.borderecolor);
	c->shadow = wlr_scene_shadow_create(c->scene, 0, 0, cfg.scenefx_corner_radius,
			cfg.scenefx_shadow_blur_sigma, cfg.scenefx_shadow_color);
	wlr_scene_node_lower_to_bottom(&c->shadow->node);
	wlr_scene_node_set_enabled(&c->shadow->node, cfg.scenefx_shadow);
	if (cfg.blur) {
		c->blur = wlr_scene_blur_create(c->scene, 0, 0);
		wlr_scene_node_place_below(&c->blur->node, &c->scene_surface->node);
	}
}

static void
decor_destroy(Client *c)
{
	struct wlr_scene_node *nodes[5] = { c->border ? &c->border->node : NULL,
		c->borders ? &c->borders->node : NULL, c->bordere ? &c->bordere->node : NULL,
		c->shadow ? &c->shadow->node : NULL, c->blur ? &c->blur->node : NULL };
	int i;

	for (i = 0; i < 5; i++)
		if (nodes[i])
			wlr_scene_node_destroy(nodes[i]);
	c->border = c->borders = c->bordere = NULL;
	c->shadow = NULL;
	c->blur = NULL;
}

static const float *
decor_pick(int state, const float *normal, const float *focus, const float *urgent)
{
	return state == BorderUrgent ? urgent : (state == BorderFocus ? focus : normal);
}

static bool
is_star(Client *c)
{
	return c->body && c->body->kind == BODY_STAR && uni_child_count(client_uni(c), c->body) > 0;
}

static void
rgba_scale(float out[4], const float *in, float a)
{
	out[0] = in[0] * a;
	out[1] = in[1] * a;
	out[2] = in[2] * a;
	out[3] = in[3] * a;
}

/* Colours of the borders and the shadow */
static void
decor_colors(Client *c)
{
	int s = c->focus_state;
	float a = 1.0f - c->decor_dim, col[4];
	const float *shadow;

	if (!c->border)
		return;
	rgba_scale(col, decor_pick(s, cfg.bordercolor, cfg.focuscolor, cfg.urgentcolor), a);
	wlr_scene_rect_set_color(c->border, col);
	rgba_scale(col, decor_pick(s, cfg.borderscolor, cfg.borders_focuscolor, cfg.borders_urgentcolor), a);
	wlr_scene_rect_set_color(c->borders, col);
	rgba_scale(col, decor_pick(s, cfg.borderecolor, cfg.bordere_focuscolor, cfg.bordere_urgentcolor), a);
	wlr_scene_rect_set_color(c->bordere, col);
	shadow = s == BorderFocus ? cfg.scenefx_shadow_color_focus : cfg.scenefx_shadow_color;
	if (cfg.star_glow && is_star(c))
		shadow = cfg.star_glow_color;
	if (c->shadow) {
		rgba_scale(col, shadow, a);
		wlr_scene_shadow_set_color(c->shadow, col);
	}
}

/* The opacity (0..1) the tag animation gives a leaving window */
static void
decor_set_alpha(Client *c, float a)
{
	float dim = 1.0f - (a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a));

	if (fabsf(dim - c->decor_dim) < 0.004f && !(dim == 0.0f && c->decor_dim != 0.0f))
		return;
	c->decor_dim = dim;
	decor_colors(c);
	if (c->blur)
		wlr_scene_blur_set_alpha(c->blur, 1.0f - dim);
}

/* Thickness in pixels of a border line of `base` pixels drawn at scale k */
static int
ring_thickness(double base, double k)
{
	int th = (int)lround(base * k), lo = k < 0.8 ? 2 : 1;

	return th < lo ? lo : th;
}

static unsigned long long
decor_sig(const Client *c, double k)
{
	int bw = (int)c->bw;
	int cr = c->isfullscreen ? 0 : cfg.scenefx_corner_radius;
	int v[15];
	unsigned long long h = 1469598103934665603ull;
	int i;

	v[0] = MAX(1, (int)lround(c->geom.width * k));
	v[1] = MAX(1, (int)lround(c->geom.height * k));
	v[2] = cr > 0 ? (int)lround((cr + bw) * k) : 0;
	v[3] = (int)lround(bw * k);
	v[4] = (int)lround(cfg.borderspx * k);
	v[5] = (int)lround(cfg.borderspx_offset * k);
	v[6] = (int)lround(cfg.borderepx * k);
	v[7] = (int)lround((bw - cfg.borderepx - cfg.borderepx_negative_offset) * k);
	v[8] = (int)lround(cfg.scenefx_shadow_blur_sigma * k);
	v[9] = (int)lround(cfg.scenefx_shadow_blur_sigma_focus * k);
	v[10] = (int)lround(cfg.star_glow_sigma * k);
	v[11] = (int)lround(bw * k);
	v[12] = k < 0.8;                  /* zoomed out: borders keep two pixels */
	v[13] = c->cut_l;                 /* the part cut off by a tag slide */
	v[14] = c->cut_r;
	for (i = 0; i < 15; i++)
		h = (h ^ (unsigned long long)(unsigned int)v[i]) * 1099511628211ull;
	return h;
}

/* Lays out everything attached to the window for the visual scale k */
static void
decor_apply(Client *c, double k)
{
	int W = c->geom.width, H = c->geom.height;
	int vw = MAX(1, (int)lround(W * k)), vh = MAX(1, (int)lround(H * k));
	int bw = (int)c->bw;
	int cr = c->isfullscreen ? 0 : cfg.scenefx_corner_radius;
	int R = cr > 0 ? (int)lround((cr + bw) * k) : 0;
	bool draw_s = border_type == BrdStart || border_type == BrdStartEnd;
	bool draw_e = border_type == BrdEnd || border_type == BrdStartEnd;
	bool hidden = c->isfullscreen;
	int th, sigma;
	int bx0 = MAX(0, c->cut_l), bx1 = vw - MAX(0, c->cut_r);   /* the visible part of the window */
	/* limits for the rings */
	int rlo = c->cut_l > 0 ? c->cut_l : -(1 << 20), rhi = c->cut_r > 0 ? vw - c->cut_r : (1 << 20);
	bool cut = c->cut_l > 0 || c->cut_r > 0;

	if (!c->scene_surface)
		return;
	wlr_scene_node_set_position(&c->scene_surface->node, (int)lround(bw * k), (int)lround(bw * k));

	th = bw > 0 ? ring_thickness(bw, k) : 0;
	decor_ring(c->border, 0, 0, vw, vh, th, R, MAX(0, R - th), bw > 0 && !hidden, rlo, rhi);

	{
		int th_s = ring_thickness(cfg.borderspx, k), th_e = ring_thickness(cfg.borderepx, k);
		int ins_s = (int)lround(cfg.borderspx_offset * k);
		int ins_e = (int)lround((bw - cfg.borderepx - cfg.borderepx_negative_offset) * k);

		if (draw_s && draw_e && cfg.borderspx > 0 && cfg.borderepx > 0 &&
				cfg.borderspx_offset >= bw - cfg.borderepx_negative_offset &&
				ins_s < ins_e + th_e)
			ins_s = ins_e + th_e;

		decor_ring(c->borders, ins_s, ins_s, vw - 2 * ins_s, vh - 2 * ins_s, th_s,
				ring_radius(R, ins_s), ring_radius(R, ins_s) - th_s,
				draw_s && cfg.borderspx > 0 && !hidden, rlo, rhi);
		decor_ring(c->bordere, ins_e, ins_e, vw - 2 * ins_e, vh - 2 * ins_e, th_e,
				ring_radius(R, ins_e), ring_radius(R, ins_e) - th_e,
				draw_e && cfg.borderepx > 0 && !hidden, rlo, rhi);
	}

	if (c->shadow) {
		bool star = cfg.star_glow && is_star(c);
		bool on = (cfg.scenefx_shadow || star) && !hidden;
		sigma = c->focus_state == BorderFocus ? cfg.scenefx_shadow_blur_sigma_focus
			: cfg.scenefx_shadow_blur_sigma;
		if (star)
			sigma = cfg.star_glow_sigma;
		sigma = MAX(0, (int)lround(sigma * k));
		wlr_scene_node_set_enabled(&c->shadow->node, on);
		if (on) {
			/* a window that is cut by a tag slide has no shadow beyond the cut */
			int left = c->cut_l > 0 ? bx0 : -sigma, right = c->cut_r > 0 ? bx1 : vw + sigma;

			wlr_scene_shadow_set_blur_sigma(c->shadow, sigma);
			wlr_scene_node_set_position(&c->shadow->node, left, -sigma);
			wlr_scene_shadow_set_size(c->shadow, MAX(1, right - left), vh + sigma * 2);
			wlr_scene_shadow_set_corner_radius(c->shadow, cut ? 0 : R);
			wlr_scene_shadow_set_clipped_region(c->shadow, (struct clipped_region){
				.corners = corner_radii_all(cut ? 0 : R),
				.area = { bx0 - left, sigma, MAX(0, bx1 - bx0), vh } });
		}
	}
	if (c->blur) {
		wlr_scene_node_set_enabled(&c->blur->node, cfg.blur && !hidden);
		wlr_scene_node_set_position(&c->blur->node, bx0, 0);
		wlr_scene_blur_set_size(c->blur, MAX(1, bx1 - bx0), vh);
		wlr_scene_blur_set_corner_radius(c->blur, cut ? 0 : R);
		wlr_scene_blur_set_should_only_blur_bottom_layer(c->blur, !cfg.blur_xray);
		wlr_scene_blur_set_strength(c->blur, 1.0f);
		wlr_scene_blur_set_alpha(c->blur, 1.0f - c->decor_dim);
		wlr_scene_blur_set_clipped_region(c->blur, (struct clipped_region){
			.corners = corner_radii_all(cut ? 0 : R), .area = { 0, 0, MAX(1, bx1 - bx0), vh } });
	}
	c->dsig = decor_sig(c, k);
}

static void
buffer_set_opacity_iter(struct wlr_scene_buffer *buffer, int sx, int sy, void *data)
{
	struct wlr_scene_surface *ss = wlr_scene_surface_try_from_buffer(buffer);

	(void)sx; (void)sy;
	if (ss)
		wlr_scene_buffer_set_opacity(buffer, *(float *)data);
}

static void
client_set_opacity(Client *c, float opacity)
{
	if (!c->scene_surface || fabsf(opacity - c->opacity_applied) < 0.004f)
		return;
	c->opacity_applied = opacity;
	wlr_scene_node_for_each_buffer(&c->scene_surface->node, buffer_set_opacity_iter, &opacity);
}

#endif
