// LuEngine Virtual Shadow Mapping — Example #2 (Phases 7-9 Showcase)
//
// Demonstrates:
//   - Phase 7: 6-level Toroidal Directional Clipmaps (12m -> 384m) across a large open courtyard + distant towers
//   - Phase 8: 6-face Virtual Cubemap PointLights (360-degree radial shadows, stationary & moving) + SpotLight
//   - Phase 9: Animated SkeletonPackage characters (Adventurer.gltf) casting & receiving live VSM shadows
//
// Controls: WASD + Mouse (FlyingCamera) to inspect close-up clipmap detail, 360-degree point shadows, and distant towers.

#include "App.hpp"
#include "Shape.hpp"
#include "FlyingCamera.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/Skeleton.hpp"

#include <cmath>
#include <string>

namespace VsmPhase7To9Demo {

constexpr const char* kModel = "Adventurer";
constexpr const char* kModelFile = "asset\\adventurer\\Adventurer.gltf";

struct PatrolCharacter {
    glm::vec3 center{0.0f};
    float radius{7.0f};
    float angularSpeed{0.45f};
    float phase{0.0f};
};

struct OrbitingPointLight {
    glm::vec3 center{0.0f};
    float radius{9.0f};
    float height{3.2f};
    float speed{0.55f};
};

struct VsmPhase7To9Module {
    explicit VsmPhase7To9Module(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        // Flying camera overlooking the courtyard and distant clipmap towers
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 11.0f, 22.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 11.0f, 22.0f),
                    glm::vec3(0.0f, 1.5f, 0.0f)),
                .speed = 18.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 600.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        auto spawnStaticMesh = [&](const char* name, flecs::entity mesh, glm::vec3 pos, glm::vec3 scale,
                                   glm::vec4 albedo, float roughness = 0.72f, float metallic = 0.05f) {
            auto t = world.entity(name)
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = mesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.04f, 0.05f, 0.07f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // 1. Huge 260m x 260m Static Ground Floor (exercises all 6 directional clipmap levels!)
        spawnStaticMesh("WorldGround", cubeMesh, glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(260.0f, 1.0f, 260.0f),
                        glm::vec4(0.50f, 0.53f, 0.56f, 1.0f), 0.88f, 0.0f);

        // 2. Central Colonnade Ring of 8 Static Pillars around the central 360-degree PointLight
        for (int i = 0; i < 8; ++i) {
            const float a = static_cast<float>(i) * (6.2831853f / 8.0f);
            const float r = 5.5f;
            spawnStaticMesh(("CenterPillar_" + std::to_string(i)).c_str(), cylMesh,
                            glm::vec3(std::cos(a) * r, 3.0f, std::sin(a) * r),
                            glm::vec3(0.95f, 6.0f, 0.95f),
                            glm::vec4(0.76f, 0.72f, 0.65f, 1.0f), 0.70f, 0.05f);
        }

        // Outer static courtyard walls & distant towers (at 35m, 75m, 115m) to test Clipmap Levels 2..5
        const float towerDists[3] = {35.0f, 75.0f, 115.0f};
        for (int ring = 0; ring < 3; ++ring) {
            const float d = towerDists[ring];
            const float h = 10.0f + static_cast<float>(ring) * 8.0f;
            const float w = 2.5f + static_cast<float>(ring) * 1.2f;
            for (int k = 0; k < 6; ++k) {
                const float a = static_cast<float>(k) * (6.2831853f / 6.0f) + static_cast<float>(ring) * 0.4f;
                spawnStaticMesh(("DistantTower_" + std::to_string(ring) + "_" + std::to_string(k)).c_str(), cubeMesh,
                                glm::vec3(std::cos(a) * d, h * 0.5f, std::sin(a) * d),
                                glm::vec3(w, h, w),
                                glm::vec4(0.60f, 0.58f, 0.54f, 1.0f), 0.80f, 0.05f);
            }
        }

        // 3. Phase 9: Animated SkeletonPackage Characters patrolling around the courtyard
        Lu::AnimationGraphBuilder("PatrolGraph", kModel)
            .clip("Walk", "Walk")
            .clip("Run", "Run")
            .blend1D("Move", "speed", {{"Walk", 0.0f}, {"Run", 1.0f}})
            .start("Move")
            .build();

        const auto probe = Lu::Component::AnimationStateMachine::create("PatrolGraph");
        const Lu::Core::ParamId speedParam = probe.findParam("speed");

        const auto skelPrefab = world.lookup((std::string("Skeleton::") + kModel).c_str());
        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.0f);
            const bool runner = (i % 2 == 1);
            auto anim = Lu::Component::AnimationStateMachine::create("PatrolGraph");
            anim.setParam(speedParam, runner ? 1.0f : 0.0f);

            world.entity(("Adventurer_" + std::to_string(i)).c_str())
                .is_a(skelPrefab)
                .set<Lu::Component::Transform>({glm::vec3(0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                .set<Lu::Component::MeshTransform>(Lu::Component::MeshTransform(
                    glm::vec3(0.0f, 0.0f, 0.0f),
                    0.0f, glm::vec3(0.0f, 1.0f, 0.0f),
                    glm::vec3(0.75f)))
                .set<Lu::Component::AnimationStateMachine>(std::move(anim))
                .set<PatrolCharacter>({
                    .center = glm::vec3(0.0f),
                    .radius = runner ? 11.5f : 8.5f,
                    .angularSpeed = runner ? 0.45f : 0.25f,
                    .phase = phase
                });
        }

        // 4. Phase 7: Directional Sun Light (6-level toroidal clipmap: 12m -> 384m)
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.55f, -0.68f, -0.48f));
            Lu::Component::Transform sunT{};
            sunT.position = glm::vec3(0.0f, 40.0f, 0.0f);
            sunT.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto sunEntity = world.entity("SunTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(sunT)
                .add<Lu::Component::TransformGpu>();

            world.entity("SunLight")
                .set(flecs::Parent{sunEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(1.0f, 0.95f, 0.86f),
                    .intensity = 1.6f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.03f,
                    .normalBias = 1.2f,
                    .depthBias = 0.0004f,
                    .maxShadowDistance = 380.0f,
                    .staticCacheEnabled = true
                });
        }

