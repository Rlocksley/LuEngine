#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "ResourceHelpers.hpp"
#include "PipelineConfig.hpp"
#include "Vertex.hpp"
#include "PhysicsComponents.hpp"
#include "PhysicsModule.hpp"
#include "CharacterCapsule.hpp"
#include "../core/component/Material.hpp"
#include "../core/component/Mesh.hpp"
#include "../core/component/Transform.hpp"
#include "../core/component/TransformGpu.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace Lu {

struct PhysicsDebugConfig {
    uint32_t capacity{8192};
    bool depthTest{true};
    std::string vertexShader{"shader/mesh_basic.vert.spv"};
    std::string fragmentShader{"shader/mesh_basic.frag.spv"};
    uint32_t sphereSegments{20};
    uint32_t sphereRings{10};

    glm::vec4 staticColor{0.25f, 0.55f, 1.00f, 1.0f};
    glm::vec4 kinematicColor{1.00f, 0.85f, 0.20f, 1.0f};
    glm::vec4 dynamicColor{0.25f, 1.00f, 0.35f, 1.0f};
    glm::vec4 sleepingDynamicColor{0.12f, 0.48f, 0.20f, 1.0f};
    glm::vec4 inactiveColor{0.18f, 0.85f, 0.95f, 1.0f};
    glm::vec4 sensorColor{0.95f, 0.30f, 1.00f, 1.0f};
    glm::vec4 sensorActiveColor{1.00f, 0.70f, 1.00f, 1.0f};
    glm::vec4 characterColor{1.00f, 0.50f, 0.15f, 1.0f};
    glm::vec4 characterRigidBodyColor{1.00f, 0.80f, 0.20f, 1.0f};
    glm::vec4 constraintColor{1.00f, 0.92f, 0.25f, 1.0f};
    glm::vec4 terrainActiveColor{0.25f, 0.85f, 0.45f, 1.0f};
    glm::vec4 terrainInactiveColor{0.35f, 0.38f, 0.42f, 1.0f};
};

inline PhysicsDebugConfig& GetPhysicsDebugConfig() {
    static PhysicsDebugConfig config;
    return config;
}

namespace Component {

struct PhysicsDebugPart {
    flecs::entity owner;
    flecs::entity meshEntity;
    glm::vec3 offset{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};
    glm::vec4 lastColor{0.0f};
};

struct PhysicsDebugHandle {
    std::vector<flecs::entity> parts;
};

struct PhysicsDebugConstraintLine {
    flecs::entity constraintEntity;
};

} // namespace Component

