#pragma once

#include "ProcTexTypes.hpp"
#include "ProcTexNoise.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace Lu {
namespace ProcTex {
namespace Ops {

    // -------------------------------------------------------------------------
    // Height-Weighted Material Layer Blend (sharp, natural crevice transitions)
    // -------------------------------------------------------------------------
    inline float blendByHeight(float heightA, float heightB, float maskB, float contrast = 0.16f) {
        const float m = std::clamp(maskB, 0.0f, 1.0f);
        if (m <= 0.001f) return 0.0f;
        if (m >= 0.999f) return 1.0f;
        const float a = heightA + (1.0f - m);
        const float b = heightB + m;
        const float ma = std::max(a, b) - std::max(contrast, 1e-4f);
        const float bA = std::max(a - ma, 0.0f);
        const float bB = std::max(b - ma, 0.0f);
        return bB / std::max(bA + bB, 1e-6f);
    }

    // -------------------------------------------------------------------------
    // Reoriented Normal Mapping (RNM) - preserves macro & micro curvature
    // -------------------------------------------------------------------------
    inline glm::vec3 blendNormalsRNM(const glm::vec3& baseN, const glm::vec3& detailN) {
        const glm::vec3 t = glm::normalize(baseN) + glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 u = glm::normalize(detailN) * glm::vec3(-1.0f, -1.0f, 1.0f);
        const glm::vec3 r = t * (glm::dot(t, u) / std::max(t.z, 1e-4f)) - u;
        return glm::normalize(r);
    }

