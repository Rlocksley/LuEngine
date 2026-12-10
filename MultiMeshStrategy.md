# LuEngine MultiMesh Strategy & High-Performance Grass / SDF Fire Roadmap

This document is the architectural and implementation blueprint for upgrading LuEngine's **MultiMesh** system (`src/core/MultiMeshPackage.hpp`, `src/core/component/MultiMesh.hpp`, `src/core/modul/MultiMeshGpuModule.hpp`, `src/core/RenderScene.cpp`, and `shader/multi_mesh_*`).

The roadmap is organized into **8 incremental phases** designed to achieve four core goals:
1. **Two First-Class Execution Modes** — **Graphics + Compute** (GPU-driven simulation via Vulkan Device Generated Commands) and **Graphics-Only + CPU Movement** (zero-compute static meshes and CPU-driven dynamic particle/instance systems), without forcing dummy compute pipelines.
2. **Minimal-Copy Initialization & Streaming** — eliminate the current 5-copy CPU/GPU upload chain with move-only/shared upload payloads, single-buffer allocation for static MultiMeshes, persistently-mapped staging + dirty-range `vkCmdCopyBuffer`, and in-place CPU writers.
3. **Production-Quality Realistic Grass & Particle Systems** — compact instance layouts (48–64 B instead of 256 B), full `MeshPackage` descriptor parity (tiled lights, bindless textures, depth buffer), depth prepass, chunk-level culling with zero-overhead distance density thinning, wind & character trampling. (Multi-level mesh LOD is intentionally deferred to a future unified `Mesh` + `MultiMesh` LOD system.)
4. **General, Constant-FPS Realistic SDF Fire** — diagnose and permanently solve the close-up framerate collapse in `examples/main5.cpp` via a pre-baked 3D noise texture bank, a half-resolution bilateral-upsampled volumetric pass, screen-space overdraw budgeting, and an instanced **Single-Proxy Volumetric SDF Raymarcher** with O(1) bounded cost at any camera distance.

---

## 1. Current System Audit & Root-Cause Analysis

### 1.1 MultiMesh Bottlenecks & Bugs Found in the Current Codebase

| # | Location | Issue | Impact |
|---|----------|-------|--------|
| 1 | `MultiMeshGpuModule.hpp:58`, `MultiMeshPackage.hpp:315-388` | **5 full-vector copies on creation:** User `vector` → `Component::MultiMesh` → copied into `EcsRequest::CreateMultiMesh` → converted/copied into `MultiMeshData::transforms` → copied **2×** (`MAX_FRAMES_IN_FLIGHT`) into `meshInstanceUploadBuffer` → DMA + compute scatter. | Massive CPU stalls and RAM spikes when spawning 10k–100k grass blades or particles. `MultiMeshData::transforms` also stays in RAM forever after upload. |
| 2 | `MultiMeshPackage.hpp:284-285` | **Mandatory Compute Pipeline:** `createMultiMesh()` asserts `computeIt != entityToComputePipeId.end()`. | Impossible to create static foliage or CPU-driven MultiMeshes without registering and dispatching a dummy compute shader. |
| 3 | `MultiMeshPackage.hpp:27` | **Material Copy Bug:** `MultiMeshMeshInstance(const Component::MultiMeshInstance&)` has `: material{}, //material(instance.material)`. | Per-instance `Material` (albedo, emission, `texturesIds`) is silently zeroed on upload (forcing workarounds like commented line 51 in `examples/main5.cpp`). |
| 4 | `multi_mesh_fire_move.comp:42`, `multi_mesh_cull.comp:108` | **1-Thread Workgroups:** `local_size_x = 1` with `dispatchX = mesh.size`. | **97% (NVIDIA warp=32) to 98.4% (AMD wave=64) of GPU SIMD lanes sit idle** during compute simulation. |
| 5 | `MultiMeshPackage.hpp:38` | **Bloated 256-Byte Instance Struct:** Every instance stores full `Material` (80 B) + `Transform` (176 B: `mat4 model`, `mat4 normal`, `vec4 scale/rot/pos`), ping-ponged ×2. | 100k grass blades = 51.2 MB VRAM + huge memory bandwidth bottleneck; 4–5× larger than necessary. |
| 6 | `MultiMeshPackage.hpp:162-166` | **Incomplete Graphics Descriptor Set:** `meshDescrSet` only binds `Camera`, `ParentTransforms`, and `MultiMeshBuffer`. | No bindless textures (`TexturePackage`), no tiled lights (`LightPackage` — `multi_mesh_basic.frag` hardcodes a fake sun!), no scene `depthMap` for soft particles, and no per-MultiMesh parameter UBO/SSBO (forcing `multi_mesh_fire_move.comp` to pack physics state into `material.roughness/metallic/texturesIds`). |
| 7 | `MultiMeshPackage.hpp:680` | **DGC Preprocess Buffer Sizing Bug:** `memoryInfo.maxSequenceCount = MAX_MULTI_MESH_INSTANCES` (10,000) instead of `MAX_MULTI_MESHES` (2,048). | Over-allocates DGC preprocess VRAM per compute pipeline by 5×. |
| 8 | `RenderScene.cpp:389-392` | **No MultiMesh Depth Prepass:** Only `p.mesh.depth(...)` and `p.skeleton.depth(...)` run in the depth prepass. | Opaque MultiMeshes (grass, rocks, instanced props) don't contribute to tile light culling or early-Z rejection. |

