# LuEngine ML SubEngine — Current Implementation State & Handoff (`MLStrategyState.md`)

This document is the authoritative handoff snapshot for continuing implementation of **`MLStrategy.md`** in a fresh conversation (e.g., `"read MLStrategy.md and MLStrategyState.md and execute section 6"`).

---

## 1. Roadmap Status Overview

| Section | Milestone | Status | Verified Target & Smoke Test |
|---|---|---|---|
| **Section 1** | Vulkan 1.3 / `VK_KHR_*` Compute Capabilities, `lu_ml` Target & Unified `VkBuffer`/`VkImage` Tensors | **`[DONE]`** | `lu_ml_sec1_tensor_vis --smoke` (PASS, 0 validation errors) |
| **Section 2** | Computational Functional Analysis Core, Compute-Shader DAG Runtime, Cadence/Sync & Multi-Agent Scheduling | **`[DONE]`** | `lu_ml_sec2_graph_runtime --smoke` (PASS, round-trip `SimLevel <-> OptLevel` + Mode-B burst, 0 validation errors) |
| **Section 3** | Fréchet Differentiation Engine, Reverse-Mode Adjoint Graph Builder, Tiled + CoopMat GEMM, Descent Flows & MLP Playground | **`[DONE]`** | `lu_ml_sec3_mlp_playground --smoke` (PASS, SoftmaxCE `maxRelErr=3.99e-04`, MSE `maxRelErr=5.48e-04`, 2-Spiral `96.09%` acc, 0 validation errors) |
| **Section 4** | Classical CNN Specialization (Bell Labs LeNet-1 / LeNet-5: Conv2D, AvgPool2D, MaxPool2D, Subsample2D, Flatten, BatchNorm2D & Filter Inspector) | **`[DONE]`** | `lu_ml_sec4_cnn_filters --smoke` (PASS, 4/4 CNN Fréchet suites: Avg `7.47e-04`, Subsample `1.11e-03`, MaxPool `2.27e-03`, BatchNorm `1.22e-03`, 0 validation errors) |
| **Section 5** | Procedural Digit/Letter Dataset Generator (FreeType + Augmentations) & Dual-Level Training / Visual Evaluation Game | **`[DONE]`** | `lu_ml_sec5_lenet_studio --smoke` (PASS, step 260, **100/100 (100.0%)** held-out benchmark, `OptLevel <-> EvalLevel` round-trip, 0 validation errors) |
| **Section 6** | `.luml` Binary Model & Graph Serialization, Cross-Game Inference Transfer & `vkCmdWriteTimestamp2` GPU Profiler | **`[NEXT]`** | Planned: `lu_ml_sec6_inference_game` |

---

## 2. Verified Hardware, Build & Tooling Environment

- **GPU (Verified via `lu_ml_sec1_tensor_vis`):**
  - `NVIDIA GeForce RTX 2060 SUPER` (Turing, Vulkan API 1.4.341)
  - `Sync2: YES | TimelineSem: YES | BDA: YES`
  - `FP16 Compute + 16-bit Storage Buffers: YES | ScalarLayout: YES`
  - `Subgroup: size=32, arithmetic=YES`
  - **`VK_KHR_cooperative_matrix: YES (16x16x16 FP16 -> FP32)`** (strictly Khronos `VK_KHR_*`; zero `VK_NV_*` extensions)
  - **`Async Compute Queue: YES (family 2)`** | `SharedMem: 48 KB`
- **Shader Compilation (Repo Root `C:\Users\robry\Documents\github\LuEngine`):**
  ```powershell
  glslc --target-env=vulkan1.3 shader/ml/<file>.comp -o shader/ml/<file>.comp.spv
  ```
  *(Do NOT run `shader/compile.bat` interactively because of its `pause` commands.)*
- **CMake / MSBuild (Windows PowerShell 5.1 — chain commands with `;` and `if ($LASTEXITCODE -eq 0)`, never `&&`):**
  - Reconfigure when `CMakeLists.txt` changes: `cmake build`
  - Build target: `cmake --build build --target <target> --config RelWithDebInfo`
  - Run from repo root: `.\build\examples\RelWithDebInfo\<target>.exe [--smoke]`

