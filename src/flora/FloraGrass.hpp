#pragma once

#include "FloraTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
namespace Flora {

    enum class GrassSpeciesType : uint8_t {
        MeadowFescue = 0,     // Lush arching V-ribbed meadow blades
        WildWheatgrass,       // Tall slender prairie stems with 3D seed panicles & grain ears
        WoodlandSedge,        // Wide, deeply arched dark emerald shade tufts
        CloverGroundcover,    // Low trifoliate clover clusters & broadleaf groundcover
        MarshReeds,           // Tall stiff waterfront stalks with feathery plume tops
        CoastalMarram,        // Wiry wind-bent blue-green dune tussocks
        AlpineTussock,        // Compact dense golden-olive highland tufts
        SavannaBunchgrass     // Sun-bleached ochre radial fountain clumps
    };

    struct GrassClumpDesc {
        GrassSpeciesType species{GrassSpeciesType::MeadowFescue};
        int bladeCount{7};                // 3-9 primary blades per clump asset
        int thatchBladeCount{2};          // Short dry/yellow base thatch blades nestled inside lower clump
        float crownRadius{0.075f};        // Radial splay from shared root crown
        float heightMin{0.68f};           // Normalized height range (~1.0 so FoliageInstance.posScale.w scales cleanly)
        float heightMax{1.04f};
        float widthMin{0.032f};
        float widthMax{0.048f};
        float archMin{0.18f};             // Natural longitudinal arch
        float archMax{0.46f};
        float splayTiltMin{0.10f};        // Outward radial lean from root crown
        float splayTiltMax{0.34f};
        float twistAmp{0.38f};            // Axial twist along blade length
        float vFoldDepth{0.011f};         // Transverse V-rib depth
        float normalPuff{0.48f};          // Cylindrical normal puffing for grazing rim light & SSS
        int segmentsPerBlade{5};
        bool hasSeedPanicles{false};      // 3D geometric/card grain ears (Wild Wheatgrass)
        int seedHeadCount{2};
        float seedHeadLength{0.22f};
        float seedHeadWidth{0.042f};
        bool isTrifoliateClover{false};   // Low trifoliate clover leaflets & plantain leaves
        bool isFeatheryPlume{false};      // Marsh reed feathery plume tops
        float sssTranslucency{0.85f};     // Packed into v.color.a for backlit SSS weighting
        glm::vec3 rootColor{0.38f, 0.50f, 0.24f};
        glm::vec3 midColor{0.68f, 0.88f, 0.44f};
        glm::vec3 tipColor{0.94f, 1.04f, 0.62f};
        glm::vec3 thatchColor{0.62f, 0.52f, 0.24f};
        glm::vec3 seedHeadColor{0.96f, 0.84f, 0.44f};
        float colorJitter{0.14f};
    };

    namespace Grass {

        // =====================================================================
        // Sub-Phase 5.2: 8 Diverse Grass & Groundcover Species Presets
        // =====================================================================

        inline GrassClumpDesc meadowFescueDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::MeadowFescue;
            d.bladeCount = 7;
            d.thatchBladeCount = 2;
            d.crownRadius = 0.075f;
            d.heightMin = 0.68f;
            d.heightMax = 1.04f;
            d.widthMin = 0.034f;
            d.widthMax = 0.048f;
            d.archMin = 0.20f;
            d.archMax = 0.48f;
            d.splayTiltMin = 0.12f;
            d.splayTiltMax = 0.36f;
            d.vFoldDepth = 0.012f;
            d.segmentsPerBlade = 5;
            d.sssTranslucency = 0.90f;
            d.rootColor   = glm::vec3(0.36f, 0.52f, 0.22f);
            d.midColor    = glm::vec3(0.62f, 0.88f, 0.38f);
            d.tipColor    = glm::vec3(0.92f, 1.04f, 0.56f);
            d.thatchColor = glm::vec3(0.64f, 0.54f, 0.26f);
            return d;
        }

