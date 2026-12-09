# LuEngine

LuEngine is a C++ game engine built around two user-facing APIs:

**Game Logic API**\
You write your whole Game within flecs ECS.\
If you add/set/remove LuEngine Core Components, Observer are triggered, which talk to the Renderer.

**Shader API** \
register graphics pipelines for meshes (2D/3D), multimeshes (3D), skeletonmeshes (3D) and text (2D) 
plus compute pipelines for multimesh-instance transformations.


The renderer is Vulkan-based.

**Join the Community:** [LuEngine Discord Server](https://discord.gg/N2q5JxCYy)

## To a working Development-Environment in 10 Minutes (Window, Linux)
1.] clone the repo with `git clone https://github.com/Rlocksley/LuEngine` \
2.] install CMake and the Vulkan SDK (Vulkan 1.4)\
3.] install Visual Studio Code and install the Cpp and CMake Extensions\
4.] clone vcpkg inside the parent directory of the LuEngine repo directory and run\
`vcpkg install [glfw3,glm,flecs,joltphysics,assimp,freetype,recastnavigation]` \
5.] open the LuEngine repo in Visual Studio Code and right click `LuEngine/CMakeLists.txt` -> build\
6.] compile the shaders `LuEngine/shader/compile.bat`\
(you need to get glslc from the Vulkan SDK and paste it into the shader directory)\
7.] for your own project, create a directory in `examples` and\
copy/adjust the `examples/CMakeLists.txt` and `.vscode/launch.json` , `.vscode/tasks.json`

should work with every C++ compiler (maybe minimal adjustments)
<details>
<summary>1. Hello World</summary>

The minimal example creates one cube, gives it a GPU-synchronized transform, and rotates it from a Flecs system. `App::registerShape` uploads the cube geometry and `registerMeshPipe` registers the vertex/fragment-shader pipeline, which you reference from the MeshComponent.

Source: `examples/hello_world.cpp`.

```cpp
#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

struct HelloCubeTag {};

struct HelloWorldModule {
    explicit HelloWorldModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        world.entity("Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 0.0f, 5.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 0.0f, 5.0f), glm::vec3(0.0f)),
                .speed = 5.0f,
                .rotationSpeed = 0.005f,
                .fov = glm::radians(70.0f),
                .nearClip = 0.1f,
                .farClip = 100.0f
            })
            .add<Lu::Component::Transform>();

        world.system<Lu::Component::Transform>("RotateCube")
            .with<HelloCubeTag>()
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& transform) {
                const float angle = glm::radians(45.0f) * it.delta_time();
                transform.rotation = glm::angleAxis(angle, glm::vec3(0.0f, 1.0f, 0.0f))
                                   * transform.rotation;
            });

        const auto cube = world.entity("Cube")
            .add<HelloCubeTag>()
            .set<Lu::Component::Transform>({
                glm::vec3(0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)
            })
            .add<Lu::Component::TransformGpu>();

        world.entity("CubeMesh")
            .child_of(cube)
            .set(Lu::Component::Mesh{
                .mesh = world.lookup("Mesh::Cube"),
                .pipeline = world.lookup("MeshPipe::Basic")
            })
            .set(Lu::Component::Material{
                .albedo = glm::vec4(0.25f, 0.7f, 0.95f, 1.0f),
                .ambient = glm::vec4(0.12f, 0.12f, 0.12f, 1.0f)
            });
    }
};

int main() {
    Lu::App("LuEngine Hello World", false, 1280, 800)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::Basic",
            .capacity = 1,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_basic.frag.spv"
        })
        .registerShape(
            "Mesh::Cube",
            Lu::Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)})
        .importModule<HelloWorldModule>()
        .run();
}
```
</details>

<details>
<summary>2. MultiMesh</summary>

A `Component::MultiMesh` represents many copies of one registered geometry. It references:

- A geometry entity registered with `registerShape` or `registerMesh`.
- A compute pipeline registered with `registerMultiMeshComputePipe`.
- A multimesh graphics pipeline registered with `registerMultiMeshPipe`.
- A vector of per-instance `Component::MultiMeshInstance` values, each containing a transform and material.

