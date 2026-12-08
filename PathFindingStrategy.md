# LuEngine Pathfinding Strategy & `NavMeshModule` Architecture

This document is the implementation blueprint for integrating **Recast & Detour** (`recastnavigation`) into **LuEngine**, grounded in the current repository architecture (`src/core/`, `src/app/`, `src/physics/`, and the Flecs 4.1 ECS rules established in `UIStrategy.md`).

The design prioritizes:
1. **Idiomatic Flecs 4.1 ECS API** — declarative components, relations, tags, and dirty-tag build systems matching `Mesh`, `PhysicsModule`, `CharacterCapsule`, and `UIModule`.
2. **Zero-overhead asset import** — opt-in CPU geometry retention on `registerMesh`, `registerShape`, and `loadModel`, plus invisible nav-only geometry and direct `TerrainChunk` heightfield support.
3. **First-class Game AI compatibility** — a strict command/feedback separation (`NavTarget` in → `NavState` + lifecycle tags out) engineered for a decoupled Game AI layer (HFSM, Utility AI, Behavior Trees, or GOAP).
4. **Seamless Physics & Animation integration** — agents can either drive `Transform` directly (large RTS crowds) or steer Jolt's `CharacterCapsule` (3D action/RPG characters with full physics collisions and `AnimationStateMachine` locomotion).

---

## 1. Dependency Setup (`LuEngine/../vcpkg` & CMake)

LuEngine's sibling vcpkg checkout (`LuEngine/../vcpkg`) already contains the `recastnavigation` port (`v1.6.0`, static linkage), and root [CMakeLists.txt](CMakeLists.txt) already has the placeholder on line 38.

### 1.1 Installing Recast & Detour
From `LuEngine/`:
```powershell
..\vcpkg\vcpkg.exe install recastnavigation:x64-windows
```

This installs the following imported CMake targets:
- `RecastNavigation::Recast` — voxelization, heightfields, contours, and polygon mesh generation.
- `RecastNavigation::Detour` — runtime `dtNavMesh`, `dtNavMeshQuery`, A* polygon search, and string-pulling (`findStraightPath`).
- `RecastNavigation::DetourCrowd` — multi-agent path corridors, RVO local obstacle avoidance, and separation steering.
- `RecastNavigation::DetourTileCache` — compressed tile layers and fast runtime tile re-baking for dynamic obstacles (doors, crates, barricades).

### 1.2 Target & Directory Layout
Mirroring `src/physics/` (`lu_physics`), pathfinding lives in a dedicated static library `lu_navigation`:

```text
src/navigation/
├── CMakeLists.txt
├── NavGeometry.hpp              # CpuMeshGeometry component + triangle extraction & winding conversion
├── NavComponents.hpp            # NavMesh, NavSurface, NavAgent, NavTarget, NavState, NavObstacle, NavQuery...
├── NavBuilder.hpp / .cpp        # Recast single-mesh, tiled, and DetourTileCache builders + .lunav serialization
├── NavMeshModule.hpp            # Flecs observers/systems for baking, streaming, obstacles, and spatial queries
├── NavAgentModule.hpp           # Flecs systems for pathing, dtCrowd, DirectTransform & CharacterCapsule bridges
└── NavDebugModule.hpp           # Optional wireframe/polygon visualizer (modeled after PhysicsDebugModule)
```

In root `CMakeLists.txt`:
```cmake
find_package(recastnavigation CONFIG REQUIRED)
add_subdirectory(./src/navigation)
```

In `src/navigation/CMakeLists.txt`:
```cmake
target_link_libraries(lu_navigation PUBLIC
    lu_core
    lu_physics
    glm::glm
    flecs::flecs
    RecastNavigation::Recast
    RecastNavigation::Detour
    RecastNavigation::DetourCrowd
    RecastNavigation::DetourTileCache
)
```
`lu_app` links `lu_navigation` (just like `lu_physics`) and imports `Lu::Module::NavMeshModule` and `Lu::Module::NavAgentModule` inside `App::run()`.

---

## 2. Engine-Specific Technical Constraints

### 2.1 Winding Order & Coordinate System (Critical!)
LuEngine renders 3D meshes with `+Y` up, left-handed Assimp conversion (`aiProcess_ConvertToLeftHanded`), and **`VK_FRONT_FACE_CLOCKWISE`** winding (`Shape.cpp`: `dot(cross(p1 - p0, p2 - p0), normal) < 0`; `AssetManager.hpp`: `correctTriangleWinding`).

