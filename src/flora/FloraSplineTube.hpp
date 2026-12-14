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
        bool capBase{true};           // Phase 1: watertight by default (zero open base holes)
        bool adaptiveSubdiv{true};    // Phase 1.1: insert rings in root-flare, collar, and sharp-bend zones
        float uvVScale{1.0f};         // V repeats per unit arc length (auto-scaled by circumference if <= 0)
        float rootFlareAmp{0.0f};     // Exponential radial flare near t=0 (trunks)
        int rootButtressCount{5};     // Number of root flutes
        float rootButtressAmp{0.0f};  // Sinusoidal flute amplitude at base
        float rootButtressPhase{0.4f};// Phase angle for flute ridges (aligned with exposed roots)
        float collarSwellAmp{0.0f};   // Smooth branch-collar bulge near t=0 (child branches)
        float barkNoiseAmp{0.0f};     // 3D noise radial lumpiness
        float barkNoiseFreq{3.0f};
        uint32_t noiseSeed{101u};

        // Phase 1.4: Botanical cross-section sculpting
        float crossSectionOvality{0.0f}; // Compression wood: vertically oval cross-section on horizontal boughs
        float helicalTwistRad{0.0f};     // Spiral bark/grain twist from base to tip
        int knotCount{0};                // Localized shed-branch knots / burls along spine
        float knotAmp{0.0f};

        // Phase 1.2: Conformal branch-collar skirt & parent-surface normal transfer
        bool hasParentCollar{false};
        glm::vec3 parentAxis{0.0f, 1.0f, 0.0f};
        glm::vec3 parentCenter{0.0f};
        float parentInscribedRadius{0.0f};
        float collarElongation{0.32f};   // Elongation along parent axis (branch bark ridge)
        float collarNormalBlend{0.62f};  // Blend ring 0-1 normals toward parent surface normal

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

        auto safeNorm = [](const glm::vec3& v, const glm::vec3& fb) {
            const float l = glm::length(v);
            return (l > 1e-6f) ? (v / l) : fb;
        };

        const glm::vec3 t0 = safeNorm(spine[0].tangent, glm::vec3(0.0f, 1.0f, 0.0f));
        const glm::vec3 ref = (std::abs(t0.y) < 0.92f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 b0 = safeNorm(glm::cross(ref, t0), glm::vec3(0.0f, 0.0f, 1.0f));
        const glm::vec3 n0 = safeNorm(glm::cross(t0, b0), glm::vec3(1.0f, 0.0f, 0.0f));
        frames[0] = {t0, n0, b0};

        for (size_t i = 1; i < spine.size(); ++i) {
            const glm::vec3 prevT = frames[i - 1].tangent;
            const glm::vec3 currT = safeNorm(spine[i].tangent, prevT);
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
            currN = safeNorm(currN, frames[i - 1].normal);
            const glm::vec3 currB = safeNorm(glm::cross(currT, currN), frames[i - 1].binormal);

            frames[i] = {currT, currN, currB};
        }
        return frames;
    }

    // Phase 1.1: Curvature- & flare-adaptive Catmull-Rom spine refinement.
    // Inserts smooth intermediate rings in high-gradient zones (root flares, branch collars, sharp bends)
    // so exponential flares and tight turns never produce jagged silhouettes or normal inversions.
    inline std::vector<BranchSpineNode> refineSpineAdaptive(const std::vector<BranchSpineNode>& inSpine,
                                                            const TubeSculptParams& params) {
        if (!params.adaptiveSubdiv || inSpine.size() < 2) return inSpine;

        const bool highBaseGrad = (params.rootFlareAmp > 0.05f || params.collarSwellAmp > 0.05f || params.hasParentCollar);
        std::vector<BranchSpineNode> out;
        out.reserve(inSpine.size() * 2u + 4u);

        auto getPos = [&](int idx) -> glm::vec3 {
            const int clamped = std::clamp(idx, 0, static_cast<int>(inSpine.size()) - 1);
            return inSpine[static_cast<size_t>(clamped)].position;
        };

        for (size_t i = 0; i + 1 < inSpine.size(); ++i) {
            const auto& a = inSpine[i];
            const auto& b = inSpine[i + 1];
            out.push_back(a);

            const float dotT = std::clamp(glm::dot(glm::normalize(a.tangent), glm::normalize(b.tangent)), -1.0f, 1.0f);
            int subDivs = 1;
            if (highBaseGrad && a.normalizedT < 0.24f) {
                subDivs = std::max(subDivs, (a.normalizedT < 0.10f) ? 3 : 2);
            }
            if (dotT < 0.965f) {
                subDivs = std::max(subDivs, (dotT < 0.88f) ? 3 : 2);
            }

            if (subDivs > 1) {
                const glm::vec3 p0 = getPos(static_cast<int>(i) - 1);
                const glm::vec3 p1 = a.position;
                const glm::vec3 p2 = b.position;
                const glm::vec3 p3 = getPos(static_cast<int>(i) + 2);

                for (int k = 1; k < subDivs; ++k) {
                    const float f = static_cast<float>(k) / static_cast<float>(subDivs);
                    BranchSpineNode mid{};
                    mid.position    = Math::catmullRom(p0, p1, p2, p3, f);
                    mid.radius      = glm::mix(a.radius, b.radius, f);
                    mid.normalizedT = glm::mix(a.normalizedT, b.normalizedT, f);
                    mid.arcLength   = glm::mix(a.arcLength, b.arcLength, f);
                    mid.tangent     = glm::normalize(glm::mix(a.tangent, b.tangent, f));
                    out.push_back(mid);
                }
            }
        }
        out.push_back(inSpine.back());

        // Recompute exact arc lengths and smooth central-difference tangents
        float accum = 0.0f;
        out[0].arcLength = 0.0f;
        for (size_t i = 1; i < out.size(); ++i) {
            accum += glm::length(out[i].position - out[i - 1].position);
            out[i].arcLength = accum;
        }
        const float totalLen = std::max(accum, 1e-5f);
        for (size_t i = 0; i < out.size(); ++i) {
            out[i].normalizedT = out[i].arcLength / totalLen;
            glm::vec3 d;
            if (i == 0)                   d = out[1].position - out[0].position;
            else if (i + 1 == out.size()) d = out[i].position - out[i - 1].position;
            else                          d = out[i + 1].position - out[i - 1].position;
            const float l = glm::length(d);
            if (l > 1e-6f) out[i].tangent = d / l;
        }
        return out;
    }

    // Sweeps a watertight, bent, tapered, fluted cylinder along `inSpine` into `outMesh`
    // and appends matching `VertexSkinHint` records if `outSkinHints != nullptr`.
    inline void sweepBranchTube(MeshData& outMesh,
                                std::vector<VertexSkinHint>* outSkinHints,
                                const std::vector<BranchSpineNode>& inSpine,
                                const TubeSculptParams& params) {
        if (inSpine.size() < 2 || params.radialSides < 3) return;

        const std::vector<BranchSpineNode> spine = refineSpineAdaptive(inSpine, params);
        const auto frames = computeBishopFrames(spine);
        const int sides = params.radialSides;
        const int ringVerts = sides + 1; // +1 for clean UV seam closure (u=0 -> u=1)
        const size_t ringCount = spine.size();

        const uint32_t baseVertex = static_cast<uint32_t>(outMesh.vertices.size());
        outMesh.vertices.reserve(outMesh.vertices.size() + ringCount * static_cast<size_t>(ringVerts) + 2u);
        if (outSkinHints) {
            outSkinHints->reserve(outSkinHints->size() + ringCount * static_cast<size_t>(ringVerts) + 2u);
        }

        // Precompute deterministic knot/burl locations along the spine
        struct KnotBump { float t; float angle; float radius; };
        std::vector<KnotBump> knots;
        if (params.knotCount > 0 && params.knotAmp > 0.001f) {
            Math::Rng kRng(params.noiseSeed ^ 0x51f29a31u);
            knots.reserve(static_cast<size_t>(params.knotCount));
            for (int k = 0; k < params.knotCount; ++k) {
                knots.push_back({kRng.range(0.18f, 0.82f), kRng.range(0.0f, kTwoPi), kRng.range(0.04f, 0.09f)});
            }
        }

        // Store analytic outward radial direction per ring vertex so CW winding never flips in concave flutes
        std::vector<glm::vec3> analyticOutward;
        analyticOutward.reserve(ringCount * static_cast<size_t>(ringVerts));

        const float avgCircumference = std::max(kTwoPi * std::max(spine.front().radius, 0.03f), 0.15f);
        const float vPerMeter = (params.uvVScale > 0.0f) ? params.uvVScale : (1.0f / avgCircumference);
        const glm::vec3 parentAxisN = (glm::length(params.parentAxis) > 1e-5f)
            ? glm::normalize(params.parentAxis) : glm::vec3(0.0f, 1.0f, 0.0f);

        for (size_t r = 0; r < ringCount; ++r) {
            const auto& node = spine[r];
            const auto& fr   = frames[r];
            const float t = node.normalizedT;

            // Root flare (exponential widening near ground) & branch collar swell
            const float rootFactor   = std::exp(-t * 9.5f);
            const float flareMul     = 1.0f + params.rootFlareAmp * rootFactor;
            const float collarFactor = std::exp(-t * 13.0f);
            const float collarMul    = 1.0f + params.collarSwellAmp * collarFactor;

            // Compression wood: horizontal boughs become slightly vertically oval to resist gravity
            const float horizFactor = 1.0f - std::abs(fr.tangent.y);
            const float ovality = params.crossSectionOvality * horizFactor;

            const glm::vec4 ringColor = glm::mix(params.baseColor, params.tipColor, Math::smoothstep(0.0f, 0.85f, t));
            const float vCoord = node.arcLength * vPerMeter;
            const float windW = glm::mix(params.macroWindBase, params.macroWindTip, t);
            const float twist = params.helicalTwistRad * t;

            for (int s = 0; s <= sides; ++s) {
                const float u = static_cast<float>(s) / static_cast<float>(sides);
                // Exact 0 angle at both s==0 and s==sides prevents floating-point UV-seam cracks!
                const float baseAngle = (s == sides) ? 0.0f : (u * kTwoPi);
                const float angle = baseAngle + twist;
                const glm::vec3 radial = std::cos(angle) * fr.normal + std::sin(angle) * fr.binormal;

                float rLocal = node.radius * flareMul * collarMul;

                // Compression-wood vertical ovality
                if (ovality > 1e-4f) {
                    const float upAlign = radial.y * radial.y;
                    rLocal *= (1.0f + ovality * (upAlign * 2.0f - 1.0f));
                }

                // Branch bark ridge elongation along parent axis near collar
                if (params.hasParentCollar && collarFactor > 0.02f && params.collarElongation > 0.0f) {
                    const float pAlign = std::abs(glm::dot(radial, parentAxisN));
                    rLocal *= (1.0f + params.collarElongation * collarFactor * pAlign * pAlign);
                }

                // Root buttress flutes (aligned to world-azimuth phase so exposed roots emerge from ridges)
                if (params.rootButtressAmp > 0.0f && rootFactor > 0.01f) {
                    const float worldAz = std::atan2(radial.z, radial.x);
                    const float flute = std::cos((worldAz - params.rootButtressPhase) * static_cast<float>(params.rootButtressCount));
                    rLocal *= (1.0f + params.rootButtressAmp * rootFactor * flute);
                }

                // Localized bark knots / burls
                for (const auto& kn : knots) {
                    const float dt = (t - kn.t) / kn.radius;
                    float da = std::fmod(std::abs(baseAngle - kn.angle), kTwoPi);
                    if (da > kPi) da = kTwoPi - da;
                    const float d2 = dt * dt + (da / 0.45f) * (da / 0.45f);
                    if (d2 < 1.0f) {
                        const float bump = (1.0f - d2) * (1.0f - d2);
                        rLocal *= (1.0f + params.knotAmp * bump);
                    }
                }

                // Organic bark lumpiness / gnarl
                if (params.barkNoiseAmp > 0.0f) {
                    const glm::vec3 samplePt = node.position * params.barkNoiseFreq + radial * 1.2f;
                    const float n = Math::noise3(samplePt, params.noiseSeed);
                    rLocal *= (1.0f + params.barkNoiseAmp * n);
                }

                // Guarantee positive, non-self-intersecting radius
                rLocal = std::max(rLocal, std::max(0.004f, node.radius * 0.45f));
                glm::vec3 pos = node.position + radial * rLocal;

                // Phase 1.2: Conformal base ring containment inside parent inscribed radius
                // Prevents the base ring (r == 0) from ever poking out of the parent cylinder's side or back!
                if (params.hasParentCollar && r == 0 && params.parentInscribedRadius > 1e-4f) {
                    const glm::vec3 rel = pos - params.parentCenter;
                    const glm::vec3 along = parentAxisN * glm::dot(rel, parentAxisN);
                    const glm::vec3 perp = rel - along;
                    const float perpLen = glm::length(perp);
                    const float maxSafeR = params.parentInscribedRadius * 0.90f;
                    if (perpLen > maxSafeR && perpLen > 1e-6f) {
                        pos = params.parentCenter + along + (perp / perpLen) * maxSafeR;
                    }
                }

                const glm::vec3 outDir = glm::normalize(radial);
                analyticOutward.push_back(outDir);

                outMesh.vertices.push_back(Lu::Vertex::Mesh{
                    pos,
                    outDir,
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

        // Smooth normals by finite difference across adjacent rings (captures taper & flare tilt),
        // guarded by analytic outward direction & optionally blended with parent normal at collar.
        for (size_t r = 0; r < ringCount; ++r) {
            const size_t rPrev = (r > 0) ? (r - 1) : 0;
            const size_t rNext = (r + 1 < ringCount) ? (r + 1) : (ringCount - 1);
            const float t = spine[r].normalizedT;
            const float collarBlendW = (params.hasParentCollar && t < 0.22f)
                ? (params.collarNormalBlend * (1.0f - Math::smoothstep(0.0f, 0.22f, t)))
                : 0.0f;

            for (int s = 0; s < sides; ++s) {
                const size_t localIdx = r * static_cast<size_t>(ringVerts) + static_cast<size_t>(s);
                const uint32_t idx = baseVertex + static_cast<uint32_t>(localIdx);
                const int sPrev = (s > 0) ? (s - 1) : (sides - 1);
                const int sNext = (s + 1 < sides) ? (s + 1) : 0;

                const glm::vec3 dAlong = outMesh.vertices[baseVertex + static_cast<uint32_t>(rNext * ringVerts + s)].position
                                       - outMesh.vertices[baseVertex + static_cast<uint32_t>(rPrev * ringVerts + s)].position;
                const glm::vec3 dAround = outMesh.vertices[baseVertex + static_cast<uint32_t>(r * ringVerts + sNext)].position
                                        - outMesh.vertices[baseVertex + static_cast<uint32_t>(r * ringVerts + sPrev)].position;

                glm::vec3 n = glm::cross(dAlong, dAround);
                const glm::vec3 radialHint = analyticOutward[localIdx];
                if (glm::dot(n, n) > 1e-10f) {
                    n = glm::normalize(n);
                    if (glm::dot(n, radialHint) < 0.0f) n = -n;
                    // Guard against grazing/inverted normals in extreme bark flutes
                    if (glm::dot(n, radialHint) < 0.20f) {
                        n = glm::normalize(glm::mix(n, radialHint, 0.55f));
                    }
                } else {
                    n = radialHint;
                }

                // Phase 1.2: Seamless normal transfer toward parent outward surface normal at branch collar
                if (collarBlendW > 0.001f) {
                    const glm::vec3 relP = outMesh.vertices[idx].position - params.parentCenter;
                    const glm::vec3 parentOut = relP - parentAxisN * glm::dot(relP, parentAxisN);
                    if (glm::dot(parentOut, parentOut) > 1e-8f) {
                        const glm::vec3 pN = glm::normalize(parentOut);
                        if (glm::dot(pN, radialHint) > -0.25f) {
                            n = glm::normalize(glm::mix(n, pN, collarBlendW));
                        }
                    }
                }

                outMesh.vertices[idx].normal = n;
            }
            // Exact seam normal match: s == sides copies s == 0
            outMesh.vertices[baseVertex + static_cast<uint32_t>(r * ringVerts + sides)].normal =
                outMesh.vertices[baseVertex + static_cast<uint32_t>(r * ringVerts)].normal;
        }

        // Emit CW triangles for every ring quad using ANALYTIC outward radial hints (zero flipped triangles!)
        for (size_t r = 0; r + 1 < ringCount; ++r) {
            for (int s = 0; s < sides; ++s) {
                const size_t l00 = r * static_cast<size_t>(ringVerts) + static_cast<size_t>(s);
                const size_t l10 = l00 + 1u;
                const size_t l01 = (r + 1) * static_cast<size_t>(ringVerts) + static_cast<size_t>(s);
                const size_t l11 = l01 + 1u;

                const uint32_t i00 = baseVertex + static_cast<uint32_t>(l00);
                const uint32_t i10 = baseVertex + static_cast<uint32_t>(l10);
                const uint32_t i01 = baseVertex + static_cast<uint32_t>(l01);
                const uint32_t i11 = baseVertex + static_cast<uint32_t>(l11);

                const glm::vec3 hintA = analyticOutward[l00] + analyticOutward[l10] + analyticOutward[l01];
                const glm::vec3 hintB = analyticOutward[l10] + analyticOutward[l11] + analyticOutward[l01];
                Math::emitCwTriIndices(outMesh, i00, i10, i01, hintA);
                Math::emitCwTriIndices(outMesh, i10, i11, i01, hintB);
            }
        }

        // Optional tapered tip cap
        if (params.capTip) {
            const auto& top = spine.back();
            const glm::vec3 topT = glm::normalize(top.tangent);
            const uint32_t tipIdx = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.push_back(Lu::Vertex::Mesh{
                top.position + topT * (top.radius * 0.6f),
                topT,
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
                Math::emitCwTriIndices(outMesh, topRingBase + s, topRingBase + s + 1, tipIdx, topT);
            }
        }

        // Optional watertight base cap
        if (params.capBase) {
            const auto& bot = spine.front();
            const glm::vec3 botT = -glm::normalize(bot.tangent);
            const uint32_t botIdx = static_cast<uint32_t>(outMesh.vertices.size());
            outMesh.vertices.push_back(Lu::Vertex::Mesh{
                bot.position,
                botT,
                params.baseColor,
                glm::vec2(0.5f, 0.0f)
            });
            if (outSkinHints) {
                outSkinHints->push_back(VertexSkinHint{
                    params.branchIndex, 0.0f, params.hierarchyDepth, params.macroWindBase, 0.0f
                });
            }
            for (int s = 0; s < sides; ++s) {
                Math::emitCwTriIndices(outMesh, baseVertex + s, baseVertex + s + 1, botIdx, botT);
            }
        }
    }

} // namespace SplineTube
} // namespace Flora
} // namespace Lu
