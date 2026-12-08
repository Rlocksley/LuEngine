#pragma once

#include "Global.hpp"
#include "flecs.h"
#include "AIBlackboard.hpp"

#include <cstdint>

namespace Lu {

// Built-in AI state tags (users may also define any custom tag structs for AIGraphBuilder).
namespace AIState {
struct Idle {};
struct Patrol {};
struct Investigate {};
struct Chase {};
struct Attack {};
struct Flee {};
} // namespace AIState

enum class AIStimulusKind : uint8_t {
    None    = 0,
    Vision  = 1,
    Hearing = 2,
};

namespace Component {

// Marks an entity (e.g. Player, enemy, decoy) as detectable by AI vision sensors.
struct AIPerceivable {
    uint32_t faction{0};                      // Faction index [0..31] matched against AIVisionSensor::factionMask
    glm::vec3 targetOffset{0.0f, 1.0f, 0.0f}; // Aim offset for line-of-sight raycasts
    float visibility{1.0f};                   // Stealth multiplier (0..1+) scaling effective sight range
};

// Vision cone sensor with optional Jolt narrow-phase line-of-sight occlusion.
// Entity forward is +Z rotated by Transform::rotation (matching CharacterCapsule & NavAgent).
struct AIVisionSensor {
    float range{18.0f};
    float fovDegrees{100.0f};
    glm::vec3 eyeOffset{0.0f, 1.5f, 0.0f};
    float loseSightTime{3.0f};                // Seconds to remember target after losing sight
    float gainRate{2.5f};                     // Awareness gain per second while visible
    float decayRate{0.5f};                    // Awareness decay per second while unseen
    uint32_t factionMask{0xFFFFFFFFu};        // Bitmask of detectable AIPerceivable::faction values
    bool losCheck{true};                      // Uses Jolt Physics narrow-phase raycast when initialized
};

// Omnidirectional hearing sensor reacting to one-frame AINoiseEvent pulses.
struct AIHearingSensor {
    float range{14.0f};
    float minLoudness{0.2f};
    float memoryTime{4.0f};
};

// One-frame noise pulse (automatically destroyed in PostFrame by AIModule).
struct AINoiseEvent {
    glm::vec3 origin{0.0f};
    float radius{12.0f};
    float loudness{1.0f};
    flecs::entity source{};
};

// Persistent Flecs relation tag: (AIPerceives, target) exists while target is sensed/remembered.
struct AIPerceives {};

// Persistent Flecs relation payload: (AIPerceptionInfo, target).
struct AIPerceptionInfo {
    AIStimulusKind lastStimulus{AIStimulusKind::None};
    glm::vec3 lastKnownPos{0.0f};
    float timeSinceSeen{0.0f};
    float awareness{0.0f}; // [0..1]
    bool currentlyVisible{false};
};

} // namespace Component

namespace AI {

// Helper to emit a one-frame sound stimulus detected by AIHearingSensor entities in AISense.
inline flecs::entity emitNoise(
    flecs::world world,
    const glm::vec3& origin,
    float radius = 12.0f,
    float loudness = 1.0f,
    flecs::entity source = flecs::entity{}) {
    return world.entity().set<Component::AINoiseEvent>({origin, radius, loudness, source});
}

} // namespace AI

} // namespace Lu
