# LuEngine UI Strategy & Complete `UIModule` Architecture

This document is the implementation blueprint for LuEngine's complete `UIModule`, grounded in the current repository state (including the completed 2-pass opaque + Z-sorted transparent 2D renderer in `src/core/`) and the ECS + Entity-Tree + SDF architecture established by `ClickBox2DModule`, `UIButtonModule`, `UIScrollListModule`, `UIScrollMatrixModule`, `UIDragDropModule`, and `UITextInputModule`.

Every capability specified in this document is **mandatory** for the target architecture, designed to power AAA-grade interfaces for:

- **4X / Grand Strategy games** (*Civilization VI* — top yield bars, city/diplomacy windows, sortable empire tables, collapsible inspectors, nested lockable tooltips, notification stacks, orthogonal tech/civic trees)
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
Every container (`UIStack`, `UIScrollList`, `UIScrollMatrix`, `UITabContainer`, `UICollapsible`, `UITable`, `UIWindow`, `UICanvas`, `UIPopup`, `UIModal`) creates positioned `slot` entities (`Transform2D` + `Transform2DGpu`, under `Clip2D` when clipped) and supports three uniform population patterns:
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
2. **`mesh2d_ui_soft.frag` — Elevation Shadows, Blooms & Animated Halos (Upgraded `mesh2d_background.frag`):**
   - Registered in Pass 2 (`cullMode = VK_CULL_MODE_NONE`). Renders soft rounded/chamfered/circular/hex drop shadows (with directional Y-offset), colored outer glows, and sinusoidal `camera.time` breathing pulses.
3. **`mesh2d_ui_progress.frag` — Linear Bars, Segmented Meters, Orbs & Cooldown Sweeps:**
   - Registered in Pass 2. Supports **Linear Bar** (animated diagonal sheen, leading spark, vertical segment dividers), **Radial Ring Gauge** (angular sweep with rounded endcaps), **Liquid Orb / Globe** (dual-sine animated meniscus, fresnel rim, glossy top highlight), and **Radial Clock-Sweep Cooldown Overlay** (clockwise dark sector + glowing leading arm).
4. **`mesh2d_ui_edge.frag` — SDF Graph Connectors & Splines (Skill Trees & Tech Trees):**
   - Registered in Pass 2. Renders inside a tight bounding quad per edge: **Straight Segment**, **Quadratic Bézier Arc**, and **Orthogonal Elbow** (`OrthogonalH`/`V`), supporting **Locked** (dimmed/SDF-dashed), **Available**, and **Allocated/Highlighted** (bright core + soft outer aura + `camera.time` animated energy pulse + optional directional arrowhead).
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

## 4. Incremental Implementation Plan (8 Modular Phases)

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

### Phase 6: Windows (`UIWindow`, `UIWindowManager`), Refined `UIScrollMatrix`, Refined `UIDragDrop` & Comparison `UITooltip`

#### 1.] Implementation
- **Movable/Resizable Windows (`UIWindow.hpp`, `UIWindowModule.hpp`):**
  - Owned-part `UIWindowState` (`shadow`, `frame`, `blocker`, `titleBar`, `contentClip`, `content`, `resizeGrip`).
  - Supports Pass 1 opaque or Pass 2 frosted-glass frames, `closable`, `closeOnEscape`, `collapsible`, `movable`, `resizable` (`minSize`, `maxSize`), `clampToScreen`, `visible` toggle, and generic `createContent(contentSlot, contentSize)`.
  - **`UIWindowManager` (Singleton):** Clicking any `UIWindow` promotes its `positionZ` into `Layer::ActiveWindow` and re-stacks sibling windows cleanly with a `200` Z-stride.
