#pragma once

#include "FloraTypes.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Flora {
namespace FoliageCards {

    struct CardParams {
        float width{0.75f};
        float length{0.95f};
        float archBend{0.22f};         // Longitudinal arch/droop along card length
        float vFoldDepth{0.10f};       // Transverse V-fold / cupping for 3D volume
        int subdivU{2};                // Across width (2 => 3 verts across, captures V-fold)
        int subdivV{2};                // Along length (2 => 3 verts along, captures arch)
        bool emitBackface{false};      // False for VK_CULL_MODE_NONE two-sided foliage pipes
        float normalBlendToCrown{0.60f};
        glm::vec3 crownCenter{0.0f, 3.0f, 0.0f};
        float crownRadius{2.5f};
        glm::vec3 innerAoColor{0.52f, 0.54f, 0.50f};
        glm::vec3 outerSunColor{1.00f, 1.00f, 0.98f};
        int32_t branchIndex{0};
        float attachArcT{1.0f};
        uint8_t hierarchyDepth{2};
        float macroWind{0.75f};
        // Phase 2.3: Multi-atlas UV tile selection & sun-tracking orientation
        glm::ivec2 atlasTiles{1, 1};
        int tileIndex{0};
        float sunTrackingTilt{0.25f};  // Outer cards gently tilt upward toward sky light
    };

