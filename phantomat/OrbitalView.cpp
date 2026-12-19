#include "scrollOverview.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_set>

#define private public
#define protected public
#include <hyprland/src/Compositor.hpp>
#include <hyprland/src/desktop/state/FocusState.hpp>
#include <hyprland/src/desktop/state/WindowState.hpp>
#include <hyprland/src/desktop/view/Group.hpp>
#include <hyprland/src/desktop/view/window/Window.hpp>
#include <hyprland/src/desktop/view/window/WindowGroupMembership.hpp>
#include <hyprland/src/managers/SeatManager.hpp>
#include <hyprland/src/managers/fullscreen/FullscreenController.hpp>
#include <hyprland/src/managers/input/InputManager.hpp>
#include <hyprland/src/render/Renderer.hpp>
#include <hyprland/src/render/pass/BorderPassElement.hpp>
#include <hyprland/src/render/pass/TexPassElement.hpp>
#include <hyprland/src/workspace/HLWorkspace.hpp>
#undef protected
#undef private

#include "Hud.hpp"
#include "OverviewRender.hpp"
#include "Window.hpp"

namespace {

constexpr double ORBITAL_CAMERA_DIST = 5500.0;

bool orbitalBoxIntersectsMonitor(const CBox& box, PHLMONITOR monitor) {
    if (!monitor || box.width <= 0 || box.height <= 0)
        return false;

    const auto renderSize = monitor->m_size * monitor->m_scale;
    return box.x < renderSize.x && box.x + box.width > 0 && box.y < renderSize.y && box.y + box.height > 0;
}

double steadyNowMs() {
    return std::chrono::duration<double, std::milli>(Time::steadyNow().time_since_epoch()).count();
}

PHLWINDOW resolveOverviewWindow(const PHLWINDOW& window) {
    if (!window)
        return nullptr;
    if (window->grouping().group())
        return window->grouping().group()->current();
    return window;
}

bool isOrbitalCandidateWindow(const PHLWINDOW& window, PHLMONITOR monitor, bool groupByWorkspace) {
    const auto w = resolveOverviewWindow(window);
    if (!validMapped(w) || w->isHidden())
        return false;
    if ((w->m_state & Desktop::View::WINDOW_STATE_PINNED) && w->isFloating())
        return false;
    if (monitor && w->m_monitor != monitor)
        return false;
    if (!w->m_workspace)
        return false;
    const bool isSpecial = w->m_workspace->type() == Workspace::eWorkspaceType::SPECIAL;
    if (groupByWorkspace) {
        if (!monitor || w->m_workspace != monitor->m_activeWorkspace)
            return false;
    } else if (isSpecial && (!monitor || monitor->m_activeSpecialWorkspace != w->m_workspace)) {
        return false;
    }
    return true;
}

std::optional<CHyprColor> parseHexColor(std::string value) {
    value.erase(std::remove_if(value.begin(), value.end(), [](char c) { return c == '#' || c == ' ' || c == '\t'; }), value.end());
    if (value.starts_with("0x") || value.starts_with("0X"))
        value = value.substr(2);
    if (value.size() != 6 && value.size() != 8)
        return std::nullopt;
    try {
        const auto part = [&](size_t i) { return std::stoi(value.substr(i, 2), nullptr, 16) / 255.F; };
        return CHyprColor{part(0), part(2), part(4), value.size() == 8 ? part(6) : 1.F};
    } catch (...) {
        return std::nullopt;
    }
}

CHyprColor resolveOrbitalRingColor() {
    const auto cfgColor = ScrollOverview::Config::getOrbitalColor();
    if (!cfgColor.empty() && cfgColor != "auto") {
        if (const auto parsed = parseHexColor(cfgColor))
            return *parsed;
    }
    auto& ref = ScrollOverview::Config::valueRef<Config::IComplexConfigValue>("general:col.active_border");
    if (ref.good()) {
        if (const auto* grad = dc<Config::CGradientValueData*>(ref.ptr()); grad && !grad->m_colors.empty())
            return grad->m_colors.front();
    }
    return CHyprColor{0.62F, 0.72F, 0.92F, 1.F};
}

} // namespace

bool CScrollOverview::isOrbitalLayout() const {
    return layout == ScrollOverview::Config::ELayout::ORBITAL;
}

void CScrollOverview::initOrbitalUniverse() {
    if (orbitalUniInit)
        return;

    ProgressiveCore::OrbitParams params;
    ProgressiveCore::orbit_params_default(&params);
    ProgressiveCore::uni_init(&orbitalUni, &params);
    ProgressiveCore::cam_init(&orbitalCam);
    orbitalCam.cur.dist = ORBITAL_CAMERA_DIST;
    orbitalCam.to.dist  = ORBITAL_CAMERA_DIST;
    orbital3DMode       = ScrollOverview::Config::getOrbitalMode3D();
    orbitalUniInit      = true;
    orbitalNeedsInitialFit = true;
    lastOrbitalTick     = Time::steadyNow();
    syncOrbitalParams();
}

void CScrollOverview::freeOrbitalUniverse() {
    if (!orbitalUniInit)
        return;
    ProgressiveCore::uni_free(&orbitalUni);
    orbitalUniInit = false;
    orbitalBodies.clear();
    orbitalBodyWindows.clear();
    orbitalRingAlphas.clear();
    orbitalShockwaves.clear();
    orbitalDragBody             = nullptr;
    orbitalPanning              = false;
    orbitalLastDetachedId       = 0;
    orbitalLastDisbandHubId     = 0;
    orbitalLastDisbandedIds.clear();
    orbitalUserPanned           = false;
    orbitalPanIgnoreTinyUntilMs = 0.0;
    orbitalBackdropRefZoom      = 1.0;
    orbitalBackdropCursor       = {};
    orbitalBackdropCursorInit   = false;
    orbitalFrameArmed           = false;
    if (orbitalFrameTimer) {
        wl_event_source_remove(orbitalFrameTimer);
        orbitalFrameTimer = nullptr;
    }
}

void CScrollOverview::syncOrbitalParams() {
    if (!orbitalUniInit)
        return;

    ProgressiveCore::OrbitParams params = orbitalUni.p;
    params.orbit_gap                    = ScrollOverview::Config::getOrbitalGap();
    params.orbit_speed                  = ScrollOverview::Config::getOrbitalSpeed();
    params.star_kepler                  = ScrollOverview::Config::getOrbitalStarKepler();
    params.inclination                  = ScrollOverview::Config::getOrbitalInclination();
    params.settle_rate                  = ScrollOverview::Config::getOrbitalSettleRate();
    const auto eq = [](double a, double b) { return std::fabs(a - b) < 1e-9; };
    if (!eq(params.orbit_gap, orbitalUni.p.orbit_gap) || !eq(params.orbit_speed, orbitalUni.p.orbit_speed) ||
        !eq(params.star_kepler, orbitalUni.p.star_kepler) || !eq(params.inclination, orbitalUni.p.inclination) ||
        !eq(params.settle_rate, orbitalUni.p.settle_rate))
        ProgressiveCore::uni_set_params(&orbitalUni, &params);
}

double CScrollOverview::orbitalSystemFitZoom(PHLMONITOR monitor, const ProgressiveCore::Body* b) const {
    if (!monitor || !b)
        return 1.0;

    const double reach = std::max(b->ext, b->r);
    const double side  = std::min(monitor->m_size.x, monitor->m_size.y);
    const double ratio = ScrollOverview::Config::getOrbitalFocusFitRatio();
    double       z     = ratio * side / (2.0 * (reach + 44.0));
    if (orbital3DMode)
        z *= 0.84;
    if (z > 0.85 && ProgressiveCore::uni_child_count(&orbitalUni, b) == 0)
        z = 1.0;
    return ProgressiveCore::clampd(z, ScrollOverview::Config::getCanvasMinZoom(), ScrollOverview::Config::getCanvasMaxZoom());
}