    inline FloatImage3 blendNormalMapsRNM(const FloatImage3& baseMap,
                                          const FloatImage3& detailMap,
                                          float detailWeight = 1.0f) {
        FloatImage3 out(baseMap.width, baseMap.height);
        const size_t n = baseMap.data.size();
        for (size_t i = 0; i < n; ++i) {
            const glm::vec3 d = glm::normalize(glm::mix(glm::vec3(0.0f, 0.0f, 1.0f), detailMap.data[i], detailWeight));
            out.data[i] = blendNormalsRNM(baseMap.data[i], d);
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // Height-to-Normal using 3x3 Scharr Operator (rotationally superior to Sobel)
    // -------------------------------------------------------------------------
    inline FloatImage3 computeNormalMapScharr(const FloatImage1& height,
                                              float strength,
                                              bool wrap = true) {
        const uint32_t W = height.width;
        const uint32_t H = height.height;
        FloatImage3 out(W, H, glm::vec3(0.0f, 0.0f, 1.0f));

        // Scale strength relative to 512px reference so 1024px maps keep consistent relief
        const float scale = strength * (static_cast<float>(W) / 512.0f) * (1.0f / 32.0f);

        for (uint32_t y = 0; y < H; ++y) {
            const int iy = static_cast<int>(y);
            for (uint32_t x = 0; x < W; ++x) {
                const int ix = static_cast<int>(x);
                const float tl = height.atWrapped(ix - 1, iy - 1, wrap);
                const float tc = height.atWrapped(ix,     iy - 1, wrap);
                const float tr = height.atWrapped(ix + 1, iy - 1, wrap);
                const float ml = height.atWrapped(ix - 1, iy,     wrap);
                const float mr = height.atWrapped(ix + 1, iy,     wrap);
                const float bl = height.atWrapped(ix - 1, iy + 1, wrap);
                const float bc = height.atWrapped(ix,     iy + 1, wrap);
                const float br = height.atWrapped(ix + 1, iy + 1, wrap);

                // Scharr 3x3 weights: [3, 10, 3]
                const float dx = (3.0f * tl + 10.0f * ml + 3.0f * bl)
                               - (3.0f * tr + 10.0f * mr + 3.0f * br);
                const float dy = (3.0f * tl + 10.0f * tc + 3.0f * tr)
                               - (3.0f * bl + 10.0f * bc + 3.0f * br);

                out.at(x, y) = glm::normalize(glm::vec3(dx * scale, dy * scale, 1.0f));
            }
        }
        return out;
    }

    // -------------------------------------------------------------------------
    // Multi-Radius Horizon Ambient Occlusion / Cavity from Heightfield
    // -------------------------------------------------------------------------
    inline FloatImage1 computeAmbientOcclusion(const FloatImage1& height,
                                               float strength = 1.0f,
                                               int maxRadiusPx = 8,
                                               bool wrap = true) {
        const uint32_t W = height.width;
        const uint32_t H = height.height;
        FloatImage1 ao(W, H, 1.0f);

        static constexpr std::array<glm::ivec2, 8> kDirs = {{
            { 1,  0}, {-1,  0}, { 0,  1}, { 0, -1},
            { 1,  1}, {-1,  1}, { 1, -1}, {-1, -1}
        }};

        const int r1 = std::max(1, maxRadiusPx / 4);
        const int r2 = std::max(2, maxRadiusPx / 2);
        const int r3 = std::max(3, maxRadiusPx);
        const std::array<int, 3> radii = {r1, r2, r3};

        for (uint32_t y = 0; y < H; ++y) {
            const int iy = static_cast<int>(y);
            for (uint32_t x = 0; x < W; ++x) {
                const int ix = static_cast<int>(x);
                const float h0 = height.at(x, y);

                float occSum = 0.0f;
                for (const auto& d : kDirs) {
                    const float dirLen = (d.x != 0 && d.y != 0) ? 1.41421356f : 1.0f;
                    float maxSlope = 0.0f;
                    for (int r : radii) {
                        const float hs = height.atWrapped(ix + d.x * r, iy + d.y * r, wrap);
                        const float dh = hs - h0;
                        if (dh > 0.0f) {
                            const float distNorm = static_cast<float>(r) * dirLen / static_cast<float>(r3);
                            const float slope = dh / (distNorm * 0.45f + 0.08f);
                            maxSlope = std::max(maxSlope, slope);
                        }
                    }
                    // Horizon angle sin(theta) approximation
                    occSum += maxSlope / std::sqrt(1.0f + maxSlope * maxSlope);
                }

                const float occ = (occSum / static_cast<float>(kDirs.size())) * strength;
                ao.at(x, y) = std::clamp(1.0f - occ, 0.15f, 1.0f);
            }
        }
        return ao;
    }

    // -------------------------------------------------------------------------
    // Alpha-Bleed Dilation (eliminates dark bilinear/mipmap fringes on leaf cards)
    // -------------------------------------------------------------------------
    inline void dilateAlphaBleed(PbrMaterialMaps& maps,
                                 float alphaThreshold = 0.05f,
                                 int iterations = 16) {
        const uint32_t W = maps.width;
        const uint32_t H = maps.height;
        const size_t N = static_cast<size_t>(W) * H;
        if (N == 0) return;

        std::vector<uint8_t> valid(N, 0u);
        for (size_t i = 0; i < N; ++i) {
            if (maps.albedo.data[i].a >= alphaThreshold) {
                valid[i] = 1u;
            }
        }

        std::vector<uint8_t> nextValid = valid;
        std::vector<glm::vec3> nextRgb(N);
        std::vector<glm::vec3> nextNorm(N);
        std::vector<float> nextRough(N);
        std::vector<float> nextAo(N);
        std::vector<float> nextTrans(N);

        for (int iter = 0; iter < iterations; ++iter) {
            bool anyChanged = false;
            for (size_t i = 0; i < N; ++i) {
                nextValid[i] = valid[i];
                nextRgb[i]   = glm::vec3(maps.albedo.data[i]);
                nextNorm[i]  = maps.normal.data[i];
                nextRough[i] = maps.roughness.data[i];
                nextAo[i]    = maps.ao.data[i];
                nextTrans[i] = maps.translucency.data[i];
            }

            for (uint32_t y = 0; y < H; ++y) {
                for (uint32_t x = 0; x < W; ++x) {
                    const size_t idx = static_cast<size_t>(y) * W + x;
                    if (valid[idx]) continue;

                    glm::vec3 rgbSum(0.0f);
                    glm::vec3 normSum(0.0f);
                    float roughSum = 0.0f;
                    float aoSum = 0.0f;
                    float transSum = 0.0f;
                    int count = 0;

                    for (int dy = -1; dy <= 1; ++dy) {
                        const int ny = static_cast<int>(y) + dy;
                        if (ny < 0 || ny >= static_cast<int>(H)) continue;
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dy == 0) continue;
                            const int nx = static_cast<int>(x) + dx;
                            if (nx < 0 || nx >= static_cast<int>(W)) continue;
                            const size_t nIdx = static_cast<size_t>(ny) * W + static_cast<size_t>(nx);
                            if (!valid[nIdx]) continue;

                            rgbSum   += glm::vec3(maps.albedo.data[nIdx]);
                            normSum  += maps.normal.data[nIdx];
                            roughSum += maps.roughness.data[nIdx];
                            aoSum    += maps.ao.data[nIdx];
                            transSum += maps.translucency.data[nIdx];
                            ++count;
                        }
                    }

                    if (count > 0) {
                        const float inv = 1.0f / static_cast<float>(count);
                        nextRgb[idx]   = rgbSum * inv;
                        const float nLen = glm::length(normSum);
                        nextNorm[idx]  = (nLen > 1e-4f) ? (normSum / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);
                        nextRough[idx] = roughSum * inv;
                        nextAo[idx]    = aoSum * inv;
                        nextTrans[idx] = transSum * inv;
                        nextValid[idx] = 1u;
                        anyChanged = true;
                    }
                }
            }

            for (size_t i = 0; i < N; ++i) {
                maps.albedo.data[i].r = nextRgb[i].r;
                maps.albedo.data[i].g = nextRgb[i].g;
                maps.albedo.data[i].b = nextRgb[i].b;
                maps.normal.data[i]   = nextNorm[i];
                maps.roughness.data[i]= nextRough[i];
                maps.ao.data[i]       = nextAo[i];
                maps.translucency.data[i] = nextTrans[i];
                valid[i] = nextValid[i];
            }
            if (!anyChanged) break;
        }
    }

    // Subtly bakes cavity AO into albedo RGB while preserving bright highlights
    inline void bakeAoIntoAlbedo(PbrMaterialMaps& maps, float aoInfluence = 0.35f) {
        const size_t N = maps.albedo.data.size();
        for (size_t i = 0; i < N; ++i) {
            const float mul = glm::mix(1.0f, maps.ao.data[i], aoInfluence);
            maps.albedo.data[i].r *= mul;
            maps.albedo.data[i].g *= mul;
            maps.albedo.data[i].b *= mul;
        }
    }

} // namespace Ops
} // namespace ProcTex
} // namespace Lu
