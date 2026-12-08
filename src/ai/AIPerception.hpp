#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "AIBlackboard.hpp"
#include "AIComponents.hpp"
#include "Physics.hpp"
#include "component/Transform.hpp"

#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/NarrowPhaseQuery.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu::AI::Detail {

struct StandardBlackboardKeys {
    Core::AIKeyId target{Core::kInvalidAIKey};
    Core::AIKeyId lastKnownTargetPos{Core::kInvalidAIKey};
    Core::AIKeyId timeSinceTargetSeen{Core::kInvalidAIKey};
    Core::AIKeyId alertLevel{Core::kInvalidAIKey};
    Core::AIKeyId hasVisualTarget{Core::kInvalidAIKey};
    Core::AIKeyId heardNoisePos{Core::kInvalidAIKey};
    Core::AIKeyId hasHeardNoise{Core::kInvalidAIKey};

    static const StandardBlackboardKeys& get() {
        static const StandardBlackboardKeys keys{
            Core::internAIKey("target"),
            Core::internAIKey("lastKnownTargetPos"),
            Core::internAIKey("timeSinceTargetSeen"),
            Core::internAIKey("alertLevel"),
            Core::internAIKey("hasVisualTarget"),
            Core::internAIKey("heardNoisePos"),
            Core::internAIKey("hasHeardNoise"),
        };
        return keys;
    }
};

inline glm::vec3 resolveWorldPos(flecs::entity e) {
    if (const auto* wt = e.try_get<Component::WorldTransform>()) return wt->position;
    if (const auto* tf = e.try_get<Component::Transform>())      return tf->position;
    return glm::vec3(0.0f);
}

inline glm::quat resolveWorldRot(flecs::entity e) {
    if (const auto* wt = e.try_get<Component::WorldTransform>()) return wt->rotation;
    if (const auto* tf = e.try_get<Component::Transform>())      return tf->rotation;
    return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
}

// Checks line-of-sight using Jolt Physics narrow-phase raycast when initialized.
// Returns true if unobstructed (or if ray hits the target itself, or physics is inactive).
inline bool hasLineOfSight(
    const glm::vec3& from,
    const glm::vec3& to,
    flecs::entity_t selfId,
    flecs::entity_t targetId) {
    auto& phys = Core::GetPhysics();
    if (!phys.isInitialized()) return true;

    const glm::vec3 delta = to - from;
    const float dist = glm::length(delta);
    if (dist < 1e-3f) return true;

    // Offset slightly from eye to avoid hitting the sensor's own collider
    const glm::vec3 dir = delta / dist;
    const float startBias = std::min(0.25f, dist * 0.25f);
    const glm::vec3 rayOrigin = from + dir * startBias;
    const glm::vec3 rayVec = dir * (dist - startBias);

    const ::JPH::RRayCast ray(
        ::JPH::RVec3(rayOrigin.x, rayOrigin.y, rayOrigin.z),
        Core::toJoltVec3(rayVec));
    ::JPH::RayCastResult hit;
    if (!phys.getPhysicsSystem().GetNarrowPhaseQuery().CastRay(ray, hit)) {
        return true; // nothing blocked the ray
    }

    const flecs::entity_t hitEntity = phys.getBodyMap().get(hit.mBodyID);
    if (hitEntity == selfId || hitEntity == targetId) {
        return true;
    }
    return false;
}