The multimesh entity must be a child of a parent that has both `Transform` and `TransformGpu`. The parent transform places the whole group; each instance transform is local to that parent. The engine's `MultiMeshGpu` module submits component changes to the renderer.

```cpp
std::vector<Lu::Component::MultiMeshInstance> instances;
instances.reserve(1000);
for (uint32_t i = 0; i < 1000; ++i) {
    Lu::Component::MultiMeshInstance instance{};
    instance.transform = Lu::Component::Transform{
        glm::vec3(static_cast<float>(i % 25), static_cast<float>(i / 25), 0.0f),
        0.0f,
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(0.05f)
    };
    instance.material.albedo = glm::vec4(0.9f, 0.45f, 0.15f, 1.0f);
    instances.push_back(instance);
}

auto parent = world.entity("InstancesParent")
    .set<Lu::Component::Transform>({})
    .add<Lu::Component::TransformGpu>();

world.entity("Instances")
    .child_of(parent)
    .set(Lu::Component::MultiMesh{
        world.lookup("Mesh::Cube"),
        world.lookup("MultiMeshCompute::UpdateInstances"),
        world.lookup("MultiMeshPipe::Basic"),
        std::move(instances),
        glm::vec4(0.0f, 0.0f, 0.0f, 10.0f)
    });
```

Register the pipelines before the Flecs module creates the multimesh entities:

```cpp
.registerMultiMeshPipe(Lu::GraphicsPipelineConfig{
    .name = "MultiMeshPipe::Basic",
    .capacity = Lu::Core::MAX_INSTANCED_MESHES,
    .vertexShader = "shader/multi_mesh_basic.vert.spv",
    .fragmentShader = "shader/multi_mesh_basic.frag.spv"
})
.registerMultiMeshComputePipe(Lu::ComputePipelineConfig{
    .name = "MultiMeshCompute::UpdateInstances",
    .computeShader = "shader/multi_mesh_template.comp.spv"
})
```

The sample scene is `examples/main4.cpp`; it registers a cube and creates parented multimeshes using the Thomas-attractor compute shader.
</details>

<details>
<summary>3. Mesh Prefab Loading</summary>

`App::loadModel` imports a model with Assimp, registers its mesh geometry and textures, and creates a Flecs prefab named `Mesh::<name>` by default. Register the mesh pipeline before loading the model.

```cpp
Lu::App("Robot scene")
    .registerMeshPipe(Lu::GraphicsPipelineConfig{
        .name = "MeshPipe::Simple",
        .capacity = 128,
        .vertexShader = "shader/mesh_basic.vert.spv",
        .fragmentShader = "shader/mesh_pbr.frag.spv"
    })
    .loadModel("Robot", "asset/models/robot.gltf")
    .importModule<RobotScene>()
    .run();

auto robotPrefab = world.lookup("Mesh::Robot");
world.entity("RobotInstance")
    .is_a(robotPrefab)
    .set<Lu::Component::Transform>({
        glm::vec3(0.0f), 0.0f,
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(1.0f)
    });
```
</details>

<details>
<summary>4. Skeleton Mesh Prefab Loading</summary>

`App::loadSkeletonModel` imports a skinned model, registers its skeleton asset and baked animation clips, and creates a prefab named `Skeleton::<name>` by default. Register a skeleton pipeline before loading it. The prefab contains a skeleton parent and child meshes; instantiate it with `is_a` and give the instance a `Transform`.

```cpp
Lu::App("Character scene")
    .threads(4)
    .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
        .name = "SkeletonPipe::Simple",
        .capacity = 4096,
        .vertexShader = "shader/skeleton_basic.vert.spv",
        .fragmentShader = "shader/skeleton_pbr.frag.spv"
    })
    .loadSkeletonModel("Hero", "asset/models/hero.fbx")
    .importModule<CharacterScene>()
    .run();

auto heroPrefab = world.lookup("Skeleton::Hero");
world.entity("HeroInstance")
    .is_a(heroPrefab)
    .set<Lu::Component::Transform>({
        glm::vec3(0.0f), 0.0f,
        glm::vec3(0.0f, 1.0f, 0.0f),
        glm::vec3(1.0f)
    });
```

