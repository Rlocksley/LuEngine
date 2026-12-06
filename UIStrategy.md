# LuEngine UI Strategy & Complete `UIModule` Architecture

This document is the implementation blueprint for LuEngine's complete `UIModule`, grounded in the current repository state (including the completed 2-pass opaque + Z-sorted transparent 2D renderer in `src/core/`) and the ECS + Entity-Tree + SDF architecture established by `ClickBox2DModule`, `UIButtonModule`, `UIScrollListModule`, `UIScrollMatrixModule`, `UIDragDropModule`, and `UITextInputModule`.

Every capability specified in this document is **mandatory** for the target architecture, designed to power AAA-grade interfaces for:

- **4X / Grand Strategy games** (*Civilization VI / VII* — top yield bars, edge slide-out city/diplomacy drawers, split-pane Civilopedia & negotiation views, virtualized sortable empire tables & hierarchical tree views, collapsible inspectors, nested lockable tooltips, notification stacks, era-banded orthogonal tech/civic trees)
- **MMORPGs** (*World of Warcraft* — movable/dockable windows, unit frames with lag bars, action bars with radial cooldown sweeps & drag-drop spells, bag grids + paperdoll equipment slots, right-click context menus, tabbed chat, quest trackers)
- **ARPGs & Giant Node Graphs** (*Path of Exile* — pan/zoom skill tree with 1,000+ circular/hex nodes, curved animated glowing SDF connections, socketable drop zones, live search highlighting, liquid health/mana globes, multi-cell grid stashes)
- **Complex AAA Settings Menus** (tabbed categories, scrollable collapsible groups, sliders with readouts, switches/checkboxes, dropdowns, steppers, keybind capture, dirty-state apply/revert modals)

---

## 1. Core Architectural Philosophy (The 5 Pillars)

### 1.1 Component-Driven Entity-Tree Expansion
A UI object is a plain Flecs component (`Lu::Component::UI*`) attached to an entity that owns `Transform2D` + `Transform2DGpu`. Its companion module (`Lu::Module::UI*`) listens via an `OnSet` observer and constructs the widget's internal visual, clipping, and hit-test subtree underneath that entity, storing handles in a companion `Lu::Component::UI*State` component:

```text
widgetEntity (Transform2D, Transform2DGpu, Component::UI*, Component::UI*State)
 |- glow / shadow   (Transform2D -> Mesh2D, Pass 2 transparent soft SDF pipeline)
 |- body            (Transform2D -> Mesh2D, Pass 1 crisp SDF or Pass 2 glass SDF pipeline)
 |- hit             (ClickBox2D)
 |- clip            (Clip2D when the widget clips its descendants or escapes ancestor clipping)
 `- content / text  (Transform2D -> Text2D or generic child slots)
```

- **No OOP widget class hierarchy, no virtual `draw()` / `layout()` methods.**
- Every visual part is an ordinary `Mesh2D` or `Text2D`; every interactive region is an ordinary `ClickBox2D`; every clipped region is an ordinary `Clip2D`.
- Because `WorldTransform2D` and `positionZ` compose hierarchically through `flecs::Parent`, moving, scaling, rotating, or raising a parent window automatically moves and raises its entire subtree.

### 1.2 Non-Destructive Owned-Subtree Composition
`UIDragDropModule` established the reference lifecycle pattern: store exact handles to *only this module's* generated child entities inside `Component::UI*State` and destroy only those handles on `OnSet` / `OnRemove`.

**Mandatory rule for every existing and new UI module:**
- **Never** blindly destroy all `e.children(...)`.
- Every module tracks its generated parts in `Component::UI*State` and destroys only its own parts on rebuild or removal.
- **Why this matters:** Any number of UI components compose cleanly on a single entity without clobbering each other or user-attached children. One action-bar or inventory entity can simultaneously carry:
  - `UIButton` (click, hover, press, icon + label + hotkey + badge)
  - `UIDraggable` + `UIDropZone` (Move or Ghost drag-and-drop)
  - `UIRadialGauge` (cooldown sweep overlay)
  - `UITooltip` (rich hover / comparison card)
  - `UIAnchor` (responsive HUD attachment)
  - Plus arbitrary custom child entities that survive every component update intact.

### 1.3 Polymorphic, Slot-Based Generic Containers
Following `UIScrollList` and `UIScrollMatrix`, **no container ever knows what type of widget lives inside its slots**.
Every container (`UIStack`, `UIScrollList`, `UIScrollMatrix`, `UITabContainer`, `UICollapsible`, `UITable`, `UITreeView`, `UISplitPane`, `UIDrawer`, `UIWindow`, `UICanvas`, `UIPopup`, `UIModal`) creates positioned `slot` entities (`Transform2D` + `Transform2DGpu`, under `Clip2D` when clipped) and supports three uniform population patterns:
- **Uniform / Data-driven:** `createItem(flecs::entity slot, ..., glm::vec2 slotSize)`
- **Heterogeneous / Explicit:** `items` vector + fluent `addItem(...)` / `removeItem(...)` helpers (an empty entry falls back to `createItem`)
- **Direct-child composition (for `UIStack` / `UICanvas`):** Parenting arbitrary entities directly under `state.content` (with `Component::UILayoutItem` sizing hints) without callbacks.

This guarantees arbitrary nesting: a `UIWindow` can hold a `UITabContainer`, whose page holds a `UIScrollList`, whose rows hold `UICollapsible` sections containing a `UIScrollMatrix` of `UIButton` + `UIDraggable` + `UITooltip` cells.

### 1.4 Zero-Rebuild Live Mutations & Smooth Motion
Subtree rebuilds (`OnSet` observer) happen only on structural configuration changes (e.g. item count, columns, layout mode). High-frequency runtime updates — hover/press styling, scroll offset, slider value, HP bar fill, cooldown progress, text typing, caret blinking, window dragging, canvas pan/zoom, clip escape during drag — mutate only the direct leaf `Mesh2D`, `Text2D`, `Transform2D`, or `Clip2D` handles cached in `UI*State`.

All visual state transitions (button hover/press, glow fade, scroll inertia, slider easing, HP damage trail, collapsible height, tab indicator slide) use frame-rate-independent exponential smoothing (`alpha = 1.f - std::exp(-dt / smoothTime)`, with `smoothTime == 0.f` for instant snapping), matching `UIScrollList::scrollSmoothTime`.

### 1.5 Declarative SDF Beauty with Zero-Boilerplate Defaults
In `main19.cpp` and `main20.cpp`, every widget manually specifies pipeline/asset handles and invokes custom `style()` child-walkers across callbacks just for hover/press/glow feedback.

The upgraded strategy preserves full per-widget override control while introducing:
1. **`Component::UITheme` (Singleton)** — provides default `mesh`, Pass 1 / Pass 2 SDF pipelines, default `font`, and semantic style presets. Leaving `mesh` / `meshPipeline` / `font` / `fontPipeline` unset (`id == 0`) resolves them automatically from `UITheme`.
2. **`UIStateStyle` / `UISurface`** — declarative per-state SDF styling (`idle`, `hover`, `pressed`, `selected`, `disabled`, `focused`) interpolated smoothly by each module, leaving callbacks (`onClicked`, `onChanged`, `onDrop`) clean for pure game logic.
3. **A 4-Shader Analytical SDF Suite** — rendered on one unit-square geometry (`Mesh2D::Quad`), delivering resolution-independent AAA visuals across distinct art directions purely through SDF math + `UITheme` palettes.

---

## 2. Mandatory Flecs 4.1 Observer, Build-System & ECS Safety Rules

> [!CAUTION]
> **Lessons from reverted commit `UIModule 1.0` and Phase 3 (`main24.cpp`):** Flecs 4.1 executes observers (`OnAdd`, `OnSet`, `OnRemove`) and default `.each()` systems in **deferred mode**, and batches structural additions on the same entity before writing `.set()` payloads. Furthermore, Flecs only inserts a merge/sync point between two systems when a later system declares reading a component that an earlier system declares writing. Violating these mechanics causes null lookups, orphaned duplicate ghost subtrees, or 1-frame visual flicker on container rebuilds.

Every module implemented in Phases 1–8 **MUST** obey these 6 non-negotiable rules:

1. **Order-Independent Dirty-Tag Observer Pair + `.immediate().run(...)` `PreUpdate` Build System + Single Multi-Term `OnRemove`:**
   - Every UI widget component `Component::UI*` owns a companion `Component::UI*State` and tag `Component::UI*Dirty` (matching `Mesh2DModule` / `Text2DModule` in `src/core/`):
     1. `observer<const UIWidget>().with<Transform2D>().filter().event(OnSet)` -> `e.add<UIWidgetDirty>()`
     2. `observer().with<UIWidget>().filter().with<Transform2D>().event(OnAdd)` -> `e.add<UIWidgetDirty>()`
     3. `system<const UIWidget, const Transform2D>("Build UIWidget").with<UIWidgetDirty>().kind(flecs::PreUpdate).immediate().run(...)`:
        - First drains `while (it.next())` into a local `std::vector<Pending> batch` (unlocking all Flecs tables).
        - Then iterates `batch` in **immediate mode**, destroying any previous `UIWidgetState`, building the owned subtree **exactly once** with committed payloads, setting `UIWidgetState` + `UIRect`, and removing `UIWidgetDirty`.
     4. Single multi-term `observer<const Transform2D, const UIWidget>().event(OnRemove)`:
        - Idempotently calls `destroyParts(*state)` (which zeroes every child handle in-place) and removes `UIWidgetState` + `UIWidgetDirty`.
   - **Why all 4 parts are required:**
     - **(a) Strict completeness & order-independence:** Nothing builds until *both* `Transform2D` and `UIWidget` exist, regardless of which is attached first; moving `Transform2D` later never rebuilds the widget.
     - **(b) Zero deferred-batching ghosts:** Because `OnAdd` and `OnSet` observers only add the idempotent `UI*Dirty` tag (never reading unwritten `OnAdd` memory or spawning entities), Flecs 4.1's batched deferred flushes can never spawn duplicate ghost subtrees.
     - **(c) Zero 1-frame rebuild flicker:** Because `Build UI*` uses `.immediate().run(...)` and containers are imported before leaf widgets in `UIModule`, a container rebuild (`Build UIStack`) immediately commits its new slots + child `UI*Dirty` tags, the leaf build systems (`Build UIButton`, etc.) immediately build those children and commit their `UIRect` + GPU dirty tags in the **same `PreUpdate`**, `UIStack layout` (`OnUpdate`) immediately positions them at their final coordinates, and `EcsRequestTransfer` (`PostFrame`) publishes the old `Destroy*` and new `Create*` requests in **one atomic GPU frame**.
     - **(d) Clean, leak-free teardown:** Because `UI*State` and `UI*Dirty` can only exist when both `Transform2D` and `UIWidget` are present, the single multi-term `OnRemove` observer covers `remove<UIWidget>()`, `remove<Transform2D>()`, and `e.destruct()` idempotently.
2. **Zero Read-After-Write Inside Observers or Deferred Systems:**
   - **NEVER** call `.get<T>()`, `.try_get<T>()`, `.try_get_mut<T>()`, `.has<T>()`, `.parent()`, or `.children(...)` on an entity/component that was created, parented, or `.set()`/`.add()`ed inside the same observer or deferred `.each()` system.
   - Compute all initial geometry, colors, and transforms in local C++ structs *before* issuing `.set<Transform2D>(...)` / `.set<Mesh2D>(...)` / `.set<Text2D>(...)` once, and commit `Component::UI*State` once at the end.
3. **Defer Post-Spawn Layout & Cross-Widget Sync to `OnUpdate` Systems:**
   - Containers (`UIStack`, `UITabContainer`, `UICollapsible`, `UITable`, `UIWindow`, `UIScrollList`, `UIScrollMatrix`) **MUST NOT** inspect newly populated slots via `.children(...)`, `.get<Transform2D>()`, or `.try_get<UIRect>()` inside `buildParts(...)`.
   - Instead, set `state.layoutDirty = true` / `state.needsInitialSync = true` inside `UI*State` and let the container's `OnUpdate` layout/sync system run once all `PreUpdate` leaf `Build UI*` systems have committed their `UIRect`s.
4. **Never Call Unchecked `.get<T>()` on External or Newly-Created Entities:**
   - Unchecked `entity.get<T>()` aborts if `T` is absent or still deferred. Always pass required components as Flecs query/observer parameters, or guard with `if (const auto* ptr = entity.try_get<T>())`.
5. **Deferred-Safe `Clip2D` & `AutoClip2D` Subtree Rebinding:**
   - Inside `Clip2D`'s `OnAdd`/`OnSet` observer, children added in the same deferred block are not yet visible to `e.children(...)`.
   - Therefore, `Clip2DModule` marks affected roots with `Component::Clip2DSubtreeDirty` and flushes subtree rebinding in the `EcsEffectiveClip2D` system pass before `EcsRequestVisual2D`, so newly spawned `Mesh2D`/`Text2D` leaves and runtime `Clip2DMode::Unclipped` escapes always rebind reliably.
6. **No Re-Entrant `OnSet` Loops & Strict Incremental Verification:**
   - Never call `e.set<Component::UIWidget>(...)` from inside `UIWidget`'s own build or per-frame update system. Runtime state lives strictly in `Component::UIWidgetState` and leaf handles.
   - Never land multiple unverified phases in one commit. Every phase must build cleanly, keep all prior examples green, and ship with its own runnable `examples/mainXX.cpp` exercising every feature added or extended in that phase.

---

## 3. Rendering & Analytical SDF Beauty Architecture

### 3.1 LuEngine's 2-Pass 2D Renderer (Completed Foundation — Phase 0)
LuEngine's `src/core/` already implements the split opaque + Z-sorted transparent 2D renderer ([Renderer.cpp](file:///c:/Users/robry/Documents/github/LuEngine/src/core/Renderer.cpp), [PipelineConfig.hpp](file:///c:/Users/robry/Documents/github/LuEngine/src/core/PipelineConfig.hpp), [Mesh2DPackage.hpp](file:///c:/Users/robry/Documents/github/LuEngine/src/core/Mesh2DPackage.hpp), [TextPackage.hpp](file:///c:/Users/robry/Documents/github/LuEngine/src/core/TextPackage.hpp), [Transparent2DPackage.hpp](file:///c:/Users/robry/Documents/github/LuEngine/src/core/Transparent2DPackage.hpp)).

After 3D passes complete, the renderer clears the depth buffer and executes two 2D passes sharing the same depth buffer (`depth = 1.0 - (min(positionZ, 65535) + 1) / 65537.0`, higher `positionZ` = closer to viewer):

1. **Pass 1 — Opaque 2D (`Mesh2DPackage::drawOpaque`):**
   - Registered with `App::registerMesh2DPipe(const Graphics2DPipelineConfig&)`.
   - Enforces `blendEnable = false`, `depthWriteEnable = depthTestEnable`, supports `alphaToCoverageEnable = true` (MSAA order-independent crisp anti-aliased SDF edges).
   - GPU-culled via `mesh2d_cull.comp` and drawn with one `vkCmdDrawIndexedIndirectCount` per opaque pipeline.
2. **Pass 2 — Exact Z-Sorted Transparent 2D (`Transparent2DPackage::draw`):**
   - Registered with `App::registerTransparentMesh2DPipe(const TransparentGraphics2DPipelineConfig&)` and `App::registerFontPipe(const TransparentGraphics2DPipelineConfig&)`.
   - Enforces `blendEnable = true`, `depthWriteEnable = false`, `alphaToCoverageEnable = false`, depth-tested (`VK_COMPARE_OP_LESS_OR_EQUAL`) against Pass 1's opaque depth.
   - Screen-culls transparent `Mesh2D` instances and `TextEntry` AABBs, sorts them back-to-front by `(clampedZ, isFont, pipeId, stableId)`, coalesces contiguous non-whitespace glyphs (`validRuns`) and same-pipeline runs into indirect draw batches, and composites with full native MSAA and exact Porter-Duff alpha blending.

**What this guarantees for `UIModule`:**
- **Exact glassmorphism & stacked translucent windows:** Translucent glass panels, soft drop shadows, glowing splines, radial cooldown sweeps, translucent modal scrims, and crisp SDF text interleave cleanly at *any* `positionZ` with zero WBOIT color bleed and zero extra render targets.
- **Zero depth-fighting on text or scrims:** An opaque modal body at `z = 50100` writes depth in Pass 1; in Pass 2, lower-Z HUD text (`z = 20`) and the translucent modal scrim (`z = 50000`) are depth-rejected behind the modal body while dimming everything outside it, and the modal's text (`z = 50110`) renders cleanly on top.
- **Engine resource budgets** (`src/core/Constant.hpp`): `MAX_MESHES_2D = 16,384`, `MAX_TRANSFORMS_2D = 16,384`, `MAX_CLIPS_2D = 16,384`, `MAX_FONT_GLYPHS = 32,768`, `MAX_MESH2D_PIPELINES = 64`, `MAX_FONT_PIPELINES = 64`.
- **`Camera2DBuffer` exposes `float time` and `float deltaTime`** in every 2D shader — powering GPU shimmer, energy pulses, liquid orb meniscuses, and focus breathing at zero CPU cost.

### 3.2 Standardized `positionZ` Layer Bands
To keep draw-batch counts low in `Transparent2DPackage` and prevent Z-fighting across HUDs, windows, dropdowns, drag ghosts, tooltips, and modals, `UIModule` standardizes `positionZ` ranges (`Lu::UI::Layer`):

| Band | `positionZ` Range | Usage |
| :--- | :--- | :--- |
| **World-Space / Canvas Backdrop** | `0 – 999` | Screen-edge vignettes, full-screen `UICanvas` skill/tech trees |
| **HUD Base** | `1,000 – 4,999` | Top resource bars, unit frames, action bars, minimap, quest tracker |
| **Docked / Normal Windows** | `5,000 – 19,999` | Movable `UIWindow`s (each window gets a stride of `200` Z-levels via `UIWindowManager`) |
| **Active / Focused Window** | `20,000 – 29,999` | Most recently focused `UIWindow` promoted above sibling windows |
| **Popups & Dropdowns** | `35,000 – 39,999` | `UIDropdown` lists, `UIContextMenu`, floating pickers |
| **Active Drag Layer** | `40,000 – 44,999` | `UIDragDrop` Ghost or Move-dragged entity escaping clipped containers |
| **Tooltips** | `45,000 – 49,999` | `UITooltip` host (stacked locked tooltips step by `+200` per lock depth) |
| **Modals & Scrims** | `50,000 – 59,999` | Full-screen translucent `UIModal` scrim (`z = 50000`) + modal dialogs (`z = 50100+`) |
| **Toasts & System Alerts** | `60,000 – 64,999` | `UIToastStack`, critical system / achievement banners |

Within any single widget, local child Z-offsets follow one uniform convention:
- `+0`: Soft back layer (drop shadow / outer glow — Pass 2 transparent)
- `+1`: Body surface (Pass 1 crisp SDF or Pass 2 translucent glass SDF)
- `+2`: Secondary visual (fill bar, icon, inner frame, bevel)
- `+3`: Text / label / hotkey / stack badge (Pass 2 font)
- `+4`: Foreground overlay (cooldown sweep, focus ring, selection border — Pass 2 transparent)
- `+40/+41`: Container scrollbars (matching existing `UIScrollList` / `UIScrollMatrix`)

### 3.3 The 4-Shader Analytical SDF Suite
All UI visuals render on one unit-square geometry (`Mesh2D::Quad`, `Shape2D::Rectangle{.size = {1.f, 1.f}}`) paired with four clip-aware SDF fragment shaders sharing `mesh2d_ui.vert`:

1. **`mesh2d_ui_surface.frag` — Core Shapes, Bevels, Frames & Icons (Upgraded `mesh2d_ui.frag`):**
   - Registered twice: Pass 1 opaque (`alphaToCoverageEnable = true`) and Pass 2 transparent (`TransparentGraphics2DPipelineConfig`).
   - **Shape Primitives (`kind`):** `0` Rounded Rect (circle/pill when `radius >= min(w, h) / 2`), `1..15` Analytical SDF Vector Icons (`Check`, `ChevronDown`, `ChevronUp`, `Cross`, `ChevronRight`, `ChevronLeft`, `Plus`, `Minus`, `Search`, `Lock`, `Star`, `Gear`, `GripDots`, `SortAsc`, `SortDesc`), `16..19` Half-rounded rects (`Top`, `Bottom`, `Left`, `Right`), `20` Chamfered/Octagonal, `21` Regular Hexagon (`sdHexagon`), `22` Diamond/Rhombus, `23` Notched Tactical Bracket.
   - **AAA Tactile Shading:** Outer anti-aliased edge + outer border stroke via dedicated `Mesh2D::extra` border color (works simultaneously with textured `uvRect` icons), 1 px inner top specular bevel rim, inset inner shadow (`gradient < 0`), and sRGB interleaved gradient noise dithering.
2. **`mesh2d_ui_soft.frag` — Elevation Shadows, Blooms, Animated Halos & Procedural Canvas Grids (Upgraded `mesh2d_background.frag`):**
   - Registered in Pass 2 (`cullMode = VK_CULL_MODE_NONE`). Renders soft rounded/chamfered/circular/hex drop shadows (with directional Y-offset), colored outer glows, sinusoidal `camera.time` breathing pulses, and **`kind == 24` Procedural Anti-Aliased Canvas Grids** (`Cartesian` minor/major lines, `Dotted` grid, and `Constellation` radial rings + origin axes) in a single panning/zooming `Mesh2D` draw call.
3. **`mesh2d_ui_progress.frag` — Linear Bars, Segmented Meters, Orbs & Cooldown Sweeps:**
   - Registered in Pass 2. Supports **Linear Bar** (animated diagonal sheen, leading spark, vertical segment dividers), **Radial Ring Gauge** (angular sweep with rounded endcaps), **Liquid Orb / Globe** (dual-sine animated meniscus, fresnel rim, glossy top highlight), and **Radial Clock-Sweep Cooldown Overlay** (clockwise dark sector + glowing leading arm).
4. **`mesh2d_ui_edge.frag` — SDF Graph Connectors & Splines (Skill Trees & Tech Trees):**
   - Registered in Pass 2. Renders inside a tight bounding quad per edge: **Straight Segment**, **Quadratic Bézier Arc**, and **Orthogonal Elbow** (`OrthogonalH`/`V`), supporting **Locked** (dimmed/SDF-dashed), **Available**, **Allocated**, **Highlighted**, **PathPreview**, and **Dimmed** states (bright core + soft outer aura + `camera.time` animated energy pulse + optional directional arrowhead trimmed to the target node's outer `UIRect` rim via `autoTrimArrowToBounds`).
5. **`font_clip.frag` & `font_basic.frag` — Analytical UV-Footprint SDF + 4-Tap RGSS Small-Text Rendering:**
   - **Lesson from Phase 4 (`main25.cpp`):** Using `fwidth(value)` on the sampled SDF alpha with a single bilinear tap breaks on minified small text (e.g. `12px` text from a `48px` FreeType SDF atlas = `4×` minification): `fwidth(value)` is 2×–2.83× too wide and collapses along thin-stroke medial axes inside 2×2 pixel quads, while a single bilinear tap skips 2 of every 4 texels — producing shifting dark speckles/dropout whenever floating tooltips or widgets move across screen coordinates.
   - **Mandatory SDF Text Rule:** Compute `texelsPerPixel` analytically from `dFdx(inTexCoord)` / `dFdy(inTexCoord)` scaled by `textureSize(...)` (strictly affine across the glyph quad, immune to medial-axis collapse), and when `texelsPerPixel > 1.35`, evaluate **4-tap Rotated-Grid Supersampling (RGSS)** across the pixel footprint so thin strokes at 8–14 px never drop out or shimmer. Complement this in `UILabel` by scaling drop-shadow offset & alpha proportionally for `fontSize < 16 px`, and snap floating `UITooltip` positions to integer pixels (`glm::round`).

### 3.4 Theme & Style System: One API, Infinite AAA Art Directions

```cpp
struct UISurface {
    glm::vec4 fill{0.10f, 0.16f, 0.24f, 1.f};     // alpha < 1.f auto-routes to Pass 2 transparentSurfacePipeline
    glm::vec4 border{0.24f, 0.34f, 0.46f, 1.f};
    glm::vec4 glow{0.22f, 0.72f, 0.95f, 0.f};     // alpha 0 = no glow layer
    float cornerRadius{8.f};
    float borderWidth{1.5f};
    float gradient{0.08f};                        // + raised bevel, - recessed inset
    float bevelStrength{0.18f};                   // 1 px inner specular rim catch
    float glowSoftness{10.f};
    float glowMargin{12.f};
    float pulseSpeed{0.f};                        // > 0 enables camera.time breathing glow
    uint8_t shapeKind{0};                         // 0=RoundRect, 20=Chamfer, 21=Hex, 22=Diamond, 23=Bracket
    float offsetY{0.f};                           // micro-interaction dip/lift (e.g. -1 hover, +2 press)
};

