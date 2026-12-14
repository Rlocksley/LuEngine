#pragma once

#include "FantasyWorldConfig.hpp"
#include "FantasyTerrainGen.hpp"
#include "ResourceHelpers.hpp"
#include "PhysicsModule.hpp"
#include "component/Material.hpp"
#include "component/Mesh.hpp"
#include "component/Static.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Fantasy {

    struct VisualTerrainChunkRecord {
        glm::ivec2 coord{0, 0};
        flecs::entity parentEntity{};
        flecs::entity meshEntity{};
        std::string meshName{};
    };

    struct PhysicsTerrainChunkRecord {
        glm::ivec2 coord{0, 0};
        flecs::entity chunkEntity{};
    };

    // World singleton holding terrain generator, active streamed chunks, and telemetry counters.
    struct TerrainStreamingState {
        TerrainGenerator generator{};
        flecs::entity terrainPipe{};
        Lu::Component::Material terrainMaterial{
            .albedo    = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f),
            .ambient   = glm::vec4(0.18f, 0.20f, 0.22f, 1.0f),
            .emission  = glm::vec4(0.0f),
            .roughness = 0.88f,
            .metallic  = 0.0f
        };
        bool enableVisuals{true};

        std::unordered_map<uint64_t, VisualTerrainChunkRecord> visualChunks{};
        std::unordered_map<uint64_t, PhysicsTerrainChunkRecord> physicsChunks{};

        glm::ivec2 lastFocusChunk{0, 0};
        uint64_t totalVisualCreated{0};
        uint64_t totalVisualEvicted{0};
        uint64_t totalPhysicsCreated{0};
        uint64_t totalPhysicsEvicted{0};
    };

    struct TerrainStreamingModule {
        static std::string visualMeshName(glm::ivec2 c) {
            return "Mesh::FantasyTerrain_" + std::to_string(c.x) + "_" + std::to_string(c.y);
        }

        static std::string visualEntityName(glm::ivec2 c) {
            return "FantasyTerrainChunk_" + std::to_string(c.x) + "_" + std::to_string(c.y);
        }

        static flecs::entity spawnPhysicsChunk(flecs::world& world,
                                               TerrainStreamingState& state,
                                               glm::ivec2 coord,
                                               bool startActive) {
            const uint64_t key = TerrainGenerator::chunkKey(coord);
            if (auto it = state.physicsChunks.find(key); it != state.physicsChunks.end()) {
                if (it->second.chunkEntity.is_alive()) {
                    return it->second.chunkEntity;
                }
                state.physicsChunks.erase(it);
            }

            std::vector<float> heights;
            std::vector<uint8_t> matIndices;
            state.generator.buildPhysicsChunkData(coord, heights, matIndices);

            const auto& cfg = state.generator.config();
            const float size = cfg.chunkWorldSize();
            Lu::Component::TerrainChunk c{};
            c.coord = coord;
            c.sampleCount = cfg.terrainSampleCount;
            c.cellSize = cfg.terrainCellSize;
            c.heightScale = 1.0f;
            c.heights = std::move(heights);
            c.materials = TerrainGenerator::defaultPhysicsMaterials();
            c.materialIndices = std::move(matIndices);

            auto& streamCfg = world.ensure<Lu::Component::PhysicsStreamingConfig>();
            streamCfg.chunkWorldSize = size;
            Lu::Component::GetStreamingConfig().chunkWorldSize = size;
            c.origin = glm::vec3(
                streamCfg.gridOriginXZ.x + static_cast<float>(coord.x) * size,
                0.0f,
                streamCfg.gridOriginXZ.y + static_cast<float>(coord.y) * size);

            auto& ctx = world.ensure<Lu::Component::PhysicsWorldContext>();
            const int64_t physKey = Lu::Component::TerrainIndex::key(coord);
            if (auto old = ctx.terrainChunks.find(physKey); old != ctx.terrainChunks.end()) {
                flecs::entity prev(world, old->second);
                if (prev.is_alive()) prev.destruct();
            }

            flecs::entity chunkEnt = world.entity();
            ctx.terrainChunks[physKey] = chunkEnt.id();
            Lu::Component::GetTerrainIndex().chunks[physKey] = chunkEnt.id();

            if (startActive) chunkEnt.add<Lu::Component::PhysicsActive>();
            else             chunkEnt.add<Lu::Component::PhysicsInactive>();
            chunkEnt.set<Lu::Component::TerrainChunk>(std::move(c));
            chunkEnt.add<Lu::Component::PhysicsBodyDirty>();

            state.physicsChunks.emplace(key, PhysicsTerrainChunkRecord{coord, chunkEnt});
            ++state.totalPhysicsCreated;
            return chunkEnt;
        }

        static void evictPhysicsChunk(TerrainStreamingState& state, uint64_t key) {
            auto it = state.physicsChunks.find(key);
            if (it == state.physicsChunks.end()) return;
            if (it->second.chunkEntity.is_alive()) {
                it->second.chunkEntity.destruct();
            }
            state.physicsChunks.erase(it);
            ++state.totalPhysicsEvicted;
        }

        static void spawnVisualChunk(flecs::world& world,
                                     TerrainStreamingState& state,
                                     glm::ivec2 coord) {
            if (!state.enableVisuals || !state.terrainPipe.is_valid()) return;

            const uint64_t key = TerrainGenerator::chunkKey(coord);
            if (state.visualChunks.find(key) != state.visualChunks.end()) return;

            std::vector<Lu::Vertex::Mesh> verts;
            std::vector<uint32_t> indices;
            state.generator.buildVisualChunkMesh(coord, verts, indices);

            const std::string meshName = visualMeshName(coord);
            const flecs::entity meshGeom = Lu::Assets::registerMeshGeometry(
                world, meshName, verts, indices);

            const float chunkSz = state.generator.config().chunkWorldSize();
            Lu::Component::Transform tr{};
            tr.position = glm::vec3(
                static_cast<float>(coord.x) * chunkSz,
                0.0f,
                static_cast<float>(coord.y) * chunkSz);

            const std::string entName = visualEntityName(coord);
            const flecs::entity parent = world.entity(entName.c_str())
                .add<Lu::Component::Static>()
                .set(tr)
                .add<Lu::Component::TransformGpu>();

            const flecs::entity child = world.entity((entName + "_Mesh").c_str())
                .child_of(parent)
                .set(Lu::Component::Mesh{
                    .mesh = meshGeom,
                    .pipeline = state.terrainPipe
                })
                .set(state.terrainMaterial);

            state.visualChunks.emplace(key, VisualTerrainChunkRecord{coord, parent, child, meshName});
            ++state.totalVisualCreated;
        }

        static void evictVisualChunk(flecs::world& world,
                                     TerrainStreamingState& state,
                                     uint64_t key) {
            auto it = state.visualChunks.find(key);
            if (it == state.visualChunks.end()) return;

            if (it->second.meshEntity.is_alive()) {
                it->second.meshEntity.destruct();
            }
            if (it->second.parentEntity.is_alive()) {
                it->second.parentEntity.destruct();
            }
            Lu::Assets::unregisterMeshGeometry(world, it->second.meshName);

            state.visualChunks.erase(it);
            ++state.totalVisualEvicted;
        }

        // Synchronously populates the initial physics (and optionally visual) neighborhood
        // around `focusPos` so the Adventurer starts on solid ground on frame 1.
        static void prewarmAround(flecs::world& world,
                                  const glm::vec3& focusPos,
                                  int initialVisualRadius = 3) {
            auto& state = world.get_mut<TerrainStreamingState>();
            const auto& cfg = state.generator.config();
            const glm::ivec2 fc = state.generator.worldToChunk(focusPos.x, focusPos.z);
            state.lastFocusChunk = fc;

            for (int dz = -cfg.physicsLoadRadiusChunks; dz <= cfg.physicsLoadRadiusChunks; ++dz) {
                for (int dx = -cfg.physicsLoadRadiusChunks; dx <= cfg.physicsLoadRadiusChunks; ++dx) {
                    spawnPhysicsChunk(world, state, fc + glm::ivec2(dx, dz), /*startActive=*/true);
                }
            }

            if (state.enableVisuals && state.terrainPipe.is_valid()) {
                const int vr = std::min(initialVisualRadius, cfg.visualLoadRadiusChunks);
                for (int dz = -vr; dz <= vr; ++dz) {
                    for (int dx = -vr; dx <= vr; ++dx) {
                        spawnVisualChunk(world, state, fc + glm::ivec2(dx, dz));
                    }
                }
            }
        }

        explicit TerrainStreamingModule(flecs::world& world) {
            world.component<TerrainStreamingState>();

            if (!world.has<TerrainStreamingState>()) {
                world.set<TerrainStreamingState>({});
            }

            auto& state = world.get_mut<TerrainStreamingState>();
            const auto& cfg = state.generator.config();
            const float chunkSz = cfg.chunkWorldSize();

            // Align Jolt PhysicsStreamingConfig with our open-world chunk dimensions.
            auto& streamCfg = world.ensure<Lu::Component::PhysicsStreamingConfig>();
            streamCfg.chunkWorldSize = chunkSz;
            streamCfg.gridOriginXZ = glm::vec2(0.0f, 0.0f);
            streamCfg.activateRadius = (static_cast<float>(cfg.physicsLoadRadiusChunks) + 0.75f) * chunkSz;
            streamCfg.deactivateRadius = (static_cast<float>(cfg.physicsEvictRadiusChunks) + 0.25f) * chunkSz;
            streamCfg.updateInterval = 0.05f;
            streamCfg.seamPadding = 0.05f;
            streamCfg.maxChunkActivationsPerFrame = 8u;
            streamCfg.maxChunkDeactivationsPerFrame = 8u;
            streamCfg.boundaryPolicy = Lu::Component::WorldBoundaryPolicy::RequireAllChunks;

            if (state.enableVisuals && !state.terrainPipe.is_valid()) {
                state.terrainPipe = Lu::Assets::registerMeshPipe(world, Lu::GraphicsPipelineConfig{
                    .name = "MeshPipe::FantasyTerrainSplat",
                    .capacity = 512,
                    .vertexShader = "shader/mesh_basic.vert.spv",
                    .fragmentShader = "shader/terrain_splat_pbr.frag.spv"
                });
            }

            auto focusQuery = world.query<const Lu::Component::Transform, const Lu::Component::PhysicsFocus>();

            // Flecs immediate PreUpdate system: streams physics HeightField chunks and visual
            // terrain mesh chunks around PhysicsFocus with hysteresis and per-frame budgets.
            world.system("Fantasy::StreamTerrainAndPhysics")
                .kind(flecs::PreUpdate)
                .immediate()
                .run([focusQuery](flecs::iter& it) {
                    while (it.next()) {
                    flecs::world w = it.world();
                    if (!w.has<TerrainStreamingState>()) continue;

                    glm::vec3 focusPos(0.0f);
                    bool foundFocus = false;
                    focusQuery.each([&](const Lu::Component::Transform& tr, const Lu::Component::PhysicsFocus&) {
                        if (!foundFocus) {
                            focusPos = tr.position;
                            foundFocus = true;
                        }
                    });
                    if (!foundFocus) continue;

                    auto& state = w.get_mut<TerrainStreamingState>();
                    const auto& cfg = state.generator.config();
                    const glm::ivec2 fc = state.generator.worldToChunk(focusPos.x, focusPos.z);
                    state.lastFocusChunk = fc;

                    // ---- 1. Physics HeightField Chunk Eviction ----
                    {
                        std::vector<std::pair<int, uint64_t>> toEvict;
                        for (const auto& [key, rec] : state.physicsChunks) {
                            const int cheb = std::max(std::abs(rec.coord.x - fc.x),
                                                      std::abs(rec.coord.y - fc.y));
                            if (cheb > cfg.physicsEvictRadiusChunks) {
                                toEvict.push_back({cheb, key});
                            }
                        }
                        std::sort(toEvict.begin(), toEvict.end(),
                                  [](const auto& a, const auto& b) { return a.first > b.first; });

                        uint32_t evicted = 0;
                        for (const auto& [_, key] : toEvict) {
                            if (evicted >= cfg.maxPhysicsChunksEvictedPerFrame) break;
                            evictPhysicsChunk(state, key);
                            ++evicted;
                        }
                    }

                    // ---- 2. Physics HeightField Chunk Creation (nearest first) ----
                    {
                        std::vector<std::pair<int, glm::ivec2>> toCreate;
                        const int r = cfg.physicsLoadRadiusChunks;
                        for (int dz = -r; dz <= r; ++dz) {
                            for (int dx = -r; dx <= r; ++dx) {
                                const glm::ivec2 c = fc + glm::ivec2(dx, dz);
                                const uint64_t key = TerrainGenerator::chunkKey(c);
                                if (state.physicsChunks.find(key) == state.physicsChunks.end()) {
                                    toCreate.push_back({dx * dx + dz * dz, c});
                                }
                            }
                        }
                        std::sort(toCreate.begin(), toCreate.end(),
                                  [](const auto& a, const auto& b) { return a.first < b.first; });

                        uint32_t created = 0;
                        for (const auto& [_, c] : toCreate) {
                            if (created >= cfg.maxPhysicsChunksCreatedPerFrame) break;
                            spawnPhysicsChunk(w, state, c, /*startActive=*/true);
                            ++created;
                        }
                    }

                    if (!state.enableVisuals) continue;

                    // ---- 3. Visual Terrain Mesh Chunk Eviction ----
                    {
                        std::vector<std::pair<int, uint64_t>> toEvict;
                        for (const auto& [key, rec] : state.visualChunks) {
                            const int cheb = std::max(std::abs(rec.coord.x - fc.x),
                                                      std::abs(rec.coord.y - fc.y));
                            if (cheb > cfg.visualEvictRadiusChunks) {
                                toEvict.push_back({cheb, key});
                            }
                        }
                        std::sort(toEvict.begin(), toEvict.end(),
                                  [](const auto& a, const auto& b) { return a.first > b.first; });

                        uint32_t evicted = 0;
                        for (const auto& [_, key] : toEvict) {
                            if (evicted >= cfg.maxVisualChunksEvictedPerFrame) break;
                            evictVisualChunk(w, state, key);
                            ++evicted;
                        }
                    }

                    // ---- 4. Visual Terrain Mesh Chunk Creation (nearest first) ----
                    {
                        std::vector<std::pair<int, glm::ivec2>> toCreate;
                        const int r = cfg.visualLoadRadiusChunks;
                        for (int dz = -r; dz <= r; ++dz) {
                            for (int dx = -r; dx <= r; ++dx) {
                                const glm::ivec2 c = fc + glm::ivec2(dx, dz);
                                const uint64_t key = TerrainGenerator::chunkKey(c);
                                if (state.visualChunks.find(key) == state.visualChunks.end()) {
                                    toCreate.push_back({dx * dx + dz * dz, c});
                                }
                            }
                        }
                        std::sort(toCreate.begin(), toCreate.end(),
                                  [](const auto& a, const auto& b) { return a.first < b.first; });

                        uint32_t created = 0;
                        for (const auto& [_, c] : toCreate) {
                            if (created >= cfg.maxVisualChunksCreatedPerFrame) break;
                            spawnVisualChunk(w, state, c);
                            ++created;
                        }
                    }
                    } // while (it.next())
                });
        }
    };

} // namespace Fantasy
