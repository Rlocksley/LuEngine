# LuEngine Strategy Game Demo — Architecture & Implementation Strategy (`DemoStrategy.md`)

This document is the design and implementation roadmap for **"Crown & Bastion"**, a playable Real-Time Strategy & City-Builder demo built natively on **LuEngine** (Vulkan + Flecs 4.1 ECS + Jolt Physics + Recast/Detour Navigation + Game AI + Skinned Animation + 2-Pass Analytical SDF UI).

It synthesizes and elevates five LuEngine subsystems & prototypes into one cohesive game:
- **Unit Command & Skinned Crowd Locomotion** (`examples/main14.cpp`) — Jolt `CharacterCapsule`, `AnimationStateMachine` graphs, raycast picking, multi-unit selection, formation move orders, and OIT ground markers.
- **Modular City Building & Physics Destruction** (`examples/main17.cpp`) — Multi-part primitive-shape blueprints (`Cube`, `Sphere`, `GableRoof`, `Pyramid`, `Cylinder`, `Cone`), ghost placement with `R`+Scroll rotation, 90° OBB side-snapping, Jolt overlap validation, vibrant selection highlighting, and dynamic-debris collapse on destruction.
- **Recast/Detour Pathfinding & Dynamic Obstacles** (`src/navigation/`, `examples/main_nav_dynamic.cpp`, `examples/main_nav_crowd.cpp`) — Tiled `DetourTileCache` `NavMesh`, `NavSurface`, runtime `NavObstacle` carving/uncarving when buildings are placed or demolished, `DetourCrowd` local avoidance (`NavAgent` + `NavTarget` driving `CharacterCapsule`), `NavArea::Road` cost weights, `NavQuery`, and `NavDebugModule`.
- **Game AI Stack** (`src/ai/`, `examples/main_nav_ai_demo.cpp`) — `AIModule` (`AISense` → `AIDecide` → `AIAct`), `AIPerceivable`, `AIVisionSensor` (vision cones + Jolt narrow-phase LOS), `AIHearingSensor` + `AINoiseEvent`, `AIGraphBuilder` Hybrid HFSM + Utility AI, `AIBlackboard`, `AISquad` + `AI::emitSquadAlert`, tactical `NavQuery` helpers, and `AIDebugModule`.
- **AAA Grand Strategy HUD & Command Suite** (`examples/main28.0.cpp`, `examples/main28.2.cpp`) — `ImperialGold` theme, top telemetry bar with 3-level nested lockable tooltips, slide-out `UIDrawer`s, era-banded `UITechTree`, spatial `UICanvas` + `UIGraphEdge`, virtualized `UITable` Empire Ledger, drag-and-drop Policy Cards, `UISplitPane` Codex, and `UIToastStack` strategy alert badges.

---

## 1. Game Vision & Core Loop

**Genre:** Real-Time Strategy + City-Builder with Grand Strategy Progression (inspired by *Age of Empires*, *Manor Lords*, and *Civilization* UI craft).

**Core Gameplay Loop:**
1. **Expand Your Settlement:** Place modular buildings (Town Hall, Cottage, Lumber Camp, Quarry, Barracks, Watchtower, Roads) onto the map using ghost previews and snapping. Placed buildings dynamically carve the tiled `NavMesh` via `NavObstacle`; Villagers pathfind around terrain/buildings to construct them.
2. **Drive the Economy:** Assign Villagers (driven by an `AIGraphBuilder` Worker HFSM + `NavTarget`) to gather **Wood**, **Stone**, **Gold**, and **Food** from world resource nodes and return yields to drop-off structures, feeding the live Top Telemetry Bar and Empire Ledger.
3. **Research & Customize:** Invest **Science** in the era-banded `UITechTree` (3 Ages: *Settlement*, *Citadel*, *Dominion*) with gameplay-triggered **Eurekas**, and slot drag-and-drop **Royal Policy Cards** to specialize your economy or army.
4. **Command Your Army:** Train **Villagers**, **Footmen**, **Marksmen**, and a **Royal Commander**. Select squads via click, `Ctrl`-click, or drag-box marquee; issue formation move, attack-move, gather, and guard orders executed over `DetourCrowd` + `CharacterCapsule`.
5. **Siege & Shatter:** Battle a rival **Enemy AI Kingdom** powered by `AIModule` perception, squad alerts, and Hybrid HFSM + Utility AI. When buildings drop to 0 HP, they **collapse into tumbling Jolt dynamic physics debris** (`main17.cpp`) and automatically **uncarve** the `NavMesh` so armies can march straight through the breach. Destroy the Enemy Keep (or complete a Dominion Wonder objective) to win.

