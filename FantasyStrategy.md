# LuEngine Open-World Fantasy Landscape — Architecture & Implementation Strategy (`FantasyStrategy.md`)

This document is the 5-phase design and implementation roadmap for an **open-world procedurally generated fantasy landscape** built natively on **LuEngine** (Vulkan + Flecs 4.1 ECS + Jolt Physics + Chunked `MultiMesh` Instancing + PBR Materials).

It combines and scales up LuEngine's existing foundations into a large, seamless, walkable world:
- **Playable Adventurer & Interactive Meadow** (`examples/grass_demo.cpp`, `src/module/GrassModule.hpp`, `src/module/FireVfxModule.hpp`) — Rigged `Adventurer.gltf` with `AnimationStateMachine`, `CharacterCapsule`, third-person `CharacterCamera`, `Foliage48` V-folded grass blades with wind gusts, `GrassTrampler` bending, and volumetric SDF campfires.
- **Seamless HeightField Physics & Streaming** (`src/physics/PhysicsTerrain.hpp`, `src/physics/PhysicsModule.hpp`, `examples/main_physics_phase4_heightfields.cpp`) — Multi-chunk Jolt `HeightFieldShape` (`TerrainChunk`), seam validation (`validateSeamWith()`), per-cell `TerrainMaterialDef` friction, `PhysicsFocus` + `PhysicsStreamingConfig` hysteresis, and edge/corner-safe `FrozenChunkRegistry`.
- **Instanced Rendering & Procedural Geometry** (`src/core/component/MultiMesh.hpp`, `src/core/instance/MultiMeshInstance.hpp`, `src/shape/Shape.hpp`, `src/core/ResourceHelpers.hpp`) — `MultiMeshMode::Static` with `Foliage48` and `Full256` payloads, zero-compute GPU distance thinning (`MultiMeshParams::setDistanceThinning`), frustum culling (`cullSphere`), procedural `Lu::Shape` meshes, and bindless PBR textures (`shader/mesh_pbr.frag`, `shader/multi_mesh_basic.frag`).

---

## 1. World Vision & Architecture Overview

**Experience:** The Adventurer spawns in a sunlit clearing and can walk, run, and jump freely across a **large, seamless, randomly generated fantasy open world** (seeded, virtually unbounded / multi-kilometer scale) transitioning smoothly through **Sunlit Meadows**, **Ancient Pine Forests**, **Oak Glades**, **Mossy Valleys**, and **Rocky Highlands**.

**Core Streaming Principle:** Everything in the world — **Terrain Visual Meshes**, **Jolt Physics HeightFields**, **Grass `Foliage48` MultiMesh Chunks**, **Trees / Plants / Stones `Full256` MultiMesh Chunks**, and **Trunk/Boulder Colliders** — is generated deterministically from `(worldSeed, chunkCoord)` and streamed in/out purely through **Flecs 4.1 systems** anchored to the player's `PhysicsFocus` position.

### Proposed Module Layout (`examples/fantasy/`)
Keep the open-world simulation cleanly modularized as Flecs modules, launched from `examples/fantasy_world.cpp` (CMake target `lu_fantasy_world`):
- `FantasyWorldConfig.hpp` — `WorldSeed`, chunk dimensions, streaming radii (with hysteresis), per-frame budgets, and biome constants.
- `FantasyTerrainGen.hpp` — Deterministic multi-octave noise, ridged highlands, valley/clearing masks, biome evaluator, height/normal sampler, and `TerrainChunk` height + material-index generator.
- `FantasyShapes.hpp` (or extensions in `src/shape/`) — Procedural 3D shapes for trees (trunks + canopies), bushes, ferns, wildflowers, mushrooms, faceted boulders, pebbles, and standing stones.
- `FantasyTextures.hpp` — Asset registration helper loading custom generated PBR textures from `asset/texture/fantasy/` via `Lu::Assets::registerTexture(...)`.
- `FantasyTerrainStreaming.hpp` — Flecs systems streaming visual terrain chunk meshes and Jolt `TerrainChunk` heightfields around `PhysicsFocus`.
- `FantasyGrassStreaming.hpp` — Flecs systems streaming `Foliage48` grass `MultiMesh` chunks with biome tinting, slope/clearing exclusion, distance thinning, and `GrassTrampler` updates.
- `FantasyVegetationStreaming.hpp` — Flecs systems streaming layered `MultiMesh` batches for trees, understory plants, stones, landmarks, campfires, and static trunk/boulder physics colliders.

