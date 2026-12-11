# LuEngine Physics Strategy & JoltPhysics ↔ Flecs 4.1 Integration Blueprint

This document is the phased implementation blueprint for upgrading **JoltPhysics** (`JPH`) integration inside **LuEngine**'s **Flecs 4.1 ECS** (`src/physics/`). It is grounded in the current repository codebase (`Physics.hpp`, `Physics.cpp`, `PhysicsComponents.hpp`, `PhysicsModule.hpp`, `PhysicsDebugModule.hpp`, `CharacterCapsule.hpp`) and aligned with the engine's established ECS conventions in `UIStrategy.md` and `PathFindingStrategy.md`.

---

## 0. Audit of the Current `src/physics/` Implementation

Before outlining the 5 implementation phases, the following concrete architectural gaps and bugs in the current `src/physics/` code motivate this strategy:

| Area | Current State in `src/physics/` | Target Improvement |
| :--- | :--- | :--- |
| **World Ownership** | Process-global singletons (`Core::GetPhysics()`, `collisionQueue`, `GetFrozenRegistry()`, `GetStreamingConfig()`, `GetTerrainIndex()`). | World-scoped Flecs singletons so `gameWorld`, `loadingWorld`, level transitions, and headless tests never share or leak state. |
| **Hit Layers / Matrix** | Hardcoded 8-layer `Lu::Layers` enum & compile-time `kCollisionMatrix` inside `Physics.hpp`. | Generic per-game `PhysicsLayerRegistry` + typed `PhysicsLayer` handles defined in game modules, with automatic symmetrization, derived broadphase filters, and lazy `PhysicsSystem::Init()`. |
| **Flecs 4.1 Safety** | `CreateRigidBodies`, `PhysicsBodyActivate/Deactivate/Inactivate` mutate components & call Jolt directly inside deferred observers; unchecked `.get<T>()` calls. | Order-independent dirty-tag observers (`PhysicsBodyDirty`, `PhysicsStateDirty`) + `.immediate().run(...)` build/sync systems in `PrePhysics` (matching `UIStrategy.md` Section 2). |
| **Timestep & Smoothing** | `PullDynamicBodies` snaps `Transform` to raw Jolt poses; `CharacterCapsuleUpdate` uses variable `it.delta_time()`; `PushKinematicBodies` always passes `fixedTimeStep`. | Fixed-timestep substep loop shared by rigid bodies, kinematics, and characters + render-frame pose interpolation (`prevPose → currPose`). |
| **Body Lookup & Batching** | `std::unordered_map` in `BodyEntityMap`; single `AddBody`/`RemoveBody` calls; `std::map` allocation in `dispatchContacts`. | Flat O(1) `BodyEntityTable` indexed by `BodyID::GetIndex()` with sequence validation; batched `AddBodiesPrepare/Finalize` & `RemoveBodies`; deferred `OptimizeBroadPhase()`. |
| **Rigid Bodies** | Only `Box`, `Sphere`, `Capsule`; newly allocated `Shape` per entity; no forces/impulses/CCD/DOF locks/runtime mutation/constraints. | Shared `PhysicsShapeCache`, `Cylinder`/`ConvexHull`/`MeshShape`/`CompoundShape`, runtime command components, CCD, DOF locks, constraints. |
| **Sensors** | `RigidBodyDesc::isSensor` only; static sensors miss kinematic bodies; `CharacterVirtual` never produces `(Overlapping, other)`; `OnContactRemoved` loses sensor flag. | Dedicated `PhysicsSensor` component, explicit layer/motion/tag filters, unified `(Overlapping, other)` + `SensorEnter`/`SensorExit` across rigid bodies AND characters, AoE overlap queries. |
| **Heightfield Streaming** | `freezeBodiesOfChunk` shrinks AABB by `eps` (can miss seam bodies), pushes duplicate entries into `FrozenRegistry` on multi-chunk deactivation, skips static sensors, and permanently traps bodies overhanging finite map borders. | Exact XZ chunk-footprint tracking, bucketed/refcounted `FrozenChunkRegistry`, full edge (2-chunk) and corner (4-chunk) freeze/thaw invariants, sensor & spawn-on-inactive-chunk handling, holes & per-cell materials. |
| **Characters** | Only `CharacterCapsule` (`JPH::CharacterVirtual`), no `JPH::Character` (rigid body character), no character-vs-character collision, no inner body (forcing O(N) manual raycasts in `PhysicsModule.hpp`). | Shared `CharacterInput`/`CharacterState` ECS contract supporting both **Rigid Body Character** (`JPH::Character`) and upgraded **Virtual Character** (`JPH::CharacterVirtual` with inner body & C-vs-C collision). |

---

## Target Directory Layout (`src/physics/`)

```text
src/physics/
├── CMakeLists.txt
├── PhysicsLayers.hpp               # Generic per-game PhysicsLayer, PhysicsLayerMask, PhysicsLayerRegistry & Jolt filter tables
├── Physics.hpp / .cpp              # World-scoped Jolt PhysicsWorldContext, BodyEntityTable, contact queue
├── PhysicsComponents.hpp           # Core tags, Transform interpolation, RigidBodyDesc, commands, spatial queries
├── PhysicsShapes.hpp / .cpp        # PhysicsShapeCache, Box/Sphere/Capsule/Cylinder/ConvexHull/Mesh/Compound builders
├── PhysicsSensors.hpp              # PhysicsSensor, SensorFilter, SensorEnter/Exit, PhysicsOverlapQuery
├── PhysicsTerrain.hpp / .cpp       # TerrainChunk, HeightField builder, FrozenChunkRegistry, edge/corner streaming
├── PhysicsCharacters.hpp / .cpp    # Shared CharacterInput/State, CharacterRigidBody (JPH::Character), CharacterVirtual
├── PhysicsConstraints.hpp          # Fixed, Hinge, Slider, Distance, Point joint components & builders
├── PhysicsModule.hpp               # Flecs 4.1 module wiring all phases, dirty-tag observers, and systems
└── PhysicsDebugModule.hpp          # Wireframe debug renderer for all shapes, heightfields, streaming & characters
```

### Target ECS Pipeline Phase Ordering

```text
PreUpdate          -> Gameplay / Asset setup
NavPreUpdate       -> NavMesh tile swaps & crowd registration
NavUpdate          -> Pathfinding & dtCrowd steering
PrePhysics         -> 0. PhysicsFinalizeInit (lazy one-time freeze of PhysicsLayerRegistry + JPH::PhysicsSystem::Init)
                      1. PhysicsBuildBodies (.immediate() batch create/update/destroy + shape cache)
                      2. PhysicsStreaming (focus collection, chunk activate/deactivate, edge/corner freeze/thaw)
                      3. PhysicsApplyCommands (forces, impulses, torques, teleports, velocity overrides)
                      4. PhysicsPushKinematic (prepare kinematic sweep targets)
                      5. CharacterPreStep (apply CharacterInput to CharacterRigidBody & CharacterVirtual)
PhysicsStep        -> Fixed-timestep substep loop (0..maxSubSteps):
                      - Kinematic substep interpolation
                      - JPH::PhysicsSystem::Update(fixedDt)
                      - CharacterVirtual::ExtendedUpdate(fixedDt)
                      - CharacterRigidBody::PostSimulation()
PostPhysics        -> 1. PhysicsPullAndInterpolate (prev/curr pose interpolation -> Transform, sleep tags)
                      2. PhysicsDispatchContacts (Touching, Overlapping, ContactInfo, SensorEnter/Exit)
                      3. PhysicsSpatialQueries (RayCast, ShapeCast, OverlapQuery)
                      4. PhysicsDebugFollow (update debug wireframes)
NavPostUpdate      -> Sync Character positions back to dtCrowd
OnUpdate           -> Gameplay, AI, AnimationStateMachine, Camera
EcsWorldTransform3D -> Propagate WorldTransform -> Render
PostFrame          -> Clear 1-frame event tags/components (SensorEnter, SensorExit, CharacterHitInfo)
```

