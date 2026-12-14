#pragma once

#include "ProcTexTypes.hpp"
#include "ProcTexNoise.hpp"
#include "ProcTexOps.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
namespace ProcTex {
namespace Botanical {

    enum class LeafShape : uint8_t {
        OakLobed = 0,
        BirchSerrated,
        OvalBroadleaf,
        FernPinna,
        PetalCup
    };

    namespace Detail {

        inline float hash1(uint32_t x) {
            x ^= (x >> 16);
            x *= 0x7feb352du;
            x ^= (x >> 15);
            x *= 0x846ca68bu;
            x ^= (x >> 16);
            return static_cast<float>(x & 0x00ffffffu) / static_cast<float>(0x01000000u);
        }

        // Half-width profile w(t) in [0, 1] for normalized longitudinal coordinate t in [0, 1]
        inline float leafWidthProfile(LeafShape shape, float t, float seedPhase) {
            if (t <= 0.0f || t >= 1.0f) return 0.0f;
            switch (shape) {
                case LeafShape::OakLobed: {
                    // Broad obovate envelope with 4-5 rounded sinusoidal lobes
                    const float env = std::sin(std::pow(t, 0.78f) * kPi) * (0.45f + 0.55f * std::sin(t * kPi));
                    const float lobeFreq = 4.5f;
                    const float lobe = 0.74f + 0.28f * std::sin(t * lobeFreq * kTwoPi - 1.2f + seedPhase * 0.4f);
                    const float tipRound = Noise::smoothstep(1.0f, 0.88f, t);
                    return std::max(0.0f, env * lobe * (0.35f + 0.65f * tipRound));
                }
                case LeafShape::BirchSerrated: {
                    // Diamond-ovate silhouette with crisp toothed serrations
                    const float env = (t < 0.36f)
                        ? std::pow(t / 0.36f, 0.62f)
                        : std::pow((1.0f - t) / 0.64f, 0.78f);
                    const float teeth = 1.0f - 0.11f * std::abs(std::sin(t * 14.0f * kPi));
                    return std::max(0.0f, env * teeth);
                }
                case LeafShape::OvalBroadleaf: {
                    const float env = std::sin(std::pow(t, 0.82f) * kPi);
                    const float subtleSer = 1.0f - 0.04f * std::abs(std::sin(t * 10.0f * kPi));
                    return std::max(0.0f, env * subtleSer);
                }
                case LeafShape::FernPinna: {
                    // Long narrow lance-shaped leaflet with tiny crenellations
                    const float env = std::pow(1.0f - t, 0.55f) * Noise::smoothstep(0.0f, 0.09f, t);
                    const float cren = 0.88f + 0.12f * std::sin(t * 12.0f * kPi);
                    return std::max(0.0f, env * cren);
                }
                case LeafShape::PetalCup: {
                    const float env = std::sin(std::pow(t, 0.65f) * kPi);
                    return std::max(0.0f, env);
                }
            }
            return 0.0f;
        }

