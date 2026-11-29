/* Orbital camera */
#ifndef PROGRESSIVE_CORE_CAMERA_H
#define PROGRESSIVE_CORE_CAMERA_H

#include <math.h>
#include <stdbool.h>
#include "vec.h"
#include "orbit.h"

typedef struct CamState {
	V3 target;      /* point the camera looks at */
	double dist;    /* distance from the target to the eye */
	double yaw;     /* radians around the vertical axis */
	double pitch;   /* radians above the horizon */
	double zoom;
} CamState;

typedef struct Camera {
	CamState cur, from, to;
	bool tweening;
	double t0, dur;          /* milliseconds */
	Curve curve;
	Body *follow;            /* when set the target tracks this body */
} Camera;

static inline void
cam_init(Camera *c)
{
	c->cur.target = v3(0, 0, 0);
	c->cur.dist = 1000.0;
	c->cur.yaw = 0.0;
	c->cur.pitch = M_PI / 2.0;
	c->cur.zoom = 1.0;
	c->from = c->to = c->cur;
	c->tweening = false;
	c->t0 = c->dur = 0.0;
	c->curve = curve_make(0.46, 1.0, 0.29, 0.99);
	c->follow = NULL;
}

/* Eye position and orthonormal basis (right, up, forward) */
static inline void
cam_basis(const Camera *c, V3 *eye, V3 *r, V3 *u, V3 *f)
{
	double cp = cos(c->cur.pitch), sp = sin(c->cur.pitch);
	double sy = sin(c->cur.yaw), cy = cos(c->cur.yaw);
	V3 h = v3(sy, 0, cy);
	V3 fwd = v3_scale(v3_add(v3_scale(h, cp), v3(0, sp, 0)), -1.0);
	V3 right = v3(cy, 0, -sy);

	*eye = v3_sub(c->cur.target, v3_scale(fwd, c->cur.dist));
	*r = right;
	*f = fwd;
	*u = v3_cross(right, fwd);
}

/* Projects a world point */
static inline bool
cam_project(const Camera *c, V3 p, double cx, double cy, double *sx, double *sy,
		double *scale, double *depth)
{
	V3 eye, r, u, f, v;
	double xc, yc, zc, focal, s;

	cam_basis(c, &eye, &r, &u, &f);
	v = v3_sub(p, eye);
	xc = v3_dot(v, r);
	yc = v3_dot(v, u);
	zc = v3_dot(v, f);
	if (depth)
		*depth = zc;
	if (zc < c->cur.dist * 0.03 + 1.0)
		return false;
	focal = c->cur.zoom * c->cur.dist;
	s = focal / zc;
	if (scale)
		*scale = s;
	if (sx)
		*sx = cx + xc * s;
	if (sy)
		*sy = cy - yc * s;
	return true;
}

static inline bool
cam_unproject(const Camera *c, double sx, double sy, double cx, double cy,
		double plane_y, V3 *out)
{
	V3 eye, r, u, f, d;
	double focal = c->cur.zoom * c->cur.dist, a, b, t;

	cam_basis(c, &eye, &r, &u, &f);
	a = (sx - cx) / focal;
	b = -(sy - cy) / focal;
	d = v3_add(f, v3_add(v3_scale(r, a), v3_scale(u, b)));
	if (fabs(d.y) < 1e-9)
		return false;
	t = (plane_y - eye.y) / d.y;
	if (t <= 0.0)
		return false;
	*out = v3_add(eye, v3_scale(d, t));
	return true;
}

static inline double
cam_zoom_lerp(double a, double b, double t)
{
	if (a <= 0.0 || b <= 0.0)
		return lerpd(a, b, t);
	return exp(lerpd(log(a), log(b), t));
}

/* Starts a tween towards `to` */
static inline void
cam_begin(Camera *c, const CamState *to, Body *follow, double now, double dur)
{
	c->from = c->cur;
	c->to = *to;
	c->to.yaw = c->from.yaw + wrap_pi(to->yaw - c->from.yaw);
	c->follow = follow;
	if (dur <= 0.0) {
		c->cur = c->to;
		if (follow)
			c->cur.target = follow->pos;
		c->tweening = false;
		return;
	}
	c->t0 = now;
	c->dur = dur;
	c->tweening = true;
}

static inline void
cam_goto(Camera *c, const CamState *to, double now, double dur)
{
	cam_begin(c, to, NULL, now, dur);
}

static inline void
cam_follow(Camera *c, Body *b, double now, double dur, const CamState *to)
{
	cam_begin(c, to, b, now, dur);
}

/* Stops following and tweening (used when the user takes manual control) */
static inline void
cam_release(Camera *c)
{
	c->follow = NULL;
	c->tweening = false;
	c->to = c->cur;
}

static inline void
cam_update(Camera *c, double now)
{
	if (c->tweening) {
		double p = c->dur > 0.0 ? (now - c->t0) / c->dur : 1.0;
		double e;

		if (p >= 1.0) {
			c->cur = c->to;
			c->tweening = false;
			if (c->follow)
				c->cur.target = c->follow->pos;
			return;
		}
		if (p < 0.0)
			p = 0.0;
		e = curve_eval(&c->curve, p);
		c->cur.dist = lerpd(c->from.dist, c->to.dist, e);
		c->cur.yaw = lerpd(c->from.yaw, c->to.yaw, e);
		c->cur.pitch = lerpd(c->from.pitch, c->to.pitch, e);
		c->cur.zoom = cam_zoom_lerp(c->from.zoom, c->to.zoom, e);
		c->cur.target = v3_lerp(c->from.target,
			c->follow ? c->follow->pos : c->to.target, e);
		return;
	}
	if (c->follow)
		c->cur.target = c->follow->pos;
}

static inline bool
cam_moving(const Camera *c)
{
	return c->tweening;
}

#endif
