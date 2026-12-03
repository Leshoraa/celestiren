#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <hyprland/src/plugins/PluginAPI.hpp>
#include <hyprland/src/desktop/DesktopTypes.hpp>

inline HANDLE SCROLLOVERVIEW_HANDLE = nullptr;

using WORKSPACEID = int64_t;
inline constexpr WORKSPACEID WORKSPACE_INVALID = -1;

bool ensureScrollOverviewHooks();
void disableScrollOverviewHooks();
