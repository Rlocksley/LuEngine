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

### Phase 8: Verification, Validation Layers & Automated Soak Testing `[DONE]`
**Goal:** Prove stability, memory safety, Vulkan spec compliance, and zero-stutter performance across repeated level transitions.

#### Key Files Affected
- **New:** `examples/level_transition_soak.cpp` (`lu_level_transition_soak`)
- **Modify:** `src/core/Allocator.hpp`, `src/core/Instance.hpp/.cpp`, `src/core/DescriptorSet.hpp`, `src/core/RenderScene.hpp/.cpp`, `src/core/Renderer.cpp`, `src/core/MeshPackage.hpp`, `src/core/SkeletonPackage.hpp`, `src/core/FontPackage.hpp`, `src/core/Mesh2DPackage.hpp`, `examples/CMakeLists.txt`

#### Concrete Tasks
1. **Automated 20+ Cycle Soak / Stress Test (`examples/level_transition_soak.cpp`):**
   - Run 22 consecutive `Level1 -> Loading -> Level2 -> Loading -> Level1` ping-pong transitions exercising `LevelScope`, `Assets::AssetScope`, `UnloadModuleScope`, procedural textures, 3D geometry, lights, Jolt Physics (`RigidBodyDesc` + `Physics::pruneDeadState`), Recast/Detour `NavMesh` (`Navigation::clearAll`), SDF UI (`UIProgressBar` + `GetLoadingProgress()`), persistent entities/physics bodies, and standalone on-the-fly `DeferWorldAction` module import/unload (without a loading screen).
   - **Vulkan Validation Layers** (`VK_LAYER_KHRONOS_validation`): verified `Core::validationErrorCount == 0` (including per-frame `descriptorWritesDirty[frameIndex]` fix for live on-the-fly texture registration).
   - **VMA Allocation Tracking** (`Core::getVramStats()` via `vmaCalculateStatistics`): verified VRAM usage returns identically to warm baseline after 22 cycles (0 allocations / 0 bytes leaked).
   - **Input & Handoff Edge Cases:** verified simulated held keys (`KeyCode::keyW`) release cleanly via `InputChannel::pushResetAllEvent` across transitions.

**Exit Criteria:** `lu_level_transition_soak` builds cleanly and passes 22 back-to-back transitions with 0 Vulkan validation errors, flat VRAM usage, and smooth loading-screen frame pacing.

---

### Phase 9: Full Interactive Level Transition Example Demo (`examples/main_level_transition.cpp`)
**Goal:** Build a rich, playable showcase demonstrating every dual-world Level Transition feature end-to-end in incremental, runnable sub-phases.

#### Key Files Affected
- **New:** `examples/main_level_transition.cpp` (`lu_level_transition`)
- **Modify:** `examples/CMakeLists.txt`

#### Sub-Phases

##### Phase 9.1: Demo Skeleton, Persistent Module & Controllable Player `[DONE]`
- Create `examples/main_level_transition.cpp` (`lu_level_transition`) with the pure minimal `int main()`:
  ```cpp
  int main() {
      Lu::App("LuEngine — Level Transition Showcase", false, 1280, 720)
          .importModule<Demo::PersistentModule>()
          .importModule<Demo::Level1Module>()
          .importLoadingModule<Demo::LoadingScreenModule>()
          .run();
  }
  ```
- Implement `PersistentModule` (kept alive across all transitions):
  - Shared 3D PBR (`MeshPipe::Game3D`) and Skinned (`SkeletonPipe::GameSkinned`) pipelines + shared SDF UI defaults.
  - Persistent player character (`asset/adventurer/Adventurer.gltf` with `CharacterCapsule` / `CharacterCamera` + `AnimationStateMachine`) that survives level transitions and is cleanly teleported to each level's spawn point.
  - Persistent top HUD bar displaying current level name, transition counter, clickable `UIButton` + `Tab` hotkey to trigger level transitions, and `E` hotkey to toggle the on-the-fly module.
- **Exit Criteria:** `lu_level_transition` builds and launches with a controllable persistent player character and persistent HUD.

##### Phase 9.2: Interactive 3D Skinned Loading World (`LoadingScreenModule`) `[DONE]`
- Build a full-featured `LoadingScreenModule` inside `loadingWorld`:
  - Rotating skinned 3D showcase character (`asset/king/King.gltf` or `asset/wizard/Wizard.gltf` with `AnimationStateMachine`) + 3-point lighting + orbiting accent geometry.
  - Live SDF UI banner binding **both** `UILabel` (`snap.statusText`) and `UIProgressBar` (`snap.progress01`, shimmer, ready state) to `Lu::GetLoadingProgress().snapshot()`.
  - Optional toggle between Auto-Switch (`autoSwitchToGame = true`) and Manual *"Press Space / Click Continue"* (`autoSwitchToGame = false` + `Lu::FinishLevelTransition()`).
