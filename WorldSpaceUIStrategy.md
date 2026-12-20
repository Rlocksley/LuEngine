# LuEngine World-Space UI Strategy: GPU-Driven 2D Overlays & Diegetic Elements in 3D Space

This document is the architectural and implementation blueprint for extending **LuEngine** with a **AAA-grade, GPU-driven World-Space 2D UI & Diegetic Overlay system**—supporting crisp 2D **text** (character nameplates, dialogue barks, floating damage numbers), **SDF vector objects** (health bars with trailing damage decay, radial gauges, rounded badges, alert symbols like `?` and `!`, hearts, stars), **textured sprites/emojis** (icon atlases, status effects, custom PNGs), and **smooth spring/wobble popup animations** anchored directly in 3D world space.

> **Why `WorldSpaceUIStrategy.md`?**
> Matches LuEngine's existing `*Strategy.md` blueprint convention (`ShadowStrategy2.md`, `LODStrategy.md`, `MultiMeshStrategy.md`, `UIStrategy.md`) and names the subsystem after standard AAA engine terminology (World-Space UI / Diegetic Overlays).

---

## How to Execute This Roadmap

This roadmap is split into **6 ordered Sections** (`Section 1` → `Section 6`). Each Section is scoped to be completed cleanly in **one prompt** and can be triggered with:

> `execute section 1`

**Rules for any agent executing a section:**
1. Implement **all Phases** (`x.1` – `x.k`) listed in the requested Section `x` in order.
2. Follow LuEngine's existing architecture strictly: `EcsRequest` / `WorldRenderBridge`, `RenderScene::Packages`, `DualBuffer` / `SlotBuffer` / `RangeBuffer` / `DirtyTracker`, `DescriptorSet`, `GraphicsPipeline` / `ComputePipeline`, and Flecs modules.
3. Compile every new or modified GLSL shader with `glslc shader/<file> -o shader/<file>.spv` (do not run `shader/compile.bat` interactively due to `pause`).
4. Build the relevant CMake target(s) via `cmake --build build --target <target> --config RelWithDebInfo` (re-run CMake configure if `CMakeLists.txt` changed) and fix all compiler/shader errors.
5. Do **not** alter existing screen-space 2D UI pipelines (`Mesh2DPackage`, `TextPackage`, `Transparent2DPackage`) in breaking ways—reuse their assets (`FontPackage`, `FontAtlas`, `TextLayout`, `TexturePackage`).
6. In **Section 6** (the Visual Example), build and smoke-test `lu_world_ui_showcase` from the repo root (`C:\Users\robry\Documents\github\LuEngine`) and report the run command and keyboard controls.

| Section | Milestone | Phases | Deliverable / Target |
|---|---|---|---|
| **Section 1** | ECS Components, GPU Data Layouts & `WorldUIPackage` Core | `1.1` – `1.4` | Clean build; `WorldAnchor3D`, `WorldText3D`, `WorldSprite3D`, `WorldPopupAnim`, `EcsRequest` plumbing, `WorldUIPackage` in `RenderScene::Packages` |
| **Section 2** | GPU-Driven `WorldSprite3D` Pipeline (Textures, Emojis & Analytical SDF Shapes) | `2.1` – `2.4` | Compute cull + instanced billboard vertex shader + SDF/texture uber-shader (health bars, radial gauges, `?`, `!`, emojis, rounded pills) |
| **Section 3** | GPU-Driven `WorldText3D` Pipeline (SDF Text in 3D, Outlines, Shadows & Backdrop Pill) | `3.1` – `3.4` | Reuses `FontPackage` / `FontAtlas` / `TextLayout`; per-glyph GPU billboards with RGSS SDF, crisp outlines, drop shadows, optional pill background |
| **Section 4** | Depth Occlusion, X-Ray Fade, Billboarding Modes, Scaling & Skeleton Attachment | `4.1` – `4.4` | `depthMaps[frameIndex]` testing, X-Ray occluded fade, `Spherical` / `CylindricalY` / `Oriented3D` / `ScreenSpaceProjected`, distance fade, off-screen clamp, bone anchor |
| **Section 5** | Animation System (`WorldPopupAnim`): Springs, Wobble, Damage Arcs, Typewriter & Lifecycle | `5.1` – `5.4` | Smooth damped-spring `PopWobble` (`?`/`!`), `PopBounce`, `DamageNumberArc`, `PulseAlert`, `FloatBob`, `Shake`, `Typewriter`, `ShrinkPopOut`, auto-destroy |
| **Section 6** | Comprehensive Visual Showcase & Feature Verification | `6.1` – `6.3` | `lu_world_ui_showcase` exercising every component, mode, SDF symbol, texture/emoji, depth rule, bone attach, and animation preset |

---

## Architectural Overview

