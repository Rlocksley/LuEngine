#pragma once

#include "Global.hpp"
#include "ResourceHelpers.hpp"
#include "Texture.hpp"
#include "component/Material.hpp"
#include "flecs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace Fantasy {
namespace Textures {

    constexpr uint32_t kTexSize = 512u;
    constexpr const char* kAssetDir = "asset/texture/fantasy";
    constexpr const char* kVersionStampFile = ".fantasy_tex_v3";

    struct PbrTextureSet {
        flecs::entity albedo{};
        flecs::entity normal{};
        flecs::entity roughness{};
    };

    struct MaterialPalette {
        PbrTextureSet terrainGround{};
        PbrTextureSet pineBark{};
        PbrTextureSet oakBark{};
        PbrTextureSet birchBark{};
        PbrTextureSet pineNeedles{};
        PbrTextureSet foliageLeaves{};
        PbrTextureSet mossyStone{};

        Lu::Component::Material terrain{};
        Lu::Component::Material pineBarkMat{};
        Lu::Component::Material pineLeafMat{};
        Lu::Component::Material oakBarkMat{};
        Lu::Component::Material oakLeafMat{};
        Lu::Component::Material birchBarkMat{};
        Lu::Component::Material birchLeafMat{};
        Lu::Component::Material bushMat{};
        Lu::Component::Material fernMat{};
        Lu::Component::Material wildflowerMat{};
        Lu::Component::Material mushroomMat{};
        Lu::Component::Material stoneMat{};
        Lu::Component::Material standingStoneMat{};
    };

    namespace Detail {

        inline uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
            static uint32_t table[256];
            static bool initialized = false;
            if (!initialized) {
                for (uint32_t n = 0; n < 256; ++n) {
                    uint32_t c = n;
                    for (int k = 0; k < 8; ++k) {
                        c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
                    }
                    table[n] = c;
                }
                initialized = true;
            }
            uint32_t c = crc;
            for (size_t i = 0; i < len; ++i) {
                c = table[(c ^ data[i]) & 0xffu] ^ (c >> 8);
            }
            return c;
        }

        inline void appendBE32(std::vector<uint8_t>& out, uint32_t v) {
            out.push_back(static_cast<uint8_t>((v >> 24) & 0xffu));
            out.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
            out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
            out.push_back(static_cast<uint8_t>(v & 0xffu));
        }

        inline void appendPngChunk(std::vector<uint8_t>& out, const char type[4],
                                   const uint8_t* data, size_t len) {
            appendBE32(out, static_cast<uint32_t>(len));
            const size_t typePos = out.size();
            out.insert(out.end(), type, type + 4);
            if (len > 0) out.insert(out.end(), data, data + len);
            const uint32_t crc = crc32Update(0xffffffffu, out.data() + typePos, 4 + len) ^ 0xffffffffu;
            appendBE32(out, crc);
        }

