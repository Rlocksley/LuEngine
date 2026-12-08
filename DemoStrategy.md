# LuEngine Strategy Game Demo — Architecture & Implementation Strategy (`DemoStrategy.md`)

This document is the design and implementation roadmap for **"Crown & Bastion"**, a playable Real-Time Strategy & City-Builder demo built natively on **LuEngine** (Vulkan + Flecs 4.1 ECS + Jolt Physics + Skinned Animation + 2-Pass Analytical SDF UI).

It synthesizes and elevates four existing LuEngine prototypes into one cohesive game:
- **Unit Command & Skinned Crowd Locomotion** (`examples/main14.cpp`) — Jolt `CharacterCapsule`, `AnimationStateMachine` graphs, raycast picking, multi-unit selection, formation move orders, and OIT ground markers.
- **Modular City Building & Physics Destruction** (`examples/main17.cpp`) — Multi-part primitive-shape blueprints (`Cube`, `Sphere`, `GableRoof`, `Pyramid`, `Cylinder`, `Cone`), ghost placement with `R`+Scroll rotation, 90° OBB side-snapping, Jolt overlap validation, vibrant selection highlighting, and dynamic-debris collapse on destruction.
- **Interactive Spatial Graphs & Topology** (`examples/main28.0.cpp`) — Pan/zoom `UICanvas`, analytical SDF `UIGraphEdge` curves, `UIGraphTopology` shortest-path/prerequisite queries, and zoom-LOD labels.
- **AAA Grand Strategy HUD & Command Suite** (`examples/main28.2.cpp`) — `ImperialGold` theme, top telemetry bar with 3-level nested lockable tooltips, slide-out `UIDrawer`s, era-banded `UITechTree`, virtualized `UITable` Empire Ledger, drag-and-drop Policy Cards, `UISplitPane` Codex, and `UIToastStack` strategy alert badges.

---

## 1. Game Vision & Core Loop

**Genre:** Real-Time Strategy + City-Builder with Grand Strategy Progression (inspired by *Age of Empires*, *Manor Lords*, and *Civilization* UI craft).

**Core Gameplay Loop:**
1. **Expand Your Settlement:** Place modular buildings (Town Hall, Cottage, Lumber Camp, Quarry, Barracks, Watchtower, Roads) onto the map using ghost previews and snapping. Villagers walk to foundations and construct them.
2. **Drive the Economy:** Assign Villagers to gather **Wood**, **Stone**, **Gold**, and **Food** from world resource nodes and return yields to drop-off structures, feeding the live Top Telemetry Bar and Empire Ledger.
3. **Research & Customize:** Invest **Science** in the era-banded `UITechTree` (3 Ages: *Settlement*, *Citadel*, *Dominion*) with gameplay-triggered **Eurekas**, and slot drag-and-drop **Royal Policy Cards** to specialize your economy or army.
4. **Command Your Army:** Train **Villagers**, **Footmen**, **Marksmen**, and a **Royal Commander**. Select squads via click, `Ctrl`-click, or drag-box marquee; issue formation move, attack-move, gather, and guard orders.
5. **Siege & Shatter:** Defend against and conquer a rival **Enemy AI Kingdom**. When buildings drop to 0 HP, they **collapse into tumbling Jolt dynamic physics debris** (`main17.cpp`). Destroy the Enemy Keep (or complete a Dominion Tech/Wonder objective) to win.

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
| **Villager** | `Adventurer.gltf` | `0.55` | Warm linen/tan + cerulean tunic trim (`roughness 0.75`) | Ash-grey + muted maroon trim (`roughness 0.78`) | `Idle`, `Walk`, `Run`, `Interact` (gather/build), `HitRecieve`, `Death` | Resource harvesting, building construction, repair |
| **Footman** | `Adventurer.gltf` | `0.62` | Polished steel + royal blue surcoat (`metallic 0.45`, `roughness 0.35`) | Dark iron + crimson surcoat (`metallic 0.50`, `roughness 0.38`) | `Idle_Sword`, `Run`, `Sword_Slash`, `HitRecieve`, `Death` | Frontline melee infantry, high HP/armor, counters Marksmen |
| **Marksman** | `Adventurer.gltf` | `0.58` | Forest-teal cloak + brass trim (`roughness 0.55`) | Burnt-amber + charcoal cloak (`roughness 0.55`) | `Idle_Gun`, `Idle_Gun_Pointing`, `Run_Shoot`, `Gun_Shoot`, `HitRecieve`, `Death` | Ranged DPS, fires visible tracer projectiles, fragile in melee |
| **Commander** | `King.gltf` | `0.72` | Sapphire cape + gilded crown/armor (`metallic 0.65`, subtle gold `emission`) | Obsidian cape + glowing crimson crown (`metallic 0.65`, subtle red `emission`) | `Idle_Sword`, `Run`, `Sword_Slash`, `Wave` (Rally Aura), `HitRecieve_2`, `Death` | Hero unit (1 per faction), boosts nearby ally damage & speed |