---

## Phase 1: Improving the Overall Strategy of Integrating JoltPhysics into Flecs ECS

**Goal:** Replace process-global state and deferred-unsafe observers with a world-scoped, Flecs 4.1-compliant, fixed-timestep + interpolated, batched physics architecture and unified spatial query pipeline.

### Subphase 1.1: World-Scoped `PhysicsWorldContext`, Generic Per-Game Hit Layers & O(1) `BodyEntityTable`
- **Eliminate process-global state:**
  - Keep Jolt's one-time process initialization (`JPH::RegisterDefaultAllocator`, `JPH::Factory`, `JPH::RegisterTypes`) reference-counted globally, while moving `JPH::PhysicsSystem`, `TempAllocator`, `JobSystemThreadPool`, `BodyEntityTable`, `CollisionQueue`, `FrozenChunkRegistry`, and `TerrainIndex` into a Flecs world singleton component `Component::PhysicsWorldContext`.
  - Expose `Component::PhysicsSimulationConfig` as a Flecs world singleton (`fixedTimeStep`, `maxSubSteps`, `timeScale`, `paused`, `gravity`, `enableInterpolation`) instead of hardcoding `GetRenderMode()` checks inside `PhysicsUpdate`.
- **Replace `std::unordered_map` in `BodyEntityMap` with a flat `BodyEntityTable`:**
  - Index directly by `BodyID::GetIndex()` into a pre-sized `std::vector<Entry>` storing `{ uint8_t sequence; flecs::entity_t entity; bool isSensor; }`.
  - Guarantees O(1) lock-free reads from Jolt worker threads during `PhysicsSystem::Update`, zero hash collisions, and instant validation of stale/recycled `BodyID` sequence numbers in `OnContactRemoved`.
