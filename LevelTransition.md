# LuEngine Level Transition & Dual-World Architecture Plan (`LevelTransition.md`)

This document is the 8-phase engineering blueprint for adding **seamless, non-stuttering Level Transitions**, a **4-Thread Dual-World (Game + Loading) Architecture**, **Explicit Module Lifecycle Control**, and **100% `EcsRequest`-Driven Resource Registration & Unregistration** to **LuEngine**.

It is grounded directly in LuEngine's current architecture (`src/app/App.hpp`, `src/core/Renderer.hpp/.cpp`, `src/core/Channel.hpp`, `src/core/TripleBuffers.hpp`, `src/core/AssetManager.hpp`, `src/core/Buffer.hpp`, `src/core/*Package.hpp`, and Flecs 4.1 modules).

---

## 1. Architectural Vision & Core Invariants

### 1.1 Minimal Entry Point (`int main()`)
All GPU resources (pipelines, textures, 3D/2D/skeleton geometries, fonts, skeleton assets) are registered and unregistered via `EcsRequest` from ECS code rather than pre-`run()` `App::register*` calls. Application startup collapses to:

```cpp
int main() {
    Lu::App("MyGame", false, 1600, 900)
        .setLoadingSceneConfig(Lu::Core::RenderSceneConfig::LoadingPreset())
        .importModule<MyStartModule>()
        .importLoadingModule<MyLoadingModule>()
        .run();
}
```
*(Existing `App::register*` methods can be kept as thin compatibility wrappers forwarding to `EcsRequest` so existing `examples/` continue compiling while migrating.)*

### 1.2 The 4-Thread Dual-World Runtime
The `Renderer` orchestrates **two completely independent `RenderScene` instances** (`gameScene` and `loadingScene`) — each with its own vertex/index/info/transform/texture/font/mesh/skeleton/2D buffers, descriptor pool, `Channel`, and `TripleBuffer`s — paired with **two independent `flecs::world` instances** (`gameWorld` and `loadingWorld`).

```mermaid
flowchart LR
    subgraph ECS_Threads ["ECS Threads (2)"]
        GE["Game ECS Thread\n(OutOfEcsLambdas + gameWorld.progress)"]
        LE["Loading ECS Thread\n(OutOfEcsLambdas + loadingWorld.progress)"]
    end

    subgraph Bridges ["Per-World Render Bridges"]
        GB["Game WorldRenderBridge\n(Channel + 4 TripleBuffers + AnimLib + FontMetrics)"]
        LB["Loading WorldRenderBridge\n(Channel + 4 TripleBuffers + AnimLib + FontMetrics)"]
    end

    subgraph Render_Threads ["Renderer-Owned Threads (2)"]
        AR["Active Render Thread (Main/GLFW)\nSwapchain + Input + Active Scene\nprocessEcsRequests() + recordFullFrame() + submit()"]
        BR["Background Render Worker Thread\nInactive Scene ONLY\nprocessEcsRequests() + recordUploadsOnly() + submitUploads()"]
    end

    GE --> GB
    LE --> LB
    GB <-->|"Mode == Game: Active\nMode == Loading: Background"| AR
    GB <-->|"Background Uploads"| BR
    LB <-->|"Mode == Loading: Active\nMode == Game: Parked/Background"| AR
    LB <-->|"Background Uploads"| BR
```

**Why 4 threads?**
- While `RenderMode::Loading` is active:
  - **Loading ECS Thread** + **Active Render Thread** run the Loading World at full, silky-smooth framerate (3D scenes, skinned animations, SDF UI, progress bars, input).
  - **Game ECS Thread** executes heavy CPU work inside its out-of-ECS lambdas (explicitly unloading Level N, importing `LevelNPlus1Module`, parsing Assimp GLTFs, rasterizing fonts, baking Recast NavMeshes) without ever stalling the Loading World.
  - **Background Render Worker Thread** continuously drains `gameScene`'s `Channel` and submits GPU transfer/staging uploads (`recordUploadsOnly`) so every texture, vertex/index buffer, pipeline, skeleton, and `MultiMesh` is **already resident on the GPU** before switching back to `RenderMode::Game`.
- The final switch from `Loading` -> `Game` is a single atomic swap at a frame boundary: **instant, zero-hitch transition**.

### 1.3 Non-Negotiable Design Rules
1. **Explicit Unload / Keep / Import (Zero Implicit Destruction):** Transition lambdas explicitly code which Level N modules/scopes/entities/assets to tear down, which persistent modules/entities to keep, and which Level N+1 modules to `world.import<...>()`. The engine never implicitly destroys `gameWorld` behind the developer's back.
2. **Single-Owner `RenderScene` Invariant:** At any instant, a `RenderScene` is accessed by *at most one* render thread (either Active Render Thread or Background Render Worker). Mode switches execute a clean fence-synchronized handoff at the frame boundary.
3. **Vulkan External Synchronization:** Shared `Lu::Core::vkQueue` submissions (`vkQueueSubmit` / `vkQueuePresentKHR`) are guarded by `vkQueueMutex`. Each `RenderScene` owns its own `VkDescriptorPool` and `Command` pools so descriptor/command operations never contend.
4. **Deferred GPU Destruction:** Unregistering a GPU resource never calls `vkDestroy*` / `vmaDestroy*` mid-frame; resources enter the `RenderScene`'s per-frame-in-flight `DeferredDeletionQueue` and are freed only after `waitForFence()` guarantees the GPU is done reading them.
5. **Subsystem Scope:** Full 3D, 2D, UI, Skeleton/Animation, and Input parity in both worlds. `Physics` (Jolt), `Navigation` (Recast/Detour), and `AI` remain Game-world-only with explicit reset helpers callable during transitions.
6. **Decoupled General-Purpose `OutOfEcsLambdas`:** The per-world `OutOfEcsLambdas` queue is completely independent of `RenderMode::Loading` and level transitions. Any system or observer in either world can enqueue out-of-ECS lambdas during normal runtime (e.g., importing an `EnemySpawningModule`, boss-phase module, or dynamic encounter on the fly) without triggering a loading screen or mode switch.
7. **Strict ECS-to-Renderer Isolation (Delete `AssetManager`):** `Core::AssetManager` / `Core::GetAssetManager()` (and any raw `Renderer*` access from ECS or game code) is completely removed. **All** communication from ECS/game code to the render thread flows exclusively through `EcsRequest` on `WorldRenderBridge::channel` (plus the 4 per-frame `TripleBuffer`s for transforms and skeleton poses). `Renderer` exposes no public `create*()` resource-mutation methods.

