# LuEngine AAA Procedural Flora & Natural Environment Strategy (`FloraStrategy.md`)

This document defines an **8-Phase architectural and implementation roadmap** (grouped into **5 Major Sections**, with detailed Sub-Phases `x.1–x.4`) to elevate `src/flora/` (`Lu::Flora`) into a **AAA-grade procedural natural environment & botanical shape library** built natively on **LuEngine** (Vulkan 1.3 + Flecs 4.1 ECS + Jolt Physics + Virtual Shadow Maps + `MultiMesh` GPU Instancing + `SkeletonMesh` Skinning + `Lu::ProcTex`).

> **Scope Note (LODs Out of Scope):** All mesh/impostor LOD generation, LOD simplification, and dithered LOD transitions have been intentionally removed from this strategy. LODs for all `Mesh`, `MultiMesh`, and `SkeletonMesh` assets—selected dynamically by GPU culling shaders—will be designed and implemented engine-wide in a separate **`LODStrategy.md`**. Every generator in `Lu::Flora` focuses on producing clean, high-craft base geometry (keeping existing `LodLevel` parameter signatures intact only where needed for backward compatibility).

> **Deliverable Rule (Visual 3D Showcase per Section):** Every Big Section (`I–V`) **MUST** ship with a runnable interactive 3D Vulkan showcase executable in `examples/flora_section<N>_*.cpp` (registered in `examples/CMakeLists.txt`) with `WASD + Mouse` fly camera, numbered camera teleport presets (`1–5`), `T/Y/C` Time-of-Day controls, and a `--headless` CI sanity check.

---

## Current Progress & Handoff Status (For Next Session)

| Section | Phases | Status | Implemented / Planned Visual Showcase |
|---|---|---|---|
| **Section I: Trees & Watertight Splines** | Phases 1–2 | **`[DONE]`** | `examples/flora_section1_trees.cpp` (`lu_flora_section1_trees`) |
| **Section II: Diverse Stones & Whole Cliffs** | Phase 3 | **`[DONE]`** | `examples/flora_section2_cliffs.cpp` (`lu_flora_section2_cliffs`) |
| **Section III: Non-Tree Plants & AAA Grass** | Phases 4–5 | **`[DONE]`** | `examples/flora_section3_plants_grass.cpp` (`lu_flora_section3_plants_grass`) |
| **Section IV: Living Flora Animation & Interaction** | Phases 6–7 | **`[DONE]`** | `examples/flora_section4_wind_interaction.cpp` (`lu_flora_section4_wind_interaction`) |
| **Section V: PBR Standards, Biome Ecology & QA** | Phase 8 | **`[DONE]`** | `examples/flora_section5_biome.cpp` (`lu_flora_section5_biome`) |

### Engineering Invariants & Bug-Fix Log (Must Preserve in Remaining Sections)

1. **Strict CW Winding (`VK_FRONT_FACE_CLOCKWISE`):**
   - Every outward-facing triangle `(p0, p1, p2)` MUST satisfy `dot(cross(p1 - p0, p2 - p0), outwardNormal) <= 0`.
2. **Tree Branch-Collar & Trunk-Base Watertightness Fixes (Completed in Phase 1):**
   - *Bug Fixed:* Open holes at branch bases and trunk bottoms caused by `capBase = false`, child branches protruding outside low-sided parent cross-sections, and noisy finite-difference normal hints flipping quads inside deep root flutes.
   - *Invariant:* `FloraSplineTube.hpp` uses **analytic Bishop-frame outward radial vectors** for `emitCwTriIndices`, enforces `capBase = true` by default, shares exact `angle = 0` seam positions/normals at `s == 0` and `s == sides`, applies **curvature/flare-adaptive Catmull-Rom ring refinement** (`refineSpineAdaptive`), clamps child Ring 0 inside the parent's polygonal inscribed radius ($R_{\text{parent}}\cos(\pi / N)$) with conformal elliptical collar elongation + parent-normal blending, sinks trunks by `groundSkirtDepth`, and anchors exposed roots at the trunk centerline aligned to buttress flute ridges (`rootButtressPhase`) with optional `terrainHeightSampler`.