- **Generic Per-Game Hit Layers System (`PhysicsLayers.hpp`):**
  - **Engine-owned BroadPhase buckets only:** `lu_physics` defines only the fixed broadphase categories (`BroadPhaseKind::NonMoving`, `BroadPhaseKind::Moving`, `BroadPhaseKind::Sensor`) and zero game-specific object layers.
  - **Game-defined `PhysicsLayer` handles & `PhysicsLayerRegistry` singleton:**
    - `struct PhysicsLayer { ::JPH::ObjectLayer id{0}; };` and `struct PhysicsLayerMask { uint64_t bits{~0ull}; };` (with helper `PhysicsLayerMask::of(layerA, layerB, ...)` supporting up to 64 custom layers per game).
    - Any game module registers its own layers and collision rules in `world.ensure<Component::PhysicsLayerRegistry>()` before the simulation starts:
      ```cpp
      struct MyGameLayers {
          Lu::PhysicsLayer Terrain, DynamicProp, Player, Enemy, PlayerSpell, LootSensor;
      };

      MyGamePhysicsLayersModule(flecs::world& world) {
          auto& reg = world.ensure<Lu::Component::PhysicsLayerRegistry>();
          MyGameLayers L{
              .Terrain     = reg.define("Terrain",     Lu::BroadPhaseKind::NonMoving),
              .DynamicProp = reg.define("DynamicProp", Lu::BroadPhaseKind::Moving),
              .Player      = reg.define("Player",      Lu::BroadPhaseKind::Moving),
              .Enemy       = reg.define("Enemy",       Lu::BroadPhaseKind::Moving),
              .PlayerSpell = reg.define("PlayerSpell", Lu::BroadPhaseKind::Moving),
              .LootSensor  = reg.define("LootSensor",  Lu::BroadPhaseKind::Sensor),
          };
          reg.allow(L.Terrain,     L.DynamicProp);
          reg.allow(L.Terrain,     L.Player);
          reg.allow(L.Terrain,     L.Enemy);
          reg.allow(L.Player,      L.Enemy);
          reg.allow(L.Player,      L.LootSensor);
          reg.allow(L.Enemy,       L.PlayerSpell);
          world.set<MyGameLayers>(L);
      }
      ```
    - Pass `PhysicsLayer` directly as input when creating any physics object (`RigidBodyDesc::layer`, `PhysicsSensor::layer`, `TerrainChunk::layer`, `CharacterRigidBodyDesc::layer`, `CharacterVirtualDesc::layer`) and `PhysicsLayerMask` in spatial queries / sensor filters.
  - **Automatic Symmetrization & Derived BroadPhase Filter:**
    - `reg.allow(a, b)` automatically sets both `(a, b)` and `(b, a)` in a runtime table (backed by Jolt's `ObjectLayerPairFilterTable` / `BroadPhaseLayerInterfaceTable` or a compact `std::vector<uint64_t>` matrix).
    - `ObjectVsBroadPhaseLayerFilter` is derived automatically on finalization: layer `A` collides with broadphase `BP` iff `A` collides with at least one layer `B` mapped to `BP` — game modules never write broadphase filter boilerplate.
  - **Lazy `PhysicsSystem::Init()` Finalization:**
    - `PhysicsModule`'s constructor does **not** call `JPH::PhysicsSystem::Init()` yet, so game modules imported *after* `PhysicsModule` can still register their hit layers cleanly.
    - On the first `PrePhysics` tick (or explicit `Physics::finalize()` before `App::run()`), `PhysicsLayerRegistry` is frozen (asserting if mutated after init), fallback default layers (`DefaultStatic`, `DefaultDynamic`, `DefaultSensor`) are created only if no game layers were registered, and `JPH::PhysicsSystem::Init(...)` is called with the finalized tables. Zero worker-thread locking overhead.

### Subphase 1.2: Flecs 4.1 Deferred-Safe Lifecycle & Batched Jolt Body Operations
- **Dirty-tag observer pattern (strictly obeying `UIStrategy.md` Section 2):**
  - Replace direct Jolt calls inside `CreateRigidBodies`, `PhysicsBodyActivate`, `PhysicsBodyDeactivate`, and `PhysicsBodyInactivate` with lightweight idempotent tags: `PhysicsBodyDirty`, `PhysicsActivationDirty`, `PhysicsConfigDirty`.
  - Use order-independent observer pairs (`OnSet` on `RigidBodyDesc` with `.with<Transform>().filter()`, and `OnAdd` on `Transform` with `.with<RigidBodyDesc>().filter()`) so component attachment order never matters.
  - Execute actual Jolt creation, activation, deactivation, and destruction inside a single `PrePhysics` `.immediate().run(...)` system that drains matching entities into local `std::vector` batches before mutating ECS components or calling Jolt.
- **Batched Jolt BodyInterface calls:**
  - When multiple bodies are created or activated in the same frame (e.g., level load or terrain chunk activation), use `BodyInterface::AddBodiesPrepare` + `AddBodiesFinalize` instead of per-entity `AddBody`.
  - Similarly batch `RemoveBodies` and `DestroyBodies` when unloading levels or deactivating chunks.
  - Track a `broadPhaseDirty` flag whenever static bodies or heightfields are added/removed in bulk, calling `OptimizeBroadPhase()` automatically once at the end of `PrePhysics` (eliminating manual calls in gameplay code).
- **Leak-free teardown:**
  - `PhysicsBody` `on_remove` hook queues `BodyID` into a `pendingDestroyIds` buffer (or destroys immediately when safe) and cleans up all associated `(Touching, *)`, `(Overlapping, *)`, and `(ContactInfo, *)` relations on the entity.

### Subphase 1.3: Fixed-Timestep Simulation, Substep Loop & Pose Interpolation
- **Decoupled render vs. physics poses:**
  - Add `Component::PhysicsPose` (`prevPosition`, `prevRotation`, `currPosition`, `currRotation`) for dynamic and kinematic entities (and characters).
  - Before each physics substep, copy `curr → prev`. After the last substep, read Jolt's latest pose into `curr`.
  - In `PostPhysics`, compute `alpha = accumulator / fixedTimeStep` and write `glm::mix(prevPosition, currPosition, alpha)` and `glm::slerp(prevRotation, currRotation, alpha)` into `Lu::Component::Transform`.
  - Result: silky-smooth 120 Hz / 144 Hz / variable-FPS rendering with deterministic 60 Hz Jolt physics and zero stutter.
- **Substep callback / hook ordering:**
  - Ensure kinematic body moves, character updates, and physics substeps execute cleanly within the same fixed-timestep loop when `steps > 0`, while handling `steps == 0` frames gracefully via interpolation alone.

### Subphase 1.4: Low-Contention Event Dispatch & Unified Spatial Query Suite
- **Zero-allocation contact dispatch:**
  - Replace `std::map` in `dispatchContacts` with a reusable frame buffer (`std::vector<CollisionEvent>` + sorted `std::vector` or flat hash map) inside `PhysicsWorldContext`.
  - Store `isSensor` in `BodyEntityTable` so `OnContactRemoved` always knows whether the removed pair was a sensor overlap or solid contact even if a body was already removed.
  - Cleanly handle `Begin + End` in the same frame (emitting a transient 1-frame contact/enter+exit event if requested rather than silently dropping fast bullet impacts!).
- **Expanded ECS Spatial Queries (in `PostPhysics`):**
  - Upgrade `PhysicsRay` with `layerMask`, `ignoreEntity`, `ignoreSensors`, and `hitBackFaces` options.
  - Add `PhysicsRayAllHits` (sorted list of all hits along a ray).
  - Add `PhysicsShapeCast` (`Sphere`, `Box`, `Capsule` sweep along a vector → `PhysicsShapeCastHit`) for camera spring-arms, melee sweeps, and AI clearance checks.
  - Add `PhysicsPointQuery` (find all bodies/sensors containing a world point).

### Phase 1 Test Example: `examples/main_physics_phase1_core.cpp` (`lu_physics_phase1_core`)
- **What it tests:**
  1. **Custom per-game hit layers module:** Imports a local `DemoLayersModule` *after* `PhysicsModule` that defines custom `Floor`, `TeamA`, `TeamB`, and `Ghost` layers in `PhysicsLayerRegistry` (`TeamA` collides with `Floor` + `TeamB`, `Ghost` collides only with `Floor`) and verifies selective collision / pass-through with zero hardcoded engine layers.
  2. **Order-independent spawning:** Spawns pairs of entities attaching `RigidBodyDesc` before `Transform` and `Transform` before `RigidBodyDesc` in the same deferred frame; verifies zero duplicate Jolt bodies and valid `PhysicsBody` handles.
  3. **Bulk batch spawn & broadphase optimization:** Spawns a 500-box pyramid/grid in one frame and logs batch creation time + `OptimizeBroadPhase()` trigger.
  4. **Interpolation toggle:** Press `I` to toggle pose interpolation on/off while artificially capping/uncapping FPS or slowing `timeScale` (`[` / `]`) and `P` to pause/resume simulation via `PhysicsSimulationConfig`.
  5. **Spatial queries:** Mouse-aimed filtered raycast using `PhysicsLayerMask` (toggle `ignoreSensors` / target layer mask with `L`), multi-hit raycast (draws all penetrated boxes), and a sphere shape-cast sweep visualizing hit point + surface normal via `PhysicsDebugModule`.
  6. **Clean teardown:** Press `R` to destroy and respawn 200 active touching entities and verify `BodyEntityTable` count, Jolt active body count, and zero dangling `(Touching, *)` relations.

---

## Phase 2: Rigid Body System & Shape Architecture

**Goal:** Elevate rigid bodies from basic primitive boxes/spheres/capsules into a production-ready physics body system with shared shape assets, complex/mesh/compound shapes, forces/impulses, CCD, DOF locks, runtime mutation, and constraints.

### Subphase 2.1: Extended Shape Library, Local Offsets & Shared `PhysicsShapeCache`
- **Shared `PhysicsShapeCache` (in `PhysicsWorldContext`):**
  - Deduplicate immutable `JPH::ShapeRefC` instances by shape descriptor key (e.g., `(ShapeKind, halfExtents, localOffset, localRotation, assetEntity)`) so 1,000 identical crates share **one** Jolt `BoxShape` in memory.
- **Expanded `ShapeKind` & `PhysicsShapeDesc`:**
  - Primitives: `Box`, `Sphere`, `Capsule`, `Cylinder` (`JPH::CylinderShape`).
  - `ConvexHull` (`JPH::ConvexHullShapeSettings` from `CpuMeshGeometry` / `NavSourceMesh` vertices or explicit point list — usable for **dynamic** bodies!).
  - `TriangleMesh` (`JPH::MeshShapeSettings` from `CpuMeshGeometry` for **static** level architecture/models, applying LuEngine CW → Jolt CCW triangle winding conversion matching `NavGeometryExtractor`).
  - `Compound` (`JPH::StaticCompoundShapeSettings` / `JPH::MutableCompoundShapeSettings` built from child sub-shape specs or child ECS entities with `PhysicsSubShape`).
- **Local collider transform (`localOffset`, `localRotation`) & Center of Mass:**
  - Wrap shapes in `JPH::RotatedTranslatedShape` when `localOffset != 0` or `localRotation != identity` (so visual mesh pivots like feet-at-origin don't have to match collider centers).
  - Support `centerOfMassOffset` (`JPH::OffsetCenterOfMassShape`) for bottom-heavy props, barrels, and vehicles.

### Subphase 2.2: Full Rigid Body Properties, Runtime Commands & Live Mutation
- **Expanded `RigidBodyDesc`:**
  - `motionQuality`: `Discrete` vs `LinearCast` (Continuous Collision Detection / CCD for fast projectiles and thin walls).
  - `allowedDOFs`: bitmask (`All`, `TranslationOnly`, `LockPitchRoll`, `Plane2D`, etc.) via `JPH::EAllowedDOFs`.
  - `gravityFactor` (float, e.g., `0.0f` for floating objects, `2.0f` for heavy drops).
  - `linearDamping`, `angularDamping`, `maxLinearVelocity`, `maxAngularVelocity`.
  - `allowSleeping` (bool) and `startAsleep` (bool).
  - `physicsMaterial` (`friction`, `restitution`, `frictionCombineMode`, `restitutionCombineMode`).
- **ECS Force / Impulse / Velocity Command Components (consumed in `PrePhysics`):**
  - `Component::PhysicsForce` (`force`, `point` / `atCenter`, `torque`) — cleared after substep application.
  - `Component::PhysicsImpulse` (`impulse`, `point` / `atCenter`, `angularImpulse`) — instant momentum transfer (explosions, hits, jumps).
  - `Component::PhysicsVelocity` (optional readable/writable sync component: `linear`, `angular`) and `Component::PhysicsTeleport` (`position`, `rotation`, `resetVelocity`).
- **Runtime Property Mutation (`PhysicsConfigDirty`):**
  - Modifying `RigidBodyDesc` on an entity that already has `PhysicsBody` marks `PhysicsConfigDirty` instead of being ignored.
  - In `PrePhysics`, update `Friction`, `Restitution`, `GravityFactor`, `ObjectLayer`, `MotionType`, or swap `JPH::Shape` via `BodyInterface::SetShape(...)` cleanly without destroying the body's `BodyID` or contacts when possible.

### Subphase 2.3: Kinematic Bodies, Moving Platforms & Sleep State Reflection
- **Kinematic motion modes:**
  - `KinematicMoveMode::Sweep` (default: `BodyInterface::MoveKinematic(id, targetPos, targetRot, fixedTimeStep)` inside each physics substep so moving platforms impart accurate velocity and friction to resting dynamic bodies).
  - `KinematicMoveMode::Teleport` (`SetPositionAndRotation` with zero implied velocity for instant warps/resets).
- **Sleep / Wake ECS Integration:**
  - Reflect Jolt sleep state via a `Component::PhysicsSleeping` tag updated in `PostPhysics` (useful for gameplay optimizations and debug coloring).
  - Add one-shot command tags `PhysicsWake` / `PhysicsSleep` to explicitly wake or put bodies to sleep from ECS systems.

### Subphase 2.4: Physics Constraints (Joints) & Enhanced `PhysicsDebugModule`
- **ECS Constraint Component (`Component::PhysicsConstraint`):**
  - Connects `bodyA` and `bodyB` (or `bodyA` to world) using Jolt two-body constraints:
    - `Fixed` (weld two bodies together, breakable threshold optional)
    - `Point` (ball-and-socket / pendulum)
    - `Hinge` (doors, levers, wheels with min/max angle limits and optional motor)
    - `Slider` (pistons, sliding gates with limits and motor)
    - `Distance` (ropes, springs with frequency/damping)
  - Managed via the same dirty-tag build system + `on_remove` cleanup hook (`PhysicsSystem::RemoveConstraint`).
- **`PhysicsDebugModule` Upgrades:**
  - Render wireframes for `Cylinder`, `ConvexHull`, `TriangleMesh`, `Compound` sub-shapes, and `localOffset`/`localRotation`.
  - Distinguish **Awake Dynamic** (bright green) vs **Sleeping Dynamic** (dark/muted green) vs **Inactive/Frozen** (cyan) vs **Static** (blue) vs **Kinematic** (yellow).
  - Optional contact point + contact normal line gizmos and constraint anchor/axis gizmos.

### Phase 2 Test Example: `examples/main_physics_phase2_rigidbody.cpp` (`lu_physics_phase2_rigidbody`)
- **What it tests:**
  1. **Shape gallery & cache verification:** Static `TriangleMesh` ramp/bowl (`loadModel` or procedural mesh), dynamic `Box`, `Sphere`, `Capsule`, `Cylinder`, `ConvexHull`, and a `Compound` barbell/table with `centerOfMassOffset`; logs `PhysicsShapeCache` hit rate.
  2. **CCD vs Discrete:** Press `F` to fire two high-speed spheres at a thin static wall — one `Discrete` (tunnels or struggles) and one `LinearCast` CCD (cleanly impacts and bounces).
  3. **Forces, impulses & DOF locks:** Press `E` for a radial explosion impulse (`PhysicsImpulse`), `G` to toggle zero-gravity (`gravityFactor = 0` via live mutation), and observe an upright barrel with `LockPitchRoll` sliding without tipping.
  4. **Moving kinematic platform & joints:** A `Kinematic` elevator/shuttle carrying stacked dynamic crates (verifying friction carry), a `Hinge` swinging door with motor/limits, a `Distance` spring pendulum, and `PhysicsDebugModule` showing awake vs. sleeping color transitions.

---

## Phase 3: Dedicated Sensor & Trigger System

**Goal:** Decouple sensors from solid rigid bodies, fix static-sensor-vs-kinematic and character-vs-sensor blind spots, provide deterministic enter/stay/exit semantics, and add one-shot overlap volume queries.

### Subphase 3.1: Dedicated `PhysicsSensor` Component & Jolt Sensor Configuration
- **Dedicated `Component::PhysicsSensor`:**
  - Separates trigger volumes from `RigidBodyDesc` (no meaningless `mass`, `friction`, `restitution`, or inertia fields).
  - Fields: `shape` (`PhysicsShapeDesc`), `motion` (`Static` / `Kinematic` / `Dynamic`), `layer` (`PhysicsLayer` from the game's `PhysicsLayerRegistry`, defaulting to the registry's default sensor layer), `filter` (`SensorFilter`), `streamWithTerrain` (bool, default `true` for Phase 4 integration).
- **Solving Jolt's Static-Sensor-vs-Kinematic blind spot:**
  - When creating a `Static` or `Kinematic` sensor in Jolt, enable `BodyCreationSettings::mCollideKinematicVsNonDynamic = true` whenever `filter.detectKinematic == true` (and `mIsSensor = true`).
  - Ensure `ObjectVsBroadPhaseLayerFilter` and `ObjectLayerPairFilter` allow sensor layers to collide with target layers without generating solver impulses.
- **Backward compatibility:**
  - Retain `RigidBodyDesc::isSensor` as a convenience shorthand that routes through the exact same sensor pipeline, or deprecate cleanly with a thin adapter.

### Subphase 3.2: Sensor Filtering, Persistent Overlaps & Reliable Enter/Exit Events
- **Fine-grained `SensorFilter`:**
  - `targetLayerMask` (`PhysicsLayerMask` built from game-defined `PhysicsLayer` handles).
  - `detectDynamic`, `detectKinematic`, `detectStatic`, `detectCharacters`, `detectOtherSensors` booleans.
  - Optional ECS tag filter (`flecs::entity_t requiredTag`, e.g., only entities with `Player` or `Enemy`).
  - Enforce coarse layer filtering in Jolt's `ContactListener::OnContactValidate` (returning `ValidateResult::RejectAllContactsForThisBodyPair` early on worker threads for maximum performance) and fine ECS tag filtering in `PostPhysics`.
- **Dual ECS Event Model (Persistent State + 1-Frame Edge Events):**
  - **Persistent relation:** `(Overlapping, other)` + `(ContactInfo, other)` with sub-shape refcounting (`ContactInfo::count`), valid for every frame the overlap persists.
  - **1-frame edge components/relations:** `(SensorEnter, other)` and `(SensorExit, other)` populated in `PostPhysics` and cleared in `PostFrame`.
  - Fixes the "fast projectile enters & exits a thin sensor in a single physics tick" case: even if `delta == 0` at end of frame (`Begin` + `End` in same frame), `SensorEnter` + `SensorExit` are still emitted so fast spells/bullets never miss triggers!

### Subphase 3.3: Unified Character ↔ Sensor Integration & Lifecycle-Safe Reconciliation
- **Bridging Characters into `(Overlapping, other)`:**
  - `JPH::Character` (Phase 5) is a native rigid body and triggers Jolt sensors automatically.
  - For `JPH::CharacterVirtual`, either:
    1. Enable `mInnerBodyShape` (making it visible in Jolt's broadphase to static/kinematic sensors directly), AND/OR
    2. Track `OnContactAdded` / `OnContactRemoved` for `contact.mIsSensorB == true` in `FlecsCharacterContactListener` and push standard `CollisionEvent::Begin` / `End` (`sensor = true`) into the unified `CollisionQueue`.
  - Result: gameplay systems query `entity.each<Overlapping>(...)` identically whether the entity is a dynamic crate, a kinematic projectile, a `CharacterRigidBody`, or a `CharacterVirtual`!
- **Deterministic Teardown & Streaming Suspend:**
  - When a sensor or overlapping entity is **destroyed**, immediately remove reciprocal `(Overlapping, *)` and `(ContactInfo, *)` pairs and emit `SensorExit` (if the survivor is still alive).
  - When a sensor or overlapping entity is **inactivated by terrain streaming** (Phase 4), support a configurable `SensorFreezePolicy` (`EmitExitOnFreeze` vs `SuspendSilently`) so freezing a chunk doesn't falsely re-trigger one-shot quest/trap sensors when the player walks back into range.

### Subphase 3.4: One-Shot Spatial Overlap Volumes (AoE / Melee / Explosion Queries)
- **`Component::PhysicsOverlapQuery` + `Component::PhysicsOverlapResult`:**
  - For transient AoE checks (explosions, cleave attacks, pickup magnets, spawn-clearance checks) where creating/destroying a Jolt body is wasteful.
  - Supports `Sphere`, `Box`, `Capsule` shapes at a world `Transform`, `layerMask`, `ignoreEntity`, and `includeSensors`.
  - Executed in `PostPhysics` via `PhysicsSystem::GetNarrowPhaseQuery().CollideShape(...)` (and broadphase AABB shortcut when box-aligned), populating `PhysicsOverlapResult::entities` (deduplicated `flecs::entity_t` list).

### Phase 3 Test Example: `examples/main_physics_phase3_sensors.cpp` (`lu_physics_phase3_sensors`)
- **What it tests:**
  1. **Static sensor detecting Dynamic, Kinematic, and Character entities:** A glowing zone (`PhysicsSensor` with `Static` motion) changes color and logs `SensorEnter` / `SensorExit` + live `Overlapping` count as a dynamic crate rolls through, a kinematic platform sweeps through, and a `CharacterVirtual` walks in and out.
  2. **Filtered sensors:** Two overlapping zones — one filtering via `PhysicsLayerMask::of(L.Player)` / `Player` tag (ignores crates), one filtering via `PhysicsLayerMask::of(L.Loot)` / `Dynamic` (ignores player).
  3. **Fast-projectile single-frame trigger:** Press `F` to shoot a high-speed `LinearCast` spell through a thin sensor wall and verify `SensorEnter` + `SensorExit` both fire reliably without tunneling.
  4. **Moving kinematic sensor (aura):** A spherical sensor attached to a moving entity highlighting all nearby props while `(Overlapping, other)` is active.
  5. **One-shot AoE overlap query:** Press `Space` to trigger a `PhysicsOverlapQuery` sphere pulse at the cursor, applying an upward `PhysicsImpulse` to every returned entity in `PhysicsOverlapResult`.

---

## Phase 4: Heightfields & Edge/Corner-Safe Open-World Streaming

**Goal:** Build robust, seam-free Jolt heightfields with holes and per-cell materials, and implement mathematically airtight terrain streaming that inactivates/reactivates all non-static rigid bodies and sensors — including bodies and sensors resting on **2-chunk edges** and **4-chunk corners**.

### Subphase 4.1: Enhanced `TerrainChunk` Heightfield Creation, Seam Continuity, Holes & Materials
- **Strict Jolt Heightfield Constraints & Validation:**
  - Validate `sampleCount >= 2` and Jolt's `blockSize` alignment (`(sampleCount - 1)` divisible by `blockSize`, default `blockSize = 2`; e.g., `33`, `65`, `129`, `257`).
  - Expose `bitsPerSample` (default `8`, configurable up to `16` for high-precision cliffs) and `activeEdgeCosThresholdAngle` (default `cos(5°)` — prevents rolling spheres/crates/characters from snagging on internal triangle edges or chunk borders).
- **Seam Continuity Between Adjacent Chunks:**
  - Enforce the invariant that chunk `(cx, cz)`'s rightmost column `x = sampleCount - 1` equals chunk `(cx + 1, cz)`'s leftmost column `x = 0` (and likewise along `z`), with world spacing `chunkWorldSize = (sampleCount - 1) * cellSize`.
  - Provide a helper `TerrainChunk::validateSeamWith(neighbor)` for debug/test assertions.
- **Terrain Holes & Per-Cell Physics Materials:**
  - Support `JPH::HeightFieldShapeConstants::cNoCollisionValue` (`FLT_MAX`) in `TerrainChunk::heights` so caves, dungeon entrances, and wells can punch true collision holes in the terrain.
  - Support optional `std::vector<uint8_t> materialIndices` + `JPH::PhysicsMaterialList` (e.g., `Grass`, `Mud`, `Ice`, `Rock` with distinct friction/restitution and surface IDs readable by audio/footstep/character systems).
- **Navigation Compatibility:**
  - Keep `TerrainChunk::heights`, `origin`, `sampleCount`, `cellSize`, `heightScale` layout compatible with `NavGeometryExtractor::appendTerrainChunk` in `src/navigation/NavGeometry.cpp`.

### Subphase 4.2: Streaming Focus, Hysteresis & Budgeted Chunk Lifecycle
- **World-Scoped `PhysicsStreamingConfig` & `TerrainIndex`:**
  - Store both in `PhysicsWorldContext` (no global singletons).
  - Support arbitrary grid origin offsets (`gridOriginXZ`) and multiple simultaneous `PhysicsFocus` entities (e.g., split-screen players, active cinematics, teleport destination pre-warming).
- **Hysteresis & Per-Frame Streaming Budget:**
  - Measure minimum XZ distance from each `TerrainChunk`'s `[origin.x, origin.x + worldSize] × [origin.z, origin.z + worldSize]` rectangle to all `PhysicsFocus` positions.
  - Activate when `dist <= activateRadius`; deactivate when `dist > deactivateRadius` (enforcing `deactivateRadius > activateRadius` hysteresis to prevent thrashing at the boundary).
  - Add `maxChunkActivationsPerFrame` and `maxChunkDeactivationsPerFrame` budgets (prioritizing closest chunks to activate and farthest chunks to deactivate) to prevent frame spikes when teleporting across a large world.
  - Batch all chunk `AddBody`/`RemoveBody` calls in `PrePhysics` and trigger a single deferred `OptimizeBroadPhase()` when any chunk changed state.

### Subphase 4.3: Edge- and Corner-Safe Freezing & Thawing of Non-Static Rigid Bodies and Sensors
This is the core algorithmic centerpiece of Phase 4. It solves all border, edge, corner, duplicate-registration, sensor, and spawn-order edge cases:

```text
          Chunk (0, 0) [ACTIVE]   │   Chunk (1, 0) [INACTIVE]
        ──────────────────────────┼──────────────────────────
                                  │
                     ┌────────────┼────┐  <-- Edge Body / Sensor (2 chunks)
                     │  FROZEN!   │    │      Must freeze when (1,0) deactivates;
                     └────────────┼────┘      only thaws when BOTH (0,0) & (1,0) active.
                                  │
                         ┌────────┼────────┐
        ─────────────────┼────────┼────────┼─────────────────
                         │  CORNER BODY    │  <-- Corner Body / Sensor (4 chunks)
                         └────────┼────────┘      Must freeze if ANY of the 4 chunks
                                  │               is inactive; only thaws when ALL 4
          Chunk (0, 1) [ACTIVE]   │   Chunk (1, 1) [ACTIVE]   chunks are active!
```

1. **Exact Classification of Streamable Entities:**
   - **Included (frozen when any supporting chunk deactivates):**
     - All `Dynamic` and `Kinematic` Rigid Bodies (`EMotionType != Static`).
     - All `PhysicsSensor` entities with `streamWithTerrain == true` — **including `Static` sensors** (loot zones, area triggers, portals, traps) so they are removed from Jolt alongside their terrain chunk!
     - All non-focus Characters (`CharacterRigidBody` and `CharacterVirtual` without `PhysicsFocus`).
   - **Excluded (never frozen by terrain streaming):**
     - Entities with `PhysicsFocus` or `PhysicsAlwaysActive` (e.g., player, global sky/world triggers).
     - Static solid geometry (`TerrainChunk` itself, static walls/buildings unless explicitly tagged `StreamWithTerrain`).

2. **Exact XZ Chunk Footprint Calculation (No `eps` Blind Spots):**
   - Given a body's world-space `JPH::AABox` (obtained via `BodyInterface::GetTransformedShape(id).GetWorldSpaceBounds()`, which works both inside and outside the Jolt world):
     ```cpp
     struct ChunkFootprint { int32_t x0, z0, x1, z1; };
     ```
   - Compute overlapped chunk indices using exact half-open chunk intervals `[origin + c * cs, origin + (c + 1) * cs)` with a **seam margin** `seamPadding` (e.g., `0.05f` meters) applied *outward* on the body AABB when freezing/checking coverage:
     - `x0 = floor((minX - seamPadding - gridOrigin.x) / cs)`
     - `x1 = floor((maxX + seamPadding - gridOrigin.x) / cs)`
     - `z0 = floor((minZ - seamPadding - gridOrigin.z) / cs)`
     - `z1 = floor((maxZ + seamPadding - gridOrigin.z) / cs)`
   - **Why outward `seamPadding` instead of inward `eps`?**
     - Current code shrinks the chunk query AABB by `eps`, which can *miss* a small body sitting right on the seam line `x = origin.x + s`.
     - Outward `seamPadding` guarantees that any body resting on or touching a chunk edge (2 chunks) or corner (4 chunks) is conservatively owned by **all** adjacent chunks sharing that seam — it can never tip or roll across an unloaded border!

3. **Bucketed, Deduplicated `FrozenChunkRegistry` (O(K) Thaw, Zero Duplicates):**
   - Replace `std::vector<flecs::entity_t>` with:
     - `std::unordered_map<flecs::entity_t, ChunkFootprint> frozenEntities` (guarantees every frozen entity is stored **at most once**, even if 2 or 4 overlapping chunks deactivate in the exact same frame!).
     - `std::unordered_map<int64_t, std::vector<flecs::entity_t>> chunkBuckets` mapping `TerrainIndex::key(cx, cz)` → list of frozen entities whose `ChunkFootprint` covers `(cx, cz)`.
   - **Deactivation Flow (in `PrePhysics` `.immediate()` pass):**
     1. Collect all chunks transitioning `PhysicsActive → PhysicsInactive` this frame.
     2. For each deactivating chunk `C`, run `BroadPhaseQuery::CollideAABox` with `[C.origin.x - seamPadding, C.origin.x + s + seamPadding]` (and `y` spanning `[minH - freezeBelow, maxH + freezeAbove]`).
     3. Deduplicate hit entities across all deactivating chunks in a frame-local set.
     4. For each streamable entity `E` not already in `frozenEntities`:
        - Compute `E`'s full `ChunkFootprint` (`[x0..x1, z0..z1]`) — automatically capturing all 1, 2, 4, or N chunks it spans.
        - Insert `(E, footprint)` into `frozenEntities` and register `E` in `chunkBuckets[key(x, z)]` for every `(x, z)` in `footprint`.
        - Batch-remove `E`'s Jolt body (`RemoveBodies`), reconcile contacts/overlaps per `SensorFreezePolicy`, and transition `PhysicsActive → PhysicsInactive` + add `Component::PhysicsFrozenByTerrain` (distinguishing streaming-frozen bodies from user-manually-deactivated bodies!).
     5. Finally, batch-remove the deactivating `TerrainChunk` bodies themselves.
   - **Activation Flow (in `PrePhysics` `.immediate()` pass):**
     1. First, batch-add all newly activating `TerrainChunk` bodies into Jolt and mark them `PhysicsActive` (and run `OptimizeBroadPhase()` if needed) so the ground is guaranteed solid *before* any body thaws!
     2. Collect candidate frozen entities ONLY from `chunkBuckets[key(C.coord)]` for the chunks that activated this frame (O(K) instead of scanning every frozen entity in the world).
     3. Deduplicate candidates. For each candidate `E`:
        - Verify `E` is alive, still has `PhysicsFrozenByTerrain`, and is not manually `PhysicsInactive`.
        - Re-check every `(x, z)` in `E`'s stored `ChunkFootprint`:
          - Look up chunk `(x, z)` in `TerrainIndex`.
          - Apply `WorldBoundaryPolicy` when `(x, z)` is outside the registered world grid:
            - `RequireAllChunks` (default for infinite/streaming worlds): missing chunk = cannot thaw.
            - `IgnoreOutsideWorldBounds` (for finite bounded maps): cells outside the world's registered chunk grid do not block thawing as long as at least one overlapped chunk exists and is active.
          - If **every** required chunk in `footprint` is `PhysicsActive`:
            - Remove `E` from `frozenEntities` and all its `chunkBuckets`.
            - Batch-add `E`'s Jolt body back (`AddBodiesPrepare/Finalize`, preserving position, rotation, linear & angular velocity — zero momentum loss!).
            - Remove `PhysicsFrozenByTerrain`, transition `PhysicsInactive → PhysicsActive`.

4. **Spawn-on-Inactive-Chunk Guard:**
   - When `PhysicsBuildBodies` creates a new non-static rigid body or streamable sensor, it computes its `ChunkFootprint`.
   - If the terrain grid has chunks overlapping that footprint and **any** of them is `PhysicsInactive`, the body is created in Jolt (`CreateBody`) WITHOUT calling `AddBody`, registered immediately in `FrozenChunkRegistry`, and tagged `PhysicsInactive` + `PhysicsFrozenByTerrain`. It will seamlessly thaw and fall/activate the instant the player approaches!

5. **Handling Entities Moving While Frozen (e.g., Scripted Teleport):**
   - If gameplay teleports a `PhysicsFrozenByTerrain` entity via `PhysicsTeleport`, update its Jolt transform, recompute its `ChunkFootprint`, re-bucket it in `FrozenChunkRegistry`, and thaw it immediately if the destination chunks are all active.

### Subphase 4.4: Runtime Heightfield Deformation & Streaming Debug Visualization
- **Runtime Heightfield Editing:**
  - Add `Component::TerrainChunkDirtyRegion` (`minSampleX`, `minSampleZ`, `countX`, `countZ`) that updates Jolt in-place via `JPH::HeightFieldShape::SetHeights(...)`, wakes sleeping bodies in the modified AABB, and keeps `TerrainChunk::heights` synchronized.
- **`PhysicsDebugModule` Terrain & Streaming Overlays:**
  - Optional wireframe heightfield mesh (or downsampled stride grid) for active chunks (green) and inactive chunks (dim gray).
  - Draw chunk boundary boxes, `activateRadius` / `deactivateRadius` circles around `PhysicsFocus`, and color-code `PhysicsFrozenByTerrain` bodies/sensors in cyan so edge/corner freezing is immediately visible.

### Phase 4 Test Example: `examples/main_physics_phase4_heightfields.cpp` (`lu_physics_phase4_heightfields`)
- **What it tests:**
  1. **4×4 Seamless Multi-Chunk Rolling Terrain:** 16 `TerrainChunk`s (`65×65` samples, shared seam heights, a carved terrain hole in one chunk, and ice vs. mud material patches).
  2. **Explicit Edge & Corner Test Fixtures:**
     - **Interior bodies & sensors:** Crates, rolling spheres, and a static loot sensor placed in the center of chunk `(1, 1)`.
     - **2-Chunk Edge bodies & sensors:** A long crate, a rolling sphere, and a trigger sensor placed straddling the exact seam between `(1, 1)` and `(2, 1)`.
     - **4-Chunk Corner bodies & sensors:** A large box and a spherical sensor centered directly on the 4-way corner `(1, 1) / (2, 1) / (1, 2) / (2, 2)`.
     - **Spawn-on-inactive-chunk test:** Press `N` to spawn a crate above a currently inactive distant chunk and verify it starts frozen (cyan) rather than falling into the void, then thaws cleanly when you walk over.
  3. **Interactive Verification:** Move the `PhysicsFocus` camera/player across chunk borders (with `activateRadius` / `deactivateRadius` drawn on screen) and watch HUD counters + cyan/green debug colors prove that:
     - Edge bodies freeze the instant *either* of their 2 chunks deactivates and only thaw when *both* are active.
     - Corner bodies freeze the instant *any* of their 4 chunks deactivates and only thaw when *all 4* are active.
     - Rolling spheres resume with their exact pre-freeze velocity upon thaw and never snag on chunk seams.
  4. **Runtime deformation:** Press `C` to carve a crater under the cursor and watch nearby sleeping crates wake up and tumble into the crater.

---

## Phase 5: Rigid Body Character (`JPH::Character`) & Virtual Character (`JPH::CharacterVirtual`)

**Goal:** Provide a unified ECS character locomotion contract backed by both of Jolt's character controllers — **Rigid Body Character** (`JPH::Character`) and upgraded **Virtual Character** (`JPH::CharacterVirtual`) — so games can choose the optimal controller per entity type (e.g., `CharacterVirtual` for the player, `CharacterRigidBody` for physics-interactive NPCs/enemies).

### Subphase 5.1: Shared Character ECS Contract (`CharacterInput`, `CharacterTuning`, `CharacterState`)
- **Decouple Input, Tuning, and Output State from the Jolt Backend:**
  - `Component::CharacterInput` (written by player controller, AI, or `NavAgentModule` in `OnUpdate`/`NavUpdate`):
    - `moveDirection` (world XZ), `wantsRun`, `wantsJump`, `wantsCrouch`, `yaw`, `teleportTarget` / `hasTeleport`, `pendingImpulse` (knockback/launch).
  - `Component::CharacterTuning` (live-tunable movement parameters):
    - `maxWalkSpeed`, `maxRunSpeed`, `crouchSpeed`, `acceleration`, `deceleration`, `jumpSpeed`, `coyoteTime`, `jumpBufferTime`, `airControl`, `turnSpeed`, `faceMoveDirection`, `maxSlopeDegrees`.
  - `Component::CharacterState` (read-only feedback written in `PostPhysics` for `AnimationStateMachine`, `CharacterCamera`, `NavAgentModule`, and gameplay):
    - `velocity`, `moveSpeed`, `isRunning`, `isCrouching`, `groundState` (`OnGround`, `OnSteepGround`, `NotSupported`, `InAir`), `onGround`, `groundNormal`, `groundVelocity`, `groundEntity`, `groundMaterialId`, `yaw`.
  - `Component::CharacterStance` (standing vs crouching `radius` / `halfHeight`, feet-at-origin convention preserved).
- **Zero-friction portability:** Swapping an entity from `CharacterVirtualDesc` to `CharacterRigidBodyDesc` requires **zero changes** to input controllers, animations, cameras, or `NavAgentModule`!

### Subphase 5.2: Rigid Body Character (`JPH::Character` / `Component::CharacterRigidBody`)
- **When to use:** Enemies, physics-driven NPCs, ragdoll-ready actors, or player controllers that require true two-way momentum exchange, cheap broadphase participation, native solver pushing, and automatic sensor/raycast detection.
- **Implementation:**
  - `Component::CharacterRigidBodyDesc`: `standingRadius`, `standingHalfHeight`, `crouchingHalfHeight`, `mass`, `friction`, `gravityFactor`, `maxSlopeDegrees`, `maxSeparationDistance` (for `PostSimulation`), `layer`.
  - `Component::CharacterRigidBody` (runtime handle owning `JPH::Ref<JPH::Character>` + `BodyID` registered in `BodyEntityTable` so `Touching`, `Overlapping`, and raycasts work automatically).
  - **Lifecycle (Flecs 4.1 dirty-tag safe):**
    - Created in `PrePhysics` via `JPH::CharacterSettings` with a `RotatedTranslatedShape` lifting the capsule so `Transform.position` stays at the feet.
    - Supports `PhysicsActive` / `PhysicsInactive` / `PhysicsFrozenByTerrain` (`AddToPhysicsSystem` / `RemoveFromPhysicsSystem`) so NPCs freeze and thaw seamlessly with Phase 4 heightfield streaming!
    - Destroyed cleanly via `on_remove` hook.
  - **Fixed-Timestep Simulation:**
    - In `PrePhysics` / each substep: read `GetGroundState()`, compute desired horizontal velocity with acceleration/deceleration/airControl, inherit `GetGroundVelocity()` on moving platforms, apply `wantsJump` (with coyote time + jump buffer) and `pendingImpulse` (knockback), and write velocity via `Character::SetLinearVelocity(...)`.
    - In `PostPhysics` (after `PhysicsSystem::Update`): call **`character->PostSimulation(maxSeparationDistance)`** (mandatory Jolt step to refresh ground contacts), then populate `CharacterState` and interpolated `Transform`.
  - **Stance Switching:**
    - On crouch/stand toggle, call `character->SetShape(newShape, maxPenetrationDepth)` — if standing up is blocked by a low ceiling, stay crouched (`isCrouching = true`) until headroom clears.

### Subphase 5.3: Upgraded Virtual Character (`JPH::CharacterVirtual` / `Component::CharacterVirtual`)
- **When to use:** Crisp, jitter-free player controllers, stair-stepping, slope clamping, floor sticking, and deterministic movement over complex geometry & moving platforms.
- **Key Upgrades over current `CharacterCapsule.hpp`:**
  1. **Fixed-Timestep Substeps + Render Interpolation:**
     - Run `CharacterVirtual::ExtendedUpdate(fixedTimeStep, ...)` inside the fixed-timestep loop alongside `PhysicsSystem::Update` (never with raw variable `it.delta_time()`), and interpolate `PhysicsPose` → `Transform` in `PostPhysics`.
  2. **Inner Rigid Body (`mInnerBodyShape` + `mInnerBodyLayer`):**
     - Optionally enable Jolt's built-in `CharacterVirtualSettings::mInnerBodyShape` (default `true`).
     - Register the inner `BodyID` in `BodyEntityTable` mapped to the character entity!
     - **Huge win:** Removes the O(N) manual `characterCapsules.each(...)` loop from `PhysicsRayCasts` in `PhysicsModule.hpp` — `CharacterVirtual` now participates natively in Jolt raycasts, shape casts, overlap queries, and static/kinematic sensors!
  3. **Character-vs-Character Collision (`CharacterVsCharacterCollisionSimple`):**
     - Maintain a world-scoped `JPH::CharacterVsCharacterCollisionSimple` inside `PhysicsWorldContext` and attach it to every `CharacterVirtual` via `SetCharacterVsCharacterCollision(...)`, so multiple `CharacterVirtual` entities cleanly collide and push past each other instead of overlapping.
  4. **Full `CharacterContactListener` Integration:**
     - Implement `OnContactValidate` (one-way platforms, layer/tag rules), `OnContactAdded`, `OnContactPersisted`, `OnContactRemoved` (feeding unified `(Touching, other)` and `(Overlapping, other)` relations), `OnAdjustBodyVelocity` (conveyor belts / moving platforms), and `OnContactSolve` (configurable push strength against dynamic rigid bodies).
  5. **Stairs, Stick-to-Floor, Stance Switching & Streaming Freeze:**
     - Expose `stepUpHeight`, `stickToFloorDistance`, `predictiveContactDistance`, `maxCollisionIterations`.
     - Crouch/stand via `CharacterVirtual::SetShape(...)` with ceiling collision check.
     - Non-focus `CharacterVirtual` entities honor `PhysicsInactive` / `PhysicsFrozenByTerrain` (pausing `ExtendedUpdate` and removing their inner body from the world when their terrain chunk deactivates).
  6. **Backward Compatibility:**
     - Provide a lightweight compatibility alias/bridge for existing `CharacterCapsule` usages in `examples/` and `NavAgentModule.hpp` during migration.

### Subphase 5.4: Interoperability, `NavAgentModule` Bridge & Character Debug Visualization
- **`NavAgentModule` Integration:**
  - Allow `NavAgent` (`NavLocomotion::DriveCharacter`) to write `Component::CharacterInput` and read `Component::CharacterState`, seamlessly driving **both** `CharacterRigidBody` crowds and `CharacterVirtual` heroes.
- **Character Debug Overlays in `PhysicsDebugModule`:**
  - Distinct wireframe colors for `CharacterRigidBody` (amber/gold) vs `CharacterVirtual` (orange), dynamically resizing the wireframe capsule on crouch/stand transitions.
  - Draw ground contact point, ground normal vector, velocity vector, and ground-state badge (`OnGround` / `OnSteepGround` / `InAir`).
- **Quick Decision Matrix (for Game Designers):**

| Capability | `CharacterRigidBody` (`JPH::Character`) | `CharacterVirtual` (`JPH::CharacterVirtual`) |
| :--- | :--- | :--- |
| Solver integration & two-way knockback | Native (real Jolt rigid body) | Simulated via `CharacterContactListener` |
| Stair stepping & floor sticking | Basic (capsule rounding) | First-class (`WalkStairs` + `StickToFloor`) |
| Moving platform stability | Good (velocity inheritance) | Excellent (zero solver jitter) |
| Broadphase raycasts & sensors | Native | Native (via `mInnerBodyShape`) |
| Best suited for | NPCs, enemies, physics-heavy actors | Player controller, precision platforming |

### Phase 5 Test Example: `examples/main_physics_phase5_characters.cpp` (`lu_physics_phase5_characters`)
- **What it tests:**
  1. **Side-by-Side Control Switching:** Press `Tab` to switch live WASD + Space + Ctrl (crouch) control between a **Rigid Body Character** (`JPH::Character`) and a **Virtual Character** (`JPH::CharacterVirtual`) sharing the exact same `CharacterInput` controller system and `CharacterCamera`.
  2. **Obstacle & Locomotion Course:**
     - **Staircase & steep ramp** (demonstrating `CharacterVirtual` crisp stair-stepping + stick-to-floor vs `CharacterRigidBody` slope limits).
     - **Low tunnel** (testing crouch/stand `SetShape` and blocked stand-up detection under the ceiling).
     - **Moving kinematic platform** (verifying both characters ride smoothly without sliding off).
     - **Dynamic crate stack & knockback pad** (testing pushing dynamic boxes and receiving an explosion `pendingImpulse`).
     - **Sensor trigger gates & raycast targeting** (verifying both characters trigger `(Overlapping, sensor)` and are hit cleanly by mouse `PhysicsRay`).
     - **Character-vs-Character collision** (walking one character directly into the other, plus 2 NPC characters patrolling into each other, verifying solid separation).

---

## Summary of Implementation Phases & Test Examples

| Phase | Focus Area | Subphases | Runnable Test Example (`examples/`) |
| :--- | :--- | :--- | :--- |
| **Phase 1** | Core Jolt ↔ Flecs 4.1 ECS Integration | `1.1` World Context, Generic Hit Layers & `BodyEntityTable` · `1.2` Deferred-Safe Lifecycle & Batching · `1.3` Fixed-Step & Interpolation · `1.4` Event Pipeline & Spatial Queries | `main_physics_phase1_core.cpp` (`lu_physics_phase1_core`) |
| **Phase 2** | Rigid Body & Shape Architecture | `2.1` Shapes & `PhysicsShapeCache` · `2.2` Dynamics, CCD, Commands & Live Mutation · `2.3` Kinematics & Sleep State · `2.4` Constraints & Debug Wireframes | `main_physics_phase2_rigidbody.cpp` (`lu_physics_phase2_rigidbody`) |
| **Phase 3** | Dedicated Sensor & Trigger System | `3.1` `PhysicsSensor` & Kinematic Detection · `3.2` Filtering & Enter/Exit/Overlapping · `3.3` Character & Freeze Reconciliation · `3.4` One-Shot Overlap Queries | `main_physics_phase3_sensors.cpp` (`lu_physics_phase3_sensors`) |
| **Phase 4** | Heightfields & Edge/Corner-Safe Streaming | `4.1` Heightfields, Seams, Holes & Materials · `4.2` Hysteresis & Budgeted Streaming · `4.3` Edge/Corner Freeze & Thaw Algorithm · `4.4` Deformation & Debug Overlays | `main_physics_phase4_heightfields.cpp` (`lu_physics_phase4_heightfields`) |
| **Phase 5** | Rigid Body & Virtual Characters | `5.1` Shared Character ECS Contract · `5.2` `JPH::Character` Rigid Body Character · `5.3` Upgraded `JPH::CharacterVirtual` · `5.4` `NavAgent` Bridge & Debug Overlays | `main_physics_phase5_characters.cpp` (`lu_physics_phase5_characters`) |
