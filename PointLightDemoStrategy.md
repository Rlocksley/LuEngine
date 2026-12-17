# LuEngine Point-Light 256 Benchmark Showcase — UI, Telemetry & Modes Strategy (`PointLightDemoStrategy.md`)

This document defines the implementation plan for extending **`examples/main_shadow2_sec6_256_benchmark.cpp`** (CMake target `lu_shadow2_sec6_256_benchmark`) from a console-driven stress test into a polished, interactive **256-Point-Light Shadow Showcase & Live Profiler** built natively on **LuEngine's 2-Pass Analytical SDF UI (`UIModule`)**, **Flecs 4.1 ECS**, and **ShadowStrategy2 (`ShadowPackage` + `LightPackage`)**.

---

## How to Execute This Roadmap

This roadmap is split into **3 ordered Sections** (`Section 1` → `Section 3`). Each Section is scoped for **one prompt** and can be triggered with a short command such as:

> `execute section 1`

**Rules for any agent executing a section:**
1. Implement **all Phases** (`x.1` – `x.4`) listed in the requested Section `x` in order.
2. **At the end of every Section**, `examples/main_shadow2_sec6_256_benchmark.cpp` (target `lu_shadow2_sec6_256_benchmark`) must be extended, compile cleanly, and pass a runtime smoke test—leaving `main` stable and usable before moving to the next section.
3. Follow LuEngine's **Flecs 4.1 & UI safety rules**:
   - **Zero-Rebuild UI Updates:** Mutate cached leaf handles (`UILabel`, `UIProgressBar`, `UIRadialGauge`, `UIToggle`, `UISlider`, `UIDropdown`) instead of rebuilding widget subtrees per frame.
   - **Deferred-Safe ECS Access:** Guard entity lookups with `is_alive()` / `try_get<T>()` / `try_get_mut<T>()`.
   - **UI vs. 3D Input Gating:** Check `Lu::Component::UIInputContext` (`keyboardCapturedByUI`, `pointerOverUI`, `pointerCapturedByUI`) in all hotkey/camera systems. (`FlyingCamera::update` already honors `UIInputContext` and uses RMB drag for look, leaving LMB free for UI.)
4. Build via:
   ```powershell
   cmake --build build --target lu_shadow2_sec6_256_benchmark --config RelWithDebInfo
   ```
   (Re-run CMake configure if `examples/CMakeLists.txt` changed.) Launch from the repo root (`C:\Users\robry\Documents\github\LuEngine`) and verify no runtime errors or crashes.

---

## Roadmap Overview

| Section | Milestone | Phases | End-of-Section Stability Milestone |
|---|---|---|---|
| **Section 1** | Native SDF UI Foundation, Rolling Telemetry Sampler & Live Statistics HUD | `1.1` – `1.4` | `lu_shadow2_sec6_256_benchmark` renders with glassmorphic Top Bar, live FPS/1%-Low/Frame-Time graph, and Shadow Atlas/Cache/Occlusion gauges synced with existing hotkeys. |
| **Section 2** | Slide-Out Control Center Drawer, Live Pipeline/Scene Configuration & Bidirectional Hotkey Sync | `2.1` – `2.4` | Right-docked tabbed `UIDrawer` controls all shadow flags, PCF, view budget, active light count, radius/intensity, motion speed, Atlas PiP, and themes with `UIToastStack` feedback. |
| **Section 3** | Performance Presets, Lighting Stress Modes, Camera Tours & Automated Benchmark Runner | `3.1` – `3.4` | 1-click A/B optimization presets with live baseline delta, 4 lighting stress scenarios, automated corridor/orbit camera modes, and a 12s benchmark runner with a `UIWindow` Report Card. |

---

## Target Architecture & File Layout

To keep `examples/main_shadow2_sec6_256_benchmark.cpp` clean and maintainable across all three sections, organize new demo code under `examples/shadow_demo/` (header-only modules imported by `main_shadow2_sec6_256_benchmark.cpp`):