See the **Skeleton Animation** section for animation graphs, state machines, and character control.
</details>

<details>
<summary>5. Skeleton Animation</summary>

Skeleton meshes can be animated with baked clips and an `AnimationStateMachine`.\
See ```examples/main13.cpp```.

```cpp
Lu::App("Character")
    .threads(4)                                   // animation graphs are evaluated in parallel
    .registerSkeletonPipe({
        .name = "SkeletonPipe::Simple", 
        .capacity = 4096,
        .vertexShader = "shader/skeleton_basic.vert.spv", 
        .fragmentShader = "shader/skeleton_pbr.frag.spv"}
    )
    // skeleton asset + baked clips "Hero::<anim>" + prefab "Skeleton::Hero"
    .loadSkeletonModel("Hero", "asset/models/hero.fbx")   
    .importModule<MyGame>()
    .run();

    Lu::AnimationGraphBuilder("HeroGraph", kModel)
        .clip("Idle", "Idle")
        .clip("Walk", "Walk")
        .clip("Run",  "Run")
        .blend1D("Locomotion", "speed", {{"Idle", 0.0f}, {"Walk", 0.5f}, {"Run", 1.0f}})
        .clip("Wave", "Wave", /*looping*/ false)
        .layer("Interaction",/*top*/ "Wave", /*base*/ "Locomotion", "Hero::UpperBody",
                /*blendIn*/ 0.1f, /*blendOut*/ 0.15f, /*onFinish*/ "Locomotion")
        .start("Locomotion")
        .build();

    // ---- the hero: prefab (skeleton + meshes) + capsule + state machine ---------------------------
    world.entity("Hero")
        .is_a(world.lookup("Skeleton::Hero"))
        .add<Hero>()
        // body: position / yaw come from the CharacterCapsule (Jolt), scale stays 1 so the capsule sizes are meters
        .set<Transform>({glm::vec3(0.0f, 0.0f, 0.0f), 0.0f, glm::vec3(0, 1, 0), glm::vec3(1.0f)})
        // visuals: all SkeletonMeshes of the hero are transformed by Transform * MeshTransform.
        // Change it at runtime with:  hero.get_mut<MeshTransform>().position.y += 0.1f; hero.modified<MeshTransform>();
        .set<MeshTransform>(MeshTransform(glm::vec3(0.0f, kMeshHeight, 0.0f),
                                            glm::radians(kMeshFrontYawDegrees), glm::vec3(0, 1, 0),
                                            glm::vec3(kMeshScale)))
        .set<AnimationStateMachine>(AnimationStateMachine::create("HeroGraph"))
        .set<CharacterCapsule>({.radius = 0.35f, .halfHeight = 0.55f})
        .add<Lu::Component::PhysicsFocus>();

```
</details>


<details>
<summary>Transform hierarchies (Transform / WorldTransform)</summary>

`Transform` (and `Transform2D`) is what you set. If the entity has an ancestor with a `Transform` it is **local** to it, otherwise it is the **world** transform. The engine adds and maintains a `WorldTransform` (`WorldTransform2D`) automatically:

```
WorldTransform = WorldTransform of the nearest ancestor with a Transform * Transform

WorldTransform == Transform if there is no ancestor with a Transform  
```

</details>

<details>
<summary>6. Writing Your Own Shaders</summary>

The engine expects shader interfaces to match the descriptor set layouts created by its packages.\
In simple terms "let the predefined structs and the layout() bindings in the shader code  before the `void main(){}` function the same.

### Regular mesh graphics pipeline
Templates: `shader/mesh_basic.vert` and `shader/mesh_basic.frag`\
register with
``` cpp
App::registerMeshPipe();
```
### Multi Mesh Graphics Pipeline
Templates: `shader/multi_mesh_basic.vert` and `shader/multi_mesh_basic.frag`\
register with
``` cpp
App::registerMultiMeshPipe();
```
### Multi Mesh Compute Pipeline
Templates: `shader/multi_mesh_thomas_attraktor.comp`\
register with
``` cpp
App::registerMultiMeshComputePipe();
```
</details>

<details>
<summary>7. 2D Text</summary>