---

## 3. Complete Inventory of Implemented Files

### 3.1 `src/ml/` (`lu_ml` Static Library, Linked into `lu_app`)
- `src/ml/CMakeLists.txt` — Builds `lu_ml` static library (registered in root `CMakeLists.txt` and linked in `src/app/CMakeLists.txt`).
- `src/ml/MLDeviceCapabilities.hpp / .cpp` — `Lu::ML::MLDeviceCapabilities` & `QueryDeviceCapabilities()` (note: named `MLDeviceCapabilities`, NOT `DeviceCapabilities`, to avoid Windows `<windows.h>` `DeviceCapabilitiesA` macro collision).
- `src/ml/MLTensor.hpp / .cpp` — `DType` (`FP32`, `FP16`, `U32`, `I32`, `U8Norm`), `TensorStorageKind` (`BufferND`, `Image1D`, `Image2D`, `Image3D`, `Image2DArray`), `TensorShape` (up to rank 8), `TensorView`, `BufferTensor` (device-local with 64-bit `VkDeviceAddress` BDA + `slice(...)`), `ImageTensor` (`create1D`, `create2D`, `create3D`, `create2DArray`, tracked `currentLayout`, Vulkan 1.3 `recordLayoutTransition` via `vkCmdPipelineBarrier2`).
- `src/ml/MLTensorTransfer.hpp / .cpp` — `TimelineSemaphore` (Vulkan 1.2), `StagingRing` (per-frame-in-flight persistently mapped sequential-write uploads), `ReadbackRing` (per-frame-in-flight persistently mapped non-blocking readbacks with `Ticket` + `vmaInvalidateAllocation`).
- `src/ml/MLFunctionalTypes.hpp` — Computational Functional Analysis types:
  - `BatchAxisMode::SampleBatched` (leading symbolic batch axis $N$) vs `BatchAxisMode::BatchIndependent` (parameters $\theta$).
  - `ExecutionContext` (`activeBatchSize` in `[1..maxBatchSize]`, `maxBatchSize`, `isTraining`, `frameIndex`, `stepIndex`, `deltaTime`).
  - `ParameterSlice`, `ParameterSpace` ($\Theta(\mathcal{G}) \cong \mathbb{R}^P$, 16-byte aligned slice offsets).
  - `ExecutionCadence` (`EveryFrame`, `FixedHz`, `EveryNFrames`, `OnDemand`, `MaxThroughput`), `NonlinearFunctional`, `OptimizationOperator`.
  - Extension interfaces for future RL/EA: `PopulationSpace`, `EvolutionaryOperator`, `RolloutFunctional`.