Recast's `rcMarkWalkableTriangles` computes `cross(v1 - v0, v2 - v0)` and expects **counter-clockwise** triangles so that walkable floor normals point along `+Y`.
- **Rule:** When extracting triangles from any LuEngine `Vertex::Mesh` into Recast, flip `(i0, i1, i2)` → `(i0, i2, i1)` whenever `glm::determinant(glm::mat3(worldMatrix)) >= 0.0f` (and keep `(i0, i1, i2)` if a mirrored scale has negative determinant).
- Without this flip, Recast computes `-Y` normals on every floor and generates an empty NavMesh.

### 2.2 CPU Geometry Retention (Asset Import Strategy)
Currently, `App::registerMesh` and `AssetManager::loadModel` upload `Vertex::Mesh` buffers to Vulkan via `renderer->createMeshGeometry(...)` and discard the CPU-side vectors. Recast requires CPU-accessible triangle soups.

**Recommended Approach — Opt-In `CpuMeshGeometry` Component on Geometry Entities:**
1. Define a lightweight, immutable shared geometry payload:
   ```cpp
   namespace Lu::Core {
       struct NavSourceMesh {
           std::vector<glm::vec3> positions; // 12 bytes/vert (no normals/UVs/colors)
           std::vector<uint32_t>  indices;
           glm::vec3 boundsMin{0.0f};
           glm::vec3 boundsMax{0.0f};
       };
   }
   namespace Lu::Component {
       struct CpuMeshGeometry {
           std::shared_ptr<const Core::NavSourceMesh> data;
       };
   }
   ```
   Using `std::shared_ptr<const NavSourceMesh>` keeps component copies $O(1)$ and makes passing geometry snapshots to background Recast worker threads completely lock-free.
2. **Opt-in boolean on existing `App` / `AssetManager` registration methods** (defaults to `false` so visual-only props, foliage, and skinned characters incur zero RAM overhead):
   - `app.registerMesh(name, vertices, indices, /*keepForNav=*/true)`
   - `app.registerShape(name, shape, /*keepForNav=*/true)`
   - `app.loadModel(name, filePath, prefix, pipelineName, /*keepForNav=*/true)` — attaches `CpuMeshGeometry` to every geometry entity created for that model prefab.
3. **Invisible navigation-only geometry** (for simplified walkable ramps, invisible bridges, or nav-only blocker volumes that should never be uploaded to Vulkan):
   - `app.registerNavGeometry(name, positions, indices)`
   - `app.registerNavShape(name, shape)`
4. **Automatic `TerrainChunk` support:** `Lu::Component::TerrainChunk` (in `src/physics/PhysicsComponents.hpp`) already stores `std::vector<float> heights` in RAM. Adding `NavSurface` to a terrain chunk entity triangulates its heightfield directly without duplicating memory.

### 2.3 Flecs 4.1 Safety & Pipeline Phase Ordering
All navigation modules strictly obey LuEngine's Flecs 4.1 rules (see `UIStrategy.md` Section 2):
- **Dirty-tag observers + `.immediate().run(...)` build systems:** `OnAdd` / `OnSet` observers only add `NavMeshDirty` / `NavAgentDirty` tags; never read unwritten deferred payloads or spawn entities inside observers.
- **No unchecked `.get<T>()`:** Always use query terms or `try_get<T>()`.
- **World Transform accuracy:** Geometry extraction composes `WorldTransform * MeshTransform` (if present on the parent).

**ECS Pipeline Integration:**
```text
PreUpdate       -> Build/swap ready NavMeshes & register/unregister dtCrowd agents (.immediate())
OnUpdate        -> Game AI systems (Perception -> Blackboard -> HFSM/Utility -> write NavTarget)
NavUpdate       -> Path requests, dtCrowd::update(dt), NavQuery execution
PrePhysics      -> Locomotion Bridge: NavAgent -> CharacterCapsule::setMove() (for physics-driven agents)
PhysicsStep     -> Jolt rigid bodies + CharacterCapsuleUpdate
PostPhysics     -> Sync CharacterCapsule feet back to dtCrowd; DirectTransform agents write Transform
EcsWorldTransform3D -> Propagate WorldTransform -> Render
```

---

## 3. User-Facing Flecs API Design

### 3.1 NavMesh & Walkable Geometry API
A real level typically combines many `Mesh` entities, `loadModel` prefabs, and `TerrainChunk`s into one shared navigation space (or multiple spaces for different agent sizes, e.g., `"HumanoidNav"` and `"TitanNav"`).

To support both **multi-mesh levels** and the **single-entity inline pattern**, the API uses two composable components and one optional relation:

- **`NavMesh`**: Defines a navigation space (agent dimensions, voxel settings, tiling, crowd capacity). Owns the runtime `dtNavMesh`, `dtNavMeshQuery`, `dtCrowd`, and optional `dtTileCache`.
- **`NavSurface`**: Marks an entity (a `Mesh`, a `loadModel` prefab root, a `TerrainChunk`, or an invisible `NavGeometry`) as geometry contributing to a `NavMesh`.
- **`NavMemberOf`** (Flecs relation): Associates a `NavSurface`, `NavObstacle`, `NavAreaVolume`, `NavOffMeshLink`, or `NavAgent` with a specific `NavMesh` entity. **Optional:** if omitted, it automatically binds to the scene's default `NavMesh`.