        // 5. Phase 8.2: Stationary 360-degree Shadow-Casting PointLight (6-face Virtual Cubemap) at center!
        {
            auto torchEntity = world.entity("CenterTorchTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 2.4f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.35f)})
                .add<Lu::Component::TransformGpu>();

            // Glowing visual bulb (does NOT cast shadows so it doesn't occlude itself!)
            world.entity("CenterTorchBulb")
                .set(flecs::Parent{torchEntity})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(1.0f, 0.7f, 0.3f, 1.0f),
                    .emission = glm::vec4(3.0f, 1.6f, 0.5f, 1.0f),
                    .roughness = 0.2f
                });

            world.entity("CenterTorchPointLight")
                .set(flecs::Parent{torchEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(1.0f, 0.58f, 0.22f),
                    .intensity = 22.0f,
                    .radius = 24.0f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.1f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 120.0f,
                    .staticCacheEnabled = true
                });
        }

        // 6. Phase 8.2: Moving Shadow-Casting Cyan PointLight (6-face Virtual Cubemap, dynamic light)
        {
            auto orbEntity = world.entity("OrbitingPointLightTransform")
                .set<Lu::Component::Transform>({glm::vec3(9.0f, 3.2f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.3f)})
                .add<Lu::Component::TransformGpu>()
                .set<OrbitingPointLight>({.center = glm::vec3(0.0f), .radius = 9.5f, .height = 3.2f, .speed = 0.5f});

            world.entity("OrbitingBulb")
                .set(flecs::Parent{orbEntity})
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.3f, 0.85f, 1.0f, 1.0f),
                    .emission = glm::vec4(0.6f, 2.2f, 3.0f, 1.0f),
                    .roughness = 0.2f
                });

            world.entity("OrbitingCyanPointLight")
                .set(flecs::Parent{orbEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(0.28f, 0.78f, 1.0f),
                    .intensity = 16.0f,
                    .radius = 20.0f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.04f,
                    .normalBias = 1.1f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 120.0f,
                    .staticCacheEnabled = false // Moves every frame -> skip static cache thrash
                });
        }

        // 7. Phase 8.1: Shadow-Casting SpotLight highlighting the north colonnade
        {
            const glm::vec3 spotPos(-14.0f, 10.0f, 12.0f);
            const glm::vec3 spotDir = glm::normalize(glm::vec3(0.0f, 1.0f, -4.0f) - spotPos);
            Lu::Component::Transform spotT{};
            spotT.position = spotPos;
            spotT.rotation = glm::quatLookAtRH(spotDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto spotEntity = world.entity("SpotTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(spotT)
                .add<Lu::Component::TransformGpu>();

            world.entity("ArenaSpotLight")
                .set(flecs::Parent{spotEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Spot,
                    .color = glm::vec3(1.0f, 0.90f, 0.70f),
                    .intensity = 18.0f,
                    .radius = 40.0f,
                    .innerCutoff = glm::radians(18.0f),
                    .outerCutoff = glm::radians(32.0f),
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0005f,
                    .maxShadowDistance = 140.0f,
                    .staticCacheEnabled = true
                });
        }

        // Patrol animation system for the 6 Adventurer skeleton characters
        world.system<Lu::Component::Transform, const PatrolCharacter>("PatrolCharacterSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const PatrolCharacter& p) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float angle = p.phase + elapsed * p.angularSpeed;
                t.position = p.center + glm::vec3(std::cos(angle) * p.radius, 0.0f, std::sin(angle) * p.radius);
                // Face tangent along the circular path
                const glm::vec3 tangent(-std::sin(angle), 0.0f, std::cos(angle));
                t.rotation = glm::quatLookAtRH(glm::normalize(tangent), glm::vec3(0.0f, 1.0f, 0.0f));
            });

        // Orbit animation system for the moving shadow-casting point light
        world.system<Lu::Component::Transform, const OrbitingPointLight>("OrbitingPointLightSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const OrbitingPointLight& o) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float angle = elapsed * o.speed;
                t.position = o.center + glm::vec3(std::cos(angle) * o.radius, o.height, std::sin(angle) * o.radius);
            });
    }
};

} // namespace VsmPhase7To9Demo

int main() {
    Lu::App("LuEngine Virtual Shadow Mapping — Phases 7-9 (Clipmaps, Point Cubemaps & Skeletons)", false)
        .threads(4)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerSkeletonPipe(Lu::GraphicsPipelineConfig{
            .name = "SkeletonPipe::PBR",
            .capacity = 8192,
            .vertexShader = "shader/skeleton_basic.vert.spv",
            .fragmentShader = "shader/skeleton_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.5f, .latitudes = 18, .longitudes = 24})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 24})
        .loadSkeletonModel(VsmPhase7To9Demo::kModel, VsmPhase7To9Demo::kModelFile, "Skeleton::", "SkeletonPipe::PBR", 30.0f)
        .importModule<VsmPhase7To9Demo::VsmPhase7To9Module>()
        .run();
}