void CScrollOverview::flyOrbitalCameraTo(PHLMONITOR monitor, ProgressiveCore::Body* b, bool refit, double durMs) {
    if (!orbitalUniInit || !b || !ProgressiveCore::uni_contains(&orbitalUni, b))
        return;

    auto* target = (!b->parent || ProgressiveCore::uni_child_count(&orbitalUni, b) > 0) ? b : b->parent;
    auto  to     = orbitalCam.tweening ? orbitalCam.to : orbitalCam.cur;
    to.dist      = std::max(ORBITAL_CAMERA_DIST, target->ext * 2.8);
    if (refit)
        to.zoom = orbitalSystemFitZoom(monitor, target);
    if (orbital3DMode) {
        to.pitch = ScrollOverview::Config::getOrbitalPitch() * M_PI / 180.0;
        to.yaw   = ScrollOverview::Config::getOrbitalYaw() * M_PI / 180.0;
    } else {
        to.pitch = M_PI / 2.0;
        to.yaw   = 0.0;
    }

    const double duration = durMs >= 0.0 ? durMs : std::clamp(1100.0 / std::max(1.0F, ScrollOverview::Config::getAnimationSpeed()) * 3.0, 220.0, 750.0);
    orbitalUserPanned           = false;
    orbitalPanIgnoreTinyUntilMs = steadyNowMs() + 180.0;
    orbitalZoomSmoothing        = false;
    orbitalZoomHasAnchor        = false;
    orbitalZoomGoal             = to.zoom;
    ProgressiveCore::cam_follow(&orbitalCam, target, steadyNowMs(), duration, &to);
    damage();
}

void CScrollOverview::fitAllOrbitalBodies(PHLMONITOR monitor, double durMs) {
    if (!orbitalUniInit || !monitor || orbitalUni.n == 0)
        return;

    double minX = std::numeric_limits<double>::max();
    double maxX = std::numeric_limits<double>::lowest();
    double minZ = std::numeric_limits<double>::max();
    double maxZ = std::numeric_limits<double>::lowest();
    double maxExt = 0.0;

    for (int i = 0; i < orbitalUni.n; ++i) {
        const auto* b = orbitalUni.bodies[i];
        if (!b || b->parent)
            continue;
        const auto   est = ProgressiveCore::v3_add(b->pos, ProgressiveCore::v3_scale(b->vel, 0.38));
        const double mx  = std::max(b->ext, b->w * 0.55);
        const double mz  = std::max(b->ext, b->h * 0.55);
        minX   = std::min(minX, est.x - mx);
        maxX   = std::max(maxX, est.x + mx);
        minZ   = std::min(minZ, est.z - mz);
        maxZ   = std::max(maxZ, est.z + mz);
        maxExt = std::max(maxExt, std::max(mx, mz));
    }

    if (minX > maxX || minZ > maxZ)
        return;

    const double spanW = std::max(400.0, maxX - minX + 120.0);
    const double spanH = std::max(300.0, maxZ - minZ + 120.0);
    double       fitZ  = std::min(monitor->m_size.x / spanW, monitor->m_size.y / spanH) * 0.88;
    if (orbital3DMode)
        fitZ *= 0.84;
    fitZ = ProgressiveCore::clampd(fitZ, ScrollOverview::Config::getCanvasMinZoom(), std::min<double>(1.0, ScrollOverview::Config::getCanvasMaxZoom()));

    auto to   = orbitalCam.tweening ? orbitalCam.to : orbitalCam.cur;
    to.target = ProgressiveCore::v3(0.5 * (minX + maxX), 0.0, 0.5 * (minZ + maxZ));
    to.dist   = std::max(ORBITAL_CAMERA_DIST, std::max(spanW, spanH) * 1.6);
    to.zoom   = fitZ;
    if (orbital3DMode) {
        to.pitch = ScrollOverview::Config::getOrbitalPitch() * M_PI / 180.0;
        to.yaw   = ScrollOverview::Config::getOrbitalYaw() * M_PI / 180.0;
    } else {
        to.pitch = M_PI / 2.0;
        to.yaw   = 0.0;
    }

    const double duration       = durMs >= 0.0 ? durMs : std::clamp(1100.0 / std::max(1.0F, ScrollOverview::Config::getAnimationSpeed()) * 3.0, 220.0, 750.0);
    orbitalUserPanned           = true;
    orbitalPanIgnoreTinyUntilMs = steadyNowMs() + 180.0;
    orbitalZoomSmoothing        = false;
    orbitalZoomHasAnchor        = false;
    orbitalZoomGoal             = fitZ;
    ProgressiveCore::cam_goto(&orbitalCam, &to, steadyNowMs(), duration);
    damage();
}

