#pragma once

#include "FloraTypes.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
namespace Flora {

    // =========================================================================
    // Phase 7.1: World-Space Persistent Bend / Trample Map & Interactors
    // =========================================================================

    // Attach to any moving entity (player, camera, creature, rolling orb) to stamp trails into PersistentBendMap
    struct FloraInteractor {
        float radius{1.45f};
        float strength{1.15f};
        glm::vec2 velocityXZ{0.0f};
        bool active{true};
    };

    // Sub-Phase 7.3: Transient radial shockwave / blast impulse coupled into grass, trees & hero skeletons
    struct FloraImpulseEvent {
        glm::vec3 origin{0.0f};
        float maxRadius{26.0f};
        float peakForce{1.45f};
        float waveSpeed{16.0f};
        float ringWidth{3.2f};
        float age{0.0f};
        bool active{false};

        float currentRadius() const { return age * waveSpeed; }

        float currentForce() const {
            if (!active) return 0.0f;
            const float r = currentRadius();
            if (r >= maxRadius) return 0.0f;
            const float fade = 1.0f - Math::smoothstep(maxRadius * 0.45f, maxRadius, r);
            return peakForce * fade;
        }

        void trigger(const glm::vec3& pos, float radius = 26.0f, float force = 1.45f, float speed = 16.0f) {
            origin = pos;
            maxRadius = radius;
            peakForce = force;
            waveSpeed = speed;
            age = 0.0f;
            active = true;
        }

        void update(float dt) {
            if (!active) return;
            age += std::max(dt, 0.0f);
            if (currentRadius() >= maxRadius) {
                active = false;
            }
        }

        // Evaluates outward XZ impulse vector at worldXZ (matches flora_trample_map.glsl)
        glm::vec2 evaluateAt(const glm::vec2& worldXZ) const {
            const float f = currentForce();
            if (f <= 0.001f) return glm::vec2(0.0f);
            const glm::vec2 delta = worldXZ - glm::vec2(origin.x, origin.z);
            const float dist = glm::length(delta);
            const glm::vec2 dir = (dist > 1e-4f) ? (delta / dist) : glm::vec2(1.0f, 0.0f);
            const float r = currentRadius();
            const float rw = std::max(ringWidth, 1.0f);
            const float rd = dist - r;
            const float ringEnv = std::exp(-(rd * rd) / (rw * rw));
            const float wakeEnv = (dist < r) ? (0.28f * std::exp(-std::max(0.0f, r - dist) / (rw * 2.5f))) : 0.0f;
            return dir * (f * std::clamp(ringEnv + wakeEnv, 0.0f, 1.4f));
        }

        // Packs active shockwave into MultiMeshParams slots [5] & [6].w for 1:1 GPU lockstep
        void packIntoParams(glm::vec4 params[8]) const {
            const float f = currentForce();
            if (f > 0.001f) {
                params[5] = glm::vec4(origin.x, origin.z, currentRadius(), ringWidth);
                params[6].w = f;
            } else {
                params[6].w = 0.0f;
            }
        }
    };

    // Viscoelastic spring-back decay curve (matches flora_trample_map.glsl::viscoelasticDecayBend)
    inline glm::vec2 viscoelasticDecay(const glm::vec2& bendXZ, float dt, float recoveryTime = 4.0f) {
        const float mag = glm::length(bendXZ);
        if (mag < 1e-4f) return glm::vec2(0.0f);
        const float safeRec = std::max(recoveryTime, 0.5f);
        const float rate = (1.65f + 1.85f * std::clamp(mag, 0.0f, 1.0f)) / safeRec;
        const float factor = std::exp(-rate * std::max(dt, 0.0f));
        const glm::vec2 next = bendXZ * factor;
        return (glm::length(next) < 0.002f) ? glm::vec2(0.0f) : next;
    }

    // Camera-centered scrolling 2D world-space Persistent Bend / Trample Map (RG16F layout)
    // Default: 64m x 64m coverage around the player/camera with viscoelastic recovery (2.5 - 6.0 s).
    class PersistentBendMap {
    public:
        PersistentBendMap(uint32_t resolution = 256u, float worldSize = 64.0f, float recoverySec = 4.0f)
            : m_res(std::max(resolution, 16u)),
              m_worldSize(std::max(worldSize, 4.0f)),
              m_recoveryTime(std::clamp(recoverySec, 0.5f, 20.0f)),
              m_cells(static_cast<size_t>(m_res) * m_res, glm::vec2(0.0f)) {}