---

## 3. Architecture & Mandatory Engine Rules

### Proposed Module Layout (`src/demo_strategy/` or `examples/strategy/`)
Keep simulation decoupled from rendering and UI via clean Flecs 4.1 modules:
- `StrategyCoreModule` — Game clock, simulation speed (`0x / 0.5x / 1x / 2x`), faction definitions, game state (`Menu`, `Playing`, `Paused`, `Victory`, `Defeat`).
- `StrategyCameraModule` — RTS tactical camera (WASD/edge pan, scroll zoom, RMB/MMB orbit, bounds clamping) + mouse raycast entity.
- `UnitModule` — Archetype prefabs, `UnitStats`, `UnitOrder`, `SquadSelection`, drag-marquee selection, formation slots, Jolt `CharacterCapsule` locomotion, and `AnimationStateMachine` drivers.
- `BuildingModule` — Primitive-shape `Blueprint` registry, ghost placement/snapping/OBB checks, construction sites, production queues, and Jolt debris collapse.
- `EconomyModule` — Resource nodes, Villager gather/build/repair FSM, faction stockpiles, per-minute yield tracking, population cap.
- `CombatModule` — Melee/ranged attack timers, aggro scanning, projectile entities, Watchtower targeting, damage/death/collapse pipeline, Commander aura.
- `ProgressionModule` — Tech tree state, Eureka event observers, Royal Policy Card multipliers.
- `StrategyUIModule` — All `UIModule` HUD, drawers, windows, tooltips, and live data bindings.
- `EnemyAIModule` — Autonomous rival kingdom director (economy, build order, defense, escalating raid waves).

### Non-Negotiable Flecs 4.1 & LuEngine Safety Rules
1. **UI vs. 3D Input Gating:** Every 3D mouse/keyboard system (`Select`, `Command`, `BuildGhost`, `Camera`) must check `UIInputContext` (`pointerCapturedByUI`, `keyboardCapturedByUI`) before consuming input so UI clicks never issue accidental ground orders.
2. **Deferred-Safe ECS Access:** Never read-after-write on newly created entities inside observers or deferred `.each()` systems; always guard external lookups with `try_get<T>()` / `is_alive()`.
3. **Zero-Rebuild UI Updates:** Mutate cached leaf handles (`UILabel`, `UIGauge`, `UIButton`, `UITable::dataVersion++`) rather than rebuilding widget subtrees per frame.
4. **Incremental Verification:** Every phase below ends with a concrete, runnable verification checklist before moving to the next phase.

---

## 4. Implementation Roadmap (8 Phases)

### Phase 1: Tactical World, RTS Camera & Input Gating Foundation
**Goal:** Establish the playable 3D battlefield, responsive RTS camera controls, cursor raycasting, and clean separation between 3D world input and 2D UI input.

- **Key Deliverables:**
  - Create the strategy entry point (`examples/strategy_demo.cpp` or `main29.cpp`) registering solid PBR mesh pipe, OIT transparent mesh pipe, skeleton PBR pipe, all LuEngine primitive shapes (`Cube`, `Sphere`, `GableRoof`, `Pyramid`, `Cylinder`, `Cone`), `useDefaultUI(..., ImperialGold())`, and both `Adventurer.gltf` & `King.gltf`.
  - Build a `160 × 160` battlefield floor with perimeter cliff/rock borders, central contested valley/chokepoints, and warm directional sunlight + ambient fill.
  - Upgrade `FlyingCamera` into an **RTS Tactical Camera**:
    - `WASD` / Arrow keys + optional screen-edge pan aligned to camera ground-forward/right.
    - Mouse wheel zoom along pitch curve (closer = shallower angle, farther = top-down tactical view), disabled when `R` is held for building rotation or when hovering UI.
    - Right-mouse or Middle-mouse drag to orbit yaw; camera clamped to map bounds.
  - Persistent `CursorAim` entity (`PhysicsRay` + `PhysicsRayCast` + `PhysicsRayHit`) updated in `PreUpdate`, plus a world-space ground-plane intersection fallback when cursor rays miss colliders.
  - Minimal debug HUD bar verifying `UIInputContext::pointerCapturedByUI` and `keyboardCapturedByUI` properly block 3D camera/raycast actions.
