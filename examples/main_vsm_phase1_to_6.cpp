#include "App.hpp"
#include "Shape.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "FlyingCamera.hpp"

#include <cmath>
#include <string>

namespace VsmDemo {

struct OrbitingCaster {
    glm::vec3 center{0.0f};
    float radius{4.0f};
    float speed{0.8f};
    float phase{0.0f};
    float bobAmp{0.6f};
    float bobSpeed{1.5f};
    float spinSpeed{1.2f};
};

struct SpinningBar {
    float speed{0.9f};
};

struct VsmPhase1To6Module {
    explicit VsmPhase1To6Module(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        // Flying camera overlooking the courtyard (WASD + Mouse to inspect VSM static & dynamic shadows)
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 9.0f, 18.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 9.0f, 18.0f),
                    glm::vec3(0.0f, 1.5f, 0.0f)),
                .speed = 12.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 300.0f
            })
            .add<Lu::Component::Transform>();

        const auto cubeMesh = world.lookup("Mesh::Cube");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto cylMesh = world.lookup("Mesh::Cylinder");
        const auto pbrPipe = world.lookup("MeshPipe::PBR");

        auto spawnStaticBox = [&](const char* name, glm::vec3 pos, glm::vec3 scale, glm::vec4 albedo, float roughness = 0.65f, float metallic = 0.05f) {
            auto t = world.entity(name)
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();

            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = albedo,
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = roughness,
                    .metallic = metallic
                });
        };

        // 1. Large Static Ground Plane (cached in Static VSM Physical Page Pool)
        spawnStaticBox("GroundFloor", glm::vec3(0.0f, -0.5f, 0.0f), glm::vec3(50.0f, 1.0f, 50.0f),
                       glm::vec4(0.55f, 0.57f, 0.60f, 1.0f), 0.85f, 0.0f);

        // 2. Static Architecture: Courtyard Pillars, Walls & Archway
        for (int i = -2; i <= 2; ++i) {
            const float x = static_cast<float>(i) * 5.0f;
            auto pillar = world.entity(("StaticPillar_L_" + std::to_string(i)).c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({glm::vec3(x, 3.0f, -8.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.1f, 6.0f, 1.1f)})
                .add<Lu::Component::TransformGpu>();
            world.entity()
                .set(flecs::Parent{pillar})
                .set(Lu::Component::Mesh{.mesh = cylMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.76f, 0.72f, 0.64f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.7f,
                    .metallic = 0.05f
                });
        }

        // Static lintel beam across the pillars
        spawnStaticBox("ArchLintel", glm::vec3(0.0f, 6.4f, -8.0f), glm::vec3(22.5f, 0.9f, 1.5f),
                       glm::vec4(0.70f, 0.66f, 0.58f, 1.0f), 0.75f, 0.05f);

        // Static stepped central pedestal & side walls
        spawnStaticBox("PedestalBase", glm::vec3(0.0f, 0.4f, 0.0f), glm::vec3(4.5f, 0.8f, 4.5f),
                       glm::vec4(0.45f, 0.48f, 0.52f, 1.0f), 0.6f, 0.1f);
        spawnStaticBox("SideWallLeft", glm::vec3(-12.0f, 2.5f, 2.0f), glm::vec3(1.0f, 5.0f, 14.0f),
                       glm::vec4(0.62f, 0.56f, 0.50f, 1.0f), 0.8f, 0.0f);
        spawnStaticBox("SideWallRight", glm::vec3(12.0f, 2.0f, 4.0f), glm::vec3(1.0f, 4.0f, 10.0f),
                       glm::vec4(0.54f, 0.58f, 0.64f, 1.0f), 0.75f, 0.05f);

        // 3. Dynamic Moving Shadow Casters (NO Component::Static -> Dynamic Overlay Page Pool)
        for (int i = 0; i < 6; ++i) {
            const float phase = static_cast<float>(i) * (6.2831853f / 6.0f);
            const bool isSphere = (i % 2 == 0);

            auto dyn = world.entity(("DynamicCaster_" + std::to_string(i)).c_str())
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 3.0f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.1f)})
                .add<Lu::Component::TransformGpu>()
                .set<OrbitingCaster>({
                    .center = glm::vec3(0.0f, 3.2f, 0.0f),
                    .radius = 5.5f + static_cast<float>(i % 2) * 2.5f,
                    .speed = 0.65f + 0.15f * static_cast<float>(i % 3),
                    .phase = phase,
                    .bobAmp = 1.0f,
                    .bobSpeed = 1.4f + 0.25f * static_cast<float>(i),
                    .spinSpeed = 1.3f
                });

            world.entity()
                .set(flecs::Parent{dyn})
                .set(Lu::Component::Mesh{.mesh = isSphere ? sphereMesh : cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = isSphere
                        ? glm::vec4(0.85f, 0.28f, 0.22f, 1.0f)
                        : glm::vec4(0.22f, 0.62f, 0.88f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.35f,
                    .metallic = 0.3f
                });
        }

        // Dynamic rotating crossbar above the central pedestal
        {
            auto bar = world.entity("DynamicSpinningBar")
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 5.2f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(7.0f, 0.45f, 0.45f)})
                .add<Lu::Component::TransformGpu>()
                .set<SpinningBar>({.speed = 0.85f});

            world.entity()
                .set(flecs::Parent{bar})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = true})
                .set(Lu::Component::Material{
                    .albedo = glm::vec4(0.92f, 0.72f, 0.20f, 1.0f),
                    .ambient = glm::vec4(0.06f, 0.07f, 0.09f, 1.0f),
                    .roughness = 0.3f,
                    .metallic = 0.75f
                });
        }

        // 4. Shadow-Casting Directional Sun Light (VSM Directional Map)
        {
            const glm::vec3 sunDir = glm::normalize(glm::vec3(-0.55f, -0.78f, -0.30f));
            Lu::Component::Transform sunT{};
            sunT.position = glm::vec3(0.0f, 20.0f, 0.0f);
            sunT.rotation = glm::quatLookAtRH(sunDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto sunEntity = world.entity("SunTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(sunT)
                .add<Lu::Component::TransformGpu>();

            world.entity("SunLight")
                .set(flecs::Parent{sunEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Directional,
                    .color = glm::vec3(1.0f, 0.96f, 0.88f),
                    .intensity = 2.6f,
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.03f,
                    .normalBias = 1.2f,
                    .depthBias = 0.0004f,
                    .staticCacheEnabled = true
                });
        }

        // 5. Shadow-Casting Warm SpotLight shining diagonally across the courtyard (VSM Spot Map)
        {
            const glm::vec3 spotPos(10.0f, 8.5f, 9.0f);
            const glm::vec3 spotDir = glm::normalize(glm::vec3(0.0f, 1.0f, 0.0f) - spotPos);
            Lu::Component::Transform spotT{};
            spotT.position = spotPos;
            spotT.rotation = glm::quatLookAtRH(spotDir, glm::vec3(0.0f, 1.0f, 0.0f));

            auto spotEntity = world.entity("SpotTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>(spotT)
                .add<Lu::Component::TransformGpu>();

            world.entity("WarmSpotLight")
                .set(flecs::Parent{spotEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Spot,
                    .color = glm::vec3(1.0f, 0.62f, 0.25f),
                    .intensity = 18.0f,
                    .radius = 35.0f,
                    .innerCutoff = glm::radians(18.0f),
                    .outerCutoff = glm::radians(32.0f),
                    .castShadows = true
                })
                .set(Lu::Component::ShadowSettings{
                    .sourceRadius = 0.05f,
                    .normalBias = 1.0f,
                    .depthBias = 0.0005f,
                    .staticCacheEnabled = true
                });
        }

        // 6. Non-Shadow-Casting Accent Point Light (0 VSM cost)
        {
            auto fillEntity = world.entity("CoolFillTransform")
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({glm::vec3(-8.0f, 4.0f, 6.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                .add<Lu::Component::TransformGpu>();

            world.entity("CoolFillLight")
                .set(flecs::Parent{fillEntity})
                .set(Lu::Component::Light{
                    .type = Lu::LightType::Point,
                    .color = glm::vec3(0.25f, 0.55f, 1.0f),
                    .intensity = 4.0f,
                    .radius = 18.0f,
                    .castShadows = false
                });
        }

        // Dynamic animation systems
        world.system<Lu::Component::Transform, const OrbitingCaster>("OrbitingCasterSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const OrbitingCaster& o) {
                const float elapsed = it.world().get_info()->world_time_total;
                const float angle = o.phase + elapsed * o.speed;
                t.position = o.center + glm::vec3(
                    std::cos(angle) * o.radius,
                    std::sin(elapsed * o.bobSpeed + o.phase) * o.bobAmp,
                    std::sin(angle) * o.radius);
                t.rotation = glm::angleAxis(elapsed * o.spinSpeed + o.phase, glm::normalize(glm::vec3(0.4f, 1.0f, 0.2f)));
            });

        world.system<Lu::Component::Transform, const SpinningBar>("SpinningBarSystem")
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const SpinningBar& b) {
                const float elapsed = it.world().get_info()->world_time_total;
                t.rotation = glm::angleAxis(elapsed * b.speed, glm::vec3(0.0f, 1.0f, 0.0f));
            });
    }
};

} // namespace VsmDemo

int main() {
    Lu::App("LuEngine Virtual Shadow Mapping — Phases 1-6 Test", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.6f, .latitudes = 24, .longitudes = 32})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 24})
        .importModule<VsmDemo::VsmPhase1To6Module>()
        .run();
}
