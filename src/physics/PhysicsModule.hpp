#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "PhysicsComponents.hpp"
#include "Physics.hpp"
#include "CharacterCapsule.hpp"
#include "../core/WorldRenderBridge.hpp"
#include "../core/component/Transform.hpp"

#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollidePointResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Geometry/AABox.h>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <memory>
#include <utility>
#include <vector>

namespace Lu::Module {

namespace PhysicsDetail {

using namespace Lu::Component;

inline void activate(flecs::entity e)   { e.remove<PhysicsInactive>(); e.add<PhysicsActive>(); }
inline void deactivate(flecs::entity e) { e.remove<PhysicsActive>();   e.add<PhysicsInactive>(); }

inline PhysicsLayer resolveRigidBodyLayer(const PhysicsLayerRegistry& reg, const RigidBodyDesc& d) {
    if (d.layer.isValid()) return d.layer;
    if (d.isSensor) return reg.defaultSensorLayer();
    if (d.kind == BodyKind::Static) return reg.defaultStaticLayer();
    return reg.defaultDynamicLayer();
}

inline PhysicsLayer resolveTerrainLayer(const PhysicsLayerRegistry& reg, const TerrainChunk& c) {
    return c.layer.isValid() ? c.layer : reg.defaultStaticLayer();
}

inline ::JPH::ShapeRefC makePrimitiveShape(ShapeKind kind, const glm::vec3& halfExtents) {
    switch (kind) {
    case ShapeKind::Box:     return new ::JPH::BoxShape(Core::toJoltVec3(glm::max(halfExtents, glm::vec3(0.01f))));
    case ShapeKind::Sphere:  return new ::JPH::SphereShape(std::max(halfExtents.x, 0.01f));
    case ShapeKind::Capsule: return new ::JPH::CapsuleShape(std::max(halfExtents.y, 0.01f), std::max(halfExtents.x, 0.01f));
    }
    return new ::JPH::BoxShape(Core::toJoltVec3(glm::max(halfExtents, glm::vec3(0.01f))));
}

inline void ensurePhysicsInitialized(flecs::world world) {
    auto* ctx = world.try_get_mut<PhysicsWorldContext>();
    if (!ctx || !ctx->physics) return;
    if (ctx->physics->isInitialized()) return;

    auto& reg = world.ensure<PhysicsLayerRegistry>();
    reg.finalize();
    ctx->physics->init(reg);
    Core::SetActivePhysics(ctx->physics.get());

    const auto& cfg = world.ensure<PhysicsSimulationConfig>();
    ctx->physics->setGravity(cfg.gravity);
    ctx->appliedGravity = cfg.gravity;
}

struct BodyIdCollector final : ::JPH::CollideShapeBodyCollector {
    std::vector<::JPH::BodyID> ids;
    void AddHit(const ::JPH::BodyID& id) override { ids.push_back(id); }
};

inline void freezeBodiesOfChunk(flecs::entity chunk, const TerrainChunk& c) {
    flecs::world world = chunk.world();
    auto* ctx = world.try_get_mut<PhysicsWorldContext>();
    if (!ctx || !ctx->physics || !ctx->physics->isInitialized() || c.heights.empty()) return;
    auto& phys = *ctx->physics;
    const auto& cfg = GetStreamingConfig();

    const auto [mn, mx] = std::minmax_element(c.heights.begin(), c.heights.end());
    const float y0 = std::min(*mn * c.heightScale, *mx * c.heightScale);
    const float y1 = std::max(*mn * c.heightScale, *mx * c.heightScale);
    const float s  = c.worldSize();
    const float eps = 1e-3f;
    const glm::vec3 lo(c.origin.x + eps,     c.origin.y + y0 - cfg.freezeBelowTerrain, c.origin.z + eps);
    const glm::vec3 hi(c.origin.x + s - eps, c.origin.y + y1 + cfg.freezeAboveTerrain, c.origin.z + s - eps);

    BodyIdCollector hits;
    phys.getPhysicsSystem().GetBroadPhaseQuery().CollideAABox(
        ::JPH::AABox(Core::toJoltVec3(lo), Core::toJoltVec3(hi)), hits);

    auto& bi = phys.getBodyInterface();
    auto& frozen = ctx->frozenEntities;

    for (const ::JPH::BodyID& id : hits.ids) {
        if (bi.GetMotionType(id) == ::JPH::EMotionType::Static) continue;
        flecs::entity collEntity(world, static_cast<flecs::entity_t>(bi.GetUserData(id)));
        if (!collEntity.is_alive() || collEntity == chunk || collEntity.has<PhysicsFocus>()) continue;
        collEntity.set<Inactivate>({chunk.id()});
        if (std::find(frozen.begin(), frozen.end(), collEntity.id()) == frozen.end()) {
            frozen.push_back(collEntity.id());
        }
    }
}

inline void thawBodiesAround(flecs::entity chunk, const TerrainChunk& c) {
    flecs::world world = chunk.world();
    auto* ctx = world.try_get_mut<PhysicsWorldContext>();
    if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) return;
    auto& frozen = ctx->frozenEntities;
    if (frozen.empty()) return;

    auto& phys = *ctx->physics;
    auto& bi = phys.getBodyInterface();
    const auto& index = ctx->terrainChunks;
    const float cs  = GetStreamingConfig().chunkWorldSize;
    const float s   = c.worldSize();
    const float eps = 1e-3f;

