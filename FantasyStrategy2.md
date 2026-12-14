# LuEngine Fantasy Open World v2 — AAA Visuals, Procedural Libraries & Atmosphere Strategy (`FantasyStrategy2.md`)

This document is the **5-Phase architectural and implementation roadmap** to elevate `examples/fantasy_world.cpp` from its Phase 1–5 baseline (`FantasyStrategy.md`) into a **AAA-grade open-world fantasy showcase** built natively on **LuEngine** (Vulkan 1.3 + Flecs 4.1 ECS + Jolt Physics + Virtual Shadow Maps + `MultiMesh` GPU Instancing + `SkeletonMesh` Skinning).

Rather than hardcoding assets inside `examples/fantasy/`, this strategy first constructs **two reusable, high-craft C++20 engine libraries**—a **Procedural PBR Texture Synthesis Library (`Lu::ProcTex`)** and a **Procedural Botanical & Natural Shape Library (`Lu::Flora`)**—then pairs them with **Virtual Shadow Mapping (VSM)**, a **physically based sky-sphere & sun horizon experience**, **procedural skeletal + vertex-shader flora animation**, and **multi-biome terrain splatting**.

---

## 1. Current Baseline Audit & AAA Gap Analysis

Inspecting `examples/fantasy_world.cpp`, `examples/fantasy/*`, and LuEngine's core renderer reveals both the current visual bottlenecks and the powerful engine features already ready to unlock:

| Area | Current `fantasy_world.cpp` Baseline | AAA Target in `FantasyStrategy2.md` |
|---|---|---|
| **Textures** | Single-header `FantasyTextures.hpp` generating 7 basic 512×512 opaque maps (no alpha cutouts, no AO/height/translucency, no multi-layer weathering). | Reusable `src/proctex/` C++20 library generating 1024×1024 PBR sets (Albedo, Normal, Roughness, AO, Height, Alpha-Cutout & Translucency masks) with direct `Core::TextureCpu` upload + disk caching. |
| **Trees & Plants** | Simple cones, icosphere blobs, and basic swept tubes in `FantasyShapes.hpp`; canopies are solid opaque volumes. | Reusable `src/flora/` C++20 library with parallel-transport bent/branching cylinders, root buttresses, multi-order limbs/twigs, alpha-tested foliage cards/fronds, realistic understory plants, and auto-LODs. |
| **Lighting & Shadows** | `FantasySunLight` has `castShadows = false`; static terrain/props lack `Component::Static`; `multi_mesh_basic.frag` uses Blinn-Phong + 4-tap PCF without subsurface scattering. | Full LuEngine **VSM** directional clipmaps (`castShadows = true`, `ShadowSettings`, `Component::Static` dual-cache), 16-tap PCSS/SMRT soft shadows, alpha-tested dappled canopy shadows, and Cook-Torrance PBR + foliage subsurface scattering. |
| **Sky & Horizon** | Static 24×40 vertex-colored sphere (`buildSkyDomeGeometry`) using `mesh_basic.frag`; no clouds, no aerial perspective, hard chunk pop-in at the horizon. | Per-fragment physically based **Rayleigh + Mie sky sphere** with limb-darkened sun disc, animated procedural cloud layers, dynamic time-of-day arc, and unified atmospheric horizon fog (`atmosphere_common.glsl`). |
| **Flora Motion** | Only `Foliage48` grass sways; all trees, bushes, ferns, and wildflowers are completely rigid. | Dedicated **Living Flora Animation** phase: procedural `SkeletonAsset` + `AnimationClip` rigging (`SkeletonMesh`) for hero/interactive trees & bushes, plus hierarchical GPU vertex-shader wind (`tree_wind.glsl`) in 1:1 lockstep with VSM shadows for instanced forests. |
| **Terrain Material** | Single tiled `terrain_ground` texture tinted by vertex color; steep highland cliffs stretch UVs. | 4-layer biome PBR splat shader (Meadow Turf, Forest Moss, Dirt Path, Highland Rock) with slope-driven **triplanar cliff projection** and macro-variation break-up. |

### Target Repository Layout (New Reusable Libraries & Shaders)