        // Rasterizes a tapered woody twig/stem segment into the depth-buffered canvas
        inline void paintStemSegment(PbrMaterialMaps& maps,
                                     FloatImage1& zBuf,
                                     const glm::vec2& p0,
                                     const glm::vec2& p1,
                                     float r0,
                                     float r1,
                                     const glm::vec3& colBase,
                                     const glm::vec3& colTip,
                                     float zLayer) {
            const uint32_t W = maps.width;
            const uint32_t H = maps.height;
            const float maxR = std::max(r0, r1) + 2.0f / static_cast<float>(W);
            const int x0 = std::max(0, static_cast<int>(std::floor((std::min(p0.x, p1.x) - maxR) * W)));
            const int x1 = std::min(static_cast<int>(W) - 1, static_cast<int>(std::ceil((std::max(p0.x, p1.x) + maxR) * W)));
            const int y0 = std::max(0, static_cast<int>(std::floor((std::min(p0.y, p1.y) - maxR) * H)));
            const int y1 = std::min(static_cast<int>(H) - 1, static_cast<int>(std::ceil((std::max(p0.y, p1.y) + maxR) * H)));

            const glm::vec2 seg = p1 - p0;
            const float segLen2 = std::max(glm::dot(seg, seg), 1e-8f);
            const float aaPx = 1.25f / static_cast<float>(W);

            for (int y = y0; y <= y1; ++y) {
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(H);
                for (int x = x0; x <= x1; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(W);
                    const glm::vec2 p(u, v);
                    const float t = std::clamp(glm::dot(p - p0, seg) / segLen2, 0.0f, 1.0f);
                    const glm::vec2 closest = p0 + seg * t;
                    const float dist = glm::length(p - closest);
                    const float rad = glm::mix(r0, r1, t);
                    const float alpha = 1.0f - Noise::smoothstep(rad - aaPx, rad + aaPx, dist);
                    if (alpha <= 0.01f) continue;

                    const float radialProfile = std::sqrt(std::max(0.0f, 1.0f - std::min(dist / std::max(rad, 1e-5f), 1.0f) * std::min(dist / std::max(rad, 1e-5f), 1.0f)));
                    const float z = zLayer + radialProfile * 0.08f;

                    const uint32_t ux = static_cast<uint32_t>(x);
                    const uint32_t uy = static_cast<uint32_t>(y);
                    if (z >= zBuf.at(ux, uy)) {
                        const float barkGrain = Noise::periodicFbm(u, v, 24, 24, 3, 911u);
                        const glm::vec3 col = glm::mix(colBase, colTip, t) * (0.76f + 0.42f * radialProfile) * (0.85f + 0.30f * barkGrain);
                        const float prevA = maps.albedo.at(ux, uy).a;
                        const float outA = std::max(prevA, alpha);
                        maps.albedo.at(ux, uy) = glm::vec4(glm::mix(glm::vec3(maps.albedo.at(ux, uy)), col, alpha), outA);
                        maps.heightMap.at(ux, uy) = std::clamp(0.45f + 0.35f * radialProfile, 0.0f, 1.0f);
                        maps.roughness.at(ux, uy) = 0.88f;
                        maps.translucency.at(ux, uy) = 0.05f;
                        zBuf.at(ux, uy) = z;
                    }
                }
            }
        }

