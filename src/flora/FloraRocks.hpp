#pragma once

#include "FloraTypes.hpp"
#include "FloraSplineTube.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Lu {
namespace Flora {
namespace Rocks {

    namespace Detail {

        // Builds a subdivided unit icosphere (subdiv=1 => 80 tris, subdiv=2 => 320 tris, subdiv=3 => 1280 tris)
        inline void buildUnitIcosphere(std::vector<glm::vec3>& outPos,
                                       std::vector<uint32_t>& outIdx,
                                       int subdivisions) {
            const float t = (1.0f + std::sqrt(5.0f)) * 0.5f;
            outPos = {
                glm::normalize(glm::vec3(-1,  t,  0)), glm::normalize(glm::vec3( 1,  t,  0)),
                glm::normalize(glm::vec3(-1, -t,  0)), glm::normalize(glm::vec3( 1, -t,  0)),
                glm::normalize(glm::vec3( 0, -1,  t)), glm::normalize(glm::vec3( 0,  1,  t)),
                glm::normalize(glm::vec3( 0, -1, -t)), glm::normalize(glm::vec3( 0,  1, -t)),
                glm::normalize(glm::vec3( t,  0, -1)), glm::normalize(glm::vec3( t,  0,  1)),
                glm::normalize(glm::vec3(-t,  0, -1)), glm::normalize(glm::vec3(-t,  0,  1))
            };
            outIdx = {
                0,11,5,  0,5,1,   0,1,7,   0,7,10,  0,10,11,
                1,5,9,   5,11,4,  11,10,2, 10,7,6,  7,1,8,
                3,9,4,   3,4,2,   3,2,6,   3,6,8,   3,8,9,
                4,9,5,   2,4,11,  6,2,10,  8,6,7,   9,8,1
            };

            for (int s = 0; s < subdivisions; ++s) {
                std::unordered_map<uint64_t, uint32_t> midCache;
                std::vector<uint32_t> nextIdx;
                nextIdx.reserve(outIdx.size() * 4u);

                auto getMid = [&](uint32_t a, uint32_t b) -> uint32_t {
                    const uint64_t key = (static_cast<uint64_t>(std::min(a, b)) << 32) | std::max(a, b);
                    if (auto it = midCache.find(key); it != midCache.end()) return it->second;
                    const uint32_t idx = static_cast<uint32_t>(outPos.size());
                    outPos.push_back(glm::normalize(outPos[a] + outPos[b]));
                    midCache.emplace(key, idx);
                    return idx;
                };

                for (size_t i = 0; i < outIdx.size(); i += 3) {
                    const uint32_t a = outIdx[i], b = outIdx[i + 1], c = outIdx[i + 2];
                    const uint32_t ab = getMid(a, b);
                    const uint32_t bc = getMid(b, c);
                    const uint32_t ca = getMid(c, a);
                    nextIdx.insert(nextIdx.end(), {a, ab, ca, b, bc, ab, c, ca, bc, ab, bc, ca});
                }
                outIdx = std::move(nextIdx);
            }
        }

    } // namespace Detail

    // -------------------------------------------------------------------------
    // 1. Voronoi-Planar Sculpted Cliff Boulder (sharp fracture planes + moss-top mask)
    // -------------------------------------------------------------------------
    inline MeshData buildCliffBoulder(uint32_t seed = 6001u,
                                      const glm::vec3& scale = glm::vec3(1.4f, 0.95f, 1.25f),
                                      LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);

        const int subdiv = (lod == LodLevel::LOD0) ? 3 : (lod == LodLevel::LOD1 ? 2 : 1);
        std::vector<glm::vec3> unitPos;
        std::vector<uint32_t> rawIdx;
        Detail::buildUnitIcosphere(unitPos, rawIdx, subdiv);

        // Generate 7-10 deterministic fracture planes to carve crisp natural facets
        struct CutPlane { glm::vec3 n; float d; };
        std::vector<CutPlane> planes;
        planes.reserve(9);
        for (int i = 0; i < 9; ++i) {
            const float z = rng.range(-0.6f, 0.95f);
            const float phi = rng.range(0.0f, kTwoPi);
            const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
            planes.push_back({glm::normalize(glm::vec3(r * std::cos(phi), z, r * std::sin(phi))),
                              rng.range(0.68f, 0.94f)});
        }

        std::vector<glm::vec3> sculpted(unitPos.size());
        for (size_t i = 0; i < unitPos.size(); ++i) {
            glm::vec3 dir = unitPos[i];
            float r = 1.0f;
            // Apply soft planar bevel cuts
            for (const auto& pl : planes) {
                const float proj = glm::dot(dir, pl.n);
                if (proj > pl.d) {
                    const float excess = proj - pl.d;
                    r -= excess * 0.58f;
                }
            }
            // Layered 3D ridged + fBm rock strata displacement
            const float macro = Math::fbm3(dir * 2.1f, 3, seed + 17u);
            const float ridge = 1.0f - std::abs(Math::noise3(dir * 4.5f, seed + 43u));
            r = std::max(0.45f, r + macro * 0.16f + (ridge - 0.5f) * 0.08f);

            glm::vec3 p = dir * r * scale;
            // Flatten underside slightly with grounded skirt so boulders seat cleanly on sloped hills
            if (p.y < -0.18f * scale.y) {
                p.y = -0.18f * scale.y + (p.y + 0.18f * scale.y) * 0.25f;
            }
            p.y += 0.30f * scale.y; // Lift center so base rests at y ~ 0
            sculpted[i] = p;
        }