---

## 2. Character Substitutes (`Adventurer.gltf` & `King.gltf`)

Until bespoke character meshes are added, all units are built from the two existing rigged models:
- `asset\adventurer\Adventurer.gltf`
- `asset\king\King.gltf`

Both models share the **exact same 24 baked animation clips**:
`Idle`, `Idle_Neutral`, `Idle_Sword`, `Idle_Gun`, `Idle_Gun_Pointing`, `Idle_Gun_Shoot`, `Walk`, `Run`, `Run_Back`, `Run_Left`, `Run_Right`, `Run_Shoot`, `Sword_Slash`, `Gun_Shoot`, `Interact`, `Wave`, `Punch_Left`, `Punch_Right`, `Kick_Left`, `Kick_Right`, `Roll`, `HitRecieve`, `HitRecieve_2`, `Death`.

### Distinguishing Units & Factions Without New Meshes
Because `shader/skeleton_pbr.frag` evaluates per-instance `Component::Material` (`albedo`, `ambient`, `emission`, `roughness`, `metallic`), each unit archetype + faction gets a dedicated **cloned skeleton prefab** with customized material overrides, distinct `MeshTransform` scale, and a color-coded ground ring:

| Unit Archetype | Base Model | Scale | Player Material Palette (Royal Blue/Gold) | Enemy Material Palette (Crimson/Obsidian) | Primary Animation Clips | Battlefield Role |
| :--- | :--- | :---: | :--- | :--- | :--- | :--- |
| **Villager** | `Adventurer.gltf` | `0.55` | Warm linen/tan + cerulean tunic trim (`roughness 0.76`) | Ash-grey + muted maroon trim (`roughness 0.76`) | `Idle`, `Walk`, `Run`, `Interact` (gather/build), `HitRecieve`, `Death` | Resource harvesting, building construction, repair |
| **Footman** | `Adventurer.gltf` | `0.63` | Polished steel + royal blue surcoat (`metallic 0.45`, `roughness 0.36`) | Dark iron + crimson surcoat (`metallic 0.45`, `roughness 0.36`) | `Idle_Sword`, `Run`, `Sword_Slash`, `HitRecieve`, `Death` | Frontline melee infantry, high HP/armor, counters Marksmen |
| **Marksman** | `Adventurer.gltf` | `0.58` | Forest-teal cloak + brass trim (`roughness 0.52`) | Burnt-amber + charcoal cloak (`roughness 0.52`) | `Idle_Gun`, `Idle_Gun_Pointing`, `Run_Shoot`, `Gun_Shoot`, `HitRecieve`, `Death` | Ranged DPS, fires visible tracer projectiles, fragile in melee |
| **Commander** | `King.gltf` | `0.74` | Sapphire cape + gilded crown/armor (`metallic 0.62`, subtle gold `emission`) | Obsidian cape + glowing crimson crown (`metallic 0.62`, subtle red `emission`) | `Idle_Sword`, `Run`, `Sword_Slash`, `Wave` (Rally Aura), `HitRecieve_2`, `Death` | Hero unit (1 per faction), boosts nearby ally damage & speed |

---