### 1.2 Root Cause of the Close-Up SDF Fire FPS Collapse (`examples/main5.cpp`)

Inspecting `examples/main5.cpp`, `shader/multi_mesh_fire.vert`, and `shader/multi_mesh_fire*.frag` reveals why framerate collapses catastrophically when moving close to the fire:

1. **Extreme Full-Screen Overdraw (~334×):** `main5.cpp` spawns **160 Flame** (0.75–1.3 m), **160 Smoke** (growing up to ~3 m), **50 Spark**, and **14 Glow** (2.6–3.8 m) billboards. At close range, almost every quad covers the entire viewport (1600×1000 = 1.6M pixels × ~334 layers = **>500 million fragment shader invocations per frame**).
2. **Heavy Pure-ALU 3D Noise Per Fragment Per Layer:**
   - `multi_mesh_fire.frag` evaluates **7× 3D quintic value noise (`noise3`)** per fragment (`2× warp + 3-octave fbm3 + tipNoise + streak` = **56 `hash13` calls + 49 trilinear interpolations** + `atan`/`cos`/`sin`/`pow`/`sdFlame`).
   - `multi_mesh_fire_smoke.frag` evaluates **5× `noise3`** (`40 hash13` calls) per fragment.
   - `multi_mesh_fire_glow.frag` evaluates **2× `noise3`** across 14 huge full-screen quads.
3. **No Vertex Collapse for Culled/Near-Faded Quads:** `multi_mesh_fire.vert:162` computes `nearFade`, which smoothly fades opacity to `0` near the camera, **but still emits a full-screen quad** that executes the entire fragment shader only to write `vec4(0)`.
4. **Full-Resolution + MSAA + `discard`:** Fire layers are registered as regular full-resolution pipelines (`registerMultiMeshPipe`), incurring full viewport resolution (and MSAA amplification when enabled), while `if (dot(uv, uv) > 1.0) discard;` disables Hi-Z / early-Z optimizations.
5. **No Distance/Overdraw Adaptation:** Whether the fire occupies 40×40 pixels or 1600×1000 pixels, all 384 billboards rasterize at full shader cost.

---

## 2. Target Architecture Overview

### 2.1 ECS API: One Unified `MultiMesh` Component + Explicit Execution Mode

Rather than duplicating Flecs observers, lifecycle requests, and GPU slot management across two separate components, LuEngine should use **one unified `Lu::Component::MultiMesh`** component with an optional `computePipeId` and an explicit `MultiMeshMode`:

```cpp
namespace Lu::Component {

    enum class MultiMeshMode : uint8_t {
        Static,      // Uploaded once to a single DEVICE_LOCAL buffer. No compute pass, no per-frame CPU upload.
        CpuDynamic,  // No compute pass. Instances updated on CPU via zero-copy patch/writer -> TripleBuffer -> partial DMA.
        GpuCompute   // Ping-pong DEVICE_LOCAL buffers updated on GPU via computePipeId + DGC indirect dispatch.
    };

    enum class MultiMeshInstanceFormat : uint8_t {
        Full256 = 0,     // Legacy/general: Material + full Transform (or tightened Full128 in Phase 3)
        Particle64 = 1,  // 64 B: pos/size, vel/roll, age/life/seed/flags, color/tint (fire, smoke, sparks, spells)
        Foliage48 = 2    // 48 B: pos/scale, rotY/tilt/bend/bladeType, colorTint/ao/phase/lod (grass, bushes, reeds)
    };

    struct MultiMesh {
        flecs::entity meshId{};
        flecs::entity pipelineId{};
        flecs::entity computePipeId{};                 // Optional: flecs::entity::null() for Static & CpuDynamic
        MultiMeshMode mode{MultiMeshMode::Static};
        MultiMeshInstanceFormat format{MultiMeshInstanceFormat::Full256};
        glm::vec4 cullSphere{0.f, 0.f, 0.f, 0.f};      // Parent-local bounding sphere (xyz = center, w = radius)
        uint32_t instanceCount{0};
        uint32_t capacity{0};                          // Optional pre-allocated GPU capacity (for CpuDynamic growth)
        uint32_t renderPassFlags{0};                   // e.g. CastDepthPrepass | HalfResVolumetric | SoftDepthFade
        std::shared_ptr<const void> initialPayload{};  // Move/share-only GPU-ready bytes; released after upload!
    };

    // Optional per-MultiMesh shader parameters (128-256 B uniform block: wind, fire height, colors, LOD distances)
    struct MultiMeshParams {
        glm::vec4 params[8]{};
    };

    // Optional companion component attached ONLY to CpuDynamic MultiMeshes
    struct MultiMeshCpuBuffer {
        uint32_t formatStride{64};
        uint32_t count{0};
        uint32_t dirtyOffset{0};
        uint32_t dirtyCount{0};                        // Dirty-range tracking for partial GPU copy
        std::vector<std::byte> storage{};              // Contiguous GPU-ready bytes (0 conversion on upload)
    };
}
```