- `src/ml/MLOperator.hpp / .cpp` — `ElementaryOperator` (with `supportsAdjoint()` & `emitAdjointNodes(...)`), `CustomComputeOperator`, `CompileOperatorPipeline`.
- `src/ml/MLGraph.hpp / .cpp` — `ComputationalGraphArchitecture` ($\mathcal{G}$), Kahn's wave-grouped topological sort, cycle detection, liveness-interval transient `BufferND` memory pooling (`transientPoolSlot`).
- `src/ml/MLBarrierPlanner.hpp / .cpp` — `BarrierPlanner::buildPlan` & `recordComputeBarrier` (`vkCmdPipelineBarrier2` between waves + `GENERAL` ↔ `SHADER_READ_ONLY_OPTIMAL` for output `ImageTensor`s).
- `src/ml/MLFunctionSpace.hpp / .cpp` — `FunctionSpaceFunctor::realize` ($\Phi$), `FunctionSpace` ($\mathcal{F}(\mathcal{G})$), `FunctionPoint` ($f_\theta \in \mathcal{F}(\mathcal{G})$ supporting dynamic runtime `activeBatchSize` with zero pipeline recompilation).
- `src/ml/MLBridge.hpp` — Thread-safe `MLBridge` (`ECS ↔ MLPackage` command queue, non-blocking `ReadbackSnapshot` mailbox, named persistent model registry surviving `RequestLevelTransition`).
- `src/ml/MLPackage.hpp / .cpp` — `MLPackage` (Mode A inline cadence-scheduled execution in `RenderScene::recordFullFrame`, thread-safe `processBridgeCommands` for `PreEcsRequestsHook`) + `MLBurstExecutor` (Mode B dedicated command buffer on `mlComputeQueue` + `TimelineSemaphore` + `maxBudgetMs` budget).
- `src/ml/MLModule.hpp / .cpp` — World-scoped Flecs 4.1 `Lu::Module::MLModule` (`MLPreStep` before `OnUpdate`, `MLDispatch` after `OnUpdate` before `PostUpdate`, components `MLWorldContext`, `MLFunctionPointRef`, `MLCadenceConfig`, `MLInputData`, `MLOutputSnapshot`, `MLTriggerOnce`, plus helpers `RegisterFunctionSpace`, `CreateFunctionPoint`, `BindOutputImageToTexture`, `ScheduleBurst`).
- `src/ml/MLCoreOps.hpp / .cpp` — Differentiable operators:
  - `AffineMapOperator` ($Y = X W^T + b$, forward + $dX$, $dW$, $db$ adjoints; `GemmPrecision::FP32Tiled` and `GemmPrecision::CoopMatFP16ToFP32`).
  - `ActivationOperator` (`ReLU`, `LeakyReLU`, `Tanh`, `Sigmoid`, `GELU` forward + VJP).
  - `AddOperator` (forward + identity cotangent routing, used for fan-out gradient accumulation).
  - `ImageBufferBridgeOperator` (`Image2D` ↔ `BufferND`).
  - `MakeSoftmaxCrossEntropySampleOp` / `MakeSoftmaxCrossEntropyReduceOp` and `MakeMSELossOp`.
- `src/ml/MLConvOps.hpp / .cpp` — Classical & modern CNN operators (all atomic-free):
  - `Im2Col2DOperator` / `Conv2DGemmOperator` / `NHWCToNCHWOperator` / `AddConv2DLayer` (reuses `ml_gemm_tiled.comp` & `ml_gemm_coopmat.comp` + `ml_bias_grad.comp`; gather-style `col2im` adjoint).
  - `AvgPool2DOperator`, `MaxPool2DOperator` (with `U32` argmax gather adjoint), `Subsample2DOperator` / `AddSubsample2DLayer` (Bell Labs trainable `scale * sum + bias` with subgroup-reduced `dScale`, `dBias`).
  - `ReshapeViewOperator` / `MakeFlattenOperator` (true zero-copy BDA metadata view via `ElementaryOperator::isZeroCopyView()` + `CompiledSchedule::aliasOf`, zero GPU dispatch cost).
  - `AddBatchNorm2DLayer` (subgroup mean/var reduction, train/eval switch via `ctx.isTraining`, exact analytic backward).
  - `FeatureMapVisOperator` (tiles `[1, C, H, W]` feature maps or $|\partial J / \partial x|$ directly into a zero-copy `ImageTensor`).
- `src/ml/MLDescentFlows.hpp / .cpp` — `InitializeParameters` (`XavierUniform`, `XavierNormal`, `HeNormal`, `Zeros`; initializes `*_scale` / `*_gamma` 1D params to `1.0f`), `SGDDescentFlow` (momentum, weight decay, grad clip), `AdamWDescentFlow` (FP32 moments, bias correction, decoupled weight decay).
- `src/ml/MLAdjoint.hpp / .cpp` — `AdjointGraphBuilder::buildTrainingGraph` (auto-constructs unified Forward + Loss + Reverse-Adjoint DAG $\mathcal{G}_{\text{train}}$, also exposes `inputGradId` for $\partial J / \partial x$), `DifferentiableTrainer` (single-call `recordTrainStep`, `recordForwardAndAdjoint`, `recordResetParameters`), and `VerifyFrechetAdjoint` (central finite-difference GPU verifier).
- `src/ml/MLLeNet.hpp / .cpp` — `MLPBuilder::build(...)` + `LeNetBuilder::buildLeNet5(...)` (`AvgPool` / `Subsample` / `MaxPool`, optional `BatchNorm2D`, `Tanh` / `ReLU`, `FP32Tiled` / `CoopMatFP16ToFP32`) and `LeNetBuilder::buildLeNet1(...)`.
- `src/ml/MLProceduralGlyphs.hpp / .cpp` — FreeType-backed multi-font procedural `0–9` / `A–Z` glyph generator (`ProceduralGlyphGenerator`) with pre-rasterized 48×48 base templates, inverse-affine bilinear augmentations (rotation, anisotropic scale, shear, sub-pixel translation, soft morphological stroke jitter, Gaussian noise), and independent train/validation RNG streams.