## 3. Architecture & Mandatory Engine Rules

### Module Layout (`examples/strategy/`)
Keep simulation decoupled from rendering and UI via clean Flecs 4.1 modules:
- `StrategyCore.hpp` (`StrategyCoreModule`) — Game clock, simulation speed (`0x / 1x / 2x`), faction definitions, game state (`Playing`, `Paused`, `Victory`, `Defeat`).
- `StrategyBattlefield.hpp` (`StrategyBattlefieldModule`) — `160 × 160` arena, terrain rock colliders, base plazas, and tiled `NavMesh` (`NavSurface` + `NavMemberOf`).
- `StrategyCamera.hpp` (`StrategyCameraModule`) — RTS tactical camera (`WASD`/Arrows pan, scroll zoom, `MMB`/`Q,E` orbit, bounds clamping) + cursor raycast & `worldToScreen`.
- `StrategyUnits.hpp` (`StrategyUnitModule`) — Archetype prefabs, `StrategyUnit`, `SquadSelectionState`, drag-marquee, control groups, formation slots, `NavAgent` + `NavTarget` (`DetourCrowd` → `CharacterCapsule`), `AIPerceivable`, and `AnimationStateMachine` drivers.
- `StrategyBuildings.hpp` (`StrategyBuildingModule`) — Primitive-shape `BuildingBlueprint` registry, ghost placement/snapping/OBB checks, `NavObstacle` dynamic carving, construction sites, production queues, and Jolt debris collapse.
- `StrategyEconomy.hpp` (`StrategyEconomyModule`) — Resource nodes (carving small `NavObstacle` cylinders), Villager `AIGraphBuilder` Gather/Build/Repair HFSM, faction stockpiles, per-minute yield tracking, population cap.
- `StrategyCombat.hpp` (`StrategyCombatModule`) — `AIVisionSensor` + `AIHearingSensor` + `AISquad` aggro/alerting, melee/ranged attack timers, projectiles, Watchtower targeting, `AINoiseEvent` combat pulses, damage/death/collapse pipeline, Commander `Wave` aura, and world health bars.
- `StrategyProgression.hpp` (`StrategyProgressionModule`) — `UITechTree` state, live Eureka observers, Royal Policy Card multipliers.
- `StrategyHud.hpp` (`StrategyHudModule`) — Full `UIModule` HUD, drawers, windows, minimap, tooltips, and `NavDebugModule` / `AIDebugModule` lens toggles.
- `StrategyEnemyAI.hpp` (`StrategyEnemyAIModule`) — Autonomous rival kingdom director + `AIGraphBuilder` Hybrid HFSM/Utility combat brains (`Patrol` / `Defend` / `Assault` / `Flee`) with `NavQuery` tactical retreat & squad rally alerts.

### Non-Negotiable Flecs 4.1 & LuEngine Safety Rules
1. **UI vs. 3D Input Gating:** Every 3D mouse/keyboard system (`Select`, `Command`, `BuildGhost`, `Camera`) must check `UIInputContext` (`pointerOverUI`, `pointerCapturedByUI`, `keyboardCapturedByUI`) before consuming input.
2. **Deferred-Safe ECS Access:** Never read-after-write on newly created entities inside observers or deferred `.each()` systems; always guard external lookups with `try_get<T>()` / `is_alive()`.
3. **ECS Phase Ordering:** Respect LuEngine's built-in phase pipeline: `PreUpdate` → `NavUpdate` → `PrePhysics` → `Physics` → `PostPhysics` → `NavPostUpdate` → `OnUpdate` → `AISense` → `AIDecide` → `AIAct` → `OnValidate` → `EcsWorldTransform3D`.
4. **Zero-Rebuild UI Updates:** Mutate cached leaf handles (`UILabel`, `UIGauge`, `UIButton`, `UITable::dataVersion++`) rather than rebuilding widget subtrees per frame.
5. **Incremental Verification:** Every phase ends with a clean CMake build (`lu_strategy_demo`) and runtime smoke test before advancing.