**Why this design fits LuEngine's Flecs 4.1 architecture:**
- **Zero-overhead archetypes:** `Static` and `GpuCompute` entities never carry `MultiMeshCpuBuffer`, and `initialPayload` is reset (`initialPayload.reset()`) once handed to the renderer—freeing 100% of CPU instance RAM immediately after upload.
- **No boilerplate duplication:** One `MultiMeshGpu` module manages creation, destruction, `MultiMeshParams` updates, and `MultiMeshGpuDirty` tags following LuEngine's strict dirty-tag observer + `.immediate()` system pattern.
- **Explicit CPU vs. GPU contract:** `mode == GpuCompute` requires a valid `computePipeId`; `mode == Static` and `mode == CpuDynamic` skip DGC dispatch entirely and never allocate preprocess/dispatch buffers.

### 2.2 Frame Pipeline Overview (Target State)

```text
ECS Thread (240 Hz)                        Render Thread (Vulkan)
───────────────────                        ──────────────────────
Static / GpuCompute Create                 1. Drain Channel (move shared_ptr payload, 0 copies)
  └─> Channel (shared_ptr<const void>)     2. Acquire CpuDynamic patches from TripleBuffer
                                           3. Direct vkCmdCopyBuffer (dirty ranges only) -> DEVICE_LOCAL
CpuDynamic Simulation Systems              4. [Transfer] Update MultiMesh metadata & Indirect cmds
  └─> Write in-place to MultiMeshCpuBuffer 5. [Compute: Chunk Cull] 1 thread/MultiMesh: frustum, max-dist, density thinning & fire budget
  └─> Publish dirty range to TripleBuffer  6. [Compute: Move] DGC indirect dispatch (local_size_x = 64) for GpuCompute ONLY
                                           7. [Depth Prepass] Mesh + Skeleton + Opaque MultiMesh (Grass/Props)
                                           8. [Light Cull] Tiled light culling against full scene depth
                                           9. [Opaque Pass] Mesh + Opaque MultiMesh + Skeleton (full lighting + textures)
                                          10. [Half-Res Volumetric Pass] SDF Fire / Smoke / Glow (1/2 or 1/4 res)
                                          11. [Bilateral Upsample & Composite] Depth-aware composite over opaque scene
                                          12. [WBOIT Transparent Pass] Crisp transparents & sparks
                                          13. [2D UI Pass] Mesh2D + Text
```

---

## 3. Eight-Phase Implementation Roadmap

### Phase 1: Correctness, Compute Efficiency & Optional Compute Pipeline

**Goal:** Fix all existing MultiMesh bugs, unlock 32×–64× better compute shader occupancy, and decouple graphics-only MultiMeshes from compute pipelines.

**Concrete Changes:**
1. **Fix `Material` copy bug (`src/core/MultiMeshPackage.hpp:27`):**
   - Restore `material(instance.material)` in `MultiMeshMeshInstance` constructor and re-enable `texturesIds` initialization in `examples/main5.cpp:51`.
2. **Fix DGC preprocess buffer over-allocation (`src/core/MultiMeshPackage.hpp:680`):**
   - Change `memoryInfo.maxSequenceCount = MAX_MULTI_MESH_INSTANCES;` → `MAX_MULTI_MESHES;`.
3. **Fix compute workgroup size from `1` to `64`:**
   - Update `shader/multi_mesh_fire_move.comp` and `shader/multi_mesh_thomas_attraktor.comp` to `layout(local_size_x = 64, local_size_y = 1, local_size_z = 1) in;`.
   - Update `shader/multi_mesh_transfer.comp:142` and `shader/multi_mesh_cull.comp:108`:
     ```glsl
     uint groupsX = (mesh.size + 63u) / 64u;
     dispatchBuffers[nonuniformEXT(mesh.computePipeId)].commands[id] =
         IndirectDispatch(id, mesh.size, pc.deltaTime, groupsX, 1u, 1u);
     ```
4. **Make `computePipeId` optional (`INVALID_COMPUTE_PIPE = 0xFFFFFFFFu`):**
   - Add `MultiMeshMode` (`Static`, `CpuDynamic`, `GpuCompute`) to `Component::MultiMesh`, `Core::MultiMesh`, and `EcsRequest::CreateMultiMesh`.
   - In `MultiMeshPackage::createMultiMesh()`, only look up `computePipeEntity` when `mode == GpuCompute`. Store `computePipeId = INVALID_COMPUTE_PIPE` otherwise.
   - In `multi_mesh_transfer.comp` and `multi_mesh_cull.comp`, guard `dispatchBuffers[...]` writes with `if (mesh.computePipeId != 0xFFFFFFFFu)`.
   - In `MultiMeshPackage::createMultiMesh()`, allocate a **single** GPU buffer (not 2 ping-pong buffers) for `Static` MultiMeshes and set `meshInstanceBufferAddress[0] = meshInstanceBufferAddress[1] = addr`.

**Verification:**
- `examples/main4.cpp` (Thomas Attractor) and `examples/main5.cpp` (Fire) run identically with significantly lower compute pass GPU time in RenderDoc/Tracy.
- A new smoke test spawns a `Static` MultiMesh with `computePipeId = flecs::entity::null()` and renders without registering any compute pipeline.

---

### Phase 2: Zero-Copy Initialization & Optimized CPU-Driven MultiMesh Streaming

**Goal:** Eliminate the 5-copy upload chain and build a lock-free, minimal-copy streaming path for `CpuDynamic` MultiMeshes (CPU-simulated particles, dynamic foliage/props).

