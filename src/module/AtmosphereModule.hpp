#pragma once

#include "Global.hpp"
#include "ResourceHelpers.hpp"
#include "Vertex.hpp"
#include "component/Light.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Component {

    struct AtmosphereState {
        float timeOfDayHours{16.8f};     // 0..24h (16.8 = warm Golden Hour, 12.0 = High Noon, 6.2 = Dawn)
        bool autoCycle{false};
        float hoursPerSecond{0.35f};
        float sunAzimuthDeg{38.0f};      // Compass orientation of sun arc
        float skyRadius{420.0f};
        bool enableShadows{true};

        // Cached computed values (read-only telemetry)
        glm::vec3 sunDirectionToSky{0.55f, 0.42f, 0.45f};
        glm::vec3 sunColor{1.0f, 0.90f, 0.72f};
        float sunIntensity{2.8f};

        flecs::entity sunRigEntity{};
        flecs::entity sunEntity{};
        flecs::entity skyDomeEntity{};
    };

    struct AtmosphereSkyDomeTag {};

} // namespace Component

namespace Module {

    // Reusable AAA Sky Sphere + Dynamic Sun Arc + VSM Shadow-Casting Directional Light module.
    struct Atmosphere {
        static void buildSkySphereMesh(std::vector<Vertex::Mesh>& verts,
                                       std::vector<uint32_t>& indices,
                                       float radius,
                                       int lats = 28,
                                       int lons = 48) {
            verts.clear();
            indices.clear();
            constexpr float kPi = 3.14159265358979323846f;

            for (int y = 0; y <= lats; ++y) {
                const float v = static_cast<float>(y) / static_cast<float>(lats);
                const float phi = v * kPi;
                const float sinP = std::sin(phi);
                const float cosP = std::cos(phi);
                for (int x = 0; x <= lons; ++x) {
                    const float u = static_cast<float>(x) / static_cast<float>(lons);
                    const float theta = u * 2.0f * kPi;
                    const glm::vec3 dir(sinP * std::cos(theta), cosP, sinP * std::sin(theta));
                    verts.push_back(Vertex::Mesh{dir * radius, -dir, glm::vec4(1.0f), {u, v}});
                }
            }

            const int stride = lons + 1;
            for (int y = 0; y < lats; ++y) {
                for (int x = 0; x < lons; ++x) {
                    const uint32_t i00 = static_cast<uint32_t>(y * stride + x);
                    const uint32_t i10 = i00 + 1u;
                    const uint32_t i01 = i00 + static_cast<uint32_t>(stride);
                    const uint32_t i11 = i01 + 1u;
                    // Inward-facing CW winding for interior sky sphere
                    indices.push_back(i00); indices.push_back(i01); indices.push_back(i10);
                    indices.push_back(i10); indices.push_back(i01); indices.push_back(i11);
                }
            }
        }

        static void evaluateSunFromTimeOfDay(float hours, float azimuthDeg,
                                             glm::vec3& outDirToSky,
                                             glm::vec3& outColor,
                                             float& outIntensity) {
            constexpr float kPi = 3.14159265358979323846f;
            const float h = std::fmod(std::fmod(hours, 24.0f) + 24.0f, 24.0f);
            // 6:00 = sunrise (0 deg), 12:00 = noon (68 deg), 18:00 = sunset (0 deg)
            const float sunPhase = ((h - 6.0f) / 12.0f) * kPi;
            const float maxElev = glm::radians(68.0f);
            const float elev = std::sin(sunPhase) * maxElev;
            const float az = glm::radians(azimuthDeg) + std::cos(sunPhase) * 1.15f;

            outDirToSky = glm::normalize(glm::vec3(
                std::cos(elev) * std::cos(az),
                std::sin(elev),
                std::cos(elev) * std::sin(az)));

            const float e = outDirToSky.y;
            const float dayT = std::clamp((e + 0.06f) / 0.28f, 0.0f, 1.0f);
            const float goldenT = std::clamp(1.0f - (e / 0.45f), 0.0f, 1.0f);

            const glm::vec3 noonCol  (1.00f, 0.97f, 0.91f);
            const glm::vec3 goldenCol(1.00f, 0.68f, 0.38f);
            const glm::vec3 moonCol  (0.32f, 0.44f, 0.72f);

            outColor = glm::mix(moonCol, glm::mix(noonCol, goldenCol, goldenT * goldenT), dayT);
            outIntensity = glm::mix(0.32f, glm::mix(3.2f, 2.5f, goldenT), dayT);
        }

