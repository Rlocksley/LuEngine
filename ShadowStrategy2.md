# LuEngine Shadow Strategy 2: WickedEngine-Style GPU-Driven Atlas Shadows

This document is the complete architectural and implementation blueprint for **replacing LuEngine's current Virtual Shadow Mapping (VSM)** with a rock-solid, high-performance **Unified 2D Shadow Atlas + Multi-Viewport GPU-Driven Rasterization** shadow system modeled on **WickedEngine's rasterization shadow pipeline**, upgraded to leverage **LuEngine's existing Vulkan 1.3 GPU-driven compute culling (`vkCmdDrawIndexedIndirectCount`), `RenderScene::Packages`, `EcsRequest` pipeline, `LodPackage`, and `Component::Static` architecture**.

---

## How to Execute This Roadmap

This roadmap is split into **6 ordered Sections** (`Section 1` → `Section 6`). Each Section is scoped for **one prompt** and can be triggered with a short command such as:

> `execute section 1`

**Rules for any agent executing a section:**
1. Implement **all Phases** (`x.1` – `x.k`) listed in the requested Section `x` in order.
2. Stay strictly within LuEngine's architecture (`EcsRequest` / `WorldRenderBridge`, `RenderScene::Packages`, `DualBuffer` / `BufferGpu` / `SlotBuffer`, `DescriptorSet`, `GraphicsPipeline` / `ComputePipeline`, Flecs modules).
3. Compile every new or modified GLSL shader with `glslc shader/<file> -o shader/<file>.spv` (do not run `shader/compile.bat` interactively because of its `pause` commands).
4. Build the relevant CMake target(s) via `cmake --build build --target <target> --config RelWithDebInfo` (re-run CMake configure if `CMakeLists.txt` changed) and fix all compiler/shader errors.
5. Whenever a Section includes a **Visual Example**, build and launch/smoke-test it from the repo root (`C:\Users\robry\Documents\github\LuEngine`) and report the exact run command and keyboard controls to the user.

| Section | Milestone | Phases | Visual Example Target |
|---|---|---|---|
| **Section 1** | Rip Out VSM, Enable Multi-Viewport Vulkan 1.3, Core `ShadowPackage` & 2D Atlas Packer | `1.1` – `1.5` | *(Clean build + existing scenes verified)* |
| **Section 2** | GPU-Driven 16-Viewport Mesh Shadow Pipeline + Directional CSM + Vogel-Disk PCF | `2.1` – `2.5` | `lu_shadow2_sec2_directional` |
| **Section 3** | Spot Light Shadows (Perspective Views, Frustum Culling, Distance-Scaled Atlas Packing) | `3.1` – `3.4` | `lu_shadow2_sec3_spotlights` |
| **Section 4** | Point Light Shadows (6×1 Strip Atlas, Analytic Cubemap Depth, Per-Face Frustum Culling) | `4.1` – `4.4` | `lu_shadow2_sec4_pointlights` |
| **Section 5** | Full Geometry & Transparency Coverage (`Skeleton`, `MultiMesh`, Alpha-Test, Shadow LOD, WBOIT/Volumetric) | `5.1` – `5.5` | `lu_shadow2_sec5_full_scene` |
| **Section 6** | 256-Point-Light Performance Pack (2.5D Depth-Bitmask Tiled Culling, GPU Light Occlusion Bitmask, Static-Light Caching, Adaptive PCF) | `6.1` – `6.6` | `lu_shadow2_sec6_256_benchmark` |

---

## Architectural Overview: WickedEngine's Technique Adapted for LuEngine

### Why Replace VSM with WickedEngine's Atlas Strategy?
Virtual Shadow Mapping requires complex multi-pass GPU page tables, LRU physical-page eviction, page-request HZB pyramids, tile clear/copy shaders, and `gl_ClipDistance` page-border routing—making it fragile and prone to subtle sync/aliasing/allocation bugs.

WickedEngine achieves fast, artifact-free rasterized shadows across **Directional, Spot, and up to 256 Point Lights** with a far simpler, deterministic pipeline:
1. **Single Unified 2D Shadow Atlas (`D16_UNORM` or `D32_SFLOAT`, up to `8192×8192`)**: No cubemap arrays, no virtual page tables. Directional cascades, spotlights, and point-light faces are all packed into one 2D depth texture every frame (or cached when static) using a Skyline 2D rectangle packer with **distance-based resolution scaling** and **iterative halving fallback** so packing never fails.
2. **6×1 Horizontal Strip + Analytic Cubemap Depth for Point Lights**: Each shadow-casting point light packs a `6*res × res` strip (or only its visible faces' viewports). Sampling computes `(u, v, faceIndex)` and Reverse-Z depth analytically from the light vector `L` (`max(|Lx|, |Ly|, |Lz|)`)—zero matrix-array slots consumed per point light.
3. **Per-Face Camera-Frustum Culling**: Before rendering, each of a point light's 6 cubemap face frustums (and each spotlight's cone frustum) is tested against the main camera frustum. Faces outside the camera view are skipped entirely (typically cutting 6 faces down to 1–4 faces).
4. **16-Viewport Single-Pass Instanced Batching (`gl_ViewportIndex`)**: Up to 16 shadow views are bound simultaneously via `vkCmdSetViewport` / `vkCmdSetScissor` inside **one single `vkCmdBeginRendering` pass** on the shadow atlas. Vertex shaders output `gl_ViewportIndex = viewIdx` (via Vulkan 1.2 `shaderOutputViewportIndex`), routing geometry directly into each view's atlas rectangle without geometry shaders or render-pass switches.
5. **Reverse-Z + Hardware Comparison PCF + Vogel Disk**: Shadow views use Reverse-Z (`1.0` near → `0.0` far, `VK_COMPARE_OP_GREATER_OR_EQUAL`, clear `0.0f`) with slope-scaled rasterizer depth bias, border-clamped UVs (`0.75 * rcpAtlasRes` inset), and hardware 2×2 bilinear comparison sampling arranged in an interleaved-gradient-noise-rotated Vogel disk.

### How LuEngine Improves Beyond WickedEngine's Bottlenecks
WickedEngine's current CPU shadow path has two real bottlenecks at 256 simultaneously visible point lights: (1) a **single-threaded `O(batches × all_objects)` CPU culling loop**, and (2) **zero static shadow caching** (re-rendering every light every frame). LuEngine eliminates both naturally:
- **GPU-Driven Shadow Culling**: Instead of CPU object culling per batch, LuEngine's existing GPU-driven compute architecture (`shadow_cull_mesh.comp`, `shadow_cull_skeleton.comp`, `shadow_cull_multimesh.comp`) culls all `Mesh`, `Skeleton`, and `MultiMesh` instances in parallel against all 16 views of a batch and emits compact `(instanceIndex, viewportIndex)` draw lists for `vkCmdDrawIndexedIndirectCount`.
- **Static-Light Atlas Caching (Section 6)**: Leveraging LuEngine's `Component::Static` tag and bounding-sphere overlap checks, static lights whose radius contains no moving dynamic/skeleton casters retain their atlas pixels across frames without re-rasterizing.
- **2.5D Depth-Bitmask Tiled Light Culling (Section 6)**: Upgrading `shader/light_cull.comp` with a 32-bit Harada depth-slice mask per 16×16 tile drastically cuts false-positive point-light shadow evaluations in depth-discontinuous scenes.