### Why a Dedicated `WorldUIPackage` (Instead of CPU-Projected `Transform2D`)?
A AAA rasterization engine separates **screen-space HUD** (`Mesh2DPackage` / `TextPackage` / `Transparent2DPackage`) from **world-space 2D elements** because world-space elements have fundamentally different needs:
1. **3D Depth Occlusion & X-Ray**: A character's health bar or NPC `!` icon behind a wall should be depth-tested against the scene's hardware depth buffer (`depthMaps[frameIndex]`)—or softly fade into an X-ray silhouette rather than popping on top of solid geometry.
2. **True GPU-Driven Billboarding with Mandatory `TransformGpu`:** Every world-space overlay **requires** a `Component::Transform` + `Component::TransformGpu` on itself or an ancestor (matching LuEngine's `Mesh`, `Text2D`, and `Mesh2D` pattern). `WorldUIPackage` binds `TransformPackage::getTransformBuffer()` directly—there is **no** inline `worldPos` fallback path. Moving characters with multi-line nameplates and health bars trigger **zero** per-frame glyph or sprite buffer re-uploads; the GPU simply reads `transforms[transformId].model[3].xyz + anchorOffset` inside the vertex shader.
3. **Zero Contention with 2D UI:** `WorldUIPackage` reuses LuEngine's existing `TexturePackage` (global bindless `textureArray[]`) and `FontPackage` (`FontAtlas`, `FontData`, `TextLayout`) directly—no duplicate font atlases or texture uploads—while keeping `Camera2D` / `Transform2D` untouched.
4. **Unified Compositing**:
   - **Depth-tested world-space elements** render in the 3D scene pass (against `depthMaps[frameIndex]`, **after** opaque 3D + volumetric/WBOIT composite, **before** FXAA or right after FXAA with depth read) so text stays razor sharp without FXAA blurring small glyphs!
   - **Always-on-top / ScreenSpaceProjected elements** render in the crisp post-FXAA overlay sub-pass alongside `Transparent2DPackage`, ordered cleanly by camera distance (back-to-front) + `sortBias`.

### Frame Pipeline Integration (`RenderScene::recordFullFrame`)
```text
ECS Thread (Flecs)                          Render Thread (Vulkan 1.3)
──────────────────                          ──────────────────────────
WorldAnchor3D + WorldText3D/WorldSprite3D   1. Copy & Compute Transfer
WorldPopupAnim (spring/wobble/arc tick)        └─ world_ui_sprite_transfer.comp
Skeleton world bone poses                      └─ world_ui_text_transfer.comp
       │                                    2. Main-Camera Compute Culling
       ▼ (EcsRequest + DirtyTracker)           └─ world_ui_cull.comp
WorldRenderBridge                                 • Frustum + distance cull
                                                  • Compute clip-depth sort key
                                                  • Emit indirect draw commands
                                            3. 3D Opaque / Depth Prepass -> depthMaps[frameIndex]
                                            4. Volumetric / WBOIT Composite -> sceneColor
                                            5. FXAA -> swapchain
                                            6. [WorldUI Pass A: DepthTested / XRayFade]
                                               • Depth test against depthMaps[frameIndex] (no depth write)
                                               • Back-to-front alpha blend (premultiplied)
                                            7. [WorldUI Pass B: AlwaysOnTop / ScreenSpaceProjected]
                                               • Crisp pixel-aligned billboards & clamped edge markers
                                            8. Screen-Space 2D UI (Mesh2D / Transparent2DPackage)
```

### Core ECS Component Design

All components live in `src/core/component/WorldUI.hpp` (namespace `Lu::Component`) so game code, AI modules, and physics/combat systems can spawn or update them cleanly.

#### 1. `Component::WorldAnchor3D` (Shared Spatial & Display Policy)
Placed on either the same entity as `WorldText3D`/`WorldSprite3D` OR on a parent entity (children inherit it automatically—ideal for stacking Nameplate + Health Bar + `!` Alert Icon over one NPC).

> **Requirement:** The entity (or the nearest ancestor carrying `WorldAnchor3D`) **must** have both `Component::Transform` and `Component::TransformGpu`. There is intentionally **no** CPU `worldPos` fallback path—every overlay resolves its live world position on the GPU via `TransformPackage::getTransformBuffer()[transformId]`.

```cpp
enum class WorldUISpace : uint32_t {
    ScreenSpaceProjected     = 0, // 3D anchor projected to crisp 2D screen pixels (always upright)
    WorldBillboardSpherical  = 1, // Faces camera on all axes (true 3D sprite/text)
    WorldBillboardCylindricalY = 2, // Rotates around world +Y only (stays upright relative to world)
    WorldOriented3D          = 3  // Fixed 3D rotation from entity Transform (floating signs, runes)
};

enum class WorldUIScaleMode : uint32_t {
    ConstantScreenSize = 0, // Uniform pixel size regardless of camera distance
    WorldMeters        = 1, // True physical size in world meters (shrinks with perspective)
    ClampedPerspective = 2  // Scales with distance, clamped between minScale and maxScale
};

enum class WorldUIDepthMode : uint32_t {
    DepthTested       = 0, // Occluded cleanly by 3D geometry via depthMaps[frameIndex]
    DepthTestedXRay   = 1, // Visible behind walls at reduced xRayAlpha (great for allies/objectives)
    AlwaysOnTop       = 2  // Ignores 3D scene depth (nameplates/HUD markers)
};

struct WorldAnchor3D {
    glm::vec3 offset{0.0f, 2.0f, 0.0f};          // World/local offset above owner Transform
    WorldUISpace space{WorldUISpace::WorldBillboardSpherical};
    WorldUIScaleMode scaleMode{WorldUIScaleMode::ConstantScreenSize};
    WorldUIDepthMode depthMode{WorldUIDepthMode::DepthTested};
    float xRayAlpha{0.25f};                       // Alpha multiplier when occluded (DepthTestedXRay)
    float minScale{0.5f};                         // Used by ClampedPerspective
    float maxScale{1.5f};                         // Used by ClampedPerspective
    float referenceDistance{10.0f};               // Distance where ClampedPerspective scale == 1.0
    float fadeStartDistance{25.0f};               // Begin smooth alpha fade-out
    float fadeEndDistance{40.0f};                 // Completely culled beyond this distance
    float maxDistance{45.0f};                     // Hard frustum/compute cull cutoff
    int32_t sortBias{0};                          // Tie-breaker for stacking (-32768..32767)
    bool clampToScreenEdge{false};                // Pin off-screen markers inside viewport margin
    float screenEdgeMargin{48.0f};                // Pixels from viewport edge when clamped
    bool visible{true};                           // Master visibility toggle
    int32_t boneIndex{-1};                        // Optional Skeleton node/bone index (-1 = entity root)
};
```

#### 2. `Component::WorldSprite3D` (Textures, Emojis & Analytical SDF Objects)
```cpp
enum class WorldSpriteKind : uint32_t {
    Texture          = 0, // Sample RGBA texture / emoji atlas / sprite sheet via uvRect
    SdfRoundedRect   = 1, // Crisp rounded rectangle / pill / border frame
    SdfCircle        = 2, // Solid or ringed circle / dot / ping indicator
    SdfProgressBar   = 3, // Horizontal bar with fillAmount + delayedFillAmount (damage trail!)
    SdfRadialGauge   = 4, // Circular cooldown / stamina / awareness ring
    SdfQuestionMark  = 5, // Analytical crisp '?' (NPC curious / investigating)
    SdfExclamation   = 6, // Analytical crisp '!' (NPC alerted / quest marker)
    SdfHeart         = 7, // Analytical heart icon
    SdfStar          = 8, // Analytical star / buff icon
    SdfDiamond       = 9, // Waypoint / objective diamond
    SdfArrow         = 10 // Directional chevron / pointer
};

struct WorldSprite3D {
    WorldSpriteKind kind{WorldSpriteKind::SdfRoundedRect};
    flecs::entity texture{};                      // Optional TexturePackage entity (for Texture mode)
    glm::vec4 uvRect{0.0f, 0.0f, 1.0f, 1.0f};    // u0, v0, u1, v1 (sub-rect for emoji/sprite sheets)
    glm::vec2 size{1.0f, 1.0f};                   // World meters OR pixels (per WorldUIScaleMode)
    glm::vec2 pivot{0.5f, 0.5f};                  // {0.5, 0.5} center; {0.5, 1.0} bottom-center for popups!
    glm::vec2 screenOffsetPx{0.0f, 0.0f};         // Stacking offset (e.g. health bar above entity)
    glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};      // Primary tint / fill color
    glm::vec4 secondaryColor{0.12f, 0.12f, 0.15f, 0.85f}; // Bar track / gradient / trail color
    glm::vec4 borderColor{0.0f, 0.0f, 0.0f, 0.9f}; // SDF outline / border color
    float fillAmount{1.0f};                       // 0..1 for SdfProgressBar / SdfRadialGauge
    float delayedFillAmount{1.0f};                // 0..1 trailing white/red damage drain bar
    float cornerRadius{0.2f};                     // Normalized corner radius (0..0.5)
    float borderWidth{0.04f};                     // Normalized SDF border width
    float rotationRad{0.0f};                      // Extra in-plane billboard Z rotation
};
```

#### 3. `Component::WorldText3D` (Crisp SDF Text in 3D Space)
```cpp
struct WorldText3D {
    std::string text;                             // UTF-8 string ('\n' supported)
    flecs::entity font{};                         // Registered via App::registerFont(...)
    glm::vec4 color{1.0f, 1.0f, 1.0f, 1.0f};
    glm::vec4 outlineColor{0.0f, 0.0f, 0.0f, 0.95f};
    float outlineWidth{0.12f};                    // SDF normalized outline thickness (0 = off)
    glm::vec4 shadowColor{0.0f, 0.0f, 0.0f, 0.55f};
    glm::vec2 shadowOffsetPx{1.5f, 1.5f};         // Subtle readable drop shadow
    float fontSize{20.0f};                        // Pixels (ConstantScreenSize) or scaled meters
    float lineSpacing{1.1f};
    TextAlign align{TextAlign::Center};
    float maxWidth{0.0f};                         // 0 = no wrap
    glm::vec2 pivot{0.5f, 0.5f};                  // Default centered on anchor
    glm::vec2 screenOffsetPx{0.0f, 0.0f};         // Vertical stacking offset (e.g. name above bar)
    float rotationRad{0.0f};
    // Optional SDF backdrop pill rendered automatically behind the text block bounds
    bool showBackground{false};
    glm::vec4 backgroundColor{0.06f, 0.07f, 0.10f, 0.72f};
    glm::vec2 backgroundPadding{10.0f, 4.0f};
    float backgroundCornerRadius{6.0f};
};
```

#### 4. `Component::WorldPopupAnim` (Spring, Wobble & Transient Animations)
Composable on any entity with `WorldText3D` or `WorldSprite3D`.

```cpp
enum class WorldAnimPreset : uint32_t {
    None            = 0,
    PopWobble       = 1, // Spring scale-up overshoot + damped Z-rotation wobble (NPC '?' / '!' notice!)
    PopBounce       = 2, // Squash-and-stretch elastic bounce in
    DamageNumberArc = 3, // Upward ballistic hop + punch scale + gravity fall + late fade
    PulseAlert      = 4, // Smooth breathing scale/glow pulse (looping while Active)
    FloatBob        = 5, // Gentle sinusoidal vertical hover (loot / quest icons)
    Shake           = 6, // High-frequency damped shake (critical hit / shield break / error)
    Typewriter      = 7, // Reveals WorldText3D glyphs left-to-right sequentially
    SlideFadeIn     = 8, // Subtle upward slide + alpha fade in
    ShrinkPopOut    = 9  // Anticipation swell -> quick shrink to 0 + fade out
};

enum class WorldAnimState : uint8_t {
    Hidden   = 0,
    Entering = 1,
    Active   = 2,
    Exiting  = 3,
    Finished = 4
};

struct WorldPopupAnim {
    WorldAnimPreset preset{WorldAnimPreset::PopWobble};
    WorldAnimState state{WorldAnimState::Entering};
    float enterDuration{0.45f};
    float holdDuration{0.0f};                     // 0 = stay Active indefinitely; >0 = auto-exit
    float exitDuration{0.25f};
    float elapsed{0.0f};
    float amplitude{1.0f};                        // Wobble angle (rad), arc height, bob height, or shake
    float frequency{14.0f};                       // Oscillation speed (rad/s) or chars/sec (Typewriter)
    float springStiffness{220.0f};                // Physically-based damped spring stiffness
    float springDamping{14.0f};                   // Damping ratio (< critical gives juicy overshoot)
    glm::vec2 arcVelocity{0.8f, 2.6f};            // Initial velocity for DamageNumberArc
    bool autoDestroyOnFinish{false};              // Destroys entity when state == Finished
    uint32_t triggerCounter{0};                   // Increment to cleanly replay the animation
};
```

> **Runtime Animation Output (`Component::WorldUIAnimRuntime`, internal):**
> A tiny ECS component maintained by `WorldUIModule` storing `{ scaleMul, rotationOffset, offsetDelta, alphaMul, revealRatio, lastTrigger }`. Neither `WorldText3D` nor `WorldSprite3D` is mutated every frame, so user data stays clean and animations can always be replayed from scratch.

---

## GPU Memory Layouts (Shared C++ ↔ GLSL, `std430`)

To keep GPU memory bandwidth tiny and enable 1-call indirect instanced drawing:

```cpp
// 144 bytes, aligned 16 — one entry per WorldSprite3D instance
// Reads live world position (and rotation for WorldOriented3D) directly from
// TransformPackage::getTransformBuffer()[transformId] — NO inline worldPos fallback.
struct alignas(16) WorldSpriteGpu {
    glm::vec4 anchorOffsetAndScale; // xyz = WorldAnchor3D::offset + anim delta, w = uniform anim scale multiplier
    glm::vec4 offsetAndSize;        // xy = screenOffsetPx, zw = size (x, y)
    glm::vec4 uvRect;               // u0, v0, u1, v1
    glm::vec4 color;                // primary tint * animAlpha
    glm::vec4 secondaryColor;       // track / trail / gradient color
    glm::vec4 borderColor;          // outline / border color
    glm::vec4 shapeParams;          // x = fill, y = delayedFill, z = cornerRadius, w = borderWidth
    glm::vec4 animParams;           // x = pivotX, y = pivotY, z = totalRotRad, w = xRayAlpha
    glm::vec4 distParams;           // x = fadeStart, y = fadeEnd, z = maxDist, w = refDist
    glm::vec4 clampAndScale;        // x = minScale, y = maxScale, z = screenMargin, w = extra
    uint32_t transformId;           // MANDATORY slot in TransformPackage::TransformBuffer
    uint32_t kind;                  // WorldSpriteKind
    uint32_t textureId;             // TexturePackage index (ignored for SDF kinds)
    uint32_t flags;                 // bits: space(2), scaleMode(2), depthMode(2), clampEdge(1), valid(1)
    int32_t  sortBias;
    uint32_t _pad[3]{0, 0, 0};
};

// 112 bytes, aligned 16 — one entry per rendered WorldText3D glyph
// Reads live world position directly from TransformPackage::getTransformBuffer()[transformId].
struct alignas(16) WorldGlyphGpu {
    glm::vec4 anchorOffsetAndScale; // xyz = WorldAnchor3D::offset + anim delta, w = anim scale multiplier
    glm::vec4 glyphRect;            // xy = local offset (already laid out), zw = glyph size
    glm::vec4 uvRect;               // u0, v0, u1, v1 in FontAtlas
    glm::vec4 color;                // glyph fill color * animAlpha
    glm::vec4 outlineColor;         // SDF outline color
    glm::vec4 shadowColor;          // SDF drop shadow color
    glm::vec4 params;               // x = outlineWidth, y = shadowOffX, z = shadowOffY, w = sdfFlag
    glm::vec4 anchorMeta;           // x = totalRotRad, y = xRayAlpha, z = fadeStart, w = fadeEnd
    uint32_t transformId;           // MANDATORY slot in TransformPackage::TransformBuffer
    uint32_t textureId;             // FontAtlas TextureId
    uint32_t flags;                 // space(2), scaleMode(2), depthMode(2), clampEdge(1), valid(1)
    uint32_t glyphIndex;            // Index within string (for Typewriter reveal!)
    uint32_t revealCount;           // Visible glyph count (UINT32_MAX = all visible)
    glm::vec2 screenOffsetPx;       // Stacking offset + anim offset
    float maxDist;
    int32_t sortBias;
};
```

> **Note:** Exact `sizeof` / `offsetof` static assertions will be added in `src/core/instance/WorldUIInstance.hpp` and matched line-for-line in the GLSL shaders.

---

## Section 1: ECS Components, GPU Data Layouts & `WorldUIPackage` Core

**Goal:** Establish the complete C++ component API, `EcsRequest` transport, constants, and `WorldUIPackage` skeleton wired cleanly into `RenderScene::Packages` so subsequent sections drop shaders and pipelines directly into place.

- **Phase 1.1 — Constants & Component Headers**
  - Add capacity constants to `src/core/Constant.hpp`:
    - `MAX_WORLD_SPRITES = 4096`
    - `MAX_WORLD_TEXT_ENTRIES = 2048`
    - `MAX_WORLD_TEXT_GLYPHS = 32768`
    - `MAX_WORLD_GLYPHS_PER_TEXT = 256`
  - Create `src/core/component/WorldUI.hpp` defining `WorldUISpace`, `WorldUIScaleMode`, `WorldUIDepthMode`, `WorldAnchor3D`, `WorldSpriteKind`, `WorldSprite3D`, `WorldText3D`, `WorldAnimPreset`, `WorldAnimState`, `WorldPopupAnim`, and `WorldUIAnimRuntime`.
- **Phase 1.2 — GPU Instance Structs & `EcsRequest` Plumbing**
  - Create `src/core/instance/WorldUIInstance.hpp` with `WorldSpriteGpu`, `WorldSpriteInstance`, `WorldGlyphGpu`, `WorldGlyphInstance`, flag pack/unpack helpers, and `static_assert` layout checks.
  - Extend `src/core/Channel.hpp` with `EcsRequest::UpsertWorldSprite`, `EcsRequest::DestroyWorldSprite`, `EcsRequest::UpsertWorldText`, `EcsRequest::DestroyWorldText`.
- **Phase 1.3 — `WorldUIPackage` Skeleton & `RenderScene` Integration**
  - Create `src/core/WorldUIPackage.hpp` and `src/core/WorldUIPackage.cpp` owning:
    - `SlotBuffer<WorldSpriteGpu>` + `DualBuffer<WorldSpriteInstance>` + `DirtyTracker<uint32_t>`
    - `RangeBuffer<WorldGlyphGpu>` + `DualBuffer<WorldGlyphInstance>` + `DirtyTracker<uint32_t>`
    - Indirect draw buffers and draw count buffers (separate Pass A `DepthTested`/`DepthTestedXRay` and Pass B `AlwaysOnTop`/`ScreenSpaceProjected`).
    - Stub `processRequests`, `collectDirty`, `copy`, `transfer`, `cull`, `drawDepthTested`, `drawOverlay`.
  - Add `WorldUIPackage worldUI` to `RenderScene::Packages` (constructed with `CameraPackage&`, `TransformPackage&`, `FontPackage&`, `TexturePackage&` — binds `TransformPackage::getTransformBuffer()` directly in descriptor sets).
  - Hook `worldUI` into `RenderScene::processEcsRequests`, `recordCopyAndTransfer`, and `recordFullFrame`.
- **Phase 1.4 — Basic `WorldUIModule` (Flecs Registration & Mandatory `TransformGpu` Sync)**
  - Create `src/core/modul/WorldUIModule.hpp` registering components and observers that emit `UpsertWorldSprite` / `DestroyWorldSprite` / `UpsertWorldText` / `DestroyWorldText` whenever entities change.
  - Resolve the owner's `transformId` from the entity's (or nearest ancestor's) `Component::TransformGpu` — enforce via `LU_ASSERT` that `Transform` + `TransformGpu` are present (no inline `worldPos` fallback).
  - Register in `src/core/CMakeLists.txt` and verify a clean RelWithDebInfo build.

**Acceptance criteria for Section 1:**
- Engine and at least one existing example build cleanly with zero warnings/errors in new files.
- `WorldUIPackage` is initialized inside `RenderScene` with zero runtime overhead when no world-UI entities exist.

---

## Section 2: GPU-Driven `WorldSprite3D` Pipeline (Textures, Emojis & Analytical SDF Shapes)

**Goal:** Render crisp, GPU-culled, camera-facing 2D sprites, emojis, and resolution-independent analytical SDF shapes (including health bars with trailing damage decay and alert symbols `?` / `!`) in 3D space.

- **Phase 2.1 — Compute Transfer & Culling Shaders**
  - Create `shader/world_ui_sprite_transfer.comp` (copies dirty `WorldSpriteInstance` updates into `WorldSpriteBuffer`).
  - Create `shader/world_ui_sprite_cull.comp`:
    - Tests `valid != 0`, distance vs `maxDist`, and camera frustum (with generous bounding margin for screen-size billboards).
    - Routes visible sprites into Pass A (`DepthTested` / `DepthTestedXRay`) or Pass B (`AlwaysOnTop` / `ScreenSpaceProjected`) indirect buffers with atomic counts.
    - Compiles both with `glslc`.
- **Phase 2.2 — Billboard Vertex Shader (`shader/world_ui_sprite.vert`)**
  - Reads live world anchor strictly from `transforms[sprite.transformId].model[3].xyz + sprite.anchorOffsetAndScale.xyz` (zero CPU re-uploads when entities move).
  - Generates a unit quad procedurally from `gl_VertexIndex % 6` (zero vertex buffer needed).
  - Applies `pivot`, `rotationRad`, and `scaleMode` (`ConstantScreenSize` vs `WorldMeters`).
  - Computes smooth distance fade factor `outDistFade` from `fadeStart..fadeEnd`.
  - Passes all shape/color/UV/depth-mode parameters cleanly to fragment shader.
- **Phase 2.3 — Analytical SDF & Texture Uber Fragment Shader (`shader/world_ui_sprite.frag`)**
  - Implements screen-space anti-aliased (`fwidth`-based) SDF evaluators for **every** `WorldSpriteKind`:
    - `Texture`: Bindless `textureArray[nonuniformEXT(texId)]` with `uvRect` sub-rect sampling (supports emojis, sprite sheets, icons) + tint.
    - `SdfRoundedRect`: Crisp pill/panel with configurable `cornerRadius` and `borderWidth`/`borderColor`.
    - `SdfCircle`: Solid or ring indicator.
    - `SdfProgressBar`: Background track + **trailing delayed damage bar** (`delayedFillAmount`, softly highlighted white/gold) + crisp foreground fill (`fillAmount`) + rounded border.
    - `SdfRadialGauge`: Circular arc progress ring with rounded caps (stamina / awareness / cast timer).
    - `SdfQuestionMark` & `SdfExclamation`: Crisp, bold, thick-outlined analytical alert glyphs (zero atlas blur even close up!).
    - `SdfHeart`, `SdfStar`, `SdfDiamond`, `SdfArrow`: Clean analytical game symbols.
  - Premultiplied alpha output with discard on `alpha < 0.004`.
- **Phase 2.4 — Pipeline Creation & `WorldUIPackage` Draw Integration**
  - Build `GraphicsPipeline` (vertexless quad draw, alpha blending, depth test disabled for initial bring-up; Section 4 hooks hardware depth sampling).
  - Hook `transfer()`, `cull()`, and `draw()` into `RenderScene::recordFullFrame`.
  - Back-to-front sorting by clip-space depth (or deterministic CPU index list for small count / GPU radix key ready).

**Acceptance criteria for Section 2:**
- All `WorldSpriteKind` modes compile cleanly to SPIR-V and render crisp anti-aliased edges at any zoom level.
- Zero per-frame CPU vertex generation; GPU emits indirect draws via `vkCmdDrawIndirectCount`.

---

## Section 3: GPU-Driven `WorldText3D` Pipeline (SDF Text in 3D, Outlines, Shadows & Backdrop Pill)

**Goal:** Render razor-sharp SDF text in 3D space (character names, titles, damage numbers, dialogue barks) reusing LuEngine's existing `FontPackage`, `FontAtlas`, and `TextLayout` with crisp outlines, drop shadows, and optional pill backdrops.

- **Phase 3.1 — Reuse `TextLayout` for World-Space Glyph Emission**
  - In `WorldUIPackage::upsertWorldText`, call LuEngine's existing `decodeUtf8` and `TextLayout` logic against `FontPackage::getFont(fontId)` to compute glyph offsets, UV rects, and tight bounding box `(localMin, localMax)`.
  - Compute `pivot` offset so `Center` / `BottomCenter` / `Left` anchors align accurately in 3D space.
  - If `showBackground == true`, automatically emit/link a companion internal `WorldSpriteGpu` (`SdfRoundedRect`) sized to `(localMax - localMin) + 2 * backgroundPadding` sitting directly behind the glyphs (`sortBias - 1`).
- **Phase 3.2 — Text Compute Transfer & Culling**
  - Create `shader/world_ui_text_transfer.comp` (dirty range updates into `WorldGlyphBuffer`).
  - Create `shader/world_ui_text_cull.comp`:
    - Respects `revealCount` (for `Typewriter` animation—skips glyphs with `glyphIndex >= revealCount` on the GPU!).
    - Frustum & distance culls per glyph/entry and emits indirect draw commands for Pass A and Pass B.
- **Phase 3.3 — World-Space SDF Text Shaders**
  - Create `shader/world_ui_text.vert`: Reads live anchor strictly from `transforms[glyph.transformId].model[3].xyz + glyph.anchorOffsetAndScale.xyz`, procedural quad per glyph, anchored to the shared 3D point so rotation/wobble rotates the **entire text block around its pivot** rather than spinning individual letters awkwardly.
  - Create `shader/world_ui_text.frag`:
    - Reuses LuEngine's **4-tap RGSS minified SDF sampling** from `shader/font_basic.frag` so distant NPC names never shimmer or drop thin strokes!
    - Adds analytical **SDF outline** (`outlineWidth`, `outlineColor`) so white names stay readable against bright skyboxes or snow.
    - Adds subtle **SDF drop shadow** (`shadowOffsetPx`, `shadowColor`).
    - Smooth distance alpha fade.
- **Phase 3.4 — Pipeline & `WorldUIPackage` Integration**
  - Wire `world_ui_text` transfer, cull, and draw right after sprites (respecting `sortBias` so backdrop pills always draw behind text).
  - Verify descriptor set binds `CameraBuffer`, `TransformBuffer` (`TransformPackage::getTransformBuffer()`), `WorldGlyphBuffer`, and `TexturePackage::getTextureArray()`.

**Acceptance criteria for Section 3:**
- Multi-line wrapped world text, centered names, SDF outlines, drop shadows, and optional backdrop pills render crisply with zero FXAA blur.
- Rotating/wobbling a `WorldText3D` pivots the entire text block cleanly as one rigid unit.

---

## Section 4: Depth Occlusion, X-Ray Fade, Billboarding Modes, Scaling & Skeleton Attachment

**Goal:** Deliver AAA spatial correctness—proper occlusion against 3D geometry, soft X-ray fade behind walls, all 4 billboarding modes, distance scaling/fading, off-screen edge clamping, and skeleton bone attachment.

- **Phase 4.1 — Scene Depth Buffer Sampling & X-Ray Occluded Fade**
  - Bind `depthMaps[frameIndex]` as a sampled texture (read-only depth layout transition, already done in `RenderScene` for volumetric/OIT) to the `WorldUI` descriptor set.
  - In `world_ui_sprite.frag` and `world_ui_text.frag`:
    - For `DepthTested`: compare fragment view/NDC depth against `sceneDepth` (with a small depth bias proportional to distance to avoid z-fighting on walls/floors) and discard occluded pixels.
    - For `DepthTestedXRay`: instead of discarding, smoothly multiply alpha by `xRayAlpha` when behind solid geometry—giving unmistakable Overwatch/Elden-Ring-style occluded marker readability!
    - For `AlwaysOnTop`: skip depth comparison entirely.
  - Place **Pass A** (`DepthTested` / `DepthTestedXRay`) and **Pass B** (`AlwaysOnTop` / `ScreenSpaceProjected`) correctly after FXAA so small text remains pixel-sharp.
- **Phase 4.2 — All Billboarding & Scaling Modes**
  - Complete vertex shader math for:
    - `ScreenSpaceProjected`: Projects 3D world anchor to screen pixels, applies pixel sizes/offsets (immune to perspective tilt).
    - `WorldBillboardSpherical`: Expands quad along camera `right` and `up` basis vectors extracted from `camera.view`.
    - `WorldBillboardCylindricalY`: Expands quad along camera `right` and world `+Y` (great for upright tall signs/banners).
    - `WorldOriented3D`: Expands quad using the full 3D orientation from `transforms[transformId].model`.
  - Complete `ConstantScreenSize`, `WorldMeters`, and `ClampedPerspective` (`minScale`..`maxScale` around `referenceDistance`).
- **Phase 4.3 — Off-Screen Edge Clamping & Smooth Distance Fade**
  - When `clampToScreenEdge == true` and the anchor projects outside the viewport (or behind the camera plane `clip.w <= 0`), reflect and clamp the marker inside `screenEdgeMargin` pixels of the screen edge (ideal for objective waypoints and boss indicators).
  - Verify `fadeStartDistance` → `fadeEndDistance` smoothstep fade and hard cull at `maxDistance`.
- **Phase 4.4 — Skeleton Bone Attachment & Stacking Helpers**
  - In `WorldUIModule`, if `anchor.boneIndex >= 0` and the entity (or its parent) has a `Component::Skeleton`, sample that bone's live world position each tick so health bars and `?`/`!` icons follow bobbing animated heads naturally.
  - Provide clean C++ convenience builders in `src/core/component/WorldUI.hpp` (or `WorldUIHelpers.hpp`): `attachNameplate(...)`, `attachHealthBar(...)`, `spawnAlertIcon(...)`, `spawnDamageNumber(...)`.

**Acceptance criteria for Section 4:**
- Walking behind a wall cleanly hides `DepthTested` overlays, fades `DepthTestedXRay` overlays to `xRayAlpha`, and leaves `AlwaysOnTop` markers crisp.
- All 4 billboarding modes and 3 scaling modes behave identically to spec as the camera orbits, tilts, and zooms.
- Off-screen clamped indicators stay cleanly pinned inside the viewport margin with zero NaN/flip artifacts behind the camera.

---

## Section 5: Animation System (`WorldPopupAnim`): Springs, Wobble, Damage Arcs, Typewriter & Lifecycle

**Goal:** Bring world-space UI to life with juicy, physically-based spring/wobble animations—most famously a smooth, wobbling pop-up `?` / `!` when an NPC notices something—plus damage arcs, alerts, typewriters, and zero-leak auto-destroy lifecycle.

- **Phase 5.1 — Damped Spring & Animation Evaluators (`WorldUIModule`)**
  - Implement a pure, deterministic animation evaluator updating `WorldUIAnimRuntime` every ECS tick from `dt` and `WorldPopupAnim`:
    - `PopWobble`: Critically under-damped spring scale-up (`0 → 1.18 → 0.96 → 1.0`) paired with a smooth decaying sinusoidal Z-rotation wobble (`sin(freq * t) * exp(-damping * t) * amplitude`) anchored at bottom-center pivot `{0.5, 1.0}`—produces an unmistakable, charming AAA NPC notice `?` / `!` reaction!
    - `PopBounce`: Squash-and-stretch elastic scale (`(1.25, 0.75) → (0.9, 1.12) → (1, 1)`).
    - `DamageNumberArc`: Ballistic upward hop (`arcVelocity.y * t - 0.5 * g * t^2`) + initial horizontal drift + crisp punch-scale settle + smooth late alpha fade.
    - `PulseAlert`: Smooth looping sinusoidal scale & alpha breathing while `Active`.
    - `FloatBob`: Gentle vertical hover oscillation for quest markers/loot.
    - `Shake`: Rapid decaying horizontal/rotational jitter (critical hit, shield break, locked door).
    - `Typewriter`: Advances `revealCount` linearly at `frequency` chars/sec (zero GPU buffer reallocation—just updates the `revealCount` scalar!).
    - `SlideFadeIn`: Crisp upward slide + ease-out alpha fade.
    - `ShrinkPopOut`: Quick anticipation swell (`1.0 → 1.12`) → fast shrink (`→ 0.0`) + fade out.
- **Phase 5.2 — State Machine & Replay / Trigger API**
  - Drive `Hidden → Entering → Active → Exiting → Finished` cleanly.
  - Incrementing `triggerCounter` (or calling helper `Lu::WorldUI::triggerPopup(entity, preset)`) resets `elapsed = 0` and replays from `Entering` with zero entity respawn.
  - Support `holdDuration > 0` for automatic `Active → Exiting` transition.
  - Support `autoDestroyOnFinish = true` for transient damage numbers / ephemeral reaction emojis (verified clean GPU slot reclamation).
- **Phase 5.3 — Trailing Health Bar Decay Helper**
  - Add a tiny helper system in `WorldUIModule` that smoothly decays `WorldSprite3D::delayedFillAmount` down toward `fillAmount` (with a short damage-freeze delay before draining) whenever a character takes a hit—instant AAA combat feel!
- **Phase 5.4 — Zero-Overhead Steady State**
  - Only push `UpsertWorldSprite` / `UpsertWorldText` GPU updates when `WorldUIAnimRuntime` actually changed (or while `Entering`/`Exiting`/looping), keeping idle static labels at 0 CPU upload cost per frame.

**Acceptance criteria for Section 5:**
- Triggering `PopWobble` on a `?` or `!` icon produces a silky smooth overshoot pop + decaying pendulum wobble around its bottom dot.
- Spawning 50+ rapid `DamageNumberArc` entities with `autoDestroyOnFinish = true` animates cleanly and reclaims every GPU slot with zero leaks.
- Typewriter text reveals smoothly glyph-by-glyph with zero re-layout or buffer reallocation.

---

## Section 6: Comprehensive Visual Showcase & Feature Verification

**Goal:** Build and verify a dedicated interactive visual showcase (`examples/world_ui_showcase.cpp`, CMake target `lu_world_ui_showcase`) demonstrating **every single feature** introduced in Sections 1–5 in one clear, playable 3D test arena.

- **Phase 6.1 — Scene Layout & Test Stations**
  Create a well-lit outdoor/stone courtyard arena with clear camera sightlines and **7 labeled test stations**:
  1. **Character Stack Station (NPC Hero & Guard)**:
     - Multi-element stacked `WorldAnchor3D`: `WorldText3D` Nameplate (with SDF outline + backdrop pill) + `WorldSprite3D` Health Bar (with live trailing damage decay when taking hits!) + Role/Guild subtitle.
     - Optional animated `Component::Skeleton` character with `boneIndex` head tracking.
  2. **Reaction & Popup Animation Station (NPC Alert Gallery)**:
     - Side-by-side NPC pedestals showcasing every animation preset:
       - `PopWobble` (`SdfQuestionMark` yellow `?` & `SdfExclamation` red `!`)
       - `PopBounce` (textured emoji / icon sprite)
       - `PulseAlert` (`SdfRadialGauge` animated awareness meter)
       - `FloatBob` (`SdfDiamond` quest marker & `SdfStar`)
       - `Shake` (warning badge / critical shield icon)
       - `Typewriter` (NPC speech bark bubble with backdrop pill revealing character-by-character)
  3. **Damage Number Fountain Station**:
     - Periodically spawns `DamageNumberArc` floating combat numbers (normal white, critical larger gold with outline, heal green) with `autoDestroyOnFinish = true` to visually verify smooth arcs, scale punch, and zero slot leaks.
  4. **SDF Shape & Texture/Emoji Gallery**:
     - Clean row displaying every `WorldSpriteKind` (`SdfRoundedRect`, `SdfCircle`, `SdfProgressBar`, `SdfRadialGauge`, `SdfQuestionMark`, `SdfExclamation`, `SdfHeart`, `SdfStar`, `SdfDiamond`, `SdfArrow`) plus a textured sprite / custom emoji icon quad.
  5. **Occlusion & X-Ray Wall Station**:
     - A tall solid stone wall with three matching markers placed behind it so moving the camera immediately proves:
       - `DepthTested` (cleanly hidden behind wall)
       - `DepthTestedXRay` (softly visible at `xRayAlpha = 0.25`)
       - `AlwaysOnTop` (always crisp in front of wall)
  6. **Billboarding & Scaling Comparison Row**:
     - 4 pedestals comparing `ScreenSpaceProjected`, `WorldBillboardSpherical`, `WorldBillboardCylindricalY`, and `WorldOriented3D`.
     - 3 pedestals comparing `ConstantScreenSize`, `WorldMeters`, and `ClampedPerspective`.
  7. **Distance Fade & Off-Screen Clamp Test**:
     - A long lane with markers fading smoothly between `fadeStartDistance` and `fadeEndDistance`, plus one bright objective `SdfDiamond` with `clampToScreenEdge = true` that stays pinned to the viewport border when you look away.
- **Phase 6.2 — Interactive Keyboard Controls**
  - `WASD` + Mouse: Fly/orbit camera freely across all stations.
  - `1`: Trigger `PopWobble` `?` / `!` NPC notice reactions.
  - `2`: Deal damage to the Hero/Guard health bars (shows crisp trailing `delayedFillAmount` decay + spawns `DamageNumberArc`).
  - `3`: Heal health bars back up.
  - `4`: Replay `Typewriter` dialogue bark & `Shake` warning.
  - `5`: Toggle `DepthMode` cycling / X-Ray preview opacity.
  - `R`: Replay all popup animations simultaneously.
  - On-screen minimal 2D HUD legend listing these controls + live active WorldUI sprite/glyph counts.
- **Phase 6.3 — CMake Registration, Build & Smoke Test**
  - Register `lu_world_ui_showcase` in `examples/CMakeLists.txt`.
  - Build via `cmake --build build --target lu_world_ui_showcase --config RelWithDebInfo`.
  - Smoke-test launch from repo root (`C:\Users\robry\Documents\github\LuEngine`), verify zero Vulkan validation errors, zero shader errors, and smooth FPS.
  - Document the exact run command and controls in the final summary.

---

## Quick Verification Checklist Across All Sections

- [ ] **Mandatory `TransformGpu`** enforced (`transforms[transformId].model` only; zero inline `worldPos` fallback, zero glyph/sprite re-uploads when entities move).
- [ ] **No breaking changes** to existing screen-space 2D UI (`Mesh2D`, `Text2D`, `Transparent2DPackage`).
- [ ] **Zero duplicate font/texture uploads**—reuses `FontPackage` and `TexturePackage` directly.
- [ ] **All shaders compiled** cleanly to `.spv` via `glslc`.
- [ ] **All `static_assert` GPU struct sizes** match between C++ and GLSL `std430`.
- [ ] **Depth occlusion & X-Ray fade** verified against real 3D geometry.
- [ ] **PopWobble `?` / `!` animation** verified smooth overshoot + damped bottom-pivoted wobble.
- [ ] **Transient entities (`autoDestroyOnFinish`)** leak zero slots in `SlotBuffer` / `RangeBuffer`.
- [ ] **`lu_world_ui_showcase`** builds and runs cleanly covering every feature.