- **Refined `UIScrollMatrix` (`UIScrollMatrix.hpp`, `UIScrollMatrixModule.hpp`):**
  - Non-destructive owned-part `UIScrollMatrixState`.
  - Adds `UIMatrixMode::Flow` (compacts on add/remove) vs `UIMatrixMode::FixedSlots` (fixed `rows × columns` grid where removing an item leaves an empty drop-ready slot), multi-cell item spans (`glm::uvec2 span{1, 1}` + `canPlace(i, j, span)` occupancy queries), virtualization for giant grids (e.g. 576-cell quad stash), edge auto-scroll during drag, and `UIInputContext::topScrollTarget` wheel routing.
- **Refined `UIDragDrop` (`UIDragDrop.hpp`, `UIDragDropModule.hpp`):**
  - **`escapeClipOnDrag{true}` for `UIDragMode::Move`:** Attaches `Clip2D{.mode = Clip2DMode::Unclipped}` + raises `positionZ` to `Layer::DragLayer` on drag start, cleanly removes `Clip2D` and restores `positionZ` on revert/drop — enabling copy-free `Move` dragging directly out of clipped `UIScrollMatrix` / `UIScrollList` / `UIWindow` containers.
  - Passes `UIMouseModifiers` into `onDragStart` and `onDrop`, triggers edge auto-scrolling near container margins, adds `onDropOutside(draggable, cursorPos)`, and renders a glowing SDF reorder insertion bar when dragging inside `UIStack`/`UIScrollList`.
- **Comparison Tooltips (`UITooltip.hpp`, `UITooltipModule.hpp`):**
  - Adds `createCompareContent(compareRoot)` rendered side-by-side by `UITooltipHost` when `Shift`/`Alt` is held.
- **Flecs Safety:** `UIWindow::OnSet` spawns its subtree and defers initial content sizing/clipping sync to `UIWindow`'s system pass. `UIDragDrop` clip-escape mutations (`Clip2D(Unclipped)`) trigger Phase 1's deferred-safe `Clip2DSubtreeDirty` rebinding so dragged items unclip on the exact same frame without rebuilding widgets.

#### 2.] Example — `examples/main27.cpp` (*World of Warcraft*-Style MMORPG HUD, Windows & Inventory Showcase)
- **Unit Frames (Top-Left):** `UIAnchor(TopLeft)` -> `UIPanel` -> circular portrait (`Mesh2D::extra` rarity border) + `UIProgressBar(trailSmoothTime)` HP/Mana + buff `UIRadialGauge(CooldownSweep)` icons.
- **12-Slot Action Bar (Bottom-Center):** Each slot composes `UIButton(hotkeyText)` + `UIDraggable(Ghost)` + `UIDropZone(Spell|Item)` + `UIRadialGauge(CooldownSweep)` + `UITooltip` on a single entity.
- **Movable/Resizable `UIWindow` Bag + Paperdoll Equipment:**
  - Bag window with `UITextInput` filter + `UIScrollMatrix(FixedSlots)` and a second tab with multi-cell `span` (`2×2`, `1×3`) items.
  - Dragging an item in `Move` mode (`escapeClipOnDrag = true`) glides smoothly out of the clipped bag window over the movable Paperdoll `UIWindow`'s typed `UIDropZone`s (`Head`, `Chest`, `Weapon`, `Trinket`), leaving an empty drop-ready cell behind (or snapping cleanly back inside the clip on miss).
  - Dropping an item onto empty space (`onDropOutside`) opens a `UIModal` destroy confirmation; right-clicking opens a `UIContextMenu`; holding `Shift`/`Alt` while hovering shows side-by-side comparison `UITooltip`s.
- **Translucent Glass Tabbed Chat `UIWindow` (Bottom-Left):** Frosted Pass 2 glass window with `UITabContainer` + scrollable log + `UITextInput(onSubmit)`, clicking any window raises it above sibling windows.
- Verification: `examples/main21.cpp` also builds and runs cleanly without regressions.

---

### Phase 7: Spatial Pan/Zoom `UICanvas`, `UIGraphEdge`, Virtualized `UIScrollList`, `UITable` & Lockable Nested `UITooltip`

