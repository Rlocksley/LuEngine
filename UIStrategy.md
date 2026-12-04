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

## 2. Rendering & Analytical SDF Beauty Architecture

### 2.1 LuEngine's 2-Pass 2D Renderer (Implemented Foundation)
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

### 2.2 Mandatory Core 2D Upgrades (Phase 1 Prerequisites in `src/core/`)
Two compact `src/core/` extensions unlock single-draw AAA textured frames and exact ECS text measurement across the entire UI suite:

1. **Extend `Component::Mesh2D` / GPU `Mesh2D` with `glm::vec4 extra{0.f}`:**
   - Adds 16 bytes per `Mesh2D` slot (`16,384 × 16 B = 256 KB` VRAM).
   - Stores `borderColor` (rgba) independently of `uvRect` so a single `Mesh2D` draw call can render a **textured atlas icon with an SDF rounded/hex/circle mask AND a colored rarity border**, or carry extended SDF shader flags (bevel specular strength, inner shadow intensity, animated shimmer speed).
2. **Expose `FontPackage::measureText(font, text, size, lineSpacing, maxWidth)` to the ECS side:**
   - Reuses `TextLayout.hpp`'s exact FreeType metrics so `UILabel`, `UITooltip`, `UIStack`, `UICollapsible`, and `UITextInput` (exact click-to-place caret & horizontal scroll tracking) compute pixel-exact text dimensions without guessing.

### 2.3 Standardized `positionZ` Layer Bands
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

### 2.4 The 4-Shader Analytical SDF Suite
All UI visuals render on one unit-square geometry (`Mesh2D::Quad`, `Shape2D::Rectangle{.size = {1.f, 1.f}}`) paired with four clip-aware SDF fragment shaders sharing `mesh2d_ui.vert`:

#### 1. `mesh2d_ui_surface.frag` — Core Shapes, Bevels, Frames & Icons (Upgraded `mesh2d_ui.frag`)
Registered twice: once as Pass 1 opaque (`alphaToCoverageEnable = true`, crisp solid surfaces) and once as Pass 2 transparent (`TransparentGraphics2DPipelineConfig`, translucent glassmorphic panels & overlays).
- **Shape Primitives (`kind`):**
  - `0` Rounded Rectangle (circle/pill when `radius >= min(w, h) / 2`)
  - `1..15` Analytical SDF Vector Icons: `Check`, `ChevronDown`, `ChevronUp`, `Cross`, `ChevronRight`, `ChevronLeft`, `Plus`, `Minus`, `Search`, `Lock`, `Star`, `Gear`, `GripDots`, `SortAsc`, `SortDesc`
  - `16` Top-rounded rect (top tabs) / `17` Bottom-rounded rect (dropdown footers) / `18` Left-rounded / `19` Right-rounded (segmented controls)
  - `20` **Chamfered / Octagonal Frame** (45° cut corners — *Civ VI*, *Path of Exile*, Sci-Fi)
  - `21` **Regular Hexagon** (`sdHexagon` — *Civ VI* tile badges, *PoE* cluster sockets)
  - `22` **Diamond / Rhombus** (*PoE* keystone frames, *Civ VI* markers)
  - `23` **Notched Tactical Bracket** (corner-only frame border for selection reticles & sci-fi panels)
- **AAA Tactile Shading:**
  - Crisp outer anti-aliased edge (`coverage(d, aa)`) + outer border stroke (`coverage(d + bw, aa)`) using dedicated `Mesh2D::extra` border color (works simultaneously with textured `uvRect` icons!).
  - **1 px Inner Top Specular Rim / Bevel Highlight** via analytical SDF gradient normal — makes flat shapes read as machined metal, carved stone, or polished glass.
  - **Inset Inner Shadow** when `gradient < 0` (pressed buttons, recessed inventory slots, text input fields, progress tracks).
  - **sRGB-space Interleaved Gradient Noise Dithering** (preventing banding on dark slate/obsidian gradients).

#### 2. `mesh2d_ui_soft.frag` — Elevation Shadows, Blooms & Animated Halos (Upgraded `mesh2d_background.frag`)
- Registered via `registerTransparentMesh2DPipe` (Pass 2, `cullMode = VK_CULL_MODE_NONE`).
- Renders soft rounded/chamfered/circular/hex drop shadows (with directional Y-offset), colored arcane/selection outer glows, and sinusoidal breathing pulses driven by `camera.time` for focused inputs, legendary procs, and highlighted skill-tree nodes.

#### 3. `mesh2d_ui_progress.frag` — Linear Bars, Segmented Meters, Orbs & Cooldown Sweeps
- Registered via `registerTransparentMesh2DPipe` (Pass 2, supporting smooth translucent overlays and glowing leading edges).
- Modes:
  - **Linear Bar:** SDF rounded fill clipped at `progress` (`0..1`), animated diagonal sheen wave (`camera.time`), bright leading-edge energy spark, and vertical **segment dividers** (100-HP ticks, combo points, *Civ VI* turn segments).
  - **Radial Ring Gauge:** `abs(sdCircle(p, r)) - thickness` clipped by angular sweep `atan(p.y, p.x)` with rounded endcaps (*Civ VI* Next-Turn wheel, circular cast rings).
  - **Liquid Orb / Globe:** `sdCircle(p, r)` filled to `y = 1 - progress` with dual-sine wave meniscus animated by `camera.time`, radial fresnel rim sheen, and glossy top highlight (*Path of Exile* Life/Mana/ES globes).
  - **Radial Clock-Sweep Cooldown Overlay:** Translucent dark sector sweeping clockwise from 12 o'clock with a crisp glowing leading arm (*WoW* / *PoE* spell cooldowns).

#### 4. `mesh2d_ui_edge.frag` — SDF Graph Connectors & Splines (Skill Trees & Tech Trees)
- Registered via `registerTransparentMesh2DPipe` (Pass 2, allowing overlapping glowing splines and soft edge auras).
- Renders inside a single tight bounding quad per edge:
  - **Straight Segment** (`sdSegment`)
  - **Quadratic Bézier Arc** (`sdBezier` — *Path of Exile* circular node clusters)
  - **Orthogonal Elbow / Stepped Connector** (horizontal/vertical elbows with rounded corners — *Civilization VI* Tech & Civic trees)
- Visual states: **Locked** (dimmed / SDF-dashed), **Available** (crisp solid highlight), **Allocated / Highlighted** (bright core + soft outer SDF aura + animated energy pulse traveling along curve parameter `t` via `camera.time` + directional arrowhead when enabled).

### 2.5 Theme & Style System: One API, Infinite AAA Art Directions

```cpp
// 1. Reusable SDF surface description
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

// 2. Automatic state-driven styling (zero callback boilerplate!)
struct UIStateStyle {
    UISurface idle;
    UISurface hover;
    UISurface pressed;
    UISurface selected;
    UISurface disabled;
    UISurface focused;
    glm::vec4 textColor{0.92f, 0.95f, 0.98f, 1.f};
    glm::vec4 textDisabledColor{0.48f, 0.52f, 0.58f, 1.f};
    float transitionTime{0.08f};                  // exponential smoothing in seconds (0 = instant)
};

// 3. Global Singleton resolved automatically when widget assets/styles are left unset
struct UITheme {
    // Registered GPU assets (auto-populated by App::useDefaultUI / Lu::UI::registerDefaults)
    flecs::entity quadMesh;                       // Shape2D::Rectangle{1, 1}
    flecs::entity crispSurfacePipeline;           // Pass 1: Graphics2DPipelineConfig (alphaToCoverage = true)
    flecs::entity transparentSurfacePipeline;     // Pass 2: TransparentGraphics2DPipelineConfig (glass / translucent)
    flecs::entity softPipeline;                   // Pass 2: TransparentGraphics2DPipelineConfig (shadows / glows)
    flecs::entity progressPipeline;               // Pass 2: TransparentGraphics2DPipelineConfig (bars / orbs / sweeps)
    flecs::entity edgePipeline;                   // Pass 2: TransparentGraphics2DPipelineConfig (graph splines)
    flecs::entity font;
    flecs::entity fontPipeline;                   // Pass 2: TransparentGraphics2DPipelineConfig (font_clip)

    // Semantic style tokens
    UIStateStyle buttonPrimary;
    UIStateStyle buttonSecondary;
    UIStateStyle buttonDanger;
    UIStateStyle buttonGhost;
    UIStateStyle slot;
    UIStateStyle textInput;
    UIStateStyle toggle;
    UISurface panel;
    UISurface panelGlass;                         // Translucent glassmorphic panel (Pass 2)
    UISurface panelElevated;
    UISurface windowFrame;
    UISurface tooltip;
    UISurface modalScrim;                         // Full-screen dim scrim (Pass 2)
    UISurface scrollTrack;
    UIStateStyle scrollThumb;

    // Semantic palette (rarity / status / yields)
    glm::vec4 accent{0.22f, 0.72f, 0.95f, 1.f};
    glm::vec4 success{0.20f, 0.78f, 0.45f, 1.f};
    glm::vec4 warning{0.95f, 0.72f, 0.18f, 1.f};
    glm::vec4 danger{0.88f, 0.24f, 0.28f, 1.f};
    std::array<glm::vec4, 6> rarityColors;        // Common, Uncommon, Rare, Epic, Legendary, Unique
};
```