    frozen.erase(std::remove_if(frozen.begin(), frozen.end(), [&](flecs::entity_t id) -> bool {
        flecs::entity e(world, id);
        const auto* body = e.is_alive() ? e.try_get<PhysicsBody>() : nullptr;
        if (!body || !e.has<PhysicsInactive>()) return true;

        const ::JPH::AABox b = bi.GetTransformedShape(body->id).GetWorldSpaceBounds();
        const float minX = b.mMin.GetX(), maxX = b.mMax.GetX();
        const float minZ = b.mMin.GetZ(), maxZ = b.mMax.GetZ();

        if (maxX < c.origin.x || minX > c.origin.x + s || maxZ < c.origin.z || minZ > c.origin.z + s) return false;

        const int x0 = static_cast<int>(std::floor(minX / cs));
        const int z0 = static_cast<int>(std::floor(minZ / cs));
        const int x1 = std::max(x0, static_cast<int>(std::floor((maxX - eps) / cs)));
        const int z1 = std::max(z0, static_cast<int>(std::floor((maxZ - eps) / cs)));
        for (int x = x0; x <= x1; ++x) {
            for (int z = z0; z <= z1; ++z) {
                auto it = index.find(TerrainIndex::key(glm::ivec2(x, z)));
                if (it == index.end()) return false;
                flecs::entity ch(world, it->second);
                if (!ch.is_alive() || !ch.has<PhysicsActive>()) return false;
            }
        }
        activate(e);
        return true;
    }), frozen.end());
}

inline ::JPH::BodyID makeRigidBody(Core::Physics& phys, const PhysicsLayerRegistry& reg,
                                   flecs::entity e, const RigidBodyDesc& d,
                                   const glm::vec3& pos, const glm::quat& rot) {
    ::JPH::ShapeRefC shape = makePrimitiveShape(d.shape, d.halfExtents);
    ::JPH::EMotionType motion = d.kind == BodyKind::Static    ? ::JPH::EMotionType::Static
                              : d.kind == BodyKind::Kinematic ? ::JPH::EMotionType::Kinematic
                                                              : ::JPH::EMotionType::Dynamic;
    const PhysicsLayer layer = resolveRigidBodyLayer(reg, d);
    ::JPH::BodyCreationSettings s(shape.GetPtr(), ::JPH::RVec3(pos.x, pos.y, pos.z),
                                  Core::toJoltQuat(rot), motion, static_cast<::JPH::ObjectLayer>(layer));
    s.mFriction = d.friction;
    s.mRestitution = d.restitution;
    s.mIsSensor = d.isSensor;
    s.mLinearVelocity = Core::toJoltVec3(d.linearVelocity);
    if (d.kind == BodyKind::Dynamic) {
        s.mOverrideMassProperties = ::JPH::EOverrideMassProperties::CalculateInertia;
        s.mMassPropertiesOverride.mMass = d.mass;
    }
    return phys.createBody(s, e.id());
}

inline ::JPH::BodyID makeHeightfieldBody(Core::Physics& phys, const PhysicsLayerRegistry& reg,
                                         flecs::entity e, const TerrainChunk& c) {
    ::JPH::HeightFieldShapeSettings hf(c.heights.data(), ::JPH::Vec3::sZero(),
                                       ::JPH::Vec3(c.cellSize, c.heightScale, c.cellSize), c.sampleCount);
    auto result = hf.Create();
    if (result.HasError()) return ::JPH::BodyID();
    const PhysicsLayer layer = resolveTerrainLayer(reg, c);
    ::JPH::BodyCreationSettings s(result.Get(), ::JPH::RVec3(c.origin.x, c.origin.y, c.origin.z),
                                  ::JPH::Quat::sIdentity(), ::JPH::EMotionType::Static,
                                  static_cast<::JPH::ObjectLayer>(layer));
    return phys.createBody(s, e.id());
}

// Removes all Touching / Overlapping / ContactInfo pairs involving entity `e`
// and cleans up the reciprocal pairs on any still-alive partners.
inline void clearContactsForEntity(flecs::entity e) {
    if (!e.is_alive()) return;
    flecs::world world = e.world();
    if (ecs_is_fini(world.c_ptr())) return;

    std::vector<flecs::entity_t> partners;
    e.each<ContactInfo>([&](flecs::entity other) {
        partners.push_back(other.id());
    });
    for (flecs::entity_t pid : partners) {
        flecs::entity other(world, pid);
        if (other.is_alive()) {
            other.remove<Touching>(e);
            other.remove<Overlapping>(e);
            other.remove<ContactInfo>(e);
        }
        e.remove<Touching>(other);
        e.remove<Overlapping>(other);
        e.remove<ContactInfo>(other);
    }
}

// Drain the world's Jolt event queue and turn it into ECS relations using a flat sorted
// vector (zero std::map per-node heap allocations).
inline void dispatchContacts(flecs::world world) {
    auto* ctx = world.try_get_mut<PhysicsWorldContext>();
    if (!ctx || !ctx->physics) return;

    auto& events = ctx->scratchEvents;
    ctx->physics->drainContacts(events);
    if (events.empty()) return;

    struct PairRecord {
        flecs::entity_t a{0};
        flecs::entity_t b{0};
        int delta{0};
        bool hasPoint{false};
        bool sensor{false};
        glm::vec3 point{0.f};
        glm::vec3 normal{0.f};
    };

    std::vector<PairRecord> records;
    records.reserve(events.size());

    for (const auto& ev : events) {
        using T = Core::CollisionEvent::Type;
        if (ev.type == T::CharacterHit) {
            flecs::entity c(world, ev.entity1), o(world, ev.entity2);
            if (c.is_alive() && o.is_alive()) c.set<CharacterHitInfo>(o, {ev.point, ev.normal});
            continue;
        }
        auto a = ev.entity1, b = ev.entity2;
        glm::vec3 n = ev.normal;
        if (a > b) { std::swap(a, b); n = -n; }
        PairRecord r{};
        r.a = a; r.b = b;
        r.sensor = ev.sensor;
        if (ev.type == T::Begin) {
            r.delta = 1; r.hasPoint = true; r.point = ev.point; r.normal = n;
        } else {
            r.delta = -1;
        }
        records.push_back(r);
    }

    if (records.empty()) return;

    std::sort(records.begin(), records.end(), [](const PairRecord& x, const PairRecord& y) {
        return (x.a != y.a) ? (x.a < y.a) : (x.b < y.b);
    });

    size_t idx = 0;
    while (idx < records.size()) {
        PairRecord agg = records[idx];
        ++idx;
        while (idx < records.size() && records[idx].a == agg.a && records[idx].b == agg.b) {
            agg.delta += records[idx].delta;
            if (records[idx].hasPoint) {
                agg.hasPoint = true;
                agg.point = records[idx].point;
                agg.normal = records[idx].normal;
            }
            agg.sensor = agg.sensor || records[idx].sensor;
            ++idx;
        }

        flecs::entity a(world, agg.a), b(world, agg.b);
        if (!a.is_alive() || !b.is_alive()) continue;

        const auto* prevPtr = a.try_get<ContactInfo>(b);
        const bool had = (prevPtr != nullptr);
        ContactInfo prev = had ? *prevPtr : ContactInfo{};
        const int now = (had ? prev.count : 0) + agg.delta;

        if (now > 0) {
            ContactInfo ia = prev;
            if (agg.hasPoint) { ia.point = agg.point; ia.normal = agg.normal; }
            ia.sensor = had ? (prev.sensor || agg.sensor) : agg.sensor;
            ia.count = now;
            ContactInfo ib = ia; ib.normal = -ia.normal;
            a.set<ContactInfo>(b, ia);
            b.set<ContactInfo>(a, ib);
            if (!had) {
                if (ia.sensor) { a.add<Overlapping>(b); b.add<Overlapping>(a); }
                else           { a.add<Touching>(b);    b.add<Touching>(a); }
            }
        } else if (had) {
            if (prev.sensor) { a.remove<Overlapping>(b); b.remove<Overlapping>(a); }
            else             { a.remove<Touching>(b);    b.remove<Touching>(a); }
            a.remove<ContactInfo>(b);
            b.remove<ContactInfo>(a);
        }
    }
}

} // namespace PhysicsDetail