### Non-Negotiable LuEngine & Flecs 4.1 Rules
1. **Strict Seam Alignment:** Adjacent `TerrainChunk` heightfields must sample the exact same deterministic `sampleHeight(wx, wz)` function along shared borders (`sampleCount` vertices = `sampleCount - 1` cells), verified with `TerrainChunk::validateSeamWith()`.
2. **Deferred-Safe ECS Mutations:** Chunk creation/destruction systems that spawn or destruct entities and register/unregister GPU meshes must use `.immediate()` in `flecs::PreUpdate` (matching `Grass::BuildField`) and respect per-frame creation/eviction budgets so frame times stay smooth.
3. **Clean GPU & Physics Resource Lifecycles:** When evicting a chunk, destruct its child `MultiMesh`, `Mesh`, collider, and `TerrainChunk` entities (triggering `MultiMeshGpu` cleanup and `TerrainChunk::on_remove`) and call `Lu::Assets::unregisterMeshGeometry(...)` for dynamically created terrain chunk meshes to prevent VRAM leaks.
4. **Clockwise Winding:** All procedural terrain and vegetation geometry must use `VK_FRONT_FACE_CLOCKWISE` winding (matching `grass_demo.cpp` and `Shape.cpp`).
5. **ECS Phase Ordering:** Respect `PreUpdate` (streaming spawn/evict) → `PrePhysics` (hero controller & `CharacterCapsule`) → `Physics` (Jolt step & heightfield streaming) → `OnUpdate` (camera, wind/trampling, campfire/orb updates) → `EcsWorldTransform3D`.

---

## 2. Five-Phase Implementation Roadmap

### Phase 1: Deterministic Open-World Landscape & Physics HeightField Streaming `[DONE]`
**Goal:** Combine the playable Adventurer setup from `examples/grass_demo.cpp` with a deterministic procedural open-world terrain generator and Flecs-driven streaming for both visual terrain meshes and Jolt Physics `TerrainChunk` heightfields.

