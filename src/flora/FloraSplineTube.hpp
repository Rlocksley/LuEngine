#pragma once

#include "FloraTypes.hpp"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Lu {
namespace Flora {
namespace SplineTube {

    struct TubeSculptParams {
        int radialSides{8};
        bool capTip{true};
        bool capBase{false};
        float uvVScale{1.0f};         // V repeats per unit arc length (auto-scaled by circumference if <= 0)
        float rootFlareAmp{0.0f};     // Exponential radial flare near t=0 (trunks)
        int rootButtressCount{5};     // Number of root flutes
        float rootButtressAmp{0.0f};  // Sinusoidal flute amplitude at base
        float collarSwellAmp{0.0f};   // Smooth branch-collar bulge near t=0 (child branches)
        float barkNoiseAmp{0.0f};     // 3D noise radial lumpiness
        float barkNoiseFreq{3.0f};
        uint32_t noiseSeed{101u};
        glm::vec4 baseColor{0.82f, 0.80f, 0.78f, 1.0f};
        glm::vec4 tipColor{1.0f, 1.0f, 1.0f, 1.0f};
        int32_t branchIndex{0};
        uint8_t hierarchyDepth{0};
        float macroWindBase{0.0f};    // Wind stiffness at t=0
        float macroWindTip{0.5f};     // Wind stiffness at t=1
    };

    struct BishopFrame {
        glm::vec3 tangent{0.0f, 1.0f, 0.0f};
        glm::vec3 normal{1.0f, 0.0f, 0.0f};
        glm::vec3 binormal{0.0f, 0.0f, 1.0f};
    };