3. **Cliff Triangle-Hole & "Melted Rock" Fixes (Completed in Phase 3, Commit `1f3093e`):**
   - *Bug 1 Fixed (Triangle Holes in Dual Contouring):* Orienting Dual-Contouring quads with axis-aligned hints (`(±1,0,0)`) caused steeply tilted/non-planar quads on overhangs, arches, and sea-stacks to flip individual triangles inside-out (backface-culled holes), and tight cell clamping (`0.02 * step`) let adjacent cell vertices collapse and drop sliver triangles.
     - *Invariant:* `FloraCliffs.hpp` uses **exact topological CW quad emission** (`pushQuadExactCw`) driven strictly by sign-change side (`solidA` vs `solidB`) and clamps QEF cell vertices safely inside `[0.14, 0.86] * step`.
   - *Bug 2 Fixed ("Melted Rock" Look):* Smooth `sin()` strata waves + smooth fBm + 100% smooth-averaged normals made cliffs and `SedimentarySlab` look like melted clay/wax.
     - *Invariant:* `FloraCliffs.hpp` uses **3D Worley/Voronoi angular rock-block cleavage** (`worleyRockBlocks3`), **discrete stepped bedding ledges** (no `sin(y)`), blocky angular arch/sea-stack SDF cross-sections, and **crisp dihedral-crease faceted rock normals** (`sharpFacetBlend = 0.76f`). `buildSedimentarySlab` in `FloraRocks.hpp` uses **7 planar half-space cleavage walls + flat top/bottom cuts**, discrete stepped shelves, and `sharpCreaseBlend = 0.78f`.
   - *QA Invariant:* `examples/flora_phase2_test.cpp` enforces **`countDirectedManifoldErrors() == 0`** (every directed half-edge `(a → b)` must have an exact opposite `(b → a)`), which catches BOTH open holes and single backface-flipped triangles. All new solid meshes in Sections III–V should be validated with this check.
4. **Section III Spline Handedness & Plant/Grass Invariants (Completed in Phases 4–5):**
   - *Bug Fixed:* `FloraSplineTube::computeBishopFrames` initialized `frames[0]` left-handed (`n0 = cross(t0, b0)`) while `frames[1..N-1]` computed `currB = cross(currT, currN)` right-handed, causing a 180° twist at ring 0→1 and cap directed-manifold mismatches. Fixed `frames[0]` to `n0 = cross(ref, t0), b0 = cross(t0, n0)`.
   - *Invariant:* All 25 Phase 4 plant archetypes (solid stems, agave swords, climbing/hanging vines, cattails, cacti, fungi, moss cushions) pass `countDirectedManifoldErrors() == 0`, and `SurfaceSample` is shared in `FloraTypes.hpp` for direct `cliff.queryNearestSurface(p)` vine crawling.
5. **LuEngine Build & Shader Notes:**
   - **CMake / MSVC:** Build in `c:\Users\robry\Documents\github\LuEngine\build` (`--config Release`). On Windows PowerShell 5.1, chain commands with `;` / `if ($LASTEXITCODE -eq 0) { ... }` (not `&&`).
   - **Shaders:** `glslc.exe` is available at `C:\VulkanSDK\1.4.357.0\Bin\glslc.exe`. Compile new `.vert`/`.frag`/`.comp` shaders directly to `.spv` in `shader/`. When writing VSM-enabled fragment shaders, compute depth bias with `vsmEffectiveDepthBias(light.type, vsmNdcZ, proj.shadowParams.z)` (see `shader/mesh_cliff_triplanar.frag` and `shader/mesh_pbr_atmo.frag`).
   - **Existing Tests:** Always keep `lu_flora_phase2_test.exe` and `lu_flora_phase4_test.exe` passing alongside any new section showcase `--headless` checks.

---

## Target `src/flora/` & Shader Architecture

