#pragma once

#include "Global.hpp"
#include "flecs.h"

#include <array>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Lu::Core {

using AIKeyId = uint16_t;
inline constexpr AIKeyId kInvalidAIKey = UINT16_MAX;

// Interns string blackboard keys into compact 16-bit IDs (cache them once at startup
// like AnimationStateMachine::findParam for zero-overhead hot-path lookups).
class AIKeyRegistry {
public:
    AIKeyId intern(std::string_view name) {
        if (name.empty()) return kInvalidAIKey;
        std::lock_guard<std::mutex> lock(mutex_);
        const std::string key(name);
        auto it = nameToId_.find(key);
        if (it != nameToId_.end()) return it->second;
        const AIKeyId id = static_cast<AIKeyId>(idToName_.size());
        idToName_.push_back(key);
        nameToId_.emplace(idToName_.back(), id);
        return id;
    }

    AIKeyId find(std::string_view name) const {
        if (name.empty()) return kInvalidAIKey;
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = nameToId_.find(std::string(name));
        return it != nameToId_.end() ? it->second : kInvalidAIKey;
    }

    std::string nameOf(AIKeyId id) const {
        std::lock_guard<std::mutex> lock(mutex_);
        if (id >= idToName_.size()) return {};
        return idToName_[id];
    }

private:
    mutable std::mutex mutex_;
    std::unordered_map<std::string, AIKeyId> nameToId_;
    std::vector<std::string> idToName_;
};

inline AIKeyRegistry& GetAIKeyRegistry() {
    static AIKeyRegistry reg;
    return reg;
}

inline AIKeyId internAIKey(std::string_view name) {
    return GetAIKeyRegistry().intern(name);
}

} // namespace Lu::Core

namespace Lu::Component {

enum class AIValueType : uint8_t {
    Empty = 0,
    Float,
    Bool,
    Int,
    Vec3,
    Entity,
};

// Fixed-capacity, zero-heap-allocation per-entity AI memory store.
// Trivially copyable for fast Flecs archetype moves.
struct AIBlackboard {
    static constexpr size_t kMaxEntries = 32;

    struct Entry {
        Core::AIKeyId key{Core::kInvalidAIKey};
        AIValueType type{AIValueType::Empty};
        union {
            float fVal;
            bool bVal;
            int32_t iVal;
            float vVal[3];
            flecs::entity_t eVal;
        } data{};
    };

    std::array<Entry, kMaxEntries> entries{};
    uint8_t count{0};

    // ---- Key lookup helpers ------------------------------------------------
    int findSlot(Core::AIKeyId key) const noexcept {
        if (key == Core::kInvalidAIKey) return -1;
        for (uint8_t i = 0; i < count; ++i) {
            if (entries[i].key == key) return static_cast<int>(i);
        }
        return -1;
    }

    bool has(Core::AIKeyId key) const noexcept { return findSlot(key) >= 0; }
    bool has(std::string_view name) const { return has(Core::GetAIKeyRegistry().find(name)); }

    AIValueType typeOf(Core::AIKeyId key) const noexcept {
        const int idx = findSlot(key);
        return idx >= 0 ? entries[static_cast<size_t>(idx)].type : AIValueType::Empty;
    }

    bool erase(Core::AIKeyId key) noexcept {
        const int idx = findSlot(key);
        if (idx < 0) return false;
        const uint8_t last = static_cast<uint8_t>(count - 1);
        if (static_cast<uint8_t>(idx) != last) {
            entries[static_cast<size_t>(idx)] = entries[last];
        }
        entries[last] = Entry{};
        --count;
        return true;
    }
    bool erase(std::string_view name) { return erase(Core::GetAIKeyRegistry().find(name)); }

    void clear() noexcept {
        for (uint8_t i = 0; i < count; ++i) entries[i] = Entry{};
        count = 0;
    }

    size_t size() const noexcept { return count; }

    // ---- Setters (by AIKeyId or string_view) -------------------------------
    bool setFloat(Core::AIKeyId key, float v) noexcept {
        Entry* e = acquireSlot(key);
        if (!e) return false;
        e->type = AIValueType::Float;
        e->data.fVal = v;
        return true;
    }
    bool setFloat(std::string_view name, float v) { return setFloat(Core::internAIKey(name), v); }

    bool setBool(Core::AIKeyId key, bool v) noexcept {
        Entry* e = acquireSlot(key);
        if (!e) return false;
        e->type = AIValueType::Bool;
        e->data.bVal = v;
        return true;
    }
    bool setBool(std::string_view name, bool v) { return setBool(Core::internAIKey(name), v); }