void CScrollOverview::syncOrbitalUniverse() {
    if (!isOrbitalLayout())
        return;

    initOrbitalUniverse();
    syncOrbitalParams();

    const auto MONITOR = pMonitor.lock();
    if (!MONITOR)
        return;

    const bool                   groupByWs = ScrollOverview::Config::getOrbitalGroupByWorkspace();
    std::vector<PHLWINDOW>       liveWindows;
    std::unordered_set<const Desktop::View::CWindow*> liveSet;
    for (const auto& wRef : Desktop::windowState()->windows()) {
        const auto w = resolveOverviewWindow(wRef);
        if (!isOrbitalCandidateWindow(w, MONITOR, groupByWs))
            continue;
        if (liveSet.emplace(w.get()).second)
            liveWindows.push_back(w);
    }

    // Remove closed windows from universe
    std::vector<const Desktop::View::CWindow*> toRemove;
    for (const auto& [ptr, body] : orbitalBodies) {
        if (!liveSet.contains(ptr))
            toRemove.push_back(ptr);
    }
    for (const auto* ptr : toRemove) {
        auto* b = orbitalBodies[ptr];
        if (orbitalDragBody == b)
            orbitalDragBody = nullptr;
        if (orbitalCam.follow == b)
            orbitalCam.follow = nullptr;
        if (orbitalLastDetachedId == b->id)
            orbitalLastDetachedId = 0;
        if (orbitalLastDisbandHubId == b->id) {
            orbitalLastDisbandHubId = 0;
            orbitalLastDisbandedIds.clear();
        } else {
            std::erase(orbitalLastDisbandedIds, b->id);
        }
        orbitalBodyWindows.erase(b->id);
        orbitalBodies.erase(ptr);
        ProgressiveCore::uni_remove(&orbitalUni, b);
    }

    const auto windowDims = [&](const PHLWINDOW& w) -> Vector2D {
        auto box = w->geometricBox(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
        if (box.width < 10.0 || box.height < 10.0)
            box.size() = MONITOR->m_size * 0.55;
        return {std::max(120.0, box.width), std::max(90.0, box.height)};
    };

    // Update sizes for existing bodies
    for (const auto& w : liveWindows) {
        if (auto it = orbitalBodies.find(w.get()); it != orbitalBodies.end()) {
            const auto sz = windowDims(w);
            ProgressiveCore::uni_set_size(&orbitalUni, it->second, sz.x, sz.y);
            orbitalBodyWindows[it->second->id] = w;
        }
    }

    // Choose central planet if none exists yet
    PHLWINDOW focusWin = resolveOverviewWindow(closeOnWindow.lock());
    if (!focusWin || !liveSet.contains(focusWin.get()))
        focusWin = resolveOverviewWindow(Desktop::focusState()->window());
    if (!focusWin || !liveSet.contains(focusWin.get()))
        focusWin = liveWindows.empty() ? PHLWINDOW{} : liveWindows.front();

    ProgressiveCore::Body* centralPlanet = nullptr;
    if (focusWin && orbitalBodies.contains(focusWin.get()))
        centralPlanet = ProgressiveCore::uni_root_of(orbitalBodies[focusWin.get()]);

    if (!centralPlanet && focusWin && !orbitalBodies.contains(focusWin.get())) {
        const auto sz = windowDims(focusWin);
        const auto pos = orbitalUni.n == 0 ? ProgressiveCore::v3(0, 0, 0)
                                           : ProgressiveCore::uni_find_free_rect_spot(&orbitalUni, orbitalCam.cur.target, sz.x, sz.y);
        centralPlanet = ProgressiveCore::uni_add(&orbitalUni, focusWin.get(), sz.x, sz.y, nullptr, pos);
        if (centralPlanet) {
            orbitalBodies[focusWin.get()]        = centralPlanet;
            orbitalBodyWindows[centralPlanet->id] = focusWin;
        }
    }

    if (!centralPlanet && orbitalUni.n > 0)
        centralPlanet = ProgressiveCore::uni_root_of(orbitalUni.bodies[0]);

    // Add any new windows as satellites of the central planet
    for (const auto& w : liveWindows) {
        if (orbitalBodies.contains(w.get()))
            continue;
        const auto sz = windowDims(w);
        ProgressiveCore::Body* parent = centralPlanet;
        const auto             pos    = parent ? parent->pos : ProgressiveCore::v3(0, 0, 0);
        auto*                  body   = ProgressiveCore::uni_add(&orbitalUni, w.get(), sz.x, sz.y, parent, pos);
        if (body) {
            orbitalBodies[w.get()]        = body;
            orbitalBodyWindows[body->id]  = w;
            if (!centralPlanet)
                centralPlanet = body;
        }
    }

    if (orbitalUni.layout_dirty)
        ProgressiveCore::uni_layout(&orbitalUni);

    if (orbitalNeedsInitialFit && centralPlanet) {
        for (int i = 0; i < orbitalUni.n; ++i) {
            auto* b = orbitalUni.bodies[i];
            if (b && b->parent) {
                b->ring_r = b->ring_target;
                b->off    = b->off_target;
            }
        }
        ProgressiveCore::uni_step(&orbitalUni, 0.0);
        orbitalNeedsInitialFit = false;
        const double fitZ      = orbitalSystemFitZoom(MONITOR, centralPlanet);
        orbitalCam.cur.target  = centralPlanet->pos;
        orbitalCam.cur.zoom    = fitZ;
        orbitalCam.cur.dist    = std::max(ORBITAL_CAMERA_DIST, centralPlanet->ext * 2.8);
        orbitalCam.cur.pitch   = orbital3DMode ? ScrollOverview::Config::getOrbitalPitch() * M_PI / 180.0 : M_PI / 2.0;
        orbitalCam.cur.yaw     = orbital3DMode ? ScrollOverview::Config::getOrbitalYaw() * M_PI / 180.0 : 0.0;
        orbitalCam.to          = orbitalCam.cur;
        orbitalCam.follow      = centralPlanet;
        orbitalCam.tweening    = false;
        orbitalZoomGoal             = fitZ;
        orbitalZoomSmoothing        = false;
        orbitalUserPanned           = false;
        orbitalBackdropRefZoom      = std::max(0.05, fitZ);
        orbitalBackdropCursor       = lastMousePosLocal;
        orbitalBackdropCursorInit   = true;
    } else if (centralPlanet && !orbitalCam.follow && !orbitalPanning && !orbitalCam.tweening && !orbitalUserPanned && orbitalLastDisbandHubId == 0) {
        orbitalCam.follow = centralPlanet;
    }
}

void CScrollOverview::stepOrbitalUniverse(const Time::steady_tp& now) {
    if (!orbitalUniInit)
        return;

    if (lastOrbitalTick.time_since_epoch().count() == 0)
        lastOrbitalTick = now;

    const double dt = std::clamp(std::chrono::duration<double>(now - lastOrbitalTick).count(), 0.0, 0.05);
    lastOrbitalTick = now;

    if (!orbitalBackdropCursorInit) {
        orbitalBackdropCursor     = lastMousePosLocal;
        orbitalBackdropCursorInit = true;
    } else if (dt > 0.0) {
        const double curAlpha      = 1.0 - std::exp(-18.0 * dt);
        orbitalBackdropCursor.x   += (lastMousePosLocal.x - orbitalBackdropCursor.x) * curAlpha;
        orbitalBackdropCursor.y   += (lastMousePosLocal.y - orbitalBackdropCursor.y) * curAlpha;
    }

    syncOrbitalParams();
    if (orbitalDragBody && orbitalDragBody->dragging && !orbitalDragBody->parent) {
        const int nk = ProgressiveCore::uni_child_count(&orbitalUni, orbitalDragBody);
        if (nk > 0 || orbitalDragBody->probe_skip == 0) {
            ProgressiveCore::Body* pulled[64];
            const int              np = ProgressiveCore::uni_pull_probe(&orbitalUni, orbitalDragBody, pulled, 64);
            for (int i = 0; i < np; ++i) {
                auto* x = pulled[i];
                if (!x || x->parent || x->dragging || x->capture_id)
                    continue;
                if (ProgressiveCore::uni_is_ancestor(x, orbitalDragBody) || orbitalDragBody->depth + 1 >= 23)
                    continue;
                if (ProgressiveCore::uni_child_count(&orbitalUni, x) > 0)
                    continue;
                x->capture_id   = orbitalDragBody->id;
                x->capture_at   = orbitalUni.time + 0.65;
                x->immune_until = orbitalUni.time + 1.0;
                x->has_settle   = false;
            }
        }
    }
    ProgressiveCore::uni_step(&orbitalUni, dt);
    const double zoomBeforeCamUpdate = orbitalCam.cur.zoom;
    ProgressiveCore::cam_update(&orbitalCam, steadyNowMs());
    if (orbitalZoomSmoothing) {
        const double curZ  = std::max(1e-6, zoomBeforeCamUpdate);
        const double ratio = orbitalZoomGoal / curZ;
        if (std::abs(std::log(ratio)) < 0.001) {
            orbitalCam.cur.zoom  = orbitalZoomGoal;
            orbitalZoomSmoothing = false;
            orbitalZoomHasAnchor = false;
        } else {
            const double alpha = 1.0 - std::exp(-20.0 * dt);
            const double nextZ = ProgressiveCore::cam_zoom_lerp(curZ, orbitalZoomGoal, alpha);
            if (orbitalZoomHasAnchor && !orbitalCam.follow) {
                if (const auto MONITOR = pMonitor.lock()) {
                    const float  monScale = std::max(0.01F, MONITOR->m_scale);
                    const double cx       = MONITOR->m_size.x * 0.5;
                    const double cy       = MONITOR->m_size.y * 0.5;
                    const double sx       = orbitalZoomAnchorLocal.x / monScale;
                    const double sy       = orbitalZoomAnchorLocal.y / monScale;
                    const double dx       = (sx - cx) * (1.0 / curZ - 1.0 / nextZ);
                    const double dy       = (sy - cy) * (1.0 / curZ - 1.0 / nextZ);
                    const double cyaw     = std::cos(orbitalCam.cur.yaw);
                    const double syaw     = std::sin(orbitalCam.cur.yaw);
                    auto         delta    = ProgressiveCore::v3(dx * cyaw + dy * syaw, 0.0, -dx * syaw + dy * cyaw);
                    ProgressiveCore::V3 before{}, after{};
                    auto tempCam     = orbitalCam;
                    tempCam.cur.zoom = curZ;
                    auto nextCam     = orbitalCam;
                    nextCam.cur.zoom = nextZ;
                    if (ProgressiveCore::cam_unproject(&tempCam, sx, sy, cx, cy, 0.0, &before) &&
                        ProgressiveCore::cam_unproject(&nextCam, sx, sy, cx, cy, 0.0, &after)) {
                        const auto   unproj = ProgressiveCore::v3_sub(before, after);
                        const double linLen = std::max(1.0, ProgressiveCore::v3_len(delta));
                        if (ProgressiveCore::v3_len(unproj) <= linLen * 3.5)
                            delta = unproj;
                    }
                    orbitalCam.cur.target = ProgressiveCore::v3_add(orbitalCam.cur.target, delta);
                    orbitalCam.to.target  = orbitalCam.cur.target;
                }
            }
            orbitalCam.cur.zoom = nextZ;
        }
        orbitalCam.to.zoom = orbitalZoomGoal;
    }

    // Advance orbit ring fade-ins
    const float fadeStep = static_cast<float>(std::clamp(dt * 4.5, 0.0, 1.0));
    for (int i = 0; i < orbitalUni.n; ++i) {
        auto* b = orbitalUni.bodies[i];
        if (!b->parent)
            continue;
        float& a = orbitalRingAlphas[b->id];
        a        = std::min(1.F, a + fadeStep);
    }

    // Pop collision shockwaves
    ProgressiveCore::Impact imp{};
    while (ProgressiveCore::uni_pop_event(&orbitalUni, &imp)) {
        const float maxR = static_cast<float>(std::clamp(180.0 + imp.speed * 0.35, 180.0, 480.0));
        orbitalShockwaves.push_back(SOrbitalShockwave{.pos = imp.point, .t0 = orbitalUni.time, .maxR = maxR});
    }
    std::erase_if(orbitalShockwaves, [&](const SOrbitalShockwave& sw) { return orbitalUni.time - sw.t0 > 0.55; });

    bool anyActive = ProgressiveCore::cam_moving(&orbitalCam) || orbitalZoomSmoothing || !orbitalShockwaves.empty();
    if (!anyActive && ScrollOverview::Config::getOrbitalWallpaperParallax() > 0.001F &&
        orbitalBackdropCursor.distanceSq(lastMousePosLocal) > 0.25)
        anyActive = true;
    if (!anyActive && std::abs(orbitalUni.p.orbit_speed) > 0.01) {
        for (int i = 0; i < orbitalUni.n; ++i) {
            if (orbitalUni.bodies[i]->parent) {
                anyActive = true;
                break;
            }
        }
    }
    if (!anyActive) {
        for (int i = 0; i < orbitalUni.n; ++i) {
            const auto* b = orbitalUni.bodies[i];
            if (b->dragging || b->has_settle || b->capture_id || ProgressiveCore::v3_len(b->vel) > 0.5) {
                anyActive = true;
                break;
            }
        }
    }
    if (anyActive && !closing) {
        if (!orbitalFrameTimer && g_pCompositor && g_pCompositor->m_wlEventLoop) {
            orbitalFrameTimer = wl_event_loop_add_timer(
                g_pCompositor->m_wlEventLoop,
                [](void* data) -> int {
                    auto* self = static_cast<CScrollOverview*>(data);
                    if (self) {
                        self->orbitalFrameArmed = false;
                        if (!self->isClosing())
                            self->damage();
                    }
                    return 0;
                },
                this);
        }
        if (orbitalFrameTimer) {
            const auto   MON     = pMonitor.lock();
            const double hz      = (MON && MON->m_refreshRate > 1.F) ? MON->m_refreshRate : 60.0;
            const int    frameMs = std::clamp(sc<int>(std::lround(1000.0 / hz)) - 1, 4, 33);
            orbitalFrameArmed    = true;
            wl_event_source_timer_update(orbitalFrameTimer, frameMs);
        } else
            damage();
    }
}

std::vector<CScrollOverview::SOrbitalProjectedBody> CScrollOverview::projectOrbitalBodies(PHLMONITOR monitor) const {
    std::vector<SOrbitalProjectedBody> result;
    if (!orbitalUniInit || !monitor)
        return result;

    const double cx       = monitor->m_size.x * 0.5;
    const double cy       = monitor->m_size.y * 0.5;
    const float  monScale = std::max(0.01F, monitor->m_scale);
    const float  p        = overviewProgress();
    const auto   landingW = (p < 0.999F)
        ? resolveOverviewWindow(closeOnWindow.lock() ? closeOnWindow.lock() : Desktop::focusState()->window())
        : PHLWINDOW{};

    ProgressiveCore::V3 camEye{}, camR{}, camU{}, camF{};
    ProgressiveCore::cam_basis(&orbitalCam, &camEye, &camR, &camU, &camF);

    result.reserve(static_cast<size_t>(orbitalUni.n));
    for (int i = 0; i < orbitalUni.n; ++i) {
        auto*      b  = orbitalUni.bodies[i];
        const auto it = orbitalBodyWindows.find(b->id);
        if (it == orbitalBodyWindows.end())
            continue;
        const auto win = it->second.lock();
        if (!validMapped(win))
            continue;

        double sx = 0.0, sy = 0.0, sc = 1.0, depth = 0.0;
        if (!ProgressiveCore::cam_project_basis(&orbitalCam, camEye, camR, camU, camF, b->pos, cx, cy, &sx, &sy, &sc, &depth))
            continue;

        double bw          = b->w * sc;
        double bh          = b->h * sc;
        float  renderScale = static_cast<float>(sc);
        float  alphaScale  = 1.F;

        if (p < 0.999F && landingW) {
            if (win == landingW) {
                const auto gbox = win->geometricBox(Desktop::View::IGeometric::GEOMETRIC_CURRENT);
                const CBox trueBox{(gbox.x - monitor->m_position.x) * monScale, (gbox.y - monitor->m_position.y) * monScale,
                                   gbox.width * monScale, gbox.height * monScale};
                const float t = std::clamp(p, 0.F, 1.F);
                const CBox  orbBox{(sx - bw * 0.5) * monScale, (sy - bh * 0.5) * monScale, bw * monScale, bh * monScale};
                CBox blended{
                    trueBox.x + (orbBox.x - trueBox.x) * t,
                    trueBox.y + (orbBox.y - trueBox.y) * t,
                    trueBox.width + (orbBox.width - trueBox.width) * t,
                    trueBox.height + (orbBox.height - trueBox.height) * t,
                };
                renderScale = 1.F + (renderScale - 1.F) * t;
                result.push_back(SOrbitalProjectedBody{
                    .body        = b,
                    .window      = win,
                    .box         = blended.round(),
                    .renderScale = std::max(0.02F, renderScale),
                    .alphaScale  = 1.F,
                    .depth       = depth,
                });
                continue;
            }
            if (p < 0.08F)
                continue;
            const float fade   = std::clamp(p * p, 0.F, 1.F);
            const float shrink = 0.72F + 0.28F * p;
            bw                *= shrink;
            bh                *= shrink;
            renderScale       *= shrink;
            alphaScale         = fade;
        }

        CBox box{(sx - bw * 0.5) * monScale, (sy - bh * 0.5) * monScale, bw * monScale, bh * monScale};
        result.push_back(SOrbitalProjectedBody{
            .body        = b,
            .window      = win,
            .box         = box.round(),
            .renderScale = std::max(0.02F, renderScale),
            .alphaScale  = alphaScale,
            .depth       = depth,
        });
    }

    const auto active = resolveOverviewWindow(closeOnWindow.lock());
    std::stable_sort(result.begin(), result.end(), [&](const SOrbitalProjectedBody& a, const SOrbitalProjectedBody& b) {
        if (landingW && (a.window == landingW || b.window == landingW))
            return b.window == landingW;
        if (std::abs(a.depth - b.depth) > 1.0)
            return a.depth > b.depth; // larger depth = farther = draw first
        const int rankA = (a.body == orbitalDragBody ? 3 : a.window == active ? 2 : !a.body->parent ? 1 : 0);
        const int rankB = (b.body == orbitalDragBody ? 3 : b.window == active ? 2 : !b.body->parent ? 1 : 0);
        return rankA < rankB;
    });

    return result;
}

PHLWINDOW CScrollOverview::orbitalWindowAtPoint(const Vector2D& point, size_t* workspaceIdx) const {
    const auto MONITOR = pMonitor.lock();
    if (!MONITOR || !orbitalUniInit)
        return nullptr;

    const auto projected = projectOrbitalBodies(MONITOR);
    for (auto it = projected.rbegin(); it != projected.rend(); ++it) {
        if (!it->box.containsPoint(point))
            continue;
        if (workspaceIdx) {
            for (size_t i = 0; i < images.size(); ++i) {
                if (images[i] && images[i]->pWorkspace == it->window->m_workspace) {
                    *workspaceIdx = i;
                    break;
                }
            }
        }
        return it->window;
    }
    return nullptr;
}

void CScrollOverview::renderOrbitalRings(PHLMONITOR monitor) {
    if (!orbitalUniInit || !monitor)
        return;

    const float progress = overviewProgress();
    if (progress <= 0.005F)
        return;

    const float  monScale   = std::max(0.01F, monitor->m_scale);
    const double cx         = monitor->m_size.x * 0.5;
    const double cy         = monitor->m_size.y * 0.5;
    const auto   ringColor  = resolveOrbitalRingColor();
    const float  baseOpac   = ScrollOverview::Config::getOrbitalOpacity() * progress;
    const float  thPx       = std::max(1.F, ScrollOverview::Config::getOrbitalThickness() * monScale);
    const bool   glowOn     = ScrollOverview::Config::getOrbitalGlow();
    const float  glowW      = glowOn ? ScrollOverview::Config::getOrbitalGlowWidth() * monScale : 0.F;
    const float  glowOpac   = ScrollOverview::Config::getOrbitalGlowOpacity() * progress;
    const bool   topDown    = std::abs(orbitalCam.cur.pitch - M_PI * 0.5) < 0.005 && std::abs(orbitalUni.p.inclination) < 0.05;
    const double incRad     = orbitalUni.p.inclination * M_PI / 180.0;
    const auto   devSize    = monitor->m_size * monScale;
    ProgressiveCore::V3 camEye{}, camR{}, camU{}, camF{};
    ProgressiveCore::cam_basis(&orbitalCam, &camEye, &camR, &camU, &camF);
    const double sinInc     = std::sin(incRad);
    const double cosInc     = std::cos(incRad);

    auto drawOneRing = [&](ProgressiveCore::Body* parent, double radius, float fadeA) {
        if (radius < 4.0)
            return;
        const float lineA = baseOpac * fadeA;
        const float glowA = glowOpac * fadeA;
        if (lineA <= 0.002F && glowA <= 0.002F)
            return;

        if (topDown) {
            double sx = 0.0, sy = 0.0, projScale = 1.0, depth = 0.0;
            if (!ProgressiveCore::cam_project_basis(&orbitalCam, camEye, camR, camU, camF, parent->pos, cx, cy, &sx, &sy, &projScale, &depth))
                return;
            const double R = radius * projScale * monScale;
            if (R < 3.0 || R > 12000.0)
                return;

            if (glowOn && glowW > 0.5F && glowA > 0.002F) {
                const int                     gw = std::max(2, static_cast<int>(std::lround(glowW)));
                const double                  GR = R + gw * 0.5;
                CBorderPassElement::SBorderData glowBorder;
                glowBorder.box           = CBox{sx * monScale - GR, sy * monScale - GR, 2.0 * GR, 2.0 * GR}.round();
                glowBorder.grad1         = Config::CGradientValueData{ringColor};
                glowBorder.a             = glowA;
                glowBorder.borderSize    = gw;
                glowBorder.round         = static_cast<int>(std::lround(GR));
                glowBorder.outerRound    = glowBorder.round;
                glowBorder.roundingPower = 2.F;
                Render::IHyprRenderer::addPassElement(g_pHyprRenderer->context(), makeUnique<CBorderPassElement>(glowBorder));
            }

            const int                     th = std::max(1, static_cast<int>(std::lround(thPx)));
            const double                  OR = R + th * 0.5;
            CBorderPassElement::SBorderData ringBorder;
            ringBorder.box           = CBox{sx * monScale - OR, sy * monScale - OR, 2.0 * OR, 2.0 * OR}.round();
            ringBorder.grad1         = Config::CGradientValueData{ringColor};
            ringBorder.a             = lineA;
            ringBorder.borderSize    = th;
            ringBorder.round         = static_cast<int>(std::lround(OR));
            ringBorder.outerRound    = ringBorder.round;
            ringBorder.roundingPower = 2.F;
            Render::IHyprRenderer::addPassElement(g_pHyprRenderer->context(), makeUnique<CBorderPassElement>(ringBorder));
            return;
        }

        // 3D tilted perspective ring via Cairo anti-aliased ellipse texture
        double sx = 0.0, sy = 0.0, projScale = 1.0, cdepth = 0.0;
        const bool haveC = ProgressiveCore::cam_project_basis(&orbitalCam, camEye, camR, camU, camF, parent->pos, cx, cy, &sx, &sy, &projScale, &cdepth);
        const int  segs  = haveC ? std::clamp(static_cast<int>(std::ceil(2.0 * M_PI * radius * projScale / 26.0)), 32, 72) : 56;

        std::vector<Vector2D> pts;
        std::vector<float>    depths;
        pts.reserve(static_cast<size_t>(segs));
        depths.reserve(static_cast<size_t>(segs));
        double minD = 1e30, maxD = -1e30;
        for (int s = 0; s < segs; ++s) {
            const double ang = 2.0 * M_PI * s / segs;
            const double sa  = std::sin(ang);
            const auto   wp  = ProgressiveCore::v3_add(parent->pos, ProgressiveCore::v3(radius * std::cos(ang), radius * sa * sinInc,
                                                                                      radius * sa * cosInc));
            double       px = 0.0, py = 0.0, psc = 1.0, pd = 0.0;
            if (!ProgressiveCore::cam_project_basis(&orbitalCam, camEye, camR, camU, camF, wp, cx, cy, &px, &py, &psc, &pd))
                continue;
            pts.emplace_back(px * monScale, py * monScale);
            depths.push_back(static_cast<float>(pd));
            minD = std::min(minD, pd);
            maxD = std::max(maxD, pd);
        }
        const auto tex = SpatialOverview::Hud::orbitalRingEllipse(pts, depths, minD, maxD, ringColor, lineA, glowA, thPx, glowW, devSize);
        if (tex.texture && !tex.box.empty()) {
            CTexPassElement::SRenderData data;
            data.tex = tex.texture;
            data.box = tex.box;
            data.a   = 1.F;
            Render::IHyprRenderer::addPassElement(g_pHyprRenderer->context(), makeUnique<CTexPassElement>(data));
        }
    };

    for (int i = 0; i < orbitalUni.n; ++i) {
        auto*                    p = orbitalUni.bodies[i];
        ProgressiveCore::Body*   kids[256];
        const int                n = ProgressiveCore::uni_children(&orbitalUni, p, kids, 256);
        if (n <= 0)
            continue;

        if (p->kind == ProgressiveCore::BODY_STAR) {
            for (int k = 0; k < n; ++k) {
                const float fa = orbitalRingAlphas.contains(kids[k]->id) ? orbitalRingAlphas[kids[k]->id] : 1.F;
                drawOneRing(p, kids[k]->ring_r, fa);
            }
        } else {
            double      r  = 0.0;
            const float fa = orbitalRingAlphas.contains(kids[0]->id) ? orbitalRingAlphas[kids[0]->id] : 1.F;
            for (int k = 0; k < n; ++k)
                r += kids[k]->ring_r;
            drawOneRing(p, r / n, fa);
        }
    }
}

void CScrollOverview::renderOrbitalShockwaves(PHLMONITOR monitor) {
    if (!orbitalUniInit || !monitor || orbitalShockwaves.empty())
        return;

    const float  monScale  = std::max(0.01F, monitor->m_scale);
    const double cx        = monitor->m_size.x * 0.5;
    const double cy        = monitor->m_size.y * 0.5;
    const auto   ringColor = resolveOrbitalRingColor();

    for (const auto& sw : orbitalShockwaves) {
        const double age = orbitalUni.time - sw.t0;
        if (age < 0.0 || age > 0.55)
            continue;
        const float t = static_cast<float>(age / 0.55);
        const float e = 1.F - std::pow(1.F - t, 3.F);
        double      sx = 0.0, sy = 0.0, projScale = 1.0, depth = 0.0;
        if (!ProgressiveCore::cam_project(&orbitalCam, sw.pos, cx, cy, &sx, &sy, &projScale, &depth))
            continue;

        const double R = (24.0 + sw.maxR * e) * projScale * monScale;
        if (R < 4.0)
            continue;
        CBorderPassElement::SBorderData border;
        border.box           = CBox{sx * monScale - R, sy * monScale - R, 2.0 * R, 2.0 * R}.round();
        border.grad1         = Config::CGradientValueData{ringColor};
        border.a             = 0.72F * (1.F - t) * overviewProgress();
        border.borderSize    = std::max(1, static_cast<int>(std::lround(2.5F * (1.F - 0.5F * t) * monScale)));
        border.round         = static_cast<int>(std::lround(R));
        border.outerRound    = border.round;
        border.roundingPower = 2.F;
        Render::IHyprRenderer::addPassElement(g_pHyprRenderer->context(), makeUnique<CBorderPassElement>(border));
    }
}

void CScrollOverview::renderOrbitalScene(PHLMONITOR monitor, const Time::steady_tp& now) {
    if (!monitor)
        return;

    renderOrbitalRings(monitor);
    renderOrbitalShockwaves(monitor);
    OverviewRender::flushPass(monitor);

    const auto projected = projectOrbitalBodies(monitor);
    for (const auto& item : projected) {
        if (item.alphaScale <= 0.005F || item.box.width < 2 || item.box.height < 2 || !orbitalBoxIntersectsMonitor(item.box, monitor))
            continue;
        renderWindowLive(monitor, item.window, item.box, item.renderScale, now, nullptr, item.body == orbitalDragBody, item.alphaScale);
    }
}

bool CScrollOverview::beginOrbitalDrag(PHLWINDOW window, const Vector2D& localPos) {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR)
        return false;

    const auto w = resolveOverviewWindow(window);
    if (!w || !orbitalBodies.contains(w.get())) {
        // Empty space drag -> pan camera
        orbitalPanning      = true;
        orbitalUserPanned   = true;
        orbitalPanLastLocal = localPos;
        ProgressiveCore::cam_release(&orbitalCam);
        return true;
    }

    auto* body = orbitalBodies[w.get()];
    if (orbitalCam.follow == body) {
        ProgressiveCore::cam_release(&orbitalCam);
        orbitalUserPanned = true;
    }
    if (body->parent) {
        body->probe_skip = body->parent->id;
        ProgressiveCore::uni_detach(&orbitalUni, body);
    } else {
        body->probe_skip = 0;
    }
    body->dragging       = true;
    body->probing        = true;
    body->has_settle     = false;
    body->vel            = ProgressiveCore::v3(0, 0, 0);
    body->drag_pos       = body->pos;
    orbitalDragBody      = body;
    orbitalDragLastWorld = body->pos;
    orbitalDragVelWorld  = ProgressiveCore::v3(0, 0, 0);
    orbitalDragLastTime  = Time::steadyNow();
    closeOnWindow        = w;
    rememberSelection(w);
    return true;
}