```text
LuEngine/
├── src/flora/
│   ├── FloraTypes.hpp               # [DONE] CollarMode, GrowthSolver, fbm3Vec, catmullRom, Bounds3D
│   ├── FloraSplineTube.hpp          # [DONE] Watertight Bishop sweeper, collar skirts, ovality, knots
│   ├── FloraTreeGrammar.hpp         # [DONE] Pipe-model forking, hybrid space colonization, fBm spines
│   ├── FloraFoliageCards.hpp        # [DONE] Curved cards, multi-atlas tiles, sun-tracking, hanging moss
│   ├── FloraSpecies.hpp             # [DONE] 10 AAA Tree archetypes (Pine, Oak, Birch, Willow, Spruce, CoastalPine, Redwood, MultiStemBirch, AutumnMaple, DeadSnag)
│   ├── FloraRocks.hpp               # [DONE] 8 Geological stone families + crisp planar cleavage
│   ├── FloraCliffs.hpp              # [DONE] 3D SDF + Dual Contouring cliffs, overhangs, arches, sea-stacks, mesas + colliders
│   ├── FloraPlants.hpp              # [DONE] Composable non-tree plant grammars (Shrubs, Ferns, Vines/Ivy, Flowers, Aquatic, Fungi, Arid)
│   ├── FloraGrass.hpp               # [DONE] Multi-blade clumps, seed panicles, 8 grass/groundcover species
│   ├── FloraWindField.hpp           # [DONE] Unified CPU/GPU global wind, gust fronts, turbulence & wind-shadow volumes
│   ├── FloraInteraction.hpp         # [DONE] World-space persistent Bend/Trample Map & viscoelastic recovery
│   ├── FloraSkeletonBuilder.hpp     # [DONE] Multi-depth spring-rigged SkeletonAsset + directional recoil + chop hooks
│   └── FloraBiome.hpp               # [DONE] Unified PBR catalog, ecological placement rules, nurse logs, cliff-to-talus & canopy-shade layering
├── shader/
│   ├── mesh_cliff_triplanar.frag    # [DONE] World-space triplanar PBR + Whiteout normals + VSM + atmosphere
│   ├── flora_wind_pivot.glsl        # [DONE] Pivot-baked 4-tier arc-length-preserving GPU wind + normal rotation
│   ├── flora_trample_map.glsl       # [DONE] Persistent world-space bend-map sampling & spring-back update
│   ├── multi_mesh_tree_wind.vert    # [DONE] Upgraded instanced tree/plant shader (pivot wind + bend map + shockwaves)
│   └── vsm_multimesh_tree_wind.vert # [DONE] 1:1 lockstep VSM shadow pass for upgraded pivot wind
└── examples/
    ├── flora_section1_trees.cpp     # [DONE] Section I Visual 3D Showcase (lu_flora_section1_trees)
    ├── flora_section2_cliffs.cpp    # [DONE] Section II Visual 3D Showcase (lu_flora_section2_cliffs)
    ├── flora_section3_plants_grass.cpp    # [DONE] Section III Visual 3D Showcase (lu_flora_section3_plants_grass)
    ├── flora_section4_wind_interaction.cpp# [DONE] Section IV Visual 3D Showcase (lu_flora_section4_wind_interaction)
    └── flora_section5_biome.cpp           # [DONE] Section V Visual 3D Showcase (lu_flora_section5_biome)
```

---

## Section I: Architectural Foundation & Tree Geometry Mastery (Phases 1–2) `[DONE]`

### Phase 1: Topological Integrity, Hole Elimination & Botanical Spline Engine `[DONE]`
- **Sub-Phase 1.1 — Analytic Winding & Zero-Hole Manifold Tube Sweeper (`FloraSplineTube.hpp`) `[DONE]`:** Analytic Bishop-frame outward vectors for CW winding, watertight `capBase = true` default, exact UV-seam position/normal closure, and `refineSpineAdaptive` Catmull-Rom subdivision in flare/collar/bend zones.
- **Sub-Phase 1.2 — Seamless Branch-Collar Welding & Parent-Surface Projection (`FloraSplineTube.hpp`, `FloraTreeGrammar.hpp`) `[DONE]`:** Parent polygonal inscribed radius clamp, Ring-0 containment inside parent, conformal elliptical branch-bark-ridge elongation, and parent-normal transfer across collars.
- **Sub-Phase 1.3 — Slope-Conforming Ground Skirt & Continuous Root Buttress Manifolds `[DONE]`:** Deep `groundSkirtDepth`, core-anchored exposed roots aligned to buttress flute ridges, and optional `terrainHeightSampler` callback.
- **Sub-Phase 1.4 — Multi-Octave Organic Splines & Cross-Sectional Sculpting `[DONE]`:** 3-octave 3D fBm vector curvature (`Math::fbm3Vec`), compression-wood vertical ovality, helical bark twist, and localized bark knots/burls.

### Phase 2: AAA Realistic Trees — Pipe-Model Forking, Space Colonization & Species Expansion `[DONE]`
- **Sub-Phase 2.1 — Dichotomous & Sympodial Forking + Da Vinci's Pipe Model `[DONE]`:** True Y-forking on trunk & primary boughs obeying $R_p^n = \sum R_c^n$.
- **Sub-Phase 2.2 — Hybrid Space Colonization, Phototropism & Self-Avoidance `[DONE]`:** Crown attraction cloud + sibling branch repulsion + prevailing-wind flagging (`windFlagDir`, `windFlagStrength`).
- **Sub-Phase 2.3 — Volumetric Foliage Assemblies, Deadwood & Hanging Moss `[DONE]`:** Multi-atlas UV tile support (`atlasTiles`), phototropic `sunTrackingTilt`, shed lower deadwood stubs, and hanging moss/lichen drapery (`appendHangingDrapeCard`).
- **Sub-Phase 2.4 — Expanded 10-Species AAA Tree Library (`FloraSpecies.hpp`) `[DONE]`:** Upgraded `Pine`, `Oak`, `Birch`, `ElderWillow` + 6 new archetypes: `AlpineSpruce`, `CoastalPine`, `AncientRedwood`, `MultiStemBirch`, `AutumnMaple`, `DeadSnag`.

