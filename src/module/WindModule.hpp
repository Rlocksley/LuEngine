#pragma once

#include "Global.hpp"
#include "GrassModule.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "flecs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
namespace Component {

    enum class WindPreset : uint8_t {
        Calm = 0,
        Breezy = 1,
        Stormy = 2
    };

    // World singleton unifying wind across GrassModule, SkeletonMesh trees, and GPU-wind MultiMesh forests.
    struct WindState {
        glm::vec2 direction{0.92f, 0.38f};
        float strength{0.52f};        // 0.0 (still) -> 0.52 (breezy) -> 1.15 (stormy)
        float speed{1.55f};
        float macroFreq{0.055f};
        WindPreset preset{WindPreset::Breezy};
        float clock{0.0f};
        // Phase 6.4 & 7.3: Raindrop impulses & active radial shockwave synced to GPU wind shaders
        float rainIntensity{0.0f};
        glm::vec4 shockwaveParams{0.0f}; // (originX, originZ, currentRadius, ringWidth)
        float shockwaveForce{0.0f};

        void applyPreset(WindPreset p) {
            preset = p;
            switch (p) {
                case WindPreset::Calm:
                    strength = 0.22f;
                    speed    = 0.95f;
                    break;
                case WindPreset::Breezy:
                    strength = 0.55f;
                    speed    = 1.55f;
                    break;
                case WindPreset::Stormy:
                    strength = 1.12f;
                    speed    = 2.35f;
                    break;
            }
        }

        void cyclePreset() {
            applyPreset(static_cast<WindPreset>((static_cast<uint8_t>(preset) + 1u) % 3u));
        }

        const char* presetName() const {
            switch (preset) {
                case WindPreset::Calm:   return "Calm";
                case WindPreset::Breezy: return "Breezy";
                case WindPreset::Stormy: return "Stormy";
            }
            return "Breezy";
        }
    };

    // Attach to any MultiMesh entity using multi_mesh_tree_wind.vert / vsm_multimesh_tree_wind.vert.
    struct WindMultiMeshTag {
        float branchAmp{0.08f};
        float flutterAmp{0.045f};     // 0.0 for wood trunks, >0 for foliage canopies
        float heightNorm{7.0f};       // Approximate tree/plant height in meters
        float trampleStrength{0.0f};  // >0 for low plants (ferns, bushes, wildflowers)
        float windShadowFactor{1.0f}; // Phase 6.3: <1.0 when sheltered in cliff leeward wake
    };

    // Attach to any procedural SkeletonMesh tree/bush entity using a WindLocomotion AnimationGraph.
    struct WindSkeletonTreeTag {
        Core::ParamId windIntensityParam{0};
        Core::StateId brushImpactState{Core::kNoState};
        float brushRadius{1.65f};
        float brushCooldown{0.0f};
        float phaseOffset{0.0f};
    };

} // namespace Component

namespace Module {

    // Synchronizes WindState across procedural SkeletonMesh flora, GPU-wind MultiMesh flora, and GrassModule.
    struct Wind {
        static float sampleWorldGust(const glm::vec2& xz, const Component::WindState& ws) {
            const glm::vec2 dir = (glm::length(ws.direction) > 1e-4f) ? glm::normalize(ws.direction) : glm::vec2(1.0f, 0.0f);
            const float phase = glm::dot(xz, dir) * ws.macroFreq - ws.clock * ws.speed * 0.65f;
            const float wave = 0.5f + 0.5f * std::sin(phase) * std::cos(phase * 0.43f + xz.y * 0.04f);
            return std::clamp(ws.strength * (0.45f + 0.75f * wave), 0.0f, 1.0f);
        }