```text
LuEngine/
├── src/
│   ├── proctex/                        # Phase 1: Generic Procedural PBR Texture Library (CMake target: proctex_lib)
│   │   ├── CMakeLists.txt
│   │   ├── ProcTexTypes.hpp            # FloatImage, PbrMaterialMaps, Channel packing, sRGB/Linear helpers
│   │   ├── ProcTexNoise.hpp            # Tileable Perlin/Simplex fBm, Domain Warp, Ridged, Worley (F1/F2/Edge/ID), Anisotropic
│   │   ├── ProcTexOps.hpp              # Blend modes, Height-to-Normal (Scharr), Cavity/AO, RNM normal blend, Weathering
│   │   ├── ProcTexBotanical.hpp        # Alpha-tested leaf cards, conifer needle sprays, fern fronds, bark plates
│   │   ├── ProcTexPresets.hpp          # High-craft biome/bark/foliage/stone/soil/moss/rune recipes
│   │   └── ProcTexBridge.hpp           # Multithreaded bake, versioned PNG cache, direct Lu::Assets::registerTexture
│   ├── flora/                          # Phase 2 & 4: Generic Procedural Botanical & Shape Library (CMake target: flora_lib)
│   │   ├── CMakeLists.txt
│   │   ├── FloraTypes.hpp              # MeshData, BranchSegment, SkeletonHint, LodChain, WindWeights
│   │   ├── FloraSplineTube.hpp         # Parallel-transport (Bishop) bent/tapered/fluted cylinder & branch collar sweeper
│   │   ├── FloraTreeGrammar.hpp        # Multi-order recursive branching (gravitropism, phototropism, root flares)
│   │   ├── FloraFoliageCards.hpp       # Curved leaf clusters, conifer bough fronds, vertex AO & wind-hierarchy baking
│   │   ├── FloraSpecies.hpp            # Pine/Spruce, Ancient Oak, Silver Birch, Elder Willow, Ferns, Bushes, Flowers, Fungi
│   │   ├── FloraRocks.hpp              # Voronoi-fractured boulders, layered cliff outcrops, hollow logs, rune monoliths
│   │   ├── FloraLod.hpp                # Parametric LOD0/LOD1/LOD2 generator & billboard/cross-card imposter builder
│   │   └── FloraSkeletonBuilder.hpp    # Phase 4: Branch hierarchy -> Lu::Core::SkeletonAsset + Vertex::Skeleton + AnimationClip
├── shader/
│   ├── atmosphere_common.glsl          # Phase 3: Shared Rayleigh/Mie scattering, sun disc, aerial perspective & fog
│   ├── sky_atmosphere.vert/.frag       # Phase 3: AAA sphere horizon, sun aureole & animated procedural clouds
│   ├── terrain_splat_pbr.frag          # Phase 5: 4-biome PBR splatting + triplanar cliff projection + VSM + fog
│   ├── multi_mesh_pbr_foliage.frag     # Phase 3: Cook-Torrance PBR + alpha cutout + backlit SSS + 16-tap VSM + fog
│   ├── tree_wind.glsl                  # Phase 4: Hierarchical trunk/branch/leaf wind field (shared main + VSM)
│   ├── multi_mesh_tree_wind.vert       # Phase 4: Instanced animated tree/plant vertex shader
│   ├── vsm_multimesh_tree_wind.vert    # Phase 4: Matching VSM shadow vertex shader (1:1 wind lockstep)
│   └── vsm_multimesh_alpha.frag        # Phase 3: Alpha-tested foliage cutout shadow fragment shader
└── examples/
    ├── fantasy_world.cpp               # Phase 5: Upgraded AAA open-world entry point & headless verification
    └── fantasy/                        # Upgraded streaming modules wired to proctex_lib, flora_lib, VSM & sky
```

---

## 2. Five-Phase Implementation Roadmap

---

### Phase 1: Generic Procedural PBR Texture Synthesis Library (`Lu::ProcTex` in `src/proctex/`) `[DONE]`

Build a standalone, deterministic, high-resolution C++20 procedural texture library capable of synthesizing photorealistic, seamless PBR material suites and alpha-masked botanical atlases for any LuEngine project.

- **Sub-Phase 1.1 — Core Image Buffers, Periodic Noise Engine & Composable Pipeline (`ProcTexTypes.hpp`, `ProcTexNoise.hpp`)**
  - Define linear-space floating-point image buffers (`FloatImage1`, `FloatImage4`) and a unified `PbrMaterialMaps` bundle (`albedoRGBA` with optional alpha cutout in `.a`, `normalRGB`, `roughness`, `ao`, `height`, `translucency`).
  - Implement a comprehensive suite of **strictly periodic (tileable)** 2D/3D procedural noise primitives:
    - Periodic Gradient/Simplex fBm, **Ridged Multifractal**, **Billow** noise, and multi-pass **Domain Warping** (`warp(u, v, warpStrength, octaves)`).
    - Tileable **Worley / Voronoi** returning `F1`, `F2`, `F2 - F1` (crisp crack/plate borders), smooth-min `F1`, and deterministic `cellId` + cell vector.
    - Anisotropic directional fiber/grain noise for bark fissures, wood fibers, and grass blades.
    - Curve/remapping operators (`smoothstep`, `bias`, `gain`, `terrace`, `histogramContrast`, `clampRange`) so material authors can sculpt rich micro-detail cleanly.

- **Sub-Phase 1.2 — PBR Channel Synthesis, Normal/AO Derivation & Layer Blending (`ProcTexOps.hpp`)**
  - Implement **Height-to-Normal** conversion using a 3×3 **Scharr** kernel (more rotationally isotropic than basic Sobel) with configurable world-scale strength, plus **Reoriented Normal Mapping (RNM)** so macro and micro normal layers combine without flattening detail.
  - Implement **Height-to-AO / Cavity** derivation (multi-radius horizon/ambient occlusion from the heightfield) to automatically darken bark fissures, rock crevices, and leaf-clump interiors.
  - Implement **Height-Blended Material Layering** (`blendByHeight(layerA, layerB, mask, contrast)`) so moss settles naturally into stone crevices, dirt accumulates in low turf pockets, and snow/lichen clings to high ridges.
  - Enforce strict color-space discipline: Albedo encoded as `VK_FORMAT_R8G8B8A8_SRGB`, while Normal, Roughness, AO, and Height maps stay strictly **linear** (`VK_FORMAT_R8G8B8A8_UNORM` or linear byte encoding without sRGB gamma distortion—fixing the current `FantasyTextures.hpp` bug where normals and roughness are passed through `linearToSrgbU8`).