        inline GrassClumpDesc wildWheatDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::WildWheatgrass;
            d.bladeCount = 5;
            d.thatchBladeCount = 2;
            d.crownRadius = 0.065f;
            d.heightMin = 0.78f;
            d.heightMax = 1.12f;
            d.widthMin = 0.022f;
            d.widthMax = 0.034f;
            d.archMin = 0.12f;
            d.archMax = 0.30f;
            d.splayTiltMin = 0.06f;
            d.splayTiltMax = 0.22f;
            d.vFoldDepth = 0.009f;
            d.segmentsPerBlade = 5;
            d.hasSeedPanicles = true;
            d.seedHeadCount = 3;
            d.seedHeadLength = 0.24f;
            d.seedHeadWidth = 0.046f;
            d.sssTranslucency = 0.78f;
            d.rootColor     = glm::vec3(0.46f, 0.54f, 0.24f);
            d.midColor      = glm::vec3(0.76f, 0.84f, 0.40f);
            d.tipColor      = glm::vec3(0.98f, 0.90f, 0.48f);
            d.thatchColor   = glm::vec3(0.70f, 0.58f, 0.28f);
            d.seedHeadColor = glm::vec3(1.00f, 0.88f, 0.46f);
            return d;
        }

        inline GrassClumpDesc woodlandSedgeDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::WoodlandSedge;
            d.bladeCount = 8;
            d.thatchBladeCount = 2;
            d.crownRadius = 0.095f;
            d.heightMin = 0.58f;
            d.heightMax = 0.94f;
            d.widthMin = 0.044f;
            d.widthMax = 0.064f;
            d.archMin = 0.36f;
            d.archMax = 0.68f;
            d.splayTiltMin = 0.22f;
            d.splayTiltMax = 0.52f;
            d.vFoldDepth = 0.015f;
            d.segmentsPerBlade = 5;
            d.sssTranslucency = 0.82f;
            d.rootColor   = glm::vec3(0.20f, 0.38f, 0.16f);
            d.midColor    = glm::vec3(0.38f, 0.68f, 0.28f);
            d.tipColor    = glm::vec3(0.64f, 0.86f, 0.42f);
            d.thatchColor = glm::vec3(0.48f, 0.42f, 0.22f);
            return d;
        }

        inline GrassClumpDesc cloverPatchDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::CloverGroundcover;
            d.bladeCount = 6; // 6 trifoliate clover stems
            d.thatchBladeCount = 0;
            d.crownRadius = 0.14f;
            d.heightMin = 0.22f;
            d.heightMax = 0.38f;
            d.widthMin = 0.052f;
            d.widthMax = 0.072f;
            d.archMin = 0.08f;
            d.archMax = 0.18f;
            d.isTrifoliateClover = true;
            d.sssTranslucency = 0.92f;
            d.rootColor = glm::vec3(0.24f, 0.46f, 0.18f);
            d.midColor  = glm::vec3(0.46f, 0.78f, 0.30f);
            d.tipColor  = glm::vec3(0.76f, 0.96f, 0.54f);
            return d;
        }

        inline GrassClumpDesc marshReedsDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::MarshReeds;
            d.bladeCount = 6;
            d.thatchBladeCount = 2;
            d.crownRadius = 0.085f;
            d.heightMin = 0.82f;
            d.heightMax = 1.18f;
            d.widthMin = 0.028f;
            d.widthMax = 0.040f;
            d.archMin = 0.06f;
            d.archMax = 0.16f;
            d.splayTiltMin = 0.04f;
            d.splayTiltMax = 0.15f;
            d.vFoldDepth = 0.012f;
            d.segmentsPerBlade = 5;
            d.isFeatheryPlume = true;
            d.seedHeadCount = 3;
            d.seedHeadLength = 0.28f;
            d.seedHeadWidth = 0.075f;
            d.sssTranslucency = 0.65f;
            d.rootColor     = glm::vec3(0.26f, 0.42f, 0.18f);
            d.midColor      = glm::vec3(0.46f, 0.68f, 0.28f);
            d.tipColor      = glm::vec3(0.76f, 0.80f, 0.42f);
            d.thatchColor   = glm::vec3(0.58f, 0.48f, 0.24f);
            d.seedHeadColor = glm::vec3(0.88f, 0.80f, 0.62f); // Silvery-tan feathery reed plumes
            return d;
        }

        inline GrassClumpDesc coastalMarramDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::CoastalMarram;
            d.bladeCount = 9;
            d.thatchBladeCount = 3;
            d.crownRadius = 0.09f;
            d.heightMin = 0.62f;
            d.heightMax = 1.02f;
            d.widthMin = 0.018f;
            d.widthMax = 0.028f;
            d.archMin = 0.30f;
            d.archMax = 0.58f;
            d.splayTiltMin = 0.20f;
            d.splayTiltMax = 0.48f;
            d.vFoldDepth = 0.008f;
            d.segmentsPerBlade = 5;
            d.sssTranslucency = 0.72f;
            d.rootColor   = glm::vec3(0.32f, 0.48f, 0.36f);
            d.midColor    = glm::vec3(0.54f, 0.76f, 0.62f);
            d.tipColor    = glm::vec3(0.82f, 0.90f, 0.68f);
            d.thatchColor = glm::vec3(0.74f, 0.64f, 0.38f);
            return d;
        }

        inline GrassClumpDesc alpineTussockDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::AlpineTussock;
            d.bladeCount = 9;
            d.thatchBladeCount = 3;
            d.crownRadius = 0.065f;
            d.heightMin = 0.36f;
            d.heightMax = 0.62f;
            d.widthMin = 0.022f;
            d.widthMax = 0.032f;
            d.archMin = 0.18f;
            d.archMax = 0.42f;
            d.splayTiltMin = 0.16f;
            d.splayTiltMax = 0.44f;
            d.segmentsPerBlade = 4;
            d.sssTranslucency = 0.76f;
            d.rootColor   = glm::vec3(0.36f, 0.42f, 0.18f);
            d.midColor    = glm::vec3(0.64f, 0.72f, 0.30f);
            d.tipColor    = glm::vec3(0.88f, 0.84f, 0.42f);
            d.thatchColor = glm::vec3(0.62f, 0.50f, 0.22f);
            return d;
        }

        inline GrassClumpDesc savannaBunchgrassDesc() {
            GrassClumpDesc d{};
            d.species = GrassSpeciesType::SavannaBunchgrass;
            d.bladeCount = 8;
            d.thatchBladeCount = 3;
            d.crownRadius = 0.095f;
            d.heightMin = 0.58f;
            d.heightMax = 0.96f;
            d.widthMin = 0.024f;
            d.widthMax = 0.036f;
            d.archMin = 0.38f;
            d.archMax = 0.68f;
            d.splayTiltMin = 0.25f;
            d.splayTiltMax = 0.56f;
            d.segmentsPerBlade = 5;
            d.sssTranslucency = 0.80f;
            d.rootColor   = glm::vec3(0.50f, 0.42f, 0.20f);
            d.midColor    = glm::vec3(0.82f, 0.70f, 0.32f);
            d.tipColor    = glm::vec3(0.98f, 0.88f, 0.50f);
            d.thatchColor = glm::vec3(0.68f, 0.54f, 0.26f);
            return d;
        }

        inline GrassClumpDesc presetForSpecies(GrassSpeciesType type) {
            switch (type) {
                case GrassSpeciesType::MeadowFescue:      return meadowFescueDesc();
                case GrassSpeciesType::WildWheatgrass:    return wildWheatDesc();
                case GrassSpeciesType::WoodlandSedge:     return woodlandSedgeDesc();
                case GrassSpeciesType::CloverGroundcover: return cloverPatchDesc();
                case GrassSpeciesType::MarshReeds:        return marshReedsDesc();
                case GrassSpeciesType::CoastalMarram:     return coastalMarramDesc();
                case GrassSpeciesType::AlpineTussock:     return alpineTussockDesc();
                case GrassSpeciesType::SavannaBunchgrass: return savannaBunchgrassDesc();
            }
            return meadowFescueDesc();
        }

        namespace Detail {

            // Appends a single organic V-folded grass blade with axial twist, arch, root-to-tip AO,
            // and cylindrically puffed normals.
            inline glm::vec3 appendGrassBlade(MeshData& out,
                                              const glm::vec3& basePos,
                                              float yaw,
                                              float height,
                                              float baseWidth,
                                              float arch,
                                              float splayTilt,
                                              float twistRad,
                                              float vFoldDepth,
                                              float normalPuff,
                                              int segs,
                                              const glm::vec3& rootCol,
                                              const glm::vec3& midCol,
                                              const glm::vec3& tipCol,
                                              float sssTranslucency,
                                              glm::vec3& outTipDir) {
                segs = std::max(segs, 3);
                const uint32_t baseV = static_cast<uint32_t>(out.vertices.size());

                const glm::vec3 radDir(std::cos(yaw), 0.0f, std::sin(yaw));
                const glm::vec3 latDir(-std::sin(yaw), 0.0f, std::cos(yaw));

                glm::vec3 prevCenter = basePos;
                glm::vec3 lastCenter = basePos;

                for (int i = 0; i < segs; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(segs);
                    const float taper = std::pow(1.0f - t, 0.72f);
                    const float halfW = 0.5f * baseWidth * (0.88f + 0.22f * std::sin(t * kPi)) * taper;
                    const float rib = vFoldDepth * taper;

                    // Parabolic splay + longitudinal arch
                    const float outDist = (splayTilt * t + arch * t * t) * height * 0.55f;
                    const float yPos = basePos.y + height * (t - 0.18f * arch * t * t * t);
                    const glm::vec3 center = glm::vec3(basePos.x, 0.0f, basePos.z) + radDir * outDist + glm::vec3(0.0f, yPos, 0.0f);

                    const float tw = twistRad * t;
                    const glm::vec3 right = latDir * std::cos(tw) + radDir * std::sin(tw);
                    const glm::vec3 faceOut = glm::normalize(radDir * std::cos(tw) - latDir * std::sin(tw) + glm::vec3(0.0f, 0.35f + 0.30f * t, 0.0f));

                    // Cylindrically puffed normals across left / midrib / right for soft grazing rim light
                    const glm::vec3 nLeft  = glm::normalize(faceOut - right * normalPuff);
                    const glm::vec3 nMid   = glm::normalize(faceOut + glm::vec3(0.0f, 0.15f, 0.0f));
                    const glm::vec3 nRight = glm::normalize(faceOut + right * normalPuff);

                    // Baked root-to-tip AO & color gradient
                    const float ao = glm::mix(0.48f, 1.0f, Math::smoothstep(0.0f, 0.65f, t));
                    const glm::vec3 gradCol = (t < 0.5f)
                        ? glm::mix(rootCol, midCol, t * 2.0f)
                        : glm::mix(midCol, tipCol, (t - 0.5f) * 2.0f);
                    const glm::vec4 col(gradCol * ao, sssTranslucency * (0.55f + 0.45f * t));

                    out.vertices.push_back({center - right * halfW,             nLeft,  col, {0.0f, t}});
                    out.vertices.push_back({center - faceOut * rib,             nMid,   col, {0.5f, t}});
                    out.vertices.push_back({center + right * halfW,             nRight, col, {1.0f, t}});

                    if (i > 0) prevCenter = lastCenter;
                    lastCenter = center;
                }

                // Pointed blade tip
                const float tipOut = (splayTilt + arch) * height * 0.55f;
                const float tipY = basePos.y + height * (1.0f - 0.18f * arch);
                const glm::vec3 tipPos = glm::vec3(basePos.x, 0.0f, basePos.z) + radDir * tipOut + glm::vec3(0.0f, tipY, 0.0f);
                const glm::vec3 tipN = glm::normalize(radDir * 0.55f + glm::vec3(0.0f, 0.85f, 0.0f));
                const uint32_t tipIdx = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({tipPos, tipN, glm::vec4(tipCol, sssTranslucency), {0.5f, 1.0f}});

                // Emit strict CW triangles
                for (int i = 0; i < segs - 1; ++i) {
                    const uint32_t r0 = baseV + static_cast<uint32_t>(i * 3);
                    const uint32_t r1 = baseV + static_cast<uint32_t>((i + 1) * 3);
                    const glm::vec3 hint = out.vertices[r0 + 1u].normal;
                    Math::emitCwTriIndices(out, r0 + 0u, r1 + 0u, r0 + 1u, hint);
                    Math::emitCwTriIndices(out, r0 + 1u, r1 + 0u, r1 + 1u, hint);
                    Math::emitCwTriIndices(out, r0 + 1u, r1 + 1u, r0 + 2u, hint);
                    Math::emitCwTriIndices(out, r0 + 2u, r1 + 1u, r1 + 2u, hint);
                }
                const uint32_t lastR = baseV + static_cast<uint32_t>((segs - 1) * 3);
                Math::emitCwTriIndices(out, lastR + 0u, tipIdx, lastR + 1u, tipN);
                Math::emitCwTriIndices(out, lastR + 1u, tipIdx, lastR + 2u, tipN);

                const glm::vec3 d = tipPos - lastCenter;
                outTipDir = (glm::length(d) > 1e-5f) ? glm::normalize(d) : glm::vec3(0.0f, 1.0f, 0.0f);
                return tipPos;
            }

            // Appends a 3D crossed-card grain ear / feathery seed panicle at a tall stem tip
            inline void appendSeedPanicle(MeshData& out,
                                          const glm::vec3& basePos,
                                          const glm::vec3& axisDir,
                                          float length,
                                          float width,
                                          bool featheryPlume,
                                          const glm::vec3& color,
                                          float sssVal) {
                const glm::vec3 F = glm::normalize(axisDir);
                const glm::vec3 ref = (std::abs(F.y) < 0.92f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
                const glm::vec3 R0 = glm::normalize(glm::cross(ref, F));
                const glm::vec3 R1 = glm::normalize(glm::cross(F, R0));

                const int planes = featheryPlume ? 3 : 2;
                const int segs = 4;
                for (int p = 0; p < planes; ++p) {
                    const float pa = (static_cast<float>(p) / static_cast<float>(planes)) * kPi;
                    const glm::vec3 side = R0 * std::cos(pa) + R1 * std::sin(pa);
                    const glm::vec3 n = glm::normalize(glm::cross(side, F));
                    const uint32_t base = static_cast<uint32_t>(out.vertices.size());

                    for (int s = 0; s <= segs; ++s) {
                        const float tv = static_cast<float>(s) / static_cast<float>(segs);
                        // Plump grain spikelet / plume profile
                        const float wFrac = featheryPlume
                            ? std::pow(std::max(0.0f, std::sin(std::pow(tv, 0.65f) * kPi)), 0.7f)
                            : (0.45f + 0.55f * std::max(0.0f, std::sin(tv * kPi))) * (1.0f - 0.35f * tv);
                        const float halfW = 0.5f * width * std::max(wFrac, 0.08f);
                        const glm::vec3 c = basePos + F * (tv * length);
                        const glm::vec4 col(color * glm::mix(0.84f, 1.12f, tv), sssVal * 0.45f);
                        const float vHeight = std::clamp(0.82f + 0.18f * tv, 0.0f, 1.0f);

                        out.vertices.push_back({c - side * halfW, n, col, {0.15f, vHeight}});
                        out.vertices.push_back({c + side * halfW, n, col, {0.85f, vHeight}});
                    }
                    for (int s = 0; s < segs; ++s) {
                        const uint32_t r0 = base + static_cast<uint32_t>(s * 2);
                        const uint32_t r1 = base + static_cast<uint32_t>((s + 1) * 2);
                        Math::emitCwTriIndices(out, r0, r0 + 1u, r1, n);
                        Math::emitCwTriIndices(out, r0 + 1u, r1 + 1u, r1, n);
                    }
                }
            }

            // Appends a trifoliate clover stem + 3 heart-shaped horizontal leaflets
            inline void appendTrifoliateClover(MeshData& out,
                                               const glm::vec3& basePos,
                                               float stemH,
                                               float leafletLen,
                                               float yaw,
                                               const glm::vec3& rootCol,
                                               const glm::vec3& leafCol,
                                               float sssVal) {
                const glm::vec3 top = basePos + glm::vec3(std::cos(yaw) * stemH * 0.18f, stemH, std::sin(yaw) * stemH * 0.18f);
                const glm::vec3 up(0.0f, 1.0f, 0.0f);

                // Slender upright petiole blade
                const glm::vec3 side(-std::sin(yaw), 0.0f, std::cos(yaw));
                const glm::vec3 stemN = glm::normalize(glm::vec3(std::cos(yaw), 0.3f, std::sin(yaw)));
                const float sw = 0.008f;
                const uint32_t sb = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back({basePos - side * sw, stemN, glm::vec4(rootCol * 0.65f, sssVal), {0.0f, 0.0f}});
                out.vertices.push_back({basePos + side * sw, stemN, glm::vec4(rootCol * 0.65f, sssVal), {1.0f, 0.0f}});
                out.vertices.push_back({top - side * (sw * 0.7f), stemN, glm::vec4(leafCol * 0.85f, sssVal), {0.0f, 0.75f}});
                out.vertices.push_back({top + side * (sw * 0.7f), stemN, glm::vec4(leafCol * 0.85f, sssVal), {1.0f, 0.75f}});
                Math::emitCwTriIndices(out, sb, sb + 1u, sb + 2u, stemN);
                Math::emitCwTriIndices(out, sb + 1u, sb + 3u, sb + 2u, stemN);

                // 3 heart-like leaflets arranged at 120 deg intervals
                for (int l = 0; l < 3; ++l) {
                    const float a = yaw + static_cast<float>(l) * (kTwoPi / 3.0f);
                    const glm::vec3 fwd(std::cos(a), 0.14f, std::sin(a));
                    const glm::vec3 f = glm::normalize(fwd);
                    const glm::vec3 r = glm::normalize(glm::cross(f, up));
                    const float w = leafletLen * 0.82f;

                    const glm::vec3 p0 = top;
                    const glm::vec3 p1 = top + f * (leafletLen * 0.62f) - r * (w * 0.5f) + up * 0.008f;
                    const glm::vec3 p2 = top + f * (leafletLen * 0.62f) + r * (w * 0.5f) + up * 0.008f;
                    const glm::vec3 p3 = top + f * leafletLen - up * 0.004f;

                    const glm::vec4 cBase(leafCol * 0.78f, sssVal);
                    const glm::vec4 cMid (leafCol * 1.02f, sssVal);
                    const glm::vec4 cTip (leafCol * 1.12f, sssVal);

                    Math::appendOrientedTri(out, p0, up, cBase, {0.5f, 0.75f}, p1, up, cMid, {0.0f, 0.90f}, p2, up, cMid, {1.0f, 0.90f}, up);
                    Math::appendOrientedTri(out, p1, up, cMid,  {0.0f, 0.90f}, p3, up, cTip, {0.5f, 1.00f}, p2, up, cMid, {1.0f, 0.90f}, up);
                }
            }

        } // namespace Detail

        // =====================================================================
        // Sub-Phase 5.1: Organic Multi-Blade Clump & Tuft Builder
        // =====================================================================
        inline MeshData buildClump(const GrassClumpDesc& desc, uint32_t seed = 501u) {
            MeshData out{};
            Math::Rng rng(seed);

            if (desc.isTrifoliateClover) {
                const int count = std::max(3, desc.bladeCount);
                for (int i = 0; i < count; ++i) {
                    const float a = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.35f, 0.35f);
                    const float r = (i == 0) ? 0.0f : desc.crownRadius * std::sqrt(rng.range(0.15f, 1.0f));
                    const glm::vec3 base(std::cos(a) * r, 0.0f, std::sin(a) * r);
                    const float h = rng.range(desc.heightMin, desc.heightMax);
                    const float w = rng.range(desc.widthMin, desc.widthMax);
                    const float jitter = 1.0f + rng.range(-desc.colorJitter, desc.colorJitter);
                    Detail::appendTrifoliateClover(
                        out, base, h, w, a + rng.range(-0.4f, 0.4f),
                        desc.rootColor * jitter, desc.midColor * jitter, desc.sssTranslucency);
                }
                return out;
            }

            // 1. Primary radiating blades around shared root crown
            const int primaryCount = std::clamp(desc.bladeCount, 3, 12);
            for (int i = 0; i < primaryCount; ++i) {
                const float yaw = static_cast<float>(i) * kGoldenAngleRad + rng.range(-0.32f, 0.32f);
                const float r = (i == 0) ? 0.008f : desc.crownRadius * std::sqrt(rng.range(0.12f, 1.0f));
                const glm::vec3 basePos(std::cos(yaw) * r, 0.0f, std::sin(yaw) * r);

                const float h = rng.range(desc.heightMin, desc.heightMax);
                const float w = rng.range(desc.widthMin, desc.widthMax);
                const float arch = rng.range(desc.archMin, desc.archMax);
                const float splay = rng.range(desc.splayTiltMin, desc.splayTiltMax) * (0.65f + 0.55f * (r / std::max(desc.crownRadius, 0.01f)));
                const float twist = rng.range(-desc.twistAmp, desc.twistAmp);
                const float jitter = 1.0f + rng.range(-desc.colorJitter, desc.colorJitter);

                glm::vec3 tipDir(0.0f, 1.0f, 0.0f);
                const glm::vec3 tipPos = Detail::appendGrassBlade(
                    out, basePos, yaw, h, w, arch, splay, twist,
                    desc.vFoldDepth, desc.normalPuff, desc.segmentsPerBlade,
                    desc.rootColor * jitter, desc.midColor * jitter, desc.tipColor * jitter,
                    desc.sssTranslucency, tipDir);

                // Optional 3D seed panicles / grain ears / feathery plumes on tallest blades
                if ((desc.hasSeedPanicles || desc.isFeatheryPlume) && i < desc.seedHeadCount) {
                    const glm::vec3 panicleBase = tipPos - tipDir * (desc.seedHeadLength * 0.25f);
                    Detail::appendSeedPanicle(
                        out, panicleBase, tipDir,
                        desc.seedHeadLength * rng.range(0.85f, 1.15f),
                        desc.seedHeadWidth * rng.range(0.88f, 1.12f),
                        desc.isFeatheryPlume,
                        desc.seedHeadColor * jitter, desc.sssTranslucency);
                }
            }

            // 2. Short dry/yellow base thatch blades nestled inside lower clump
            for (int t = 0; t < desc.thatchBladeCount; ++t) {
                const float yaw = static_cast<float>(t) * kGoldenAngleRad + 1.1f + rng.range(-0.4f, 0.4f);
                const float r = desc.crownRadius * rng.range(0.20f, 0.75f);
                const glm::vec3 basePos(std::cos(yaw) * r, 0.0f, std::sin(yaw) * r);
                const float h = desc.heightMin * rng.range(0.32f, 0.54f);
                const float w = desc.widthMin * rng.range(0.75f, 1.05f);
                const float arch = rng.range(0.45f, 0.85f);
                glm::vec3 dummyDir(0.0f, 1.0f, 0.0f);
                Detail::appendGrassBlade(
                    out, basePos, yaw, h, w, arch, 0.35f, rng.range(-0.3f, 0.3f),
                    desc.vFoldDepth * 0.6f, desc.normalPuff, 3,
                    desc.thatchColor * 0.65f, desc.thatchColor, desc.thatchColor * 1.15f,
                    0.35f, dummyDir);
            }

            return out;
        }

        inline MeshData buildSpeciesClump(GrassSpeciesType type, uint32_t seed = 501u) {
            return buildClump(presetForSpecies(type), seed);
        }

    } // namespace Grass

} // namespace Flora
} // namespace Lu
