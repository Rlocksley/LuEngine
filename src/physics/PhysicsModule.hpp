#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "PhysicsLayers.hpp"
#include "PhysicsShapes.hpp"
#include "PhysicsConstraints.hpp"
#include "PhysicsComponents.hpp"
#include "Physics.hpp"
#include "CharacterCapsule.hpp"
#include "../core/WorldRenderBridge.hpp"
#include "../core/component/Transform.hpp"

#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseQuery.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollideShape.h>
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

inline ::JPH::EMotionType toJoltMotionType(BodyKind kind) {
    switch (kind) {
    case BodyKind::Static:    return ::JPH::EMotionType::Static;
    case BodyKind::Kinematic: return ::JPH::EMotionType::Kinematic;
    case BodyKind::Dynamic:   return ::JPH::EMotionType::Dynamic;
    }
    return ::JPH::EMotionType::Dynamic;
}

inline ::JPH::EMotionQuality toJoltMotionQuality(MotionQuality mq) {
    return (mq == MotionQuality::LinearCast) ? ::JPH::EMotionQuality::LinearCast : ::JPH::EMotionQuality::Discrete;
}

inline void ensurePhysicsInitialized(flecs::world world) {
    auto* ctx = world.try_get_mut<PhysicsWorldContext>();
    if (!ctx || !ctx->physics) return;
    if (ctx->physics->isInitialized()) return;

    auto& reg = world.ensure<PhysicsLayerRegistry>();
    reg.finalize();
    ctx->physics->init(reg);
    Core::SetActivePhysics(ctx->physics.get());

    // Per-cell HeightFieldShape material combine hooks (zero-RTTI safe: Jolt.lib may be built with /GR-)
    auto& ps = ctx->physics->getPhysicsSystem();
    ps.SetCombineFriction([](const ::JPH::Body& b1, const ::JPH::SubShapeID& s1,
                             const ::JPH::Body& b2, const ::JPH::SubShapeID& s2) -> float {
        float f1 = b1.GetFriction();
        float f2 = b2.GetFriction();
        if (b1.GetShape()->GetSubType() == ::JPH::EShapeSubType::HeightField) {
            const ::JPH::PhysicsMaterial* m1 = b1.GetShape()->GetMaterial(s1);
            if (m1 && m1 != ::JPH::PhysicsMaterial::sDefault.GetPtr()) {
                f1 = static_cast<const Core::TerrainPhysicsMaterial*>(m1)->friction();
            }
        }
        if (b2.GetShape()->GetSubType() == ::JPH::EShapeSubType::HeightField) {
            const ::JPH::PhysicsMaterial* m2 = b2.GetShape()->GetMaterial(s2);
            if (m2 && m2 != ::JPH::PhysicsMaterial::sDefault.GetPtr()) {
                f2 = static_cast<const Core::TerrainPhysicsMaterial*>(m2)->friction();
            }
        }
        return std::sqrt(std::max(0.0f, f1 * f2));
    });
    ps.SetCombineRestitution([](const ::JPH::Body& b1, const ::JPH::SubShapeID& s1,
                                const ::JPH::Body& b2, const ::JPH::SubShapeID& s2) -> float {
        float r1 = b1.GetRestitution();
        float r2 = b2.GetRestitution();
        if (b1.GetShape()->GetSubType() == ::JPH::EShapeSubType::HeightField) {
            const ::JPH::PhysicsMaterial* m1 = b1.GetShape()->GetMaterial(s1);
            if (m1 && m1 != ::JPH::PhysicsMaterial::sDefault.GetPtr()) {
                r1 = static_cast<const Core::TerrainPhysicsMaterial*>(m1)->restitution();
            }
        }
        if (b2.GetShape()->GetSubType() == ::JPH::EShapeSubType::HeightField) {
            const ::JPH::PhysicsMaterial* m2 = b2.GetShape()->GetMaterial(s2);
            if (m2 && m2 != ::JPH::PhysicsMaterial::sDefault.GetPtr()) {
                r2 = static_cast<const Core::TerrainPhysicsMaterial*>(m2)->restitution();
            }
        }
        return std::max(r1, r2);
    });

    const auto& cfg = world.ensure<PhysicsSimulationConfig>();
    ctx->physics->setGravity(cfg.gravity);
    ctx->appliedGravity = cfg.gravity;
}

inline PhysicsStreamingConfig& getWorldStreamingConfig(flecs::world world) {
    return world.ensure<PhysicsStreamingConfig>();
}

inline bool isStreamableEntity(flecs::entity e) {
    if (!e.is_alive() || e.has<TerrainChunk>() || e.has<PhysicsFocus>() || e.has<PhysicsAlwaysActive>()) {
        return false;
    }
    if (const auto* sensor = e.try_get<PhysicsSensor>()) {
        return sensor->streamWithTerrain;
    }
    if (const auto* rb = e.try_get<RigidBodyDesc>()) {
        return rb->kind != BodyKind::Static || rb->isSensor;
    }
    if (e.has<CharacterCapsule>() || e.has<CharacterRigidBody>() || e.has<CharacterVirtual>()) {
        return true;
    }
    return false;
}

inline bool areFootprintChunksActive(flecs::world world,
                                     const PhysicsWorldContext& ctx,
                                     const PhysicsStreamingConfig& cfg,
                                     const Core::ChunkFootprint& fp) {
    if (ctx.terrainChunks.empty()) return true;
    for (int32_t x = fp.x0; x <= fp.x1; ++x) {
        for (int32_t z = fp.z0; z <= fp.z1; ++z) {
            auto it = ctx.terrainChunks.find(TerrainIndex::key(glm::ivec2(x, z)));
            if (it == ctx.terrainChunks.end()) {
                if (cfg.boundaryPolicy == WorldBoundaryPolicy::RequireAllChunks) return false;
                continue;
            }
            flecs::entity ch(world, it->second);
            if (!ch.is_alive() || !ch.has<PhysicsActive>()) return false;
        }
    }
    return true;
}

struct BodyIdCollector final : ::JPH::CollideShapeBodyCollector {
    std::vector<::JPH::BodyID> ids;
    void AddHit(const ::JPH::BodyID& id) override { ids.push_back(id); }
};

// Freezes all streamable non-static RigidBodies and Sensors overlapping ANY deactivating chunk
// (including 2-chunk edges and 4-chunk corners), deduplicating across simultaneous chunk deactivations.
inline void freezeBodiesOfChunks(flecs::world world,
                                 PhysicsWorldContext& ctx,
                                 const PhysicsStreamingConfig& cfg,
                                 const std::vector<flecs::entity>& deactivatedChunks,
                                 std::vector<::JPH::BodyID>& outToDeactivate) {
    if (deactivatedChunks.empty() || !ctx.physics || !ctx.physics->isInitialized()) return;
    auto& phys = *ctx.physics;
    auto& bi = phys.getBodyInterface();
    const float pad = std::max(cfg.seamPadding, 0.0f);

    std::vector<flecs::entity_t> candidateIds;
    for (flecs::entity chunk : deactivatedChunks) {
        const auto* c = chunk.is_alive() ? chunk.try_get<TerrainChunk>() : nullptr;
        if (!c || c->heights.empty()) continue;

        float minH = FLT_MAX, maxH = -FLT_MAX;
        for (float h : c->heights) {
            if (h == TerrainChunk::kHoleValue) continue;
            const float wy = h * c->heightScale;
            minH = std::min(minH, wy);
            maxH = std::max(maxH, wy);
        }
        if (minH > maxH) { minH = 0.0f; maxH = 0.0f; }

        const float s = c->worldSize();
        // Outward seamPadding ensures bodies sitting exactly on edges or corners are never missed.
        const glm::vec3 lo(c->origin.x - pad,     c->origin.y + minH - cfg.freezeBelowTerrain, c->origin.z - pad);
        const glm::vec3 hi(c->origin.x + s + pad, c->origin.y + maxH + cfg.freezeAboveTerrain, c->origin.z + s + pad);

        BodyIdCollector hits;
        phys.getPhysicsSystem().GetBroadPhaseQuery().CollideAABox(
            ::JPH::AABox(Core::toJoltVec3(lo), Core::toJoltVec3(hi)), hits);

        for (const ::JPH::BodyID& id : hits.ids) {
            const flecs::entity_t entId = phys.getBodyTable().get(id);
            if (entId != 0) candidateIds.push_back(entId);
        }
    }

    if (candidateIds.empty()) return;
    std::sort(candidateIds.begin(), candidateIds.end());
    candidateIds.erase(std::unique(candidateIds.begin(), candidateIds.end()), candidateIds.end());

    for (flecs::entity_t entId : candidateIds) {
        flecs::entity e(world, entId);
        if (!isStreamableEntity(e)) continue;
        const auto* body = e.try_get<PhysicsBody>();
        if (!body || body->id.IsInvalid()) continue;

        const ::JPH::AABox bounds = bi.GetTransformedShape(body->id).GetWorldSpaceBounds();
        const Core::ChunkFootprint fp = Core::computeChunkFootprint(bounds, cfg);
        // Save linear & angular velocity before RemoveBody (Jolt's DeactivateBodies resets motion to 0)
        glm::vec3 linVel(0.0f), angVel(0.0f);
        const bool isDyn = (bi.GetMotionType(body->id) == ::JPH::EMotionType::Dynamic);
        if (isDyn) {
            const auto lv = bi.GetLinearVelocity(body->id);
            const auto av = bi.GetAngularVelocity(body->id);
            linVel = glm::vec3(lv.GetX(), lv.GetY(), lv.GetZ());
            angVel = glm::vec3(av.GetX(), av.GetY(), av.GetZ());
        }
        ctx.frozenRegistry.insertOrUpdate(entId, fp, linVel, angVel, isDyn);

        // Reconcile active contacts/overlaps according to SensorFreezePolicy
        bool emitExit = true;
        if (const auto* sensor = e.try_get<PhysicsSensor>()) {
            emitExit = (sensor->freezePolicy == SensorFreezePolicy::EmitExitOnFreeze);
        }
        // Clear contacts before removing body (forward-declared below via lambda or helper)
        if (!ecs_is_fini(world.c_ptr())) {
            struct P { flecs::entity_t id; bool ov; };
            std::vector<P> partners;
            e.each<ContactInfo>([&](flecs::entity other) {
                partners.push_back({other.id(), e.has<Overlapping>(other)});
            });
            for (const auto& p : partners) {
                flecs::entity other(world, p.id);
                if (other.is_alive()) {
                    other.remove<Touching>(e);
                    other.remove<Overlapping>(e);
                    other.remove<ContactInfo>(e);
                    if (emitExit && p.ov) other.add<SensorExit>(e);
                }
                e.remove<Touching>(other);
                e.remove<Overlapping>(other);
                e.remove<ContactInfo>(other);
            }
        }

        e.remove<Inactivate>();
        e.remove<PhysicsActive>();
        e.add<PhysicsInactive>();
        e.add<PhysicsFrozenByTerrain>();
        e.remove<PhysicsActivationDirty>();
        if (phys.isInWorld(body->id)) {
            outToDeactivate.push_back(body->id);
        }
    }
}

