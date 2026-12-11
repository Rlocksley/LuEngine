#pragma once

#include "Global.hpp"
#include "Vertex.hpp"
#include "ResourceHelpers.hpp"
#include "flecs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace Fantasy {
namespace Shapes {

    struct MeshData {
        std::vector<Lu::Vertex::Mesh> vertices;
        std::vector<uint32_t> indices;
    };

    namespace Detail {

        constexpr float kPi = 3.14159265358979323846f;
        constexpr float kTwoPi = 6.28318530717958647692f;

        inline float hash3(glm::vec3 p, uint32_t seed) {
            uint32_t h = seed * 0x9e3779b9u;
            h ^= static_cast<uint32_t>(std::floor(p.x * 13.7f)) * 374761393u;
            h ^= static_cast<uint32_t>(std::floor(p.y * 17.3f)) * 668265263u;
            h ^= static_cast<uint32_t>(std::floor(p.z * 19.1f)) * 2147483647u;
            h = (h ^ (h >> 13)) * 1274126177u;
            h ^= (h >> 16);
            return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u);
        }

        // Smooth 3D value noise in [-1, 1] for organic rock & canopy displacement.
        inline float noise3(glm::vec3 p, uint32_t seed) {
            const glm::vec3 i = glm::floor(p);
            const glm::vec3 f = p - i;
            const glm::vec3 u = f * f * (3.0f - 2.0f * f);

            auto sample = [&](float dx, float dy, float dz) {
                const glm::vec3 c = i + glm::vec3(dx, dy, dz);
                uint32_t h = seed * 0x9e3779b9u
                           ^ (static_cast<uint32_t>(static_cast<int>(c.x)) * 374761393u)
                           ^ (static_cast<uint32_t>(static_cast<int>(c.y)) * 668265263u)
                           ^ (static_cast<uint32_t>(static_cast<int>(c.z)) * 2147483647u);
                h = (h ^ (h >> 13)) * 1274126177u;
                h ^= (h >> 16);
                return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u);
            };

            const float n000 = sample(0, 0, 0), n100 = sample(1, 0, 0);
            const float n010 = sample(0, 1, 0), n110 = sample(1, 1, 0);
            const float n001 = sample(0, 0, 1), n101 = sample(1, 0, 1);
            const float n011 = sample(0, 1, 1), n111 = sample(1, 1, 1);

            const float nx00 = glm::mix(n000, n100, u.x);
            const float nx10 = glm::mix(n010, n110, u.x);
            const float nx01 = glm::mix(n001, n101, u.x);
            const float nx11 = glm::mix(n011, n111, u.x);