### Target Frame Pipeline (`RenderScene::recordFullFrame`)
```text
ECS Thread                              Render Thread (Vulkan 1.3)
──────────                              ──────────────────────────
Component::Light + ShadowSettings       1. Copy & Compute Transfer (Transform, Mesh, MultiMesh, Skeleton, Lights, Shadow)
Component::Static / Dynamic Meshes      2. Main-Camera Compute Culling (Mesh, MultiMesh, Skeleton, Mesh2D)
Skeleton Poses (TripleBuffer)           3. MultiMesh Compute Update (multiMesh.move)
                                        4. [Depth Prepass] Mesh + Opaque MultiMesh + Skeleton -> depthMaps[frameIndex]
                                        5. [Light Cull] light_cull.comp -> tileLightIndices (16x16 tiles + 2.5D mask)
                                        ── SHADOW ATLAS PIPELINE (ShadowPackage) ─────────────────────────
                                        6. [Shadow CPU Prepare] Frustum-cull lights/faces, distance-scale & pack 2D atlas,
                                           build ShadowView[] batches (<=16 views/batch), upload SSBOs
                                        7. [Shadow Compute Cull] Per batch: shadow_cull_{mesh,skeleton,multimesh}.comp
                                           -> visible (instanceId, viewportIdx) + indirect draw counts
                                        8. [Shadow Graphics Pass] Single vkCmdBeginRendering on shadowAtlas:
                                           For each batch: bind <=16 viewports/scissors ->
                                           vkCmdDrawIndexedIndirectCount (Opaque, Alpha-Test, Skeleton, MultiMesh)
                                        ── MAIN SHADING ──────────────────────────────────────────────────
                                        9. [Opaque Pass] Mesh + MultiMesh + Skeleton (PBR + shadow_sample.glsl)
                                       10. [Half-Res Volumetric Pass] Optional 1-tap shadow lookup
                                       11. [WBOIT Transparent Pass] Optional lightweight shadow receiving
                                       12. [Composite + Optional Shadow Atlas Debug Overlay + 2D UI]
```

### Unified GPU Data Layouts (Shared Across C++ & GLSL)

**`Core::Light` (`src/core/instance/LightInstance.hpp`, remains 48 bytes — zero struct bloat):**
```cpp
struct alignas(16) Light {
    glm::vec4 color;      // rgb = color, a = intensity
    glm::vec4 params;     // x = radius/range, y = cos(innerCutoff), z = cos(outerCutoff), w = sourceRadius / softSpread
    uint32_t type;        // 0 = Point, 1 = Spot, 2 = Directional
    uint32_t transformId; // TransformPackage slot
    uint32_t shadowIndex; // Index into ShadowLightData[] (0xFFFFFFFFu = no shadow)
    uint32_t shadowFlags; // BIT0 = CastShadows, BIT1 = StaticCacheEnabled, bits[8..15] = cascadeCount/faceMask
};
```

**`Core::ShadowLightData` (SSBO, 1 entry per active shadow-casting light, up to `SHADOW_MAX_LIGHTS = 256`):**
```cpp
struct alignas(16) ShadowLightData {
    glm::vec4 atlasMulAdd;     // xy = (rectW, rectH) / atlasDim, zw = (rectX, rectY) / atlasDim
                               // For Directional: cascade 0 rect (cascades 0..N-1 laid out horizontally)
                               // For Point: face 0 rect (faces 0..5 laid out horizontally as 6x1 strip)
    glm::vec4 biasParams;      // x = normalBias, y = depthBias, z = penumbraScale (sourceRadius), w = maxShadowDistance
    glm::vec4 cubeDepthRemap;  // x = remapNear, y = remapFar (analytic Reverse-Z for point lights), z = cascadeCount, w = activeFaceMask (float-bits or uint)
    uint32_t  matrixOffset;    // Base index into ShadowMatrix[] (Directional: N matrices, Spot: 1 matrix, Point: unused)
    uint32_t  lightType;       // 0 = Point, 1 = Spot, 2 = Directional
    uint32_t  cascadeCount;    // 1..4 for Directional, 1 for Spot, 6 for Point
    uint32_t  flags;           // BIT0 = ValidThisFrame, BIT1 = StaticCached, bits[8..13] = visibleFaceMask (6 bits)
};
```

**`Core::ShadowView` (SSBO, up to `SHADOW_MAX_VIEWS_PER_BATCH = 16` per batch, uploaded in a flat array `ShadowView views[SHADOW_MAX_TOTAL_VIEWS]`):**
```cpp
struct alignas(16) ShadowView {
    glm::mat4 viewProj;        // Reverse-Z view-projection matrix
    glm::vec4 frustumPlanes[6];// World-space normalized frustum planes (inward normals)
    glm::vec4 lightPosAndRange;// xyz = light world pos (or cascade center), w = range (0 for directional)
    glm::vec4 viewportRect;    // xy = pixel offset (x,y), zw = pixel size (w,h)
    uint32_t  lightType;       // 0 = Point, 1 = Spot, 2 = Directional
    uint32_t  cascadeOrFace;   // Cascade index (0..3) or cubemap face (0..5)
    uint32_t  lodBiasBits;     // floatBitsToUint(lodBias)
    uint32_t  flags;           // BIT0 = StaticOnly, BIT1 = DynamicOnly
};
```

**Descriptor Bindings (Replacing the old 5 VSM bindings cleanly with 4 Shadow bindings):**
| Package | Old VSM Bindings | New Shadow Bindings |
|---|---|---|
| `MeshPackage` | `7..11` | `7`: `ShadowConfigGpu` (UBO), `8`: `ShadowLightData[]` (SSBO), `9`: `ShadowMatrix[]` (SSBO), `10`: `sampler2DShadow shadowAtlas` (Combined Image Sampler, comparison `GREATER_OR_EQUAL` linear) |
| `SkeletonPackage` | `8..12` | `8`: `ShadowConfigGpu`, `9`: `ShadowLightData[]`, `10`: `ShadowMatrix[]`, `11`: `sampler2DShadow shadowAtlas` |
| `MultiMeshPackage` | `11..15` | `11`: `ShadowConfigGpu`, `12`: `ShadowLightData[]`, `13`: `ShadowMatrix[]`, `14`: `sampler2DShadow shadowAtlas` |

*(If a raw non-comparison depth read is ever needed for debug overlay, `ShadowPackage` owns its own `NEAREST` sampler bound only in the debug overlay pass.)*

---

## Section 1: Rip Out VSM, Enable Multi-Viewport Vulkan 1.3 & Build `ShadowPackage` Core + 2D Atlas Packer