- **Sub-Phase 1.3 — Botanical Atlas & AAA Natural Material Presets (`ProcTexBotanical.hpp`, `ProcTexPresets.hpp`)**
  - **Botanical Alpha-Cutout Card Synthesizer (`ProcTexBotanical.hpp`)**:
    - Procedurally rasterize crisp, high-resolution (`1024×1024`) **alpha-masked botanical cards** with SDF-defined leaf silhouettes, central midribs, branching secondary veins, serrated/lobed margins, natural color gradients, and per-pixel thickness/translucency masks:
      - `oak_leaf_cluster` (lobed oak leaves arranged on a fine woody twig with alpha cutout + AO + normal + translucency).
      - `birch_leaf_cluster` (delicate serrated diamond-shaped leaves with golden-green sunlit tips).
      - `pine_needle_spray` (radiating conifer needle fans along a central brown shoot, crisp alpha silhouette).
      - `fern_frond_atlas` (pinnate fern frond with tapered leaflets and central rachis).
      - `bush_foliage_cluster` & `wildflower_petals` (layered shrub leaves with optional blossoms/berries).
    - Apply **alpha-bleed dilation** (padding RGB colors outward into transparent pixels) so mipmapping and bilinear filtering never produce dark fringes around alpha-tested foliage edges.
  - **Seamless Terrain, Bark & Stone Presets (`ProcTexPresets.hpp`)**:
    - **4 Distinct Biome Terrain Sets**: `meadow_turf`, `forest_moss_litter` (fallen needles, twigs, mossy patches), `dirt_trail` (packed soil, fine pebbles, wheel/foot tracks), and `highland_cliff_rock` (layered sedimentary/granite strata with crevice moss).
    - **Bark Sets**: `pine_bark_plated` (deeply fissured reddish-brown scaly plates), `oak_bark_gnarled` (heavy braided vertical ridges + lichen/moss in cavities), `birch_bark_papery` (peeling horizontal cream strips, dark lenticels, mossy lower base).
    - **Stone & Landmark Sets**: `granite_boulder_mossy`, `weathered_rune_monolith` (carved emissive-ready/recessed runic grooves + lichen).

- **Sub-Phase 1.4 — Multithreaded Baking, Versioned Cache & `Lu::Assets` Integration (`ProcTexBridge.hpp`)**
  - Add `src/proctex/CMakeLists.txt` (`proctex_lib`) and link it into LuEngine.
  - Support both **direct in-memory GPU registration** (`Lu::ProcTex::registerMaterialSet(world, name, maps)` → `Lu::Core::TextureCpu` → `Lu::Assets::registerTexture`) and **optional multithreaded disk caching** (`std::thread` pool across material sets with hash-stamped cache invalidation in `asset/texture/proctex/`).
  - **Verification Milestone:** Standalone headless unit test verifies all presets generate valid finite pixels, exact edge-to-edge periodicity (left/right and top/bottom seam error `< 1e-3`), unit-length normals, non-empty alpha-cutout coverage in `[25%, 75%]` for botanical cards, and clean `TextureCpu` loading.

---

### Phase 2: Generic Procedural Botanical & Natural Environment Shape Library (`Lu::Flora` in `src/flora/`) `[DONE]`

Build a creative, botanically accurate C++20 3D geometry library (`src/flora/`) that replaces primitive cones/blobs with organically bent, multi-order branching trees, realistic foliage assemblies, detailed understory plants, and sculpted rocks—all adhering to LuEngine's `VK_FRONT_FACE_CLOCKWISE` winding.

- **Sub-Phase 2.1 — Parallel-Transport Bent Cylinder & Branch-Collar Sweeper (`FloraSplineTube.hpp`)**
  - Implement a generalized **3D Spline Sweeper** (Catmull-Rom / Cubic Hermite splines) using **Rotation-Minimizing Frames (Bishop / Parallel Transport Frames)** instead of naive cross-with-up vectors, eliminating twists and pinches on steeply arched or drooping branches.
  - Support **parametric cross-section sculpting**:
    - Exponential **root buttress flares** at `t ∈ [0, 0.18]` with `N` organic surface roots spreading into the ground so trunks anchor believably on sloped terrain.
    - Longitudinal **bark-flute & knot displacement** driven by 3D noise along `(angle, arcLength)`.
    - Smooth **branch-collar swelling** where child branches emerge from parent trunks/limbs, with continuous UVs scaled by physical circumference and arc length (zero texture stretching across varying branch radii).
    - Clean organic **end caps** (tapered twig tips, broken splintered ends for fallen logs).