```cpp
// --- 1. Asset registration (before App::run()) ---
app.registerShape("Mesh::Floor", Lu::Shape::Cube{.halfSize = {25.f, 0.5f, 25.f}}, /*keepForNav=*/true)
   .registerShape("Mesh::Wall",  Lu::Shape::Cube{.halfSize = {0.5f, 2.0f, 10.f}}, /*keepForNav=*/true)
   .loadModel("Dungeon", "asset/dungeon/Dungeon.gltf", "Mesh::", "MeshPipe::Simple", /*keepForNav=*/true)
   .registerNavShape("Nav::RampCollider", Lu::Shape::Cube{.halfSize = {2.f, 0.2f, 4.f}}); // invisible

// --- 2. Create a NavMesh space (one per agent size class) ---
auto nav = world.entity("HumanoidNav")
    .set<Lu::Component::NavMesh>({
        .agentRadius     = 0.35f,
        .agentHeight     = 1.80f,
        .maxSlopeDegrees = 45.0f,
        .maxClimb        = 0.40f,
        .cellSize        = 0.20f,
        .cellHeight      = 0.15f,
        .tileSize        = 64,      // 0 = single static mesh; >0 = tiled (enables dynamic obstacles & streaming)
        .maxAgents       = 256,
        .asyncBake       = true,
    });

// --- 3A. Inline Mesh entity pattern (matches your snippet) ---
auto floorParent = world.entity("FloorParent")
    .set<Lu::Component::Transform>({.position = {0.f, -0.5f, 0.f}})
    .add<Lu::Component::TransformGpu>();

world.entity("FloorMesh")
    .child_of(floorParent)
    .set<Lu::Component::Mesh>({world.lookup("Mesh::Floor"), world.lookup("MeshPipe::Simple")})
    .set<Lu::Component::Material>({...})
    .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
    .add<Lu::Component::NavMemberOf>(nav); // optional if only one NavMesh exists

// --- 3B. Whole loadModel prefab at once (collects all child Mesh entities) ---
world.entity("DungeonInstance")
    .is_a(world.lookup("Mesh::Dungeon"))
    .set<Lu::Component::Transform>({.position = {0.f, 0.f, 0.f}})
    .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable, .includeChildren = true});

// --- 3C. Single-entity shorthand (NavMesh directly on a Mesh entity bakes itself) ---
world.entity("ArenaFloor")
    .child_of(arenaParent)
    .set<Lu::Component::Mesh>({world.lookup("Mesh::Floor"), world.lookup("MeshPipe::Simple")})
    .set<Lu::Component::NavMesh>({.agentRadius = 0.35f});

// --- 4. Dynamic obstacles, area modifiers & off-mesh links ---
auto door = world.entity("GateDoor")
    .set<Lu::Component::Transform>({.position = {5.f, 0.f, 0.f}})
    .set<Lu::Component::NavObstacle>({.shape = Lu::NavObstacleShape::Box, .halfExtents = {1.5f, 2.f, 0.3f}});

world.entity("SwampZone")
    .set<Lu::Component::Transform>({.position = {-8.f, 0.f, 4.f}})
    .set<Lu::Component::NavAreaVolume>({.halfExtents = {4.f, 1.f, 4.f}, .area = Lu::NavArea::Mud});

world.entity("LadderLink")
    .set<Lu::Component::NavOffMeshLink>({
        .start = {2.f, 0.f, 0.f}, .end = {2.f, 3.5f, 0.5f},
        .radius = 0.5f, .bidirectional = true, .area = Lu::NavArea::Climb
    });
```

### 3.2 Agent & Movement API
Designed around strict **Command / Capability / Feedback** separation so gameplay code and any AI library talk to navigation exclusively through plain Flecs components:

```cpp
// Spawn an agent (works with Transform alone OR alongside Jolt CharacterCapsule + AnimationStateMachine)
auto guard = world.entity("Guard_01")
    .is_a(world.lookup("Skeleton::Adventurer"))
    .set<Lu::Component::Transform>({.position = {0.f, 0.f, 0.f}})
    .set<Lu::Component::CharacterCapsule>({.radius = 0.35f, .halfHeight = 0.55f})
    .set<Lu::Component::NavAgent>({
        .radius           = 0.35f,
        .height           = 1.80f,
        .maxSpeed         = 4.5f,
        .maxAcceleration  = 12.0f,
        .turnSpeed        = 6.0f,
        .stoppingDistance = 0.4f,
        .locomotion       = Lu::NavLocomotion::Auto, // DriveCharacterCapsule if present, else DirectTransform
    })
    .set<Lu::Component::NavQueryFilter>({
        .areaCosts = { /* Road=0.6f, Walkable=1.0f, Mud=3.0f, Water=5.0f */ }
    })
    .add<Lu::Component::NavMemberOf>(nav); // optional

// --- Issuing movement commands ---
// 1. Move to a world point
guard.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({12.f, 0.f, -6.f}, /*speed=*/3.5f));

// 2. Chase / follow a moving entity (auto-repaths with throttling)
guard.set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toEntity(player, /*acceptanceRadius=*/1.8f, /*speed=*/5.5f));

// 3. Stop cleanly
guard.remove<Lu::Component::NavTarget>();

// --- Reacting to navigation events via standard Flecs observers or systems ---
world.observer("OnAgentArrived")
    .event(flecs::OnAdd)
    .with<Lu::Component::NavArrived>()
    .each([](flecs::entity e) { /* transition AI state, play idle anim, etc. */ });
```

### 3.3 Spatial Queries API (Mirroring `PhysicsRay` / `PhysicsRayHit`)
For tactical AI (flanking, cover, patrol points, reachability checks), spatial queries use the exact same component pattern as `PhysicsModule`:

```cpp
// Attach NavQuery + NavQueryRequest; NavMeshModule populates NavQueryResult in NavUpdate
auto probe = world.entity()
    .add<Lu::Component::NavQuery>()
    .set<Lu::Component::NavQueryRequest>({
        .kind   = Lu::NavQueryKind::RandomPointInRadius, // or NearestPoint, Raycast, PathCost
        .origin = guardPos,
        .radius = 12.0f,
    });
```