- **Exit Criteria:** Switching to Loading World displays the animated 3D skinned character and live progress bar/status text driven by `GetLoadingProgress()`.

##### Phase 9.3: Level 1 (Courtyard Arena) — PBR Textures, Physics, NavMesh & AI Patrol `[DONE]`
- Implement `Level1Module` using `LevelScope` + `Assets::AssetScope` + `UnloadModuleScope`:
  - Textured PBR courtyard (`asset/texture/bricks.png`, `asset/texture/street.png`), static walls/obstacles, and dynamic Jolt `RigidBodyDesc` crates.
  - Baked Recast/Detour `NavMesh` + patrolling skinned NPCs (`asset/wizard/Wizard.gltf`) driven by `NavAgent` + `AIBrain` (`AIGraphBuilder`).
  - Explicit `Level1Module::unload(world)` tearing down Level 1 entities, `NavMesh` (`Navigation::clearAll`), `AssetScope`, `Physics::pruneDeadState(world)`, and level AI graph (`GetAILibrary().unregisterGraph(...)`) while keeping `PersistentModule` and the player intact.
- **Exit Criteria:** Player can walk/interact with physics props and patrolling AI NPCs in Level 1, and `Level1Module::unload(world)` cleanly frees all Level 1 resources.

##### Phase 9.4: Level 2 (Heavy Sponza Atrium) — Real Multi-Stage GPU Streaming `[DONE]`
- Implement `Level2Module` loading the full `asset/sponza/source/scene.glb` multi-mesh/multi-texture GLB + atmospheric lighting + physics floor/bounds + Level 2 `NavMesh`.
- Emit granular live progress stages in the transition lambda via `GetLoadingProgress().set(...)`:
  - `0.15` — `"Unloading previous level..."`
  - `0.40` — `"Loading Sponza GLB (meshes & textures)..."`
  - `0.75` — `"Baking Level 2 NavMesh..."`
  - `0.90` — `"Uploading assets to GPU..."`
  - `1.00` — `"GPU Ready"` (set automatically when `LoadingBarrier` completes)
- Explicit `Level2Module::unload(world)` cleanly unloads Sponza via `Assets::AssetScope::unloadAll(world)` + `Navigation::clearAll(world)` + `Physics::pruneDeadState(world)`.
- **Exit Criteria:** Transitioning `Level 1 -> Level 2` visibly steps through real loading stages on the Loading World progress bar while maintaining smooth high FPS, and Sponza appears 100% resident on Frame 0 with zero pop-in.

##### Phase 9.5: On-the-Fly Dynamic Module (`EnemySpawningModule`) & Live Telemetry Polish `[DONE]`
- Implement `EnemySpawningModule` imported and unloaded dynamically during active gameplay via `DeferWorldAction` (zero loading screen, zero frame hitch, zero Vulkan validation errors) triggered via `E` hotkey or a Jolt sensor trigger zone.
- Add live HUD diagnostics (active level, transition count, live VMA VRAM MB from `Core::getVramStats()`, and `Core::validationErrorCount`).
- Verify 5+ interactive `Level 1 <-> Level 2` round-trips, on-the-fly enemy wave spawning/unloading, window resize during `RenderMode::Loading`, and held movement keys during transitions with `0` Vulkan validation errors and flat VRAM.
- **Exit Criteria:** Complete, polished showcase demo running cleanly with 0 validation errors and flat VRAM across repeated transitions.

##### Phase 9.6: Physically Calibrated Lighting & Walk-Through Portal Doors (`Level 1 ↔ Level 2`) `[DONE]`
- **Physically Calibrated PBR Lighting (derived from `shader/mesh_pbr.frag`):**
  - Because `mesh_pbr.frag` outputs linear radiance directly (`outColor = vec4(color, a)`) with attenuation `(1 - smoothstep(0, R, d))^2 / (1 + 0.09*d + 0.032*d^2)` and Lambertian diffuse `albedo / PI`, point lights with `intensity = 140..220` blow out near meshes to `> 50.0` (solid white).
  - Re-calibrate all lights to physically balanced, non-clipping values:
    - **Loading World 3-Point Studio:** Key `intensity = 6.5, radius = 28`, Cool Rim `intensity = 5.0, radius = 25`, Warm Fill `intensity = 2.5, radius = 20`.
    - **Level 1 (Courtyard Arena):** Directional Sun `intensity = 1.25` (warm daylight), ambient `~0.08`, Courtyard Torches `intensity = 4.5, radius = 26`, Portal glow light `intensity = 3.5, radius = 14`.
    - **Level 2 (Sponza Atrium):** Directional Sun `intensity = 1.35`, Warm/Cool Atrium Point Lights `intensity = 6.0 / 4.5, radius = 40`, Return Portal glow light `intensity = 3.5, radius = 14`.
    - **Dynamic Wave Beacon:** `intensity = 3.5, radius = 16`.