inline void installPerceptionSystems(flecs::world& world, flecs::entity aiSense) {
    using namespace Component;

    world.component<AIPerceivable>();
    world.component<AIVisionSensor>();
    world.component<AIHearingSensor>();
    world.component<AINoiseEvent>();
    world.component<AIPerceives>();
    world.component<AIPerceptionInfo>();

    // Ensure keys are interned once up front
    (void)StandardBlackboardKeys::get();

    // ---- AISense: Evaluate Vision & Hearing sensors, update (AIPerceives, target) & AIBlackboard ----
    world.system("AIPerceptionUpdate")
        .kind(aiSense)
        .immediate()
        .run([](flecs::iter& it) {
            while (it.next()) {} // drain dummy iter
            const float dt = std::min(std::max(it.delta_time(), 0.0f), 0.1f);
            flecs::world w = it.world();

            // 1. Snapshot all perceivable targets
            struct TargetSnap {
                flecs::entity entity;
                glm::vec3 pos;
                glm::vec3 aimPos;
                uint32_t faction;
                float visibility;
            };
            std::vector<TargetSnap> targets;
            w.each<const AIPerceivable>([&](flecs::entity te, const AIPerceivable& p) {
                if (!te.is_alive()) return;
                const glm::vec3 pos = resolveWorldPos(te);
                targets.push_back({te, pos, pos + p.targetOffset, p.faction, std::max(p.visibility, 0.0f)});
            });

            // 2. Snapshot all one-frame noise events (and queue them for post-sense cleanup)
            struct NoiseSnap {
                glm::vec3 origin;
                float radius;
                float loudness;
                flecs::entity source;
            };
            std::vector<NoiseSnap> noises;
            std::vector<flecs::entity> consumedNoises;
            w.each<const AINoiseEvent>([&](flecs::entity ne, const AINoiseEvent& n) {
                noises.push_back({n.origin, n.radius, n.loudness, n.source});
                consumedNoises.push_back(ne);
            });

            // 3. Collect all entities that have at least one sensor
            std::vector<flecs::entity> sensors;
            w.each<const AIVisionSensor>([&](flecs::entity e, const AIVisionSensor&) {
                if (e.is_alive() && e.has<Lu::Component::Transform>()) sensors.push_back(e);
            });
            w.each<const AIHearingSensor>([&](flecs::entity e, const AIHearingSensor&) {
                if (e.is_alive() && e.has<Lu::Component::Transform>() && !e.has<AIVisionSensor>()) {
                    sensors.push_back(e);
                }
            });

            const auto& keys = StandardBlackboardKeys::get();

            for (flecs::entity e : sensors) {
                if (!e.is_alive()) continue;

                const auto* vision  = e.try_get<AIVisionSensor>();
                const auto* hearing = e.try_get<AIHearingSensor>();
                const glm::vec3 selfPos = resolveWorldPos(e);
                const glm::quat selfRot = resolveWorldRot(e);
                glm::vec3 forward = selfRot * glm::vec3(0.0f, 0.0f, 1.0f);
                forward.y = 0.0f;
                const float fLen = glm::length(forward);
                forward = fLen > 1e-4f ? (forward / fLen) : glm::vec3(0.0f, 0.0f, 1.0f);

                // Collect currently perceived targets so we can update or decay/forget them
                std::vector<flecs::entity> knownTargets;
                e.each<AIPerceives>([&](flecs::entity t) {
                    knownTargets.push_back(t);
                });

                struct CandidateUpdate {
                    flecs::entity target;
                    AIPerceptionInfo info;
                    bool keep{true};
                };
                std::vector<CandidateUpdate> updates;

                auto findOrAddUpdate = [&](flecs::entity t) -> CandidateUpdate& {
                    for (auto& u : updates) {
                        if (u.target == t) return u;
                    }
                    AIPerceptionInfo prev{};
                    if (const auto* existing = e.try_get<AIPerceptionInfo>(t)) {
                        prev = *existing;
                    }
                    prev.currentlyVisible = false;
                    updates.push_back({t, prev, true});
                    return updates.back();
                };

                // Seed updates with all already-known targets (for decay/forgetting)
                for (flecs::entity kt : knownTargets) {
                    if (!kt.is_alive()) {
                        updates.push_back({kt, AIPerceptionInfo{}, false});
                    } else {
                        findOrAddUpdate(kt);
                    }
                }

                // ---- Vision evaluation ----
                if (vision) {
                    const float cosHalfFov = std::cos(glm::radians(std::clamp(vision->fovDegrees, 1.0f, 360.0f) * 0.5f));
                    const glm::vec3 eyePos = selfPos + vision->eyeOffset;

                    for (const auto& t : targets) {
                        if (t.entity == e) continue;
                        if (t.faction < 32 && ((vision->factionMask & (1u << t.faction)) == 0u)) continue;

                        const float effRange = vision->range * t.visibility;
                        const glm::vec3 toTarget = t.aimPos - eyePos;
                        const float dist = glm::length(toTarget);
                        if (dist > effRange) continue;

                        glm::vec3 flatDir(toTarget.x, 0.0f, toTarget.z);
                        const float flatLen = glm::length(flatDir);
                        if (flatLen > 1e-4f) {
                            flatDir /= flatLen;
                            if (glm::dot(forward, flatDir) < cosHalfFov) continue;
                        }

                        if (vision->losCheck && !hasLineOfSight(eyePos, t.aimPos, e.id(), t.entity.id())) {
                            continue;
                        }

                        auto& u = findOrAddUpdate(t.entity);
                        u.info.currentlyVisible = true;
                        u.info.lastStimulus = AIStimulusKind::Vision;
                        u.info.lastKnownPos = t.pos;
                        u.info.timeSinceSeen = 0.0f;
                        u.info.awareness = std::clamp(u.info.awareness + vision->gainRate * dt, 0.0f, 1.0f);
                        if (u.info.awareness < 0.25f) u.info.awareness = 0.25f;
                    }
                }

                // ---- Hearing evaluation ----
                bool heardAnyNoise = false;
                glm::vec3 loudestNoisePos(0.0f);
                float bestLoudness = -1.0f;

                if (hearing) {
                    for (const auto& n : noises) {
                        if (n.source == e) continue;
                        if (n.loudness < hearing->minLoudness) continue;
                        const float maxDist = std::min(hearing->range, n.radius);
                        const float dist = glm::length(n.origin - selfPos);
                        if (dist > maxDist) continue;

                        if (n.loudness > bestLoudness) {
                            bestLoudness = n.loudness;
                            loudestNoisePos = n.origin;
                            heardAnyNoise = true;
                        }

                        if (n.source && n.source.is_alive()) {
                            auto& u = findOrAddUpdate(n.source);
                            if (!u.info.currentlyVisible) {
                                u.info.lastStimulus = AIStimulusKind::Hearing;
                                u.info.lastKnownPos = n.origin;
                                u.info.timeSinceSeen = 0.0f;
                                u.info.awareness = std::max(u.info.awareness, std::clamp(n.loudness * 0.65f, 0.25f, 0.9f));
                            }
                        }
                    }
                }

                // ---- Decay unseen targets & apply relation changes ----
                const float maxMemory = std::max(
                    vision ? vision->loseSightTime : 0.0f,
                    hearing ? hearing->memoryTime : 0.0f);
                const float decay = vision ? vision->decayRate : 0.25f;

                flecs::entity bestTarget{};
                AIPerceptionInfo bestInfo{};
                float bestScore = -1.0f;

                for (auto& u : updates) {
                    if (!u.keep || !u.target.is_alive()) {
                        if (u.target) {
                            e.remove<AIPerceives>(u.target);
                            e.remove<AIPerceptionInfo>(u.target);
                        }
                        continue;
                    }

                    if (!u.info.currentlyVisible) {
                        u.info.timeSinceSeen += dt;
                        u.info.awareness = std::max(0.0f, u.info.awareness - decay * dt);
                        if (u.info.timeSinceSeen > maxMemory) {
                            e.remove<AIPerceives>(u.target);
                            e.remove<AIPerceptionInfo>(u.target);
                            continue;
                        }
                    }

                    e.set<AIPerceptionInfo>(u.target, u.info);
                    if (!e.has<AIPerceives>(u.target)) {
                        e.add<AIPerceives>(u.target);
                    }

                    const float score = u.info.awareness + (u.info.currentlyVisible ? 1.0f : 0.0f);
                    if (score > bestScore) {
                        bestScore = score;
                        bestTarget = u.target;
                        bestInfo = u.info;
                    }
                }

                // ---- Sync primary perception facts into AIBlackboard ----
                if (auto* bb = e.try_get_mut<AIBlackboard>()) {
                    if (bestTarget) {
                        bb->setEntity(keys.target, bestTarget);
                        bb->setVec3(keys.lastKnownTargetPos, bestInfo.lastKnownPos);
                        bb->setFloat(keys.timeSinceTargetSeen, bestInfo.timeSinceSeen);
                        bb->setFloat(keys.alertLevel, bestInfo.awareness);
                        bb->setBool(keys.hasVisualTarget, bestInfo.currentlyVisible);
                    } else {
                        bb->setEntity(keys.target, flecs::entity_t{0});
                        bb->setFloat(keys.alertLevel, 0.0f);
                        bb->setBool(keys.hasVisualTarget, false);
                    }

                    if (heardAnyNoise) {
                        bb->setVec3(keys.heardNoisePos, loudestNoisePos);
                        bb->setBool(keys.hasHeardNoise, true);
                    } else {
                        bb->setBool(keys.hasHeardNoise, false);
                    }
                }
            }

            // Clean up all one-frame AINoiseEvent pulses now that every sensor has processed them.
            for (flecs::entity ne : consumedNoises) {
                if (ne.is_alive()) ne.destruct();
            }
        });
}

} // namespace Lu::AI::Detail