        // Rasterizes a detailed botanical leaf with midrib, veins, cupping, and translucency
        inline void paintLeaf(PbrMaterialMaps& maps,
                              FloatImage1& zBuf,
                              const glm::vec2& basePos,
                              float angleRad,
                              float length,
                              float halfWidth,
                              LeafShape shape,
                              const glm::vec3& baseCol,
                              const glm::vec3& tipCol,
                              const glm::vec3& veinCol,
                              float zLayer,
                              uint32_t seed,
                              float curveAmount = 0.0f) {
            const uint32_t W = maps.width;
            const uint32_t H = maps.height;
            const glm::vec2 dir(std::cos(angleRad), std::sin(angleRad));
            const glm::vec2 perp(-dir.y, dir.x);

            const float pad = halfWidth * 1.35f + std::abs(curveAmount) * length + 3.0f / static_cast<float>(W);
            const glm::vec2 tipPos = basePos + dir * length;
            const float minX = std::min(basePos.x, tipPos.x) - pad;
            const float maxX = std::max(basePos.x, tipPos.x) + pad;
            const float minY = std::min(basePos.y, tipPos.y) - pad;
            const float maxY = std::max(basePos.y, tipPos.y) + pad;

            const int x0 = std::max(0, static_cast<int>(std::floor(minX * W)));
            const int x1 = std::min(static_cast<int>(W) - 1, static_cast<int>(std::ceil(maxX * W)));
            const int y0 = std::max(0, static_cast<int>(std::floor(minY * H)));
            const int y1 = std::min(static_cast<int>(H) - 1, static_cast<int>(std::ceil(maxY * H)));

            const float seedPhase = hash1(seed);
            const float colorJitter = 0.86f + 0.28f * hash1(seed + 17u);
            const float aaNorm = 1.6f / std::max(halfWidth * static_cast<float>(W), 4.0f);

            for (int y = y0; y <= y1; ++y) {
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(H);
                for (int x = x0; x <= x1; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(W);
                    const glm::vec2 rel(u - basePos.x, v - basePos.y);
                    const float t = glm::dot(rel, dir) / std::max(length, 1e-5f);
                    if (t < -0.02f || t > 1.02f) continue;

                    const float curveOff = curveAmount * t * t * length;
                    const float lateral = (glm::dot(rel, perp) - curveOff) / std::max(halfWidth, 1e-5f);
                    const float profileW = leafWidthProfile(shape, std::clamp(t, 0.0f, 1.0f), seedPhase);
                    if (profileW <= 1e-4f) continue;

                    const float absLat = std::abs(lateral);
                    const float edgeDist = profileW - absLat;
                    const float alpha = Noise::smoothstep(-aaNorm, aaNorm, edgeDist);
                    if (alpha <= 0.01f) continue;

                    // Normalized lateral coordinate inside the blade [0 = midrib, 1 = margin]
                    const float s = std::clamp(absLat / std::max(profileW, 1e-4f), 0.0f, 1.0f);

                    // Central midrib & diagonal secondary veins
                    const float midribWidth = glm::mix(0.09f, 0.02f, t);
                    const float midrib = 1.0f - Noise::smoothstep(0.0f, midribWidth, s);
                    const float veinCoord = t * 11.0f - s * 2.4f;
                    const float secVeinWave = std::pow(std::max(0.0f, 1.0f - std::abs(std::sin(veinCoord * kPi))), 7.0f);
                    const float secVein = secVeinWave * (1.0f - s * 0.65f) * Noise::smoothstep(0.05f, 0.2f, t) * Noise::smoothstep(0.98f, 0.80f, t);
                    const float veinMask = std::clamp(std::max(midrib, secVein * 0.72f), 0.0f, 1.0f);

                    // Subtle organic surface cell mottling
                    const float mottle = Noise::periodicFbm(u, v, 16, 16, 3, seed + 53u);

                    // Cupped blade cross-section height
                    const float bladeCup = std::sin((1.0f - s) * kPi * 0.5f) * 0.22f;
                    const float hVal = std::clamp(0.42f + bladeCup + veinMask * 0.28f + (mottle - 0.5f) * 0.08f, 0.0f, 1.0f);
                    const float z = zLayer + hVal * 0.10f;

                    const uint32_t ux = static_cast<uint32_t>(x);
                    const uint32_t uy = static_cast<uint32_t>(y);
                    if (z >= zBuf.at(ux, uy)) {
                        glm::vec3 col = glm::mix(baseCol, tipCol, std::pow(std::clamp(t, 0.0f, 1.0f), 0.85f));
                        col = glm::mix(col, veinCol, veinMask * 0.65f);
                        col *= colorJitter * (0.88f + 0.24f * mottle);
                        // Slight darkening right at the leaf base where it joins the stem
                        col *= (0.82f + 0.18f * Noise::smoothstep(0.0f, 0.18f, t));

                        const float prevA = maps.albedo.at(ux, uy).a;
                        const float outA = std::max(prevA, alpha);
                        maps.albedo.at(ux, uy) = glm::vec4(glm::mix(glm::vec3(maps.albedo.at(ux, uy)), col, alpha), outA);
                        maps.heightMap.at(ux, uy) = hVal;
                        maps.roughness.at(ux, uy) = std::clamp(0.56f + 0.18f * veinMask - 0.08f * mottle, 0.35f, 0.85f);
                        maps.translucency.at(ux, uy) = std::clamp(0.78f - 0.55f * veinMask - 0.12f * (1.0f - t), 0.12f, 0.90f);
                        zBuf.at(ux, uy) = z;
                    }
                }
            }
        }

