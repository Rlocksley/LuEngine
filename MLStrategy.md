# LuEngine Real-Time Machine Learning Strategy (`MLStrategy.md`)

This document is the complete architectural and phased implementation blueprint for extending **LuEngine** with a real-time, GPU-native C++20 / Vulkan 1.3 Machine Learning SubEngine (`src/ml/`, namespace `Lu::ML`, CMake target `lu_ml`).

Unlike standalone Python/headless frameworks, **`Lu::ML` is a first-class LuEngine SubEngine** that runs **both training and inference inside normal LuEngine Games**. Every model, dataset, visualization, and optimization loop lives inside LuEngine's Flecs 4.1 ECS, `RenderScene`, `WorldRenderBridge`, `UIModule`, and `LevelTransition` architecture—enabling interactive 3D worlds, live visual model inspection, and seamless **Level Switching** between a **Simulation / Evaluation Level** (3D world or visual testbench + HUD overlay) and an **Optimization Level** (parameter-update loop + training telemetry UI).

---

## How to Execute This Roadmap

This roadmap is split into **6 ordered Sections** (`Section 1` → `Section 6`). Each Section is scoped for **one prompt** and can be triggered with a short command such as:

> `execute section 1`

**Rules for any agent executing a section:**
1. Implement **all Phases** (`x.1` – `x.k`) listed in the requested Section `x` in order.
2. Stay strictly within LuEngine's architecture (`App`, Flecs 4.1 world-scoped singletons, `WorldRenderBridge`, `RenderScene::Packages`, `Core::Buffer` / `Core::Image` / `ComputePipeline` / `TexturePackage`, `UIModule`, and `LevelTransition`). Zero process-global mutable ML state.
3. **Hardware & Extension Policy (RTX 2060 Super / Turing Target):** Use **strictly core Vulkan 1.3 and `VK_KHR_*` extensions** supported on an NVIDIA RTX 2060 Super. **Never use `VK_NV_*` vendor extensions.** Every optional accelerator (such as `VK_KHR_cooperative_matrix`) MUST be probed dynamically at device initialization and provide an automatic, bit-compatible GLSL fallback.
4. Compile every new or modified GLSL compute shader with `glslc --target-env=vulkan1.3 shader/<file> -o shader/<file>.spv` (do not run `shader/compile.bat` interactively because of its `pause` commands).
5. Build the relevant CMake target(s) via `cmake --build build --target <target> --config RelWithDebInfo` (re-run CMake configure whenever `CMakeLists.txt` changes) and fix all compiler/shader warnings and errors.
6. Whenever a Section includes a **Visual Example**, build and smoke-test it from the repo root (`C:\Users\robry\Documents\github\LuEngine`) and report the exact run command and UI/keyboard controls to the user.

| Section | Milestone | Phases | Visual Example Target |
|---|---|---|---|
| **Section 1** | Vulkan 1.3 / `VK_KHR_*` Compute Capabilities, `lu_ml` SubEngine & Unified `VkBuffer`/`VkImage` Tensor System | `1.1` – `1.5` | `lu_ml_sec1_tensor_vis` |
| **Section 2** | Computational Functional Analysis Core, Compute-Shader DAG Runtime, Cadence/Sync & Multi-Agent Scheduling | `2.1` – `2.5` | `lu_ml_sec2_graph_runtime` |
| **Section 3** | Fréchet Differentiation Engine, Reverse-Mode Adjoint Graph Builder, Core Differentiable Ops & Descent Flows | `3.1` – `3.5` | `lu_ml_sec3_mlp_playground` |
| **Section 4** | Classical CNN Specialization (Bell Labs LeNet-1 / LeNet-5 Conv2D, Subsampling, Pooling & Filter Inspector) | `4.1` – `4.5` | `lu_ml_sec4_cnn_filters` |
| **Section 5** | Procedural Digit/Letter Dataset Generator & Dual-Level Training / Interactive Visual Evaluation Game | `5.1` – `5.5` | `lu_ml_sec5_lenet_studio` |
| **Section 6** | `.luml` Model & Graph Serialization, Cross-Game Inference Transfer & Per-Node GPU Timestamp Profiler | `6.1` – `6.5` | `lu_ml_sec6_inference_game` |

---

## 1. Mathematical Paradigm: Computational Functional Analysis

`Lu::ML` is designed and named around **Computational Functional Analysis** rather than hardcoding backpropagation as the only possible learning algorithm. Backpropagation is realized as one clean specialization (reverse-mode Fréchet differentiation) inside a general operator-theoretic framework that naturally accommodates future gradient-free, evolutionary, and reinforcement-learning algorithms.

### Core Mathematical Objects & C++ Naming Map

| Mathematical Concept | Notation | C++ Type (`Lu::ML`) | Meaning |
|---|---|---|---|
| **Computational Graph Architecture** | $\mathcal{G} = (V, E, \tau_{\text{in}}, \tau_{\text{out}}, \Theta)$ | `ComputationalGraphArchitecture` | A typed DAG of compute-shader operators $v \in V$ with global input domain $\mathcal{X} = \mathbb{R}^{D_{\text{in}}}$ (or tensor product of `VkBuffer`/`VkImage` spaces), global output codomain $\mathcal{Y} = \mathbb{R}^{D_{\text{out}}}$, and parameter space $\Theta(\mathcal{G}) \cong \mathbb{R}^{P}$. |
| **Elementary Operator** | $g_v : \prod_i \mathcal{T}_{v,i} \to \prod_j \mathcal{T}'_{v,j}$ | `ElementaryOperator` | A single Vulkan compute shader (or fused kernel) with typed input/output tensor ports, push-constant metadata, and optional Fréchet adjoint rule. |
| **Realization Functor** | $\Phi : \mathbf{CompGraph} \to \mathbf{FuncSpace}$ | `FunctionSpaceFunctor` | Maps a graph architecture $\mathcal{G}$ to its parameterized function space $\mathcal{F}(\mathcal{G}) \subseteq \mathcal{C}(\mathcal{X}, \mathcal{Y})$, and binds the realization map $\Phi_{\mathcal{G}} : \mathbb{R}^P \to \mathcal{F}(\mathcal{G}),\ \theta \mapsto f_\theta$. |
| **Function Space** | $\mathcal{F}(\mathcal{G})$ | `FunctionSpace` | Owns the compiled Vulkan compute pipelines, DAG schedule, barrier plan, and parameter layout shared by any number of model instances (agents) sharing architecture $\mathcal{G}$. |
| **Point in Function Space** | $f_\theta = \Phi_{\mathcal{G}}(\theta) \in \mathcal{F}(\mathcal{G})$ | `FunctionPoint` | A concrete model/agent instance: binds a specific GPU parameter vector $\theta \in \mathbb{R}^P$ and per-instance activation/state tensors to its parent `FunctionSpace`. |
| **Nonlinear Functional** | $J : \mathcal{F}(\mathcal{G}) \times \mathcal{D} \to \mathbb{R}$ | `NonlinearFunctional` | Maps a `FunctionPoint` $f_\theta$ evaluated on data/observations $\mathcal{D}$ to a scalar objective value (e.g., cross-entropy, MSE, or negative expected return). Defines the induced parameter functional $\mathcal{J}(\theta) = J(\Phi_{\mathcal{G}}(\theta))$. |
| **Fréchet Differential Operator** | $D\mathcal{J}[\theta] \in \Theta^*,\ \nabla \mathcal{J}(\theta) \in \Theta$ | `FrechetDifferentialOperator` | Computes the Riesz-represented gradient $\nabla \mathcal{J}(\theta)$ satisfying $\mathcal{J}(\theta + h) = \mathcal{J}(\theta) + \langle \nabla \mathcal{J}(\theta), h \rangle + o(\|h\|)$. Realized by `AdjointGraphBuilder` (reverse-mode VJP / backprop) and verifiable via finite-difference directional derivatives. |
| **Optimization Operator** | $\mathcal{U} : \mathcal{F}(\mathcal{G})^K \times \mathcal{S} \to \mathcal{F}(\mathcal{G})^K \times \mathcal{S}$ | `OptimizationOperator` | General iterative state transition on 1 or $K$ points in $\mathcal{F}(\mathcal{G})$. Specializations: `SGDDescentFlow`, `AdamWDescentFlow` (implemented in Section 3), and `EvolutionaryOperator` (extension interface for future RL/EA). |
| **Population in Function Space** *(Extension Interface)* | $\{f_{\theta_1}, \dots, f_{\theta_K}\} \subset \mathcal{F}(\mathcal{G})$ | `PopulationSpace` | Batched set of $K$ `FunctionPoint` instances sharing one `FunctionSpace` for future functional-analytic evolutionary algorithms & multi-agent RL. |