### Section I Visual Showcase (`examples/flora_section1_trees.cpp` — `lu_flora_section1_trees`) `[DONE]`
- Interactive 3D arboretum displaying all 10 tree species, a **Bare-Wood "Anatomy" Ancient Oak** (`emitFoliage = false`) for close-up inspection of watertight collars/forks, and a **Sloped-Hill Oak** on a 25° hillside proving zero trunk-base holes. Camera presets `1–4`, `T/Y/C` Time-of-Day, and `--headless` sanity check.

---

## Section II: Geological Sculpting — Diverse Stone Types & Full Procedural Cliffs (Phase 3) `[DONE]`

### Phase 3: Multi-Geology Rock Library & Whole Procedural Cliff Systems `[DONE]`
- **Sub-Phase 3.1 — Crisp Fracture Geometry, Sharp Creases & Weathering Attributes (`FloraRocks.hpp`) `[DONE]`:** True half-space planar cleavage (`min(r, d / dot(dir, n))` with micro-bevel), dihedral-aware sharp creases, crevice AO, convex edge-wear, and moss-top modulation.
- **Sub-Phase 3.2 — 8 Geological Stone Families (`FloraRocks.hpp`) `[DONE]`:** `GraniteBoulder`, `BasaltColumnCluster`, `SedimentarySlab` (7-plane cleaved + stepped ledges), `AlpineSlateShard`, `RiverCobble` (with wet waterline), `TalusScree`, `CrystalOutcrop`, and `StandingStoneRuin` / `buildDolmenRuin`, all dispatched via `Rocks::buildRock`.
- **Sub-Phase 3.3 — Whole Procedural Cliffs, Overhangs, Ledges & Arches (`FloraCliffs.hpp`) `[DONE]`:** 3D SDF + Dual Contouring with exact topological CW quad emission (`pushQuadExactCw`), QEF sharp-feature clamping (`[0.14, 0.86] * step`), 3D Worley/Voronoi angular rock-block joints, discrete stepped bedding shelves, and crisp dihedral-crease rock normals. Implements `buildCliffWall`, `buildSeaStack`, `buildRockArch`, `buildMesaButte`, `talusAnchorPoints`, `queryNearestSurface` (for Phase 4 vines), and watertight `colliderMesh` export for Jolt Physics.
- **Sub-Phase 3.4 — Triplanar Cliff Shader (`shader/mesh_cliff_triplanar.frag`) `[DONE]`:** World-space triplanar PBR projection + Whiteout normal blending + macro strata break-up + 16-tap VSM shadows + Rayleigh/Mie aerial perspective.

### Section II Visual Showcase (`examples/flora_section2_cliffs.cpp` — `lu_flora_section2_cliffs`) `[DONE]`
- Interactive 3D Geological Park featuring a 34 m Stratified Sandstone Cliff Escarpment (with overhangs, basalt toe stacks, talus scree, and rim-top Coastal Pine), a fly-through Limestone Rock Arch, a wave-undercut Coastal Basalt Sea-Stack, a Highland Mesa Butte, and an 8-Family Stone Specimen Gallery. Camera presets `1–5`, `T/Y/C` Time-of-Day, and `--headless` sanity check.

---

## Section III: Botanical Diversity — Non-Tree Plants & Next-Gen Realistic Grass (Phases 4–5) `[DONE]`

This section expands LuEngine's flora beyond trees—introducing a **composable non-tree botanical grammar** (`FloraPlants.hpp`) and replacing the single-blade grass mesh in `GrassModule.hpp` with a **multi-species, multi-blade photorealistic grass system** (`FloraGrass.hpp`).

---

### Phase 4: Composable Non-Tree Plant Grammar (`FloraPlants.hpp`) `[DONE]`

Replace the 4 fixed understory functions in `FloraSpecies.hpp` (keeping them as backward-compatible wrappers) with a modular **Plant Architecture Engine** supporting 7 botanical growth forms:

- **Sub-Phase 4.1 — Woody Shrubs, Hedges, Brambles & Berry Bushes**
  - Multi-stem basal branching grammar (`ShrubDesc`) with configurable canopy density, arching thorny cane mode (blackberry brambles / wild roses), low spreading ground-juniper mode, and flowering/fruiting node attachments (berries, blossoms, seed pods).
  - Full `VertexSkinHint` + wind-stiffness metadata per stem so bushes sway and part realistically when brushed.
  - Ensure all woody stems are watertight (`capBase = true`, `capTip = true`).