---

## 2. Implementation Roadmap (8 Phases)

---

### Phase 1: Per-World `WorldRenderBridge` & De-Globalizing Channels, TripleBuffers, Animation & Input `[DONE]`
**Goal:** Eliminate process-wide rendering/ECS singletons so every existing LuEngine ECS module (`TransformGpu`, `Mesh`, `Skeleton`, `AnimationStateMachine`, `UIModule`, `Text2D`, `Mesh2D`, `InputState`, cameras) works identically in *both* `gameWorld` and `loadingWorld` with zero code duplication.

#### Key Files Affected
- **New:** `src/core/WorldRenderBridge.hpp`
- **Modify:** `src/core/Channel.hpp`, `src/core/TripleBuffers.hpp`, `src/core/AnimationLibrary.hpp`, `src/core/InputChannel.hpp`
- **Modify (module lookups):** `src/core/modul/*.hpp`, `src/core/component/Mesh.hpp`, `src/core/component/Skeleton.hpp`, `src/core/component/AnimationStateMachine.hpp`, `src/core/component/InputState.hpp`, `src/component/CharacterCamera.hpp`, `src/component/FlyingCamera.hpp`

#### Concrete Tasks
1. **Create `Lu::Core::WorldRenderBridge`:**
   - Bundles all per-world ECS-to-Renderer communication and CPU-side render state:
     - `Channel channel;`
     - `TripleBuffer<std::vector<EcsRequest::UpdateTransform>> transformTripleBuffer;`
     - `TripleBuffer<std::vector<EcsRequest::UpdateMeshTransform>> meshTransformTripleBuffer;`
     - `TripleBuffer<std::vector<EcsRequest::UpdateTransform2D>> transform2DTripleBuffer;`
     - `TripleBuffer<SkeletonPoseSnapshot> skeletonPoseTripleBuffer;`
     - `AnimationLibrary animationLibrary;`
     - `InputChannel inputChannel;`
     - `WorldActionQueue worldActions;` (detailed in Phase 6)
     - `WorldRole role;` (`Game` or `Loading`)
2. **Attach to Flecs World as a Singleton:**
   - Define `struct WorldBridgeRef { Core::WorldRenderBridge* bridge{nullptr}; };`
   - Register it on each `flecs::world` at startup (`world.set<WorldBridgeRef>({&bridge})`).
   - Provide clean accessors: `Lu::GetChannel(world)`, `Lu::Core::GetBridge(world)`, `Lu::Core::GetAnimationLibrary(world)`.
   - *(Optionally retain a thread-local `activeThreadBridge` pointer set by each ECS thread before `world.progress()`, so legacy parameterless `GetChannel()` calls still route to the correct world during incremental migration!)*
3. **Update Core Modules & Packages:**
   - Update `TransformPackage::updateTransforms()`, `Transform2DPackage::updateTransforms()`, and `SkeletonPackage::updatePoses()` to read from their owning `RenderScene`'s `WorldRenderBridge&` instead of global `Get*TripleBuffer()`.
   - Update `InputState` module to drain `GetBridge(world).inputChannel`.
4. **Input Routing on Active Mode:**
   - In `Core::Input` (GLFW callbacks), push events into `activeMode == Game ? gameBridge.inputChannel : loadingBridge.inputChannel`.
   - On mode switch, inject synthetic `Release` events (or clear held key/mouse bitsets in `InputState`) for the world losing focus so keys held during a transition never get stuck.

**Exit Criteria:** Existing single-world examples compile and run identically using `gameWorld` + `gameBridge`, with zero calls to global `GetChannel()` or global `Get*TripleBuffer()` inside `Renderer` packages.

---

### Phase 2: CPU-Side Font Rasterization & Thread-Safe `FontMetricsRegistry` `[DONE]`
**Goal:** Break the direct synchronous `ECS -> Renderer::measureText()` dependency so UI layout works immediately in both worlds after an asynchronous `EcsRequest::RegisterFont`, with zero cross-thread data races on `FontPackage`.

#### Why This Is Necessary
Currently, `UIButtonModule`, `UILabelModule`, `UITextInputModule`, `UIMultiLineTextFieldModule`, `UIToastStackModule`, `UIToggleModule`, `UITooltipModule`, and `UIWindowModule` call `Core::GetAssetManager().measureText(...)`, which calls `renderer->measureText(...)` -> `FontPackage::measureText(...)`. Once font registration is asynchronous via `EcsRequest` and two worlds run concurrently, reading `FontPackage` from ECS threads is both a data race and returns fallback metrics until the renderer drains the queue.

#### Key Files Affected
- **New:** `src/core/FontMetricsRegistry.hpp`
- **Modify:** `src/core/FontAtlas.hpp/.cpp`, `src/core/FontPackage.hpp/.cpp`, `src/core/WorldRenderBridge.hpp`, `src/core/AssetManager.hpp`

