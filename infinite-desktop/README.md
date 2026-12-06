# Infinite Desktop (Finityren)

An optimized infinite 2D canvas daemon for **Hyprland 0.57+ (Lua IPC)**, adapted from [**finityren**](https://github.com/Leshoraa/finityren) (forked from `hyprland-infinite-desktop`). It turns floating windows on your workspace into a smooth, pan-able infinite desktop with directional spatial navigation, collision resolution, and automatic coexistence with **Phantomat**.

## Highlights

- **Infinite Canvas Panning:** Hold `SUPER + ALT + Left Click` (mouse) or `SUPER + ALT` + touch drag (absolute touchpad) to pan all floating windows on the workspace atomically in one `hyprctl eval` batch.
- **Spatial Directional Navigation:** Press `SUPER + ALT + Arrow Keys` to focus and smoothly fly to the physically nearest floating window in that direction using Euclidean distance and directional cone detection.
- **Collision Resolution & Popup Filtering:** Gently resolves overlapping floating windows while ignoring pinned overlays, menus, tooltips, dialogs, and portal/auth popups.
- **Phantomat Coexistence:** Automatically pauses input handling, panning, and collision loops whenever Phantomat overview is active (`/tmp/phantom_active`), then cleanly resumes once overview closes.
- **Zero-Config Input Discovery:** Automatically detects keyboard, mouse, and touchpad event devices from `/dev/input/` in `auto` mode.
- **Invert Panning Toggle:** Run `infinite-desktop-toggle.sh` to toggle normal vs. inverted panning directions on the fly.

## Requirements

- **Hyprland 0.57+** with Lua `hyprctl eval` (`hl.dispatch(hl.dsp.window.move(...))`)
- **Python 3**
- Membership in the `input` group so the daemon can read `/dev/input/event*`:

```sh
sudo usermod -aG input "$USER"
```

*(Log out and back in for group changes to take effect.)*

## Usage

Copy the scripts to your Hyprland scripts directory (for example `~/.config/hypr/UserScripts/`):

```sh
chmod +x infinite-desktop.sh infinite-desktop-toggle.sh
cp infinite_desktop_core.py infinite-desktop.sh infinite-desktop-toggle.sh ~/.config/hypr/UserScripts/
```

Launch from your Hyprland Lua startup config (e.g. `Startup_Apps.lua`):

```lua
hl.on("hyprland.start", function()
    hl.exec_cmd("sleep 2 && python3 " .. os.getenv("HOME") .. "/.config/hypr/UserScripts/infinite_desktop_core.py auto auto 1.0")
end)
```

Or run the wrapper script `infinite-desktop.sh` directly.

### Controls

| Shortcut / Action | Description |
| :--- | :--- |
| `Super + Alt + Left Drag` | Pan all floating windows on the canvas (mouse) |
| `Super + Alt + Touchpad Drag` | Pan canvas on absolute touchpads (no click required) |
| `Super + Alt + Arrow Keys` | Focus and center the nearest floating window in that direction |
| `./infinite-desktop-toggle.sh` | Toggle normal vs. inverted panning direction |

## License

Distributed under the **MIT License** — see [LICENSE](LICENSE). Original `hyprland-infinite-desktop` concept by `carlosareyesv204-cpu` / `Sarods2D`.