- **Verification Milestone:** Smoothly pan, zoom, and orbit across the battlefield; cursor ray accurately reports world coordinates; hovering or clicking a test UI panel completely blocks 3D world interaction.

---

### Phase 2: Unit Archetypes, Material Variants & Squad Selection/Command
**Goal:** Bring `Adventurer.gltf` and `King.gltf` to life as 4 distinct unit classes across 2 factions, with responsive RTS selection and formation movement.

- **Key Deliverables:**
  - **Archetype & Faction Prefab Factory:** Instantiate cloned skeleton prefabs from `Skeleton::Adventurer` and `Skeleton::King`, iterating child mesh entities to apply per-archetype/faction `Component::Material` overrides and `MeshTransform` scales (per Section 2).
  - **Shared Animation State Machine Graph:** Upgrade `main14.cpp`'s 2-clip graph into a multi-state `AnimationGraphBuilder` graph (`Locomotion` 1D blend `Idle`/`Run`, plus triggered/state clips `Interact`, `Sword_Slash`, `Gun_Shoot`, `Wave`, `HitRecieve`, `Death`).
  - **Selection Suite:**
    - Left-click single unit; `Ctrl`+Left-click toggle/add; Double-click selects all visible player units of the same archetype.
    - **2D Drag-Box Marquee:** Dragging Left-mouse on the viewport draws a translucent 2D SDF selection rectangle and projects unit world positions through the camera view-projection matrix to select all enclosed friendly units.
    - Control groups (`Ctrl+1..5` assign, `1..5` recall, double-tap centers camera).
  - **Formation Movement & Visual Feedback:**
    - Right-click ground to issue `MoveOrder` with clean grid/staggered formation offsets (avoiding `main14.cpp`'s sprawling offset drift when units are far apart).
    - OIT ground selection rings under selected units + animated pulsing destination beacon.
    - Lightweight local separation / obstacle-avoidance steering layered onto `CharacterCapsule` so squads flow cleanly around buildings without jamming.
- **Verification Milestone:** Spawn mixed squads of Player and Enemy Villagers, Footmen, Marksmen, and Commanders; visually distinguish every class and faction at a glance; box-select a squad, assign to group `1`, and march them in tidy formation around static blocks.

---

### Phase 3: Modular City Building, Construction Sites & Physics Destruction
**Goal:** Evolve `main17.cpp`'s city-builder into a full RTS construction system with functional building blueprints, construction progress, and physics-driven collapse.

- **Key Deliverables:**
  - **7 Strategy Building Blueprints** (built from LuEngine primitives with faction-colored roofs/banners):
    1. **Town Hall / Keep** (HQ, resource drop-off, trains Villagers & Commander, high HP)
    2. **Cottage** (+6 Population cap, passive small Gold tax)
    3. **Lumber Camp** (Wood drop-off, +15% nearby Wood gather speed)
    4. **Stone Quarry / Mine** (Stone & Gold drop-off)
    5. **Barracks** (Trains Footmen & Marksmen, rally point flag)
    6. **Watchtower** (Defensive structure that fires projectiles at enemies in range)
    7. **Cobblestone Road** (Connects districts, gives +15% unit movement speed on road tiles)
  - **Placement & Snapping:** Reuse `main17.cpp`'s OIT ghost preview, `R`+Scroll 90°/free rotation, side-snapping to adjacent buildings/roads, and dual OBB + Jolt `CollideShape` overlap rejection (turning ghost red when blocked or unaffordable).
  - **Construction Site Lifecycle:**
    - Placing a building deducts resources and spawns a **Foundation / Scaffolding Site** (`ConstructionSite` component, `progress 0.0 -> 1.0`, translucent/scaled-up visual rising from the ground).
    - When `progress >= 1.0`, swaps cleanly into the full opaque `PlacedBuilding` with active functionality and Jolt static collider.
  - **Physics Demolition & Collapse:**
    - Pressing `X` (or "Demolish" UI button) or reducing a building's `HP <= 0` triggers `main17.cpp`'s `collapsePlacedObjectIntoPhysicsShapes()`, bursting every primitive part into `BodyKind::Dynamic` tumbling debris that cleans up after 2.5–3.5s.
- **Verification Milestone:** Enter build mode, rotate and snap a Town Hall, Cottages, Road, and Barracks; watch construction progress complete; demolish a building and watch it shatter into tumbling Jolt physics debris.

---

### Phase 4: Resource Nodes, Economy Simulation & Worker AI
**Goal:** Close the core economic loop so gathering, spending, upkeep, and unit training all run on real simulation data.

- **Key Deliverables:**
  - **World Resource Nodes:** Procedural primitive clusters placed across the map:
    - **Timber Groves** (clustered `Cylinder` trunks + layered `Cone` canopies — shrinks/depletes as harvested).
    - **Stone Outcrops** (faceted grey `Cube`/`Pyramid` boulders).
    - **Gold Veins** (metallic gold-flecked `Pyramid`/`Cube` rocks with subtle warm sheen).
    - **Berry Groves / Farmland** (low bushes/plots providing Food).
  - **Villager Autonomous FSM (`WorkerComponent`):**
    - Right-clicking a resource node sends selected Villagers into: `MoveToNode` → `Gather` (plays `Interact` clip, fills carry bag) → `ReturnToDropoff` (nearest Town Hall / Camp) → `Deposit` (adds to faction stockpile) → loop back to node (or auto-seek nearest matching node when depleted).
    - Right-clicking an unfinished `ConstructionSite` or damaged building sends Villagers to `Build` / `Repair` (plays `Interact` clip, increments construction progress or HP).
  - **Faction Economy & Production Queues:**
    - `FactionEconomy` per faction: `wood`, `stone`, `gold`, `food`, `science`, `popUsed`, `popCap`, plus rolling per-minute income/upkeep rates.
    - `ProductionQueue` component on Town Hall & Barracks: queue up to 5 units, spend resources on enqueue, tick build timer, spawn unit at building's exit point, and automatically march it to the building's **Rally Point**.
- **Verification Milestone:** Start with a Town Hall and 4 Villagers; order them to chop timber, mine gold, and construct a Barracks; verify resources increment on drop-off, then queue and train Footmen from the finished Barracks.

---

### Phase 5: Tactical HUD, Build/Train Drawers & Selection Inspector
**Goal:** Connect LuEngine's `UIModule` (`main28.2.cpp` patterns) to the live 3D simulation so every game action can be performed cleanly through the HUD.

- **Key Deliverables:**
  - **Top Empire Telemetry Bar (`UIAnchorPreset::StretchTop`):**
    - Live resource pills (`WOOD`, `STONE`, `GOLD`, `FOOD`, `SCI`, `POP`) using `ImperialGold` styling.
    - **Nested Lockable Tooltips** (`UITooltip::lockAfterSeconds`) showing exact income breakdown (Villagers, Cottages, Policy bonuses, Unit upkeep).
    - Game clock, speed controls (`||`, `1x`, `2x`), Age badge, and quick-toggle buttons (`Tech Tree`, `Empire`, `Build`, `Lenses`).
  - **Bottom-Left Selection Inspector (`UIPanel`):**
    - Single unit selected: portrait badge, archetype name, HP `UIGauge`, attack/armor stats, current order status, and context action buttons (`Stop`, `Hold`, `Attack-Move`, or Commander `Rally Aura` with `UIRadialGauge` cooldown).
    - Multiple units selected: compact `UIScrollMatrix` squad grid with per-unit mini HP bars (click to focus, `Shift`-click to remove).
    - Building selected: HP bar, active `ProductionQueue` list with progress `UIGauge`, Train Unit buttons with cost tooltips, Rally Point button, and Demolish button.
  - **Left/Right Slide-Out `UIDrawer`s:**
    - **Build Palette Drawer:** Categorized building cards (Civic, Economy, Military, Defense) showing costs & effects; clicking activates the Phase 3 ghost placement mode.
    - **Tactical Lenses Drawer:** Toggle map overlays (Resource Highlights, Faction Territory, Combat Ranges, Physics Debug).
  - **Bottom-Right Tactical Minimap / Alert Stack:**
    - Lightweight 2D SDF radar panel displaying terrain bounds, buildings, resource nodes, and player/enemy unit dots; clicking pans the 3D camera.
    - `UIToastStack` (`UIToastStyle::StrategyBadge`) for live events ("Barracks Complete", "Under Attack!", "Tech Ready", "Node Depleted") that focus the camera or open the relevant window on click.
- **Verification Milestone:** Play the entire build-gather-train loop strictly via HUD buttons and hotkeys with zero console logs needed; tooltips lock cleanly and update live as workers deposit resources.

---

### Phase 6: Real-Time Combat, Projectiles, Watchtowers & World Health Bars
**Goal:** Implement satisfying melee, ranged, and siege combat with animation-synced hits, Commander abilities, and dramatic building destruction.

- **Key Deliverables:**
  - **Combat Core (`CombatStats`, `AttackOrder`, `AggroSystem`):**
    - `Attack` / `Attack-Move` (`A` + click) orders plus automatic aggro acquisition for idle military units within sight radius.
    - **Melee Combat (`Footman`, `Commander`):** Close to melee range, face target, trigger `Sword_Slash` animation, apply damage at impact keyframe timing, trigger victim `HitRecieve` + brief red material flash.
    - **Ranged Combat (`Marksman`, `Watchtower`):** Fire fast, visible primitive projectiles (glowing bolts/arrows using `Cylinder`/`Sphere` on OIT or emissive material) when `Gun_Shoot` triggers; projectile impacts apply damage and despawn cleanly.
    - **Counter Triangle & Armor:** Footmen resist ranged slightly and excel vs. buildings/Marksmen; Marksmen kite Footmen and snipe Villagers; Watchtowers shred unarmored raiders.
  - **Commander Active Ability (`King.gltf`):**
    - **Royal Rally (`Q` or HUD button):** Plays `Wave` animation, emits an expanding transparent gold ground ring, granting nearby friendly units `+25%` damage and `+20%` move speed for 8 seconds (tracked on HUD via `UIRadialGauge`).
  - **Death, Siege & Floating World HP Bars:**
    - Units at `0 HP` disable `CharacterCapsule` collision, play `Death` animation, linger briefly, and destruct cleanly.
    - Buildings at `0 HP` trigger Phase 3's Jolt dynamic-debris collapse!
    - Screen-projected 2D mini health bars (pooled `Transform2D` + `Mesh2D` quads) rendered above damaged units and buildings.
- **Verification Milestone:** Pit a Player squad (Footmen + Marksmen + Blue King) against an Enemy outpost (Watchtower + Garrison + Red King); verify projectiles, animations, Rally Aura, unit deaths, and Watchtower physics collapse.

---

### Phase 7: Tech Tree, Policy Cards & Empire Command Suite
**Goal:** Wire `main28.0.cpp` and `main28.2.cpp`'s flagship grand-strategy systems directly into live gameplay mechanics.

- **Key Deliverables:**
  - **Era-Banded `UITechTree` Window (3 Ages, 10–12 Technologies):**
    - *Settlement Age:* **Forestry** (+25% Wood gather), **Masonry** (+30% Building HP, unlocks Watchtower), **Bronze Arms** (+20% Footman damage).
    - *Citadel Age:* **Blackpowder / Fletching** (unlocks Marksman / +20% Range), **Stone Roads** (+25% Road speed), **Guild Charter** (+30% Cottage Gold), **Heavy Plate** (+25% Infantry HP).
    - *Dominion Age:* **Royal Guard** (Commander Aura +50% radius & heals allies), **Siege Engineering** (+60% damage vs. buildings), **Imperial Wonder** (unlocks Wonder Victory path).
    - **Live Gameplay Eurekas:** Flecs observers listen for real milestones (e.g., *"Construct 2 Cottages"*, *"Train 4 Footmen"*, *"Destroy 1 Enemy Building"*) to grant instant `+40%` tech boost + Strategy Badge toast!
  - **Empire Command `UIWindow` (`UITabContainer`):**
    - **Tab 1 — Live Empire Ledger (`UITable`):** Sortable, filterable table populated directly from live ECS units and buildings (Name, Category, HP, Status/Order, Yield/Upkeep); clicking a row focuses the 3D camera on that entity.
    - **Tab 2 — Royal Policy Board (`UIDraggable` / `UIDropZone`):** 3 Policy Slots (`Military`, `Economy`, `Wildcard`) + Policy Deck (e.g., *Forced March*, *Taxation*, *Conscription*, *Timber Guild*, *Fortified Bastion*). Slotting a card immediately recalculates `FactionModifiers` across the live game!
    - **Tab 3 — Field Codex (`UISplitPane` + `UITreeView`):** In-game encyclopedia documenting every unit archetype, building, resource, and tech with nested lockable keyword tooltips.
  - **Optional Constellation View (`UICanvas` + `UIGraphEdge`):** Allow viewing the Commander's Veterancy / Royal Doctrine perks on a pan/zoom `UICanvas` node graph (`main28.0.cpp` style).
- **Verification Milestone:** Trigger a Eureka by building 2 Cottages, complete a tech in `UITechTree` to unlock Watchtowers/Marksmen, slot a Policy Card and observe live stat/income changes in the Top Bar, and click a unit in the Empire Ledger to jump the camera directly to it.

---

### Phase 8: Enemy AI Kingdom, Skirmish Loop, Victory/Defeat & Polish
**Goal:** Turn the sandbox into a complete, replayable strategy match with an intelligent opponent, full game-flow UI, and visual/performance polish.

- **Key Deliverables:**
  - **Enemy AI Director (`EnemyAIModule`):**
    - Starts on the opposite corner of the map with a Crimson Keep, starting Villagers, and a Rival Crimson `King.gltf`.
    - **Economy Manager:** Keeps Villagers harvesting Wood/Stone/Gold and builds Cottages when near population cap.
    - **Build & Tech Planner:** Constructs a Barracks and defensive Watchtowers around its Keep perimeter.
    - **Tactical Commander:** Defends its base when attacked; assembles mixed Footman/Marksman squads and launches escalating raid waves toward Player outposts (with early warning toast alerts when raiders enter Player vision).
  - **Match Flow & UI Modals:**
    - **Skirmish Setup / Title Overlay:** Choose difficulty (*Calm*, *Standard*, *Aggressive*), starting resources, and UI Theme (`ImperialGold`, `ArcaneObsidian`, `GrimIron`, `TacticalSlate`).
    - **Victory / Defeat Conditions & Summary Modal:**
      - *Conquest Victory:* Destroy the Enemy Keep (triggers dramatic Keep collapse!).
      - *Dominion Victory:* Research *Imperial Wonder* and complete the Wonder structure.
      - *Defeat:* Player Town Hall is destroyed.
      - Summary panel displays match time, units trained/lost, buildings constructed/razed, and resources gathered, with one-click **Play Again**.
  - **Polish & Performance Pass:**
    - Verify zero entity/handle leaks on match restart (`world` cleanup of units, buildings, debris, projectiles, and UI state).
    - Tune Jolt capsule/static collider counts and animation multi-threading (`App::threads(...)`) to hold smooth 60+ FPS with 80–120 active skinned units and 30+ modular buildings.
- **Verification Milestone:** Complete a full end-to-end skirmish match from opening settlement to defeating the Enemy AI Kingdom (or losing your Town Hall), then click **Play Again** for a clean reset with stable frame times.

---

## 5. Recommended Phase Execution Order & Checkpoints

| Phase | Core Focus | Primary Reference Prototype | Playable Outcome |
| :---: | :--- | :--- | :--- |
| **1** | World, RTS Camera, Input Gating | `main14.cpp` + `main28.2.cpp` | Navigable 3D map with UI-safe mouse picking |
| **2** | Unit Variants (`Adventurer`/`King`) & Squads | `main14.cpp` | Box-selectable, material-coded squads marching in formation |
| **3** | Modular Buildings & Debris Collapse | `main17.cpp` | Snap-placeable construction sites & physics demolition |
| **4** | Resource Nodes, Economy & Worker AI | `main14.cpp` + `main17.cpp` | Self-sustaining gather → build → train economy |
| **5** | Tactical HUD, Drawers & Minimap | `main28.2.cpp` | Full AAA strategy HUD wired to live simulation |
| **6** | Combat, Projectiles & Siege | `main14.cpp` + `main17.cpp` | Melee/ranged battles, Commander aura, destructive sieges |
| **7** | Tech Tree, Policy Cards & Empire Suite | `main28.0.cpp` + `main28.2.cpp` | Working Ages, Eurekas, Policy slots & live Empire Ledger |
| **8** | Enemy AI, Match Flow & Polish | All prototypes | Complete, replayable skirmish game with win/loss loop |