> **Automatic Pass Selection:** Whenever a widget resolves its body pipeline from `UITheme`, `surface.fill.a >= 0.999f` selects `crispSurfacePipeline` (Pass 1 opaque + MSAA alpha-to-coverage), while `surface.fill.a < 0.999f` automatically selects `transparentSurfacePipeline` (Pass 2 exact Z-sorted blending) — so switching a panel or window from opaque stone to translucent frosted glass is literally changing one alpha float!

**Built-in Theme Presets (`Lu::UI::Themes::*`):**
| Theme Preset | Shape Kind | Palette & Surface Feel | Target Feel |
| :--- | :--- | :--- | :--- |
| `ArcaneObsidian()` | Rounded (`r = 8..12`) | Deep navy/obsidian slate, luminous cyan/violet glows, crisp silver-blue rims | *World of Warcraft* / Modern Fantasy |
| `ImperialGold()` | Chamfered (`kind = 20`) | Warm royal navy & dark marble, brushed antique gold borders (`#C8A24A`), warm inner bevels | *Civilization VI* / 4X Strategy |
| `GrimIron()` | Chamfered + Hex (`20`/`21`) | Charcoal iron & weathered bronze, recessed dark stone slots, crimson/amber/azure jewel glows | *Path of Exile* / Dark ARPG |
| `TacticalSlate()` | Sharp/Notched (`r = 2..4`, `23`) | Matte carbon & smoked glass panels, high-contrast amber/teal telemetry accents, crisp 1 px borders | Sci-Fi Strategy / Clean Settings |

**Ergonomics — Setup & Widget Creation:**
```cpp
// Setup in main() — registers quadMesh, Pass 1 crisp + Pass 2 transparent/soft/progress/edge/font pipelines + UITheme
Lu::App("Strategy Game", false, 1280, 720)
    .useDefaultUI("assets/fonts/Cinzel.ttf", Lu::UI::Themes::ImperialGold())
    .importModule<MyGameUI>()
    .run();

// AAA button (assets, hover/press/glow transitions resolved from UITheme; explicit overrides still take precedence)
world.entity("EndTurnBtn")
    .set<Lu::Component::Transform2D>({.position = {1040.f, 620.f}, .positionZ = Lu::UI::Layer::HUD})
    .add<Lu::Component::Transform2DGpu>()
    .set(Lu::Component::UIButton{
        .text = "NEXT TURN",
        .size = {196.f, 52.f},
        .onClicked = [&](flecs::entity) { game.endTurn(); }
    });
```

---

## 3. Core UI Infrastructure Upgrades (Tier 0 Foundations)

### 3.1 Upgraded `ClickBox2D` & `UIInputContext`
Upgrades `ClickBox2D.hpp` / `ClickBox2DModule.hpp` to full strategy/MMO/ARPG input semantics:
- **Shape-aware hit-testing:** `enum class ClickShape : uint8_t { Rect, Circle, Hexagon };` (*PoE* circular/hex skill nodes, *Civ VI* circular turn/notification buttons).
- **Top-most hover & pointer occlusion:**
  - Only the **top-most** (highest `WorldTransform2D::positionZ`, tie-broken by entity id) `ClickBox2D` under the cursor receives `ClickBox2DHovered` / `Enter` / `Exit`.
  - `bool blockPointer{true}` prevents clicks, hover, and wheel events from leaking through panels, windows, and modal scrims to lower layers or the 3D world.
  - `bool passThroughHover{false}` allows transparent decorators to observe hover passively without blocking widgets behind them.
- **Full mouse & modifier vocabulary:**
  - Left, Right, and Middle click/press/release tags (`ClickBox2DRightClicked`, `ClickBox2DMiddleClicked`, `ClickBox2DDoubleClicked`).
  - Modifier bitmask snapshot (`UIMouseModifiers`: `Shift`, `Ctrl`, `Alt`) for Shift-click stack splitting, Ctrl-click quick transfer, and Alt-hover item comparison.
  - **Top-most Scroll Wheel routing:** `UIInputContext::topScrollTarget` identifies the highest-Z scrollable container (`UIScrollList`, `UIScrollMatrix`, `UICanvas`) under the cursor, respecting modal scrims and overlapping windows so nested scrollables never scroll simultaneously.
- **Global `Component::UIInputContext` (Singleton):**
  ```cpp
  struct UIInputContext {
      flecs::entity topHoverEntity;       // top-most ClickBox2D under cursor
      flecs::entity topScrollTarget;      // highest-Z scrollable container under cursor
      flecs::entity capturedEntity;       // entity holding active mouse press
      flecs::entity focusedEntity;        // entity holding keyboard focus
      flecs::entity activeModal;          // when valid, blocks all pointer/key input below modal Z
      UIMouseModifiers modifiers{};       // live Shift / Ctrl / Alt state
      bool pointerOverUI{false};          // 3D cameras / raycasters yield when true
      bool pointerCapturedByUI{false};    // true during drag / slider / scrollbar / press
      bool keyboardCapturedByUI{false};   // true during UITextInput / UIKeybindCapture
      bool suppressHover{false};          // true during active UIDragDrop
  };
  ```
  3D camera modules (`FlyingCamera`, `CharacterCamera`) and 3D unit picking early-out when `pointerOverUI` / `keyboardCapturedByUI` is true.

### 3.2 Hierarchical `Clip2D` Intersection + Subtree Clip Override / Escape
A single nearest-ancestor `Clip2D` without hierarchy breaks nested scrollables (`UITextInput` inside `UIScrollList` inside `UIWindow`), while *unconditional* intersection breaks dragging an entity **out** of a clipped container (e.g., `Move`-dragging a `UIButton` directly out of a `UIScrollMatrix` inventory onto an external Equipment `UIDropZone` without creating a Ghost copy, leaving an empty slot behind).

**Unified Solution — `Clip2DMode` + `EffectiveClip2D` Propagation (Zero Shader Changes):**

```cpp
enum class Clip2DMode : uint8_t {
    Intersect,   // Default: effective rect = intersect(nearestAncestorEffectiveClip, localRect)
    Override,    // Ignores ancestor Clip2D; sets effective rect = localRect for this subtree
    Unclipped    // Ignores all ancestor Clip2Ds; disables clipping for this entire subtree
};

struct Clip2D {
    glm::vec2 position{0.f, 0.f}; // top-left corner in world pixels (ignored when mode == Unclipped)
    glm::vec2 size{0.f, 0.f};     // width, height in world pixels (ignored when mode == Unclipped)
    Clip2DMode mode{Clip2DMode::Intersect};
};

// Maintained automatically by Module::Clip2D (mirrors Transform2D -> WorldTransform2D).
struct EffectiveClip2D {
    glm::vec2 position{0.f, 0.f};
    glm::vec2 size{0.f, 0.f};
    bool unclipped{false};
};
```

