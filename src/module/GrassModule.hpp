#pragma once

#include "Global.hpp"
#include "ResourceHelpers.hpp"
#include "component/MultiMesh.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace Lu {

    namespace Component {

        // Phase 5.3: Weighted species entry for multi-species procedural grass palettes.
        // Register clump meshes built with Lu::Flora::Grass::buildClump(...) via Assets::registerMeshGeometry
        // and reference them by `meshName` (empty falls back to the built-in V-folded grass blade).
        struct GrassSpeciesLayer {
            std::string meshName{};
            float weight{1.0f};
            float heightMin{0.48f};
            float heightMax{1.05f};
            float widthScaleMin{0.85f};
            float widthScaleMax{1.20f};
            float archMin{0.16f};
            float archMax{0.52f};
            float windStiffness{1.0f};
            float dewWetness{0.22f};
            float sssStrength{0.65f};
            glm::vec3 lushColor{0.88f, 0.96f, 0.82f};
            glm::vec3 dryColor{0.96f, 0.92f, 0.72f};
            std::function<float(float, float)> spatialMask{}; // Optional [0..1] moisture/slope/noise weight at (x, z)
        };

        // Declarative chunked realistic grass meadow component.
        // Attach to any entity with Transform + TransformGpu (requires Lu::Module::Grass).
        // Automatically partitions the area into shuffled Static Foliage48 MultiMesh chunks
        // with frustum culling, zero-compute distance density thinning, rolling wind gusts,
        // and interactive GrassTrampler bending.
        struct GrassField {
            glm::vec2 size{32.0f, 32.0f};          // Total meadow width (X) and depth (Z)
            float chunkSize{8.0f};                 // Spatial chunk size in meters
            uint32_t bladesPerChunk{4000};         // Blades/clumps per chunk (e.g. 4x4 * 4000 = 64k)
            float thinStartDist{12.0f};            // Distance where density thinning begins
            float maxDrawDist{55.0f};              // Max draw distance for grass chunks
            float minDensity{0.20f};               // Minimum density fraction at maxDrawDist
            uint32_t minChunkBlades{256};          // Floor on thinned blade count per chunk
            float bladeHeightMin{0.48f};
            float bladeHeightMax{1.05f};
            float windStrength{0.52f};
            float windSpeed{1.60f};
            glm::vec2 windDir{0.92f, 0.38f};
            glm::vec3 lushColor{0.18f, 0.52f, 0.12f};
            glm::vec3 dryColor{0.40f, 0.48f, 0.14f};
            float dewWetness{0.18f};               // Phase 5.4: morning dew specular sheen
            float sssStrength{0.62f};              // Phase 5.4: view-dependent backlit SSS
            std::vector<GrassSpeciesLayer> speciesLayers{}; // Phase 5.3: optional weighted multi-species palette
            std::function<float(float, float)> heightSampler{}; // Optional Y(x, z) terrain height callback
            std::function<bool(float, float)> exclusionMask{};  // Return true to skip placing grass at (x, z)
            uint32_t seed{42};
        };

        struct GrassFieldDirty {};
        struct GrassFieldBuilt {};

        // Internal metadata stored on each generated grass chunk entity for nearest-trampler assignment.
        struct GrassChunkTag {
            glm::vec3 localCenter{0.0f};
            float baseWindStrength{0.52f};
            float baseWindSpeed{1.60f};
        };

        // Attach to any entity with Component::Transform (player, camera, creature, physics body)
        // to smoothly bend nearby grass blades away as it moves through a GrassField.
        struct GrassTrampler {
            float radius{1.35f};
            float strength{1.15f};
        };

    } // namespace Component

    namespace Module {

        struct Grass {
            struct WindClock {
                float time{0.0f};
            };

            // Builds a realistic 6-segment V-folded ribbed grass blade (left edge, center midrib,
            // right edge) tapering to a fine point with angled normals for 3D volume and specular sheen.
            static void buildGrassBladeMesh(std::vector<Vertex::Mesh>& verts, std::vector<uint32_t>& indices) {
                constexpr int segs = 6;
                verts.clear();
                indices.clear();

                for (int i = 0; i < segs; ++i) {
                    const float t = static_cast<float>(i) / static_cast<float>(segs);
                    const float taper = std::pow(1.0f - t, 0.72f);
                    const float halfW = 0.042f * (0.85f + 0.25f * std::sin(t * 3.14159f)) * taper;
                    const float ribDepth = 0.011f * taper;
                    const float y = t;

                    const glm::vec3 nLeft  = glm::normalize(glm::vec3(-0.38f, 0.22f, 0.90f));
                    const glm::vec3 nMid   = glm::normalize(glm::vec3( 0.00f, 0.25f, 0.97f));
                    const glm::vec3 nRight = glm::normalize(glm::vec3( 0.38f, 0.22f, 0.90f));

                    verts.push_back(Vertex::Mesh{{-halfW, y,  0.0f},     nLeft,  {1, 1, 1, 1}, {0.0f, t}});
                    verts.push_back(Vertex::Mesh{{  0.0f, y, -ribDepth}, nMid,   {1, 1, 1, 1}, {0.5f, t}});
                    verts.push_back(Vertex::Mesh{{ halfW, y,  0.0f},     nRight, {1, 1, 1, 1}, {1.0f, t}});
                }

                const uint32_t tipIndex = static_cast<uint32_t>(verts.size());
                verts.push_back(Vertex::Mesh{
                    {0.0f, 1.0f, 0.0f},
                    glm::normalize(glm::vec3(0.0f, 0.38f, 0.92f)),
                    {1, 1, 1, 1},
                    {0.5f, 1.0f}
                });

                for (int i = 0; i < segs - 1; ++i) {
                    const uint32_t row0 = static_cast<uint32_t>(i * 3);
                    const uint32_t row1 = static_cast<uint32_t>((i + 1) * 3);
                    indices.push_back(row0 + 0); indices.push_back(row1 + 0); indices.push_back(row0 + 1);
                    indices.push_back(row0 + 1); indices.push_back(row1 + 0); indices.push_back(row1 + 1);
                    indices.push_back(row0 + 1); indices.push_back(row1 + 1); indices.push_back(row0 + 2);
                    indices.push_back(row0 + 2); indices.push_back(row1 + 1); indices.push_back(row1 + 2);
                }

                const uint32_t lastRow = static_cast<uint32_t>((segs - 1) * 3);
                indices.push_back(lastRow + 0); indices.push_back(tipIndex); indices.push_back(lastRow + 1);
                indices.push_back(lastRow + 1); indices.push_back(tipIndex); indices.push_back(lastRow + 2);
            }

            static float patchNoise(float x, float z) {
                return 0.5f
                    + 0.28f * std::sin(x * 0.22f + z * 0.17f)
                    + 0.22f * std::cos(x * 0.13f - z * 0.31f + 1.4f);
            }

            explicit Grass(flecs::world& world) {
                world.component<Component::GrassField>();
                world.component<Component::GrassFieldDirty>();
                world.component<Component::GrassFieldBuilt>();
                world.component<Component::GrassChunkTag>();
                world.component<Component::GrassTrampler>();
                world.set<WindClock>({});

                // Register grass pipeline & V-folded blade geometry on this world's channel via EcsRequests.
                Assets::registerMultiMeshPipe(world, GraphicsPipelineConfig{
                    .name = "MultiMeshPipe::FoliageCompact",
                    .capacity = Core::MAX_MULTI_MESH_INSTANCES,
                    .vertexShader = "shader/multi_mesh_foliage_compact.vert.spv",
                    .fragmentShader = "shader/multi_mesh_foliage_compact.frag.spv",
                    .cullMode = VK_CULL_MODE_NONE,
                    .shadowVertexShader = "shader/shadow_multimesh_foliage_compact.vert.spv"
                });

                std::vector<Vertex::Mesh> bladeVerts;
                std::vector<uint32_t> bladeIndices;
                buildGrassBladeMesh(bladeVerts, bladeIndices);
                Assets::registerMeshGeometry(world, "Mesh::CompactGrassBlade", bladeVerts, bladeIndices);

                // Dirty-tag observer (Flecs 4.1 safe: never spawns children inside observers).
                world.observer<const Component::GrassField>()
                    .event(flecs::OnAdd)
                    .event(flecs::OnSet)
                    .each([](flecs::entity entity, const Component::GrassField&) {
                        entity.add<Component::GrassFieldDirty>();
                    });

                // Immediate builder system generates spatially chunked, shuffled Static Foliage48 MultiMeshes.
                world.system<const Component::GrassField>("Grass::BuildField")
                    .with<Component::GrassFieldDirty>()
                    .kind(flecs::PreUpdate)
                    .immediate()
                    .run([](flecs::iter& it) {
                        flecs::world w = it.world();
                        const flecs::entity foliagePipe = w.lookup("MultiMeshPipe::FoliageCompact");
                        const flecs::entity bladeMesh   = w.lookup("Mesh::CompactGrassBlade");

                        while (it.next()) {
                            const auto fields = it.field<const Component::GrassField>(0);
                            for (int i = 0; i < it.count(); ++i) {
                                flecs::entity parent = it.entity(i);
                                const auto& cfg = fields[i];

                                const float chunkSz = std::max(cfg.chunkSize, 2.0f);
                                const int chunksX = std::max(1, static_cast<int>(std::ceil(cfg.size.x / chunkSz)));
                                const int chunksZ = std::max(1, static_cast<int>(std::ceil(cfg.size.y / chunkSz)));
                                const float startX = -0.5f * chunksX * chunkSz;
                                const float startZ = -0.5f * chunksZ * chunkSz;
                                const std::string baseName = parent.name().length() > 0
                                    ? std::string(parent.name().c_str())
                                    : ("Grass_" + std::to_string(parent.id()));

                                std::mt19937 rng(cfg.seed);
                                std::uniform_real_distribution<float> dist01(0.0f, 1.0f);

                                Component::MultiMeshParams baseParams{};
                                const glm::vec2 wDir = (glm::length(cfg.windDir) > 1e-4f)
                                    ? glm::normalize(cfg.windDir)
                                    : glm::vec2(0.92f, 0.38f);
                                baseParams.params[0] = glm::vec4(wDir.x, wDir.y, cfg.windStrength, cfg.windSpeed);
                                baseParams.params[1] = glm::vec4(0.11f, 0.34f, 0.06f, 1.0f);
                                baseParams.params[6] = glm::vec4(1.15f, cfg.dewWetness, cfg.sssStrength, 0.0f);
                                baseParams.setDistanceThinning(
                                    cfg.thinStartDist, cfg.maxDrawDist, cfg.minDensity, cfg.minChunkBlades);

                                if (!cfg.speciesLayers.empty()) {
                                    // Phase 5.3: Multi-species weighted palette batched into per-species Foliage48 chunks
                                    const size_t layerCount = cfg.speciesLayers.size();
                                    std::vector<flecs::entity> layerMeshes(layerCount, bladeMesh);
                                    for (size_t li = 0; li < layerCount; ++li) {
                                        if (!cfg.speciesLayers[li].meshName.empty()) {
                                            flecs::entity found = w.lookup(cfg.speciesLayers[li].meshName.c_str());
                                            if (found.is_valid()) layerMeshes[li] = found;
                                        }
                                    }

                                    std::vector<float> layerWeights(layerCount, 0.0f);
                                    for (int cz = 0; cz < chunksZ; ++cz) {
                                        for (int cx = 0; cx < chunksX; ++cx) {
                                            const float minX = startX + cx * chunkSz;
                                            const float minZ = startZ + cz * chunkSz;
                                            const float centerX = minX + chunkSz * 0.5f;
                                            const float centerZ = minZ + chunkSz * 0.5f;

                                            std::vector<std::shared_ptr<std::vector<Core::FoliageInstance>>> buckets(layerCount);
                                            for (size_t li = 0; li < layerCount; ++li) {
                                                buckets[li] = std::make_shared<std::vector<Core::FoliageInstance>>();
                                            }

                                            float minY = 1e6f;
                                            float maxY = -1e6f;
                                            uint32_t placedTotal = 0;
                                            uint32_t attempts = 0;
                                            const uint32_t maxAttempts = cfg.bladesPerChunk * 4u;

                                            while (placedTotal < cfg.bladesPerChunk && attempts < maxAttempts) {
                                                ++attempts;
                                                const float x = minX + dist01(rng) * chunkSz;
                                                const float z = minZ + dist01(rng) * chunkSz;
                                                if (cfg.exclusionMask && cfg.exclusionMask(x, z)) continue;

                                                float weightSum = 0.0f;
                                                for (size_t li = 0; li < layerCount; ++li) {
                                                    const auto& layer = cfg.speciesLayers[li];
                                                    const float m = layer.spatialMask ? std::max(0.0f, layer.spatialMask(x, z)) : 1.0f;
                                                    const float wVal = std::max(0.0f, layer.weight) * m;
                                                    layerWeights[li] = wVal;
                                                    weightSum += wVal;
                                                }
                                                if (weightSum <= 1e-5f) continue;

                                                float pick = dist01(rng) * weightSum;
                                                size_t chosen = layerCount - 1;
                                                for (size_t li = 0; li < layerCount; ++li) {
                                                    pick -= layerWeights[li];
                                                    if (pick <= 0.0f) { chosen = li; break; }
                                                }

                                                const auto& layer = cfg.speciesLayers[chosen];
                                                const float y = cfg.heightSampler ? cfg.heightSampler(x, z) : 0.0f;
                                                const float patch = patchNoise(x, z);
                                                const float height = glm::mix(layer.heightMin, layer.heightMax,
                                                    std::clamp(patch * 0.55f + 0.45f * dist01(rng), 0.0f, 1.0f));
                                                minY = std::min(minY, y);
                                                maxY = std::max(maxY, y + height);

                                                const float yaw = dist01(rng) * 6.2831853f;
                                                const float arch = glm::mix(layer.archMin, layer.archMax, dist01(rng));
                                                const float wScale = glm::mix(layer.widthScaleMin, layer.widthScaleMax, dist01(rng));
                                                const float dryMix = std::clamp(1.0f - patch + (dist01(rng) - 0.5f) * 0.25f, 0.0f, 1.0f);
                                                const glm::vec3 tint = glm::mix(layer.lushColor, layer.dryColor, dryMix)
                                                    * (0.88f + 0.24f * dist01(rng));

                                                Core::FoliageInstance inst{};
                                                inst.posScale = glm::vec4(x, y, z, height);
                                                inst.rotBendPhase = glm::vec4(yaw, arch, wScale, dist01(rng) * 6.2831853f);
                                                inst.colorAoType = glm::vec4(tint, 0.26f + 0.12f * dist01(rng));
                                                buckets[chosen]->push_back(inst);
                                                ++placedTotal;
                                            }

                                            if (placedTotal == 0) continue;
                                            const float centerY = 0.5f * (minY + maxY);
                                            const float halfY = 0.5f * (maxY - minY);
                                            const float cullR = std::sqrt(0.5f * chunkSz * chunkSz + halfY * halfY) + 0.6f;

                                            for (size_t li = 0; li < layerCount; ++li) {
                                                auto& bucket = buckets[li];
                                                if (bucket->empty()) continue;
                                                std::shuffle(bucket->begin(), bucket->end(), rng);

                                                const auto& layer = cfg.speciesLayers[li];
                                                Component::MultiMeshParams lp = baseParams;
                                                lp.params[1].w = std::max(layer.windStiffness, 0.2f);
                                                lp.params[6].y = layer.dewWetness;
                                                lp.params[6].z = layer.sssStrength;
                                                lp.setDistanceThinning(
                                                    cfg.thinStartDist, cfg.maxDrawDist, cfg.minDensity,
                                                    std::max(16u, static_cast<uint32_t>(cfg.minChunkBlades / std::max<size_t>(1, layerCount))));

                                                auto payload = Core::MultiMeshRawPayload::from(
                                                    std::move(bucket), Core::MultiMeshInstanceFormat::Foliage48);
                                                const std::string chunkName = baseName + "_Chunk_" + std::to_string(cx)
                                                    + "_" + std::to_string(cz) + "_S" + std::to_string(li);
                                                w.entity(chunkName.c_str())
                                                    .child_of(parent)
                                                    .set(Component::MultiMesh{
                                                        layerMeshes[li],
                                                        flecs::entity::null(),
                                                        foliagePipe,
                                                        std::move(payload),
                                                        glm::vec4(centerX, centerY, centerZ, cullR),
                                                        Component::MultiMeshMode::Static
                                                    })
                                                    .set(lp)
                                                    .set(Component::GrassChunkTag{
                                                        glm::vec3(centerX, centerY, centerZ),
                                                        cfg.windStrength,
                                                        cfg.windSpeed
                                                    });
                                            }
                                        }
                                    }

                                    parent.add<Component::GrassFieldBuilt>();
                                    parent.remove<Component::GrassFieldDirty>();
                                    continue;
                                }

                                for (int cz = 0; cz < chunksZ; ++cz) {
                                    for (int cx = 0; cx < chunksX; ++cx) {
                                        const float minX = startX + cx * chunkSz;
                                        const float minZ = startZ + cz * chunkSz;
                                        const float centerX = minX + chunkSz * 0.5f;
                                        const float centerZ = minZ + chunkSz * 0.5f;

                                        auto blades = std::make_shared<std::vector<Core::FoliageInstance>>();
                                        blades->reserve(cfg.bladesPerChunk);

                                        float minY = 1e6f;
                                        float maxY = -1e6f;
                                        uint32_t attempts = 0;
                                        const uint32_t maxAttempts = cfg.bladesPerChunk * 4u;

                                        while (blades->size() < cfg.bladesPerChunk && attempts < maxAttempts) {
                                            ++attempts;
                                            const float clumpX = minX + dist01(rng) * chunkSz;
                                            const float clumpZ = minZ + dist01(rng) * chunkSz;
                                            if (cfg.exclusionMask && cfg.exclusionMask(clumpX, clumpZ)) {
                                                continue;
                                            }
                                            const float patch = patchNoise(clumpX, clumpZ);
                                            const float clumpHeight = glm::mix(cfg.bladeHeightMin, cfg.bladeHeightMax,
                                                std::clamp(patch * 0.7f + 0.3f * dist01(rng), 0.0f, 1.0f));
                                            const float clumpPhase = dist01(rng) * 6.2831853f;
                                            const int clumpSize = 5 + static_cast<int>(dist01(rng) * 7.0f);

                                            for (int k = 0; k < clumpSize && blades->size() < cfg.bladesPerChunk; ++k) {
                                                const float angle = dist01(rng) * 6.2831853f;
                                                const float r = 0.02f + 0.16f * std::sqrt(dist01(rng));
                                                const float x = clumpX + std::cos(angle) * r;
                                                const float z = clumpZ + std::sin(angle) * r;
                                                if (cfg.exclusionMask && cfg.exclusionMask(x, z)) {
                                                    continue;
                                                }
                                                const float y = cfg.heightSampler ? cfg.heightSampler(x, z) : 0.0f;
                                                minY = std::min(minY, y);
                                                maxY = std::max(maxY, y + clumpHeight);

                                                const float outwardYaw = angle + (dist01(rng) - 0.5f) * 1.1f;
                                                const float height = clumpHeight * (0.72f + 0.45f * dist01(rng));
                                                const float arch = 0.25f + 0.55f * dist01(rng) + 0.25f * (r / 0.18f);

                                                const float dryMix = std::clamp(1.0f - patch + (dist01(rng) - 0.5f) * 0.25f, 0.0f, 1.0f);
                                                const glm::vec3 tint = glm::mix(cfg.lushColor, cfg.dryColor, dryMix)
                                                    * (0.85f + 0.30f * dist01(rng));

                                                Core::FoliageInstance b{};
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

                                        if (blades->empty()) continue;

                                        // Shuffle once for uniform zero-compute distance density thinning.
                                        std::shuffle(blades->begin(), blades->end(), rng);

                                        const float centerY = 0.5f * (minY + maxY);
                                        const float halfY = 0.5f * (maxY - minY);
                                        const float cullR = std::sqrt(0.5f * chunkSz * chunkSz + halfY * halfY) + 0.5f;

                                        auto payload = Core::MultiMeshRawPayload::from(
                                            std::move(blades), Core::MultiMeshInstanceFormat::Foliage48);

                                        const std::string chunkName = baseName + "_Chunk_" + std::to_string(cx) + "_" + std::to_string(cz);
                                        w.entity(chunkName.c_str())
                                            .child_of(parent)
                                            .set(Component::MultiMesh{
                                                bladeMesh,
                                                flecs::entity::null(),
                                                foliagePipe,
                                                std::move(payload),
                                                glm::vec4(centerX, centerY, centerZ, cullR),
                                                Component::MultiMeshMode::Static
                                            })
                                            .set(baseParams)
                                            .set(Component::GrassChunkTag{
                                                glm::vec3(centerX, centerY, centerZ),
                                                cfg.windStrength,
                                                cfg.windSpeed
                                            });
                                    }
                                }

                                parent.add<Component::GrassFieldBuilt>();
                                parent.remove<Component::GrassFieldDirty>();
                            }
                        }
                    });

                // Per-frame wind gust modulation + nearest GrassTrampler assignment (up to 4 per chunk).
                auto tramplerQuery = world.query<const Component::Transform, const Component::GrassTrampler>();

                world.system<Component::MultiMeshParams, const Component::GrassChunkTag>("Grass::WindAndTrampling")
                    .with<Component::MultiMesh>()
                    .kind(flecs::OnUpdate)
                    .run([tramplerQuery](flecs::iter& it) {
                        auto& clock = it.world().get_mut<WindClock>();
                        clock.time += it.delta_time();
                        const float t = clock.time;

                        const float windAngle = 0.38f + 0.28f * std::sin(t * 0.16f);
                        const float gustMod = 0.72f + 0.55f * (0.5f + 0.5f * std::sin(t * 0.55f + 0.4f * std::sin(t * 1.1f)));
                        const float wx = std::cos(windAngle);
                        const float wz = std::sin(windAngle);

                        // Collect active tramplers once per frame
                        struct TramplerSample {
                            glm::vec3 pos;
                            float radius;
                            float strength;
                        };
                        std::vector<TramplerSample> tramplers;
                        tramplerQuery.each([&](const Component::Transform& tr, const Component::GrassTrampler& gt) {
                            if (gt.radius > 0.01f) {
                                tramplers.push_back({tr.position, gt.radius, gt.strength});
                            }
                        });

                        while (it.next()) {
                            auto params = it.field<Component::MultiMeshParams>(0);
                            const auto chunks = it.field<const Component::GrassChunkTag>(1);
                            for (int i = 0; i < it.count(); ++i) {
                                auto& mp = params[i];
                                mp.params[0].x = wx;
                                mp.params[0].y = wz;
                                mp.params[0].z = chunks[i].baseWindStrength * gustMod;
                                mp.params[0].w = chunks[i].baseWindSpeed;

                                // Clear trampler slots 2..5
                                for (int s = 2; s <= 5; ++s) {
                                    mp.params[s] = glm::vec4(0.0f);
                                }

                                if (!tramplers.empty()) {
                                    // Pick up to 4 closest tramplers to this chunk center
                                    const glm::vec3 cPos = chunks[i].localCenter;
                                    std::array<std::pair<float, size_t>, 4> best{};
                                    size_t bestCount = 0;

                                    for (size_t ti = 0; ti < tramplers.size(); ++ti) {
                                        const glm::vec2 d = glm::vec2(tramplers[ti].pos.x - cPos.x,
                                                                      tramplers[ti].pos.z - cPos.z);
                                        const float dist2 = glm::dot(d, d);
                                        if (bestCount < 4) {
                                            best[bestCount++] = {dist2, ti};
                                        } else {
                                            size_t worstIdx = 0;
                                            for (size_t k = 1; k < 4; ++k) {
                                                if (best[k].first > best[worstIdx].first) worstIdx = k;
                                            }
                                            if (dist2 < best[worstIdx].first) {
                                                best[worstIdx] = {dist2, ti};
                                            }
                                        }
                                    }

                                    float maxStrength = 1.15f;
                                    for (size_t k = 0; k < bestCount; ++k) {
                                        const auto& tr = tramplers[best[k].second];
                                        mp.params[2 + k] = glm::vec4(tr.pos, tr.radius);
                                        maxStrength = std::max(maxStrength, tr.strength);
                                    }
                                    mp.params[6].x = maxStrength;
                                }

                                it.entity(i).modified<Component::MultiMeshParams>();
                            }
                        }
                    });
            }
        };

    } // namespace Module
} // namespace Lu