---

## 4. Implementation Roadmap (9 Phases)

### Phase 1: Tactical World, RTS Camera & Input Gating Foundation `[DONE]`
- `160 × 160` sunlit battlefield, SW Player & NE Enemy base plazas/pylons/territory rings, central valley chokepoint rocks, perimeter ridges.
- Smoothed `RtsCamera` (`WASD`/Arrows pan, scroll zoom with pitch curve, `MMB`/`Q,E` orbit, `Space`/`Home` recenter, bounds clamping), Jolt `PhysicsRayCast` cursor picking with `y = 0` fallback, and `UIInputContext` gating verified via `UITextInput` test box.

### Phase 2: Unit Archetypes, Material Variants & Squad Selection/Command `[DONE]`
- Cloned `Adventurer.gltf` & `King.gltf` into 8 material-variant prefabs (**Villager**, **Footman**, **Marksman**, **Commander** × **Player** / **Enemy**) with shared multi-state `AnimationStateMachine` graphs (`Locomotion`, `Interact`, `SwordSlash`, `GunShoot`, `Wave`, `Hit`, `Death`).
- Click, `Ctrl`-click, Double-click same-type, 2D drag-box marquee (`RtsCamera::worldToScreen`), control groups (`Ctrl+1..5`), `H` hold/stop, and oriented grid formation movement.

### Phase 3: Modular City Building, Construction Sites & Physics Destruction `[DONE]`
- 7 primitive-shape blueprints (**Town Hall**, **Cottage**, **Lumber Camp**, **Quarry**, **Barracks**, **Watchtower**, **Road**) with OIT ghost preview (`VK_CULL_MODE_BACK_BIT`), `R` / `R`+Scroll rotation, 90° OBB side-snapping, Jolt `CollideShape` overlap rejection, rising construction sites, selection highlight, and `X`-triggered dynamic Jolt debris collapse.

---

### Phase 4: Recast/Detour Pathfinding, Dynamic Building Carving & AI Perception Base
**Goal:** Replace manual straight-line movement & O(N²) separation with LuEngine's real `NavMeshModule` + `NavAgentModule` (`DetourTileCache` + `DetourCrowd`) and attach `AIModule` perception primitives so every unit navigates intelligently around terrain and dynamically constructed/destroyed buildings.

- **Key Deliverables:**
  - **Tiled Battlefield `NavMesh` (`StrategyBattlefield.hpp`):**
    - Import `Lu::Module::AIModule` (which brings in `NavMeshModule` + `NavAgentModule`).
    - Create `"BattlefieldNavMesh"` with `NavMesh{.agentRadius = 0.40f, .agentHeight = 1.85f, .cellSize = 0.35f, .cellHeight = 0.20f, .tileSize = 32, .maxAgents = 256}`.
    - Tag the grass floor, valley rocks, perimeter cliffs, and base pylons with `NavSurface{.area = NavArea::Walkable}` + `NavMemberOf(navMesh)` so Recast bakes real walkable space around all static obstacles.
  - **Dynamic Building Carving (`StrategyBuildings.hpp`):**
    - Attach `NavObstacle{.shape = NavObstacleShape::Box, .halfExtents = bp.boundingHalfExtents, .active = true}` + `NavMemberOf(navMesh)` to every non-road `PlacedBuilding`.
    - When a building is placed, `DetourTileCache` carves it immediately; when a building collapses into physics debris (`collapseBuildingIntoDebris`), destructing the entity automatically uncarves the tile so squads can march through the ruins!
    - For `BuildingType::Road`, keep it non-blocking (no `NavObstacle`) and optionally mark road speed bonus.
  - **`DetourCrowd` Unit Locomotion (`StrategyUnits.hpp`):**
    - Attach `NavAgent{.radius = spec.capsuleRadius, .height = 1.8f, .maxSpeed = spec.moveSpeed, .separationWeight = 2.0f, .avoidanceQuality = 2, .locomotion = NavLocomotion::DriveCharacterCapsule}` + `NavMemberOf(navMesh)` + `NavQueryFilter` to every spawned unit.
    - Replace manual `UnitMoveOrder` straight-line steering with `NavTarget::toPoint(...)` (and `NavMoving` / `NavArrived` tags), while keeping `AnimationStateMachine` speed blending, pause/simSpeed scaling, and oriented grid formation slots.
  - **Perception & Debug Hooks:**
    - Attach `AIPerceivable{.faction = static_cast<uint32_t>(faction), .targetOffset = {0.f, 1.0f, 0.f}}` to every unit and `PlacedBuilding`.
    - Add a Top-Bar `"Nav Debug (F8)"` toggle (or `NavDebugModule` integration) to visualize the live baked NavMesh, dynamic building cutouts, and unit paths on demand!