---

## 2. Vulkan Execution, Sync, Cadence & Hardware Strategy

### 2.1 RTX 2060 Super (Turing) Vulkan 1.3 & `VK_KHR_*` Feature Set

LuEngine already initializes a Vulkan 1.3 device with `VK_KHR_buffer_device_address`, `VK_KHR_dynamic_rendering`, `VK_KHR_maintenance5`, and `shaderInt64`. For `Lu::ML`, we enable the following **strictly core Vulkan 1.3 + `VK_KHR_*`** capabilities (all verified supported on NVIDIA RTX 2060 Super, **zero `VK_NV_*` extensions**):

1. **Vulkan 1.3 Core `synchronization2` (`vkCmdPipelineBarrier2`, `vkQueueSubmit2`):** Exact per-edge compute-to-compute, transfer-to-compute, and compute-to-fragment pipeline stage & memory access barriers with clean `VkImageLayout` transitions.
2. **Vulkan 1.2 Core `timelineSemaphore`:** Monotonic 64-bit GPU completion counters for non-blocking `outputML -> inputGame` readback readiness and optional async-compute overlap without stalling the render thread.
3. **Vulkan 1.2 Core `bufferDeviceAddress` (already enabled):** 64-bit GPU pointers passed via push constants / descriptor buffers for zero-copy n-D tensor slicing, strided views, and parameter vector sub-ranges without descriptor-set churn.
4. **Vulkan 1.2 Core `scalarBlockLayout`:** Tightly packed C++/GLSL shared tensor metadata without `std430` padding overhead.
5. **Vulkan 1.2 Core `shaderFloat16` + Vulkan 1.1 `storageBuffer16BitAccess` + `uniformAndStorageBuffer16BitAccess`:** Enables mixed-precision FP16 tensor storage & compute with FP32 master parameters and FP32 accumulation (2× memory bandwidth on RTX 2060 Super).
6. **Vulkan 1.1 Core Subgroup Operations (`BASIC | ARITHMETIC | SHUFFLE | BALLOT`, subgroup size 32 on Turing):** Fast warp-level parallel reductions for Softmax, loss functionals, Conv2D bias/weight gradients, and normalization—eliminating any need for `VK_EXT_shader_atomic_float` and guaranteeing deterministic floating-point reduction trees.
7. **Optional `VK_KHR_cooperative_matrix` (Probed at Startup):** Khronos standard extension (NOT `VK_NV_cooperative_matrix`) supported by RTX 2060 Super Turing Tensor Cores (`16×16×16` FP16 × FP16 → FP32/FP16). `PhysicalDevice` probes `vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR`; when a matching `16×16×16` FP16→FP32 config is present, `AffineMap` and `Conv2D` dispatch cooperative-matrix GLSL kernels (`GL_KHR_cooperative_matrix`), transparently falling back to tiled shared-memory FP32/FP16 kernels otherwise.

### 2.2 Command Buffer, Multi-Agent Cadence & Barrier Architecture

LuEngine currently runs **4 threads** (`App.hpp` / `Renderer.cpp`):
- Active Render Thread (Main/GLFW): records `command[frameIndex]` into `Core::vkQueue` (`vkQueueMutex`).
- Background Render Worker Thread: uploads inactive `RenderScene` assets via `backgroundUploadCommand`.
- Game ECS Thread & Loading ECS Thread: run `flecs::world::progress()` and communicate via `WorldRenderBridge`.

**Chosen Architecture: Dual-Path Synchronized Execution (Inline Default + Optional Async Training Burst)**

| Execution Mode | When Used | Command Buffer & Queue Strategy | Synchronization |
|---|---|---|---|
| **Mode A: Inline Frame-Coupled Compute (Default)** | Real-time inference (single or multi-agent at decoupled cadence, e.g., 24 Hz ML inside 240 FPS render), lightweight online updates, and interactive UI execution. | Recorded directly into `command[frameIndex]` inside `RenderScene::recordFullFrame()` via `pkg->ml.recordInlineGraphs(frameIndex, cmd)`. Graphs not due on the current frame are simply skipped (zero GPU cost on non-ML frames). | Single `vkQueueSubmit`, zero mutex contention, zero cross-queue ownership transfers. Per-edge DAG barriers + `ML ↔ Render/UI` `VkImage` layout transitions emitted automatically via `vkCmdPipelineBarrier2`. |
| **Mode B: Dedicated ML Burst Command Buffer (Async Compute / Separate Submit)** | Heavy multi-batch training inside an **Optimization Level** (where running 8–64 training steps per UI frame would starve or stutter the swapchain render loop or risk Windows TDR). | Recorded into a dedicated `mlCommand[slot]` on an optional **dedicated Compute-only Queue Family** (queried at `Device` init; falls back to `Core::vkQueue` under `vkQueueMutex` if unavailable). Runs on a lightweight `MLWorker` or paced per-frame burst budget (`maxMsPerFrame`). | Synchronized with the Active Render Thread via a **Vulkan 1.2 Timeline Semaphore** (`mlTimelineSemaphore`). UI reads the latest completed telemetry/preview `VkImage` at `timelineValue >= readyValue`—keeping the training UI silky-smooth at 60–240 FPS. |

### 2.3 `outputGame ↔ inputML` and `outputML ↔ inputGame` Channels

1. **Zero-Copy GPU-to-GPU Path (Preferred for Images & Visual Feedback):**
   - `ImageTensor` (`VkImage`) can be registered into `TexturePackage` via a non-owning external texture slot (`registerExternalImageView`), allowing any `VkImage` input tensor (e.g., procedural digit) or intermediate CNN feature map to render directly in LuEngine's 2D UI (`Mesh2D` / `UIPanel`) or on 3D meshes with **zero CPU readback**.
   - Conversely, a 3D render target / offscreen camera image can feed directly into an `ImageTensor` input port with one `vkCmdPipelineBarrier2` layout transition.