#### 1.] Implementation
- **Pan & Zoom Spatial Viewport (`UICanvas.hpp`, `UICanvasModule.hpp`):**
  - Owned-part `UICanvasState` (`background`, `viewport` `Clip2D(Intersect)`, `world` `Transform2D` with `position = pan` & `scale = {zoom, zoom}`, `edgeLayer`, `nodeLayer`, `hit`).
  - Smooth drag-pan & wheel zoom-to-cursor (`minZoom`, `maxZoom`, `zoomStep`, `smoothTime`, `contentBounds`), optional SDF grid backdrop (`showGrid`, `gridSpacing`, `gridColor`), `focusOn(canvasPos, targetZoom)`, `screenToCanvas`/`canvasToScreen`, and `Component::UILodVisibility { float minZoom; }` to hide fine labels when zoomed far out.
- **Analytical SDF Graph Connectors (`UIGraphEdge.hpp`, `UIGraphEdgeModule.hpp`):**
  - Connects any two entities (`from`, `to`, `fromOffset`, `toOffset`) with `UIEdgeCurve` (`Straight`, `QuadraticBezier`, `OrthogonalH`, `OrthogonalV`), `curveBend`, `thickness`, `UIEdgeVisualState` (`Locked` dashed, `Available`, `Allocated`, `Highlighted` animated pulse + outer glow via `mesh2d_ui_edge.frag`), and optional `arrowHead`.
  - Computes the tight bounding quad and tracks `from`/`to` movement automatically in its system pass.
- **Refined `UIScrollList` (`UIScrollList.hpp`, `UIScrollListModule.hpp`):**
  - Non-destructive owned-part `UIScrollListState`.
  - Adds `Vertical`/`Horizontal` orientation, variable item sizes (`itemHeights` or child `UILayoutItem::size`, keeping uniform `itemHeight` as O(1) fast path), **virtualization (`bool virtualized`)** spawning/recycling only `[firstVisible - buffer, lastVisible + buffer]` slots for 50,000+ rows, `scrollToIndex(uint32_t)`, `autoScrollToBottom`, and `UIInputContext::topScrollTarget` wheel routing.
- **Sortable Data Table (`UITable.hpp`, `UITableModule.hpp`):**
  - Composes `UIPanel` + `UIStack(Horizontal)` sortable column header `UIButton`s (with SDF `SortAsc`/`SortDesc` chevrons) + virtualized `UIScrollList` of generic-cell rows (`columns[c].createCell(slot, row, cellSize)`), alternating row tints, `selectable`, `selectedRow`, `onSortRequested`, `onRowSelected`, `onRowDoubleClicked`.
- **Lockable Nested Tooltips (`UITooltip.hpp`, `UITooltipModule.hpp`):**
  - Adds `lockAfterSeconds` (with top SDF lock-progress bar) and middle-click pinning so hovering keywords/icons *inside* a locked tooltip spawns a stacked child tooltip at `+200` Z (*Civ VI* / *CK3* nested inspection).
- **Flecs Safety:** `UIGraphEdge` computes bounding quads in its update system (never assuming `from`/`to` `Transform2D`s are committed inside `OnSet`). Virtualized `UIScrollList`/`UITable` recycle slots inside their system pass with zero read-after-write hazards.

#### 2.] Example — `examples/main28.cpp` (*Path of Exile* Skill Tree & *Civilization VI* Strategy Empire Showcase)
- Top mode switcher (`UISegmentedControl`) toggling seamlessly between two complete genre showcases:
  1. ***Path of Exile* Passive Skill Tree:** Full-screen `UICanvas` (`minZoom = 0.25f`, `maxZoom = 2.0f`, `showGrid = true`) with **1,300+ circular/hex `UIButton` nodes** (`UILodVisibility` labels), **1,500+ `UIGraphEdge` connectors** (`Straight` & `QuadraticBezier` with locked dashes and animated allocated energy pulses), socketable Jewel `UIDropZone`s, live `UITextInput` search highlighter (`pulseSpeed > 0` + `canvas.focusOn`), and bottom `LiquidOrb` Life/Mana globes.
  2. ***Civilization VI* Strategy HUD & Tech Tree:** Top `ImperialGold` yield bar with **lockable nested `UITooltip`s** (`lockAfterSeconds = 0.75f` / middle-click), right-side horizontal & variable-height `UIScrollList` city production queue, Empire Reports `UIWindow` containing a **10,000-row virtualized sortable `UITable`**, an orthogonal `UIGraphEdge(OrthogonalH, arrowHead = true)` Tech Tree in `UICanvas`, and bottom-right circular Next-Turn wheel + `UIToastStack` badges.