- **Verification Milestone:** Box-select a squad and right-click across the central valley rocks; units smoothly pathfind around rocks and buildings in formation using `DetourCrowd`. Place a wall of Cottages/Barracks across their path and watch them dynamically reroute; press `X` to demolish a building and watch them march through the newly opened gap.

---

### Phase 5: Resource Nodes, Economy Simulation & Worker AI (`AIGraphBuilder` HFSM)
**Goal:** Close the core economic loop with world resource nodes, faction stockpiles, unit training queues, and Villagers driven by LuEngine's `AIGraphBuilder` HFSM + `NavTarget`.

- **Key Deliverables:**
  - **World Resource Nodes (`StrategyEconomy.hpp`):**
    - Spawn **Timber Groves** (wood, clustered pine `Cylinder`+`Cone` trees that shrink as harvested), **Stone Outcrops** (stone, grey `Pyramid`/`Cube` boulders), **Gold Veins** (gold, metallic gold-flecked rocks), and **Berry Groves** (food, low bushes) symmetrically near both bases and in the contested center.
    - Each node carries `ResourceNode{type, remaining, maxAmount}` + a small static Jolt collider + `NavObstacle{Cylinder}` (auto-uncarved when depleted!).
  - **Villager Autonomous Worker AI (`AIGraphBuilder("Strategy::WorkerAI")`):**
    - States: `Idle` → `MoveToNode` (`NavTarget::toPoint`) → `Gather` (plays `Interact` anim, fills carry bag) → `ReturnToDropoff` (pathfinds to nearest friendly Town Hall / Lumber Camp / Quarry) → `Deposit` (adds to `FactionEconomy`, loops back to node or auto-seeks nearest matching node when depleted).
    - Also supports `MoveToBuild` → `Construct` / `Repair`: right-clicking an unfinished `ConstructionSite` or damaged friendly building sends selected Villagers to walk up, play `Interact`, and advance `buildProgress` (switching `autoBuildPreview = false` so Villagers genuinely construct your city!).
  - **Faction Economy & Building Production Queues:**
    - `FactionEconomy` per faction (`wood`, `stone`, `gold`, `food`, `science`, `popUsed`, `popCap`, plus rolling per-minute rates and passive Cottage Gold + Town Hall Science).
    - Building placement checks & deducts resource costs (ghost turns red if unaffordable).
    - `ProductionQueue` component on **Town Hall** (trains Villager & Commander) and **Barracks** (trains Footman & Marksman): queues up to 5 units, deducts cost, ticks build progress, spawns unit at building's exit, and sends it via `NavTarget::toPoint` to the building's **Rally Point**.
- **Verification Milestone:** Order Villagers to harvest Wood/Stone/Gold and construct a Barracks; verify stockpiles increment on drop-off, costs deduct on build/train, and newly trained Footmen march out of the Barracks to its rally point.

---