struct ThawedVelocityRestore {
    ::JPH::BodyID id;
    glm::vec3 linearVel;
    glm::vec3 angularVel;
};

// Thaws frozen entities ONLY when 100% of the chunks in their XZ footprint are PhysicsActive.
inline void thawBodiesForChunks(flecs::world world,
                                PhysicsWorldContext& ctx,
                                const PhysicsStreamingConfig& cfg,
                                const std::vector<flecs::entity>& activatedChunks,
                                std::vector<::JPH::BodyID>& outToActivate,
                                std::vector<ThawedVelocityRestore>& outVelocities) {
    if (activatedChunks.empty() || ctx.frozenRegistry.count() == 0 || !ctx.physics || !ctx.physics->isInitialized()) return;

    std::vector<flecs::entity_t> candidates;
    for (flecs::entity chunk : activatedChunks) {
        if (const auto* c = chunk.is_alive() ? chunk.try_get<TerrainChunk>() : nullptr) {
            ctx.frozenRegistry.collectBucketCandidates(c->coord, candidates);
        }
    }
    if (candidates.empty()) return;
    std::sort(candidates.begin(), candidates.end());
    candidates.erase(std::unique(candidates.begin(), candidates.end()), candidates.end());

    auto& bi = ctx.physics->getBodyInterface();
    for (flecs::entity_t id : candidates) {
        flecs::entity e(world, id);
        const auto* body = e.is_alive() ? e.try_get<PhysicsBody>() : nullptr;
        if (!body || body->id.IsInvalid() || !e.has<PhysicsFrozenByTerrain>()) {
            ctx.frozenRegistry.erase(id);
            continue;
        }

        const ::JPH::AABox bounds = bi.GetTransformedShape(body->id).GetWorldSpaceBounds();
        const Core::ChunkFootprint fp = Core::computeChunkFootprint(bounds, cfg);
        if (!areFootprintChunksActive(world, ctx, cfg, fp)) {
            ctx.frozenRegistry.insertOrUpdate(id, fp);
            continue;
        }

        if (const auto* entry = ctx.frozenRegistry.findEntry(id); entry && entry->hasSavedVelocity) {
            outVelocities.push_back({body->id, entry->linearVelocity, entry->angularVelocity});
        }

        ctx.frozenRegistry.erase(id);
        e.remove<PhysicsFrozenByTerrain>();
        e.remove<PhysicsInactive>();
        e.add<PhysicsActive>();
        e.remove<PhysicsActivationDirty>();
        if (!ctx.physics->isInWorld(body->id)) {
            outToActivate.push_back(body->id);
        }
    }
}

inline ::JPH::BodyID makeRigidBody(flecs::world world, PhysicsWorldContext& ctx,
                                   const PhysicsLayerRegistry& reg,
                                   flecs::entity e, const RigidBodyDesc& d,
                                   const glm::vec3& pos, const glm::quat& rot) {
    ::JPH::ShapeRefC shape = Core::buildOrGetShape(
        world, ctx.shapeCache, d.shape, d.halfExtents,
        d.localOffset, d.localRotation, d.centerOfMassOffset,
        d.meshAsset, d.meshScale, d.convexPoints, d.subShapes);
    if (!shape) return ::JPH::BodyID();

    const ::JPH::EMotionType motion = toJoltMotionType(d.kind);
    const PhysicsLayer layer = resolveRigidBodyLayer(reg, d);
    ::JPH::BodyCreationSettings s(shape.GetPtr(), ::JPH::RVec3(pos.x, pos.y, pos.z),
                                  Core::toJoltQuat(glm::normalize(rot)), motion,
                                  static_cast<::JPH::ObjectLayer>(layer));
    s.mFriction = d.friction;
    s.mRestitution = d.restitution;
    s.mIsSensor = d.isSensor;
    // Allow kinematic rigid bodies and sensors to generate contacts with static/kinematic bodies.
    s.mCollideKinematicVsNonDynamic = (d.kind == BodyKind::Kinematic || d.isSensor);
    s.mLinearVelocity = Core::toJoltVec3(d.linearVelocity);
    s.mMotionQuality = toJoltMotionQuality(d.motionQuality);
    s.mAllowedDOFs = static_cast<::JPH::EAllowedDOFs>(d.allowedDOFs);
    s.mGravityFactor = d.gravityFactor;
    s.mLinearDamping = d.linearDamping;
    s.mAngularDamping = d.angularDamping;
    s.mMaxLinearVelocity = d.maxLinearVelocity;
    s.mMaxAngularVelocity = d.maxAngularVelocity;
    s.mAllowSleeping = d.allowSleeping;

    if (d.kind == BodyKind::Dynamic) {
        s.mOverrideMassProperties = ::JPH::EOverrideMassProperties::CalculateInertia;
        s.mMassPropertiesOverride.mMass = std::max(d.mass, 0.001f);
    }
    return ctx.physics->createBody(s, e.id());
}

inline ::JPH::BodyID makeHeightfieldBody(Core::Physics& phys, const PhysicsLayerRegistry& reg,
                                         flecs::entity e, const TerrainChunk& c) {
    return Core::buildHeightfieldBody(phys, reg, e, c);
}

inline ::JPH::BodyID makeSensorBody(flecs::world world, PhysicsWorldContext& ctx,
                                    const PhysicsLayerRegistry& reg,
                                    flecs::entity e, const PhysicsSensor& s,
                                    const glm::vec3& pos, const glm::quat& rot) {
    ::JPH::ShapeRefC shape = Core::buildOrGetShape(
        world, ctx.shapeCache, s.shape, s.halfExtents,
        s.localOffset, s.localRotation, glm::vec3(0.0f),
        s.meshAsset, s.meshScale, s.convexPoints, s.subShapes);
    if (!shape) return ::JPH::BodyID();

    const BodyKind kind = static_cast<BodyKind>(s.motionKind);
    const ::JPH::EMotionType motion = toJoltMotionType(kind);
    const PhysicsLayer layer = s.layer.isValid() ? s.layer : reg.defaultSensorLayer();

    ::JPH::BodyCreationSettings bcs(shape.GetPtr(), ::JPH::RVec3(pos.x, pos.y, pos.z),
                                    Core::toJoltQuat(glm::normalize(rot)), motion,
                                    static_cast<::JPH::ObjectLayer>(layer));
    bcs.mIsSensor = true;
    bcs.mCollideKinematicVsNonDynamic = true;
    bcs.mGravityFactor = 0.0f;
    if (kind == BodyKind::Dynamic) {
        bcs.mOverrideMassProperties = ::JPH::EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = 1.0f;
    }
    return ctx.physics->createBody(bcs, e.id());
}

inline bool passesSingleSensorFilter(flecs::world, Core::Physics& phys,
                                     const PhysicsSensor& sensor, flecs::entity other) {
    const auto& f = sensor.filter;
    if (f.requiredTag != 0 && !other.has(f.requiredTag)) return false;

    const bool otherIsChar = other.has<CharacterCapsule>() || other.has<CharacterRigidBody>() || other.has<CharacterVirtual>();
    const bool otherIsSensor = other.has<PhysicsSensor>() ||
        (other.try_get<RigidBodyDesc>() && other.try_get<RigidBodyDesc>()->isSensor);

    if (otherIsSensor && !f.detectOtherSensors) return false;

    if (otherIsChar) {
        if (!f.detectCharacters) return false;
        if (const auto* cap = other.try_get<CharacterCapsule>()) {
            if (!f.targetLayerMask.contains(PhysicsLayer{cap->layer})) return false;
            return true;
        }
        if (const auto* crb = other.try_get<CharacterRigidBody>(); crb && crb->character) {
            const PhysicsLayer layer{phys.getBodyInterface().GetObjectLayer(crb->character->GetBodyID())};
            return f.targetLayerMask.contains(layer);
        }
        if (const auto* cv = other.try_get<CharacterVirtual>(); cv && cv->character) {
            if (!cv->innerBodyId.IsInvalid()) {
                const PhysicsLayer layer{phys.getBodyInterface().GetObjectLayer(cv->innerBodyId)};
                return f.targetLayerMask.contains(layer);
            }
            if (const auto* d = other.try_get<CharacterVirtualDesc>(); d && d->layer.isValid()) {
                return f.targetLayerMask.contains(d->layer);
            }
        }
        return true;
    }

    if (const auto* body = other.try_get<PhysicsBody>(); body && !body->id.IsInvalid()) {
        auto& bi = phys.getBodyInterface();
        const PhysicsLayer otherLayer{bi.GetObjectLayer(body->id)};
        if (!f.targetLayerMask.contains(otherLayer)) return false;

        if (!otherIsSensor) {
            const auto mt = bi.GetMotionType(body->id);
            if (mt == ::JPH::EMotionType::Dynamic   && !f.detectDynamic)   return false;
            if (mt == ::JPH::EMotionType::Kinematic && !f.detectKinematic) return false;
            if (mt == ::JPH::EMotionType::Static    && !f.detectStatic)    return false;
        }
    }
    return true;
}

inline bool passesSensorPairFilters(flecs::world world, Core::Physics& phys,
                                    flecs::entity a, flecs::entity b) {
    if (const auto* sa = a.try_get<PhysicsSensor>()) {
        if (!passesSingleSensorFilter(world, phys, *sa, b)) return false;
    }
    if (const auto* sb = b.try_get<PhysicsSensor>()) {
        if (!passesSingleSensorFilter(world, phys, *sb, a)) return false;
    }
    return true;
}