**Concrete Changes:**
1. **Zero-Copy Initial Payload (`Static` & `GpuCompute`):**
   - Replace `std::vector<Component::MultiMeshInstance> instances` in `EcsRequest::CreateMultiMesh` with `std::shared_ptr<const std::byte[]> payload` (or `std::shared_ptr<const std::vector<GpuInstance>>` / type-erased `MultiMeshUploadPayload { std::shared_ptr<const void> data; size_t byteSize; uint32_t count; uint32_t stride; }`).
   - Provide a builder helper `Lu::MultiMeshBuilder<T>` that constructs GPU-ready structs **directly** in a single contiguous allocation (zero intermediate `Component::MultiMeshInstance` → `Core::MultiMeshMeshInstance` conversion!).
   - Move `initialPayload` into `EcsRequest::CreateMultiMesh` and release it in `MultiMeshGpuModule` immediately after enqueueing (`multiMesh.initialPayload.reset()`).
   - Remove `MultiMeshData::transforms` from `MultiMeshPackage` completely! Once the upload completes, the render thread retains **0 bytes** of CPU instance data.
2. **Direct Staging-to-Device `vkCmdCopyBuffer` (Replacing `multi_mesh_transfer.comp` Bulk Copy):**
   - Replace `meshInstanceUploadBuffer` + compute scatter with a **per-frame persistently-mapped staging ring buffer** (`BufferInterface<std::byte>`, `HOST_VISIBLE | HOST_COHERENT | MAPPED`).
   - Copy payload bytes once (`memcpy` into mapped staging ring) → issue `vkCmdCopyBuffer` directly into `meshInstanceBufferArray[id]`.
   - For `Static` MultiMeshes: upload **once** (1 frame, not `MAX_FRAMES_IN_FLIGHT` frames!).
   - For `GpuCompute` MultiMeshes: upload once to buffer `[0]` and issue a fast GPU-side `vkCmdCopyBuffer` from `[0]` → `[1]` (or let the first compute pass initialize `[1]`).
   - Keep `multi_mesh_transfer.comp` *only* for updating the tiny 64-byte `MultiMesh` metadata & indirect draw/dispatch slots.
3. **Optimized `CpuDynamic` Streaming Path (No Compute Pipeline):**
   - Add `TripleBuffer<MultiMeshCpuUpdateBatch>` to `Core::WorldRenderBridge` (mirroring `transformTripleBuffer` and `skeletonPoseTripleBuffer`).
   - Each `CpuDynamic` entity owns a `Component::MultiMeshCpuBuffer` (or writes directly via `MultiMeshCpuWriter::map(entity)` into the back slot of the `TripleBuffer` for **true 0-copy CPU particle updates**).
   - Support **dirty-range partial updates** (`dirtyOffset`, `dirtyCount`) so updating 200 active particles out of 4,000 only copies `200 * stride` bytes over PCIe.
   - On `ReBAR` / `HOST_VISIBLE | DEVICE_LOCAL` GPUs (detected via VMA memory type flags), optionally allocate `CpuDynamic` per-frame buffers directly in `HOST_VISIBLE | DEVICE_LOCAL` memory so CPU writes go straight to VRAM with **zero staging buffer and zero `vkCmdCopyBuffer`**! Fall back cleanly to persistently-mapped staging + `vkCmdCopyBuffer` on non-ReBAR GPUs.
   - Lift the artificial `MAX_ECS_REQUEST_CREATE_MULTI_MESH_PER_FRAME = 5` bottleneck by budgeting uploads by **bytes per frame** (e.g., 16 MB/frame staging budget) instead of fixed entity count.

**Copy Count Comparison:**
- **Before:** 5 CPU copies + 2× PCIe uploads + compute scatter + permanent RAM retention.
- **After (`Static` / `GpuCompute`):** **1** `memcpy` into mapped staging → 1 DMA `vkCmdCopyBuffer` → 0 RAM retained.
- **After (`CpuDynamic`):** **0–1** copies (in-place write to `TripleBuffer`/ReBAR) → partial dirty-range DMA only.

---

### Phase 3: Compact Instance Layouts & Per-MultiMesh Parameter Buffers

**Goal:** Cut MultiMesh VRAM and memory bandwidth by **4×–5×** and eliminate the hack of stuffing particle/foliage state into `Material` fields.

**Concrete Changes:**
1. **Typed Compact Instance Layouts (aligned to 16 B, `std430`):**
   - **`FoliageInstance48` (48 bytes — 5.3× smaller than 256 B):**
     ```glsl
     struct FoliageInstance {
         vec4 posScale;      // xyz = local position, w = uniform height/scale
         vec4 rotBendPhase;  // x = yaw, y = tilt, z = widthScale, w = windPhase/seed
         vec4 colorAoType;   // rgb = tint variation, w = packed(ao, bladeType/lod)
     };
     ```
   - **`ParticleInstance64` (64 bytes — 4× smaller than 256 B):**
     ```glsl
     struct ParticleInstance {
         vec4 posSize;       // xyz = local position, w = current size
         vec4 velRoll;       // xyz = velocity (or anchor), w = roll angle
         vec4 ageLifeSeedClk;// x = age, y = life, z = seed, w = clock
         vec4 colorFlags;    // rgb = tint, w = packed(brightness, stretch, kind, flags/cycle)
     };
     ```
   - **`FullInstance128` (128 bytes — 2× smaller than 256 B):**
     - Store `mat3x4 model` (48 B, 3 rows — reconstruct 4th row `(0,0,0,1)` and normal matrix via `cofactor`/orthogonal inverse in vertex shader) + compact `Material` (80 B).
   - `MultiMeshPackage` allocates `BufferGpu<std::byte>` with `size = count * formatStride` and exposes `formatStride` in `Core::MultiMesh`. Shaders declare their matching `buffer_reference` struct (`ParticleInstance`, `FoliageInstance`, or `FullInstance`).