namespace PhysicsDebugDetail {

struct Assets {
    flecs::entity pipeline;
    flecs::entity box;
    flecs::entity sphere;
    flecs::entity hemisphereUp;
    flecs::entity hemisphereDown;
    flecs::entity cylinder;
    flecs::entity unitLine; // (0,0,0) -> (0,1,0)
};

struct MeshData {
    std::vector<Vertex::Mesh> vertices;
    std::vector<uint32_t> indices;
};

inline MeshData makeBox() {
    MeshData m;
    const glm::vec4 white(1.0f);
    for (int y : {-1, 1}) for (int z : {-1, 1}) for (int x : {-1, 1}) {
        const glm::vec3 p(0.5f * x, 0.5f * y, 0.5f * z);
        m.vertices.push_back({p, glm::normalize(p), white, {0.0f, 0.0f}});
    }
    for (uint32_t i = 0; i < 8; ++i)
        for (uint32_t bit : {1u, 2u, 4u})
            if ((i & bit) == 0) { m.indices.push_back(i); m.indices.push_back(i | bit); }
    return m;
}

struct ProfilePoint { float y, radius, ny, nr; };

inline MeshData makeWireLathe(const std::vector<ProfilePoint>& profile, uint32_t segments) {
    constexpr float kTwoPi = 6.28318530718f;
    MeshData m;
    const glm::vec4 white(1.0f);
    segments = std::max(segments, 3u);
    for (size_t r = 0; r < profile.size(); ++r) {
        for (uint32_t s = 0; s < segments; ++s) {
            const float a = kTwoPi * static_cast<float>(s) / segments;
            const float c = std::cos(a), sn = std::sin(a);
            m.vertices.push_back({{profile[r].radius * c, profile[r].y, profile[r].radius * sn},
                glm::normalize(glm::vec3(profile[r].nr * c, profile[r].ny, profile[r].nr * sn)), white,
                {static_cast<float>(s) / segments, static_cast<float>(r) / std::max<size_t>(profile.size() - 1, 1)}});
        }
    }
    const uint32_t ringCount = static_cast<uint32_t>(profile.size());
    for (uint32_t r = 0; r < ringCount; ++r) {
        for (uint32_t s = 0; s < segments; ++s) {
            const uint32_t current = r * segments + s;
            m.indices.push_back(current); m.indices.push_back(r * segments + (s + 1) % segments);
            if (r + 1 < ringCount) {
                m.indices.push_back(current); m.indices.push_back((r + 1) * segments + s);
            }
        }
    }
    return m;
}

inline MeshData makeSphere(uint32_t rings, uint32_t segments, bool up, bool full) {
    constexpr float kHalfPi = 1.57079632679f;
    rings = std::max(rings, 2u);
    std::vector<ProfilePoint> profile;
    const uint32_t steps = full ? rings * 2 : rings;
    for (uint32_t i = 0; i <= steps; ++i) {
        float angle;
        if (full)    angle = -kHalfPi + kHalfPi * 2.0f * i / steps;
        else if (up) angle = kHalfPi * i / steps;
        else         angle = -kHalfPi + kHalfPi * i / steps;
        const float y = std::sin(angle), r = std::cos(angle);
        profile.push_back({y, r, y, r});
    }
    return makeWireLathe(profile, segments);
}

inline MeshData makeCylinder(uint32_t segments) {
    return makeWireLathe({{-1.0f, 1.0f, 0.0f, 1.0f}, {1.0f, 1.0f, 0.0f, 1.0f}}, segments);
}

inline MeshData makeUnitLine() {
    MeshData m;
    const glm::vec4 white(1.0f);
    m.vertices.push_back({{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, white, {0.0f, 0.0f}});
    m.vertices.push_back({{0.0f, 1.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, white, {0.0f, 1.0f}});
    m.indices = {0, 1};
    return m;
}

inline void orientSegmentTransform(Lu::Component::Transform& t, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 delta = b - a;
    const float len = glm::length(delta);
    t.position = a;
    t.scale = glm::vec3(1.0f, std::max(len, 1e-4f), 1.0f);
    if (len < 1e-5f) {
        t.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        return;
    }
    const glm::vec3 dir = delta / len;
    const glm::vec3 up(0.0f, 1.0f, 0.0f);
    const float d = glm::dot(up, dir);
    if (d > 0.9999f) {
        t.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    } else if (d < -0.9999f) {
        t.rotation = glm::angleAxis(3.14159265f, glm::vec3(1.0f, 0.0f, 0.0f));
    } else {
        t.rotation = glm::rotation(up, dir);
    }
}

inline flecs::entity registerMesh(flecs::world& world, const std::string& name, const MeshData& m) {
    return Lu::Assets::registerMeshGeometry(world, name, m.vertices, m.indices);
}

struct PartSpec {
    flecs::entity mesh;
    glm::vec3 offset{0.0f};
    glm::quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    glm::vec3 scale{1.0f};
};

inline Lu::Component::Material makeDebugMaterial(const glm::vec4& color) {
    Lu::Component::Material material{};
    material.albedo = color;
    material.ambient = glm::vec4(glm::vec3(color) * 0.5f, color.a);
    material.emission = glm::vec4(glm::vec3(color) * 0.25f, 0.0f);
    material.roughness = 1.0f;
    return material;
}

inline glm::vec4 resolveRigidBodyColor(flecs::entity owner, const Lu::Component::RigidBodyDesc& d) {
    const auto& cfg = GetPhysicsDebugConfig();
    if (owner.has<Lu::Component::PhysicsFrozenByTerrain>() || owner.has<Lu::Component::PhysicsInactive>()) return cfg.inactiveColor;
    if (d.isSensor) return cfg.sensorColor;
    if (d.kind == Lu::Component::BodyKind::Static)    return cfg.staticColor;
    if (d.kind == Lu::Component::BodyKind::Kinematic) return cfg.kinematicColor;
    if (owner.has<Lu::Component::PhysicsSleeping>())  return cfg.sleepingDynamicColor;
    return cfg.dynamicColor;
}

inline glm::vec4 resolveTerrainColor(flecs::entity chunk) {
    const auto& cfg = GetPhysicsDebugConfig();
    return chunk.has<Lu::Component::PhysicsActive>() ? cfg.terrainActiveColor : cfg.terrainInactiveColor;
}

inline void spawnTerrainChunkBounds(flecs::entity e, const Assets& assets, const Lu::Component::TerrainChunk& c) {
    using namespace Lu::Component;
    if (e.has<PhysicsDebugHandle>() || c.heights.empty()) return;
    flecs::world world = e.world();

    float minH = FLT_MAX, maxH = -FLT_MAX;
    for (float h : c.heights) {
        if (h == TerrainChunk::kHoleValue) continue;
        minH = std::min(minH, h * c.heightScale);
        maxH = std::max(maxH, h * c.heightScale);
    }
    if (minH > maxH) { minH = 0.0f; maxH = 0.0f; }
    const float s = c.worldSize();
    const float height = std::max(maxH - minH, 0.25f);
    const glm::vec3 center(c.origin.x + s * 0.5f, c.origin.y + (minH + maxH) * 0.5f, c.origin.z + s * 0.5f);
    const glm::vec3 scale(s, height, s);

    const glm::vec4 color = resolveTerrainColor(e);
    Transform t{};
    t.position = center;
    t.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    t.scale = scale;

    flecs::entity root = world.entity()
        .set<Transform>(t)
        .add<TransformGpu>();
    flecs::entity meshEnt = world.entity()
        .set(flecs::Parent{root})
        .set<Lu::Component::Mesh>({.mesh = assets.box, .pipeline = assets.pipeline})
        .set<Lu::Component::Material>(makeDebugMaterial(color));

    root.set<PhysicsDebugPart>({e, meshEnt, center, glm::quat(1.0f, 0.0f, 0.0f, 0.0f), scale, color});
    PhysicsDebugHandle handle;
    handle.parts.push_back(root);
    e.set<PhysicsDebugHandle>(std::move(handle));
}

inline void appendShapeParts(flecs::world world, const Assets& assets,
                             Lu::Component::ShapeKind kind,
                             const glm::vec3& halfExtents,
                             const glm::vec3& baseOffset,
                             const glm::quat& baseRot,
                             flecs::entity_t meshAsset,
                             const glm::vec3& meshScale,
                             const std::vector<glm::vec3>& convexPoints,
                             std::vector<PartSpec>& out) {
    switch (kind) {
    case Lu::Component::ShapeKind::Box:
        out.push_back({assets.box, baseOffset, baseRot, halfExtents * 2.0f});
        break;
    case Lu::Component::ShapeKind::Sphere:
        out.push_back({assets.sphere, baseOffset, baseRot, glm::vec3(halfExtents.x)});
        break;
    case Lu::Component::ShapeKind::Cylinder:
        out.push_back({assets.cylinder, baseOffset, baseRot, glm::vec3(halfExtents.x, halfExtents.y, halfExtents.x)});
        break;
    case Lu::Component::ShapeKind::Capsule: {
        const float r = halfExtents.x, h = halfExtents.y;
        out.push_back({assets.cylinder,       baseOffset,                                       baseRot, glm::vec3(r, h, r)});
        out.push_back({assets.hemisphereUp,   baseOffset + baseRot * glm::vec3(0.0f,  h, 0.0f), baseRot, glm::vec3(r)});
        out.push_back({assets.hemisphereDown, baseOffset + baseRot * glm::vec3(0.0f, -h, 0.0f), baseRot, glm::vec3(r)});
        break;
    }
    case Lu::Component::ShapeKind::ConvexHull:
    case Lu::Component::ShapeKind::TriangleMesh: {
        glm::vec3 mn(FLT_MAX), mx(-FLT_MAX);
        bool hasBounds = false;
        if (!convexPoints.empty()) {
            for (const auto& p : convexPoints) { mn = glm::min(mn, p * meshScale); mx = glm::max(mx, p * meshScale); }
            hasBounds = true;
        } else if (meshAsset != 0) {
            flecs::entity asset(world, meshAsset);
            if (const auto* geo = asset.is_alive() ? asset.try_get<Lu::Component::CpuMeshGeometry>() : nullptr) {
                if (geo->data && !geo->data->empty()) {
                    mn = geo->data->boundsMin * meshScale;
                    mx = geo->data->boundsMax * meshScale;
                    hasBounds = true;
                }
            }
        }
        if (hasBounds) {
            const glm::vec3 center = 0.5f * (mn + mx);
            const glm::vec3 size = glm::max(glm::abs(mx - mn), glm::vec3(0.05f));
            out.push_back({assets.box, baseOffset + baseRot * center, baseRot, size});
        } else {
            out.push_back({assets.box, baseOffset, baseRot, halfExtents * 2.0f});
        }
        break;
    }
    case Lu::Component::ShapeKind::Compound:
        break;
    }
}

inline void spawnParts(flecs::entity owner, const Assets& assets, const std::vector<PartSpec>& specs,
                       const glm::vec4& color) {
    using namespace Lu::Component;
    if (owner.has<PhysicsDebugHandle>() || specs.empty()) return;

    flecs::world world = owner.world();
    const auto* ownerTransformPtr = owner.try_get<Transform>();
    if (!ownerTransformPtr) return;
    const Transform& ownerTransform = *ownerTransformPtr;

    const Material material = makeDebugMaterial(color);

    PhysicsDebugHandle handle;
    handle.parts.reserve(specs.size());
    for (const auto& spec : specs) {
        Transform t{};
        t.position = ownerTransform.position + ownerTransform.rotation * spec.offset;
        t.rotation = ownerTransform.rotation * spec.rotation;
        t.scale = spec.scale;

        flecs::entity root = world.entity()
            .set<Transform>(t)
            .add<TransformGpu>();

        flecs::entity meshEnt = world.entity()
            .set(flecs::Parent{root})
            .set<Lu::Component::Mesh>({.mesh = spec.mesh, .pipeline = assets.pipeline})
            .set<Lu::Component::Material>(material);

        root.set<PhysicsDebugPart>({owner, meshEnt, spec.offset, spec.rotation, spec.scale, color});
        handle.parts.push_back(root);
    }
    owner.set<PhysicsDebugHandle>(std::move(handle));
}

inline void spawnRigidBody(flecs::entity e, const Assets& assets, const Lu::Component::RigidBodyDesc& d) {
    const glm::vec4 color = resolveRigidBodyColor(e, d);
    std::vector<PartSpec> specs;
    const glm::quat baseRot = glm::normalize(d.localRotation);

    if (d.shape == Lu::Component::ShapeKind::Compound) {
        for (const auto& sub : d.subShapes) {
            const glm::vec3 subOff = d.localOffset + baseRot * sub.localOffset;
            const glm::quat subRot = baseRot * glm::normalize(sub.localRotation);
            appendShapeParts(e.world(), assets, sub.shape, sub.halfExtents, subOff, subRot,
                             sub.meshAsset, sub.meshScale, sub.convexPoints, specs);
        }
    } else {
        appendShapeParts(e.world(), assets, d.shape, d.halfExtents, d.localOffset, baseRot,
                         d.meshAsset, d.meshScale, d.convexPoints, specs);
    }
    spawnParts(e, assets, specs, color);
}

inline glm::vec4 resolveSensorColor(flecs::entity owner) {
    const auto& cfg = GetPhysicsDebugConfig();
    if (owner.has<Lu::Component::PhysicsInactive>()) return cfg.inactiveColor;
    if (owner.has<Lu::Component::Overlapping>(flecs::Wildcard)) return cfg.sensorActiveColor;
    return cfg.sensorColor;
}

inline void spawnSensor(flecs::entity e, const Assets& assets, const Lu::Component::PhysicsSensor& s) {
    const glm::vec4 color = resolveSensorColor(e);
    std::vector<PartSpec> specs;
    const glm::quat baseRot = glm::normalize(s.localRotation);

    if (s.shape == Lu::Component::ShapeKind::Compound) {
        for (const auto& sub : s.subShapes) {
            const glm::vec3 subOff = s.localOffset + baseRot * sub.localOffset;
            const glm::quat subRot = baseRot * glm::normalize(sub.localRotation);
            appendShapeParts(e.world(), assets, sub.shape, sub.halfExtents, subOff, subRot,
                             sub.meshAsset, sub.meshScale, sub.convexPoints, specs);
        }
    } else {
        appendShapeParts(e.world(), assets, s.shape, s.halfExtents, s.localOffset, baseRot,
                         s.meshAsset, s.meshScale, s.convexPoints, specs);
    }
    spawnParts(e, assets, specs, color);
}

inline void spawnFeetCapsule(flecs::entity e, const Assets& assets, float radius, float halfHeight, const glm::vec4& color) {
    const float lift = halfHeight + radius;
    const glm::quat id(1.0f, 0.0f, 0.0f, 0.0f);
    std::vector<PartSpec> parts = {
        {assets.cylinder,       glm::vec3(0.0f, lift, 0.0f),              id, glm::vec3(radius, halfHeight, radius)},
        {assets.hemisphereUp,   glm::vec3(0.0f, lift + halfHeight, 0.0f), id, glm::vec3(radius)},
        {assets.hemisphereDown, glm::vec3(0.0f, lift - halfHeight, 0.0f), id, glm::vec3(radius)},
    };
    spawnParts(e, assets, parts, color);
}

inline void spawnCharacter(flecs::entity e, const Assets& assets, const Lu::Component::CharacterCapsule& c) {
    spawnFeetCapsule(e, assets, c.radius, c.halfHeight, GetPhysicsDebugConfig().characterColor);
}

inline void spawnConstraintLine(flecs::entity e, const Assets& assets) {
    using namespace Lu::Component;
    if (e.has<PhysicsDebugHandle>()) return;
    flecs::world world = e.world();

    Transform t{};
    flecs::entity root = world.entity()
        .set<Transform>(t)
        .add<TransformGpu>()
        .set<PhysicsDebugConstraintLine>({e});

    world.entity()
        .set(flecs::Parent{root})
        .set<Lu::Component::Mesh>({.mesh = assets.unitLine, .pipeline = assets.pipeline})
        .set<Lu::Component::Material>(makeDebugMaterial(GetPhysicsDebugConfig().constraintColor));

    PhysicsDebugHandle handle;
    handle.parts.push_back(root);
    e.set<PhysicsDebugHandle>(std::move(handle));
}

} // namespace PhysicsDebugDetail

namespace Module {

struct PhysicsDebug {
    PhysicsDebug(flecs::world& world) {
        using namespace Lu::Component;
        using namespace PhysicsDebugDetail;

        world.import<Lu::Module::PhysicsModule>();
        world.component<PhysicsDebugPart>();
        world.component<PhysicsDebugHandle>();
        world.component<PhysicsDebugConstraintLine>();

        const auto& cfg = GetPhysicsDebugConfig();
        auto assets = std::make_shared<PhysicsDebugDetail::Assets>();
        assets->box = registerMesh(world, "Mesh::PhysicsDebugBox", makeBox());
        assets->sphere = registerMesh(world, "Mesh::PhysicsDebugSphere", makeSphere(cfg.sphereRings, cfg.sphereSegments, true, true));
        assets->hemisphereUp = registerMesh(world, "Mesh::PhysicsDebugHemisphereUp", makeSphere(cfg.sphereRings, cfg.sphereSegments, true, false));
        assets->hemisphereDown = registerMesh(world, "Mesh::PhysicsDebugHemisphereDown", makeSphere(cfg.sphereRings, cfg.sphereSegments, false, false));
        assets->cylinder = registerMesh(world, "Mesh::PhysicsDebugCylinder", makeCylinder(cfg.sphereSegments));
        assets->unitLine = registerMesh(world, "Mesh::PhysicsDebugUnitLine", makeUnitLine());
        assets->pipeline = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PhysicsDebug", .capacity = cfg.capacity,
            .vertexShader = cfg.vertexShader, .fragmentShader = cfg.fragmentShader,
            .topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST,
            .cullMode = VK_CULL_MODE_NONE,
            .depthTestEnable = cfg.depthTest});

        world.component<PhysicsDebugHandle>().on_remove([](flecs::entity owner, PhysicsDebugHandle& h) {
            if (ecs_is_fini(owner.world().c_ptr())) return;
            for (auto& part : h.parts) {
                if (part.is_alive()) part.destruct();
            }
            h.parts.clear();
        });

        world.observer<const RigidBodyDesc, const Lu::Component::Transform>("PhysicsDebugCreateRigidBody")
            .event(flecs::OnAdd).with<PhysicsBody>()
            .each([assets](flecs::entity e, const RigidBodyDesc& d, const Lu::Component::Transform&) {
                spawnRigidBody(e, *assets, d);
            });

        world.observer<const PhysicsSensor, const Lu::Component::Transform>("PhysicsDebugCreateSensor")
            .event(flecs::OnAdd).with<PhysicsBody>()
            .each([assets](flecs::entity e, const PhysicsSensor& s, const Lu::Component::Transform&) {
                spawnSensor(e, *assets, s);
            });

        world.observer<const TerrainChunk>("PhysicsDebugCreateTerrain")
            .event(flecs::OnAdd).with<PhysicsBody>()
            .each([assets](flecs::entity e, const TerrainChunk& c) {
                spawnTerrainChunkBounds(e, *assets, c);
            });

        world.observer<const CharacterCapsule, const Lu::Component::Transform>("PhysicsDebugCreateCharacter")
            .event(flecs::OnSet)
            .each([assets](flecs::entity e, const CharacterCapsule& c, const Lu::Component::Transform&) {
                spawnCharacter(e, *assets, c);
            });

        world.observer<const CharacterRigidBodyDesc, const Lu::Component::Transform>("PhysicsDebugCreateCharRB")
            .event(flecs::OnAdd).with<CharacterRigidBody>()
            .each([assets](flecs::entity e, const CharacterRigidBodyDesc& d, const Lu::Component::Transform&) {
                spawnFeetCapsule(e, *assets, d.standingRadius, d.standingHalfHeight, GetPhysicsDebugConfig().characterRigidBodyColor);
            });

        world.observer<const CharacterVirtualDesc, const Lu::Component::Transform>("PhysicsDebugCreateCharVirt")
            .event(flecs::OnAdd).with<CharacterVirtual>()
            .each([assets](flecs::entity e, const CharacterVirtualDesc& d, const Lu::Component::Transform&) {
                spawnFeetCapsule(e, *assets, d.standingRadius, d.standingHalfHeight, GetPhysicsDebugConfig().characterColor);
            });

        world.observer<const PhysicsConstraint>("PhysicsDebugCreateConstraint")
            .event(flecs::OnAdd).with<PhysicsConstraintHandle>()
            .each([assets](flecs::entity e, const PhysicsConstraint&) {
                spawnConstraintLine(e, *assets);
            });

        world.observer<>("PhysicsDebugDestroyRigidBody")
            .with<PhysicsBody>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e) { e.remove<PhysicsDebugHandle>(); });