### Phase 6: Tactical HUD, Build/Train Drawers, Minimap & Lenses
**Goal:** Replace the temporary Phase 1 debug HUD with the full `ImperialGold` AAA strategy HUD (`main28.2.cpp` patterns) wired live to the simulation.

- **Key Deliverables:**
  - **Top Empire Telemetry Bar (`UIAnchorPreset::StretchTop`):**
    - Live resource pills (`WOOD`, `STONE`, `GOLD`, `FOOD`, `SCI`, `POP`) with **nested lockable `UITooltip`s** (`lockAfterSeconds`) showing exact income breakdowns (Gatherers, Cottages, Policy bonuses, Upkeep).
    - Game clock, speed buttons (`||`, `1x`, `2x`), Age readout, and quick-toggle buttons (`Tech Tree`, `Empire`, `Build`, `Lenses`).
  - **Bottom-Left Selection Inspector (`UIPanel`):**
    - *Single Unit:* archetype name, HP `UIGauge`, damage/range/status readout, and action buttons (`Stop (H)`, `Attack-Move (A)`, or Commander `Royal Rally (Q)` with `UIRadialGauge` cooldown).
    - *Multi-Unit Squad:* compact `UIScrollMatrix` squad grid with per-unit mini HP bars (click to focus, `Shift`-click to remove).
    - *Building Selected:* HP bar, active `ProductionQueue` list with progress `UIGauge`, Train Unit buttons (with cost tooltips), Set Rally Point, and Demolish (`X`).
  - **Slide-Out `UIDrawer`s:**
    - **Build Palette Drawer:** Categorized building cards (Civic, Economy, Military, Defense) showing live affordability & costs; clicking enters Build Mode.
    - **Tactical Lenses Drawer:** Toggle live overlays — `NavMesh Overlay` (`NavDebugModule`), `AI Vision/Tethers` (`AIDebugModule`), `Physics Debug`, and `Resource Highlights`.
  - **Bottom-Right Tactical Minimap & Alert Stack:**
    - 2D SDF tactical radar panel showing terrain bounds, resource nodes, buildings, and player/enemy unit dots; clicking pans `RtsCamera`.
    - `UIToastStack` (`UIToastStyle::StrategyBadge`) for live events ("Barracks Complete", "Under Attack!", "Node Depleted", "Tech Ready") that jump the camera or open windows on click.
- **Verification Milestone:** Play the full gather → build → train → rally loop strictly through the HUD, lock a resource tooltip, click the minimap to pan, and toggle `NavDebugModule` from the Lenses drawer.

---

### Phase 7: Real-Time Combat, AI Perception, Projectiles & Siege Destruction
**Goal:** Implement full melee, ranged, and siege combat powered by `AIModule` perception (`AIVisionSensor`, `AIHearingSensor`, `AINoiseEvent`, `AISquad`), animation-synced strikes, and dramatic building collapse.

- **Key Deliverables:**
  - **Perception-Driven Auto-Aggro & Squad Alerting:**
    - Military units carry `AIVisionSensor` (factionMask targeting the opposing faction, Jolt narrow-phase LOS occlusion behind rocks/buildings!) + `AIHearingSensor` + `AISquad`.
    - Attacking or demolishing emits `AI::emitNoise(...)` pulses; spotting an enemy triggers `AI::emitSquadAlert(...)` so nearby idle defenders automatically respond!
  - **Combat Orders & Attack Systems (`StrategyCombat.hpp`):**
    - Right-click an enemy unit/building to focus-attack, or `A` + Left-Click to **Attack-Move** (marching via `NavTarget` while engaging enemies detected along the way).
    - **Melee (`Footman`, `Commander`):** Close via `NavTarget::toEntity`, face target, trigger `SwordSlash`, apply damage at impact timing, trigger victim `Hit` clip + brief red flash.
    - **Ranged (`Marksman`, `Watchtower`):** Trigger `GunShoot` and fire visible emissive bolt projectiles (`Cylinder`/`Sphere`) that travel to target, deal damage on hit, and despawn cleanly.
  - **Commander Active Ability (`King.gltf`):**
    - **Royal Rally (`Q` or HUD button):** Plays `Wave` animation, emits an expanding gold OIT ring, granting nearby friendly units `+25%` damage and `+20%` move speed for 8 seconds (tracked via `UIRadialGauge`).
  - **Death, Siege Collapse & Floating World HP Bars:**
    - Units at `0 HP` disable `CharacterCapsule` & `NavAgent`, play `Death` animation, linger briefly, and destruct cleanly.
    - Buildings at `0 HP` trigger Phase 3's **Jolt dynamic debris collapse** and uncarve the `NavMesh`!
    - Screen-projected 2D mini health bars rendered cleanly above damaged units and buildings.