2. **Per-MultiMesh Parameter SSBO (`MultiMeshParamsBuffer`):**
   - Add a `SlotBuffer<MultiMeshParams>` (128 B or 256 B per `MultiMeshId`, indexed directly by `gl_DrawID` / `pc.multiMeshId`) bound to both `computeDescrSet` and `meshDescrSet`.
   - Allows runtime tweaking from ECS (wind strength/direction, flame height/intensity, emitter radius, grass blade stiffness, LOD distances) **without recreating buffers or recompiling shaders**.

**Verification:**
- 100,000 `FoliageInstance48` instances consume **4.8 MB** total VRAM (single static buffer) vs. **51.2 MB** previously (>10× VRAM reduction!).
- Port `multi_mesh_fire_move.comp` and `multi_mesh_fire.vert` to `ParticleInstance64` + `MultiMeshParams`.

---

### Phase 4: Descriptor Set Parity, Opaque Depth Prepass & Soft Particles

**Goal:** Give MultiMesh shaders the exact same world-class rendering capabilities as `MeshPackage` (real tiled lighting, bindless textures, depth prepass, and soft-particle depth reading).

**Concrete Changes:**
1. **Upgrade `MultiMeshPackage::meshDescrSet` to match `MeshPackage`:**
   - Pass `LightPackage&`, `TexturePackage&`, and `DepthMaps&` into `MultiMeshPackage` constructor (in `RenderScene.cpp`).
   - Bindings:
     - `0`: `CameraBuffer` (UBO, vert + frag)
     - `1`: `LightCountBuffer` (UBO, frag)
     - `2`: `LightBuffer` (SSBO, frag)
     - `3`: `LightIndicesBuffer` (SSBO, frag — tiled light culling!)
     - `4`: `ParentTransformBuffer` (SSBO, vert + frag)
     - `5`: `MultiMeshBuffer` (SSBO, vert + frag)
     - `6`: `MultiMeshParamsBuffer` (SSBO, vert + frag)
     - `7`: `TextureArray` (`sampler2D[]`, bindless textures, frag)
     - `8`: `SceneDepthMap` (`sampler2D` from `depthMaps.images[frameIndex]`, frag — for soft particles & volumetric depth intersection)
     - `9`: `Noise3DTexture` (`sampler3D`, frag — shared tileable 3D noise bank from Phase 6)
   - Wire `p.multiMesh.updateDescriptorSetWrites(frameIndex)` into `RenderScene.cpp:277` whenever `texturesChanged` is true.
2. **Opaque MultiMesh Depth Prepass:**
   - Add `MultiMeshPackage::depth(frameIndex, geometry, cmd)` (mirroring `MeshPackage::depth`) for opaque MultiMesh pipelines flagged with `castDepthPrepass = true`.
   - Call `p.multiMesh.depth(frameIndex, p.meshGeometry, cmd)` inside `RenderScene::beginDepthPrepass` (`RenderScene.cpp:389-392`).
   - Result: grass fields, rocks, and instanced props participate in early-Z rejection AND tiled light culling.
3. **Update `multi_mesh_basic.frag`:**
   - Remove the hardcoded directional light and evaluate real scene lights from `LightBuffer` + `LightIndicesBuffer` + bindless albedo/normal/roughness textures.

---

### Phase 5: Chunk-Level Distance Culling, Zero-Overhead Density Thinning & Screen-Space Budgeting

**Goal:** Scale MultiMesh to **100,000+ instances** (e.g., dense grass meadows) while keeping `multi_mesh_cull.comp` at **1 thread per MultiMesh** — avoiding per-instance GPU culling, compaction buffers, atomic contention, and vertex-fetch indirection.

> **Why no per-instance GPU culling or multi-level LOD here?**
> - Spatial chunking (e.g., 16m × 16m grass chunks) already lets chunk-sphere culling reject 70–85% of off-screen geometry in a few microseconds; for chunks straddling the frustum edge, hardware viewport clipping is cheaper than an extra per-instance compute pass + compaction barrier + indirection buffer.
> - **Multi-level mesh LOD** (swapping `meshIdLod0` / `meshIdLod1`) is intentionally deferred so `Mesh` and `MultiMesh` can share one unified LOD architecture in `GeometryPackage` later.

**Concrete Changes (All inside the existing 1-thread-per-MultiMesh `multi_mesh_cull.comp`):**
1. **Max Draw Distance Culling:**
   - Read `maxDrawDist` from `MultiMeshParams`. If `distToChunk - cullSphere.w > maxDrawDist`, set `drawCmd.instanceCount = 0` and skip compute dispatch (`dispatchX = 0`).
