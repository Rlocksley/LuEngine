# LuEngine Tier 1 LOD Strategy & Implementation Roadmap

This document is the architectural and implementation blueprint for integrating a **AAA-grade, GPU-driven Tier 1 Level-of-Detail (LOD)** system into **LuEngine**, aligned with its existing Vulkan 1.3 GPU-driven Forward+ renderer (`src/core/GeometryPackage.hpp`, `src/core/MeshPackage.hpp`, `src/core/SkeletonPackage.hpp`, `src/core/MultiMeshPackage.hpp`, `src/core/VirtualShadowPackage.hpp`, `src/core/RenderScene.cpp`) and Flecs ECS / `WorldRenderBridge` (`EcsRequest`, `Assets::register*`, `RenderSceneConfig`).

The strategy targets **typical game assets (1k–80k triangles per mesh)** across all three 3D rendering domains (`MeshPackage`, `SkeletonPackage`, `MultiMeshPackage`) plus independent **Virtual Shadow Map (VSM) Shadow LODs**, while explicitly reserving struct layouts, flags, and pipeline hooks for a zero-breakage future upgrade to **Tier 1+** (`LODStrategy2.md`: Main-Camera Hi-Z Occlusion Culling, `.lulod` disk caching, manual artist LOD overrides, and impostors).

The roadmap is structured into **7 incremental Phases** (with Sub-Phases `x.1`–`x.k`), including dedicated **visual verification examples** at each major milestone:

1. **Phase 1**: `meshoptimizer` (`../vcpkg`) integration, `LodConfig`, off-render-thread `LodBuilder`, and `EcsRequest` payload extension.
2. **Phase 2**: Multi-LOD `GeometryPackage<Vertex>` GPU layout (single `GeometryInfoId`, shared vertex buffer, contiguous index slices) and shared `shader/lod_common.glsl`.
3. **Phase 3**: `MeshPackage` GPU-driven Screen-Space Error (SSE) LOD selection, hysteresis, debug color visualization, and **Visual Example 1**.
4. **Phase 4**: `SkeletonPackage` skinned-mesh LOD generation (`meshopt_simplifyWithAttributes`) & GPU selection, and **Visual Example 2**.
5. **Phase 5**: `MultiMeshPackage` chunk-level GPU LOD selection (one LOD per `MultiMesh` chunk, coexisting with foliage density thinning) and **Visual Example 3**.
6. **Phase 6**: `VirtualShadowPackage` (VSM) independent texel-size-driven Shadow LODs across static/dynamic meshes, skeletons, and MultiMeshes, and **Visual Example 4**.
7. **Phase 7 (Optional / Toggleable)**: Screen-Door Dithered Cross-Fade transitions with an A/B cost-vs-quality benchmark (**Visual Example 5**).

---

## 1. LuEngine Codebase Audit & Integration Points

Inspecting LuEngine's renderer shows that the engine is already structured around GPU-driven indirect drawing, making Tier 1 LOD a natural, low-overhead extension:

| Existing System | File(s) | How Tier 1 LOD Leverages or Extends It |
| :--- | :--- | :--- |
| **Geometry Storage** | `src/core/GeometryPackage.hpp` | Owns global `BufferRanges<Vertex>`, `BufferRanges<uint32_t>`, and `BufferGpuIndexed<GeometryInfo>`. Upgrading `GeometryInfo` in-place to hold up to `MAX_LOD_LEVELS = 4` slices preserves a **single `GeometryInfoId`** across all ECS/GPU structs. |
| **Camera Uniforms** | `shader/mesh_cull.comp`, `src/core/CameraData.hpp` | `CameraBuffer` already provides `projection` (`projection[1][1] = cot(fovY/2)`), `screenSize`, `camPos`, `nearClip`, and `deltaTime`—everything required for resolution- and FOV-independent Screen-Space Error (SSE) LOD selection. |
| **Mesh & Skeleton Culling** | `shader/mesh_cull.comp`, `shader/skeleton_cull.comp` | Already build `VkDrawIndexedIndirectCommand` fresh every frame on the GPU from `meshInfos[mesh.meshInfoId]` and emit into both depth prepass and color indirect buffers. |
| **MultiMesh Culling** | `shader/multi_mesh_cull.comp`, `src/core/MultiMeshPackage.hpp` | Currently patches `drawBuffers[pipelineId].commands[id].instanceCount` in-place. Binding `meshGeometry.getGeometryInfoBuffer()` lets it also write the selected LOD's `indexCount`, `firstIndex`, and `vertexOffset` for the chunk. |
| **Virtual Shadow Maps** | `shader/vsm_common.glsl`, `shader/vsm_cull_*.comp` | `VsmProjectionData` **already stores `shadowParams.w = texelWorldSize`**! VSM shadow culling can select LODs directly against shadow texel size with zero changes to `VsmProjectionData` and zero disruption to static VSM page caching. |
| **Resource Registration** | `src/core/ResourceHelpers.hpp`, `src/core/Channel.hpp`, `src/core/ModelLoader.hpp` | `Assets::registerMeshGeometry` and `Assets::registerSkeletonGeometry` run on the ECS/loading thread before sending `EcsRequest` over `Channel`. Running `meshoptimizer` here keeps the active render thread completely stall-free. |
| **Dual RenderScenes** | `src/core/RenderSceneConfig.hpp`, `src/core/Renderer.hpp` | Putting `LodConfig` in `RenderSceneConfig` lets `LoadingPreset()` disable LOD generation/overhead while `GameDefault()` configures quality presets cleanly. |

---

## 2. Core Architectural Decisions