        uint32_t resolution() const { return m_res; }
        float worldSize() const { return m_worldSize; }
        float recoveryTime() const { return m_recoveryTime; }
        void setRecoveryTime(float sec) { m_recoveryTime = std::clamp(sec, 0.5f, 20.0f); }
        glm::vec2 originXZ() const { return m_originXZ; }

        void clear() {
            std::fill(m_cells.begin(), m_cells.end(), glm::vec2(0.0f));
        }

        // Scrolls the map window to stay centered on `focusXZ`, preserving existing trails in overlap!
        void recenter(const glm::vec2& focusXZ) {
            const float cellSize = m_worldSize / static_cast<float>(m_res);
            const glm::vec2 delta = focusXZ - m_originXZ;
            const int shiftX = static_cast<int>(std::trunc(delta.x / cellSize));
            const int shiftZ = static_cast<int>(std::trunc(delta.y / cellSize));
            if (shiftX == 0 && shiftZ == 0) return;

            std::vector<glm::vec2> next(m_cells.size(), glm::vec2(0.0f));
            const int resI = static_cast<int>(m_res);
            for (int z = 0; z < resI; ++z) {
                const int srcZ = z + shiftZ;
                if (srcZ < 0 || srcZ >= resI) continue;
                for (int x = 0; x < resI; ++x) {
                    const int srcX = x + shiftX;
                    if (srcX < 0 || srcX >= resI) continue;
                    next[static_cast<size_t>(z) * m_res + static_cast<size_t>(x)] =
                        m_cells[static_cast<size_t>(srcZ) * m_res + static_cast<size_t>(srcX)];
                }
            }
            m_cells.swap(next);
            m_originXZ.x += static_cast<float>(shiftX) * cellSize;
            m_originXZ.y += static_cast<float>(shiftZ) * cellSize;
        }

        // Stamps an interactor footprint into the persistent bend map
        void stampInteractor(const glm::vec2& worldXZ, float radius, float strength = 1.0f,
                             const glm::vec2& velocityXZ = glm::vec2(0.0f)) {
            if (radius <= 0.01f || strength <= 0.001f) return;
            const float cellSize = m_worldSize / static_cast<float>(m_res);
            const glm::vec2 minWorld = m_originXZ - glm::vec2(m_worldSize * 0.5f);

            const int minX = std::max(0, static_cast<int>(std::floor((worldXZ.x - radius - minWorld.x) / cellSize)));
            const int maxX = std::min(static_cast<int>(m_res) - 1, static_cast<int>(std::ceil((worldXZ.x + radius - minWorld.x) / cellSize)));
            const int minZ = std::max(0, static_cast<int>(std::floor((worldXZ.y - radius - minWorld.y) / cellSize)));
            const int maxZ = std::min(static_cast<int>(m_res) - 1, static_cast<int>(std::ceil((worldXZ.y + radius - minWorld.y) / cellSize)));

            const float velLen = glm::length(velocityXZ);
            const glm::vec2 velDir = (velLen > 0.05f) ? (velocityXZ / velLen) : glm::vec2(0.0f);

            for (int z = minZ; z <= maxZ; ++z) {
                const float cz = minWorld.y + (static_cast<float>(z) + 0.5f) * cellSize;
                for (int x = minX; x <= maxX; ++x) {
                    const float cx = minWorld.x + (static_cast<float>(x) + 0.5f) * cellSize;
                    const glm::vec2 d(cx - worldXZ.x, cz - worldXZ.y);
                    const float dist = glm::length(d);
                    if (dist >= radius) continue;

                    const float falloff = 1.0f - Math::smoothstep(0.0f, radius, dist);
                    const glm::vec2 radDir = (dist > 1e-4f) ? (d / dist) : (velLen > 0.05f ? velDir : glm::vec2(1.0f, 0.0f));
                    const glm::vec2 pushDir = glm::normalize(radDir * 0.75f + velDir * 0.25f);
                    const glm::vec2 targetBend = pushDir * std::clamp(falloff * strength, 0.0f, 1.0f);

                    auto& cell = m_cells[static_cast<size_t>(z) * m_res + static_cast<size_t>(x)];
                    if (glm::length(targetBend) > glm::length(cell)) {
                        cell = glm::mix(cell, targetBend, 0.85f);
                    }
                }
            }
        }