2. **Zero-Compute-Overhead Distance Density Thinning (Random-Order Prefix Trick):**
   - Store static foliage instances inside each chunk in **shuffled/random spatial order** at creation time (one-time CPU cost).
   - In `multi_mesh_cull.comp`, compute a smooth density factor `float density = 1.0 - smoothstep(thinStartDist, maxDrawDist, distToChunk)` and write:
     ```glsl
     uint activeCount = max(minInstances, uint(float(mesh.size) * density));
     drawBuffers[nonuniformEXT(mesh.pipelineId)].commands[id].instanceCount = activeCount;
     ```
   - Pass `density` (or `widthCompensation = mix(1.0, 1.6, 1.0 - density)`) via `Core::MultiMesh` / shader buffer so surviving distant blades subtly widen to preserve visual coverage—cutting distant triangle count by 60–80% with **zero per-instance compute work**.
3. **Screen-Space Projected Coverage (for Phase 7 Fire Overdraw Budgeting):**
   - Compute `projectedRadiusPx` of `cullSphere` on screen in the same 1-thread-per-MultiMesh shader and use it to throttle close-up particle `instanceCount` with automatic opacity compensation.

**Verification:**
- A 100,000-blade chunked grass field culls off-screen chunks and smoothly thins distant chunks in **<0.02 ms** compute time (single `multi_mesh_cull.comp` dispatch, 0 extra buffers).

---

### Phase 6: Half-Resolution Volumetric Pass & Shared 3D Noise Texture Bank

**Goal:** Build the reusable renderer infrastructure that eliminates fill-rate bottlenecks for *all* volumetric/SDF effects (fire, smoke, fog, spell clouds, explosions).

**Concrete Changes:**
1. **Shared Pre-Baked 3D Noise Texture Bank (`Noise3DPackage` or inside `TexturePackage`):**
   - At renderer startup (once, ~5 ms via a one-shot compute shader `generate_noise3d.comp`), bake a tileable **128³ `VK_FORMAT_R8G8B8A8_UNORM`** `VK_IMAGE_TYPE_3D` texture (8 MB VRAM, `VK_FILTER_LINEAR`, `VK_SAMPLER_ADDRESS_MODE_REPEAT`):
     - **R:** Tileable 3D Perlin/Value noise (low frequency)
     - **G:** 3-octave tileable FBM (medium/high detail)
     - **B:** High-frequency turbulent ridge/streak noise
     - **A:** Worley / cellular noise (great for billowy smoke, embers, and magical energy)
   - Replacing `noise3()` / `fbm3()` ALU loops (56 `hash13` calls) with 2–3 hardware trilinear `texture(noise3D, uvw)` fetches cuts fragment shader ALU cost by **15×–30×** with zero visual degradation!
2. **Half-Resolution / Quarter-Resolution Offscreen Volumetric Pass (`VolumetricPackage`, modeled on `OitPackage`):**
   - Create a dedicated offscreen color target `volumetricColorImages[MAX_FRAMES_IN_FLIGHT]` at **`ceil(width / 2) × ceil(height / 2)`** (configurable ½-res or ¼-res, `VK_FORMAT_R16G16B16A16_SFLOAT` for HDR fire emission, `VK_SAMPLE_COUNT_1_BIT` — **no MSAA!**) plus a half-res linearized min/max depth buffer downsampled from `depthMaps`.
   - Allow MultiMesh pipelines to opt into this pass via `GraphicsPipelineConfig::renderPass = MultiMeshRenderPass::HalfResVolumetric` (blending `ONE`, `ONE_MINUS_SRC_ALPHA` for premultiplied fire/smoke).
   - **Depth-Aware Bilateral Upsample & Composite Pass (`volumetric_upsample.frag`):**
     - Full-screen triangle pass that reads the 4 nearest half-res texels + full-res `depthMap`, weights samples by depth similarity (`exp(-abs(depthFull - depthHalf) * sharpness)`), and composites premultiplied over the opaque scene.
     - Prevents haloing around foreground geometry (like the campfire logs in `main5.cpp`!) while cutting fire/smoke fill-rate by **4× (half-res) to 16× (quarter-res)** — and **16×–64×** compared to 4× MSAA!

---

### Phase 7: General, Constant-FPS Realistic SDF Fire & Volumetric VFX System

**Goal:** Deliver a general, reusable SDF fire/volumetric framework in LuEngine that looks as good or better than `examples/main5.cpp` while maintaining **rock-solid, constant FPS even when the camera is 10 cm from or inside the fire**.

LuEngine will support **two complementary general SDF techniques** sharing the same `FirePreset` / `MultiMeshParams` and 3D noise texture:

#### Technique A — Overdraw-Budgeted SDF Billboard Particles (General MultiMesh VFX)
For upgrading `main5.cpp` and supporting general procedural SDF particle systems (fire, smoke, dust, magic, explosions):
1. **Replace ALU `noise3`/`fbm3` with `texture(noise3D, ...)`:** Cuts per-fragment math by ~20×.
2. **Vertex-Shader Degenerate Collapse (`multi_mesh_fire.vert`):**
   - If `nearFade <= 0.005 || alpha <= 0.005 || size <= 0.001`, output `gl_Position = vec4(2.0, 2.0, 2.0, 1.0)` (clipped triangle → **0 fragments rasterized!**).
   - Also clamp maximum projected billboard screen radius in clip space so a single particle can never cover 100% of the screen unnecessarily.