**Goal:** Completely remove the buggy Virtual Shadow Mapping implementation, enable Vulkan 1.3 `multiViewport` + `shaderOutputViewportIndex`, implement the Skyline 2D rectangle packer and `ShadowPackage` resource skeleton, and wire clean no-op shadow bindings into `RenderScene` and all shaders so the entire engine compiles and existing non-shadow scenes run cleanly.

### Phase 1.1 — Remove All Legacy VSM Files, Shaders & Example Targets
- **Delete C++ VSM files:**
  - `src/core/VirtualShadowPackage.hpp`
  - `src/core/VirtualShadowPackage.cpp`
- **Delete all 20 VSM shaders (and their `.spv` binaries) in `shader/`:**
  - `vsm_common.glsl`, `vsm_sample.glsl`
  - `vsm_mark_pages.comp`, `vsm_invalidate_pages.comp`, `vsm_page_manage.comp`, `vsm_alloc_pages.comp`, `vsm_build_page_hzb.comp`
  - `vsm_cull_mesh.comp`, `vsm_cull_skeleton.comp`, `vsm_cull_multimesh.comp`, `vsm_compact_multimesh.comp`
  - `vsm_clear_tile.vert`, `vsm_copy_tile.vert`, `vsm_copy_tile.frag`
  - `vsm_mesh_standard.vert`, `vsm_skeleton_standard.vert`, `vsm_multimesh_standard.vert`, `vsm_multimesh_foliage_compact.vert`, `vsm_multimesh_tree_wind.vert`
  - `vsm_debug_overlay.vert`, `vsm_debug_overlay.frag`
- **Remove legacy VSM targets** from `examples/CMakeLists.txt` (`lu_vsm_phase1_to_6`, `lu_vsm_phase7_to_9`, `lu_vsm_phase10_to_12`, `lu_lod_phase6_vsm`) and `src/core/CMakeLists.txt` (`VirtualShadowPackage.hpp/.cpp`).
- **Keep reusable ECS/config primitives:** Keep `Component::Light::castShadows`, `Component::ShadowSettings` (`src/core/component/Light.hpp`), `Component::Mesh::{castShadows, alphaTested, twoSidedShadow}`, `MESH_FLAG_*`, `Component::Static`, and `LodConfigGpu::shadowTexelErrorThreshold`.

### Phase 1.2 — Enable Vulkan 1.3 Multi-Viewport & Dynamic Viewport Count Features
- **`src/core/Device.cpp`:**
  - Enable `enabledFeatures2.features.multiViewport = VK_TRUE;`
  - Enable `vulkan12Features.shaderOutputViewportIndex = VK_TRUE;`
  - Confirm `enabledFeatures2.features.depthClamp = VK_TRUE;` remains enabled (needed for directional cascade near-plane clamping).
- **`src/core/PhysicalDevice.cpp`:**
  - Query `VkPhysicalDeviceProperties::limits.maxViewports` and store `uint32_t maxShadowViewports = std::min(limits.maxViewports, 16u);` (assert `>= 16` or gracefully clamp).
- **`src/core/PipelineConfig.hpp` & `src/core/GraphicsPipeline.hpp`:**
  - Rename `vsmVertexShader` → `shadowVertexShader` and `vsmCullMode` → `shadowCullMode` on `GraphicsPipelineConfig` and `TransparentGraphicsPipelineConfig` (also update `src/module/GrassModule.hpp` to leave it empty for now until Section 5).
  - Add `bool dynamicViewportCount{false};` (using `VK_DYNAMIC_STATE_VIEWPORT_WITH_COUNT` and `VK_DYNAMIC_STATE_SCISSOR_WITH_COUNT` from core Vulkan 1.3) and `bool depthBiasEnable{false};`, `float depthBiasConstantFactor{0.0f};`, `float depthBiasSlopeFactor{0.0f};` to `GraphicsPipelineConfig` so shadow pipelines can bind `1..16` viewports/scissors dynamically per batch and apply Reverse-Z rasterizer depth bias.

### Phase 1.3 — `ShadowConfig` Presets, Constants & `LightInstance` Cleanup
- **`src/core/Constant.hpp`:**
  - Replace all `VSM_*` constants with clean `SHADOW_*` constants:
    - `SHADOW_MAX_LIGHTS = 256`
    - `SHADOW_MAX_DIR_CASCADES = 4`
    - `SHADOW_MAX_VIEWS_PER_BATCH = 16`
    - `SHADOW_MAX_TOTAL_VIEWS = 1024` (e.g., 256 point lights × ~3–4 visible faces)
    - `SHADOW_MAX_MATRICES = 256` (directional cascades + spotlights; point lights consume 0)
    - `SHADOW_MAX_PIPE_SLOTS = 8`
    - `SHADOW_MAX_MESH_DRAWS_PER_BATCH = 65536`
- **`src/core/RenderSceneConfig.hpp`:**
  - Replace `VsmQualityPreset` / `VsmConfig` with `ShadowQualityPreset` (`Disabled`, `Low`, `Medium`, `High`, `Ultra`) and `ShadowConfig`:
    | Preset | Max Atlas Dim | Format | Max 2D Res (Dir/Spot) | Max Cube Face Res (Point) | Dir Cascades | Default Filter |
    |---|---|---|---|---|---|---|
    | `Disabled` (`LoadingPreset`) | `0` | — | `0` | `0` | `0` | Off |
    | `Low` | `2048` | `D16_UNORM` | `512` | `128` | `3` | 4-tap Vogel PCF |
    | `Medium` | `4096` | `D16_UNORM` | `1024` | `256` | `3` | 8-tap Vogel PCF |
    | `High` (`GameDefault`) | `8192` | `D16_UNORM` | `1024` | `256` | `4` | 16-tap Vogel PCF |
    | `Ultra` | `8192` | `D32_SFLOAT` | `2048` | `512` | `4` | 16-tap Vogel PCF |
  - Include `bool debugOverlay{false};`, `uint32_t debugMode{0};` (`0=off, 1=atlas, 2=cascade tint, 3=light heatmap`).
- **`src/core/instance/LightInstance.hpp` & `src/core/LightPackage.hpp`:**
  - Rename `vsmId` → `shadowIndex`, `setLightVsmId(...)` → `setLightShadowIndex(...)`.

### Phase 1.4 — Implement `ShadowRectPacker` & `ShadowPackage` Skeleton
- **Create `src/core/ShadowRectPacker.hpp`:**
  - Header-only Skyline Bottom-Left 2D rectangle packer modeled directly on `wi::rectpacker::State`:
    - `struct Rect { uint32_t id; int x, y, w, h; bool packed; };`
    - `clear()`, `addRect(uint32_t id, int w, int h)`, `bool pack(int maxDim)`: starts at `256×256` (or `max(nextPow2(minW), 256)`), alternately doubles width and height up to `maxDim × maxDim` until all rects fit or returns `false`.