2. **Stall-Free CPU/ECS ↔ GPU Ring-Buffered Path (`MLBridgeChannel` in `WorldRenderBridge`):**
   - **`inputGame -> inputML`:** ECS writes flat input vectors/metadata into a lock-free `MLInputTripleBuffer` (or per-instance staged upload slot). When an ML graph is due to run, `MLPackage` copies only dirty staging buffers into device-local `BufferTensor`s before dispatching the DAG.
   - **`outputML -> inputGame`:** After the final graph node finishes, a `vkCmdCopyBuffer` writes designated output tensors into a host-visible, persistently mapped per-slot readback buffer (`VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | MAPPED_BIT`) tagged with a monotonic `completionSequence` (timeline semaphore value / frame fence).
   - ECS (`MLPreStep` phase) polls `latestCompletedSequence` without ever calling `vkDeviceWaitIdle` or blocking. If ML runs at 24 Hz and the Game runs at 240 FPS, the Game smoothly consumes the latest completed ML output with deterministic 1-tick latency and zero frame drops.

### 2.4 Target Frame & ECS Pipeline Integration

```text
Game ECS Thread (Flecs 4.1)                 Active Render Thread (Vulkan 1.3)
───────────────────────────                 ─────────────────────────────────
PreUpdate        -> Gameplay / UI events    1. Copy & Compute Transfer (Transform, Mesh, Texture, ML Staging Uploads)
MLPreStep        -> Poll completed ML       2. [ML Pre-Render Inline Stage] MLPackage::recordInlineGraphs(PreRender)
                    readbacks -> ECS           - Only graphs whose cadence timer / trigger fired this frame
                    components / UI            - DAG topological dispatch + vkCmdPipelineBarrier2 per edge
Physics / Nav    -> Simulation step            - Copy requested outputs -> mapped readback ring
OnUpdate         -> Gameplay, AI, UI        3. Main-Camera Compute Culling + Depth Prepass + Shadows + Main Shading
MLDispatch       -> Pack inputGame ->       4. [ML Post-Render Inline Stage] (optional render-target ingestion)
                    MLBridgeChannel &       5. 2D / UI Pass (directly samples ML ImageTensors as live UI textures!)
                    schedule graph runs     6. Present Swapchain
EcsRequestTransfer -> Publish to Bridge
```

---

## 3. Target Directory Layout (`src/ml/`)

```text
LuEngine/
├── src/ml/
│   ├── CMakeLists.txt                       # Builds static library target `lu_ml` (links lu_core, flecs, glm)
│   ├── MLDeviceCapabilities.hpp / .cpp      # Vulkan 1.3 / VK_KHR_* feature probe (FP16, subgroups, CoopMat, async compute)
│   ├── MLTensor.hpp / .cpp                  # DType, TensorShape, BufferTensor (n-D + BDA), ImageTensor (1D/2D/3D/2DArray), TensorView
│   ├── MLTensorTransfer.hpp / .cpp          # Staging upload ring, persistently-mapped readback ring, timeline completion tracker
│   ├── MLFunctionalTypes.hpp                # ParameterSpace, FunctionSpaceFunctor, NonlinearFunctional, OptimizationOperator, PopulationSpace (ext)
│   ├── MLOperator.hpp / .cpp                # ElementaryOperator registry, ComputePipeline specialization, push-constant ABI
│   ├── MLGraph.hpp / .cpp                   # ComputationalGraphArchitecture (DAG builder), topological sort, tensor liveness/aliasing
│   ├── MLBarrierPlanner.hpp / .cpp          # Automatic vkCmdPipelineBarrier2 hazard & VkImageLayout transition compiler
│   ├── MLFunctionSpace.hpp / .cpp           # FunctionSpace (compiled pipelines/plan) & FunctionPoint (per-agent theta + state)
│   ├── MLPackage.hpp / .cpp                 # RenderScene::Packages GPU owner: inline & async burst execution, cadence scheduler, profiler
│   ├── MLBridge.hpp                         # MLBridgeChannel inside WorldRenderBridge (inputGame <-> ML <-> outputML)
│   ├── MLModule.hpp / .cpp                  # Flecs 4.1 module (MLPreStep, MLDispatch, MLPersistentModelRegistry for LevelTransition)
│   ├── MLAdjoint.hpp / .cpp                 # FrechetDifferentialOperator, AdjointGraphBuilder (reverse-mode VJP), finite-diff verifier
│   ├── MLCoreOps.hpp / .cpp                 # AffineMap, Activations, MSE/SoftmaxCrossEntropy, Image<->Buffer bridge ops
│   ├── MLDescentFlows.hpp / .cpp            # SGDDescentFlow (momentum/WD/clip) & AdamWDescentFlow (GPU parameter update shaders)
│   ├── MLConvOps.hpp / .cpp                 # Conv2D (im2col/implicit-GEMM + adjoint), AvgPool2D, MaxPool2D, Subsample2D, Flatten, BatchNorm2D
│   ├── MLLeNet.hpp / .cpp                   # Classical Bell Labs LeNet-1 / LeNet-5 & custom MLP/CNN graph architecture builders
│   ├── MLProceduralGlyphs.hpp / .cpp        # FreeType-backed procedural 0-9 / A-Z dataset generator + stochastic augmentations
│   ├── MLSerialization.hpp / .cpp           # `.luml` binary checkpoint & graph architecture serializer/deserializer (CRC32, FP32/FP16)
│   └── MLProfiler.hpp / .cpp                # vkCmdWriteTimestamp2 per-node GPU profiler & telemetry snapshot
├── shader/ml/                               # GLSL 4.60 Vulkan 1.3 compute shaders (compiled via glslc to .spv)
│   ├── ml_common.glsl                       # BDA tensor pointer macros, stride helpers, subgroup reductions, FP16/FP32 helpers
│   ├── ml_tensor_vis.comp                   # Section 1: Buffer <-> Image visualization & conversion shader
│   ├── ml_gemm_tiled.comp                   # Section 3: Tiled shared-memory FP32/FP16 GEMM (forward, dX, dW)
│   ├── ml_gemm_coopmat.comp                 # Section 3: VK_KHR_cooperative_matrix 16x16x16 FP16->FP32 GEMM (RTX 2060 Super)
│   ├── ml_elementwise.comp                  # Section 3: ReLU, LeakyReLU, Tanh, Sigmoid, GELU (forward + adjoint)
│   ├── ml_softmax_ce.comp                   # Section 3: Subgroup-accelerated Softmax + Cross-Entropy loss & pullback
│   ├── ml_mse_loss.comp                     # Section 3: Subgroup-reduced MSE functional & pullback
│   ├── ml_optimizer_sgd.comp                # Section 3: GPU SGD + Momentum + Weight Decay parameter flow
│   ├── ml_optimizer_adamw.comp              # Section 3: GPU AdamW parameter flow (FP32 master weights)
│   ├── ml_image_to_buffer.comp              # Section 3: VkImage (1D/2D/3D/2DArray) -> BufferTensor (forward + adjoint)
│   ├── ml_buffer_to_image.comp              # Section 3: BufferTensor -> VkImage (for live UI/feature-map display)
│   ├── ml_conv2d_im2col.comp                # Section 4: im2col / col2im & direct small-kernel Conv2D (forward + dX + dW)
│   ├── ml_pool2d.comp                       # Section 4: MaxPool2D, AvgPool2D, LeCun Subsample2D (forward + adjoint)
│   └── ml_batchnorm2d.comp                  # Section 4: Subgroup-reduced BatchNorm2D (forward + adjoint)
└── examples/
    ├── ml_sec1_tensor_vis.cpp               # Section 1 Visual Example (`lu_ml_sec1_tensor_vis`)
    ├── ml_sec2_graph_runtime.cpp            # Section 2 Visual Example (`lu_ml_sec2_graph_runtime`)
    ├── ml_sec3_mlp_playground.cpp           # Section 3 Visual Example (`lu_ml_sec3_mlp_playground`)
    ├── ml_sec4_cnn_filters.cpp              # Section 4 Visual Example (`lu_ml_sec4_cnn_filters`)
    ├── ml_sec5_lenet_studio.cpp             # Section 5 Visual Example (`lu_ml_sec5_lenet_studio`)
    └── ml_sec6_inference_game.cpp           # Section 6 Visual Example (`lu_ml_sec6_inference_game`)
```

