#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "ResourceHelpers.hpp"
#include "PipelineConfig.hpp"
#include "Vertex.hpp"
#include "AIComponents.hpp"
#include "AIBlackboard.hpp"
#include "AIPerception.hpp"
#include "AIModule.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// ============================================================================
//  AIDebugModule: renders AI vision cones, target tethers, and state colors
//
//      Lu::App("Game")
//          ...
//          .importModule<Lu::Module::AIDebugModule>()
//          .run();
//
//  Pools unit line segment entities in-place (matching NavDebugModule) so
//  moving vision cones and dynamic target lines cause zero Vulkan allocations
//  or DestroyMesh races.
// ============================================================================

namespace Lu {

struct AIDebugConfig {
    uint32_t arcSegments{10};          // Curved arc subdivisions per vision cone
    float yOffset{0.18f};              // Lift cone lines slightly above floor
    bool depthTest{true};
    bool drawTargetTether{true};       // Line from guard to perceived / investigated point
    std::string vertexShader{"shader/mesh_basic.vert.spv"};
    std::string fragmentShader{"shader/mesh_basic.frag.spv"};

    glm::vec4 idleColor{0.55f, 0.65f, 0.78f, 1.0f};
    glm::vec4 patrolColor{0.20f, 0.90f, 0.45f, 1.0f};
    glm::vec4 investigateColor{1.00f, 0.85f, 0.15f, 1.0f};
    glm::vec4 chaseColor{1.00f, 0.35f, 0.12f, 1.0f};
    glm::vec4 attackColor{1.00f, 0.10f, 0.15f, 1.0f};
    glm::vec4 fleeColor{0.88f, 0.25f, 0.95f, 1.0f};
    glm::vec4 tetherColor{1.00f, 0.95f, 0.35f, 1.0f};
};

inline AIDebugConfig& GetAIDebugConfig() {
    static AIDebugConfig config;
    return config;
}

namespace AI {

// Returns the debug color corresponding to an entity's active AIState::* tag.
inline glm::vec4 colorForState(flecs::entity e) {
    const auto& cfg = GetAIDebugConfig();
    if (e.has<AIState::Attack>())      return cfg.attackColor;
    if (e.has<AIState::Chase>())       return cfg.chaseColor;
    if (e.has<AIState::Flee>())        return cfg.fleeColor;
    if (e.has<AIState::Investigate>()) return cfg.investigateColor;
    if (e.has<AIState::Patrol>())      return cfg.patrolColor;
    return cfg.idleColor;
}

} // namespace AI

namespace Component {

struct AIDebugConeHandle {
    std::vector<flecs::entity> segments;
    glm::vec4 lastColor{-1.0f};
};

} // namespace Component

namespace AIDebugDetail {

struct Assets {
    flecs::entity pipeline;
    flecs::entity segment; // unit segment (0,0,0) -> (0,0,1)
};

inline void destroyRootSafely(flecs::entity root) {
    if (!root || !root.is_alive()) return;
    if (ecs_is_fini(root.world().c_ptr())) return;
    std::vector<flecs::entity> children;
    root.children([&](flecs::entity c) { children.push_back(c); });
    for (flecs::entity c : children) {
        if (c.is_alive()) c.destruct();
    }
    root.destruct();
}

inline void destroyHandle(Component::AIDebugConeHandle& handle) {
    for (flecs::entity e : handle.segments) {
        destroyRootSafely(e);
    }
    handle.segments.clear();
}

inline glm::quat rotationFromZ(const glm::vec3& dir) {
    const glm::vec3 z(0.0f, 0.0f, 1.0f);
    const float d = glm::dot(z, dir);
    if (d > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.9999f) return glm::angleAxis(3.14159265f, glm::vec3(0.0f, 1.0f, 0.0f));
    return glm::rotation(z, dir);
}

inline flecs::entity spawnSegment(
    flecs::world& world,
    const Assets& assets,
    const glm::vec3& a,
    const glm::vec3& b,
    const glm::vec4& color) {
    const glm::vec3 delta = b - a;
    const float len = glm::length(delta);

    Component::Transform t{};
    if (len < 1e-4f) {
        t.position = a;
        t.scale = glm::vec3(0.0f);
    } else {
        t.position = a;
        t.rotation = rotationFromZ(delta / len);
        t.scale = glm::vec3(1.0f, 1.0f, len);
    }

    Component::Material mat{};
    mat.albedo = color;
    mat.ambient = glm::vec4(glm::vec3(color) * 0.65f, color.a);
    mat.emission = glm::vec4(glm::vec3(color) * 0.45f, 0.0f);
    mat.roughness = 1.0f;

    flecs::entity root = world.entity()
        .set<Component::Transform>(t)
        .set<Component::WorldTransform>(Component::WorldTransform(t))
        .add<Component::TransformGpu>();

    world.entity()
        .set(flecs::Parent{root})
        .set<Component::Mesh>({.mesh = assets.segment, .pipeline = assets.pipeline})
        .set<Component::Material>(mat);

    return root;
}

inline void updateSegment(
    flecs::entity root,
    const glm::vec3& a,
    const glm::vec3& b,
    const glm::vec4& color,
    bool updateColor) {
    const glm::vec3 delta = b - a;
    const float len = glm::length(delta);

    Component::Transform t{};
    if (len < 1e-4f) {
        t.position = a;
        t.scale = glm::vec3(0.0f);
    } else {
        t.position = a;
        t.rotation = rotationFromZ(delta / len);
        t.scale = glm::vec3(1.0f, 1.0f, len);
    }
    root.set<Component::Transform>(t);

    if (updateColor) {
        Component::Material mat{};
        mat.albedo = color;
        mat.ambient = glm::vec4(glm::vec3(color) * 0.65f, color.a);
        mat.emission = glm::vec4(glm::vec3(color) * 0.45f, 0.0f);
        mat.roughness = 1.0f;

        root.children([&](flecs::entity child) {
            if (child.has<Component::Material>()) {
                child.set<Component::Material>(mat);
            }
        });
    }
}

inline Assets ensureAssets(flecs::world& world) {
    const auto& cfg = GetAIDebugConfig();

    GraphicsPipelineConfig pipe{};
    pipe.name            = "MeshPipe::AIDebugLine";
    pipe.vertexShader    = cfg.vertexShader;
    pipe.fragmentShader  = cfg.fragmentShader;
    pipe.capacity        = 8192;
    pipe.topology        = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    pipe.cullMode        = VK_CULL_MODE_NONE;
    pipe.depthTestEnable = cfg.depthTest;

    Assets assets{};
    assets.pipeline = Lu::Assets::registerMeshPipe(world, pipe);

    const glm::vec4 white(1.0f);
    const std::vector<Vertex::Mesh> segVerts = {
        {{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, white, {0.0f, 0.0f}},
        {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, white, {1.0f, 0.0f}},
    };
    const std::vector<uint32_t> segIndices = {0, 1};
    assets.segment = Lu::Assets::registerMeshGeometry(world, "AIDebug::Segment", segVerts, segIndices);

    return assets;
}

} // namespace AIDebugDetail

namespace Module {

struct AIDebugModule {
    explicit AIDebugModule(flecs::world& world) {
        using namespace Component;

        world.import<AIModule>();
        world.component<AIDebugConeHandle>();

        const AIDebugDetail::Assets assets = AIDebugDetail::ensureAssets(world);

        // Cleanup observer when AIVisionSensor is removed from an entity
        world.observer<AIDebugConeHandle>("AIDebugOnRemoveSensor")
            .event(flecs::OnRemove)
            .with<AIVisionSensor>()
            .each([](flecs::entity e, AIDebugConeHandle& h) {
                AIDebugDetail::destroyHandle(h);
                if (e.is_alive() && !ecs_is_fini(e.world().c_ptr())) {
                    e.remove<AIDebugConeHandle>();
                }
            });

        // Update pooled vision cone segments & target tethers every frame after AIAct
        auto aiAct = world.lookup("AIAct");
        auto qSensors = world.query_builder<const AIVisionSensor>().build();

        auto sysBuilder = world.system("AIDebugUpdate")
            .immediate();
        if (aiAct.is_alive()) {
            sysBuilder.kind(aiAct);
        } else {
            sysBuilder.kind(flecs::OnUpdate);
        }

        sysBuilder.run([assets, qSensors](flecs::iter& it) {
            auto world = it.world();
            const auto& cfg = GetAIDebugConfig();
            const uint32_t arcSegs = std::max<uint32_t>(cfg.arcSegments, 4u);
            // 2 radial edges + arcSegs arc chords + 1 optional target tether
            const size_t totalSlots = 2u + arcSegs + (cfg.drawTargetTether ? 1u : 0u);
            const auto& stdKeys = AI::Detail::StandardBlackboardKeys::get();

            std::vector<flecs::entity> entities;
            qSensors.each([&](flecs::entity e, const AIVisionSensor&) {
                entities.push_back(e);
            });

            for (flecs::entity e : entities) {
                if (!e.is_alive()) continue;

                // Ensure handle exists before mutating segments
                if (!e.has<AIDebugConeHandle>()) {
                    e.set<AIDebugConeHandle>({});
                }

                const auto* sensor = e.try_get<AIVisionSensor>();
                if (!sensor) continue;

                const glm::vec3 pos = AI::Detail::resolveWorldPos(e);
                const glm::quat rot = AI::Detail::resolveWorldRot(e);
                glm::vec3 fwd = rot * glm::vec3(0.0f, 0.0f, 1.0f);
                fwd.y = 0.0f;
                const float fLen = glm::length(fwd);
                fwd = (fLen > 1e-4f) ? (fwd / fLen) : glm::vec3(0.0f, 0.0f, 1.0f);

                const float baseYaw = std::atan2(fwd.x, fwd.z);
                const float halfFovRad = glm::radians(sensor->fovDegrees * 0.5f);
                const float range = std::max(sensor->range, 0.5f);
                const glm::vec3 apex(pos.x, pos.y + cfg.yOffset, pos.z);
                const glm::vec4 coneColor = AI::colorForState(e);

                struct SegSpec { glm::vec3 a; glm::vec3 b; glm::vec4 color; };
                std::vector<SegSpec> specs;
                specs.reserve(totalSlots);

                auto pointAt = [&](float yaw) {
                    return apex + glm::vec3(std::sin(yaw) * range, 0.0f, std::cos(yaw) * range);
                };

                const float leftYaw  = baseYaw - halfFovRad;
                const float rightYaw = baseYaw + halfFovRad;
                specs.push_back({apex, pointAt(leftYaw), coneColor});
                specs.push_back({apex, pointAt(rightYaw), coneColor});

                for (uint32_t i = 0; i < arcSegs; ++i) {
                    const float t0 = static_cast<float>(i) / static_cast<float>(arcSegs);
                    const float t1 = static_cast<float>(i + 1) / static_cast<float>(arcSegs);
                    const float y0 = leftYaw + (rightYaw - leftYaw) * t0;
                    const float y1 = leftYaw + (rightYaw - leftYaw) * t1;
                    specs.push_back({pointAt(y0), pointAt(y1), coneColor});
                }

                if (cfg.drawTargetTether) {
                    glm::vec3 tetherEnd = apex; // collapsed (zero-length) by default
                    if (const auto* bb = e.try_get<AIBlackboard>()) {
                        if (bb->getBool(stdKeys.hasVisualTarget, false)) {
                            tetherEnd = bb->getVec3(stdKeys.lastKnownTargetPos, apex);
                            tetherEnd.y = std::max(tetherEnd.y, apex.y);
                        } else if (e.has<AIState::Investigate>() && bb->getBool(stdKeys.hasHeardNoise, false)) {
                            tetherEnd = bb->getVec3(stdKeys.heardNoisePos, apex);
                            tetherEnd.y = std::max(tetherEnd.y, apex.y);
                        }
                    }
                    specs.push_back({apex + glm::vec3(0.0f, 0.45f, 0.0f), tetherEnd, cfg.tetherColor});
                }

                auto* handle = e.try_get_mut<AIDebugConeHandle>();
                if (!handle) continue;

                const bool newlySpawned = handle->segments.size() < specs.size();
                while (handle->segments.size() < specs.size()) {
                    const auto& sp = specs[handle->segments.size()];
                    handle->segments.push_back(AIDebugDetail::spawnSegment(world, assets, sp.a, sp.b, sp.color));
                    handle = e.try_get_mut<AIDebugConeHandle>();
                    if (!handle) break;
                }
                if (!handle) continue;

                const bool colorChanged = (coneColor != handle->lastColor);
                handle->lastColor = coneColor;

                if (!newlySpawned) {
                    for (size_t i = 0; i < specs.size(); ++i) {
                        AIDebugDetail::updateSegment(handle->segments[i], specs[i].a, specs[i].b, specs[i].color, colorChanged);
                    }
                }
            }
        });
    }
};

} // namespace Module
} // namespace Lu