void CScrollOverview::updateOrbitalDrag(const Vector2D& localPos) {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR)
        return;

    const float  monScale = std::max(0.01F, MONITOR->m_scale);
    const double sx       = localPos.x / monScale;
    const double sy       = localPos.y / monScale;
    const double cx       = MONITOR->m_size.x * 0.5;
    const double cy       = MONITOR->m_size.y * 0.5;

    if (orbitalPanning) {
        const double z    = std::max(1e-4, orbitalCam.cur.zoom);
        const double dx   = (localPos.x - orbitalPanLastLocal.x) / (z * monScale);
        const double dy   = (localPos.y - orbitalPanLastLocal.y) / (z * monScale);
        const double cyaw = std::cos(orbitalCam.cur.yaw);
        const double syaw = std::sin(orbitalCam.cur.yaw);
        auto         d    = ProgressiveCore::v3(-(dx * cyaw + dy * syaw), 0.0, dx * syaw - dy * cyaw);
        ProgressiveCore::V3 p0{}, p1{};
        if (ProgressiveCore::cam_unproject(&orbitalCam, orbitalPanLastLocal.x / monScale, orbitalPanLastLocal.y / monScale, cx, cy, 0.0, &p0) &&
            ProgressiveCore::cam_unproject(&orbitalCam, sx, sy, cx, cy, 0.0, &p1)) {
            const auto   unproj = ProgressiveCore::v3_sub(p0, p1);
            const double linLen = std::max(1.0, ProgressiveCore::v3_len(d));
            if (ProgressiveCore::v3_len(unproj) <= linLen * 3.5)
                d = unproj;
        }
        orbitalCam.cur.target = ProgressiveCore::v3_add(orbitalCam.cur.target, d);
        orbitalCam.to.target  = orbitalCam.cur.target;
        orbitalPanLastLocal   = localPos;
        damage();
        return;
    }

    if (!orbitalDragBody)
        return;

    ProgressiveCore::V3 worldPt{};
    if (ProgressiveCore::cam_unproject(&orbitalCam, sx, sy, cx, cy, orbitalDragBody->pos.y, &worldPt)) {
        const auto   now = Time::steadyNow();
        const double dt  = std::chrono::duration<double>(now - orbitalDragLastTime).count();
        if (dt > 0.001 && dt < 0.25) {
            const auto instVel = ProgressiveCore::v3_scale(ProgressiveCore::v3_sub(worldPt, orbitalDragLastWorld), 1.0 / dt);
            orbitalDragVelWorld = ProgressiveCore::v3_lerp(orbitalDragVelWorld, instVel, 0.45);
        }
        orbitalDragLastWorld      = worldPt;
        orbitalDragLastTime       = now;
        orbitalDragBody->drag_pos = worldPt;
        orbitalDragBody->pos      = worldPt;

        // Live gravitational capture while dragging: any free window touched/entered
        // immediately gets pulled into orbit around the dragged center window.
        ProgressiveCore::Body* pulled[64];
        const int              npulled = ProgressiveCore::uni_pull_probe(&orbitalUni, orbitalDragBody, pulled, 64);
        if (npulled > 0) {
            bool attached = false;
            for (int i = 0; i < npulled; ++i) {
                auto* h = pulled[i];
                if (!h || h == orbitalDragBody || h->parent || ProgressiveCore::uni_is_ancestor(h, orbitalDragBody))
                    continue;
                if (ProgressiveCore::uni_attach(&orbitalUni, h, orbitalDragBody))
                    attached = true;
            }
            if (attached) {
                orbitalLastDisbandHubId = 0;
                orbitalLastDisbandedIds.clear();
                orbitalLastDetachedId   = 0;
                ProgressiveCore::uni_layout(&orbitalUni);
                orbitalShockwaves.push_back(SOrbitalShockwave{.pos = orbitalDragBody->pos, .t0 = orbitalUni.time, .maxR = 260.F});
            }
        }
    }
    damage();
}