- **Walk-Through Portal Doors (`Level 1 ↔ Level 2`):**
  - **Level 1 Portal Door (North Courtyard Wall, `z ≈ +18.2`):** Build a framed stone/gold archway with a glowing cyan/blue portal core and a Jolt sensor / proximity trigger zone (`PortalTrigger` component). Walking the player through the doorway automatically invokes `triggerLevelTransition(world)` into **Level 2 (Sponza Atrium)**!
  - **Level 2 Return Portal Door (Sponza Atrium East/West Colonnade End, `x ≈ +20.0`):** Place a matching warm-gold return archway with a `PortalTrigger`. Walking through it transitions back to **Level 1 (Courtyard Arena)**!
  - **Safe Spawn Offsets & Trigger Cooldown:** Spawn the player safely in front of (facing away from) each portal with a brief cooldown so arriving in a level never immediately re-triggers the doorway.
- **Exit Criteria:** Both levels and the Loading World have rich, balanced, non-blown-out PBR lighting, and the player can physically walk through the Level 1 doorway to load Level 2 (Sponza) and through the Level 2 doorway to return to Level 1.

---

## 3. Summary Checklist of Phases

| Phase | Milestone | Core Deliverable |
| :---: | :--- | :--- |
| **1** | **Per-World Bridge** `[DONE]` | `WorldRenderBridge` (`Channel`, 4 `TripleBuffer`s, `AnimationLibrary`, `InputChannel`) attached per `flecs::world` |
| **2** | **CPU Font Metrics** `[DONE]` | FreeType rasterization off render thread + per-world `FontMetricsRegistry` (removes `Renderer::measureText`) |
| **3** | **Full `EcsRequest` Resources** `[DONE]` | Delete `AssetManager` & `Renderer::create*()` + `Register*`/`Unregister*` `EcsRequest`s + package free-lists + `DeferredDeletionQueue` + `Lu::Assets::*` |
| **4** | **Twin `RenderScene`s** `[DONE]` | `RenderScene` + `RenderSceneConfig` (`GameDefault` / `LoadingPreset`) + per-scene `VkDescriptorPool` + `recordUploadsOnly` |
| **5** | **4-Thread Runtime** `[DONE]` | `vkQueueMutex` + Active Render Thread + Background Render Worker + Game ECS Thread + Loading ECS Thread + atomic handoff |
| **6** | **Transition Engine** `[DONE]` | `WorldActionQueue` + `RenderMode` + 2-tick priming + `LoadingBarrier` GPU-ready handshake |
| **7** | **Explicit Lifecycle & `App`** `[DONE]` | Minimal `App().importModule<>().importLoadingModule<>().run()` + `LevelScope` + `AssetScope` + `LoadingProgress` + Physics/Nav/AI resets |
| **8** | **Validation & Soak Test** `[DONE]` | `examples/level_transition_soak.cpp` + 22-cycle ping-pong soak test + 0 Vulkan validation errors & 0 VRAM leaks |
| **9.1** | **Demo Skeleton & Player** `[DONE]` | `examples/main_level_transition.cpp` + `PersistentModule` + persistent skinned player & HUD |
| **9.2** | **Skinned Loading World** `[DONE]` | Animated 3D skinned character + live `LoadingProgress` bar/status + auto/manual continue |
| **9.3** | **Level 1: Courtyard Arena** `[DONE]` | Textured PBR arena + Jolt physics + Recast `NavMesh` + patrolling `AIBrain` NPCs + explicit unload |
| **9.4** | **Level 2: Sponza Streaming** `[DONE]` | Heavy `asset/sponza/source/scene.glb` multi-stage loading with live progress stages + explicit unload |
| **9.5** | **Dynamic Spawning & Polish** `[DONE]` | On-the-fly `EnemySpawningModule` via `DeferWorldAction` + live VRAM/validation HUD telemetry |
| **9.6** | **Lighting Calibration & Portal Doors** `[DONE]` | Physically balanced PBR lighting (no white blowout) + walk-through doorway triggers (`Level 1 ↔ Level 2`) |
