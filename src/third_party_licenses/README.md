# Third-Party Licenses & Attributions

This directory contains third-party licenses and architectural attributions for techniques, algorithms, and constants adapted into **LuEngine**.

---

## Wicked Engine (MIT License)

- **Author:** Turánszki János
- **Repository:** https://github.com/turanszkij/WickedEngine
- **License:** MIT — see [WICKED_ENGINE_LICENSE.txt](./WICKED_ENGINE_LICENSE.txt)

### What Was Adapted into LuEngine

LuEngine's unified shadow mapping pipeline (`src/core/ShadowPackage.*`, `src/core/ShadowRectPacker.hpp`, `shader/shadow_*.glsl`, `shader/shadow_*.*`, and the 2.5D tiled culling upgrade in `shader/light_cull.comp`) is an **independent C++20 / Vulkan 1.3 / GLSL 460 / Flecs ECS implementation** inspired by Wicked Engine's high-performance rasterized shadow architecture.

Specifically, the following design concepts and constants were studied from Wicked Engine and re-implemented in LuEngine's architecture:

1. **Unified 2D Shadow Atlas & Iterative Packing Fallback:** All directional cascades, spot lights, and point-light cubemap faces share a single 2D depth atlas (`D32_SFLOAT` / `D16_UNORM`) packed each frame with automatic iterative downscaling when demand exceeds atlas capacity.
2. **16-Viewport Multi-View Shadow Rasterization:** Batching up to 16 shadow views into a single render pass using Vulkan `multiViewport` + `shaderOutputViewportIndex` (`gl_ViewportIndex`), avoiding per-light render pass switches.
3. **Reverse-Z Cascaded Shadow Maps (CSM) with Texel Snapping:** Sphere-fitted orthographic cascades snapped to world-space texel increments to prevent shadow swimming.
4. **Distance-Scaled Spot & Point Shadow Resolution:** Scaling shadow rect resolution by projected screen-space importance and culling individual point-light cubemap faces whose 5-vertex pyramids fall outside the camera frustum.
5. **Analytic Point-Light Cubemap Sampling:** Packing point-light faces into horizontal atlas strips and computing Reverse-Z depth analytically from the major axis without per-face matrix lookups during fragment shading.
6. **Vogel-Disk PCF + Interleaved Gradient Noise (IGN):** The 16-tap Vogel disk sample distribution (`SHADOW_VOGEL_16`) rotated per pixel via IGN for smooth, low-tap penumbras.
7. **Harada 2.5D Depth-Bitmask Tiled Light Culling:** Per-tile 32-bit depth-slice occupancy bitmask (`s_TileDepthMask`) in Forward+ tiled light culling to eliminate false-positive lights across depth discontinuities.
8. **Shadow LOD Selection:** Selecting coarser geometry LODs for shadow-caster draws based on shadow view footprint.

### LuEngine GPU-Driven Enhancements

Rather than porting Wicked Engine's CPU-side object culling and render-queue submission, LuEngine extends the design to fit its **fully GPU-driven rendering architecture** (`RenderScene` packages + Flecs ECS):

- **16-Viewport GPU Compute Shadow Culling:** All shadow-caster culling (static/dynamic meshes, alpha-tested two-sided meshes, skinned skeletons, and instanced MultiMesh/foliage) runs entirely on the GPU via compute shaders (`shadow_cull_mesh.comp`, `shadow_cull_skeleton.comp`, `shadow_cull_multimesh.comp`) emitting `vkCmdDrawIndexedIndirectCount` draw buffers with zero CPU per-object loops.
- **GPU Light Occlusion Feedback Bitmask:** The Forward+ tiled light culling shader (`light_cull.comp`) atomically records a 256-bit visibility mask of shadow-casting lights that survive depth + 2.5D culling on screen. `ShadowPackage` reads back this 32-byte mask without GPU stalls (with a 2-frame grace window) to skip shadow rendering for lights occluded behind walls.
- **Static-Light Atlas Caching with Dynamic Invalidation:** Static spot and point lights preserve their rendered depth rects across frames (`VK_ATTACHMENT_LOAD_OP_LOAD` + per-dirty-view `vkCmdClearAttachments`), re-rendering only when their transform/parameters/atlas rect change or when a moving dynamic object overlaps their influence sphere.
- **Visible-Face-Only Point-Light Packing:** Point lights allocate atlas space only for camera-visible cubemap faces (`visibleFaceCount * faceRes × faceRes`) using a compact 18-bit face remap table, rather than reserving all 6 faces.
- **Adaptive Distance-Based PCF Tap Scaling:** Automatically scales Vogel-disk PCF taps by receiver view depth (`16 → 8 → 4 → 1` taps) for high frame rates with 256+ shadow-casting point lights.