---

### Phase 8: Performance Optimization, Budget Profiling & Automated Regression Suite

#### 1.] Implementation
- **Renderer Fast Path (`src/core/Transparent2DPackage.hpp`):**
  - Add dirty-tracked sorting fast path so `Transparent2DPackage` skips CPU back-to-front sorting on frames with zero transparent Z/topology mutations.
- **Budget & Batch Profiling:**
  - Audit `Transparent2DPackage` draw-batch counts, virtualized `UIScrollList`/`UIScrollMatrix`/`UITable` entity/slot reuse, and 1,500+ node `UICanvas` zoom/pan frame times against `MAX_MESHES_2D` (`16,384`), `MAX_TRANSFORMS_2D` (`16,384`), `MAX_CLIPS_2D` (`16,384`), and `MAX_FONT_GLYPHS` (`32,768`).
- **Automated ECS Regression Suite:**
  - Add headless ECS verification checks covering:
    1. Flecs deferred-observer safety (rapid widget creation, `OnSet` reconfiguration, and destruction with zero crashes and zero leaked child entities).
    2. `ClickBox2D` top-most Z occlusion, `blockPointer`/`passThroughHover`, and `ClickShape` (`Rect`/`Circle`/`Hexagon`).
    3. `Clip2DMode` (`Intersect`/`Override`/`Unclipped`) propagation and runtime `AutoClip2D` subtree rebinding.
    4. `UIFocus` cycling, `UIStack` auto-reflow, `UIDragDrop` `escapeClipOnDrag` + revert, and `UITable`/`UIScrollList`/`UIScrollMatrix` virtualization entity-count bounds.

#### 2.] Example — `examples/main29.cpp` (Live Stress Benchmark & Regression Verification Dashboard)
- Interactive stress-test harness displaying live frame time, ECS tick time, and active `Mesh2D`/`Transform2D`/`Clip2D`/`Glyph` budget bars (`UIProgressBar`) with one-click presets:
  - *50,000-Row Virtualized `UITable`*
  - *576-Cell Quad Stash `UIScrollMatrix`*
  - *1,500-Node / 1,800-Edge `UICanvas` Pan/Zoom*
  - *12 Overlapping Frosted-Glass `UIWindow`s*
  - *Rapid Widget Create/Rebuild/Destroy Churn*
- Supports a `--verify` CLI flag (or in-app "Run Regression Suite" button) that executes all automated ECS regression checks and prints a pass/fail summary.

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
  Phase 6: UIWindow (UIWindow/UIWindowManager), UIScrollMatrix (refined), UIDragDrop (refined), UITooltip (compare)
  Phase 7: UICanvas, UIGraphEdge, UIScrollList (refined), UITable, UITooltip (locking/nested)
  Phase 8: Transparent2DPackage optimization + automated regression suite