- **Sub-Phase 2.2 — Parametric Recursive Tree Grammar & Foliage Card Assemblies (`FloraTreeGrammar.hpp`, `FloraFoliageCards.hpp`)**
  - Implement a **Weber-Penn / Space-Colonization hybrid tree generator** driven by a reusable `TreeSpeciesDesc` struct:
    - **Multi-order branching hierarchy**: Level 0 (Trunk, optionally forked/curved) → Level 1 (Primary boughs with phyllotaxis spiral distribution, vertical whorl spacing, and elevation angle curves) → Level 2 (Secondary limbs with upward phototropism or weeping droop) → Level 3 (Fine terminal twigs).
    - **Environmental shaping**: Prevailing wind lean, phototropic attraction toward open sky, crown-envelope shaping (conical for conifers, broad dome/umbrella for ancient oaks, slender vase for birches), and seeded deterministic variation (`seed` produces unique silhouettes per variant).
    - **Skeleton-Ready Metadata**: Record every generated branch's spine nodes, parent branch index, radius profile, and per-vertex `(branchId, normalizedArcT, hierarchyDepth)` directly inside `FloraBuildResult`—serving as the exact foundation for Phase 4's `SkeletonMesh` & GPU wind weights!
  - **Realistic Layered Foliage Card & Frond Builder (`FloraFoliageCards.hpp`)**:
    - Attach **curved, cross-layered leaf-cluster cards and conifer needle sprays** (bent 2×2 or 3×2 subdivided quads with natural cup/arch) along Level 2 limbs and Level 3 twigs—never flat single quads and never solid blobby spheres.
    - Bake **radial & vertical Canopy Ambient Occlusion** into vertex color (`inColor.rgb`), and optionally transfer smooth outward-blended **foliage shading normals** (blending geometric card normals with spherical crown normals so tree canopies catch sunlight softly like AAA SpeedTree/Unreal foliage).

- **Sub-Phase 2.3 — Realistic Tree Species, Understory Plants & Sculpted Natural Shapes (`FloraSpecies.hpp`, `FloraRocks.hpp`)**
  - **Hero Tree Species (3+ seeded variants each, split Trunk/Wood + Alpha-Tested Canopy meshes)**:
    - **Ancient Highland Pine / Spruce**: Slightly curved resinous trunk, root flare, tiered whorls of drooping snow-bearing boughs with dense layered `pine_needle_spray` fronds.
    - **Gnarled Fantasy Oak**: Thick fluted trunk with exposed spreading roots, dramatic twisting multi-order boughs, and an airy, dappled crown of `oak_leaf_cluster` cards.
    - **Silver Birch**: Slender curved single or twin-stemmed trunks, fine drooping upper twigs, airy golden-green `birch_leaf_cluster` canopy.
    - **Elder Willow / Ancient Grove Tree** *(landmark species)*: Wide gnarled trunk with arching boughs and cascading hanging frond curtains for clearings and valleys.
  - **Realistic Understory Plants**:
    - **Arching Fern Rosettes**: 7–11 curved, V-ribbed, segmented fronds using `fern_frond_atlas` alpha-cutout cards with varied pitch and natural tip droop.
    - **Woody Branching Shrubs & Berry Bushes**: Mini multi-stem bent-cylinder woody skeletons dressed in layered `bush_foliage_cluster` cards.
    - **Detailed Wildflower Clusters**: Gently curved branching stems, leaf whorls at the base, and multi-petal cupped blossoms (meadow gold, lavender spikes, crimson poppies, moonlit white).
    - **Forest Fungi & Ground Flora**: Curved clustered mushrooms with underside gills, shelf/bracket fungi for fallen logs, and broad-leaf forest hostas.
  - **Sculpted Stones & Natural Landmarks (`FloraRocks.hpp`)**:
    - **Voronoi-Planar & Ridged Cliff Boulders**: Subdivided icospheres sculpted with multi-plane bevel slicing + 3D ridged noise, crisp edge creases, flattened/skirted base for slope seating, and moss-top vertex-color masking.
    - **Mossy Hollow Fallen Logs**: Bent hollow-ended cylinders with bark ridges, broken splinter caps, and attached bracket fungi.
    - **Ancient Runic Standing Stones**: Weathered tapered monoliths with chiseled bevels, root-entwined bases, and carved runic accents.

- **Sub-Phase 2.4 — Automatic Multi-LOD Generation & Engine Registration (`FloraLod.hpp`)**
  - Generate **3 LOD tiers** directly from the same species recipe + seed:
    - **LOD0 (0–35 m)**: Full multi-order branching (Levels 0–3), high-segment curved tubes, full layered foliage cards.
    - **LOD1 (35–95 m)**: Pruned Level 3 twigs, reduced radial cylinder segments, slightly enlarged foliage cards maintaining identical silhouette volume.
    - **LOD2 (95–220 m)**: Simplified trunk + sparse volumetric cross-card crown cluster (drastically reduced triangle count for vast horizon forests).
  - Provide clean `Lu::Flora::registerCatalog(world)` helpers registering `Lu::Vertex::Mesh` geometries into `Lu::Assets` with CW winding validation.
  - **Verification Milestone:** Headless geometry verifier confirms zero NaN/degenerate triangles, strict unit normals, valid UVs, CW outward orientation, monotonic triangle reduction (`LOD0 > LOD1 > LOD2`), and non-empty branch hierarchy metadata for all species.

---

### Phase 3: AAA Lighting, Virtual Shadow Maps (VSM), Sun & Sphere Sky/Horizon Atmosphere `[DONE]`

