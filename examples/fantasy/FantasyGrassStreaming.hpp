#pragma once

#include "FantasyWorldConfig.hpp"
#include "FantasyTerrainGen.hpp"
#include "FantasyTerrainStreaming.hpp"
#include "GrassModule.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace Fantasy {

    struct GrassChunkRecord {
        glm::ivec2 coord{0, 0};
        flecs::entity chunkEntity{}; // null if chunk had 0 eligible blades (e.g., sheer cliff)
        uint32_t bladeCount{0};
    };

    // World singleton tracking Flecs-streamed Foliage48 grass MultiMesh chunks.
    struct GrassStreamingState {
        flecs::entity grassRoot{};   // World-origin parent carrying Transform + TransformGpu
        flecs::entity foliagePipe{}; // MultiMeshPipe::FoliageCompact
        flecs::entity bladeMesh{};   // Mesh::CompactGrassBlade
        bool enableMultiMesh{true};  // Set false in --headless tests without Vulkan renderer

        // Optional hook for Phase 5 (tree trunks, boulders, procedural campfires) to exclude grass.
        std::function<bool(float, float)> extraExclusionMask{};

        std::unordered_map<uint64_t, GrassChunkRecord> grassChunks{};
        glm::ivec2 lastFocusGrassChunk{0, 0};
        uint64_t totalGrassChunksCreated{0};
        uint64_t totalGrassChunksEvicted{0};
        uint64_t activeBladeCount{0};
    };

    struct GrassStreamingModule {
        static constexpr uint32_t kGrassSeedSalt = 0x47524153u; // "GRAS"

        static glm::ivec2 worldToGrassChunk(float wx, float wz, float grassChunkSz) {
            return glm::ivec2(
                static_cast<int>(std::floor(wx / grassChunkSz)),
                static_cast<int>(std::floor(wz / grassChunkSz))
            );
        }

        static std::string grassChunkName(glm::ivec2 c) {
            return "FantasyGrassChunk_" + std::to_string(c.x) + "_" + std::to_string(c.y);
        }

        // Biome-driven grass density, blade height range, and lush/dry tint colors.
        struct BiomeGrassStyle {
            float densityScale{1.0f};
            float heightMin{0.45f};
            float heightMax{1.05f};
            glm::vec3 lushColor{0.18f, 0.52f, 0.12f};
            glm::vec3 dryColor{0.42f, 0.48f, 0.14f};
        };

        static BiomeGrassStyle evaluateGrassStyle(const BiomeSample& b) {
            BiomeGrassStyle s{};
            s.densityScale = 1.00f * b.meadow
                           + 0.72f * b.oak
                           + 0.52f * b.pine
                           + 0.85f * b.mossy
                           + 0.24f * b.highland;

            s.heightMin = 0.48f * b.meadow
                        + 0.40f * b.oak
                        + 0.28f * b.pine
                        + 0.36f * b.mossy
                        + 0.22f * b.highland;

            s.heightMax = 1.12f * b.meadow
                        + 0.90f * b.oak
                        + 0.62f * b.pine
                        + 0.78f * b.mossy
                        + 0.52f * b.highland;

            const glm::vec3 meadowLush(0.18f, 0.54f, 0.13f), meadowDry(0.45f, 0.50f, 0.15f);
            const glm::vec3 oakLush   (0.20f, 0.48f, 0.12f), oakDry   (0.42f, 0.42f, 0.14f);
            const glm::vec3 pineLush  (0.12f, 0.34f, 0.11f), pineDry  (0.24f, 0.31f, 0.13f);
            const glm::vec3 mossyLush (0.11f, 0.44f, 0.18f), mossyDry (0.22f, 0.40f, 0.17f);
            const glm::vec3 highLush  (0.28f, 0.38f, 0.15f), highDry  (0.46f, 0.41f, 0.20f);

            s.lushColor = meadowLush * b.meadow + oakLush * b.oak + pineLush * b.pine
                        + mossyLush  * b.mossy  + highLush * b.highland;
            s.dryColor  = meadowDry  * b.meadow + oakDry  * b.oak + pineDry  * b.pine
                        + mossyDry   * b.mossy  + highDry * b.highland;
            return s;
        }

        static bool isBladeExcluded(const GrassStreamingState& gState, float x, float z) {
            // Keep the spawn campfire pit clear of grass.
            if (x * x + z * z < 2.25f * 2.25f) return true;
            if (gState.extraExclusionMask && gState.extraExclusionMask(x, z)) return true;
            return false;
        }

        static bool isClumpExcluded(const TerrainGenerator& gen,
                                    const GrassStreamingState& gState,
                                    float x, float z) {
            if (isBladeExcluded(gState, x, z)) return true;
            // Skip sheer cliff slopes (evaluated once per 0.18m clump for fast streaming).
            if (gen.sampleSlope(x, z) > gen.config().grassMaxSlope) return true;
            return false;
        }

        static void spawnGrassChunk(flecs::world& world,
                                    const TerrainGenerator& gen,
                                    GrassStreamingState& gState,
                                    glm::ivec2 coord) {
            const uint64_t key = TerrainGenerator::chunkKey(coord);
            if (gState.grassChunks.find(key) != gState.grassChunks.end()) return;

            const auto& cfg = gen.config();
            const float chunkSz = std::max(cfg.grassChunkSize, 4.0f);
            const float minX = static_cast<float>(coord.x) * chunkSz;
            const float minZ = static_cast<float>(coord.y) * chunkSz;
            const float centerX = minX + chunkSz * 0.5f;
            const float centerZ = minZ + chunkSz * 0.5f;

            // Sample chunk center biome to scale target blade count.
            const BiomeSample centerBiome = gen.sampleBiome(centerX, centerZ);
            const BiomeGrassStyle centerStyle = evaluateGrassStyle(centerBiome);
            const uint32_t targetBlades = static_cast<uint32_t>(
                std::round(static_cast<float>(cfg.grassBladesPerChunk) *
                           std::clamp(centerStyle.densityScale, 0.12f, 1.15f)));

            std::mt19937 rng(TerrainGenerator::chunkSeed(cfg.seed, coord, kGrassSeedSalt));
            std::uniform_real_distribution<float> dist01(0.0f, 1.0f);

            auto blades = std::make_shared<std::vector<Lu::Core::FoliageInstance>>();
            blades->reserve(targetBlades);

            float minY = 1e6f;
            float maxY = -1e6f;
            uint32_t attempts = 0;
            const uint32_t maxAttempts = std::max(targetBlades * 3u, 64u);

            while (blades->size() < targetBlades && attempts < maxAttempts) {
                ++attempts;
                const float clumpX = minX + dist01(rng) * chunkSz;
                const float clumpZ = minZ + dist01(rng) * chunkSz;
                if (isClumpExcluded(gen, gState, clumpX, clumpZ)) {
                    continue;
                }

                const BiomeSample clumpBiome = gen.sampleBiome(clumpX, clumpZ);
                const BiomeGrassStyle style = evaluateGrassStyle(clumpBiome);
                // Stochastic biome density rejection for smooth meadow-to-highland transitions.
                if (dist01(rng) > std::clamp(style.densityScale * 1.15f, 0.08f, 1.0f)) {
                    continue;
                }

                const float patch = Lu::Module::Grass::patchNoise(clumpX, clumpZ);
                const float clumpHeight = glm::mix(style.heightMin, style.heightMax,
                    std::clamp(patch * 0.70f + 0.30f * dist01(rng), 0.0f, 1.0f));
                const float clumpPhase = dist01(rng) * 6.2831853f;
                const int clumpSize = 5 + static_cast<int>(dist01(rng) * 7.0f);

                for (int k = 0; k < clumpSize && blades->size() < targetBlades; ++k) {
                    const float angle = dist01(rng) * 6.2831853f;
                    const float r = 0.02f + 0.18f * std::sqrt(dist01(rng));
                    const float x = clumpX + std::cos(angle) * r;
                    const float z = clumpZ + std::sin(angle) * r;
                    if (isBladeExcluded(gState, x, z)) {
                        continue;
                    }

                    const float y = gen.sampleHeight(x, z);
                    minY = std::min(minY, y);
                    maxY = std::max(maxY, y + clumpHeight);

                    const float outwardYaw = angle + (dist01(rng) - 0.5f) * 1.1f;
                    const float height = clumpHeight * (0.72f + 0.45f * dist01(rng));
                    const float arch = 0.25f + 0.55f * dist01(rng) + 0.25f * (r / 0.20f);

                    const float dryMix = std::clamp(1.0f - patch + (dist01(rng) - 0.5f) * 0.25f, 0.0f, 1.0f);
                    const glm::vec3 tint = glm::mix(style.lushColor, style.dryColor, dryMix)
                                         * (0.85f + 0.30f * dist01(rng));

                    Lu::Core::FoliageInstance b{};
                    b.posScale = glm::vec4(x, y, z, height);
                    b.rotBendPhase = glm::vec4(
                        outwardYaw,
                        arch,
                        0.75f + 0.55f * dist01(rng),
                        clumpPhase * 0.5f + dist01(rng) * 3.14159f
                    );
                    b.colorAoType = glm::vec4(tint, 0.22f + 0.10f * dist01(rng));
                    blades->push_back(b);
                }
            }

            if (blades->empty()) {
                gState.grassChunks.emplace(key, GrassChunkRecord{coord, flecs::entity::null(), 0u});
                ++gState.totalGrassChunksCreated;
                return;
            }

            // Shuffle once so GPU MultiMeshParams::setDistanceThinning drops blades uniformly.
            std::shuffle(blades->begin(), blades->end(), rng);
            const uint32_t bladeCount = static_cast<uint32_t>(blades->size());

            flecs::entity chunkEnt{};
            if (gState.enableMultiMesh && gState.grassRoot.is_valid() &&
                gState.foliagePipe.is_valid() && gState.bladeMesh.is_valid()) {
                const float centerY = 0.5f * (minY + maxY);
                const float halfY = 0.5f * (maxY - minY);
                const float cullR = std::sqrt(0.5f * chunkSz * chunkSz + halfY * halfY) + 0.75f;

                Lu::Component::MultiMeshParams baseParams{};
                baseParams.params[0] = glm::vec4(0.92f, 0.38f, cfg.grassWindStrength, cfg.grassWindSpeed);
                baseParams.params[1] = glm::vec4(0.11f, 0.34f, 0.06f, 1.0f);
                baseParams.params[6] = glm::vec4(1.25f, 0.0f, 0.0f, 0.0f);
                baseParams.setDistanceThinning(
                    cfg.grassThinStartDist, cfg.grassMaxDrawDist,
                    cfg.grassMinDensity, cfg.grassMinChunkBlades);

                auto payload = Lu::Core::MultiMeshRawPayload::from(
                    std::move(blades), Lu::Core::MultiMeshInstanceFormat::Foliage48);

                const std::string name = grassChunkName(coord);
                Lu::Component::MultiMesh grassMm{
                    gState.bladeMesh,
                    flecs::entity::null(),
                    gState.foliagePipe,
                    std::move(payload),
                    glm::vec4(centerX, centerY, centerZ, cullR),
                    Lu::Component::MultiMeshMode::Static
                };
                chunkEnt = world.entity(name.c_str())
                    .child_of(gState.grassRoot)
                    .set(std::move(grassMm))
                    .set(baseParams)
                    .set(Lu::Component::GrassChunkTag{
                        glm::vec3(centerX, centerY, centerZ),
                        cfg.grassWindStrength,
                        cfg.grassWindSpeed
                    });
            }

            gState.grassChunks.emplace(key, GrassChunkRecord{coord, chunkEnt, bladeCount});
            gState.activeBladeCount += bladeCount;
            ++gState.totalGrassChunksCreated;
        }

        static void evictGrassChunk(GrassStreamingState& gState, uint64_t key) {
            auto it = gState.grassChunks.find(key);
            if (it == gState.grassChunks.end()) return;

            if (it->second.chunkEntity.is_alive()) {
                it->second.chunkEntity.destruct();
            }
            if (gState.activeBladeCount >= it->second.bladeCount) {
                gState.activeBladeCount -= it->second.bladeCount;
            } else {
                gState.activeBladeCount = 0;
            }
            gState.grassChunks.erase(it);
            ++gState.totalGrassChunksEvicted;
        }

        // Prewarms immediate grass chunks around spawn so the meadow is lush on frame 1.
        static void prewarmAround(flecs::world& world, const glm::vec3& focusPos, int initialRadius = 2) {
            if (!world.has<TerrainStreamingState>() || !world.has<GrassStreamingState>()) return;
            const auto& tState = world.get<TerrainStreamingState>();
            auto& gState = world.get_mut<GrassStreamingState>();
            const auto& cfg = tState.generator.config();

            const glm::ivec2 fc = worldToGrassChunk(focusPos.x, focusPos.z, cfg.grassChunkSize);
            gState.lastFocusGrassChunk = fc;

            const int r = std::min(initialRadius, cfg.grassLoadRadiusChunks);
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    spawnGrassChunk(world, tState.generator, gState, fc + glm::ivec2(dx, dz));
                }
            }
        }

        explicit GrassStreamingModule(flecs::world& world) {
            world.component<GrassStreamingState>();
            if (!world.has<GrassStreamingState>()) {
                world.set<GrassStreamingState>({});
            }

            auto& gState = world.get_mut<GrassStreamingState>();
            if (gState.enableMultiMesh) {
                world.import<Lu::Module::Grass>();
                gState.foliagePipe = world.lookup("MultiMeshPipe::FoliageCompact");
                gState.bladeMesh   = world.lookup("Mesh::CompactGrassBlade");
                if (!gState.grassRoot.is_valid()) {
                    gState.grassRoot = world.entity("FantasyGrassRoot")
                        .set(Lu::Component::Transform{})
                        .add<Lu::Component::TransformGpu>();
                }
            }

            auto focusQuery = world.query<const Lu::Component::Transform, const Lu::Component::PhysicsFocus>();

            // Flecs immediate PreUpdate system: streams Foliage48 grass MultiMesh chunks
            // around PhysicsFocus with hysteresis and per-frame budgets.
            world.system("Fantasy::StreamGrassMultiMeshes")
                .kind(flecs::PreUpdate)
                .immediate()
                .run([focusQuery](flecs::iter& it) {
                    while (it.next()) {
                        flecs::world w = it.world();
                        if (!w.has<TerrainStreamingState>() || !w.has<GrassStreamingState>()) continue;

                        glm::vec3 focusPos(0.0f);
                        bool foundFocus = false;
                        focusQuery.each([&](const Lu::Component::Transform& tr, const Lu::Component::PhysicsFocus&) {
                            if (!foundFocus) {
                                focusPos = tr.position;
                                foundFocus = true;
                            }
                        });
                        if (!foundFocus) continue;

                        const auto& gen = w.get<TerrainStreamingState>().generator;
                        const auto& cfg = gen.config();
                        auto& gState = w.get_mut<GrassStreamingState>();

                        const glm::ivec2 fc = worldToGrassChunk(focusPos.x, focusPos.z, cfg.grassChunkSize);
                        gState.lastFocusGrassChunk = fc;

                        // ---- 1. Grass MultiMesh Chunk Eviction (farthest first) ----
                        {
                            std::vector<std::pair<int, uint64_t>> toEvict;
                            for (const auto& [key, rec] : gState.grassChunks) {
                                const int cheb = std::max(std::abs(rec.coord.x - fc.x),
                                                          std::abs(rec.coord.y - fc.y));
                                if (cheb > cfg.grassEvictRadiusChunks) {
                                    toEvict.push_back({cheb, key});
                                }
                            }
                            std::sort(toEvict.begin(), toEvict.end(),
                                      [](const auto& a, const auto& b) { return a.first > b.first; });

                            uint32_t evicted = 0;
                            for (const auto& [_, key] : toEvict) {
                                if (evicted >= cfg.maxGrassChunksEvictedPerFrame) break;
                                evictGrassChunk(gState, key);
                                ++evicted;
                            }
                        }

                        // ---- 2. Grass MultiMesh Chunk Creation (nearest first) ----
                        {
                            std::vector<std::pair<int, glm::ivec2>> toCreate;
                            const int r = cfg.grassLoadRadiusChunks;
                            for (int dz = -r; dz <= r; ++dz) {
                                for (int dx = -r; dx <= r; ++dx) {
                                    const glm::ivec2 c = fc + glm::ivec2(dx, dz);
                                    const uint64_t key = TerrainGenerator::chunkKey(c);
                                    if (gState.grassChunks.find(key) == gState.grassChunks.end()) {
                                        toCreate.push_back({dx * dx + dz * dz, c});
                                    }
                                }
                            }
                            std::sort(toCreate.begin(), toCreate.end(),
                                      [](const auto& a, const auto& b) { return a.first < b.first; });

                            uint32_t created = 0;
                            for (const auto& [_, c] : toCreate) {
                                if (created >= cfg.maxGrassChunksCreatedPerFrame) break;
                                spawnGrassChunk(w, gen, gState, c);
                                ++created;
                            }
                        }
                    }
                });
        }
    };

} // namespace Fantasy