        // Stamps an expanding radial shockwave ring into the bend map
        void stampImpulseWave(const FloraImpulseEvent& ev) {
            const float f = ev.currentForce();
            if (f <= 0.001f) return;
            const float r = ev.currentRadius();
            const float rw = std::max(ev.ringWidth, 1.0f);
            const float outerR = r + rw * 2.0f;
            const float cellSize = m_worldSize / static_cast<float>(m_res);
            const glm::vec2 minWorld = m_originXZ - glm::vec2(m_worldSize * 0.5f);

            const int minX = std::max(0, static_cast<int>(std::floor((ev.origin.x - outerR - minWorld.x) / cellSize)));
            const int maxX = std::min(static_cast<int>(m_res) - 1, static_cast<int>(std::ceil((ev.origin.x + outerR - minWorld.x) / cellSize)));
            const int minZ = std::max(0, static_cast<int>(std::floor((ev.origin.z - outerR - minWorld.y) / cellSize)));
            const int maxZ = std::min(static_cast<int>(m_res) - 1, static_cast<int>(std::ceil((ev.origin.z + outerR - minWorld.y) / cellSize)));

            for (int z = minZ; z <= maxZ; ++z) {
                const float cz = minWorld.y + (static_cast<float>(z) + 0.5f) * cellSize;
                for (int x = minX; x <= maxX; ++x) {
                    const float cx = minWorld.x + (static_cast<float>(x) + 0.5f) * cellSize;
                    const glm::vec2 imp = ev.evaluateAt({cx, cz});
                    const float mag = glm::length(imp);
                    if (mag <= 0.01f) continue;
                    auto& cell = m_cells[static_cast<size_t>(z) * m_res + static_cast<size_t>(x)];
                    const glm::vec2 clamped = (mag > 1.0f) ? (imp / mag) : imp;
                    if (glm::length(clamped) > glm::length(cell)) {
                        cell = clamped;
                    }
                }
            }
        }

        // Steps viscoelastic spring-back across all cells
        void stepViscoelasticRecovery(float dt) {
            if (dt <= 0.0f) return;
            for (auto& c : m_cells) {
                c = viscoelasticDecay(c, dt, m_recoveryTime);
            }
        }

        // Bilinearly samples persistent bend vector (bendX, bendZ) at worldXZ
        glm::vec2 sampleBend(const glm::vec2& worldXZ) const {
            const glm::vec2 uv = (worldXZ - m_originXZ) / m_worldSize + glm::vec2(0.5f);
            if (uv.x < 0.0f || uv.x > 1.0f || uv.y < 0.0f || uv.y > 1.0f) {
                return glm::vec2(0.0f);
            }
            const float fx = uv.x * static_cast<float>(m_res) - 0.5f;
            const float fz = uv.y * static_cast<float>(m_res) - 0.5f;
            const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, static_cast<int>(m_res) - 1);
            const int z0 = std::clamp(static_cast<int>(std::floor(fz)), 0, static_cast<int>(m_res) - 1);
            const int x1 = std::min(x0 + 1, static_cast<int>(m_res) - 1);
            const int z1 = std::min(z0 + 1, static_cast<int>(m_res) - 1);
            const float tx = std::clamp(fx - std::floor(fx), 0.0f, 1.0f);
            const float tz = std::clamp(fz - std::floor(fz), 0.0f, 1.0f);

            const glm::vec2 c00 = m_cells[static_cast<size_t>(z0) * m_res + static_cast<size_t>(x0)];
            const glm::vec2 c10 = m_cells[static_cast<size_t>(z0) * m_res + static_cast<size_t>(x1)];
            const glm::vec2 c01 = m_cells[static_cast<size_t>(z1) * m_res + static_cast<size_t>(x0)];
            const glm::vec2 c11 = m_cells[static_cast<size_t>(z1) * m_res + static_cast<size_t>(x1)];
            return glm::mix(glm::mix(c00, c10, tx), glm::mix(c01, c11, tx), tz);
        }

        // Packs into GPU-ready RG16F half-float buffer (2x uint16 per texel) for Vulkan storage texture upload
        void packRG16F(std::vector<uint16_t>& outHalfFloats) const {
            outHalfFloats.resize(m_cells.size() * 2u);
            for (size_t i = 0; i < m_cells.size(); ++i) {
                const uint32_t packed = glm::packHalf2x16(m_cells[i]);
                outHalfFloats[i * 2u + 0u] = static_cast<uint16_t>(packed & 0xFFFFu);
                outHalfFloats[i * 2u + 1u] = static_cast<uint16_t>((packed >> 16) & 0xFFFFu);
            }
        }

    private:
        uint32_t m_res{256u};
        float m_worldSize{64.0f};
        float m_recoveryTime{4.0f};
        glm::vec2 m_originXZ{0.0f};
        std::vector<glm::vec2> m_cells{};
    };

} // namespace Flora
} // namespace Lu
