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

    enum class RockType : uint8_t {
        GraniteBoulder = 0,
        BasaltColumnCluster,
        SedimentarySlab,
        AlpineSlateShard,
        RiverCobble,
        TalusScree,
        CrystalOutcrop,
        StandingStoneRuin
    };

    struct RockDesc {
        RockType type{RockType::GraniteBoulder};
        glm::vec3 scale{1.4f, 0.95f, 1.25f};
        int fracturePlanes{10};
        float sharpCreaseBlend{0.48f};   // Blend toward face normal on sharp dihedral edges (>32 deg)
        float strataFrequency{2.4f};     // For SedimentarySlab
        float strataTerraceAmp{0.22f};
        float dipAngleDeg{28.0f};        // For AlpineSlateShard / tilted beds
        float mossAmount{0.48f};         // Upward-facing moss tint strength
        float wetnessLineY{0.22f};       // For RiverCobble waterline darkening
        glm::vec3 baseTint{0.82f, 0.82f, 0.84f};
        glm::vec3 mossTint{0.58f, 0.78f, 0.46f};
        glm::vec3 crystalTint{0.62f, 0.42f, 0.96f};
        bool encodeWeatheringMask{false}; // If true, v.color = (creviceAO, topMoss, edgeWear, strata) for triplanar shader
    };

    struct BasaltClusterDesc {
        int columnCount{12};
        float minHeight{1.0f};
        float maxHeight{4.2f};
        float hexRadius{0.34f};
        float clusterSpread{1.8f};
        float topFractureTilt{0.18f};
        glm::vec3 baseTint{0.42f, 0.44f, 0.48f};
        glm::vec3 mossTint{0.46f, 0.66f, 0.36f};
    };


    enum class RockType : uint8_t {
        GraniteBoulder = 0,
        BasaltColumnCluster,
        SedimentarySlab,
        AlpineSlateShard,
        RiverCobble,
        TalusScree,
        CrystalOutcrop,
        StandingStoneRuin
    };

    struct RockDesc {
        RockType type{RockType::GraniteBoulder};
        glm::vec3 scale{1.4f, 0.95f, 1.25f};
        int fracturePlanes{10};
        float sharpCreaseBlend{0.48f};   // Blend toward face normal on sharp dihedral edges (>32 deg)
        float strataFrequency{2.4f};     // For SedimentarySlab
        float strataTerraceAmp{0.22f};
        float dipAngleDeg{28.0f};        // For AlpineSlateShard / tilted beds
        float mossAmount{0.48f};         // Upward-facing moss tint strength
        float wetnessLineY{0.22f};       // For RiverCobble waterline darkening
        glm::vec3 baseTint{0.82f, 0.82f, 0.84f};
        glm::vec3 mossTint{0.58f, 0.78f, 0.46f};
        glm::vec3 crystalTint{0.62f, 0.42f, 0.96f};
        bool encodeWeatheringMask{false}; // If true, v.color = (creviceAO, topMoss, edgeWear, strata) for triplanar shader
    };

    struct BasaltClusterDesc {
        int columnCount{12};
        float minHeight{1.0f};
        float maxHeight{4.2f};
        float hexRadius{0.34f};
        float clusterSpread{1.8f};
        float topFractureTilt{0.18f};
        glm::vec3 baseTint{0.42f, 0.44f, 0.48f};
        glm::vec3 mossTint{0.46f, 0.66f, 0.36f};
    };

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

        // Emits a sculpted closed polyhedron with dihedral-aware sharp creases, crevice AO,
        // moss-top & convex edge-wear modulation, and seamless triplanar-friendly UVs.
        inline void finalizeSculptedRock(MeshData& out,
                                         const std::vector<glm::vec3>& sculpted,
                                         const std::vector<uint32_t>& rawIdx,
                                         const glm::vec3& centerRef,
                                         const glm::vec3& scale,
                                         const RockDesc& desc) {
            std::vector<glm::vec3> smoothN(sculpted.size(), glm::vec3(0.0f));
            for (size_t i = 0; i < rawIdx.size(); i += 3) {
                const glm::vec3& p0 = sculpted[rawIdx[i]];
                const glm::vec3& p1 = sculpted[rawIdx[i + 1]];
                const glm::vec3& p2 = sculpted[rawIdx[i + 2]];
                glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
                const glm::vec3 centroid = (p0 + p1 + p2) * (1.0f / 3.0f) - centerRef;
                if (glm::dot(fn, centroid) < 0.0f) fn = -fn;
                smoothN[rawIdx[i]]     += fn;
                smoothN[rawIdx[i + 1]] += fn;
                smoothN[rawIdx[i + 2]] += fn;
            }
            for (auto& n : smoothN) {
                const float l = glm::length(n);
                n = (l > 1e-6f) ? (n / l) : glm::vec3(0.0f, 1.0f, 0.0f);
            }
        // Emits a sculpted closed polyhedron with dihedral-aware sharp creases, crevice AO,
        // moss-top & convex edge-wear modulation, and seamless triplanar-friendly UVs.
        inline void finalizeSculptedRock(MeshData& out,
                                         const std::vector<glm::vec3>& sculpted,
                                         const std::vector<uint32_t>& rawIdx,
                                         const glm::vec3& centerRef,
                                         const glm::vec3& scale,
                                         const RockDesc& desc) {
            std::vector<glm::vec3> smoothN(sculpted.size(), glm::vec3(0.0f));
            for (size_t i = 0; i < rawIdx.size(); i += 3) {
                const glm::vec3& p0 = sculpted[rawIdx[i]];
                const glm::vec3& p1 = sculpted[rawIdx[i + 1]];
                const glm::vec3& p2 = sculpted[rawIdx[i + 2]];
                glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
                const glm::vec3 centroid = (p0 + p1 + p2) * (1.0f / 3.0f) - centerRef;
                if (glm::dot(fn, centroid) < 0.0f) fn = -fn;
                smoothN[rawIdx[i]]     += fn;
                smoothN[rawIdx[i + 1]] += fn;
                smoothN[rawIdx[i + 2]] += fn;
            }
            for (auto& n : smoothN) {
                const float l = glm::length(n);
                n = (l > 1e-6f) ? (n / l) : glm::vec3(0.0f, 1.0f, 0.0f);
            }

            // Estimate per-vertex radial curvature/convexity relative to average radius
            float avgDist = 0.0f;
            for (const auto& p : sculpted) avgDist += glm::length(p - centerRef);
            avgDist = std::max(avgDist / std::max(static_cast<float>(sculpted.size()), 1.0f), 0.1f);

            out.vertices.reserve(out.vertices.size() + rawIdx.size());
            out.indices.reserve(out.indices.size() + rawIdx.size());
            for (size_t i = 0; i < rawIdx.size(); i += 3) {
                const uint32_t ia = rawIdx[i], ib = rawIdx[i + 1], ic = rawIdx[i + 2];
                const glm::vec3& p0 = sculpted[ia];
                const glm::vec3& p1 = sculpted[ib];
                const glm::vec3& p2 = sculpted[ic];
            // Estimate per-vertex radial curvature/convexity relative to average radius
            float avgDist = 0.0f;
            for (const auto& p : sculpted) avgDist += glm::length(p - centerRef);
            avgDist = std::max(avgDist / std::max(static_cast<float>(sculpted.size()), 1.0f), 0.1f);

            out.vertices.reserve(out.vertices.size() + rawIdx.size());
            out.indices.reserve(out.indices.size() + rawIdx.size());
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
                glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
                if (glm::dot(fn, fn) < 1e-12f) continue;
                fn = glm::normalize(fn);
                const glm::vec3 outward = smoothN[ia] + smoothN[ib] + smoothN[ic];
                if (glm::dot(fn, outward) < 0.0f) fn = -fn;

                auto makeVert = [&](uint32_t idx, const glm::vec3& p) {
                    // Dihedral-aware crisp crease: sharp facets (>32 deg from smoothN) snap crisply toward fn
                    const float cosDihedral = std::clamp(glm::dot(smoothN[idx], fn), -1.0f, 1.0f);
                    const float creaseFactor = Math::smoothstep(0.92f, 0.72f, cosDihedral);
                    const float nBlend = std::clamp(desc.sharpCreaseBlend * (0.45f + 0.55f * creaseFactor), 0.0f, 0.92f);
                    const glm::vec3 n = glm::normalize(glm::mix(smoothN[idx], fn, nBlend));

                    const float relR = glm::length(p - centerRef) / avgDist;
                    const float creviceAo = std::clamp(0.55f + 0.45f * Math::smoothstep(0.68f, 1.10f, relR), 0.30f, 1.0f);
                    const float groundAo  = Math::smoothstep(-0.12f, 0.55f, p.y / std::max(scale.y, 0.2f));
                    const float combinedAo = std::clamp(creviceAo * (0.72f + 0.28f * groundAo), 0.30f, 1.0f);
                    const float topMoss   = Math::smoothstep(0.48f, 0.86f, n.y) * desc.mossAmount;
                    const float edgeWear  = Math::smoothstep(0.82f, 0.62f, cosDihedral) * Math::smoothstep(0.92f, 1.18f, relR);
                    const float strata    = 0.5f + 0.5f * std::sin(p.y * desc.strataFrequency * kTwoPi);

                    glm::vec4 vCol;
                    if (desc.encodeWeatheringMask) {
                        vCol = glm::vec4(combinedAo, topMoss, edgeWear, strata);
                    } else {
                        glm::vec3 col = glm::mix(desc.baseTint, desc.mossTint, topMoss);
                        col = glm::mix(col, col * 1.16f + glm::vec3(0.05f), edgeWear * 0.45f);
                        col *= combinedAo;
                        vCol = glm::vec4(col, 1.0f);
                    }

                    const glm::vec3 an = glm::abs(n);
                    glm::vec2 uv;
                    if (an.y >= an.x && an.y >= an.z)      uv = glm::vec2(p.x, p.z) * 0.55f;
                    else if (an.x >= an.y && an.x >= an.z) uv = glm::vec2(p.z, p.y) * 0.55f;
                    else                                   uv = glm::vec2(p.x, p.y) * 0.55f;
                    return Lu::Vertex::Mesh{p, n, vCol, uv};
                };
                auto makeVert = [&](uint32_t idx, const glm::vec3& p) {
                    // Dihedral-aware crisp crease: sharp facets (>32 deg from smoothN) snap crisply toward fn
                    const float cosDihedral = std::clamp(glm::dot(smoothN[idx], fn), -1.0f, 1.0f);
                    const float creaseFactor = Math::smoothstep(0.92f, 0.72f, cosDihedral);
                    const float nBlend = std::clamp(desc.sharpCreaseBlend * (0.45f + 0.55f * creaseFactor), 0.0f, 0.92f);
                    const glm::vec3 n = glm::normalize(glm::mix(smoothN[idx], fn, nBlend));

                    const float relR = glm::length(p - centerRef) / avgDist;
                    const float creviceAo = std::clamp(0.55f + 0.45f * Math::smoothstep(0.68f, 1.10f, relR), 0.30f, 1.0f);
                    const float groundAo  = Math::smoothstep(-0.12f, 0.55f, p.y / std::max(scale.y, 0.2f));
                    const float combinedAo = std::clamp(creviceAo * (0.72f + 0.28f * groundAo), 0.30f, 1.0f);
                    const float topMoss   = Math::smoothstep(0.48f, 0.86f, n.y) * desc.mossAmount;
                    const float edgeWear  = Math::smoothstep(0.82f, 0.62f, cosDihedral) * Math::smoothstep(0.92f, 1.18f, relR);
                    const float strata    = 0.5f + 0.5f * std::sin(p.y * desc.strataFrequency * kTwoPi);

                    glm::vec4 vCol;
                    if (desc.encodeWeatheringMask) {
                        vCol = glm::vec4(combinedAo, topMoss, edgeWear, strata);
                    } else {
                        glm::vec3 col = glm::mix(desc.baseTint, desc.mossTint, topMoss);
                        col = glm::mix(col, col * 1.16f + glm::vec3(0.05f), edgeWear * 0.45f);
                        col *= combinedAo;
                        vCol = glm::vec4(col, 1.0f);
                    }

                    const glm::vec3 an = glm::abs(n);
                    glm::vec2 uv;
                    if (an.y >= an.x && an.y >= an.z)      uv = glm::vec2(p.x, p.z) * 0.55f;
                    else if (an.x >= an.y && an.x >= an.z) uv = glm::vec2(p.z, p.y) * 0.55f;
                    else                                   uv = glm::vec2(p.x, p.y) * 0.55f;
                    return Lu::Vertex::Mesh{p, n, vCol, uv};
                };

                const auto v0 = makeVert(ia, p0);
                const auto v1 = makeVert(ib, p1);
                const auto v2 = makeVert(ic, p2);
                Math::appendOrientedTri(out,
                    v0.position, v0.normal, v0.color, v0.texCoord,
                    v1.position, v1.normal, v1.color, v1.texCoord,
                    v2.position, v2.normal, v2.color, v2.texCoord, fn);
            }
        }

        // Helper: emits a single watertight polygonal prism column (used for Basalt & Crystals)
        inline void appendPrismColumn(MeshData& out,
                                      const glm::vec3& basePos,
                                      const glm::vec3& axisDir,
                                      int sides,
                                      float baseRadius,
                                      float topRadius,
                                      float height,
                                      float tipPointHeight,
                                      const glm::vec3& topTiltVec,
                                      const glm::vec3& sideColor,
                                      const glm::vec3& topColor,
                                      float noiseAmp,
                                      uint32_t seed) {
            const glm::vec3 A = glm::normalize(axisDir);
            const glm::vec3 ref = (std::abs(A.y) < 0.92f) ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
            const glm::vec3 U = glm::normalize(glm::cross(ref, A));
            const glm::vec3 V = glm::normalize(glm::cross(A, U));

            const int N = std::max(sides, 3);
            std::vector<glm::vec3> botRing(N), topRing(N);
            for (int i = 0; i < N; ++i) {
                const float ang = (static_cast<float>(i) / static_cast<float>(N)) * kTwoPi;
                const glm::vec3 rad = std::cos(ang) * U + std::sin(ang) * V;
                const float nB = 1.0f + noiseAmp * Math::noise3(rad * 2.3f + basePos, seed + 11u);
                const float nT = 1.0f + noiseAmp * Math::noise3(rad * 2.3f + basePos + A * height, seed + 29u);
                botRing[i] = basePos + rad * (baseRadius * nB);
                const float tiltOff = glm::dot(rad, topTiltVec) * topRadius;
                topRing[i] = basePos + A * (height + tiltOff) + rad * (topRadius * nT);
            }

            // Crisp flat-faceted prism sides (each face has its own crisp normal!)
            for (int i = 0; i < N; ++i) {
                const int j = (i + 1) % N;
                const glm::vec3& b0 = botRing[i];
                const glm::vec3& b1 = botRing[j];
                const glm::vec3& t0 = topRing[i];
                const glm::vec3& t1 = topRing[j];
                glm::vec3 fn = glm::cross(b1 - b0, t0 - b0);
                if (glm::dot(fn, fn) < 1e-12f) continue;
                fn = glm::normalize(fn);
                const glm::vec3 outHint = (b0 + b1 + t0 + t1) * 0.25f - (basePos + A * (height * 0.5f));
                if (glm::dot(fn, outHint) < 0.0f) fn = -fn;

                const glm::vec4 cBot(sideColor * 0.72f, 1.0f);
                const glm::vec4 cTop(sideColor * 1.04f, 1.0f);
                const float u0 = static_cast<float>(i) / static_cast<float>(N);
                const float u1 = static_cast<float>(i + 1) / static_cast<float>(N);
                Math::appendOrientedTri(out, b0, fn, cBot, {u0, 0.0f}, b1, fn, cBot, {u1, 0.0f}, t0, fn, cTop, {u0, height * 0.5f}, fn);
                Math::appendOrientedTri(out, b1, fn, cBot, {u1, 0.0f}, t1, fn, cTop, {u1, height * 0.5f}, t0, fn, cTop, {u0, height * 0.5f}, fn);
            }

            // Top cap (either flat stepped fracture top or pointed crystal termination)
            glm::vec3 topCenter(0.0f);
            for (const auto& p : topRing) topCenter += p;
            topCenter /= static_cast<float>(N);
            topCenter += A * tipPointHeight;

            for (int i = 0; i < N; ++i) {
                const int j = (i + 1) % N;
                glm::vec3 fn = glm::cross(topRing[j] - topRing[i], topCenter - topRing[i]);
                if (glm::dot(fn, fn) < 1e-12f) continue;
                fn = glm::normalize(fn);
                if (glm::dot(fn, A) < 0.0f) fn = -fn;
                const glm::vec4 cTop(topColor, 1.0f);
                const glm::vec4 cTip(topColor * 1.12f, 1.0f);
                Math::appendOrientedTri(out,
                    topRing[i], fn, cTop, {0.0f, 0.0f},
                    topRing[j], fn, cTop, {1.0f, 0.0f},
                    topCenter,  fn, cTip, {0.5f, 1.0f}, fn);
            }

            // Watertight bottom cap
            for (int i = 0; i < N; ++i) {
                const int j = (i + 1) % N;
                const glm::vec4 cBot(sideColor * 0.65f, 1.0f);
                Math::appendOrientedTri(out,
                    botRing[i], -A, cBot, {0.0f, 0.0f},
                    botRing[j], -A, cBot, {1.0f, 0.0f},
                    basePos,    -A, cBot, {0.5f, 0.5f}, -A);
            }
        }

    } // namespace Detail

    // -------------------------------------------------------------------------
    // 1. Voronoi-Planar Crisp Fractured Granite Boulder (also powers buildCliffBoulder)
    // -------------------------------------------------------------------------
    inline MeshData buildGraniteBoulder(const RockDesc& desc, uint32_t seed = 6001u, LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);

        const int subdiv = (lod == LodLevel::LOD0) ? 3 : (lod == LodLevel::LOD1 ? 2 : 1);
        std::vector<glm::vec3> unitPos;
        std::vector<uint32_t> rawIdx;
        Detail::buildUnitIcosphere(unitPos, rawIdx, subdiv);

        // True half-space planar cleavage (min(r, d / dot(dir, n))) creates crisp flat facets & sharp ridges!
        struct CutPlane { glm::vec3 n; float d; };
        const int planeCount = std::clamp(desc.fracturePlanes, 5, 18);
        std::vector<CutPlane> planes;
        planes.reserve(static_cast<size_t>(planeCount));
        for (int i = 0; i < planeCount; ++i) {
            const float z = rng.range(-0.65f, 0.95f);
            const float phi = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.35f, 0.35f);
            const float rr = std::sqrt(std::max(0.0f, 1.0f - z * z));
            planes.push_back({glm::normalize(glm::vec3(rr * std::cos(phi), z, rr * std::sin(phi))),
                              rng.range(0.64f, 0.90f)});
        }

        std::vector<glm::vec3> sculpted(unitPos.size());
        for (size_t i = 0; i < unitPos.size(); ++i) {
            const glm::vec3 dir = unitPos[i];
            float r = 1.08f;
            for (const auto& pl : planes) {
                const float proj = glm::dot(dir, pl.n);
                if (proj > 0.15f) {
                    const float planeR = pl.d / proj;
                    // Smooth-min blend with tiny bevel radius (0.04) keeps facets crisp without razor aliasing
                    const float h = std::clamp(0.5f + 0.5f * (r - planeR) / 0.05f, 0.0f, 1.0f);
                    r = glm::mix(r, planeR, h) - 0.05f * h * (1.0f - h);
                }
            }
            const float macro = Math::fbm3(dir * 2.2f, 3, seed + 17u);
            const float ridge = 1.0f - std::abs(Math::noise3(dir * 4.8f, seed + 43u));
            r = std::max(0.42f, r + macro * 0.14f + (ridge - 0.5f) * 0.07f);

            glm::vec3 p = dir * r * desc.scale;
            if (p.y < -0.18f * desc.scale.y) {
                p.y = -0.18f * desc.scale.y + (p.y + 0.18f * desc.scale.y) * 0.22f;
            }
            p.y += 0.28f * desc.scale.y;
            sculpted[i] = p;
        }

        Detail::finalizeSculptedRock(out, sculpted, rawIdx, glm::vec3(0.0f, 0.28f * desc.scale.y, 0.0f), desc.scale, desc);
        return out;
    }

    // Backward-compatible wrapper used by existing examples & tests
    inline MeshData buildCliffBoulder(uint32_t seed = 6001u,
                                      const glm::vec3& scale = glm::vec3(1.4f, 0.95f, 1.25f),
                                      LodLevel lod = LodLevel::LOD0) {
        RockDesc d{};
        d.type = RockType::GraniteBoulder;
        d.scale = scale;
        return buildGraniteBoulder(d, seed, lod);
    }

    // -------------------------------------------------------------------------
    // 2. Columnar Basalt Cluster (Hexagonal/Pentagonal prism stacks, Giant's Causeway style)
    // -------------------------------------------------------------------------
    inline MeshData buildBasaltColumnCluster(const BasaltClusterDesc& desc = {},
                                             uint32_t seed = 6401u,
                                             LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);
        const int count = (lod == LodLevel::LOD0) ? desc.columnCount
                        : (lod == LodLevel::LOD1 ? std::max(4, desc.columnCount * 2 / 3) : std::max(3, desc.columnCount / 2));

        // Pack columns on a jittered hexagonal lattice so joints interlock tightly
        const float spacing = desc.hexRadius * 1.72f;
        std::vector<glm::vec2> centers;
        centers.reserve(static_cast<size_t>(count));
        centers.push_back({0.0f, 0.0f});
        int ring = 1;
        while (static_cast<int>(centers.size()) < count) {
            const int ringPts = 6 * ring;
            for (int k = 0; k < ringPts && static_cast<int>(centers.size()) < count; ++k) {
                const float a = (static_cast<float>(k) / static_cast<float>(ringPts)) * kTwoPi;
                const float rr = spacing * static_cast<float>(ring) + rng.range(-0.04f, 0.04f);
                centers.push_back({std::cos(a) * rr, std::sin(a) * rr});
            }
            ++ring;
        }

        const float maxDist = std::max(spacing * static_cast<float>(ring), 0.5f);
        for (size_t i = 0; i < centers.size(); ++i) {
            const float distFrac = glm::length(centers[i]) / maxDist;
            const float hBase = glm::mix(desc.maxHeight, desc.minHeight, std::pow(distFrac, 0.85f));
            const float h = std::max(0.45f, hBase * rng.range(0.76f, 1.16f));
            const int sides = (lod == LodLevel::LOD2) ? 5 : rng.rangeInt(5, 7);
            const float tiltA = rng.range(0.0f, kTwoPi);
            const glm::vec3 tiltVec(std::cos(tiltA) * desc.topFractureTilt, 0.0f, std::sin(tiltA) * desc.topFractureTilt);
            const float toneVar = rng.range(0.86f, 1.12f);
            const glm::vec3 sideCol = desc.baseTint * toneVar;
            const glm::vec3 topCol  = glm::mix(sideCol * 1.12f, desc.mossTint, 0.35f * (1.0f - distFrac * 0.4f));

            Detail::appendPrismColumn(
                out,
                glm::vec3(centers[i].x, -0.35f, centers[i].y),
                glm::normalize(glm::vec3(rng.range(-0.03f, 0.03f), 1.0f, rng.range(-0.03f, 0.03f))),
                sides,
                desc.hexRadius * rng.range(0.92f, 1.06f),
                desc.hexRadius * rng.range(0.90f, 1.04f),
                h + 0.35f,
                0.0f,
                tiltVec,
                sideCol,
                topCol,
                0.04f,
                seed + static_cast<uint32_t>(i) * 31u);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 3. Stratified Sedimentary Slab (Crisp angular fractured sandstone/limestone blocks
    //    with sharp stepped horizontal bedding ledges — zero melted/sine-wave look!)
    // -------------------------------------------------------------------------
    inline MeshData buildSedimentarySlab(const RockDesc& desc, uint32_t seed = 6501u, LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);
        const int subdiv = (lod == LodLevel::LOD0) ? 3 : (lod == LodLevel::LOD1 ? 2 : 1);
        std::vector<glm::vec3> unitPos;
        std::vector<uint32_t> rawIdx;
        Detail::buildUnitIcosphere(unitPos, rawIdx, subdiv);

        const float dipRad = glm::radians(desc.dipAngleDeg * 0.25f);
        const glm::vec3 bedNormal = glm::normalize(glm::vec3(std::sin(dipRad), std::cos(dipRad), 0.0f));

        // 7 crisp vertical/steeply-angled fracture planes cleave the slab into sharp angular rock sides
        struct SidePlane { glm::vec3 n; float d; };
        std::vector<SidePlane> sidePlanes;
        sidePlanes.reserve(8);
        for (int i = 0; i < 7; ++i) {
            const float phi = static_cast<float>(i) * (kTwoPi / 7.0f) + rng.range(-0.22f, 0.22f);
            const float tiltY = rng.range(-0.18f, 0.24f);
            sidePlanes.push_back({glm::normalize(glm::vec3(std::cos(phi), tiltY, std::sin(phi))),
                                  rng.range(0.72f, 0.92f)});
        }
        // Flat top & bottom cleavage planes
        sidePlanes.push_back({glm::normalize(bedNormal),  0.74f});
        sidePlanes.push_back({glm::normalize(-bedNormal), 0.56f});

        std::vector<glm::vec3> sculpted(unitPos.size());
        for (size_t i = 0; i < unitPos.size(); ++i) {
            const glm::vec3 dir = unitPos[i];
            float r = 1.15f;
            for (const auto& pl : sidePlanes) {
                const float proj = glm::dot(dir, pl.n);
                if (proj > 0.12f) {
                    const float planeR = pl.d / proj;
                    const float h = std::clamp(0.5f + 0.5f * (r - planeR) / 0.035f, 0.0f, 1.0f);
                    r = glm::mix(r, planeR, h) - 0.035f * h * (1.0f - h);
                }
            }

            glm::vec3 p = dir * r * desc.scale;

            // Sharp stepped bedding strata (discrete ledges + recessed thin crack bands, NOT sine waves!)
            const float bedCoord = glm::dot(p, bedNormal) * desc.strataFrequency;
            const float layerIdx = std::floor(bedCoord);
            const float frac     = bedCoord - layerIdx;
            // Deterministic per-layer overhang/setback offset so each rock stratum steps crisply
            const float layerHash = Math::noise3(glm::vec3(layerIdx * 3.7f, 1.3f, 2.9f), seed + 17u);
            const float ledgeStep = layerHash * desc.strataTerraceAmp * 0.72f;
            // Thin recessed horizontal bedding-plane crack at frac near 0
            const float crackNotch = (1.0f - Math::smoothstep(0.0f, 0.14f, frac)) * (1.0f - Math::smoothstep(0.86f, 1.0f, 1.0f - frac));
            const float angularChip = (1.0f - std::abs(Math::noise3(p * 2.2f, seed + 41u)) - 0.5f) * 0.08f;

            const float horizScale = std::max(0.58f, 1.0f + ledgeStep - crackNotch * 0.09f + angularChip);
            p.x *= horizScale;
            p.z *= horizScale;

            // Grounded flat bottom
            if (p.y < -0.22f * desc.scale.y) {
                p.y = -0.22f * desc.scale.y + (p.y + 0.22f * desc.scale.y) * 0.15f;
            }
            p.y += 0.28f * desc.scale.y;
            sculpted[i] = p;
        }

        RockDesc sd = desc;
        sd.sharpCreaseBlend = std::max(desc.sharpCreaseBlend, 0.78f); // Crisp angular stone facets
        Detail::finalizeSculptedRock(out, sculpted, rawIdx, glm::vec3(0.0f, 0.28f * desc.scale.y, 0.0f), desc.scale, sd);
        return out;
    }

    // -------------------------------------------------------------------------
    // 4. Sharp Alpine Slate / Shale Shard Cluster (angled cleavage plates)
    // -------------------------------------------------------------------------
    inline MeshData buildAlpineSlateShard(const RockDesc& desc, uint32_t seed = 6601u, LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);
        const int plateCount = (lod == LodLevel::LOD0) ? 5 : (lod == LodLevel::LOD1 ? 3 : 2);
        const float dipRad = glm::radians(desc.dipAngleDeg);
        const glm::vec3 dipDir = glm::normalize(glm::vec3(std::sin(dipRad), std::cos(dipRad), 0.15f));

        for (int p = 0; p < plateCount; ++p) {
            const float frac = static_cast<float>(p) / static_cast<float>(std::max(plateCount, 1));
            const float h = desc.scale.y * rng.range(0.75f, 1.35f) * (1.0f - 0.25f * frac);
            const float w = desc.scale.x * rng.range(0.42f, 0.72f);
            const float offA = static_cast<float>(p) * kGoldenAngleRad;
            const float offR = (p == 0) ? 0.0f : rng.range(0.18f, 0.52f) * desc.scale.x;

            MeshData plate{};
            Detail::appendPrismColumn(
                plate,
                glm::vec3(std::cos(offA) * offR, -0.25f, std::sin(offA) * offR),
                glm::normalize(dipDir + glm::vec3(rng.range(-0.12f, 0.12f), 0.0f, rng.range(-0.12f, 0.12f))),
                5,
                w * 0.52f,
                w * rng.range(0.22f, 0.36f),
                h + 0.25f,
                h * 0.18f,
                glm::vec3(0.25f, 0.0f, 0.10f),
                desc.baseTint * glm::vec3(0.74f, 0.78f, 0.84f) * rng.range(0.88f, 1.08f),
                desc.baseTint * glm::vec3(0.84f, 0.88f, 0.94f),
                0.10f,
                seed + static_cast<uint32_t>(p) * 47u);

            // Flatten along local Z to produce crisp thin slate cleavage blades
            for (auto& v : plate.vertices) {
                v.position.z *= 0.34f;
                v.normal = glm::normalize(glm::vec3(v.normal.x, v.normal.y, v.normal.z / 0.34f));
            }
            out.append(plate);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 5. Water-Worn River Cobble / Stream Boulder (smooth ellipsoidal + waterline)
    // -------------------------------------------------------------------------
    inline MeshData buildRiverCobble(const RockDesc& desc, uint32_t seed = 6701u, LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        const int subdiv = (lod == LodLevel::LOD0) ? 3 : (lod == LodLevel::LOD1 ? 2 : 1);
        std::vector<glm::vec3> unitPos;
        std::vector<uint32_t> rawIdx;
        Detail::buildUnitIcosphere(unitPos, rawIdx, subdiv);

        std::vector<glm::vec3> sculpted(unitPos.size());
        for (size_t i = 0; i < unitPos.size(); ++i) {
            const glm::vec3 dir = unitPos[i];
            const float smoothN = Math::fbm3(dir * 1.45f, 2, seed + 59u);
            const float r = std::max(0.68f, 1.0f + smoothN * 0.12f);
            glm::vec3 p = dir * r * glm::vec3(desc.scale.x, desc.scale.y * 0.68f, desc.scale.z);
            if (p.y < -0.15f * desc.scale.y) p.y = -0.15f * desc.scale.y + (p.y + 0.15f * desc.scale.y) * 0.25f;
            p.y += 0.22f * desc.scale.y;
            sculpted[i] = p;
        }

        RockDesc rc = desc;
        rc.sharpCreaseBlend = 0.08f; // Very smooth water-polished normals
        rc.mossAmount = desc.mossAmount * 0.35f;
        Detail::finalizeSculptedRock(out, sculpted, rawIdx, glm::vec3(0.0f, 0.22f * desc.scale.y, 0.0f), desc.scale, rc);

        // Darken wet waterline near base of stream cobbles
        if (!desc.encodeWeatheringMask && desc.wetnessLineY > 0.01f) {
            for (auto& v : out.vertices) {
                const float wet = 1.0f - Math::smoothstep(0.0f, desc.wetnessLineY, v.position.y);
                v.color = glm::mix(v.color, v.color * glm::vec4(0.54f, 0.56f, 0.60f, 1.0f), wet * 0.72f);
            }
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 6. Talus & Scree Debris Pile (size-sorted angular fragments for cliff bases)
    // -------------------------------------------------------------------------
    inline MeshData buildTalusScree(float radius = 3.0f,
                                    int fragmentCount = 18,
                                    RockType fragmentType = RockType::GraniteBoulder,
                                    uint32_t seed = 6801u,
                                    LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);
        const int count = (lod == LodLevel::LOD0) ? fragmentCount
                        : (lod == LodLevel::LOD1 ? std::max(6, fragmentCount / 2) : std::max(4, fragmentCount / 3));

        for (int i = 0; i < count; ++i) {
            const float f = static_cast<float>(i) / static_cast<float>(std::max(count - 1, 1));
            const float a = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.35f, 0.35f);
            // Larger fragments settle farther out at toe; finer rubble piles closer/higher
            const float dist = std::sqrt(f) * radius * rng.range(0.75f, 1.05f);
            const float sz = glm::mix(0.20f, 0.58f, std::pow(f, 0.7f)) * rng.range(0.75f, 1.25f);

            RockDesc fd{};
            fd.type = fragmentType;
            fd.scale = glm::vec3(sz * rng.range(0.85f, 1.30f), sz * rng.range(0.55f, 0.90f), sz * rng.range(0.80f, 1.25f));
            fd.mossAmount = 0.25f;
            MeshData frag = (fragmentType == RockType::SedimentarySlab)
                ? buildSedimentarySlab(fd, seed + static_cast<uint32_t>(i) * 43u, LodLevel::LOD2)
                : buildGraniteBoulder(fd, seed + static_cast<uint32_t>(i) * 43u, LodLevel::LOD2);

            const float moundY = (1.0f - std::clamp(dist / std::max(radius, 0.5f), 0.0f, 1.0f)) * (radius * 0.22f);
            const glm::vec3 off(std::cos(a) * dist, moundY - 0.06f, std::sin(a) * dist);
            const float yaw = rng.range(0.0f, kTwoPi);
            const float cY = std::cos(yaw), sY = std::sin(yaw);
            for (auto& v : frag.vertices) {
                const glm::vec3 rp(v.position.x * cY - v.position.z * sY, v.position.y, v.position.x * sY + v.position.z * cY);
                const glm::vec3 rn(v.normal.x * cY - v.normal.z * sY, v.normal.y, v.normal.x * sY + v.normal.z * cY);
                v.position = rp + off;
                v.normal = glm::normalize(rn);
            }
            out.append(frag);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 7. Crystalline / Mineral Outcrop (hexagonal quartz/amethyst spires in host rock)
    // -------------------------------------------------------------------------
    inline MeshData buildCrystalOutcrop(const RockDesc& desc, uint32_t seed = 6901u, LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        Math::Rng rng(seed);

        // Fractured host rock base
        RockDesc hostDesc = desc;
        hostDesc.scale = glm::vec3(desc.scale.x * 0.85f, desc.scale.y * 0.48f, desc.scale.z * 0.85f);
        hostDesc.baseTint = glm::vec3(0.42f, 0.44f, 0.48f);
        hostDesc.mossAmount = 0.20f;
        out.append(buildGraniteBoulder(hostDesc, seed + 5u, lod == LodLevel::LOD0 ? LodLevel::LOD1 : LodLevel::LOD2));

        // Radiating hexagonal crystal spires
        const int spireCount = (lod == LodLevel::LOD0) ? 7 : (lod == LodLevel::LOD1 ? 5 : 3);
        for (int i = 0; i < spireCount; ++i) {
            const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.25f, 0.25f);
            const float tilt = (i == 0) ? rng.range(0.05f, 0.18f) : rng.range(0.28f, 0.68f);
            const glm::vec3 dir = glm::normalize(glm::vec3(std::cos(yaw) * tilt, 1.0f, std::sin(yaw) * tilt));
            const float h = desc.scale.y * ((i == 0) ? rng.range(1.15f, 1.45f) : rng.range(0.55f, 1.05f));
            const float r = desc.scale.x * ((i == 0) ? 0.16f : rng.range(0.08f, 0.13f));
            const glm::vec3 basePos(std::cos(yaw) * desc.scale.x * (i == 0 ? 0.04f : 0.22f),
                                    desc.scale.y * 0.16f,
                                    std::sin(yaw) * desc.scale.z * (i == 0 ? 0.04f : 0.22f));

            Detail::appendPrismColumn(
                out, basePos, dir, 6, r, r * 0.94f, h, h * 0.26f,
                glm::vec3(0.0f),
                desc.crystalTint * rng.range(0.85f, 1.05f),
                glm::mix(desc.crystalTint, glm::vec3(1.0f), 0.38f),
                0.01f,
                seed + static_cast<uint32_t>(i) * 53u);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 8. Ground Pebble Cluster (4-6 scattered small stones baked into 1 mesh)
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
    // 9. Mossy Bent Fallen Log (fluted horizontal trunk with splintered ends)
    // -------------------------------------------------------------------------
    inline MeshData buildFallenLog(uint32_t seed = 6209u, float length = 3.8f, float radius = 0.28f,
                                   LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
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
        tp.adaptiveSubdiv = false;
        tp.rootFlareAmp = 0.28f;
        tp.rootButtressCount = 5;
        tp.rootButtressAmp = 0.16f;
        tp.barkNoiseAmp = 0.10f;
        tp.barkNoiseFreq = 3.2f;
        tp.noiseSeed = seed + 31u;
        tp.baseColor = glm::vec4(0.78f, 0.78f, 0.74f, 1.0f);
        tp.tipColor  = glm::vec4(0.86f, 0.88f, 0.80f, 1.0f);
        SplineTube::sweepBranchTube(out, nullptr, spine, tp);

        for (auto& v : out.vertices) {
            const float moss = Math::smoothstep(0.45f, 0.88f, v.normal.y);
            v.color = glm::mix(v.color, glm::vec4(0.56f, 0.76f, 0.44f, 1.0f), moss * 0.45f);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // 10. Weathered Ancient Runic Standing Stone & Mossy Dolmen Ruin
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
            const float y = -0.35f + t * (height + 0.35f);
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
        tp.capBase = true;
        tp.adaptiveSubdiv = false;
        tp.rootFlareAmp = 0.22f;
        tp.barkNoiseAmp = 0.11f;
        tp.barkNoiseFreq = 2.0f;
        tp.noiseSeed = seed + 53u;
        tp.baseColor = glm::vec4(0.74f, 0.78f, 0.80f, 1.0f);
        tp.tipColor  = glm::vec4(0.94f, 0.96f, 1.00f, 1.0f);
        SplineTube::sweepBranchTube(out, nullptr, spine, tp);

        for (auto& v : out.vertices) {
            v.position.z *= 0.62f;
            v.normal = glm::normalize(glm::vec3(v.normal.x, v.normal.y, v.normal.z / 0.62f));
        }
        return out;
    }

    // Ancient Mossy Dolmen / Megalithic Portal Ruin (2 weathered pillars + tilted capstone slab)
    inline MeshData buildDolmenRuin(uint32_t seed = 6391u, float span = 2.8f, float height = 3.2f,
                                    LodLevel lod = LodLevel::LOD0) {
        MeshData out{};
        MeshData leftPillar  = buildRuneStandingStone(seed + 1u, height, lod);
        MeshData rightPillar = buildRuneStandingStone(seed + 2u, height * 0.96f, lod);
        for (auto& v : leftPillar.vertices)  v.position.x -= span * 0.5f;
        for (auto& v : rightPillar.vertices) v.position.x += span * 0.5f;
        out.append(leftPillar);
        out.append(rightPillar);

        RockDesc capDesc{};
        capDesc.type = RockType::SedimentarySlab;
        capDesc.scale = glm::vec3(span * 0.92f, 0.52f, 1.25f);
        capDesc.mossAmount = 0.65f;
        capDesc.baseTint = glm::vec3(0.74f, 0.76f, 0.78f);
        MeshData capstone = buildSedimentarySlab(capDesc, seed + 3u, lod);
        for (auto& v : capstone.vertices) {
            v.position.y += height - 0.18f;
        }
        out.append(capstone);
        return out;
    }

    // Unified factory dispatching all 8 RockType families
    inline MeshData buildRock(const RockDesc& desc, uint32_t seed = 6001u, LodLevel lod = LodLevel::LOD0) {
        switch (desc.type) {
            case RockType::GraniteBoulder:      return buildGraniteBoulder(desc, seed, lod);
            case RockType::BasaltColumnCluster: {
                BasaltClusterDesc b{};
                b.maxHeight = std::max(1.2f, desc.scale.y * 2.2f);
                b.hexRadius = std::max(0.18f, desc.scale.x * 0.24f);
                return buildBasaltColumnCluster(b, seed, lod);
            }
            case RockType::SedimentarySlab:     return buildSedimentarySlab(desc, seed, lod);
            case RockType::AlpineSlateShard:    return buildAlpineSlateShard(desc, seed, lod);
            case RockType::RiverCobble:         return buildRiverCobble(desc, seed, lod);
            case RockType::TalusScree:          return buildTalusScree(std::max(desc.scale.x, desc.scale.z) * 1.8f, 18, RockType::GraniteBoulder, seed, lod);
            case RockType::CrystalOutcrop:      return buildCrystalOutcrop(desc, seed, lod);
            case RockType::StandingStoneRuin:   return buildDolmenRuin(seed, desc.scale.x * 1.8f, desc.scale.y * 2.4f, lod);
        }
        return buildGraniteBoulder(desc, seed, lod);
    }

} // namespace Rocks
} // namespace Flora
} // namespace Lu