    bool setInt(Core::AIKeyId key, int32_t v) noexcept {
        Entry* e = acquireSlot(key);
        if (!e) return false;
        e->type = AIValueType::Int;
        e->data.iVal = v;
        return true;
    }
    bool setInt(std::string_view name, int32_t v) { return setInt(Core::internAIKey(name), v); }

    bool setVec3(Core::AIKeyId key, const glm::vec3& v) noexcept {
        Entry* e = acquireSlot(key);
        if (!e) return false;
        e->type = AIValueType::Vec3;
        e->data.vVal[0] = v.x;
        e->data.vVal[1] = v.y;
        e->data.vVal[2] = v.z;
        return true;
    }
    bool setVec3(std::string_view name, const glm::vec3& v) { return setVec3(Core::internAIKey(name), v); }

    bool setEntity(Core::AIKeyId key, flecs::entity_t entityId) noexcept {
        Entry* e = acquireSlot(key);
        if (!e) return false;
        e->type = AIValueType::Entity;
        e->data.eVal = entityId;
        return true;
    }
    bool setEntity(Core::AIKeyId key, flecs::entity entity) noexcept { return setEntity(key, entity.id()); }
    bool setEntity(std::string_view name, flecs::entity_t entityId) { return setEntity(Core::internAIKey(name), entityId); }
    bool setEntity(std::string_view name, flecs::entity entity) { return setEntity(Core::internAIKey(name), entity.id()); }

    // ---- Getters (by AIKeyId or string_view) -------------------------------
    float getFloat(Core::AIKeyId key, float fallback = 0.0f) const noexcept {
        const int idx = findSlot(key);
        if (idx < 0 || entries[static_cast<size_t>(idx)].type != AIValueType::Float) return fallback;
        return entries[static_cast<size_t>(idx)].data.fVal;
    }
    float getFloat(std::string_view name, float fallback = 0.0f) const {
        return getFloat(Core::GetAIKeyRegistry().find(name), fallback);
    }

    bool getBool(Core::AIKeyId key, bool fallback = false) const noexcept {
        const int idx = findSlot(key);
        if (idx < 0 || entries[static_cast<size_t>(idx)].type != AIValueType::Bool) return fallback;
        return entries[static_cast<size_t>(idx)].data.bVal;
    }
    bool getBool(std::string_view name, bool fallback = false) const {
        return getBool(Core::GetAIKeyRegistry().find(name), fallback);
    }

    int32_t getInt(Core::AIKeyId key, int32_t fallback = 0) const noexcept {
        const int idx = findSlot(key);
        if (idx < 0 || entries[static_cast<size_t>(idx)].type != AIValueType::Int) return fallback;
        return entries[static_cast<size_t>(idx)].data.iVal;
    }
    int32_t getInt(std::string_view name, int32_t fallback = 0) const {
        return getInt(Core::GetAIKeyRegistry().find(name), fallback);
    }

    glm::vec3 getVec3(Core::AIKeyId key, const glm::vec3& fallback = glm::vec3(0.0f)) const noexcept {
        const int idx = findSlot(key);
        if (idx < 0 || entries[static_cast<size_t>(idx)].type != AIValueType::Vec3) return fallback;
        const auto& v = entries[static_cast<size_t>(idx)].data.vVal;
        return glm::vec3(v[0], v[1], v[2]);
    }
    glm::vec3 getVec3(std::string_view name, const glm::vec3& fallback = glm::vec3(0.0f)) const {
        return getVec3(Core::GetAIKeyRegistry().find(name), fallback);
    }

    flecs::entity_t getEntityId(Core::AIKeyId key) const noexcept {
        const int idx = findSlot(key);
        if (idx < 0 || entries[static_cast<size_t>(idx)].type != AIValueType::Entity) return 0;
        return entries[static_cast<size_t>(idx)].data.eVal;
    }
    flecs::entity getEntity(const flecs::world& world, Core::AIKeyId key) const {
        const flecs::entity_t id = getEntityId(key);
        if (id == 0) return flecs::entity{};
        flecs::entity e(world, id);
        return e.is_alive() ? e : flecs::entity{};
    }
    flecs::entity getEntity(const flecs::world& world, std::string_view name) const {
        return getEntity(world, Core::GetAIKeyRegistry().find(name));
    }

private:
    Entry* acquireSlot(Core::AIKeyId key) noexcept {
        if (key == Core::kInvalidAIKey) return nullptr;
        const int idx = findSlot(key);
        if (idx >= 0) return &entries[static_cast<size_t>(idx)];
        if (count >= kMaxEntries) return nullptr;
        Entry& slot = entries[count++];
        slot.key = key;
        return &slot;
    }
};

} // namespace Lu::Component