- `examples/main_shadow2_sec6_256_benchmark.cpp` — Entry point (`Lu::App(...).useDefaultUI(...)`), scene setup, and module wiring.
- `examples/shadow_demo/PointLightDemoState.hpp` — Shared ECS singletons & tags (`ControlState`, `PointLightNode`, `TelemetrySnapshot`, `BaselineSnapshot`, `BenchmarkRunState`, enum definitions for presets/modes/camera).
- `examples/shadow_demo/PointLightDemoTelemetry.hpp` — 120-frame rolling frame-time ring buffer, EMA FPS, 1% low calculation, and `Lu::Core::GetLatestShadowStats()` aggregation.
- `examples/shadow_demo/PointLightDemoHud.hpp` — Top telemetry bar, live statistics card (gauges + frame-time history bars), slide-out `UIDrawer` Control Center, `UIToastStack`, and Benchmark Report `UIWindow`.
- `examples/shadow_demo/PointLightDemoModes.hpp` — Optimization presets, lighting stress-mode switcher, camera spline/orbit controller, and deterministic benchmark runner.

### Available Engine Runtime Hooks (Already in `ShadowPackage.hpp` & `LightPackage.hpp`)
- **Telemetry (`Lu::Core::GetLatestShadowStats()`):** `activeShadowLights`, `occludedLightsSkipped`, `renderedViewsThisFrame`, `cachedViewsSkipped`, `atlasUtilizationPct`, `iterativeScaleFactor`.
- **Shadow & Culling Controls:**
  - `Lu::Core::SetShadowStaticCachingEnabled(bool)`
  - `Lu::Core::SetLightCull25DEnabled(bool)`
  - `Lu::Core::SetShadowGpuOcclusionEnabled(bool)`
  - `Lu::Core::SetShadowLodEnabled(bool)`
  - `Lu::Core::SetShadowPcfTapOverride(uint32_t)` (`255` = Adaptive `16->1`, or `16 / 8 / 4 / 1`)
  - `Lu::Core::SetShadowViewBudget(uint32_t)` (`0` = Unlimited, or view cap)
  - `Lu::Core::SetShadowDebugMode(uint32_t)` (`0` = Off, `1` = Shadow Atlas PiP)

---

## Section 1: Native SDF UI Foundation, Telemetry Sampler & Live Statistics HUD

**Prompt Goal:** Bring LuEngine's native SDF UI into `lu_shadow2_sec6_256_benchmark`, capture rich frame & shadow-atlas telemetry every frame, and render a clean, glassmorphic live statistics dashboard without breaking any existing benchmark behavior.

### Phase 1.1: CMake `lu_module` Wiring, `useDefaultUI` Bootstrapping & Input Gating
- Update `examples/CMakeLists.txt` for target `lu_shadow2_sec6_256_benchmark`:
  - Add `../src/module` to `target_include_directories`.
  - Add `lu_module` to `target_link_libraries`.
- Update `main()` in `examples/main_shadow2_sec6_256_benchmark.cpp`:
  - Add a cross-platform `findFont()` helper (checking `C:/Windows/Fonts/segoeui.ttf`, `arial.ttf`, and Linux fallbacks).
  - Configure `Lu::App("LuEngine — 256 Point-Light Shadow Benchmark", false, 1600, 900).useDefaultUI(findFont(), Lu::UI::Themes::ArcaneObsidian())`.