inline void clearContactsForEntity(flecs::entity e, bool emitSensorExit = true) {
    if (!e.is_alive()) return;
    flecs::world world = e.world();
    if (ecs_is_fini(world.c_ptr())) return;

    struct PartnerInfo { flecs::entity_t id; bool wasOverlap; };
    std::vector<PartnerInfo> partners;
    e.each<ContactInfo>([&](flecs::entity other) {
        partners.push_back({other.id(), e.has<Overlapping>(other)});
    });
    for (const auto& p : partners) {
        flecs::entity other(world, p.id);
        if (other.is_alive()) {
            other.remove<Touching>(e);
            other.remove<Overlapping>(e);
            other.remove<ContactInfo>(e);
            if (emitSensorExit && p.wasOverlap) {
                other.add<SensorExit>(e);
            }
        }
        e.remove<Touching>(other);
        e.remove<Overlapping>(other);
        e.remove<ContactInfo>(other);
    }
}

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
        bool hadBegin{false};
        bool hadEnd{false};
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
            r.delta = 1; r.hadBegin = true; r.hasPoint = true; r.point = ev.point; r.normal = n;
        } else {
            r.delta = -1; r.hadEnd = true;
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
            agg.hadBegin = agg.hadBegin || records[idx].hadBegin;
            agg.hadEnd = agg.hadEnd || records[idx].hadEnd;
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

        const bool isSensorPair = agg.sensor || a.has<PhysicsSensor>() || b.has<PhysicsSensor>();
        const auto* prevPtr = a.try_get<ContactInfo>(b);
        const bool had = (prevPtr != nullptr);

        // Apply PhysicsSensor filters before establishing new overlaps or transient enter/exit
        if (isSensorPair && !had && !passesSensorPairFilters(world, *ctx->physics, a, b)) {
            continue;
        }

        ContactInfo prev = had ? *prevPtr : ContactInfo{};
        const int now = (had ? prev.count : 0) + agg.delta;

        if (now > 0) {
            ContactInfo ia = prev;
            if (agg.hasPoint) { ia.point = agg.point; ia.normal = agg.normal; }
            ia.sensor = had ? (prev.sensor || isSensorPair) : isSensorPair;
            ia.count = now;
            ContactInfo ib = ia; ib.normal = -ia.normal;
            a.set<ContactInfo>(b, ia);
            b.set<ContactInfo>(a, ib);
            if (!had) {
                if (ia.sensor) {
                    a.add<Overlapping>(b); b.add<Overlapping>(a);
                    a.add<SensorEnter>(b); b.add<SensorEnter>(a);
                } else {
                    a.add<Touching>(b);    b.add<Touching>(a);
                }
            }
        } else if (had) {
            if (prev.sensor) {
                a.remove<Overlapping>(b); b.remove<Overlapping>(a);
                a.add<SensorExit>(b);     b.add<SensorExit>(a);
            } else {
                a.remove<Touching>(b);    b.remove<Touching>(a);
            }
            a.remove<ContactInfo>(b);
            b.remove<ContactInfo>(a);
        } else if (isSensorPair && agg.hadBegin && agg.hadEnd) {
            // Fast projectile entered & exited a thin sensor within the same frame:
            // still emit 1-frame SensorEnter + SensorExit so triggers are never missed!
            a.add<SensorEnter>(b); b.add<SensorEnter>(a);
            a.add<SensorExit>(b);  b.add<SensorExit>(a);
        }
    }
}

} // namespace PhysicsDetail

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
    auto& streamCfg = world.ensure<PhysicsStreamingConfig>();
    streamCfg.chunkWorldSize = size;
    c.origin = glm::vec3(streamCfg.gridOriginXZ.x + coord.x * size, baseY, streamCfg.gridOriginXZ.y + coord.y * size);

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

        world.component<PhysicsLayerRegistry>();
        world.component<PhysicsSimulationConfig>();
        world.component<PhysicsStreamingConfig>();
        world.component<PhysicsWorldContext>();
        world.component<TerrainChunkDirtyRegion>();
        world.component<PhysicsAlwaysActive>();
        world.component<PhysicsFrozenByTerrain>();
        world.component<RigidBodyDesc>();
        world.component<PhysicsSensor>();
        world.component<SensorEnter>();
        world.component<SensorExit>();
        world.component<PhysicsOverlapQuery>();
        world.component<PhysicsOverlapResult>();
        world.component<PhysicsBody>();
        world.component<PhysicsPose>();
        world.component<PhysicsForce>();
        world.component<PhysicsImpulse>();
        world.component<PhysicsVelocity>();
        world.component<PhysicsTeleport>();
        world.component<PhysicsWake>();
        world.component<PhysicsSleep>();
        world.component<PhysicsSleeping>();
        world.component<PhysicsConstraint>();
        world.component<PhysicsConstraintHandle>();
        world.component<PhysicsConstraintDirty>();
        world.component<CharacterInput>();
        world.component<CharacterTuning>();
        world.component<CharacterState>();
        world.component<CharacterRigidBodyDesc>();
        world.component<CharacterRigidBody>();
        world.component<CharacterVirtualDesc>();
        world.component<CharacterVirtual>();
        world.component<CharacterDirty>();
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
        world.ensure<PhysicsStreamingConfig>();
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
            if (auto* ctx = w.try_get_mut<PhysicsWorldContext>()) {
                ctx->frozenRegistry.erase(e.id());
                if (ctx->physics) ctx->physics->destroyBody(b.id);
            }
            b.id = ::JPH::BodyID();
            PhysicsDetail::clearContactsForEntity(e);
        });

        world.component<PhysicsConstraintHandle>().on_remove([](flecs::entity e, PhysicsConstraintHandle& h) {
            if (!h.constraint) return;
            flecs::world w = e.world();
            if (auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                ctx && ctx->physics && ctx->physics->isInitialized()) {
                ctx->physics->getPhysicsSystem().RemoveConstraint(h.constraint.GetPtr());
            }
            h.constraint = nullptr;
        });

        world.component<CharacterRigidBody>().on_remove([](flecs::entity e, CharacterRigidBody& c) {
            if (!c.character) return;
            flecs::world w = e.world();
            if (auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                ctx && ctx->physics && ctx->physics->isInitialized()) {
                const ::JPH::BodyID id = c.character->GetBodyID();
                if (ctx->physics->isInWorld(id)) {
                    c.character->RemoveFromPhysicsSystem();
                }
                ctx->physics->unregisterExternalBody(id);
                ctx->frozenRegistry.erase(e.id());
            }
            c.character = nullptr;
            PhysicsDetail::clearContactsForEntity(e);
        });

        world.component<CharacterVirtual>().on_remove([](flecs::entity e, CharacterVirtual& c) {
            if (!c.character) return;
            flecs::world w = e.world();
            if (auto* ctx = w.try_get_mut<PhysicsWorldContext>()) {
                if (ctx->charVsChar) ctx->charVsChar->Remove(c.character.GetPtr());
                if (ctx->physics && !c.innerBodyId.IsInvalid()) {
                    ctx->physics->unregisterExternalBody(c.innerBodyId);
                }
                ctx->frozenRegistry.erase(e.id());
            }
            c.character = nullptr;
            c.innerBodyId = ::JPH::BodyID();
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

        world.observer<const PhysicsSensor>("MarkSensorDirtyOnDesc")
            .with<Lu::Component::Transform>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const PhysicsSensor&) {
                if (!e.has<PhysicsBody>()) e.add<PhysicsBodyDirty>();
                else                       e.add<PhysicsConfigDirty>();
            });

        world.observer<const Lu::Component::Transform>("MarkSensorDirtyOnTransform")
            .with<PhysicsSensor>().filter()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Lu::Component::Transform&) {
                if (!e.has<PhysicsBody>()) e.add<PhysicsBodyDirty>();
            });

        world.observer<const TerrainChunk>("MarkTerrainDirty")
            .event(flecs::OnSet)
            .each([](flecs::entity e, const TerrainChunk&) {
                if (!e.has<PhysicsBody>()) e.add<PhysicsBodyDirty>();
            });

        world.observer<const PhysicsConstraint>("MarkConstraintDirty")
            .event(flecs::OnSet)
            .each([](flecs::entity e, const PhysicsConstraint&) {
                e.add<PhysicsConstraintDirty>();
            });

        world.observer<const CharacterRigidBodyDesc>("MarkCharRBDirtyOnDesc")
            .with<Lu::Component::Transform>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const CharacterRigidBodyDesc&) {
                if (!e.has<CharacterRigidBody>()) e.add<CharacterDirty>();
            });

        world.observer<const Lu::Component::Transform>("MarkCharRBDirtyOnTransform")
            .with<CharacterRigidBodyDesc>().filter()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Lu::Component::Transform&) {
                if (!e.has<CharacterRigidBody>()) e.add<CharacterDirty>();
            });

        world.observer<const CharacterVirtualDesc>("MarkCharVirtDirtyOnDesc")
            .with<Lu::Component::Transform>().filter()
            .event(flecs::OnSet)
            .each([](flecs::entity e, const CharacterVirtualDesc&) {
                if (!e.has<CharacterVirtual>()) e.add<CharacterDirty>();
            });

        world.observer<const Lu::Component::Transform>("MarkCharVirtDirtyOnTransform")
            .with<CharacterVirtualDesc>().filter()
            .event(flecs::OnAdd)
            .each([](flecs::entity e, const Lu::Component::Transform&) {
                if (!e.has<CharacterVirtual>()) e.add<CharacterDirty>();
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

        // ---- PrePhysics 1: Batched immediate build, mutation & activation ----
        auto qDirtyRigid      = world.query<const RigidBodyDesc, const Lu::Component::Transform>();
        auto qDirtySensor     = world.query<const PhysicsSensor, const Lu::Component::Transform>();
        auto qDirtyTerrain    = world.query<const TerrainChunk>();
        auto qDirtyConfig     = world.query<const RigidBodyDesc, const PhysicsBody>();
        auto qDirtySensorCfg  = world.query<const PhysicsSensor, const PhysicsBody>();
        auto qDirtyActivation = world.query<const PhysicsBody>();

        world.system("PhysicsBuildAndSyncBodies")
            .kind(prePhysics).immediate()
            .run([qDirtyRigid, qDirtySensor, qDirtyTerrain, qDirtyConfig, qDirtySensorCfg, qDirtyActivation](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    const auto* reg = w.try_get<PhysicsLayerRegistry>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized() || !reg) continue;
                    auto& phys = *ctx->physics;
                    auto& bi = phys.getBodyInterface();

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

                    // 1A-2. Drain dirty PhysicsSensor + Transform entities
                    struct PendingSensor {
                        flecs::entity e;
                        PhysicsSensor desc;
                        Lu::Component::Transform tf;
                    };
                    std::vector<PendingSensor> pendingSensor;
                    qDirtySensor.each([&](flecs::entity e, const PhysicsSensor& s, const Lu::Component::Transform& tf) {
                        if (e.has<PhysicsBodyDirty>() && !e.has<PhysicsBody>()) {
                            pendingSensor.push_back({e, s, tf});
                        }
                    });

                    // 1B. Drain dirty TerrainChunk entities
                    std::vector<flecs::entity> pendingTerrain;
                    qDirtyTerrain.each([&](flecs::entity e, const TerrainChunk&) {
                        if (e.has<PhysicsBodyDirty>() && !e.has<PhysicsBody>()) {
                            pendingTerrain.push_back(e);
                        }
                    });

                    std::vector<::JPH::BodyID> batchAddAwake;
                    std::vector<::JPH::BodyID> batchAddAsleep;
                    batchAddAwake.reserve(pendingRigid.size() + pendingTerrain.size());
                    bool addedStaticOrTerrain = false;

                    auto& streamCfg = w.ensure<PhysicsStreamingConfig>();

                    // 1A-0. Build TerrainChunk bodies FIRST so spawn-on-inactive-chunk guard sees final chunk states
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
                            batchAddAwake.push_back(id);
                        } else {
                            e.remove<PhysicsActive>();
                            e.add<PhysicsInactive>();
                        }
                        e.remove<PhysicsActivationDirty>();
                    }

                    for (const auto& item : pendingRigid) {
                        if (!item.e.is_alive()) continue;
                        ::JPH::BodyID id = PhysicsDetail::makeRigidBody(
                            w, *ctx, *reg, item.e, item.desc, item.tf.position, item.tf.rotation);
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

                        bool spawnFrozen = false;
                        if (!ctx->terrainChunks.empty() && PhysicsDetail::isStreamableEntity(item.e)) {
                            const ::JPH::AABox bounds = bi.GetTransformedShape(id).GetWorldSpaceBounds();
                            const Core::ChunkFootprint fp = Core::computeChunkFootprint(bounds, streamCfg);
                            if (!PhysicsDetail::areFootprintChunksActive(w, *ctx, streamCfg, fp)) {
                                spawnFrozen = true;
                                ctx->frozenRegistry.insertOrUpdate(item.e.id(), fp);
                            }
                        }

                        const bool wantsInactive = spawnFrozen || item.e.has<PhysicsInactive>() || item.e.has<Inactivate>();
                        if (wantsInactive) {
                            item.e.remove<PhysicsActive>();
                            item.e.remove<Inactivate>();
                            item.e.add<PhysicsInactive>();
                            if (spawnFrozen) item.e.add<PhysicsFrozenByTerrain>();
                        } else {
                            item.e.remove<PhysicsInactive>();
                            item.e.remove<PhysicsFrozenByTerrain>();
                            item.e.add<PhysicsActive>();
                            if (item.desc.startAsleep && item.desc.kind == BodyKind::Dynamic) {
                                batchAddAsleep.push_back(id);
                                item.e.add<PhysicsSleeping>();
                            } else {
                                batchAddAwake.push_back(id);
                            }
                        }
                        item.e.remove<PhysicsActivationDirty>();
                        item.e.remove<PhysicsConfigDirty>();
                    }

                    for (const auto& item : pendingSensor) {
                        if (!item.e.is_alive()) continue;
                        ::JPH::BodyID id = PhysicsDetail::makeSensorBody(
                            w, *ctx, *reg, item.e, item.desc, item.tf.position, item.tf.rotation);
                        item.e.remove<PhysicsBodyDirty>();
                        if (id.IsInvalid()) continue;

                        item.e.set<PhysicsBody>({id});
                        const BodyKind kind = static_cast<BodyKind>(item.desc.motionKind);
                        if (kind == BodyKind::Dynamic) {
                            item.e.add<PhysicsDynamic>();
                            item.e.set<PhysicsPose>({item.tf.position, item.tf.rotation,
                                                     item.tf.position, item.tf.rotation, true});
                        } else if (kind == BodyKind::Kinematic) {
                            item.e.add<PhysicsKinematic>();
                            item.e.set<PhysicsPose>({item.tf.position, item.tf.rotation,
                                                     item.tf.position, item.tf.rotation, true});
                        } else {
                            addedStaticOrTerrain = true;
                        }

                        bool spawnFrozen = false;
                        if (!ctx->terrainChunks.empty() && PhysicsDetail::isStreamableEntity(item.e)) {
                            const ::JPH::AABox bounds = bi.GetTransformedShape(id).GetWorldSpaceBounds();
                            const Core::ChunkFootprint fp = Core::computeChunkFootprint(bounds, streamCfg);
                            if (!PhysicsDetail::areFootprintChunksActive(w, *ctx, streamCfg, fp)) {
                                spawnFrozen = true;
                                ctx->frozenRegistry.insertOrUpdate(item.e.id(), fp);
                            }
                        }

                        const bool wantsInactive = spawnFrozen || item.e.has<PhysicsInactive>() || item.e.has<Inactivate>();
                        if (wantsInactive) {
                            item.e.remove<PhysicsActive>();
                            item.e.remove<Inactivate>();
                            item.e.add<PhysicsInactive>();
                            if (spawnFrozen) item.e.add<PhysicsFrozenByTerrain>();
                        } else {
                            item.e.remove<PhysicsInactive>();
                            item.e.remove<PhysicsFrozenByTerrain>();
                            item.e.add<PhysicsActive>();
                            batchAddAwake.push_back(id);
                        }
                        item.e.remove<PhysicsActivationDirty>();
                        item.e.remove<PhysicsConfigDirty>();
                    }

                    if (!batchAddAwake.empty())  phys.addBodies(batchAddAwake, true);
                    if (!batchAddAsleep.empty()) phys.addBodies(batchAddAsleep, false);
                    if (addedStaticOrTerrain)    phys.markBroadPhaseDirty();

                    // 1C. Live property mutation for existing RigidBody entities (Phase 2.2)
                    struct PendingConfig {
                        flecs::entity e;
                        RigidBodyDesc desc;
                        ::JPH::BodyID id;
                    };
                    std::vector<PendingConfig> pendingCfg;
                    qDirtyConfig.each([&](flecs::entity e, const RigidBodyDesc& d, const PhysicsBody& b) {
                        if (e.has<PhysicsConfigDirty>()) {
                            pendingCfg.push_back({e, d, b.id});
                        }
                    });

                    for (const auto& item : pendingCfg) {
                        flecs::entity e = item.e;
                        if (!e.is_alive()) continue;
                        e.remove<PhysicsConfigDirty>();
                        const auto& d = item.desc;
                        const ::JPH::BodyID id = item.id;

                        bi.SetFriction(id, d.friction);
                        bi.SetRestitution(id, d.restitution);
                        bi.SetGravityFactor(id, d.gravityFactor);
                        bi.SetMotionQuality(id, PhysicsDetail::toJoltMotionQuality(d.motionQuality));

                        const PhysicsLayer newLayer = PhysicsDetail::resolveRigidBodyLayer(*reg, d);
                        if (bi.GetObjectLayer(id) != static_cast<::JPH::ObjectLayer>(newLayer)) {
                            bi.SetObjectLayer(id, static_cast<::JPH::ObjectLayer>(newLayer));
                        }

                        const ::JPH::EMotionType desiredMotion = PhysicsDetail::toJoltMotionType(d.kind);
                        if (bi.GetMotionType(id) != desiredMotion) {
                            bi.SetMotionType(id, desiredMotion, ::JPH::EActivation::Activate);
                            e.remove<PhysicsDynamic>();
                            e.remove<PhysicsKinematic>();
                            if (d.kind == BodyKind::Dynamic) {
                                e.add<PhysicsDynamic>();
                                if (const auto* tf = e.try_get<Lu::Component::Transform>()) {
                                    e.set<PhysicsPose>({tf->position, tf->rotation, tf->position, tf->rotation, true});
                                }
                            } else if (d.kind == BodyKind::Kinematic) {
                                e.add<PhysicsKinematic>();
                            } else {
                                phys.markBroadPhaseDirty();
                            }
                        }

                        ::JPH::ShapeRefC newShape = Core::buildOrGetShape(
                            w, ctx->shapeCache, d.shape, d.halfExtents,
                            d.localOffset, d.localRotation, d.centerOfMassOffset,
                            d.meshAsset, d.meshScale, d.convexPoints, d.subShapes);
                        if (newShape && newShape.GetPtr() != bi.GetShape(id).GetPtr()) {
                            bi.SetShape(id, newShape.GetPtr(), d.kind == BodyKind::Dynamic, ::JPH::EActivation::Activate);
                        }

                        // Preserve explicit RigidBodyDesc::mass (SetShape recalculates density-based mass)
                        if (d.kind == BodyKind::Dynamic) {
                            ::JPH::BodyLockWrite lock(phys.getPhysicsSystem().GetBodyLockInterface(), id);
                            if (lock.Succeeded()) {
                                if (auto* mp = lock.GetBody().GetMotionPropertiesUnchecked()) {
                                    mp->ScaleToMass(std::max(d.mass, 0.001f));
                                }
                            }
                        }
                    }

                    // 1C-2. Live property mutation for existing PhysicsSensor entities
                    struct PendingSensorCfg {
                        flecs::entity e;
                        PhysicsSensor desc;
                        ::JPH::BodyID id;
                    };
                    std::vector<PendingSensorCfg> pendingSensorCfg;
                    qDirtySensorCfg.each([&](flecs::entity e, const PhysicsSensor& s, const PhysicsBody& b) {
                        if (e.has<PhysicsConfigDirty>()) pendingSensorCfg.push_back({e, s, b.id});
                    });
                    for (const auto& item : pendingSensorCfg) {
                        if (!item.e.is_alive()) continue;
                        item.e.remove<PhysicsConfigDirty>();
                        const auto& s = item.desc;
                        const PhysicsLayer newLayer = s.layer.isValid() ? s.layer : reg->defaultSensorLayer();
                        if (bi.GetObjectLayer(item.id) != static_cast<::JPH::ObjectLayer>(newLayer)) {
                            bi.SetObjectLayer(item.id, static_cast<::JPH::ObjectLayer>(newLayer));
                        }
                        ::JPH::ShapeRefC newShape = Core::buildOrGetShape(
                            w, ctx->shapeCache, s.shape, s.halfExtents,
                            s.localOffset, s.localRotation, glm::vec3(0.0f),
                            s.meshAsset, s.meshScale, s.convexPoints, s.subShapes);
                        if (newShape && newShape.GetPtr() != bi.GetShape(item.id).GetPtr()) {
                            bi.SetShape(item.id, newShape.GetPtr(), false, ::JPH::EActivation::Activate);
                        }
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

                    // 2A. Freeze all streamable bodies & sensors overlapping ANY deactivating chunk
                    // (before removing the chunks from the broadphase)
                    if (!deactivatedChunks.empty()) {
                        PhysicsDetail::freezeBodiesOfChunks(w, *ctx, streamCfg, deactivatedChunks, toDeactivate);
                    }

                    if (!toDeactivate.empty()) {
                        phys.removeBodies(toDeactivate);
                        if (!deactivatedChunks.empty()) phys.markBroadPhaseDirty();
                    }

                    // 2B. Add activating chunks & bodies FIRST so ground is solid before thawing
                    if (!toActivate.empty()) {
                        phys.addBodies(toActivate, true);
                        if (!activatedChunks.empty()) phys.markBroadPhaseDirty();
                    }

                    // 2C. Thaw frozen bodies/sensors whose FULL XZ chunk footprint is now active
                    if (!activatedChunks.empty()) {
                        std::vector<::JPH::BodyID> thawedIds;
                        std::vector<PhysicsDetail::ThawedVelocityRestore> thawedVels;
                        PhysicsDetail::thawBodiesForChunks(w, *ctx, streamCfg, activatedChunks, thawedIds, thawedVels);
                        if (!thawedIds.empty()) {
                            phys.addBodies(thawedIds, true);
                        }
                        for (const auto& rv : thawedVels) {
                            bi.SetLinearAndAngularVelocity(
                                rv.id, Core::toJoltVec3(rv.linearVel), Core::toJoltVec3(rv.angularVel));
                        }
                    }

                    phys.flushBroadPhaseOptimization();
                }
            });

        // ---- PrePhysics 1B: Build CharacterRigidBody & CharacterVirtual ------
        auto qDirtyCharRB   = world.query<const CharacterRigidBodyDesc, const Lu::Component::Transform>();
        auto qDirtyCharVirt = world.query<const CharacterVirtualDesc, const Lu::Component::Transform>();

        world.system("PhysicsBuildCharacters")
            .kind(prePhysics).immediate()
            .run([qDirtyCharRB, qDirtyCharVirt](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    const auto* reg = w.try_get<PhysicsLayerRegistry>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized() || !reg) continue;
                    auto& phys = *ctx->physics;

                    struct PendingRB { flecs::entity e; CharacterRigidBodyDesc d; Lu::Component::Transform tf; };
                    std::vector<PendingRB> batchRB;
                    qDirtyCharRB.each([&](flecs::entity e, const CharacterRigidBodyDesc& d, const Lu::Component::Transform& tf) {
                        if (e.has<CharacterDirty>() && !e.has<CharacterRigidBody>()) batchRB.push_back({e, d, tf});
                    });

                    for (const auto& item : batchRB) {
                        if (!item.e.is_alive()) continue;
                        item.e.remove<CharacterDirty>();
                        auto standing = Core::makeFeetOriginCapsule(item.d.standingRadius, item.d.standingHalfHeight);
                        auto crouching = Core::makeFeetOriginCapsule(item.d.standingRadius, item.d.crouchingHalfHeight);
                        if (!standing) continue;

                        const PhysicsLayer layer = item.d.layer.isValid() ? item.d.layer : reg->defaultDynamicLayer();
                        ::JPH::Ref<::JPH::CharacterSettings> settings = new ::JPH::CharacterSettings();
                        settings->mShape = standing;
                        settings->mUp = ::JPH::Vec3::sAxisY();
                        settings->mMaxSlopeAngle = ::JPH::DegreesToRadians(item.d.maxSlopeDegrees);
                        settings->mLayer = static_cast<::JPH::ObjectLayer>(layer);
                        settings->mMass = item.d.mass;
                        settings->mFriction = item.d.friction;
                        settings->mGravityFactor = item.d.gravityFactor;
                        settings->mSupportingVolume = ::JPH::Plane(::JPH::Vec3::sAxisY(), -item.d.standingRadius);

                        float initYaw = 0.0f;
                        if (const auto* inp = item.e.try_get<CharacterInput>()) initYaw = inp->yaw;
                        const glm::quat initRot = glm::angleAxis(initYaw, glm::vec3(0.0f, 1.0f, 0.0f));

                        ::JPH::Ref<::JPH::Character> ch = new ::JPH::Character(
                            settings,
                            ::JPH::RVec3(item.tf.position.x, item.tf.position.y, item.tf.position.z),
                            Core::toJoltQuat(initRot),
                            static_cast<::JPH::uint64>(item.e.id()),
                            &phys.getPhysicsSystem());

                        const bool wantsInactive = item.e.has<PhysicsInactive>() || item.e.has<Inactivate>();
                        if (!wantsInactive) {
                            ch->AddToPhysicsSystem(::JPH::EActivation::Activate);
                            item.e.remove<PhysicsInactive>();
                            item.e.add<PhysicsActive>();
                        } else {
                            item.e.remove<PhysicsActive>();
                            item.e.add<PhysicsInactive>();
                        }

                        phys.registerExternalBody(ch->GetBodyID(), item.e.id(), false);

                        if (!item.e.has<CharacterInput>())  item.e.set<CharacterInput>({});
                        if (!item.e.has<CharacterTuning>()) item.e.set<CharacterTuning>({.maxSlopeDegrees = item.d.maxSlopeDegrees});
                        item.e.set<CharacterState>({.yaw = initYaw});
                        item.e.set<PhysicsPose>({item.tf.position, initRot, item.tf.position, initRot, true});
                        item.e.set<CharacterRigidBody>({std::move(ch), std::move(standing), std::move(crouching), false});
                    }

                    struct PendingVirt { flecs::entity e; CharacterVirtualDesc d; Lu::Component::Transform tf; };
                    std::vector<PendingVirt> batchVirt;
                    qDirtyCharVirt.each([&](flecs::entity e, const CharacterVirtualDesc& d, const Lu::Component::Transform& tf) {
                        if (e.has<CharacterDirty>() && !e.has<CharacterVirtual>()) batchVirt.push_back({e, d, tf});
                    });

                    for (const auto& item : batchVirt) {
                        if (!item.e.is_alive()) continue;
                        item.e.remove<CharacterDirty>();
                        auto standing = Core::makeFeetOriginCapsule(item.d.standingRadius, item.d.standingHalfHeight);
                        auto crouching = Core::makeFeetOriginCapsule(item.d.standingRadius, item.d.crouchingHalfHeight);
                        if (!standing) continue;

                        const PhysicsLayer layer = item.d.layer.isValid() ? item.d.layer : reg->defaultDynamicLayer();
                        ::JPH::CharacterVirtualSettings settings;
                        settings.mShape = standing;
                        settings.mUp = ::JPH::Vec3::sAxisY();
                        settings.mMaxSlopeAngle = ::JPH::DegreesToRadians(item.d.maxSlopeDegrees);
                        settings.mMass = item.d.mass;
                        settings.mMaxStrength = item.d.maxStrength;
                        settings.mPredictiveContactDistance = item.d.predictiveContactDistance;
                        settings.mSupportingVolume = ::JPH::Plane(::JPH::Vec3::sAxisY(), -item.d.standingRadius);
                        if (item.d.enableInnerBody) {
                            settings.mInnerBodyShape = standing;
                            settings.mInnerBodyLayer = static_cast<::JPH::ObjectLayer>(layer);
                        }

                        float initYaw = 0.0f;
                        if (const auto* inp = item.e.try_get<CharacterInput>()) initYaw = inp->yaw;
                        const glm::quat initRot = glm::angleAxis(initYaw, glm::vec3(0.0f, 1.0f, 0.0f));

                        ::JPH::Ref<::JPH::CharacterVirtual> ch = new ::JPH::CharacterVirtual(
                            &settings,
                            ::JPH::RVec3(item.tf.position.x, item.tf.position.y, item.tf.position.z),
                            Core::toJoltQuat(initRot),
                            static_cast<::JPH::uint64>(item.e.id()),
                            &phys.getPhysicsSystem());
                        ch->SetListener(phys.getCharacterListener());
                        if (ctx->charVsChar) {
                            ch->SetCharacterVsCharacterCollision(ctx->charVsChar.get());
                            ctx->charVsChar->Add(ch.GetPtr());
                        }

                        const ::JPH::BodyID innerId = ch->GetInnerBodyID();
                        if (!innerId.IsInvalid()) {
                            phys.getBodyInterface().SetUserData(innerId, static_cast<::JPH::uint64>(item.e.id()));
                            phys.registerExternalBody(innerId, item.e.id(), false);
                        }

                        if (!item.e.has<PhysicsInactive>()) item.e.add<PhysicsActive>();
                        if (!item.e.has<CharacterInput>())  item.e.set<CharacterInput>({});
                        if (!item.e.has<CharacterTuning>()) item.e.set<CharacterTuning>({.maxSlopeDegrees = item.d.maxSlopeDegrees});
                        item.e.set<CharacterState>({.yaw = initYaw});
                        item.e.set<PhysicsPose>({item.tf.position, initRot, item.tf.position, initRot, true});
                        item.e.set<CharacterVirtual>({std::move(ch), std::move(standing), std::move(crouching), innerId, false});
                    }
                }
            });

        // ---- PrePhysics 2: Build / rebuild PhysicsConstraints (Phase 2.4) ----
        auto qDirtyConstraints = world.query<const PhysicsConstraint>();

        world.system("PhysicsBuildConstraints")
            .kind(prePhysics).immediate()
            .run([qDirtyConstraints](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) continue;

                    struct PendingConstraint {
                        flecs::entity e;
                        PhysicsConstraint desc;
                    };
                    std::vector<PendingConstraint> batch;
                    qDirtyConstraints.each([&](flecs::entity e, const PhysicsConstraint& c) {
                        if (e.has<PhysicsConstraintDirty>()) batch.push_back({e, c});
                    });

                    for (const auto& item : batch) {
                        if (!item.e.is_alive()) continue;
                        flecs::entity entA(w, item.desc.bodyA);
                        const auto* bodyA = entA.is_alive() ? entA.try_get<PhysicsBody>() : nullptr;
                        if (!bodyA || bodyA->id.IsInvalid()) continue; // wait until bodyA exists

                        ::JPH::BodyID idB;
                        if (item.desc.bodyB != 0) {
                            flecs::entity entB(w, item.desc.bodyB);
                            const auto* bodyB = entB.is_alive() ? entB.try_get<PhysicsBody>() : nullptr;
                            if (!bodyB || bodyB->id.IsInvalid()) continue; // wait until bodyB exists
                            idB = bodyB->id;
                        }

                        item.e.remove<PhysicsConstraintDirty>();
                        if (item.e.has<PhysicsConstraintHandle>()) {
                            item.e.remove<PhysicsConstraintHandle>(); // triggers on_remove cleanup
                        }

                        auto constraint = Core::createJoltConstraint(*ctx->physics, item.desc, bodyA->id, idB);
                        if (constraint) {
                            item.e.set<PhysicsConstraintHandle>({std::move(constraint)});
                        }
                    }
                }
            });

        // ---- PrePhysics 3: Apply runtime commands (Phase 2.2 / 2.3) ----------
        auto qTeleports = world.query<const PhysicsTeleport, const PhysicsBody>();
        auto qVelCmds   = world.query<PhysicsVelocity, const PhysicsBody>();
        auto qForces    = world.query<const PhysicsForce, const PhysicsBody>();
        auto qImpulses  = world.query<const PhysicsImpulse, const PhysicsBody>();
        auto qWakeSleep = world.query<const PhysicsBody>();

        world.system("PhysicsApplyCommands")
            .kind(prePhysics).immediate()
            .run([qTeleports, qVelCmds, qForces, qImpulses, qWakeSleep](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) continue;
                    auto& bi = ctx->physics->getBodyInterface();

                    // Teleports
                    struct PendingTeleport { flecs::entity e; PhysicsTeleport tp; ::JPH::BodyID id; };
                    std::vector<PendingTeleport> teleports;
                    qTeleports.each([&](flecs::entity e, const PhysicsTeleport& tp, const PhysicsBody& b) {
                        teleports.push_back({e, tp, b.id});
                    });
                    for (const auto& item : teleports) {
                        if (!item.e.is_alive()) continue;
                        const glm::quat rot = item.tp.useRotation
                            ? glm::normalize(item.tp.rotation)
                            : Core::toGlmQuat(bi.GetRotation(item.id));
                        bi.SetPositionAndRotation(
                            item.id,
                            ::JPH::RVec3(item.tp.position.x, item.tp.position.y, item.tp.position.z),
                            Core::toJoltQuat(rot),
                            ::JPH::EActivation::Activate);
                        if (item.tp.resetVelocity && bi.GetMotionType(item.id) == ::JPH::EMotionType::Dynamic) {
                            bi.SetLinearAndAngularVelocity(item.id, ::JPH::Vec3::sZero(), ::JPH::Vec3::sZero());
                        }
                        if (auto* tf = item.e.try_get_mut<Lu::Component::Transform>()) {
                            tf->position = item.tp.position;
                            tf->rotation = rot;
                        }
                        if (auto* pose = item.e.try_get_mut<PhysicsPose>()) {
                            pose->prevPosition = pose->currPosition = item.tp.position;
                            pose->prevRotation = pose->currRotation = rot;
                            pose->initialized = true;
                        }
                        // If teleported while frozen by terrain streaming, re-bucket and thaw if destination is active
                        if (item.e.has<PhysicsFrozenByTerrain>()) {
                            const auto& streamCfg = w.ensure<PhysicsStreamingConfig>();
                            const ::JPH::AABox bounds = bi.GetTransformedShape(item.id).GetWorldSpaceBounds();
                            const Core::ChunkFootprint fp = Core::computeChunkFootprint(bounds, streamCfg);
                            if (PhysicsDetail::areFootprintChunksActive(w, *ctx, streamCfg, fp)) {
                                ctx->frozenRegistry.erase(item.e.id());
                                item.e.remove<PhysicsFrozenByTerrain>();
                                item.e.remove<PhysicsInactive>();
                                item.e.add<PhysicsActive>();
                                ctx->physics->addBody(item.id, true);
                            } else {
                                ctx->frozenRegistry.insertOrUpdate(item.e.id(), fp);
                            }
                        }
                        item.e.remove<PhysicsTeleport>();
                    }

                    // Velocity overrides
                    qVelCmds.each([&](flecs::entity, PhysicsVelocity& v, const PhysicsBody& b) {
                        if (v.applyLinear) {
                            bi.SetLinearVelocity(b.id, Core::toJoltVec3(v.linear));
                            v.applyLinear = false;
                        }
                        if (v.applyAngular) {
                            bi.SetAngularVelocity(b.id, Core::toJoltVec3(v.angular));
                            v.applyAngular = false;
                        }
                    });

                    // Forces & Torques
                    std::vector<flecs::entity> appliedForces;
                    qForces.each([&](flecs::entity e, const PhysicsForce& f, const PhysicsBody& b) {
                        if (glm::dot(f.force, f.force) > 1e-10f) {
                            if (f.atCenter) {
                                bi.AddForce(b.id, Core::toJoltVec3(f.force));
                            } else {
                                bi.AddForce(b.id, Core::toJoltVec3(f.force),
                                            ::JPH::RVec3(f.point.x, f.point.y, f.point.z));
                            }
                        }
                        if (glm::dot(f.torque, f.torque) > 1e-10f) {
                            bi.AddTorque(b.id, Core::toJoltVec3(f.torque));
                        }
                        appliedForces.push_back(e);
                    });
                    for (flecs::entity e : appliedForces) {
                        if (e.is_alive()) e.remove<PhysicsForce>();
                    }

                    // Impulses
                    std::vector<flecs::entity> appliedImpulses;
                    qImpulses.each([&](flecs::entity e, const PhysicsImpulse& imp, const PhysicsBody& b) {
                        if (glm::dot(imp.impulse, imp.impulse) > 1e-10f) {
                            if (imp.atCenter) {
                                bi.AddImpulse(b.id, Core::toJoltVec3(imp.impulse));
                            } else {
                                bi.AddImpulse(b.id, Core::toJoltVec3(imp.impulse),
                                              ::JPH::RVec3(imp.point.x, imp.point.y, imp.point.z));
                            }
                        }
                        if (glm::dot(imp.angularImpulse, imp.angularImpulse) > 1e-10f) {
                            bi.AddAngularImpulse(b.id, Core::toJoltVec3(imp.angularImpulse));
                        }
                        appliedImpulses.push_back(e);
                    });
                    for (flecs::entity e : appliedImpulses) {
                        if (e.is_alive()) e.remove<PhysicsImpulse>();
                    }

                    // Wake / Sleep commands
                    std::vector<std::pair<flecs::entity, ::JPH::BodyID>> toWake;
                    std::vector<std::pair<flecs::entity, ::JPH::BodyID>> toSleep;
                    qWakeSleep.each([&](flecs::entity e, const PhysicsBody& b) {
                        if (e.has<PhysicsWake>())  toWake.push_back({e, b.id});
                        if (e.has<PhysicsSleep>()) toSleep.push_back({e, b.id});
                    });
                    for (auto& [e, id] : toWake) {
                        bi.ActivateBody(id);
                        e.remove<PhysicsWake>();
                        e.remove<PhysicsSleeping>();
                    }
                    for (auto& [e, id] : toSleep) {
                        bi.DeactivateBody(id);
                        e.remove<PhysicsSleep>();
                        e.add<PhysicsSleeping>();
                    }
                }
            });

        // ---- PrePhysics 4: Runtime Heightfield Deformation (Phase 4.4) -------
        auto qDirtyHeightRegions = world.query<const TerrainChunk, const TerrainChunkDirtyRegion, const PhysicsBody>();
        world.system("PhysicsDeformTerrain")
            .kind(prePhysics).immediate()
            .run([qDirtyHeightRegions](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    auto* ctx = w.try_get_mut<PhysicsWorldContext>();
                    if (!ctx || !ctx->physics || !ctx->physics->isInitialized()) continue;
                    auto& phys = *ctx->physics;
                    auto& bi = phys.getBodyInterface();

                    struct PendingDeform {
                        flecs::entity e;
                        TerrainChunkDirtyRegion region;
                        ::JPH::BodyID id;
                    };
                    std::vector<PendingDeform> batch;
                    qDirtyHeightRegions.each([&](flecs::entity e, const TerrainChunk&,
                                                 const TerrainChunkDirtyRegion& r, const PhysicsBody& b) {
                        batch.push_back({e, r, b.id});
                    });

                    for (const auto& item : batch) {
                        if (!item.e.is_alive()) continue;
                        const auto* tc = item.e.try_get<TerrainChunk>();
                        item.e.remove<TerrainChunkDirtyRegion>();
                        if (!tc || !tc->isValidForJolt()) continue;

                        const ::JPH::ShapeRefC shape = bi.GetShape(item.id);
                        if (!shape || shape->GetSubType() != ::JPH::EShapeSubType::HeightField) continue;
                        auto* hf = const_cast<::JPH::HeightFieldShape*>(
                            static_cast<const ::JPH::HeightFieldShape*>(shape.GetPtr()));

                        const uint32_t bs = std::max(tc->blockSize, 2u);
                        uint32_t sx = std::min(item.region.minSampleX, tc->sampleCount - 1);
                        uint32_t sz = std::min(item.region.minSampleZ, tc->sampleCount - 1);
                        uint32_t reqX = (item.region.countX == 0) ? (tc->sampleCount - sx) : item.region.countX;
                        uint32_t reqZ = (item.region.countZ == 0) ? (tc->sampleCount - sz) : item.region.countZ;

                        // Align to Jolt mBlockSize multiples
                        const uint32_t endX = std::min(tc->sampleCount, sx + reqX);
                        const uint32_t endZ = std::min(tc->sampleCount, sz + reqZ);
                        sx = (sx / bs) * bs;
                        sz = (sz / bs) * bs;
                        uint32_t cx = ((endX - sx + bs - 1) / bs) * bs;
                        uint32_t cz = ((endZ - sz + bs - 1) / bs) * bs;
                        if (sx + cx > tc->sampleCount) cx = ((tc->sampleCount - sx) / bs) * bs;
                        if (sz + cz > tc->sampleCount) cz = ((tc->sampleCount - sz) / bs) * bs;

                        // Check if any modified height exceeds the quantized [min, max] range of the existing HeightFieldShape
                        const float minEnc = hf->GetMinHeightValue();
                        const float maxEnc = hf->GetMaxHeightValue();
                        bool outOfRange = (cx == 0 || cz == 0);
                        for (uint32_t z = sz; !outOfRange && z < sz + cz; ++z) {
                            for (uint32_t x = sx; x < sx + cx; ++x) {
                                const float h = tc->heights[z * tc->sampleCount + x];
                                if (h == TerrainChunk::kHoleValue) continue;
                                const float sh = h * tc->heightScale;
                                if (sh < minEnc || sh > maxEnc) { outOfRange = true; break; }
                            }
                        }

                        if (!outOfRange) {
                            hf->SetHeights(
                                sx, sz, cx, cz,
                                tc->heights.data() + sz * tc->sampleCount + sx,
                                static_cast<intptr_t>(tc->sampleCount),
                                *phys.getTempAllocator(),
                                tc->activeEdgeCosThresholdAngle);
                        } else {
                            // Rebuild HeightFieldShape when deformation exceeds initial min/max height bounds
                            const uint32_t expectedCells = (tc->sampleCount - 1) * (tc->sampleCount - 1);
                            const bool hasMaterials = !tc->materials.empty() && tc->materialIndices.size() == expectedCells;
                            ::JPH::PhysicsMaterialList matList;
                            if (hasMaterials) {
                                matList.reserve(tc->materials.size());
                                for (const auto& m : tc->materials) {
                                    matList.push_back(new Core::TerrainPhysicsMaterial(m.name, m.surfaceId, m.friction, m.restitution));
                                }
                            }
                            ::JPH::HeightFieldShapeSettings hfs(
                                tc->heights.data(), ::JPH::Vec3::sZero(),
                                ::JPH::Vec3(tc->cellSize, tc->heightScale, tc->cellSize),
                                tc->sampleCount,
                                hasMaterials ? tc->materialIndices.data() : nullptr,
                                matList);
                            hfs.mBlockSize = tc->blockSize;
                            hfs.mBitsPerSample = tc->bitsPerSample;
                            hfs.mActiveEdgeCosThresholdAngle = tc->activeEdgeCosThresholdAngle;
                            if (auto res = hfs.Create(); !res.HasError()) {
                                bi.SetShape(item.id, res.Get().GetPtr(), false, ::JPH::EActivation::DontActivate);
                            }
                        }

                        // Wake sleeping bodies above the deformed region
                        const glm::vec3 lo(
                            tc->origin.x + sx * tc->cellSize - 1.0f,
                            tc->origin.y - 20.0f,
                            tc->origin.z + sz * tc->cellSize - 1.0f);
                        const glm::vec3 hi(
                            tc->origin.x + (sx + cx) * tc->cellSize + 1.0f,
                            tc->origin.y + 50.0f,
                            tc->origin.z + (sz + cz) * tc->cellSize + 1.0f);
                        ::JPH::BroadPhaseLayerFilter bpAll;
                        ::JPH::ObjectLayerFilter objAll;
                        bi.ActivateBodiesInAABox(::JPH::AABox(Core::toJoltVec3(lo), Core::toJoltVec3(hi)), bpAll, objAll);
                    }
                }
            });

        // ---- PrePhysics 5: Budgeted Terrain Streaming with Hysteresis --------
        auto foci = std::make_shared<std::vector<glm::vec3>>();
        auto streamTimer = std::make_shared<float>(0.0f);
        auto qAllChunks = world.query<const TerrainChunk>();

        world.system("ClearStreamingFoci").kind(prePhysics)
            .run([foci](flecs::iter& it) { while (it.next()) foci->clear(); });

        world.system<const Lu::Component::Transform>("CollectStreamingFoci")
            .with<PhysicsFocus>().kind(prePhysics)
            .each([foci](const Lu::Component::Transform& transform) {
                foci->push_back(transform.position);
            });

        world.system("TerrainStreaming").kind(prePhysics)
            .run([foci, streamTimer, qAllChunks](flecs::iter& it) {
                while (it.next()) {
                    if (foci->empty()) continue;
                    flecs::world w = it.world();
                    const auto& cfg = w.ensure<PhysicsStreamingConfig>();
                    *streamTimer += it.delta_time();
                    if (cfg.updateInterval > 0.0f && *streamTimer < cfg.updateInterval) continue;
                    *streamTimer = 0.0f;

                    struct Candidate { flecs::entity e; float dist; };
                    std::vector<Candidate> toActivate;
                    std::vector<Candidate> toDeactivate;

                    qAllChunks.each([&](flecs::entity e, const TerrainChunk& c) {
                        const glm::vec2 mn(c.origin.x, c.origin.z), mx = mn + glm::vec2(c.worldSize());
                        float best = FLT_MAX;
                        for (const auto& f : *foci) {
                            glm::vec2 p(f.x, f.z);
                            best = std::min(best, glm::length(p - glm::clamp(p, mn, mx)));
                        }
                        const bool active = e.has<PhysicsActive>();
                        if (!active && best <= cfg.activateRadius)      toActivate.push_back({e, best});
                        else if (active && best > cfg.deactivateRadius) toDeactivate.push_back({e, best});
                    });

                    // Activate closest chunks first, deactivate farthest chunks first (budgeted per frame)
                    std::sort(toActivate.begin(), toActivate.end(),
                              [](const Candidate& a, const Candidate& b) { return a.dist < b.dist; });
                    std::sort(toDeactivate.begin(), toDeactivate.end(),
                              [](const Candidate& a, const Candidate& b) { return a.dist > b.dist; });

                    const size_t maxAct = std::min(toActivate.size(), static_cast<size_t>(cfg.maxChunkActivationsPerFrame));
                    const size_t maxDeact = std::min(toDeactivate.size(), static_cast<size_t>(cfg.maxChunkDeactivationsPerFrame));
                    for (size_t i = 0; i < maxAct; ++i)   PhysicsDetail::activate(toActivate[i].e);
                    for (size_t i = 0; i < maxDeact; ++i) PhysicsDetail::deactivate(toDeactivate[i].e);
                }
            });

        // ---- PhysicsStep: Fixed-timestep substep loop ------------------------
        auto qDynamicPose     = world.query<PhysicsPose, const PhysicsBody>();
        auto qKinematicBodies = world.query<const Lu::Component::Transform, const PhysicsBody>();
        auto qCharRB          = world.query<CharacterRigidBody, const CharacterRigidBodyDesc, CharacterInput, CharacterState, PhysicsPose>();
        auto qCharVirt        = world.query<CharacterVirtual, const CharacterVirtualDesc, CharacterInput, CharacterState, PhysicsPose>();

        world.system("PhysicsUpdate").kind(physicsStep)
            .run([qDynamicPose, qKinematicBodies, qCharRB, qCharVirt](flecs::iter& it) {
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
                        auto& ps = phys.getPhysicsSystem();
                        const auto* reg = w.try_get<PhysicsLayerRegistry>();
                        const glm::vec3 gravity = phys.getGravity();

                        for (int s = 0; s < steps; ++s) {
                            qDynamicPose.each([&](flecs::entity e, PhysicsPose& pose, const PhysicsBody&) {
                                if (!e.has<PhysicsDynamic>() || !e.has<PhysicsActive>()) return;
                                pose.prevPosition = pose.currPosition;
                                pose.prevRotation = pose.currRotation;
                            });

                            qKinematicBodies.each([&](flecs::entity e, const Lu::Component::Transform& tf, const PhysicsBody& b) {
                                if (!e.has<PhysicsKinematic>() || !e.has<PhysicsActive>()) return;
                                const auto* desc = e.try_get<RigidBodyDesc>();
                                const bool teleportMode = desc && desc->kinematicMode == KinematicMoveMode::Teleport;
                                const ::JPH::RVec3 jPos(tf.position.x, tf.position.y, tf.position.z);
                                const ::JPH::Quat jRot = Core::toJoltQuat(glm::normalize(tf.rotation));
                                if (teleportMode) {
                                    bi.SetPositionAndRotation(b.id, jPos, jRot, ::JPH::EActivation::Activate);
                                } else {
                                    bi.MoveKinematic(b.id, jPos, jRot, cfg->fixedTimeStep);
                                }
                            });

                            // Pre-step CharacterRigidBody (JPH::Character)
                            qCharRB.each([&](flecs::entity e, CharacterRigidBody& c, const CharacterRigidBodyDesc& d,
                                             CharacterInput& in, CharacterState& st, PhysicsPose& pose) {
                                if (!c.character || !e.has<PhysicsActive>()) return;
                                pose.prevPosition = pose.currPosition;
                                pose.prevRotation = pose.currRotation;

                                if (in.hasTeleport) {
                                    c.character->SetPositionAndRotation(
                                        ::JPH::RVec3(in.teleportTarget.x, in.teleportTarget.y, in.teleportTarget.z),
                                        Core::toJoltQuat(glm::angleAxis(in.yaw, glm::vec3(0.0f, 1.0f, 0.0f))));
                                    c.character->SetLinearVelocity(::JPH::Vec3::sZero());
                                    st.verticalSpeed = 0.0f;
                                    pose.prevPosition = pose.currPosition = in.teleportTarget;
                                    in.hasTeleport = false;
                                }

                                // Stance switch (standing <-> crouching with headroom collision check)
                                if (in.wantsCrouch != c.isCrouching) {
                                    const auto& targetShape = in.wantsCrouch ? c.crouchingShape : c.standingShape;
                                    if (targetShape && c.character->SetShape(targetShape.GetPtr(), 0.05f)) {
                                        c.isCrouching = in.wantsCrouch;
                                    }
                                }
                                st.isCrouching = c.isCrouching;

                                const auto* tuningPtr = e.try_get<CharacterTuning>();
                                const CharacterTuning defaultTuning{};
                                const CharacterTuning& tuning = tuningPtr ? *tuningPtr : defaultTuning;

                                const bool grounded = c.character->GetGroundState() == ::JPH::CharacterBase::EGroundState::OnGround;
                                const auto gv = c.character->GetGroundVelocity();
                                const glm::vec3 vel = Core::computeCharacterSubstepVelocity(
                                    in, tuning, st, grounded,
                                    glm::vec3(gv.GetX(), gv.GetY(), gv.GetZ()),
                                    gravity * d.gravityFactor, cfg->fixedTimeStep);

                                c.character->SetLinearVelocity(Core::toJoltVec3(vel));
                                c.character->SetRotation(Core::toJoltQuat(glm::angleAxis(in.yaw, glm::vec3(0.0f, 1.0f, 0.0f))));
                            });

                            phys.stepSingle(cfg->fixedTimeStep);

                            // Post-step CharacterRigidBody: mandatory PostSimulation + readback
                            qCharRB.each([&](flecs::entity e, CharacterRigidBody& c, const CharacterRigidBodyDesc& d,
                                             CharacterInput& in, CharacterState& st, PhysicsPose& pose) {
                                if (!c.character || !e.has<PhysicsActive>()) return;
                                c.character->PostSimulation(d.maxSeparationDistance);
                                const auto gs = c.character->GetGroundState();
                                st.groundState = Core::toCharacterGroundState(gs);
                                st.onGround = (gs == ::JPH::CharacterBase::EGroundState::OnGround);
                                const auto gn = c.character->GetGroundNormal();
                                st.groundNormal = glm::vec3(gn.GetX(), gn.GetY(), gn.GetZ());
                                const auto gv = c.character->GetGroundVelocity();
                                st.groundVelocity = glm::vec3(gv.GetX(), gv.GetY(), gv.GetZ());
                                st.groundEntity = phys.getBodyTable().get(c.character->GetGroundBodyID());
                                const auto av = c.character->GetLinearVelocity();
                                st.velocity = glm::vec3(av.GetX(), av.GetY(), av.GetZ());
                                st.verticalSpeed = av.GetY();

                                pose.currPosition = Core::toGlmVec3(c.character->GetPosition());
                                pose.currRotation = glm::angleAxis(in.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                                pose.initialized = true;
                            });

                            // Fixed-step CharacterVirtual (JPH::CharacterVirtual::ExtendedUpdate)
                            qCharVirt.each([&](flecs::entity e, CharacterVirtual& c, const CharacterVirtualDesc& d,
                                               CharacterInput& in, CharacterState& st, PhysicsPose& pose) {
                                if (!c.character || !e.has<PhysicsActive>()) return;
                                pose.prevPosition = pose.currPosition;
                                pose.prevRotation = pose.currRotation;

                                if (in.hasTeleport) {
                                    c.character->SetPosition(::JPH::RVec3(in.teleportTarget.x, in.teleportTarget.y, in.teleportTarget.z));
                                    c.character->SetLinearVelocity(::JPH::Vec3::sZero());
                                    st.verticalSpeed = 0.0f;
                                    pose.prevPosition = pose.currPosition = in.teleportTarget;
                                    in.hasTeleport = false;
                                }

                                const ::JPH::ObjectLayer objLayer = static_cast<::JPH::ObjectLayer>(
                                    d.layer.isValid() ? d.layer : (reg ? reg->defaultDynamicLayer() : PhysicsLayer{0}));
                                const auto bpFilter = ps.GetDefaultBroadPhaseLayerFilter(objLayer);
                                const auto objFilter = ps.GetDefaultLayerFilter(objLayer);
                                ::JPH::IgnoreSingleBodyFilter ignoreInner(c.innerBodyId);

                                // Stance switch (standing <-> crouching with ceiling collision check)
                                if (in.wantsCrouch != c.isCrouching) {
                                    const auto& targetShape = in.wantsCrouch ? c.crouchingShape : c.standingShape;
                                    if (targetShape && c.character->SetShape(
                                            targetShape.GetPtr(), 0.05f, bpFilter, objFilter, ignoreInner, {}, *phys.getTempAllocator())) {
                                        c.isCrouching = in.wantsCrouch;
                                        if (d.enableInnerBody) {
                                            c.character->SetInnerBodyShape(targetShape.GetPtr());
                                        }
                                    }
                                }
                                st.isCrouching = c.isCrouching;

                                const auto* tuningPtr = e.try_get<CharacterTuning>();
                                const CharacterTuning defaultTuning{};
                                const CharacterTuning& tuning = tuningPtr ? *tuningPtr : defaultTuning;

                                const bool grounded = c.character->GetGroundState() == ::JPH::CharacterBase::EGroundState::OnGround;
                                const auto gv = c.character->GetGroundVelocity();
                                const glm::vec3 vel = Core::computeCharacterSubstepVelocity(
                                    in, tuning, st, grounded,
                                    glm::vec3(gv.GetX(), gv.GetY(), gv.GetZ()),
                                    gravity, cfg->fixedTimeStep);

                                c.character->SetLinearVelocity(Core::toJoltVec3(vel));
                                c.character->SetRotation(Core::toJoltQuat(glm::angleAxis(in.yaw, glm::vec3(0.0f, 1.0f, 0.0f))));

                                ::JPH::CharacterVirtual::ExtendedUpdateSettings ext;
                                ext.mStickToFloorStepDown = ::JPH::Vec3(0.0f, -d.stickToFloorDistance, 0.0f);
                                ext.mWalkStairsStepUp = ::JPH::Vec3(0.0f, d.stepUpHeight, 0.0f);

                                c.character->ExtendedUpdate(
                                    cfg->fixedTimeStep,
                                    Core::toJoltVec3(gravity),
                                    ext,
                                    bpFilter, objFilter, ignoreInner, {},
                                    *phys.getTempAllocator());

                                const auto gs = c.character->GetGroundState();
                                st.groundState = Core::toCharacterGroundState(gs);
                                st.onGround = (gs == ::JPH::CharacterBase::EGroundState::OnGround);
                                const auto gn = c.character->GetGroundNormal();
                                st.groundNormal = glm::vec3(gn.GetX(), gn.GetY(), gn.GetZ());
                                const auto gvAfter = c.character->GetGroundVelocity();
                                st.groundVelocity = glm::vec3(gvAfter.GetX(), gvAfter.GetY(), gvAfter.GetZ());
                                st.groundEntity = phys.getBodyTable().get(c.character->GetGroundBodyID());
                                const auto av = c.character->GetLinearVelocity();
                                st.velocity = glm::vec3(av.GetX(), av.GetY(), av.GetZ());
                                st.verticalSpeed = av.GetY();

                                pose.currPosition = Core::toGlmVec3(c.character->GetPosition());
                                pose.currRotation = glm::angleAxis(in.yaw, glm::vec3(0.0f, 1.0f, 0.0f));
                                pose.initialized = true;
                            });

                            // Read latest Jolt pose into curr (+ CCD sweep against thin sensors for LinearCast bodies)
                            qDynamicPose.each([&](flecs::entity e, PhysicsPose& pose, const PhysicsBody& b) {
                                if (!e.has<PhysicsDynamic>() || !e.has<PhysicsActive>()) return;
                                if (!bi.IsActive(b.id)) return;
                                ::JPH::RVec3 pos; ::JPH::Quat rot;
                                bi.GetPositionAndRotation(b.id, pos, rot);
                                const glm::vec3 newPos = Core::toGlmVec3(pos);
                                const glm::vec3 stepDelta = newPos - pose.currPosition;

                                // Jolt's LinearCast CCD intentionally skips sensors; sweep the substep
                                // segment against sensor bodies so fast spells never tunnel thin triggers.
                                if (pose.initialized && glm::dot(stepDelta, stepDelta) > 1e-4f) {
                                    if (const auto* desc = e.try_get<RigidBodyDesc>();
                                        desc && desc->motionQuality == MotionQuality::LinearCast && !desc->isSensor) {
                                        struct SensorOnlyBodyFilter final : ::JPH::BodyFilter {
                                            ::JPH::BodyID self;
                                            explicit SensorOnlyBodyFilter(::JPH::BodyID s) : self(s) {}
                                            bool ShouldCollide(const ::JPH::BodyID& id) const override { return id != self; }
                                            bool ShouldCollideLocked(const ::JPH::Body& body) const override {
                                                return body.GetID() != self && body.IsSensor();
                                            }
                                        };
                                        const ::JPH::RRayCast seg(
                                            ::JPH::RVec3(pose.currPosition.x, pose.currPosition.y, pose.currPosition.z),
                                            Core::toJoltVec3(stepDelta));
                                        ::JPH::RayCastSettings rcs;
                                        rcs.mBackFaceModeTriangles = ::JPH::EBackFaceMode::CollideWithBackFaces;
                                        rcs.mBackFaceModeConvex = ::JPH::EBackFaceMode::CollideWithBackFaces;
                                        ::JPH::AllHitCollisionCollector<::JPH::CastRayCollector> col;
                                        const ::JPH::ObjectLayer myLayer = bi.GetObjectLayer(b.id);
                                        SensorOnlyBodyFilter sbf(b.id);
                                        phys.getPhysicsSystem().GetNarrowPhaseQuery().CastRay(
                                            seg, rcs, col,
                                            phys.getPhysicsSystem().GetDefaultBroadPhaseLayerFilter(myLayer),
                                            phys.getPhysicsSystem().GetDefaultLayerFilter(myLayer),
                                            sbf);
                                        for (const auto& h : col.mHits) {
                                            const flecs::entity_t sensorEnt = phys.getBodyTable().get(h.mBodyID);
                                            if (sensorEnt != 0 && sensorEnt != e.id()) {
                                                const glm::vec3 hp = Core::toGlmVec3(seg.GetPointOnRay(h.mFraction));
                                                phys.pushContactEvent({Core::CollisionEvent::Type::Begin, e.id(), sensorEnt, hp, glm::vec3(0.f), true});
                                                phys.pushContactEvent({Core::CollisionEvent::Type::End,   e.id(), sensorEnt, hp, glm::vec3(0.f), true});
                                            }
                                        }
                                    }
                                }

                                pose.currPosition = newPos;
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

        // ---- PostPhysics: Interpolate dynamic bodies + sleep tag + velocity --
        world.system<Lu::Component::Transform, const PhysicsPose, const PhysicsBody>("PullDynamicBodies")
            .with<PhysicsDynamic>().with<PhysicsActive>().kind(postPhysics)
            .each([](flecs::iter& it, size_t row, Lu::Component::Transform& transform,
                     const PhysicsPose& pose, const PhysicsBody& b) {
                flecs::entity e = it.entity(row);
                auto* ctx = it.world().try_get<PhysicsWorldContext>();
                if (pose.initialized) {
                    const float alpha = ctx ? ctx->interpolationAlpha : 1.0f;
                    transform.position = glm::mix(pose.prevPosition, pose.currPosition, alpha);
                    transform.rotation = glm::normalize(glm::slerp(pose.prevRotation, pose.currRotation, alpha));
                }

                if (ctx && ctx->physics && ctx->physics->isInitialized()) {
                    auto& bi = ctx->physics->getBodyInterface();
                    const bool sleeping = !bi.IsActive(b.id);
                    if (sleeping && !e.has<PhysicsSleeping>())      e.add<PhysicsSleeping>();
                    else if (!sleeping && e.has<PhysicsSleeping>()) e.remove<PhysicsSleeping>();

                    if (auto* vel = e.try_get_mut<PhysicsVelocity>()) {
                        const ::JPH::Vec3 lv = bi.GetLinearVelocity(b.id);
                        const ::JPH::Vec3 av = bi.GetAngularVelocity(b.id);
                        vel->linear = glm::vec3(lv.GetX(), lv.GetY(), lv.GetZ());
                        vel->angular = glm::vec3(av.GetX(), av.GetY(), av.GetZ());
                    }
                }
            });

        // ---- PostPhysics: Interpolate Characters -> Transform ----------------
        world.system<Lu::Component::Transform, const PhysicsPose>("PullCharacterRigidBodies")
            .with<CharacterRigidBody>().with<PhysicsActive>().kind(postPhysics)
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& transform, const PhysicsPose& pose) {
                if (!pose.initialized) return;
                const auto* ctx = it.world().try_get<PhysicsWorldContext>();
                const float alpha = ctx ? ctx->interpolationAlpha : 1.0f;
                transform.position = glm::mix(pose.prevPosition, pose.currPosition, alpha);
                transform.rotation = glm::normalize(glm::slerp(pose.prevRotation, pose.currRotation, alpha));
            });

        world.system<Lu::Component::Transform, const PhysicsPose>("PullCharacterVirtuals")
            .with<CharacterVirtual>().with<PhysicsActive>().kind(postPhysics)
            .each([](flecs::iter& it, size_t, Lu::Component::Transform& transform, const PhysicsPose& pose) {
                if (!pose.initialized) return;
                const auto* ctx = it.world().try_get<PhysicsWorldContext>();
                const float alpha = ctx ? ctx->interpolationAlpha : 1.0f;
                transform.position = glm::mix(pose.prevPosition, pose.currPosition, alpha);
                transform.rotation = glm::normalize(glm::slerp(pose.prevRotation, pose.currRotation, alpha));
            });

        world.system("DispatchContacts").kind(postPhysics).immediate()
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

                ::JPH::ShapeRefC shape = Core::buildOrGetShape(
                    it.world(), ctx->shapeCache, req.shape, req.halfExtents);
                if (!shape) return;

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

        // ---- PostPhysics: One-Shot / On-Demand Overlap Volume Queries --------
        world.system<const PhysicsOverlapQuery, PhysicsOverlapResult>("PhysicsOverlapQueries")
            .kind(postPhysics)
            .each([characterCapsules](flecs::iter& it, size_t row,
                                      const PhysicsOverlapQuery& req, PhysicsOverlapResult& out) {
                flecs::entity e = it.entity(row);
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

                ::JPH::ShapeRefC shape = Core::buildOrGetShape(
                    it.world(), ctx->shapeCache, req.shape, req.halfExtents);
                if (!shape) return;

                const ::JPH::RMat44 transform = ::JPH::RMat44::sRotationTranslation(
                    Core::toJoltQuat(glm::normalize(req.rotation)),
                    ::JPH::RVec3(req.position.x, req.position.y, req.position.z));

                ::JPH::CollideShapeSettings settings;
                ::JPH::AllHitCollisionCollector<::JPH::CollideShapeCollector> collector;
                ::JPH::BroadPhaseLayerFilter bpFilter;
                Core::LayerMaskObjectFilter objFilter(req.layerMask);
                Core::QueryBodyFilter bodyFilter(ignoreBodyId, !req.includeSensors);

                physics.getPhysicsSystem().GetNarrowPhaseQuery().CollideShape(
                    shape.GetPtr(), ::JPH::Vec3::sReplicate(1.0f), transform,
                    settings, ::JPH::RVec3::sZero(), collector, bpFilter, objFilter, bodyFilter);

                for (const auto& h : collector.mHits) {
                    const flecs::entity_t ent = physics.getBodyTable().get(h.mBodyID2);
                    if (ent != 0 && std::find(out.entities.begin(), out.entities.end(), ent) == out.entities.end()) {
                        out.entities.push_back(ent);
                    }
                }

                // Also test CharacterVirtual capsules against the overlap shape
                characterCapsules.each([&](flecs::entity charEnt, const CharacterCapsule& cap) {
                    if (!cap.character) return;
                    if (req.ignoreEntity != 0 && charEnt.id() == req.ignoreEntity) return;
                    if (!req.layerMask.contains(PhysicsLayer{cap.layer})) return;
                    ::JPH::AnyHitCollisionCollector<::JPH::CollideShapeCollector> charCol;
                    cap.character->GetTransformedShape().CollideShape(
                        shape.GetPtr(), ::JPH::Vec3::sReplicate(1.0f), transform,
                        settings, ::JPH::RVec3::sZero(), charCol);
                    if (charCol.HadHit() &&
                        std::find(out.entities.begin(), out.entities.end(), charEnt.id()) == out.entities.end()) {
                        out.entities.push_back(charEnt.id());
                    }
                });

                if (req.oneShot) {
                    e.remove<PhysicsOverlapQuery>();
                }
            });

        world.system("CleanupFrameEvents").kind(flecs::PostFrame).immediate().multi_threaded(false)
            .run([](flecs::iter& it) {
                while (it.next()) {
                    flecs::world w = it.world();
                    w.remove_all<CharacterHitInfo>(flecs::Wildcard);
                    w.remove_all<SensorEnter>(flecs::Wildcard);
                    w.remove_all<SensorExit>(flecs::Wildcard);
                }
            });
    }
};

} // namespace Lu::Module