### 3.4 Game AI Architecture Design (For a Future `Lu::Module::AIModule`)
Rather than a pointer-heavy OOP Behavior Tree that fights ECS cache locality, the navigation API is designed for a **Flecs-native Hybrid HFSM + Utility AI + Blackboard** architecture (with a fluent `AIGraphBuilder` mirroring LuEngine's `AnimationGraphBuilder`):

| Layer | Flecs Representation | Reads | Writes |
| :--- | :--- | :--- | :--- |
| **1. Perception / Sensors** | `AIVisionSensor`, `AIHearingSensor`, `(AIPerceives, target)` relation | `Transform`, `PhysicsRayHit`, `NavQueryResult` | `AIBlackboard`, `(AIPerceives, target)` |
| **2. Memory / Blackboard** | `AIBlackboard` (typed small fixed-capacity map / struct) | Sensors, Combat, `NavState` | Facts (`lastKnownTargetPos`, `alertLevel`, `hpRatio`, `isTargetReachable`) |
| **3. Decision (HFSM / Utility AI)** | Active state as a **Flecs Tag** (`AIState::Patrol`, `AIState::Chase`, `AIState::Attack`, `AIState::Flee`) or `AIStateMachine` component | `AIBlackboard`, `NavState`, `NavArrived`, `NavBlocked`, `NavStuck` | Transitions active state tag + writes **Intent** (`NavTarget`, `NavQueryFilter`, `AttackIntent`) |
| **4. Execution (Navigation & Locomotion)** | `NavAgent`, `NavTarget`, `CharacterCapsule`, `AnimationStateMachine` | `NavTarget`, `NavMesh` | `Transform`, `CharacterCapsule`, `NavState`, `NavArrived` / `NavBlocked` / `NavStuck` |

**Why this works so well in Flecs:**
- Each AI state is a Flecs tag, so Flecs automatically groups all `AIState::Patrol` entities in one archetype table and all `AIState::Chase` entities in another — systems iterate linearly with zero branching or virtual dispatch.
- Any AI technique (simple FSM, HFSM, Utility AI scorer, GOAP planner, or Behavior Tree) plugs into Layer 3 without modifying a single line of `lu_navigation`.

---

## 4. Phased Implementation Plan (8 Phases)

Every phase must compile cleanly, keep all prior examples green, and ship with a dedicated runnable example in `examples/`.

---

### Phase 1: Build System, vcpkg `recastnavigation` & `lu_navigation` Skeleton
**Goal:** Wire up Recast & Detour in CMake/vcpkg and establish the empty `lu_navigation` library and ECS phases.

- **Tasks:**
  1. Install `recastnavigation:x64-windows` via `LuEngine/../vcpkg`.
  2. Uncomment `find_package(recastnavigation CONFIG REQUIRED)` in root `CMakeLists.txt` and add `add_subdirectory(./src/navigation)`.
  3. Create `src/navigation/CMakeLists.txt` (`lu_navigation` static lib linking `Recast`, `Detour`, `DetourCrowd`, `DetourTileCache`, `lu_core`, `lu_physics`, `flecs::flecs`, `glm::glm`).
  4. Link `lu_navigation` into `lu_app` (`src/app/CMakeLists.txt`).
  5. Define `NavMeshModule` and `NavAgentModule` skeletons with Flecs pipeline phases (`NavPreUpdate`, `NavUpdate`, `NavPostUpdate`) ordered cleanly relative to `PrePhysics` / `PostPhysics` / `EcsWorldTransform3D`.
  6. Register both modules in `App::run()`.
- **Verification:** Clean build of all existing targets + a minimal smoke test verifying Recast/Detour headers link and `App::run()` initializes navigation phases cleanly.

---

### Phase 2: CPU Geometry Retention & Triangle Extraction Pipeline
**Goal:** Make static meshes, procedural shapes, Assimp models, nav-only geometry, and `TerrainChunk`s readable by Recast with correct world transforms and CCW winding.

- **Tasks:**
  1. Implement `Lu::Core::NavSourceMesh` and `Lu::Component::CpuMeshGeometry` in `src/navigation/NavGeometry.hpp` (or `src/core/component/` so `AssetManager` can attach it without circular deps).
  2. Add opt-in `bool keepForNav = false` parameter to:
     - `App::registerMesh(...)` / `AssetManager::registerMeshGeometry(...)`
     - `App::registerShape(...)`
     - `App::loadModel(...)` / `AssetManager::loadModel(...)`
  3. Add `App::registerNavGeometry(...)` and `App::registerNavShape(...)` for invisible nav-only geometry entities.
  4. Implement `NavGeometryExtractor`:
     - Resolves `WorldTransform * MeshTransform` for every `Mesh` / `NavGeometry` entity (and recursively collects child `Mesh` entities when `NavSurface::includeChildren == true`).
     - Triangulates `TerrainChunk` heightfields directly from `TerrainChunk::heights`.
     - Converts LuEngine CW indices → Recast CCW indices, respecting negative-determinant mirrored scales.
     - Computes combined world-space AABB (`bmin`, `bmax`).
- **Verification:** Unit/example check extracting triangles from a `Shape::Cube`, a `loadModel` prefab, and a `TerrainChunk`, asserting upward `+Y` face normals on all floor triangles and accurate world-space bounds.

---

### Phase 3: Static NavMesh Baking, `NavMesh` / `NavSurface` API & `NavDebugModule`
**Goal:** Bake Recast/Detour NavMeshes from ECS entities and visualize walkable polygons in 3D.

- **Tasks:**
  1. Define `Component::NavMesh`, `Component::NavSurface`, `Component::NavMemberOf`, `Component::NavMeshState` (RAII wrappers around `dtNavMesh` + `dtNavMeshQuery`), `Component::NavMeshDirty`, and `Component::NavMeshReady`.
  2. Implement `NavBuilder::buildSingleMesh(...)` and `NavBuilder::buildTiled(...)` using Recast (`rcCreateHeightfield`, `rcMarkWalkableTriangles`, `rcRasterizeTriangles`, `rcFilterLowHangingWalkableObstacles`, `rcFilterLedgeSpans`, `rcFilterWalkableLowHeightSpans`, `rcBuildCompactHeightfield`, `rcErodeWalkableArea`, `rcBuildDistanceField`, `rcBuildRegions`, `rcBuildContours`, `rcBuildPolyMesh`, `rcBuildPolyMeshDetail`, `dtCreateNavMeshData`).
  3. Implement Flecs 4.1 dirty-tag observers (`OnAdd` / `OnSet` / `OnRemove` on `NavMesh` and `NavSurface`) + `.immediate().run(...)` `PreUpdate` build system. Support the single-entity shorthand (`NavMesh` directly on a `Mesh` entity) as well as multi-mesh `NavSurface` binding.
  4. Implement `Lu::Module::NavDebugModule` (modeled after `PhysicsDebugModule`, toggled via `.importModule<Lu::Module::NavDebugModule>()`) rendering walkable NavMesh polygon wireframes and boundary edges.
- **Verification:** Runnable `examples/main_nav_bake.cpp` baking a multi-level arena (floor, stairs, ramps, pillars, and a `loadModel` structure) and displaying the Recast NavMesh overlay in 3D.

---

### Phase 4: Single-Agent Pathfinding, `NavAgent` / `NavTarget` API & Locomotion Bridge
**Goal:** Enable entities to compute shortest paths and smoothly follow them, either directly via `Transform` or through Jolt's `CharacterCapsule`.

- **Tasks:**
  1. Define `Component::NavAgent`, `Component::NavTarget` (with `toPoint`, `toEntity`, `followWaypoints`), `Component::NavQueryFilter`, `Component::NavState`, and tags `NavMoving`, `NavArrived`, `NavBlocked`, `NavStuck`.
  2. Implement `dtNavMeshQuery::findNearestPoly`, `findPath`, and `findStraightPath` (funneling) with graceful handling of partial paths and unreachable goals (`NavBlocked`).
  3. Implement `NavAgentModule` locomotion modes:
     - `NavLocomotion::DirectTransform` — moves `Transform.position` along path corners with smooth yaw rotation and NavMesh height clamping (`getPolyHeight`).
     - `NavLocomotion::DriveCharacterCapsule` — feeds `CharacterCapsule::setMove(dir, run)` and facing in `PrePhysics`, then reads actual post-physics position in `PostPhysics` (with stuck detection if physics blocks progress).
  4. Extend `NavDebugModule` to draw active path polylines, next waypoint markers, and agent cylinders.
- **Verification:** Runnable `examples/main_nav_agent.cpp` with click-to-move (using `PhysicsRay`) steering both a `DirectTransform` unit and a `CharacterCapsule` + `AnimationStateMachine` hero around obstacles and up stairs.

---

### Phase 5: Multi-Agent Crowd Simulation (`DetourCrowd`) & Local Avoidance
**Goal:** Scale cleanly to dozens/hundreds of simultaneous agents with RVO obstacle avoidance, separation, and moving-target pursuit.

- **Tasks:**
  1. Initialize a `dtCrowd` instance inside `NavMeshState` (sized to `NavMesh::maxAgents`, configured with `dtObstacleAvoidanceParams` presets: `Low`, `Medium`, `Good`, `High`).
  2. Synchronize `NavAgent` lifecycle with `dtCrowd::addAgent` / `removeAgent` / `updateAgentParameters` via dirty-tag observers and an `OnRemove` cleanup observer.
  3. Implement `NavTarget::Entity` tracking with configurable `repathInterval` and `repathDistanceThreshold` so chasing crowds don't thrash `requestMoveTarget` every frame.
  4. Integrate `dtCrowd::update(dt)` in `NavUpdate`:
     - `DirectTransform` agents read `ag->npos` and `ag->vel` directly.
     - `DriveCharacterCapsule` agents read `ag->dvel` (desired avoidance velocity) to drive Jolt's `CharacterCapsule`, and teleport/sync the crowd agent position if Jolt pushes the capsule beyond a drift threshold.
  5. Implement stuck detection (`NavStuck` when progress over a sliding window falls below threshold) and clean arrival hysteresis (`NavArrived`).
- **Verification:** Runnable `examples/main_nav_crowd.cpp` with 100+ agents navigating through narrow doorways, crossing paths in opposite directions without overlapping, and chasing a moving player.

---

### Phase 6: Dynamic Worlds — `DetourTileCache`, Obstacles, Area Costs & Off-Mesh Links
**Goal:** Support interactive game environments with doors, barricades, terrain movement costs, jump/climb links, and ECS spatial queries.

- **Tasks:**
  1. Upgrade tiled `NavMesh` builds to `dtTileCache` (`rcBuildHeightfieldLayerSet` + `dtBuildTileCacheLayer`, using a lightweight LZ4 or fast-pass compressor) and tick `tileCache->update(dt, navMesh)` each frame.
  2. Implement `Component::NavObstacle` (`Cylinder` and oriented `Box`) wired to `dtTileCache::addObstacle` / `addBoxObstacle` / `removeObstacle`, automatically updating when the obstacle's `WorldTransform` moves past a threshold.
  3. Implement `Component::NavAreaVolume` (`rcMarkBoxArea` / `rcMarkCylinderArea`) with built-in `Lu::NavArea` presets (`Walkable`, `Road`, `Mud`, `Water`, `Hazard`, `Climb`, `Jump`, `Blocked`) and per-agent `NavQueryFilter` cost weights & include/exclude flags.
  4. Implement `Component::NavOffMeshLink` (ladders, jump pads, drop-downs) exposing `NavState::onOffMeshLink`, `offMeshStart`, `offMeshEnd`, and `offMeshArea` so gameplay/animation systems can trigger jump/climb animations and call `completeOffMeshLink()`.
  5. Implement `Component::NavQuery` + `NavQueryRequest` + `NavQueryResult` (`NearestPoint`, `Raycast`, `RandomPointInRadius`, `PathCost`).
- **Verification:** Runnable `examples/main_nav_dynamic.cpp` featuring a toggleable gate door that reroutes agents in real time, a mud shortcut vs. paved road cost demo, and an off-mesh jump/ladder traversal.

---

### Phase 7: Asynchronous Baking, Open-World Streaming & Binary Caching
**Goal:** Eliminate frame hitches during baking and support large open worlds matching `PhysicsModule`'s terrain streaming.

- **Tasks:**
  1. Move Recast tile baking onto a background worker thread (`std::jthread` / job queue) consuming immutable `NavSourceMesh` snapshots + copied transforms; swap completed `dtNavMesh` tiles into `NavMeshState` safely during `NavPreUpdate`.
  2. Add `Component::NavFocus` and `NavStreamingConfig` (`activateRadius`, `deactivateRadius`, `updateInterval`, `maxTilesPerFrame`) mirroring `PhysicsFocus` / `PhysicsStreamingConfig` so tiled NavMeshes stream seamlessly around the player over `TerrainChunk` grids.
  3. Implement `.lunav` binary cache save/load (`NavBuilder::saveBinary` / `loadBinary`) with a header storing version + config hash so unchanged static levels load instantaneously on startup.
- **Verification:** Runnable `examples/main_nav_streaming.cpp` walking across a multi-chunk terrain with live background tile baking and zero ECS frame drops, plus a cache load-time check.

---

### Phase 8: Game AI Integration Layer & Reference Showcase (Phases 8.1 – 8.4)
**Goal:** Build a decoupled, Flecs-native Game AI library (`lu_ai` / `Lu::Module::AIModule`) on top of `lu_navigation`, validating that all AI perception, memory, and decision-making drive pathfinding purely through ECS components (`NavTarget`, `NavQueryFilter`, `NavQuery`, `NavState`, and lifecycle tags).

#### Phase 8.1: `lu_ai` Library Skeleton, `AIBlackboard` & AI Phase Wiring
- **Goal:** Establish the `src/ai/` static library (`lu_ai`), ECS AI phases, and zero-allocation per-entity memory (`AIBlackboard`).
- **Tasks:**
  1. Create `src/ai/CMakeLists.txt` (`lu_ai` linking `lu_core`, `lu_physics`, `lu_navigation`, `flecs::flecs`, `glm::glm`), add `add_subdirectory(./src/ai)` in root `CMakeLists.txt`, and link into `lu_app`.
  2. Define `Lu::Module::AIModule` with ordered ECS phases (`AISense` → `AIDecide` → `AIAct`) integrated cleanly inside `OnUpdate` (reading fresh `NavPostUpdate` + `PostPhysics` outputs and writing `NavTarget` / `NavQueryRequest` before the next `NavPreUpdate`).
  3. Implement `Component::AIBlackboard` — a fixed-capacity typed key/value store (`float`, `bool`, `int32_t`, `glm::vec3`, `flecs::entity`) with cached `AIKeyId` lookups (mirroring `AnimationStateMachine::findParam`) and zero per-frame heap allocations.
  4. Import `Lu::Module::AIModule` in `App::run()`.
- **Verification:** Headless `examples/ai_phase8_1_core.cpp` verifying `AISense → AIDecide → AIAct` execution order relative to `NavPostUpdate` and `AIBlackboard` read/write/key-caching behavior.

#### Phase 8.2: Perception & Sensors (`AIVisionSensor`, `AIHearingSensor` & `(AIPerceives, target)`)
- **Goal:** Give AI entities spatial awareness via vision cones, Jolt line-of-sight, hearing radii, and persistent Flecs perception relations.
- **Tasks:**
  1. Define `Component::AIVisionSensor` (`range`, `fovDegrees`, `eyeOffset`, `losCheck`, `targetTag`), `Component::AIHearingSensor` (`range`, `minLoudness`), `Component::AINoiseEvent` (one-frame sound pulse with `origin`, `radius`, `loudness`, `source`), and `Component::AIPerceivable` (tag/metadata on detectable entities like the player).
  2. Implement `AISense` systems evaluating vision cones (distance + dot-product FOV + optional Jolt `PhysicsRay` LOS occlusion) and hearing events, maintaining persistent `(AIPerceives, target)` relations and `Component::AIPerceptionInfo` (`lastSeenPos`, `timeSinceSeen`, `awareness` in `[0, 1]`, `stimulusKind`).
  3. Sync primary perceived target facts (`target`, `lastKnownTargetPos`, `timeSinceTargetSeen`, `alertLevel`) automatically into `AIBlackboard`.
- **Verification:** Headless `examples/ai_phase8_2_perception.cpp` testing vision cone FOV/range, wall occlusion via Jolt `PhysicsRay`, `AINoiseEvent` hearing, `(AIPerceives, target)` `OnAdd`/`OnRemove` observers, and awareness decay after losing sight.

#### Phase 8.3: Hybrid HFSM + Utility AI Engine (`AIGraphBuilder` & `AIBrain`)
- **Goal:** Provide a reusable, data-driven decision engine (mirroring `AnimationGraphBuilder`) where active states are reflected as Flecs tags.
- **Tasks:**
  1. Implement `Lu::Core::AILibrary` and fluent `Lu::AIGraphBuilder` supporting:
     - Named states (and hierarchical parent/child sub-states) bound to Flecs state tags (`AIState::Idle`, `Patrol`, `Investigate`, `Chase`, `Attack`, `Flee`, or custom user tags).
     - State lifecycle callbacks: `onEnter`, `onUpdate`, `onExit`, and navigation event hooks (`onEvent<NavArrived>`, `onEvent<NavBlocked>`, `onEvent<NavStuck>`).
     - Utility-scored transitions (`when(...)` predicate + `utility(...)` score + hysteresis margin + `cooldown(seconds)` + `transitionAny(...)`).
  2. Implement `Component::AIBrain` (`AIBrain::create("GuardAI", evalInterval)`) with staggered `evalInterval` ticking in `AIDecide` (so 100+ agents evaluate brains at 10 Hz while `dtCrowd` steers smoothly every frame) and Flecs 4.1 safe immediate-mode tag transitions (`remove<OldStateTag>()` → `add<NewStateTag>()`).
  3. Wire `NavArrived` / `NavBlocked` / `NavStuck` observers to dispatch matching `onEvent<T>` handlers on active states.
- **Verification:** Headless `examples/ai_phase8_3_brain.cpp` verifying `AIGraphBuilder` state tag transitions, utility tie-breaking & cooldowns, staggered `evalInterval`, and `NavArrived` / `NavBlocked` event-driven state changes.

#### Phase 8.4: Tactical Navigation Integration, Squad Alerts & 3D Guard Showcase
- **Goal:** Validate the complete `AIModule` + `NavMeshModule` + `PhysicsModule` stack in a full interactive 3D scenario.
- **Tasks:**
  1. Add reusable tactical helpers connecting `AIBlackboard` + `NavQuery` (`RandomPointInRadius` for safe flee/patrol points, `Raycast` for cover/line-of-walkability, `PathCost` for flanking) and squad alert propagation (guards spotting the player emit an `AINoiseEvent` alerting nearby squadmates).
  2. Connect state actions purely to `NavTarget`, `NavQueryFilter`, and `CharacterCapsule` / `AnimationStateMachine` (zero direct Recast/Detour calls from AI code).
  3. Build an optional `AIDebugModule` (or extend `NavDebugModule`) visualizing guard vision cones and color-coding agents by active `AIState::*` tag.
- **Verification:** Runnable 3D showcase `examples/main_nav_ai_demo.cpp` featuring patrolling guards that spot a controllable player via vision cones + Jolt LOS, investigate footsteps/noises, chase with crowd avoidance, reroute around a toggleable dynamic gate, flee to a random safe navmesh point when injured, and return to patrol when the player escapes.

---

## 5. Summary of Core Components & Files

| Component / Type | Owner | Purpose |
| :--- | :--- | :--- |
| `Component::CpuMeshGeometry` | `App` / `AssetManager` | Shared immutable CPU positions + indices attached to geometry entities when `keepForNav = true`. |
| `Component::NavMesh` | User | Declares a navigation space (agent size, voxel params, tiling, crowd capacity). |
| `Component::NavSurface` | User | Marks a `Mesh`, prefab root, `TerrainChunk`, or `NavGeometry` as walkable/blocking input geometry. |
| `Component::NavMemberOf` | User (optional) | Flecs relation binding surfaces, obstacles, links, and agents to a specific `NavMesh`. |
| `Component::NavObstacle` | User | Runtime dynamic box/cylinder obstacle via `DetourTileCache`. |
| `Component::NavAreaVolume` | User | Marks regions with custom traversal costs (Road, Mud, Water, Hazard). |
| `Component::NavOffMeshLink` | User | Connects non-contiguous walkable surfaces (ladders, jumps, teleporters). |
| `Component::NavAgent` | User | Registers an entity for pathfinding / `dtCrowd` with speed, radius, and locomotion mode. |
| `Component::NavTarget` | User / AI | Movement command (`toPoint`, `toEntity`, speed override, acceptance radius). |
| `Component::NavQueryFilter` | User / AI | Per-agent area cost weights and include/exclude flags. |
| `Component::NavState` | `NavAgentModule` | Read-only runtime status, desired/actual velocity, remaining distance, off-mesh link state, stuck timer. |
| `NavMoving` / `NavArrived` / `NavBlocked` / `NavStuck` | `NavAgentModule` | Lifecycle tags for zero-boilerplate Flecs observers and AI state transitions. |
| `Component::NavQuery` / `NavQueryRequest` / `NavQueryResult` | User / AI + `NavMeshModule` | Spatial queries (nearest point, navmesh raycast, random point in radius, path cost). |