### 2.1 Single `GeometryInfoId` & Shared-Vertex Contiguous Index Layout

Rather than storing multiple `GeometryInfoId` handles inside `Core::Mesh`, `Core::SkeletonMesh`, and `Core::MultiMesh`, **every registered 3D geometry keeps a single `GeometryInfoId`**:

```cpp
// src/core/Constant.hpp
constexpr uint32_t MAX_LOD_LEVELS = 4; // LOD0 (original) + up to 3 simplified levels

// src/core/GeometryPackage.hpp (96 bytes, 16-byte aligned, matches std430 in lod_common.glsl)
struct GeometryLodSlice {
    uint32_t indexCount{0};
    uint32_t firstIndex{0};
    int32_t  vertexOffset{0};
    float    error{0.0f};      // Object-space geometric error (LOD0 = 0.0f; monotonic increasing)
};

struct GeometryInfo {
    glm::vec4 boundingSphere{0.0f};                    // xyz = local center, w = radius
    uint32_t  lodCount{1};                             // 1..MAX_LOD_LEVELS
    uint32_t  vertexCount{0};                          // Total vertices in shared vertex range
    uint32_t  flags{0};                                // Reserved for Tier 1+ (e.g., HAS_IMPOSTOR, LOCKED_LOD0)
    uint32_t  _pad0{0};                                // Reserved for Tier 1+ (e.g., clusterOffset / meshletCount)
    GeometryLodSlice lods[MAX_LOD_LEVELS]{};           // 4 * 16 B = 64 B
};
static_assert(sizeof(GeometryLodSlice) == 16);
static_assert(sizeof(GeometryInfo) == 96);
```

**Why this layout is optimal for LuEngine:**
- **Zero ECS / Instance Bloat**: `Core::Mesh` (112 B), `Core::SkeletonMesh`, and `Core::MultiMesh` (64 B) keep their single `uint32_t meshInfoId` untouched.
- **Shared Vertex Buffer (`vertexOffset` identical across LOD0–3)**: `meshopt_simplify` generates reduced index buffers that reference the exact same vertex buffer. This saves 30–50% VRAM compared to duplicating vertices per LOD.
- **Single Contiguous Index Allocation**: `GeometryPackage::addGeometry` concatenates `[LOD0 indices | LOD1 indices | LOD2 indices | LOD3 indices]` into **one** `BufferRanges<uint32_t>::Range`. Each `lods[i].firstIndex` is simply `baseIndexOffset + lodRelativeOffset[i]`. On `removeGeometry()`, only **one** vertex range and **one** index range are freed—zero extra fragmentation or bookkeeping.
- **2D Geometry Unaffected**: `GeometryPackage<Vertex::Vertex2D>` still works with `lodCount = 1` (`lods[0]` holds the full 2D geometry, `error = 0.0f`).

---

### 2.2 Screen-Space Projected Error (SSE) Selection Formula