---

## Section 1: Vulkan 1.3 / `VK_KHR_*` Compute Foundation & Unified Buffer/Image Tensor System

**Goal:** Upgrade LuEngine's Vulkan 1.3 device initialization with strictly standard `VK_KHR_*` / core 1.3 ML compute features (tuned for RTX 2060 Super, zero `VK_NV_*`), create the `src/ml/` (`lu_ml`) SubEngine library, and implement the unified `VkBuffer` (n-D) and `VkImage` (1D / 2D / 3D / 2D-Array) Tensor abstraction with zero-copy LuEngine UI display.

### Phase 1.1: Vulkan 1.3 & `VK_KHR_*` Device Capabilities Upgrade (`PhysicalDevice.cpp`, `Device.cpp`, `MLDeviceCapabilities.hpp`)
- Enable core Vulkan 1.3/1.2/1.1 features in `Core::createDevice()` and validate in `PhysicalDevice.cpp`:
  - `VkPhysicalDeviceVulkan13Features::synchronization2 = VK_TRUE`
  - `VkPhysicalDeviceVulkan12Features::timelineSemaphore = VK_TRUE`
  - `VkPhysicalDeviceVulkan12Features::scalarBlockLayout = VK_TRUE`
  - `VkPhysicalDeviceVulkan12Features::shaderFloat16 = VK_TRUE` (gated by device support probe)
  - `VkPhysicalDeviceVulkan11Features::storageBuffer16BitAccess = VK_TRUE` and `uniformAndStorageBuffer16BitAccess = VK_TRUE`
- Dynamically probe optional **`VK_KHR_cooperative_matrix`** (`vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR`):
  - If supported and a `16×16×16` (`VK_COMPONENT_TYPE_FLOAT16_KHR` × `FLOAT16` → `FLOAT32`) config exists (RTX 2060 Super Turing Tensor Cores), append `VK_KHR_COOPERATIVE_MATRIX_EXTENSION_NAME` to device creation and record the exact tile dimensions `(M, N, K)` in `MLDeviceCapabilities`.
  - Enforce a compile-time/runtime guard that **no `VK_NV_*` extensions** are ever requested.
- Probe optional dedicated **Async Compute Queue Family** (`VK_QUEUE_COMPUTE_BIT` without `VK_QUEUE_GRAPHICS_BIT`); store `computeQueueFamilyIndex` and `VkQueue mlComputeQueue` (with fallback to `Core::vkQueue` + `Core::vkQueueMutex` if none exists).
- Query `VkPhysicalDeviceSubgroupProperties` (`subgroupSize`, `supportedOperations`) and store in `MLDeviceCapabilities`.

### Phase 1.2: `src/ml/` SubEngine CMake Target & Core Tensor Metadata (`CMakeLists.txt`, `MLTensor.hpp`)
- Create `src/ml/CMakeLists.txt` defining `lu_ml` (linked into `app` / examples just like `physics`, `navigation`, `ai`) and register `add_subdirectory(./src/ml)` in root `CMakeLists.txt`.
- Define `DType` (`FP32`, `FP16`, `U32`, `I32`, `U8Norm`), `TensorStorageKind` (`BufferND`, `Image1D`, `Image2D`, `Image3D`, `Image2DArray`), and `TensorShape` (up to rank 8: `dims[8]`, `strides[8]`, `rank`, `elementCount()`, `byteSize()`, `isContiguous()`).
- Define `TensorView` (non-owning slice/reshape/transpose view carrying `VkDeviceAddress` or `VkImageView` + shape/strides + `DType`).

### Phase 1.3: `BufferTensor` (n-D with BDA) & `ImageTensor` (`1D`, `2D`, `3D`, `2DArray`) (`MLTensor.cpp`)
- Implement `BufferTensor` backed by VMA (`VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT`), exposing `VkDeviceAddress` for pointer-based compute shaders.
- Implement `ImageTensor` supporting all Vulkan image dimensionalities:
  - `VK_IMAGE_TYPE_1D` (`1D` signals / LUTs)
  - `VK_IMAGE_TYPE_2D` (`2D` images / feature maps / glyphs)
  - `VK_IMAGE_TYPE_3D` (`3D` spatial volumes)
  - `VK_IMAGE_TYPE_2D` with `arrayLayers > 1` (`VK_IMAGE_VIEW_TYPE_2D_ARRAY` for 4D batched/multi-channel image tensors)
- Support formats `VK_FORMAT_R32_SFLOAT`, `VK_FORMAT_R16_SFLOAT`, `VK_FORMAT_R8_UNORM`, `VK_FORMAT_R8G8B8A8_UNORM`, `VK_FORMAT_R16G16B16A16_SFLOAT`, `VK_FORMAT_R32G32B32A32_SFLOAT` with `VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT`.
- Track `currentLayout` (`VkImageLayout`) per `ImageTensor` so the barrier planner can emit exact `VkImageMemoryBarrier2` transitions.

### Phase 1.4: Stall-Free Staging Upload & Readback Ring Buffers (`MLTensorTransfer.hpp/.cpp`)
- Implement `MLStagingRing` (per-frame-in-flight `VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | MAPPED_BIT` buffers for CPU→GPU tensor uploads) and `MLReadbackRing` (`VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | MAPPED_BIT` + Vulkan 1.2 Timeline Semaphore value tracking for non-blocking GPU→CPU tensor readback).
- Add a clean helper on `Core::TexturePackage` (`registerExternalImageView` / `updateExternalImageView`) so any 2D `ImageTensor` (in `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL`) can be bound directly to LuEngine's 2D UI (`Mesh2D` / `UIPanel`) with zero CPU copy.

### Phase 1.5: Section 1 Visual Example (`examples/ml_sec1_tensor_vis.cpp` — `lu_ml_sec1_tensor_vis`)
- Write `shader/ml/ml_common.glsl` and `shader/ml/ml_tensor_vis.comp` (reads an n-D `BufferTensor` via `VkDeviceAddress`, computes a live animated 2D wave/interference pattern, and writes directly to a `256×256` `ImageTensor` (`Image2D`)).
- Launch a LuEngine Game displaying:
  - The live `ImageTensor` rendered inside a `UIWindow` / `UIPanel` (proving zero-copy GPU `ImageTensor` → LuEngine UI).
  - A `UILabel` telemetry panel printing the probed `MLDeviceCapabilities` (GPU name, FP16 support, Subgroup size, `VK_KHR_cooperative_matrix` status & tile size, Async Compute Queue availability) and live readback min/max/mean values polled via `MLReadbackRing`.