#### Concrete Tasks
1. **Move FreeType Rasterization to a Pure CPU Helper:**
   - Extract `FontAtlasBuilder::build(const FontConfig& config)` (thread-safe FreeType wrapper with mutex or per-call `FT_Library`) returning `{ FontData metrics, TextureCpu atlasPixels }`.
2. **Add `FontMetricsRegistry` to `WorldRenderBridge`:**
   - Stores `std::unordered_map<flecs::entity_t, std::shared_ptr<const FontData>>` protected by `std::shared_mutex` (or written only on that world's ECS thread / out-of-ECS lambda).
   - Supports `registerFontMetrics(entity, fontData)`, `unregisterFontMetrics(entity)`, and `measureText(entity, text, size, lineSpacing, maxWidth)`.
3. **Update `registerFont` Flow:**
   - `Lu::Assets::registerFont(world, config)` rasterizes the font on the calling ECS thread, immediately inserts `FontData` into `GetBridge(world).fontMetrics`, and sends `EcsRequest::RegisterFont{ fontEntity, atlasEntity, std::move(fontData), std::move(atlasPixels) }` over `GetChannel(world)`.
   - `FontPackage::createFont(...)` on the render thread simply uploads the pre-rasterized `atlasPixels` into `TexturePackage` and stores the `FontData` copy — **no FreeType work on the render thread!**
4. **Update UI Modules:**
   - Replace every `Core::GetAssetManager().measureText(...)` call across `UIButtonModule`, `UILabelModule`, `UIMultiLineTextFieldModule`, `UITextInputModule`, `UIToastStackModule`, `UIToggleModule`, `UITooltipModule`, and `UIWindowModule` with `Lu::MeasureText(world, fontEntity, ...)` backed by `GetBridge(world).fontMetrics`. Remove `Renderer::measureText()`.

**Exit Criteria:** All UI examples (`main28.x`, `lu_strategy_demo`) measure text purely via `WorldRenderBridge::fontMetrics`; `Renderer::measureText()` is removed.

---

### Phase 3: Full Resource Registration & Unregistration via `EcsRequest` + Deferred GPU Deletion `[DONE]`
**Goal:** Make every GPU resource creatable *and* destroyable via `EcsRequest`, with leak-free slot reuse and GPU-fence-safe deferred destruction.

#### Key Files Affected
- **Remove:** `src/core/AssetManager.hpp` (deleted — no global `AssetManager` or `Renderer*` handle anywhere in ECS code)
- **New:** `src/core/DeferredDeletionQueue.hpp`, `src/core/ResourceHelpers.hpp`, `src/core/ModelLoader.hpp`
- **Modify:** `src/core/Channel.hpp`, `src/core/Buffer.hpp`, `src/core/GeometryPackage.hpp`, `src/core/TexturePackage.hpp`, `src/core/FontPackage.hpp/.cpp`, `src/core/MeshPackage.hpp`, `src/core/MultiMeshPackage.hpp`, `src/core/SkeletonPackage.hpp`, `src/core/Mesh2DPackage.hpp`, `src/core/TextPackage.hpp`, `src/core/Renderer.hpp/.cpp`, `src/module/UIThemeModule.hpp`, `src/ai/AIDebugModule.hpp`, `src/navigation/NavDebugModule.hpp`, `src/physics/PhysicsDebugModule.hpp`, `src/app/App.hpp`

#### Concrete Tasks
1. **Expand `EcsRequest::EcsRequest` Variant (`Channel.hpp`):**
   Add symmetric `Register*` / `Unregister*` requests:
   - **Geometries:**
     - `RegisterMeshGeometry { entity, std::vector<Vertex::Mesh> vertices, std::vector<uint32_t> indices }` / `UnregisterMeshGeometry { entity }`
     - `RegisterMesh2DGeometry { entity, std::vector<Vertex::Vertex2D> vertices, std::vector<uint32_t> indices }` / `UnregisterMesh2DGeometry { entity }`
     - `RegisterSkeletonGeometry { entity, std::vector<Vertex::Skeleton> vertices, std::vector<uint32_t> indices }` / `UnregisterSkeletonGeometry { entity }`
   - **Textures & Fonts:**
     - `RegisterTexture { entity, TextureCpu cpuTexture }` (decode `filePath` via `stbi_load` on the ECS thread before sending so disk I/O never stalls the render thread!) / `UnregisterTexture { entity }`
     - `RegisterFont { fontEntity, atlasEntity, std::shared_ptr<const FontData> fontData, TextureCpu atlasPixels }` / `UnregisterFont { fontEntity, atlasEntity }`
   - **Skeletons:**
     - `RegisterSkeletonAsset { entity, SkeletonAsset asset }` / `UnregisterSkeletonAsset { entity }`
   - **Pipelines:**
     - `RegisterMeshPipe` / `RegisterTransparentMeshPipe` / `UnregisterMeshPipe`
     - `RegisterSkeletonPipe` / `RegisterTransparentSkeletonPipe` / `UnregisterSkeletonPipe`
     - `RegisterMultiMeshPipe` / `RegisterTransparentMultiMeshPipe` / `RegisterMultiMeshComputePipe` / `UnregisterMultiMeshPipe` / `UnregisterMultiMeshComputePipe`
     - `RegisterMesh2DPipe` / `RegisterTransparentMesh2DPipe` / `UnregisterMesh2DPipe`
     - `RegisterFontPipe` / `UnregisterFontPipe`
   - **Synchronization:**
     - `LoadingBarrier { uint64_t token }` (processed in FIFO order after all preceding requests and `pendingMultiMeshCreates` finish!)
2. **Implement `DeferredDeletionQueue`:**
   - Stores `std::array<std::vector<std::function<void()>>, MAX_FRAMES_IN_FLIGHT> queues;`.
   - `enqueue(frameIndex, fn)` defers destruction of `std::shared_ptr<Texture>`, `VkPipeline`, `VkPipelineLayout`, etc.
   - `flush(frameIndex)` runs right after `command[frameIndex].waitForFence()`.
   - When a scene is in background upload mode, `flush()` runs right after its upload command fence completes.
3. **Implement `remove*` / `destroy*` in Every GPU Package:**
   - **`GeometryPackage<Vertex>`:** Track `{ VertexRange, IndexRange }` per `GeometryInfoId`. On `removeGeometry(entity)`: call `vertexBuffer.free(vRange)`, `indexBuffer.free(iRange)`, `infoBuffer.free(infoId)`, erase from `entityToGeometryInfoId`, and remove any un-uploaded entry still in `pendingGeometryCopies`. (Note: `BufferRanges::free()` with coalescing already exists in `src/core/Buffer.hpp`!) Also update `copy()` to handle dirty/reused `infoId`s instead of monotonic `uploadedGeometryInfoCount`.
   - **`TexturePackage`:** Maintain a free-list (`std::vector<TextureId> freeIds`) instead of monotonic `textureCount++`. On `destroyTexture(entity)`: move old `std::shared_ptr<Texture>` into `DeferredDeletionQueue`, reset `textureArray[id] = fallbackTexture`, push `id` to `freeIds`, erase from `entityToTextureId`, and mark descriptor sets dirty so they rebind `fallbackTexture` once at the end of `processEcsRequests()` (batched, not once per texture!).
   - **`FontPackage`:** Add `destroyFont(entity, atlasEntity)` (free `FontId` via free-list, destroy atlas via `TexturePackage::destroyTexture`) and `destroyFontPipe(entity)`.
   - **`SkeletonPackage`:** Add `destroySkeletonAsset(entity)` and `destroySkeletonPipeline(entity)` (freeing slots and deferring pipeline destruction).
   - **`MeshPackage` / `MultiMeshPackage` / `Mesh2DPackage`:** Add `destroy*Pipeline(entity)` using slot free-lists + `DeferredDeletionQueue`, asserting no live instances still reference the destroyed pipeline in debug builds.
4. **Delete `AssetManager` & Replace with Pure `EcsRequest` Helpers (`ResourceHelpers.hpp` + `ModelLoader.hpp`):**
   - Delete `src/core/AssetManager.hpp` and remove `Core::GetAssetManager().set(renderer, world)` from `App.hpp`, as well as all public `Renderer::create*()` resource methods from `Renderer.hpp` — enforcing at compile time that **only** `EcsRequest` can mutate renderer state.
   - Provide stateless free functions taking `flecs::world&` (they create/lookup entities and push `EcsRequest`s onto `Lu::GetChannel(world)` — holding zero `Renderer*` pointers):
     - `Lu::Assets::registerMesh(world, name, verts, indices, keepForNav)` / `unregisterMesh(world, name)`
     - `Lu::Assets::registerTexture(world, name, pathOrCpuTex)` / `unregisterTexture(world, name)`
     - `Lu::Assets::registerFont(world, config)` / `unregisterFont(world, name)`
     - `Lu::Assets::register*Pipe(world, config)` / `unregister*Pipe(world, name)`
     - `Lu::Assets::loadModel(world, ...)` / `unloadModel(world, prefabName)` (Assimp parsing & `stbi_load` run on the calling ECS thread; emits `RegisterMeshGeometry` + `RegisterTexture` `EcsRequest`s and stores owned entities in a `ModelAssetManifest` component on the prefab so `unloadModel` cleanly unregisters every sub-resource)
     - `Lu::Assets::loadSkeletonModel(world, ...)` / `unloadSkeletonModel(world, prefabName)` (registers clips/skeleton into `GetAnimationLibrary(world)` and emits `RegisterSkeletonAsset` + `RegisterSkeletonGeometry` + `RegisterTexture` `EcsRequest`s)
   - Migrate `UI::registerDefaults(world, ...)` (`UIThemeModule.hpp`), `AIDebugModule.hpp`, `NavDebugModule.hpp`, and `PhysicsDebugModule.hpp` off `Core::GetAssetManager()` to `Lu::Assets::*` — making all of them work cleanly in both worlds via pure `EcsRequest`s.

**Exit Criteria:** `AssetManager.hpp` is deleted, `Renderer` has no public `create*()` methods, and a test module can register pipelines, textures, fonts, static models, and skinned models *inside its Flecs module constructor* purely via `EcsRequest`, render them, and later unregister them at runtime with zero Vulkan validation errors and zero leaked slots.

---

### Phase 4: Extract `RenderScene` & `RenderSceneConfig` (Twin GPU Worlds Inside `Renderer`) `[DONE]`
**Goal:** Refactor `Renderer` into a thin coordinator owning two self-contained `RenderScene` instances (`gameScene` and `loadingScene`) with configurable VRAM budgets.

#### Key Files Affected
- **New:** `src/core/RenderSceneConfig.hpp`, `src/core/RenderScene.hpp`, `src/core/RenderScene.cpp`
- **Modify:** `src/core/Renderer.hpp`, `src/core/Renderer.cpp`, `src/core/DescriptorPool.hpp/.cpp`, `src/core/DescriptorSet.hpp/.cpp`, `src/core/*Package.hpp`

#### Concrete Tasks
1. **Define `Core::RenderSceneConfig`:**
   - Parameterizes all per-scene buffer/package capacities currently hardcoded in `Constant.hpp`:
     - `maxMeshVertices`, `maxMeshIndices`, `maxMeshInfos`, `maxTransforms`, `maxMeshes`, `maxMultiMeshes`, `maxTextures`, `maxLights`
     - `maxSkeletonVertices`, `maxSkeletonIndices`, `maxSkeletons`, `maxSkeletonMeshes`, `maxSkeletonAssets`
     - `maxTransforms2D`, `maxClips2D`, `maxFonts`, `maxFontGlyphs`, `maxMeshes2D`, `maxMesh2DVertices`, `maxMesh2DIndices`
     - Descriptor pool capacities (`maxDescriptorSets`, `maxUniformBuffers`, `maxStorageBuffers`, `maxCombinedImageSamplers`).
   - Provide two static presets:
     - `RenderSceneConfig::GameDefault()` — matches current `Constant.hpp` capacities.
     - `RenderSceneConfig::LoadingPreset()` — lean capacities (e.g., 1/8th–1/16th of Game buffers: 64K mesh verts, 4K transforms, 64 textures, 128 skeletons, full 2D/UI support) to save hundreds of MB of VRAM while still supporting full 3D + skinned + UI loading screens.
2. **Per-`RenderScene` `VkDescriptorPool`:**
   - Replace the global `Lu::Core::vkDescriptorPool` with a `DescriptorPool` RAII member owned by each `RenderScene` (passed into each package's constructor).
   - This eliminates all descriptor pool lock contention between the Active Render Thread and Background Render Worker Thread.
3. **Create `Core::RenderScene`:**
   - Moves all scene-specific packages (`camera`, `transform`, `lights`, `meshGeometry`, `texture`, `mesh`, `multiMesh`, `skeletonGeometry`, `skeleton`, `camera2D`, `transform2D`, `clip2D`, `font`, `text`, `mesh2DGeometry`, `mesh2D`, `transparent2D`, `oit`, `pendingMultiMeshCreates`, `deletionQueue`) out of `Renderer` into `RenderScene`.
   - Binds to its paired `WorldRenderBridge& bridge`.
   - Exposes three distinct operations:
     - `bool processEcsRequests(uint32_t frameIndex, uint32_t maxRequests, bool flushAllMultiMesh = false)` — drains `bridge.channel`, batches descriptor set updates at the end of the batch, updates triple buffers, runs `collectDirty(frameIndex)`, and returns whether any GPU upload work or `LoadingBarrier` was queued.
     - `void recordUploadsOnly(uint32_t frameIndex, const Command& cmd)` — records **only** staging copies (`meshGeometry.copy`, `mesh2DGeometry.copy`, `texture.copy`, `skeletonGeometry.copy`, `transform/mesh/multiMesh/skeleton/2D.copy`) + `copyBarrier` + compute transfers (`transfer`) + `transferBarrier`. Touches **zero** swapchain/framebuffer/depthMap resources!
     - `void recordFullFrame(uint32_t frameIndex, const Command& cmd)` — runs `recordUploadsOnly` + culling + depth prepass + light culling + opaque/OIT 3D pass + 2D/UI pass.
     - `void onSwapchainRecreated()` — forwards to `lights.onSwapchainRecreated()` (and any swapchain-dependent state).
4. **Update `Renderer`:**
   - Owns `RenderScene gameScene` and `RenderScene loadingScene`, plus `std::array<Command, MAX_FRAMES_IN_FLIGHT> presentCommands` (for active rendering) and `Command backgroundUploadCommand` (for the background worker).

**Exit Criteria:** `Renderer` compiles and runs with both `gameScene` and `loadingScene` constructed, rendering `gameScene` identically to before.

---

### Phase 5: Vulkan Thread Safety & The 4-Thread Runtime `[DONE]`
**Goal:** Stand up all 4 threads (`Active Render Thread`, `Background Render Worker Thread`, `Game ECS Thread`, `Loading ECS Thread`) with strict Vulkan synchronization and zero race conditions.

#### Key Files Affected
- **Modify:** `src/core/Queue.hpp`, `src/core/Command.hpp`, `src/core/Swapchain.hpp/.cpp`, `src/core/Renderer.hpp/.cpp`, `src/app/App.hpp`
- **New:** `src/core/TransitionState.hpp`

#### Concrete Tasks
1. **Guard Shared `VkQueue` (`Queue.hpp`, `Command.hpp`, `Swapchain.cpp`):**
   - Add `inline std::mutex vkQueueMutex;` in `Queue.hpp`.
   - Lock `vkQueueMutex` around `vkQueueSubmit(...)` (both `Command::submit()` and `Command::submitGraphics()`) and `vkQueuePresentKHR(...)`.
   - *(Note: `vkWaitForFences` does NOT hold `vkQueueMutex`, so waiting on a fence never blocks the other render thread!)*
2. **Thread-Safe `RenderScene` Ownership Handoff:**
   - Maintain a lightweight state machine inside `Renderer`:
     - `std::atomic<RenderMode> activeMode{RenderMode::Game};`
     - `std::atomic<RenderMode> requestedMode{RenderMode::Game};`
     - `std::mutex handoffMutex;` + `std::condition_variable bgWakeCv;`
   - **Invariant:** The Background Render Worker always operates on `inactiveScene = (activeMode == Game ? &loadingScene : &gameScene)`.
   - **When `requestedMode != activeMode` (checked at the start of an Active Render Thread frame, before `recordFullFrame`):**
     1. Signal the Background Render Worker to pause (`bgPauseRequested = true`).
     2. Wait until the Background Render Worker confirms it has finished its current `processEcsRequests` + `submitUploads` + `waitForFence()` (`bgPaused == true`).
     3. Wait on all `MAX_FRAMES_IN_FLIGHT` fences of the Active Render Thread (ensuring the outgoing scene's GPU work is complete and its deletion queue can be flushed).
     4. Flip `activeMode = requestedMode`, route `InputChannel` to the new active world, and wake the newly active ECS thread (if switching to `Loading`).
     5. Release `bgPauseRequested = false` and notify `bgWakeCv` so the Background Render Worker resumes on the *other* scene.
   - Because the handoff happens once per transition (microseconds once the single background upload fence signals), there is **zero per-frame mutex overhead** during normal rendering!
3. **Background Render Worker Loop:**
   - While `Core::isRunning`:
     - If paused for handoff -> signal `bgPaused = true` and wait on `bgWakeCv`.
     - Drain `inactiveScene->processEcsRequests(bgFrameIndex, MAX_ECS_REQUESTS_PROCESSED_PER_FRAME, /*flushAllMultiMesh=*/true)`.
     - If any uploads or `LoadingBarrier`s were processed:
       - `backgroundUploadCommand.waitForFence();`
       - `inactiveScene->flushDeletions(bgFrameIndex);`
       - `backgroundUploadCommand.begin();`
       - `inactiveScene->recordUploadsOnly(bgFrameIndex, backgroundUploadCommand);`
       - `backgroundUploadCommand.end();`
       - `backgroundUploadCommand.submit();` (acquires `vkQueueMutex` briefly)
       - `backgroundUploadCommand.waitForFence();` (guarantees GPU upload is 100% complete before signaling any `LoadingBarrier` token!)
       - Publish `completedBarrierToken` for any barrier reached in this batch.
     - Otherwise, sleep briefly (e.g., 1 ms or wait on channel notification) so it uses ~0% CPU when idle.
4. **Dual ECS Threads in `App::run()`:**
   - **Game ECS Thread:** Runs the existing high-res waitable-timer loop at `MAX_FRAMES_PER_SECOND_ECS`, executing `gameBridge.drainOutOfEcsLambdas(*gameWorld)` before `gameWorld->progress()`.
   - **Loading ECS Thread:** Runs the same loop for `loadingWorld`, executing `loadingBridge.drainOutOfEcsLambdas(*loadingWorld)` before `loadingWorld->progress()`. When `activeMode == RenderMode::Game` and `loadingBridge.worldActions` is empty, the Loading ECS thread parks on a condition variable (0% CPU usage during gameplay) and wakes immediately when `RenderMode::Loading` is entered.
   - **Clean Shutdown:** On window close (`Core::isRunning = false`), wake all CVs, join Background Render Worker, join Game ECS Thread, join Loading ECS Thread, `vkDeviceWaitIdle`, destroy worlds, destroy renderer.

**Exit Criteria:** All 4 threads start, run, switch between Game and Loading scenes on a hotkey, and shut down cleanly under Vulkan Validation Layers (`VK_LAYER_KHRONOS_validation`) with zero errors or deadlocks.

---

### Phase 6: Out-of-ECS Lambda Queue, `RenderMode` API & `LoadingBarrier` Handshake `[DONE]`
**Goal:** Deliver the exact ergonomic ECS transition API requested by the user, plus deterministic GPU-ready synchronization so levels never flash half-loaded geometry or missing textures.

#### Key Files Affected
- **New:** `src/core/LevelTransition.hpp`
- **Modify:** `src/core/WorldRenderBridge.hpp`, `src/core/Channel.hpp`, `src/core/RenderScene.cpp`, `src/app/App.hpp`

#### Concrete Tasks
1. **Out-of-ECS Lambda Queue (`WorldActionQueue` — Standalone & General-Purpose):**
   - Thread-safe per-world queue (`std::mutex` + `std::vector<std::function<void(flecs::world&)>>`) owned by each `WorldRenderBridge` (available in both Game World and Loading World).
   - **Completely decoupled from `RenderMode::Loading` and level transitions:** It runs every frame at the top of that world's ECS loop *outside* `world.progress()`, so any system or observer can schedule Flecs structural operations (`world.import<M>()`, module unloading/disabling, dynamic asset registration, bulk entity teardown) on the fly without ever switching to the loading screen:
     ```cpp
     while (Core::isRunning.load(std::memory_order_relaxed)) {
         bridge.runOutOfEcsLambdas(world);
         if (!world.progress()) break;
         ...
     }
     ```
   - **Standalone on-the-fly example (no level transition, no loading screen):**
     ```cpp
     // Inside any observer or system during normal gameplay:
     world.observer<TriggerZoneEntered>()
         .event(flecs::OnAdd)
         .each([](flecs::entity e, const TriggerZoneEntered&) {
             Lu::DeferWorldAction(e.world(), [](flecs::world& w) {
                 w.import<EnemySpawningModule>();
             });
         });
     ```
     On the very next ECS tick (before `world.progress()`), `EnemySpawningModule` is imported seamlessly in-place while `RenderMode::Game` stays active and rendering continues uninterrupted.
   - Swap the queue into a local `std::vector` before invoking lambdas so a lambda can safely enqueue follow-up lambdas for the next tick without deadlocking.
   - Note: Pushing an out-of-ECS lambda to `loadingWorld` while `loadingWorld` is parked also notifies its wake CV if needed.
2. **User-Facing Transition API (`Lu::Transition` — Built *on top of* `OutOfEcsLambdas`):**
   - Inside any Game ECS system or observer:
     ```cpp
     // 1. Enter loading mode immediately (Loading World starts rendering next frame)
     Lu::GetRenderMode().store(Lu::RenderMode::Loading, std::memory_order_release);

     // 2. Schedule explicit unload + load out-of-ECS on the Game ECS thread
     Lu::DeferWorldAction(world, [](flecs::world& w) {
         // Explicit teardown of Level 1 (user chooses what to unload & what to keep)
         Level1Module::unload(w);

         // Explicit import of Level 2
         w.import<Level2Module>();

         // Request a deterministic readiness barrier after priming frames
         Lu::SignalLevelLoadReady(w);
     });
     ```
   - Also provide a convenience helper `Lu::RequestLevelTransition(world, transitionLambda)` that atomically:
     1. Sets `RenderMode::Loading` (waking the Loading ECS thread & swapping Active Render Thread to `loadingScene`).
     2. Pushes `transitionLambda` to `gameBridge.worldActions`.
     3. Appends the post-load priming + `LoadingBarrier` sequence.
3. **The Priming + `LoadingBarrier` Handshake (Eliminating Frame-0 Glitches):**
   - After `transitionLambda(gameWorld)` finishes importing `LevelNPlus1Module` and spawning entities:
     1. `gameWorld` runs **2 priming `progress()` ticks** with gameplay simulation paused/gated while `RenderMode::Loading` is active (i.e., `Physics` Jolt step, `NavAgent`, and `AI` phases skip simulation or run with `dt = 0` during priming so Level N+1 does not start falling/fighting before Frame 1 is displayed), while `Transform`/`Transform2D` propagation, `OnSet` GPU observers (`Mesh`/`Skeleton`/`Light`/`Text2D`/`UI`), initial `TripleBuffer` snapshots, and `channel.transfer()` execute normally.
     2. Game ECS pushes `EcsRequest::LoadingBarrier{ nextToken }` and calls `channel.transfer()`.
     3. The Background Render Worker drains every `Register*`, `Create*`, and `pendingMultiMeshCreates` ahead of the barrier, executes `recordUploadsOnly()`, waits on the GPU upload fence, and stores `completedBarrierToken = nextToken`.
     4. Once `completedBarrierToken >= targetToken`:
        - **Auto-Switch Mode (default):** Automatically flips `RenderMode::Game` (or respects an optional `minLoadingDisplaySeconds` for smooth visual pacing).
        - **Manual-Switch Mode (optional):** Loading World reads `Lu::GetTransitionState().isGameReady()` (e.g., to animate a fade-out or display *"Press Any Key to Continue"*) and calls `Lu::FinishLevelTransition()` when ready!

**Exit Criteria:** Triggering a transition from an ECS system swaps to the Loading World within 1 frame, executes heavy loads on Game ECS + Background Render Worker, waits for GPU upload completion via `LoadingBarrier`, and switches to the new level with 100% of meshes/textures/UI already visible on the very first frame.

---

### Phase 7: Explicit Module Lifecycle, Subsystem Reset Helpers & Minimal `App` API `[DONE]`
**Goal:** Establish clean conventions and utilities for explicit level unloading (zero implicit destruction), Game-world subsystem resets (Physics/Nav/AI), Loading Screen progress telemetry, and the minimal `App` builder API.

#### Key Files Affected
- **Modify:** `src/app/App.hpp`, `src/physics/Physics.hpp/.cpp`, `src/navigation/Navigation.hpp/.cpp`, `src/ai/AIBrain.hpp`
- **New:** `src/core/LevelScope.hpp`, `src/core/LoadingProgress.hpp`

#### Concrete Tasks
1. **Minimal `App` Builder API (`src/app/App.hpp`):**
   - Add:
     - `App& importLoadingModule<Module>(ModulImportType = ModulImportType::enabled)`
     - `App& setGameSceneConfig(const Core::RenderSceneConfig& config)`
     - `App& setLoadingSceneConfig(const Core::RenderSceneConfig& config)`
   - Both `gameWorld` and `loadingWorld` import the shared rendering/2D/UI/animation/input core modules (`EcsRequestPhases`, `Transform`, `TransformGpu`, `Mesh`, `Skeleton`, `AnimationStateMachine`, `MultiMeshGpu`, `Material`, `Light`, `InputState`, `Transform2D`, `Transform2DGpu`, `Clip2D`, `Camera2D`, `Text2D`, `Mesh2D`, `ClickBox2D`, `UIModule`).
   - Only `gameWorld` imports `PhysicsModule`, `NavMeshModule`, `NavAgentModule`, and `AIModule`.
   - Note on `flecs::Rest` in `LU_DEBUG`: Bind `gameWorld` to default port `27750` (and optionally `loadingWorld` to `27751` so Flecs Explorer can inspect both worlds live!).
2. **Explicit Level Lifecycle Helpers (`LevelScope.hpp`):**
   - Because unloading is **explicitly coded** (no implicit world destruction), provide ergonomic helpers that make explicit teardown clean and leak-proof:
     - **Entity Scoping:** `auto levelRoot = world.entity("Level1::Scope");` — level entities are created with `.child_of(levelRoot)` (or tagged with a level tag `struct Level1Tag {};`). Unloading destroys all level entities cleanly via `levelRoot.destruct()` (triggering all `OnRemove` observers to emit `DestroyMesh`, `DestroyTransform`, `DestroyLight`, `DestroySkeleton`, `DestroyMesh2D`, `DestroyText`, `DestroyPhysicsBody`, etc.!).
     - **Module System/Observer Teardown:** Helper `Lu::UnloadModuleScope(world, moduleEntity)` that disables/destructs systems and observers owned by that Flecs module entity while leaving persistent modules untouched.
     - **Asset Manifest Unloading:** `Lu::Assets::AssetScope` RAII/explicit container that records registered meshes, textures, fonts, models, and pipelines for a level so `scope.unloadAll(world)` emits the exact matching `Unregister*` requests in one call (while leaving shared/persistent assets registered!).
3. **Explicit Reset Helpers for Game-Only Subsystems:**
   - `Lu::Core::GetPhysics().pruneDeadState(world)` (`src/physics/Physics.hpp` + `src/physics/PhysicsModule.hpp`) — **preserves all surviving/persistent entities and their Jolt bodies**, while pruning only dead (`!is_alive()`) `flecs::entity_t` entries from `GetFrozenRegistry().entities`, discarding pending Jolt `ContactListener` events referencing dead entities, and optionally calling `OptimizeBroadPhase()` after Level N+1 static geometry is added. (A full `clearAll()` is only called if the user explicitly wants to wipe everything.)
   - `Lu::Core::GetNavigation().clearAll()` — cleans up Detour `dtNavMesh` / `dtTileCache` / `dtCrowd` instances when leaving a level.
   - `Lu::Core::GetAILibrary()` — optional `unregisterGraph(name)` if level-specific AI graphs should be freed.
4. **Loading Progress Telemetry (`LoadingProgress.hpp`):**
   - Shared atomic/mutex-guarded struct readable by `loadingWorld` systems and writable by `gameWorld` transition lambdas:
     - `float progress01` (0.0 -> 1.0)
     - `std::string statusText` (e.g., `"Unloading Level 1..."`, `"Loading Sponza..."`, `"Uploading to GPU..."`, `"Ready"`)
     - `bool isGameReady` (true once `LoadingBarrier` completes)
   - Lets `MyLoadingModule` drive a live `UIGauge` progress bar, `UILabel` status text, and animated 3D loading scene!

**Exit Criteria:** A developer can write `int main() { Lu::App("Game").importModule<Level1Module>().importLoadingModule<LoadingModule>().run(); }` and explicitly unload Level 1, keep a persistent HUD/Player module, and import Level 2 with full progress bar feedback.

---

### Phase 8: Verification, Validation Layers, Stress Testing & Example Demo
**Goal:** Prove stability, memory safety, Vulkan spec compliance, and zero-stutter performance across repeated level transitions.

#### Key Files Affected
- **New:** `examples/main_level_transition.cpp`
- **Modify:** `examples/CMakeLists.txt`

#### Concrete Tasks
1. **Build `examples/main_level_transition.cpp`:**
   - Uses the pure minimal `int main()` with `.importModule<PersistentHudModule>().importModule<Level1Module>().importLoadingModule<LoadingScreenModule>().run()`.
   - **`LoadingScreenModule` (Loading World):**
     - Full 3D rotating skinned character (`Adventurer.gltf` or `King.gltf` with `AnimationStateMachine`) + SDF UI `UIGauge` progress bar + `UILabel` status + live FPS counter.
   - **`PersistentHudModule` (Game World — kept across transitions):**
     - Shared UI theme/font + persistent player score/level counter + hotkey (`Tab` / UI button) to trigger level transition.
   - **`Level1Module` & `Level2Module` (Game World — explicitly swapped):**
     - Distinct static models, skinned models, textures, lights, Jolt physics bodies, and tiled Recast `NavMesh`es.
     - Explicit `Level1Module::unload(world)` / `Level2Module::unload(world)` demonstrating selective unload (Level geometry/textures/entities/NavMesh unloaded; `PersistentHudModule` and shared UI pipelines kept!).
   - **On-the-Fly Module Import Without Loading Screen (`EnemySpawningModule`):**
     - Demonstrates an observer pushing a standalone `OutOfEcsLambda` during active gameplay to `world.import<EnemySpawningModule>()` (and later unload it) with zero loading screen transition and zero frame hitch.
2. **Automated Soak / Stress Test:**
   - Run 20+ consecutive `Level1 -> Loading -> Level2 -> Loading -> Level1` ping-pong transitions under:
     - **Vulkan Validation Layers** (`VK_LAYER_KHRONOS_validation` + Synchronization Validation enabled).
     - **VMA Allocation Tracking** (`vmaCalculateStatistics`): verify VRAM usage returns to baseline after each cycle (zero buffer/texture/pipeline leaks).
     - **Package Free-List & Capacity Assertions:** verify `GeometryPackage`, `TexturePackage`, `FontPackage`, `MeshPackage`, `SkeletonPackage` reuse freed slots without ever hitting capacity limits.
     - **Framerate Monitor Check:** verify Loading World maintains steady high FPS with zero frame-time spikes while Game World loads Assimp GLTFs and bakes NavMeshes.
     - **Input & Resize Edge Cases:** verify holding movement keys during a transition produces zero stuck keys, and resizing the window *during* `RenderMode::Loading` cleanly recreates the swapchain for both scenes.

**Exit Criteria:** `lu_level_transition` builds cleanly, passes 20+ back-to-back transitions with 0 Vulkan validation errors, flat VRAM usage, and smooth loading-screen frame pacing.

---

## 3. Summary Checklist of Phases

| Phase | Milestone | Core Deliverable |
| :---: | :--- | :--- |
| **1** | **Per-World Bridge** | `WorldRenderBridge` (`Channel`, 4 `TripleBuffer`s, `AnimationLibrary`, `InputChannel`) attached per `flecs::world` |
| **2** | **CPU Font Metrics** | FreeType rasterization off render thread + per-world `FontMetricsRegistry` (removes `Renderer::measureText`) |
| **3** | **Full `EcsRequest` Resources** | Delete `AssetManager` & `Renderer::create*()` + `Register*`/`Unregister*` `EcsRequest`s + package free-lists + `DeferredDeletionQueue` + `Lu::Assets::*` |
| **4** | **Twin `RenderScene`s** | `RenderScene` + `RenderSceneConfig` (`GameDefault` / `LoadingPreset`) + per-scene `VkDescriptorPool` + `recordUploadsOnly` |
| **5** | **4-Thread Runtime** | `vkQueueMutex` + Active Render Thread + Background Render Worker + Game ECS Thread + Loading ECS Thread + atomic handoff |
| **6** | **Transition Engine** | `OutOfEcsLambdas` + `RenderMode` + 2-tick priming + `LoadingBarrier` GPU-ready handshake |
| **7** | **Explicit Lifecycle & `App`** | Minimal `App().importModule<>().importLoadingModule<>().run()` + `LevelScope` + `AssetScope` + `LoadingProgress` + Physics/Nav resets |
| **8** | **Validation & Demo** | `examples/main_level_transition.cpp` + 20-cycle ping-pong soak test + Vulkan validation & VRAM leak verification |