Transform the scene's lighting and sky from flat golden-hour tinting into a cohesive, physically grounded AAA outdoor lighting pipeline leveraging LuEngine's existing Vulkan 1.3 **Virtual Shadow Mapping (VSM)** infrastructure.

- **Sub-Phase 3.1 — Physically Based Sky Sphere, Sun Disc & Procedural Clouds (`shader/sky_atmosphere.vert/.frag`, `shader/atmosphere_common.glsl`)**
  - Replace `buildSkyDomeGeometry`'s low-res vertex-colored mesh with a dedicated **Sky Atmosphere Pipeline** (`MeshPipe::FantasySkyAtmosphere`, depth-tested at far depth `z = 1.0` or large camera-centered inverted sphere with `depthWrite = false`, `cullMode = VK_CULL_MODE_NONE`).
  - Implement per-fragment **Rayleigh + Mie Atmospheric Scattering** in `atmosphere_common.glsl`:
    - Accurate wavelength-dependent Rayleigh sky gradient from deep zenith blue to warm glowing horizon scatter.
    - Henyey-Greenstein **Mie forward scattering** producing a lush golden solar aureole around the sun and atmospheric horizon glow.
    - Crisp limb-darkened **Sun Disc** synchronized 1:1 with the directional sun light entity's forward vector.
    - Soft ground-albedo hemisphere bounce below the horizon (`dir.y < 0`) so distant valleys and the horizon seam blend naturally.
  - Add **Animated Multi-Layer Procedural Clouds** on the upper sky hemisphere:
    - Ray-plane / curved-dome intersection projecting view rays onto a high-altitude wispy **cirrus layer** and a mid-altitude **billowed cumulus layer** (domain-warped fBm + Worley).
    - Directional sun-lit cloud shading (bright silver-lining forward scattering near the sun, warm sunlit tops, cool sky-tinted undersides, and smooth horizon distance fade so clouds never hard-clip at the horizon).

- **Sub-Phase 3.2 — Unified Aerial Perspective, Horizon Fog & Hemisphere Ambient (`atmosphere_common.glsl`)**
  - Export shared GLSL helper functions in `atmosphere_common.glsl` included by terrain, props, foliage, grass, and skeleton PBR shaders:
    - `computeAerialPerspective(worldPos, camPos, sunDir, sunColor)`: combines exponential distance haze + subtle valley height fog + sun-aligned Mie in-scattering, sampling the exact same horizon sky color so distant streamed chunks dissolve invisibly into the horizon.
    - `evaluateHemisphereAmbient(normal, skyZenith, skyHorizon, groundBounce, ao)`: replaces flat constant `material.ambient` with realistic directional sky/ground hemisphere fill light (warm earthy bounce from below, crisp blue sky fill from above).

- **Sub-Phase 3.3 — Virtual Shadow Map (VSM) Activation, `Component::Static` Caching & Directional Clipmap Tuning**
  - Configure `Lu::Core::RenderSceneConfig` in `fantasy_world.cpp` with `VsmQualityPreset::High` (or configurable CLI flag `--vsm=low|medium|high|ultra`) so VSM directional clipmaps and PCSS/SMRT filtering are active.
  - Upgrade `FantasySunLight` to cast full AAA shadows:
    - Set `.castShadows = true` on `Lu::Component::Light`.
    - Attach `Lu::Component::ShadowSettings` tuned for open-world terrain & forests (`sourceRadius = 0.025f` for natural solar angular penumbra, `normalBias = 1.25f`, `depthBias = 0.0004f`, `maxShadowDistance = 180.0f`, `staticCacheEnabled = true`).
  - Maximize VSM dual-cache performance by tagging immutable world geometry with `Lu::Component::Static`:
    - Attach `Lu::Component::Static` to visual terrain chunk entities (`FantasyTerrainStreaming.hpp`) and static rock/trunk `MultiMesh` chunk entities (`FantasyVegetationStreaming.hpp`).
    - Keep the Adventurer (`SkeletonMesh`), animated trees/foliage, and dynamic grass in VSM's dynamic overlay so static terrain/boulder pages rasterize **once** and persist across frames!
  - Enable point-light shadow casting (optional toggle) on the spawn clearing campfire for dramatic flickering firelight shadows around the Adventurer and grove.