            const float nxy0 = glm::mix(nx00, nx10, u.y);
            const float nxy1 = glm::mix(nx01, nx11, u.y);
            return glm::mix(nxy0, nxy1, u.z) * 2.0f - 1.0f;
        }

        // Appends a triangle strictly matching LuEngine's VK_FRONT_FACE_CLOCKWISE convention:
        // dot(cross(p1 - p0, p2 - p0), desiredOutwardNormal) < 0.
        inline void appendOrientedTri(MeshData& out,
                                      const glm::vec3& p0, const glm::vec3& n0, const glm::vec4& c0, const glm::vec2& uv0,
                                      const glm::vec3& p1, const glm::vec3& n1, const glm::vec4& c1, const glm::vec2& uv1,
                                      const glm::vec3& p2, const glm::vec3& n2, const glm::vec4& c2, const glm::vec2& uv2,
                                      const glm::vec3& outwardHint) {
            const glm::vec3 cr = glm::cross(p1 - p0, p2 - p0);
            if (glm::dot(cr, cr) < 1e-12f) return;

            const uint32_t base = static_cast<uint32_t>(out.vertices.size());
            out.vertices.push_back({p0, glm::normalize(n0), c0, uv0});
            out.vertices.push_back({p1, glm::normalize(n1), c1, uv1});
            out.vertices.push_back({p2, glm::normalize(n2), c2, uv2});

            if (glm::dot(cr, outwardHint) > 0.0f) {
                out.indices.push_back(base + 0);
                out.indices.push_back(base + 2);
                out.indices.push_back(base + 1);
            } else {
                out.indices.push_back(base + 0);
                out.indices.push_back(base + 1);
                out.indices.push_back(base + 2);
            }
        }

        inline void appendFlatTri(MeshData& out,
                                  const glm::vec3& p0, const glm::vec4& c0, const glm::vec2& uv0,
                                  const glm::vec3& p1, const glm::vec4& c1, const glm::vec2& uv1,
                                  const glm::vec3& p2, const glm::vec4& c2, const glm::vec2& uv2,
                                  const glm::vec3& outwardHint) {
            glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
            if (glm::dot(fn, fn) < 1e-12f) return;
            fn = glm::normalize(fn);
            if (glm::dot(fn, outwardHint) < 0.0f) fn = -fn;
            appendOrientedTri(out, p0, fn, c0, uv0, p1, fn, c1, uv1, p2, fn, c2, uv2, fn);
        }

        // Appends a double-sided triangle (for thin leaves, fern fronds, flower petals).
        inline void appendDoubleSidedTri(MeshData& out,
                                         const glm::vec3& p0, const glm::vec3& n0, const glm::vec4& c0, const glm::vec2& uv0,
                                         const glm::vec3& p1, const glm::vec3& n1, const glm::vec4& c1, const glm::vec2& uv1,
                                         const glm::vec3& p2, const glm::vec3& n2, const glm::vec4& c2, const glm::vec2& uv2) {
            const glm::vec3 hint = glm::normalize(n0 + n1 + n2);
            appendOrientedTri(out, p0, n0, c0, uv0, p1, n1, c1, uv1, p2, n2, c2, uv2, hint);
            appendOrientedTri(out, p0, -n0, c0 * glm::vec4(0.88f, 0.88f, 0.88f, 1.0f), uv0,
                                   p2, -n2, c2 * glm::vec4(0.88f, 0.88f, 0.88f, 1.0f), uv2,
                                   p1, -n1, c1 * glm::vec4(0.88f, 0.88f, 0.88f, 1.0f), uv1, -hint);
        }

        struct TubeRing {
            glm::vec3 center{0.0f};
            glm::vec3 tangent{0.0f, 1.0f, 0.0f};
            float radius{0.2f};
            float vCoord{0.0f};
            glm::vec4 color{1.0f};
        };

        // Sweeps a tapered, possibly curved trunk/limb/stem with optional bark flute/root-flare wobble.
        inline void appendSweptTube(MeshData& out,
                                    const std::vector<TubeRing>& rings,
                                    int sides,
                                    bool capTop = true,
                                    bool capBottom = false,
                                    float fluteAmp = 0.0f,
                                    int fluteFreq = 5) {
            if (rings.size() < 2 || sides < 3) return;

            std::vector<std::vector<glm::vec3>> ringPos(rings.size(), std::vector<glm::vec3>(sides));
            std::vector<std::vector<glm::vec3>> ringNorm(rings.size(), std::vector<glm::vec3>(sides));

            for (size_t r = 0; r < rings.size(); ++r) {
                const glm::vec3 T = glm::normalize(rings[r].tangent);
                const glm::vec3 ref = (std::abs(T.y) < 0.95f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
                const glm::vec3 B = glm::normalize(glm::cross(ref, T));
                const glm::vec3 N = glm::normalize(glm::cross(T, B));

                const float rootWeight = (r == 0) ? 1.0f : ((r == 1) ? 0.35f : 0.0f);
                for (int s = 0; s < sides; ++s) {
                    const float a = (static_cast<float>(s) / static_cast<float>(sides)) * kTwoPi;
                    const glm::vec3 radial = std::cos(a) * B + std::sin(a) * N;
                    const float flute = 1.0f + fluteAmp * rootWeight * std::sin(a * static_cast<float>(fluteFreq));
                    ringPos[r][s] = rings[r].center + radial * (rings[r].radius * flute);
                    ringNorm[r][s] = radial;
                }
            }

            for (size_t r = 0; r + 1 < rings.size(); ++r) {
                for (int s = 0; s < sides; ++s) {
                    const int sn = (s + 1) % sides;
                    const float u0 = static_cast<float>(s) / static_cast<float>(sides);
                    const float u1 = static_cast<float>(s + 1) / static_cast<float>(sides);
                    const float v0 = rings[r].vCoord;
                    const float v1 = rings[r + 1].vCoord;

                    const glm::vec3& p00 = ringPos[r][s];
                    const glm::vec3& p10 = ringPos[r][sn];
                    const glm::vec3& p01 = ringPos[r + 1][s];
                    const glm::vec3& p11 = ringPos[r + 1][sn];

                    const glm::vec3 hint = glm::normalize(ringNorm[r][s] + ringNorm[r][sn] + ringNorm[r + 1][s] + ringNorm[r + 1][sn]);
                    appendOrientedTri(out,
                        p00, ringNorm[r][s],     rings[r].color,     {u0, v0},
                        p10, ringNorm[r][sn],    rings[r].color,     {u1, v0},
                        p11, ringNorm[r + 1][sn], rings[r + 1].color, {u1, v1}, hint);
                    appendOrientedTri(out,
                        p00, ringNorm[r][s],     rings[r].color,     {u0, v0},
                        p11, ringNorm[r + 1][sn], rings[r + 1].color, {u1, v1},
                        p01, ringNorm[r + 1][s], rings[r + 1].color, {u0, v1}, hint);
                }
            }

            if (capTop) {
                const size_t last = rings.size() - 1;
                const glm::vec3 T = glm::normalize(rings[last].tangent);
                for (int s = 0; s < sides; ++s) {
                    const int sn = (s + 1) % sides;
                    appendFlatTri(out,
                        rings[last].center, rings[last].color, {0.5f, 0.5f},
                        ringPos[last][s],   rings[last].color, {0.0f, 1.0f},
                        ringPos[last][sn],  rings[last].color, {1.0f, 1.0f}, T);
                }
            }
            if (capBottom) {
                const glm::vec3 T = -glm::normalize(rings[0].tangent);
                for (int s = 0; s < sides; ++s) {
                    const int sn = (s + 1) % sides;
                    appendFlatTri(out,
                        rings[0].center, rings[0].color, {0.5f, 0.5f},
                        ringPos[0][sn],  rings[0].color, {1.0f, 0.0f},
                        ringPos[0][s],   rings[0].color, {0.0f, 0.0f}, T);
                }
            }
        }

        // Generates a subdivided unit icosphere (subdiv 0 = 20 tris, 1 = 80 tris, 2 = 320 tris),
        // then applies a custom vertex displacement/color function.
        template<typename DisplaceFn>
        inline void appendDisplacedIcosphere(MeshData& out,
                                             const glm::vec3& center,
                                             const glm::vec3& scale,
                                             int subdivisions,
                                             bool flatShaded,
                                             DisplaceFn&& displaceFn) {
            const float phi = (1.0f + std::sqrt(5.0f)) * 0.5f;
            std::vector<glm::vec3> pts = {
                {-1,  phi, 0}, { 1,  phi, 0}, {-1, -phi, 0}, { 1, -phi, 0},
                { 0, -1,  phi}, { 0,  1,  phi}, { 0, -1, -phi}, { 0,  1, -phi},
                { phi, 0, -1}, { phi, 0,  1}, {-phi, 0, -1}, {-phi, 0,  1}
            };
            for (auto& p : pts) p = glm::normalize(p);

            std::vector<std::array<uint32_t, 3>> tris = {
                {0,11,5},{0,5,1},{0,1,7},{0,7,10},{0,10,11},
                {1,5,9},{5,11,4},{11,10,2},{10,7,6},{7,1,8},
                {3,9,4},{3,4,2},{3,2,6},{3,6,8},{3,8,9},
                {4,9,5},{2,4,11},{6,2,10},{8,6,7},{9,8,1}
            };

            for (int s = 0; s < subdivisions; ++s) {
                std::unordered_map<uint64_t, uint32_t> midCache;
                auto getMid = [&](uint32_t a, uint32_t b) -> uint32_t {
                    const uint32_t lo = std::min(a, b);
                    const uint32_t hi = std::max(a, b);
                    const uint64_t key = (static_cast<uint64_t>(lo) << 32) | hi;
                    if (auto it = midCache.find(key); it != midCache.end()) return it->second;
                    const uint32_t idx = static_cast<uint32_t>(pts.size());
                    pts.push_back(glm::normalize(0.5f * (pts[a] + pts[b])));
                    midCache[key] = idx;
                    return idx;
                };
                std::vector<std::array<uint32_t, 3>> nextTris;
                nextTris.reserve(tris.size() * 4);
                for (const auto& t : tris) {
                    const uint32_t ab = getMid(t[0], t[1]);
                    const uint32_t bc = getMid(t[1], t[2]);
                    const uint32_t ca = getMid(t[2], t[0]);
                    nextTris.push_back({t[0], ab, ca});
                    nextTris.push_back({t[1], bc, ab});
                    nextTris.push_back({t[2], ca, bc});
                    nextTris.push_back({ab, bc, ca});
                }
                tris = std::move(nextTris);
            }

            std::vector<glm::vec3> displaced(pts.size());
            std::vector<glm::vec4> colors(pts.size());
            std::vector<glm::vec2> uvs(pts.size());
            for (size_t i = 0; i < pts.size(); ++i) {
                const glm::vec3 d = pts[i];
                glm::vec3 pos = d;
                glm::vec4 col(1.0f);
                displaceFn(d, pos, col);
                displaced[i] = center + pos * scale;
                colors[i] = col;
                const float u = 0.5f + std::atan2(d.z, d.x) / kTwoPi;
                const float v = 0.5f - std::asin(std::clamp(d.y, -1.0f, 1.0f)) / kPi;
                uvs[i] = glm::vec2(u * 2.0f, v * 2.0f);
            }

            if (flatShaded) {
                for (const auto& t : tris) {
                    const glm::vec3 hint = glm::normalize(pts[t[0]] + pts[t[1]] + pts[t[2]]);
                    appendFlatTri(out,
                        displaced[t[0]], colors[t[0]], uvs[t[0]],
                        displaced[t[1]], colors[t[1]], uvs[t[1]],
                        displaced[t[2]], colors[t[2]], uvs[t[2]], hint);
                }
            } else {
                std::vector<glm::vec3> accumN(pts.size(), glm::vec3(0.0f));
                for (const auto& t : tris) {
                    glm::vec3 fn = glm::cross(displaced[t[1]] - displaced[t[0]],
                                              displaced[t[2]] - displaced[t[0]]);
                    if (glm::dot(fn, fn) < 1e-12f) continue;
                    const glm::vec3 hint = pts[t[0]] + pts[t[1]] + pts[t[2]];
                    if (glm::dot(fn, hint) < 0.0f) fn = -fn;
                    accumN[t[0]] += fn;
                    accumN[t[1]] += fn;
                    accumN[t[2]] += fn;
                }
                for (size_t i = 0; i < accumN.size(); ++i) {
                    accumN[i] = (glm::dot(accumN[i], accumN[i]) > 1e-10f)
                        ? glm::normalize(accumN[i]) : pts[i];
                }
                for (const auto& t : tris) {
                    const glm::vec3 hint = glm::normalize(accumN[t[0]] + accumN[t[1]] + accumN[t[2]]);
                    appendOrientedTri(out,
                        displaced[t[0]], accumN[t[0]], colors[t[0]], uvs[t[0]],
                        displaced[t[1]], accumN[t[1]], colors[t[1]], uvs[t[1]],
                        displaced[t[2]], accumN[t[2]], colors[t[2]], uvs[t[2]], hint);
                }
            }
        }

    } // namespace Detail

    // =========================================================================
    // 1. PINE TREE (Split Trunk + Multi-Tier Drooping Serrated Canopy)
    // =========================================================================
    struct PineTrunk {
        float height{7.2f};
        float baseRadius{0.34f};
        float topRadius{0.07f};
        uint32_t seed{101u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(-1.0f, 1.0f);
            const float leanX = d(rng) * 0.16f;
            const float leanZ = d(rng) * 0.16f;

            constexpr int segs = 6;
            std::vector<Detail::TubeRing> rings;
            rings.reserve(segs + 1);
            for (int i = 0; i <= segs; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(segs);
                const float y = -0.25f + t * (height + 0.25f);
                const float bend = t * t;
                const float flare = (i == 0) ? 1.42f : ((i == 1) ? 1.08f : 1.0f);
                const float rad = glm::mix(baseRadius, topRadius, std::pow(t, 0.85f)) * flare;
                const float ao = glm::mix(0.68f, 0.96f, t);
                rings.push_back({
                    {leanX * bend, y, leanZ * bend},
                    glm::normalize(glm::vec3(2.0f * leanX * t, height, 2.0f * leanZ * t)),
                    rad, t * 3.0f, glm::vec4(ao, ao * 0.96f, ao * 0.92f, 1.0f)
                });
            }
            Detail::appendSweptTube(out, rings, 8, /*capTop=*/true, /*capBottom=*/false, 0.18f, 5);
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct PineCanopy {
        float startY{1.9f};
        float topY{8.8f};
        float baseRadius{2.25f};
        int tiers{5};
        uint32_t seed{101u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(0.0f, 1.0f);

            const float span = topY - startY;
            const int sides = 10;

            for (int tier = 0; tier < tiers; ++tier) {
                const float f0 = static_cast<float>(tier) / static_cast<float>(tiers);
                const float f1 = static_cast<float>(tier + 1) / static_cast<float>(tiers);
                const float tierBottomY = startY + span * (f0 * 0.84f);
                const float tierPeakY   = startY + span * std::min(1.0f, f1 * 0.96f + 0.14f);
                const float tierRadius  = baseRadius * std::pow(1.0f - f0 * 0.78f, 0.92f) * (0.92f + 0.16f * d(rng));
                const float phase = d(rng) * Detail::kTwoPi;

                const glm::vec3 apex(0.0f, tierPeakY, 0.0f);
                const glm::vec4 tipCol(glm::mix(0.85f, 1.08f, f1), glm::mix(0.92f, 1.12f, f1), glm::mix(0.82f, 0.98f, f1), 1.0f);
                const glm::vec4 outerCol(glm::mix(0.65f, 0.88f, f0), glm::mix(0.75f, 0.95f, f0), glm::mix(0.62f, 0.80f, f0), 1.0f);
                const glm::vec4 underCol(0.32f, 0.40f, 0.30f, 1.0f);

                std::vector<glm::vec3> rim(sides);
                for (int s = 0; s < sides; ++s) {
                    const float a = phase + (static_cast<float>(s) / static_cast<float>(sides)) * Detail::kTwoPi;
                    const float serrate = ((s & 1) == 0) ? 1.08f : 0.84f;
                    const float r = tierRadius * serrate * (0.92f + 0.16f * d(rng));
                    const float droop = -0.28f * (1.0f - f0 * 0.6f) * serrate;
                    rim[s] = glm::vec3(std::cos(a) * r, tierBottomY + droop, std::sin(a) * r);
                }

                const glm::vec3 underCenter(0.0f, tierBottomY + 0.18f, 0.0f);
                for (int s = 0; s < sides; ++s) {
                    const int sn = (s + 1) % sides;
                    const float u0 = static_cast<float>(s) / static_cast<float>(sides) * 2.0f;
                    const float u1 = static_cast<float>(s + 1) / static_cast<float>(sides) * 2.0f;

                    const glm::vec3 outHint = glm::normalize(rim[s] + rim[sn] - glm::vec3(0.0f, tierBottomY * 2.0f - 1.2f, 0.0f));
                    Detail::appendFlatTri(out,
                        apex,    tipCol,   {0.5f * (u0 + u1), 0.0f},
                        rim[s],  outerCol, {u0, 1.0f},
                        rim[sn], outerCol, {u1, 1.0f}, outHint);

                    // Underside bough skirt for grounded shaded volume
                    Detail::appendFlatTri(out,
                        underCenter, underCol, {0.5f, 0.5f},
                        rim[sn],     underCol, {u1, 1.0f},
                        rim[s],      underCol, {u0, 1.0f}, glm::vec3(0, -1, 0));
                }
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    // =========================================================================
    // 2. OAK TREE (Gnarled Branching Trunk + Clustered Displaced Foliage Crown)
    // =========================================================================
    struct OakTrunk {
        float height{4.6f};
        float baseRadius{0.48f};
        uint32_t seed{202u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(-1.0f, 1.0f);

            // Main gnarled trunk
            const float leanX = d(rng) * 0.25f;
            const float leanZ = d(rng) * 0.25f;
            std::vector<Detail::TubeRing> trunk;
            constexpr int segs = 5;
            for (int i = 0; i <= segs; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(segs);
                const float y = -0.25f + t * (height + 0.25f);
                const float flare = (i == 0) ? 1.48f : ((i == 1) ? 1.12f : 1.0f);
                const float rad = glm::mix(baseRadius, baseRadius * 0.42f, t) * flare;
                const float ao = glm::mix(0.65f, 0.94f, t);
                trunk.push_back({
                    {leanX * t + std::sin(t * 3.14f) * 0.14f, y, leanZ * t},
                    glm::normalize(glm::vec3(leanX, height, leanZ)),
                    rad, t * 2.5f, glm::vec4(ao, ao * 0.96f, ao * 0.90f, 1.0f)
                });
            }
            Detail::appendSweptTube(out, trunk, 8, true, false, 0.22f, 5);

            // 4 primary spreading limbs
            const glm::vec3 forkBase = trunk[segs - 1].center;
            for (int b = 0; b < 4; ++b) {
                const float yaw = static_cast<float>(b) * (Detail::kTwoPi / 4.0f) + d(rng) * 0.35f;
                const float reach = 1.65f + 0.45f * (d(rng) * 0.5f + 0.5f);
                const float rise  = 1.45f + 0.45f * (d(rng) * 0.5f + 0.5f);
                const glm::vec3 dir(std::cos(yaw) * reach, rise, std::sin(yaw) * reach);

                std::vector<Detail::TubeRing> limb;
                for (int k = 0; k <= 3; ++k) {
                    const float t = static_cast<float>(k) / 3.0f;
                    const glm::vec3 p = forkBase + dir * t + glm::vec3(0.0f, -0.18f * t * t, 0.0f);
                    const float rad = glm::mix(baseRadius * 0.36f, baseRadius * 0.13f, t);
                    limb.push_back({p, glm::normalize(dir), rad, t * 1.6f, glm::vec4(0.84f, 0.80f, 0.74f, 1.0f)});
                }
                Detail::appendSweptTube(out, limb, 6, true, false);
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct OakCanopy {
        float crownCenterY{5.4f};
        float crownRadius{2.75f};
        uint32_t seed{202u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(-1.0f, 1.0f);

            struct Lobe { glm::vec3 offset; glm::vec3 scale; float shade; };
            std::vector<Lobe> lobes = {
                {{0.0f, 0.85f, 0.0f}, {1.65f, 1.25f, 1.65f}, 1.05f},
            };
            for (int i = 0; i < 6; ++i) {
                const float a = static_cast<float>(i) * (Detail::kTwoPi / 6.0f) + d(rng) * 0.25f;
                const float r = crownRadius * (0.58f + 0.18f * (d(rng) * 0.5f + 0.5f));
                const float y = (i % 2 == 0 ? 0.15f : -0.35f) + d(rng) * 0.25f;
                const float s = 1.25f + 0.32f * (d(rng) * 0.5f + 0.5f);
                lobes.push_back({{std::cos(a) * r, y, std::sin(a) * r}, {s, s * 0.82f, s}, 0.90f + 0.12f * (i % 2)});
            }

            uint32_t lobeSeed = seed * 17u + 3u;
            for (const auto& lobe : lobes) {
                const glm::vec3 c = glm::vec3(0.0f, crownCenterY, 0.0f) + lobe.offset;
                Detail::appendDisplacedIcosphere(out, c, lobe.scale, /*subdiv=*/1, /*flat=*/true,
                    [&](const glm::vec3& dir, glm::vec3& pos, glm::vec4& col) {
                        const float n = Detail::noise3(dir * 2.4f + lobe.offset, lobeSeed);
                        pos = dir * (1.0f + 0.22f * n);
                        const float sun = std::clamp(0.55f + 0.45f * dir.y, 0.38f, 1.12f) * lobe.shade;
                        col = glm::vec4(sun * 0.96f, sun * 1.04f, sun * 0.86f, 1.0f);
                    });
                lobeSeed += 31u;
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    // =========================================================================
    // 3. BIRCH TREE (Slender Pale Trunk + Airy Foliage Clusters)
    // =========================================================================
    struct BirchTrunk {
        float height{6.4f};
        float baseRadius{0.20f};
        uint32_t seed{303u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(-1.0f, 1.0f);
            const float curveX = d(rng) * 0.34f;
            const float curveZ = d(rng) * 0.34f;

            std::vector<Detail::TubeRing> rings;
            for (int i = 0; i <= 6; ++i) {
                const float t = static_cast<float>(i) / 6.0f;
                const float y = -0.20f + t * (height + 0.20f);
                const float rad = glm::mix(baseRadius, 0.05f, t) * (i == 0 ? 1.25f : 1.0f);
                const float darkBase = glm::mix(0.62f, 1.0f, std::min(1.0f, t * 2.2f));
                rings.push_back({
                    {curveX * t * t, y, curveZ * t * t},
                    glm::normalize(glm::vec3(2.0f * curveX * t, height, 2.0f * curveZ * t)),
                    rad, t * 3.5f, glm::vec4(darkBase, darkBase * 0.99f, darkBase * 0.96f, 1.0f)
                });
            }
            Detail::appendSweptTube(out, rings, 7, true, false);
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct BirchCanopy {
        float startY{3.4f};
        float topY{7.2f};
        uint32_t seed{303u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(-1.0f, 1.0f);
            for (int i = 0; i < 5; ++i) {
                const float f = static_cast<float>(i) / 4.0f;
                const float a = static_cast<float>(i) * 2.39996f;
                const float r = (i == 4) ? 0.15f : (0.75f + 0.45f * (1.0f - f));
                const glm::vec3 c(std::cos(a) * r, glm::mix(startY, topY - 0.5f, f), std::sin(a) * r);
                const float s = glm::mix(1.15f, 0.85f, f);
                Detail::appendDisplacedIcosphere(out, c, {s, s * 0.95f, s}, 1, true,
                    [&](const glm::vec3& dir, glm::vec3& pos, glm::vec4& col) {
                        const float n = Detail::noise3(dir * 2.8f + c, seed + i * 19u);
                        pos = dir * (1.0f + 0.25f * n);
                        const float sun = std::clamp(0.65f + 0.40f * dir.y, 0.45f, 1.15f);
                        col = glm::vec4(sun * 1.05f, sun * 1.08f, sun * 0.72f, 1.0f);
                    });
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    // =========================================================================
    // 4. FALLEN LOG (Mossy Horizontal Timber)
    // =========================================================================
    struct FallenLog {
        float length{3.2f};
        float radius{0.26f};
        uint32_t seed{404u};

        MeshData build() const {
            MeshData out;
            std::vector<Detail::TubeRing> rings;
            for (int i = 0; i <= 5; ++i) {
                const float t = static_cast<float>(i) / 5.0f;
                const float x = (t - 0.5f) * length;
                const float y = radius * 0.72f + std::sin(t * Detail::kPi) * 0.05f;
                const float r = radius * glm::mix(1.12f, 0.78f, t);
                rings.push_back({
                    {x, y, std::sin(t * 2.5f) * 0.08f},
                    {1.0f, 0.0f, 0.0f},
                    r, t * 2.4f, glm::vec4(0.88f, 0.85f, 0.78f, 1.0f)
                });
            }
            Detail::appendSweptTube(out, rings, 8, /*capTop=*/true, /*capBottom=*/true, 0.12f, 6);
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    // =========================================================================
    // 5. UNDERSTORY PLANTS (BushCluster, FernRosette, WildflowerCluster, MushroomCluster)
    // =========================================================================
    struct BushCluster {
        float radius{0.85f};
        uint32_t seed{505u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(-1.0f, 1.0f);

            for (int i = 0; i < 4; ++i) {
                const float a = static_cast<float>(i) * (Detail::kTwoPi / 3.0f) + d(rng) * 0.35f;
                const float dist = (i == 0) ? 0.0f : radius * 0.48f;
                const float s = radius * ((i == 0) ? 0.78f : (0.52f + 0.14f * (d(rng) * 0.5f + 0.5f)));
                const glm::vec3 c(std::cos(a) * dist, s * 0.65f, std::sin(a) * dist);
                Detail::appendDisplacedIcosphere(out, c, {s, s * 0.78f, s}, 1, true,
                    [&](const glm::vec3& dir, glm::vec3& pos, glm::vec4& col) {
                        const float n = Detail::noise3(dir * 3.1f + c, seed + i * 29u);
                        pos = dir * (1.0f + 0.28f * n);
                        const float ao = std::clamp(0.45f + 0.60f * (dir.y * 0.5f + 0.5f), 0.35f, 1.10f);
                        col = glm::vec4(ao * 0.90f, ao * 1.04f, ao * 0.82f, 1.0f);
                    });
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct FernRosette {
        int fronds{7};
        float frondLength{0.85f};
        float frondWidth{0.22f};
        uint32_t seed{606u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(0.0f, 1.0f);

            for (int f = 0; f < fronds; ++f) {
                const float yaw = (static_cast<float>(f) / static_cast<float>(fronds)) * Detail::kTwoPi + (d(rng) - 0.5f) * 0.32f;
                const float len = frondLength * (0.78f + 0.38f * d(rng));
                const float archH = len * (0.42f + 0.16f * d(rng));
                const glm::vec3 fwd(std::cos(yaw), 0.0f, std::sin(yaw));
                const glm::vec3 right(-fwd.z, 0.0f, fwd.x);

                constexpr int segs = 5;
                std::array<glm::vec3, segs + 1> leftP{}, midP{}, rightP{}, norms{};
                std::array<glm::vec4, segs + 1> cols{};
                for (int i = 0; i <= segs; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(segs);
                    const float w = frondWidth * std::sin(std::pow(t, 0.65f) * Detail::kPi) * (1.0f - 0.18f * t);
                    const float dist = t * len;
                    const float y = archH * std::sin(t * 2.25f) * (1.0f - 0.25f * t) + 0.04f;
                    const float vFold = w * 0.16f;

                    const glm::vec3 c = fwd * dist + glm::vec3(0.0f, y, 0.0f);
                    midP[i]   = c - glm::vec3(0.0f, vFold, 0.0f);
                    leftP[i]  = c - right * (w * 0.5f);
                    rightP[i] = c + right * (w * 0.5f);
                    norms[i]  = glm::normalize(glm::vec3(0.0f, 1.0f, 0.0f) + fwd * (t - 0.35f) * 0.7f);
                    const float shade = glm::mix(0.42f, 1.08f, t);
                    cols[i] = glm::vec4(shade * 0.72f, shade * 1.05f, shade * 0.62f, 1.0f);
                }

                for (int i = 0; i < segs; ++i) {
                    const float v0 = static_cast<float>(i) / static_cast<float>(segs);
                    const float v1 = static_cast<float>(i + 1) / static_cast<float>(segs);
                    // Left half of V-folded frond
                    Detail::appendDoubleSidedTri(out,
                        leftP[i], norms[i], cols[i], {0.0f, v0},
                        midP[i],  norms[i], cols[i], {0.5f, v0},
                        midP[i + 1], norms[i + 1], cols[i + 1], {0.5f, v1});
                    Detail::appendDoubleSidedTri(out,
                        leftP[i], norms[i], cols[i], {0.0f, v0},
                        midP[i + 1], norms[i + 1], cols[i + 1], {0.5f, v1},
                        leftP[i + 1], norms[i + 1], cols[i + 1], {0.0f, v1});
                    // Right half of V-folded frond
                    Detail::appendDoubleSidedTri(out,
                        midP[i], norms[i], cols[i], {0.5f, v0},
                        rightP[i], norms[i], cols[i], {1.0f, v0},
                        rightP[i + 1], norms[i + 1], cols[i + 1], {1.0f, v1});
                    Detail::appendDoubleSidedTri(out,
                        midP[i], norms[i], cols[i], {0.5f, v0},
                        rightP[i + 1], norms[i + 1], cols[i + 1], {1.0f, v1},
                        midP[i + 1], norms[i + 1], cols[i + 1], {0.5f, v1});
                }
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct WildflowerCluster {
        int stems{6};
        glm::vec3 petalColor{0.98f, 0.84f, 0.24f};
        uint32_t seed{707u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(0.0f, 1.0f);

            const glm::vec4 stemBase(0.16f, 0.36f, 0.12f, 1.0f);
            const glm::vec4 stemTop (0.24f, 0.52f, 0.16f, 1.0f);
            const glm::vec4 centerCol(0.95f, 0.72f, 0.12f, 1.0f);
            const glm::vec4 petalCol(petalColor, 1.0f);

            for (int i = 0; i < stems; ++i) {
                const float a = static_cast<float>(i) * 2.39996f + d(rng) * 0.4f;
                const float r = 0.04f + 0.24f * std::sqrt(d(rng));
                const float h = 0.30f + 0.28f * d(rng);
                const float bx = std::cos(a) * r;
                const float bz = std::sin(a) * r;
                const float tx = bx + std::cos(a) * 0.07f;
                const float tz = bz + std::sin(a) * 0.07f;

                // Thin 3-sided stem
                std::vector<Detail::TubeRing> sRings = {
                    {{bx, 0.0f, bz}, {0, 1, 0}, 0.012f, 0.0f, stemBase},
                    {{tx, h,    tz}, {0, 1, 0}, 0.008f, 1.0f, stemTop}
                };
                Detail::appendSweptTube(out, sRings, 3, false, false);

                // 5-petal cupped blossom head
                const glm::vec3 head(tx, h, tz);
                const float pRad = 0.065f + 0.030f * d(rng);
                constexpr int petals = 5;
                for (int p = 0; p < petals; ++p) {
                    const float pa0 = (static_cast<float>(p) / petals) * Detail::kTwoPi;
                    const float pa1 = pa0 + 0.65f;
                    const glm::vec3 p1 = head + glm::vec3(std::cos(pa0) * pRad, pRad * 0.32f, std::sin(pa0) * pRad);
                    const glm::vec3 p2 = head + glm::vec3(std::cos(pa1) * pRad, pRad * 0.32f, std::sin(pa1) * pRad);
                    Detail::appendDoubleSidedTri(out,
                        head, {0, 1, 0}, centerCol, {0.5f, 0.5f},
                        p1,   {0, 1, 0}, petalCol,  {0.0f, 1.0f},
                        p2,   {0, 1, 0}, petalCol,  {1.0f, 1.0f});
                }
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct MushroomCluster {
        int count{4};
        glm::vec3 capColor{0.78f, 0.24f, 0.16f};
        uint32_t seed{808u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(0.0f, 1.0f);

            for (int m = 0; m < count; ++m) {
                const float a = static_cast<float>(m) * 2.39996f + d(rng) * 0.5f;
                const float dist = (m == 0) ? 0.0f : (0.12f + 0.16f * d(rng));
                const float scale = (m == 0) ? 1.0f : (0.55f + 0.35f * d(rng));
                const float h = 0.24f * scale;
                const float capR = 0.15f * scale;
                const glm::vec3 base(std::cos(a) * dist, 0.0f, std::sin(a) * dist);
                const glm::vec3 top = base + glm::vec3(std::cos(a) * 0.03f, h, std::sin(a) * 0.03f);

                // Curved pale stem
                std::vector<Detail::TubeRing> stem = {
                    {base, {0, 1, 0}, 0.036f * scale, 0.0f, {0.82f, 0.78f, 0.68f, 1.0f}},
                    {0.5f * (base + top), {0, 1, 0}, 0.028f * scale, 0.5f, {0.92f, 0.88f, 0.78f, 1.0f}},
                    {top,  {0, 1, 0}, 0.026f * scale, 1.0f, {0.90f, 0.86f, 0.76f, 1.0f}},
                };
                Detail::appendSweptTube(out, stem, 6, false, false);

                // Domed cap + pale underside gills
                constexpr int sides = 8;
                const glm::vec3 apex = top + glm::vec3(0.0f, capR * 0.65f, 0.0f);
                const glm::vec3 midCenter = top + glm::vec3(0.0f, capR * 0.35f, 0.0f);
                const glm::vec4 cApex(capColor * 1.08f, 1.0f);
                const glm::vec4 cRim (capColor * 0.78f, 1.0f);
                const glm::vec4 cGill(0.86f, 0.82f, 0.72f, 1.0f);

                for (int s = 0; s < sides; ++s) {
                    const float a0 = (static_cast<float>(s) / sides) * Detail::kTwoPi;
                    const float a1 = (static_cast<float>(s + 1) / sides) * Detail::kTwoPi;
                    const glm::vec3 m0 = midCenter + glm::vec3(std::cos(a0) * capR * 0.72f, 0.0f, std::sin(a0) * capR * 0.72f);
                    const glm::vec3 m1 = midCenter + glm::vec3(std::cos(a1) * capR * 0.72f, 0.0f, std::sin(a1) * capR * 0.72f);
                    const glm::vec3 r0 = top + glm::vec3(std::cos(a0) * capR, -0.01f, std::sin(a0) * capR);
                    const glm::vec3 r1 = top + glm::vec3(std::cos(a1) * capR, -0.01f, std::sin(a1) * capR);

                    Detail::appendFlatTri(out, apex, cApex, {0.5f, 0.0f}, m0, cApex, {0.0f, 0.5f}, m1, cApex, {1.0f, 0.5f},
                                          glm::normalize(m0 + m1 - top * 2.0f + glm::vec3(0, 0.5f, 0)));
                    Detail::appendFlatTri(out, m0, cApex, {0.0f, 0.5f}, r0, cRim, {0.0f, 1.0f}, r1, cRim, {1.0f, 1.0f},
                                          glm::normalize(r0 + r1 - top * 2.0f));
                    Detail::appendFlatTri(out, m0, cApex, {0.0f, 0.5f}, r1, cRim, {1.0f, 1.0f}, m1, cApex, {1.0f, 0.5f},
                                          glm::normalize(r0 + r1 - top * 2.0f));
                    Detail::appendFlatTri(out, top, cGill, {0.5f, 0.5f}, r1, cGill, {1.0f, 1.0f}, r0, cGill, {0.0f, 1.0f}, {0, -1, 0});
                }
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    // =========================================================================
    // 6. STONES & LANDMARKS (FacetedBoulder, PebbleCluster, StandingStone)
    // =========================================================================
    struct FacetedBoulder {
        glm::vec3 radii{1.2f, 0.85f, 1.05f};
        float mossAmount{0.45f};
        uint32_t seed{909u};

        MeshData build() const {
            MeshData out;
            Detail::appendDisplacedIcosphere(out, {0.0f, radii.y * 0.45f, 0.0f}, radii, /*subdiv=*/2, /*flat=*/true,
                [&](const glm::vec3& dir, glm::vec3& pos, glm::vec4& col) {
                    const float n1 = Detail::noise3(dir * 1.9f, seed);
                    const float n2 = Detail::noise3(dir * 4.2f, seed + 53u);
                    const float ridge = 1.0f - std::abs(n1);
                    const float disp = 0.78f + 0.24f * ridge + 0.09f * n2;
                    pos = dir * disp;
                    // Flatten bottom so boulders seat solidly into sloped hills
                    if (pos.y < -0.55f) pos.y = -0.55f + (pos.y + 0.55f) * 0.25f;

                    const float upMask = std::clamp((dir.y - 0.25f) * 1.8f, 0.0f, 1.0f) * mossAmount;
                    const float rockShade = 0.68f + 0.28f * (dir.y * 0.5f + 0.5f) + 0.08f * n2;
                    const glm::vec3 rock(rockShade * 0.96f, rockShade * 0.95f, rockShade * 0.93f);
                    const glm::vec3 moss(0.32f, 0.54f, 0.24f);
                    col = glm::vec4(glm::mix(rock, moss, upMask), 1.0f);
                });
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct PebbleCluster {
        int count{6};
        uint32_t seed{1010u};

        MeshData build() const {
            MeshData out;
            std::mt19937 rng(seed);
            std::uniform_real_distribution<float> d(0.0f, 1.0f);

            for (int i = 0; i < count; ++i) {
                const float a = static_cast<float>(i) * 2.39996f + d(rng) * 0.5f;
                const float dist = 0.08f + 0.42f * std::sqrt(d(rng));
                const float rx = 0.08f + 0.11f * d(rng);
                const float ry = rx * (0.48f + 0.22f * d(rng));
                const float rz = rx * (0.72f + 0.38f * d(rng));
                const glm::vec3 c(std::cos(a) * dist, ry * 0.45f, std::sin(a) * dist);
                const float shade = 0.66f + 0.28f * d(rng);

                Detail::appendDisplacedIcosphere(out, c, {rx, ry, rz}, /*subdiv=*/0, /*flat=*/true,
                    [&](const glm::vec3& dir, glm::vec3& pos, glm::vec4& col) {
                        pos = dir * (0.88f + 0.20f * Detail::noise3(dir * 2.5f, seed + i * 17u));
                        col = glm::vec4(shade, shade * 0.98f, shade * 0.95f, 1.0f);
                    });
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    struct StandingStone {
        float height{3.6f};
        float width{0.85f};
        float depth{0.48f};
        uint32_t seed{1111u};

        MeshData build() const {
            MeshData out;
            constexpr int levels = 5;
            constexpr int sides = 6;
            std::array<std::array<glm::vec3, sides>, levels + 1> ring{};
            std::array<glm::vec4, levels + 1> ringCol{};

            for (int lv = 0; lv <= levels; ++lv) {
                const float t = static_cast<float>(lv) / static_cast<float>(levels);
                const float y = -0.35f + t * (height + 0.35f);
                const float taper = (lv == levels) ? 0.38f : glm::mix(1.08f, 0.72f, t);
                const float leanX = t * t * 0.18f;
                const float shade = glm::mix(0.62f, 0.96f, t);
                const float moss = (1.0f - t) * 0.35f;
                ringCol[lv] = glm::vec4(
                    glm::mix(shade * 0.94f, 0.30f, moss),
                    glm::mix(shade * 0.95f, 0.48f, moss),
                    glm::mix(shade * 0.98f, 0.26f, moss), 1.0f);

                for (int s = 0; s < sides; ++s) {
                    const float a = (static_cast<float>(s) / sides) * Detail::kTwoPi + 0.25f;
                    const float chip = 0.90f + 0.18f * Detail::noise3({std::cos(a) * 2.0f, t * 4.0f, std::sin(a) * 2.0f}, seed);
                    const float x = leanX + std::cos(a) * width * 0.5f * taper * chip;
                    const float z = std::sin(a) * depth * 0.5f * taper * chip;
                    ring[lv][s] = glm::vec3(x, y, z);
                }
            }

            for (int lv = 0; lv < levels; ++lv) {
                const float v0 = static_cast<float>(lv) / levels * 2.0f;
                const float v1 = static_cast<float>(lv + 1) / levels * 2.0f;
                for (int s = 0; s < sides; ++s) {
                    const int sn = (s + 1) % sides;
                    const float u0 = static_cast<float>(s) / sides * 2.0f;
                    const float u1 = static_cast<float>(s + 1) / sides * 2.0f;
                    const glm::vec3 hint = glm::normalize(ring[lv][s] + ring[lv][sn] - glm::vec3(0.0f, ring[lv][s].y * 2.0f, 0.0f));
                    Detail::appendFlatTri(out,
                        ring[lv][s], ringCol[lv], {u0, v0},
                        ring[lv][sn], ringCol[lv], {u1, v0},
                        ring[lv + 1][sn], ringCol[lv + 1], {u1, v1}, hint);
                    Detail::appendFlatTri(out,
                        ring[lv][s], ringCol[lv], {u0, v0},
                        ring[lv + 1][sn], ringCol[lv + 1], {u1, v1},
                        ring[lv + 1][s], ringCol[lv + 1], {u0, v1}, hint);
                }
            }

            // Weathered angled apex cap
            const glm::vec3 topCenter(0.18f, height + 0.16f, 0.0f);
            for (int s = 0; s < sides; ++s) {
                const int sn = (s + 1) % sides;
                Detail::appendFlatTri(out,
                    topCenter, ringCol[levels], {0.5f, 0.5f},
                    ring[levels][s], ringCol[levels], {0.0f, 1.0f},
                    ring[levels][sn], ringCol[levels], {1.0f, 1.0f}, {0, 1, 0});
            }
            return out;
        }
        std::vector<Lu::Vertex::Mesh> getVertices() const { return build().vertices; }
        std::vector<uint32_t> getIndices() const { return build().indices; }
    };

    // =========================================================================
    // Registry of all registered procedural mesh entities for Phases 3, 4, & 5.
    // =========================================================================
    struct ShapeCatalog {
        flecs::entity pineTrunkA{}, pineTrunkB{};
        flecs::entity pineCanopyA{}, pineCanopyB{};
        flecs::entity oakTrunkA{}, oakTrunkB{};
        flecs::entity oakCanopyA{}, oakCanopyB{};
        flecs::entity birchTrunk{};
        flecs::entity birchCanopy{};
        flecs::entity fallenLog{};
        flecs::entity bushA{}, bushB{};
        flecs::entity fernRosette{};
        flecs::entity wildflowerGold{}, wildflowerLavender{}, wildflowerCrimson{};
        flecs::entity mushroomRed{}, mushroomAmber{};
        flecs::entity boulderA{}, boulderB{}, boulderC{};
        flecs::entity pebbleCluster{};
        flecs::entity standingStone{};
    };

    inline ShapeCatalog registerAllFantasyShapes(flecs::world& world) {
        ShapeCatalog c{};
        c.pineTrunkA  = Lu::Assets::registerShape(world, "Mesh::Fantasy::PineTrunkA",  PineTrunk{.height = 7.2f, .baseRadius = 0.34f, .seed = 101u});
        c.pineTrunkB  = Lu::Assets::registerShape(world, "Mesh::Fantasy::PineTrunkB",  PineTrunk{.height = 8.4f, .baseRadius = 0.38f, .seed = 109u});
        c.pineCanopyA = Lu::Assets::registerShape(world, "Mesh::Fantasy::PineCanopyA", PineCanopy{.startY = 1.9f, .topY = 8.8f, .baseRadius = 2.25f, .tiers = 5, .seed = 101u});
        c.pineCanopyB = Lu::Assets::registerShape(world, "Mesh::Fantasy::PineCanopyB", PineCanopy{.startY = 2.2f, .topY = 9.9f, .baseRadius = 2.55f, .tiers = 6, .seed = 109u});

        c.oakTrunkA   = Lu::Assets::registerShape(world, "Mesh::Fantasy::OakTrunkA",   OakTrunk{.height = 4.6f, .baseRadius = 0.48f, .seed = 202u});
        c.oakTrunkB   = Lu::Assets::registerShape(world, "Mesh::Fantasy::OakTrunkB",   OakTrunk{.height = 5.1f, .baseRadius = 0.52f, .seed = 219u});
        c.oakCanopyA  = Lu::Assets::registerShape(world, "Mesh::Fantasy::OakCanopyA",  OakCanopy{.crownCenterY = 5.4f, .crownRadius = 2.75f, .seed = 202u});
        c.oakCanopyB  = Lu::Assets::registerShape(world, "Mesh::Fantasy::OakCanopyB",  OakCanopy{.crownCenterY = 5.9f, .crownRadius = 3.10f, .seed = 219u});

        c.birchTrunk  = Lu::Assets::registerShape(world, "Mesh::Fantasy::BirchTrunk",  BirchTrunk{.height = 6.4f, .baseRadius = 0.20f, .seed = 303u});
        c.birchCanopy = Lu::Assets::registerShape(world, "Mesh::Fantasy::BirchCanopy", BirchCanopy{.startY = 3.4f, .topY = 7.2f, .seed = 303u});
        c.fallenLog   = Lu::Assets::registerShape(world, "Mesh::Fantasy::FallenLog",   FallenLog{.length = 3.2f, .radius = 0.26f, .seed = 404u});

        c.bushA       = Lu::Assets::registerShape(world, "Mesh::Fantasy::BushA",       BushCluster{.radius = 0.85f, .seed = 505u});
        c.bushB       = Lu::Assets::registerShape(world, "Mesh::Fantasy::BushB",       BushCluster{.radius = 1.05f, .seed = 521u});
        c.fernRosette = Lu::Assets::registerShape(world, "Mesh::Fantasy::FernRosette", FernRosette{.fronds = 7, .frondLength = 0.85f, .seed = 606u});

        c.wildflowerGold     = Lu::Assets::registerShape(world, "Mesh::Fantasy::WildflowerGold",     WildflowerCluster{.stems = 6, .petalColor = {0.98f, 0.84f, 0.24f}, .seed = 707u});
        c.wildflowerLavender = Lu::Assets::registerShape(world, "Mesh::Fantasy::WildflowerLavender", WildflowerCluster{.stems = 6, .petalColor = {0.68f, 0.52f, 0.96f}, .seed = 719u});
        c.wildflowerCrimson  = Lu::Assets::registerShape(world, "Mesh::Fantasy::WildflowerCrimson",  WildflowerCluster{.stems = 5, .petalColor = {0.92f, 0.28f, 0.34f}, .seed = 733u});

        c.mushroomRed   = Lu::Assets::registerShape(world, "Mesh::Fantasy::MushroomRed",   MushroomCluster{.count = 4, .capColor = {0.82f, 0.20f, 0.14f}, .seed = 808u});
        c.mushroomAmber = Lu::Assets::registerShape(world, "Mesh::Fantasy::MushroomAmber", MushroomCluster{.count = 4, .capColor = {0.84f, 0.58f, 0.22f}, .seed = 823u});

        c.boulderA      = Lu::Assets::registerShape(world, "Mesh::Fantasy::BoulderA",      FacetedBoulder{.radii = {1.25f, 0.88f, 1.05f}, .mossAmount = 0.45f, .seed = 909u});
        c.boulderB      = Lu::Assets::registerShape(world, "Mesh::Fantasy::BoulderB",      FacetedBoulder{.radii = {1.65f, 1.15f, 1.35f}, .mossAmount = 0.30f, .seed = 937u});
        c.boulderC      = Lu::Assets::registerShape(world, "Mesh::Fantasy::BoulderC",      FacetedBoulder{.radii = {0.90f, 0.72f, 0.82f}, .mossAmount = 0.62f, .seed = 971u});
        c.pebbleCluster = Lu::Assets::registerShape(world, "Mesh::Fantasy::PebbleCluster", PebbleCluster{.count = 6, .seed = 1010u});
        c.standingStone = Lu::Assets::registerShape(world, "Mesh::Fantasy::StandingStone", StandingStone{.height = 3.6f, .width = 0.88f, .depth = 0.48f, .seed = 1111u});
        return c;
    }

} // namespace Shapes
} // namespace Fantasy
