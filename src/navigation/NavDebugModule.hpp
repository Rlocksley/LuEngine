#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "ResourceHelpers.hpp"
#include "PipelineConfig.hpp"
#include "Vertex.hpp"
#include "NavComponents.hpp"
#include "NavMeshModule.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"

#include <DetourNavMesh.h>

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

// ============================================================================
//  NavDebugModule: renders baked Recast/Detour NavMesh polygons as 3D lines
//
//      Lu::App("Game")
//          ...
//          .importModule<Lu::Module::NavDebugModule>()
//          .run();
//
//  Uses a single unit line segment mesh registered before App::run() (matching
//  PhysicsDebugModule), so dynamically rebuilt NavMeshes render cleanly at
//  runtime with zero Vulkan geometry allocation.
// ============================================================================

namespace Lu {

struct NavDebugConfig {
    uint32_t capacity{32768};         // max line segments drawn per frame
    bool depthTest{true};
    float yOffset{0.05f};             // lift slightly above floor to avoid Z-fighting
    float pathYOffset{0.14f};         // lift active agent path polylines above NavMesh
    std::string vertexShader{"shader/mesh_basic.vert.spv"};
    std::string fragmentShader{"shader/mesh_basic.frag.spv"};

    glm::vec4 boundaryColor{0.10f, 0.95f, 0.55f, 1.0f};
    glm::vec4 internalColor{0.15f, 0.60f, 0.95f, 1.0f};
    glm::vec4 roadColor{1.00f, 0.85f, 0.25f, 1.0f};
    glm::vec4 mudColor{0.70f, 0.45f, 0.20f, 1.0f};
    glm::vec4 waterColor{0.20f, 0.45f, 1.00f, 1.0f};
    glm::vec4 hazardColor{1.00f, 0.20f, 0.20f, 1.0f};
    glm::vec4 offMeshColor{0.95f, 0.25f, 0.95f, 1.0f};
    glm::vec4 pathColor{1.00f, 0.72f, 0.10f, 1.0f};
};

inline NavDebugConfig& GetNavDebugConfig() {
    static NavDebugConfig config;
    return config;
}

namespace Component {

struct NavDebugHandle {
    std::vector<flecs::entity> edges;
    uint64_t builtVersion{0};
    uint64_t builtGeometryVersion{0};
};

struct NavDebugPathHandle {
    std::vector<flecs::entity> segments;
    uint64_t builtPathVersion{0};
};

} // namespace Component

namespace NavDebugDetail {

struct Assets {
    flecs::entity pipeline;
    flecs::entity segment; // unit segment (0,0,0) -> (0,0,1)
};

inline void destroyRootSafely(flecs::entity root) {
    if (!root || !root.is_alive()) return;
    if (ecs_is_fini(root.world().c_ptr())) return;
    // Destruct child Mesh entities BEFORE the Transform+TransformGpu parent so MeshModule's
    // multi-term OnRemove observer fires exactly once per Mesh instead of per parent term.
    std::vector<flecs::entity> children;
    root.children([&](flecs::entity c) { children.push_back(c); });
    for (flecs::entity c : children) {
        if (c.is_alive()) c.destruct();
    }
    root.destruct();
}

inline void destroyHandle(Component::NavDebugHandle& handle) {
    for (flecs::entity e : handle.edges) {
        destroyRootSafely(e);
    }
    handle.edges.clear();
    handle.builtVersion = 0;
}

inline void destroyPathHandle(Component::NavDebugPathHandle& handle) {
    for (flecs::entity e : handle.segments) {
        destroyRootSafely(e);
    }
    handle.segments.clear();
    handle.builtPathVersion = 0;
}

inline glm::vec4 colorForEdge(unsigned char area, bool isBoundary) {
    const auto& cfg = GetNavDebugConfig();
    if (isBoundary) return cfg.boundaryColor;
    switch (static_cast<NavArea>(area)) {
    case NavArea::Road:   return cfg.roadColor;
    case NavArea::Mud:    return cfg.mudColor;
    case NavArea::Water:  return cfg.waterColor;
    case NavArea::Hazard: return cfg.hazardColor;
    default:              return cfg.internalColor;
    }
}

inline glm::quat rotationFromZ(const glm::vec3& dir) {
    const glm::vec3 z(0.0f, 0.0f, 1.0f);
    const float d = glm::dot(z, dir);
    if (d > 0.9999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.9999f) return glm::angleAxis(3.14159265f, glm::vec3(0.0f, 1.0f, 0.0f));
    return glm::rotation(z, dir);
}

inline void spawnSegment(
    flecs::world& world,
    const Assets& assets,
    const glm::vec3& a,
    const glm::vec3& b,
    const glm::vec4& color,
    std::vector<flecs::entity>& outEdges) {
    const glm::vec3 delta = b - a;
    const float len = glm::length(delta);
    if (len < 1e-4f) return;

    Component::Transform t{};
    t.position = a;
    t.rotation = rotationFromZ(delta / len);
    t.scale = glm::vec3(1.0f, 1.0f, len);

    Component::Material mat{};
    mat.albedo = color;
    mat.ambient = glm::vec4(glm::vec3(color) * 0.6f, color.a);
    mat.emission = glm::vec4(glm::vec3(color) * 0.35f, 0.0f);
    mat.roughness = 1.0f;

    flecs::entity root = world.entity()
        .set<Component::Transform>(t)
        .add<Component::TransformGpu>();

    world.entity()
        .set(flecs::Parent{root})
        .set<Component::Mesh>({.mesh = assets.segment, .pipeline = assets.pipeline})
        .set<Component::Material>(mat);

    outEdges.push_back(root);
}

inline void updateSegment(
    flecs::entity root,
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
    root.set<Component::Transform>(t);

    Component::Material mat{};
    mat.albedo = color;
    mat.ambient = glm::vec4(glm::vec3(color) * 0.6f, color.a);
    mat.emission = glm::vec4(glm::vec3(color) * 0.35f, 0.0f);
    mat.roughness = 1.0f;
    root.children([&](flecs::entity child) {
        if (child.has<Component::Mesh>()) {
            child.set<Component::Material>(mat);
        }
    });
}

inline void rebuildNavMeshDebug(
    flecs::world& world,
    flecs::entity navEntity,
    const Assets& assets,
    const Component::NavMeshRuntime& runtime) {
    const auto& cfg = GetNavDebugConfig();

    Component::NavDebugHandle handle;
    if (auto* existing = navEntity.try_get_mut<Component::NavDebugHandle>()) {
        handle.edges = std::move(existing->edges);
    }
    handle.builtVersion = runtime.version;
    handle.builtGeometryVersion = runtime.geometryVersion;

    struct EdgeSpec {
        glm::vec3 a;
        glm::vec3 b;
        glm::vec4 color;
    };
    std::vector<EdgeSpec> desired;

    const dtNavMesh* mesh = runtime.navMesh.get();
    if (mesh) {
        const glm::vec3 lift(0.0f, cfg.yOffset, 0.0f);
        const int maxTiles = mesh->getMaxTiles();
        for (int ti = 0; ti < maxTiles && desired.size() < cfg.capacity; ++ti) {
            const dtMeshTile* tile = mesh->getTile(ti);
            if (!tile || !tile->header) continue;

            for (int pi = 0; pi < tile->header->polyCount && desired.size() < cfg.capacity; ++pi) {
                const dtPoly& poly = tile->polys[pi];
                if (poly.getType() == DT_POLYTYPE_OFFMESH_CONNECTION) {
                    const float* va = &tile->verts[poly.verts[0] * 3];
                    const float* vb = &tile->verts[poly.verts[1] * 3];
                    desired.push_back({
                        glm::vec3(va[0], va[1], va[2]) + lift * 2.0f,
                        glm::vec3(vb[0], vb[1], vb[2]) + lift * 2.0f,
                        cfg.offMeshColor
                    });
                    continue;
                }

                const unsigned char area = poly.getArea();
                for (int vi = 0; vi < poly.vertCount && desired.size() < cfg.capacity; ++vi) {
                    const int vj = (vi + 1) % poly.vertCount;
                    const unsigned short aIdx = poly.verts[vi];
                    const unsigned short bIdx = poly.verts[vj];
                    const unsigned short nei  = poly.neis[vi];
                    const bool isBoundary = (nei == 0);

                    if (!isBoundary && (nei & DT_EXT_LINK) == 0 && aIdx > bIdx) {
                        continue;
                    }

                    const float* va = &tile->verts[aIdx * 3];
                    const float* vb = &tile->verts[bIdx * 3];
                    desired.push_back({
                        glm::vec3(va[0], va[1], va[2]) + lift,
                        glm::vec3(vb[0], vb[1], vb[2]) + lift,
                        colorForEdge(area, isBoundary)
                    });
                }
            }
        }
    }

    // Pool & update edge entities in-place (zero DestroyMesh/CreateMesh churn on dynamic obstacle updates)
    for (size_t i = 0; i < desired.size(); ++i) {
        if (i < handle.edges.size() && handle.edges[i].is_alive()) {
            updateSegment(handle.edges[i], desired[i].a, desired[i].b, desired[i].color);
        } else {
            spawnSegment(world, assets, desired[i].a, desired[i].b, desired[i].color, handle.edges);
        }
    }

    // Hide any extra pooled edges by collapsing scale to 0
    for (size_t i = desired.size(); i < handle.edges.size(); ++i) {
        if (handle.edges[i].is_alive()) {
            Component::Transform hidden{};
            hidden.scale = glm::vec3(0.0f);
            handle.edges[i].set<Component::Transform>(hidden);
        }
    }

    navEntity.set<Component::NavDebugHandle>(std::move(handle));
}

inline void updateSegmentTransform(
    flecs::entity root,
    const glm::vec3& a,
    const glm::vec3& b) {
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
}

inline void rebuildAgentPathDebug(
    flecs::world& world,
    flecs::entity agentEntity,
    const Assets& assets,
    const Component::NavPath& path) {
    const auto& cfg = GetNavDebugConfig();

    Component::NavDebugPathHandle handle;
    if (auto* existing = agentEntity.try_get_mut<Component::NavDebugPathHandle>()) {
        handle.segments = std::move(existing->segments);
    }
    handle.builtPathVersion = path.pathVersion;

    // Collect desired line segments
    struct Seg { glm::vec3 a, b; };
    std::vector<Seg> desired;
    const glm::vec3 lift(0.0f, cfg.pathYOffset, 0.0f);
    if (path.corners.size() >= 2) {
        desired.reserve(path.corners.size() - 1);
        for (size_t i = 0; i + 1 < path.corners.size(); ++i) {
            desired.push_back({path.corners[i] + lift, path.corners[i + 1] + lift});
        }
    } else if (path.corners.size() == 1) {
        if (const auto* tf = agentEntity.try_get<Component::Transform>()) {
            desired.push_back({tf->position + lift, path.corners[0] + lift});
        }
    }

    // Reuse pooled segment entities (zero DestroyMesh/CreateMesh churn during waypoint transitions)
    for (size_t i = 0; i < desired.size(); ++i) {
        if (i < handle.segments.size() && handle.segments[i].is_alive()) {
            updateSegmentTransform(handle.segments[i], desired[i].a, desired[i].b);
        } else {
            spawnSegment(world, assets, desired[i].a, desired[i].b, cfg.pathColor, handle.segments);
        }
    }

    // Hide any extra pooled segments by collapsing scale to 0
    for (size_t i = desired.size(); i < handle.segments.size(); ++i) {
        if (handle.segments[i].is_alive()) {
            Component::Transform hidden{};
            hidden.scale = glm::vec3(0.0f);
            handle.segments[i].set<Component::Transform>(hidden);
        }
    }

    agentEntity.set<Component::NavDebugPathHandle>(std::move(handle));
}

} // namespace NavDebugDetail

namespace Module {

struct NavDebugModule {
    explicit NavDebugModule(flecs::world& world) {
        using namespace Component;
        using namespace NavDebugDetail;

        world.import<NavMeshModule>();
        world.component<NavDebugHandle>();
        world.component<NavDebugPathHandle>();

        const auto& cfg = GetNavDebugConfig();

        GraphicsPipelineConfig pipe{};
        pipe.name = "MeshPipe::NavDebug";
        pipe.vertexShader = cfg.vertexShader;
        pipe.fragmentShader = cfg.fragmentShader;
        pipe.capacity = cfg.capacity;
        pipe.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
        pipe.cullMode = VK_CULL_MODE_NONE;
        pipe.depthTestEnable = cfg.depthTest;

        NavDebugDetail::Assets assets{};
        assets.pipeline = Lu::Assets::registerMeshPipe(world, pipe);

        const glm::vec4 white(1.0f);
        const std::vector<Vertex::Mesh> segVerts = {
            {{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, white, {0.0f, 0.0f}},
            {{0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, white, {1.0f, 0.0f}},
        };
        const std::vector<uint32_t> segIndices = {0, 1};
        assets.segment = Lu::Assets::registerMeshGeometry(world, "NavDebug::Segment", segVerts, segIndices);

        // Cleanup debug edges when NavMeshState is removed or NavMesh entity is destroyed.
        world.observer<NavDebugHandle>("NavDebugCleanup")
            .event(flecs::OnRemove)
            .each([](flecs::entity, NavDebugHandle& handle) {
                destroyHandle(handle);
            });

        world.observer<const NavMeshState>("NavDebugStateRemoved")
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavMeshState&) {
                if (auto* handle = e.try_get_mut<NavDebugHandle>()) {
                    destroyHandle(*handle);
                    e.remove<NavDebugHandle>();
                }
            });

        // Sync debug wireframe edges whenever a NavMesh finishes baking a new version.
        const flecs::entity navPostUpdate = world.lookup("NavPostUpdate");
        world.system<const NavMeshState>("SyncNavDebug")
            .with<NavMeshReady>()
            .kind(navPostUpdate)
            .immediate()
            .run([assets](flecs::iter& it) {
                struct Pending {
                    flecs::entity entity;
                    std::shared_ptr<NavMeshRuntime> runtime;
                };
                std::vector<Pending> batch;
                while (it.next()) {
                    auto states = it.field<const NavMeshState>(0);
                    for (auto i : it) {
                        const auto& rt = states[i].runtime;
                        if (!rt || !rt->valid()) continue;
                        flecs::entity e = it.entity(i);
                        const auto* handle = e.try_get<NavDebugHandle>();
                        if (!handle ||
                            handle->builtVersion != rt->version ||
                            handle->builtGeometryVersion != rt->geometryVersion) {
                            batch.push_back({e, rt});
                        }
                    }
                }
                flecs::world w = it.world();
                for (const auto& item : batch) {
                    if (!item.entity.is_alive()) continue;
                    rebuildNavMeshDebug(w, item.entity, assets, *item.runtime);
                }
            });
        world.observer<NavDebugPathHandle>("NavDebugPathCleanup")
            .event(flecs::OnRemove)
            .each([](flecs::entity, NavDebugPathHandle& handle) {
                destroyPathHandle(handle);
            });

        world.observer<const NavPath>("NavDebugAgentPathRemoved")
            .event(flecs::OnRemove)
            .each([](flecs::entity e, const NavPath&) {
                if (auto* handle = e.try_get_mut<NavDebugPathHandle>()) {
                    destroyPathHandle(*handle);
                    e.remove<NavDebugPathHandle>();
                }
            });

        // Sync active agent path polylines whenever NavPath::pathVersion changes.
        world.system<const NavPath>("SyncNavPathDebug")
            .kind(navPostUpdate)
            .immediate()
            .run([assets](flecs::iter& it) {
                std::vector<flecs::entity> batch;
                while (it.next()) {
                    auto paths = it.field<const NavPath>(0);
                    for (auto i : it) {
                        flecs::entity e = it.entity(i);
                        const auto* handle = e.try_get<NavDebugPathHandle>();
                        if (!handle || handle->builtPathVersion != paths[i].pathVersion) {
                            batch.push_back(e);
                        }
                    }
                }
                flecs::world w = it.world();
                for (flecs::entity e : batch) {
                    if (!e.is_alive()) continue;
                    if (const auto* path = e.try_get<NavPath>()) {
                        rebuildAgentPathDebug(w, e, assets, *path);
                    }
                }
            });
    }
};

} // namespace Module
} // namespace Lu