        explicit Atmosphere(flecs::world& world) {
            if (!world.has<Component::AtmosphereState>()) {
                world.set<Component::AtmosphereState>({});
            }
            auto& state = world.get_mut<Component::AtmosphereState>();

            // 1. Register dedicated physically based sky atmosphere pipeline
            const flecs::entity skyPipe = Assets::registerMeshPipe(world, GraphicsPipelineConfig{
                .name = "MeshPipe::SkyAtmosphere",
                .capacity = 4,
                .vertexShader = "shader/sky_atmosphere.vert.spv",
                .fragmentShader = "shader/sky_atmosphere.frag.spv",
                .cullMode = VK_CULL_MODE_NONE
            });

            std::vector<Vertex::Mesh> skyVerts;
            std::vector<uint32_t> skyIdx;
            buildSkySphereMesh(skyVerts, skyIdx, state.skyRadius);
            const flecs::entity skyMesh = Assets::registerMeshGeometry(
                world, "Mesh::AtmosphereSkySphere", skyVerts, skyIdx);

            {
                Assets::ScopedRootScope rootScope(world);

                state.skyDomeEntity = world.entity("AtmosphereSkySphere")
                    .add<Component::AtmosphereSkyDomeTag>()
                    .set(Component::Transform{glm::vec3(0.0f), glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Component::TransformGpu>();
                world.entity("AtmosphereSkySphere_Mesh")
                    .child_of(state.skyDomeEntity)
                    .set(Component::Mesh{.mesh = skyMesh, .pipeline = skyPipe, .castShadows = false})
                    .set(Component::Material{.albedo = glm::vec4(1.0f)});

                // 2. Spawn primary VSM shadow-casting Directional Sun Light
                //    LightModule expects Light to be a child of a Transform + TransformGpu entity.
                evaluateSunFromTimeOfDay(state.timeOfDayHours, state.sunAzimuthDeg,
                                         state.sunDirectionToSky, state.sunColor, state.sunIntensity);

                Component::Transform sunT{};
                const glm::vec3 shineDir = -state.sunDirectionToSky;
                const glm::vec3 upHint = (std::abs(shineDir.y) > 0.96f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
                // LuEngine lights shine along local -Z (right-handed), whereas Global.hpp defines GLM_FORCE_LEFT_HANDED.
                sunT.rotation = glm::quatLookAtRH(shineDir, upHint);

                state.sunRigEntity = world.entity("AtmosphereSunRig")
                    .set(sunT)
                    .add<Component::TransformGpu>();

                state.sunEntity = world.entity("AtmosphereSunLight")
                    .child_of(state.sunRigEntity)
                    .set(Component::Light{
                        .type = LightType::Directional,
                        .color = state.sunColor,
                        .intensity = state.sunIntensity,
                        .castShadows = state.enableShadows
                    })
                    .set(Component::ShadowSettings{
                        .sourceRadius = 0.025f,
                        .normalBias = 1.25f,
                        .depthBias = 0.0004f,
                        .lodBias = 0.0f,
                        .maxShadowDistance = 180.0f,
                        .staticCacheEnabled = !state.autoCycle
                    });
            }

            // 3. Per-frame Time-of-Day & Sky-Dome Follow system
            auto lastHours = std::make_shared<float>(state.timeOfDayHours);
            auto lastAuto  = std::make_shared<bool>(state.autoCycle);

            world.system("AtmosphereUpdate")
                .kind(flecs::OnUpdate)
                .run([lastHours, lastAuto](flecs::iter& it) {
                    auto w = it.world();
                    auto& st = w.get_mut<Component::AtmosphereState>();
                    const float dt = it.delta_time();

                    if (st.autoCycle) {
                        st.timeOfDayHours = std::fmod(st.timeOfDayHours + st.hoursPerSecond * dt, 24.0f);
                    }

                    const bool sunChanged = (std::abs(st.timeOfDayHours - *lastHours) > 1e-4f)
                                         || (st.autoCycle != *lastAuto);
                    if (sunChanged && st.sunRigEntity.is_alive() && st.sunEntity.is_alive()) {
                        *lastHours = st.timeOfDayHours;
                        *lastAuto  = st.autoCycle;

                        evaluateSunFromTimeOfDay(st.timeOfDayHours, st.sunAzimuthDeg,
                                                 st.sunDirectionToSky, st.sunColor, st.sunIntensity);

                        // Clamp sun light shine angle slightly above horizon during twilight so shadows don't stretch to infinity
                        glm::vec3 shadowSkyDir = st.sunDirectionToSky;
                        if (shadowSkyDir.y < 0.08f) {
                            shadowSkyDir = glm::normalize(glm::vec3(shadowSkyDir.x, 0.08f, shadowSkyDir.z));
                        }
                        const glm::vec3 shine = -shadowSkyDir;
                        const glm::vec3 up = (std::abs(shine.y) > 0.96f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);

                        auto& tr = st.sunRigEntity.get_mut<Component::Transform>();
                        tr.rotation = glm::quatLookAtRH(shine, up);
                        st.sunRigEntity.modified<Component::Transform>();

                        auto& lt = st.sunEntity.get_mut<Component::Light>();
                        lt.color = st.sunColor;
                        lt.intensity = st.sunIntensity;
                        lt.castShadows = st.enableShadows;
                        st.sunEntity.modified<Component::Light>();

                        auto& ss = st.sunEntity.get_mut<Component::ShadowSettings>();
                        ss.staticCacheEnabled = !st.autoCycle;
                        st.sunEntity.modified<Component::ShadowSettings>();
                    }
                });
        }
    };

} // namespace Module
} // namespace Lu
