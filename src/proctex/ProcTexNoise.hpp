#pragma once

#include "ProcTexTypes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Lu {
namespace ProcTex {
namespace Noise {

    // -------------------------------------------------------------------------
    // Curve & Remapping Primitives
    // -------------------------------------------------------------------------
    inline float smoothstep(float e0, float e1, float x) {
        const float t = std::clamp((x - e0) / std::max(e1 - e0, 1e-6f), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    inline float smootherstep(float e0, float e1, float x) {
        const float t = std::clamp((x - e0) / std::max(e1 - e0, 1e-6f), 0.0f, 1.0f);
        return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    }

    inline float quintic(float t) {
        return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
    }

    inline float remap(float v, float inLo, float inHi, float outLo = 0.0f, float outHi = 1.0f) {
        const float t = std::clamp((v - inLo) / std::max(inHi - inLo, 1e-6f), 0.0f, 1.0f);
        return outLo + t * (outHi - outLo);
    }

    inline float bias(float x, float b) {
        const float cx = std::clamp(x, 0.0f, 1.0f);
        const float cb = std::clamp(b, 1e-4f, 1.0f - 1e-4f);
        return cx / (((1.0f / cb - 2.0f) * (1.0f - cx)) + 1.0f);
    }

    inline float gain(float x, float g) {
        const float cx = std::clamp(x, 0.0f, 1.0f);
        if (cx < 0.5f) return bias(cx * 2.0f, g) * 0.5f;
        return bias(cx * 2.0f - 1.0f, 1.0f - g) * 0.5f + 0.5f;
    }

    inline float terrace(float x, int steps, float sharpness = 0.5f) {
        const float s = static_cast<float>(std::max(steps, 1));
        const float v = std::clamp(x, 0.0f, 1.0f) * s;
        const float i = std::floor(v);
        const float f = v - i;
        const float k = std::clamp(sharpness, 0.01f, 0.99f);
        const float smoothed = smoothstep(0.5f - 0.5f * (1.0f - k), 0.5f + 0.5f * (1.0f - k), f);
        return std::clamp((i + smoothed) / s, 0.0f, 1.0f);
    }

    // -------------------------------------------------------------------------
    // Deterministic Periodic Integer Hashing
    // -------------------------------------------------------------------------
    inline uint32_t hashInt2Periodic(int ix, int iy, int periodX, int periodY, uint32_t seed) {
        const int wx = wrapIndex(ix, std::max(periodX, 1));
        const int wy = wrapIndex(iy, std::max(periodY, 1));
        uint32_t h = seed * 0x9e3779b9u
                   ^ (static_cast<uint32_t>(wx) * 0x85ebca6bu)
                   ^ (static_cast<uint32_t>(wy) * 0xc2b2ae35u);
        h ^= (h >> 16);
        h *= 0x7feb352du;
        h ^= (h >> 15);
        h *= 0x846ca68bu;
        h ^= (h >> 16);
        return h;
    }

    inline float hashFloatPeriodic(int ix, int iy, int periodX, int periodY, uint32_t seed) {
        return static_cast<float>(hashInt2Periodic(ix, iy, periodX, periodY, seed) & 0x00ffffffu)
             / static_cast<float>(0x01000000u);
    }

    inline glm::vec2 grad2Periodic(int ix, int iy, int periodX, int periodY, uint32_t seed) {
        const uint32_t h = hashInt2Periodic(ix, iy, periodX, periodY, seed);
        const float angle = (static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u)) * kTwoPi;
        return glm::vec2(std::cos(angle), std::sin(angle));
    }

    // -------------------------------------------------------------------------
    // Strictly Tileable 2D Perlin Gradient Noise in [0, 1]
    // -------------------------------------------------------------------------
    inline float periodicPerlin(float u, float v, int periodX, int periodY, uint32_t seed) {
        const int px = std::max(periodX, 1);
        const int py = std::max(periodY, 1);
        const float fx = u * static_cast<float>(px);
        const float fy = v * static_cast<float>(py);
        const int ix = static_cast<int>(std::floor(fx));
        const int iy = static_cast<int>(std::floor(fy));
        const float tx = fx - static_cast<float>(ix);
        const float ty = fy - static_cast<float>(iy);

        const glm::vec2 g00 = grad2Periodic(ix,     iy,     px, py, seed);
        const glm::vec2 g10 = grad2Periodic(ix + 1, iy,     px, py, seed);
        const glm::vec2 g01 = grad2Periodic(ix,     iy + 1, px, py, seed);
        const glm::vec2 g11 = grad2Periodic(ix + 1, iy + 1, px, py, seed);

        const float n00 = glm::dot(g00, glm::vec2(tx,        ty));
        const float n10 = glm::dot(g10, glm::vec2(tx - 1.0f, ty));
        const float n01 = glm::dot(g01, glm::vec2(tx,        ty - 1.0f));
        const float n11 = glm::dot(g11, glm::vec2(tx - 1.0f, ty - 1.0f));

        const float ux = quintic(tx);
        const float uy = quintic(ty);
        const float val = glm::mix(glm::mix(n00, n10, ux), glm::mix(n01, n11, ux), uy);
        // Perlin 2D theoretical range is [-sqrt(2)/2, +sqrt(2)/2] (~[-0.707, 0.707])
        return std::clamp(val * 0.70710678f + 0.5f, 0.0f, 1.0f);
    }

    // -------------------------------------------------------------------------
    // Tileable Multi-Octave fBm, Ridged Multifractal & Billow Noise in [0, 1]
    // -------------------------------------------------------------------------
    inline float periodicFbm(float u, float v, int basePX, int basePY,
                             int octaves, uint32_t seed, float gainVal = 0.5f) {
        float sum = 0.0f;
        float amp = 1.0f;
        float norm = 0.0f;
        int px = std::max(basePX, 1);
        int py = std::max(basePY, 1);
        for (int i = 0; i < octaves; ++i) {
            sum += periodicPerlin(u, v, px, py, seed + static_cast<uint32_t>(i) * 101u) * amp;
            norm += amp;
            px *= 2;
            py *= 2;
            amp *= gainVal;
        }
        return sum / std::max(norm, 1e-6f);
    }

    inline float periodicRidged(float u, float v, int basePX, int basePY,
                                int octaves, uint32_t seed, float sharpness = 1.6f) {
        float sum = 0.0f;
        float amp = 1.0f;
        float norm = 0.0f;
        float weight = 1.0f;
        int px = std::max(basePX, 1);
        int py = std::max(basePY, 1);
        for (int i = 0; i < octaves; ++i) {
            const float n = periodicPerlin(u, v, px, py, seed + static_cast<uint32_t>(i) * 137u);
            float ridge = 1.0f - std::abs(n * 2.0f - 1.0f);
            ridge = std::pow(std::clamp(ridge, 0.0f, 1.0f), sharpness) * weight;
            weight = std::clamp(ridge * 1.6f, 0.2f, 1.0f);
            sum += ridge * amp;
            norm += amp;
            px *= 2;
            py *= 2;
            amp *= 0.5f;
        }
        return std::clamp(sum / std::max(norm, 1e-6f), 0.0f, 1.0f);
    }

    inline float periodicBillow(float u, float v, int basePX, int basePY,
                                int octaves, uint32_t seed) {
        float sum = 0.0f;
        float amp = 1.0f;
        float norm = 0.0f;
        int px = std::max(basePX, 1);
        int py = std::max(basePY, 1);
        for (int i = 0; i < octaves; ++i) {
            const float n = periodicPerlin(u, v, px, py, seed + static_cast<uint32_t>(i) * 163u);
            sum += std::abs(n * 2.0f - 1.0f) * amp;
            norm += amp;
            px *= 2;
            py *= 2;
            amp *= 0.5f;
        }
        return std::clamp(sum / std::max(norm, 1e-6f), 0.0f, 1.0f);
    }

    // Tileable 2D domain warp offset in UV space
    inline glm::vec2 domainWarp(float u, float v, int basePX, int basePY,
                                int octaves, float strength, uint32_t seed) {
        const float wx = (periodicFbm(u, v, basePX, basePY, octaves, seed) - 0.5f) * 2.0f * strength;
        const float wy = (periodicFbm(u, v, basePX, basePY, octaves, seed + 4099u) - 0.5f) * 2.0f * strength;
        return glm::vec2(wx, wy);
    }

    // -------------------------------------------------------------------------
    // Tileable 2D Worley / Voronoi (F1, F2, Edge distance, SmoothF1, CellId)
    // -------------------------------------------------------------------------
    struct WorleySample {
        float f1{1.0f};
        float f2{1.0f};
        float edge{1.0f};
        float smoothF1{1.0f};
        float cellId{0.0f};
        glm::vec2 toCenter{0.0f};
    };

    inline WorleySample periodicWorley(float u, float v, int cellsX, int cellsY,
                                       uint32_t seed, float jitter = 0.92f) {
        const int cxN = std::max(cellsX, 1);
        const int cyN = std::max(cellsY, 1);
        const float fx = u * static_cast<float>(cxN);
        const float fy = v * static_cast<float>(cyN);
        const int cx = static_cast<int>(std::floor(fx));
        const int cy = static_cast<int>(std::floor(fy));

        float f1 = 1e6f;
        float f2 = 1e6f;
        float bestId = 0.0f;
        glm::vec2 bestDelta(0.0f);

        // Smooth-min accumulator for organic rounded cells
        float smoothSum = 0.0f;
        constexpr float kSmoothK = 14.0f;

        for (int dy = -1; dy <= 1; ++dy) {
            for (int dx = -1; dx <= 1; ++dx) {
                const int nx = cx + dx;
                const int ny = cy + dy;
                const uint32_t h1 = hashInt2Periodic(nx, ny, cxN, cyN, seed);
                const uint32_t h2 = hashInt2Periodic(nx, ny, cxN, cyN, seed + 7919u);

                const float ox = 0.5f + (static_cast<float>(h1 & 0xffffu) / 65536.0f - 0.5f) * jitter;
                const float oy = 0.5f + (static_cast<float>(h2 & 0xffffu) / 65536.0f - 0.5f) * jitter;

                const float px = static_cast<float>(nx) + ox;
                const float py = static_cast<float>(ny) + oy;
                const glm::vec2 delta(px - fx, py - fy);
                const float dist = glm::length(delta);

                smoothSum += std::exp(-kSmoothK * dist);

                if (dist < f1) {
                    f2 = f1;
                    f1 = dist;
                    bestDelta = delta;
                    bestId = static_cast<float>((h1 >> 16) & 0xffffu) / 65536.0f;
                } else if (dist < f2) {
                    f2 = dist;
                }
            }
        }

        const float smoothF1 = std::clamp(-std::log(std::max(smoothSum, 1e-6f)) / kSmoothK, 0.0f, 1.5f);
        return WorleySample{f1, f2, f2 - f1, smoothF1, bestId, bestDelta};
    }

    // Tileable anisotropic directional fiber noise (bark grain, turf blades, striations).
    // Uses integer shear (shearU, shearV) so periodicity on [0, 1]^2 is 100% preserved!
    inline float periodicAnisotropicFibers(float u, float v, int freqAcross, int freqAlong,
                                           int octaves, uint32_t seed, int shearV = 0) {
        const float su = u + static_cast<float>(shearV) * v;
        return periodicFbm(su, v, std::max(freqAcross, 1), std::max(freqAlong, 1), octaves, seed, 0.52f);
    }

} // namespace Noise
} // namespace ProcTex
} // namespace Lu