    // Appends a single curved, V-folded botanical foliage card rooted at `origin`,
    // extending along `forward`, with lateral width along `right` and cup normal along `up`.
    // UV mapping matches Lu::ProcTex::Botanical cards (stem at v=1.0, leaf tips at v=0.0).
    inline void appendCurvedCard(MeshData& outMesh,
                                 std::vector<VertexSkinHint>* outSkinHints,
                                 const glm::vec3& origin,
                                 const glm::vec3& forward,
                                 const glm::vec3& upHint,
                                 const CardParams& params) {
        const glm::vec3 F = glm::normalize(forward);
        glm::vec3 R = glm::cross(F, upHint);
        if (glm::dot(R, R) < 1e-6f) {
            R = glm::cross(F, glm::vec3(1.0f, 0.0f, 0.0f));
        }
        R = glm::normalize(R);
        const glm::vec3 U = glm::normalize(glm::cross(R, F));

        const int nu = std::max(params.subdivU, 1);
        const int nv = std::max(params.subdivV, 1);
        const int cols = nu + 1;
        const int rows = nv + 1;

        auto emitSide = [&](bool flip) {
            const uint32_t base = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.reserve(outMesh.vertices.size() + static_cast<size_t>(cols * rows));
            if (outSkinHints) {
                outSkinHints->reserve(outSkinHints->size() + static_cast<size_t>(cols * rows));
            }

            for (int r = 0; r <= nv; ++r) {
                const float tv = static_cast<float>(r) / static_cast<float>(nv); // 0 = base stem, 1 = tip
                // Arch curve: lifts gently near base then droops gracefully toward tip
                const float archY = std::sin(tv * kPi) * (params.archBend * 0.45f)
                                  - (tv * tv) * params.archBend;

                for (int c = 0; c <= nu; ++c) {
                    const float tu = static_cast<float>(c) / static_cast<float>(nu); // 0..1 across
                    const float lat = (tu - 0.5f) * 2.0f; // -1..+1
                    const float vFoldY = -std::abs(lat) * params.vFoldDepth * (0.35f + 0.65f * tv);

                    const glm::vec3 pos = origin
                                        + F * (tv * params.length)
                                        + R * (lat * params.width * 0.5f)
                                        + U * (archY + vFoldY);

                    // Geometric surface normal with subtle V-fold tilt
                    glm::vec3 geomN = glm::normalize(U + R * (lat * 0.35f) - F * (tv * params.archBend * 0.6f));
                    if (flip) geomN = -geomN;

                    // Blend toward spherical crown normal for lush AAA foliage shading
                    glm::vec3 crownDir = pos - params.crownCenter;
                    const float crownDist = glm::length(crownDir);
                    const glm::vec3 crownN = (crownDist > 1e-4f) ? (crownDir / crownDist) : glm::vec3(0.0f, 1.0f, 0.0f);
                    glm::vec3 finalN = glm::normalize(glm::mix(geomN, flip ? -crownN : crownN, params.normalBlendToCrown));

                    // Canopy radial + vertical AO baked into vertex RGB (alpha stays 1.0)
                    const float radialAo = Math::smoothstep(0.15f, 1.05f, crownDist / std::max(params.crownRadius, 0.5f));
                    const float heightAo = Math::smoothstep(-0.6f, 0.8f, (pos.y - params.crownCenter.y) / std::max(params.crownRadius, 0.5f));
                    const float aoFactor = std::clamp(0.55f * radialAo + 0.45f * heightAo, 0.0f, 1.0f);
                    glm::vec3 col = glm::mix(params.innerAoColor, params.outerSunColor, aoFactor);
                    if (flip) col *= 0.90f;

                    // Botanical texture has stem at v = 1.0 and tip at v = 0.0
                    // Supports optional multi-atlas UV sub-rects (default 1x1 preserves full [0,1] UV)
                    const int txCount = std::max(params.atlasTiles.x, 1);
                    const int tyCount = std::max(params.atlasTiles.y, 1);
                    const int tileCount = txCount * tyCount;
                    const int tIdx = (tileCount > 1) ? ((params.tileIndex % tileCount + tileCount) % tileCount) : 0;
                    const int tx = tIdx % txCount;
                    const int ty = tIdx / txCount;
                    const glm::vec2 uv(
                        (static_cast<float>(tx) + tu) / static_cast<float>(txCount),
                        (static_cast<float>(ty) + (1.0f - tv)) / static_cast<float>(tyCount)
                    );

                    outMesh.vertices.push_back(Lu::Vertex::Mesh{
                        pos, finalN, glm::vec4(col, 1.0f), uv
                    });

                    if (outSkinHints) {
                        // Flutter is 0 at stem attachment, maximal at outer leaf margins & tip
                        const float flutter = std::clamp(tv * 0.70f + std::abs(lat) * 0.30f, 0.0f, 1.0f);
                        outSkinHints->push_back(VertexSkinHint{
                            params.branchIndex,
                            params.attachArcT,
                            params.hierarchyDepth,
                            params.macroWind,
                            flutter
                        });
                    }
                }
            }

            const glm::vec3 fallbackHint = flip ? -U : U;
            for (int r = 0; r < nv; ++r) {
                for (int c = 0; c < nu; ++c) {
                    const uint32_t i00 = base + static_cast<uint32_t>(r * cols + c);
                    const uint32_t i10 = i00 + 1u;
                    const uint32_t i01 = base + static_cast<uint32_t>((r + 1) * cols + c);
                    const uint32_t i11 = i01 + 1u;
                    glm::vec3 hA = outMesh.vertices[i00].normal + outMesh.vertices[i10].normal + outMesh.vertices[i01].normal;
                    glm::vec3 hB = outMesh.vertices[i10].normal + outMesh.vertices[i11].normal + outMesh.vertices[i01].normal;
                    Math::emitCwTriIndices(outMesh, i00, i10, i01, glm::dot(hA, hA) > 1e-6f ? hA : fallbackHint);
                    Math::emitCwTriIndices(outMesh, i10, i11, i01, glm::dot(hB, hB) > 1e-6f ? hB : fallbackHint);
                }
            }
        };

        emitSide(false);
        if (params.emitBackface) {
            emitSide(true);
        }
    }