- **Sub-Phase 4.2 — Rosettes, Ferns & Tropical Broadleaf Plants**
  - Generalized **Phyllotactic Rosette Builder** (`RosetteDesc`) supporting multi-tier spiral fronds/leaves with species-specific cross-sections: V-ribbed fern rachis + curled unfurling central fiddlehead shoots, deeply lobed monstera splits, cupped hosta blades, thick rigid agave/yucca swords with terminal spines.
  - Presets: **Sword Fern**, **Bracken**, **Forest Hosta**, **Tropical Banana / Elephant Ear**, and **Desert Agave**.

- **Sub-Phase 4.3 — Surface-Conforming Climbing Vines, Ivy & Hanging Lianas**
  - **Surface-Crawling Vine Solver (`buildClimbingVine`)**: given a surface query callback (such as `CliffBuildResult::queryNearestSurface` from Phase 3 or a tree trunk surface), grow branching vine tendrils that project onto and hug bark/rock crevices, spawning outward-oriented ivy leaves along the nodes.
  - **Hanging Curtain Vines / Cave Creepers (`buildHangingVine`)**: catenary/gravity-draped spline strands hanging from cliff overhangs and tree boughs, with pendulum wind weights baked into `VertexSkinHint`.

- **Sub-Phase 4.4 — Wildflower Inflorescences, Wetland/Aquatic Flora, Fungi & Arid Plants**
  - **Botanical Inflorescence Engine (`FlowerDesc`)**: distinct real-world flower architectures — **Solitary Cups** (poppies, anemones), **Vertical Spikes/Racemes** (lavender, lupine, foxglove), **Flat Umbels** (yarrow), and **Composite Heads** (daisies, dandelions, sunflowers) — with basal leaf rosettes and bud/bloom variation.
  - **Wetland & Aquatic Flora**: Tall **Cattails / Bulrushes** (cylindrical brown flower spikes + sheathing blades), **Water Lilies** (notched floating pads + multi-ring lotus blossoms), and **Kelp / Seaweed ribbons**.
  - **Fungi & Forest Floor Detritus**: Gilled toadstool clusters, **Shelf / Bracket Polypores** (attachable to trunks/logs), puffballs, and **Mossy Cushion Mounds**.
  - **Arid & Desert Plants**: Ribbed **Columnar Cacti (Saguaro)** with curved arms, segmented **Prickly Pear pads**, and **Sagebrush**.

---

### Phase 5: AAA Grass System — Multi-Species Clumps, Seed Heads & Photorealistic Meadows (`FloraGrass.hpp`) `[DONE]`

Upgrade LuEngine's grass from a single duplicated 6-segment blade (`GrassModule.hpp:L75`) to a **AAA multi-species procedural grass & groundcover system** compatible with `Foliage48` MultiMesh compaction and VSM shadows.

- **Sub-Phase 5.1 — Organic Multi-Blade Clump & Tuft Builder (`FloraGrass.hpp`)**
  - Build **clustered grass tufts** (3–9 distinct blades per mesh asset) with radial splay from a shared root crown, varied heights, widths, longitudinal arch, axial twist, and **short dry/yellow base thatch blades** nestled inside the lower clump.
  - Bake **root-to-tip Ambient Occlusion**, per-blade random tint variation into vertex color, and **cylindrically puffed normals** so blades catch grazing rim light and subsurface translucency without harsh flat-card edges.

- **Sub-Phase 5.2 — Diverse Grass & Groundcover Species Library (8+ Species)**
  - Parametric presets in `Lu::Flora::Grass`:
    1. **Meadow Fescue** (lush arching V-ribbed blades)
    2. **Tall Prairie / Wild Wheatgrass** (tall slender stems topped with **3D geometric/card seed panicles & grain ears**)
    3. **Woodland Sedge / Forest Grass** (wide, deeply arched dark emerald shade tufts)
    4. **Clover & Broadleaf Groundcover** (low trifoliate clover clusters & plantain leaves)
    5. **Marsh Reeds & Rush** (tall stiff waterfront stalks with feathery plume tops)
    6. **Coastal Dune Marram Grass** (wiry wind-bent blue-green tussocks)
    7. **Alpine Short Tussock** (compact dense golden-olive highland tufts)
    8. **Dry Savanna Bunchgrass** (sun-bleached ochre radial fountain clumps)

