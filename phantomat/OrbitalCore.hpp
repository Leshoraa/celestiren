#pragma once

#include <cmath>
#include <cstddef>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

namespace ProgressiveCore {

struct V3 {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline V3 v3(double x, double y, double z) { return V3{x, y, z}; }
inline V3 v3_add(V3 a, V3 b) { return V3{a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 v3_sub(V3 a, V3 b) { return V3{a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 v3_scale(V3 a, double s) { return V3{a.x * s, a.y * s, a.z * s}; }
inline double v3_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 v3_cross(V3 a, V3 b) {
    return V3{a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double v3_len(V3 a) { return std::sqrt(v3_dot(a, a)); }
inline V3 v3_norm_or(V3 a, V3 fallback) {
    const double l = v3_len(a);
    return l > 1e-9 ? v3_scale(a, 1.0 / l) : fallback;
}
inline V3 v3_lerp(V3 a, V3 b, double t) {
    return V3{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

inline double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}
inline double lerpd(double a, double b, double t) { return a + (b - a) * t; }

inline double wrap_pi(double a) {
    a = std::fmod(a + M_PI, 2.0 * M_PI);
    if (a < 0.0)
        a += 2.0 * M_PI;
    return a - M_PI;
}

inline double approach_factor(double rate, double dt) {
    return 1.0 - std::exp(-rate * dt);
}

struct Curve {
    double x1 = 0.46;
    double y1 = 1.0;
    double x2 = 0.29;
    double y2 = 0.99;
};

inline Curve curve_make(double x1, double y1, double x2, double y2) {
    return Curve{x1, y1, x2, y2};
}

inline double bez_axis(double a, double b, double t) {
    const double u = 1.0 - t;
    return 3.0 * u * u * t * a + 3.0 * u * t * t * b + t * t * t;
}

inline double curve_eval(const Curve* c, double x) {
    double lo = 0.0, hi = 1.0, t = x;
    if (x <= 0.0)
        return 0.0;
    if (x >= 1.0)
        return 1.0;
    for (int i = 0; i < 6; i++) {
        const double u  = 1.0 - t;
        const double cx = bez_axis(c->x1, c->x2, t) - x;
        const double dx = 3.0 * u * u * c->x1 + 6.0 * u * t * (c->x2 - c->x1) + 3.0 * t * t * (1.0 - c->x2);
        if (std::fabs(cx) < 1e-6)
            return bez_axis(c->y1, c->y2, t);
        if (std::fabs(dx) < 1e-6)
            break;
        t -= cx / dx;
        if (t < 0.0 || t > 1.0)
            break;
    }
    t = x;
    for (int i = 0; i < 40; i++) {
        const double cx = bez_axis(c->x1, c->x2, t);
        if (std::fabs(cx - x) < 1e-6)
            break;
        if (cx < x)
            lo = t;
        else
            hi = t;
        t = 0.5 * (lo + hi);
    }
    return bez_axis(c->y1, c->y2, t);
}

enum BodyKind {
    BODY_PLANET = 0,
    BODY_STAR   = 1,
};

struct OrbitParams {
    double orbit_gap;
    double orbit_speed;
    double star_kepler;
    double inclination;
    double settle_rate;
    double mass_scale;
    double collision_scale;
    double drag;
    double stop_speed;
    double restitution;
    double max_speed;
    double collision_min_speed;
    double scatter;
    double scatter_min;
    double fling_gain;
};

struct Body {
    int      id;
    void*    user;
    BodyKind kind;
    Body*    parent;

    double   w, h;
    double   r;
    double   hx, hz;
    double   mass;
    double   sys_mass;

    V3       pos, vel;

    double   angle, off, off_target;
    double   ring_r, ring_target;
    double   omega, omega_cur;
    double   ext;

    int      order;
    int      depth;

    bool     dragging;
    V3       drag_pos;
    bool     has_settle;
    V3       settle_pos;
    double   settle_age;
    double   immune_until;
    double   birth;
    int      swap_partner;

    bool     probing;
    int      adopted_from;
    int      adopt_parent;
    int      capture_id;
    double   capture_at;
    int      probe_skip;
};

struct Impact {
    Body*  a;
    Body*  b;
    int    a_id, b_id;
    V3     point, normal;
    double speed;
    double time;
    int    freed;
};

constexpr int UNI_MAX_EVENTS = 64;
constexpr int UNI_MAX_COOL   = 128;

struct Universe {
    Body**      bodies;
    int         n, cap;
    int*        by_depth;
    int         by_depth_cap;
    OrbitParams p;
    double      time;
    double      accum;
    int         next_id, next_order;
    bool        layout_dirty;
    int         max_depth;
    Impact      events[UNI_MAX_EVENTS];
    int         nevents;
    struct {
        int    a, b;
        double until;
    } cool[UNI_MAX_COOL];
    int ncool;
};

void   orbit_params_default(OrbitParams* p);

void   uni_init(Universe* u, const OrbitParams* p);
void   uni_free(Universe* u);
void   uni_set_params(Universe* u, const OrbitParams* p);

Body*  uni_add(Universe* u, void* user, double w, double h, Body* parent, V3 pos);
void   uni_remove(Universe* u, Body* b);
void   uni_set_size(Universe* u, Body* b, double w, double h);
void   uni_detach(Universe* u, Body* b);
bool   uni_attach(Universe* u, Body* child, Body* parent);
int    uni_disband(Universe* u, Body* b);
void   uni_set_kind(Universe* u, Body* b, BodyKind kind);
Body*  uni_planetary_target(const Universe* u, const Body* f);
Body*  uni_find(const Universe* u, int id);
Body*  uni_attach_probe(const Universe* u, Body* d);
int    uni_pull_probe(const Universe* u, const Body* d, Body** out, int max);
bool   uni_attach_group(Universe* u, Body* d, Body* p, double speed);
Body*  uni_stack_target(const Universe* u, const Body* f, int dir);
bool   uni_swap_with_parent(Universe* u, Body* c);

void   uni_layout(Universe* u);
void   uni_step(Universe* u, double dt);

int    uni_children(const Universe* u, const Body* p, Body** out, int max);
int    uni_child_count(const Universe* u, const Body* p);
bool   uni_is_ancestor(const Body* ancestor, const Body* b);
Body*  uni_root_of(Body* b);
bool   uni_contains(const Universe* u, const Body* b);

V3     uni_find_free_spot(const Universe* u, V3 near, double radius);
V3     uni_find_free_rect_spot(const Universe* u, V3 near, double w, double h);

bool   uni_pop_event(Universe* u, Impact* out);

double body_radius(double w, double h, double scale);
double body_mass(double w, double h, double scale);

struct CamState {
    V3     target;
    double dist;
    double yaw;
    double pitch;
    double zoom;
};

struct Camera {
    CamState cur, from, to;
    bool     tweening;
    double   t0, dur;
    Curve    curve;
    Body*    follow;
};

inline void cam_init(Camera* c) {
    c->cur.target = v3(0, 0, 0);
    c->cur.dist   = 1000.0;
    c->cur.yaw    = 0.0;
    c->cur.pitch  = M_PI / 2.0;
    c->cur.zoom   = 1.0;
    c->from = c->to = c->cur;
    c->tweening     = false;
    c->t0 = c->dur = 0.0;
    c->curve       = curve_make(0.46, 1.0, 0.29, 0.99);
    c->follow      = nullptr;
}

inline void cam_basis(const Camera* c, V3* eye, V3* r, V3* u, V3* f) {
    const double cp    = std::cos(c->cur.pitch);
    const double sp    = std::sin(c->cur.pitch);
    const double sy    = std::sin(c->cur.yaw);
    const double cy    = std::cos(c->cur.yaw);
    const V3     h     = v3(sy, 0, cy);
    const V3     fwd   = v3_scale(v3_add(v3_scale(h, cp), v3(0, sp, 0)), -1.0);
    const V3     right = v3(cy, 0, -sy);

    *eye = v3_sub(c->cur.target, v3_scale(fwd, c->cur.dist));
    *r   = right;
    *f   = fwd;
    *u   = v3_cross(right, fwd);
}

inline bool cam_project_basis(const Camera* c, V3 eye, V3 r, V3 u, V3 f, V3 p, double cx, double cy, double* sx, double* sy, double* scale, double* depth) {
    const V3     v  = v3_sub(p, eye);
    const double xc = v3_dot(v, r);
    const double yc = v3_dot(v, u);
    const double zc = v3_dot(v, f);
    if (depth)
        *depth = zc;
    if (zc < c->cur.dist * 0.03 + 1.0)
        return false;
    const double focal = c->cur.zoom * c->cur.dist;
    const double s     = focal / zc;
    if (scale)
        *scale = s;
    if (sx)
        *sx = cx + xc * s;
    if (sy)
        *sy = cy - yc * s;
    return true;
}

inline bool cam_project(const Camera* c, V3 p, double cx, double cy, double* sx, double* sy, double* scale, double* depth) {
    V3 eye, r, u, f;
    cam_basis(c, &eye, &r, &u, &f);
    return cam_project_basis(c, eye, r, u, f, p, cx, cy, sx, sy, scale, depth);
}

inline bool cam_unproject(const Camera* c, double sx, double sy, double cx, double cy, double plane_y, V3* out) {
    V3 eye, r, u, f;
    cam_basis(c, &eye, &r, &u, &f);
    const double focal = c->cur.zoom * c->cur.dist;
    const double a     = (sx - cx) / focal;
    const double b     = -(sy - cy) / focal;
    const V3     d     = v3_add(f, v3_add(v3_scale(r, a), v3_scale(u, b)));
    if (std::fabs(d.y) < 1e-9)
        return false;
    const double t = (plane_y - eye.y) / d.y;
    if (t <= 0.0)
        return false;
    *out = v3_add(eye, v3_scale(d, t));
    return true;
}

inline double cam_zoom_lerp(double a, double b, double t) {
    if (a <= 0.0 || b <= 0.0)
        return lerpd(a, b, t);
    return std::exp(lerpd(std::log(a), std::log(b), t));
}

inline void cam_begin(Camera* c, const CamState* to, Body* follow, double now, double dur) {
    c->from     = c->cur;
    c->to       = *to;
    c->to.yaw   = c->from.yaw + wrap_pi(to->yaw - c->from.yaw);
    c->follow   = follow;
    if (dur <= 0.0) {
        c->cur = c->to;
        if (follow)
            c->cur.target = follow->pos;
        c->tweening = false;
        return;
    }
    c->t0       = now;
    c->dur      = dur;
    c->tweening = true;
}

inline void cam_goto(Camera* c, const CamState* to, double now, double dur) {
    cam_begin(c, to, nullptr, now, dur);
}

inline void cam_follow(Camera* c, Body* b, double now, double dur, const CamState* to) {
    cam_begin(c, to, b, now, dur);
}

inline void cam_release(Camera* c) {
    c->follow   = nullptr;
    c->tweening = false;
    c->to       = c->cur;
}

inline void cam_update(Camera* c, double now) {
    if (c->tweening) {
        double p = c->dur > 0.0 ? (now - c->t0) / c->dur : 1.0;
        if (p >= 1.0) {
            c->cur      = c->to;
            c->tweening = false;
            if (c->follow)
                c->cur.target = c->follow->pos;
            return;
        }
        if (p < 0.0)
            p = 0.0;
        const double e = curve_eval(&c->curve, p);
        c->cur.dist    = lerpd(c->from.dist, c->to.dist, e);
        c->cur.yaw     = lerpd(c->from.yaw, c->to.yaw, e);
        c->cur.pitch   = lerpd(c->from.pitch, c->to.pitch, e);
        c->cur.zoom    = cam_zoom_lerp(c->from.zoom, c->to.zoom, e);
        c->cur.target  = v3_lerp(c->from.target, c->follow ? c->follow->pos : c->to.target, e);
        return;
    }
    if (c->follow)
        c->cur.target = c->follow->pos;
}

inline bool cam_moving(const Camera* c) {
    return c->tweening;
}

} // namespace ProgressiveCore