Raw camera distance fails when FOV changes, resolution changes, or when comparing a 0.3 m goblet to a 30 m tower. Instead, `meshopt_simplify` returns a normalized simplification error `resultError` (relative to the mesh's bounding-box extent), which `LodBuilder` scales into **object-space geometric error**:

```cpp
float objectSpaceError = resultError * meshopt_simplifyScale(positions, vertexCount, stride);
```

At runtime in `shader/lod_common.glsl`, the compute cull shader projects `objectSpaceError` into **screen-space pixels**:

```glsl
float computePixelError(float objectError, float worldScale, float distToSurface, float projY, float screenHeight) {
    // projY = abs(camera.projection[1][1]) = cot(fovY / 2)
    float safeDist = max(distToSurface, camera.nearClip);
    return (objectError * worldScale * projY * screenHeight) / (2.0 * safeDist);
}
```

Selection walks from the coarsest LOD (`lodCount - 1`) down to `0` (or `0` up to `lodCount - 1`) and picks the **coarsest LOD** whose `pixelError <= lodConfig.pixelErrorThreshold` (default: `~1.0–1.5 px` on High, `~2.5 px` on Medium, `~4.0 px` on Low).

**Anti-Popping Hysteresis (Zero-Cost Default):**
To prevent rapid frame-to-frame oscillation when an object sits right on an LOD threshold, we keep a compact `prevLod` byte/uint per instance and apply a hysteresis deadband (`hysteresisRatio`, default `0.15`, i.e., 15%):
- Stepping to a **coarser** LOD requires `pixelError < threshold * (1.0 - hysteresisRatio)`.
- Stepping to a **finer** LOD requires `pixelError > threshold * (1.0 + hysteresisRatio)`.

---

### 2.3 Independent VSM Shadow LOD Selection

In `vsm_cull_mesh.comp`, `vsm_cull_skeleton.comp`, and `vsm_cull_multimesh.comp`, each `VsmProjectionData` already provides `proj.shadowParams.w` (`texelWorldSize`, in world meters per shadow texel):
- Directional clipmap level 0 has tiny texels (~0.006 m); clipmap level 5 has large texels (~0.19 m).
- Spot/Point lights have a known world-space texel size at the object's distance from the light.

A shadow caster selects the **coarsest LOD** satisfying:

```glsl
float worldError = info.lods[lod].error * worldScale;
bool acceptable = (worldError <= proj.shadowParams.w * lodConfig.shadowTexelErrorThreshold);
```

**Critical VSM Static Cache Guarantee:**
For directional clipmaps and static lights, `proj.shadowParams.w` is **constant for a given clipmap level / VSM map** and does **not** depend on camera position. Therefore, static meshes always choose the exact same shadow LOD for a given static VSM page—preserving **100% of LuEngine's VSM static page cache hit rate**.

---

### 2.4 Screen-Door Dithered Cross-Fade: Honest Cost-vs-Benefit Analysis (Forward+)

Because LuEngine is a **Forward+ renderer with a full-scene Depth Prepass and VSM**, screen-door dithered cross-fade has specific trade-offs that must be weighed honestly:

| Aspect | Instant Switch + Hysteresis (Phases 3–6) | Screen-Door Dithered Cross-Fade (Phase 7, Optional) |
| :--- | :--- | :--- |
| **Visual Smoothness** | Subtle pop if `pixelErrorThreshold` is aggressive (> 2.5 px); nearly invisible at `1.0 px` with good `meshoptimizer` LODs. | Smooth temporal dissolve over ~0.20–0.30 s; eliminates hard silhouette pops even at aggressive thresholds. |
| **Draw Call / Vertex Cost** | 1 indirect draw per visible mesh. | 2 indirect draws **only** for the ~1–5% of meshes actively mid-transition (`fadeProgress < 1.0`). |
| **Early-Z & Depth Prepass** | Full hardware Early-Z (`discard`-free depth prepass). | Requires `discard` in the depth prepass and PBR fragment shader **only when transitioning** (or a dedicated cross-fade branch/pipeline). Note: `discard` in a shader can disable hardware Hi-Z/Early-Z rejection on that pipeline if not isolated! |
| **VSM Shadows** | Clean, zero extra cost. | **Do NOT dither shadows** (dithered depth in VSM causes noisy shadow acne and breaks static page caching). Shadows always snap cleanly. |

**Recommendation:**
- Make **Instant Switch + Hysteresis** the rock-solid default across Phases 3–6.
- Implement **Screen-Door Dithered Cross-Fade** in **Phase 7** as a clean, toggleable feature (`LodConfig::enableCrossFade`) with a dedicated **Visual Example 5** A/B benchmark so you can directly inspect whether the visual smoothness justifies the shader/Early-Z cost on your actual assets and shaders.

---

### 2.5 Off-Render-Thread Automatic LOD Generation

Running `meshopt_simplify` inside `GeometryPackage::addGeometry()` on the active render thread would cause multi-millisecond frame hitches whenever a new mesh is registered at runtime. Instead:
- `LodBuilder::buildMeshLods(...)` and `LodBuilder::buildSkeletonLods(...)` run **on the caller / ECS / asset-loading thread** inside `Assets::registerMeshGeometry(...)` and `Assets::registerSkeletonGeometry(...)` (before pushing `EcsRequest` to `Channel`).
- During level loading, LuEngine's existing **Background Render Worker** (`Renderer::backgroundWorkerLoop`) handles GPU staging/uploads for `loadingScene`, keeping `gameScene` frame pacing completely smooth.

---

## 3. Target Frame Pipeline Integration

```text
ECS / Asset Loading Thread                      Render Thread (Vulkan 1.3)
──────────────────────────                      ──────────────────────────
Assets::registerMeshGeometry()                  1. GeometryPackage::copy()
  └─> LodBuilder::buildMeshLods()                  └─> Uploads 1 shared VB + 1 contiguous IB (LOD0..3)
      (meshopt_simplify + cache/overdraw opt)          + 96 B GeometryInfo (all LOD slices + errors)
  └─> Channel::send(RegisterMeshGeometry)       2. Main-Camera Compute Culling (with LodConfigGpu)
                                                   ├─> mesh_cull.comp      -> SSE + hysteresis -> LOD0..3
Assets::registerSkeletonGeometry()                 ├─> skeleton_cull.comp  -> SSE + hysteresis -> LOD0..3
  └─> LodBuilder::buildSkeletonLods()              └─> multi_mesh_cull.comp -> chunk SSE       -> LOD0..3
      (meshopt_simplifyWithAttributes)          3. Depth Prepass (automatically uses chosen LODs!)
  └─> Channel::send(RegisterSkeletonGeometry)   4. Forward+ Light Culling (unchanged)
                                                5. VSM Compute Shadow Culling (with LodConfigGpu)
                                                   ├─> vsm_cull_mesh.comp      -> texelWorldSize -> Shadow LOD
                                                   ├─> vsm_cull_skeleton.comp  -> texelWorldSize -> Shadow LOD
                                                   └─> vsm_cull_multimesh.comp -> texelWorldSize -> Shadow LOD
                                                6. VSM Shadow Passes + Main PBR / WBOIT Passes (unchanged*)
                                                   (*Phase 7 adds optional dithered cross-fade in PBR/Depth)
```

---

## 4. Detailed Phase-by-Phase Implementation Roadmap

### Phase 1: `meshoptimizer` Dependency, `LodConfig`, and Off-Render-Thread `LodBuilder`

**Goal:** Install `meshoptimizer`, define configurable LOD presets, build the CPU LOD generator for `Vertex::Mesh`, and extend `EcsRequest` so LOD chains are built automatically at geometry registration without blocking the render thread.

* **Sub-Phase 1.1 — `vcpkg` & CMake Integration**
  - Install `meshoptimizer` via `../vcpkg` (`vcpkg install meshoptimizer:x64-windows`).
  - Add `find_package(meshoptimizer CONFIG REQUIRED)` in root `CMakeLists.txt`.
  - Link `meshoptimizer::meshoptimizer` into `lu_core` in `src/core/CMakeLists.txt`.
* **Sub-Phase 1.2 — `LodConfig` & Constants**
  - In `src/core/Constant.hpp`: add `MAX_LOD_LEVELS = 4` and `MIN_TRIS_FOR_LOD = 256` (meshes below 256 triangles stay single-LOD to avoid wasting simplification time and index space on cubes/quads/billboards).
  - In `src/core/RenderSceneConfig.hpp`: add `LodQualityPreset` (`Disabled`, `Low`, `Medium`, `High`, `Ultra`) and `LodConfig`:
    ```cpp
    struct LodConfig {
        LodQualityPreset preset{LodQualityPreset::High};
        float pixelErrorThreshold{1.5f};        // Max projected geometric error in screen pixels
        float lodBias{0.0f};                    // Global LOD bias (+1 = coarser, -1 = finer)
        float hysteresisRatio{0.15f};           // Deadband ratio to prevent LOD flickering
        float shadowTexelErrorThreshold{2.0f};  // Max world error in VSM shadow texels
        uint32_t maxLods{MAX_LOD_LEVELS};       // 1..4 (1 = LOD0 only)
        bool autoGenerateOnRegister{true};
        bool enableCrossFade{false};            // Phase 7 toggle
        bool debugColorizeLods{false};          // Debug overlay: green/yellow/orange/red
        float crossFadeDuration{0.25f};         // Phase 7 transition duration in seconds
    };
    ```
  - Set `LoadingPreset()` to `LodQualityPreset::Disabled` (`maxLods = 1`, `autoGenerateOnRegister = false`).
* **Sub-Phase 1.3 — `src/core/LodBuilder.hpp` (Static Mesh Pipeline)**
  - Implement `LodBuildOptions` and `LodChainCpu` (`std::vector<Vertex::Mesh> vertices`, concatenated `std::vector<uint32_t> indices`, `std::vector<LodSliceCpu> slices`).
  - Pipeline for `buildMeshLods(vertices, indices, options)`:
    1. **LOD0 Optimization**: Run `meshopt_optimizeVertexCache`, `meshopt_optimizeOverdraw` (threshold `1.05f`), and `meshopt_optimizeVertexFetch` once on LOD0 so the shared vertex buffer has optimal cache locality.
    2. **Simplification Cascade**: Target triangle ratios `{ 1.0f, 0.50f, 0.25f, 0.12f }` (configurable), with `target_error` progressively relaxed (e.g., `0.01f`, `0.03f`, `0.08f`).
    3. Use `meshopt_simplifyWithAttributes` for `Vertex::Mesh` (weighting `normal` and `texCoord` so UV seams and sharp normals are preserved), falling back to `meshopt_simplifySloppy` only if `meshopt_simplify` stalls and `allowSloppyFallback` is enabled for the coarsest LOD3.
    4. Convert `resultError` to object-space error via `meshopt_simplifyScale(...)`, enforce monotonic error (`lod[i].error = max(lod[i].error, lod[i-1].error + 1e-5f)`), and stop early if a generated LOD fails to reduce triangles by at least 15% (avoids storing duplicate LODs).
    5. Run `meshopt_optimizeVertexCache` + `meshopt_optimizeOverdraw` on each generated LOD's index slice.
* **Sub-Phase 1.4 — `EcsRequest` & `Assets::registerMeshGeometry` Wiring**
  - Extend `EcsRequest::RegisterMeshGeometry` (`src/core/Channel.hpp`) with `std::vector<Core::GeometryLodSlice> lodSlices` (empty = single-LOD fallback for callers that bypass `LodBuilder`).
  - Update `Assets::registerMeshGeometry(...)` (`src/core/ResourceHelpers.hpp`) to invoke `Core::LodBuilder::buildMeshLods(...)` automatically on the calling thread before sending `RegisterMeshGeometry`.
  - Keep `RegisterMesh2DGeometry` untouched.

---

### Phase 2: Multi-LOD `GeometryPackage<Vertex>` GPU Layout & `shader/lod_common.glsl`

**Goal:** Upgrade `GeometryPackage<Vertex>` to upload and store all LOD slices under one `GeometryInfoId`, and create the shared GLSL header used by all cull shaders.

* **Sub-Phase 2.1 — `GeometryInfo` Struct Upgrade**
  - Update `Core::GeometryInfo` in `src/core/GeometryPackage.hpp` to the 96-byte layout defined in Section 2.1 (`boundingSphere`, `lodCount`, `vertexCount`, `flags`, `_pad0`, `GeometryLodSlice lods[MAX_LOD_LEVELS]`).
  - Add helper `getLodSlice(GeometryInfoId id, uint32_t lod)` on `GeometryPackage` for CPU inspection/telemetry.
* **Sub-Phase 2.2 — Contiguous Index Upload & Clean Unregistration**
  - Update `GeometryPackage::addGeometry(...)` to accept optional `std::span<const GeometryLodSlice> lodSlices`:
    - Allocates **1** `VertexRange` and **1** `IndexRange` covering all LOD indices concatenated.
    - Patches each `info.lods[i].firstIndex = indexRange.offset + lodSlices[i].firstIndex` and `info.lods[i].vertexOffset = static_cast<int32_t>(vertexRange.offset)`.
    - If `lodSlices` is empty (e.g., `Vertex2D` or small meshes), populates `lodCount = 1`, `lods[0] = { indexRange.size, indexRange.offset, vertexOffset, 0.0f }`.
  - `removeGeometry(...)` remains O(1) and frees the single vertex range + single index range cleanly.
* **Sub-Phase 2.3 — Index Buffer Budget Headroom**
  - Because 4 LODs (`1.0 + 0.5 + 0.25 + 0.12 ≈ 1.87×`) increase total index count by ~1.5–1.9× while keeping vertex count at `1.0×`, adjust default `MAX_MESH_INDEX_BUFFER_SIZE`, `MAX_INDICES_PER_MESH`, and `MAX_SKELETON_INDEX_BUFFER_SIZE` in `src/core/Constant.hpp` (e.g., `2×` index capacity) so existing scenes never hit staging or buffer limits.
* **Sub-Phase 2.4 — Shared Shader Library `shader/lod_common.glsl`**
  - Define exact `std430` mirrors of `GeometryLodSlice`, `MeshInfo` (96 B), and `LodConfigGpu` (32 B UBO/push-constant block):
    ```glsl
    struct LodConfigGpu {
        float pixelErrorThreshold;
        float lodBiasScale;             // exp2(lodBias)
        float hysteresisRatio;
        float shadowTexelErrorThreshold;
        uint  maxLods;                  // 1 = force LOD0
        uint  flags;                    // BIT0 = debugColorize, BIT1 = enableCrossFade
        float crossFadeDuration;
        uint  _pad0;
    };
    ```
  - Implement `uint selectCameraLod(MeshInfo info, float worldScale, float distToSurface, float projY, float screenHeight, uint prevLod, LodConfigGpu cfg)`.
  - Implement `uint selectShadowLod(MeshInfo info, float worldScale, float texelWorldSize, LodConfigGpu cfg)`.
  - Update `shader/compile.bat` if needed (headers included via `#include "lod_common.glsl"` work automatically with `glslc`).

---

### Phase 3: `MeshPackage` GPU-Driven LOD Selection & Visual Example 1

**Goal:** Enable full GPU-driven SSE LOD selection with hysteresis for all static and dynamic `MeshPackage` entities, plus live debug visualization and a showcase example.

* **Sub-Phase 3.1 — `LodConfigGpu` Binding & Per-Mesh Hysteresis State**
  - Add a small host-updated `LodConfigGpu` uniform buffer (owned by `RenderScene` or `GeometryPackage` and shared with `MeshPackage`, `SkeletonPackage`, `MultiMeshPackage`, `VirtualShadowPackage`) so runtime UI/hotkeys can adjust `pixelErrorThreshold`, `lodBias`, `maxLods`, and `debugColorizeLods` live.
  - Add a lightweight `BufferGpu<uint32_t> meshLodStateBuffer` (`MAX_MESHES`, initialized to `0`, 1 MB VRAM) in `MeshPackage` storing the previous frame's selected LOD per mesh slot (and reserving upper bits for Phase 7 cross-fade state).
  - Reserve `MESH_FLAG_NO_LOD = 1u << 4` in `src/core/instance/MeshInstance.hpp` so line-list pipelines, skyboxes, or hero override meshes can bypass LOD cleanly.
* **Sub-Phase 3.2 — `shader/mesh_cull.comp` Integration**
  - Replace local `MeshInfo` struct definition with `#include "lod_common.glsl"`.
  - After frustum culling passes:
    1. Compute `distToSurface = max(0.0, length(worldCenter - camera.camPos.xyz) - worldRadius)`.
    2. Compute `worldScale = max(max(abs(scale.x), abs(scale.y)), abs(scale.z)) * max(max(abs(localScale.x), abs(localScale.y)), abs(localScale.z))`.
    3. If `(mesh.flags & MESH_FLAG_NO_LOD) != 0u`, force `lod = 0u`; else call `selectCameraLod(...)` using `prevLod = meshLodState[gID] & 0xFu` and store back the chosen `lod`.
    4. Populate `DrawIndexedIndirectCommand` from `meshInfo.lods[lod]` (`indexCount`, `firstIndex`, `vertexOffset`) and emit into **both** `indirectBufferDepth` and `indirectBuffers[nonuniformEXT(shaderIndex)]` (guaranteeing exact depth-prepass / color-pass geometric match!).
* **Sub-Phase 3.3 — LOD Debug Color Visualization & Telemetry**
  - Bind `meshLodStateBuffer` (readonly) and `LodConfigGpu` (or debug flag) into a lightweight debug tint hook in `mesh_pbr*.frag` / `mesh_basic.frag` (active only when `debugColorizeLods != 0`): tints LOD0 = Green, LOD1 = Yellow, LOD2 = Orange, LOD3 = Red.
  - Optionally add a 4-uint atomic counter buffer `lodHistogram[4]` incremented in `mesh_cull.comp` for live HUD/console reporting of how many meshes rendered at each LOD and total triangles saved.
* **Sub-Phase 3.4 — Visual Example 1 (`examples/main_lod_phase1_to_3.cpp` → target `lu_lod_phase1_to_3`)**
  - **Scene:** A long gallery of high-detail 3D meshes (e.g., 10k–60k tri procedural/loaded `.glb` statues, rocks, and high-subdivision spheres) arranged from `2 m` to `250 m` away, with a `FlyingCamera`.
  - **Interactive Controls:**
    - `1` = Toggle LOD On/Off (`maxLods = 4` vs. `1`).
    - `2` = Toggle LOD Debug Color overlay (Green/Yellow/Orange/Red).
    - `[` / `]` = Adjust `pixelErrorThreshold` live (`0.5 px` – `6.0 px`).
    - `H` = Toggle hysteresis On/Off to observe stability at boundaries.
  - **Verification:** Console/HUD prints active LOD counts (`LOD0/1/2/3`) and frame-time delta; visual check confirms zero holes/cracks and smooth silhouette preservation.

---

### Phase 4: `SkeletonPackage` Skinned Mesh LODs & Visual Example 2

**Goal:** Extend automatic `meshoptimizer` LOD generation and GPU-driven SSE selection to animated skinned characters (`Vertex::Skeleton` / `SkeletonPackage`).

* **Sub-Phase 4.1 — Skinned `LodBuilder::buildSkeletonLods(...)`**
  - Add `buildSkeletonLods(vertices, indices, options)` to `src/core/LodBuilder.hpp`.
  - Use `meshopt_simplifyWithAttributes` with attribute weights on `normal` and `texCoord`, plus **vertex lock / boundary preservation** (`meshopt_simplifyLockBorder` or high weight on bone-influence transitions) so joints (elbows, knees, shoulders) do not collapse asymmetrically and tear during animation.
  - Note: Because `Vertex::Skeleton` shares the same vertex buffer across LOD0–3, every surviving vertex retains its exact original `bones`, `weights`, and `nodeIndex`—zero re-skinning required!
  - Wire `Assets::registerSkeletonGeometry(...)` (`src/core/ResourceHelpers.hpp`) to call `buildSkeletonLods(...)` on the loading thread and pass `lodSlices` in `EcsRequest::RegisterSkeletonGeometry`.
* **Sub-Phase 4.2 — `SkeletonPackage` & `shader/skeleton_cull.comp` Integration**
  - Add `skeletonLodStateBuffer` (`MAX_SKELETON_MESHES`) to `SkeletonPackage` and bind `LodConfigGpu` + `skeletonLodStateBuffer` in `SkeletonPackage::createCullPipe(...)`.
  - Update `shader/skeleton_cull.comp` to `#include "lod_common.glsl"`, compute `distToSurface` using the already-computed `worldCenter` and `worldRadius` (handling both deformed meshes and rigidly attached node meshes), select `lod` via `selectCameraLod(...)`, and write `meshInfo.lods[lod]` into both `indirectBufferDepth` and `indirectBuffers[shaderIndex]`.
  - Wire optional LOD debug color tint into `skeleton_pbr*.frag` / `skeleton_basic.frag`.
* **Sub-Phase 4.3 — Visual Example 2 (`examples/main_lod_phase4_skeleton.cpp` → target `lu_lod_phase4_skeleton`)**
  - **Scene:** A formation of 60–150 animated skinned characters (using existing assets in `asset/adventurer` / `asset/king` / `asset/monster`) playing walk/idle animations at distances from `3 m` to `180 m`.
  - **Interactive Controls:** Toggle LOD On/Off (`1`), LOD Debug Color (`2`), pause/resume animation (`Space`), fly close to inspect joint deformation at forced LOD1/LOD2 (`F1`–`F4`).
  - **Verification:** Confirm smooth skeletal animation across all LOD levels with zero detached limbs/weapons (both deformed body meshes and rigidly attached weapon/helmet node meshes).

---

### Phase 5: `MultiMeshPackage` Chunk-Level LODs & Visual Example 3

**Goal:** Enable GPU-driven chunk-level LOD switching for `MultiMeshPackage` (trees, rocks, flora chunks, instanced props), where every instance in a `MultiMesh` chunk renders at the chunk's selected LOD (matching LuEngine's spatial chunking design).