### 3.2 Engine Core / App / UI Modifications Made (Preserve These!)
- `src/core/PhysicalDevice.hpp / .cpp`, `src/core/Device.cpp`, `src/core/Queue.hpp / .cpp` — Enabled Vulkan 1.3 `synchronization2`, Vulkan 1.2 `timelineSemaphore`, `scalarBlockLayout`, `shaderFloat16` + 16-bit storage, `vulkanMemoryModel` + `vulkanMemoryModelDeviceScope`, subgroup properties, optional `VK_KHR_cooperative_matrix`, optional dedicated async compute queue (`mlComputeQueue`), and runtime assertion forbidding `VK_NV_*` extensions.
- `src/core/Texture.hpp / .cpp`, `src/core/TexturePackage.hpp` — Added non-owning `Texture::createExternal(...)` (`ownsImageView = false`, destroys only `VkSampler`) and `TexturePackage::registerExternalImageView(...)` for zero-copy `ImageTensor` → LuEngine UI display.
- `src/core/RenderScene.hpp / .cpp`, `src/app/App.hpp` — Added `PreEcsRequestsHook`, `PreRenderComputeHook` + shutdown hook, `App::enableML()`, and fixed the multi-frame-in-flight `pendingUploadFrames` bug so `Renderer::backgroundWorkerLoop` always flushes all `MAX_FRAMES_IN_FLIGHT` frame slots before releasing `LoadingBarrier` during `RequestLevelTransition`.
- `src/module/UIButtonModule.hpp` — Fixed stuck-pressed visual state when `onClicked` modifies `UIButton` (clears `pressed = false` before rebuilding button parts).

### 3.3 Compiled Compute Shaders (`shader/ml/*.comp` & `.spv`)
- `ml_common.glsl` (BDA `FloatBuf`/`ReadonlyFloatBuf`/`UintBuf`, `GL_EXT_shader_explicit_arithmetic_types_int64`, subgroups, `mlColormapViridis`)
- `ml_tensor_vis.comp` (Section 1)
- `ml_agent_linear.comp`, `ml_agent_heatmap.comp`, `ml_param_perturb.comp` (Section 2)
- `ml_gemm_tiled.comp`, `ml_gemm_coopmat.comp` (`GL_KHR_cooperative_matrix` 16×16×16), `ml_bias_grad.comp`, `ml_elementwise.comp`, `ml_add.comp`, `ml_softmax_ce.comp`, `ml_mse_loss.comp`, `ml_optimizer_sgd.comp`, `ml_optimizer_adamw.comp`, `ml_image_buffer_bridge.comp`, `ml_prob_grid_vis.comp` (Section 3)
- `ml_conv2d_im2col.comp` (im2col, gather col2im, NHWC↔NCHW), `ml_pool2d.comp` (AvgPool2D, MaxPool2D, Bell Labs Subsample2D fwd+bwd), `ml_batchnorm2d.comp` (subgroup BatchNorm2D fwd+bwd), `ml_feature_map_vis.comp` (NCHW grid & sensitivity visualizer) (Section 4)