---

## Section 2: Computational Functional Analysis Core, Compute-Shader DAG Runtime & Multi-Agent Scheduling

**Goal:** Build the general functional-analysis framework (`ComputationalGraphArchitecture`, `FunctionSpaceFunctor`, `FunctionSpace`, `FunctionPoint`, `NonlinearFunctional`, `OptimizationOperator`, and `PopulationSpace` extension interfaces), the automatic Vulkan compute-shader DAG compiler & `vkCmdPipelineBarrier2` planner, multi-agent decoupled-cadence scheduling, and LuEngine ECS + `LevelTransition` integration.

### Phase 2.1: Computational Functional Analysis Abstractions (`MLFunctionalTypes.hpp`, `MLOperator.hpp`)
- Define the core functional-analysis types:
  - `ElementaryOperator`: interface encapsulating shader SPIR-V path, specialization constants, push-constant struct size, port descriptors (`Input`, `Output`, `Parameter`, `State`), dispatch-grid calculator `computeWorkgroups(portShapes)`, and optional `supportsAdjoint()`.
  - `ParameterSpace`: describes the flat parameter domain $\mathbb{R}^P$ as a packed contiguous `BufferTensor` with named `ParameterSlice` offsets (enabling both per-layer access AND whole-vector functional-analysis operations like inner products $\langle u, v \rangle$, norms $\| \theta \|_2$, and perturbations $\theta + \alpha h$).
  - `ComputationalGraphArchitecture` ($\mathcal{G}$): typed DAG builder (`addInput`, `addParameter`, `addState`, `addNode(op, inputs, params)`, `markOutput`) with shape/dtype inference and validation.
  - `FunctionSpaceFunctor` ($\Phi$): compiles a `ComputationalGraphArchitecture` $\mathcal{G}$ into a `FunctionSpace` $\mathcal{F}(\mathcal{G})$ (pipelines, descriptor layouts, topological schedule, memory aliasing plan, barrier plan).
  - `FunctionPoint` ($f_\theta \in \mathcal{F}(\mathcal{G})$): lightweight per-agent instance holding its own GPU parameter vector $\theta \in \mathbb{R}^P$, input/output/state tensor bindings, and cadence state.
  - `NonlinearFunctional` ($J : \mathcal{F}(\mathcal{G}) \times \mathcal{D} \to \mathbb{R}$) & `OptimizationOperator` ($\mathcal{U}$).
  - **First-class Extension Interfaces (for future RL/Evolutionary Strategy Doc):** `PopulationSpace` (batched $K$-point container in $\mathcal{F}(\mathcal{G})$), `EvolutionaryOperator` (selection/mutation/crossover interface on `PopulationSpace`), and `RolloutFunctional` (multi-step episode objective interface).

### Phase 2.2: DAG Topological Compiler, Tensor Aliasing & `vkCmdPipelineBarrier2` Planner (`MLGraph.cpp`, `MLBarrierPlanner.cpp`)
- Implement Kahn's topological sort + cycle detection on `ComputationalGraphArchitecture`.
- Implement **liveness-interval tensor pooling** for intermediate transient `BufferTensor`s (reusing GPU memory across non-overlapping DAG stages to minimize VRAM footprint).
- Implement `MLBarrierPlanner`:
  - Analyzes every RAW, WAR, and WAW hazard along DAG edges.
  - Merges independent nodes into parallel execution waves (minimizing barrier count).
  - Emits exact `VkMemoryBarrier2` / `VkBufferMemoryBarrier2` / `VkImageMemoryBarrier2` records (`VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT`, `VK_ACCESS_2_SHADER_WRITE_BIT` → `VK_ACCESS_2_SHADER_READ_BIT`, plus `GENERAL` ↔ `SHADER_READ_ONLY_OPTIMAL` transitions for UI-displayed `ImageTensor`s).

### Phase 2.3: `MLPackage` in `RenderScene::Packages` & Dual-Path Command Execution (`MLPackage.hpp/.cpp`, `MLBridge.hpp`)
- Add `MLBridgeChannel` to `Core::WorldRenderBridge` for thread-safe `ECS ↔ Renderer` ML lifecycle requests (`RegisterFunctionSpace`, `CreateFunctionPoint`, `UploadInputs`, `ScheduleGraphRun`, `DestroyFunctionPoint`) and lock-free `MLReadbackMailbox` for completed outputs.
- Add `MLPackage` to `Core::RenderScene::Packages`:
  - **Mode A (Inline):** `recordInlineGraphs(frameIndex, cmd, MLStage::PreRender | PostRender)` records all due `FunctionPoint` dispatches directly into `command[frameIndex]`.
  - **Mode B (Async Burst):** `MLBurstExecutor` records multi-step optimization workloads into a dedicated `mlCommand` buffer (using `mlComputeQueue` if available, else `vkQueue` under `vkQueueMutex`) synchronized with `mlTimelineSemaphore` and bounded by a configurable `maxBurstBudgetMs` so the UI never stutters.
- Implement per-`FunctionPoint` **Decoupled Cadence Scheduler**: `ExecutionCadence::EveryFrame`, `FixedHz(float hz)` (e.g., 24 Hz ML inside 240 FPS render), `EveryNFrames(uint32_t n)`, `OnDemand` (UI button or gameplay trigger), and `MaxThroughput` (Optimization Level).

### Phase 2.4: Flecs 4.1 `MLModule` & Cross-Level `MLPersistentModelRegistry` (`MLModule.hpp/.cpp`)
- Implement world-scoped `Lu::Module::MLModule` (zero process-global mutable state):
  - ECS Components: `MLFunctionPointRef`, `MLCadenceConfig`, `MLInputBinding`, `MLOutputSnapshot`, `MLTriggerOnce`.
  - ECS Phases: `MLPreStep` (before `OnUpdate`, pulls latest completed readback snapshots into `MLOutputSnapshot`) and `MLDispatch` (after `OnUpdate`, before `EcsRequestTransfer`, pushes dirty inputs & due execution triggers into `MLBridgeChannel`).
- Implement `MLPersistentModelRegistry` (attached to `App` / persistent across `LevelScope` teardowns) so a `FunctionSpace` and `FunctionPoint` parameter vector $\theta$ survive `RequestLevelTransition` cleanly when switching between a **Simulation / Evaluation Level** and an **Optimization Level**.

### Phase 2.5: Section 2 Visual Example (`examples/ml_sec2_graph_runtime.cpp` — `lu_ml_sec2_graph_runtime`)
- Interactive multi-agent LuEngine Game proving the general DAG runtime, cadence decoupling, and Level switching:
  - **Simulation Level:** 3D arena with 16 autonomous cube/capsule agents, each owning its own `FunctionPoint` $f_{\theta_i} \in \mathcal{F}(\mathcal{G})$ running a multi-node steering compute-shader DAG at **24 Hz** while the 3D scene renders smoothly at **120–240 FPS**. A live `ImageTensor` shows a 2D heatmap of agent outputs in a HUD panel.
  - **Optimization Level (toggled via UI button using `RequestLevelTransition`):** Switches to a pure-UI Level that perturbs/mutates $\theta_i$ on GPU in burst mode and displays live per-agent objective values, then switches back to the Simulation Level with the updated GPU weights intact!