        world.observer<>("PhysicsDebugDestroyCharacter")
            .with<CharacterCapsule>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e) { e.remove<PhysicsDebugHandle>(); });

        world.observer<>("PhysicsDebugDestroyCharRB")
            .with<CharacterRigidBody>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e) { e.remove<PhysicsDebugHandle>(); });

        world.observer<>("PhysicsDebugDestroyCharVirt")
            .with<CharacterVirtual>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e) { e.remove<PhysicsDebugHandle>(); });

        world.observer<>("PhysicsDebugDestroyConstraint")
            .with<PhysicsConstraintHandle>()
            .event(flecs::OnRemove)
            .each([](flecs::entity e) { e.remove<PhysicsDebugHandle>(); });

        flecs::entity postPhysics = world.lookup("PostPhysics");
        world.system<Lu::Component::Transform, PhysicsDebugPart>("PhysicsDebugFollowShape")
            .kind(postPhysics)
            .each([](Lu::Component::Transform& t, PhysicsDebugPart& part) {
                if (!part.owner.is_alive()) return;
                if (part.owner.has<TerrainChunk>()) {
                    const glm::vec4 desired = resolveTerrainColor(part.owner);
                    if (glm::any(glm::greaterThan(glm::abs(desired - part.lastColor), glm::vec4(1e-3f)))) {
                        part.lastColor = desired;
                        if (part.meshEntity.is_alive()) {
                            part.meshEntity.set<Lu::Component::Material>(makeDebugMaterial(desired));
                        }
                    }
                    return;
                }
                const auto* ownerPtr = part.owner.try_get<Lu::Component::Transform>();
                if (!ownerPtr) return;
                const auto& owner = *ownerPtr;
                t.position = owner.position + owner.rotation * part.offset;
                t.rotation = owner.rotation * part.rotation;
                t.scale = part.scale;

                if (const auto* desc = part.owner.try_get<RigidBodyDesc>()) {
                    const glm::vec4 desired = resolveRigidBodyColor(part.owner, *desc);
                    if (glm::any(glm::greaterThan(glm::abs(desired - part.lastColor), glm::vec4(1e-3f)))) {
                        part.lastColor = desired;
                        if (part.meshEntity.is_alive()) {
                            part.meshEntity.set<Lu::Component::Material>(makeDebugMaterial(desired));
                        }
                    }
                } else if (part.owner.has<PhysicsSensor>()) {
                    const glm::vec4 desired = resolveSensorColor(part.owner);
                    if (glm::any(glm::greaterThan(glm::abs(desired - part.lastColor), glm::vec4(1e-3f)))) {
                        part.lastColor = desired;
                        if (part.meshEntity.is_alive()) {
                            part.meshEntity.set<Lu::Component::Material>(makeDebugMaterial(desired));
                        }
                    }
                }
            });

        // Dynamically resize character debug capsules on crouch/stand transitions
        world.system<const CharacterState, const PhysicsDebugHandle>("PhysicsDebugUpdateCharacterStance")
            .kind(postPhysics)
            .each([](flecs::entity e, const CharacterState& st, const PhysicsDebugHandle& h) {
                if (h.parts.size() != 3) return;
                float r = 0.0f, hh = 0.0f;
                if (const auto* d = e.try_get<CharacterRigidBodyDesc>()) {
                    r = d->standingRadius;
                    hh = st.isCrouching ? d->crouchingHalfHeight : d->standingHalfHeight;
                } else if (const auto* d = e.try_get<CharacterVirtualDesc>()) {
                    r = d->standingRadius;
                    hh = st.isCrouching ? d->crouchingHalfHeight : d->standingHalfHeight;
                } else {
                    return;
                }
                const float lift = hh + r;
                if (auto* p0 = h.parts[0].is_alive() ? h.parts[0].try_get_mut<PhysicsDebugPart>() : nullptr) {
                    p0->offset = glm::vec3(0.0f, lift, 0.0f);
                    p0->scale  = glm::vec3(r, hh, r);
                }
                if (auto* p1 = h.parts[1].is_alive() ? h.parts[1].try_get_mut<PhysicsDebugPart>() : nullptr) {
                    p1->offset = glm::vec3(0.0f, lift + hh, 0.0f);
                }
                if (auto* p2 = h.parts[2].is_alive() ? h.parts[2].try_get_mut<PhysicsDebugPart>() : nullptr) {
                    p2->offset = glm::vec3(0.0f, lift - hh, 0.0f);
                }
            });

        world.system<Lu::Component::Transform, const PhysicsDebugConstraintLine>("PhysicsDebugFollowConstraints")
            .kind(postPhysics)
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& t, const PhysicsDebugConstraintLine& line) {
                if (!line.constraintEntity.is_alive()) return;
                const auto* c = line.constraintEntity.try_get<PhysicsConstraint>();
                if (!c) return;

                flecs::world w = it.world();
                glm::vec3 pA = c->pivotA;
                glm::vec3 pB = c->pivotB;
                if (c->bodyA != 0) {
                    flecs::entity eA(w, c->bodyA);
                    if (const auto* tfA = eA.is_alive() ? eA.try_get<Lu::Component::Transform>() : nullptr) {
                        pA = tfA->position;
                    }
                }
                if (c->bodyB != 0) {
                    flecs::entity eB(w, c->bodyB);
                    if (const auto* tfB = eB.is_alive() ? eB.try_get<Lu::Component::Transform>() : nullptr) {
                        pB = tfB->position;
                    }
                }

                if (c->kind == ConstraintKind::Distance) {
                    orientSegmentTransform(t, pA, pB);
                } else if (c->kind == ConstraintKind::Hinge || c->kind == ConstraintKind::Slider) {
                    const glm::vec3 axis = glm::length(c->axisA) > 1e-5f
                        ? glm::normalize(c->axisA)
                        : glm::vec3(0.0f, 1.0f, 0.0f);
                    orientSegmentTransform(t, c->pivotA - axis * 1.5f, c->pivotA + axis * 1.5f);
                } else {
                    orientSegmentTransform(t, pA, pB);
                }
            });

        world.defer_begin();
        world.query<const RigidBodyDesc, const Lu::Component::Transform, const PhysicsBody>()
            .each([assets](flecs::entity e, const RigidBodyDesc& d, const Lu::Component::Transform&, const PhysicsBody&) {
                spawnRigidBody(e, *assets, d);
            });
        world.query<const PhysicsSensor, const Lu::Component::Transform, const PhysicsBody>()
            .each([assets](flecs::entity e, const PhysicsSensor& s, const Lu::Component::Transform&, const PhysicsBody&) {
                spawnSensor(e, *assets, s);
            });
        world.query<const TerrainChunk, const PhysicsBody>()
            .each([assets](flecs::entity e, const TerrainChunk& c, const PhysicsBody&) {
                spawnTerrainChunkBounds(e, *assets, c);
            });
        world.query<const CharacterCapsule, const Lu::Component::Transform>()
            .each([assets](flecs::entity e, const CharacterCapsule& c, const Lu::Component::Transform&) {
                spawnCharacter(e, *assets, c);
            });
        world.query<const PhysicsConstraint, const PhysicsConstraintHandle>()
            .each([assets](flecs::entity e, const PhysicsConstraint&, const PhysicsConstraintHandle&) {
                spawnConstraintLine(e, *assets);
            });
        world.defer_end();
    }
};

} // namespace Module
} // namespace Lu
