#pragma once

#include "Global.hpp"
#include "ResourceHelpers.hpp"
#include "Shape.hpp"
#include "component/Light.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"
#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace Lu {

    enum class FirePreset : uint8_t {
        Campfire = 0,
        Torch = 1,
        Bonfire = 2,
        Brazier = 3,
        MagicBlue = 4
    };

    namespace Component {
        // Declarative high-performance SDF Fire emitter component.
        // Attach to any entity with Transform + TransformGpu (requires Lu::Module::FireVfx).
        // Spawns a 1x-overdraw half-res Volumetric SDF Flame Core + GPU-simulated Smoke & Sparks
        // + optional flickering PointLight. Guarantees flat, bounded FPS even when the camera
        // flies directly inside the flames.
        struct FireEmitter {
            FirePreset preset{FirePreset::Campfire};
            float scale{1.0f};
            float intensity{1.15f};
            uint32_t smokeCount{72};
            uint32_t sparkCount{56};
            bool enableSmoke{true};
            bool enableSparks{true};
            bool enablePointLight{true};
            bool castShadows{true};
            glm::vec3 tint{1.0f, 1.0f, 1.0f};
            float seed{0.0f};
        };

        struct FireEmitterDirty {};
        struct FireEmitterBuilt {};

        struct FireFlickerLight {
            float baseIntensity{3.8f};
            float seed{0.0f};
            float clock{0.0f};
            glm::vec3 baseColor{1.0f, 0.45f, 0.14f};
        };
    }

    namespace Module {

        struct FireVfx {
            struct PresetSpec {
                float baseRadius;
                float flameHeight;
                float turbStrength;
                float flickerSpeed;
                float coreTightness;
                float glowStrength;
                float lightRadius;
                float lightIntensity;
                glm::vec3 tint;
                glm::vec3 lightColor;
            };

            static PresetSpec specFor(FirePreset preset) {
                switch (preset) {
                    case FirePreset::Torch:
                        return {0.20f, 0.95f, 1.15f, 1.35f, 0.95f, 0.75f, 7.5f, 2.6f,
                                {1.0f, 0.95f, 0.88f}, {1.0f, 0.48f, 0.16f}};
                    case FirePreset::Bonfire:
                        return {0.82f, 2.85f, 1.10f, 0.95f, 0.90f, 1.05f, 18.0f, 7.5f,
                                {1.0f, 0.92f, 0.85f}, {1.0f, 0.42f, 0.12f}};
                    case FirePreset::Brazier:
                        return {0.38f, 1.45f, 1.00f, 1.15f, 0.95f, 0.85f, 11.0f, 4.0f,
                                {1.0f, 0.90f, 0.82f}, {1.0f, 0.44f, 0.14f}};
                    case FirePreset::MagicBlue:
                        return {0.42f, 1.75f, 1.25f, 1.25f, 0.85f, 1.15f, 12.0f, 4.8f,
                                {0.28f, 0.68f, 1.65f}, {0.32f, 0.62f, 1.0f}};
                    case FirePreset::Campfire:
                    default:
                        return {0.52f, 1.95f, 1.00f, 1.05f, 0.92f, 0.95f, 13.0f, 5.2f,
                                {1.0f, 0.96f, 0.90f}, {1.0f, 0.45f, 0.14f}};
                }
            }

            explicit FireVfx(flecs::world& world) {
                world.component<Component::FireEmitter>();
                world.component<Component::FireEmitterDirty>();
                world.component<Component::FireEmitterBuilt>();
                world.component<Component::FireFlickerLight>();

                // Register volumetric pipelines in back-to-front order (Smoke -> Volumetric Flame -> Sparks)
                // on this world's channel via EcsRequests (works in both Game and LoadingScreen worlds).
                Lu::Assets::registerVolumetricMultiMeshPipe(world, VolumetricGraphicsPipelineConfig{
                    .name = "VolumetricPipe::FireSmoke",
                    .capacity = Core::MAX_MULTI_MESH_INSTANCES,
                    .vertexShader = "shader/multi_mesh_particle_billboard.vert.spv",
                    .fragmentShader = "shader/multi_mesh_fire_smoke_fast.frag.spv",
                    .cullMode = VK_CULL_MODE_NONE
                });

                Lu::Assets::registerVolumetricMultiMeshPipe(world, VolumetricGraphicsPipelineConfig{
                    .name = "VolumetricPipe::FireVolume",
                    .capacity = Core::MAX_MULTI_MESH_INSTANCES,
                    .vertexShader = "shader/multi_mesh_volumetric_fire.vert.spv",
                    .fragmentShader = "shader/multi_mesh_volumetric_fire.frag.spv",
                    .cullMode = VK_CULL_MODE_FRONT_BIT // Render back faces so camera can fly INSIDE the fire!
                });

                Lu::Assets::registerVolumetricMultiMeshPipe(world, VolumetricGraphicsPipelineConfig{
                    .name = "VolumetricPipe::FireSpark",
                    .capacity = Core::MAX_MULTI_MESH_INSTANCES,
                    .vertexShader = "shader/multi_mesh_particle_billboard.vert.spv",
                    .fragmentShader = "shader/multi_mesh_fire_spark_fast.frag.spv",
                    .cullMode = VK_CULL_MODE_NONE
                });

                Lu::Assets::registerMultiMeshComputePipe(world, ComputePipelineConfig{
                    .name = "MultiMeshCompute::FireParticles64",
                    .computeShader = "shader/multi_mesh_particle_fire.comp.spv"
                });

                Lu::Assets::registerShape(
                    world, "Mesh::VolumetricFireBox",
                    Shape::Cube{.halfSize = glm::vec3(0.5f), .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

                Lu::Assets::registerShape(
                    world, "Mesh::FireBillboard",
                    Shape::Square{.halfSize = 0.5f, .offset = glm::vec3(0.0f), .color = glm::vec4(1.0f)});

                // Dirty-tag observer (Flecs 4.1 safe: never spawns children inside observers).
                world.observer<const Component::FireEmitter>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity entity, const Component::FireEmitter&) {
                        entity.add<Component::FireEmitterDirty>();
                    });

                // Immediate builder system spawns the Volumetric SDF Core + Smoke + Sparks + PointLight.
                world.system<const Component::FireEmitter>("FireVfx::BuildEmitter")
                    .with<Component::FireEmitterDirty>()
                    .kind(flecs::PreUpdate)
                    .immediate()
                    .run([](flecs::iter& it) {
                        flecs::world w = it.world();
                        const flecs::entity pipeSmoke  = w.lookup("VolumetricPipe::FireSmoke");
                        const flecs::entity pipeVolume = w.lookup("VolumetricPipe::FireVolume");
                        const flecs::entity pipeSpark  = w.lookup("VolumetricPipe::FireSpark");
                        const flecs::entity compPipe   = w.lookup("MultiMeshCompute::FireParticles64");
                        const flecs::entity boxMesh    = w.lookup("Mesh::VolumetricFireBox");
                        const flecs::entity quadMesh   = w.lookup("Mesh::FireBillboard");

                        while (it.next()) {
                            const auto emitters = it.field<const Component::FireEmitter>(0);
                            for (int i = 0; i < it.count(); ++i) {
                                flecs::entity parent = it.entity(i);
                                const auto& cfg = emitters[i];
                                const PresetSpec spec = specFor(cfg.preset);
                                const float s = std::max(cfg.scale, 0.1f);
                                const glm::vec3 finalTint = spec.tint * cfg.tint;
                                const std::string baseName = parent.name().length() > 0
                                    ? std::string(parent.name().c_str())
                                    : ("Fire_" + std::to_string(parent.id()));

                                // 1. Single-Proxy 1x-Overdraw Volumetric SDF Flame Core (Static Particle64)
                                {
                                    auto coreVec = std::make_shared<std::vector<Core::ParticleInstance>>(1);
                                    auto& p = (*coreVec)[0];
                                    p.posSize        = glm::vec4(0.0f, 0.0f, 0.0f, s);
                                    p.velRoll        = glm::vec4(spec.baseRadius, spec.flameHeight, cfg.intensity, cfg.seed);
                                    p.ageLifeSeedClk = glm::vec4(spec.turbStrength, spec.flickerSpeed, spec.coreTightness, 0.0f);
                                    p.colorFlags     = glm::vec4(finalTint, spec.glowStrength);

                                    auto payload = Core::MultiMeshRawPayload::from(
                                        std::move(coreVec), Core::MultiMeshInstanceFormat::Particle64);

                                    w.entity((baseName + "_FlameVolume").c_str())
                                        .child_of(parent)
                                        .set(Component::MultiMesh{
                                            boxMesh,
                                            flecs::entity::null(),
                                            pipeVolume,
                                            std::move(payload),
                                            glm::vec4(0.0f, spec.flameHeight * 0.65f * s, 0.0f,
                                                      std::max(spec.baseRadius * 2.5f, spec.flameHeight * 0.9f) * s),
                                            Component::MultiMeshMode::Static
                                        });
                                }

                                // 2. GPU-Simulated Overdraw-Budgeted Smoke (GpuCompute Particle64)
                                if (cfg.enableSmoke && cfg.smokeCount > 0) {
                                    auto smokeVec = std::make_shared<std::vector<Core::ParticleInstance>>(cfg.smokeCount);
                                    // life <= 0 triggers steady-state pre-warm on first GPU compute dispatch.
                                    for (auto& p : *smokeVec) {
                                        p.ageLifeSeedClk = glm::vec4(0.0f, -1.0f, 0.0f, 0.0f);
                                    }
                                    auto payload = Core::MultiMeshRawPayload::from(
                                        std::move(smokeVec), Core::MultiMeshInstanceFormat::Particle64);

                                    Component::MultiMeshParams mp{};
                                    mp.params[0] = glm::vec4(spec.baseRadius * 0.65f * s, 0.95f * s, 0.55f * s, 0.85f * s);
                                    mp.params[1] = glm::vec4(0.65f * s, 1.15f * s, 3.0f, 5.2f);
                                    mp.params[2] = glm::vec4(spec.flameHeight * 0.45f * s, spec.flameHeight * 0.85f * s, 1.0f, 0.0f);
                                    mp.params[3] = glm::vec4(0.025f, 0.024f, 0.023f, 0.95f);
                                    mp.setOverdrawBudget(/*throttleK=*/6.0f, /*minInstances=*/20u, /*maxDrawDist=*/90.0f);

                                    w.entity((baseName + "_Smoke").c_str())
                                        .child_of(parent)
                                        .set(Component::MultiMesh{
                                            quadMesh,
                                            compPipe,
                                            pipeSmoke,
                                            std::move(payload),
                                            glm::vec4(0.0f, spec.flameHeight * 1.4f * s, 0.0f, spec.flameHeight * 2.4f * s),
                                            Component::MultiMeshMode::GpuCompute
                                        })
                                        .set(mp);
                                }

                                // 3. GPU-Simulated Twinkling Sparks / Embers (GpuCompute Particle64)
                                if (cfg.enableSparks && cfg.sparkCount > 0) {
                                    auto sparkVec = std::make_shared<std::vector<Core::ParticleInstance>>(cfg.sparkCount);
                                    for (auto& p : *sparkVec) {
                                        p.ageLifeSeedClk = glm::vec4(0.0f, -1.0f, 0.0f, 0.0f);
                                    }
                                    auto payload = Core::MultiMeshRawPayload::from(
                                        std::move(sparkVec), Core::MultiMeshInstanceFormat::Particle64);

                                    Component::MultiMeshParams mp{};
                                    mp.params[0] = glm::vec4(spec.baseRadius * 0.85f * s, 2.2f * s, 1.8f * s, 1.1f * s);
                                    mp.params[1] = glm::vec4(0.035f * s, 0.080f * s, 0.7f, 2.6f);
                                    mp.params[2] = glm::vec4(0.10f * s, spec.flameHeight * 0.35f * s, 2.0f, 1.0f);
                                    mp.params[3] = glm::vec4(finalTint, 1.15f * cfg.intensity);
                                    mp.setDistanceCulling(70.0f);

                                    w.entity((baseName + "_Sparks").c_str())
                                        .child_of(parent)
                                        .set(Component::MultiMesh{
                                            quadMesh,
                                            compPipe,
                                            pipeSpark,
                                            std::move(payload),
                                            glm::vec4(0.0f, spec.flameHeight * 1.2f * s, 0.0f, spec.flameHeight * 2.2f * s),
                                            Component::MultiMeshMode::GpuCompute
                                        })
                                        .set(mp);
                                }

                                // 4. Optional Flickering PointLight
                                // LightModule reads entity.parent()'s TransformGpu, so mount the elevated
                                // flame-center offset on a child rig entity and attach the Light beneath it.
                                if (cfg.enablePointLight) {
                                    Component::Transform lt{};
                                    lt.position = glm::vec3(0.0f, spec.flameHeight * 0.42f * s, 0.0f);
                                    const flecs::entity lightRig = w.entity((baseName + "_LightRig").c_str())
                                        .child_of(parent)
                                        .set(lt)
                                        .add<Component::TransformGpu>();

                                    w.entity((baseName + "_Light").c_str())
                                        .child_of(lightRig)
                                        .set(Component::Light{
                                            .type = LightType::Point,
                                            .color = spec.lightColor * cfg.tint,
                                            .intensity = spec.lightIntensity * cfg.intensity,
                                            .radius = spec.lightRadius * s,
                                            .castShadows = cfg.castShadows
                                        })
                                        .set(Component::ShadowSettings{
                                            .sourceRadius = 0.08f,
                                            .normalBias = 1.1f,
                                            .depthBias = 0.0005f,
                                            .maxShadowDistance = 90.0f,
                                            .staticCacheEnabled = true
                                        })
                                        .set(Component::FireFlickerLight{
                                            .baseIntensity = spec.lightIntensity * cfg.intensity,
                                            .seed = cfg.seed,
                                            .clock = 0.0f,
                                            .baseColor = spec.lightColor * cfg.tint
                                        });
                                }

                                parent.add<Component::FireEmitterBuilt>();
                                parent.remove<Component::FireEmitterDirty>();
                            }
                        }
                    });

                // Subtle, organic firelight flicker synced to deltaTime.
                world.system<Component::Light, Component::FireFlickerLight>("FireVfx::FlickerLight")
                    .kind(flecs::OnUpdate)
                    .each([](flecs::iter& it, size_t i, Component::Light& light, Component::FireFlickerLight& fl) {
                        fl.clock += it.delta_time();
                        const float c = fl.clock + fl.seed * 11.7f;
                        const float flick = 0.84f
                            + 0.14f * std::sin(c * 9.3f)
                            + 0.08f * std::sin(c * 17.7f + 1.4f)
                            + 0.05f * std::sin(c * 31.1f + 2.9f);
                        light.intensity = fl.baseIntensity * flick;
                        it.entity(i).modified<Component::Light>();
                    });
            }
        };

    } // namespace Module
} // namespace Lu