void CScrollOverview::endOrbitalDrag() {
    if (orbitalPanning) {
        orbitalPanning = false;
        damage();
        return;
    }
    if (!orbitalDragBody)
        return;

    auto* b              = orbitalDragBody;
    orbitalDragBody      = nullptr;
    b->dragging          = false;
    b->probing           = false;
    b->vel               = ProgressiveCore::v3_scale(orbitalDragVelWorld, orbitalUni.p.fling_gain);

    // Dragging a window onto other free window(s) forms a new orbit
    // with the dragged window as the center (Planet) and hit windows orbiting it.
    ProgressiveCore::Body* pulled[64];
    const int              npulled = ProgressiveCore::uni_pull_probe(&orbitalUni, b, pulled, 64);
    if (npulled > 0) {
        bool attached = false;
        for (int i = 0; i < npulled; ++i) {
            auto* h = pulled[i];
            if (!h || h == b || h->parent || ProgressiveCore::uni_is_ancestor(h, b))
                continue;
            if (ProgressiveCore::uni_attach(&orbitalUni, h, b))
                attached = true;
        }
        if (attached) {
            b->vel                  = ProgressiveCore::v3(0, 0, 0);
            b->has_settle           = false;
            b->probe_skip           = 0;
            orbitalLastDisbandHubId = 0;
            orbitalLastDisbandedIds.clear();
            orbitalLastDetachedId   = 0;
            ProgressiveCore::uni_layout(&orbitalUni);
            orbitalShockwaves.push_back(SOrbitalShockwave{.pos = b->pos, .t0 = orbitalUni.time, .maxR = 260.F});
            damage();
            return;
        }
    }

    if (auto* target = ProgressiveCore::uni_attach_probe(&orbitalUni, b)) {
        ProgressiveCore::uni_attach_group(&orbitalUni, b, target, ProgressiveCore::v3_len(b->vel));
        if (orbitalLastDetachedId == b->id)
            orbitalLastDetachedId = 0;
    } else if (!b->parent) {
        orbitalLastDetachedId = b->id;
    }

    damage();
}

