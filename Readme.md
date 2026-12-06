# celestiren

Welcome to **celestiren** — a small, friendly home for gravity-driven, orbital window management.

This repository started as a fork of [**progressive**](https://github.com/nszmak35/progressive) by **nszmak35**, whose original compositor imagined the desktop as a tiny solar system where windows behave like planets, stars, and orbiting satellites. Alongside Progressive, **celestiren** brings in [**Phantomat**](https://github.com/kaolti/phantomat) (created by **Kaolti** / Zsolt Kacso, built on **yayuuu**'s `hyprland-scroll-overview` and **Hypr Development**) so Progressive's orbital mechanics and 2D/3D camera system can live inside Phantomat's zoomable spatial overview, as well as the companion **Infinite Desktop** daemon ([**finityren**](https://github.com/Leshoraa/finityren), forked from `hyprland-infinite-desktop`) for tear-free 2D infinite canvas panning and spatial navigation directly on the live Hyprland desktop.

## Credits and Appreciation

Full credit belongs to the authors whose ideas and code make this project possible. **nszmak35** designed the Progressive compositor from the ground up — including its C11 physics core, orbital hierarchies, Kepler star rings, collision shockwaves, and 2D/3D projection camera — shared under the **GPL-3.0** license. **Kaolti**, **yayuuu**, and contributors engineered Phantomat's spatial overview architecture, live window surface pipeline, and interactive canvas controls under the **BSD 3-Clause** license. **carlosareyesv204-cpu** / **Sarods2D** created the original `hyprland-infinite-desktop` concept under the **MIT** license, refined here in `infinite-desktop/`.

**celestiren** does not try to replace Progressive's vision as a standalone compositor. Instead, this fork preserves the original upstream codebase while offering a dedicated space where its orbital universe, Phantomat's spatial overview, and the Hyprland infinite desktop daemon can evolve side by side.

## Why Fork, and What's Different?

Upstream **progressive** is a complete standalone Wayland compositor written against `wlroots` and `SceneFX`. That keeps everything cohesive inside its own session, though its orbital layout normally only runs when you boot into Progressive directly.

**celestiren** keeps that original compositor intact at the root of the repository while adapting its core orbital math into **Phantomat** inside `phantomat/` and pairing it with the live desktop infinite canvas daemon in `infinite-desktop/`, turning those spatial and celestial mechanics into a cohesive Hyprland workflow.

| Area | Upstream (`nszmak35/progressive`) | `celestiren` (`Leshoraa/celestiren`) |
| :--- | :--- | :--- |
| **Scope** | Complete standalone `wlroots` + `SceneFX` Wayland compositor | Upstream Progressive preserved at root, paired with modified Phantomat (`phantomat/`) and the Infinite Desktop daemon (`infinite-desktop/`) |
| **Orbital Core** | Pure C11 simulation, collision impulses, and camera (`src/core`) | Ported `C++23` physics & projection layer (`OrbitalCore.{hpp,cpp}` and `OrbitalView.cpp`) |
| **Ring Rendering** | Native SceneFX multi-layer rings, borders, blur, and starfield | Fast 2D GPU border rings and depth-faded, batched Cairo 3D orbital ellipses in `Hud.cpp` |
| **Smooth Controls** | Discrete zoom steps, drag/fling, swap, star, and disband actions | Continuous exponential zoom holds, dynamic 3D framing distance, unified detach/re-attach toggling, and `Super + Alt` infinite pan/navigation across both live desktop and orbital overview |

In everyday use, the refinements in `celestiren` focus on keeping motion responsive without changing what makes Progressive feel special: zooming glides continuously via logarithmic smoothing rather than resetting short tweens on each tick, 3D tilted camera views automatically adapt their distance to keep large star systems framed, detaching or re-attaching windows works seamlessly as a toggle, and the `infinite-desktop/` daemon automatically pauses whenever Phantomat overview is open (`/tmp/phantom_active`) so live canvas panning and orbital overview coexist cleanly.

## Repository Layout

The root directory holds the original **progressive** source tree (`src/`, `default/`, `protocols/`, `licenses/`, and `Makefile`). The **Phantomat** spatial overview integration — complete with the adapted orbital engine (`OrbitalCore.{hpp,cpp}`, `OrbitalView.cpp`), companion patch, build helper, and sample Lua setup — lives under `phantomat/` and `phantomat/system/`. The Hyprland **Infinite Desktop** daemon (`infinite_desktop_core.py`, launcher/toggle scripts, and docs) lives under `infinite-desktop/`.

## Getting Started

Clone the repository locally to explore any part of the project:

```sh
git clone https://github.com/Leshoraa/celestiren.git
cd celestiren
```

To build the original standalone Progressive compositor at the root, check its build requirements and run `make` from the top directory. To build the orbital Phantomat plugin in `phantomat/`, run `make -j$(nproc)` inside `phantomat/` (or inspect `phantomat/system/build.sh` and `phantomat/system/Phantomat.lua` for the companion setup and keybindings). To run the live desktop infinite canvas daemon on Hyprland 0.57+, see [infinite-desktop/README.md](infinite-desktop/README.md).

## License

The upstream **progressive** codebase stays under the **GNU General Public License v3.0** (`Copyright © 2020 nszmak35`), with [LICENSE](LICENSE) and `licenses/` preserved intact. Code under `phantomat/` retains its **BSD 3-Clause** license (`Copyright © 2023 Hypr Development`, `Copyright © 2026 Zsolt Kacso`) as found in `phantomat/LICENSE`. Code under `infinite-desktop/` retains its **MIT** license (`Copyright © 2026 Sarods2D`) as found in `infinite-desktop/LICENSE`.
