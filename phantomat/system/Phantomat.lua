-- Author: Fioren (@Leshoraa)
-- Phantomat - Spatial Overview & Zoomable Window Manager (Hyprland 0.57+ Lua)
local plugin_path = os.getenv("HOME") .. "/.local/share/spatial-overview/spatialoverview.so"
pcall(hl.plugin.load, plugin_path)

local loaded = false
for _, plugin in ipairs(hl.get_loaded_plugins()) do
    if plugin.name == "spatialoverview" then
        loaded = true
        break
    end
end

if not loaded then
    hl.on("hyprland.start", function()
        hl.exec_cmd("[ -f '" .. plugin_path .. "' ] && ! hyprctl plugin list | grep -q spatialoverview && hyprctl plugin load '" .. plugin_path .. "' && hyprctl reload")
    end)

    -- Fallback Alt+Tab MRU window switcher (works across workspaces too) while Phantomat is not loaded
    hl.bind("ALT + Tab", function()
        local active = hl.get_active_window()
        local active_addr = active and active.address or nil
        local best, best_id = nil, math.huge
        for _, w in ipairs(hl.get_windows()) do
            if w.mapped and w.address ~= active_addr then
                local h = w.focus_history_id or math.huge
                if h > 0 and h < best_id then
                    best = w
                    best_id = h
                end
            end
        end
        if best then
            hl.dispatch(hl.dsp.focus({ window = "address:" .. best.address }))
            hl.dispatch(hl.dsp.window.bring_to_top())
        else
            hl.dispatch(hl.dsp.window.cycle_next())
            hl.dispatch(hl.dsp.window.bring_to_top())
        end
    end, { repeating = true, description = "Switch to recent window" })

    hl.bind("ALT + SHIFT + Tab", function()
        hl.dispatch(hl.dsp.window.cycle_next({ next = false }))
        hl.dispatch(hl.dsp.window.bring_to_top())
    end, { repeating = true, description = "Cycle previous window" })
    return
end

hl.curve("orbitalEase", { type = "bezier", points = { { 0.22, 1.0 }, { 0.36, 1.0 } } })

hl.config({
    plugin = {
        spatialoverview = {
            layout = "orbital",
            scale = 0.36,

            animation = {
                enabled = true,
                speed = 4.5,
                bezier = "orbitalEase",
            },

            orbital = {
                orbit_gap = 360.0,
                orbit_speed = 14.0,
                star_kepler = 1.0,
                inclination = 0.0,
                settle_rate = 5.0,
                orbit_thickness = 1.5,
                orbit_opacity = 0.45,
                orbit_color = "auto",
                orbit_glow = false,
                orbit_glow_width = 6.0,
                orbit_glow_opacity = 0.14,
                pitch = 42.0,
                yaw = 18.0,
                mode_3d = false,
                focus_fit_ratio = 0.85,
                group_by_workspace = false,
                wallpaper_zoom = 1.14,
                wallpaper_parallax = 0.0,
            },

            input = {
                pan_sensitivity = 1.0,
                drag_mode = 1,
                touchpad_scroll_factor = 1.0,
                drag_threshold = 10,
            },

            canvas = {
                enabled = true,
                desktop_mode = false,
                persistent = false,
                auto_float = false,
                auto_place = false,
                initial_zoom = 0.72,
                min_zoom = 0.001,
                max_zoom = 50.0,
                zoom_step = 0.12,
                direct_input = true,
                hover_focus = true,
                minimap_enabled = true,
                grid_enabled = false,
                grid_style = 1,
                remember_layout = false,
                viewport_enabled = false,
            },

            workspace_outline = {
                enabled = false,
            },

            distortion = {
                enabled = false,
                strength = 0.0,
            },
        },
    },
})

local mainMod = "SUPER"

local scriptsDir = os.getenv("HOME") .. "/.config/hypr/scripts"

local function ov_dispatch(name, arg)
    if hl.plugin and hl.plugin.spatialoverview and hl.plugin.spatialoverview._dispatch then
        return pcall(hl.plugin.spatialoverview._dispatch, name, arg)
    end
    return false
end