- **Sub-Phase 5.3 — `GrassModule` Multi-Species Palette Integration (`src/module/GrassModule.hpp`)**
  - Extend `Lu::Component::GrassField` to accept a **weighted multi-species palette** (`std::vector<GrassSpeciesLayer>`) driven by spatial noise/moisture/slope masks (e.g., 55% Meadow Fescue + 25% Tall Wheatgrass with seed heads + 20% Clover) batched cleanly into chunked `Foliage48` MultiMeshes (keeping legacy single-blade `GrassField` defaults 100% backward compatible).

- **Sub-Phase 5.4 — Photorealistic Grass Shading & Micro-Detail (`shader/multi_mesh_foliage_compact.frag`)**
  - Add **anisotropic specular sheen** along blade midribs (plus optional morning dew/wetness), **view-dependent backlit Subsurface Scattering (SSS)** weighted by blade thickness, and **macro ground color inheritance** near blade roots so grass blends seamlessly into terrain.

---

### Section III Visual Showcase (`examples/flora_section3_plants_grass.cpp` — `lu_flora_section3_plants_grass`) `[DONE]`

- **Interactive 3D Botanical Garden & Riparian Meadow** showcasing:
  - A **Multi-Species Meadow** (Meadow Fescue + Tall Wheatgrass with seed panicles + Clover + Lupine/Poppy/Daisy wildflower patches) swaying in the breeze with interactive trampling,
  - A **Wetland Pond / Stream Edge** with Cattails, Water Lilies, Marsh Reeds, and Sword Ferns,
  - A **Cliff & Tree Surface-Vine Exhibit** demonstrating `buildClimbingVine` ivy crawling over a Phase 3 cliff wall + hanging lianas + shelf polypores on a fallen log,
  - An **Arid Corner** with Saguaro Cacti, Prickly Pear, and Agave rosettes + a **Botanical Specimen Walkway** with `1–5` camera presets and `--headless` sanity check.

```cpp
// Section III Target API Example
Lu::Flora::VineDesc ivyDesc{};
ivyDesc.strandCount  = 8;
ivyDesc.maxLength    = 5.5f;
ivyDesc.surfaceQuery = [&](const glm::vec3& p) { return cliff.queryNearestSurface(p); };
Lu::Flora::FloraBuildResult cliffIvy = Lu::Flora::Plants::buildClimbingVine(ivyDesc, 4101u);

Lu::Flora::FloraBuildResult cattails = Lu::Flora::Plants::buildCattailCluster(9, 4102u);
Lu::Flora::FloraBuildResult lupines  = Lu::Flora::Plants::buildInflorescence(Lu::Flora::FlowerPresets::wildLupineSpike(), 4103u);

Lu::Flora::MeshData fescueClump = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::meadowFescueDesc(), 501u);
Lu::Flora::MeshData wheatClump  = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::wildWheatDesc(),    502u);
Lu::Flora::MeshData cloverPatch = Lu::Flora::Grass::buildClump(Lu::Flora::Grass::cloverPatchDesc(),  503u);
```

---

## Section IV: Next-Generation Living Flora Animation & World Interaction (Phases 6–7) `[DONE]`

This section upgrades both **GPU instanced wind** (`tree_wind.glsl`, `foliage_wind.glsl`) and **skeletal hero flora animation** (`FloraSkeletonBuilder.hpp`) to deliver physically grounded motion with **accurate rotated lighting normals, traveling gusts, and persistent character/physics interaction**.

---

### Phase 6: Pivot-Baked Hierarchical GPU Wind, Normal Recalculation & Coherent Gust Fields `[DONE]`

- **Sub-Phase 6.1 — Pivot-Baked Vertex Encoding (SpeedTree / Pivot Painter Architecture)**
  - Pack hierarchical branch pivot metadata during `Lu::Flora` mesh generation (via per-branch pivot SSBO / vertex attributes indexed by `branchIndex`): Level 0 Trunk pivot, Level 1 Primary Bough attachment pivot + axis + phase, Level 2–3 Limb/Twig pivot + leaf flutter weight.
  - Perform **arc-length-preserving Rodrigues rotations** around each hierarchy level's pivot in `shader/flora_wind_pivot.glsl` (Leaf flutter → Limb sway → Bough bend → Trunk cantilever), eliminating branch shearing and leaf detachment.

- **Sub-Phase 6.2 — Analytic Normal & Tangent Rotation in Wind Shaders**
  - Fix the current bug in `shader/tree_wind.glsl` where `worldNormal` is never modified: apply the exact composite rotation from trunk bend, branch sway, and leaf flutter to `worldNormal` so sunlight and backlit SSS shimmer dynamically across moving canopies.
  - Guarantee **1:1 bitwise-equivalent vertex deformation** between `multi_mesh_tree_wind.vert` and `vsm_multimesh_tree_wind.vert` for crisp, lockstep VSM shadows.

