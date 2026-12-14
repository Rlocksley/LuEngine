# LuEngine Virtual Shadow Mapping (VSM) AAA Strategy & Implementation Roadmap

This document is the architectural and implementation blueprint for integrating a **AAA-grade Virtual Shadow Mapping (VSM)** system into **LuEngine**, aligned with its existing Vulkan 1.3 GPU-driven Forward+ renderer (`src/core/RenderScene.cpp`, `src/core/LightPackage.hpp`, `src/core/MeshPackage.hpp`, `src/core/SkeletonPackage.hpp`, `src/core/MultiMeshPackage.hpp`) and Flecs 4.1 ECS / `WorldRenderBridge` (`EcsRequest`, `TripleBuffer`, `Component::Static`).

The roadmap is structured into **12 incremental Phases** (with Sub-Phases `x.1`–`x.k`), delivering:
1. **Unified Virtual Shadow Pipeline for All Light Types** — **Directional Lights** (world-space-snapped toroidal clipmaps), **SpotLights** (mipmapped perspective virtual maps), and **PointLights** (6-face mipmapped virtual cubemaps with per-face culling).
2. **Maximum-Performance Static vs. Dynamic & Skeletal Separation** — Dual physical page caching (Static Cache + Dynamic Overlay) leveraging LuEngine's existing `Lu::Component::Static` tag so static geometry renders into physical pages **once** and is reused across frames with zero redundant draw calls, while dynamic meshes, skinned `SkeletonMesh` characters, and animated `MultiMesh` foliage/props only rasterize into dirty/overlapping pages.
3. **Pure Vulkan 1.3 Hardware Rasterization & GPU-Driven Culling** — Single-pass physical-atlas hardware rasterization (`vkCmdDrawIndexedIndirectCount` / `VK_EXT_device_generated_commands`) with `gl_ClipDistance[4]` tile clipping, compute-driven Page-Table HZB culling, and zero mesh-shader requirement.
4. **AAA Visual Quality & Forward+ Integration** — Contact-hardening **PCSS / SMRT (Shadow Map Ray Tracing)** soft shadows with per-light source radius + a fast **Rotated-Poisson PCF** fallback preset, alpha-tested foliage cutout shadows, and optional shadow receiving on WBOIT transparents and half-res volumetrics.
5. **Configurable VRAM Budgets (`RenderSceneConfig`)** — Preset tiers (`Disabled`, `Low`, `Medium`, `High`, `Ultra`: 0–128 MB physical page pool) so `loadingScene` allocates **0 MB** while `gameScene` scales cleanly across mid-range and high-end GPUs.

---

## 1. LuEngine Codebase Audit & Integration Points

Inspecting LuEngine's current renderer reveals several major architectural advantages that make VSM a natural, low-overhead fit:

| Existing System | File(s) | How VSM Leverages or Extends It |
|---|---|---|
| **Vulkan 1.3 + DGC** | `src/core/Device.cpp` | Already enables `dynamicRendering`, `drawIndirectCount`, `multiDrawIndirect`, `bufferDeviceAddress`, `runtimeDescriptorArray`, `shaderInt64`, `VK_EXT_device_generated_commands`. Only requires enabling `shaderClipDistance` (core Vulkan 1.0 feature) for single-pass physical-atlas tile clipping and `VK_DESCRIPTOR_TYPE_STORAGE_IMAGE` in `DescriptorSet` / `SceneDescriptorPool`. |
| **Depth Prepass** | `src/core/RenderScene.cpp`, `src/core/DepthMaps.hpp` | `RenderScene::recordFullFrame()` already renders full-scene depth (`Mesh`, `MultiMesh`, `Skeleton`) into `depthMaps.images[frameIndex]` (standard depth `0.0` near → `1.0` far) before lighting. **VSM Page Marking reads this exact depth map—zero extra scene depth prepass needed.** |
| **Forward+ Tiled Light Culling** | `src/core/LightPackage.hpp`, `shader/light_cull.comp` | `light_cull.comp` computes 16×16 screen tiles (`MAX_LIGHTS_PER_TILE = 60`, `MAX_LIGHTS = 1024`) into `lightIndicesBuffer`. **VSM Page Marking iterates only the tile's culled light list**, avoiding O(pixels × all lights) marking cost! |
| **Static vs. Dynamic Tagging** | `src/core/component/Static.hpp`, `src/core/modul/TransformGpuModule.hpp` | Entities with `Component::Static` already skip per-frame `transformTripleBuffer` streaming and only emit `EcsRequest::CreateTransform` on creation or explicit mutation. VSM maps this directly onto **Static Cached Pages vs. Dynamic Pages** and triggers localized page invalidation on static `CreateTransform` / `DestroyTransform`. |
| **GPU Struct Padding** | `src/core/instance/MeshInstance.hpp`, `src/core/instance/LightInstance.hpp` | `Core::Mesh` has 12 bytes of free padding (`_pad0.._pad2`, total 112 B) and `Core::Light` has `params.w` + `_pad[2]` (12 bytes free, total 48 B). Shadow flags and `vsmLightIndex` pack in with **zero struct bloat**. |
| **Dual RenderScenes** | `src/core/Renderer.hpp`, `src/core/RenderSceneConfig.hpp` | `gameScene` and `loadingScene` each own independent `Packages`. Putting `VsmConfig` in `RenderSceneConfig` lets `LoadingPreset()` disable VSM (0 MB VRAM, 0 GPU passes) cleanly. |

---

## 2. Core Architectural Decisions

### 2.1 Light ECS Design: Unified `Component::Light` + Optional `Component::ShadowSettings`

Rather than introducing a separate `ShadowLight` component (which would duplicate Flecs observers, `LightModule`, `LightPackage` slots, and `light_cull.comp` tile lists), LuEngine should keep **one unified `Lu::Component::Light`** with a compact `castShadows` flag, plus an **optional `Lu::Component::ShadowSettings`** companion component for per-light tuning:

```cpp
namespace Lu::Component {
    struct Light {
        LightType type{LightType::Point};
        glm::vec3 color{1.0f};
        float intensity{1.0f};
        float radius{10.0f};
        float innerCutoff{3.14f / 8.0f};
        float outerCutoff{3.14f / 4.0f};
        bool castShadows{false}; // Default false for local accent lights; set true for key/hero/sun lights
    };

    // Optional companion component: attached ONLY to shadow-casting lights that override defaults.
    // Keeps non-shadow lights and default shadow lights in lean Flecs archetypes.
    struct ShadowSettings {
        float sourceRadius{0.05f};        // World-space emitter radius (local) or angular tan(halfAngle) (directional) for PCSS/SMRT penumbra
        float normalBias{1.0f};           // Texel-scaled normal offset bias multiplier
        float depthBias{0.0005f};         // Constant receiver depth bias
        float lodBias{0.0f};              // Virtual mip bias (+1 = coarser/cheaper, -1 = sharper)
        float maxShadowDistance{150.0f};  // Distance beyond which this light stops casting shadows (smooth fade)
        bool staticCacheEnabled{true};    // Set false for lights that move/rotate every frame (skips static cache thrash)
    };
}
```

**Why this is optimal for AAA scenes with up to `MAX_LIGHTS = 1024`:**
- In a large scene with hundreds of fill lights, torches, and spell flashes, non-shadow lights (`castShadows == false`) store `vsmLightIndex = 0xFFFFFFFFu` in `Core::Light` and consume **0 page-table slots, 0 physical pages, and 0 culling/rasterization work**.
- Shadow-casting lights (`castShadows == true`) are assigned a dense `vsmLightIndex` (`0 .. maxShadowLights - 1`) inside `VirtualShadowPackage` and automatically participate in VSM marking, caching, and sampling.
- Lights that move continuously (e.g. player lantern, flying fireballs) automatically detect transform changes or set `staticCacheEnabled = false` so they never thrash the static page cache.

### 2.2 Static vs. Dynamic vs. Skeletal Caching Architecture (Dual-Cache VSM)