hl.unbind("ALT + tab")
hl.bind("ALT + tab", function()
    ov_dispatch("overview", "toggle all")
end, { description = "Toggle Spatial Overview" })

hl.unbind(mainMod .. " + ALT + SPACE")
hl.unbind(mainMod .. " + ALT + space")
hl.bind(mainMod .. " + ALT + space", function()
    ov_dispatch("overview", "toggle all")
end, { description = "Toggle Spatial Overview" })

hl.unbind(mainMod .. " + ALT + left")
hl.unbind(mainMod .. " + ALT + right")
hl.unbind(mainMod .. " + ALT + up")
hl.unbind(mainMod .. " + ALT + down")
hl.bind(mainMod .. " + ALT + left",  function() ov_dispatch("navigate", "left") end,  { description = "Navigate Left" })
hl.bind(mainMod .. " + ALT + right", function() ov_dispatch("navigate", "right") end, { description = "Navigate Right" })
hl.bind(mainMod .. " + ALT + up",    function() ov_dispatch("navigate", "up") end,    { description = "Navigate Up" })
hl.bind(mainMod .. " + ALT + down",  function() ov_dispatch("navigate", "down") end,  { description = "Navigate Down" })

hl.bind(mainMod .. " + equal",         function() ov_dispatch("canvas", "zoom 1.07") end,  { repeating = true, description = "Zoom In Overview (Smooth Hold)" })
hl.bind(mainMod .. " + SHIFT + equal", function() ov_dispatch("canvas", "zoom 1.07") end,  { repeating = true, description = "Zoom In Overview (Smooth Hold)" })
hl.bind(mainMod .. " + plus",          function() ov_dispatch("canvas", "zoom 1.07") end,  { repeating = true, description = "Zoom In Overview (Smooth Hold)" })
hl.bind(mainMod .. " + SHIFT + plus",  function() ov_dispatch("canvas", "zoom 1.07") end,  { repeating = true, description = "Zoom In Overview (Smooth Hold)" })
hl.bind(mainMod .. " + KP_Add",        function() ov_dispatch("canvas", "zoom 1.07") end,  { repeating = true, description = "Zoom In Overview (Smooth Hold)" })
hl.bind(mainMod .. " + minus",         function() ov_dispatch("canvas", "zoom 0.935") end, { repeating = true, description = "Zoom Out Overview (Smooth Hold)" })
hl.bind(mainMod .. " + SHIFT + minus", function() ov_dispatch("canvas", "zoom 0.935") end, { repeating = true, description = "Zoom Out Overview (Smooth Hold)" })
hl.bind(mainMod .. " + KP_Subtract",   function() ov_dispatch("canvas", "zoom 0.935") end, { repeating = true, description = "Zoom Out Overview (Smooth Hold)" })
hl.bind(mainMod .. " + 0",             function() ov_dispatch("canvas", "fit") end,        { description = "Fit All on Overview" })

hl.unbind(mainMod .. " + SHIFT + A")
hl.bind(mainMod .. " + SHIFT + A", function()
    if not ov_dispatch("canvas", "arrange") then
        hl.dispatch(hl.dsp.exec_cmd(scriptsDir .. "/Animations.sh"))
    end
end, { description = "Arrange canvas/orbital or open animations menu" })

-- Orbital mode actions (Progressive ORBITAL controls)
hl.unbind(mainMod .. " + ALT + Return")
hl.unbind(mainMod .. " + ALT + S")
hl.unbind(mainMod .. " + ALT + D")
hl.unbind(mainMod .. " + ALT + M")
hl.bind(mainMod .. " + ALT + Return", function() ov_dispatch("orbital", "swap") end,   { description = "Orbital: Make selected window the Planet" })
hl.bind(mainMod .. " + ALT + S",      function() ov_dispatch("orbital", "star") end,   { description = "Orbital: Toggle Planet <-> Star (concentric rings)" })
hl.bind(mainMod .. " + ALT + D",      function() ov_dispatch("orbital", "detach") end, { description = "Orbital: Detach / re-attach satellite orbit" })
hl.bind(mainMod .. " + ALT + M",      function() ov_dispatch("orbital", "mode") end,   { description = "Orbital: Toggle 2D Space <-> 3D Perspective" })