- **Verification Milestone:** Command a mixed Player squad (Footmen + Marksmen + Blue King) to assault the Enemy outpost; verify vision-cone aggro, projectiles, `SwordSlash`/`GunShoot`/`Hit`/`Death` clips, Commander `Wave` rally aura, and Watchtower collapsing into Jolt debris + uncarving the NavMesh.

---

### Phase 8: Tech Tree, Policy Cards & Empire Command Suite
**Goal:** Wire `main28.0.cpp` and `main28.2.cpp`'s flagship grand-strategy progression systems directly into live economy and combat multipliers.

- **Key Deliverables:**
  - **Era-Banded `UITechTree` Window (3 Ages, 10 Technologies):**
    - *Settlement Age:* **Forestry** (+25% Wood gather), **Masonry** (+30% Building HP, unlocks Watchtower), **Bronze Arms** (+20% Footman damage).
    - *Citadel Age:* **Fletching & Blackpowder** (+20% Marksman range & damage), **Stone Roads** (+25% Road speed), **Guild Charter** (+30% Cottage Gold), **Heavy Plate** (+25% Infantry HP).
    - *Dominion Age:* **Royal Guard** (Commander Aura +50% radius & heals allies), **Siege Engineering** (+60% damage vs. buildings), **Imperial Wonder** (unlocks Wonder Victory path).
    - **Live Gameplay Eurekas:** Flecs observers listen for real milestones (e.g., *"Construct 2 Cottages"*, *"Train 4 Footmen"*, *"Raze 1 Enemy Building"*) to grant instant `+40%` tech boost + `StrategyBadge` toast!
  - **Empire Command `UIWindow` (`UITabContainer`):**
    - **Tab 1 — Live Empire Ledger (`UITable`):** Sortable, filterable virtualized table of all live Player units and buildings (Name, Category, HP, Status/Order, Yield/Upkeep); clicking a row focuses `RtsCamera` on that entity.
    - **Tab 2 — Royal Policy Board (`UIDraggable` / `UIDropZone`):** 3 Policy Slots (`Military`, `Economy`, `Wildcard`) + Policy Deck (*Forced March*, *Taxation*, *Conscription*, *Timber Guild*, *Fortified Bastion*). Slotting a card immediately updates live `FactionModifiers`!
    - **Tab 3 — Field Codex (`UISplitPane` + `UITreeView`):** In-game encyclopedia documenting every unit, building, resource, and tech with nested lockable keyword tooltips.
- **Verification Milestone:** Trigger a Eureka by building 2 Cottages, finish a tech in `UITechTree`, slot a Policy Card and observe live stat/income changes in the Top Bar, and click a unit in the Empire Ledger to jump the camera directly to it.

---

### Phase 9: Enemy AI Kingdom (`AIGraphBuilder` + `AITactics`), Match Flow & Polish
**Goal:** Turn the sandbox into a complete, replayable 1v1 skirmish game against an autonomous Crimson Kingdom powered by LuEngine's `AIModule` & `NavMeshModule`.