* **Sub-Phase 5.1 — `MultiMeshPackage` Descriptor & Buffer Wiring**
  - Bind `geometry.getGeometryInfoBuffer()` (binding 7) and `LodConfigGpu` (binding 8) into `MultiMeshPackage::cullDescrSet` (`src/core/MultiMeshPackage.hpp`), plus a compact `multiMeshLodStateBuffer` (`MAX_MULTI_MESHES` = 2048 entries, 8 KB VRAM) for hysteresis.
* **Sub-Phase 5.2 — `shader/multi_mesh_cull.comp` Chunk LOD Selection**
  - Include `lod_common.glsl`.
  - For visible chunks (`visible == true`):
    - Skip LOD (`lod = 0u`) for billboard/particle formats (`mesh.format == 1u`, `Particle64`) or single-LOD meshes (`info.lodCount <= 1u`).
    - For static/dynamic 3D instanced meshes (`Full256`, `Foliage48`): compute `lod` using `distToSurface = max(0.0, distToCenter - worldRadius)` (using the **nearest surface of the chunk's bounding sphere** guarantees that the closest tree/rock in a chunk never drops below its pixel-error budget!).
    - Write **all four** geometry fields of `drawBuffers[nonuniformEXT(mesh.pipelineId)].commands[id]`:
      ```glsl
      drawBuffers[nonuniformEXT(mesh.pipelineId)].commands[id].indexCount   = info.lods[lod].indexCount;
      drawBuffers[nonuniformEXT(mesh.pipelineId)].commands[id].firstIndex   = info.lods[lod].firstIndex;
      drawBuffers[nonuniformEXT(mesh.pipelineId)].commands[id].vertexOffset = info.lods[lod].vertexOffset;
      drawBuffers[nonuniformEXT(mesh.pipelineId)].commands[id].instanceCount = activeDrawCount;
      ```
  - Coexists cleanly with existing `params[7]` distance density thinning: nearby chunks use LOD0 at 100% density; mid-range chunks step down to LOD1–2; far chunks combine LOD3 with smooth density thinning!
  - Note: Because `MultiMeshPackage` draws both depth prepass and color pass from the same `indirectBufferArray`, both passes automatically stay 100% in sync with zero extra work.
* **Sub-Phase 5.3 — Visual Example 3 (`examples/main_lod_phase5_multimesh.cpp` → target `lu_lod_phase5_multimesh`)**
  - **Scene:** A large outdoor terrain populated with spatially chunked `MultiMesh` grids (e.g., 16×16 chunks of high-poly trees and boulders, demonstrating the chunked `MultiMesh` pattern).
  - **Interactive Controls:** Toggle LOD On/Off (`1`), LOD Debug Color (`2`, tinting each chunk by its active LOD), toggle density thinning (`3`), adjust `pixelErrorThreshold` (`[`/`]`).
  - **Verification:** Confirm smooth spatial concentric LOD rings (LOD0 near camera → LOD1 → LOD2 → LOD3 at horizon) and measurable GPU vertex-throughput drop.

---

### Phase 6: `VirtualShadowPackage` (VSM) Independent Shadow LODs & Visual Example 4

**Goal:** Slash VSM shadow rasterization cost by letting VSM cull shaders select coarser LODs independently from the main camera, driven by each VSM projection's `texelWorldSize`.

* **Sub-Phase 6.1 — Bind `LodConfigGpu` to VSM Cull Pipelines**
  - Bind the shared `LodConfigGpu` UBO into `VirtualShadowPackage`'s three cull descriptor sets (`vsm_cull_mesh`, `vsm_cull_skeleton`, `vsm_cull_multimesh`).
* **Sub-Phase 6.2 — Shadow LOD Selection in `vsm_cull_*.comp`**
  - Update `shader/vsm_cull_mesh.comp`, `shader/vsm_cull_skeleton.comp`, and `shader/vsm_cull_multimesh.comp` to `#include "lod_common.glsl"`.
  - Inside the per-`vsmId` loop (after frustum + Page-Table HZB pass):
    - For **Directional Clipmaps** (`proj.meta.y == 2u`): `texelWorldSize = proj.shadowParams.w` is uniform across the entire clipmap level.
    - For **Spot / Point Lights** (`proj.meta.y != 2u`): scale `proj.shadowParams.w` conservatively by `max(distToLight, 1.0)` (or use the exact projected texel size at the object's light-space depth).
    - Call `uint shadowLod = selectShadowLod(info, worldScale, effectiveTexelWorldSize, lodConfig)` and emit `info.lods[shadowLod]` into the VSM static/dynamic indirect draw commands!
  - **Static Cache Preservation:** Because `shadowLod` depends strictly on `(object, vsmProjection)` and never on camera distance, static VSM pages never suffer spurious LOD mismatches or cache invalidations as the player moves.
* **Sub-Phase 6.3 — Visual Example 4 (`examples/main_lod_phase6_vsm.cpp` → target `lu_lod_phase6_vsm`)**
  - **Scene:** Sunlit outdoor arena combining high-poly static `Mesh` architecture, animated `Skeleton` characters, and chunked `MultiMesh` trees casting shadows across all 6 directional VSM clipmap levels + 2 local SpotLights.
  - **Interactive Controls:**
    - `1` = Toggle Camera LODs On/Off.
    - `2` = Toggle VSM Shadow LODs On/Off (`shadowTexelErrorThreshold` vs. forced LOD0 shadows).
    - `3` = Toggle VSM Debug Page Overlay (verifying static pages remain green/cached while moving the camera).
    - `[` / `]` = Tune `shadowTexelErrorThreshold` (`0.5` – `6.0` texels).
  - **Verification:** Confirm visually indistinguishable shadows on ground/walls while VSM rasterization vertex load drops 40–70% on mid/far clipmaps, with zero static-cache thrashing.

---

### Phase 7 (Optional / Toggleable): Screen-Door Dithered Cross-Fade & A/B Visual Example 5

**Goal:** Implement optional temporal screen-door dithered cross-fading for `MeshPackage` transitions, cleanly gated by `LodConfig::enableCrossFade`, with a dedicated A/B visual example so you can evaluate whether the visual smoothness justifies the Forward+ cost.

* **Sub-Phase 7.1 — Per-Mesh Transition State Machine in `mesh_cull.comp`**
  - Pack transition state into the existing 32-bit `meshLodStateBuffer[gID]` (zero extra VRAM!):
    - Bits `0..3`: `currentLod` (0–3)
    - Bits `4..7`: `prevLod` (0–3)
    - Bits `8..15`: `fadeByte` (`0..255` representing `fadeProgress` in `[0.0, 1.0]`)
    - Bit `16`: `isTransitioning`
  - When `enableCrossFade` is enabled and `selectCameraLod` picks a `newLod != currentLod`:
    - Set `prevLod = currentLod`, `currentLod = newLod`, `fadeByte = 0`.
  - Each frame while `fadeProgress < 1.0`:
    - Advance `fadeProgress = min(1.0, fadeProgress + camera.deltaTime / lodConfig.crossFadeDuration)`.
    - Emit **two** indirect draw commands: one for `currentLod` (fading in: `+fadeProgress`) and one for `prevLod` (fading out: `-fadeProgress`), encoding the signed fade factor via a small per-draw sideband buffer (or high bit of an indirect draw metadata slot) so the fragment shader knows which half of the dither mask it belongs to.
  - When `fadeProgress >= 1.0`, emit only **one** draw command as normal.
* **Sub-Phase 7.2 — Screen-Door Dither Mask (4×4 Bayer / Interleaved Gradient Noise)**
  - Add `lodCrossFadeDiscard(vec2 fragCoord, float signedFade)` to `shader/lod_common.glsl`:
    - Incoming LOD (`signedFade > 0.0`): `discard` if `bayer4x4(fragCoord) >= signedFade`.
    - Outgoing LOD (`signedFade < 0.0`): `discard` if `bayer4x4(fragCoord) < abs(signedFade)`.
    - Complementary masks guarantee zero overdraw overlap between outgoing and incoming LODs at every pixel!
  - **Early-Z Preservation Note:** To avoid penalizing non-transitioning meshes (95%+ of the scene), either:
    - Route transitioning meshes to a dedicated `depthCrossFadePipe` (with `discard`) while keeping the main `depthPipe` 100% `discard`-free, **or**
    - Gate the cross-fade shader variant behind `LodConfig::enableCrossFade` so turning it off incurs literally 0% overhead.
  - VSM shadow passes **never** dither; they always use the clean Phase 6 shadow LOD.
* **Sub-Phase 7.3 — Visual Example 5 (`examples/main_lod_phase7_crossfade.cpp` → target `lu_lod_phase7_crossfade`)**
  - **Scene:** Automated slow camera dolly moving smoothly back and forth across LOD0↔LOD1↔LOD2↔LOD3 boundaries on detailed meshes.
  - **Interactive Controls:**
    - `C` = Toggle Instant+Hysteresis vs. Screen-Door Cross-Fade.
    - `S` = Toggle normal fade (`0.25 s`) vs. slow-motion inspection (`2.0 s`) to clearly see the 4×4 Bayer complementary dissolve.
  - **Decision Gate:** Compare frame times and visual artifacts (e.g., TAA/aliasing shimmer during dissolve vs. silhouette pop). Keep `enableCrossFade` defaulted to `true` or `false` in `RenderSceneConfig::GameDefault()` based on the benchmark result.

---

## 5. Forward-Compatibility Contract for Tier 1+ (`LODStrategy2.md`)

All Tier 1 structs and buffers are deliberately designed so a future `LODStrategy2.md` can add Tier 1+ features **without breaking binary layouts or rewriting Tier 1 code**:

| Future Tier 1+ Feature (`LODStrategy2.md`) | Reserved Hook Built in Tier 1 |
| :--- | :--- |
| **Main-Camera Hi-Z Occlusion Culling** | `mesh_cull.comp`, `skeleton_cull.comp`, and `multi_mesh_cull.comp` already compute world-space `(worldCenter, worldRadius)` before LOD selection. Adding a previous-frame Hi-Z pyramid (built from existing `depthMaps`) slots directly between `isVisible(sphere)` and `selectCameraLod(...)`—zero changes to `GeometryPackage` or `LodBuilder`. |
| **`.lulod` Disk Cache** | `LodChainCpu` (Phase 1.3) is a plain POD-friendly struct (`vertices`, `indices`, `GeometryLodSlice[4]`, source mesh hash). Serializing/deserializing `LodChainCpu` in `ModelLoader` / `ResourceHelpers` requires zero renderer changes. |
| **Manual Artist LOD Overrides** | `EcsRequest::RegisterMeshGeometry` already accepts pre-built `lodSlices` (Phase 1.4). Providing artist-authored LOD meshes simply populates `lodSlices` directly and skips `LodBuilder`. |
| **Octahedral Impostor / Billboard as Final LOD** | `GeometryInfo::flags` (`uint32_t`) and `_pad0` (`uint32_t`) are reserved in the 96-byte struct to flag `GEOM_FLAG_HAS_IMPOSTOR` and point to an impostor atlas slot / card pipeline. |
| **Per-Instance `MultiMesh` LOD Binning** | `MultiMeshPackage` keeps `meshInfoId` pointing to the same `GeometryInfo`. If a future scene needs huge unchunked `MultiMesh` instances binned into 4 indirect draws, a compute compaction pass can read the exact same `GeometryInfo::lods[0..3]` without touching `GeometryPackage`. |
| **Truly Async Runtime LOD Streaming** | Tier 1 runs `LodBuilder` synchronously on the caller (ECS/loading) thread before `Channel::send(RegisterMeshGeometry)` so strict FIFO ordering guarantees `GeometryInfoId` exists before any `CreateMesh` request. If runtime streaming later requires non-blocking background LOD generation without stalling a live ECS tick, Tier 1+ can use **two-step progressive registration**: (1) immediately send `RegisterMeshGeometry` with **LOD0 only** (`lodCount = 1`) so `CreateMesh`/`CreateSkeletonMesh`/`CreateMultiMesh` succeed right away with zero ordering races, (2) run `LodBuilder` on a background worker thread, and (3) send an `EcsRequest::UpdateMeshGeometryLods{entity, lod1..3}` that uploads the extra index slices and patches `lods[1..3]` + `lodCount` into the existing `GeometryInfoId` slot seamlessly. |

---

## 6. Summary of Milestones & Visual Examples

| Milestone | Phases | Deliverable Target | Key Verification Criteria |
| :--- | :--- | :--- | :--- |
| **M1: Core Static LODs** | Phases 1–3 | `lu_lod_phase1_to_3` | `meshoptimizer` builds 4 LODs off-render-thread; single `GeometryInfoId`; SSE + hysteresis in `mesh_cull.comp`; debug colors & live triangle savings. |
| **M2: Skinned LODs** | Phase 4 | `lu_lod_phase4_skeleton` | Animated character crowds switch LOD0–3 cleanly with preserved UVs/normals/joints and attached node meshes. |
| **M3: MultiMesh LODs** | Phase 5 | `lu_lod_phase5_multimesh` | Chunked forest/rock `MultiMesh` grids switch LOD per chunk seamlessly alongside distance density thinning. |
| **M4: VSM Shadow LODs** | Phase 6 | `lu_lod_phase6_vsm` | Independent `texelWorldSize`-driven shadow LODs across all 3 domains; VSM static page cache stays 100% intact. |
| **M5: Cross-Fade Eval** | Phase 7 | `lu_lod_phase7_crossfade` | Toggleable 4×4 Bayer screen-door cross-fade with A/B visual quality & Early-Z performance comparison. |