- **Sub-Phase 6.3 — Unified Global Wind Field, Traveling Gust Fronts & Wind Shadowing (`FloraWindField.hpp`)**
  - Unify wind across `GrassModule`, instanced `MultiMesh` trees/plants, and `SkeletonMesh` hero trees via ECS `GlobalWindState`: advected 2D/3D curl turbulence, traveling gust fronts, leeward wind-shadow volumes behind cliffs/buildings, and smoothly interpolatable weather presets (`DeadCalm`, `SummerBreeze`, `BriskAutumn`, `ThunderstormGale`).

- **Sub-Phase 6.4 — Foliage Micro-Dynamics (Torsional Edge Flutter & Raindrop Impulses)**
  - Upgrade leaf card motion to dual-axis torsional flutter around the central stem axis + optional high-frequency raindrop tap bobs during rainy weather.

---

### Phase 7: Persistent Interactive Trampling, Directional Skeletal Physics & Environmental Dynamics `[DONE]`

- **Sub-Phase 7.1 — World-Space Persistent GPU Bend / Trample Map (`FloraInteraction.hpp`, `shader/flora_trample_map.glsl`)**
  - Replace the 4-sphere instantaneous trampling limit with a **camera-centered scrolling 2D `RG16F` Storage Texture** (`512×512` covering `64 m × 64 m` around the player):
    - Any `FloraInteractor` entity stamps directional bend `(bendX, bendZ)` into the map each frame (supports hundreds of interactors at constant GPU cost).
    - A compute pass decays the map with a **viscoelastic spring-back curve** (`recoveryTime = 2.5–6.0 s`), leaving realistic temporary trails through tall grass, wheat, ferns, and wildflowers.

- **Sub-Phase 7.2 — Directional Spring-Damper Skeletal Physics for Hero Flora (`FloraSkeletonBuilder.hpp`)**
  - Upgrade `FloraSkeletonBuilder.hpp` with multi-depth rigs (up to 64 bones) with inertia/stiffness scaled by branch geometry ($k \propto R^4 / L^3$) plus a real-time **directional spring-damper recoil solver** blended over the wind animation graph so brushing a sapling or hitting a bough bends the exact affected branches away from the impact vector.

- **Sub-Phase 7.3 — Impulse Waves, Explosions & Creature/Wind-Burst Coupling**
  - Support transient radial shockwaves (`FloraImpulseEvent`: origin, maxRadius, peakForce, waveSpeed) stamped into both the GPU Bend Map and nearby hero skeletons.

- **Sub-Phase 7.4 — Breakable / Chop-Down & Seasonal Modulation Hooks**
  - Expose clean cut-plane / fall hooks for choppable hero trees (`Jolt RigidBody` fall + canopy bounce) and seasonal stiffness/rustle parameters.

---

### Section IV Visual Showcase (`examples/flora_section4_wind_interaction.cpp` — `lu_flora_section4_wind_interaction`) `[DONE]`

- **Interactive 3D Storm & Trample Playground** featuring:
  - A playable/orbiting trampler orb & fly-camera interactor leaving **persistent viscoelastic trails** through tall wheatgrass, ferns, and wildflowers,
  - Pivot-baked instanced forest + skeletal hero oak & willow reacting in 1:1 lockstep with VSM shadows,
  - Hotkeys to cycle weather (`DeadCalm → SummerBreeze → BriskAutumn → ThunderstormGale`), trigger a **radial shockwave blast (`Space`)**, and inspect wind-shadowing behind a cliff wall (`1–4` camera presets + `--headless` sanity check).

---

## Section V: PBR Material Standards, Ecological Biome Composition & Automated QA (Phase 8) `[DONE]`

*(Note: Multi-LOD generation, impostors, and GPU-culling LOD selection are handled separately in `LODStrategy.md`.)*

---

### Phase 8: PBR Vertex Standards, Ecological Biome Composition & Headless AAA QA `[DONE]`

- **Sub-Phase 8.1 — Unified `Lu::Flora` ↔ `Lu::ProcTex` PBR Vertex & Material Contract**
  - Standardize vertex color, UV, and material channel packing across all trees, plants, grass clumps, rocks, and cliffs (AO, wetness/moss mask, edge-wear, wind hierarchy, subsurface thickness) and add a `Lu::Flora::registerDefaultCatalog(world)` helper wired cleanly to `Lu::ProcTex`.

