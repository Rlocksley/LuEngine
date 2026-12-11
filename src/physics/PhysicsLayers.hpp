#pragma once

#include "Global.hpp"
#include <Jolt/Jolt.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/ObjectLayer.h>
#include <Jolt/Physics/Body/Body.h>
#include <Jolt/Physics/Body/BodyFilter.h>

#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Lu {

// Legacy default layer indices preserved for backward compatibility with existing examples.
// New games should define their own layers in a Flecs module via Component::PhysicsLayerRegistry.
namespace Layers {
    static constexpr ::JPH::ObjectLayer STATIC_ENVIRONMENT  = 0;
    static constexpr ::JPH::ObjectLayer DYNAMIC_ENVIRONMENT = 1;
    static constexpr ::JPH::ObjectLayer PLAYER_BODY         = 2;
    static constexpr ::JPH::ObjectLayer ENEMY_BODY          = 3;
    static constexpr ::JPH::ObjectLayer PLAYER_SPELL        = 4;
    static constexpr ::JPH::ObjectLayer ENEMY_SPELL         = 5;
    static constexpr ::JPH::ObjectLayer DESTRUCTIBLE        = 6;
    static constexpr ::JPH::ObjectLayer LOOT_PICKUP         = 7;
    static constexpr ::JPH::ObjectLayer NUM_OBJECT_LAYERS   = 8;
}

namespace BroadPhaseLayers {
    static constexpr ::JPH::BroadPhaseLayer NON_MOVING(0);
    static constexpr ::JPH::BroadPhaseLayer MOVING(1);
    static constexpr ::JPH::BroadPhaseLayer SENSOR(2);
    static constexpr ::JPH::uint NUM_BROAD_PHASE_LAYERS = 3;
}

enum class BroadPhaseKind : uint8_t {
    NonMoving = 0,
    Moving    = 1,
    Sensor    = 2,
};

// Lightweight handle representing a game-defined Jolt ObjectLayer.
// Implicitly convertible to/from JPH::ObjectLayer for seamless interop with legacy code.
struct PhysicsLayer {
    static constexpr ::JPH::ObjectLayer kInvalid = 0xFFFF;

    ::JPH::ObjectLayer id{kInvalid};

    constexpr PhysicsLayer() = default;
    constexpr PhysicsLayer(::JPH::ObjectLayer value) : id(value) {}

    constexpr operator ::JPH::ObjectLayer() const { return id; }
    constexpr bool isValid() const { return id != kInvalid; }
    constexpr uint64_t bit() const { return (id < 64) ? (1ull << id) : 0ull; }

    constexpr bool operator==(const PhysicsLayer& rhs) const = default;
};

// 64-bit collision / query filter mask built from PhysicsLayer handles.
struct PhysicsLayerMask {
    uint64_t bits{~0ull};

    static constexpr PhysicsLayerMask all()  { return {~0ull}; }
    static constexpr PhysicsLayerMask none() { return {0ull}; }

    template <typename... LayerT>
    static constexpr PhysicsLayerMask of(LayerT... layers) {
        uint64_t m = 0ull;
        ((m |= PhysicsLayer(layers).bit()), ...);
        return {m};
    }

    constexpr bool contains(PhysicsLayer layer) const {
        return layer.isValid() && ((bits & layer.bit()) != 0ull);
    }

    constexpr PhysicsLayerMask operator|(PhysicsLayerMask rhs) const { return {bits | rhs.bits}; }
    constexpr PhysicsLayerMask operator&(PhysicsLayerMask rhs) const { return {bits & rhs.bits}; }
    constexpr PhysicsLayerMask operator~() const { return {~bits}; }
    constexpr bool operator==(const PhysicsLayerMask& rhs) const = default;
};

namespace Component {

// World-scoped registry where game modules define custom hit layers and collision rules
// before PhysicsModule lazily initializes JPH::PhysicsSystem on the first PrePhysics tick.
struct PhysicsLayerRegistry {
    static constexpr uint32_t kMaxLayers = 64;

    PhysicsLayer define(std::string name, BroadPhaseKind broadPhase) {
        LU_ASSERT(!finalized_, "PhysicsLayerRegistry", "define",
            "Cannot define new physics layers after PhysicsSystem has been initialized.")
        LU_ASSERT(entries_.size() < kMaxLayers, "PhysicsLayerRegistry", "define",
            "Exceeded maximum number of physics layers (64).")

        const ::JPH::ObjectLayer id = static_cast<::JPH::ObjectLayer>(entries_.size());
        entries_.push_back({std::move(name), broadPhase});
        matrix_.push_back(0ull);
        objectVsBroadPhase_.push_back(0u);

        if (!defaultStatic_.isValid() && broadPhase == BroadPhaseKind::NonMoving)  defaultStatic_ = PhysicsLayer{id};
        if (!defaultDynamic_.isValid() && broadPhase == BroadPhaseKind::Moving)    defaultDynamic_ = PhysicsLayer{id};
        if (!defaultSensor_.isValid() && broadPhase == BroadPhaseKind::Sensor)     defaultSensor_ = PhysicsLayer{id};

        return PhysicsLayer{id};
    }