3. **Screen-Space Overdraw Budgeting (Adaptive Instance Decimation + Opacity Compensation):**
   - In `multi_mesh_cull.comp`, compute the emitter's projected screen coverage `coverage = clamp(projectedRadiusPx / (0.5 * screenHeight), 0.0, 1.0)`.
   - Dynamically scale active drawn instances `N_active = clamp(uint(N_base / (1.0 + K * coverage * coverage)), N_min, N_base)` (e.g., 160 blades at medium distance → smoothly throttles down to 28–40 when filling the screen).
   - Pass `opacityBoost = float(N_base) / float(N_active)` into the fragment shader. Because premultiplied "over" blending averages overlapping temperatures (as noted in `multi_mesh_fire.frag:225-229`), compensating opacity preserves visual richness while capping worst-case overdraw at **O(1)**!
4. **Render Flame, Smoke & Glow in the Phase 6 Half-Res Volumetric Pass** with soft-particle depth fade (`smoothstep(0.0, softFadeDist, sceneDepth - fragDepth)`) so flames and smoke smoothly hug logs and terrain without harsh intersection lines. Keep tiny **Sparks** at full-res (negligible fill-rate, crisp bright streaks).
5. **Early-Out Before Detail Sampling:** Reject fragments outside the coarse radial/height bounding envelope before doing any secondary noise or `fireRamp` math.

#### Technique B — Instanced Single-Proxy Volumetric SDF Raymarching (True 1× Overdraw Fire!)
For the **highest-quality, zero-overdraw-spike close-up fire** (campfires, torches, braziers, furnaces, portals):
1. **Single Bounding Proxy Geometry:** Each fire is a single inverted bounding box/cylinder (12 triangles, front-face culled so it renders seamlessly even when the camera enters the volume!). Because it uses `MultiMesh`, **100 torches or campfires render in 1 indirect draw call**.
2. **Bounded Adaptive Raymarching in Half-Res Volumetric Pass (`multi_mesh_volumetric_fire.frag`):**
   - Transform camera ray into fire-local space using `inverse(parent.model)`.
   - Intersect ray with the local bounding box `[tMin, tMax]`; clamp `tMax` against the linearized scene `depthMap` so logs/walls naturally occlude the fire!
   - March **24–36 steps** (jittered with Interleaved Gradient Noise to eliminate banding) evaluating the **exact same whole-fire 3D SDF volume + 3D noise texture**:
     - Sample `noise3D` (2 hardware fetches per step) for upward-advected flame warp, tongue streaks, and density.
     - Accumulate premultiplied emission + transmittance (`transmittance *= 1.0 - stepAlpha`).
     - **Early Ray Termination:** `if (transmittance < 0.02) break;` — dense hot cores terminate in ~8–12 steps!
   - **Why FPS NEVER drops close-up:** Even when the fire fills 100% of the screen, each half-res pixel executes **at most 1 ray** (1× overdraw, never 334×!) with a hard-capped step budget (~0.4–0.8 ms total at 1080p/1440p).
3. **Reusable `Lu::Module::FireVfx` ECS Module:**
   - Single declarative component `Lu::Component::FireEmitter` (preset: `Campfire`, `Torch`, `Bonfire`, `Brazier`, `MagicFlame`; scale, intensity, wind sensitivity, `useRaymarchedCore = true`, `enablePointLight = true`).
   - Automatically spawns:
     1. Volumetric SDF flame core (Raymarched proxy or Overdraw-Budgeted MultiMesh),
     2. Budgeted half-res SDF smoke MultiMesh,
     3. Full-res GPU-simulated spark/ember MultiMesh,
     4. Optional flickering `Lu::Component::PointLight` synced to the same fire clock so surrounding logs, grass, and characters receive dynamic warm light!

**Close-Up Performance Comparison (1600×1000, Camera at 0.5 m from Fire):**

| Metric | Current `main5.cpp` | Phase 6+7 (Technique A: Budgeted Billboards) | Phase 6+7 (Technique B: Raymarched Core + Sparks) |
|--------|---------------------|----------------------------------------------|---------------------------------------------------|
| Render Resolution | Full-Res (1.6M px) + MSAA | Half-Res (0.4M px, 1× MSAA) | Half-Res (0.4M px, 1× MSAA) |
| Worst-Case Overdraw | ~334× | ~24–32× (strictly capped) | **1×** (core) + ~8× (smoke) |
| Noise Cost / Sample | 56 `hash13` ALU ops | 2–3 HW `sampler3D` fetches | 2 HW `sampler3D` fetches |
| Total Fragment Work | **~534M heavy frags** | **~10M light frags (~50× less)** | **~0.4M rays (~100×+ less)** |
| Close-Up FPS Behavior | Severe collapse | Smooth, bounded | **Flat / constant at any distance** |

---

### Phase 8: Production-Quality Realistic Grass & Foliage System

**Goal:** Leverage Phases 1–5 to ship a reusable, high-performance realistic grass system (`Lu::Module::Grass` + `examples/grass_demo.cpp`).