- **Create `src/core/ShadowPackage.hpp` & `src/core/ShadowPackage.cpp`** (add to `src/core/CMakeLists.txt`):
  - Owns:
    - Single 2D `shadowAtlas` (`Image`, `VK_FORMAT_D16_UNORM` or `VK_FORMAT_D32_SFLOAT` per `ShadowConfig`, allocated at `1×1` dummy when `Disabled` or dynamically grown up to `config.maxAtlasDim` and never shrunk).
    - `shadowCompareSampler` (`VK_FILTER_LINEAR`, `VK_COMPARE_OP_GREATER_OR_EQUAL`, `VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE`).
    - `shadowNearestSampler` (`VK_FILTER_NEAREST`, no compare, for debug overlay).
    - `DualBuffer<ShadowConfigGpu> configBuffer` (UBO: `atlasWidth`, `atlasHeight`, `rcpAtlasWidth`, `rcpAtlasHeight`, `filterMode`, `tapCount`, `enabled`, `debugMode`).
    - `DualBuffer<ShadowLightData> lightDataBuffer` (`SHADOW_MAX_LIGHTS` SSBO).
    - `DualBuffer<glm::mat4> matrixBuffer` (`SHADOW_MAX_MATRICES` SSBO).
    - `DualBuffer<ShadowView> viewBuffer` (`SHADOW_MAX_TOTAL_VIEWS` SSBO).
  - Implements lifecycle methods matching `RenderScene` conventions: `registerOrUpdateLight(...)`, `unregisterLight(...)`, `prepareFrame(...)`, `copy(frameIndex, cmd)`, `execute(frameIndex, cmd)` (initially clears atlas to `0.0f` and transitions to `VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL`), `drawDebugOverlay(...)`.

### Phase 1.5 — Rewire `RenderScene`, 3D Packages & Stub `shadow_sample.glsl`
- **Create `shader/shadow_common.glsl` & `shader/shadow_sample.glsl`:**
  - Define the shared UBO/SSBO structs (`ShadowConfigGpu`, `ShadowLightData`) and `float evaluateShadow(uint shadowIndex, vec3 worldPos, vec3 worldNormal, vec3 lightPos, vec3 lightDir, float viewDepth)` returning `1.0` as a clean stub in Section 1.
- **Update `MeshPackage.hpp`, `SkeletonPackage.hpp`, `MultiMeshPackage.hpp`:**
  - Replace the 5 VSM bindings with the 4 Shadow bindings (`configBuffer`, `lightDataBuffer`, `matrixBuffer`, `shadowAtlas + shadowCompareSampler`).
- **Update all 10 scene fragment shaders** (`mesh_pbr.frag`, `mesh_pbr_atmo.frag`, `mesh_pbr_oit.frag`, `mesh_cliff_triplanar.frag`, `terrain_splat_pbr.frag`, `skeleton_pbr.frag`, `skeleton_pbr_atmo.frag`, `multi_mesh_basic.frag`, `multi_mesh_foliage_compact.frag`, `multi_mesh_pbr_foliage.frag`):
  - Replace `#include "vsm_sample.glsl"` and bindings with `#include "shadow_sample.glsl"` and the 4 new bindings; recompile all 10 `.spv` files.
- **Update `RenderScene.hpp/.cpp`:**
  - Replace `Packages::vsm` with `Packages::shadow` (`ShadowPackage`). Wire `CreateLight`/`DestroyLight`, `prepareFrame`, `copy`, `execute`, and `drawDebugOverlay`.
- **Verification:** Compile all modified shaders and build `lu_core` + an existing basic example (e.g. `lu_example` or `lu_main`) to verify zero broken references and clean rendering.

---

## Section 2: GPU-Driven 16-Viewport Mesh Shadow Pipeline + Directional CSM + Vogel-Disk PCF

**Goal:** Build the complete GPU-driven 16-viewport shadow culling & rasterization pipeline for `MeshPackage` and deliver crisp, swim-free **Directional Light Cascaded Shadow Maps (CSM)** with Reverse-Z, texel snapping, cascade blending, 16-tap Vogel-disk PCF, and an on-screen debug overlay.