    void allow(PhysicsLayer a, PhysicsLayer b) {
        LU_ASSERT(!finalized_, "PhysicsLayerRegistry", "allow",
            "Cannot modify collision matrix after PhysicsSystem has been initialized.")
        if (!a.isValid() || !b.isValid()) return;
        if (a.id >= matrix_.size() || b.id >= matrix_.size()) return;
        matrix_[a.id] |= (1ull << b.id);
        matrix_[b.id] |= (1ull << a.id);
    }

    void disallow(PhysicsLayer a, PhysicsLayer b) {
        LU_ASSERT(!finalized_, "PhysicsLayerRegistry", "disallow",
            "Cannot modify collision matrix after PhysicsSystem has been initialized.")
        if (!a.isValid() || !b.isValid()) return;
        if (a.id >= matrix_.size() || b.id >= matrix_.size()) return;
        matrix_[a.id] &= ~(1ull << b.id);
        matrix_[b.id] &= ~(1ull << a.id);
    }

    void setDefaultStaticLayer(PhysicsLayer l)  { defaultStatic_ = l; }
    void setDefaultDynamicLayer(PhysicsLayer l) { defaultDynamic_ = l; }
    void setDefaultSensorLayer(PhysicsLayer l)  { defaultSensor_ = l; }

    PhysicsLayer defaultStaticLayer() const  { return defaultStatic_.isValid()  ? defaultStatic_  : fallbackLayer(); }
    PhysicsLayer defaultDynamicLayer() const { return defaultDynamic_.isValid() ? defaultDynamic_ : fallbackLayer(); }
    PhysicsLayer defaultSensorLayer() const  { return defaultSensor_.isValid()  ? defaultSensor_  : defaultDynamicLayer(); }

    PhysicsLayer find(std::string_view name) const {
        for (size_t i = 0; i < entries_.size(); ++i) {
            if (entries_[i].name == name) return PhysicsLayer{static_cast<::JPH::ObjectLayer>(i)};
        }
        return PhysicsLayer{};
    }

    bool empty() const { return entries_.empty(); }
    bool isFinalized() const { return finalized_; }
    uint32_t layerCount() const { return static_cast<uint32_t>(entries_.size()); }

    // Registers the legacy 8-layer preset (Lu::Layers::STATIC_ENVIRONMENT .. LOOT_PICKUP)
    // so existing examples continue working identically without changes.
    void registerLegacyDefaultLayers() {
        if (!entries_.empty() || finalized_) return;
        using namespace Lu::Layers;
        const auto sEnv   = define("STATIC_ENVIRONMENT",  BroadPhaseKind::NonMoving);
        const auto dEnv   = define("DYNAMIC_ENVIRONMENT", BroadPhaseKind::Moving);
        const auto pBody  = define("PLAYER_BODY",         BroadPhaseKind::Moving);
        const auto eBody  = define("ENEMY_BODY",          BroadPhaseKind::Moving);
        const auto pSpell = define("PLAYER_SPELL",        BroadPhaseKind::Moving);
        const auto eSpell = define("ENEMY_SPELL",         BroadPhaseKind::Moving);
        const auto destr  = define("DESTRUCTIBLE",        BroadPhaseKind::Moving);
        const auto loot   = define("LOOT_PICKUP",         BroadPhaseKind::Sensor);

        allow(sEnv, dEnv);
        allow(sEnv, pBody);
        allow(sEnv, eBody);
        allow(sEnv, pSpell);
        allow(sEnv, eSpell);
        allow(sEnv, destr);

        allow(dEnv, dEnv);
        allow(dEnv, pBody);
        allow(dEnv, eBody);
        allow(dEnv, pSpell);
        allow(dEnv, eSpell);
        allow(dEnv, destr);

        allow(pBody, eBody);
        allow(pBody, eSpell);
        allow(pBody, destr);
        allow(pBody, loot);

        allow(eBody, pSpell);
        allow(eBody, destr);

        allow(pSpell, destr);
        allow(eSpell, destr);

        defaultStatic_  = sEnv;
        defaultDynamic_ = destr;
        defaultSensor_  = loot;
    }

    // Freezes the registry and derives ObjectVsBroadPhase masks automatically.
    void finalize() {
        if (finalized_) return;
        if (entries_.empty()) {
            registerLegacyDefaultLayers();
        }
        const size_t n = entries_.size();
        objectVsBroadPhase_.assign(n, 0u);
        for (size_t a = 0; a < n; ++a) {
            uint8_t bpMask = 0u;
            const uint64_t row = matrix_[a];
            for (size_t b = 0; b < n; ++b) {
                if ((row >> b) & 1ull) {
                    bpMask |= static_cast<uint8_t>(1u << static_cast<uint8_t>(entries_[b].broadPhase));
                }
            }
            objectVsBroadPhase_[a] = bpMask;
        }
        finalized_ = true;
    }

    bool shouldCollide(::JPH::ObjectLayer a, ::JPH::ObjectLayer b) const {
        if (a >= matrix_.size() || b >= matrix_.size()) return false;
        return ((matrix_[a] >> b) & 1ull) != 0ull;
    }