        inline bool writePngRgba(const std::filesystem::path& path,
                                 uint32_t width, uint32_t height,
                                 const std::vector<uint8_t>& rgba) {
            const size_t rowBytes = static_cast<size_t>(width) * 4u;
            const size_t rawSize = static_cast<size_t>(height) * (1u + rowBytes);
            std::vector<uint8_t> raw;
            raw.reserve(rawSize);
            for (uint32_t y = 0; y < height; ++y) {
                raw.push_back(0u);
                const uint8_t* row = rgba.data() + static_cast<size_t>(y) * rowBytes;
                raw.insert(raw.end(), row, row + rowBytes);
            }

            std::vector<uint8_t> zlib;
            zlib.reserve(raw.size() + (raw.size() / 65535u + 2u) * 5u + 6u);
            zlib.push_back(0x78u);
            zlib.push_back(0x01u);

            uint32_t adlerA = 1u, adlerB = 0u;
            for (uint8_t b : raw) {
                adlerA = (adlerA + b) % 65521u;
                adlerB = (adlerB + adlerA) % 65521u;
            }

            size_t pos = 0;
            while (pos < raw.size()) {
                const size_t chunkLen = std::min<size_t>(65535u, raw.size() - pos);
                const bool isLast = (pos + chunkLen >= raw.size());
                zlib.push_back(isLast ? 0x01u : 0x00u);
                const uint16_t len16 = static_cast<uint16_t>(chunkLen);
                const uint16_t nlen16 = static_cast<uint16_t>(~len16);
                zlib.push_back(static_cast<uint8_t>(len16 & 0xffu));
                zlib.push_back(static_cast<uint8_t>((len16 >> 8) & 0xffu));
                zlib.push_back(static_cast<uint8_t>(nlen16 & 0xffu));
                zlib.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xffu));
                zlib.insert(zlib.end(), raw.begin() + pos, raw.begin() + pos + chunkLen);
                pos += chunkLen;
            }
            appendBE32(zlib, (adlerB << 16) | adlerA);

            std::vector<uint8_t> png;
            png.reserve(zlib.size() + 64u);
            static constexpr uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
            png.insert(png.end(), kSig, kSig + 8);

            std::vector<uint8_t> ihdr;
            appendBE32(ihdr, width);
            appendBE32(ihdr, height);
            ihdr.push_back(8u);
            ihdr.push_back(6u);
            ihdr.push_back(0u);
            ihdr.push_back(0u);
            ihdr.push_back(0u);
            appendPngChunk(png, "IHDR", ihdr.data(), ihdr.size());
            appendPngChunk(png, "IDAT", zlib.data(), zlib.size());
            appendPngChunk(png, "IEND", nullptr, 0);

            std::ofstream ofs(path, std::ios::binary);
            if (!ofs) return false;
            ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
            return ofs.good();
        }

        inline uint8_t linearToSrgbU8(float v) {
            const float c = std::clamp(v, 0.0f, 1.0f);
            const float s = (c <= 0.0031308f) ? (c * 12.92f)
                                              : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
            return static_cast<uint8_t>(std::clamp(std::round(s * 255.0f), 0.0f, 255.0f));
        }

        inline float smoothstep(float e0, float e1, float x) {
            const float t = std::clamp((x - e0) / std::max(e1 - e0, 1e-5f), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        inline uint32_t hashInt2(int ix, int iy, int periodX, int periodY, uint32_t seed) {
            const int wx = ((ix % periodX) + periodX) % periodX;
            const int wy = ((iy % periodY) + periodY) % periodY;
            uint32_t h = seed * 0x9e3779b9u
                       ^ (static_cast<uint32_t>(wx) * 374761393u)
                       ^ (static_cast<uint32_t>(wy) * 668265263u);
            h = (h ^ (h >> 13)) * 1274126177u;
            return h ^ (h >> 16);
        }

        inline float hashPeriodic(int ix, int iy, int periodX, int periodY, uint32_t seed) {
            return static_cast<float>(hashInt2(ix, iy, periodX, periodY, seed) & 0x00ffffffu)
                 / static_cast<float>(0x01000000u);
        }

        inline float periodicNoise(float u, float v, int periodX, int periodY, uint32_t seed) {
            const float fx = u * static_cast<float>(periodX);
            const float fy = v * static_cast<float>(periodY);
            const int ix = static_cast<int>(std::floor(fx));
            const int iy = static_cast<int>(std::floor(fy));
            const float tx = fx - static_cast<float>(ix);
            const float ty = fy - static_cast<float>(iy);
            const float ux = tx * tx * (3.0f - 2.0f * tx);
            const float uy = ty * ty * (3.0f - 2.0f * ty);

            const float a = hashPeriodic(ix,     iy,     periodX, periodY, seed);
            const float b = hashPeriodic(ix + 1, iy,     periodX, periodY, seed);
            const float c = hashPeriodic(ix,     iy + 1, periodX, periodY, seed);
            const float d = hashPeriodic(ix + 1, iy + 1, periodX, periodY, seed);
            return glm::mix(glm::mix(a, b, ux), glm::mix(c, d, ux), uy);
        }

        inline float periodicFbm(float u, float v, int basePX, int basePY, int octaves, uint32_t seed) {
            float sum = 0.0f;
            float amp = 0.5f;
            float norm = 0.0f;
            int px = basePX;
            int py = basePY;
            for (int i = 0; i < octaves; ++i) {
                sum += periodicNoise(u, v, px, py, seed + static_cast<uint32_t>(i) * 31u) * amp;
                norm += amp;
                px *= 2;
                py *= 2;
                amp *= 0.5f;
            }
            return sum / std::max(norm, 1e-5f);
        }

        // Tileable 2D Worley/Voronoi returning (f1 = nearest dist, f2 - f1 = edge distance, cellId in [0,1]).
        struct WorleySample {
            float f1{1.0f};
            float edge{1.0f};
            float cellId{0.0f};
        };

        inline WorleySample periodicWorley(float u, float v, int cellsX, int cellsY, uint32_t seed) {
            const float fx = u * static_cast<float>(cellsX);
            const float fy = v * static_cast<float>(cellsY);
            const int cx = static_cast<int>(std::floor(fx));
            const int cy = static_cast<int>(std::floor(fy));

            float f1 = 1e6f;
            float f2 = 1e6f;
            float bestId = 0.0f;

            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    const int nx = cx + dx;
                    const int ny = cy + dy;
                    const uint32_t h1 = hashInt2(nx, ny, cellsX, cellsY, seed);
                    const uint32_t h2 = hashInt2(nx, ny, cellsX, cellsY, seed + 7919u);
                    const float px = static_cast<float>(nx) + static_cast<float>(h1 & 0xffffu) / 65536.0f;
                    const float py = static_cast<float>(ny) + static_cast<float>(h2 & 0xffffu) / 65536.0f;
                    const float ddx = px - fx;
                    const float ddy = py - fy;
                    const float dist = std::sqrt(ddx * ddx + ddy * ddy);
                    if (dist < f1) {
                        f2 = f1;
                        f1 = dist;
                        bestId = static_cast<float>((h1 >> 16) & 0xffffu) / 65536.0f;
                    } else if (dist < f2) {
                        f2 = dist;
                    }
                }
            }
            return {f1, f2 - f1, bestId};
        }

        template<typename EvalFn>
        inline bool generatePbrSet(const std::filesystem::path& dir,
                                   const std::string& baseName,
                                   float normalStrength,
                                   bool forceRegenerate,
                                   EvalFn&& evalPixel) {
            const auto albedoPath = dir / (baseName + "_albedo.png");
            const auto normalPath = dir / (baseName + "_normal.png");
            const auto roughPath  = dir / (baseName + "_roughness.png");

            if (!forceRegenerate &&
                std::filesystem::exists(albedoPath) &&
                std::filesystem::exists(normalPath) &&
                std::filesystem::exists(roughPath)) {
                return true;
            }

            const uint32_t W = kTexSize;
            const uint32_t H = kTexSize;
            std::vector<uint8_t> albedoRgba(static_cast<size_t>(W) * H * 4u);
            std::vector<uint8_t> normalRgba(static_cast<size_t>(W) * H * 4u);
            std::vector<uint8_t> roughRgba (static_cast<size_t>(W) * H * 4u);
            std::vector<float> heightMap(static_cast<size_t>(W) * H);

            for (uint32_t y = 0; y < H; ++y) {
                const float v = static_cast<float>(y) / static_cast<float>(H);
                for (uint32_t x = 0; x < W; ++x) {
                    const float u = static_cast<float>(x) / static_cast<float>(W);
                    glm::vec3 col(0.5f);
                    float h = 0.5f;
                    float r = 0.8f;
                    evalPixel(u, v, col, h, r);

                    const size_t idx = (static_cast<size_t>(y) * W + x) * 4u;
                    albedoRgba[idx + 0] = linearToSrgbU8(col.r);
                    albedoRgba[idx + 1] = linearToSrgbU8(col.g);
                    albedoRgba[idx + 2] = linearToSrgbU8(col.b);
                    albedoRgba[idx + 3] = 255u;

                    const uint8_t rByte = linearToSrgbU8(r);
                    roughRgba[idx + 0] = rByte;
                    roughRgba[idx + 1] = rByte;
                    roughRgba[idx + 2] = rByte;
                    roughRgba[idx + 3] = 255u;

                    heightMap[static_cast<size_t>(y) * W + x] = h;
                }
            }

            // Compute crisp tangent-space normals from periodic heightfield Sobel gradients.
            for (uint32_t y = 0; y < H; ++y) {
                const uint32_t ym = (y + H - 1u) % H;
                const uint32_t yp = (y + 1u) % H;
                for (uint32_t x = 0; x < W; ++x) {
                    const uint32_t xm = (x + W - 1u) % W;
                    const uint32_t xp = (x + 1u) % W;
                    const float tl = heightMap[static_cast<size_t>(ym) * W + xm];
                    const float tc = heightMap[static_cast<size_t>(ym) * W + x];
                    const float tr = heightMap[static_cast<size_t>(ym) * W + xp];
                    const float ml = heightMap[static_cast<size_t>(y)  * W + xm];
                    const float mr = heightMap[static_cast<size_t>(y)  * W + xp];
                    const float bl = heightMap[static_cast<size_t>(yp) * W + xm];
                    const float bc = heightMap[static_cast<size_t>(yp) * W + x];
                    const float br = heightMap[static_cast<size_t>(yp) * W + xp];

                    const float dx = (tl + 2.0f * ml + bl) - (tr + 2.0f * mr + br);
                    const float dy = (tl + 2.0f * tc + tr) - (bl + 2.0f * bc + br);

                    const glm::vec3 n = glm::normalize(glm::vec3(
                        dx * normalStrength * 0.25f,
                        dy * normalStrength * 0.25f,
                        1.0f));
                    const size_t idx = (static_cast<size_t>(y) * W + x) * 4u;
                    normalRgba[idx + 0] = linearToSrgbU8(n.x * 0.5f + 0.5f);
                    normalRgba[idx + 1] = linearToSrgbU8(n.y * 0.5f + 0.5f);
                    normalRgba[idx + 2] = linearToSrgbU8(n.z * 0.5f + 0.5f);
                    normalRgba[idx + 3] = 255u;
                }
            }

            return writePngRgba(albedoPath, W, H, albedoRgba) &&
                   writePngRgba(normalPath, W, H, normalRgba) &&
                   writePngRgba(roughPath,  W, H, roughRgba);
        }

    } // namespace Detail

    // Generates all 7 high-contrast tileable PBR texture sets (21 PNG files) in asset/texture/fantasy/.
    inline bool ensureGeneratedTexturesOnDisk(const std::filesystem::path& assetDir = kAssetDir) {
        std::error_code ec;
        std::filesystem::create_directories(assetDir, ec);
        if (ec) {
            std::cerr << "[FantasyTextures] Failed to create dir: " << assetDir << "\n";
            return false;
        }

        const auto stampPath = assetDir / kVersionStampFile;
        const bool forceRegen = !std::filesystem::exists(stampPath);

        bool ok = true;

        // 1. Natural organic earthy turf/moss/soil ground (modulates cleanly with biome vertex colors)
        ok = ok && Detail::generatePbrSet(assetDir, "terrain_ground", 12.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const float warpX = (Detail::periodicFbm(u, v, 4, 4, 3, 7u) - 0.5f) * 0.12f;
                const float warpY = (Detail::periodicFbm(u, v, 4, 4, 3, 13u) - 0.5f) * 0.12f;
                const float macro = Detail::periodicFbm(u + warpX, v + warpY, 4, 4, 4, 11u);
                const float clod  = Detail::periodicFbm(u, v, 12, 12, 4, 29u);
                const float grit  = Detail::periodicFbm(u, v, 32, 32, 3, 47u);
                const float bladeA = Detail::periodicNoise(u * 1.0f + v * 0.25f, v, 48, 24, 67u);
                const float bladeB = Detail::periodicNoise(u * 1.0f - v * 0.30f, v, 32, 56, 83u);

                const float patchMask  = Detail::smoothstep(0.32f, 0.68f, macro);
                const float tuftDetail = Detail::smoothstep(0.28f, 0.76f, 0.5f * bladeA + 0.5f * bladeB);
                const float soilGrain  = Detail::smoothstep(0.22f, 0.78f, 0.6f * clod + 0.4f * grit);

                const glm::vec3 richSoil  (0.36f, 0.30f, 0.22f);
                const glm::vec3 mossyTurf (0.62f, 0.70f, 0.50f);
                const glm::vec3 sunlitTip (0.86f, 0.92f, 0.74f);

                col = glm::mix(richSoil, mossyTurf, patchMask);
                col = glm::mix(col * 0.80f, sunlitTip, tuftDetail * (0.30f + 0.35f * patchMask));
                col *= (0.76f + 0.42f * soilGrain);

                h = std::clamp(0.38f * macro + 0.32f * soilGrain + 0.30f * tuftDetail, 0.0f, 1.0f);
                r = std::clamp(0.90f - 0.14f * tuftDetail - 0.08f * grit, 0.68f, 0.96f);
            });

        // 2. Pine bark (organic vertically furrowed reddish-brown conifer bark)
        ok = ok && Detail::generatePbrSet(assetDir, "pine_bark", 20.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const float warp = (Detail::periodicFbm(u, v, 4, 2, 3, 101u) - 0.5f) * 0.09f;
                const float furrow1 = Detail::periodicFbm(u + warp, v, 20, 4, 4, 107u);
                const float furrow2 = Detail::periodicFbm(u * 1.0f - warp * 0.6f, v, 36, 8, 3, 113u);
                const float ridge   = 1.0f - std::abs(furrow1 * 2.0f - 1.0f);
                const float flake   = Detail::smoothstep(0.25f, 0.82f, 0.62f * ridge + 0.38f * furrow2);
                h = std::clamp(flake, 0.0f, 1.0f);

                const glm::vec3 fissure(0.05f, 0.025f, 0.015f);
                const glm::vec3 midBark(0.26f, 0.14f, 0.08f);
                const glm::vec3 warmTip(0.42f, 0.24f, 0.13f);
                col = glm::mix(fissure, midBark, Detail::smoothstep(0.15f, 0.65f, h));
                col = glm::mix(col, warmTip, Detail::smoothstep(0.62f, 0.94f, h));
                r = std::clamp(0.92f - 0.16f * h, 0.72f, 0.98f);
            });

        // 3. Oak bark (gnarled dark grey-brown ridged bark with soft moss patches)
        ok = ok && Detail::generatePbrSet(assetDir, "oak_bark", 22.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const float warp = (Detail::periodicFbm(u, v, 5, 3, 3, 201u) - 0.5f) * 0.11f;
                const float ridgeA = 1.0f - std::abs(Detail::periodicFbm(u + warp, v, 16, 4, 4, 211u) * 2.0f - 1.0f);
                const float rough  = Detail::periodicFbm(u, v, 28, 12, 3, 223u);
                h = std::clamp(0.60f * ridgeA + 0.40f * rough, 0.0f, 1.0f);

                const glm::vec3 fissure(0.045f, 0.038f, 0.030f);
                const glm::vec3 bark   (0.26f, 0.21f, 0.155f);
                const glm::vec3 moss   (0.15f, 0.26f, 0.11f);
                col = glm::mix(fissure, bark, Detail::smoothstep(0.18f, 0.78f, h));
                const float mossMask = Detail::smoothstep(0.56f, 0.76f, Detail::periodicFbm(u, v, 5, 5, 3, 229u));
                col = glm::mix(col, moss, mossMask * 0.50f);
                r = std::clamp(0.94f - 0.14f * h, 0.74f, 0.98f);
            });

        // 4. Birch bark (crisp pale cream papery bark with horizontal dark lenticels)
        ok = ok && Detail::generatePbrSet(assetDir, "birch_bark", 18.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const float paper = Detail::periodicFbm(u, v, 6, 12, 3, 307u);
                const float band  = Detail::periodicFbm(u, v, 3, 36, 3, 313u);
                const float lenticel = Detail::smoothstep(0.58f, 0.68f, band);
                h = std::clamp(0.75f + 0.20f * paper - 0.65f * lenticel, 0.0f, 1.0f);

                const glm::vec3 cream(0.84f, 0.81f, 0.74f);
                const glm::vec3 dark (0.05f, 0.045f, 0.04f);
                col = glm::mix(cream * (0.84f + 0.20f * paper), dark, lenticel);
                r = std::clamp(0.62f + 0.30f * lenticel, 0.55f, 0.95f);
            });

        // 5. Pine needles (crisp clustered evergreen needle sprays)
        ok = ok && Detail::generatePbrSet(assetDir, "pine_needles", 22.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const auto  clump   = Detail::periodicWorley(u, v, 14, 14, 401u);
                const float needle1 = Detail::periodicNoise(u + v * 0.5f, v, 56, 20, 409u);
                const float needle2 = Detail::periodicNoise(u - v * 0.5f, v, 56, 20, 419u);
                const float spikes  = Detail::smoothstep(0.28f, 0.78f, std::max(needle1, needle2));
                h = std::clamp(0.45f * (1.0f - clump.f1) + 0.55f * spikes, 0.0f, 1.0f);

                const glm::vec3 deep(0.03f, 0.11f, 0.04f);
                const glm::vec3 mid (0.12f, 0.30f, 0.11f);
                const glm::vec3 tip (0.26f, 0.48f, 0.19f);
                col = glm::mix(deep, mid, Detail::smoothstep(0.20f, 0.62f, h));
                col = glm::mix(col, tip, Detail::smoothstep(0.65f, 0.95f, h));
                r = std::clamp(0.78f - 0.22f * spikes, 0.52f, 0.90f);
            });

        // 6. Broadleaf canopy foliage (crisp overlapping Worley leaf silhouettes, neutral-tinted)
        ok = ok && Detail::generatePbrSet(assetDir, "foliage_leaves", 22.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const auto leafA = Detail::periodicWorley(u, v, 16, 16, 503u);
                const auto leafB = Detail::periodicWorley(u + 0.37f, v + 0.19f, 24, 24, 521u);
                const float dA = 1.0f - Detail::smoothstep(0.15f, 0.65f, leafA.f1);
                const float dB = 1.0f - Detail::smoothstep(0.12f, 0.60f, leafB.f1);
                h = std::clamp(std::max(dA * 0.90f, dB), 0.0f, 1.0f);

                const float shade = 0.26f + 0.84f * h * (0.75f + 0.35f * leafA.cellId);
                col = glm::vec3(shade * 0.90f, shade * 1.06f, shade * 0.82f);
                r = std::clamp(0.76f - 0.24f * h, 0.48f, 0.88f);
            });

        // 7. Natural weathered mossy granite (layered fBm strata + subtle fracture lines + moss)
        ok = ok && Detail::generatePbrSet(assetDir, "mossy_stone", 18.0f, forceRegen,
            [](float u, float v, glm::vec3& col, float& h, float& r) {
                const float warpX = (Detail::periodicFbm(u, v, 4, 4, 3, 599u) - 0.5f) * 0.10f;
                const float warpY = (Detail::periodicFbm(u, v, 4, 4, 3, 603u) - 0.5f) * 0.10f;
                const float strata = Detail::periodicFbm(u + warpX, v + warpY, 6, 10, 4, 601u);
                const float ridge  = 1.0f - std::abs(Detail::periodicFbm(u + warpX, v, 8, 8, 3, 607u) * 2.0f - 1.0f);
                const float grit   = Detail::periodicFbm(u, v, 28, 28, 3, 613u);
                const float crack  = Detail::smoothstep(0.06f, 0.28f, ridge);
                h = std::clamp(0.45f * strata + 0.30f * crack + 0.25f * grit, 0.0f, 1.0f);

                const glm::vec3 darkRock (0.15f, 0.15f, 0.16f);
                const glm::vec3 midRock  (0.44f, 0.43f, 0.41f);
                const glm::vec3 lightRock(0.64f, 0.63f, 0.60f);
                const glm::vec3 moss     (0.17f, 0.33f, 0.13f);

                col = glm::mix(darkRock, midRock, Detail::smoothstep(0.18f, 0.65f, h));
                col = glm::mix(col, lightRock, Detail::smoothstep(0.65f, 0.92f, h) * 0.65f);
                const float mossPatch = Detail::smoothstep(0.54f, 0.74f, Detail::periodicFbm(u, v, 5, 5, 3, 619u));
                col = glm::mix(col, moss, mossPatch * 0.60f);
                r = std::clamp(0.88f - 0.18f * grit, 0.64f, 0.96f);
            });

        if (ok && forceRegen) {
            std::ofstream stamp(stampPath);
            stamp << "v3\n";
        }
        return ok;
    }

    inline PbrTextureSet registerPbrSet(flecs::world& world, const std::string& namePrefix, const std::string& baseName) {
        const std::string dir = std::string(kAssetDir) + "/";
        PbrTextureSet s{};
        s.albedo    = Lu::Assets::registerTexture(world, namePrefix + "::Albedo",    dir + baseName + "_albedo.png");
        s.normal    = Lu::Assets::registerTexture(world, namePrefix + "::Normal",    dir + baseName + "_normal.png");
        s.roughness = Lu::Assets::registerTexture(world, namePrefix + "::Roughness", dir + baseName + "_roughness.png");
        return s;
    }

    inline Lu::Component::Material makeTexturedMaterial(const PbrTextureSet& set,
                                                        const glm::vec4& albedoTint,
                                                        const glm::vec4& ambient,
                                                        float roughness = 0.85f,
                                                        float metallic = 0.0f) {
        Lu::Component::Material m{};
        m.textures[0] = set.albedo;
        m.textures[1] = set.normal;
        m.textures[2] = set.roughness;
        m.albedo = albedoTint;
        m.ambient = ambient;
        m.roughness = roughness;
        m.metallic = metallic;
        return m;
    }

    inline MaterialPalette registerFantasyMaterialPalette(flecs::world& world) {
        ensureGeneratedTexturesOnDisk();

        MaterialPalette p{};
        p.terrainGround = registerPbrSet(world, "Tex::Fantasy::TerrainGround", "terrain_ground");
        p.pineBark      = registerPbrSet(world, "Tex::Fantasy::PineBark",      "pine_bark");
        p.oakBark       = registerPbrSet(world, "Tex::Fantasy::OakBark",       "oak_bark");
        p.birchBark     = registerPbrSet(world, "Tex::Fantasy::BirchBark",     "birch_bark");
        p.pineNeedles   = registerPbrSet(world, "Tex::Fantasy::PineNeedles",   "pine_needles");
        p.foliageLeaves = registerPbrSet(world, "Tex::Fantasy::FoliageLeaves", "foliage_leaves");
        p.mossyStone    = registerPbrSet(world, "Tex::Fantasy::MossyStone",    "mossy_stone");

        p.terrain          = makeTexturedMaterial(p.terrainGround, {1.00f, 1.00f, 1.00f, 1.0f}, {0.22f, 0.24f, 0.26f, 1.0f}, 0.88f);
        p.pineBarkMat      = makeTexturedMaterial(p.pineBark,      {1.00f, 1.00f, 1.00f, 1.0f}, {0.16f, 0.14f, 0.12f, 1.0f}, 0.90f);
        p.pineLeafMat      = makeTexturedMaterial(p.pineNeedles,   {1.05f, 1.12f, 1.02f, 1.0f}, {0.14f, 0.18f, 0.14f, 1.0f}, 0.82f);
        p.oakBarkMat       = makeTexturedMaterial(p.oakBark,       {1.00f, 1.00f, 1.00f, 1.0f}, {0.16f, 0.15f, 0.13f, 1.0f}, 0.90f);
        p.oakLeafMat       = makeTexturedMaterial(p.foliageLeaves, {0.34f, 0.56f, 0.22f, 1.0f}, {0.14f, 0.20f, 0.11f, 1.0f}, 0.80f);
        p.birchBarkMat     = makeTexturedMaterial(p.birchBark,     {1.00f, 1.00f, 1.00f, 1.0f}, {0.22f, 0.22f, 0.20f, 1.0f}, 0.78f);
        p.birchLeafMat     = makeTexturedMaterial(p.foliageLeaves, {0.58f, 0.72f, 0.24f, 1.0f}, {0.18f, 0.22f, 0.12f, 1.0f}, 0.76f);
        p.bushMat          = makeTexturedMaterial(p.foliageLeaves, {0.28f, 0.52f, 0.20f, 1.0f}, {0.12f, 0.18f, 0.10f, 1.0f}, 0.82f);
        p.fernMat          = makeTexturedMaterial(p.foliageLeaves, {0.32f, 0.64f, 0.24f, 1.0f}, {0.14f, 0.20f, 0.12f, 1.0f}, 0.74f);
        p.wildflowerMat    = Lu::Component::Material{.albedo = {1.0f, 1.0f, 1.0f, 1.0f}, .ambient = {0.24f, 0.24f, 0.24f, 1.0f}, .roughness = 0.68f};
        p.mushroomMat      = Lu::Component::Material{.albedo = {1.0f, 1.0f, 1.0f, 1.0f}, .ambient = {0.22f, 0.20f, 0.18f, 1.0f}, .roughness = 0.62f};
        p.stoneMat         = makeTexturedMaterial(p.mossyStone,    {1.08f, 1.08f, 1.08f, 1.0f}, {0.20f, 0.20f, 0.22f, 1.0f}, 0.86f);
        p.standingStoneMat = makeTexturedMaterial(p.mossyStone,    {0.94f, 0.98f, 1.05f, 1.0f}, {0.20f, 0.21f, 0.24f, 1.0f}, 0.84f);
        return p;
    }

} // namespace Textures
} // namespace Fantasy