The single biggest performance multiplier in AAA Virtual Shadow Mapping (as proven by Unreal Engine 5's VSM) is **decoupling Static and Dynamic physical pages**:

- **Virtual Page Table (`R32_UINT` 2D Array / Storage Buffer)**: Maps every virtual page `(vsmId, mip, pageX, pageY)` to:
  - `physicalPageIndex` (14 bits: up to 16,384 physical pages)
  - `flags` (bitmask: `ALLOCATED`, `REQUESTED_THIS_FRAME`, `STATIC_VALID`, `STATIC_DIRTY`, `DYNAMIC_DIRTY`, `HAS_DYNAMIC_CASTERS`)
- **Physical Page Pool (Two-Layer or Dual-Region `D32_SFLOAT` / `R32_UINT` Atlas, 128×128 texels/page)**:
  - **Static Physical Pool**: Stores rasterized depth of `Component::Static` meshes and `Static` `MultiMesh` instances. Persists across frames. A page is **only re-rasterized** when:
    1. First allocated (cache miss),
    2. Invalidated by a `Static` entity being created/destroyed/modified, or
    3. Invalidated by the light itself moving/changing cone/radius (or directional clipmap scrolling onto newly exposed edge pages).
  - **Dynamic Physical Pool (Overlay)**: Allocated **on demand** only for pages that are both visible this frame AND overlapped by at least one Dynamic `Mesh`, `SkeletonMesh`, or Dynamic `MultiMesh`.
    - Before dynamic rasterization, a fast compute pass copies the cached Static physical page into the Dynamic physical page (or clears to far-depth `0.0` in reverse-Z if the page has no static geometry).
    - Dynamic meshes, skinned skeletons, and dynamic/animated MultiMeshes then rasterize into the Dynamic physical page using standard hardware depth testing (`GREATER_OR_EQUAL` with reverse-Z).
  - **Sampling**: The fragment shader checks the page table entry: if `HAS_DYNAMIC_CASTERS` is set, sample the Dynamic physical page; otherwise sample the Static physical page directly (zero copy, zero dynamic rasterization for static-only screen regions!).

> **Reverse-Z Inside VSM Physical Pages:** Although LuEngine's main camera currently uses standard depth (`0.0` near → `1.0` far), VSM physical pages are completely self-contained and should use **Reverse-Z (`1.0` near → `0.0` far, `VK_COMPARE_OP_GREATER_OR_EQUAL`, clear to `0.0f`)**. This eliminates depth precision fighting on 200 m+ directional clipmaps and long-range spotlights with zero changes to the main camera.

### 2.3 Target Frame Pipeline (`RenderScene::recordFullFrame`)

```text
ECS Thread (240 Hz)                         Render Thread (Vulkan 1.3)
───────────────────                         ──────────────────────────
Component::Light + ShadowSettings           1. Copy & Compute Transfer (Transform, Mesh, MultiMesh, Skeleton, Lights, VSM)
Component::Static / Dynamic Meshes          2. Main-Camera Compute Culling (Mesh, MultiMesh, Skeleton, Mesh2D)
Skeleton Poses (TripleBuffer)               3. MultiMesh GPU Simulation (multiMesh.move)
Static Transform/Mesh Mutations             4. [Depth Prepass] Mesh + Opaque MultiMesh + Skeleton -> depthMaps[frameIndex]
  └─> VSM Invalidation Events               5. [Light Cull] light_cull.comp -> tileLightIndices (16x16 tiles)
                                            ── VSM PIPELINE (new) ──────────────────────────────────────────────
                                            6. [VSM Compute: Invalidate] Mark dirty static pages from moved lights/static meshes
                                            7. [VSM Compute: Mark Pages] Read depthMaps + tileLightIndices -> mark requested virtual pages
                                            8. [VSM Compute: Manage & Alloc] LRU physical pool eviction/allocation + Page-Table HZB build
                                            9. [VSM Compute: Shadow Cull] Frustum + Page-Table HZB cull for Static/Dynamic Mesh, Skeleton, MultiMesh
                                           10. [VSM Compute: Prepare Physical Pages] Clear dirty static pages; copy static->dynamic for touched pages
                                           11. [VSM Graphics: Static Shadow Pass] Single-pass hardware rasterization (gl_ClipDistance[4] tile clip)
                                           12. [VSM Graphics: Dynamic & Skeleton Shadow Pass] Dynamic Mesh + Skeleton + Dynamic/Alpha-Test MultiMesh
                                            ── MAIN SHADING ────────────────────────────────────────────────────
                                           13. [Opaque Pass] Mesh + MultiMesh + Skeleton (PBR + VSM PCSS/SMRT shadow lookup)
                                           14. [Half-Res Volumetric Pass] Optional 1-tap VSM shadow lookup for god-rays / lit smoke
                                           15. [WBOIT Transparent Pass] Optional lightweight VSM shadow receiving
                                           16. [Composite + 2D UI + Optional VSM Debug Overlay]
```

---

## 3. Twelve-Phase Implementation Roadmap

---

### Phase 1: Core Infrastructure, `RenderSceneConfig` Presets & Descriptor Extensions

Establish the Vulkan feature gates, descriptor pool support for storage images, and configurable VSM quality presets so `loadingScene` pays zero cost.

- **Sub-Phase 1.1 — Vulkan Feature & Format Verification (`src/core/PhysicalDevice.cpp`, `src/core/Device.cpp`)**
  - Enable `enabledFeatures2.features.shaderClipDistance = VK_TRUE` (required for single-pass physical-atlas tile clipping via `gl_ClipDistance[4]`) and `depthClamp = VK_TRUE` (prevents directional clipmap near-plane pancaking artifacts).
  - Verify `VK_FORMAT_D32_SFLOAT` supports `VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT` and `VK_FORMAT_R32_UINT` supports `VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT` on the physical device.
- **Sub-Phase 1.2 — `DescriptorSet` & `DescriptorPool` Storage-Image Support (`src/core/DescriptorSet.hpp/.cpp`, `src/core/DescriptorPool.hpp/.cpp`)**
  - Add `addStorageImage(uint32_t binding, VkImageView view, VkImageLayout layout, VkShaderStageFlags stages)` and `addSampledImage(uint32_t binding, VkSampler sampler, VkImageView view, VkImageLayout layout, VkShaderStageFlags stages)` to `DescriptorSet`.
  - Add `VK_DESCRIPTOR_TYPE_STORAGE_IMAGE` pool sizing (`maxStorageImages`) to `SceneDescriptorPool` and `RenderSceneConfig`.
- **Sub-Phase 1.3 — `VsmConfig` Quality Presets (`src/core/RenderSceneConfig.hpp`, `src/core/Constant.hpp`)**
  - Add `VsmQualityPreset` (`Disabled`, `Low`, `Medium`, `High`, `Ultra`) and `VsmConfig` struct inside `RenderSceneConfig`:
    | Preset | Physical Pool (Pages × 128² × 4 B) | Pool VRAM | Virtual Map Res | Clipmap Levels | Filter Mode |
    |---|---|---|---|---|---|
    | `Disabled` (`LoadingPreset`) | `0` | **0 MB** | — | 0 | Off |
    | `Low` | `512` (256 static + 256 dyn) | **32 MB** | 8192² (64² pages) | 6 | 8-tap Rotated PCF |
    | `Medium` | `1024` (512 static + 512 dyn) | **64 MB** | 16384² (128² pages) | 8 | 12-tap PCSS/PCF |
    | `High` (`GameDefault`) | `1536` (1024 static + 512 dyn) | **96 MB** | 16384² (128² pages) | 8 | SMRT (4 rays × 4 steps) |
    | `Ultra` | `2048` (1280 static + 768 dyn) | **128 MB** | 16384² (128² pages) | 10 | SMRT (6 rays × 6 steps) |
  - Add VSM compile-time upper bounds to `Constant.hpp` (`VSM_PAGE_SIZE = 128`, `VSM_MAX_VIRTUAL_PAGES_DIM = 128`, `VSM_MAX_SHADOW_LIGHTS = 128`, `VSM_MAX_VIRTUAL_MAPS = 256`).
- **Sub-Phase 1.4 — Pipeline & Depth-Only Attachment Helpers (`src/core/GraphicsPipeline.hpp`, `src/core/PipelineConfig.hpp`)**
  - Extend `GraphicsPipelineConfig` with `depthOnly`, `depthCompareOp` (`VK_COMPARE_OP_GREATER_OR_EQUAL` for reverse-Z), `depthClampEnable`, `depthBiasEnable` (optional), and `cullMode` (`VK_CULL_MODE_BACK_BIT` / `VK_CULL_MODE_NONE` for two-sided foliage).

---

### Phase 2: ECS Light & Shadow-Caster API (`Component::Light`, `ShadowSettings`, `Static`, `EcsRequests`)

Extend LuEngine's Flecs 4.1 components, observers, and `WorldRenderBridge` requests with zero breaking changes to existing examples.

- **Sub-Phase 2.1 — Light & ShadowSettings Components (`src/core/component/Light.hpp`, `src/core/modul/LightModule.hpp`)**
  - Add `bool castShadows{false};` to `Component::Light` and define `Component::ShadowSettings`.
  - Update `Module::Light` observers to also watch `OnAdd`/`OnSet`/`OnRemove` of `Component::ShadowSettings` and set `Component::LightGpuDirty`.
  - Extend `EcsRequest::CreateLight` to carry `bool castShadows` and `Component::ShadowSettings` (default-constructed if absent).
- **Sub-Phase 2.2 — Shadow-Caster Flags on Meshes, Skeletons & MultiMeshes (`src/core/component/Mesh.hpp`, `Skeleton.hpp`, `MultiMesh.hpp`)**
  - Add `struct ShadowCaster { bool enabled{true}; bool alphaTested{false}; bool twoSided{false}; };` (or lightweight flags on `Component::Mesh` / `Component::MultiMesh`, defaulting to `castShadows = true` for opaque 3D geometry and `false` for transparents/particles).
  - Propagate `bool isStatic = entity.parent().has<Component::Static>()` when emitting `CreateMesh` and `CreateMultiMesh` requests (`SkeletonMesh` is always treated as dynamic).
  - Add an observer in `Module::TransformGpu` so adding/removing `Component::Static` at runtime marks child meshes dirty and triggers static-page invalidation.
- **Sub-Phase 2.3 — Zero-Bloat GPU Instance Struct Packing (`src/core/instance/LightInstance.hpp`, `MeshInstance.hpp`, `SkeletonMeshInstance.hpp`)**
  - In `Core::Light` (remains 48 B): use `params.w` for `sourceRadius`, `_pad[0]` for `vsmLightIndex` (`0xFFFFFFFFu` if non-shadow), and `_pad[1]` for packed `shadowFlags`.
  - In `Core::Mesh` (remains 112 B): repurpose `_pad0` as `uint32_t flags` (`BIT0 = CastShadow`, `BIT1 = IsStatic`, `BIT2 = AlphaTested`, `BIT3 = TwoSided`).
  - In `Core::SkeletonMesh`: pack `CastShadow | AlphaTested` into its existing padding slot.
- **Sub-Phase 2.4 — Static Mutation Tracking for Cache Invalidation (`src/core/TransformPackage.hpp`, `MeshPackage.hpp`)**
  - Track a per-frame CPU list of `VsmInvalidationBounds` (world-space bounding spheres) whenever:
    - A `Static` entity's transform is created, updated via `CreateTransform`, or destroyed, or
    - A `Static` `Mesh` / `MultiMesh` is created or destroyed.
  - Pass this compact list to `VirtualShadowPackage` during `RenderScene::processEcsRequests()`.

---

### Phase 3: Virtual Address Space, Physical Page Pool & `VirtualShadowPackage` Skeleton

Build the core `VirtualShadowPackage` class in `src/core/VirtualShadowPackage.hpp/.cpp` and wire its lifecycle into `RenderScene::Packages`.

- **Sub-Phase 3.1 — Virtual Map Descriptor Table (`VsmProjectionData` SSBO)**
  - Define the GPU-side `VsmProjectionData` struct (16-byte aligned) stored per virtual shadow map (`vsmId` in `0 .. VSM_MAX_VIRTUAL_MAPS - 1`):
    - `mat4 view`, `mat4 proj`, `mat4 viewProj`, `vec4 frustumPlanes[6]`
    - `uvec4 meta` (`lightIndex`, `mapType`: Clipmap/Spot/PointFace, `clipmapLevelOrFace`, `pageTableOffset`)
    - `ivec4 pageOffsetAndFlags` (`scrollPageOffsetXY` for toroidal clipmaps, `virtualDimPages`, `flags`: `IS_DYNAMIC_LIGHT`, `INVALIDATE_ALL`)
    - `vec4 shadowParams` (`sourceRadius`, `normalBias`, `depthBias`, `texelWorldSize`)
- **Sub-Phase 3.2 — Physical Page Pool Atlas (`Image` + Allocation Metadata)**
  - Allocate two 2D `VK_FORMAT_D32_SFLOAT` atlas textures (or one unified 2D atlas partitioned into Static and Dynamic page grids, e.g., 4096×4096 = 32×32 = 1024 pages of 128×128 texels for Static, and 4096×2048 = 32×16 = 512 pages for Dynamic):
    - Usage: `VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT`.
    - Create both a `NEAREST` sampler (for exact texel/SMRT reads) and a `LINEAR` comparison sampler (`VK_COMPARE_OP_GREATER_OR_EQUAL` for hardware 2×2 PCF).
  - Allocate a `PhysicalPageMeta` SSBO (1 entry per physical page): stores `ownerVsmId`, `ownerVirtualPageXY`, `ownerMip`, `lastUsedFrame`, `age`, `state` (`FREE`, `STATIC_CACHED`, `DYNAMIC_ACTIVE`).
- **Sub-Phase 3.3 — Virtual Page Table & Hierarchical Page Flags (Page-Table HZB)**
  - Allocate the `PageTableBuffer` (`uint32_t` SSBO) covering all active virtual maps and their mip chains (for 256 virtual maps × 64×64 base + mips ≈ ~5.5k entries/map, or 128×128 for hero/spot lights via fixed-size page-table pool allocator so memory stays under ~8–16 MB).
  - Allocate the `PageTableHzbBuffer` (packed bitmasks / mip pyramid of `REQUESTED_STATIC_DIRTY` and `REQUESTED_DYNAMIC` flags) so compute culling can test an object's screen/light-space AABB against active pages in **O(1)** (1–4 reads).
- **Sub-Phase 3.4 — `RenderScene` & `LightPackage` Integration**
  - Instantiate `VirtualShadowPackage vsm` inside `RenderScene::Packages` after `lights` and before `mesh`/`multiMesh`/`skeleton` (so shading descriptor sets can bind VSM buffers/atlas directly).
  - When `cfg.vsm.preset == VsmQualityPreset::Disabled`, allocate only 1×1 dummy `D32_SFLOAT` fallback image + 1-element dummy SSBOs so shaders remain valid with zero VRAM overhead and `recordFullFrame()` skips all VSM passes.

---

### Phase 4: Screen-Space Tile-Aware Page Marking (`vsm_mark_pages.comp`)

Determine the exact set of virtual shadow pages visible to the main camera this frame using LuEngine's existing depth prepass and tiled light lists.

- **Sub-Phase 4.1 — Depth-to-World Reconstruction & Screen-Space Derivatives**
  - Dispatch `vsm_mark_pages.comp` at 16×16 workgroups matching `TILE_WIDTH × TILE_HEIGHT` (1 thread per pixel, or 8×8 with subgroup reduction).
  - Read `depthMaps[frameIndex]` (`texelFetch`), early-out on sky pixels (`depth >= 1.0`).
  - Reconstruct world position `worldPos` via `inverse(camera.viewProjection)` and compute approximate world-space pixel footprint `pixelFootprint` from camera distance + FOV + depth gradient (handles grazing angles without requiring hardware fragment `dFdx`/`dFdy`).
- **Sub-Phase 4.2 — Tile-Culled Light Loop**
  - Read `tileLightIndices` for `gl_WorkGroupID.xy` (already culled by `light_cull.comp`!).
  - Skip any light where `light.vsmLightIndex == 0xFFFFFFFFu` or distance > `maxShadowDistance`.
  - For each shadow-casting light in the tile:
    - **Directional**: Select the finest clipmap level whose world-space coverage encloses `worldPos` and whose texel size matches `pixelFootprint` (+ `lodBias`).
    - **Spot**: Project `worldPos` into spot NDC, verify inside `[0, 1]`, compute required virtual mip level from projected texel density.
    - **Point**: Determine dominant cubemap face (`±X, ±Y, ±Z`), project into face NDC, compute required virtual mip level.
- **Sub-Phase 4.3 — Subgroup-Coalesced Atomic Page Request Writes**
  - Compute virtual page coordinates `(vsmId, mip, pageX, pageY)`.
  - Use GLSL subgroup ballot/deduplication (`subgroupBroadcastFirst` or shared-memory hash) before issuing `atomicOr(pageTable[idx], VSM_PAGE_REQUESTED_BIT)` to reduce global atomic contention by 16–32×.
- **Sub-Phase 4.4 — Swapchain Resize Handling**
  - Hook `vsm.onSwapchainRecreated()` into `RenderScene::onSwapchainRecreated()` to rebind the recreated `depthMaps.views` and `lightIndicesBuffer` without invalidating cached static physical pages.

---

### Phase 5: Page Table Management, LRU Physical Allocator & Page-Table HZB

Manage the finite physical page pool on the GPU every frame—preserving valid cached pages, evicting least-recently-used pages when under pressure, and building the culling HZB.

- **Sub-Phase 5.1 — Cache Persistence & Invalidation Pass (`vsm_invalidate_pages.comp`)**
  - Runs over `VsmInvalidationBounds` (moved/added/removed static meshes and moved lights).
  - Projects each invalidation bounding sphere into each active `VsmProjectionData` and clears `STATIC_VALID` / sets `STATIC_DIRTY` on overlapping virtual pages only.
- **Sub-Phase 5.2 — Page Analysis & LRU Eviction Pass (`vsm_page_manage.comp`)**
  - Scans `PhysicalPageMeta`:
    - If a physical page's owner virtual page has `REQUESTED_THIS_FRAME` set, update `lastUsedFrame = currentFrame` and keep it resident (**cache hit!**).
    - If not requested, increment `age` and push it into a bucketed free/evictable ring list sorted by age (`age == 0` free, `age 1..3`, `age 4+` LRU).
  - Resets per-frame `ALLOCATED_NEW_STATIC` and `ALLOCATED_DYNAMIC` counters.
- **Sub-Phase 5.3 — Physical Page Allocation Pass (`vsm_alloc_pages.comp`)**
  - Scans requested virtual pages that lack a valid physical page (cache misses).
  - Pops free/LRU physical page indices via atomic counter, binds `pageTable[vIdx] = pack(physIdx, ALLOCATED | STATIC_DIRTY)`, updates `PhysicalPageMeta`, and records the page in `DirtyStaticPageList` for clearing.
  - Handles graceful **pool exhaustion** (if the pool is 100% full in an extreme scene, falls back to coarser already-resident mip levels in the virtual mip chain—never crashes or flickers!).
- **Sub-Phase 5.4 — Page-Table HZB Generation (`vsm_build_page_hzb.comp`)**
  - Builds a hierarchical mip pyramid (128×128 → 64×64 → … → 1×1) of OR'd page flags (`STATIC_DIRTY`, `REQUESTED_THIS_FRAME`, `HAS_DYNAMIC_CASTERS`) per `vsmId`.
  - Enables `O(1)` rejection of any mesh whose projected light-space bounding box overlaps **zero** dirty/requested pages.

---

### Phase 6: GPU-Driven Shadow Culling & Per-Page Hardware Rasterization for `MeshPackage`

Implement the core Vulkan 1.3 hardware rasterization pipeline for static and dynamic `MeshPackage` instances, writing directly into the physical page pool atlas in a single render pass.

- **Sub-Phase 6.1 — Shadow Instance Culling & Page-Binning (`vsm_cull_mesh.comp`)**
  - Reads `TransformBuffer`, `MeshInfoBuffer` (`boundingSphere`), `MeshBuffer`, and `VsmProjectionData` + `PageTableHzbBuffer`.
  - For each valid shadow-casting mesh (`flags & CastShadow`):
    - Loops over active `vsmId`s (fast sphere-vs-frustum test).
    - Projects world bounding sphere to light-space virtual page rect `[minPage, maxPage]`.
    - Queries `PageTableHzbBuffer`:
      - If `IsStatic`: only emits draws if the rect overlaps at least one `STATIC_DIRTY` page! (Zero work on cache hits!)
      - If `!IsStatic` (Dynamic): checks if the rect overlaps at least one `REQUESTED_THIS_FRAME` page; if so, marks overlapping pages `HAS_DYNAMIC_CASTERS` and emits draws for the Dynamic pass.
    - Emits `VkDrawIndexedIndirectCommand` + `VsmDrawInstanceData` (`meshId`, `vsmId`, `physicalPageXY`, `virtualPageOriginXY`, `pageScale`) into `vsmStaticIndirectBuffer` or `vsmDynamicIndirectBuffer`.
  - **Optimization (Page-Instance Expansion vs. Per-Page Loop):** For objects spanning 1–4 pages (95%+ of meshes), emit 1 indirect/instanced draw per overlapped dirty page so each draw maps directly to a single 128×128 physical tile; for huge megameshes spanning many pages, emit a single multi-instance draw (`instanceCount = overlappedDirtyPageCount`) reading a compact `PageInstanceList` via `gl_InstanceIndex`!
- **Sub-Phase 6.2 — Physical Page Clear & Static-to-Dynamic Copy Pass (`vsm_prepare_pages.comp`)**
  - Clears newly allocated / `STATIC_DIRTY` physical pages in the Static Atlas to `0.0f` (reverse-Z far plane) via compute or `vkCmdClearAttachments` / tile-clear compute shader.
  - For pages marked `HAS_DYNAMIC_CASTERS`: allocates a Dynamic physical page (from the Dynamic pool) and copies the corresponding 128×128 Static physical page into it (using a fast 16×16 compute copy or `vkCmdCopyImage` batch) so dynamic casters depth-test seamlessly against static occluders.
- **Sub-Phase 6.3 — Single-Pass Physical-Atlas Hardware Rasterization (`vsm_mesh.vert`)**
  - Begins **one** Vulkan 1.3 Dynamic Rendering pass (`vkCmdBeginRendering`) targeting the entire Static Physical Atlas (and then one for the Dynamic Physical Atlas) with `loadOp = LOAD`, `storeOp = STORE`, depth compare `GREATER_OR_EQUAL`, `depthClampEnable = VK_TRUE`.
  - `vsm_mesh.vert` transforms vertex → light clip space → remaps virtual page `[0, 1]²` into the target physical tile's NDC sub-rectangle inside the atlas!
  - Sets `gl_ClipDistance[0..3]` to the 4 edges of the 128×128 physical tile so triangles extending past the page border are **clipped in hardware** and never bleed into neighboring physical pages!
  - Dispatches `vkCmdDrawIndexedIndirectCount` using `MeshPackage`'s existing unified `GeometryPackage<Vertex::Mesh>` vertex/index buffers—zero pipeline switches for opaque meshes!
- **Sub-Phase 6.4 — Depth Bias & Slope-Scaled Bias Tuning**
  - Configure hardware `depthBiasConstantFactor` and `depthBiasSlopeFactor` (with reverse-Z sign) + receiver-side texel-scaled normal offset bias to eliminate shadow acne without Peter-Panning.
- **Sub-Phase 6.5 — Basic 1-Tap VSM Verification in `mesh_pbr.frag`**
  - Add minimal `vsm_sample.glsl` (1-tap lookup) and bind VSM buffers/atlas to `MeshPackage::meshDescrSet` to validate end-to-end static & dynamic mesh shadows before adding clipmaps and soft filtering.

---

### Phase 7: Directional Clipmaps with Toroidal Scrolling & Static Page Caching

Implement AAA open-world sun/moon shadows that maintain crisp texel density from 0.5 m in front of the camera out to 500 m+ with near-zero per-frame static cost.

- **Sub-Phase 7.1 — Clipmap Geometry & Snapped Texel/Page Grid (`VirtualShadowPackage::updateDirectionalClipmaps`)**
  - For each shadow-casting `LightType::Directional`, allocate `N` clipmap levels (`6–10` per preset), each covering `2×` the world width of the previous level (e.g., Level 0 = 8 m, Level 1 = 16 m, ..., Level 7 = 1024 m).
  - Snap each clipmap's orthographic center in light-space to **integer multiples of 1 virtual page** (`128 × texelWorldSize`), guaranteeing zero shadow swimming/shimmering during camera translation.
- **Sub-Phase 7.2 — Toroidal Page Table Addressing & Incremental Edge Invalidation**
  - Track `prevPageOriginXY` vs. `currPageOriginXY` per clipmap level.
  - Access the page table using modular (toroidal) wrapping: `wrappedPageXY = (virtualPageXY + scrollOffsetXY) & (dimPages - 1)`.
  - When the camera moves by `ΔpageX, ΔpageY`, **only the newly exposed 1-page-wide border strips** are invalidated and re-rendered; ~95–99% of cached static pages stay untouched!
  - If the directional light rotates (e.g. dynamic time-of-day sun), invalidate clipmaps on a staggered budget (e.g., 1–2 levels/frame or when angular delta exceeds threshold) to prevent frame spikes.
- **Sub-Phase 7.3 — Tight Z-Range & Depth Clamping (Pancaking)**
  - Compute tight light-space Z bounds per clipmap level (derived from scene bounds / camera frustum) and enable hardware `depthClamp` so tall occluders behind the clipmap near plane still cast shadows cleanly onto the ground.
- **Sub-Phase 7.4 — Seamless Clipmap Level Transitions**
  - Select the finest resident clipmap level in `vsm_sample.glsl` (with automatic fallback to the next coarser level if a page is not yet resident) and optional stochastic/dithered border blending over the outer 2% of each clipmap.

---

### Phase 8: Local Lights — Perspective SpotLights & 6-Face Virtual Cubemap PointLights

Extend the VSM pipeline to support arbitrary numbers of shadow-casting `Spot` and `Point` lights with automatic screen-space LOD selection.

- **Sub-Phase 8.1 — SpotLight Perspective Virtual Maps**
  - Build a perspective projection per shadow-casting `LightType::Spot` (`fovY = 2 * outerCutoff`, `aspect = 1.0`, `near = max(0.05, radius * 0.005)`, `far = radius`, reverse-Z).
  - Use `TransformPackage` world matrix (`lightTransform.model * vec4(0, 0, -1, 0)` matching `mesh_pbr.frag:128`) so light direction and shadow frustum match identically.
  - Support full virtual mip chain (`mip 0` = 16k/8k down to `mip 7` = 128×128 single page) so distant spotlights consume **only 1 physical page**!
- **Sub-Phase 8.2 — PointLight 6-Face Virtual Cubemaps**
  - Allocate 6 consecutive `vsmId` entries (`+X, -X, +Y, -Y, +Z, -Z`, `fov = 90°`, reverse-Z) per shadow-casting `LightType::Point`.
  - Because page marking runs per screen pixel, **cubemap faces that do not illuminate any visible pixels request 0 pages and cost 0 draws**—a massive win over traditional cubemap shadow maps that blindly render all 6 faces!
- **Sub-Phase 8.3 — Local Light Distance Fade & Dynamic Light Detection**
  - Compare `lightTransform.position` / `rotation` / `radius` / `outerCutoff` against the previous frame's snapshot on CPU/GPU:
    - Stationary local lights keep their Static Physical Pages cached indefinitely (0 static draws/frame!).
    - Moving local lights (or `staticCacheEnabled == false`) bypass static page caching and render directly into Dynamic physical pages.
  - Smoothly fade shadow contribution between `0.85 * maxShadowDistance` and `maxShadowDistance` so shadows never pop.
- **Sub-Phase 8.4 — Virtual Mip Fallback Chain in Sampling**
  - In `vsm_sample.glsl`, if the ideal mip level for a local light is unallocated (e.g. due to VRAM budget cap), walk up `mip + 1` until a resident page is found, guaranteeing artifact-free degradation under heavy light counts.

---

### Phase 9: Skeletal Meshes (`SkeletonPackage`) & Dynamic/Static Cache Split Polish

Integrate animated characters and attachments (`SkeletonPackage`) into the Dynamic VSM pass with zero redundant skinning or CPU overhead.

- **Sub-Phase 9.1 — Skeleton Shadow Culling (`vsm_cull_skeleton.comp`)**
  - Reads `SkeletonPackage`'s `SkeletonMeshBuffer`, `TransformBuffer`, and `GeometryPackage<Vertex::Skeleton>` bounding spheres (padded by a configurable skinning safety margin or per-skeleton dynamic bounds from `skeleton_pose.comp`).
  - Tests against active VSM frusta + `PageTableHzbBuffer`, marks overlapped requested pages as `HAS_DYNAMIC_CASTERS`, and emits `VkDrawIndexedIndirectCommand` + `VsmDrawInstanceData` into `vsmSkeletonIndirectBuffer`.
- **Sub-Phase 9.2 — Skinned Hardware Shadow Rasterization (`vsm_skeleton.vert`)**
  - Reuses the exact bone/node skinning math from `shader/skeleton_depth.vert` (`MAX_BONES_PER_SKELETON = 128`, `MATS_PER_SKELETON = 256`, `skeletons.data` SSBO).
  - Applies VSM physical-tile viewport remapping and `gl_ClipDistance[0..3]` clipping inside the **same Dynamic Physical Atlas render pass** as dynamic `MeshPackage` draws.
- **Sub-Phase 9.3 — Dual-Cache Merge Synchronization & Dirty-Page Cleanup**
  - Verify barrier ordering between:
    1. Static Shadow Pass (`VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT`) →
    2. Static-to-Dynamic Page Copy (`VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT` / `TRANSFER_BIT`) →
    3. Dynamic + Skeleton Shadow Pass (`VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT`) →
    4. Main Opaque Shading (`VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT`).
  - Ensure that when a character walks *off* a page, the next frame sees `HAS_DYNAMIC_CASTERS == 0` for that page and immediately reverts to sampling the clean cached Static physical page with **zero invalidation of the static cache**!
- **Sub-Phase 9.4 — Skeleton PBR & Basic Shader Integration (`skeleton_pbr.frag`, `skeleton_basic.frag`)**
  - Bind VSM descriptor resources to `SkeletonPackage::skeletonDescrSet` and call `evaluateVsmShadow(...)` in `skeleton_pbr.frag` so characters receive accurate self-shadows and environment shadows.

---

### Phase 10: `MultiMeshPackage` Shadow Casting (Opaque, Dynamic & Alpha-Tested Foliage Cutouts)

Integrate LuEngine's `MultiMeshPackage` (instanced rocks, props, grass, trees, and foliage) into VSM, including alpha-tested cutout shadows.

- **Sub-Phase 10.1 — MultiMesh Shadow Culling & Format Support (`vsm_cull_multimesh.comp`)**
  - Supports `MultiMeshMode::Static` (routes to Static Physical Pages!), `MultiMeshMode::CpuDynamic`, and `MultiMeshMode::GpuCompute` (routes to Dynamic Physical Pages!).
  - Supports all compact instance formats (`Full256`, `Foliage48`, `Particle64` when `CastShadow` flag is set).
  - Performs chunk-level `cullSphere` rejection against VSM frusta + `PageTableHzbBuffer`, plus shadow-specific distance thinning (e.g., tiny grass blades stop casting shadows beyond `grassShadowMaxDist` while trees/rocks continue).
- **Sub-Phase 10.2 — Opaque MultiMesh Shadow Vertex Shaders (`vsm_multimesh.vert`, `vsm_multimesh_foliage.vert`)**
  - Mirrors `multi_mesh_basic.vert` and `multi_mesh_foliage_compact.vert` (including wind sway animation so foliage shadows sway in sync with visible leaves/grass!).
  - Uses `gl_ClipDistance[0..3]` tile clipping and draws directly via `vkCmdDrawIndexedIndirectCount` / DGC inside the Static or Dynamic Physical Atlas render pass.
- **Sub-Phase 10.3 — Alpha-Tested Cutout Shadow Pipeline (`vsm_alpha_test.frag`)**
  - Separate graphics pipeline bound inside the same Dynamic Rendering pass for `AlphaTested` meshes/MultiMeshes (leaves, fences, foliage cards).
  - Samples `textureArray[nonuniformEXT(albedoTexId)]` using `inTexCoord` and executes `if (alpha < alphaCutoff) discard;` (uses `shaderDemoteToHelperInvocation`, already enabled in `Device.cpp`!).
  - Configures `VK_CULL_MODE_NONE` for two-sided foliage cards with slight normal/depth bias adjustment.
- **Sub-Phase 10.4 — MultiMesh Shadow Receiving**
  - Bind VSM resources to `MultiMeshPackage::meshDescrSet` so instanced props, grass, and foliage receive high-resolution VSM shadows seamlessly.

---

### Phase 11: AAA Shadow Filtering (PCSS / SMRT Soft Shadows), OIT & Volumetric Receiving

Upgrade from raw 1-tap depth comparison to AAA contact-hardening soft shadows, and extend shadow receiving to transparent and volumetric passes.

- **Sub-Phase 11.1 — Receiver-Plane Depth Bias & Normal-Offset Bias (`shader/vsm_sample.glsl`)**
  - Compute analytical receiver-plane depth derivatives (`dFdx`/`dFdy` of light-space UV and Z) + texel-world-size-scaled geometric normal offset (`normal * texelWorldSize * normalBias`).
  - Completely eliminates shadow acne across all clipmap levels and steep grazing angles without detaching shadows from feet/walls.
- **Sub-Phase 11.2 — PCSS / SMRT Contact-Hardening Soft Shadows (High / Ultra Presets)**
  - Implement **Shadow Map Ray Tracing (SMRT)** / variable-penumbra PCSS in `vsm_sample.glsl`:
    - **Blocker Search / Ray March**: Casts `R` rays (4 on High, 6 on Ultra) with `S` steps (4–6) jittered by per-pixel **Interleaved Gradient Noise (IGN)** (or spatio-temporal blue noise) across a cone determined by `light.sourceRadius`.
    - **Contact Hardening**: Close occluders produce razor-sharp contact shadows; distant occluders (tree canopies, high pillars) produce smooth, physically plausible wide penumbrae.
    - **Cross-Page Sampling**: Every sample tap re-evaluates virtual-to-physical page mapping cleanly when a filter kernel crosses a 128×128 page boundary!
- **Sub-Phase 11.3 — Fast Rotated-Poisson PCF Preset (Low / Medium Presets)**
  - Provide a compile-time/specialization-constant path (`VSM_FILTER_PCF`) using an 8-tap or 12-tap IGN-rotated Poisson disk with hardware `sampler2DShadow` 2×2 bilinear PCF for lower-end GPUs.
- **Sub-Phase 11.4 — Optional WBOIT Transparent Shadow Receiving (`mesh_pbr_oit.frag`, `skeleton_pbr_oit.frag`, `multi_mesh_basic_oit.frag`)**
  - Bind VSM resources to transparent pipelines and apply a lightweight **1-tap or 4-tap PCF** shadow lookup (skipping expensive SMRT on transparent layers) so glass, water, and foliage transparencies are shaded accurately in shadowed areas.
- **Sub-Phase 11.5 — Optional Volumetric Shadow Receiving (`VolumetricPackage`)**
  - Expose the VSM page table + physical atlas to half-resolution volumetric shaders (`multi_mesh_volumetric_fire.frag` / future volumetric fog) for 1-tap directional/spot shadow lookups (enables volumetric god-rays and shadowed smoke at minimal cost).

---

### Phase 12: Debug Visualization, GPU Telemetry, Performance Budgeting & Stress-Test Validation

Provide AAA developer tooling to inspect cache hit rates, page allocations, clipmap levels, and GPU timings, plus automated stress tests.

- **Sub-Phase 12.1 — VSM Debug Overlay Modes (`shader/vsm_debug_overlay.frag`)**
  - Full-screen toggleable visualization modes (composited before 2D UI):
    1. **Clipmap / Mip Level Heatmap**: Color-codes pixels by sampled virtual clipmap/mip level.
    2. **Cache Status View**: Green = Static Cache Hit (0 draws), Yellow = Newly Rasterized Static Page, Red = Dynamic/Skeleton Overlay Page, Magenta = Pool Exhaustion Fallback.
    3. **Page Grid Borders**: Draws crisp 128×128 virtual page boundaries in world space to verify texel density and toroidal scrolling stability.
    4. **Physical Atlas Inspector**: Picture-in-picture thumbnail of the Static & Dynamic physical page pools.
- **Sub-Phase 12.2 — GPU Timestamp Queries & Cache Telemetry (`VsmStats`)**
  - Readback lightweight GPU counters (frame-delayed by `MAX_FRAMES_IN_FLIGHT` to avoid stalls):
    - `requestedPages`, `staticCacheHits`, `staticPagesRasterized`, `dynamicPagesRasterized`, `poolUtilizationPercent`, `poolExhaustionEvents`, `shadowDrawCallsStatic`, `shadowDrawCallsDynamic`.
  - Expose to `FramerateMonitor` / UI debug HUD.
- **Sub-Phase 12.3 — Dynamic Time-Budgeting & Adaptive LOD Bias**
  - If `poolUtilizationPercent > 90%` or `staticPagesRasterized` exceeds a per-frame cap (e.g., during fast camera teleportation or rapid sun movement), automatically apply a smooth `+0.5..+1.0` global `vsmLodBias` hysteresis to keep frame times locked without visual popping.
- **Sub-Phase 12.4 — Stress-Test Example (`examples/vsm_stress_test.cpp`)**
  - Build a dedicated validation scene (e.g., Sponza + outdoor terrain + 1 directional sun + 32 shadow-casting spotlights + 16 shadow-casting point lights + 100 non-shadow accent lights + 50 animated `SkeletonMesh` characters + 50,000 `MultiMesh` grass/foliage instances).
  - Acceptance criteria:
    - Static cache hit rate **> 95%** during steady camera movement.
    - Zero shadow swimming on directional clipmaps, zero tile-edge bleeding across 128×128 pages.
    - `loadingScene` reports **0 MB** VSM allocation and **0 ms** VSM GPU time.
    - Clean level transitions (`LevelTransition`) with zero leaked Vulkan images/buffers/descriptors under Vulkan Validation Layers.

---

## 4. Summary of New & Modified Files

| Area | New Files | Modified Files |
|---|---|---|
| **Core Vulkan / Config** | `src/core/VirtualShadowPackage.hpp`, `src/core/VirtualShadowPackage.cpp` | `src/core/Device.cpp`, `src/core/PhysicalDevice.cpp`, `src/core/DescriptorSet.hpp/.cpp`, `src/core/DescriptorPool.hpp/.cpp`, `src/core/RenderSceneConfig.hpp`, `src/core/Constant.hpp`, `src/core/GraphicsPipeline.hpp`, `src/core/RenderScene.hpp/.cpp` |
| **ECS & Bridge** | `src/core/component/ShadowSettings.hpp` (or in `Light.hpp`) | `src/core/component/Light.hpp`, `src/core/modul/LightModule.hpp`, `src/core/component/Mesh.hpp`, `src/core/modul/TransformGpuModule.hpp`, `src/core/instance/LightInstance.hpp`, `src/core/instance/MeshInstance.hpp`, `src/core/WorldRenderBridge.hpp` |
| **Packages** | — | `src/core/LightPackage.hpp`, `src/core/MeshPackage.hpp`, `src/core/SkeletonPackage.hpp`, `src/core/MultiMeshPackage.hpp`, `src/core/VolumetricPackage.hpp` |
| **Compute Shaders** | `shader/vsm_invalidate_pages.comp`, `shader/vsm_mark_pages.comp`, `shader/vsm_page_manage.comp`, `shader/vsm_alloc_pages.comp`, `shader/vsm_build_page_hzb.comp`, `shader/vsm_prepare_pages.comp`, `shader/vsm_cull_mesh.comp`, `shader/vsm_cull_skeleton.comp`, `shader/vsm_cull_multimesh.comp` | `shader/compile.bat` |
| **Graphics Shaders** | `shader/vsm_mesh.vert`, `shader/vsm_skeleton.vert`, `shader/vsm_multimesh.vert`, `shader/vsm_multimesh_foliage.vert`, `shader/vsm_alpha_test.frag`, `shader/vsm_sample.glsl`, `shader/vsm_debug_overlay.frag` | `shader/mesh_pbr.frag`, `shader/skeleton_pbr.frag`, `shader/multi_mesh_*.frag`, `shader/*_oit.frag`, `shader/multi_mesh_volumetric_fire.frag` |