**Concrete Changes:**
1. **Chunked `Static` MultiMesh Architecture (`Lu::Component::GrassField`):**
   - Partition terrain into spatial chunks (e.g., 16m × 16m or 32m × 32m), each backed by a **single `MultiMeshMode::Static` + `FoliageInstance48`** MultiMesh (0 compute simulation overhead, 0 per-frame CPU uploads!).
   - Placement helper (`GrassScatterer`) samples `TerrainChunk` heightfields (or arbitrary mesh surfaces / splatmaps), writing `FoliageInstance48` directly into a zero-copy `MultiMeshUploadPayload` with Poisson-disk / jittered-grid distribution, slope filtering, and clumping.
2. **Procedural Curved Grass Blade Geometry:**
   - Tapered, gently arched 4–5 segment blade mesh (~7–9 triangles) with `uv.y ∈ [0, 1]` from root to tip (no alpha-test `discard`).
   - Paired with Phase 5's chunk-level `instanceCount` density thinning (and ready to plug into the future unified `Mesh` + `MultiMesh` LOD system for lower-poly far blades).
3. **Vertex Shader Wind & Interactive Trampling (`multi_mesh_grass.vert`):**
   - **Multi-frequency GPU wind:** Sample the shared 3D/2D wind noise texture in world XZ scrolled by `camera.time * windDir`, bending blades quadratically by `uv.y * uv.y` (roots stay planted, tips sway naturally) with per-blade phase variation (`rotBendPhase.w`).
   - **Character/Entity Trampling:** Bind a tiny `TramplerBuffer` (up to 32 active `vec4(worldPos, radius)` capsules/spheres from player/NPCs/physics entities) — blades within radius bend smoothly away from the trampler and spring back.
   - **View-space thickening:** Slightly widen blades when viewed edge-on (`abs(dot(bladeRight, viewDir))`) so blades never shimmer into sub-pixel aliasing.
4. **Realistic Grass Shading (`multi_mesh_grass.frag`):**
   - **Root-to-tip color & AO gradient:** Darken roots (`mix(0.25, 1.0, uv.y)`) to ground the grass visually without expensive SSAO; blend base color slightly toward terrain ground color at the root.
   - **Subsurface Scattering / Translucency:** Add view-dependent backlighting (`pow(max(dot(viewDir, -lightDir), 0.0), 4.0) * uv.y * translucencyColor`) using real `LightBuffer` lights from Phase 4!
   - **Smooth Normal Blending:** Blend blade normal slightly toward terrain up-normal at the root and curved tangent at the tip for soft, non-noisy specular highlights.
   - **Full Opaque Depth Prepass:** Zero alpha-test overdraw (geometry-based tapered blades require no `discard`!), achieving maximum Hi-Z and tiled lighting efficiency.

---

## 4. Implementation Summary Matrix

| Phase | Title | Primary Files Touched | Key Outcome |
|-------|-------|-----------------------|-------------|
| **1** | Correctness, Occupancy & Optional Compute | `MultiMeshPackage.hpp`, `MultiMesh.hpp`, `multi_mesh_cull.comp`, `multi_mesh_transfer.comp`, `multi_mesh_fire_move.comp` | Fixes `material` copy & DGC sizing bugs; 64-wide compute warps; `Static` & `CpuDynamic` need no compute pipeline |
| **2** | Zero-Copy Uploads & CPU-Driven Streaming | `MultiMeshPackage.hpp`, `MultiMeshGpuModule.hpp`, `Channel.hpp`, `WorldRenderBridge.hpp`, `RenderScene.cpp` | Eliminates 5-copy chain; single static buffer; `TripleBuffer` + dirty-range DMA / ReBAR for CPU movement |
| **3** | Compact Instance Layouts & `MultiMeshParams` | `MultiMeshInstance.hpp`, `MultiMeshPackage.hpp`, `MultiMesh.hpp`, `multi_mesh_*.{vert,comp}` | 48 B foliage & 64 B particle structs (4–5× less VRAM/bandwidth); clean per-MultiMesh shader params |
| **4** | Descriptor Parity & Depth Prepass | `MultiMeshPackage.hpp`, `RenderScene.cpp`, `multi_mesh_basic.{vert,frag}` | Real tiled lights, bindless textures, `depthMap` soft particles, opaque MultiMesh depth prepass |
| **5** | Chunk Culling, Density Thinning & Budgeting | `MultiMeshPackage.hpp`, `multi_mesh_cull.comp` | 1-thread/chunk max-distance culling, random-order `instanceCount` density thinning & screen-coverage budgeting (no per-instance compute); multi-level LOD deferred to unified `Mesh`/`MultiMesh` LOD |
| **6** | Half-Res Volumetric Pass & 3D Noise Bank | `VolumetricPackage.hpp` (new), `Noise3DPackage.hpp` (new), `RenderScene.cpp`, `volumetric_upsample.frag` | 4×–16× fill-rate savings via bilateral-upsampled half-res pass; 15×–30× faster hardware 3D noise |
| **7** | General Constant-FPS SDF Fire Framework | `FireVfxModule.hpp` (new), `multi_mesh_volumetric_fire.frag`, `multi_mesh_fire*.{vert,frag}`, `examples/main5.cpp` | Fixes close-up FPS drop via overdraw budgeting + 1× overdraw instanced volumetric SDF raymarching |
| **8** | Realistic Grass & Foliage System | `GrassModule.hpp` (new), `multi_mesh_grass.{vert,frag}`, `examples/grass_demo.cpp` | 100k+ blade meadows at 120+ FPS with GPU wind, character trampling, translucency & density thinning |