- **Sub-Phase 3.4 — AAA Foliage PBR Shader, Subsurface Scattering, Alpha-Cutout Shadows & Dynamic Time-of-Day**
  - Author `shader/multi_mesh_pbr_foliage.frag`:
    - Upgrade instanced props/foliage from `multi_mesh_basic.frag` (Blinn-Phong + 4-tap PCF) to full **Cook-Torrance GGX PBR** matching `mesh_pbr.frag`, with **16-tap PCSS/SMRT VSM shadows**.
    - Add **Alpha-Test Cutout** (`if (albedoTex.a < 0.45) discard;`) for realistic leaf cards, pine needle sprays, and fern fronds (with `VK_CULL_MODE_NONE` and `gl_FrontFacing` normal flip for two-sided leaves).
    - Add **Backlit Subsurface Scattering (SSS) / Foliage Translucency**: when viewing leaves backlit by the sun (`pow(clamp(dot(viewDir, -sunDir), 0.0, 1.0), 4.0)`), transmit warm golden-green light modulated by thickness/vertex-color AO and VSM shadow visibility.
  - Author `shader/vsm_multimesh_alpha.frag` (and wire `ShadowCaster{.alphaTested = true, .twoSided = true}` on canopy `MultiMesh` pipelines) so leaf-card canopies cast **dappled, leafy shadows** onto the forest floor and Adventurer rather than solid blocky silhouettes.
  - Add a **Dynamic Time-of-Day & Sun Arc Flecs System** (`FantasyAtmosphereModule`):
    - Drives sun elevation/azimuth along a realistic sky arc (configurable presets: Dawn, Golden Hour [default], High Noon, Sunset, Twilight, or slow continuous cycle).
    - Synchronizes `FantasySunLight` transform/color/intensity, sky scattering parameters, cloud tint, hemisphere ambient colors, and fog density every frame (automatically toggling `ShadowSettings::staticCacheEnabled` cleanly when the sun is actively moving vs. parked).
  - **Verification Milestone:** Visual verification confirms crisp contact-hardening shadows from the Adventurer, tree trunks, boulders, and dappled leaf canopies; sunlit backlit leaves glowing when looking toward the sun; seamless cloud-filled sky sphere with zero horizon seam; and VSM static page cache hit rate > 85% when the sun is stationary.

---

### Phase 4: Living Flora Animation — Procedural `SkeletonMesh` Rigging & GPU Vertex-Shader Wind `[DONE]`

Bring the entire forest and understory to life using a **two-tier procedural animation architecture**: true skeletal animation (`SkeletonMesh` + procedural `AnimationClip`s) for hero/foreground trees and interactive plants, paired with lockstep GPU vertex-shader wind for thousands of instanced `MultiMesh` trees and understory plants across the open world.

- **Sub-Phase 4.1 — Procedural `SkeletonAsset` & Skinning Weight Builder (`src/flora/FloraSkeletonBuilder.hpp`)**
  - Convert any `Lu::Flora` tree or branching plant directly into LuEngine's native skeletal format (`Lu::Core::SkeletonAsset` + `std::vector<Lu::Vertex::Skeleton>`):
    - **Bone Hierarchy Extraction**: Place bones along the trunk spline (e.g., 3–4 trunk segments: `Root → Trunk_0 → Trunk_1 → Trunk_2`) and primary/secondary boughs (`Bough_i_0 → Bough_i_1`), strictly ordered parents-before-children matching `Lu::Core::SkeletonNode` invariants (`parent < own index`).
    - Compute exact rest `NodePose` (local translation/rotation/scale) and exact `inverseBind` matrices from the bind-pose world transforms.
    - **Smooth Automatic Skinning Weights**: Assign up to 4 bone influences (`Vertex::Skeleton::bones`, `Vertex::Skeleton::weights`) per trunk/branch/foliage vertex using smooth geodesic distance along the branch spline:
      - Trunk base vertices anchored 100% to `Root` (zero foot-sliding on terrain!).
      - Smooth Hermite weight blending across branch joints and collars (zero kinking or tearing).
      - Foliage cards inherit their parent limb/twig bone weights plus subtle tip-flex weighting.
  - Register procedural skeletons via a reusable helper `Lu::Assets::registerProceduralSkeleton(world, name, skeletonAsset, subMeshes, pipeline)` using LuEngine's existing `EcsRequest::RegisterSkeletonAsset` and `EcsRequest::RegisterSkeletonGeometry` channels—no `.gltf` file required!

- **Sub-Phase 4.2 — Procedural Coupled-Oscillator `AnimationClip` Synthesizer & Wind BlendSpace**
  - Synthesize seamless, looping `Lu::Core::AnimationClip` assets (`30 fps`, baked `NodePose` frames) directly in C++ from the tree's physical branch properties (radius, length, stiffness):
    - Model each bone chain as a **coupled damped-harmonic cantilever oscillator** driven by multi-frequency wind harmonics with **hierarchical phase lag** (the trunk leans slowly, primary boughs lag and whip gently, upper crown tips oscillate faster).
    - Generate 3–4 wind-regime clips per hero species: `CalmSway` (gentle breathing breeze), `ModerateWind` (rolling gusts), `GaleSway` (dramatic storm bending), and an optional one-shot `BrushImpact` (spring-damped recoil when the Adventurer walks into a sapling/bush).
  - Wire clips into LuEngine's native **`AnimationGraphBuilder`** using a **`BlendSpace1D("WindLocomotion", "windIntensity", ...)`** so each skeletal tree smoothly blends from `CalmSway` → `ModerateWind` → `GaleSway` driven in real time by the world wind field at the tree's `(x, z)` coordinate (with randomized per-instance phase offset so neighboring trees never sway in lockstep!).
  - Render hero skeletal trees through `SkeletonPipe::FloraPbr` (`skeleton_basic.vert` + alpha-cutout SSS PBR fragment shader) so they automatically cast **animated VSM Dynamic Shadows** via `vsm_skeleton_standard.vert`!