        // Rasterizes a single sharp conifer needle
        inline void paintNeedle(PbrMaterialMaps& maps,
                                FloatImage1& zBuf,
                                const glm::vec2& p0,
                                float angleRad,
                                float length,
                                float halfThickness,
                                const glm::vec3& baseCol,
                                const glm::vec3& tipCol,
                                float zLayer) {
            const uint32_t W = maps.width;
            const uint32_t H = maps.height;
            const glm::vec2 dir(std::cos(angleRad), std::sin(angleRad));
            const glm::vec2 perp(-dir.y, dir.x);
            const glm::vec2 p1 = p0 + dir * length;

            const float pad = halfThickness * 2.0f + 2.0f / static_cast<float>(W);
            const int x0 = std::max(0, static_cast<int>(std::floor((std::min(p0.x, p1.x) - pad) * W)));
            const int x1 = std::min(static_cast<int>(W) - 1, static_cast<int>(std::ceil((std::max(p0.x, p1.x) + pad) * W)));
            const int y0 = std::max(0, static_cast<int>(std::floor((std::min(p0.y, p1.y) - pad) * H)));
            const int y1 = std::min(static_cast<int>(H) - 1, static_cast<int>(std::ceil((std::max(p0.y, p1.y) + pad) * H)));

            const float aaPx = 1.0f / static_cast<float>(W);

            for (int y = y0; y <= y1; ++y) {
                const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(H);
                for (int x = x0; x <= x1; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(W);
                    const glm::vec2 rel(u - p0.x, v - p0.y);
                    const float t = glm::dot(rel, dir) / std::max(length, 1e-5f);
                    if (t < 0.0f || t > 1.0f) continue;

                    const float rad = halfThickness * (1.0f - 0.72f * t * t);
                    const float dist = std::abs(glm::dot(rel, perp));
                    const float alpha = 1.0f - Noise::smoothstep(rad - aaPx, rad + aaPx, dist);
                    if (alpha <= 0.01f) continue;

                    const float ridge = 1.0f - std::min(dist / std::max(rad, 1e-5f), 1.0f);
                    const float hVal = 0.45f + 0.45f * ridge;
                    const float z = zLayer + hVal * 0.12f;

                    const uint32_t ux = static_cast<uint32_t>(x);
                    const uint32_t uy = static_cast<uint32_t>(y);
                    if (z >= zBuf.at(ux, uy)) {
                        const glm::vec3 col = glm::mix(baseCol, tipCol, std::pow(t, 0.75f)) * (0.78f + 0.34f * ridge);
                        const float prevA = maps.albedo.at(ux, uy).a;
                        maps.albedo.at(ux, uy) = glm::vec4(glm::mix(glm::vec3(maps.albedo.at(ux, uy)), col, alpha), std::max(prevA, alpha));
                        maps.heightMap.at(ux, uy) = hVal;
                        maps.roughness.at(ux, uy) = 0.54f;
                        maps.translucency.at(ux, uy) = 0.45f + 0.25f * t;
                        zBuf.at(ux, uy) = z;
                    }
                }
            }
        }

        inline void finalizeBotanicalCard(PbrMaterialMaps& maps, float normalStrength) {
            maps.normal = Ops::computeNormalMapScharr(maps.heightMap, normalStrength, /*wrap=*/false);
            maps.ao = Ops::computeAmbientOcclusion(maps.heightMap, 0.65f, 6, /*wrap=*/false);
            Ops::bakeAoIntoAlbedo(maps, 0.25f);
            Ops::dilateAlphaBleed(maps, 0.08f, 20);
        }

    } // namespace Detail

