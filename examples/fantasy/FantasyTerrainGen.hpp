#pragma once

#include "FantasyWorldConfig.hpp"
#include "Vertex.hpp"
#include "PhysicsTerrain.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Fantasy {

    struct BiomeSample {
        BiomeId dominant{BiomeId::SunlitMeadow};
        float meadow{1.0f};
        float pine{0.0f};
        float oak{0.0f};
        float mossy{0.0f};
        float highland{0.0f};
        float moisture{0.5f};
        float temperature{0.5f};
        float ruggedness{0.0f};
    };

    // Deterministic seeded procedural terrain & biome generator.
    // All visual terrain chunks, Jolt HeightField chunks, grass chunks, and vegetation
    // query this exact evaluator so seams, heights, slopes, and biomes always agree.
    class TerrainGenerator {
    public:
        explicit TerrainGenerator(const WorldConfig& cfg = {})
            : cfg_(cfg), seedOffsetX_(hashToRange(cfg.seed, 17u) * 4096.0f),
              seedOffsetZ_(hashToRange(cfg.seed, 91u) * 4096.0f) {}

        const WorldConfig& config() const { return cfg_; }

        static uint64_t chunkKey(glm::ivec2 c) {
            return (static_cast<uint64_t>(static_cast<uint32_t>(c.x)) << 32) |
                   static_cast<uint64_t>(static_cast<uint32_t>(c.y));
        }

        static uint32_t chunkSeed(uint32_t worldSeed, glm::ivec2 c, uint32_t salt = 0u) {
            uint32_t h = worldSeed ^ (salt * 0x9e3779b9u);
            h ^= static_cast<uint32_t>(c.x) * 0x85ebca6bu;
            h = (h ^ (h >> 13)) * 0xc2b2ae35u;
            h ^= static_cast<uint32_t>(c.y) * 0x27d4eb2fu;
            h = (h ^ (h >> 15)) * 0x2c1b3c6du;
            return h ^ (h >> 16);
        }

        glm::ivec2 worldToChunk(float wx, float wz) const {
            const float cs = cfg_.chunkWorldSize();
            return glm::ivec2(
                static_cast<int>(std::floor(wx / cs)),
                static_cast<int>(std::floor(wz / cs))
            );
        }

        BiomeSample sampleBiome(float wx, float wz) const {
            const float x = wx + seedOffsetX_;
            const float z = wz + seedOffsetZ_;

            // Domain warp so biome borders curve organically instead of forming grid lines.
            const float warpX = fbm2(x * 0.0045f + 13.7f, z * 0.0045f - 7.3f, 2) * 38.0f;
            const float warpZ = fbm2(x * 0.0045f - 21.1f, z * 0.0045f + 19.4f, 2) * 38.0f;
            const float bx = x + warpX;
            const float bz = z + warpZ;

            const float moisture    = std::clamp(0.5f + 0.55f * fbm2(bx * 0.0032f + 101.0f, bz * 0.0032f + 47.0f, 3), 0.0f, 1.0f);
            const float temperature = std::clamp(0.5f + 0.55f * fbm2(bx * 0.0028f - 83.0f,  bz * 0.0028f + 129.0f, 3), 0.0f, 1.0f);
            const float ruggedRaw   = std::clamp(0.5f + 0.65f * fbm2(bx * 0.0036f + 211.0f, bz * 0.0036f - 167.0f, 3), 0.0f, 1.0f);
            const float ruggedness  = smoothstep(0.48f, 0.82f, ruggedRaw);

            // Force a welcoming Sunlit Meadow around the spawn clearing (0, 0).
            const float distFromSpawn = std::sqrt(wx * wx + wz * wz);
            const float spawnMeadowMask = 1.0f - smoothstep(18.0f, 52.0f, distFromSpawn);

            // Soft biome weights (normalized to sum to 1).
            float wHighland = ruggedness * 1.45f * (1.0f - spawnMeadowMask);
            float wMossy    = smoothstep(0.55f, 0.85f, moisture) * (1.0f - smoothstep(0.45f, 0.78f, temperature)) * (1.0f - ruggedness * 0.7f);
            float wPine     = smoothstep(0.35f, 0.72f, moisture) * (1.0f - smoothstep(0.40f, 0.70f, temperature)) * 1.15f;
            float wOak      = smoothstep(0.35f, 0.75f, moisture) * smoothstep(0.42f, 0.78f, temperature) * 1.10f;
            float wMeadow   = (1.0f - smoothstep(0.55f, 0.88f, moisture)) * 0.9f + 0.35f + spawnMeadowMask * 2.5f;

            // Suppress highland/pine directly in spawn clearing
            wPine *= (1.0f - spawnMeadowMask * 0.85f);
            wMossy *= (1.0f - spawnMeadowMask * 0.90f);

            const float sum = std::max(wMeadow + wPine + wOak + wMossy + wHighland, 1e-4f);
            BiomeSample s{};
            s.meadow      = wMeadow / sum;
            s.pine        = wPine / sum;
            s.oak         = wOak / sum;
            s.mossy       = wMossy / sum;
            s.highland    = wHighland / sum;
            s.moisture    = moisture;
            s.temperature = temperature;
            s.ruggedness  = ruggedness * (1.0f - spawnMeadowMask);

            // Dominant biome classification
            const std::array<std::pair<float, BiomeId>, 5> weights{{
                {s.meadow,   BiomeId::SunlitMeadow},
                {s.pine,     BiomeId::AncientPine},
                {s.oak,      BiomeId::OakGlade},
                {s.mossy,    BiomeId::MossyValley},
                {s.highland, BiomeId::RockyHighlands},
            }};
            float bestW = -1.0f;
            for (const auto& [w, id] : weights) {
                if (w > bestW) {
                    bestW = w;
                    s.dominant = id;
                }
            }
            return s;
        }

        // Exact deterministic world height Y(x, z) in meters.
        float sampleHeight(float wx, float wz) const {
            const float x = wx + seedOffsetX_;
            const float z = wz + seedOffsetZ_;

            const BiomeSample b = sampleBiome(wx, wz);

            // Broad continental rolling swells
            const float macro = fbm2(x * 0.0065f, z * 0.0065f, 4) * 9.5f;
            // Medium rolling meadow/forest hills
            const float hills = fbm2(x * 0.022f + 37.2f, z * 0.022f - 19.8f, 3) * 2.8f;
            // Subtle micro undulations for natural ground feel
            const float micro = fbm2(x * 0.085f - 11.4f, z * 0.085f + 29.1f, 2) * 0.35f;

            // Ridged rocky highland peaks
            const float ridge = ridgedFbm2(x * 0.011f + 71.0f, z * 0.011f - 53.0f, 4);
            const float highlandBoost = b.highland * (ridge * 22.0f + 3.5f);

            // Gentle valley depression in mossy areas
            const float valleyDip = -b.mossy * 2.6f;

            float h = macro * (0.55f + 0.65f * b.highland + 0.35f * b.pine)
                    + hills * (0.65f + 0.45f * b.oak + 0.55f * b.highland)
                    + micro
                    + highlandBoost
                    + valleyDip;

            // Smoothly flatten the spawn clearing around (0, 0) to y = 0 for the campfire & hero spawn.
            const float r = std::sqrt(wx * wx + wz * wz);
            const float clearingMask = smoothstep(cfg_.spawnClearingRadius,
                                                  cfg_.spawnClearingRadius + cfg_.spawnClearingBlend, r);
            return h * clearingMask;
        }

        glm::vec3 sampleNormal(float wx, float wz, float eps = 0.25f) const {
            const float hL = sampleHeight(wx - eps, wz);
            const float hR = sampleHeight(wx + eps, wz);
            const float hD = sampleHeight(wx, wz - eps);
            const float hU = sampleHeight(wx, wz + eps);
            return glm::normalize(glm::vec3(hL - hR, 2.0f * eps, hD - hU));
        }

        // Slope in [0, 1], where 0 = completely flat and 1 = vertical cliff.
        float sampleSlope(float wx, float wz) const {
            const glm::vec3 n = sampleNormal(wx, wz);
            return 1.0f - std::clamp(n.y, 0.0f, 1.0f);
        }

        // Classifies surface physics material for a terrain cell (Grass / Dirt / Rock).
        uint8_t sampleTerrainMaterial(float wx, float wz) const {
            const float slope = sampleSlope(wx, wz);
            const float h = sampleHeight(wx, wz);
            const BiomeSample b = sampleBiome(wx, wz);
            if (slope > 0.22f || (b.highland > 0.45f && h > 9.0f)) {
                return kMatRock;
            }
            const float r = std::sqrt(wx * wx + wz * wz);
            if (r < cfg_.spawnClearingRadius * 0.65f) {
                return kMatDirt;
            }
            if (b.mossy > 0.52f && slope > 0.10f) {
                return kMatDirt;
            }
            return kMatGrass;
        }

        // Builds row-major height array (sampleCount^2) and per-cell material indices ((sampleCount-1)^2)
        // for Jolt HeightFieldShape. Shared borders sample identical world coordinates.
        void buildPhysicsChunkData(glm::ivec2 coord,
                                   std::vector<float>& outHeights,
                                   std::vector<uint8_t>& outMaterialIndices) const {
            const uint32_t N = cfg_.terrainSampleCount;
            const float cell = cfg_.terrainCellSize;
            const float chunkSz = cfg_.chunkWorldSize();
            const float ox = static_cast<float>(coord.x) * chunkSz;
            const float oz = static_cast<float>(coord.y) * chunkSz;

            outHeights.resize(static_cast<size_t>(N) * N);
            for (uint32_t z = 0; z < N; ++z) {
                const float wz = oz + static_cast<float>(z) * cell;
                for (uint32_t x = 0; x < N; ++x) {
                    const float wx = ox + static_cast<float>(x) * cell;
                    outHeights[static_cast<size_t>(z) * N + x] = sampleHeight(wx, wz);
                }
            }

            const uint32_t cells = N - 1u;
            outMaterialIndices.resize(static_cast<size_t>(cells) * cells);
            const float invCell = 1.0f / std::max(cell, 1e-4f);
            for (uint32_t z = 0; z < cells; ++z) {
                const float wz = oz + (static_cast<float>(z) + 0.5f) * cell;
                for (uint32_t x = 0; x < cells; ++x) {
                    const float wx = ox + (static_cast<float>(x) + 0.5f) * cell;
                    const float h00 = outHeights[static_cast<size_t>(z) * N + x];
                    const float h10 = outHeights[static_cast<size_t>(z) * N + (x + 1u)];
                    const float h01 = outHeights[static_cast<size_t>(z + 1u) * N + x];
                    const float h11 = outHeights[static_cast<size_t>(z + 1u) * N + (x + 1u)];
                    const float avgH = 0.25f * (h00 + h10 + h01 + h11);
                    const float dhdx = 0.5f * ((h10 - h00) + (h11 - h01)) * invCell;
                    const float dhdz = 0.5f * ((h01 - h00) + (h11 - h10)) * invCell;
                    const float ny = 1.0f / std::sqrt(dhdx * dhdx + 1.0f + dhdz * dhdz);
                    const float slope = 1.0f - ny;

                    uint8_t mat = kMatGrass;
                    const float r2 = wx * wx + wz * wz;
                    const float dirtR = cfg_.spawnClearingRadius * 0.65f;
                    if (slope > 0.22f || avgH > 10.5f) {
                        mat = kMatRock;
                    } else if (r2 < dirtR * dirtR) {
                        mat = kMatDirt;
                    }
                    outMaterialIndices[static_cast<size_t>(z) * cells + x] = mat;
                }
            }
        }

        static std::vector<Lu::Component::TerrainMaterialDef> defaultPhysicsMaterials() {
            return {
                {.name = "Grass", .surfaceId = kMatGrass, .friction = 0.85f, .restitution = 0.0f},
                {.name = "Dirt",  .surfaceId = kMatDirt,  .friction = 0.78f, .restitution = 0.0f},
                {.name = "Rock",  .surfaceId = kMatRock,  .friction = 0.60f, .restitution = 0.05f},
            };
        }

        // Builds a visual terrain chunk mesh in local chunk space [0..chunkWorldSize]^2
        // with continuous cross-seam normals, biome vertex colors, tiled world UVs, and CW winding.
        void buildVisualChunkMesh(glm::ivec2 coord,
                                  std::vector<Lu::Vertex::Mesh>& outVerts,
                                  std::vector<uint32_t>& outIndices) const {
            const uint32_t N = cfg_.terrainSampleCount;
            const uint32_t grid = N - 1u;
            const float cell = cfg_.terrainCellSize;
            const float chunkSz = cfg_.chunkWorldSize();
            const float ox = static_cast<float>(coord.x) * chunkSz;
            const float oz = static_cast<float>(coord.y) * chunkSz;

            outVerts.clear();
            outIndices.clear();
            outVerts.reserve(static_cast<size_t>(N) * N);
            outIndices.reserve(static_cast<size_t>(grid) * grid * 6u);

            for (uint32_t gz = 0; gz <= grid; ++gz) {
                const float localZ = static_cast<float>(gz) * cell;
                const float wz = oz + localZ;
                for (uint32_t gx = 0; gx <= grid; ++gx) {
                    const float localX = static_cast<float>(gx) * cell;
                    const float wx = ox + localX;

                    const float y = sampleHeight(wx, wz);
                    const glm::vec3 n = sampleNormal(wx, wz);
                    const float slope = 1.0f - std::clamp(n.y, 0.0f, 1.0f);
                    const glm::vec4 splat = evaluateTerrainSplatWeights(wx, wz, y, slope);

                    // Seamless world-space tiled UVs (repeats every 3.5 meters)
                    const glm::vec2 uv(wx / 3.5f, wz / 3.5f);
                    outVerts.push_back(Lu::Vertex::Mesh{
                        {localX, y, localZ},
                        n,
                        splat,
                        uv
                    });
                }
            }

            const uint32_t stride = grid + 1u;
            for (uint32_t gz = 0; gz < grid; ++gz) {
                for (uint32_t gx = 0; gx < grid; ++gx) {
                    const uint32_t i00 = gz * stride + gx;
                    const uint32_t i10 = i00 + 1u;
                    const uint32_t i01 = i00 + stride;
                    const uint32_t i11 = i01 + 1u;
                    // Clockwise winding (VK_FRONT_FACE_CLOCKWISE)
                    outIndices.push_back(i00); outIndices.push_back(i10); outIndices.push_back(i01);
                    outIndices.push_back(i10); outIndices.push_back(i11); outIndices.push_back(i01);
                }
            }
        }

    private:
        // Evaluates normalized 4-layer biome splat weights (R=Meadow, G=Moss, B=Dirt, A=Rock)
        // for shader/terrain_splat_pbr.frag.
        glm::vec4 evaluateTerrainSplatWeights(float wx, float wz, float y, float slope) const {
            const BiomeSample b = sampleBiome(wx, wz);
            float wMeadow = b.meadow + b.oak * 0.55f;
            float wMoss   = b.pine * 0.85f + b.mossy + b.oak * 0.45f;
            float wDirt   = b.pine * 0.15f;
            float wRock   = b.highland * 0.85f;

            // Steep slopes & high elevations expose highland cliff rock
            const float cliff = smoothstep(0.14f, 0.34f, slope);
            const float highAlt = smoothstep(8.5f, 14.5f, y);
            wRock += cliff * 1.4f + highAlt * 0.55f;

            // Warm dirt floor inside spawn clearing
            const float r = std::sqrt(wx * wx + wz * wz);
            const float clearing = 1.0f - smoothstep(cfg_.spawnClearingRadius * 0.25f, cfg_.spawnClearingRadius * 0.78f, r);
            wDirt += clearing * 1.15f;

            const float sum = std::max(wMeadow + wMoss + wDirt + wRock, 1e-4f);
            return glm::vec4(wMeadow / sum, wMoss / sum, wDirt / sum, wRock / sum);
        }

        glm::vec3 evaluateTerrainColor(float wx, float wz, float y, float slope) const {
            const BiomeSample b = sampleBiome(wx, wz);

            const glm::vec3 meadowCol(0.30f, 0.44f, 0.19f);
            const glm::vec3 pineCol  (0.18f, 0.27f, 0.14f);
            const glm::vec3 oakCol   (0.28f, 0.37f, 0.16f);
            const glm::vec3 mossyCol (0.16f, 0.32f, 0.20f);
            const glm::vec3 highCol  (0.36f, 0.34f, 0.29f);
            const glm::vec3 rockCol  (0.35f, 0.34f, 0.33f);
            const glm::vec3 dirtCol  (0.31f, 0.23f, 0.15f);
            const glm::vec3 snowCap  (0.76f, 0.79f, 0.82f);

            glm::vec3 col = meadowCol * b.meadow
                          + pineCol   * b.pine
                          + oakCol    * b.oak
                          + mossyCol  * b.mossy
                          + highCol   * b.highland;

            // Subtle fine-grained ground variation
            const float patch = fbm2((wx + seedOffsetX_) * 0.06f, (wz + seedOffsetZ_) * 0.06f, 2);
            col *= (0.90f + 0.18f * patch);

            // Warm dirt clearing right around spawn campfire
            const float r = std::sqrt(wx * wx + wz * wz);
            const float clearingDirt = 1.0f - smoothstep(2.2f, 5.2f, r);
            col = glm::mix(col, dirtCol, clearingDirt * 0.82f);

            // Exposed cliff rock on steeper slopes
            const float rockBlend = smoothstep(0.14f, 0.34f, slope);
            col = glm::mix(col, rockCol * (0.88f + 0.20f * patch), rockBlend);

            // Light alpine frost dusting on very high highland ridges
            const float alpineBlend = smoothstep(16.0f, 23.0f, y) * (1.0f - smoothstep(0.25f, 0.45f, slope));
            col = glm::mix(col, snowCap, alpineBlend * 0.65f);

            return col;
        }

        static float smoothstep(float e0, float e1, float x) {
            const float t = std::clamp((x - e0) / std::max(e1 - e0, 1e-5f), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        static float hashToRange(uint32_t seed, uint32_t salt) {
            uint32_t h = seed ^ (salt * 0x9e3779b9u);
            h = (h ^ (h >> 16)) * 0x85ebca6bu;
            h = (h ^ (h >> 13)) * 0xc2b2ae35u;
            h ^= (h >> 16);
            return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u);
        }

        static float hash2D(int ix, int iz) {
            uint32_t h = static_cast<uint32_t>(ix) * 374761393u + static_cast<uint32_t>(iz) * 668265263u;
            h = (h ^ (h >> 13)) * 1274126177u;
            h ^= (h >> 16);
            return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u);
        }

        // Smooth quintic 2D value noise in [-1, 1].
        static float valueNoise2(float x, float z) {
            const int ix = static_cast<int>(std::floor(x));
            const int iz = static_cast<int>(std::floor(z));
            const float fx = x - static_cast<float>(ix);
            const float fz = z - static_cast<float>(iz);
            const float ux = fx * fx * fx * (fx * (fx * 6.0f - 15.0f) + 10.0f);
            const float uz = fz * fz * fz * (fz * (fz * 6.0f - 15.0f) + 10.0f);

            const float a = hash2D(ix,     iz);
            const float b = hash2D(ix + 1, iz);
            const float c = hash2D(ix,     iz + 1);
            const float d = hash2D(ix + 1, iz + 1);

            const float v0 = a + (b - a) * ux;
            const float v1 = c + (d - c) * ux;
            return (v0 + (v1 - v0) * uz) * 2.0f - 1.0f;
        }

        static float fbm2(float x, float z, int octaves) {
            float sum = 0.0f;
            float amp = 0.5f;
            float freq = 1.0f;
            float norm = 0.0f;
            for (int i = 0; i < octaves; ++i) {
                sum += valueNoise2(x * freq, z * freq) * amp;
                norm += amp;
                freq *= 2.03f;
                amp *= 0.5f;
            }
            return sum / std::max(norm, 1e-5f);
        }

        // Ridged multifractal noise in [0, 1] for highland ridges.
        static float ridgedFbm2(float x, float z, int octaves) {
            float sum = 0.0f;
            float amp = 0.5f;
            float freq = 1.0f;
            float norm = 0.0f;
            for (int i = 0; i < octaves; ++i) {
                const float n = 1.0f - std::abs(valueNoise2(x * freq, z * freq));
                sum += (n * n) * amp;
                norm += amp;
                freq *= 2.11f;
                amp *= 0.48f;
            }
            return sum / std::max(norm, 1e-5f);
        }

        WorldConfig cfg_{};
        float seedOffsetX_{0.0f};
        float seedOffsetZ_{0.0f};
    };

} // namespace Fantasy