- **Sub-Phase 4.3 — Hierarchical GPU Vertex-Shader Wind for Instanced `MultiMesh` Forests (`shader/tree_wind.glsl`)**
  - For the thousands of streamed `MultiMesh` trees, bushes, ferns, and wildflowers across the open world, create a shared GLSL wind module (`shader/tree_wind.glsl`) matching the design pattern of `shader/foliage_wind.glsl`:
    - **3-Tier Hierarchical Motion**:
      1. **Macro Trunk Bend**: Cantilever arc-length-preserving sway scaled by `pow(heightFactor, 1.8)`, sampled from a scrolling 2D world-space wind-gust field (`windDir`, `windStrength`, `gustFreq`, `time`) synced with `GrassModule`.
      2. **Meso Branch Oscillation**: Out-of-phase secondary limb bobbing driven by radial distance from the trunk axis and per-branch phase encoded in vertex attributes.
      3. **Micro Leaf Flutter**: High-frequency edge/tip flutter on foliage cards (zero movement at the twig stem attachment, lively flutter at outer leaf margins).
    - **1:1 VSM Shadow Lockstep**: Include `tree_wind.glsl` in both `shader/multi_mesh_tree_wind.vert` (main pass) and `shader/vsm_multimesh_tree_wind.vert` (VSM shadow pass) so swaying branches and dappled shadows stay perfectly aligned with zero shadow detachment!
    - Support **interactive Adventurer brushing** (`GrassTrampler` world position passed in `MultiMeshParams`) for instanced ferns, bushes, and wildflowers so understory plants part smoothly as the hero walks through them.

- **Sub-Phase 4.4 — Hybrid Near-Hero `SkeletonMesh` & Open-World `MultiMesh` Orchestration**
  - Establish a clean, configurable budget split:
    - **Hero / Landmark & Foreground Interactive Trees/Saplings** (e.g., the Spawn Grove Elder Oak, Pine, Birch, and nearby interactive saplings/bushes within a configurable radius): spawned as procedural **`SkeletonMesh`** entities with `AnimationStateMachine` wind graphs and physical brush-recoil reactions.
    - **Open-World Forest Canopy & Understory** (thousands of streamed instances out to 220 m): rendered via `MultiMesh` (`Full256`) using `multi_mesh_tree_wind.vert` + `multi_mesh_pbr_foliage.frag` (with LOD0/LOD1/LOD2 distance switching).
  - Unify wind parameters in a `FantasyWindState` Flecs singleton (`windDir`, `baseStrength`, `gustStrength`, `turbulence`) that simultaneously feeds Grass (`GrassModule`), Skeletal Trees (`AnimationStateMachine` `windIntensity` param), and Instanced `MultiMesh` Forests (`MultiMeshParams`)—so a single rolling wind gust visibly sweeps across the grass, bushes, and treetops together!
  - **Verification Milestone:** Headless test verifies valid procedural `SkeletonAsset` parent ordering, normalized bone weights (`sum == 1.0 ± 1e-4`), loop continuity of synthesized `AnimationClip`s (`frame[0] ≈ frame[N-1]`), and zero shader validation errors across main and VSM wind pipelines.

---

### Phase 5: AAA `fantasy_world.cpp` Integration, Multi-Biome Terrain Splatting & Verification `[DONE]`

Unify all four preceding phases inside `examples/fantasy_world.cpp` and `examples/fantasy/*`, upgrading terrain rendering, open-world streaming, visual polish, and automated soak testing.

- **Sub-Phase 5.1 — Multi-Texture Biome Terrain Splatting & Triplanar Cliff Projection (`shader/terrain_splat_pbr.frag`)**
  - Replace the single-texture terrain material with a dedicated **4-Layer Biome PBR Splat Shader** (`MeshPipe::FantasyTerrainSplat`):
    - Encode 4 biome blend weights directly in `Vertex::Mesh::color` (`R = Meadow Turf`, `G = Forest Moss/Litter`, `B = Dirt Trail/Clearing`, `A = Highland Rock`) computed from `FantasyTerrainGen::sampleBiomeWeights()` + slope + elevation.
    - Sample all 4 `Lu::ProcTex` PBR material sets (Albedo, Normal, Roughness, AO) from LuEngine's bindless `textureArray[]` and combine them using **height-weighted splat blending** (sharp, natural transitions where moss creeps between rocks and grass tufts edge onto dirt paths).
    - Apply **Triplanar World-Space Projection** for the Highland Rock layer whenever `1.0 - worldNormal.y > cliffThreshold`, completely eliminating UV stretching on steep highland cliffs and ridges.
    - Integrate **16-tap PCSS/SMRT VSM shadows**, **hemisphere ambient**, and **`atmosphere_common.glsl` aerial perspective/fog**.