```

### 5.2 `UIModule` Import & System Execution Order
`UIModule` imports sub-modules in strict dependency order — **always importing containers before leaf widgets** so `.immediate().run(...)` `PreUpdate` build systems execute in creation order (containers -> leaves -> `OnUpdate` layout -> `PostFrame` GPU sync) with **zero 1-frame flicker or input lag**:

1. **Theme & Core Input (`PreUpdate` / `PostUpdate`):**
   - `UITheme`, `ClickBox2D` (top-most hover/click/scroll + `UIInputContext`), `UIFocus`
2. **Overlays & Window Stacking (intercept before underlying widgets):**
   - `UIPopup` (modal scrims, outside-click dismissal, Escape stack)
   - `UIWindow` (click-to-raise Z-order, draggable title bar, resize)
3. **Layout, Anchoring & Motion:**
   - `UIAnchor`, `UITween`
   - `UIStack`, `UICollapsible`, `UITabContainer`, `UIScrollList`, `UIScrollMatrix`, `UITable`, `UICanvas`
4. **Interactive Widgets:**
   - `UIPanel`, `UILabel`, `UIButton`, `UIToggle`, `UISlider`, `UIGauge`, `UITextInput`, `UIDropdown`, `UIKeybindCapture`, `UIGraphEdge`
5. **Cross-Widget Interactions & Floating Feedback:**
   - `UIDragDrop` (runs immediately after `ClickBox2D`, suppressing hover & handling Ghost/Move + `escapeClipOnDrag` + edge auto-scroll)
   - `UITooltip`, `UIToastStack`
6. **Core 2D GPU Sync (`EcsRequestPhases` in `PostFrame`):**
   - `EcsWorldTransform2D` -> `EcsEffectiveClip2D` -> `EcsUpdateTransform2D` -> `EcsRequestTransform2D` -> `EcsRequestVisual2D` -> `EcsRequestTransfer`

---

## 6. Implementation Checklist & Non-Negotiable Quality Standards

Before any Phase or `UI*` component/module is considered complete, it must satisfy all 9 checks:

1. **Flecs 4.1 Lifecycle & Zero-Flicker Safety:** Uses the Dirty-Tag Observer Pair + `.immediate().run(...)` `PreUpdate` Build System + single multi-term `OnRemove` observer; zero read-after-write inside observers/deferred systems; post-spawn layout deferred to `OnUpdate`; zero re-entrant `OnSet` loops.
2. **Entity-Tree Cleanliness:** Owns only the child handles recorded in `Component::UI*State`; never calls blind `e.children(destruct)`; cleans up cleanly on `OnRemove` / entity destruction.
3. **Theme + Override Duality:** Works out-of-the-box with zero pipeline/asset boilerplate via `UITheme` (auto-routing opaque vs translucent surfaces to Pass 1 vs Pass 2), while honoring explicit per-widget overrides.
4. **Clipping & Escape Compliance:** Works inside nested `UIScrollList`, `UIScrollMatrix`, `UIWindow`, and `UICanvas` via `Clip2DMode::Intersect`, and cleanly breaks out via `Clip2DMode::Override` / `Unclipped` for `Move`-dragged items, popups, dropdowns, and tooltips.
5. **Zero-Rebuild Hot Path:** Hover, press, drag, clip escape, scroll, value change, and animation never tear down or recreate child entities.
6. **AAA Visual Polish:** Crisp anti-aliased SDF edges and analytical UV-footprint + 4-tap RGSS SDF text at all sizes/zooms (including 8–14 px small text), proportional small-text drop shadows, bevel rim & soft shadow/glow support, single-draw textured+bordered icons (`Mesh2D::extra`), sRGB dithering, exact Pass 2 glassmorphism, and smooth exponential transitions.
7. **Input Hygiene:** Respects `UIInputContext::activeModal`, top-most Z occlusion, `enabled = false`, popup anchor/submenu outside-click guards (`ignoreAnchorOutsideClick` / `isPointInsideExtra`), and sets `pointerOverUI` / `keyboardCapturedByUI` accurately so 3D cameras and gameplay never conflict with UI.
8. **Generic Composition (for Containers):** Accepts arbitrary entities/components via slot callbacks (`createItem` / `items` / `createContent`) or direct `UILayoutItem` children with zero assumptions about child widget types.
9. **Phase Example & Budget Discipline:** Every phase ships with its runnable `examples/mainXX.cpp` covering all features introduced/extended in that phase, keeps all prior examples working, and keeps virtualized GPU counts bounded regardless of dataset size.