void CScrollOverview::panOrbitalBy(const Vector2D& deltaLocal, bool applyPanSensitivity, bool respectFlyGrace) {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR)
        return;

    if (respectFlyGrace && orbitalCam.tweening && steadyNowMs() < orbitalPanIgnoreTinyUntilMs && deltaLocal.size() < 3.0)
        return;

    const double sens   = applyPanSensitivity ? ScrollOverview::Config::getPanSensitivity() : 1.0;
    const double factor = sens / (std::max(1e-4, orbitalCam.cur.zoom) * std::max(0.01F, MONITOR->m_scale));
    const double dx     = deltaLocal.x * factor;
    const double dz     = deltaLocal.y * factor;
    const double cy     = std::cos(orbitalCam.cur.yaw);
    const double sy     = std::sin(orbitalCam.cur.yaw);
    const auto   right  = ProgressiveCore::v3(cy, 0.0, -sy);
    const auto   down   = ProgressiveCore::v3(sy, 0.0, cy);
    const auto   shift  = ProgressiveCore::v3_add(ProgressiveCore::v3_scale(right, -dx), ProgressiveCore::v3_scale(down, -dz));

    ProgressiveCore::cam_release(&orbitalCam);
    orbitalUserPanned     = true;
    orbitalCam.cur.target = ProgressiveCore::v3_add(orbitalCam.cur.target, shift);
    orbitalCam.to.target  = orbitalCam.cur.target;
    damage();
}

void CScrollOverview::zoomOrbitalBy(float factor, const Vector2D* anchorLocal) {
    if (!orbitalUniInit || factor <= 0.F)
        return;

    const double minZ = ScrollOverview::Config::getCanvasMinZoom();
    const double maxZ = ScrollOverview::Config::getCanvasMaxZoom();
    const double base = orbitalZoomSmoothing ? orbitalZoomGoal : (orbitalCam.tweening ? orbitalCam.to.zoom : orbitalCam.cur.zoom);
    orbitalZoomGoal      = ProgressiveCore::clampd(base * factor, minZ, maxZ);
    orbitalZoomSmoothing = true;

    if (anchorLocal && !orbitalCam.follow) {
        orbitalZoomHasAnchor   = true;
        orbitalZoomAnchorLocal = *anchorLocal;
    } else {
        orbitalZoomHasAnchor = false;
    }

    orbitalCam.to.zoom = orbitalZoomGoal;
    damage();
}