- **Key Deliverables:**
  - **Adventurer & World Bootstrap (`examples/fantasy_world.cpp`):**
    - Port the rigged `Adventurer.gltf` (`AnimationStateMachine` with `Idle`/`Walk`/`Run`/`Wave` + `UpperBody` mask, `CharacterCapsule`, `CharacterCamera`, `GrassTrampler`, `PhysicsFocus`) and warm directional sunlight from `grass_demo.cpp`.
    - Add a new `lu_fantasy_world` executable target in `examples/CMakeLists.txt`.
  - **Deterministic Terrain & Biome Generator (`FantasyTerrainGen.hpp`):**
    - Seeded 2D gradient/value fBm for rolling hills, domain-warped continental elevation, ridged noise for highland cliffs, and moisture/temperature noise to classify biomes: **Meadow**, **Pine Forest**, **Oak Glade**, **Mossy Valley**, and **Rocky Highlands**.
    - Guarantee a gentle flat clearing around spawn `(0, 0)` (similar to `grass_demo.cpp`'s campfire clearing).
    - Expose `sampleHeight(x, z)`, `sampleNormal(x, z)`, `sampleSlope(x, z)`, and `sampleBiomeWeights(x, z)` so visual meshes, physics heightfields, grass, and vegetation share one exact source of truth.
  - **Flecs Terrain & HeightField Streaming (`FantasyTerrainStreaming.hpp`):**
    - Unified chunk grid (e.g., `chunkWorldSize = 32.0f`, `sampleCount = 33`, `cellSize = 1.0f`, valid for Jolt `blockSize = 2`).
    - Configure `PhysicsStreamingConfig` (`chunkWorldSize = 32.0f`, hysteresis `activateRadius` / `deactivateRadius`, `maxChunkActivationsPerFrame`, `WorldBoundaryPolicy::RequireAllChunks`).
    - Flecs `PreUpdate` immediate system tracks `PhysicsFocus` chunk coordinate `(fcx, fcz)`:
      - **Load ring** (e.g., radius 4–5 chunks for visual terrain, radius 2–3 chunks for physics `TerrainChunk` via `Lu::Module::spawnTerrainChunk` with per-cell `TerrainMaterialDef` for Grass/Dirt/Rock friction).
      - **Evict ring** (outer hysteresis radius) destructs distant terrain chunk entities and calls `Lu::Assets::unregisterMeshGeometry(world, meshName)` to reclaim GPU memory.
      - Per-frame budget (e.g., max 2–4 terrain chunks built per frame) to eliminate traversal hitches.
    - Visual terrain mesh encodes biome colors in vertex color + tiled world-space UVs so biome transitions are immediately readable.
- **Verification Milestone:** Build and run `lu_fantasy_world`. Walk and run continuously 500+ meters in any direction across hills and valleys; verify seamless chunk loading/unloading with zero cracks along chunk borders (`validateSeamWith()` passes), no falling through terrain seams, and steady frame times.

---

### Phase 2: Flecs-Streamed Grass `MultiMesh` (`Foliage48`) & Biome Meadow Layer `[DONE]`
**Goal:** Replace `grass_demo.cpp`'s fixed 40m × 40m `GrassField` with a Flecs-driven streaming grass system that dynamically generates, thins, animates, and evicts `Foliage48` `MultiMesh` chunks around the Adventurer across the entire open world.

- **Key Deliverables:**
  - **Streamed Grass Chunk Manager (`FantasyGrassStreaming.hpp`):**
    - Reuse `MultiMeshPipe::FoliageCompact` (`shader/multi_mesh_foliage_compact.vert/frag`) and `Mesh::CompactGrassBlade` from `Lu::Module::Grass`.
    - Partition grass on a fine streaming grid (e.g., `16 m × 16 m` chunks, `2500–4000` shuffled `Core::FoliageInstance` blades per chunk) with hysteresis radii (e.g., load within `64 m`, evict beyond `80 m`) and a per-frame creation budget (e.g., 2–3 grass chunks/frame).
    - Deterministic per-chunk RNG seeded from `hash(worldSeed, gx, gz)` so revisiting any hillside reproduces the exact same grass clumps.
  - **Biome-Aware Placement & Exclusion:**
    - Modulate blade density, height range, clumpiness, and `lushColor` / `dryColor` tint by `sampleBiomeWeights(x, z)` (tall golden-green meadows, shorter mossy forest floor grass, sparse dry tufts in rocky highlands).
    - Automatically skip grass on steep rocky slopes (`slope > threshold`) and inside deterministic clearing/path masks (and later tree trunk / boulder footprints).
  - **GPU Distance Thinning, Wind & Trampling:**
    - Shuffle blade instances once per chunk and configure `MultiMeshParams::setDistanceThinning(thinStartDist, maxDrawDist, minDensity, minChunkBlades)` for zero-compute LOD.
    - Keep `GrassChunkTag` attached so `Grass::WindAndTrampling` (or an upgraded streaming-aware wind/trampler system) drives rolling wind gusts and smooth `GrassTrampler` bending around the Adventurer everywhere in the world.
- **Verification Milestone:** Run `lu_fantasy_world` and sprint across multiple biomes. Confirm dense swaying grass streams smoothly ahead of the Adventurer, thins naturally with distance, bends around the Adventurer's footsteps, skips steep cliff faces, and cleanly frees distant grass chunks without VRAM growth.

---

### Phase 3: Procedural 3D Shapes for Trees, Plants & Stones `[DONE]`
**Goal:** Author a rich library of procedural 3D `Lu::Shape` mesh generators for trees, understory plants, and rocks so the open world has detailed, varied silhouettes without requiring external 3D art packs.

- **Key Deliverables (`FantasyShapes.hpp` / `src/shape/`):**
  - **Tree Shapes (Split Trunk + Canopy meshes for distinct materials & wind/coloring):**
    - `PineTrunk` & `PineCanopy`: Tapered, slightly curved trunk with root flare; multi-tier overlapping serrated needle cones with subtle radial jitter and vertical vertex-color AO (darker inside, sun-kissed tips).
    - `OakTrunk` & `OakCanopy`: Gnarled trunk splitting into 3–4 primary limbs; clustered displaced icosphere foliage lobes creating an organic broad-leaf crown.
    - `BirchTrunk` & `BirchCanopy`: Slender pale trunk with airy upper foliage clusters.
    - `FallenLog`: Horizontally oriented moss-topped cylinder with bevelled/broken ends.
  - **Understory Plant Shapes:**
    - `BushCluster`: Multi-lobe irregular shrub volume with outward-angled leaf cards/lobes and dark interior AO.
    - `FernRosette`: 5–7 arched, V-folded segmented fronds radiating from a central crown (reusing the ribbed-blade technique from `buildGrassBladeMesh`).
    - `WildflowerCluster`: Thin clustered stems topped with small star/cupped blossom geometry (vertex-colored for meadow yellows, lavender, crimson, and white).
    - `MushroomCluster`: 2–4 curved stems with domed caps of varying sizes for shady forest floors and mossy logs.
  - **Stone & Landmark Shapes:**
    - `FacetedBoulder`: Subdivided icosphere deformed with deterministic multi-frequency ridged/planar noise, flattened base so it seats cleanly into sloped terrain, and crisp faceted or smooth-creased normals.
    - `PebbleCluster`: 4–6 small scattered low-poly stones baked into a single instanced mesh for ground detail.
    - `StandingStone` / `MossyCairn`: Weathered tapered monolith / stacked stone landmark for fantasy atmosphere in clearings and hilltops.
  - **Asset Registration & Variants:**
    - Register 2–3 seeded geometric variants per major category (e.g., `Mesh::Fantasy::PineCanopy_A/B`, `Mesh::Fantasy::Boulder_A/B/C`) via `Lu::Assets::registerShape(...)` with clean UVs and `VK_FRONT_FACE_CLOCKWISE` winding.
- **Verification Milestone:** Add a quick showcase clearing (or debug ring near spawn) displaying every procedural tree, plant, and rock shape side-by-side under directional sunlight. Verify clean normals, zero inverted faces, proper grounding on slopes, and readable silhouettes.

---

### Phase 4: Custom Procedural PBR Textures (`LuEngine/asset/texture/fantasy/`) & Biome Materials `[DONE]`
**Goal:** Generate tileable custom PBR texture sets (Albedo, Normal, Roughness) stored in `LuEngine/asset/texture/fantasy/` and wire them into the terrain and vegetation pipelines for rich surface detail.

- **Key Deliverables:**
  - **Texture Generator Tool & Generated Assets (`asset/texture/fantasy/`):**
    - Create a small, deterministic procedural texture generator (e.g., Python/PIL+NumPy or standalone C++ generator script) that synthesizes seamless tileable `512×512` PNG maps (Albedo, Tangent-Space Normal derived from heightfield gradients, and Roughness) and writes them into `LuEngine/asset/texture/fantasy/`:
      - **Terrain:** `meadow_grass_{albedo,normal,roughness}.png`, `forest_moss_{albedo,normal,roughness}.png`, `highland_rock_{albedo,normal,roughness}.png`, `dirt_soil_{albedo,normal,roughness}.png`.
      - **Trees & Plants:** `pine_bark_{albedo,normal,roughness}.png`, `oak_bark_{albedo,normal,roughness}.png`, `birch_bark_{albedo,normal,roughness}.png`, `foliage_leaves_{albedo,normal,roughness}.png`, `pine_needles_{albedo,normal,roughness}.png`.
      - **Stones:** `mossy_stone_{albedo,normal,roughness}.png`, `weathered_rune_stone_{albedo,normal,roughness}.png`.
  - **Texture Registration (`FantasyTextures.hpp`):**
    - Register all textures at startup via `Lu::Assets::registerTexture(world, "Tex::Fantasy::...", "asset/texture/fantasy/...")`.
    - Bind Albedo (`textures[0]`), Normal (`textures[1]`), and Roughness (`textures[2]`) on `Component::Material` for both regular meshes (`shader/mesh_pbr.frag`) and instanced props (`shader/multi_mesh_basic.frag`, which already supports `textureIds.x/y/z` with tangent-space `applyNormalMap()`).
  - **Textured Terrain Pipeline Upgrade:**
    - Switch terrain chunks from flat `mesh_basic` to `mesh_pbr` with tiled ground textures modulated by biome vertex colors (or a dedicated lightweight terrain splat fragment shader if blending multiple ground textures per fragment is desired in this phase).
- **Verification Milestone:** Inspect `LuEngine/asset/texture/fantasy/` for all generated PNG sets and run `lu_fantasy_world`. Verify bark grain, mossy stone normals, leaf surface texture, and textured PBR ground respond properly to directional sunlight and campfire point lights with no UV stretching or tiling seams.

---

### Phase 5: Flecs-Streamed Open-World Vegetation, Stones, Physics Colliders & Polish `[DONE]`
**Goal:** Populate the entire open world with biome-driven, Flecs-streamed `MultiMesh` layers for trees, plants, and stones, paired with streamed static physics colliders, landmarks, and open-world atmospheric polish.

- **Key Deliverables:**
  - **Layered Flecs Vegetation & Prop Streaming (`FantasyVegetationStreaming.hpp`):**
    - Deterministic per-chunk scatter using Poisson-disc / jittered-grid sampling seeded by `(worldSeed, cx, cz)`, respecting `sampleSlope()`, `sampleBiomeWeights()`, and clearing masks.
    - Group instances per chunk by mesh archetype into `MultiMeshMode::Static` (`Full256`) child entities with accurate `cullSphere` and `MultiMeshParams::setDistanceCulling(...)` / `setDistanceThinning(...)`:
      - **Macro Layer (Load ~160 m, Evict ~192 m):** Pine, Oak, and Birch trees (matched Trunk + Canopy transforms with random yaw/scale/slight tilt), large cliff/field boulders, and rare hilltop Standing Stones.
      - **Meso Layer (Load ~96 m, Evict ~120 m):** Bushes, fallen logs, mushroom clusters near tree bases, and occasional procedural **Campfire Clearings** (reusing `FireVfxModule` + campfire logs from `grass_demo.cpp` as warm points of interest).
      - **Micro Layer (Load ~56 m, Evict ~72 m):** Fern rosettes in forest shade, wildflower clumps in sunlit meadows, and pebble clusters along rocky slopes.
    - Share trunk/boulder/campfire exclusion circles with Phase 2's grass chunk builder so grass doesn't clip straight through boulders or campfires.
  - **Streamed Static Physics Colliders for Trees & Boulders:**
    - For chunks within the active physics radius, spawn lightweight static Jolt `RigidBodyDesc` colliders (cylinders/capsules for tree trunks, spheres/boxes for large boulders) as children of the chunk entity so the Adventurer physically collides with trunks and rocks, and destruct them cleanly when the chunk evicts.
  - **Atmosphere, Telemetry & Soak Verification:**
    - Tune warm golden-hour sunlight, sky/ambient bounce, and optional subtle distance fog / horizon color so distant streamed chunks blend smoothly into the horizon.
    - Add a minimal toggleable debug HUD/console telemetry readout (current biome, chunk `(cx, cz)`, active terrain/grass/prop chunk counts, total streamed instances) and a `--headless` long-walk streaming soak test verifying stable entity counts and zero leaked chunks after traversing 50+ chunks.
- **Verification Milestone:** Explore the completed open world as the Adventurer: walk from the starting campfire clearing through a dense sunlit meadow with wildflowers, into a shaded pine & fern forest with colliding tree trunks and mushroom-lined logs, and up onto a boulder-strewn highland ridge overlooking the valley — with smooth 60+ FPS streaming and zero memory/entity leaks.

---

## 3. Summary Table of the 5 Phases

| Phase | Core Focus | Primary LuEngine Systems Used | Key Output |
| :---: | :--- | :--- | :--- |
| **Phase 1** | Open-World Terrain & Physics Streaming | `PhysicsTerrain`, `PhysicsStreamingConfig`, `PhysicsFocus`, `CharacterCapsule`, `CharacterCamera`, Flecs `PreUpdate` | Infinite/large seamless hills & biomes with matched visual + Jolt HeightField chunk streaming |
| **Phase 2** | Streamed Grass `MultiMesh` (`Foliage48`) | `GrassModule`, `MultiMeshMode::Static`, `Foliage48`, `setDistanceThinning`, `GrassTrampler` | Biome-aware swaying grass chunks streaming around the player with footstep trampling |
| **Phase 3** | Procedural Vegetation & Stone Shapes | `Lu::Shape`, `Assets::registerShape`, `Vertex::Mesh` | Procedural Pine/Oak/Birch trees, bushes, ferns, wildflowers, mushrooms, boulders, pebbles, cairns |
| **Phase 4** | Custom PBR Textures & Materials | `Assets::registerTexture`, `Component::Material::textures[5]`, `mesh_pbr.frag`, `multi_mesh_basic.frag` | Generated tileable Albedo/Normal/Roughness PNGs in `LuEngine/asset/texture/fantasy/` |
| **Phase 5** | Full World Prop Streaming, Colliders & Polish | Flecs chunk streaming, `MultiMesh` (`Full256`), `RigidBodyDesc`, `FireVfxModule` | Dense multi-layer open-world forests, plants, stones, trunk/rock collisions, campfires & soak test |