Text is drawn by the 2D part of the renderer: `Transform2D` + `Camera2D` + `Text`, with fonts rasterized by FreeType.
Source: `examples/main15.cpp` (`lu_example15 [font.ttf]`).

```cpp
Lu::App("Text", false, 1280, 800)
    // FreeType -> atlas (signed distance field by default) -> a texture of the global texture array
    .registerFont("Font::Main", "path/to/font.ttf", 64)
    // shaders of the glyph quads, register your own like a mesh pipe. capacity = max glyphs per frame
    .registerFontPipe(Lu::GraphicsPipelineConfig{
        .name = "FontPipe::Basic",
        .capacity = 4096,
        .vertexShader = "shader/font_basic.vert.spv",
        .fragmentShader = "shader/font_basic.frag.spv",
        .cullMode = VK_CULL_MODE_NONE,
        .depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL
    })
    .importModule<MyModule>()
    .run();

auto label = world.entity("Label")
.set<Lu::Component::Transform2D>({
    .position = {20.f, 20.f},      // pixels, origin top-left, y down
    .positionZ = 5,                // layer, higher = in front
    // .rotation, .scale
});

world.entity("LabelText")
.set(Parent{label})
.set(Lu::Component::Text{
    .text = "Hello World",  
    .font = world.lookup("Font::Main"),
    .pipeline = world.lookup("FontPipe::Basic"),
    .color = glm::vec4(1.f),
    .size = 32.f,                  // line height in pixels
    .align = Lu::TextAlign::Left,
    .maxWidth = 400.f              // optional word wrapping, 0 = off (see below)
});
// change the string later with .set<Lu::Component::Text>(...) or .modified<Lu::Component::Text>():
```
</details>

<details>
<summary>8. 2D Meshes, Clipping &amp; Hit-Testing</summary>

2D geometry (`Mesh2D`) follows the same parent/child pattern as `Text2D`: attach `Transform2D` + `Transform2DGpu` to a parent entity and `Mesh2D` to a child entity. `positionZ` is shared between `Mesh2D` and `Text2D` (higher values render in front).

- Register 2D shapes with `App::registerShape2D` / `App::registerMesh2D` (`src/shape/Shape2D.hpp`).
- Register opaque or blended 2D pipelines with `App::registerMesh2DPipe` and `App::registerTransparentMesh2DPipe`.
- Attach `Clip2D` entities to clip child meshes/text to rectangular regions (used by scroll views and windows).
- Add `ClickBox2D` for 2D pointer hit-testing (rectangles, circles, etc.) with hover/click/scroll handling.

Source: `examples/main16.cpp`.

```cpp
Lu::App("2D GUI", false, 1280, 800)
    .registerMesh2DPipe({
        .name = "Mesh2DPipe::Basic",
        .capacity = 1024,
        .vertexShader = "shader/mesh2d_basic.vert.spv",
        .fragmentShader = "shader/mesh2d_basic.frag.spv"
    })
    .registerShape2D("Mesh2D::Panel", Lu::Shape2D::Rectangle{.size = {320.f, 200.f}})
    .importModule<My2DModule>()
    .run();

auto panel = world.entity("Panel")
    .set<Lu::Component::Transform2D>({.position = {40.f, 40.f}, .positionZ = 1})
    .add<Lu::Component::Transform2DGpu>();

world.entity("PanelMesh")
    .child_of(panel)
    .set(Lu::Component::Mesh2D{
        .mesh = world.lookup("Mesh2D::Panel"),
        .pipeline = world.lookup("Mesh2DPipe::Basic"),
        .color = glm::vec4(0.12f, 0.13f, 0.17f, 1.f)
    });
```
</details>

<details>
<summary>9. UI System</summary>

LuEngine includes a full Flecs-based 2-pass analytical SDF UI framework (`UIModule`, imported automatically by `App::run()`). Call `App::useDefaultUI(fontPath, theme)` to register the default SDF quad, crisp/glass/soft/progress/edge/font pipelines, default font, and a built-in `UITheme` (`ArcaneObsidian`, `ImperialGold`, `GrimIron`, or `TacticalSlate`).