- Gate `Shadow2Sec6HotkeySystem` with `UIInputContext` (`if (uiCtx && uiCtx->keyboardCapturedByUI) return;`).
- Add quick UI hotkeys: `[H]` / `[F1]` to toggle HUD visibility, and `[1]`–`[4]` to switch built-in themes (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`).

### Phase 1.2: Rolling Frame-Time & Shadow Telemetry Sampler (`PointLightDemoTelemetry.hpp`)
- Create `TelemetryTracker` singleton component with a 120-sample circular buffer of raw `dt` (in ms) updated every frame.
- Compute and expose in `TelemetrySnapshot`:
  - **Frame Metrics:** Instant FPS, Smoothed FPS (EMA, τ ≈ 0.25s), Frame Time (ms), 1% Low FPS (99th-percentile frame time over the rolling window), Min/Max ms.
  - **Shadow Pipeline Metrics** (from `Lu::Core::GetLatestShadowStats()`):
    - `activeShadowLights`, `occludedLightsSkipped`, `renderedViewsThisFrame`, `cachedViewsSkipped`, `atlasUtilizationPct`, `iterativeScaleFactor`.
    - **Derived Ratios:**
      - `cacheHitRatePct = cached / max(1, rendered + cached) * 100`
      - `occlusionCullPct = occluded / max(1, active + occluded) * 100`
      - `totalLightsCount` (static vs. dynamic active breakdown).
- Keep the existing 1-second `std::cout` line gated behind `ControlState::consoleTelemetry` (default `true` in Section 1, toggleable in Section 2).

### Phase 1.3: Glassmorphic Top Telemetry Bar & Live Statistics Card (`PointLightDemoHud.hpp`)
- **Top Telemetry Pill Bar** (`UIAnchor::TopLeft` / `TopCenter`, `UIPanel` with `glass = true`, `Layer::HUD`):
  - High-contrast **FPS readout** dynamically tinted by performance tier (Emerald ≥ 60 FPS, Amber 30–59 FPS, Crimson < 30 FPS) alongside `ms` and `1% Low`.
  - Compact live status pills for active optimizations (`CACHE`, `2.5D`, `OCC`, `PCF`, `BUDGET`, `PiP`) that illuminate when ON and dim when OFF.
  - Quick action buttons: **Pause/Play** (`[P]`), **Atlas PiP** (`[D]`), and **Collapse Stats** (`[H]`).
- **Live Shadow & Performance Statistics Card** (docked top-left below the bar, collapsible `UICollapsible` / glass `UIPanel`):
  - **Dual Radial Gauges (`UIRadialGauge`, `UIRadialMode::Ring`):**
    1. **Atlas Utilization %** (0–100%, amber/red highlight above 85% or when `iterativeScaleFactor < 1.0`).
    2. **Static Cache Hit %** (0–100%, emerald glow when caching is active and effective).
  - **Progress Meters (`UIProgressBar` with smooth trail):**
    - **Rendered Views / Frame** (normalized against budget or 256-view reference scale).
    - **Occluded Lights Skipped** (ratio of GPU-occluded lights vs. total shadow lights).
    - **Atlas Resolution Scale** (`iterativeScaleFactor`, 0.25× – 1.00×).
  - **Mini Frame-Time History Strip:**
    - 32 pre-allocated vertical bar `UIPanel` / `UIProgressBar` elements inside a horizontal `UIStack`, updated in-place from the rolling buffer and color-coded against 16.6ms (60 FPS) and 33.3ms (30 FPS) thresholds.

### Phase 1.4: Zero-Rebuild UI Sync, Tooltips & Section 1 Verification
- Attach informative `UITooltip` components to each metric and badge explaining what the stat measures (e.g., *Harada 2.5D depth-bitmask culling*, *Static-light atlas caching*, *Iterative atlas downscaling*).
- Implement `TelemetryHudSyncSystem` (throttled to ~12 Hz for text readouts to avoid unreadable flicker, every frame for the history strip) that mutates cached widget entities only.
- **Verification Milestone:**
  - Reconfigure CMake if needed and build `lu_shadow2_sec6_256_benchmark`.
  - Run the executable from repo root; verify smooth flying camera (WASD + RMB), clean glassmorphic HUD, live FPS/1%-Low/gauges/sparkline, `[H]` HUD toggle, `[1]`–`[4]` theme switching, and all existing `[C][T][O][Q][B][D][P]` hotkeys immediately reflecting in the HUD.

---

## Section 2: Slide-Out Control Center Drawer & Real-Time Configuration

**Prompt Goal:** Add an interactive, tabbed slide-out Control Center (`UIDrawer`) so every shadow pipeline setting, lighting parameter, and display option can be tweaked live with mouse controls while remaining 100% synchronized with keyboard shortcuts.

### Phase 2.1: Slide-Out Control Center (`UIDrawer` + `UITabContainer`) & Toast Feedback
- Add a right-docked glass `UIDrawer` (`UIDrawerEdge::Right`, `extent = 380.f`, `showPinButton = true`, `showCloseButton = true`, `dismissOnEscape = true`) toggled by `[Tab]` or a **"Controls"** `UIButton` on the Top Bar.
- Mount a `UITabContainer` (`UITabStyle::Pill`, `UITabPlacement::Top`) inside the drawer with 3 tabs:
  1. **Pipeline** (shadow & culling engine settings)
  2. **Scene** (point lights, intensity/radius, animation & obstacles)
  3. **Display** (Atlas PiP, UI theme, HUD layout & logging)
- Add a bottom-right `UIToastStack` (`UIToastStyle::Banner`, `maxVisible = 4`) and helper `pushDemoToast(...)` to show crisp feedback whenever settings change via hotkey or UI.

### Phase 2.2: Pipeline Tab — Shadow Optimizations, PCF & View Budget
- Populate the **Pipeline** tab using `UIStack` rows with clear labels and `UITooltip` hints:
  - `UIToggle` (`UIToggleStyle::Switch`): **Static-Light Atlas Caching** → `SetShadowStaticCachingEnabled`.
  - `UIToggle` (`UIToggleStyle::Switch`): **Harada 2.5D Tiled Culling** → `SetLightCull25DEnabled`.
  - `UIToggle` (`UIToggleStyle::Switch`): **GPU Light Occlusion** → `SetShadowGpuOcclusionEnabled`.
  - `UIToggle` (`UIToggleStyle::Switch`): **Shadow LOD Selection** → `SetShadowLodEnabled`.
  - `UIDropdown`: **PCF Filter Mode** (`Adaptive 16→1`, `Fixed 16-tap`, `Fixed 8-tap`, `Fixed 4-tap`, `1-tap Hard`) → `SetShadowPcfTapOverride`.
  - `UISlider` (stepped): **Shadow View Budget** (`0 = Unlimited`, `32`, `64`, `96`, `128`, `192`, `256` views/frame) with custom `formatValue` → `SetShadowViewBudget`.
- Implement **Bidirectional Control Sync** (`ControlState::uiSyncDirty`): pressing `[C]`, `[T]`, `[O]`, `[Q]`, `[B]` updates the corresponding `UIToggle` / `UIDropdown` / `UISlider` without re-triggering callbacks, and UI edits update `ControlState` + Top Bar pills identically.

### Phase 2.3: Scene Tab — Live Point-Light & Motion Configuration
- Attach a `PointLightNode` component to each of the 256 spawned point-light roots during scene setup, storing:
  - `index` (`0..255`), `homePos`, `baseColor`, `baseIntensity`, `baseRadius`, `defaultDynamic`, `lightEntity`, and `bulbEntity`.
- Store the `MoonLight` light entity handle in `ControlState`.
- Populate the **Scene** tab with live controls applied via a clean `ApplySceneConfigSystem`:
  - `UISlider`: **Active Point Lights** (`16` – `256`, step `16`) — activates the first `N` lights (spatially interleaved so lights remain evenly distributed across all 16 rooms) and disables the rest (`intensity = 0`, `castShadows = false`, bulb emission dimmed).
  - `UISlider`: **Light Intensity Multiplier** (`0.25x` – `2.50x`).
  - `UISlider`: **Light Radius Multiplier** (`0.50x` – `1.75x`, scales shadow influence range and frustum overlap).
  - `UISlider`: **Animation Speed** (`0.0x` – `3.0x`) + `UIToggle` **Pause Motion** (`[P]`).
  - `UIToggle`: **Patrolling Obstacles Active** (lets the user freeze/unfreeze the 16 dynamic obstacles to measure cache-invalidation impact cleanly).
  - `UIToggle`: **Moonlight Directional Shadow** (`ON/OFF`).

### Phase 2.4: Display Tab, Atlas PiP Coordination & Section 2 Verification
- Populate the **Display** tab with:
  - `UIToggle`: **Shadow Atlas PiP Overlay** (`[D]` → `SetShadowDebugMode`).
  - `UIDropdown`: **UI Theme** (`Arcane Obsidian`, `Imperial Gold`, `Grim Iron`, `Tactical Slate`).
  - `UIToggle`: **Compact HUD Mode** (collapses Statistics Card down to the Top Bar only).
  - `UIToggle`: **Console Telemetry Output** (enable/mute periodic stdout prints).
  - `UIButton`: **Reset All to Defaults** (restores default pipeline flags, 256 lights, 1.0× scales, and unpaused motion).
- **Verification Milestone:**
  - Build `lu_shadow2_sec6_256_benchmark` cleanly.
  - Smoke-test opening/closing/pinning the drawer (`[Tab]`), switching tabs, adjusting every slider/toggle/dropdown, verifying bidirectional hotkey sync, and confirming `FlyingCamera` never rotates while dragging sliders or clicking drawer widgets.

---

## Section 3: Performance Presets, Lighting Stress Modes, Camera Tours & Automated Benchmark

**Prompt Goal:** Elevate the demo into a complete, repeatable GPU benchmarking and showcase suite with 1-click A/B optimization presets, dynamic/static lighting stress modes, automated camera tours, and a deterministic benchmark runner with a summary report card.

### Phase 3.1: One-Click Optimization Presets & Live Baseline A/B Delta
- Add a **Modes** tab (or dedicated **Presets & Modes** section at the top of the `UIDrawer` + compact preset switcher in the Top Bar) with 4 one-click **Optimization Profiles**:
  1. **Full Optimization (Recommended):** Cache `ON`, 2.5D `ON`, GPU Occ `ON`, Shadow LOD `ON`, `Adaptive 16→1` PCF, Budget `Unlimited`.
  2. **Brute Force (No Opts):** Cache `OFF`, 2.5D `OFF`, GPU Occ `OFF`, `Fixed 16-tap` PCF, Budget `Unlimited` — instantly showcases the raw cost saved by Section 6 optimizations.
  3. **Tight Budget (96 Views):** All optimizations `ON`, `Adaptive 16→1` PCF, View Budget `96`.
  4. **Ultra Fast (1-Tap):** All optimizations `ON`, `1-tap` PCF, View Budget `128`.
- Add a **"Pin Baseline"** button (`[F5]`) that snapshots current smoothed FPS, Frame Time (ms), and Rendered Views into `BaselineSnapshot`.
- Display a live **A/B Delta Row** in the Statistics Card (`Δ +XX.X FPS`, `Δ -X.X ms`, `X.XX× Speedup`, color-coded green for faster / red for slower) with a **"Clear Baseline"** action.

### Phase 3.2: Lighting Stress Modes (Dynamic vs. Static Scenarios)
- Implement `LightingMode` switching (`UIStepper` / mode buttons + `UIToastStack` notification) that reconfigures all 256 `PointLightNode` entities cleanly at runtime:
  1. **Balanced Hall (Default):** 224 Static Cached + 32 Dynamic Orbiting + 16 Patrolling Obstacles.
  2. **256 Dynamic Chaos:** All 256 point lights orbiting dynamically (`staticCacheEnabled = false`, `Component::Static` removed from light roots) — worst-case atlas packing & multi-viewport rasterization stress test.
  3. **256 Static Fortress:** All 256 point lights parked at home positions with `staticCacheEnabled = true` and obstacles parked — demonstrates steady-state near-100% static cache hit rate.
  4. **Room Wave Pulse:** 64 fast-orbiting dynamic lights + 192 static lights with a synchronized traveling color/intensity wave across the 4×4 room grid.
- Ensure switching modes cleanly resets `DynamicLightAnim` and `Component::Static` tags without leaking entities or leaving stale transforms.

### Phase 3.3: Camera Modes & Quick-Jump Viewpoints (`PointLightDemoModes.hpp`)
- Add 3 camera modes selectable via `UIStepper` or hotkeys (`[F2]` Free Fly, `[F3]` Corridor Tour, `[F4]` Hall Overview):
  1. **Free Fly:** Standard `FlyingCamera` WASD + RMB look.
  2. **Corridor Tour (Auto):** Smooth Catmull-Rom spline gliding through room archways across all 4 quadrants, continuously exercising GPU light occlusion and per-face frustum culling.
  3. **Hall Overview (Orbit):** Elevated angled orbit above the 120m × 120m hall looking down into all 16 rooms simultaneously.
- When `Corridor Tour` or `Hall Overview` is active, suppress `FlyingCamera` WASD/RMB overwrite (or auto-exit back to `Free Fly` when the user presses WASD) and push `CameraData` cleanly through the `FlyingCamera` transform/channel.
- Add 4 **Quick-Jump Camera Bookmarks** in the UI:
  - *Corner Room* (starting diagonal doorway view)
  - *Central Crossroads* (`(0, 4.5, 0)` looking down the main axis)
  - *Long Corridor* (straight sightline through 4 archways)
  - *High Vantage* (elevated corner overview)

### Phase 3.4: Automated 12s Benchmark Runner, Report Card & Final Verification
- Add a **"Run Benchmark (12s)"** button (`[F9]`) in the Top Bar and Drawer:
  - Locks camera to the deterministic **Corridor Tour** start point (`t = 0`), shows a non-intrusive top progress bar (`Warmup 2s` → `Measuring 10s`), and collects per-frame `dt` and `ShadowStats` samples.
  - On completion, opens a centered `UIWindow` **Benchmark Report Card** displaying:
    - Active Optimization Profile, Lighting Mode, Active Light Count, and Resolution.
    - **Avg FPS**, **1% Low FPS**, **Avg / Min / Max Frame Time (ms)**.
    - **Avg Active Lights**, **Avg Occluded Skipped**, **Avg Rendered Views**, **Avg Cache Hit %**, **Avg Atlas Utilization %**.
    - **Comparison vs. Previous Run / Pinned Baseline** (if available) with `±%` delta indicators.
    - Action buttons: **Pin as Baseline**, **Run Again**, **Print Summary to Console**, and **Close**.
- **Final Verification Milestone:**
  - Build `lu_shadow2_sec6_256_benchmark` cleanly (`RelWithDebInfo`).
  - Run a full end-to-end showcase check from repo root:
    1. Switch between *Full Optimization* and *Brute Force* presets and verify live A/B FPS delta updates.
    2. Cycle all 4 *Lighting Stress Modes* and verify cache hit rate drops to ~0% in *256 Dynamic Chaos* and rises toward ~100% in *256 Static Fortress*.
    3. Test all 3 *Camera Modes* and all 4 *Quick-Jump Bookmarks*.
    4. Execute a full 12s *Automated Benchmark Run* and verify the Report Card opens cleanly with accurate stats and zero crashes.

---

## Summary of Controls (Final State after Section 3)

| Input | Action |
|---|---|
| `WASD` + `RMB Drag` | Free-fly camera movement & mouse look (automatically gated when interacting with UI) |
| `Tab` | Open / close slide-out Control Center `UIDrawer` |
| `H` / `F1` | Toggle HUD / Compact Mode |
| `1` – `4` | Switch UI Theme (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`) |
| `C` / `T` / `O` | Toggle Static Caching / 2.5D Tiled Culling / GPU Light Occlusion |
| `Q` / `B` / `D` / `P` | Cycle PCF Mode / Toggle View Budget / Toggle Atlas PiP / Pause Motion |
| `F2` / `F3` / `F4` | Switch Camera Mode (`Free Fly` / `Corridor Tour` / `Hall Overview`) |
| `F5` | Pin current telemetry as A/B Baseline |
| `F9` | Start / cancel 12s Automated Benchmark Run |