    bool shouldCollideBroadPhase(::JPH::ObjectLayer a, ::JPH::BroadPhaseLayer bp) const {
        if (a >= objectVsBroadPhase_.size()) return false;
        const auto bpIdx = static_cast<::JPH::BroadPhaseLayer::Type>(bp);
        if (bpIdx >= BroadPhaseLayers::NUM_BROAD_PHASE_LAYERS) return false;
        return ((objectVsBroadPhase_[a] >> bpIdx) & 1u) != 0u;
    }

    ::JPH::BroadPhaseLayer getBroadPhaseLayer(::JPH::ObjectLayer a) const {
        if (a >= entries_.size()) return BroadPhaseLayers::MOVING;
        return ::JPH::BroadPhaseLayer(static_cast<::JPH::BroadPhaseLayer::Type>(entries_[a].broadPhase));
    }

    const char* getLayerName(::JPH::ObjectLayer a) const {
        if (a >= entries_.size()) return "INVALID";
        return entries_[a].name.c_str();
    }

private:
    struct Entry {
        std::string name;
        BroadPhaseKind broadPhase{BroadPhaseKind::Moving};
    };

    PhysicsLayer fallbackLayer() const {
        return entries_.empty() ? PhysicsLayer{0} : PhysicsLayer{0};
    }

    std::vector<Entry> entries_;
    std::vector<uint64_t> matrix_;
    std::vector<uint8_t> objectVsBroadPhase_;
    PhysicsLayer defaultStatic_{};
    PhysicsLayer defaultDynamic_{};
    PhysicsLayer defaultSensor_{};
    bool finalized_{false};
};

} // namespace Component

namespace Core {

class DynamicBPLayerInterface final : public ::JPH::BroadPhaseLayerInterface {
public:
    explicit DynamicBPLayerInterface(const Component::PhysicsLayerRegistry& reg) : registry(reg) {}

    ::JPH::uint GetNumBroadPhaseLayers() const override {
        return BroadPhaseLayers::NUM_BROAD_PHASE_LAYERS;
    }

    ::JPH::BroadPhaseLayer GetBroadPhaseLayer(::JPH::ObjectLayer inLayer) const override {
        return registry.getBroadPhaseLayer(inLayer);
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(::JPH::BroadPhaseLayer inLayer) const override {
        switch (static_cast<::JPH::BroadPhaseLayer::Type>(inLayer)) {
        case static_cast<::JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::NON_MOVING): return "NON_MOVING";
        case static_cast<::JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::MOVING):     return "MOVING";
        case static_cast<::JPH::BroadPhaseLayer::Type>(BroadPhaseLayers::SENSOR):     return "SENSOR";
        default: JPH_ASSERT(false); return "INVALID";
        }
    }
#endif

private:
    const Component::PhysicsLayerRegistry& registry;
};

class DynamicObjectVsBPLayerFilter final : public ::JPH::ObjectVsBroadPhaseLayerFilter {
public:
    explicit DynamicObjectVsBPLayerFilter(const Component::PhysicsLayerRegistry& reg) : registry(reg) {}

    bool ShouldCollide(::JPH::ObjectLayer inLayer1, ::JPH::BroadPhaseLayer inLayer2) const override {
        return registry.shouldCollideBroadPhase(inLayer1, inLayer2);
    }

private:
    const Component::PhysicsLayerRegistry& registry;
};

class DynamicObjectLayerPairFilter final : public ::JPH::ObjectLayerPairFilter {
public:
    explicit DynamicObjectLayerPairFilter(const Component::PhysicsLayerRegistry& reg) : registry(reg) {}

    bool ShouldCollide(::JPH::ObjectLayer a, ::JPH::ObjectLayer b) const override {
        return registry.shouldCollide(a, b);
    }

private:
    const Component::PhysicsLayerRegistry& registry;
};

// Reusable query filters for raycasts, shape casts, and point queries.
class LayerMaskObjectFilter final : public ::JPH::ObjectLayerFilter {
public:
    explicit LayerMaskObjectFilter(PhysicsLayerMask mask) : mask_(mask) {}
    bool ShouldCollide(::JPH::ObjectLayer inLayer) const override {
        return mask_.contains(PhysicsLayer{inLayer});
    }
private:
    PhysicsLayerMask mask_;
};

class QueryBodyFilter final : public ::JPH::BodyFilter {
public:
    QueryBodyFilter(::JPH::BodyID ignoreBody, bool ignoreSensors)
        : ignoreBody_(ignoreBody), ignoreSensors_(ignoreSensors) {}

    bool ShouldCollide(const ::JPH::BodyID& inBodyID) const override {
        return ignoreBody_.IsInvalid() || inBodyID != ignoreBody_;
    }

    bool ShouldCollideLocked(const ::JPH::Body& inBody) const override {
        if (ignoreSensors_ && inBody.IsSensor()) return false;
        return ignoreBody_.IsInvalid() || inBody.GetID() != ignoreBody_;
    }

private:
    ::JPH::BodyID ignoreBody_;
    bool ignoreSensors_{false};
};

} // namespace Core
} // namespace Lu