**How it works across `Clip2DModule`, `Mesh2DModule`, `Text2DModule`, and `ClickBox2DModule`:**
1. **Top-down `EffectiveClip2D` propagation (`Clip2DModule`):**
   - Runs every frame in `EcsRequestPhases` right after `EcsWorldTransform2D` and before `EcsRequestVisual2D`.
   - For each `Clip2D` entity in hierarchy order (parents before children):
     - `Intersect`: finds nearest ancestor `EffectiveClip2D`. If present and `!ancestor.unclipped`, computes axis-aligned rectangle intersection `intersect(ancestor, local)`; otherwise uses `local`. Sends the effective rect to GPU `Clip2DBuffer`.
     - `Override`: ignores ancestors and sends `local` directly to GPU `Clip2DBuffer`.
     - `Unclipped`: sets `EffectiveClip2D::unclipped = true` and does not clip its subtree.
2. **Dynamic Subtree Clip Rebinding (`Mesh2DModule` & `Text2DModule`):**
   - Leaves (`Mesh2D`, `Text2D`) continue to reference ONLY their nearest ancestor `Clip2D` (or `flecs::entity{}` = `UINT32_MAX` when the nearest ancestor `Clip2D` has `mode == Clip2DMode::Unclipped`).
   - When `Component::Clip2D` is **added, removed, or changes `mode`** on any entity at runtime, an observer walks that entity's descendants (stopping at any deeper `Clip2D` boundary) and re-resolves `mesh.clip` / `text.clip` immediately — **with zero widget rebuilds**.
3. **`ClickBox2DModule` compliance:**
   - Reads the nearest ancestor `EffectiveClip2D`: if `nullptr` or `unclipped == true`, skips clip rejection; otherwise tests `mouse` against the already-intersected `EffectiveClip2D` rectangle.