        explicit Wind(flecs::world& world) {
            if (!world.has<Component::WindState>()) {
                world.set<Component::WindState>({});
            }

            auto tramplerQuery = world.query<const Component::Transform, const Component::GrassTrampler>();

            // 1. Advance wind clock & sync GrassModule chunks
            world.system("WindClockAndGrassSync")
                .kind(flecs::OnUpdate)
                .run([](flecs::iter& it) {
                    auto w = it.world();
                    auto& ws = w.get_mut<Component::WindState>();
                    ws.clock += it.delta_time();

                    w.each([&](Component::GrassChunkTag& gc) {
                        gc.baseWindStrength = ws.strength;
                        gc.baseWindSpeed    = ws.speed;
                    });
                });

            // 1b. Inject active radial shockwave into GrassChunk MultiMeshParams after Grass::WindAndTrampling
            world.system<Component::MultiMeshParams, const Component::GrassChunkTag>("WindShockwaveGrassSync")
                .kind(flecs::PostUpdate)
                .each([](flecs::iter& it, size_t i, Component::MultiMeshParams& mp, const Component::GrassChunkTag&) {
                    const auto& ws = it.world().get<Component::WindState>();
                    if (ws.shockwaveForce > 0.001f) {
                        mp.params[5] = ws.shockwaveParams;
                        mp.params[6].w = ws.shockwaveForce;
                    } else {
                        mp.params[6].w = 0.0f;
                    }
                    it.entity(i).modified<Component::MultiMeshParams>();
                });

            // 2. Drive procedural SkeletonMesh trees & interactive brush recoil
            world.system<const Component::Transform, Component::AnimationStateMachine, Component::WindSkeletonTreeTag>("WindSkeletonFloraUpdate")
                .kind(flecs::OnUpdate)
                .each([tramplerQuery](flecs::iter& it, size_t,
                                      const Component::Transform& tr,
                                      Component::AnimationStateMachine& anim,
                                      Component::WindSkeletonTreeTag& tag) {
                    const auto& ws = it.world().get<Component::WindState>();
                    const float dt = it.delta_time();
                    if (tag.brushCooldown > 0.0f) tag.brushCooldown = std::max(0.0f, tag.brushCooldown - dt);

                    const float gust = sampleWorldGust(glm::vec2(tr.position.x, tr.position.z), ws);
                    anim.setParam(tag.windIntensityParam, gust);

                    if (tag.brushImpactState != Core::kNoState && tag.brushCooldown <= 0.0f) {
                        tramplerQuery.each([&](const Component::Transform& heroT, const Component::GrassTrampler& gt) {
                            const glm::vec2 d(tr.position.x - heroT.position.x, tr.position.z - heroT.position.z);
                            const float r = tag.brushRadius + gt.radius * 0.5f;
                            if (glm::dot(d, d) < r * r && anim.activeState() != tag.brushImpactState) {
                                anim.setState(tag.brushImpactState);
                                tag.brushCooldown = 1.4f;
                            }
                        });
                    }
                });

            // 3. Update GPU-wind MultiMeshParams (synced with tree_wind.glsl & vsm_multimesh_tree_wind.vert)
            world.system<Component::MultiMeshParams, const Component::WindMultiMeshTag>("WindMultiMeshFloraUpdate")
                .kind(flecs::OnUpdate)
                .each([tramplerQuery](flecs::iter& it, size_t i,
                                      Component::MultiMeshParams& mp,
                                      const Component::WindMultiMeshTag& tag) {
                    const auto& ws = it.world().get<Component::WindState>();
                    const glm::vec2 dir = (glm::length(ws.direction) > 1e-4f) ? glm::normalize(ws.direction) : glm::vec2(1.0f, 0.0f);

                    mp.params[0] = glm::vec4(dir.x, dir.y, ws.strength, ws.speed);
                    mp.params[1] = glm::vec4(ws.macroFreq, tag.branchAmp, tag.flutterAmp, tag.heightNorm);
                    mp.params[6] = glm::vec4(tag.trampleStrength, tag.windShadowFactor, ws.rainIntensity, ws.shockwaveForce);

                    const int maxSlot = (ws.shockwaveForce > 0.001f) ? 4 : 5;
                    for (int t = 2; t <= 5; ++t) mp.params[t] = glm::vec4(0.0f);
                    if (tag.trampleStrength > 0.001f) {
                        int slot = 2;
                        tramplerQuery.each([&](const Component::Transform& tr, const Component::GrassTrampler& gt) {
                            if (slot <= maxSlot) {
                                mp.params[slot++] = glm::vec4(tr.position.x, tr.position.y, tr.position.z, gt.radius);
                            }
                        });
                    }
                    if (ws.shockwaveForce > 0.001f) {
                        mp.params[5] = ws.shockwaveParams;
                    }

                    it.entity(i).add<Component::MultiMeshParamsDirty>();
                });
        }
    };

} // namespace Module
} // namespace Lu