---

## Section 3: Fréchet Differentiation Engine, Reverse-Mode Adjoint Builder & Descent Flows

**Goal:** Specialize the general framework to smooth differentiable computation: build the automatic reverse-mode Fréchet adjoint graph builder (`AdjointGraphBuilder` / backpropagation), implement core differentiable GPU operators (with optional `VK_KHR_cooperative_matrix` Tensor Core acceleration on RTX 2060 Super), implement GPU descent flows (`SGD`, `AdamW`), and validate every operator mathematically against finite-difference directional Fréchet derivatives.

### Phase 3.1: `FrechetDifferentialOperator` & `AdjointGraphBuilder` (`MLAdjoint.hpp/.cpp`)
- Extend `ElementaryOperator` with an `AdjointRule` interface that, given a forward node $y = g_v(x, \theta)$ and incoming cotangent $\bar{y} = \partial J / \partial y$, emits the pullback compute nodes computing $\bar{x} = (D_x g_v)^* \bar{y}$ and $\bar{\theta} = (D_\theta g_v)^* \bar{y}$.
- Implement `AdjointGraphBuilder::buildTrainingGraph(const ComputationalGraphArchitecture& forwardGraph, const NonlinearFunctional& lossFunctional)`:
  - Automatically constructs a unified **Forward + Loss + Reverse-Adjoint DAG** $\mathcal{G}_{\text{train}}$ where saved forward activations are kept alive only until their corresponding adjoint node consumes them (maximizing tensor memory reuse).
  - Handles fan-out nodes (multiple consumers of one tensor) by automatically inserting cotangent-accumulation (`Add`) nodes—no race conditions or FP32 atomics required.
  - Outputs the full Riesz-represented gradient vector $\nabla_\theta \mathcal{J} \in \mathbb{R}^P$ into a contiguous `BufferTensor` matching `ParameterSpace`.
- Implement **`verifyFrechetAdjoint(...)`**: computes numerical directional derivatives $\frac{\mathcal{J}(\theta + \epsilon e_k) - \mathcal{J}(\theta - \epsilon e_k)}{2\epsilon}$ for sampled coordinates $k$ and asserts relative error $< 10^{-4}$ against the GPU adjoint gradient.

### Phase 3.2: Core Differentiable Operators & `VK_KHR_cooperative_matrix` GEMM (`MLCoreOps.hpp/.cpp`, `shader/ml/`)
- **`AffineMapOperator` ($Y = X W^T + b$, forward + $dX$, $dW$, $db$ adjoints):**
  - `ml_gemm_tiled.comp`: 32×32 / 64×64 shared-memory tiled GEMM in FP32 (with bank-conflict-free shared memory padding and vectorized `vec4` loads).
  - `ml_gemm_coopmat.comp`: Uses `GL_KHR_cooperative_matrix` (`16×16×16` FP16 × FP16 → FP32 accumulation) automatically selected when `MLDeviceCapabilities::supportsCoopMatFP16` is true (RTX 2060 Super) and mixed-precision mode is enabled.
  - Deterministic subgroup-reduced bias gradient $db = \sum_n \bar{Y}_n$ (zero FP32 atomics).
- **Elementwise Activation Operators (`ml_elementwise.comp`):**
  - Forward + VJP pullback for `ReLU`, `LeakyReLU`, `Tanh` (classic LeNet!), `Sigmoid`, and `GELU`.
- **Nonlinear Functionals (`ml_mse_loss.comp`, `ml_softmax_ce.comp`):**
  - `MSEFunctional`: subgroup-reduced mean squared error + analytic gradient.
  - `SoftmaxCrossEntropyFunctional`: numerically stable max-shifted subgroup Softmax + negative log-likelihood loss + fused $(\text{softmax}(z) - y) / N$ pullback.
- **Image ↔ Buffer Bridge Operators (`ml_image_to_buffer.comp`, `ml_buffer_to_image.comp`):**
  - Differentiable conversion between `ImageTensor` (`1D`/`2D`/`3D`/`2DArray`) and `BufferTensor` (`NCHW` / flat) so `VkImage` inputs flow seamlessly into backprop graphs and feature maps export cleanly back to `VkImage` for UI display.

### Phase 3.3: GPU Parameter Initialization & Descent Flows (`MLDescentFlows.hpp/.cpp`, `ml_optimizer_*.comp`)
- Implement deterministic GPU/CPU parameter initializers: `XavierUniform` / `XavierNormal` (for Tanh/LeNet), `HeNormal` (for ReLU), and zero bias initialization.
- Implement `OptimizationOperator` specializations running entirely on GPU (zero CPU round-trip per training step):
  - **`SGDDescentFlow` (`ml_optimizer_sgd.comp`):** Learning rate $\eta$, momentum $\mu$, Nesterov option, L2 weight decay $\lambda$, and global gradient norm clipping.
  - **`AdamWDescentFlow` (`ml_optimizer_adamw.comp`):** First/second moments $(m, v)$ in FP32, bias correction $(\beta_1^t, \beta_2^t)$, decoupled weight decay, and FP32 master-weight updates (with automatic FP16 mirror sync when running mixed-precision).

### Phase 3.4: MLP Architecture Builder & Automated Fréchet Unit Suite (`MLLeNet.hpp`)
- Add a clean `MLPBuilder` helper that produces a `ComputationalGraphArchitecture` from layer widths and activation types.
- Add a `--verify-grad` self-test mode that runs `verifyFrechetAdjoint` across `AffineMap`, all activations, `MSEFunctional`, `SoftmaxCrossEntropyFunctional`, and `ImageToBuffer` on GPU and logs pass/fail tolerances.

### Phase 3.5: Section 3 Visual Example (`examples/ml_sec3_mlp_playground.cpp` — `lu_ml_sec3_mlp_playground`)
- Interactive real-time MLP training visual playground in LuEngine:
  - Trains a 2D MLP $f_\theta : \mathbb{R}^2 \to \mathbb{R}^K$ on classic nonlinear datasets (2-Spiral, Checkerboard, Concentric Rings, XOR) in real time on GPU.
  - Evaluates $f_\theta$ on a `256×256` coordinate grid into an `ImageTensor` (`Image2D`) and displays the **live evolving decision-boundary probability map** inside a `UIPanel` as the network converges!
  - Includes LuEngine UI controls: Dataset dropdown (`UIDropdown`), Optimizer toggle (`SGD` / `AdamW`), Learning Rate slider (`UISlider`), Precision toggle (`FP32` / `FP16 CoopMat`), Play/Pause/Reset/Step buttons (`UIButton`), live Loss & Accuracy plot, and a "Run Fréchet Gradient Check" button.

---

## Section 4: Classical CNN Specialization (Bell Labs LeNet-1 / LeNet-5 Operators)

**Goal:** Specialize `Lu::ML` to Yann LeCun's Bell Labs convolutional neural networks (LeNet-1 / LeNet-5 and modern ConvNet variants) with full forward and reverse-mode Fréchet adjoint GPU compute shaders, supporting both `BufferTensor` (`NCHW`) and `ImageTensor` (`Image2D` / `Image2DArray`) inputs.