**Why this solves every clipping use case cleanly:**
- **Nested containers:** `UITextInput` inside `UIScrollList` inside `UIWindow` uses default `Clip2DMode::Intersect`, so the input's text and hit-box never leak outside either the scroll list or the window.
- **`Move`-drag out of `UIScrollMatrix` (no Ghost copy needed!):**
  1. Idle in bag: the item entity has no `Clip2D`, so it inherits the `UIScrollMatrix` viewport's `Clip2D(Intersect)` and clips cleanly while scrolling.
  2. Drag starts (`UIDragMode::Move` + `escapeClipOnDrag = true`): `UIDragDrop` attaches `Component::Clip2D{.mode = Clip2DMode::Unclipped}` to the dragged entity and raises its `positionZ` to `Layer::DragLayer`. Descendant `Mesh2D`/`Text2D`/`ClickBox2D` automatically unclip, letting the real entity glide smoothly outside the matrix over external `UIDropZone`s (e.g., Equipment paperdoll).
  3. Missed drop (`revertOnMiss = true`): `UIDragDrop` removes `Component::Clip2D` (automatically re-attaching descendants to the matrix's viewport `Clip2D`), restores `positionZ`, and snaps the entity back to its slot.
  4. Accepted drop: `onDrop` transfers/reparents the item entity into the target `UIDropZone` (clearing its temporary `Unclipped` component if reparented outside the clipped tree) and clears the source cell in `UIScrollMatrix(FixedSlots)`, leaving an empty drop-ready slot behind!
- **Logical-child popups & sub-viewports:** A `UIDropdown` popup, `UIContextMenu`, or `UITooltip` can be parented under a clipped widget (so destroying the widget automatically destroys its popup!) while carrying `Clip2D{.mode = Clip2DMode::Unclipped}` or `Clip2DMode::Override` so it renders freely above the entire screen.

### 3.3 Responsive Anchoring (`UIAnchor`)
Allows HUDs, windows, and menus to adapt cleanly across `1280×720`, `1920×1080`, `2560×1440`, and ultrawide viewports.

```cpp
enum class UIAnchorPreset : uint8_t {
    TopLeft, TopCenter, TopRight,
    MiddleLeft, Center, MiddleRight,
    BottomLeft, BottomCenter, BottomRight,
    StretchTop, StretchBottom, StretchLeft, StretchRight, StretchAll
};

struct UIAnchor {
    UIAnchorPreset preset{UIAnchorPreset::TopLeft};
    glm::vec2 offset{0.f, 0.f};     // margin / offset from anchor point
    glm::vec2 size{0.f, 0.f};       // explicit size (or margin inset for Stretch* presets)
    glm::vec2 pivot{-1.f, -1.f};    // normalized (0..1) origin on this widget; negative = auto-match preset
    bool matchParent{true};         // anchor to parent's UIRect/size when available; else screen viewport
};
```
- `Module::UIAnchor` runs before layout/render and updates `Transform2D::position` (and stretched dimensions) whenever the window resizes or parent bounds change.
- Entities without `UIAnchor` keep manual `Transform2D::position` untouched.

### 3.4 Keyboard Focus & Navigation (`UIFocus`)
- `Component::UIFocusable { int32_t tabOrder{0}; bool enabled{true}; bool showFocusRing{true}; }`
- `Module::UIFocus` manages `Tab` / `Shift+Tab` cycling within the active `UIWindow` or `UIModal`, `Escape` blur/close, `Enter`/`Space` activation on focused `UIButton` / `UIToggle`, and Arrow keys on `UISlider` / `UIStepper` / `UIDropdown`.
- Draws an animated SDF focus ring (Pass 2 soft glow at `z = +4`) when navigated via keyboard.

### 3.5 Micro-Interaction Tweening (`UITween`)
- `Component::UITween` provides one-shot and looping eased transitions (scale pop, slide-in, color/alpha fade, float-up combat/notification drift) without ad-hoc gameplay systems.
- Supports `EaseOutCubic`, `EaseOutBack`, `EaseInOutQuad`, and `Exponential`.

---

## 4. Complete `UIModule` Catalog (Existing + New UI Objects)

All components live in `src/component/UI*.hpp` and all modules live in `src/module/UI*Module.hpp` (imported automatically by `src/module/UIModule.hpp` inside `App::run()`).

---

### Tier 1: Primitive Display & Interactive Controls

#### 1.1 `UIPanel` *(New)*
The universal styled SDF frame, glass backdrop, card, divider, badge, or textured icon container.
```text
panel (Transform2D, Transform2DGpu, UIPanel, UIPanelState)
 |- shadow   (Transform2D -> Mesh2D, Pass 2 soft SDF; spawned when surface.glow.a > 0)
 |- body     (Transform2D -> Mesh2D, Pass 1 crisp or Pass 2 glass SDF; uses Mesh2D::extra for textured + rarity border in 1 draw)
 |- blocker  (ClickBox2D; active when blockPointer == true)
 `- title    (Transform2D -> Text2D; spawned when !title.empty())
```
- **Key fields:** `size`, `surface` (defaults to `UITheme::panel` or `UITheme::panelGlass`), `texture`, `uvRect`, `blockPointer{true}`, `title`, `titleAlign`.
- **Use cases:** HUD backdrops, translucent glass frames, resource pill frames, tooltip cards, dividers (`size = {width, 2.f}`), textured item frames with SDF rarity borders.

#### 1.2 `UILabel` *(New)*
Single-entity ergonomic text widget (eliminating manual 2-entity `Transform2D` + `Text2D` boilerplate), backed by `FontPackage::measureText` for exact sizing.
```text
label (Transform2D, Transform2DGpu, UILabel, UILabelState)
 |- icon     (Transform2D -> Mesh2D: texture or SDF vector icon; spawned when icon is set)
 |- shadow   (Transform2D -> Text2D, offset {1, 1}, dark drop shadow; spawned when dropShadow == true)
 `- text     (Transform2D -> Text2D)
```
- **Key fields:** `text`, `font`, `fontPipeline` (defaulted from `UITheme`), `fontSize`, `color`, `align`, `maxWidth`, `lineSpacing`, `dropShadow{true}`, `iconTexture` / `iconKind`, `iconSize`, `iconSpacing`.
- **Zero-rebuild update:** Mutating `label.text` or `label.color` updates only `state.textLeaf` (and `state.shadowLeaf`) and refreshes `UILayoutItem::size` via `measureText`.

#### 1.3 `UIButton` *(Existing — Refined)*
Retains `UIButtonMode` (`Momentary`, `Toggle`, `Radio`, `Hold`) and full compatibility with existing fields while adding:
- **Owned-part `UIButtonState`** (non-destructive; replaces blind `e.children(destruct)`).
- **`UIStateStyle style`** (defaulted from `UITheme::buttonPrimary`) for automatic smooth hover/press/selected/disabled SDF transitions without custom `style()` callbacks.
- **Icon + Label + Hotkey + Badge:** `iconTexture` / `iconKind` (SDF icon), `hotkeyText` (top-right corner, e.g. `"Q"`, `"Shift+1"`), and `badgeText` (bottom-right corner, e.g. stack count `"12"`).
- **Right-click, double-click & modifiers:** `onRightClicked(entity, modifiers)`, `onDoubleClicked(entity)`, `onClicked(entity)` (plus modifier overload).
- **`clickShape`:** `Rect`, `Circle`, or `Hexagon` (*Civ VI* circular buttons and *PoE* skill nodes ARE `UIButton`s).

#### 1.4 `UIToggle` *(New)*
Dedicated boolean control for Settings menus, map lenses, and filter checkboxes.
```text
toggle (Transform2D, Transform2DGpu, UIToggle, UIToggleState)
 |- hit       (ClickBox2D covering box + label)
 |- track     (Transform2D -> Mesh2D, crisp SDF square box or pill track)
 |- indicator (Transform2D -> Mesh2D: SDF checkmark / sliding pill knob / radio dot)
 `- label     (Transform2D -> Text2D; spawned when !label.empty())
```
- **Modes:** `UIToggleStyle::Checkbox` (SDF checkmark icon), `Switch` (smoothly sliding glowing pill knob), `Radio`.
- **Key fields:** `checked{false}`, `enabled{true}`, `label`, `style`, `smoothTime{0.10f}`, `onChanged(entity, bool checked)`.

#### 1.5 `UISlider` *(New)*
Precision continuous or stepped numeric slider for Settings menus, trade/gold amounts, and stack splitting.
```text
slider (Transform2D, Transform2DGpu, UISlider, UISliderState)
 |- hit      (ClickBox2D covering track + knob height; click-to-jump + drag + wheel nudge)
 |- track    (Transform2D -> Mesh2D, recessed SDF track)
 |- fill     (Transform2D -> Mesh2D, active SDF progress fill from min to value)
 |- ticks    (Transform2D -> Mesh2D, SDF tick marks when step > 0 and showTicks == true)
 |- knobGlow (Transform2D -> Mesh2D, Pass 2 soft SDF glow on hover/drag)
 |- knob     (Transform2D -> Mesh2D, crisp circular/pill SDF thumb)
 `- readout  (Transform2D -> Text2D formatted value, e.g. "75%", "90°", "144 FPS"; spawned when showReadout == true)
```
- **Key fields:** `min{0.f}`, `max{1.f}`, `value{0.5f}`, `step{0.f}` (`0` = continuous), `size{240.f, 28.f}`, `showTicks{false}`, `showReadout{true}`, `formatValue(float) -> std::string`, `wheelStep`, `onChanged(entity, float)`, `onChangeCommitted(entity, float)`.

#### 1.6 `UIProgressBar` & `UIRadialGauge` *(New)*
Two dedicated data-visualization widgets powered by `mesh2d_ui_progress.frag`.

**`UIProgressBar`** (Health, Mana, XP, Cast Bar, City Production):
```text
bar (Transform2D, Transform2DGpu, UIProgressBar, UIProgressBarState)
 |- background (Transform2D -> Mesh2D, recessed SDF frame)
 |- trail      (Transform2D -> Mesh2D, slower-easing damage/heal delta bar when trailSmoothTime > 0)
 |- fill       (Transform2D -> Mesh2D, mesh2d_ui_progress.frag: sheen + leading glow + segments)
 `- text       (Transform2D -> Text2D: e.g. "4,280 / 5,000 (86%)"; spawned when !label.empty())
```
- **Key fields:** `value{1.f}` (`0..1`), `trailSmoothTime{0.45f}`, `fillColor`, `fillEndColor`, `trailColor`, `segments{0}`, `shimmerSpeed`, `label`, `size`.

**`UIRadialGauge`** (Spell Cooldowns, PoE Health/Mana Orbs, Civ6 Next-Turn Wheel):
```text
gauge (Transform2D, Transform2DGpu, UIRadialGauge, UIRadialGaugeState)
 |- back     (Transform2D -> Mesh2D, dark orb/ring backdrop; spawned when backColor.a > 0)
 |- radial   (Transform2D -> Mesh2D, mesh2d_ui_progress.frag: Ring | LiquidOrb | CooldownSweep)
 |- frame    (Transform2D -> Mesh2D, ornate SDF ring border; spawned when borderWidth > 0)
 `- text     (Transform2D -> Text2D: e.g. "4.2s" or "1,420"; spawned when !text.empty())
```
- **Modes:** `RadialMode::Ring`, `LiquidOrb` (animated dual-sine wave meniscus), `CooldownSweep` (clockwise translucent pie sweep composable directly on top of a `UIButton`).
- **Key fields:** `mode`, `value{0.f}`, `radius{28.f}`, `thickness{6.f}`, `startAngle`, `clockwise{true}`, `color`, `glowColor`, `waveAmplitude`, `text`.

#### 1.7 `UITextInput` *(Existing — Refined)*
Retains all current UTF-8 editing, blinking caret, and clipping behavior while adding:
- **Owned-part `UITextInputState`** cleanup (non-destructive).
- **`placeholder` text** (dimmed hint when `text.empty() && !focused`).
- **`maskChar`** (`'*'` for passwords) and **`charFilter`** (`Any`, `Integer`, `Float`, or custom predicate).
- **Leading SDF search icon & trailing clear (`×`) button** (`showSearchIcon`, `showClearButton`).
- **Exact click-to-place caret & horizontal text scrolling** powered by `FontPackage::measureText`.
- **`UIFocus` integration** (`Tab`/`Shift+Tab`) and GLFW clipboard (`Ctrl+C`/`Ctrl+V`/`Ctrl+A`).

#### 1.8 `UIDropdown`, `UIStepper` & `UISegmentedControl` *(New)*
- **`UIDropdown`:** Composes a trigger `UIButton` (selected label + flipping SDF chevron) + an unclipped **`UIPopup`** (`Clip2DMode::Unclipped`) containing a **`UIScrollList`** of option rows (`options` vector or generic `createOption(slot, index, size)`), `maxPopupHeight{260.f}`, `searchable` (`UITextInput` filter header), `autoFlipUp{true}`, `onSelected(entity, uint32_t index)`.
- **`UIStepper`:** Left chevron button + centered value label + Right chevron button + `wrapAround` (`options`, `selectedIndex`, `onChanged`).
- **`UISegmentedControl`:** Horizontal bar of joined SDF buttons (left-rounded, square, right-rounded) with an animated sliding SDF selection pill (`UIButtonMode::Radio` semantics).

#### 1.9 `UIKeybindCapture` *(New)*
Essential for AAA Settings Menus (Controls / Action Bar Keybinds):
- Displays current binding (`"Ctrl + Shift + E"`, `"Mouse Right"`, `"Unbound"`).
- Clicking enters `listening = true` (pulsing SDF glow, sets `UIInputContext::keyboardCapturedByUI`).
- Captures the next key or mouse button (+ `UIMouseModifiers`), runs `onConflict` validation to highlight duplicates, and invokes `onBound(entity, binding)`. `Escape` cancels; `Backspace`/`Delete` clears.

---

### Tier 2: Polymorphic Slot-Based Containers & Layout

Every container uses the **same generic slot strategy** as `UIScrollList` and `UIScrollMatrix`: the container positions `slot` entities and never restricts what components live on them.

#### 2.1 `UIStack` (Horizontal / Vertical / Wrap Flex Layout) *(New)*
```text
stack (Transform2D, Transform2DGpu, UIStack, UIStackState)
 |- background (Transform2D -> Mesh2D; spawned when backgroundColor.a > 0)
 |- clip       (Clip2D(Intersect); spawned when clipOverflow == true)
 `- content    (Transform2D)
     |- slot 0 (Transform2D, Transform2DGpu) <- createItem / items[0] / direct UILayoutItem child
     |- slot 1 ...
```
- **Key fields:** `direction` (`Horizontal`, `Vertical`, `WrapHorizontal`, `WrapVertical`), `size` (`0` on an axis = auto-fit children), `padding{glm::vec4}`, `spacing{glm::vec2}`, `alignItems` (`Start`, `Center`, `End`, `Stretch`), `justifyContent` (`Start`, `Center`, `End`, `SpaceBetween`, `SpaceEvenly`), `itemCount`, `createItem`, `items`, `addItem`, `removeItem`.
- **`Component::UILayoutItem`** (`size`, `minSize`, `flexWeight`, `margin`, `visible`) on any slot/child enables mixed-size rows (`[Label 180px] [Slider flex=1] [ResetBtn 36px]`) and zero-rebuild auto-reflow whenever a child resizes (e.g. a `UICollapsible` animating open).

#### 2.2 `UIScrollList` *(Existing — Refined)*
Retains its clean API (`createItem`, `items`, `addItem`, `removeItem`, smooth wheel + thumb drag) and adds:
- **Owned-part `UIScrollListState`** cleanup (non-destructive).
- **Orientation:** `Vertical` or `Horizontal`.
- **Variable item sizes:** Reads `itemHeights` or child `UILayoutItem::size` (with uniform `itemHeight` kept as the O(1) fast path).
- **Virtualization (`bool virtualized`):** Spawns/recycles slots only inside `[firstVisible - buffer, lastVisible + buffer]`, keeping entity & `Mesh2D` count bounded (~30 slots) for 50,000-row lists.
- **Hierarchical `Clip2D(Intersect)`** & **top-most wheel routing** via `UIInputContext::topScrollTarget`.
- **Programmatic helpers:** `scrollToIndex(uint32_t)` and `autoScrollToBottom` (*WoW* chat / combat log).

#### 2.3 `UIScrollMatrix` *(Existing — Refined)*
Retains its row-major `(i, j)` API and adds:
- **Owned-part `UIScrollMatrixState`** cleanup (non-destructive).
- **Storage mode (`UIMatrixMode`):**
  - `Flow` (compacts on `addItem` / `removeItem`).
  - `FixedSlots` (fixed `rows × columns` grid where removing an item leaves an empty drop-ready slot — critical for *WoW* bags & *PoE* stash tabs, and pairs directly with `Move`-drag clip escape!).
- **Multi-cell item spans (`glm::uvec2 span{1, 1}`):** Supports Tetris-style *PoE*/*Diablo* items (`2×4` greatsword, `2×2` helmet) with `canPlace(i, j, span)` occupancy queries.
- **Virtualization** for giant grids (e.g. 576-cell *PoE* quad stash tabs).
- **Edge auto-scrolling** when dragging a `UIDraggable` (`Ghost` or `Move`) near the top/bottom 24 px margin of the viewport.

#### 2.4 `UITabContainer` *(New)*
```text
tabs (Transform2D, Transform2DGpu, UITabContainer, UITabContainerState)
 |- background (Transform2D -> Mesh2D; spawned when backgroundColor.a > 0)
 |- tabBar     (UIStack of tab header UIButtons in Radio mode + animated SDF active indicator)
 `- pageHost   (Transform2D + Clip2D(Intersect))
     `- page i (Transform2D, Transform2DGpu) <- tab.createContent(pageSlot, contentSize)
```
- **Key fields:** `size`, `tabPlacement` (`Top`, `Bottom`, `Left`, `Right`), `tabSize`, `activeTab{0}`, `std::vector<UITabDef> tabs` (`title`, `icon`, `badgeCount`, `colorAccent`, `createContent(pageSlot, contentSize)`, `createTabHeader` override), `keepPagesAlive{true}` (disables inactive pages without destroying their scroll/input state), `onTabChanged(entity, uint32_t)`.

#### 2.5 `UICollapsible` *(New)*
```text
collapsible (Transform2D, Transform2DGpu, UICollapsible, UICollapsibleState, UILayoutItem)
 |- header   (UIButton + title + rotating SDF chevron icon + right-side badge)
 `- bodyClip (Clip2D(Intersect) whose height smoothly eases 0 <-> contentHeight)
     `- body (Transform2D, Transform2DGpu) <- createContent(bodySlot, width)
```
- **Key fields:** `title`, `width`, `headerHeight{36.f}`, `contentHeight` (auto-measured from child `UIStack` when `0`), `expanded{true}`, `smoothTime{0.14f}`, `createContent(bodySlot, width)`, `onToggled(entity, bool)`.
- Updates `UILayoutItem::size.y` every frame while easing so parent `UIStack` / variable-height `UIScrollList` smoothly shifts siblings.

#### 2.6 `UITable` *(New)*
```text
table (Transform2D, Transform2DGpu, UITable, UITableState)
 |- background (UIPanel)
 |- headerRow  (UIStack(Horizontal) of sortable column header UIButtons with SDF sort chevrons)
 `- bodyList   (UIScrollList(virtualized=true))
     `- row r  (Transform2D -> UIStack(Horizontal) + alternating row tint + row selection ClickBox2D)
         |- cell (r, 0) <- column[0].createCell(slot, rowIndex, cellSize)
         |- cell (r, 1) ...
```
- **Key fields:** `size`, `rowHeight{36.f}`, `rowCount`, `selectable{true}`, `selectedRow`, `std::vector<UITableColumn> columns` (`title`, `width` / `flexWeight`, `sortable{true}`, `align`, generic `createCell(slot, row, cellSize)`), `sortColumn`, `sortAscending`, `onSortRequested`, `onRowSelected`, `onRowDoubleClicked`.

#### 2.7 `UIWindow` & `UIWindowManager` *(New)*
```text
window (Transform2D, Transform2DGpu, UIWindow, UIWindowState)
 |- shadow      (Transform2D -> Mesh2D, Pass 2 soft SDF elevation shadow)
 |- frame       (Transform2D -> Mesh2D, Pass 1 crisp or Pass 2 glass SDF window frame)
 |- blocker     (ClickBox2D blocking clicks/hover/scroll from reaching world or lower windows)
 |- titleBar    (Transform2D + UIDraggable(Move, bounds=screen) -> title Label + minimize/close UIButtons)
 |- contentClip (Clip2D(Intersect))
 |   `- content (Transform2D, Transform2DGpu) <- createContent(contentSlot, contentSize)
 `- resizeGrip  (bottom-right UIDraggable + SDF grip icon when resizable == true)
```
- **`UIWindowManager` (Singleton):** Clicking any `UIWindow` promotes its `positionZ` into `Layer::ActiveWindow` and re-stacks sibling windows cleanly. Supports `closable`, `closeOnEscape`, `collapsible`, `movable`, `resizable` (`minSize`, `maxSize`), `clampToScreen{true}`, and `visible` toggle.

---

### Tier 3: Overlays, Popups & Feedback

#### 3.1 `UITooltip` & `UITooltipHost` *(New)*
Attach `Component::UITooltip` to **any** entity that has or owns a `ClickBox2D`:
```cpp
slot.set(Lu::Component::UITooltip{
    .delay = 0.25f,
    .lockAfterSeconds = 0.75f, // > 0 or middle-click pins tooltip open (Civ6 / CK3 nested inspection!)
    .createContent = [=](flecs::entity root) {
        // Arbitrary UIStack, UILabel, UIProgressBar, dividers, or interactive keyword buttons
    },
    .createCompareContent = [=](flecs::entity compareRoot) {
        // Rendered side-by-side when Shift / Alt is held (WoW / PoE equipped item comparison!)
    }
});
```
- Simple mode (`title`, `subtitle`, `body`, `accentColor`) auto-sizes cleanly via `FontPackage::measureText`.
- **`UITooltipHost` (Singleton):** Renders in `Layer::Tooltip` (`45,000+`) with `Clip2DMode::Unclipped`, auto-flips/clamps within screen edges, supports side-by-side comparison cards, and stacks locked nested tooltips at `+200` Z per depth with a thin top SDF lock-progress bar.

#### 3.2 `UIPopup`, `UIContextMenu` & `UIModal` *(New)*
- **`UIPopup`:** High-Z (`Layer::Popup`) container with `Clip2DMode::Unclipped`, anchored to a screen point or target entity, screen-edge flip/clamp, `dismissOnOutsideClick{true}`, `dismissOnEscape{true}`, and generic `createContent(slot)`.
- **`UIContextMenu`:** Built on `UIPopup` + `UIStack` (`label`, `icon`, `shortcutHint`, `enabled`, `isSeparator`, `onSelect`, nested `subItems` opening cascading submenus). Convenience helper: `Lu::UI::openContextMenu(world, cursorPos, items)`.
- **`UIModal`:** Full-screen translucent Pass 2 scrim (`Layer::Modal`, `blockPointer = true`, cleanly dimming all lower-Z opaque panels AND text!) + centered `UIPanel` + title + generic `createContent(slot)` + action buttons + `dismissOnEscape` + countdown auto-revert timer (`countdownSeconds`, `onTimeout`).

#### 3.3 `UIToastStack` *(New)*
Anchored notification stack (`Layer::Toast` or `Layer::HUD`) supporting both **Banner Toasts** (auto-expire with SDF progress bar) and **Circular Strategy Badges** (*Civ VI* right-side alerts: left-click jumps camera, hover expands pill, right-click dismisses), animated via `UITween`.

---

### Tier 4: Spatial Graph & Pan-Zoom Canvas (*Path of Exile* & *Civ VI* Trees)

#### 4.1 `UICanvas` *(New — Generic Pan & Zoom 2D Viewport)*
```text
canvas (Transform2D, Transform2DGpu, UICanvas, UICanvasState)
 |- background (Transform2D -> Mesh2D, SDF grid / parchment / starfield backdrop)
 |- viewport   (Clip2D(Intersect): clips all graph nodes & edges to canvas bounds)
 |   `- world  (Transform2D + Transform2DGpu: position = pan, scale = {zoom, zoom})
 |       |- edgeLayer  (Transform2D at z = +1: holds UIGraphEdge entities)
 |       `- nodeLayer  (Transform2D at z = +10: holds arbitrary node entities!)
 `- hit        (ClickBox2D: captures empty-space drag-pan and wheel zoom-to-cursor)
```
- Because `WorldTransform2D` composes parent scale/translation and `ClickBox2D` transforms the cursor via `glm::inverse(worldTransform.getMatrix())`, every `UIButton`, `UIDropZone`, `UITooltip`, and SDF shape inside `nodeLayer` automatically pans, zooms with infinite SDF crispness, clips cleanly, and hit-tests accurately at any zoom.
- **Key fields:** `size`, `contentBounds`, `zoom{1.f}`, `minZoom{0.25f}`, `maxZoom{2.5f}`, `zoomStep{0.15f}`, `smoothTime{0.12f}`, `pan`, `panButton`, `showGrid{true}`, `gridSpacing{64.f}`, `gridColor`, `focusOn(canvasPos, targetZoom)`, `screenToCanvas`, `canvasToScreen`, and `Component::UILodVisibility { float minZoom; }` to hide fine text when zoomed far out on 1,300+ node trees.

#### 4.2 `UIGraphEdge` *(New — Analytical SDF Spline Connector)*
```cpp
enum class UIEdgeCurve : uint8_t { Straight, QuadraticBezier, OrthogonalH, OrthogonalV };
enum class UIEdgeVisualState : uint8_t { Locked, Available, Allocated, Highlighted };

struct UIGraphEdge {
    flecs::entity from;
    flecs::entity to;
    glm::vec2 fromOffset{0.f};
    glm::vec2 toOffset{0.f};
    UIEdgeCurve curve{UIEdgeCurve::Straight};
    float curveBend{0.f};
    float thickness{3.f};
    UIEdgeVisualState state{UIEdgeVisualState::Locked};
    glm::vec4 color{0.30f, 0.36f, 0.44f, 0.85f};
    glm::vec4 activeColor{0.95f, 0.78f, 0.30f, 1.f};
    glm::vec4 glowColor{1.f, 0.82f, 0.35f, 0.55f};
    float pulseSpeed{1.2f};
    bool dashedWhenLocked{true};
    bool arrowHead{false};
};
```
- Computes the tight bounding quad between `from` and `to` (plus curve control point & glow margin), renders via `mesh2d_ui_edge.frag` in Pass 2, and tracks node movement automatically.

---

### Tier 5: Refinements to Existing `UIDragDrop`
- **`escapeClipOnDrag{true}` for `UIDragMode::Move`:** Automatically attaches `Clip2D{.mode = Clip2DMode::Unclipped}` during drag and removes it on cancel/revert, enabling true copy-free `Move` dragging out of clipped `UIScrollMatrix` / `UIScrollList` / `UIWindow` containers!
- **Modifier forwarding:** Passes `UIMouseModifiers` into `onDragStart` and `onDrop` (Shift-drag stack split, Ctrl-drag quick transfer).
- **Edge auto-scrolling:** Smoothly scrolls `UIScrollList` / `UIScrollMatrix` when dragging near the top/bottom 24 px viewport margin.
- **`onDropOutside(draggable, cursorPos)`:** Fires when released over empty 3D world (remove from action bar, destroy-item confirmation modal).
- **Reorder indicator for `UIStack` / `UIScrollList`:** Renders a glowing SDF insertion bar between slots when reordering items (e.g., *Civ VI* city production queue).

---

## 5. Genre Blueprints: Proving Simplicity & Expressiveness

### 5.1 *Civilization VI* — 4X Strategy HUD & Tech Tree
- **Top Yield Bar:** `UIAnchor(StretchTop)` -> `UIPanel(ImperialGold)` -> `UIStack(Horizontal)` of `UILabel`s with `UITooltip(lockAfterSeconds=0.75f)` yield breakdowns.
- **City Inspector (Right):** `UIAnchor(StretchRight)` -> `UIPanel` -> `UITabContainer` (`Overview`, `Production`, `Buildings`, `Citizens`) -> `UIScrollList` of `UICollapsible` groups -> `UIButton` rows with `UIProgressBar` + `UIDraggable` queue reordering.
- **Empire Reports Window:** `UIWindow` -> `UITabContainer` -> `UITable` (virtualized sortable Cities / Yields / Trade Routes).
- **Next-Turn Control & Alerts (Bottom-Right):** `UIAnchor(BottomRight)` -> `UIButton(ClickShape::Circle)` + `UIRadialGauge(Ring)` + `UIToastStack` circular badges.
- **Tech / Civic Tree:** `UIWindow(fullscreen)` -> `UITextInput` search + `UISegmentedControl` era jump -> `UICanvas` + `UIGraphEdge(OrthogonalH, arrowHead=true)` + Tech Cards (`UIButton` + `UIProgressBar` + `UIStack` icons + `UITooltip`).

### 5.2 *World of Warcraft* — MMORPG HUD, Action Bars & Inventory
- **Unit Frames (Top-Left):** `UIAnchor(TopLeft)` -> `UIPanel` -> Portrait (`UIPanel` circle mask + rarity border via `Mesh2D::extra`) + `UIStack(Vertical)` of `UIProgressBar(trailSmoothTime=0.45f)` + `UIStack(WrapHorizontal)` buff icons (`UIPanel` + `UIRadialGauge(CooldownSweep)` + `UITooltip`).
- **Action Bars (Bottom-Center):** `UIAnchor(BottomCenter)` -> `UIStack(Horizontal)` of 12 slots, each on one entity: `UIButton(hotkeyText)` + `UIDraggable(Ghost)` + `UIDropZone(Spell|Item)` + `UIRadialGauge(CooldownSweep)` + `UITooltip`.
- **Movable Bags & Paperdoll:**
  - Bag: `UIWindow` -> `UITextInput` filter + `UIScrollMatrix(FixedSlots)` where each item supports `UIDraggable(Move, escapeClipOnDrag=true)` or `Ghost`, `UIDropZone`, `UIButton(onRightClicked -> UIContextMenu)`, and `UITooltip(createCompareContent)`.
  - Paperdoll: `UIWindow` -> Left/Right `UIStack(Vertical)` of typed `UIDropZone`s (`Head`, `Chest`, `Weapon`, `Trinket`).
- **Tabbed Chat Window (Bottom-Left):** `UIAnchor(BottomLeft)` -> `UIWindow(panelGlass)` -> `UITabContainer` -> `UIScrollList(virtualized=true, autoScrollToBottom=true)` + `UITextInput(onSubmit)`.

### 5.3 *Path of Exile* — Complex Passive Skill Tree & Multi-Cell Stash
- **Passive Skill Tree:** Full-screen `UICanvas(minZoom=0.25f, maxZoom=2.0f, showGrid=true)` with 1,300+ `UIButton(Circle/Hexagon)` nodes (+ `UIDropZone` jewel sockets + `UILodVisibility` labels) and 1,500+ `UIGraphEdge(Straight/QuadraticBezier)` connectors + top `UITextInput` search highlighter (`pulseSpeed > 0` + `canvas.focusOn`).
- **Life / Mana / ES Globes:** `UIAnchor(BottomLeft/BottomRight)` -> `UIRadialGauge(LiquidOrb)`.
- **Stash Tabs:** `UIWindow` -> `UITabContainer(colorAccent)` -> `UIScrollMatrix(FixedSlots, multi-cell span)` + `UIDragDrop`.

### 5.4 Complex AAA Settings Menu
- **Outer Shell:** `UIModal` / `UIWindow` -> `UITabContainer(tabPlacement=Left)` (`Graphics`, `Audio`, `Controls`, `Gameplay`, `Interface`).
- **Each Page:** `UIScrollList(variableHeight=true)` of `UICollapsible` groups containing `UIStack(Vertical)` rows built from `UIStack(Horizontal)` pairing `UILabel` + `UIDropdown` / `UIStepper` / `UISegmentedControl` / `UISlider` / `UIToggle(Switch)` / `UIKeybindCapture` + hover `UITooltip`s.
- **Footer:** `UIStack(Horizontal)` with `Reset Defaults`, `Revert`, and `Apply` (`UIButton`) -> spawns a `UIModal` confirmation dialog with a 15-second auto-revert `UIProgressBar` over the live translucent Pass 2 scrim.

---

## 6. Module Architecture, Execution Order & File Plan

### 6.1 Directory & File Layout

```text
src/core/ (Core Prerequisites — Option 3B Already Completed)
  PipelineConfig.hpp              (DONE: Graphics2DPipelineConfig + TransparentGraphics2DPipelineConfig)
  Transparent2DPackage.hpp        (DONE: Pass 2 Z-sorted interleaved Mesh2D + Font renderer)
  component/Clip2D.hpp            (Phase 1: add Clip2DMode + EffectiveClip2D)
  modul/Clip2DModule.hpp          (Phase 1: hierarchical EffectiveClip2D propagation + subtree clip rebinding)
  component/Mesh2D.hpp            (Phase 1: add glm::vec4 extra for textured + bordered SDF shapes)
  FontPackage.hpp/.cpp            (Phase 1: expose measureText() to ECS)

shader/
  mesh2d_ui.vert                  (shared SDF vertex shader; passes Mesh2D::extra)
  mesh2d_ui_surface.frag          (upgraded mesh2d_ui.frag: shapes, bevels, icons, chamfer/hex/diamond, textured+border)
  mesh2d_ui_soft.frag             (upgraded mesh2d_background.frag: shadows, glows, animated pulse)
  mesh2d_ui_progress.frag         (NEW: linear bars, segments, radial rings, liquid orbs, cooldown sweeps)
  mesh2d_ui_edge.frag             (NEW: straight, quadratic Bezier, orthogonal SDF graph edges)
  font_clip.vert / font_clip.frag (existing clipped SDF text)

src/component/
  ClickBox2D.hpp                  (upgraded: shapes, R/M/double-click, modifiers, UIInputContext)
  UITheme.hpp                     (NEW: UISurface, UIStateStyle, UITheme singleton, 4 theme presets)
  UIAnchor.hpp                    (NEW: responsive anchoring & UILayoutItem)
  UIFocus.hpp                     (NEW: focusable & keyboard navigation context)
  UITween.hpp                     (NEW: micro-interaction interpolation)
  UIPanel.hpp                     (NEW)
  UILabel.hpp                     (NEW)
  UIButton.hpp                    (refined: UIButtonState, UIStateStyle, icons, hotkeys, badges, right-click)
  UIToggle.hpp                    (NEW)
  UISlider.hpp                    (NEW)
  UIGauge.hpp                     (NEW: UIProgressBar + UIRadialGauge)
  UITextInput.hpp                 (refined: placeholder, filter, mask, clear/search icons, click-to-caret, focus)
  UIDropdown.hpp                  (NEW: UIDropdown + UIStepper + UISegmentedControl)
  UIKeybindCapture.hpp            (NEW)
  UIStack.hpp                     (NEW: H/V/Wrap flex container)
  UIScrollList.hpp                (refined: horizontal, variable height, virtualization)
  UIScrollMatrix.hpp              (refined: FixedSlots mode, multi-cell spans, virtualization, edge auto-scroll)
  UITabContainer.hpp              (NEW)
  UICollapsible.hpp               (NEW)
  UITable.hpp                     (NEW)
  UIWindow.hpp                    (NEW: UIWindow + UIWindowManager)
  UIPopup.hpp                     (NEW: UIPopup + UIContextMenu + UIModal)
  UITooltip.hpp                   (NEW: UITooltip + UITooltipHost)
  UIToastStack.hpp                (NEW)
  UICanvas.hpp                    (NEW: pan/zoom spatial viewport + UILodVisibility)
  UIGraphEdge.hpp                 (NEW: SDF node-to-node connector)
  UIDragDrop.hpp                  (refined: escapeClipOnDrag, modifiers, auto-scroll, onDropOutside, reorder bar)

src/module/
  UIModule.hpp                    (top-level aggregator imported by App.hpp)
  UIThemeModule.hpp               (NEW: registers UITheme singleton + App::useDefaultUI / Lu::UI::registerDefaults)
  ClickBox2DModule.hpp            (upgraded)
  UIAnchorModule.hpp              (NEW)
  UIFocusModule.hpp               (NEW)
  UITweenModule.hpp               (NEW)
  UIPanelModule.hpp               (NEW)
  UILabelModule.hpp               (NEW)
  UIButtonModule.hpp              (refined)
  UIToggleModule.hpp              (NEW)
  UISliderModule.hpp              (NEW)
  UIGaugeModule.hpp               (NEW)
  UITextInputModule.hpp           (refined)
  UIDropdownModule.hpp            (NEW)
  UIKeybindCaptureModule.hpp      (NEW)
  UIStackModule.hpp               (NEW)
  UIScrollListModule.hpp          (refined)
  UIScrollMatrixModule.hpp        (refined)
  UITabContainerModule.hpp        (NEW)
  UICollapsibleModule.hpp         (NEW)
  UITableModule.hpp               (NEW)
  UIWindowModule.hpp              (NEW)
  UIPopupModule.hpp               (NEW)
  UITooltipModule.hpp             (NEW)
  UIToastStackModule.hpp          (NEW)
  UICanvasModule.hpp              (NEW)
  UIGraphEdgeModule.hpp           (NEW)
  UIDragDropModule.hpp            (refined)
```

### 6.2 `UIModule` Import & System Execution Order
`UIModule` imports sub-modules in strict dependency order so every frame settles with **zero 1-frame input lag**:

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

## 7. Phased Implementation Roadmap

### Completed Core Foundation (Phase 0 — Done)
- Split `Graphics2DPipelineConfig` (Pass 1 opaque/alpha-to-coverage `Mesh2D`) and `TransparentGraphics2DPipelineConfig` (Pass 2 Z-sorted blended `Mesh2D` + `Font`).
- Implemented `Transparent2DPackage` with exact back-to-front `(positionZ, isFont, pipeId, stableId)` sorting, CPU culling, coalesced `TextEntry::validRuns`, and batched indirect draws.

### Phase 1: Core 2D Extensions, Clip Hierarchy, Theme & SDF Shader Suite
- **Goal:** Land all remaining `src/core/` prerequisites, hierarchical + override clipping, input upgrades, theming, and the full 4-shader SDF suite.
- **Deliverables:**
  1. Add `glm::vec4 extra` to `Component::Mesh2D` / GPU `Mesh2D` and expose `FontPackage::measureText(...)` to ECS.
  2. Implement `Clip2DMode` (`Intersect`, `Override`, `Unclipped`), `EffectiveClip2D` propagation, and dynamic descendant clip rebinding in `Clip2DModule` / `Mesh2DModule` / `Text2DModule`.
  3. Upgrade `ClickBox2D` / `ClickBox2DModule`: top-most hover, `blockPointer`, `passThroughHover`, Right/Middle/Double-click, `UIMouseModifiers`, `topScrollTarget`, `ClickShape` (`Rect`/`Circle`/`Hexagon`), `UIInputContext` singleton, and `EffectiveClip2D` hit-testing.
  4. Upgrade `UIButton`, `UIScrollList`, `UIScrollMatrix`, `UITextInput` to **non-destructive owned-part `UI*State` cleanup**.
  5. Implement `UITheme`, `UISurface`, `UIStateStyle`, `App::useDefaultUI` / `Lu::UI::registerDefaults`, and the 4 theme presets (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, `TacticalSlate`).
  6. Implement `mesh2d_ui_surface.frag`, `mesh2d_ui_soft.frag`, `mesh2d_ui_progress.frag`, and `mesh2d_ui_edge.frag`.
  7. Implement `UIAnchor`, `UIFocus`, `UITween`, `UIPanel`, `UILabel`.
- **Verification:** Existing `main19`/`main20`/`main21` stay green, plus automated ECS tests for top-most hit-testing, circular/hex hit shapes, `Clip2DMode::Intersect` nesting, and `Clip2DMode::Override`/`Unclipped` escape.

### Phase 2: Controls & Complex AAA Settings Menu
- **Goal:** Complete all form controls, layout stack, popups, tooltips, tabs, and collapsibles.
- **Deliverables:**
  1. Implement `UIStack` (`Horizontal`, `Vertical`, `Wrap`, `UILayoutItem` flex weights & auto-reflow).
  2. Implement `UIToggle` (`Checkbox`, `Switch`, `Radio`), `UISlider` (continuous/stepped/ticks/readout), `UIKeybindCapture`.
  3. Implement `UIPopup`, `UIContextMenu`, `UIModal` (translucent Pass 2 scrim + countdown timer), `UITooltip` (simple + rich generic content).
  4. Implement `UIDropdown` (`UIPopup` + `UIScrollList` + search filter), `UIStepper`, `UISegmentedControl`.
  5. Implement `UITabContainer` and `UICollapsible`.
  6. Refine `UITextInput` (placeholder, filters, mask, search/clear buttons, `measureText` click-to-caret & horizontal scroll, `UIFocus`, clipboard).
- **Verification:** `examples/main22.cpp` — Complete AAA Settings Menu (*Graphics / Audio / Controls / Gameplay / Interface*, live 4-theme switcher, translucent `UIModal` countdown confirmation).

### Phase 3: Windows, Gauges & MMORPG HUD / Inventory Showcase
- **Goal:** Complete *World of Warcraft*-grade HUD, action bars, movable glass/opaque windows, and copy-free `Move` + `Ghost` fixed-slot inventory.
- **Deliverables:**
  1. Implement `UIProgressBar` (damage-lag trail, segments, sheen) and `UIRadialGauge` (`Ring`, `LiquidOrb`, `CooldownSweep`).
  2. Implement `UIWindow` + `UIWindowManager` (click-to-raise Z-order, draggable title bar, close/minimize, resize grip, screen clamping).
  3. Upgrade `UIScrollMatrix` (`FixedSlots`, multi-cell `span`, edge auto-scroll) and `UIDragDrop` (`escapeClipOnDrag` for `Move` mode, modifiers, `onDropOutside`, reorder bar).
  4. Implement `UIToastStack`.
  5. Add `UITooltip` side-by-side comparison cards (`Shift`/`Alt`).
- **Verification:** `examples/main23.cpp` — MMORPG HUD & Inventory Demo (unit frames with lag bars, 12-slot action bar with cooldown sweeps, movable `UIWindow` bag with `Move`-drag clip escape into paperdoll `UIDropZone`s, right-click `UIContextMenu`, comparison tooltips, translucent glass tabbed chat window).

### Phase 4: Spatial Canvas, Graph Edges, Data Tables & PoE / Civ VI Showcases
- **Goal:** Complete giant pan/zoom node graphs and virtualized sortable strategy tables.
- **Deliverables:**
  1. Implement `UICanvas` (pan/zoom-to-cursor, inertia, bounds, SDF grid, `focusOn`, `UILodVisibility`).
  2. Implement `UIGraphEdge` (`Straight`, `QuadraticBezier`, `OrthogonalH`/`V`, locked dashes, allocated animated SDF pulse & glow, arrowheads).
  3. Upgrade `UIScrollList` (horizontal orientation, variable heights, virtualization for 50,000+ rows).
  4. Implement `UITable` (sortable multi-column generic-cell data table over virtualized `UIScrollList`).
  5. Add *Civ VI*/*CK3* tooltip locking (`lockAfterSeconds` / middle-click nested tooltips).
- **Verification:**
  - `examples/main24.cpp` — *Path of Exile* Passive Skill Tree + Liquid Orbs + Live Search Highlighting + Jewel Socket `UIDropZone`s (1,300+ nodes & 1,500+ edges).
  - `examples/main25.cpp` — *Civilization VI* Strategy HUD + Orthogonal Tech Tree + Sortable Empire Report `UITable` + Circular Turn Wheel & Notification Stack.

### Phase 5: Optimization, Stress Benchmarks & Regression Suite
- **Goal:** Validate AAA frame budgets and lock in correctness across all modules.
- **Deliverables:**
  1. Dirty-tracked sorting fast path in `Transparent2DPackage` (skip CPU sort on frames with zero transparent Z/topology mutations).
  2. Profile `Transparent2DPackage` batch counts, virtualized `UIScrollList`/`UIScrollMatrix`/`UITable` slot recycling, and 1,500+ node `UICanvas` zoom/pan performance against `MAX_MESHES_2D` / `MAX_TRANSFORMS_2D` budgets.
  3. Comprehensive automated ECS test suite covering `ClickBox2D`, `Clip2DMode` (`Intersect`/`Override`/`Unclipped`), `UIFocus`, `UIStack` reflow, `UIDragDrop` clip escape & revert, and `UITable` virtualization.

---

## 8. Implementation Checklist & Non-Negotiable Quality Standards

Before any `UI*` component/module is considered complete, it must satisfy all 8 checks:

1. **Entity-Tree Cleanliness:** Owns only the child handles recorded in `Component::UI*State`; never calls blind `e.children(destruct)`; cleans up cleanly on `OnRemove` / entity destruction.
2. **Theme + Override Duality:** Works out-of-the-box with zero pipeline/asset boilerplate via `UITheme` (auto-routing opaque vs translucent surfaces to Pass 1 vs Pass 2), while honoring explicit per-widget overrides.
3. **Clipping & Escape Compliance:** Works inside nested `UIScrollList`, `UIScrollMatrix`, `UIWindow`, and `UICanvas` via `Clip2DMode::Intersect`, and cleanly breaks out via `Clip2DMode::Override` / `Unclipped` for `Move`-dragged items, popups, dropdowns, and tooltips.
4. **Zero-Rebuild Hot Path:** Hover, press, drag, clip escape, scroll, value change, and animation never tear down or recreate child entities.
5. **AAA Visual Polish:** Crisp anti-aliased SDF edges at all scales/zooms, bevel rim & soft shadow/glow support, single-draw textured+bordered icons (`Mesh2D::extra`), sRGB dithering, exact Pass 2 glassmorphism, and smooth exponential transitions.
6. **Input Hygiene:** Respects `UIInputContext::activeModal`, top-most Z occlusion, `enabled = false`, and sets `pointerOverUI` / `keyboardCapturedByUI` accurately so 3D cameras and gameplay never conflict with UI.
7. **Generic Composition (for Containers):** Accepts arbitrary entities/components via slot callbacks (`createItem` / `items` / `createContent`) or direct `UILayoutItem` children with zero assumptions about child widget types.
8. **Budget Discipline:** Virtualized containers (`UIScrollList`, `UIScrollMatrix`, `UITable`) keep active GPU `Mesh2D`/`Transform2D` counts bounded regardless of dataset size.