    // -------------------------------------------------------------------------
    // 1. Oak Leaf Cluster Card (alpha-tested branching twig + 18 lobed oak leaves)
    // -------------------------------------------------------------------------
    inline PbrMaterialMaps generateOakLeafCluster(uint32_t size = 1024u, uint32_t seed = 1001u) {
        PbrMaterialMaps maps(size, size, /*isTileable=*/false, /*alphaCutout=*/true);
        maps.albedo = FloatImage4(size, size, glm::vec4(0.16f, 0.28f, 0.09f, 0.0f));
        maps.heightMap = FloatImage1(size, size, 0.0f);
        FloatImage1 zBuf(size, size, -1.0f);

        const glm::vec3 twigDark(0.16f, 0.11f, 0.07f);
        const glm::vec3 twigTip (0.26f, 0.19f, 0.11f);
        // Main central shoot + 4 lateral sub-twigs
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.96f}, {0.50f, 0.22f}, 0.015f, 0.005f, twigDark, twigTip, 0.10f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.76f}, {0.26f, 0.56f}, 0.009f, 0.004f, twigDark, twigTip, 0.12f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.72f}, {0.74f, 0.52f}, 0.009f, 0.004f, twigDark, twigTip, 0.12f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.52f}, {0.28f, 0.30f}, 0.008f, 0.003f, twigDark, twigTip, 0.14f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.48f}, {0.72f, 0.28f}, 0.008f, 0.003f, twigDark, twigTip, 0.14f);

        const glm::vec3 oakBase(0.14f, 0.30f, 0.08f);
        const glm::vec3 oakTip (0.34f, 0.56f, 0.16f);
        const glm::vec3 oakVein(0.42f, 0.58f, 0.22f);

        struct LeafSpec { glm::vec2 pos; float deg; float len; float hw; float z; };
        const std::vector<LeafSpec> leaves = {
            {{0.50f, 0.84f}, -148.0f, 0.36f, 0.15f, 0.20f},
            {{0.50f, 0.82f},  -32.0f, 0.36f, 0.15f, 0.22f},
            {{0.38f, 0.70f}, -170.0f, 0.34f, 0.145f, 0.25f},
            {{0.62f, 0.68f},  -10.0f, 0.34f, 0.145f, 0.27f},
            {{0.26f, 0.56f}, -135.0f, 0.35f, 0.15f, 0.30f},
            {{0.74f, 0.54f},  -45.0f, 0.35f, 0.15f, 0.32f},
            {{0.48f, 0.66f}, -118.0f, 0.33f, 0.14f, 0.36f},
            {{0.52f, 0.64f},  -62.0f, 0.33f, 0.14f, 0.38f},
            {{0.36f, 0.48f}, -152.0f, 0.34f, 0.145f, 0.42f},
            {{0.64f, 0.46f},  -28.0f, 0.34f, 0.145f, 0.44f},
            {{0.28f, 0.34f}, -120.0f, 0.32f, 0.14f, 0.48f},
            {{0.72f, 0.32f},  -60.0f, 0.32f, 0.14f, 0.50f},
            {{0.48f, 0.44f}, -108.0f, 0.33f, 0.14f, 0.54f},
            {{0.52f, 0.42f},  -72.0f, 0.33f, 0.14f, 0.56f},
            {{0.50f, 0.28f},  -90.0f, 0.32f, 0.145f, 0.64f},
            {{0.42f, 0.74f}, -102.0f, 0.30f, 0.135f, 0.40f},
            {{0.58f, 0.72f},  -78.0f, 0.30f, 0.135f, 0.43f},
            {{0.50f, 0.56f},  -90.0f, 0.32f, 0.14f, 0.58f},
            {{0.32f, 0.62f}, -110.0f, 0.31f, 0.135f, 0.46f},
            {{0.68f, 0.60f},  -70.0f, 0.31f, 0.135f, 0.47f},
            {{0.40f, 0.36f},  -98.0f, 0.30f, 0.135f, 0.60f},
            {{0.60f, 0.34f},  -82.0f, 0.30f, 0.135f, 0.62f}
        };

        for (size_t i = 0; i < leaves.size(); ++i) {
            const auto& L = leaves[i];
            const float jitterDeg = (Detail::hash1(seed + static_cast<uint32_t>(i) * 31u) - 0.5f) * 14.0f;
            const float curve = (Detail::hash1(seed + static_cast<uint32_t>(i) * 57u) - 0.5f) * 0.14f;
            Detail::paintLeaf(maps, zBuf, L.pos, glm::radians(L.deg + jitterDeg),
                              L.len, L.hw, LeafShape::OakLobed,
                              oakBase, oakTip, oakVein, L.z,
                              seed + static_cast<uint32_t>(i) * 97u, curve);
        }

        Detail::finalizeBotanicalCard(maps, 14.0f);
        return maps;
    }

    // -------------------------------------------------------------------------
    // 2. Birch Leaf Cluster Card (slender twigs + airy serrated golden-green leaves)
    // -------------------------------------------------------------------------
    inline PbrMaterialMaps generateBirchLeafCluster(uint32_t size = 1024u, uint32_t seed = 2003u) {
        PbrMaterialMaps maps(size, size, /*isTileable=*/false, /*alphaCutout=*/true);
        maps.albedo = FloatImage4(size, size, glm::vec4(0.32f, 0.48f, 0.14f, 0.0f));
        maps.heightMap = FloatImage1(size, size, 0.0f);
        FloatImage1 zBuf(size, size, -1.0f);

        const glm::vec3 twigDark(0.24f, 0.19f, 0.14f);
        const glm::vec3 twigTip (0.36f, 0.29f, 0.20f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.96f}, {0.49f, 0.14f}, 0.010f, 0.003f, twigDark, twigTip, 0.10f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.78f}, {0.22f, 0.48f}, 0.006f, 0.0025f, twigDark, twigTip, 0.12f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.72f}, {0.78f, 0.44f}, 0.006f, 0.0025f, twigDark, twigTip, 0.12f);
        Detail::paintStemSegment(maps, zBuf, {0.49f, 0.48f}, {0.26f, 0.22f}, 0.005f, 0.002f, twigDark, twigTip, 0.14f);
        Detail::paintStemSegment(maps, zBuf, {0.49f, 0.44f}, {0.74f, 0.20f}, 0.005f, 0.002f, twigDark, twigTip, 0.14f);

        const glm::vec3 birchBase(0.26f, 0.44f, 0.11f);
        const glm::vec3 birchTip (0.58f, 0.74f, 0.20f);
        const glm::vec3 birchVein(0.64f, 0.78f, 0.28f);

        for (int i = 0; i < 28; ++i) {
            const float fi = static_cast<float>(i) / 27.0f;
            const float side = (i % 2 == 0) ? -1.0f : 1.0f;
            const float branchSel = Detail::hash1(seed + static_cast<uint32_t>(i) * 19u);
            glm::vec2 pos;
            if (branchSel < 0.45f) {
                pos = glm::mix(glm::vec2(0.50f, 0.86f), glm::vec2(0.49f, 0.18f), fi);
            } else if (branchSel < 0.72f) {
                pos = glm::mix(glm::vec2(0.50f, 0.76f), glm::vec2(0.24f, 0.36f), fi);
            } else {
                pos = glm::mix(glm::vec2(0.50f, 0.72f), glm::vec2(0.76f, 0.34f), fi);
            }
            const float angleDeg = -90.0f + side * (22.0f + 50.0f * Detail::hash1(seed + static_cast<uint32_t>(i) * 43u));
            const float len = 0.16f + 0.09f * Detail::hash1(seed + static_cast<uint32_t>(i) * 67u);
            const float hw  = len * (0.34f + 0.08f * Detail::hash1(seed + static_cast<uint32_t>(i) * 89u));
            Detail::paintLeaf(maps, zBuf, pos, glm::radians(angleDeg), len, hw,
                              LeafShape::BirchSerrated, birchBase, birchTip, birchVein,
                              0.20f + 0.55f * fi, seed + static_cast<uint32_t>(i) * 113u,
                              side * 0.06f);
        }

        Detail::finalizeBotanicalCard(maps, 13.0f);
        return maps;
    }

    // -------------------------------------------------------------------------
    // 3. Conifer / Pine Needle Spray Card (alpha-tested branching needle fans)
    // -------------------------------------------------------------------------
    inline PbrMaterialMaps generatePineNeedleSpray(uint32_t size = 1024u, uint32_t seed = 3007u) {
        PbrMaterialMaps maps(size, size, /*isTileable=*/false, /*alphaCutout=*/true);
        maps.albedo = FloatImage4(size, size, glm::vec4(0.08f, 0.22f, 0.08f, 0.0f));
        maps.heightMap = FloatImage1(size, size, 0.0f);
        FloatImage1 zBuf(size, size, -1.0f);

        const glm::vec3 shootBase(0.22f, 0.12f, 0.07f);
        const glm::vec3 shootTip (0.34f, 0.20f, 0.11f);
        const glm::vec3 needleDark(0.04f, 0.14f, 0.05f);
        const glm::vec3 needleMid (0.12f, 0.30f, 0.11f);
        const glm::vec3 needleTip (0.24f, 0.44f, 0.17f);

        struct Shoot { glm::vec2 p0; glm::vec2 p1; float r0; float r1; float needleLen; float zBase; };
        const std::vector<Shoot> shoots = {
            {{0.50f, 0.96f}, {0.50f, 0.10f}, 0.015f, 0.005f, 0.16f, 0.35f},
            {{0.50f, 0.80f}, {0.16f, 0.54f}, 0.010f, 0.004f, 0.14f, 0.22f},
            {{0.50f, 0.78f}, {0.84f, 0.52f}, 0.010f, 0.004f, 0.14f, 0.24f},
            {{0.50f, 0.58f}, {0.18f, 0.30f}, 0.009f, 0.004f, 0.13f, 0.28f},
            {{0.50f, 0.56f}, {0.82f, 0.28f}, 0.009f, 0.004f, 0.13f, 0.30f},
            {{0.50f, 0.36f}, {0.28f, 0.16f}, 0.007f, 0.003f, 0.11f, 0.40f},
            {{0.50f, 0.34f}, {0.72f, 0.15f}, 0.007f, 0.003f, 0.11f, 0.42f}
        };

        uint32_t sId = seed;
        for (const auto& sh : shoots) {
            Detail::paintStemSegment(maps, zBuf, sh.p0, sh.p1, sh.r0, sh.r1, shootBase, shootTip, sh.zBase);
            const glm::vec2 dir = glm::normalize(sh.p1 - sh.p0);
            const float baseAngle = std::atan2(dir.y, dir.x);
            const int needlePairs = 26;
            for (int i = 0; i < needlePairs; ++i) {
                const float t = 0.06f + 0.92f * (static_cast<float>(i) / static_cast<float>(needlePairs - 1));
                const glm::vec2 origin = glm::mix(sh.p0, sh.p1, t);
                const float taper = 1.0f - 0.45f * t;
                for (int side = -1; side <= 1; side += 2) {
                    const float r1 = Detail::hash1(++sId);
                    const float r2 = Detail::hash1(++sId);
                    const float spread = glm::radians((30.0f + 26.0f * r1) * static_cast<float>(side));
                    const float len = sh.needleLen * taper * (0.78f + 0.42f * r2);
                    const glm::vec3 nBase = glm::mix(needleDark, needleMid, r1 * 0.4f);
                    const glm::vec3 nTip  = glm::mix(needleMid, needleTip, 0.4f + 0.6f * r2);
                    Detail::paintNeedle(maps, zBuf, origin, baseAngle + spread, len, 0.0075f,
                                        nBase, nTip, sh.zBase + 0.06f + 0.10f * r2);
                }
            }
        }

        Detail::finalizeBotanicalCard(maps, 16.0f);
        return maps;
    }

    // -------------------------------------------------------------------------
    // 4. Fern Frond Atlas Card (central rachis + 16 pairs of pinnate leaflets)
    // -------------------------------------------------------------------------
    inline PbrMaterialMaps generateFernFrond(uint32_t size = 1024u, uint32_t seed = 4009u) {
        PbrMaterialMaps maps(size, size, /*isTileable=*/false, /*alphaCutout=*/true);
        maps.albedo = FloatImage4(size, size, glm::vec4(0.16f, 0.38f, 0.11f, 0.0f));
        maps.heightMap = FloatImage1(size, size, 0.0f);
        FloatImage1 zBuf(size, size, -1.0f);

        const glm::vec3 rachisBase(0.16f, 0.26f, 0.08f);
        const glm::vec3 rachisTip (0.28f, 0.48f, 0.14f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.97f}, {0.50f, 0.06f}, 0.011f, 0.0025f, rachisBase, rachisTip, 0.20f);

        const glm::vec3 fernBase(0.12f, 0.34f, 0.09f);
        const glm::vec3 fernTip (0.34f, 0.62f, 0.18f);
        const glm::vec3 fernVein(0.42f, 0.68f, 0.24f);

        constexpr int kPairs = 16;
        for (int i = 0; i < kPairs; ++i) {
            const float t = static_cast<float>(i) / static_cast<float>(kPairs - 1);
            const float y = glm::mix(0.88f, 0.10f, t);
            // Classic fern frond envelope: widens quickly near base, tapers gracefully to tip
            const float env = std::sin(std::pow(t, 0.65f) * kPi * 0.92f + 0.18f) * (1.0f - 0.12f * t);
            const float pinnaLen = 0.38f * std::max(env, 0.12f);
            const float pinnaHw  = 0.044f * (0.45f + 0.55f * env);
            const float forwardTilt = glm::mix(14.0f, 36.0f, t);

            for (int side = -1; side <= 1; side += 2) {
                const float yStagger = (side > 0) ? -0.012f : 0.0f;
                const float angleDeg = (side < 0) ? (180.0f - forwardTilt) : forwardTilt;
                Detail::paintLeaf(maps, zBuf, {0.50f, y + yStagger}, glm::radians(-angleDeg),
                                  pinnaLen, pinnaHw, LeafShape::FernPinna,
                                  fernBase, fernTip, fernVein,
                                  0.25f + 0.45f * t,
                                  seed + static_cast<uint32_t>(i * 2 + (side > 0 ? 1 : 0)) * 41u,
                                  side * 0.04f);
            }
        }
        // Terminal apex leaflet
        Detail::paintLeaf(maps, zBuf, {0.50f, 0.12f}, glm::radians(-90.0f),
                          0.09f, 0.025f, LeafShape::FernPinna,
                          fernBase, fernTip, fernVein, 0.72f, seed + 999u, 0.0f);

        Detail::finalizeBotanicalCard(maps, 12.0f);
        return maps;
    }

    // -------------------------------------------------------------------------
    // 5. Lush Bush Foliage Card (dense broadleaf shrub spray)
    // -------------------------------------------------------------------------
    inline PbrMaterialMaps generateBushFoliageCluster(uint32_t size = 1024u, uint32_t seed = 5011u) {
        PbrMaterialMaps maps(size, size, /*isTileable=*/false, /*alphaCutout=*/true);
        maps.albedo = FloatImage4(size, size, glm::vec4(0.14f, 0.28f, 0.09f, 0.0f));
        maps.heightMap = FloatImage1(size, size, 0.0f);
        FloatImage1 zBuf(size, size, -1.0f);

        const glm::vec3 stemA(0.18f, 0.13f, 0.08f);
        const glm::vec3 stemB(0.24f, 0.20f, 0.11f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.95f}, {0.50f, 0.22f}, 0.014f, 0.004f, stemA, stemB, 0.10f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.80f}, {0.22f, 0.42f}, 0.009f, 0.003f, stemA, stemB, 0.12f);
        Detail::paintStemSegment(maps, zBuf, {0.50f, 0.76f}, {0.78f, 0.38f}, 0.009f, 0.003f, stemA, stemB, 0.12f);

        const glm::vec3 leafBase(0.10f, 0.26f, 0.08f);
        const glm::vec3 leafTip (0.28f, 0.50f, 0.16f);
        const glm::vec3 leafVein(0.36f, 0.54f, 0.20f);

        for (int i = 0; i < 32; ++i) {
            const float fi = static_cast<float>(i) / 31.0f;
            const float angle = (Detail::hash1(seed + static_cast<uint32_t>(i) * 29u) * 1.4f - 0.7f) * kPi - kPi * 0.5f;
            const float rad = 0.05f + 0.34f * std::sqrt(Detail::hash1(seed + static_cast<uint32_t>(i) * 53u));
            const float theta = Detail::hash1(seed + static_cast<uint32_t>(i) * 71u) * kTwoPi;
            const glm::vec2 pos(0.50f + std::cos(theta) * rad * 0.85f,
                                0.54f + std::sin(theta) * rad * 0.90f);
            const float len = 0.16f + 0.09f * Detail::hash1(seed + static_cast<uint32_t>(i) * 83u);
            const float hw  = len * 0.42f;
            Detail::paintLeaf(maps, zBuf, pos, angle, len, hw, LeafShape::OvalBroadleaf,
                              leafBase, leafTip, leafVein, 0.20f + 0.55f * fi,
                              seed + static_cast<uint32_t>(i) * 131u, 0.0f);
        }

        Detail::finalizeBotanicalCard(maps, 13.0f);
        return maps;
    }

} // namespace Botanical
} // namespace ProcTex
} // namespace Lu