### Phase 4.1: `Conv2DOperator` Forward & Reverse-Mode Fréchet Adjoint (`MLConvOps.hpp/.cpp`, `ml_conv2d_im2col.comp`)
- Support arbitrary `Conv2DConfig`: `inChannels`, `outChannels`, `kernelH`, `kernelW` (e.g., `5×5` for LeNet, `3×3` for modern ConvNets), `strideH/W`, `padH/W`, and bias.
- **Forward Pass:** `im2col` (patching `(N, C_in, H, W)` into `(N·H_out·W_out, C_in·K_h·K_w)`) followed by our existing high-speed `AffineMap` GEMM (`ml_gemm_tiled.comp` or `ml_gemm_coopmat.comp` on RTX 2060 Super Tensor Cores!) + bias add.
  - *Why `im2col` + GEMM:* Immediately inherits `VK_KHR_cooperative_matrix` Tensor Core acceleration and stays 100% general across any kernel size, stride, and padding.
- **Reverse-Mode Fréchet Adjoint:**
  - Weight gradient $dW$: GEMM of $\bar{Y}$ with `im2col(X)` (zero atomics, Tensor Core accelerated).
  - Input gradient $dX$: GEMM of $W^T$ with $\bar{Y}$ followed by deterministic gather-style `col2im` (`ml_conv2d_im2col.comp` gather kernel—each output pixel gathers its contributing patches, avoiding FP32 atomics completely!).
  - Bias gradient $db$: subgroup-reduced sum over `(N, H_out, W_out)`.