**Included UI components &amp; modules:**
- **Layout &amp; Containers:** `UIAnchor`, `UIStack`, `UISplitPane`, `UIWindow` (movable/resizable/collapsible), `UIDrawer`, `UITabContainer`, `UICollapsible`, `UIPopup`, `UICanvas`, `UIFillParent`
- **Data Views &amp; Graphs:** `UIScrollList`, `UIScrollMatrix`, `UITable`, `UITreeView`, `UISkillTree`, `UITechTree`, `UIGraphEdge`
- **Controls &amp; Feedback:** `UIPanel`, `UILabel`, `UIButton` (momentary/toggle/radio/hold), `UIToggle`, `UISlider`, `UIGauge`, `UIDropdown`, `UITextInput`, `UIMultiLineTextField`, `UIKeybindCapture`, `UIDragDrop`, `UITooltip`, `UIToastStack`, `UITween`, `UIFocus`

Sources: `examples/main20.cpp` – `examples/main28.2.cpp`, `examples/strategy_demo.cpp`.

```cpp
Lu::App("UI Demo", false, 1280, 800)
    .useDefaultUI("C:/Windows/Fonts/segoeui.ttf", Lu::UI::Themes::ArcaneObsidian())
    .importModule<MyUIModule>()
    .run();

// Inside MyUIModule:
auto panel = world.entity("HudPanel")
    .set<Lu::Component::Transform2D>({.position = {32.f, 32.f}, .positionZ = Lu::UI::Layer::HUD})
    .add<Lu::Component::Transform2DGpu>()
    .set<Lu::Component::UIPanel>({
        .size = {280.f, 140.f},
        .glass = true,
        .title = "Command"
    });

world.entity("StartButton")
    .child_of(panel)
    .set<Lu::Component::Transform2D>({.position = {20.f, 64.f}, .positionZ = 10})
    .add<Lu::Component::Transform2DGpu>()
    .set<Lu::Component::UIButton>({
        .text = "Deploy",
        .variant = Lu::Component::UIButtonVariant::Primary,
        .size = {240.f, 44.f},
        .onClicked = [](flecs::entity) {
            // handle click
        }
    });
```
</details>

<details>
<summary>10. Physics (Jolt Physics)</summary>

`PhysicsModule` (imported automatically by `App::run()`) integrates Jolt Physics directly with Flecs ECS:

- **Rigid Bodies:** Add `RigidBodyDesc` (`ShapeKind::Box`, `Sphere`, `Capsule`; `BodyKind::Static`, `Kinematic`, `Dynamic`, or `isSensor = true`) alongside `Transform`.
- **Character Controller:** Attach `CharacterCapsule` (Jolt `CharacterVirtual`) for responsive character movement with slopes, steps, and `CharacterHitInfo` contact pairs.
- **Persistent Contacts:** Solid collisions create `(Touching, other)` and sensor overlaps create `(Overlapping, other)` relations with `(ContactInfo, other)` payloads.
- **ECS Raycasts:** Add `PhysicsRayCast` + `PhysicsRay` to an entity; `PhysicsModule` writes `PhysicsRayHit` after each physics step.
- **Terrain Streaming:** `TerrainChunk` heightfields automatically activate/deactivate around entities tagged with `PhysicsFocus` (with hysteresis and body freezing).
- **Debug Visualization:** Import `PhysicsDebugModule` to inspect colliders.

Sources: `examples/main11.cpp`, `examples/main13.cpp`.

```cpp
world.entity("Crate")
    .set<Lu::Component::Transform>({glm::vec3(0.f, 5.f, 0.f), 0.f, glm::vec3(0.f, 1.f, 0.f), glm::vec3(1.f)})
    .set<Lu::Component::RigidBodyDesc>({
        .shape = Lu::Component::ShapeKind::Box,
        .kind = Lu::Component::BodyKind::Dynamic,
        .halfExtents = glm::vec3(0.5f),
        .mass = 1.0f,
        .friction = 0.7f,
        .layer = Lu::Layers::DYNAMIC_ENVIRONMENT
    })
    .add<Lu::Component::TransformGpu>();
```
</details>