// -----------------------------------------------------------------------------
// Create a heightfield chunk entity. Built lazily in PrePhysics (after any game
// module has registered its custom hit layers).
// -----------------------------------------------------------------------------
inline flecs::entity spawnTerrainChunk(flecs::world& world, glm::ivec2 coord, std::vector<float> heights,
                                       uint32_t sampleCount, float cellSize, float heightScale = 1.f,
                                       float baseY = 0.f, bool startActive = false,
                                       PhysicsLayer layer = PhysicsLayer{}) {
    using namespace Component;
    TerrainChunk c;
    c.coord = coord; c.sampleCount = sampleCount; c.cellSize = cellSize; c.heightScale = heightScale;
    c.layer = layer;
    c.heights = std::move(heights);
    const float size = c.worldSize();
    GetStreamingConfig().chunkWorldSize = size;
    c.origin = glm::vec3(coord.x * size, baseY, coord.y * size);

    auto& ctx = world.ensure<PhysicsWorldContext>();
    const int64_t key = TerrainIndex::key(coord);
    if (auto old = ctx.terrainChunks.find(key); old != ctx.terrainChunks.end()) {
        flecs::entity prev(world, old->second);
        if (prev.is_alive()) prev.destruct();
    }

    flecs::entity e = world.entity();
    ctx.terrainChunks[key] = e.id();
    GetTerrainIndex().chunks[key] = e.id();

    if (startActive) e.add<PhysicsActive>(); else e.add<PhysicsInactive>();
    e.set<TerrainChunk>(std::move(c));
    e.add<PhysicsBodyDirty>();
    return e;
}