- **Key Deliverables:**
  - **Enemy Unit Tactical Brains (`AIGraphBuilder("Strategy::EnemySoldierAI")`):**
    - Hybrid HFSM + Utility AI states: `GuardBase` → `Investigate` (reacts to `AINoiseEvent` / `squadAlerted`) → `Assault` (marches in `AISquad` waves toward Player outposts) → `Engage` (`Attack` / `Chase`) → `TacticalRetreat` (critically injured units or ranged skirmishers query `AI::requestRandomFleePoint` to fall back toward their Keep / King!).
  - **Enemy Kingdom Macro Director (`StrategyEnemyAI.hpp`):**
    - **Economy Manager:** Keeps Enemy Villagers harvesting Wood/Stone/Gold and constructs Cottages when near population cap.
    - **Base Planner:** Places Barracks and defensive Watchtowers around `kEnemyBasePos` using real `NavObstacle`-carving buildings.
    - **Wave Coordinator:** Trains mixed Footman/Marksman squads, rallies them to the Crimson `King.gltf`, and launches escalating assault waves (emitting a Player `"Enemy Raid Spotted!"` toast when raiders enter Player vision).
  - **Match Flow & UI Modals:**
    - **Skirmish Setup / Pause Overlay:** Choose difficulty (*Calm*, *Standard*, *Aggressive*) and live UI Theme (`ImperialGold`, `ArcaneObsidian`, `GrimIron`, `TacticalSlate`).
    - **Victory / Defeat Conditions & Summary Modal:**
      - *Conquest Victory:* Destroy the Enemy Town Hall (dramatic Keep physics collapse!).
      - *Dominion Victory:* Research *Imperial Wonder* and complete the Wonder.
      - *Defeat:* Player Town Hall is destroyed.
      - Displays match time, units trained/lost, buildings built/razed, and resources gathered, with one-click **Play Again** (cleanly resetting entities, `NavMesh` obstacles, and UI state).
  - **Polish & Performance Pass:**
    - Enable multi-threaded ECS animation evaluation (`App::threads(...)`), verify zero entity/handle leaks on match restart, and confirm smooth 60+ FPS during large skirmishes with `DetourCrowd` + `AIModule` active.
- **Verification Milestone:** Play a complete end-to-end 1v1 skirmish from opening settlement to destroying the Enemy Keep (or losing your Town Hall), then click **Play Again** for a clean match restart.

---

## 5. Phase Execution Tracker & Checkpoints

| Phase | Core Focus | Key Engine Modules | Status |
| :---: | :--- | :--- | :---: |
| **1** | World, RTS Camera, Input Gating | `PhysicsModule`, `UIModule` | **DONE** |
| **2** | Unit Variants (`Adventurer`/`King`) & Squads | `CharacterCapsuleModule`, `AnimationStateMachine` | **DONE** |
| **3** | Modular Buildings & Debris Collapse | `PhysicsModule`, `MeshPipe` (Solid + OIT) | **DONE** |
| **4** | NavMesh, Dynamic Carving & DetourCrowd | `NavMeshModule`, `NavAgentModule`, `NavDebugModule`, `AIModule` | Next |
| **5** | Resource Nodes, Economy & Worker HFSM | `AIGraphBuilder`, `NavTarget`, `NavObstacle` | Pending |
| **6** | Tactical HUD, Drawers, Minimap & Lenses | `UIDrawer`, `UIScrollMatrix`, `UIToastStack`, `UITooltip` | Pending |
| **7** | Combat, AI Perception, Projectiles & Siege | `AIVisionSensor`, `AIHearingSensor`, `AINoiseEvent`, `AISquad` | Pending |
| **8** | Tech Tree, Policy Cards & Empire Suite | `UITechTree`, `UITable`, `UIDragDrop`, `UISplitPane` | Pending |
| **9** | Enemy AI Kingdom, Match Flow & Polish | `AIGraphBuilder` (HFSM+Utility), `NavQuery`, `AIDebugModule` | Pending |