    // Mounts a volumetric cluster of 2-3 angled curved cards around a twig/bough attachment point
    inline void appendFoliageCluster(MeshData& outMesh,
                                     std::vector<VertexSkinHint>* outSkinHints,
                                     const glm::vec3& attachPos,
                                     const glm::vec3& branchDir,
                                     int cardCount,
                                     const CardParams& baseParams,
                                     Math::Rng& rng) {
        const glm::vec3 fwd = glm::normalize(branchDir);
        const glm::vec3 ref = (std::abs(fwd.y) < 0.90f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 right = glm::normalize(glm::cross(ref, fwd));
        const glm::vec3 up = glm::normalize(glm::cross(fwd, right));

        for (int i = 0; i < cardCount; ++i) {
            const float a = (static_cast<float>(i) / static_cast<float>(std::max(cardCount, 1))) * kTwoPi
                          + rng.range(-0.35f, 0.35f);
            const float spread = rng.range(0.28f, 0.65f);
            const glm::vec3 cardFwd = glm::normalize(
                fwd * (1.0f - spread * 0.35f)
                + right * (std::cos(a) * spread)
                + up * (std::sin(a) * spread * 0.6f)
            );
            const glm::vec3 cardUp = glm::normalize(
                glm::vec3(0.0f, 1.0f, 0.0f) * 0.65f
                + (right * std::cos(a + 1.2f) + up * std::sin(a + 1.2f)) * 0.35f
            );

            CardParams cp = baseParams;
            const float sizeJitter = rng.range(0.84f, 1.18f);
            cp.width  *= sizeJitter;
            cp.length *= sizeJitter;
            const int totalTiles = std::max(cp.atlasTiles.x, 1) * std::max(cp.atlasTiles.y, 1);
            if (totalTiles > 1) {
                cp.tileIndex = rng.rangeInt(0, totalTiles - 1);
            }

            // Phase 2.3: Phototropic sun-tracking tilt (outer crown cards catch sky light)
            glm::vec3 orientedFwd = cardFwd;
            if (cp.sunTrackingTilt > 0.001f) {
                const glm::vec3 toOuter = attachPos - cp.crownCenter;
                const float outerFrac = std::clamp(glm::length(toOuter) / std::max(cp.crownRadius, 0.5f), 0.0f, 1.0f);
                orientedFwd = glm::normalize(cardFwd + glm::vec3(0.0f, 1.0f, 0.0f) * (cp.sunTrackingTilt * outerFrac * 0.45f));
            }

            // Slight offset so card stems tuck naturally around the twig
            const glm::vec3 offset = -orientedFwd * (cp.length * 0.14f);
            appendCurvedCard(outMesh, outSkinHints, attachPos + offset, orientedFwd, cardUp, cp);
        }
    }

    // Phase 2.3: Appends a hanging moss / lichen drapery curtain suspended downward from a bough
    inline void appendHangingDrapeCard(MeshData& outMesh,
                                       std::vector<VertexSkinHint>* outSkinHints,
                                       const glm::vec3& attachPos,
                                       float width,
                                       float length,
                                       const CardParams& baseParams,
                                       Math::Rng& rng) {
        const float yaw = rng.range(0.0f, kTwoPi);
        CardParams cp = baseParams;
        cp.width      = width;
        cp.length     = length;
        cp.archBend   = 0.05f;
        cp.vFoldDepth = 0.04f;
        cp.subdivU    = 1;
        cp.subdivV    = 2;
        cp.normalBlendToCrown = 0.25f;
        cp.sunTrackingTilt    = 0.0f;
        cp.macroWind  = std::min(1.0f, baseParams.macroWind + 0.15f);
        const glm::vec3 downFwd = glm::normalize(glm::vec3(std::cos(yaw) * 0.08f, -1.0f, std::sin(yaw) * 0.08f));
        const glm::vec3 sideUp  = glm::vec3(std::cos(yaw), 0.0f, std::sin(yaw));
        appendCurvedCard(outMesh, outSkinHints, attachPos, downFwd, sideUp, cp);
    }

} // namespace FoliageCards
} // namespace Flora
} // namespace Lu