<details>
<summary>11. Lighting &amp; Order-Independent Transparency (OIT)</summary>

- **Lighting:** Attach `Component::Light` (`LightType::Point`, `Spot`, or `Directional`) to a child of a `Transform` + `TransformGpu` entity. `LightModule` synchronizes light data to the PBR shaders (`shader/mesh_pbr.frag`, `shader/skeleton_pbr.frag`).
- **Transparency (OIT):** Register transparent 3D pipelines with `registerTransparentMeshPipe`, `registerTransparentMultiMeshPipe`, or `registerTransparentSkeletonPipe` (e.g. `shader/mesh_basic_oit.frag.spv`) for order-independent translucent meshes, ghosts, and markers.

```cpp
auto sunParent = world.entity("SunParent")
    .set<Lu::Component::Transform>(Lu::Component::Transform({0.f, 30.f, 0.f}, {-0.85f, 0.45f, 0.f}, glm::vec3(1.f)))
    .add<Lu::Component::TransformGpu>();

world.entity("Sun")
    .child_of(sunParent)
    .set<Lu::Component::Light>({
        .type = Lu::LightType::Directional,
        .color = glm::vec3(1.0f, 0.96f, 0.90f),
        .intensity = 2.2f
    });
```
</details>

<details>
<summary>12. Pathfinding &amp; Navigation (Recast / Detour)</summary>

`NavMeshModule` and `NavAgentModule` (imported automatically by `App::run()`) provide full Recast/Detour navigation in Flecs ECS:

- **NavMesh Baking:** Create a `NavMesh` entity (`tileSize = 0` for static single-mesh, `tileSize > 0` for tiled `DetourTileCache`). Tag walkable meshes with `NavSurface` (pass `keepForNav = true` to `registerShape`/`registerMesh`/`loadModel`, or register invisible CPU-only geometry with `registerNavShape`/`registerNavGeometry`).
- **Agents &amp; Crowd Avoidance:** Attach `NavAgent` + `NavTarget` (`toPoint`, `toEntity`, `followWaypoints`). `DetourCrowd` handles local avoidance and drives either `Transform` directly (`DirectTransform`) or `CharacterCapsule` (`DriveCharacterCapsule`), publishing `NavState`, `NavPath`, and lifecycle tags (`NavMoving`, `NavArrived`, `NavBlocked`, `NavStuck`).
- **Dynamic Worlds:** Carve runtime obstacles with `NavObstacle` (box/cylinder), override terrain weights with `NavAreaVolume` (`Road`, `Mud`, `Water`, `Hazard`, `Blocked`) + per-agent `NavQueryFilter`, and bridge gaps/ledges with `NavOffMeshLink`.
- **ECS Spatial Queries:** Attach `NavQuery` + `NavQueryRequest` (`NearestPoint`, `Raycast`, `RandomPointInRadius`, `PathCost`) to receive `NavQueryResult`.
- **Open-World Streaming &amp; Cache:** Attach `NavStreaming` to a tiled `NavMesh` and `NavFocus` to the player/camera to stream tiles asynchronously, and `NavCacheFile` to save/load binary `.lunav` caches.
- **Debug Overlay:** Import `Lu::Module::NavDebugModule` to visualize NavMesh polygons and live agent paths.

Sources: `examples/main_nav_agent.cpp`, `examples/main_nav_crowd.cpp`, `examples/main_nav_dynamic.cpp`, `examples/main_nav_streaming.cpp`.

```cpp
// 1. Register geometry with keepForNav = true
app.registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)}, /*keepForNav=*/true);

// 2. Define a tiled NavMesh and mark walkable surfaces
world.entity("ArenaNav").set<Lu::Component::NavMesh>({
    .agentRadius = 0.35f,
    .agentHeight = 1.80f,
    .cellSize = 0.25f,
    .tileSize = 32,
    .maxAgents = 64
});

floorEntity.set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable});

// 3. Give an entity a NavAgent and a NavTarget
world.entity("Unit")
    .set<Lu::Component::Transform>({glm::vec3(-8.f, 0.f, -8.f), 0.f, {0.f, 1.f, 0.f}, glm::vec3(1.f)})
    .add<Lu::Component::TransformGpu>()
    .set<Lu::Component::NavAgent>({.maxSpeed = 4.5f, .avoidanceQuality = 2})
    .set<Lu::Component::NavTarget>(Lu::Component::NavTarget::toPoint({8.f, 0.f, 8.f}));
```
</details>