### Phase 4.2: Subsampling & Pooling Operators (`ml_pool2d.comp`)
- **`AvgPool2DOperator`** (classic LeNet-1/5 spatial downsampling): forward average over `kH × kW` window + uniform-distribution adjoint pullback.
- **`Subsample2DOperator`** (Yann LeCun's original Bell Labs trainable subsampling layer: $y = \sigma(a \cdot \text{sum}(x_{\text{window}}) + b)$ with per-channel trainable scale $a$ and bias $b$, plus full adjoint for $dx, da, db$).
- **`MaxPool2DOperator`**: forward max + argmax index buffer (`U32`) + gather-based adjoint routing.

### Phase 4.3: Shape Views & Optional `BatchNorm2DOperator` (`ml_batchnorm2d.comp`)
- **`FlattenOperator` / `ReshapeViewOperator`**: zero-copy `TensorView` (zero GPU dispatch cost—pure metadata reinterpretation of BDA pointer and shape) with identity adjoint.
- **`BatchNorm2DOperator`** (optional stability layer for deeper ConvNets): two-pass subgroup mean/variance reduction, running-statistics state tensors (switched between train/eval mode via push constant), and exact analytic backward pass.

### Phase 4.4: Bell Labs `LeNetBuilder` & Full CNN Fréchet Verification (`MLLeNet.hpp/.cpp`)
- Implement `LeNetBuilder`:
  - **`buildLeNet5(numClasses, inputSize = 32, useTanh = true)`:**
    `Image2D (1×32×32)` → `ImageToBuffer` → `Conv2D(1→6, 5×5)` → `Tanh/ReLU` → `AvgPool2D/Subsample2D(2×2)` → `Conv2D(6→16, 5×5)` → `Tanh/ReLU` → `AvgPool2D/Subsample2D(2×2)` → `Conv2D(16→120, 5×5)` → `Tanh/ReLU` → `Flatten` → `Affine(120→84)` → `Tanh/ReLU` → `Affine(84→numClasses)` → `SoftmaxCrossEntropy`.
  - **`buildLeNet1(numClasses, inputSize = 28)`:** Compact classic 1989 Bell Labs architecture.
- Validate the entire LeNet-5 stack (every conv, pool, flatten, affine, and loss layer) with `verifyFrechetAdjoint` to $< 10^{-4}$ relative error.

### Phase 4.5: Section 4 Visual Example (`examples/ml_sec4_cnn_filters.cpp` — `lu_ml_sec4_cnn_filters`)
- Interactive LeNet-5 Feature-Map & Adjoint Sensitivity Inspector:
  - Feeds a synthetic test pattern / glyph `ImageTensor` through a compiled LeNet-5 `FunctionPoint`.
  - Uses `BufferToImage` nodes to export all **6 Conv1 (`28×28`)** and **16 Conv2 (`10×10`)** activation maps directly into `ImageTensor`s rendered live inside LuEngine's UI!
  - Includes a button to run the reverse-mode Fréchet adjoint pass and visualize the input-space sensitivity map $|\partial J / \partial x|$ as a live `ImageTensor`, plus a Fréchet gradient-check pass/fail readout.

---

## Section 5: Procedural Digit/Letter Dataset Generator & Dual-Level Training / Interactive Evaluation Game

**Goal:** Build a zero-external-file procedural 2D digit (`0–9`) and letter (`A–Z`) image generator using LuEngine's existing FreeType font pipeline + stochastic augmentations, and deliver the flagship **Dual-Level LuEngine ML Game** featuring an **Optimization Level** (live training dashboard) and an **Evaluation / Testing Level** (visual glyph display, font-rendered solution & guess, Execute button, and green/red correctness visual effect).

### Phase 5.1: Procedural Digit & Letter Image Generator (`MLProceduralGlyphs.hpp/.cpp`)
- Rasterize clean glyph bitmaps (`0–9` and/or `A–Z`) directly from fonts already bundled in LuEngine's `asset/` directory via FreeType (already linked in `CMakeLists.txt`!).
- Apply configurable stochastic augmentations per generated sample so the CNN learns true spatial invariance (never memorizing a single pixel template):
  - Random rotation ($\pm 18^\circ$), isotropic/anisotropic scale ($0.82\times$ – $1.15\times$), sub-pixel translation ($\pm 3\text{ px}$), affine shear, morphological stroke-thickness jitter (erosion/dilation), and light Gaussian / salt-and-pepper noise.
- Pack mini-batches (`N × 1 × 32 × 32`, normalized to `[-1, 1]` for Tanh or `[0, 1]` for ReLU) into `MLStagingRing` for training AND produce crisp `ImageTensor` (`Image2D`) previews for live UI display.
- Maintain a deterministic held-out validation seed stream so validation accuracy is strictly unbiased.

### Phase 5.2: Optimization Level — Live GPU Training Dashboard (`TrainingDashboardLevel`)
- Built entirely with LuEngine's `UIModule` (`UIWindow`, `UISplitPane`, `UIStack`, `UIPanel`, `UILabel`, `UIButton`, `UISlider`, `UIGauge`, `UIDropdown`, `UICanvas`):
  - **Training Controls:** Start / Pause / Single-Step / Reset Weights buttons, Dataset Mode (`Digits 0–9` / `Letters A–Z`), Optimizer (`SGD` / `AdamW`), Learning Rate slider, Batch Size selector (`16 / 32 / 64`), and Precision toggle (`FP32` / `FP16 CoopMat`).
  - **Live Telemetry:** Epoch/Step counter, real-time Training Loss & Validation Accuracy curves drawn on `UICanvas`, samples/sec throughput, and a live preview grid of the current mini-batch `ImageTensor`s.
  - **Burst Execution:** Runs multi-step GPU training batches via `MLBurstExecutor` (Mode B) with a configurable per-frame time budget so the dashboard remains responsive at 60–240 FPS.
  - **Level Switch Button:** `"Switch to Visual Evaluation Level"` triggers `Lu::RequestLevelTransition(...)` while preserving the trained `FunctionPoint` $\theta$ in `MLPersistentModelRegistry`.

### Phase 5.3: Evaluation / Testing Level — Interactive Visual Control UI (`GlyphTestLevel`)
- Built with LuEngine's `UIModule`, `Text2D` SDF fonts, `UITween`, and zero-copy `ImageTensor` display:
  - **Generated Glyph Viewport:** Large, crisp display of the newly generated procedural digit/letter `ImageTensor` (`32×32` nearest/cleanly scaled inside a framed `UIPanel`), alongside an optional collapsible strip showing live Conv1 feature maps.
  - **Solution & Guess Readout (SDF Fonts):**
    - Clearly labeled **"Solution: <char>"** (ground-truth label) and **"Guess: <char>"** (model's argmax prediction) rendered in large, bold LuEngine SDF `UILabel` fonts.
    - Top-3 class probability bars (`UIGauge`) showing the Softmax confidence distribution.
  - **Execute & Sample Controls:**
    - **"Generate New Image"** button (or auto-generate on Execute toggle): procedurally generates a fresh augmented digit or letter and uploads it to the input `ImageTensor`.
    - **"Execute"** button: fires `MLTriggerOnce` on the trained LeNet `FunctionPoint` $f_\theta$, executes live GPU inference on the displayed `ImageTensor`, and reads back the Softmax output.
    - **"Run 100-Sample Benchmark"** button: evaluates 100 fresh procedural samples and displays running accuracy.
  - **Green / Red Correctness Effect:**
    - When `Guess == Solution`: triggers an unmistakable **Green feedback effect** (vibrant emerald panel border & status banner `"CORRECT"`, green-tinted `Guess` font, and a smooth `UITween` pulse/glow flash around the image frame).
    - When `Guess != Solution`: triggers an unmistakable **Red feedback effect** (vibrant crimson panel border & status banner `"INCORRECT"`, red-tinted `Guess` font, and a brief `UITween` alert flash).
  - **Level Switch Button:** `"Return to Optimization Level"` switches seamlessly back to continue training $\theta$ further!

### Phase 5.4: End-to-End Convergence & Determinism Verification
- Verify that LeNet-5 trained with `AdamWDescentFlow` on procedural `0–9` digits converges to **> 95% validation accuracy** in real time (within seconds on RTX 2060 Super) with zero Vulkan validation errors, zero memory leaks across repeated Optimization ↔ Evaluation level transitions, and smooth frame times.

### Phase 5.5: Section 5 Visual Example (`examples/ml_sec5_lenet_studio.cpp` — `lu_ml_sec5_lenet_studio`)
- Complete playable LuEngine Game bundling both Levels:
  - Launch into the **Optimization Level**, watch LeNet-5 train live on procedural digits/letters, click **"Switch to Evaluation Level"**, and press **"Execute"** to test individual procedural glyphs with live SDF font solution/guess readouts and green/red correctness effects!

---

## Section 6: `.luml` Model & Graph Serialization, Cross-Game Inference Transfer & GPU Profiler

**Goal:** Enable saving and loading both the computational graph architecture $\mathcal{G}$ and trained parameter vector $\theta \in \mathbb{R}^P$ in a compact binary `.luml` format so models trained in one LuEngine Game can be loaded for pure inference (or resumed training) in any other LuEngine Game, plus add per-node Vulkan GPU timestamp profiling.

### Phase 6.1: `.luml` Binary Format & Graph Architecture Serializer (`MLSerialization.hpp/.cpp`)
- Design a versioned, little-endian binary container `.luml`:
  - **Header (`64 bytes`):** Magic (`"LUML"`), format version, architecture hash, parameter count $P$, parameter `DType` (`FP32` / `FP16`), metadata JSON/string block (model name, class labels `"0123456789"`, input normalization params, training step & validation accuracy), and CRC32 checksum.
  - **Graph Architecture Block:** Serialized `ComputationalGraphArchitecture` (operator type IDs, hyperparameters, tensor shapes/dtypes, directed edges, input/output port names).
  - **Aligned Parameter Payload:** 64-byte aligned raw contiguous parameter buffer $\theta \in \mathbb{R}^P$ (copied cleanly from GPU via `MLReadbackRing` on save, uploaded via `MLStagingRing` on load, with automatic FP32 ↔ FP16 conversion if requested).

### Phase 6.2: Inference-Only Compilation Mode & Save/Load UI Integration
- Add `FunctionSpaceFunctor::compileInferenceOnly(const ComputationalGraphArchitecture&)` which omits all training-only adjoint nodes, activation tapes, and optimizer moment buffers—cutting inference VRAM and latency to the bare minimum.
- Wire **"Save Checkpoint (.luml)"** and **"Load Checkpoint (.luml)"** buttons into `lu_ml_sec5_lenet_studio`'s Optimization Level UI (saving to `asset/models/` or a configurable path with `UIToastStack` confirmation).

### Phase 6.3: Per-Node GPU Timestamp Profiler (`MLProfiler.hpp/.cpp`)
- Implement `MLGpuProfiler` using Vulkan 1.3 `vkCmdWriteTimestamp2` (`VK_QUERY_TYPE_TIMESTAMP`) around each wave/node in `MLPackage`.
- Convert GPU ticks using `VkPhysicalDeviceLimits::timestampPeriod` into rolling-average microseconds per operator (`Conv2D`, `AvgPool2D`, `AffineMap`, `SoftmaxCE`, `AdamW`, barriers), exposed to ECS and UI telemetry.
- Enables direct live comparison of **FP32 Tiled GEMM** vs. **`VK_KHR_cooperative_matrix` FP16→FP32 Tensor Core GEMM** on RTX 2060 Super.

### Phase 6.4: Extension-Readiness Audit (Future RL & Evolutionary Strategy Prep)
- Verify and document the clean hook points in `MLFunctionalTypes.hpp` and `MLModule.hpp` for a future `MLReinforcementStrategy.md`:
  - `PopulationSpace` batched parameter execution across $K$ 3D agents in a Simulation Level.
  - `RolloutFunctional` episode reward accumulation feeding an `EvolutionaryOperator` or policy-gradient `FrechetDifferentialOperator` in an Optimization Level.

### Phase 6.5: Section 6 Visual Example (`examples/ml_sec6_inference_game.cpp` — `lu_ml_sec6_inference_game`)
- A separate, standalone **3D LuEngine Inference Game** that loads a `.luml` LeNet checkpoint trained in `lu_ml_sec5_lenet_studio` (zero training code or optimizer buffers allocated!):
  - Displays a 3D gallery of floating monitor panels showing live procedural glyph `ImageTensor`s.
  - Runs real-time inference at decoupled cadence (e.g., 10 Hz / on-click Execute) while the player flies around the 3D scene (`WASD + Mouse`) at 120–240 FPS.
  - Each 3D monitor and HUD card displays the glyph, SDF font **Solution** & **Guess**, a **Green/Red** correctness indicator, and a live **Per-Node GPU Timestamp Profiler** overlay comparing FP32 vs. `VK_KHR_cooperative_matrix` inference latency.