struct UIStateStyle {
    UISurface idle, hover, pressed, selected, disabled, focused;
    glm::vec4 textColor{0.92f, 0.95f, 0.98f, 1.f};
    glm::vec4 textDisabledColor{0.48f, 0.52f, 0.58f, 1.f};
    float transitionTime{0.08f};                  // exponential smoothing in seconds (0 = instant)
};

struct UITheme {
    flecs::entity quadMesh;
    flecs::entity crispSurfacePipeline;           // Pass 1 (alphaToCoverage = true)
    flecs::entity transparentSurfacePipeline;     // Pass 2 (glass / translucent)
    flecs::entity softPipeline;                   // Pass 2 (shadows / glows)
    flecs::entity progressPipeline;               // Pass 2 (bars / orbs / sweeps)
    flecs::entity edgePipeline;                   // Pass 2 (graph splines)
    flecs::entity font;
    flecs::entity fontPipeline;                   // Pass 2 (font_clip)

    UIStateStyle buttonPrimary, buttonSecondary, buttonDanger, buttonGhost;
    UIStateStyle slot, textInput, toggle, scrollThumb;
    UISurface panel, panelGlass, panelElevated, windowFrame, tooltip, modalScrim, scrollTrack;

    glm::vec4 accent, success, warning, danger;
    std::array<glm::vec4, 6> rarityColors;        // Common, Uncommon, Rare, Epic, Legendary, Unique
};
```

> **Automatic Pass Selection:** Whenever a widget resolves its body pipeline from `UITheme`, `surface.fill.a >= 0.999f` selects `crispSurfacePipeline` (Pass 1 opaque + MSAA alpha-to-coverage), while `surface.fill.a < 0.999f` selects `transparentSurfacePipeline` (Pass 2 exact Z-sorted blending).

**Built-in Theme Presets (`Lu::UI::Themes::*`):**
| Theme Preset | Shape Kind | Palette & Surface Feel | Target Feel |
| :--- | :--- | :--- | :--- |
| `ArcaneObsidian()` | Rounded (`r = 8..12`) | Deep navy/obsidian slate, luminous cyan/violet glows, crisp silver-blue rims | *World of Warcraft* / Modern Fantasy |
| `ImperialGold()` | Chamfered (`kind = 20`) | Warm royal navy & dark marble, brushed antique gold borders (`#C8A24A`), warm inner bevels | *Civilization VI* / 4X Strategy |
| `GrimIron()` | Chamfered + Hex (`20`/`21`) | Charcoal iron & weathered bronze, recessed dark stone slots, crimson/amber/azure jewel glows | *Path of Exile* / Dark ARPG |
| `TacticalSlate()` | Sharp/Notched (`r = 2..4`, `23`) | Matte carbon & smoked glass panels, high-contrast amber/teal telemetry accents, crisp 1 px borders | Sci-Fi Strategy / Clean Settings |

---

## 4. Incremental Implementation Plan (8 Modular Phases — Phase 7 Split into 7.0 / 7.1 / 7.2)