void CScrollOverview::fitOrbitalSystem() {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR)
        return;

    auto active = resolveOverviewWindow(closeOnWindow.lock());
    if (!active || !orbitalBodies.contains(active.get()))
        active = resolveOverviewWindow(Desktop::focusState()->window());
    ProgressiveCore::Body* target = (active && orbitalBodies.contains(active.get())) ? orbitalBodies[active.get()] : nullptr;
    if (!target && orbitalUni.n > 0)
        target = ProgressiveCore::uni_root_of(orbitalUni.bodies[0]);
    if (target)
        flyOrbitalCameraTo(MONITOR, target, true);
}

void CScrollOverview::toggleOrbitalMode3D() {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR)
        return;
    orbital3DMode = !orbital3DMode;
    auto* follow  = orbitalCam.follow ? orbitalCam.follow : (orbitalUni.n > 0 ? ProgressiveCore::uni_root_of(orbitalUni.bodies[0]) : nullptr);
    if (follow)
        flyOrbitalCameraTo(MONITOR, follow, true, 360.0);
    else {
        auto to  = orbitalCam.tweening ? orbitalCam.to : orbitalCam.cur;
        to.pitch = orbital3DMode ? ScrollOverview::Config::getOrbitalPitch() * M_PI / 180.0 : M_PI / 2.0;
        to.yaw   = orbital3DMode ? ScrollOverview::Config::getOrbitalYaw() * M_PI / 180.0 : 0.0;
        ProgressiveCore::cam_goto(&orbitalCam, &to, steadyNowMs(), 360.0);
        damage();
    }
}

void CScrollOverview::cycleOrbitalWindow(int delta) {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR || orbitalUni.n == 0)
        return;

    std::vector<ProgressiveCore::Body*> bodies(orbitalUni.bodies, orbitalUni.bodies + orbitalUni.n);
    std::sort(bodies.begin(), bodies.end(), [](const ProgressiveCore::Body* a, const ProgressiveCore::Body* b) {
        if (a->depth != b->depth)
            return a->depth < b->depth;
        return a->order < b->order;
    });

    const auto curWin = resolveOverviewWindow(closeOnWindow.lock());
    int        idx    = -1;
    for (size_t i = 0; i < bodies.size(); ++i) {
        if (orbitalBodyWindows[bodies[i]->id].lock() == curWin) {
            idx = sc<int>(i);
            break;
        }
    }
    const int n    = sc<int>(bodies.size());
    int       next = (idx < 0 ? 0 : (idx + delta) % n);
    if (next < 0)
        next += n;

    if (const auto targetWin = orbitalBodyWindows[bodies[next]->id].lock()) {
        closeOnWindow = targetWin;
        rememberSelection(targetWin);
        damage();
    }
}

bool CScrollOverview::moveOrbitalSelection(const std::string& direction) {
    const auto MONITOR = pMonitor.lock();
    if (!orbitalUniInit || !MONITOR)
        return false;

    const auto projected = projectOrbitalBodies(MONITOR);
    if (projected.empty())
        return false;

    const auto curWin = resolveOverviewWindow(closeOnWindow.lock());
    Vector2D   curCenter{};
    bool       found = false;
    for (const auto& item : projected) {
        if (item.window == curWin) {
            curCenter = item.box.middle();
            found     = true;
            break;
        }
    }
    if (!found) {
        closeOnWindow = projected.back().window;
        rememberSelection(projected.back().window);
        damage();
        return true;
    }

    const Vector2D dirVec = direction == "left" ? Vector2D{-1, 0} : direction == "right" ? Vector2D{1, 0} : direction == "up" ? Vector2D{0, -1} : Vector2D{0, 1};
    PHLWINDOW      bestWin;
    double         bestScore = std::numeric_limits<double>::max();

    for (const auto& item : projected) {
        if (item.window == curWin)
            continue;
        const Vector2D delta = item.box.middle() - curCenter;
        const double   proj  = delta.x * dirVec.x + delta.y * dirVec.y;
        if (proj <= 4.0)
            continue;
        const double perp  = std::abs(delta.x * dirVec.y - delta.y * dirVec.x);
        const double score = proj + perp * 2.2;
        if (score < bestScore) {
            bestScore = score;
            bestWin   = item.window;
        }
    }

    if (!bestWin)
        return false;

    closeOnWindow = bestWin;
    rememberSelection(bestWin);
    if (orbitalBodies.contains(bestWin.get())) {
        auto* bestBody = orbitalBodies[bestWin.get()];
        CBox  bestBox{};
        for (const auto& item : projected) {
            if (item.window == bestWin) {
                bestBox = item.box;
                break;
            }
        }
        const auto renderSize = MONITOR->m_size * MONITOR->m_scale;
        const auto mid        = bestBox.middle();
        const bool offScreen  = mid.x < renderSize.x * 0.1 || mid.x > renderSize.x * 0.9 ||
                                mid.y < renderSize.y * 0.1 || mid.y > renderSize.y * 0.9;
        if (orbitalUserPanned || offScreen) {
            auto to               = orbitalCam.tweening ? orbitalCam.to : orbitalCam.cur;
            to.target             = bestBody->pos;
            const double duration = std::clamp(850.0 / std::max(1.0F, ScrollOverview::Config::getAnimationSpeed()) * 2.5, 180.0, 550.0);
            orbitalUserPanned     = true;
            orbitalPanIgnoreTinyUntilMs = steadyNowMs() + 140.0;
            ProgressiveCore::cam_goto(&orbitalCam, &to, steadyNowMs(), duration);
        }
    }
    damage();
    return true;
}