### 3.4 Visual Examples (`examples/` & `examples/CMakeLists.txt`)
- `examples/ml_sec1_tensor_vis.cpp` (`lu_ml_sec1_tensor_vis`)
- `examples/ml_sec2_graph_runtime.cpp` (`lu_ml_sec2_graph_runtime`)
- `examples/ml_sec3_mlp_playground.cpp` (`lu_ml_sec3_mlp_playground`)
- `examples/ml_sec4_cnn_filters.cpp` (`lu_ml_sec4_cnn_filters`)
- `examples/ml_sec5_lenet_studio.cpp` (`lu_ml_sec5_lenet_studio`)

---

## 4. Engineering Invariants & Pitfalls to Preserve

1. **Zero `VK_NV_*` Extensions:** Strictly core Vulkan 1.3 + `VK_KHR_*` only. `Device.cpp` asserts this at startup.
2. **Dynamic Batching Contract:** Every operator must scale its `computeWorkgroups` and push-constant batch dimension using `ctx.activeBatchSize` (`1 .. maxBatchSize`), never baking batch size into SPIR-V. Parameters use `BatchAxisMode::BatchIndependent`.
3. **Deterministic, Atomic-Free Gradients:** Never use `VK_EXT_shader_atomic_float`. Use gather-style kernels (`col2im` gather per input pixel in Section 4), subgroup reductions (`subgroupAdd`), and `AddOperator` for fan-out cotangent accumulation.
4. **C++20 / MSVC / LuEngine Quirks:**
   - `Lu::Component::Transform` has user constructors (not an aggregate) — construct via a helper, not designated initializers.
   - `Lu::Component::UIPanel` / `UIButton` designated initializers must appear strictly in member declaration order.
   - Never double-parent Flecs entities with both `.child_of(scope)` and `.set(flecs::Parent{panel})`; parent top-level panels with `.child_of(scope)` and children with `.child_of(panel)`.
   - Push-constant structs in C++ must match GLSL `scalar` layout (pad 8-byte aligned structs explicitly and `static_assert(sizeof(...))`).
5. **Fréchet Finite-Difference Verification:** For FP32 central differences, use `eps = 5e-3f` and relative error tolerance `<= 5e-3f` (using `scale > 1e-2f ? absErr / scale : absErr` in `VerifyFrechetAdjoint`).
6. **Interactive UI UX:** Start training playgrounds **paused at Step 0** with paced speed controls (`Slow / Med / Fast / Turbo`) and radio buttons for clean selection, because RTX 2060 Super runs at 2,000+ FPS and converges too fast to observe if unthrottled.

---

## 5. How to Proceed — Next Up: Section 6 (`.luml` Serialization, Cross-Game Transfer & GPU Profiler)

To execute **Section 6** (Phases `6.1` – `6.5` of `MLStrategy.md`):
1. **Phase 6.1 (`src/ml/MLSerialization.hpp/.cpp`):** Versioned `.luml` binary container (64-byte header with `"LUML"` magic, version, architecture hash, parameter count, DType, metadata JSON/string block, CRC32 checksum, serialized graph architecture, 64-byte aligned parameter payload with FP32↔FP16 support).
2. **Phase 6.2 (`MLFunctionSpace` + `ml_sec5_lenet_studio.cpp`):** Add `FunctionSpaceFunctor::compileInferenceOnly(...)` and wire **Save Checkpoint (`.luml`)** / **Load Checkpoint (`.luml`)** into `lu_ml_sec5_lenet_studio`.
3. **Phase 6.3 (`src/ml/MLProfiler.hpp/.cpp`):** Implement `MLGpuProfiler` using Vulkan 1.3 `vkCmdWriteTimestamp2` (`VK_QUERY_TYPE_TIMESTAMP`) for per-wave/per-node microsecond timings comparing FP32 Tiled vs `VK_KHR_cooperative_matrix`.
4. **Phase 6.4 (Extension Audit):** Verify & document `PopulationSpace`, `EvolutionaryOperator`, and `RolloutFunctional` hook points for future RL/EA strategies.
5. **Phase 6.5 (`examples/ml_sec6_inference_game.cpp` — `lu_ml_sec6_inference_game`):** Standalone 3D LuEngine Inference Game loading a `.luml` LeNet checkpoint with floating 3D glyph monitors, SDF Solution/Guess + Green/Red indicator, and live GPU timestamp profiler overlay.