Each phase below is self-contained, compiles cleanly on top of all previous phases, preserves all prior examples (`main19`–`main(N-1)`), strictly enforces Section 2's Flecs deferred-observer rules, and ends with a dedicated runnable example exercising **every** UI object and feature built or extended in that phase.

---

### Phase 1: Core 2D Extensions, Hierarchical `Clip2D`, `UITheme`, 4-Shader SDF Suite, `UIPanel` & `UILabel`

#### 1.] Implementation
- **Core 2D Prerequisites (`src/core/`):**
  - Extend `Component::Mesh2D`, GPU `Mesh2DInstance`, `Mesh2DPackage`, `Transparent2DPackage`, and `mesh2d_transfer.comp` / `mesh2d_ui.vert` with `glm::vec4 extra{0.f}` (16 B/slot) so a single `Mesh2D` draw call renders textured atlas icons with SDF rounded/hex/circle masks AND independent colored borders or extended shader parameters.
  - Expose `FontPackage::measureText(font, text, size, lineSpacing, maxWidth)` (reusing `TextLayout.hpp`'s FreeType metrics) to the ECS side for pixel-exact text sizing.
- **Hierarchical `Clip2D` Intersection & Subtree Escape (`Clip2D.hpp`, `Clip2DModule.hpp`, `Mesh2DModule.hpp`, `Text2DModule.hpp`):**
  - Add `Clip2DMode` (`Intersect`, `Override`, `Unclipped`), `Component::EffectiveClip2D`, `Component::AutoClip2D`, and `Component::Clip2DSubtreeDirty`.
  - Add `EcsEffectiveClip2D` phase (right after `EcsWorldTransform2D`, before `EcsRequestVisual2D`) that propagates `EffectiveClip2D` top-down via Flecs `.cascade()` and flushes any `Clip2DSubtreeDirty` rebinding *after* deferred observers have committed — eliminating the `UIModule 1.0` deferred `children()` bug.
- **Theming & Default Asset Bootstrap (`UITheme.hpp`, `UIThemeModule.hpp`, `App.hpp`):**
  - Implement `UISurface`, `UIStateStyle`, `UITheme` singleton, `Lu::UI::Layer` Z-band constants, `App::useDefaultUI(fontPath, theme)` / `Lu::UI::registerDefaults(...)`, automatic Pass 1 vs Pass 2 pipeline resolution, and the 4 presets (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`).
- **4-Shader Analytical SDF Suite (`shader/`):**
  - Implement `mesh2d_ui.vert`, `mesh2d_ui_surface.frag`, `mesh2d_ui_soft.frag`, `mesh2d_ui_progress.frag`, and `mesh2d_ui_edge.frag`.
- **Primitive Display Widgets (`UIPanel.hpp/.cpp`, `UILabel.hpp/.cpp`):**
  - **`UIPanel`:** Owned-part `UIPanelState` (`shadow`, `body`, `blocker`, `title`), `size`, `surface` (defaults to `UITheme::panel` / `panelGlass`), `texture`, `uvRect`, `blockPointer`, `title`, `titleAlign`, `UIRect` output.
  - **`UILabel`:** Owned-part `UILabelState` (`icon`, `shadow`, `text`), `measureText`-backed `UIRect` sizing, optional SDF icon or texture icon, optional drop shadow, and zero-rebuild `text`/`color` live updates via system/dirty tracking.
- **Flecs Safety:** `UIPanel` and `UILabel` compute all child transforms/meshes locally before calling `.set(...)` once; neither reads back newly created child components inside `OnSet`.

#### 2.] Example — `examples/main22.cpp` (Theme, SDF Surface Gallery & Nested/Escaped Clipping Showcase)
- Launches via `App::useDefaultUI(...)` with hotkeys `1–4` to switch live between `ArcaneObsidian`, `ImperialGold`, `GrimIron`, and `TacticalSlate`.
- Displays a gallery of `UIPanel`s demonstrating: Pass 1 opaque crisp bevels, Pass 2 translucent frosted glass overlapping background cards, all SDF shapes (`RoundRect`, `Chamfer`, `Hexagon`, `Diamond`, `Bracket`), all 15 analytical SDF vector icons, textured icon + rarity border in a single `Mesh2D` draw (`Mesh2D::extra`), and `mesh2d_ui_soft.frag` elevation shadows + `camera.time` breathing halos.
- Displays `UILabel`s with `Left`/`Center`/`Right` alignment, `maxWidth` wrapping, drop shadows, icons, and a live per-second counter proving zero-rebuild updates and `measureText` bounding boxes.
- Displays a nested `Clip2DMode::Intersect` frame inside a parent `Clip2D` (showing tight intersection clipping) alongside a child badge carrying `Clip2DMode::Unclipped` and another with `Clip2DMode::Override` cleanly escaping the ancestor clip.

---

### Phase 2: Upgraded `ClickBox2D` / `UIInputContext`, `UIAnchor`, `UIFocus`, `UITween` & Refined `UIButton`

#### 1.] Implementation
- **Upgraded `ClickBox2D` & `UIInputContext` (`ClickBox2D.hpp`, `ClickBox2DModule.hpp`, `FlyingCamera.hpp`, `CharacterCamera.hpp`):**
  - Add `ClickShape` (`Rect`, `Circle`, `Hexagon`), top-most `WorldTransform2D::positionZ` hover/click occlusion, `blockPointer{true}`, `passThroughHover{false}`, Right/Middle/Double-click tags (`ClickBox2DRightClicked`, `ClickBox2DMiddleClicked`, `ClickBox2DDoubleClicked`), `UIMouseModifiers` (`Shift`/`Ctrl`/`Alt`), `topScrollTarget`, and `EffectiveClip2D`-aware hit-testing (respecting `unclipped == true`).
  - Add global `Component::UIInputContext` singleton (`topHoverEntity`, `topScrollTarget`, `capturedEntity`, `focusedEntity`, `activeModal`, `modifiers`, `pointerOverUI`, `pointerCapturedByUI`, `keyboardCapturedByUI`, `suppressHover`) and wire `FlyingCamera` / `CharacterCamera` to yield when `pointerOverUI` or `keyboardCapturedByUI` is true.
- **Responsive Anchoring (`UIAnchor.hpp`, `UIAnchorModule.hpp`):**
  - Implement `UIAnchorPreset` (`TopLeft`..`BottomRight`, `StretchTop`/`Bottom`/`Left`/`Right`/`All`), `UIAnchor` (`offset`, `size`, `pivot`, `matchParent`), `UIRect`, and `UILayoutItem` (`size`, `minSize`, `flexWeight`, `margin`, `visible`). Updates `Transform2D::position` and stretched sizes whenever viewport or parent bounds change.
- **Keyboard Focus & Navigation (`UIFocus.hpp`, `UIFocusModule.hpp`):**
  - Implement `Component::UIFocusable` (`tabOrder`, `enabled`, `showFocusRing`), `Tab`/`Shift+Tab` cycling scoped to active window/modal, `Escape` blur, `Enter`/`Space` activation, and an animated Pass 2 SDF focus ring (`z = +4`).
- **Micro-Interaction Tweening (`UITween.hpp`, `UITweenModule.hpp`):**
  - Implement `Component::UITween` supporting one-shot and looping eased transitions (`EaseOutCubic`, `EaseOutBack`, `EaseInOutQuad`, `Exponential`) on position, scale, color, and alpha.
- **Refined `UIButton` (`UIButton.hpp`, `UIButtonModule.hpp`):**
  - Migrate to non-destructive owned-part `UIButtonState` (removing blind `e.children(destruct)`).
  - Add `UIStateStyle` smooth exponential transitions (zero callback boilerplate), `iconTexture`/`iconKind`, `hotkeyText` (top-right), `badgeText` (bottom-right), `clickShape` (`Rect`/`Circle`/`Hexagon`), `onRightClicked(entity, modifiers)`, `onDoubleClicked(entity)`, modifier-aware `onClicked`, and `UIFocus` keyboard activation.
  - Retain full backwards compatibility with `main19.cpp`.
- **Flecs Safety:** `UIButton::OnSet` applies initial surface values directly when constructing `Mesh2D`/`Transform2D` leaves; per-frame smoothing system mutates cached leaf handles only via guarded `try_get` / `is_alive()` checks.

#### 2.] Example — `examples/main23.cpp` (Responsive HUD Primitives, Hit-Testing, Focus & Tweens)
- Responsive HUD anchored to all screen edges/corners via `UIAnchor` (resizing the window dynamically repositions corner widgets and resizes `StretchTop`/`StretchBottom` bars).
- Interactive `UIButton` showcase: `Momentary`, `Toggle`, `Radio` group, `Hold`, plus `ClickShape::Circle` and `ClickShape::Hexagon` buttons with `iconKind`, `hotkeyText`, and `badgeText`, all using declarative `UIStateStyle` with zero manual styling callbacks.
- Overlapping `UIPanel` / `UIButton` occlusion test proving top-most Z hover, `blockPointer` vs `passThroughHover`, and a live status `UILabel` logging Left/Right/Middle/Double-click + `Shift`/`Ctrl`/`Alt` modifiers and `UIInputContext::pointerOverUI`.
- Full keyboard navigation demo (`Tab` / `Shift+Tab` / `Enter` / `Escape`) with animated SDF focus rings, plus buttons that trigger `UITween` scale-pop, slide-in, and fade-out animations.
- Verification: `examples/main19.cpp` also builds and runs cleanly without regressions.

---

### Phase 3: Layout (`UIStack`), Core Form Controls (`UIToggle`, `UISlider`, `UIKeybindCapture`) & Refined `UITextInput`

#### 1.] Implementation
- **Flex Layout Container (`UIStack.hpp`, `UIStackModule.hpp`):**
  - Implements `UIStack` (`Horizontal`, `Vertical`, `WrapHorizontal`, `WrapVertical`, `size`, `padding`, `spacing`, `alignItems`, `justifyContent`, `clipOverflow`, `itemCount`, `createItem`, `items`, `addItem`, `removeItem`, plus direct `UILayoutItem` children under `state.content`).
  - Owned-part `UIStackState` with `layoutDirty` flag.
  - **Flecs Safety:** `OnSet` spawns `background`, `clip`, `content`, and `slots` and invokes `createItem`/`items[i]`, then sets `state.layoutDirty = true` **without** calling `layoutChildren()` or reading `.get<Transform2D>()` / `.children(...)` inside `OnSet`. The `UIStack layout` system performs initial layout and per-frame zero-rebuild auto-reflow once deferred commands have flushed.
- **Boolean Control (`UIToggle.hpp`, `UIToggleModule.hpp`):**
  - `UIToggleStyle::Checkbox` (SDF checkmark), `Switch` (smoothly sliding glowing pill knob), and `Radio`; owned-part `UIToggleState`, `enabled`, `label`, `smoothTime`, `onChanged(entity, bool)`, `UIFocus` support.
- **Numeric Slider (`UISlider.hpp`, `UISliderModule.hpp`):**
  - Continuous or stepped (`step > 0` + SDF `showTicks`), click-to-jump, drag, mouse-wheel nudge, focused arrow-key nudge, Pass 2 knob glow, formatted `readout` (`formatValue`), `onChanged` & `onChangeCommitted`.
- **Keybind Capture (`UIKeybindCapture.hpp`, `UIKeybindCaptureModule.hpp`):**
  - Displays current binding (`"Ctrl + Shift + E"`, `"Mouse Right"`, `"Unbound"`), enters `listening` state with pulsing SDF glow and `UIInputContext::keyboardCapturedByUI = true`, captures next key/mouse + `UIMouseModifiers`, runs `onConflict` validation, invokes `onBound(entity, binding)`, `Escape` cancels, `Backspace`/`Delete` clears.
- **Refined `UITextInput` (`UITextInput.hpp`, `UITextInputModule.hpp`):**
  - Non-destructive owned-part `UITextInputState`.
  - Adds `placeholder`, `maskChar` (`'*'`), `charFilter` (`Any`, `Integer`, `Float`, custom predicate), `showSearchIcon`, `showClearButton`, exact `FontPackage::measureText` click-to-place caret & horizontal scroll tracking, `UIFocus` integration, and GLFW clipboard (`Ctrl+C`/`Ctrl+V`/`Ctrl+A`).
  - Retains full backwards compatibility with `main20.cpp`.

#### 2.] Example — `examples/main24.cpp` (Flex Layout & Interactive Form Controls Lab)
- Showcases `UIStack` in all 4 directions (`Horizontal`, `Vertical`, `WrapHorizontal`, `WrapVertical`) with mixed `UILayoutItem` sizes and `flexWeight` distribution (e.g. `[UILabel 180px] [UISlider flex=1] [Reset UIButton 36px]`), plus dynamic `addItem`/`removeItem` buttons demonstrating instant reflow.
- Showcases `UIToggle` (`Checkbox`, `Switch`, `Radio` group), continuous and stepped `UISlider`s with ticks and custom formatted readouts (`"75%"`, `"144 FPS"`), `UITextInput` variants (standard, searchable with icon + `×` clear button, password masked, integer/float filtered, long horizontal-scrolling text with click-to-caret and clipboard copy/paste), and a 4-row `UIKeybindCapture` panel with live duplicate-binding conflict highlighting.
- Verification: `examples/main20.cpp` also builds and runs cleanly without regressions.

---

### Phase 4: Overlays (`UIPopup`, `UIContextMenu`, `UIModal`, `UITooltip`), Selection Controls (`UIDropdown`, `UIStepper`, `UISegmentedControl`), `UITabContainer` & `UICollapsible`

#### 1.] Implementation
- **Popups, Context Menus & Modals (`UIPopup.hpp`, `UIPopupModule.hpp`):**
  - **`UIPopup`:** `Layer::Popup` (`35,000+`), `Clip2DMode::Unclipped`, screen-point or target-entity anchoring with automatic screen-edge flip/clamp, `dismissOnOutsideClick`, `ignoreAnchorOutsideClick` (crucial when `UIPopup Update` runs before `UIButton click`: prevents clicking an anchor trigger such as a `UIDropdown` header from dismissing the popup and immediately re-opening it on the same frame with a 1-frame flicker), `isPointInsideExtra` (lets cascading submenus extend the parent popup's valid hit region so clicking a submenu item never prematurely dismisses the parent menu), `dismissOnEscape`, generic `createContent(slot)`.
  - **`UIContextMenu`:** Built on `UIPopup` + `UIStack` (`label`, `icon`, `shortcutHint`, `enabled`, `isSeparator`, `onSelect`, nested cascading `subItems`), plus helper `Lu::UI::openContextMenu(world, cursorPos, items)`. Submenus compute explicit side-by-side placement (`autoFlip = false` on the child `UIPopup`: open right touching the trigger row's right edge when space exists, else flip left; align the first row flush with the trigger row if it fits below, otherwise align the last row flush with the trigger row), propagate `onClosed` up the menu tree on selection, and close immediately on hover-out via `UIContextMenu Submenu Hover` checking both `activeSubTrigger` and recursive `isPointInContextMenuTree(...)`.
  - **`UIModal`:** Full-screen Pass 2 translucent scrim (`Layer::Modal`, `z = 50000`, `blockPointer = true`, sets `UIInputContext::activeModal`) cleanly dimming all lower-Z opaque panels and text + centered `UIPanel` + title + generic `createContent(slot)` + action buttons + `dismissOnEscape` + auto-revert countdown (`countdownSeconds`, `onTimeout`).
- **Tooltips — Core & Rich Generic Content (`UITooltip.hpp`, `UITooltipModule.hpp`):**
  - Attach `Component::UITooltip` to any entity with/owning a `ClickBox2D`: simple mode (`title`, `subtitle`, `body`, `accentColor`, auto-sized via `measureText`) and rich generic mode (`createContent(root)`), `delay`, hosted by `UITooltipHost` singleton in `Layer::Tooltip` (`45,000+`) with `Clip2DMode::Unclipped` and integer-pixel-snapped (`glm::round`) screen-edge flip/clamp.
- **Selection Controls (`UIDropdown.hpp`, `UIDropdownModule.hpp`):**
  - **`UIDropdown`:** Trigger `UIButton` (selected label + flipping SDF chevron) + unclipped `UIPopup` (`ignoreAnchorOutsideClick = true` so clicking the trigger row when open cleanly toggles it closed) containing a list of option rows (`options` or generic `createOption`), `maxPopupHeight`, optional `searchable` `UITextInput` filter header, `autoFlipUp`, `onSelected`.
  - **`UIStepper`:** Left/Right SDF chevron buttons + centered value label + `wrapAround`.
  - **`UISegmentedControl`:** Joined half-rounded/square SDF buttons with smoothly sliding SDF selection pill (`Radio` semantics).
- **Tabbed & Collapsible Containers (`UITabContainer.hpp`, `UITabContainerModule.hpp`, `UICollapsible.hpp`, `UICollapsibleModule.hpp`):**
  - **`UITabContainer`:** `Top`/`Bottom`/`Left`/`Right` tab bar (`UIButton`s + animated SDF active indicator), `pageHost` with `Clip2D(Intersect)`, `keepPagesAlive{true}` (hides inactive pages without destroying scroll/input state) vs destroy-on-switch, generic `createContent`/`createTabHeader`.
  - **`UICollapsible`:** Header `UIButton` + rotating SDF chevron + badge + `Clip2D(Intersect)` body smoothly easing `0 <-> contentHeight`, updating `UILayoutItem::size.y` every frame so parent `UIStack` / `UIScrollList` reflows smoothly.
- **Flecs Safety:** `UITabContainer` and `UICollapsible` set initial indicator colors/positions locally before `.set(...)` and defer active-page syncing and content-height auto-measurement to their `world.system<...>()` — never reading back `indicatorMesh.get<Mesh2D>()` or `tabButtons[i].try_get_mut<UIButton>()` inside `OnSet`.

#### 2.] Example — `examples/main25.cpp` (Complete AAA Settings Menu Showcase)
- Full AAA Settings Menu shell (`UITabContainer` with `tabPlacement = Left`: *Graphics*, *Audio*, *Controls*, *Gameplay*, *Interface*).
- Each tab hosts `UICollapsible` groups containing `UIStack` rows of `UILabel` + `UIDropdown` (searchable resolution/audio-device picker), `UIStepper` (quality presets), `UISegmentedControl` (window mode), `UISlider` (FOV/volume/HUD scale), `UIToggle` (`Switch`/`Checkbox`), `UIKeybindCapture`, and `UITextInput` — every control wired with hover `UITooltip`s (both simple and rich generic `createContent` cards).
- Backed by a live `SettingsModel` (`defaults` / `committed` / `current` snapshots + entity handles for all 18 controls) so `Revert`, `Apply -> Revert Now`, `Apply -> 15s countdown timeout`, `Escape`, and Context Menu actions (*Reset Active Tab*, cascading *Quick Presets* submenu) genuinely restore or update every live widget via zero-rebuild component mutations, while `Apply -> Keep Changes` commits the snapshot.
- Includes a live 4-theme switcher (`ArcaneObsidian` / `ImperialGold` / `GrimIron` / `TacticalSlate`).

---

### Phase 5: Data Visualization Gauges (`UIProgressBar`, `UIRadialGauge`) & `UIToastStack`

#### 1.] Implementation
- **Linear & Radial Gauges (`UIGauge.hpp`, `UIGaugeModule.hpp`):**
  - **`UIProgressBar`:** Owned-part `UIProgressBarState` (`background`, `trail`, `fill`, `text`), powered by `mesh2d_ui_progress.frag`. Supports `value` (`0..1`), slower-easing damage/heal delta bar (`trailSmoothTime`), `fillColor`/`fillEndColor`/`trailColor`, vertical `segments` dividers (e.g. 100-HP ticks), diagonal `shimmerSpeed`, leading-edge glow, and formatted `label`.
  - **`UIRadialGauge`:** Owned-part `UIRadialGaugeState` (`back`, `radial`, `frame`, `text`), powered by `mesh2d_ui_progress.frag`. Supports `RadialMode::Ring` (angular sweep + rounded endcaps), `RadialMode::LiquidOrb` (dual-sine animated meniscus + fresnel rim + top gloss), and `RadialMode::CooldownSweep` (clockwise translucent dark sector + glowing leading arm, composable directly on top of a `UIButton`).
- **Notification Stack (`UIToastStack.hpp`, `UIToastStackModule.hpp`):**
  - Anchored stack (`Layer::Toast` or `Layer::HUD`) supporting:
    - **Banner Toasts:** Slide-in/fade-out via `UITween`, icon + title + body + auto-expire SDF progress bar.
    - **Circular Strategy Badges:** *Civ VI*-style right-side circular alerts with hover-expand pill, left-click action callback, and right-click dismiss.
- **Flecs Safety:** Live value/progress/meniscus updates mutate only cached `Mesh2D` params and `Text2D` text in systems; `UIToastStack` spawns/removes toast entities cleanly via queued push/dismiss operations in its system pass.

#### 2.] Example — `examples/main26.cpp` (Combat Gauges, Cooldowns & Notifications Showcase)
- Interactive HUD showcasing `UIProgressBar`s (Health with damage-lag trail & 10-segment ticks, Mana with shimmer, Cast bar, XP bar) with test buttons (*Damage -18%*, *Heal +25%*, *Start Cast*).
- `UIRadialGauge` showcase: large *Path of Exile*-style `LiquidOrb` Life & Mana globes, a *Civ VI*-style `Ring` Next-Turn wheel, and an action bar of 6 `UIButton`s composed with `UIRadialGauge(CooldownSweep)` overlays triggered by clicking or pressing keys `1–6`.
- `UIToastStack` controls to push timed Banner Toasts (info/success/warning/danger) and Circular Strategy Alert Badges (hover to expand, left-click to act, right-click to dismiss).

---

### Phase 6: AAA Tabbed Windows (`UIWindow`, `UIWindowManager`, Upgraded `UITabContainer`), Per-Tab Containers (`UIMultiLineTextField`, Refined `UIScrollMatrix`), Bulletproof Hierarchical Clipping & `UIDragDrop` Escape, and Comparison `UITooltip`

> [!IMPORTANT]
> **Lessons from Previous Phase 6 Attempt (Why These Upgrades Are Mandatory):**
> 1. **`AutoClip2D` Stripping Bug in Core 2D:** Previously, `Mesh2DModule` and `Text2DModule` wrote the auto-inherited ancestor clip directly into `Mesh2D::clip` / `Text2D::clip`, and then treated any subsequent `OnSet` with `mesh.clip.id() != 0` as an explicit manual override that **removed `AutoClip2D`**. Consequently, the first time `UIButton` hovered and updated its color via `.set<Mesh2D>(copy)`, `AutoClip2D` was permanently stripped — causing `UIDraggable`'s `Clip2DMode::Unclipped` escape to fail and leaving dragged inventory items clipped at the Inventory window border.
> 2. **Sibling `ClickBox2D` Fighting on Composed Entities:** Putting `UIButton` and `UIDraggable` on the same inventory slot spawned two sibling `ClickBox2D` entities at identical `WorldTransform2D::positionZ`. `ClickBox2DModule` picks a single `topClickCandidate` by `(positionZ, entityId)`, so whichever `ClickBox2D` had the higher entity ID stole 100% of clicks — making inventory items completely non-draggable whenever `UIButton`'s hit box won.
> 3. **Box-in-Box Window/Tab Clutter:** Embedding a framed `UITabContainer` (with disconnected floating `Secondary` buttons) inside a framed `UIWindow` and a framed `UIScrollMatrix`/`UIScrollList` created triple nested borders, wasted padding, and broken live resizing.

#### 1.] Implementation
- **Core Hierarchical Clipping Permanence (`src/core/component/Clip2D.hpp`, `src/core/modul/Clip2DModule.hpp`, `Mesh2DModule.hpp`, `Text2DModule.hpp`):**
  - **Separate Manual Override from Auto-Resolved Clip (`Component::ResolvedClip2D { flecs::entity clip; }`):**
    - `Mesh2D::clip` and `Text2D::clip` remain strictly **user-authored manual overrides** (`id == 0` = inherit automatically from hierarchy). `Mesh2DModule`, `Text2DModule`, and `Clip2DModule` **NEVER** overwrite `Mesh2D::clip` or `Text2D::clip`.
    - When `mesh.clip.id() == 0` (the default for every UI widget), the leaf keeps `Component::AutoClip2D` **permanently** across all runtime `.set<Mesh2D>(...)` / `.set<Text2D>(...)` color, param, or text mutations, and stores its inherited GPU clip entity in `Component::ResolvedClip2D`.
    - `EcsRequest::CreateMesh2D` and `EcsRequest::CreateText` send `(mesh.clip.id() != 0) ? mesh.clip.id() : resolvedClip.id()`.
    - Adding, changing (`Intersect` / `Override` / `Unclipped`), or removing a `Clip2D` on any ancestor — or reparenting an entity under a new `flecs::Parent` — marks `Clip2DSubtreeDirty`. In `EcsEffectiveClip2D` (running before `EcsRequestVisual2D`), `Clip2DModule` propagates `EffectiveClip2D` top-down and rebinds `ResolvedClip2D` + flags `Mesh2DGpuDirty`/`Text2DGpuDirty` on every `AutoClip2D` descendant in the **exact same frame**.
    - **Guarantee:** Setting `Clip2D{.mode = Clip2DMode::Unclipped}` on a single dragged item entity makes **every** visual part of that item (glow, body, icon, rarity border, stack count text, cooldown sweep) immediately render unclipped outside its `UIScrollMatrix`, `UITabContainer`, and `UIWindow`, while all sibling non-dragged items remain cleanly clipped by the viewport!

- **AAA 3-Zone Movable/Resizable Windows (`UIWindow.hpp`, `UIWindowModule.hpp`):**
  - Uses the mandatory Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + single multi-term `OnRemove` observer.
  - Owned-part `UIWindowState` (`shadow`, `focusAura`, `frame`, `blocker`, `titleBar`, `titleIcon`, `titleLabel`, `titleBadge`, `headerActions`, `collapseBtn`, `closeBtn`, `headerDivider`, `contentClip`, `content`, `footerDivider`, `footer`, `resizeGrip`).
  - **Cohesive AAA Visual Anatomy (Zero Box-in-Box Clutter):**
    - **Elevation & Focus Feedback:** Pass 2 soft directional drop shadow (`mesh2d_ui_soft.frag`) + subtle outer accent aura & brighter 1 px header accent hairline when the window is the active focused window in `UIWindowManager` (unfocused windows subtly dim their header rim so depth hierarchy is immediately legible).
    - **Integrated Header Bar (`titleBarHeight = 38px`):** Distinct top-rounded/chamfered header strip matching `UITheme::windowFrame.shapeKind`, 1 px bottom hairline divider, optional left SDF icon (`titleIconKind`), crisp title + optional subtitle/badge pill (e.g. `"14 / 30"`), full-width drag-to-move hit region, and right-aligned ghost icon controls (`collapsible` chevron, `closable` `×`, plus optional `createHeaderActions`).
    - **Recessed Content Area (`contentClip` + `content`):** Cleanly inset with `contentPadding` and `Clip2D(Intersect)`. Supports Pass 1 opaque (`windowFrame`) or Pass 2 frosted-glass (`panelGlass`) frames.
    - **Optional Docked Footer Bar (`footerHeight` + `createFooter(footerSlot, footerSize)`):** Clean bottom status/action strip separated by a 1 px hairline (e.g. currency + *Sort* button in Inventory, Gear Score in Paperdoll, or `UITextInput` composer in Chat), with the SDF `GripDots` `resizeGrip` tucked cleanly into the bottom-right corner so it never overlaps scrollbars or content.
    - **Live Resize Propagation:** Dragging `resizeGrip` (clamped to `minSize` / `maxSize` and optional `clampToScreen`) updates `frame`, `titleBar`, `contentClip`, `footer`, and `UIRect` smoothly with zero widget teardown, fires `onResize(window, newContentSize)`, and automatically resizes a direct child `UITabContainer` / `UIScrollMatrix` / `UIScrollList` / `UIMultiLineTextField` / `UIStack` carrying `fillParent`!
  - **`UIWindowManager` (Singleton):** Clicking anywhere on a `UIWindow` (frame, title bar, or any descendant widget) promotes its `positionZ` into `Layer::ActiveWindow` and re-stacks sibling windows cleanly with `Layer::WindowStride` (`200`). Supports `closeOnEscape` and `visible` toggle.

- **AAA Integrated Tab Strip & Chromeless Window Mode (`UITabContainer.hpp`, `UITabContainerModule.hpp`):**
  - Upgrade `UITabContainer` so it looks unmistakably AAA both standalone and fused seamlessly inside a `UIWindow`:
    - **`UITabStyle` enum:**
      - `Attached` (AAA Folder/Window Tabs): Active tab fuses flush into the recessed content well (`TopRoundRect` / `LeftRoundRect` with its inner seam opened into the page surface, glowing 2.5 px top/leading accent edge, elevated active fill), while inactive tabs sit muted along a shared 1 px hairline rail — **zero disconnected floating-button gaps**.
      - `Underline` (Clean Modern / Chat / Inspector Tabs): Borderless ghost headers flush along a 1 px hairline with a smoothly sliding glowing SDF accent bar and subtle hover tint — ideal for Pass 2 frosted-glass Chat windows.
      - `Pill` (Segmented Header Tabs): Recessed pill rail with a smoothly sliding elevated pill behind the active tab.
    - **`chromeless` / `insetContentWell` Styling:** When embedded inside a `UIWindow`, `useThemePanel = false` + `insetContentWell = true` omits the redundant outer panel border and renders a single crisp **recessed content well** (`gradient < 0`, slightly darker inner surface + 1 px hairline) directly beneath the tab strip.
    - **Live Resize Sync:** Updating `UITabContainer::size` (e.g. from parent `UIWindow` resize) recalculates `tabBar`, `pageOrigin`, `contentSize`, `appliedPageClip`, and propagates `contentSize` to active/built tab containers via `onPageResized` / `fillParent` without destroying tab state!

- **Standardized Per-Tab "Container" Suite (Plug-and-Play Tab Bodies):**
  Every tab in `UITabContainer` receives `(flecs::entity pageSlot, glm::vec2 contentSize)` and can host **any** container with unified recessed-well styling, thin theme-styled scrollbars, and `UIInputContext::topScrollTarget` wheel occlusion:
  1. **`UIMultiLineTextField` (`UIMultiLineTextField.hpp`, `UIMultiLineTextFieldModule.hpp` — New in Phase 6):**
     - Uses Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + owned-part `UIMultiLineTextFieldState` (`background`, `viewport` `Clip2D(Intersect)`, `content`, `lineEntities`, `caret`, `scrollbarTrack`, `scrollbarThumb`, `scrollHit`).
     - **Rich Read-Only Log Mode (`readOnly = true`):** Multi-entry styled scrollable log (`entries` with per-entry optional timestamp, colored channel badge/prefix, body text, automatic `FontPackage::measureText` word-wrapping, `maxEntries` ring buffer, `appendEntry(...)` zero-rebuild live append, smart `autoScrollToBottom` that pauses when the user scrolls up and resumes at the bottom). Ideal for **Tabbed Chat** (*General*, *Combat*, *Guild*), quest lore, or diagnostic logs.
     - **Editable Multi-Line Text Mode (`readOnly = false`):** Full multi-line text editor (`Enter` inserts `\n`, `Up`/`Down`/`Left`/`Right`/`Home`/`End`, `Backspace`/`Delete`, `Ctrl+C`/`Ctrl+V`/`Ctrl+A` clipboard, click-to-place caret across wrapped lines, `placeholder`, `UIFocus` integration, smooth vertical auto-scroll tracking the caret). Ideal for **Journal / Notes / Macro Editor** tabs.
  2. **Refined `UIScrollMatrix` (`UIScrollMatrix.hpp`, `UIScrollMatrixModule.hpp`):**
     - Migrated to Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System, non-destructive owned-part `UIScrollMatrixState`, and `UITheme` defaults (`UITheme::slot` recessed sockets + `scrollTrack`/`scrollThumb` — zero manual pipeline boilerplate).
     - Adds `UIMatrixMode::Flow` (compacts on add/remove) vs `UIMatrixMode::FixedSlots` (fixed `rows × columns` grid where every cell always renders a recessed empty slot socket with an active `UIDropZone`, and occupied cells hold draggable items — dragging an item out leaves a clean empty drop-ready socket behind!).
     - Adds multi-cell item spans (`glm::uvec2 span{1, 1}` + `canPlace(row, col, span)` occupancy queries + live green/red multi-cell footprint highlight during drag), virtualization for giant grids (e.g. 576-cell quad stash), edge auto-scroll when dragging near top/bottom viewport margins, and `UIInputContext::topScrollTarget` wheel routing (preventing wheel events from leaking through overlapping windows).
  3. **`UIScrollList` Tab Compatibility (`UIScrollListModule.hpp`):**
     - Wire `UIScrollList` wheel handling to respect `UIInputContext::topScrollTarget` and `UITheme` scrollbar defaults so `UIScrollList`, `UIScrollMatrix`, and `UIMultiLineTextField` share identical AAA aesthetics and input hygiene across sibling tabs.

- **Refined `UIDragDrop` (`UIDragDrop.hpp`, `UIDragDropModule.hpp`):**
  - Migrated to Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + `UITheme` defaults.
  - **Cooperative Hit-Box Sharing (Fixes Non-Draggable Composed Items):** When `UIDraggable` is attached to an entity that already owns a `UIButtonState::hit` (or sibling interactive `ClickBox2D`), `UIDragDrop` **shares** that `ClickBox2D` instead of spawning a competing same-Z `ClickBox2D`! Below `dragThreshold`, normal left-click, right-click (`UIContextMenu`), double-click, and hover (`UITooltip`) work seamlessly on `UIButton`; once cursor movement exceeds `dragThreshold`, `UIDragDrop` promotes the press to an active drag, sets `cbState.suppressHover = true`, and suppresses `UIButton`'s release `onClicked` so dropping an item never misfires a button click.
  - **Bulletproof `escapeClipOnDrag{true}` for `UIDragMode::Move`:**
    - On drag start: saves any pre-existing `Clip2D` on the dragged entity, attaches `Clip2D{.mode = Clip2DMode::Unclipped}`, computes relative `local.positionZ = (dragLayer > parentWorldZ) ? (dragLayer - parentWorldZ) : 0u` so the entity's **world** `positionZ` lands cleanly in `Layer::DragLayer` (`40,000`) regardless of parent window Z, and triggers `Clip2DSubtreeDirty` so every `AutoClip2D` descendant renders completely unclipped outside its `UIScrollMatrix`/`UITabContainer`/`UIWindow` on the exact same frame!
    - On drop, cancel (`Esc`), revert, disable, or removal: cleanly removes the temporary `Clip2D` (or restores the saved one), restores `startLayer`, and triggers `Clip2DSubtreeDirty` so the item immediately re-enters its container's clip!
  - **`EffectiveClip2D`- & Modal-Aware `UIDropZone` Hit-Testing:** Queries `const Component::EffectiveClip2D*` (respecting `eff->unclipped`) instead of raw `Clip2D*`, enforces `UIInputContext::activeModal` Z-floor, and honors top-most `UIWindow` Z-occlusion (cannot drop onto a zone occluded by a higher-Z window).
  - Passes `UIMouseModifiers` into `onDragStart` and `onDrop`, triggers edge auto-scrolling near `UIScrollMatrix`/`UIScrollList` margins, adds `onDropOutside(draggable, cursorPos)`, and renders a glowing SDF reorder insertion bar when dragging inside `UIStack`/`UIScrollList`.

- **Comparison Tooltips (`UITooltip.hpp`, `UITooltipModule.hpp`):**
  - Adds `createCompareContent(compareRoot)` rendered as a side-by-side second card by `UITooltipHost` when `Shift`/`Alt` is held (auto-flipping left/right as a unified pair so neither card clips off-screen, integer-pixel snapped via `glm::round`).

- **Flecs Safety:** All Phase 6 modules (`UIWindow`, `UIMultiLineTextField`, refined `UIScrollMatrix`, refined `UIDragDrop`) strictly follow Section 2's Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + single multi-term `OnRemove` observer, with zero read-after-write inside observers/deferred systems and zero re-entrant `OnSet` loops.

#### 2.] Example — `examples/main27.cpp` (AAA *World of Warcraft*-Style MMORPG HUD, Tabbed Windows, Inventory & Chat Showcase)
Designed with clean visual hierarchy, generous spacing, zero box-in-box clutter, responsive `UIAnchor` layout, and a live `1–4` theme switcher (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`):
- **Unit Frame (Top-Left, `UIAnchor::TopLeft`):** Compact hero plate (`UIPanel`) with circular portrait (`Mesh2D::extra` rarity rim), `UIProgressBar` Health (damage-lag trail + segments) & Mana (shimmer), and active buff icons (`UIRadialGauge` cooldown sweeps).
- **12-Slot Action Bar (Bottom-Center, `UIAnchor::BottomCenter`):** Each slot composes `UIButton(hotkeyText)` + `UIDraggable(Ghost)` + `UIDropZone(Spell|Item)` + `UIRadialGauge(CooldownSweep)` + `UITooltip` on a single entity (keys `1–6` trigger cooldown sweeps; dragging bag consumables onto slots binds them live).
- **Movable/Resizable Multi-Tab Inventory `UIWindow` (Right):**
  - Integrated header (`"INVENTORY"`, slot usage pill, collapse & close buttons), docked footer (Gold/Silver/Copper readout + *Sort* button + corner `resizeGrip`), and a chromeless **`UITabContainer(UITabStyle::Attached)`** hosting 3 distinct container tabs:
    - **Tab 1 — *Backpack* (`UIScrollMatrix`, `FixedSlots` 5×6):** Recessed slot sockets, rarity-bordered item icons + stack badges, and a compact search `UITextInput` filter bar. Dragging any item in `Move` mode (`escapeClipOnDrag = true`) glides **completely unclipped** out of the Inventory window border across the screen onto the Paperdoll Equipment window (while all other bag items remain cleanly clipped by the scroll viewport!) and leaves an empty drop-ready socket behind — or snaps cleanly back inside the clip on miss.
    - **Tab 2 — *Stash* (`UIScrollMatrix`, `FixedSlots` 6×8 with multi-cell `span` items):** `2×2` Plate Cuirass, `1×3` Greatsword, `2×1` Warbelt with green/red multi-cell footprint drop preview and smooth edge auto-scroll.
    - **Tab 3 — *Quests* (`UIScrollList`):** Clean scrollable active-quest list demonstrating seamless `UIScrollList` composition inside the same tabbed window shell.
- **Movable Paperdoll Equipment `UIWindow` (Center-Left):**
  - Central hero crest & live stat summary (`Item Level`, `Armor`, `Attack Power`, `Crit %` updated dynamically when gear changes) flanked by typed `UIDropZone` slots (`Head`, `Chest`, `Weapon`, `Offhand`, `Ring`, `Trinket`).
  - Supports bidirectional drag-and-drop with Inventory (green accept glow / red incompatible-slot reject feedback), right-click `UIContextMenu` (*Equip / Unequip / Link in Chat / Destroy*), `Shift`/`Alt` side-by-side **Comparison `UITooltip`** comparing hovered bag items against currently equipped gear, and dropping outside any window (`onDropOutside`) opens a `UIModal` destroy confirmation!
- **Translucent Frosted-Glass Tabbed Chat & Notes `UIWindow` (Bottom-Left):**
  - Pass 2 frosted-glass window with **`UITabContainer(UITabStyle::Underline)`** showcasing **`UIMultiLineTextField`** in both modes:
    - **Tab 1 — *General*** & **Tab 2 — *Combat Log***: Read-only rich `UIMultiLineTextField` logs with colored channel tags, timestamps, word-wrap, and live equip/ability/loot event output.
    - **Tab 3 — *Notes***: Editable `UIMultiLineTextField` scratchpad with multi-line typing, arrow-key navigation, clipboard copy/paste, and scrolling.
  - Docked footer `UITextInput` composer (`onSubmit` appends directly to the active chat channel).
- **Window Stacking & Live Resize Verification:** Clicking any `UIWindow` promotes it cleanly via `UIWindowManager`; dragging any corner `resizeGrip` reflows the window's `UITabContainer` and inner `UIScrollMatrix`/`UIScrollList`/`UIMultiLineTextField` live with zero flicker or state loss.
- Verification: `examples/main21.cpp` also builds and runs cleanly without regressions.

---

### Phase 7: Spatial Graphs, AAA Skill Trees & Grand-Strategy UI Architecture (Split into 7.0, 7.1 & 7.2)

> [!IMPORTANT]
> **Architectural Guardrails Carried Forward from Phase 6 (Mandatory Across 7.0, 7.1 & 7.2):**
> 1. **Single-Source-of-Truth Input State (No One-Way Flag Latches):** Never OR a persistent context flag with itself (e.g. `ctx.suppressHover = cbState.suppressHover || ctx.suppressHover`, which permanently latched hover/tooltips off after the first drag in Phase 6). Every transient capture/suppression flag (`suppressHover`, `UICanvas` pan capture, `UITooltip` lock stack, `UISplitPane` divider drag) must have one authoritative owner and explicit reset paths on release, cancel, disable, and entity removal.
> 2. **Cooperative `ClickBox2D` Layering (No Same-Z Sibling Fighting):** Backdrop pan/scroll hit-boxes (`UICanvas`, `UIScrollList`, `UITable`, `UITreeView`) must never fight interactive child widgets (`UIButton`, `UIDraggable`, `UIDropZone`). Use `passThroughHover = true, blockPointer = false, isScrollTarget = true` for scroll targets, and place `UICanvas`'s pan hit-box at lower `positionZ` than `nodeLayer` so clicking nodes or dragging socketable items works cleanly while dragging empty canvas (or middle-mouse anywhere) pans smoothly.
> 3. **Permanent `AutoClip2D` + `ResolvedClip2D` & `UIFillParent`:** All Phase 7 widgets keep `Mesh2D::clip == 0` / `Text2D::clip == 0` so `ResolvedClip2D` rebinding works across runtime mutations, query `EffectiveClip2D*` (respecting `unclipped`), and honor `Component::UIFillParent` so `UICanvas`, `UIScrollList`, `UITable`, `UITreeView`, `UISplitPane`, `UISkillTree`, and `UITechTree` resize live inside `UIWindow`, `UIDrawer`, and `UITabContainer` without losing pan/zoom/scroll/selection state.
> 4. **AAA Editable & Interactive Completeness:** Never ship half-wired interactive controls. Every Phase 7.0–7.2 control must feel complete and responsive under mouse, wheel, drag, and keyboard input.

---

#### Phase 7.0: Shared Spatial Canvas, SDF Graph Connectors & Graph Topology Core (Completed — Shared Foundation for 7.1 & 7.2)

Phase 7.0 delivers every spatial, graph-rendering, and graph-traversal primitive required by **both** the general AAA Skill Tree library (Phase 7.1) and Civ VI / VII-grade Tech/Civic trees and complex strategy views (Phase 7.2).

##### 1.] Implementation
- **Hierarchy-Aware Scroll Occlusion (`ClickBox2DModule.hpp`):**
  - Fixed `topScrollTarget` occlusion so higher-Z blocking children *inside* a scroll container or `UICanvas` (`topBlocking` descending from `topScroll.parent()`) never clear `topScrollTarget` — keeping wheel zoom-to-cursor working smoothly while hovering nodes, while higher-Z external `UIWindow`s / `UIPopup`s still cleanly occlude scrolling behind them.
- **Pan & Zoom Spatial Viewport (`UICanvas.hpp`, `UICanvasModule.hpp`, `mesh2d_ui_soft.frag`):**
  - Uses Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + single multi-term `OnRemove` observer.
  - Owned-part `UICanvasState` (`background`, `gridMesh`, `scrollHit`, `panHit`, `viewport` `Clip2D(Intersect)`, `world` `Transform2D` with `position = pan` & `scale = {zoom, zoom}`, `backdropLayer`, `edgeLayer`, `nodeLayer`, `overlayLayer`).
  - Smooth drag-pan (left-drag on empty canvas via low-Z `panHit` or middle-drag anywhere inside viewport) & wheel zoom-to-cursor routed strictly via `UIInputContext::topScrollTarget` (`minZoom`, `maxZoom`, `zoomStep`, `smoothTime`, `contentBounds`, optional `lockPanX`/`lockPanY` for horizontal-only timelines/trees).
  - Single-draw procedural SDF backdrop (`mesh2d_ui_soft.frag` `kind == 24`: `Cartesian`, `Dotted`, and `Constellation` radial rings + origin axes), `focusOn(canvasPos, targetZoom)` & `fitBounds(minPos, maxPos, minZoom, maxZoom, padding)` smooth camera fly-to, `screenToCanvas` / `canvasToScreen`, `visibleCanvasBounds()` culling helper, `onViewportChanged(canvas, pan, zoom)` callback, and `UIFillParent` live resize.
  - **`Component::UILodVisibility`:** Declarative zoom-range visibility (`minZoom`, `maxZoom`) that cleanly hides/shows fine node labels, rank pills, or cluster titles via `Clip2D(Override)` without destroying or rebuilding entities.
- **Analytical SDF Graph Connectors (`UIGraphEdge.hpp`, `UIGraphEdgeModule.hpp`):**
  - Uses Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + owned-part `UIGraphEdgeState` (and skips `UIGraphEdgeDirty` on subsequent `OnSet` once built, so runtime curve/state/arrowhead changes never tear down the quad).
  - Connects any two entities (`from`, `to`, `fromOffset`, `toOffset`, `autoCenterEndpoints`) or explicit canvas anchor points with `UIEdgeCurve` (`Straight`, `QuadraticBezier`, `OrthogonalH`, `OrthogonalV`), `curveBend`, `thickness`, `scaleThicknessWithZoom`, `UIEdgeVisualState` (`Locked` dashed, `Available`, `Allocated`, `Highlighted`, `PathPreview`, `Dimmed` — animated energy pulse + soft outer aura via `mesh2d_ui_edge.frag`), and directional `arrowHead` with **`startInset`, `endInset`, `autoTrimArrowToBounds{true}`, and `arrowRimGap{3.f}`** so arrowheads automatically trim to each target node's outer `UIRect` border (elliptical for circles/hexes, rectangular for orthogonal/card nodes) instead of hiding behind opaque node bodies.
  - Computes the tight zoom-aware bounding quad and tracks live `from`/`to` movement automatically in its `OnUpdate` system pass (never assuming `from`/`to` `WorldTransform2D`s exist inside `OnSet`).
- **Shared Graph Topology, Pathfinding & Reachability Engine (`UIGraphTopology.hpp`):**
  - Lightweight, UI-agnostic graph utility inside `UIModule` shared by `UISkillTree` (Phase 7.1) and `UITechTree` (Phase 7.2):
    - Undirected and directed adjacency indexing (`UndirectedConnected`, `AllPrerequisites`, `AnyPrerequisite`), multi-root reachability (`isAvailable`, `computeAvailable`), shortest-path & topological prerequisite-chain resolution (`findShortestPath`, `collectPrerequisiteChain`).
    - Safe removal / orphan-detection (`canRemoveWithoutOrphans`, `collectDependentSubgraph`) so refunding a node or cancelling a queued tech never strands disconnected subgraphs.
    - Normalized case-insensitive text/tag search matching (`matchNodes`) with hit-cycling support for camera fly-to.
- **Flecs Safety:** `UIGraphEdge` computes bounding quads and tracks endpoint transforms strictly in `OnUpdate` (never reading `from`/`to` transforms inside `OnSet`). `UICanvas` and `UILodVisibility` mutate only cached transform/visibility/mesh handles with zero rebuilds.

##### 2.] Example — `examples/main28.0.cpp` (Interactive Spatial Node-Graph & Constellation Workbench)
Demonstrates capabilities impossible before Phase 7.0 by combining `UICanvas`, `UILodVisibility`, `UIGraphEdge`, and `UIGraphTopology` with Phases 1–6 (`UIButton`, `UIDragDrop`, `UIWindow`, `UITextInput`, `UISegmentedControl`, `UITooltip`, `UIAnchor`) and a live `1–4` theme switcher:
- Full-screen pannable/zoomable `UICanvas` (`minZoom = 0.25f`, `maxZoom = 2.5f`, procedural SDF `Cartesian`/`Dotted`/`Constellation` backdrop) containing 25 constellation nodes across 4 branches that can be **repositioned live via drag**, proving `UIGraphEdge` dynamically recomputes tight bounding quads, curves, and rim-trimmed arrowheads in real time.
- Live toolbar switching `UIEdgeCurve` (`Straight`, `Bezier`, `Ortho H`, `Ortho V`), grid style (`Grid`, `Dots`, `Constellation`), `Arrows` toggle, and `Directed` (`AllPrerequisites` vs `UndirectedConnected`) toggle — each wired with explanatory `UITooltip`s and live status-bar feedback.
- Interactive `UIGraphTopology` demo: hovering any node highlights its shortest path (or multi-branch prerequisite chain in Directed mode) in glowing `PathPreview` edges; left-clicking allocates the path; right-clicking performs orphan-safe refund with dependent-node warnings.
- Zoom LOD showcase (`UILodVisibility` hiding/revealing node titles and branch tags across zoom thresholds), `UITextInput` live node/tag search with `Focus` / `Fit All` / `Reset` camera fly-to buttons, and a floating movable/resizable `UIWindow` hosting an independent interactive 5-node Tech DAG (`Bronze -> Iron / Masonry -> Steel / Siege`) inside an embedded `UIFillParent` `UICanvas`.

> [!IMPORTANT]
> **Lessons & Fixes from Phase 7.0 (Mandatory Across Phases 7.1, 7.2 & 8):**
> 1. **Always Trim Directed Edge Endpoints to Target Node Bounds (`autoTrimArrowToBounds`):** Drawing `UIGraphEdge` endpoints at node centers (`autoCenterEndpoints = true`) on `edgeLayer` (`z = 5`) behind opaque nodes on `nodeLayer` (`z = 15`) completely hid directional arrowheads underneath the destination node. Phase 7.0 fixed this globally in `UIGraphEdge` by projecting `to`'s `UIRect` half-extents into edge-local space and trimming `pB` back along the incoming curve tangent (`Straight`, `QuadraticBezier` `pB - ctrl`, `OrthogonalH`, `OrthogonalV`) with `arrowRimGap`. Phase 7.1 (`UISkillTree`) and Phase 7.2 (`UITechTree`) rely on this automatically.
> 2. **Hierarchy-Aware `ClickBox2D` Scroll Occlusion:** Blocking child widgets (`UIButton`, `UIDraggable`) inside a `UICanvas` or scroll container sit at higher `positionZ` than the container's `scrollHit`. Never clear `topScrollTarget` when `topBlocking` is a descendant of `topScroll.parent()`; only external higher-Z windows/popups should occlude wheel routing.
> 3. **Flecs 4.1 Registered Singletons in Systems:** Components registered with `.add(flecs::Singleton)` (such as `Component::InputState`) are bound automatically by `world.system<..., const Component::InputState>(...)` — do **not** call `.term_at(N).singleton()` on `flecs::system_builder` (it does not exist in Flecs 4.1 C++).
> 4. **Zero Static Placeholders & Clear Mode Discoverability in Examples:** Every interactive-looking widget in an example (including secondary sub-windows like `main28.0.cpp`'s embedded Tech DAG) must be genuinely wired and interactive, and subtle behavioral toggles (`Arrows`, `Directed`, `Plan Mode`, etc.) must pair clear `UITooltip` explanations with immediate visual/status-bar feedback so differences are unmistakable on first click.
> 5. **Strict C++20 Designated-Initializer Member Order & Verified Field Names:** Always verify exact struct member declaration order (`UIButton`, `UIDraggable`, `UIStack::spacing` as `glm::vec2`, `UIButton::useStyle`/`customStyle`, `Lu::UI::setTheme`) before writing new modules or examples to avoid avoidable MSVC C7560/C2665 churn.

---

#### Phase 7.1: General AAA Skill Tree Library (`UISkillTree`) (Completed)

Phase 7.1 builds a **general-purpose, data-driven, AAA-quality Skill Tree library** inside `UIModule` on top of Phase 7.0 (`UICanvas`, `UILodVisibility`, `UIGraphEdge`, `UIGraphTopology`) and earlier phases (`UIButton`, `UIDropZone`, `UITooltip`, `UITheme`, `UITextInput`). Rather than hardcoding any single game's ruleset, `UISkillTree` provides clean declarative abstractions capable of powering constellation passive webs, radial mastery wheels, RPG talent branches, or sci-fi cybernetic upgrade networks.

##### 1.] Implementation
- **Declarative Skill Tree Component & Module (`UISkillTree.hpp`, `UISkillTreeModule.hpp`):**
  - Uses Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + single multi-term `OnRemove` observer + owned-part `UISkillTreeState` hosting an internal `UICanvas`, cluster ornament layer, `UIGraphEdge` layer, ultra-lean node entity table, and macro-zoom search-beacon halos. Imported right before `UICanvas` in `UIModule.hpp` so tree, canvas, cluster rings, nodes, sockets, and edges all settle in one single `PreUpdate` frame.
  - **General Node Archetypes (`UISkillNodeTier`):**
    - `Minor` (compact circular/hex stat node), `Notable` (ornate framed node with glowing rim & icon), `Keystone` (dramatic centerpiece node with double SDF ring + `camera.time` breathing aura), `Start` / `Root` (origin crest), `Mastery` (cluster-center bonus node unlocked when any Notable in its cluster is allocated), `Socket` (generous `58 px` diamond `UIDropZone` with live pulsing drop-target beacons during drags and vivid emerald/crimson hover accept/reject halos), and `Custom` (`createNodeVisual` callback for arbitrary game-specific node designs).
  - **Cluster & Constellation Ornamentation (`UISkillClusterDef`):**
    - Optional decorative SDF rings, subtle radial cluster halos, and `UILodVisibility` cluster titles positioned at cluster centroids — delivering refined AAA celestial/geometric craftsmanship across all 4 built-in themes (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`).
  - **Rule-Agnostic Allocation, Path-Preview & Respec Engine (`UISkillTreeRules`, `UISkillTreeState`, `Lu::UI::SkillTree::*`):**
    - Supports single-rank and multi-rank nodes (`currentRank / maxRank` with `UILodVisibility` rank badges), configurable point budgets (`maxPoints`, `spentPoints`), multi-root starting points, and selectable prerequisite semantics (`UndirectedConnected` free-graph traversal OR `AllPrerequisites` directed talent trees).
    - **Hover Shortest-Path Preview & One-Click Path Allocation:** Hovering any reachable unallocated node computes the shortest path via `UIGraphTopology`, highlights every edge and node along the path in `PathPreview` state, and allocates the entire path in a single click if budget allows.
    - **Safe Refund / Respec & Orphan Protection:** Right-click (or refund mode) validates root connectivity (and cluster Mastery dependency) via `UIGraphTopology::collectDependentSubgraph`, preventing stranded subgraphs or cascading when `cascadeRefund = true`.
    - **Speculative Plan Mode, Undo/Redo & Serialization:** `setPlanMode`, `commitPlan`, `clearPlan`, `undo`, `redo`, `resetAll`, `exportAllocation`, and `importAllocation`.
  - **Live Search, Tag Highlighting & 1,000+ Node Zero-Rebuild Scalability:**
    - `setSearchQuery(query)` / `setTagFilter(tags)` dim non-matching nodes/edges, pulse matching nodes with macro-zoom SDF beacons (`pulseSpeed = 0.95f`), and expose `focusNextMatch()` / `focusPrevMatch()` / `focusNode()` / `fitTree()`.
    - Lean per-node subtrees (zero-transform child `ClickBox2D` `hit` + `bodyT`/`bodyM` + on-demand-scaled `glowT`/`glowM`) keep **1,050+ nodes & 1,250+ edges** at ~130–140 FPS ECS / 60 FPS Renderer within ~30% of GPU budgets.
- **Engine-Wide `UIModule` & Core Fixes Landed in Phase 7.1:**
  - **Frame-1 Font Measurement & General Window Text Wrapping (`TextLayout.hpp`, `FontPackage.hpp`, `UILabel.hpp/.hpp`, `UIScrollList.hpp/.hpp`):** Added `TextMetrics::fontLoaded` + wrap-aware fallback, `UILabelState::measuredWithFont` (automatic re-measure once the font atlas loads), `UILabel::fitParentWidth` / `fitRightPadding` with ancestor `UIRect` lookup, and `UIScrollList::autoMeasureRows{true}` with recursive subtree height measurement, `slot.set<Transform2D>(...)` reflow, and live scrollbar sizing — permanently eliminating wrapped-text overlap in every window/scroll-list across `UIModule`.
  - **General Live `UIButton` Icon Synchronization (`UITheme.hpp`, `UIButton.hpp`, `UIButtonModule.hpp`):** Added `UI::Style::encodeIconParams` and `UIButtonDetail::syncIcon(...)` running unconditionally before `styledMode`/`changed` early returns to handle all dynamic `iconKind`, `iconTexture`, `iconUvRect`, `iconColor`, `iconSize`, and `None <-> icon` transitions (fixing `UIWindow` collapse chevrons and preparing `UITable` sort headers).
  - **`UIStack` Cooperative Dragging (`UIStackModule.hpp`):** `UIStackDetail::setEntityPos` now skips children carrying `UIDraggable` with `dragging == true` so `Move`-mode items glide cleanly out of `UIStack`s.
  - **Explicit Window Visibility (`src/core/Window.cpp`):** Added `glfwShowWindow` + `glfwFocusWindow` after `glfwCreateWindow`.
- **Flecs Safety:** `UISkillTree` spawns its internal `UICanvas`, ornaments, edges, and node entities once in `PreUpdate` `.immediate().run(...)` and performs all interactive hover-path, drag-drop feedback, search-dimming, and allocation updates in `OnUpdate` with zero read-after-write or re-entrant `OnSet` loops.

##### 2.] Example — `examples/main28.1.cpp` (AAA General Skill Tree Showcase)
An original, stylish AAA Constellation Astrolabe Skill Tree showcase demonstrating the full power and visual beauty of `UISkillTree` across all 4 themes (`1–4` live switcher: `ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`):
- **1,050+ Node / 1,250+ Edge Constellation Web:** 6 elemental/tactical domains across 3 concentric curved orbital highway rings, 3 origin crests, 30 ringed mastery clusters (`UISkillClusterDef`), 6 dramatic double-ring outer `Keystone`s, multi-rank `Notable`s, and 6 interactive `Socket` `UIDropZone`s.
- **Full Interactive Tree Ergonomics:** Smooth pan & zoom-to-cursor, `UILodVisibility` macro-to-micro cluster title & rank transitions, hover shortest-path preview + one-click multi-node allocation, right-click safe refund with orphan protection, *Plan Mode* (*Commit* / *Clear*), *Undo* / *Redo*, *Fit All*, and *Reset*.
- **Socketable Astral Rune Vault (`UIWindow`):** Draggable diamond runes (`UIDraggable` with `escapeClipOnDrag`) that illuminate all 6 Diamond Sockets with pulsing drop-target beacons during drag, snap to green accept halos on hover, and update socket tooltips + live Build Inspector stats on drop.
- **Search, Build Inspector & Resource Globes:** Top `UITextInput` live search bar with pulsing macro-zoom beacons and *Next* camera fly-to, resizable *Build Inspector* `UIWindow` (`UIScrollList` + `UILabel::fitParentWidth` with zero wrapped-line overlap), point-budget readout, and properly anchored bottom `LIFE` & `AETHER` `UIRadialGauge(LiquidOrb)` globes.

> [!IMPORTANT]
> **Lessons & Fixes from Phase 7.1 (Mandatory Across Phase 7.2 & Phase 8):**
> 1. **Never Assume `FontPackage::measureText` Has Loaded `FontData` on Frame 1:** Because `CreateFont` executes asynchronously on the renderer thread, Frame-1 `UILabel` builds can receive fallback metrics. Always check `TextMetrics::fontLoaded` (tracked via `UILabelState::measuredWithFont`) and re-measure once the font atlas is ready, and always pair wrapping labels inside resizable windows/lists with `fitParentWidth = true` + `UIScrollList::autoMeasureRows = true` + committed `slot.set<Transform2D>(...)` so multi-line text never overlaps adjacent rows.
> 2. **Run Live Icon/Property Sync *Before* Animation Early-Returns:** Putting live `UIButton` icon sync after `if (!state.styledMode) return;` or `if (!changed) return;` silently dropped updates on settled buttons (e.g. `UIWindow` collapse chevrons). Always run property-diff sync helpers (like `UIButtonDetail::syncIcon` using `UI::Style::encodeIconParams`) unconditionally at the top of the update system and handle every field (`iconKind`, `iconTexture`, `uvRect`, `color`, `size`, `None <-> icon`).
> 3. **Layout Containers Must Yield to Active `UIDraggable` Children:** Any layout container (`UIStack`, `UIScrollList`, `UIScrollMatrix`) that positions children every frame must skip overwriting `Transform2D::position` on children where `UIDraggable::dragging == true`.
> 4. **Always Provide Live Drop-Target Affordances on `UIDropZone`s:** Whenever a compatible `UIDraggable` is active (`UIDragDropContext::dragging`), valid `UIDropZone`s must visibly advertise themselves (pulsing target beacons) and give immediate hover accept/reject feedback so players never guess where to drop.
> 5. **Respect `UIAnchor` Sign Conventions & ASCII/Latin-1 Font Atlas Coverage:** `Bottom*` anchors require negative Y offsets to lift upward from the bottom edge, and `*Right` anchors require negative X offsets to inset leftward. LuEngine's default SDF font atlas covers 191 ASCII/Latin-1 glyphs (`0x20..0xFF`), so use pure ASCII or SDF `UI::IconKind` icons rather than non-Latin Unicode symbols (`─`, `•`, `★`, `◆`, `—`) that render as `?`.
> 6. **Use Ultra-Lean Subtrees for 1,000+ Entity Graphs:** For large node graphs, place `ClickBox2D` on a zero-transform child (`0` GPU transforms) and scale `glowT` to `{0,0}` when idle rather than spawning full multi-part `UIButton`s per minor node.

---

#### Phase 7.2: Complex AAA Strategy & Data-Dense UI Extensions (*Civilization VI* / *VII*-Grade) (Completed)

Phase 7.2 extends `UIModule` with the virtualization, data-table, hierarchical-tree, edge-drawer, split-pane, era-banded progression tree, and lockable nested-tooltip systems required to build ultra-complex, information-dense AAA 4X & grand-strategy interfaces like *Civilization VI* and *Civilization VII*.

##### 1.] Implementation
- **Refined & Virtualized `UIScrollList` (`UIScrollList.hpp`, `UIScrollListModule.hpp`):**
  - Complete migration to Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + non-destructive owned-part `UIScrollListState` (eliminating the remaining legacy `OnSet` + `e.children(destruct)`).
  - Adds `Vertical` / `Horizontal` orientation (supporting production queues, policy card trays, and leader ribbons), variable item sizes (`itemSizes` or child `UILayoutItem::size`, keeping uniform `itemSize` as an O(1) fast path), **virtualization (`bool virtualized`)** spawning/recycling only `[firstVisible - buffer, lastVisible + buffer]` slots for 50,000+ rows (strictly O(visible rows) GPU `Mesh2D`/`Transform2D`/`Glyph` budget), `scrollToIndex(uint32_t)`, `autoScrollToBottom`, `UIFillParent` live resize, and `UIInputContext::topScrollTarget` wheel routing.
- **Sortable, Filterable Data Table (`UITable.hpp`, `UITableModule.hpp`):**
  - Uses Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System + owned-part `UITableState` + `UIFillParent` live resize (seamless inside `UIWindow`, `UIDrawer`, and `UITabContainer` with zero box-in-box clutter).
  - Composes a sticky `UIStack(Horizontal)` sortable column header bar (`UIButton`s with SDF `SortAsc`/`SortDesc` chevrons outside the body `Clip2D`, optional resizable column dividers & optional summary footer row) + virtualized `UIScrollList` of generic-cell rows (`columns[c].createCell(slot, row, cellSize)`), alternating row tints, `selectable`, `selectedRow`, `onSortRequested`, `onRowSelected`, `onRowDoubleClicked`.
- **Hierarchical Virtualized Tree View (`UITreeView.hpp`, `UITreeViewModule.hpp`):**
  - Expandable/collapsible indented hierarchy backed by a flattened virtualized `UIScrollList` (strictly O(visible) GPU cost even for thousands of entries), with rotating SDF chevrons, guide lines, custom row badges/icons (`createRow`), keyboard navigation (`Up`/`Down`/`Left`/`Right`/`Enter`), and `UIFillParent` live resize — powering Civilopedia indexes, Outliners, City/District/Unit hierarchies, and Diplomacy treaty trees.
- **Lockable Nested Tooltips / Keyword Encyclopedia (`UITooltip.hpp`, `UITooltipModule.hpp`):**
  - Extends `UITooltipHost` with a `std::vector<LockedTooltipLayer>` stack stepping by `UI::Layer::TooltipStride` (`+200` Z per depth), all `Clip2DMode::Unclipped` and integer-pixel snapped (`glm::round`).
  - Adds `lockAfterSeconds` (with animated top SDF lock-progress bar) and middle-click pinning so hovering highlighted keywords, yield icons, or unit badges *inside* a locked tooltip spawns a stacked child tooltip (*Civ VII* / *CK3* nested inspection to arbitrary depth).
  - Clean dismissal: moving outside the union of active tooltip cards & triggers, pressing `Escape`, or clicking outside unwinds the stack cleanly without ever latching hover suppression.
- **Edge-Docked Slide-Out Drawers & Split-Pane Layouts (`UIDrawer.hpp`, `UIDrawerModule.hpp`, `UISplitPane.hpp`, `UISplitPaneModule.hpp`):**
  - **`UIDrawer`:** Screen-edge (`Left`, `Right`, `Top`, `Bottom`) smoothly animated slide-in/out panel (`smoothTime`, optional translucent scrim, `exclusiveGroup` so opening *City Production* cleanly slides away *Diplomacy* or *Lenses* without HUD collisions, `pinned` mode, integrated header + `UIFillParent` content slot, `Escape` dismiss).
  - **`UISplitPane`:** Resizable `Horizontal` / `Vertical` two-pane container with draggable SDF splitter handle (`splitRatio`, `minFirst`, `minSecond`), per-pane `Clip2D(Intersect)`, and automatic `UIFillParent` propagation — ideal for Civilopedia, Diplomacy negotiation screens, and Empire master-detail views.
- **Era-Banded Columnar Tech & Civic Tree (`UITechTree.hpp`, `UITechTreeModule.hpp`):**
  - Built directly on Phase 7.0's `UICanvas` + `UIGraphEdge(OrthogonalH, arrowHead = true)` + `UIGraphTopology` for *Civ VI* / *Civ VII*-style Tech Trees, Civic Trees, and Era-Gated Progression Boards:
    - Vertical **Era / Age Columns** with subtle alternating column bands and **sticky top Era headers** synchronized via `UICanvas::onViewportChanged` (scrolling horizontally with the tree while staying pinned to the top edge of the viewport).
    - Rich card-style nodes (icon, title, turn cost, `UIProgressBar` research progress, Eureka/Boost badge, unlock icon strip, and state styling: `Locked`, `Available`, `Researching`, `Queued`, `Completed`).
    - **Multi-Step Research Queue:** Hovering a distant tech highlights its prerequisite chain via `UIGraphTopology::collectPrerequisiteChain`; clicking queues all missing prerequisites in numbered order (`1, 2, 3...`), and right-clicking safely dequeues dependent techs.
- **Flecs Safety:** Virtualized `UIScrollList`/`UITable`/`UITreeView` recycle slots inside their `OnUpdate` system pass with zero read-after-write hazards and zero leaked child entities. `UIDrawer`, `UISplitPane`, and `UITechTree` follow Section 2's Dirty-Tag + `.immediate().run(...)` `PreUpdate` Build System and mutate only cached leaf handles on resize, pan, drag, or slide transitions.

##### 2.] Example — `examples/main28.2.cpp` (Complex AAA *Civilization VI / VII*-Grade 4X Grand Strategy UI Showcase)
A complete, cohesive 4X Grand Strategy command interface defaulting to `ImperialGold` (with live `1–4` theme switcher) proving `UIModule` can drive ultra-complex multi-panel strategy UIs cleanly at high frame rates:
- **Top Empire Telemetry Bar (`UIAnchor::StretchTop`):** Science, Culture, Gold, Faith, Influence, Strategic Resources, Era Progress & Turn counter — every yield pill wired with **lockable nested `UITooltip`s** (`lockAfterSeconds = 0.75f` / middle-click; hovering a yield breakdown keyword inside a locked tooltip spawns depth-2 and depth-3 explanation cards).
- **Top-Right Leader Diplomacy Ribbon:** Horizontal leader portrait strip (`UIScrollList(Horizontal)`) with relationship indicators; clicking any leader slides out the **Diplomacy `UIDrawer`** (`exclusiveGroup = "RightHud"`) hosting a `UISplitPane` negotiation table & treaty `UITreeView`.
- **Right-Side City Production `UIDrawer` (`exclusiveGroup = "RightHud"`):** Collapsible `UICollapsible` build categories (*Districts*, *Buildings*, *Units*, *Wonders*) + variable-height `UIScrollList` production queue with drag-to-reorder and turn-countdown `UIProgressBar`s.
- **Full-Screen / Overlay Era-Banded Tech & Civic Tree (`UITechTree`):** Toggleable *Technology* / *Civics* overlay with sticky Era headers (*Antiquity*, *Exploration*, *Modern*), orthogonal `UIGraphEdge(OrthogonalH, arrowHead = true)` connectors, Eureka/Boost progress cards, and click-to-queue numbered prerequisite chains.
- **Movable/Resizable Empire Command `UIWindow`:** Chromeless `UITabContainer(UITabStyle::Attached)` with 3 complex strategy tabs:
  - **Tab 1 — *Empire Ledger* (`UITable`):** **10,000-row virtualized sortable `UITable`** (Cities / Trade Routes / Units) with live `UIFillParent` resize, column sorting, and search filtering.
  - **Tab 2 — *Civilopedia* (`UISplitPane` + `UITreeView`):** Draggable split pane pairing a hierarchical expandable `UITreeView` encyclopedia index on the left with a rich multi-section article & nested-tooltip stat card on the right.
  - **Tab 3 — *Government & Policies* (`UIDragDrop` + `UIScrollList(Horizontal)`):** Typed policy card `UIDropZone` slots (*Military*, *Economic*, *Diplomatic*, *Wildcard*) fed from a horizontal scrollable policy card deck using `escapeClipOnDrag`.
- **Bottom-Right Strategic Action Cluster & Bottom-Left Map Lenses:** Circular `UIRadialGauge(Ring)` Next-Turn / Action Wheel + `UIToastStack` circular strategy alert badges (hover-expand, left-click jump/open drawer, right-click dismiss) + bottom-left slide-out Map Lenses `UIDrawer`.

---

### Phase 8: Performance Optimization, Budget Profiling & Automated Regression Suite

#### 1.] Implementation
- **Renderer Fast Path (`src/core/Transparent2DPackage.hpp`):**
  - Add dirty-tracked sorting fast path so `Transparent2DPackage` skips CPU back-to-front sorting on frames with zero transparent Z/topology mutations.
- **Budget & Batch Profiling:**
  - Audit `Transparent2DPackage` draw-batch counts, virtualized `UIScrollList`/`UIScrollMatrix`/`UITable` entity/slot reuse, and 1,500+ node `UICanvas` zoom/pan frame times against `MAX_MESHES_2D` (`16,384`), `MAX_TRANSFORMS_2D` (`16,384`), `MAX_CLIPS_2D` (`16,384`), and `MAX_FONT_GLYPHS` (`32,768`).
- **Automated ECS Regression Suite (Locking In Every Real Bug Caught in Phases 1–7):**
  - Add headless ECS verification checks covering:
    1. **Flecs 4.1 Deferred-Observer Safety:** Rapid widget creation, `OnSet` reconfiguration, and destruction across all UI modules with zero crashes and zero leaked child entities.
    2. **`AutoClip2D` + `ResolvedClip2D` Permanence:** Mutate `Mesh2D`/`Text2D` via `.set(...)` repeatedly inside a clipped container, then attach `Clip2DMode::Unclipped` and reparent -> assert `AutoClip2D` is never stripped and `ResolvedClip2D::clip` rebinds to `0` (and back on removal) in the same frame.
    3. **`suppressHover` Non-Latching & Cooperative `UIDragDrop`:** Compose `UIButton` + `UIDraggable` on one entity -> assert single shared `ClickBox2D` (`UIButtonState::hit`), run full drag start -> move -> drop/cancel/remove -> assert `ClickBox2DState::suppressHover == false`, `UIInputContext::suppressHover == false`, `topHoverEntity` resumes immediately, and `escapeClipOnDrag` restores prior `Clip2D` & `positionZ`.
    4. **`ClickBox2D` Occlusion & `EffectiveClip2D`:** Verify top-most Z occlusion, `blockPointer`/`passThroughHover`, `ClickShape` (`Rect`/`Circle`/`Hexagon`), `activeModal` Z-floor, and `topScrollTarget` wheel routing across overlapping `UIWindow`s.
    5. **Tabbed Windows, Live Resize & Editable Text:** Verify `UIWindowManager` Z-stacking, `UIFillParent` resize propagation through `UIWindow` -> `UITabContainer` -> `UIScrollMatrix`/`UIScrollList`/`UIMultiLineTextField`/`UITable`, hidden inactive-tab clip occlusion, and `UIMultiLineTextField` wrapped-line click-to-caret + `Up`/`Down` navigation.
    6. **Phase 7.0–7.2 Spatial Graphs, Skill Trees & Grand-Strategy UI:** Verify `UIFocus` cycling, `UIStack` auto-reflow (and yielding to active `UIDraggable` children), `UILabel` post-font-load re-measurement + `fitParentWidth` + `UIScrollList::autoMeasureRows` zero-overlap wrapping, `UIButtonDetail::syncIcon` live icon transitions (`ChevronUp`/`ChevronDown`, `None <-> icon`, texture swap), `UICanvas` pan/zoom + hierarchy-aware `topScrollTarget` preservation over child nodes + `UILodVisibility` + `UIGraphEdge` dynamic tracking & rim-trimmed arrowhead bounds, `UISkillTree` shortest-path allocation/safe-refund/plan-mode/socket drop-zones, `UITechTree` sticky era headers & prerequisite queueing, `UIDrawer` exclusive groups & `UISplitPane` resize propagation, locked nested `UITooltip` stack unwind, and strictly bounded entity counts for virtualized `UIScrollList`/`UIScrollMatrix`/`UITable`/`UITreeView` on 50,000+ rows.

#### 2.] Example — `examples/main29.cpp` (Live Stress Benchmark & Regression Verification Dashboard)
- Interactive stress-test harness displaying live frame time, ECS tick time, and active `Mesh2D`/`Transform2D`/`Clip2D`/`Glyph` budget bars (`UIProgressBar`) with one-click presets:
  - *50,000-Row Virtualized `UITable`*
  - *576-Cell Quad Stash `UIScrollMatrix`*
  - *1,500-Node / 1,800-Edge `UICanvas` Pan/Zoom*
  - *12 Overlapping Frosted-Glass Tabbed `UIWindow`s (Live Resize + Drag-Drop)*
  - *Rapid Widget Create/Rebuild/Destroy Churn*
- Supports a `--verify` CLI flag (or in-app "Run Regression Suite" button) that executes all 6 automated ECS regression test groups and prints a pass/fail summary.

---

## 5. Module Architecture, Execution Order & File Plan

### 5.1 Directory & File Layout

```text
src/core/ (Core Prerequisites — Phase 0 Done, Phase 1 & 8 Extensions)
  PipelineConfig.hpp              (Phase 0 DONE: Graphics2DPipelineConfig + TransparentGraphics2DPipelineConfig)
  Transparent2DPackage.hpp        (Phase 0 DONE; Phase 8: dirty-tracked sort fast path)
  component/Mesh2D.hpp            (Phase 1: add glm::vec4 extra)
  FontPackage.hpp/.cpp            (Phase 1: expose measureText() to ECS)
  component/Clip2D.hpp            (Phase 1: Clip2DMode + EffectiveClip2D + AutoClip2D + Clip2DSubtreeDirty)
  modul/Clip2DModule.hpp          (Phase 1: EcsEffectiveClip2D propagation + deferred-safe subtree rebinding)

shader/ (Phase 1)
  mesh2d_ui.vert                  (shared SDF vertex shader; passes Mesh2D::extra)
  mesh2d_ui_surface.frag          (shapes, bevels, 15 icons, chamfer/hex/diamond/bracket, textured+border)
  mesh2d_ui_soft.frag             (shadows, glows, camera.time breathing pulse)
  mesh2d_ui_progress.frag         (linear bars, segments, radial rings, liquid orbs, cooldown sweeps)
  mesh2d_ui_edge.frag             (straight, quadratic Bezier, orthogonal SDF graph edges)
  font_clip.vert / font_clip.frag (clipped analytical UV-footprint SDF text + 4-tap RGSS small-text supersampling)
  font_basic.vert / font_basic.frag (unclipped analytical UV-footprint SDF text + 4-tap RGSS small-text supersampling)

src/component/ & src/module/ (Ordered by Phase)
  Phase 1: UITheme, UIPanel, UILabel
  Phase 2: ClickBox2D (upgraded), UIAnchor, UIFocus, UITween, UIButton (refined)
  Phase 3: UIStack, UIToggle, UISlider, UIKeybindCapture, UITextInput (refined)
  Phase 4: UIPopup (UIPopup/UIContextMenu/UIModal), UITooltip, UIDropdown (UIDropdown/UIStepper/UISegmentedControl),
           UITabContainer, UICollapsible
  Phase 5: UIGauge (UIProgressBar/UIRadialGauge), UIToastStack
  Phase 6: Clip2D (ResolvedClip2D permanence), UIWindow (UIWindow/UIWindowManager), UITabContainer (AAA styles/resize),
           UIMultiLineTextField, UIScrollMatrix (refined), UIDragDrop (refined), UITooltip (compare)
  Phase 7.0: UICanvas (with UILodVisibility), UIGraphEdge, UIGraphTopology
  Phase 7.1: UISkillTree (general AAA skill tree library: archetypes, clusters, path-preview, plan mode, sockets, search)
  Phase 7.2: UIScrollList (refined/virtualized/horizontal), UITable, UITreeView, UIDrawer, UISplitPane,
             UITechTree (era-banded columnar tree), UITooltip (locking/nested stack)
  Phase 8: Transparent2DPackage optimization + automated regression suite
```

### 5.2 `UIModule` Import & System Execution Order
`UIModule` imports sub-modules in strict dependency order — **always importing containers before leaf widgets** so `.immediate().run(...)` `PreUpdate` build systems execute in creation order (containers -> leaves -> `OnUpdate` layout -> `PostFrame` GPU sync) with **zero 1-frame flicker or input lag**:

1. **Theme & Core Input (`PreUpdate` / `PostUpdate`):**
   - `UITheme`, `ClickBox2D` (top-most hover/click/scroll + `UIInputContext`), `UIFocus`
2. **Overlays, Drawers & Window Stacking (intercept before underlying widgets):**
   - `UIPopup` (modal scrims, outside-click dismissal, Escape stack)
   - `UIWindow` (click-to-raise Z-order, draggable title bar, resize), `UIDrawer` (edge slide-out panels & exclusive groups)
3. **Layout, Anchoring & Motion:**
   - `UIAnchor`, `UITween`
   - `UIStack`, `UICollapsible`, `UITabContainer`, `UISplitPane`, `UIScrollList`, `UIScrollMatrix`, `UIMultiLineTextField`, `UITable`, `UITreeView`, `UICanvas`
4. **Domain-Level Composite Systems (built on `UICanvas` & `UIGraphTopology`):**
   - `UISkillTree`, `UITechTree`
5. **Interactive Widgets:**
   - `UIPanel`, `UILabel`, `UIButton`, `UIToggle`, `UISlider`, `UIGauge`, `UITextInput`, `UIDropdown`, `UIKeybindCapture`, `UIGraphEdge`
6. **Cross-Widget Interactions & Floating Feedback:**
   - `UIDragDrop` (runs immediately after `ClickBox2D`, suppressing hover & handling Ghost/Move + `escapeClipOnDrag` + edge auto-scroll)
   - `UITooltip`, `UIToastStack`
7. **Core 2D GPU Sync (`EcsRequestPhases` in `PostFrame`):**
   - `EcsWorldTransform2D` -> `EcsEffectiveClip2D` -> `EcsUpdateTransform2D` -> `EcsRequestTransform2D` -> `EcsRequestVisual2D` -> `EcsRequestTransfer`

---

## 6. Implementation Checklist & Non-Negotiable Quality Standards

Before any Phase or `UI*` component/module is considered complete, it must satisfy all 9 checks:

1. **Flecs 4.1 Lifecycle & Zero-Flicker Safety:** Uses the Dirty-Tag Observer Pair + `.immediate().run(...)` `PreUpdate` Build System + single multi-term `OnRemove` observer; zero read-after-write inside observers/deferred systems; post-spawn layout deferred to `OnUpdate`; zero re-entrant `OnSet` loops.
2. **Entity-Tree Cleanliness:** Owns only the child handles recorded in `Component::UI*State`; never calls blind `e.children(destruct)`; cleans up cleanly on `OnRemove` / entity destruction.
3. **Theme + Override Duality:** Works out-of-the-box with zero pipeline/asset boilerplate via `UITheme` (auto-routing opaque vs translucent surfaces to Pass 1 vs Pass 2), while honoring explicit per-widget overrides.
4. **Clipping & Escape Compliance:** Works inside nested `UIScrollList`, `UIScrollMatrix`, `UIWindow`, and `UICanvas` via `Clip2DMode::Intersect`, never overwrites user `Mesh2D::clip`/`Text2D::clip` (preserving `AutoClip2D` + `ResolvedClip2D` permanence across `.set(...)` mutations), and cleanly breaks out via `Clip2DMode::Override` / `Unclipped` for `Move`-dragged items, popups, dropdowns, and tooltips.
5. **Zero-Rebuild Hot Path:** Hover, press, drag, clip escape, scroll, value change, live resize (`UIFillParent`), and animation never tear down or recreate child entities.
6. **AAA Visual Polish:** Crisp anti-aliased SDF edges and analytical UV-footprint + 4-tap RGSS SDF text at all sizes/zooms (including 8–14 px small text), proportional small-text drop shadows, bevel rim & soft shadow/glow support, single-draw textured+bordered icons (`Mesh2D::extra`), sRGB dithering, exact Pass 2 glassmorphism, zero box-in-box window/tab clutter, and smooth exponential transitions.
7. **Input Hygiene & Zero Flag Latches:** Respects `UIInputContext::activeModal`, top-most Z occlusion, `topScrollTarget`, `enabled = false`, cooperative `ClickBox2D` sharing (no same-Z sibling fighting), popup anchor/submenu outside-click guards (`ignoreAnchorOutsideClick` / `isPointInsideExtra`), full click-to-caret/keyboard ergonomics on text inputs, and single-source-of-truth transient flags (`suppressHover`, `pointerOverUI`, `keyboardCapturedByUI`) that never latch.
8. **Generic Composition (for Containers):** Accepts arbitrary entities/components via slot callbacks (`createItem` / `items` / `createContent`) or direct `UILayoutItem` children with zero assumptions about child widget types.
9. **Phase Example & Budget Discipline:** Every phase ships with its runnable `examples/mainXX.cpp` covering all features introduced/extended in that phase, keeps all prior examples working, and keeps virtualized GPU counts bounded regardless of dataset size.