bool CScrollOverview::orbitalAction(const std::string& action) {
    const auto MONITOR = pMonitor.lock();
    if (!isOrbitalLayout() || !orbitalUniInit || !MONITOR)
        return false;

    const auto mouseDev = g_pInputManager ? ((g_pInputManager->getMouseCoordsInternal() - MONITOR->m_position) * MONITOR->m_scale) : lastMousePosLocal;
    const auto hovered  = orbitalWindowAtPoint(mouseDev);
    auto       curWin  = hovered ? hovered : resolveOverviewWindow(closeOnWindow.lock());
    if (!curWin || !orbitalBodies.contains(curWin.get()))
        curWin = resolveOverviewWindow(Desktop::focusState()->window());
    ProgressiveCore::Body* curBody = (curWin && orbitalBodies.contains(curWin.get())) ? orbitalBodies[curWin.get()] : nullptr;
    if (!curBody && orbitalUni.n > 0)
        curBody = ProgressiveCore::uni_root_of(orbitalUni.bodies[0]);

    auto findAttachHub = [&](ProgressiveCore::Body* excluding) -> ProgressiveCore::Body* {
        if (orbitalLastDisbandHubId != 0) {
            if (auto* disbandHub = ProgressiveCore::uni_find(&orbitalUni, orbitalLastDisbandHubId);
                disbandHub && disbandHub != excluding && !disbandHub->parent)
                return disbandHub;
        }
        if (orbitalCam.follow && orbitalCam.follow != excluding && ProgressiveCore::uni_contains(&orbitalUni, orbitalCam.follow) && !orbitalCam.follow->parent)
            return orbitalCam.follow;
        ProgressiveCore::Body* best = nullptr;
        int                    bestKids = -1;
        for (int i = 0; i < orbitalUni.n; ++i) {
            auto* b = orbitalUni.bodies[i];
            if (!b || b == excluding || b->parent)
                continue;
            const int kids = ProgressiveCore::uni_child_count(&orbitalUni, b);
            if (kids > bestKids) {
                bestKids = kids;
                best     = b;
            }
        }
        return best;
    };

    if (action == "mode") {
        toggleOrbitalMode3D();
        return true;
    }
    if (action == "fit") {
        fitOrbitalSystem();
        return true;
    }
    if (action == "zoom in" || action == "zoom out") {
        zoomOrbitalBy(action == "zoom in" ? 1.25F : 0.8F);
        return true;
    }
    if (action.starts_with("zoom ")) {
        try {
            const float factor = std::clamp(std::stof(action.substr(5)), 0.5F, 2.0F);
            zoomOrbitalBy(factor);
            return true;
        } catch (...) {
            return false;
        }
    }
    if (action == "swap") {
        if (!curBody)
            return false;
        auto* target = ProgressiveCore::uni_planetary_target(&orbitalUni, curBody);
        if (!target || !ProgressiveCore::uni_swap_with_parent(&orbitalUni, target))
            return false;
        ProgressiveCore::uni_layout(&orbitalUni);
        flyOrbitalCameraTo(MONITOR, target, true);
        if (const auto w = orbitalBodyWindows[target->id].lock()) {
            closeOnWindow = w;
            rememberSelection(w);
        }
        return true;
    }
    if (action == "stack next" || action == "stack prev") {
        if (!curBody)
            return false;
        auto* target = ProgressiveCore::uni_stack_target(&orbitalUni, curBody, action == "stack next" ? 1 : -1);
        if (!target || !ProgressiveCore::uni_swap_with_parent(&orbitalUni, target))
            return false;
        ProgressiveCore::uni_layout(&orbitalUni);
        flyOrbitalCameraTo(MONITOR, target, true);
        if (const auto w = orbitalBodyWindows[target->id].lock()) {
            closeOnWindow = w;
            rememberSelection(w);
        }
        return true;
    }
    if (action == "star") {
        if (!curBody)
            return false;
        auto* root = ProgressiveCore::uni_root_of(curBody);
        ProgressiveCore::uni_set_kind(&orbitalUni, root, root->kind == ProgressiveCore::BODY_STAR ? ProgressiveCore::BODY_PLANET : ProgressiveCore::BODY_STAR);
        ProgressiveCore::uni_layout(&orbitalUni);
        flyOrbitalCameraTo(MONITOR, root, true);
        return true;
    }
    if (action == "attach") {
        if (!curBody)
            return false;
        if (!curBody->parent && ProgressiveCore::uni_child_count(&orbitalUni, curBody) == 0 && orbitalLastDisbandHubId == 0) {
            if (auto* hub = findAttachHub(curBody)) {
                ProgressiveCore::uni_attach(&orbitalUni, curBody, hub);
                ProgressiveCore::uni_layout(&orbitalUni);
                flyOrbitalCameraTo(MONITOR, hub, true);
                return true;
            }
        }
        auto* planet   = ProgressiveCore::uni_root_of(curBody);
        bool  attached = false;
        for (int i = 0; i < orbitalUni.n; ++i) {
            auto* b = orbitalUni.bodies[i];
            if (b && b != planet && !b->parent && ProgressiveCore::uni_child_count(&orbitalUni, b) == 0) {
                ProgressiveCore::uni_attach(&orbitalUni, b, planet);
                attached = true;
            }
        }
        if (attached) {
            orbitalLastDisbandHubId = 0;
            orbitalLastDisbandedIds.clear();
            orbitalLastDetachedId = 0;
            ProgressiveCore::uni_layout(&orbitalUni);
            flyOrbitalCameraTo(MONITOR, planet, true);
        }
        return attached;
    }
    if (action == "detach" || action == "disband") {
        if (!curBody)
            return false;
        if (action == "detach") {
            if (!orbitalLastDisbandedIds.empty()) {
                auto* hub = orbitalLastDisbandHubId != 0 ? ProgressiveCore::uni_find(&orbitalUni, orbitalLastDisbandHubId) : nullptr;
                if (!hub || hub->parent || ProgressiveCore::uni_child_count(&orbitalUni, hub) > 0) {
                    orbitalLastDisbandHubId = 0;
                    orbitalLastDisbandedIds.clear();
                } else {
                    bool allFree = true;
                    for (int i = 0; i < orbitalUni.n; ++i) {
                        if (orbitalUni.bodies[i] && orbitalUni.bodies[i]->parent) {
                            allFree = false;
                            break;
                        }
                    }
                    if (!hovered || curBody == hub || allFree) {
                        bool attached = false;
                        hub->vel      = ProgressiveCore::v3(0, 0, 0);
                        for (const int id : orbitalLastDisbandedIds) {
                            auto* b = ProgressiveCore::uni_find(&orbitalUni, id);
                            if (b && b != hub && !b->parent && !ProgressiveCore::uni_is_ancestor(b, hub)) {
                                if (ProgressiveCore::uni_attach(&orbitalUni, b, hub))
                                    attached = true;
                            }
                        }
                        orbitalLastDisbandHubId = 0;
                        orbitalLastDisbandedIds.clear();
                        orbitalLastDetachedId = 0;
                        if (attached) {
                            ProgressiveCore::uni_layout(&orbitalUni);
                            flyOrbitalCameraTo(MONITOR, hub, true);
                            if (const auto w = orbitalBodyWindows[hub->id].lock()) {
                                closeOnWindow = w;
                                rememberSelection(w);
                            }
                            return true;
                        }
                    }
                }
            }
            if (!hovered && orbitalLastDetachedId != 0) {
                if (auto* lastDetached = ProgressiveCore::uni_find(&orbitalUni, orbitalLastDetachedId);
                    lastDetached && !lastDetached->parent && ProgressiveCore::uni_child_count(&orbitalUni, lastDetached) == 0) {
                    if (auto* hub = findAttachHub(lastDetached)) {
                        ProgressiveCore::uni_attach(&orbitalUni, lastDetached, hub);
                        ProgressiveCore::uni_layout(&orbitalUni);
                        flyOrbitalCameraTo(MONITOR, hub, true);
                        orbitalLastDetachedId = 0;
                        return true;
                    }
                }
            }
            if (curBody->parent) {
                orbitalLastDetachedId = curBody->id;
                ProgressiveCore::uni_detach(&orbitalUni, curBody);
                damage();
                return true;
            }
            if (ProgressiveCore::uni_child_count(&orbitalUni, curBody) == 0) {
                if (auto* hub = findAttachHub(curBody)) {
                    ProgressiveCore::uni_attach(&orbitalUni, curBody, hub);
                    ProgressiveCore::uni_layout(&orbitalUni);
                    flyOrbitalCameraTo(MONITOR, hub, true);
                    if (orbitalLastDetachedId == curBody->id)
                        orbitalLastDetachedId = 0;
                    return true;
                }
            }
        }
        auto* root = ProgressiveCore::uni_root_of(curBody);
        std::vector<int> groupIds;
        for (int i = 0; i < orbitalUni.n; ++i) {
            auto* b = orbitalUni.bodies[i];
            if (b && b != root && ProgressiveCore::uni_is_ancestor(root, b))
                groupIds.push_back(b->id);
        }
        if (ProgressiveCore::uni_disband(&orbitalUni, root) > 0) {
            orbitalLastDisbandHubId = root->id;
            orbitalLastDisbandedIds = std::move(groupIds);
            orbitalLastDetachedId   = 0;
            orbitalShockwaves.push_back(SOrbitalShockwave{.pos = root->pos, .t0 = orbitalUni.time, .maxR = 320.F});
            fitAllOrbitalBodies(MONITOR);
        }
        damage();
        return true;
    }
    if (action == "arrange") {
        if (!curBody)
            return false;
        auto* planet = ProgressiveCore::uni_root_of(curBody);
        planet->vel  = ProgressiveCore::v3(0, 0, 0);
        for (int i = 0; i < orbitalUni.n; ++i) {
            auto* b = orbitalUni.bodies[i];
            if (b != planet)
                ProgressiveCore::uni_attach(&orbitalUni, b, planet);
        }
        orbitalLastDisbandHubId = 0;
        orbitalLastDisbandedIds.clear();
        orbitalLastDetachedId = 0;
        ProgressiveCore::uni_layout(&orbitalUni);
        flyOrbitalCameraTo(MONITOR, planet, true);
        return true;
    }
    if (action.starts_with("rotate ")) {
        double dyaw = 0.0, dpitch = 0.0;
        if (std::sscanf(action.c_str() + 7, "%lf %lf", &dyaw, &dpitch) == 2) {
            if (!orbital3DMode)
                orbital3DMode = true;
            auto to  = orbitalCam.tweening ? orbitalCam.to : orbitalCam.cur;
            to.yaw += dyaw * M_PI / 180.0;
            to.pitch = ProgressiveCore::clampd(to.pitch + dpitch * M_PI / 180.0, 6.0 * M_PI / 180.0, 89.0 * M_PI / 180.0);
            ProgressiveCore::cam_goto(&orbitalCam, &to, steadyNowMs(), 140.0);
            damage();
            return true;
        }
    }
    return false;
}