        // Accumulate smooth normals, blending slightly toward face normal for crisp geological bevels
        std::vector<glm::vec3> smoothN(sculpted.size(), glm::vec3(0.0f));
        for (size_t i = 0; i < rawIdx.size(); i += 3) {
            const glm::vec3& p0 = sculpted[rawIdx[i]];
            const glm::vec3& p1 = sculpted[rawIdx[i + 1]];
            const glm::vec3& p2 = sculpted[rawIdx[i + 2]];
            glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
            const glm::vec3 centroid = (p0 + p1 + p2) * (1.0f / 3.0f) - glm::vec3(0.0f, 0.30f * scale.y, 0.0f);
            if (glm::dot(fn, centroid) < 0.0f) fn = -fn;
            smoothN[rawIdx[i]]     += fn;
            smoothN[rawIdx[i + 1]] += fn;
            smoothN[rawIdx[i + 2]] += fn;
        }
        for (auto& n : smoothN) {
            const float l = glm::length(n);
            n = (l > 1e-6f) ? (n / l) : glm::vec3(0.0f, 1.0f, 0.0f);
        }

        out.vertices.reserve(rawIdx.size());
        out.indices.reserve(rawIdx.size());
        for (size_t i = 0; i < rawIdx.size(); i += 3) {
            const uint32_t ia = rawIdx[i], ib = rawIdx[i + 1], ic = rawIdx[i + 2];
            const glm::vec3& p0 = sculpted[ia];
            const glm::vec3& p1 = sculpted[ib];
            const glm::vec3& p2 = sculpted[ic];

            glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
            if (glm::dot(fn, fn) < 1e-12f) continue;
            fn = glm::normalize(fn);
            const glm::vec3 outward = smoothN[ia] + smoothN[ib] + smoothN[ic];
            if (glm::dot(fn, outward) < 0.0f) fn = -fn;

            auto makeVert = [&](uint32_t idx, const glm::vec3& p) {
                const glm::vec3 n = glm::normalize(glm::mix(smoothN[idx], fn, 0.32f));
                // Subtle moss-top & ground-AO vertex color modulation
                const float topMoss = Math::smoothstep(0.45f, 0.85f, n.y);
                const float groundAo = Math::smoothstep(-0.10f, 0.55f, p.y / std::max(scale.y, 0.2f));
                const glm::vec3 col = glm::mix(glm::vec3(0.82f, 0.82f, 0.84f), glm::vec3(0.76f, 0.90f, 0.70f), topMoss * 0.45f)
                                    * (0.68f + 0.32f * groundAo);
                // Box/triplanar-friendly UV from dominant normal axis
                const glm::vec3 an = glm::abs(n);
                glm::vec2 uv;
                if (an.y >= an.x && an.y >= an.z)      uv = glm::vec2(p.x, p.z) * 0.55f;
                else if (an.x >= an.y && an.x >= an.z) uv = glm::vec2(p.z, p.y) * 0.55f;
                else                                   uv = glm::vec2(p.x, p.y) * 0.55f;
                return Lu::Vertex::Mesh{p, n, glm::vec4(col, 1.0f), uv};
            };

            const auto v0 = makeVert(ia, p0);
            const auto v1 = makeVert(ib, p1);
            const auto v2 = makeVert(ic, p2);
            Math::appendOrientedTri(out,
                v0.position, v0.normal, v0.color, v0.texCoord,
                v1.position, v1.normal, v1.color, v1.texCoord,
                v2.position, v2.normal, v2.color, v2.texCoord, fn);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 2. Ground Pebble Cluster (4-6 scattered small stones baked into 1 mesh)
    // -------------------------------------------------------------------------
    inline MeshData buildPebbleCluster(uint32_t seed = 6103u, LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);
        const int count = (lod == LodLevel::LOD0) ? 5 : 3;
        for (int i = 0; i < count; ++i) {
            const float a = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.4f, 0.4f);
            const float r = (i == 0) ? 0.0f : rng.range(0.18f, 0.46f);
            const glm::vec3 sc(rng.range(0.12f, 0.24f), rng.range(0.07f, 0.14f), rng.range(0.10f, 0.22f));
            MeshData stone = buildCliffBoulder(seed + static_cast<uint32_t>(i) * 41u, sc, LodLevel::LOD2);
            const glm::vec3 off(std::cos(a) * r, -0.02f, std::sin(a) * r);
            for (auto& v : stone.vertices) v.position += off;
            out.append(stone);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 3. Mossy Bent Fallen Log (fluted horizontal trunk with splintered ends)
    // -------------------------------------------------------------------------
    inline MeshData buildFallenLog(uint32_t seed = 6209u, float length = 3.8f, float radius = 0.28f,
                                   LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);
        const int segs  = (lod == LodLevel::LOD0) ? 10 : (lod == LodLevel::LOD1 ? 7 : 5);
        const int sides = (lod == LodLevel::LOD0) ? 10 : (lod == LodLevel::LOD1 ? 7 : 5);

        std::vector<BranchSpineNode> spine;
        spine.reserve(static_cast<size_t>(segs) + 1u);
        for (int i = 0; i <= segs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(segs);
            const float x = (t - 0.5f) * length;
            const float z = std::sin(t * kPi) * 0.22f;
            const float y = radius * 0.72f + std::sin(t * kPi * 1.4f) * 0.04f;
            const float r = radius * glm::mix(1.12f, 0.78f, t);
            spine.push_back(BranchSpineNode{{x, y, z}, {1.0f, 0.0f, 0.0f}, r, t * length, t});
        }
        for (size_t i = 0; i < spine.size(); ++i) {
            if (i == 0) spine[i].tangent = glm::normalize(spine[1].position - spine[0].position);
            else if (i + 1 == spine.size()) spine[i].tangent = glm::normalize(spine[i].position - spine[i - 1].position);
            else spine[i].tangent = glm::normalize(spine[i + 1].position - spine[i - 1].position);
        }

        SplineTube::TubeSculptParams tp{};
        tp.radialSides = sides;
        tp.capTip = true;
        tp.capBase = true;
        tp.rootFlareAmp = 0.28f;
        tp.rootButtressCount = 5;
        tp.rootButtressAmp = 0.16f;
        tp.barkNoiseAmp = 0.10f;
        tp.barkNoiseFreq = 3.2f;
        tp.noiseSeed = seed + 31u;
        tp.baseColor = glm::vec4(0.78f, 0.78f, 0.74f, 1.0f);
        tp.tipColor  = glm::vec4(0.86f, 0.88f, 0.80f, 1.0f);
        SplineTube::sweepBranchTube(out, nullptr, spine, tp);

        // Subtle moss tint on upward-facing log vertices
        for (auto& v : out.vertices) {
            const float moss = Math::smoothstep(0.45f, 0.88f, v.normal.y);
            v.color = glm::mix(v.color, glm::vec4(0.56f, 0.76f, 0.44f, 1.0f), moss * 0.45f);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 4. Weathered Ancient Runic Standing Stone (tapered chiseled basalt monolith)
    // -------------------------------------------------------------------------
    inline MeshData buildRuneStandingStone(uint32_t seed = 6311u, float height = 4.2f,
                                           LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        const int segs  = (lod == LodLevel::LOD0) ? 9 : 5;
        const int sides = (lod == LodLevel::LOD0) ? 7 : 5;

        std::vector<BranchSpineNode> spine;
        spine.reserve(static_cast<size_t>(segs) + 1u);
        for (int i = 0; i <= segs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(segs);
            const float y = -0.25f + t * (height + 0.25f);
            const float leanX = std::sin(t * kPi * 0.85f) * 0.14f;
            const float r = glm::mix(0.62f, 0.24f, std::pow(t, 1.15f));
            spine.push_back(BranchSpineNode{{leanX, y, 0.0f}, {0.0f, 1.0f, 0.0f}, r, t * height, t});
        }
        for (size_t i = 0; i < spine.size(); ++i) {
            if (i == 0) spine[i].tangent = glm::normalize(spine[1].position - spine[0].position);
            else if (i + 1 == spine.size()) spine[i].tangent = glm::normalize(spine[i].position - spine[i - 1].position);
            else spine[i].tangent = glm::normalize(spine[i + 1].position - spine[i - 1].position);
        }

        SplineTube::TubeSculptParams tp{};
        tp.radialSides = sides;
        tp.capTip = true;
        tp.capBase = false;
        tp.rootFlareAmp = 0.22f;
        tp.barkNoiseAmp = 0.11f;
        tp.barkNoiseFreq = 2.0f;
        tp.noiseSeed = seed + 53u;
        tp.baseColor = glm::vec4(0.74f, 0.78f, 0.80f, 1.0f);
        tp.tipColor  = glm::vec4(0.94f, 0.96f, 1.00f, 1.0f);
        SplineTube::sweepBranchTube(out, nullptr, spine, tp);

        // Flatten Z slightly so the monolith reads as a carved standing slab
        for (auto& v : out.vertices) {
            v.position.z *= 0.62f;
            v.normal = glm::normalize(glm::vec3(v.normal.x, v.normal.y, v.normal.z / 0.62f));
        }
        return out;
    }

} // namespace Rocks
} // namespace Flora
} // namespace Lu