    // Computes Rotation-Minimizing Frames (Bishop / Parallel Transport Frames) along a branch spine.
    // Completely eliminates Frenet-frame twist flips on curving, arching, or drooping branches.
    inline std::vector<BishopFrame> computeBishopFrames(const std::vector<BranchSpineNode>& spine) {
        std::vector<BishopFrame> frames(spine.size());
        if (spine.empty()) return frames;

        const glm::vec3 t0 = glm::normalize(spine[0].tangent);
        const glm::vec3 ref = (std::abs(t0.y) < 0.92f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 b0 = glm::normalize(glm::cross(ref, t0));
        const glm::vec3 n0 = glm::normalize(glm::cross(t0, b0));
        frames[0] = {t0, n0, b0};

        for (size_t i = 1; i < spine.size(); ++i) {
            const glm::vec3 prevT = frames[i - 1].tangent;
            const glm::vec3 currT = glm::normalize(spine[i].tangent);
            glm::vec3 currN = frames[i - 1].normal;

            const glm::vec3 axis = glm::cross(prevT, currT);
            const float axisLen = glm::length(axis);
            if (axisLen > 1e-6f) {
                const glm::vec3 rotAxis = axis / axisLen;
                const float cosA = std::clamp(glm::dot(prevT, currT), -1.0f, 1.0f);
                const float angle = std::acos(cosA);
                // Rodrigues rotation of prev normal onto new tangent plane
                currN = currN * cosA
                      + glm::cross(rotAxis, currN) * std::sin(angle)
                      + rotAxis * glm::dot(rotAxis, currN) * (1.0f - cosA);
            }
            // Re-orthonormalize
            currN = currN - currT * glm::dot(currN, currT);
            const float nLen = glm::length(currN);
            currN = (nLen > 1e-6f) ? (currN / nLen) : frames[i - 1].normal;
            const glm::vec3 currB = glm::normalize(glm::cross(currT, currN));

            frames[i] = {currT, currN, currB};
        }
        return frames;
    }

    // Sweeps a continuous, bent, tapered, fluted cylinder along `spine` into `outMesh`
    // and appends matching `VertexSkinHint` records if `outSkinHints != nullptr`.
    inline void sweepBranchTube(MeshData& outMesh,
                                std::vector<VertexSkinHint>* outSkinHints,
                                const std::vector<BranchSpineNode>& spine,
                                const TubeSculptParams& params) {
        if (spine.size() < 2 || params.radialSides < 3) return;

        const auto frames = computeBishopFrames(spine);
        const int sides = params.radialSides;
        const int ringVerts = sides + 1; // +1 for clean UV seam closure (u=0 -> u=1)
        const size_t ringCount = spine.size();

        const uint32_t baseVertex = static_cast<uint32_t>(outMesh.vertices.size());
        outMesh.vertices.reserve(outMesh.vertices.size() + ringCount * static_cast<size_t>(ringVerts) + 2u);
        if (outSkinHints) {
            outSkinHints->reserve(outSkinHints->size() + ringCount * static_cast<size_t>(ringVerts) + 2u);
        }

        const float avgCircumference = std::max(kTwoPi * std::max(spine.front().radius, 0.03f), 0.15f);
        const float vPerMeter = (params.uvVScale > 0.0f) ? params.uvVScale : (1.0f / avgCircumference);

        for (size_t r = 0; r < ringCount; ++r) {
            const auto& node = spine[r];
            const auto& fr   = frames[r];
            const float t = node.normalizedT;

            // Root flare (exponential widening near ground) & branch collar swell
            const float rootFactor = std::exp(-t * 11.0f);
            const float flareMul   = 1.0f + params.rootFlareAmp * rootFactor;
            const float collarMul  = 1.0f + params.collarSwellAmp * std::exp(-t * 14.0f);

            const glm::vec4 ringColor = glm::mix(params.baseColor, params.tipColor, Math::smoothstep(0.0f, 0.85f, t));
            const float vCoord = node.arcLength * vPerMeter;
            const float windW = glm::mix(params.macroWindBase, params.macroWindTip, t);

            for (int s = 0; s <= sides; ++s) {
                const float u = static_cast<float>(s) / static_cast<float>(sides);
                const float angle = u * kTwoPi;
                const glm::vec3 radial = std::cos(angle) * fr.normal + std::sin(angle) * fr.binormal;

                float rLocal = node.radius * flareMul * collarMul;

                // Root buttress flutes
                if (params.rootButtressAmp > 0.0f && rootFactor > 0.01f) {
                    const float flute = std::sin(angle * static_cast<float>(params.rootButtressCount) + 0.4f);
                    rLocal *= (1.0f + params.rootButtressAmp * rootFactor * flute);
                }

                // Organic bark lumpiness / gnarl
                if (params.barkNoiseAmp > 0.0f) {
                    const glm::vec3 samplePt = node.position * params.barkNoiseFreq + radial * 1.2f;
                    const float n = Math::noise3(samplePt, params.noiseSeed);
                    rLocal *= (1.0f + params.barkNoiseAmp * n);
                }

                rLocal = std::max(rLocal, 0.004f);
                const glm::vec3 pos = node.position + radial * rLocal;

                outMesh.vertices.push_back(Lu::Vertex::Mesh{
                    pos,
                    glm::normalize(radial),
                    ringColor,
                    glm::vec2(u, vCoord)
                });
                if (outSkinHints) {
                    outSkinHints->push_back(VertexSkinHint{
                        params.branchIndex,
                        t,
                        params.hierarchyDepth,
                        windW,
                        0.0f
                    });
                }
            }
        }

        // Smooth normals by finite difference across adjacent rings (captures taper & flare tilt!)
        for (size_t r = 0; r < ringCount; ++r) {
            const size_t rPrev = (r > 0) ? (r - 1) : 0;
            const size_t rNext = (r + 1 < ringCount) ? (r + 1) : (ringCount - 1);
            for (int s = 0; s <= sides; ++s) {
                const uint32_t idx = baseVertex + static_cast<uint32_t>(r * ringVerts + s);
                const int sPrev = (s > 0) ? (s - 1) : (sides - 1);
                const int sNext = (s < sides) ? (s + 1) : 1;

                const glm::vec3 dAlong = outMesh.vertices[baseVertex + static_cast<uint32_t>(rNext * ringVerts + s)].position
                                       - outMesh.vertices[baseVertex + static_cast<uint32_t>(rPrev * ringVerts + s)].position;
                const glm::vec3 dAround = outMesh.vertices[baseVertex + static_cast<uint32_t>(r * ringVerts + sNext)].position
                                        - outMesh.vertices[baseVertex + static_cast<uint32_t>(r * ringVerts + sPrev)].position;

                glm::vec3 n = glm::cross(dAlong, dAround);
                const glm::vec3 radialHint = outMesh.vertices[idx].normal;
                if (glm::dot(n, n) > 1e-10f) {
                    n = glm::normalize(n);
                    if (glm::dot(n, radialHint) < 0.0f) n = -n;
                    outMesh.vertices[idx].normal = n;
                }
            }
        }

        // Emit CW triangles for every ring quad
        for (size_t r = 0; r + 1 < ringCount; ++r) {
            for (int s = 0; s < sides; ++s) {
                const uint32_t i00 = baseVertex + static_cast<uint32_t>(r * ringVerts + s);
                const uint32_t i10 = i00 + 1u;
                const uint32_t i01 = baseVertex + static_cast<uint32_t>((r + 1) * ringVerts + s);
                const uint32_t i11 = i01 + 1u;

                const glm::vec3 hint = outMesh.vertices[i00].normal + outMesh.vertices[i10].normal
                                     + outMesh.vertices[i01].normal + outMesh.vertices[i11].normal;
                Math::emitCwTriIndices(outMesh, i00, i10, i01, hint);
                Math::emitCwTriIndices(outMesh, i10, i11, i01, hint);
            }
        }

        // Optional tapered tip cap
        if (params.capTip) {
            const auto& top = spine.back();
            const uint32_t tipIdx = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.push_back(Lu::Vertex::Mesh{
                top.position + glm::normalize(top.tangent) * (top.radius * 0.6f),
                glm::normalize(top.tangent),
                params.tipColor,
                glm::vec2(0.5f, top.arcLength * vPerMeter)
            });
            if (outSkinHints) {
                outSkinHints->push_back(VertexSkinHint{
                    params.branchIndex, 1.0f, params.hierarchyDepth, params.macroWindTip, 0.0f
                });
            }
            const uint32_t topRingBase = baseVertex + static_cast<uint32_t>((ringCount - 1) * ringVerts);
            for (int s = 0; s < sides; ++s) {
                Math::emitCwTriIndices(outMesh, topRingBase + s, topRingBase + s + 1, tipIdx, top.tangent);
            }
        }

        // Optional base cap
        if (params.capBase) {
            const auto& bot = spine.front();
            const uint32_t botIdx = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.push_back(Lu::Vertex::Mesh{
                bot.position,
                -glm::normalize(bot.tangent),
                params.baseColor,
                glm::vec2(0.5f, 0.0f)
            });
            if (outSkinHints) {
                outSkinHints->push_back(VertexSkinHint{
                    params.branchIndex, 0.0f, params.hierarchyDepth, params.macroWindBase, 0.0f
                });
            }
            for (int s = 0; s < sides; ++s) {
                Math::emitCwTriIndices(outMesh, baseVertex + s, baseVertex + s + 1, botIdx, -bot.tangent);
            }
        }
    }

} // namespace SplineTube
} // namespace Flora
} // namespace Lu