- **Sub-Phase 5.2 — Upgraded Open-World Streaming (`Terrain`, `Grass`, `Vegetation`, `LODs` & `Static` VSM Tags)**
  - Upgrade `FantasyTextures.hpp` → thin adapter calling `Lu::ProcTex` presets; upgrade `FantasyShapes.hpp` → thin adapter calling `Lu::Flora` species & rock catalogs (LOD0/LOD1/LOD2).
  - Upgrade `FantasyVegetationStreaming.hpp`:
    - Stream **LOD0 / LOD1 / LOD2** `MultiMesh` buckets with smooth distance ranges (`MultiMeshParams::setDistanceCulling` / `setDistanceThinning`) so dense forests extend visibly to 200+ meters at 60+ FPS.
    - Tag static boulders, standing stones, fallen logs, and distant static trunks with `Lu::Component::Static` for VSM Static Page Caching; route animated canopies and understory plants through the `multi_mesh_tree_wind` + `multi_mesh_pbr_foliage` pipeline.
    - Keep `FantasyGrassStreaming.hpp` synchronized with `FantasyWindState`, `atmosphere_common.glsl` fog, and updated biome ground colors so grass blades blend seamlessly into the splatted terrain floor.
  - Upgrade the **Spawn Clearing & Hero Grove** in `examples/fantasy_world.cpp` to showcase:
    - Procedural `SkeletonMesh` hero trees (Ancient Oak, Highland Pine, Silver Birch, Elder Willow) swaying gently and casting dappled VSM shadows across the clearing.
    - Detailed rocky outcrops, mossy hollow log with bracket fungi, arching fern clusters, wildflowers, and the glowing campfire.

- **Sub-Phase 5.3 — Interactive Atmosphere/Debug Controls & Cinematic Polish**
  - Add lightweight runtime keyboard shortcuts in `fantasy_world.cpp` for showcasing and tuning the AAA world:
    - `T` / `Y` — Scrub Time-of-Day backward/forward (or toggle automatic sun cycle) to inspect Dawn, Golden Hour, Noon, and Sunset lighting, shadows, and sky scattering.
    - `G` — Cycle Wind Presets (`Calm` → `Breezy` → `Stormy`) affecting grass, skeletal trees, instanced forests, and cloud drift speed simultaneously.
    - `V` — Cycle VSM Shadow Quality / toggle VSM debug overlay (if enabled) for live shadow-cache inspection.
    - `F3` — Toggle compact on-screen telemetry HUD (FPS, Biome, Chunk `(cx, cz)`, Active LOD0/1/2 Instances, Active Skeleton Trees, VSM Static/Dynamic Pages, Time-of-Day, Wind Speed).

- **Sub-Phase 5.4 — Automated Headless Verification & Performance Targets**
  - Expand `lu_fantasy_world --headless` to verify all v2 subsystems end-to-end:
    1. `Lu::ProcTex` seam periodicity, linear-channel encoding, and botanical alpha-mask coverage checks.
    2. `Lu::Flora` geometry integrity (CW winding, unit normals, LOD triangle monotonicity) across all tree, plant, and rock archetypes.
    3. `FloraSkeletonBuilder` rig validation (parent ordering, normalized weights, looping `AnimationClip` continuity).
    4. 500+ meter open-world traversal soak test confirming zero leaked visual/physics/grass/prop/skeleton entities, exact `TerrainChunk::validateSeamWith()` seam continuity, and bounded memory footprint.
  - **Target Interactive Performance Budget (1600×1000, VSM High, 4× MSAA):**
    - Steady **60+ FPS** during continuous sprinting across biomes.
    - Chunk-stream frame spikes `< 2.5 ms` via strict per-frame creation budgets.
    - VSM Static Page Cache reuse `> 85%` during exploration with stationary sun.

---

## 3. Summary Table of the 5 Phases

| Phase | Core Focus | New Libraries / Primary LuEngine Systems | Key Deliverable |
| :---: | :--- | :--- | :--- |
| **Phase 1** | Procedural PBR Texture Library | `src/proctex/` (`proctex_lib`), `Core::TextureCpu`, `Assets::registerTexture` | Reusable C++20 1024×1024 PBR & alpha-cutout botanical texture generator (Albedo, Normal, Roughness, AO, Height, Translucency) |
| **Phase 2** | Procedural Botanical & Natural Shape Library | `src/flora/` (`flora_lib`), `Vertex::Mesh`, `Assets::registerMeshGeometry` | Parallel-transport bent/branching trees, layered leaf/needle cards, realistic ferns/bushes/flowers/rocks, and auto LOD0–LOD2 |
| **Phase 3** | AAA Lighting, VSM Shadows & Sky Sphere | `VirtualShadowPackage`, `Component::Static`, `ShadowSettings`, `sky_atmosphere.frag`, `atmosphere_common.glsl`, `multi_mesh_pbr_foliage.frag` | Physically based Rayleigh/Mie sky sphere + sun disc + animated clouds + horizon fog + PCSS/SMRT VSM dappled shadows + foliage SSS |
| **Phase 4** | Living Flora Animation (`SkeletonMesh` + GPU Wind) | `FloraSkeletonBuilder`, `Core::SkeletonAsset`, `AnimationClip`, `AnimationGraphBuilder`, `tree_wind.glsl` | Procedural skeletal rigs & wind-blended animations for hero/interactive trees + 1:1 VSM-lockstep GPU wind for instanced forests |
| **Phase 5** | AAA `fantasy_world.cpp` Integration & Verification | `terrain_splat_pbr.frag`, `FantasyTerrain/Grass/VegetationStreaming`, `fantasy_world.cpp` | 4-biome triplanar splatted terrain, LOD-streamed living forests, Time-of-Day/Wind controls, and full headless + 60 FPS verification |