- **Sub-Phase 8.2 — Ecological Biome Composition & Placement Grammar (`FloraBiome.hpp`)**
  - Build a deterministic **Ecological Scatter & Composition Engine**:
    - **Slope, Altitude & Moisture Rules:** Cliffs on steep slopes (`> 38°`) with automatic talus skirts and rim-top wind-swept pines; ferns, sedge, and moss clustered inside tree canopy shade and near stream moisture; wildflowers and wheatgrass in sunlit clearings.
    - **Ecological Guilds / Micro-Compositions:** Nurse logs (fallen mossy log + bracket fungi + fern ring + sapling), boulder outcrops (granite + talus pebbles + creeping ivy + sedge), and grove clearings.
    - **Poisson-Disk & Radius-Aware Relaxation:** Guarantees zero trunk-inside-boulder or cliff-clipping overlaps while preserving organic clumping.

- **Sub-Phase 8.3 — Automated Headless AAA Quality, Topology & Performance Verification Suite**
  - Expand `examples/flora_phase2_test.cpp` and `examples/flora_phase4_test.cpp` into a complete headless QA gate verifying every tree, stone, cliff, plant, and grass species:
    1. **Directed-Manifold Watertightness & Winding Audit:** `countDirectedManifoldErrors() == 0` on all closed solids, zero NaN/Inf vertices, zero degenerate triangles, strict `VK_FRONT_FACE_CLOCKWISE` alignment, unit normals.
    2. **Animation & Shadow Lockstep Audit:** Zero detached collars at gale wind, unit-length rotated normals, and verified persistent trample decay curves.
    3. **Biome Generation Determinism & Overlap Audit:** Zero illegal trunk/boulder overlaps and reproducible seeded scatter.

### Section V Visual Showcase (`examples/flora_section5_biome.cpp` — `lu_flora_section5_biome`) `[DONE]`

- **Interactive 3D Alpine-to-Valley Living Biome** combining every single system from Sections I–V (watertight 10-species forests, SDF cliffs/arches/basalt toes, climbing vines, multi-species meadows with seed heads, pivot-baked storm wind, persistent trample trails, and ecological guild placement) with camera presets `1–5` and `--headless` QA validation.

---

## Summary Roadmap & Dependencies

| Section | Phase | Status | Core Deliverable | Key Files |
|---|---|---|---|---|
| **I. Foundation & Trees** | **Phase 1** | `[DONE]` | Zero-hole collar welding, analytic CW winding, slope-safe root skirts, fBm splines | `FloraSplineTube.hpp`, `FloraTreeGrammar.hpp` |
| **I. Foundation & Trees** | **Phase 2** | `[DONE]` | Dichotomous forking, Da Vinci pipe model, space colonization, 10 hero tree species + showcase | `FloraTreeGrammar.hpp`, `FloraSpecies.hpp`, `flora_section1_trees.cpp` |
| **II. Stones & Cliffs** | **Phase 3** | `[DONE]` | 8 geological stone types + SDF/Dual-Contouring whole cliffs, triplanar PBR + showcase | `FloraRocks.hpp`, `FloraCliffs.hpp`, `mesh_cliff_triplanar.frag`, `flora_section2_cliffs.cpp` |
| **III. Plants & Grass** | **Phase 4** | `[DONE]` | Composable non-tree plant grammar (shrubs, ferns, surface vines, flowers, aquatic, fungi, arid) | `FloraPlants.hpp` |
| **III. Plants & Grass** | **Phase 5** | `[DONE]` | Multi-blade grass clumps, seed panicles, 8+ grass species, multi-species `GrassField` + showcase | `FloraGrass.hpp`, `GrassModule.hpp`, `flora_section3_plants_grass.cpp` |
| **IV. Living Animation** | **Phase 6** | `[DONE]` | Pivot-baked 4-tier GPU wind, normal rotation, unified gust/turbulence & VSM lockstep | `FloraWindField.hpp`, `flora_wind_pivot.glsl`, `multi_mesh_tree_wind.vert` |
| **IV. Living Animation** | **Phase 7** | `[DONE]` | Persistent GPU Bend/Trample Map (spring-back trails), directional spring skeletons + showcase | `FloraInteraction.hpp`, `FloraSkeletonBuilder.hpp`, `flora_section4_wind_interaction.cpp` |
| **V. Ecology & QA** | **Phase 8** | `[DONE]` | Unified PBR vertex/material contract, `FloraBiome.hpp` ecology, headless QA + biome showcase | `FloraBiome.hpp`, `flora_section5_biome.cpp` |