// -----------------------------------------------------------------------------
// Module
// -----------------------------------------------------------------------------
struct PhysicsModule {
    PhysicsModule(flecs::world& world) {
        using namespace Component;

        // Register world-scoped singletons (Jolt PhysicsSystem itself is initialized
        // lazily on the first PrePhysics tick so game modules can define custom layers).
        world.component<PhysicsLayerRegistry>();
        world.component<PhysicsSimulationConfig>();
        world.component<PhysicsWorldContext>();
        world.component<PhysicsBody>();
        world.component<PhysicsPose>();
        world.component<PhysicsBodyDirty>();
        world.component<PhysicsActivationDirty>();
        world.component<PhysicsConfigDirty>();
        world.component<PhysicsActive>();
        world.component<PhysicsInactive>();
        world.component<PhysicsDynamic>();
        world.component<PhysicsKinematic>();
        world.component<PhysicsFocus>();
        world.component<PhysicsRay>();
        world.component<PhysicsRayCast>();
        world.component<PhysicsRayHit>();
        world.component<PhysicsRayAllHits>();
        world.component<PhysicsShapeCast>();
        world.component<PhysicsShapeCastHit>();
        world.component<PhysicsPointQuery>();
        world.component<PhysicsPointQueryResult>();
        world.component<TerrainChunk>();
        world.component<Inactivate>();
        world.component<Touching>();
        world.component<Overlapping>();
        world.component<ContactInfo>();
        world.component<CharacterHitInfo>();

        world.ensure<PhysicsLayerRegistry>();
        world.ensure<PhysicsSimulationConfig>();
        auto& initCtx = world.ensure<PhysicsWorldContext>();
        if (!initCtx.physics) initCtx.physics = std::make_shared<Core::Physics>();

        // ---- phases: PreUpdate -> PrePhysics -> PhysicsStep -> PostPhysics -> OnUpdate
        auto prePhysics  = world.entity("PrePhysics").add(flecs::Phase).depends_on(flecs::PreUpdate);
        auto physicsStep = world.entity("PhysicsStep").add(flecs::Phase).depends_on(prePhysics);
        auto postPhysics = world.entity("PostPhysics").add(flecs::Phase).depends_on(physicsStep);
        world.use(prePhysics, "PrePhysics");
        world.use(physicsStep, "PhysicsStep");
        world.use(postPhysics, "PostPhysics");
        world.entity(flecs::OnUpdate).depends_on(postPhysics);

        // ---- resource cleanup via hooks (also fires on entity destruct) ------
        world.component<PhysicsBody>().on_remove([](flecs::entity e, PhysicsBody& b) {
            flecs::world w = e.world();
            if (auto* ctx = w.try_get_mut<PhysicsWorldContext>(); ctx && ctx->physics) {
                ctx->physics->destroyBody(b.id);
            }
            b.id = ::JPH::BodyID();
            PhysicsDetail::clearContactsForEntity(e);
        });

        world.component<TerrainChunk>().on_remove([](flecs::entity e, TerrainChunk& c) {
            flecs::world w = e.world();
            const int64_t key = TerrainIndex::key(c.coord);
            if (auto* ctx = w.try_get_mut<PhysicsWorldContext>()) {
                if (auto it = ctx->terrainChunks.find(key); it != ctx->terrainChunks.end() && it->second == e.id()) {
                    ctx->terrainChunks.erase(it);
                }
            }
            auto& legacyIdx = GetTerrainIndex().chunks;
            if (auto it = legacyIdx.find(key); it != legacyIdx.end() && it->second == e.id()) {
                legacyIdx.erase(it);
            }
        });

        // ---- Flecs 4.1 order-independent dirty-tag observers -----------------
        // Observers NEVER call Jolt directly or spawn/mutate physics handles;
        // they only stamp idempotent dirty tags processed by immediate PrePhysics systems.
        world.observer<const RigidBodyDesc>("MarkRigidBodyDirtyOnDesc")
            .with<Lu::Component::Transform>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const RigidBodyDesc&) {
                if (!e.has<PhysicsBody>()) e.add<PhysicsBodyDirty>();
                else                       e.add<PhysicsConfigDirty>();
            });

        world.observer<const Lu::Component::Transform>("MarkRigidBodyDirtyOnTransform")
            .with<RigidBodyDesc>().filter()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Lu::Component::Transform&) {
                if (!e.has<PhysicsBody>()) e.add<PhysicsBodyDirty>();
            });

        world.observer<const TerrainChunk>("MarkTerrainDirty")
            .event(flecs::OnSet)
            .each([](flecs::entity e, const TerrainChunk&) {
                if (!e.has<PhysicsBody>()) e.add<PhysicsBodyDirty>();
            });

        world.observer<>("MarkActivationDirtyOnActive")
            .with<PhysicsBody>().filter()
            .with<PhysicsActive>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<PhysicsActivationDirty>(); });

        world.observer<>("MarkActivationDirtyOnInactive")
            .with<PhysicsBody>().filter()
            .with<PhysicsInactive>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<PhysicsActivationDirty>(); });

        world.observer<>("MarkActivationDirtyOnInactivate")
            .with<PhysicsBody>().filter()
            .with<Inactivate>()
            .event(flecs::OnAdd)
            .each([](flecs::entity e) { e.add<PhysicsActivationDirty>(); });

        // ---- PrePhysics 0: Lazy finalization of PhysicsLayerRegistry & Jolt --
        world.system("PhysicsFinalizeInit")
            .kind(prePhysics).immediate()
            .run([](flecs::iter& it) {
                while (it.next()) {
                    PhysicsDetail::ensurePhysicsInitialized(it.world());
                }
            });

        // ---- PrePhysics 1: Batched immediate build & activation sync ---------
        auto qDirtyRigid = world.query<const RigidBodyDesc, const Lu::Component::Transform>();
        auto qDirtyTerrain = world.query<const TerrainChunk>();
        auto qDirtyActivation = world.query<const PhysicsBody>();

        world.system("PhysicsBuildAndSyncBodies")
            .kind(prePhysics).immediate()
            .run([qDirtyRigid, qDirtyTerrain, qDirtyActivation](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    const auto* reg = w.try_get<PhysicsLayerRegistry>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized() || !reg) continue;
                    auto& phys = *ctx->physics;

                    // 1A. Drain dirty RigidBodyDesc + Transform entities
                    struct PendingRigid {
                        flecs::entity e;
                        RigidBodyDesc desc;
                        Lu::Component::Transform tf;
                    };
                    std::vector<PendingRigid> pendingRigid;
                    qDirtyRigid.each([&](flecs::entity e, const RigidBodyDesc& d, const Lu::Component::Transform& tf) {
                        if (e.has<PhysicsBodyDirty>() && !e.has<PhysicsBody>()) {
                            pendingRigid.push_back({e, d, tf});
                        }
                    });

                    // 1B. Drain dirty TerrainChunk entities
                    std::vector<flecs::entity> pendingTerrain;
                    qDirtyTerrain.each([&](flecs::entity e, const TerrainChunk&) {
                        if (e.has<PhysicsBodyDirty>() && !e.has<PhysicsBody>()) {
                            pendingTerrain.push_back(e);
                        }
                    });

                    std::vector<::JPH::BodyID> batchAddActive;
                    batchAddActive.reserve(pendingRigid.size() + pendingTerrain.size());
                    bool addedStaticOrTerrain = false;

                    for (const auto& item : pendingRigid) {
                        if (!item.e.is_alive()) continue;
                        ::JPH::BodyID id = PhysicsDetail::makeRigidBody(
                            phys, *reg, item.e, item.desc, item.tf.position, item.tf.rotation);
                        item.e.remove<PhysicsBodyDirty>();
                        if (id.IsInvalid()) continue;

                        item.e.set<PhysicsBody>({id});
                        if (item.desc.kind == BodyKind::Dynamic) {
                            item.e.add<PhysicsDynamic>();
                            item.e.set<PhysicsPose>({item.tf.position, item.tf.rotation,
                                                     item.tf.position, item.tf.rotation, true});
                        } else if (item.desc.kind == BodyKind::Kinematic) {
                            item.e.add<PhysicsKinematic>();
                            item.e.set<PhysicsPose>({item.tf.position, item.tf.rotation,
                                                     item.tf.position, item.tf.rotation, true});
                        } else {
                            addedStaticOrTerrain = true;
                        }

                        const bool wantsInactive = item.e.has<PhysicsInactive>() || item.e.has<Inactivate>();
                        if (wantsInactive) {
                            item.e.remove<PhysicsActive>();
                            item.e.remove<Inactivate>();
                            item.e.add<PhysicsInactive>();
                        } else {
                            item.e.remove<PhysicsInactive>();
                            item.e.add<PhysicsActive>();
                            batchAddActive.push_back(id);
                        }
                        item.e.remove<PhysicsActivationDirty>();
                    }

                    for (flecs::entity e : pendingTerrain) {
                        if (!e.is_alive()) continue;
                        const auto* chunk = e.try_get<TerrainChunk>();
                        e.remove<PhysicsBodyDirty>();
                        if (!chunk) continue;

                        ::JPH::BodyID id = PhysicsDetail::makeHeightfieldBody(phys, *reg, e, *chunk);
                        if (id.IsInvalid()) continue;

                        e.set<PhysicsBody>({id});
                        addedStaticOrTerrain = true;
                        if (e.has<PhysicsActive>()) {
                            e.remove<PhysicsInactive>();
                            batchAddActive.push_back(id);
                        } else {
                            e.remove<PhysicsActive>();
                            e.add<PhysicsInactive>();
                        }
                        e.remove<PhysicsActivationDirty>();
                    }

                    if (!batchAddActive.empty()) {
                        phys.addBodies(batchAddActive, true);
                    }
                    if (addedStaticOrTerrain) {
                        phys.markBroadPhaseDirty();
                    }

                    // 2. Drain activation transitions (Active / Inactive / Inactivate)
                    struct PendingAct {
                        flecs::entity e;
                        ::JPH::BodyID id;
                    };
                    std::vector<PendingAct> pendingAct;
                    qDirtyActivation.each([&](flecs::entity e, const PhysicsBody& b) {
                        if (e.has<PhysicsActivationDirty>()) {
                            pendingAct.push_back({e, b.id});
                        }
                    });

                    std::vector<::JPH::BodyID> toActivate;
                    std::vector<::JPH::BodyID> toDeactivate;
                    std::vector<flecs::entity> activatedChunks;
                    std::vector<flecs::entity> deactivatedChunks;

                    for (const auto& item : pendingAct) {
                        flecs::entity e = item.e;
                        if (!e.is_alive()) continue;
                        e.remove<PhysicsActivationDirty>();

                        const bool wasInWorld = phys.isInWorld(item.id);
                        const bool hasInactivate = e.has<Inactivate>();
                        const bool hasActive = e.has<PhysicsActive>();
                        const bool hasInactive = e.has<PhysicsInactive>();

                        if (hasInactivate || (hasInactive && (!hasActive || wasInWorld))) {
                            e.remove<Inactivate>();
                            e.remove<PhysicsActive>();
                            e.add<PhysicsInactive>();
                            if (wasInWorld) {
                                toDeactivate.push_back(item.id);
                                if (e.has<TerrainChunk>()) deactivatedChunks.push_back(e);
                            }
                        } else if (hasActive) {
                            e.remove<PhysicsInactive>();
                            if (!wasInWorld) {
                                toActivate.push_back(item.id);
                                if (e.has<TerrainChunk>()) activatedChunks.push_back(e);
                            }
                        }
                    }

                    // Freeze bodies above deactivating chunks BEFORE removing chunks from broadphase
                    for (flecs::entity chunk : deactivatedChunks) {
                        if (const auto* tc = chunk.try_get<TerrainChunk>()) {
                            PhysicsDetail::freezeBodiesOfChunk(chunk, *tc);
                        }
                    }

                    // Process any newly stamped Inactivate commands from freezeBodiesOfChunk
                    if (!deactivatedChunks.empty()) {
                        std::vector<PendingAct> newlyFrozen;
                        qDirtyActivation.each([&](flecs::entity e, const PhysicsBody& b) {
                            if (e.has<Inactivate>() || e.has<PhysicsActivationDirty>()) {
                                newlyFrozen.push_back({e, b.id});
                            }
                        });
                        for (const auto& item : newlyFrozen) {
                            if (!item.e.is_alive()) continue;
                            if (item.e.has<Inactivate>()) {
                                item.e.remove<Inactivate>();
                                item.e.remove<PhysicsActive>();
                                item.e.add<PhysicsInactive>();
                                item.e.remove<PhysicsActivationDirty>();
                                if (phys.isInWorld(item.id)) toDeactivate.push_back(item.id);
                            }
                        }
                    }

                    if (!toDeactivate.empty()) {
                        phys.removeBodies(toDeactivate);
                        if (!deactivatedChunks.empty()) phys.markBroadPhaseDirty();
                    }

                    if (!toActivate.empty()) {
                        phys.addBodies(toActivate, true);
                        if (!activatedChunks.empty()) phys.markBroadPhaseDirty();
                    }

                    // Thaw bodies after activating chunks are in Jolt
                    for (flecs::entity chunk : activatedChunks) {
                        if (const auto* tc = chunk.try_get<TerrainChunk>()) {
                            PhysicsDetail::thawBodiesAround(chunk, *tc);
                        }
                    }

                    phys.flushBroadPhaseOptimization();
                }
            });

        // ---- PrePhysics 2: streaming -----------------------------------------
        auto foci = std::make_shared<std::vector<glm::vec3>>();

        world.system("ClearStreamingFoci").kind(prePhysics)
            .run([foci](flecs::iter& it) { while (it.next()) foci->clear(); });

        world.system<const Lu::Component::Transform>("CollectStreamingFoci")
            .with<PhysicsFocus>().kind(prePhysics)
            .each([foci](const Lu::Component::Transform& transform) {
                foci->push_back(transform.position);
            });

        world.system<const TerrainChunk>("TerrainStreaming").kind(prePhysics)
            .interval(GetStreamingConfig().updateInterval)
            .each([foci](flecs::entity e, const TerrainChunk& c) {
                if (foci->empty()) return;
                const auto& cfg = GetStreamingConfig();
                const glm::vec2 mn(c.origin.x, c.origin.z), mx = mn + glm::vec2(c.worldSize());
                float best = FLT_MAX;
                for (const auto& f : *foci) {
                    glm::vec2 p(f.x, f.z);
                    best = std::min(best, glm::length(p - glm::clamp(p, mn, mx)));
                }
                const bool active = e.has<PhysicsActive>();
                if (!active && best <= cfg.activateRadius)      PhysicsDetail::activate(e);
                else if (active && best > cfg.deactivateRadius) PhysicsDetail::deactivate(e);
            });

        // ---- PhysicsStep: Fixed-timestep substep loop ------------------------
        auto qDynamicPose = world.query<PhysicsPose, const PhysicsBody>();
        auto qKinematicBodies = world.query<const Lu::Component::Transform, const PhysicsBody>();

        world.system("PhysicsUpdate").kind(physicsStep)
            .run([qDynamicPose, qKinematicBodies](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    const auto* cfg = w.try_get<PhysicsSimulationConfig>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized() || !cfg) continue;

                    if (cfg->paused || GetRenderMode().load(std::memory_order_acquire) == RenderMode::Loading) {
                        continue;
                    }

                    auto& phys = *ctx->physics;
                    if (ctx->appliedGravity != cfg->gravity) {
                        phys.setGravity(cfg->gravity);
                        ctx->appliedGravity = cfg->gravity;
                    }

                    const int steps = phys.consumeSubSteps(
                        it.delta_time(), cfg->fixedTimeStep, cfg->maxSubSteps, cfg->timeScale);

                    if (steps > 0) {
                        auto& bi = phys.getBodyInterface();
                        for (int s = 0; s < steps; ++s) {
                            // Snapshot previous pose before this substep
                            qDynamicPose.each([&](flecs::entity e, PhysicsPose& pose, const PhysicsBody& b) {
                                if (!e.has<PhysicsDynamic>() || !e.has<PhysicsActive>()) return;
                                pose.prevPosition = pose.currPosition;
                                pose.prevRotation = pose.currRotation;
                            });

                            // Push kinematic bodies with the exact substep dt
                            qKinematicBodies.each([&](flecs::entity e, const Lu::Component::Transform& tf, const PhysicsBody& b) {
                                if (!e.has<PhysicsKinematic>() || !e.has<PhysicsActive>()) return;
                                bi.MoveKinematic(
                                    b.id,
                                    ::JPH::RVec3(tf.position.x, tf.position.y, tf.position.z),
                                    Core::toJoltQuat(tf.rotation),
                                    cfg->fixedTimeStep);
                            });

                            phys.stepSingle(cfg->fixedTimeStep);

                            // Read latest Jolt pose into curr
                            qDynamicPose.each([&](flecs::entity e, PhysicsPose& pose, const PhysicsBody& b) {
                                if (!e.has<PhysicsDynamic>() || !e.has<PhysicsActive>()) return;
                                if (!bi.IsActive(b.id)) return;
                                ::JPH::RVec3 pos; ::JPH::Quat rot;
                                bi.GetPositionAndRotation(b.id, pos, rot);
                                pose.currPosition = Core::toGlmVec3(pos);
                                pose.currRotation = Core::toGlmQuat(rot);
                                pose.initialized = true;
                            });
                        }
                        ctx->totalSubSteps += static_cast<uint64_t>(steps);
                    }

                    ctx->interpolationAlpha = cfg->enableInterpolation
                        ? phys.interpolationAlpha(cfg->fixedTimeStep)
                        : 1.0f;
                }
            });

        // ---- PostPhysics: Interpolate dynamic bodies -> Transform ------------
        world.system<Lu::Component::Transform, const PhysicsPose, const PhysicsBody>("PullDynamicBodies")
            .with<PhysicsDynamic>().with<PhysicsActive>().kind(postPhysics)
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& transform,
                     const PhysicsPose& pose, const PhysicsBody&) {
                if (!pose.initialized) return;
                const auto* ctx = it.world().try_get<PhysicsWorldContext>();
                const float alpha = ctx ? ctx->interpolationAlpha : 1.0f;
                transform.position = glm::mix(pose.prevPosition, pose.currPosition, alpha);
                transform.rotation = glm::normalize(glm::slerp(pose.prevRotation, pose.currRotation, alpha));
            });

        world.system("DispatchContacts").kind(postPhysics)
            .run([](flecs::iter& it) {
                while (it.next()) PhysicsDetail::dispatchContacts(it.world());
            });

        // ---- PostPhysics: Filtered RayCasts (+ optional PhysicsRayAllHits) ---
        auto characterCapsules = world.query<CharacterCapsule>();

        world.system<const PhysicsRay, PhysicsRayHit>("PhysicsRayCasts")
            .with<PhysicsRayCast>().kind(postPhysics)
            .each([characterCapsules](flecs::iter& it, size_t row, const PhysicsRay& request, PhysicsRayHit& hit) {
                flecs::entity e = it.entity(row);
                hit = PhysicsRayHit{};
                auto* allHits = e.try_get_mut<PhysicsRayAllHits>();
                if (allHits) allHits->hits.clear();

                const float directionLength = glm::length(request.direction);
                if (directionLength < 1e-6f || request.maxDistance <= 0.0f) return;

                auto* ctx = it.world().try_get_mut<PhysicsWorldContext>();
                if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) return;
                auto& physics = *ctx->physics;

                ::JPH::BodyID ignoreBodyId;
                if (request.ignoreEntity != 0) {
                    flecs::entity ig(it.world(), request.ignoreEntity);
                    if (const auto* b = ig.is_alive() ? ig.try_get<PhysicsBody>() : nullptr) {
                        ignoreBodyId = b->id;
                    }
                }

                const glm::vec3 direction = request.direction / directionLength;
                const ::JPH::RRayCast ray(
                    ::JPH::RVec3(request.origin.x, request.origin.y, request.origin.z),
                    Core::toJoltVec3(direction * request.maxDistance));

                ::JPH::RayCastSettings raySettings;
                raySettings.mBackFaceModeTriangles = request.hitBackFaces
                    ? ::JPH::EBackFaceMode::CollideWithBackFaces
                    : ::JPH::EBackFaceMode::IgnoreBackFaces;
                raySettings.mBackFaceModeConvex = raySettings.mBackFaceModeTriangles;

                ::JPH::BroadPhaseLayerFilter bpFilter;
                Core::LayerMaskObjectFilter objFilter(request.layerMask);
                Core::QueryBodyFilter bodyFilter(ignoreBodyId, request.ignoreSensors);

                if (allHits) {
                    ::JPH::AllHitCollisionCollector<::JPH::CastRayCollector> collector;
                    physics.getPhysicsSystem().GetNarrowPhaseQuery().CastRay(
                        ray, raySettings, collector, bpFilter, objFilter, bodyFilter);
                    collector.Sort();

                    for (const auto& r : collector.mHits) {
                        PhysicsRayAllHits::Entry entry{};
                        entry.bodyId = r.mBodyID;
                        entry.entity = physics.getBodyTable().get(r.mBodyID);
                        entry.isSensor = physics.getBodyTable().isSensor(r.mBodyID);
                        entry.distance = r.mFraction * request.maxDistance;
                        const ::JPH::RVec3 hp = ray.GetPointOnRay(r.mFraction);
                        entry.point = Core::toGlmVec3(hp);
                        ::JPH::BodyLockRead lock(physics.getPhysicsSystem().GetBodyLockInterface(), r.mBodyID);
                        if (lock.Succeeded()) {
                            entry.normal = Core::toGlmVec3(lock.GetBody().GetWorldSpaceSurfaceNormal(r.mSubShapeID2, hp));
                        }
                        allHits->hits.push_back(entry);
                    }
                    if (!allHits->hits.empty()) {
                        const auto& first = allHits->hits.front();
                        hit.hit = true;
                        hit.entity = first.entity;
                        hit.bodyId = first.bodyId;
                        hit.distance = first.distance;
                        hit.point = first.point;
                        hit.normal = first.normal;
                    }
                } else {
                    ::JPH::ClosestHitCollisionCollector<::JPH::CastRayCollector> collector;
                    physics.getPhysicsSystem().GetNarrowPhaseQuery().CastRay(
                        ray, raySettings, collector, bpFilter, objFilter, bodyFilter);
                    if (collector.HadHit()) {
                        const auto& r = collector.mHit;
                        hit.hit = true;
                        hit.bodyId = r.mBodyID;
                        hit.entity = physics.getBodyTable().get(r.mBodyID);
                        hit.distance = r.mFraction * request.maxDistance;
                        const ::JPH::RVec3 hitPoint = ray.GetPointOnRay(r.mFraction);
                        hit.point = Core::toGlmVec3(hitPoint);
                        ::JPH::BodyLockRead lock(physics.getPhysicsSystem().GetBodyLockInterface(), r.mBodyID);
                        if (lock.Succeeded()) {
                            hit.normal = Core::toGlmVec3(lock.GetBody().GetWorldSpaceSurfaceNormal(
                                r.mSubShapeID2, hitPoint));
                        }
                    }
                }

                // CharacterVirtual fallback (until Phase 5 inner rigid body replaces this)
                characterCapsules.each([&](flecs::entity characterEntity, const CharacterCapsule& capsule) {
                    if (!capsule.character) return;
                    if (request.ignoreEntity != 0 && characterEntity.id() == request.ignoreEntity) return;
                    if (!request.layerMask.contains(PhysicsLayer{capsule.layer})) return;

                    ::JPH::RayCastResult characterResult;
                    characterResult.mFraction = hit.hit
                        ? hit.distance / request.maxDistance
                        : 1.0f + FLT_EPSILON;
                    const auto transformedShape = capsule.character->GetTransformedShape();
                    if (!transformedShape.CastRay(ray, characterResult)) return;

                    const float dist = characterResult.mFraction * request.maxDistance;
                    const ::JPH::RVec3 hitPoint = ray.GetPointOnRay(characterResult.mFraction);
                    const glm::vec3 normal = Core::toGlmVec3(
                        transformedShape.GetWorldSpaceSurfaceNormal(characterResult.mSubShapeID2, hitPoint));

                    if (allHits) {
                        allHits->hits.push_back({characterEntity.id(), ::JPH::BodyID(), dist,
                                                 Core::toGlmVec3(hitPoint), normal, false});
                        std::sort(allHits->hits.begin(), allHits->hits.end(),
                                  [](const auto& x, const auto& y) { return x.distance < y.distance; });
                    }
                    if (!hit.hit || dist < hit.distance) {
                        hit.hit = true;
                        hit.entity = characterEntity.id();
                        hit.bodyId = ::JPH::BodyID();
                        hit.distance = dist;
                        hit.point = Core::toGlmVec3(hitPoint);
                        hit.normal = normal;
                    }
                });
            });

        // ---- PostPhysics: ShapeCast queries ----------------------------------
        world.system<const PhysicsShapeCast, PhysicsShapeCastHit>("PhysicsShapeCasts")
            .kind(postPhysics)
            .each([](flecs::iter& it, size_t, const PhysicsShapeCast& req, PhysicsShapeCastHit& out) {
                out = PhysicsShapeCastHit{};
                const float dirLen = glm::length(req.direction);
                if (dirLen < 1e-6f || req.maxDistance <= 0.0f) return;

                auto* ctx = it.world().try_get_mut<PhysicsWorldContext>();
                if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) return;
                auto& physics = *ctx->physics;

                ::JPH::BodyID ignoreBodyId;
                if (req.ignoreEntity != 0) {
                    flecs::entity ig(it.world(), req.ignoreEntity);
                    if (const auto* b = ig.is_alive() ? ig.try_get<PhysicsBody>() : nullptr) {
                        ignoreBodyId = b->id;
                    }
                }

                ::JPH::ShapeRefC shape = PhysicsDetail::makePrimitiveShape(req.shape, req.halfExtents);
                const glm::vec3 dir = req.direction / dirLen;
                const ::JPH::RMat44 start = ::JPH::RMat44::sRotationTranslation(
                    Core::toJoltQuat(req.rotation),
                    ::JPH::RVec3(req.origin.x, req.origin.y, req.origin.z));
                const ::JPH::RShapeCast shapeCast = ::JPH::RShapeCast::sFromWorldTransform(
                    shape.GetPtr(), ::JPH::Vec3::sReplicate(1.0f), start,
                    Core::toJoltVec3(dir * req.maxDistance));

                ::JPH::ShapeCastSettings settings;
                ::JPH::ClosestHitCollisionCollector<::JPH::CastShapeCollector> collector;
                ::JPH::BroadPhaseLayerFilter bpFilter;
                Core::LayerMaskObjectFilter objFilter(req.layerMask);
                Core::QueryBodyFilter bodyFilter(ignoreBodyId, req.ignoreSensors);

                physics.getPhysicsSystem().GetNarrowPhaseQuery().CastShape(
                    shapeCast, settings, ::JPH::RVec3::sZero(), collector, bpFilter, objFilter, bodyFilter);

                if (collector.HadHit()) {
                    const auto& h = collector.mHit;
                    out.hit = true;
                    out.bodyId = h.mBodyID2;
                    out.entity = physics.getBodyTable().get(h.mBodyID2);
                    out.distance = h.mFraction * req.maxDistance;
                    out.point = Core::toGlmVec3(h.mContactPointOn2);
                    out.normal = -Core::toGlmVec3(h.mPenetrationAxis.NormalizedOr(::JPH::Vec3::sAxisY()));
                    out.penetrationDepth = h.mPenetrationDepth;
                }
            });

        // ---- PostPhysics: Point queries --------------------------------------
        world.system<const PhysicsPointQuery, PhysicsPointQueryResult>("PhysicsPointQueries")
            .kind(postPhysics)
            .each([](flecs::iter& it, size_t, const PhysicsPointQuery& req, PhysicsPointQueryResult& out) {
                out.entities.clear();
                auto* ctx = it.world().try_get_mut<PhysicsWorldContext>();
                if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) return;
                auto& physics = *ctx->physics;

                ::JPH::BodyID ignoreBodyId;
                if (req.ignoreEntity != 0) {
                    flecs::entity ig(it.world(), req.ignoreEntity);
                    if (const auto* b = ig.is_alive() ? ig.try_get<PhysicsBody>() : nullptr) {
                        ignoreBodyId = b->id;
                    }
                }

                ::JPH::AllHitCollisionCollector<::JPH::CollidePointCollector> collector;
                ::JPH::BroadPhaseLayerFilter bpFilter;
                Core::LayerMaskObjectFilter objFilter(req.layerMask);
                Core::QueryBodyFilter bodyFilter(ignoreBodyId, req.ignoreSensors);

                physics.getPhysicsSystem().GetNarrowPhaseQuery().CollidePoint(
                    ::JPH::RVec3(req.point.x, req.point.y, req.point.z),
                    collector, bpFilter, objFilter, bodyFilter);

                for (const auto& h : collector.mHits) {
                    const flecs::entity_t ent = physics.getBodyTable().get(h.mBodyID);
                    if (ent != 0 && std::find(out.entities.begin(), out.entities.end(), ent) == out.entities.end()) {
                        out.entities.push_back(ent);
                    }
                }
            });

        // character hits are valid for one frame only
        world.system("CleanupCharacterHits").kind(flecs::PostFrame).multi_threaded(false)
            .run([](flecs::iter& it) {
                while (it.next()) it.world().remove_all<CharacterHitInfo>(flecs::Wildcard);
            });
    }
};

} // namespace Lu::Module