<details>
<summary>13. Game AI</summary>

`AIModule` (imported automatically by `App::run()`) builds a Hybrid HFSM + Utility AI stack on top of Flecs ECS, Navigation, and Jolt Physics:

- **Hybrid HFSM + Utility Graphs:** Author shared immutable graphs with `AIGraphBuilder` (hierarchical `state` / `substate`, `onEnter` / `onUpdate` / `onExit`, `onEvent<NavArrived|NavBlocked|NavStuck>`, `transition` / `transitionAny`, `when` predicates, `utility` scoring, `cooldown`, and `minStateTime`). Active states automatically mirror as Flecs tags (`AIState::Idle`, `Patrol`, `Investigate`, `Chase`, `Attack`, `Flee`, or custom tags).
- **Staggered Brains &amp; Blackboards:** Attach `AIBrain::create("GraphName", evalInterval)` and `AIBlackboard` (interned keys, zero per-frame heap allocations).
- **Perception:** Tag targets with `AIPerceivable` (faction + stealth visibility), give agents `AIVisionSensor` (FOV cone + Jolt narrow-phase line-of-sight occlusion) and `AIHearingSensor` (reacts to `Lu::AI::emitNoise(...)`). Sensed targets are tracked via persistent `(AIPerceives, target)` and `(AIPerceptionInfo, target)` Flecs relations.
- **Tactical Helpers &amp; Squads:** Use `Lu::AI::moveToPoint`, `chaseEntity`, `requestRandomFleePoint`, `requestWalkableRaycast`, `requestPathCost`, and `AISquadMember` for coordinated squad alerts.
- **Debug Overlay:** Import `Lu::Module::AIDebugModule` for live 3D vision cones and target tethers.

Sources: `examples/main_nav_ai_demo.cpp`, `examples/ai_phase8_1_core.cpp` – `examples/ai_phase8_4_tactics.cpp`.

```cpp
Lu::AIGraphBuilder("GuardBrain")
    .state<Lu::AIState::Patrol>("Patrol")
        .onEnter([](flecs::entity e, Lu::Component::AIBlackboard&) {
            Lu::AI::moveToPoint(e, {10.f, 0.f, 0.f}, 2.5f);
        })
    .state<Lu::AIState::Chase>("Chase")
        .onUpdate([](flecs::entity e, Lu::Component::AIBlackboard& bb, float) {
            if (auto target = bb.getEntity(e.world(), "target"); target.is_alive()) {
                Lu::AI::chaseEntity(e, target, 4.5f);
            }
        })
    .transition("Patrol", "Chase")
        .when([](const Lu::Component::AIBlackboard& bb) { return bb.getBool("seesTarget"); })
    .start("Patrol")
    .build();

world.entity("Guard")
    .set<Lu::Component::Transform>({glm::vec3(0.f), 0.f, {0.f, 1.f, 0.f}, glm::vec3(1.f)})
    .add<Lu::Component::TransformGpu>()
    .set<Lu::Component::NavAgent>({.maxSpeed = 4.5f})
    .set<Lu::Component::AIVisionSensor>({.range = 18.f, .fovDegrees = 100.f, .losCheck = true})
    .set<Lu::Component::AIHearingSensor>({.range = 14.f})
    .add<Lu::Component::AIBlackboard>()
    .set<Lu::Component::AIBrain>(Lu::Component::AIBrain::create("GuardBrain", 0.1f));
```
</details>

<details>
<summary>14. Full-Stack Showcase (Crown &amp; Bastion)</summary>

For a complete game example combining PBR + OIT rendering, skinned skeleton units, the 2-pass SDF UI (`ImperialGold` theme, tech tree, policy cards, HUD), Recast/Detour navigation, Jolt Physics, and Game AI in one project, see `examples/strategy_demo.cpp` and `examples/strategy/`.
</details>