### Phase 2.1 — Reverse-Z Directional CSM Math & Texel Snapping (`ShadowPackage.cpp`)
- Implement `buildDirectionalCascades(...)` modeled on WickedEngine's `CreateDirLightShadowCams`:
  - Read camera view/projection, near/far planes, and `Light`'s world direction from `TransformPackage`.
  - Split camera frustum into `N = config.dirCascadeCount` (default 4, e.g. `{ 10.0f, 35.0f, 120.0f, 400.0f }` clamped to `maxShadowDistance`, or practical logarithmic/linear blend).
  - For each cascade `c`:
    1. Compute the 8 world-space frustum slice corners and their bounding sphere `(center, radius)` (round `radius` up to `0.25m` increments so rotation never changes texel size).
    2. Build a stable light-space basis (`lookAt` using LuEngine's left-handed GLM convention) and snap `center` in light-space X/Y to exact texel increments: `texelSize = (2.0f * radius) / cascadeRes`.
    3. Build a **Reverse-Z orthographic matrix** (`nearDepth = 1.0`, `farDepth = 0.0`, tight Z-range around `radius * 4.0f` for `D16_UNORM` precision) and push to `matrixBuffer`.
    4. Extract 6 inward-facing world-space frustum planes (extending the near-side culling plane backward to catch tall casters outside the camera slice, relying on `depthClamp = VK_TRUE`).
  - Pack a `cascadeRes * N × cascadeRes` horizontal strip into `ShadowRectPacker` (with `iterative_scaling` halving fallback if needed). Grow `shadowAtlas` if `packer.width/height` exceeds current atlas dimensions.
  - Populate `ShadowLightData` (`atlasMulAdd` for cascade 0, `matrixOffset`, `cascadeCount = N`) and emit `N` `ShadowView` entries into the batch list.

### Phase 2.2 — GPU-Driven 16-Viewport Mesh Shadow Culling (`shader/shadow_cull_mesh.comp`)
- Add per-batch GPU buffers in `ShadowPackage`:
  - `BufferGpu<ShadowMeshDrawItem> meshVisibleItems` (`struct { uint meshId; uint viewportIndex; }`, sized to `SHADOW_MAX_MESH_DRAWS_PER_BATCH`).
  - `BufferGpu<VkDrawIndexedIndirectCommand> meshIndirectDraws` + `BufferGpu<uint32_t> meshDrawCount` (1 uint per batch or per pipeline slot).
  - *(Note: To support multiple batches in a single command buffer without overwriting each other's indirect buffers, partition `meshVisibleItems` and `meshIndirectDraws` into `SHADOW_MAX_BATCHES` slices—e.g. up to 64 batches—or use a single global atomic append buffer indexed by `batchOffset`!)*
- Write **`shader/shadow_cull_mesh.comp`**:
  - Inputs: `ShadowView[]` (for the active batch, `viewStart..viewStart+viewCount`), `Core::Mesh[]`, `Core::Transform[]`, `GeometryInfo[]`, `LodConfigGpu`, push constants `{ uint batchIndex, uint viewStart, uint viewCount, uint meshCount, uint itemBaseOffset, uint itemCapacity }`.
  - Each thread checks one `Core::Mesh`:
    1. Skip if `(mesh.flags & MESH_FLAG_CAST_SHADOW) == 0` or mesh is inactive.
    2. Compute world bounding sphere `(center, radius)` from `Transform` + `GeometryInfo`.
    3. Loop `v = 0 .. viewCount - 1`:
       - Test bounding sphere against `ShadowView[viewStart + v].frustumPlanes[0..5]`.
       - If visible, atomically append `(meshId, v)` into `meshVisibleItems` and emit a `VkDrawIndexedIndirectCommand` (selecting LOD 0 for now; Shadow LOD added in Section 5) with `firstInstance = slotIndex` so the vertex shader reads `meshVisibleItems[gl_InstanceIndex]`.

### Phase 2.3 — Multi-Viewport Shadow Vertex Shader & Single-Pass Atlas Rasterization
- Write **`shader/shadow_mesh.vert`**:
  - `#extension GL_ARB_shader_viewport_layer_array : enable`
  - Reads `ShadowMeshDrawItem item = meshVisibleItems[gl_InstanceIndex];`
  - Fetches `Core::Mesh`, `Transform` (world * local), and `ShadowView view = views[pc.viewStart + item.viewportIndex];`
  - Outputs `gl_Position = view.viewProj * worldPos;` and `gl_ViewportIndex = int(item.viewportIndex);`.
- In `ShadowPackage`:
  - Create depth-only `GraphicsPipeline` (`depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL`, `depthWriteEnable = VK_TRUE`, `depthClampEnable = VK_TRUE`, `depthBiasEnable = VK_TRUE`, `depthBiasConstantFactor = -1.0f`, `depthBiasSlopeFactor = -4.0f` for `D16_UNORM` or `-10.0f / -3.4f` for `D32_SFLOAT`, `dynamicViewportCount = true`, `cullMode = VK_CULL_MODE_BACK_BIT`).
  - In `ShadowPackage::execute(frameIndex, cmd)`:
    1. Run `shadow_cull_mesh.comp` for all batches (1 dispatch per batch or 1 unified dispatch) -> compute-to-indirect/vertex barrier.
    2. Transition `shadowAtlas` to `VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL`.
    3. Begin **one single `vkCmdBeginRendering`** clearing `shadowAtlas` to `0.0f` (Reverse-Z far).
    4. For each batch `b` (`viewCount <= 16`):
       - Build `VkViewport[viewCount]` and `VkRect2D[viewCount]` from `batch.views[0..viewCount-1].viewportRect`.
       - Call `vkCmdSetViewportWithCount(cmd, viewCount, viewports)` and `vkCmdSetScissorWithCount(cmd, viewCount, scissors)`.
       - Bind shadow mesh pipeline, vertex/index buffers from `meshGeometry`, push `viewStart`, and call `vkCmdDrawIndexedIndirectCount(...)`.
    5. End rendering and transition `shadowAtlas` to `VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL`.

### Phase 2.4 — Directional CSM Sampling, Vogel-Disk PCF & Debug Overlay
- Implement **`shader/shadow_sample.glsl`**:
  - Port WickedEngine's 16-tap Vogel disk (`vogel_points[16]`) + interleaved gradient noise rotation (`ign(gl_FragCoord.xy)`) + configurable 4/8/16-tap count from `ShadowConfigGpu`.
  - For Directional lights (`lightType == 2u`):
    - Apply subtle normal-offset bias scaled by texel size (`worldPos + worldNormal * normalBias`).
    - Select tightest cascade `c` whose projected UV lies within `[0, 1]` and depth in `[0, 1]`.
    - Compute atlas UV: `uv = clamp(projUV, borderInset, 1.0 - borderInset) * atlasMulAdd.xy + atlasMulAdd.zw + vec2(c * atlasMulAdd.x, 0.0)`.
    - Sample `shadowAtlas` via `texture(shadowAtlas, vec3(tapUV, refDepth))` (hardware 2×2 bilinear comparison).
    - Linearly blend the outer 10% border of cascade `c` with cascade `c + 1` to hide cascade seams.
- Implement **`shader/shadow_debug_overlay.vert/.frag`** and `ShadowPackage::drawDebugOverlay(...)`:
  - Renders a bottom-right picture-in-picture preview of `shadowAtlas` (linearized depth) when `debugMode == 1`, or tints cascades in `mesh_pbr.frag` when `debugMode == 2`.

### Phase 2.5 — Visual Example 1: `lu_shadow2_sec2_directional`
- Create **`examples/main_shadow2_sec2_directional.cpp`** and register `lu_shadow2_sec2_directional` in `examples/CMakeLists.txt`:
  - Large ground plane (`Component::Static`), pillars, arches, stairs, and orbiting/bouncing dynamic cubes/spheres spanning 0 m to 250 m from the camera.
  - One Directional sun light (`castShadows = true`) with smooth day/night orbit (toggleable).
  - Interactive keybinds: `[Space]` pause/resume sun orbit, `[1]`/`[2]`/`[3]` switch 4/8/16-tap Vogel PCF, `[D]` cycle debug overlay (`Off` → `Atlas PiP` → `Cascade Tint`), `[F]` flying camera.
  - **Acceptance Check:** Zero shadow swimming when moving/rotating the camera, smooth cascade transitions across 10m–250m, crisp contact shadows with no peter-panning or severe shadow acne.

---

## Section 3: Spot Light Shadows (Perspective Views, Camera-Frustum Culling & Distance-Scaled Packing)

**Goal:** Extend `ShadowPackage`, `shadow_sample.glsl`, and the 16-viewport batcher to support arbitrary numbers of shadow-casting **Spot Lights** with automatic distance-based resolution scaling and main-camera frustum culling.

### Phase 3.1 — Spot Light Perspective Projection & Camera-Frustum Culling (`ShadowPackage.cpp`)
- Implement `buildSpotLightShadow(...)` modeled on WickedEngine's `CreateSpotLightShadowCam`:
  - Extract world position and forward direction from `TransformPackage`.
  - Build perspective Reverse-Z projection: `fovY = outerCutoff * 2.0f`, `aspect = 1.0f`, `zNear = 0.1f`, `zFar = light.radius`.
  - Extract 6 world-space frustum planes for the spotlight cone.
  - **Main-camera frustum cull:** Test the spotlight's bounding sphere (and frustum) against the main camera's 6 frustum planes. If completely outside the camera frustum, skip packing and rendering (`flags = 0`)!
  - **Distance-scaled resolution:**
    ```cpp
    float dist = glm::distance(cameraPos, lightPos);
    float scale = std::min(1.0f, light.radius / std::max(0.001f, dist)) * iterativeScaling;
    int res = static_cast<int>(config.maxShadowRes2D * scale);
    res = std::max(0, (res / 16) * 16); // align to 16px blocks
    if (res < 16) continue; // too small to matter
    ```
  - Pack `res × res` rect into `ShadowRectPacker`, store `viewProj` in `matrixBuffer`, and enqueue 1 `ShadowView` into the shared 16-viewport batch list (packed alongside directional cascades!).

### Phase 3.2 — Spot Light GPU Culling Refinement (`shader/shadow_cull_mesh.comp`)
- Add a fast **light bounding-sphere early-out** before the 6-plane frustum test for local lights (`view.lightPosAndRange.w > 0.0`):
  - If `distance(meshCenter, view.lightPosAndRange.xyz) > meshRadius + view.lightPosAndRange.w`, immediately skip the 6 dot products!
- Verify `ShadowMatrix` capacity (`SHADOW_MAX_MATRICES = 256`) safely guards against overflow if a scene has >250 spotlights.

### Phase 3.3 — Spot Light Shadow Sampling (`shader/shadow_sample.glsl`)
- Add the `lightType == 1u` (Spot) branch in `evaluateShadow(...)`:
  - Transform `worldPos + worldNormal * normalBias` by `shadowMatrices[sd.matrixOffset]`.
  - Perspective divide (`ndc = clip.xyz / clip.w`), map XY to `[0, 1]` UV, clamp to `borderInset` (`0.75 * rcpAtlasRes`), scale/offset by `sd.atlasMulAdd`.
  - Sample using the same rotated Vogel-disk PCF helper with `spread = rcpAtlasRes * (sd.biasParams.z * 8.0 + 2.0)`.
  - Smoothly fade shadow contribution to `1.0` near `sd.biasParams.w` (`maxShadowDistance`) so popping never occurs when a distant spotlight drops below `16×16` pixels.

### Phase 3.4 — Visual Example 2: `lu_shadow2_sec3_spotlights`
- Create **`examples/main_shadow2_sec3_spotlights.cpp`** and register `lu_shadow2_sec3_spotlights` in `examples/CMakeLists.txt`:
  - Atmospheric hall/courtyard with a dim moonlight directional shadow caster + 12 colored spotlights (some fixed architectural downlights, some sweeping searchlights with varying cone angles `15°`–`60°` and ranges `10m`–`50m`).
  - Dynamic moving obstacles walking through the cones.
  - Keybinds: `[D]` toggle Shadow Atlas PiP (watch spotlight rects dynamically grow/shrink as you fly closer/farther!), `[Space]` pause/resume sweeping lights, `[1]`–`[3]` PCF tap count.
  - **Acceptance Check:** Spotlights cleanly share the same single render pass and atlas with directional cascades; atlas rects dynamically resize with camera distance; off-screen spotlights disappear from the atlas immediately.

---

## Section 4: Point Light Shadows (6×1 Strip Atlas, Analytic Cubemap Depth & Per-Face Culling)

**Goal:** Implement WickedEngine's signature **Point Light shadow mapping**: 6×1 horizontal strip packing, **zero matrix-array usage**, **analytic Reverse-Z cubemap depth**, and **per-face main-camera frustum culling**—scaling smoothly up to 256 shadow-casting point lights.

### Phase 4.1 — 6-Face Cubemap Views & Per-Face Camera-Frustum Culling (`ShadowPackage.cpp`)
- Implement `buildPointLightShadow(...)` modeled on WickedEngine's `CreateCubemapCameras` + `DrawShadowmaps`:
  - First, sphere-cull the entire point light (`center = lightPos, radius = light.radius`) against the main camera's frustum. Skip if outside.
  - Compute distance-scaled face resolution:
    ```cpp
    float dist = glm::distance(cameraPos, lightPos);
    float scale = std::min(1.0f, light.radius / std::max(0.001f, dist)) * iterativeScaling;
    int faceRes = static_cast<int>(config.maxShadowResCube * scale);
    faceRes = (faceRes / 16) * 16;
    if (faceRes < 16) continue;
    ```
  - Build the 6 standard 90° FOV cubemap face view-projections (`+X, -X, +Y, -Y, +Z, -Z`, `zNear = 0.1f`, `zFar = light.radius`, Reverse-Z) using LuEngine's exact left-handed coordinate convention so `cubemapToUV()` in GLSL matches 1:1 with zero handedness/flip bugs.
  - **Per-face camera-frustum culling:** For each face `f ∈ [0..5]`, test the face's 6-plane frustum (or its tight AABB/bounding sphere) against the main camera frustum. Set bit `f` in `visibleFaceMask` only for faces that intersect the camera view!
  - If `visibleFaceMask == 0`, skip the light completely.
  - Pack a `faceRes * 6 × faceRes` rect into `ShadowRectPacker` (then divide stored `atlasMulAdd.x` by `6` so `atlasMulAdd` describes face 0, and face `f` sits at `x + f * faceRes`).
  - Compute analytic Reverse-Z depth remap constants (matching WickedEngine `wiRenderer.cpp:5020-5029`):
    ```cpp
    // Reverse-Z perspective: z_ndc = (zNear * zFar) / (zFar - zNear) / linearZ - zNear / (zFar - zNear)
    // Wait: exact formula for Reverse-Z [1 at zNear, 0 at zFar]:
    //   z_ndc = (zFar * zNear) / ((zFar - zNear) * linearZ) - zNear / (zFar - zNear)
    // Store remapA = (zFar * zNear) / (zFar - zNear), remapB = -zNear / (zFar - zNear)
    // Shader computes: refDepth = remapA / (maxAxisDist * 0.989) + remapB
    ```
  - Enqueue **only the visible faces** (`(visibleFaceMask >> f) & 1`) as `ShadowView`s into the 16-viewport batcher! (Notice: point lights consume **0** slots in `matrixBuffer`!)

### Phase 4.2 — Analytic Cubemap Sampling (`shader/shadow_sample.glsl`)
- Port WickedEngine's `cubemap_to_uv(vec3 dir)` (`globals.hlsli:1604-1631`) into `shader/shadow_sample.glsl`:
  - Returns `vec3(u, v, faceIndex)` for `dir = worldPos - lightPos` (exact axis sign conventions matched to Phase 4.1's 6 face matrices!).
  - Compute `float majorAxis = max(abs(L.x), max(abs(L.y), abs(L.z)));`
  - Apply analytic Reverse-Z depth + multiplicative bias: `float refDepth = sd.cubeDepthRemap.x / max(0.001, majorAxis * 0.989) + sd.cubeDepthRemap.y;`
  - Check `((sd.flags >> (8u + uint(uvFace.z))) & 1u) != 0u` — if a face was frustum-culled (e.g. edge pixel), return `1.0` cleanly instead of reading garbage.
  - Map `uv` into the face's atlas sub-rect: `faceOrigin = sd.atlasMulAdd.zw + vec2(uvFace.z * sd.atlasMulAdd.x, 0.0)`, clamp Vogel-disk taps strictly inside `[faceOrigin + inset, faceOrigin + sd.atlasMulAdd.xy - inset]` so taps never bleed into neighboring cubemap faces!

### Phase 4.3 — Multi-Batch Scaling & Capacity Safety for 256 Point Lights
- Verify `ShadowPackage` supports up to `SHADOW_MAX_BATCHES = 64` (64 × 16 = 1024 views) cleanly in a single frame:
  - Use a single flat `ShadowView views[SHADOW_MAX_TOTAL_VIEWS]` SSBO and a single `shadow_cull_mesh.comp` dispatch per batch (or 1 unified dispatch over all batches using `gl_WorkGroupID.y = batchIndex`, eliminating 64 separate compute-to-compute barriers!).
  - Ensure `iterativeScaling` halves gracefully (`1.0 → 0.5 → 0.25 → 0.125 → 0.0625`) if 256 point lights exceed `8192×8192` so packing **never fails or crashes**.
  - Increase `MAX_LIGHTS_PER_TILE` if needed or ensure `light_cull.comp` handles 256 active point lights cleanly without overflow.

### Phase 4.4 — Visual Example 3: `lu_shadow2_sec4_pointlights`
- Create **`examples/main_shadow2_sec4_pointlights.cpp`** and register `lu_shadow2_sec4_pointlights` in `examples/CMakeLists.txt`:
  - Multi-aisle colonnade / dungeon grid (rows of pillars, archways, crates, floating rotating cubes) designed to stress omnidirectional shadows.
  - Interactive light-count presets: `[1]` = 1 hero point light (verify all 6 cubemap faces seamlessly with zero seam artifacts), `[2]` = 16 point lights, `[3]` = 64 point lights, `[4]` = **256 shadow-casting point lights**.
  - `[D]` toggle Shadow Atlas PiP (clearly shows the 6×1 horizontal strips packing dynamically), `[Space]` toggle light bobbing/orbiting, plus window title / console FPS & active-shadow-view counter.
  - **Acceptance Check:** All 6 cubemap faces align seamlessly across corners/edges (no flipped axes or seams), 64 and 256 point lights pack cleanly into the atlas without crashing, and per-face culling visibly drops active views below `6 × N`.

---

## Section 5: Full Geometry & Transparency Coverage (`Skeleton`, `MultiMesh`, Alpha-Test, Shadow LOD & WBOIT/Volumetric)

**Goal:** Bring every LuEngine renderable type into the unified 16-viewport shadow atlas (`SkeletonPackage`, `MultiMeshPackage`, custom wind/foliage shaders, alpha-tested cutouts, Shadow LODs) and enable shadow receiving on transparents and volumetrics.

### Phase 5.1 — Skinned Character Shadows (`SkeletonPackage` + `shadow_cull_skeleton.comp`)
- Write **`shader/shadow_cull_skeleton.comp`** and **`shader/shadow_skeleton.vert`**:
  - Culls `Core::SkeletonMesh` instances against each batch's `ShadowView`s (using padded world bounding sphere to account for skeletal animation).
  - `shadow_skeleton.vert` applies the skinning bone matrices from `SkeletonPackage`'s pose buffer, transforms by `view.viewProj`, and outputs `gl_ViewportIndex`.
- Bind `SkeletonPackage` buffers into `ShadowPackage` (same pattern as `MeshPackage`) and invoke `vkCmdDrawIndexedIndirectCount` inside the same single shadow render pass.

### Phase 5.2 — Instanced & Foliage Shadows (`MultiMeshPackage` + `shadow_cull_multimesh.comp`)
- Write **`shader/shadow_cull_multimesh.comp`** (handling both `Full256` and `Compact` instance formats) and standard + foliage shadow vertex shaders:
  - `shader/shadow_multimesh.vert`
  - `shader/shadow_multimesh_foliage_compact.vert` (matches `GrassModule` wind sway)
  - `shader/shadow_multimesh_tree_wind.vert` (matches tree wind sway)
- Wire custom `GraphicsPipelineConfig::shadowVertexShader` / `shadowCullMode` registration in `RenderScene.cpp` (`SHADOW_MAX_PIPE_SLOTS = 8`) and re-enable `.shadowVertexShader = "shader/shadow_multimesh_foliage_compact.vert.spv"` in `src/module/GrassModule.hpp`.

### Phase 5.3 — Alpha-Tested Cutout Shadows & Two-Sided Foliage
- Add an **alpha-tested shadow pipeline** variant (`shadow_mesh_alphatest.vert/.frag` and `shadow_multimesh_alphatest.vert/.frag`):
  - Passes `uv` and `albedoTexId` (bindless `textureArray[nonuniformEXT(texId)]`) to a minimal fragment shader that performs `if (alpha < 0.5) discard;`.
  - Uses `VK_CULL_MODE_NONE` for two-sided foliage (`MESH_FLAG_TWO_SIDED_SHADOW`).
  - Routes `MESH_FLAG_ALPHA_TESTED` meshes into the alpha-test indirect draw buffer in `shadow_cull_mesh.comp` / `shadow_cull_multimesh.comp`, keeping opaque meshes on the ultra-fast depth-only (no fragment shader) path.

### Phase 5.4 — Shadow LOD Selection & WBOIT / Volumetric Shadow Receiving
- **Shadow LOD Selection:** Inside `shadow_cull_mesh.comp`, `shadow_cull_skeleton.comp`, and `shadow_cull_multimesh.comp`, compute projected texel size in the shadow view (`viewportRect.z`) and select `GeometryInfo::lods[0..3]` using `LodConfigGpu::shadowTexelErrorThreshold` + per-light `lodBias` (automatically using cheaper LOD2/LOD3 meshes for distant cascades and small point-light faces!).
- **WBOIT & Volumetrics:**
  - Verify `shader/mesh_pbr_oit.frag` uses a fast 1-tap or 4-tap shadow lookup so transparent glass/water receives shadows cheaply.
  - Expose optional 1-tap directional/local shadow sampling in `shader/volumetric_*.frag` if applicable for lit smoke/god-rays.

### Phase 5.5 — Visual Example 4: `lu_shadow2_sec5_full_scene`
- Create **`examples/main_shadow2_sec5_full_scene.cpp`** and register `lu_shadow2_sec5_full_scene` in `examples/CMakeLists.txt`:
  - Combined showcase: terrain/ground, static architecture, animated `Skeleton` character(s), instanced `MultiMesh` swaying trees/foliage with alpha-tested leaf cutouts, WBOIT transparent panes, directional sun + spotlights + point lights.
  - Keybinds: `[L]` toggle Shadow LODs on/off (compare triangle throughput), `[D]` toggle Atlas PiP, `[Space]` pause animations.
  - **Acceptance Check:** Animated characters cast accurate moving shadows, foliage casts crisp alpha-cutout leaf shadows that sway in sync with the visible leaves, and Shadow LODs visibly reduce cost without shadow popping.

---

## Section 6: 256-Point-Light Performance Upgrade Pack (2.5D Tiled Culling, GPU Light Occlusion, Static-Light Caching & Adaptive PCF)

**Goal:** Eliminate the remaining bottlenecks that limit WickedEngine at 256 simultaneously visible shadow-casting point lights, turning LuEngine's shadow system into a genuine high-FPS 256-point-light renderer.

### Phase 6.1 — Upgrade `shader/light_cull.comp` to Harada 2.5D Depth-Bitmask Tiled Culling
- In **`shader/light_cull.comp`**:
  - After computing `tileMinDepth` and `tileMaxDepth` in view space for each 16×16 tile, divide `[tileMinDepth, tileMaxDepth]` into 32 depth slices and atomically build a `uint tileDepthMask` from all opaque pixels in the tile (exact technique from WickedEngine `lightCullingCS.hlsl:329-354`).
  - For each Point/Spot light overlapping the tile frustum, compute its view-space `[lightMinZ, lightMaxZ]` bitmask `lightDepthMask` and reject the light immediately if `(tileDepthMask & lightDepthMask) == 0u`!
  - Result: Foreground pillars/characters no longer pull background point lights into their tile's shadow-sampling loop, dramatically cutting per-pixel shadow texture fetches in dense 256-light scenes.

### Phase 6.2 — Zero-Stall GPU Shadow-Light Occlusion Bitmask (`light_cull.comp` → `ShadowPackage`)
- Replace WickedEngine's separate hardware occlusion queries with a zero-extra-pass GPU visibility feedback loop from `light_cull.comp`:
  - Allocate a tiny per-frame-in-flight **32-byte host-visible buffer** (`uint32_t visibleShadowLightMask[8]` = 256 bits, cleared to `0` before `lights.cull()`).
  - In `shader/light_cull.comp`, whenever a shadow-casting local light (`shadowIndex < SHADOW_MAX_LIGHTS`) survives at least one 16×16 tile's frustum + 2.5D depth-mask test, emit `atomicOr(visibleShadowLightMask[shadowIndex >> 5u], 1u << (shadowIndex & 31u))`.
  - In `ShadowPackage::prepareFrame(frameIndex)`, read the **previous completed frame's** 32-byte bitmask (zero GPU stall, normal `MAX_FRAMES_IN_FLIGHT` ring):
    - If a local light's bit is `0` (completely occluded behind walls/terrain across all screen tiles) AND the light was not newly created/moved in the last 2 frames (grace window to prevent pop-in), skip packing and rendering its shadow map completely!
    - Directional lights always bypass occlusion culling.

### Phase 6.3 — Static-Light Atlas Caching & Dirty-Region Invalidation
- This is the single biggest win over WickedEngine's uncached re-render-every-frame approach:
  - Partition `shadowAtlas` (or assign persistent cached slots in `ShadowPackage`) for lights with `Component::ShadowSettings::staticCacheEnabled == true`:
    - Maintain a per-light `cachedValid` state + last transform/radius/cutoff hash + cached `atlasRect`.
    - Each frame on CPU (fast bounding-sphere check, O(activeDynamicEntities × cachedStaticLights) or grid-accelerated):
      - A cached static light is **clean (skip rasterization!)** if: (a) its transform/params did not change, (b) its packed atlas rect did not move/resize, (c) no static mesh mutation overlapped its sphere, and (d) no dynamic `Mesh` / `Skeleton` / dynamic `MultiMesh` bounding sphere overlaps its light sphere.
      - Only **dirty** lights and **dynamic** lights clear their individual atlas sub-rects (via a tiny fullscreen-quad-per-dirty-rect clear pass or `vkCmdClearAttachments` with `VkClearRect`s inside the single render pass instead of `LOAD_OP_CLEAR` on the whole atlas!) and re-rasterize.
  - Add a **per-frame shadow budget** option in `ShadowConfig` (`maxShadowViewsPerFrame`, default `0` = unlimited, e.g. `128` for ultra-dense scenes) that prioritizes closest/dynamic lights first and round-robins distant dirty lights across frames.

### Phase 6.4 — Pack Only Visible Point-Light Faces (Atlas Space Multiplier)
- Upgrade `ShadowPackage` point-light packing from a fixed `6*res × res` strip (which wastes 30–65% of atlas area on frustum-culled faces!) to **compact per-face packing** or **2×3 / visible-face-only packing** (storing compact 6-face atlas offsets in a small `ShadowFaceRect[]` SSBO indexed by `shadowIndex * 6 + faceIndex`):
  - At 256 visible point lights averaging ~3 visible faces each, this **doubles effective texel area per face** inside the same `8192×8192` atlas!

### Phase 6.5 — Adaptive Distance-Based PCF Tap Scaling & Performance Telemetry
- In **`shader/shadow_sample.glsl`**:
  - Scale Vogel-disk tap count dynamically by receiver distance and light screen-space importance (e.g. 16 taps within 15 m, 8 taps at 15–45 m, 4 taps beyond 45 m, 1 tap for tiny distant lights), eliminating 50–75% of shadow texture bandwidth with virtually zero visual difference.
- Add lightweight CPU/GPU telemetry counters in `ShadowPackage` (`activeShadowLights`, `occludedLightsSkipped`, `renderedViewsThisFrame`, `cachedViewsSkipped`, `atlasUtilizationPct`, `iterativeScaleFactor`) accessible via `RenderScene` / `ShadowPackage::getStats()` for HUD/title display.

### Phase 6.6 — Visual Example 5: `lu_shadow2_sec6_256_benchmark`
- Create **`examples/main_shadow2_sec6_256_benchmark.cpp`** and register `lu_shadow2_sec6_256_benchmark` in `examples/CMakeLists.txt`:
  - Large multi-level architectural arena with occluding walls/rooms and 256 shadow-casting point lights (mix of static torches/lamps + dynamic moving lights) + 1 directional moonlight + moving dynamic/skinned actors.
  - Interactive live toggles to measure every optimization directly:
    - `[C]` Toggle Static-Light Atlas Caching (`ON` vs `OFF`)
    - `[T]` Toggle 2.5D Depth-Bitmask Tiled Culling (`ON` vs `OFF`)
    - `[O]` Toggle GPU Light Occlusion Bitmask (`ON` vs `OFF`)
    - `[Q]` Cycle PCF Mode (`Adaptive 16→4` / `Fixed 16` / `Fixed 8` / `Fixed 4` / `1-tap`)
    - `[B]` Toggle View Budget (`Unlimited` vs `128 views/frame`)
    - `[D]` Toggle Atlas PiP + print live stats (`FPS`, `Frame ms`, `Occluded`, `Rendered Views`, `Cached Skipped`, `Atlas %`, `Scale`) in the window title every 0.5 s.
  - **Acceptance Check:** Smooth, high-FPS performance with 256 simultaneously active shadow-casting point lights, visibly measurable speedup when toggling `[C]`, `[T]`, and `[O]`, and crisp visual fidelity with zero atlas overflow or flickering.
