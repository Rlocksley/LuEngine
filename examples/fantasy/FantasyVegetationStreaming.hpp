#pragma once

#include "FantasyWorldConfig.hpp"
#include "FantasyTerrainGen.hpp"
#include "FantasyTerrainStreaming.hpp"
#include "FantasyShapes.hpp"
#include "FantasyTextures.hpp"
#include "FireVfxModule.hpp"
#include "WindModule.hpp"
#include "PhysicsModule.hpp"
#include "ResourceHelpers.hpp"
#include "component/MultiMesh.hpp"
#include "component/Static.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <random>
#include <string>
#include <unordered_map>
#include <vector>

namespace Fantasy {

    struct PropColliderSpec {
        glm::vec3 position{0.0f};
        Lu::Component::ShapeKind shape{Lu::Component::ShapeKind::Cylinder};
        glm::vec3 halfExtents{0.35f, 2.5f, 0.35f};
    };

    struct PropChunkRecord {
        glm::ivec2 coord{0, 0};
        std::vector<flecs::entity> multiMeshEntities{};
        std::vector<flecs::entity> campfireEntities{};
        std::vector<PropColliderSpec> colliderSpecs{};
        std::vector<flecs::entity> colliderEntities{};
        bool collidersActive{false};
        uint32_t instanceCount{0};
    };

    // World singleton tracking Flecs-streamed open-world trees, plants, stones, campfires, and colliders.
    struct VegetationStreamingState {
        flecs::entity propRoot{};         // Dynamic wind-animated flora root
        flecs::entity staticPropRoot{};   // Static boulders/logs/stones root (VSM Static Page Cache)
        flecs::entity multiMeshPipe{};    // MultiMeshPipe::FantasyStaticProps (boulders/logs/stones)
        flecs::entity windWoodPipe{};     // MultiMeshPipe::FantasyWindWood (swaying tree trunks/stems)
        flecs::entity windFoliagePipe{};  // MultiMeshPipe::FantasyWindFoliage (two-sided SSS swaying canopies)
        bool enableVisuals{true};         // Set false in --headless tests without Vulkan renderer
        bool enableColliders{true};

        std::unordered_map<uint64_t, PropChunkRecord> propChunks{};
        glm::ivec2 lastFocusPropChunk{0, 0};
        uint64_t totalPropChunksCreated{0};
        uint64_t totalPropChunksEvicted{0};
        uint64_t activeInstanceCount{0};
        uint64_t activeColliderCount{0};
        uint64_t activeCampfireCount{0};
    };

    struct VegetationStreamingModule {
        static constexpr uint32_t kPropSeedSalt = 0x50524F50u; // "PROP"
        static constexpr uint32_t kCampSeedSalt = 0x43414D50u; // "CAMP"

        enum PropBucket : uint32_t {
            kPineTrunkA = 0, kPineTrunkB, kPineCanopyA, kPineCanopyB,
            kOakTrunkA,      kOakTrunkB,  kOakCanopyA,  kOakCanopyB,
            kBirchTrunk,     kBirchCanopy,
            kFallenLog,
            kBushA,          kBushB,
            kFernRosette,
            kFlowerGold,     kFlowerLavender, kFlowerCrimson,
            kMushroomRed,    kMushroomAmber,
            kBoulderA,       kBoulderB,       kBoulderC,
            kPebbleCluster,
            kStandingStone,
            kBucketCount
        };

        static glm::ivec2 worldToPropChunk(float wx, float wz, float propChunkSz) {
            return glm::ivec2(
                static_cast<int>(std::floor(wx / propChunkSz)),
                static_cast<int>(std::floor(wz / propChunkSz))
            );
        }

        // Deterministic traveler campfire site evaluator for a prop chunk.
        // Returns true and outputs world (x, y, z) if this chunk hosts a clearing campfire.
        static bool tryGetCampfireSite(const TerrainGenerator& gen, glm::ivec2 coord, glm::vec3& outPos) {
            const auto& cfg = gen.config();
            const uint32_t h = TerrainGenerator::chunkSeed(cfg.seed, coord, kCampSeedSalt);
            if ((h % 14u) != 3u) return false;

            const float chunkSz = cfg.propChunkSize;
            const float fx = 0.28f + 0.44f * (static_cast<float>((h >> 8) & 0xffu) / 255.0f);
            const float fz = 0.28f + 0.44f * (static_cast<float>((h >> 16) & 0xffu) / 255.0f);
            const float wx = (static_cast<float>(coord.x) + fx) * chunkSz;
            const float wz = (static_cast<float>(coord.y) + fz) * chunkSz;

            // Keep distant from the spawn campfire clearing
            if (wx * wx + wz * wz < 58.0f * 58.0f) return false;
            // Only place on gentle walkable ground
            if (gen.sampleSlope(wx, wz) > 0.11f) return false;
            const auto b = gen.sampleBiome(wx, wz);
            if (b.highland > 0.45f) return false;

            outPos = glm::vec3(wx, gen.sampleHeight(wx, wz), wz);
            return true;
        }

        // Fast query usable by GrassStreamingState::extraExclusionMask to keep procedural campfire pits clear.
        static bool isInsideAnyCampfirePit(const TerrainGenerator& gen, float wx, float wz) {
            const glm::ivec2 pc = worldToPropChunk(wx, wz, gen.config().propChunkSize);
            glm::vec3 campPos(0.0f);
            if (!tryGetCampfireSite(gen, pc, campPos)) return false;
            const float dx = wx - campPos.x;
            const float dz = wz - campPos.z;
            return (dx * dx + dz * dz) < (2.4f * 2.4f);
        }

        static Lu::Component::Material tintMaterial(const Lu::Component::Material& base,
                                                    float rMul, float gMul, float bMul) {
            Lu::Component::Material m = base;
            m.albedo.r *= rMul;
            m.albedo.g *= gMul;
            m.albedo.b *= bMul;
            return m;
        }

        static void spawnChunkColliders(flecs::world& world,
                                        VegetationStreamingState& vState,
                                        PropChunkRecord& rec) {
            if (!vState.enableColliders || rec.collidersActive || rec.colliderSpecs.empty()) return;

            rec.colliderEntities.reserve(rec.colliderSpecs.size());
            for (const auto& spec : rec.colliderSpecs) {
                Lu::Component::Transform t{};
                t.position = spec.position;
                Lu::Component::RigidBodyDesc rb{};
                rb.shape = spec.shape;
                rb.kind = Lu::Component::BodyKind::Static;
                rb.halfExtents = spec.halfExtents;
                rb.friction = 0.7f;

                flecs::entity colEnt = world.entity()
                    .set<Lu::Component::Transform>(t)
                    .set<Lu::Component::RigidBodyDesc>(rb);
                rec.colliderEntities.push_back(colEnt);
            }
            rec.collidersActive = true;
            vState.activeColliderCount += rec.colliderEntities.size();
        }

        static void evictChunkColliders(VegetationStreamingState& vState, PropChunkRecord& rec) {
            if (!rec.collidersActive) return;
            const size_t count = rec.colliderEntities.size();
            for (auto& e : rec.colliderEntities) {
                if (e.is_alive()) e.destruct();
            }
            rec.colliderEntities.clear();
            rec.collidersActive = false;
            if (vState.activeColliderCount >= count) vState.activeColliderCount -= count;
            else vState.activeColliderCount = 0;
        }

        static void spawnPropChunk(flecs::world& world,
                                   const TerrainGenerator& gen,
                                   VegetationStreamingState& vState,
                                   glm::ivec2 coord,
                                   bool withColliders) {
            const uint64_t key = TerrainGenerator::chunkKey(coord);
            if (vState.propChunks.find(key) != vState.propChunks.end()) return;

            const auto& cfg = gen.config();
            const float chunkSz = cfg.propChunkSize;
            const float minX = static_cast<float>(coord.x) * chunkSz;
            const float minZ = static_cast<float>(coord.y) * chunkSz;
            const float centerX = minX + chunkSz * 0.5f;
            const float centerZ = minZ + chunkSz * 0.5f;

            const bool hasCatalog = world.has<Shapes::ShapeCatalog>();
            const bool hasPalette = world.has<Textures::MaterialPalette>();
            const Shapes::ShapeCatalog* shapes = hasCatalog ? &world.get<Shapes::ShapeCatalog>() : nullptr;
            const Textures::MaterialPalette* pal = hasPalette ? &world.get<Textures::MaterialPalette>() : nullptr;

            // Fallback untextured materials for headless mode
            const Lu::Component::Material fallbackMat{};
            const auto& pineBarkMat      = pal ? pal->pineBarkMat      : fallbackMat;
            const auto& pineLeafMat      = pal ? pal->pineLeafMat      : fallbackMat;
            const auto& oakBarkMat       = pal ? pal->oakBarkMat       : fallbackMat;
            const auto& oakLeafMat       = pal ? pal->oakLeafMat       : fallbackMat;
            const auto& birchBarkMat     = pal ? pal->birchBarkMat     : fallbackMat;
            const auto& birchLeafMat     = pal ? pal->birchLeafMat     : fallbackMat;
            const auto& bushMat          = pal ? pal->bushMat          : fallbackMat;
            const auto& fernMat          = pal ? pal->fernMat          : fallbackMat;
            const auto& wildflowerMat    = pal ? pal->wildflowerMat    : fallbackMat;
            const auto& mushroomMat      = pal ? pal->mushroomMat      : fallbackMat;
            const auto& stoneMat         = pal ? pal->stoneMat         : fallbackMat;
            const auto& standingStoneMat = pal ? pal->standingStoneMat : fallbackMat;

            std::array<std::vector<Lu::Component::MultiMeshInstance>, kBucketCount> buckets;
            std::vector<PropColliderSpec> colliders;
            std::mt19937 rng(TerrainGenerator::chunkSeed(cfg.seed, coord, kPropSeedSalt));
            std::uniform_real_distribution<float> d01(0.0f, 1.0f);

            glm::vec3 campPos(0.0f);
            const bool hasCampfire = tryGetCampfireSite(gen, coord, campPos);

            auto inAnyClearing = [&](float x, float z, float pad = 0.0f) -> bool {
                const float rSpawn = 9.5f + pad;
                if (x * x + z * z < rSpawn * rSpawn) return true;
                if (hasCampfire) {
                    const float dx = x - campPos.x;
                    const float dz = z - campPos.z;
                    const float rCamp = 5.5f + pad;
                    if (dx * dx + dz * dz < rCamp * rCamp) return true;
                }
                return false;
            };

            auto pushInst = [&](PropBucket b, const glm::vec3& pos, const glm::quat& rot,
                                const glm::vec3& scale, const Lu::Component::Material& mat) {
                Lu::Component::MultiMeshInstance inst{};
                inst.transform.position = pos;
                inst.transform.rotation = rot;
                inst.transform.scale = scale;
                inst.material = mat;
                buckets[b].push_back(std::move(inst));
            };

            float minY = 1e6f;
            float maxY = -1e6f;
            auto trackY = [&](float y, float heightEst) {
                minY = std::min(minY, y);
                maxY = std::max(maxY, y + heightEst);
            };

            // =================================================================
            // 1. MACRO LAYER: Trees (6x6 jittered grid = up to 36 tree sites/chunk)
            // =================================================================
            constexpr int treeGrid = 6;
            const float treeCell = chunkSz / static_cast<float>(treeGrid);
            for (int gz = 0; gz < treeGrid; ++gz) {
                for (int gx = 0; gx < treeGrid; ++gx) {
                    const float wx = minX + (static_cast<float>(gx) + 0.14f + 0.72f * d01(rng)) * treeCell;
                    const float wz = minZ + (static_cast<float>(gz) + 0.14f + 0.72f * d01(rng)) * treeCell;
                    if (inAnyClearing(wx, wz, 1.2f)) continue;

                    const float slope = gen.sampleSlope(wx, wz);
                    if (slope > 0.25f) continue;

                    const BiomeSample b = gen.sampleBiome(wx, wz);
                    const float treeChance = 0.78f * b.pine
                                           + 0.56f * b.oak
                                           + 0.44f * b.mossy
                                           + 0.13f * b.meadow
                                           + 0.08f * b.highland;
                    if (d01(rng) > treeChance) continue;

                    const float wy = gen.sampleHeight(wx, wz);
                    const float sink = 0.14f + slope * 0.85f;
                    const glm::vec3 pos(wx, wy - sink, wz);
                    const float yaw = d01(rng) * 6.2831853f;
                    const float tiltX = (d01(rng) - 0.5f) * 0.09f;
                    const float tiltZ = (d01(rng) - 0.5f) * 0.09f;
                    const glm::quat rot = glm::angleAxis(yaw, glm::vec3(0, 1, 0))
                                        * glm::angleAxis(tiltX, glm::vec3(1, 0, 0))
                                        * glm::angleAxis(tiltZ, glm::vec3(0, 0, 1));
                    const float sXZ = 0.82f + 0.44f * d01(rng);
                    const float sY  = sXZ * (0.90f + 0.28f * d01(rng));
                    const glm::vec3 scale(sXZ, sY, sXZ);

                    // Pick species weighted by biome
                    const float wPine  = b.pine * 1.40f + b.highland * 0.90f + b.mossy * 0.50f + 0.10f;
                    const float wOak   = b.oak  * 1.35f + b.meadow   * 0.85f + b.mossy * 0.25f;
                    const float wBirch = b.oak  * 0.45f + b.meadow   * 0.55f + b.mossy * 0.75f;
                    const float pick = d01(rng) * (wPine + wOak + wBirch);

                    const float tintVar = 0.84f + 0.30f * d01(rng);
                    const float warmShift = 0.92f + 0.18f * d01(rng);

                    if (pick < wPine) {
                        const bool varB = d01(rng) > 0.5f;
                        pushInst(varB ? kPineTrunkB : kPineTrunkA, pos, rot, scale,
                                 tintMaterial(pineBarkMat, tintVar, tintVar, tintVar));
                        pushInst(varB ? kPineCanopyB : kPineCanopyA, pos, rot, scale,
                                 tintMaterial(pineLeafMat, tintVar * warmShift, tintVar, tintVar * 0.96f));
                        colliders.push_back({glm::vec3(wx, wy + 2.2f * sY, wz),
                                             Lu::Component::ShapeKind::Cylinder,
                                             glm::vec3(0.36f * sXZ, 2.4f * sY, 0.36f * sXZ)});
                        trackY(wy, 10.0f * sY);
                    } else if (pick < wPine + wOak) {
                        const bool varB = d01(rng) > 0.5f;
                        pushInst(varB ? kOakTrunkB : kOakTrunkA, pos, rot, scale,
                                 tintMaterial(oakBarkMat, tintVar, tintVar, tintVar));
                        pushInst(varB ? kOakCanopyB : kOakCanopyA, pos, rot, scale,
                                 tintMaterial(oakLeafMat, tintVar * warmShift, tintVar * 1.02f, tintVar * 0.92f));
                        colliders.push_back({glm::vec3(wx, wy + 2.0f * sY, wz),
                                             Lu::Component::ShapeKind::Cylinder,
                                             glm::vec3(0.48f * sXZ, 2.2f * sY, 0.48f * sXZ)});
                        trackY(wy, 8.5f * sY);
                    } else {
                        pushInst(kBirchTrunk, pos, rot, scale,
                                 tintMaterial(birchBarkMat, 0.94f + 0.10f * d01(rng), 0.94f + 0.10f * d01(rng), 0.94f + 0.10f * d01(rng)));
                        pushInst(kBirchCanopy, pos, rot, scale,
                                 tintMaterial(birchLeafMat, tintVar * warmShift, tintVar * 1.04f, tintVar * 0.90f));
                        colliders.push_back({glm::vec3(wx, wy + 2.0f * sY, wz),
                                             Lu::Component::ShapeKind::Cylinder,
                                             glm::vec3(0.24f * sXZ, 2.2f * sY, 0.24f * sXZ)});
                        trackY(wy, 7.6f * sY);
                    }

                    // Forest-floor mushrooms & ferns tucked naturally near tree roots
                    if (d01(rng) < (0.35f + 0.40f * b.pine + 0.45f * b.mossy)) {
                        const float fa = d01(rng) * 6.2831853f;
                        const float fr = 0.85f + 0.85f * d01(rng);
                        const float fx = wx + std::cos(fa) * fr;
                        const float fz = wz + std::sin(fa) * fr;
                        const float fy = gen.sampleHeight(fx, fz);
                        const float fs = 0.75f + 0.55f * d01(rng);
                        pushInst(kFernRosette, {fx, fy - 0.04f, fz},
                                 glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                                 glm::vec3(fs), tintMaterial(fernMat, tintVar, tintVar * 1.05f, tintVar));
                    }
                    if (d01(rng) < (0.20f + 0.45f * b.mossy + 0.30f * b.pine)) {
                        const float ma = d01(rng) * 6.2831853f;
                        const float mr = 0.65f + 0.75f * d01(rng);
                        const float mx = wx + std::cos(ma) * mr;
                        const float mz = wz + std::sin(ma) * mr;
                        const float my = gen.sampleHeight(mx, mz);
                        const float ms = 0.80f + 0.60f * d01(rng);
                        pushInst((d01(rng) > 0.45f) ? kMushroomRed : kMushroomAmber,
                                 {mx, my - 0.02f, mz},
                                 glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                                 glm::vec3(ms), mushroomMat);
                    }
                }
            }

            // =================================================================
            // 2. MACRO LAYER: Boulders, Rocky Outcrops & Rare Standing Stones
            // =================================================================
            constexpr int rockGrid = 4;
            const float rockCell = chunkSz / static_cast<float>(rockGrid);
            for (int gz = 0; gz < rockGrid; ++gz) {
                for (int gx = 0; gx < rockGrid; ++gx) {
                    const float wx = minX + (static_cast<float>(gx) + 0.15f + 0.70f * d01(rng)) * rockCell;
                    const float wz = minZ + (static_cast<float>(gz) + 0.15f + 0.70f * d01(rng)) * rockCell;
                    if (inAnyClearing(wx, wz, 0.8f)) continue;

                    const BiomeSample b = gen.sampleBiome(wx, wz);
                    const float slope = gen.sampleSlope(wx, wz);
                    const float rockChance = 0.72f * b.highland
                                           + 0.34f * b.mossy
                                           + 0.24f * b.pine
                                           + 0.14f * b.oak
                                           + 0.12f * b.meadow
                                           + (slope > 0.18f ? 0.28f : 0.0f);
                    if (d01(rng) > rockChance) continue;

                    const float wy = gen.sampleHeight(wx, wz);
                    const float s = (0.65f + 0.95f * d01(rng)) * (1.0f + 0.45f * b.highland);
                    const float sy = s * (0.75f + 0.45f * d01(rng));
                    const float yaw = d01(rng) * 6.2831853f;
                    const glm::quat rot = glm::angleAxis(yaw, glm::vec3(0, 1, 0))
                                        * glm::angleAxis((d01(rng) - 0.5f) * 0.25f, glm::vec3(1, 0, 0));
                    const float sink = 0.18f * sy + slope * 0.65f;
                    const float shade = 0.82f + 0.30f * d01(rng);

                    const int variant = static_cast<int>(d01(rng) * 3.0f) % 3;
                    const PropBucket bk = (variant == 0) ? kBoulderA : ((variant == 1) ? kBoulderB : kBoulderC);
                    pushInst(bk, {wx, wy - sink, wz}, rot, {s, sy, s * (0.85f + 0.30f * d01(rng))},
                             tintMaterial(stoneMat, shade, shade, shade));
                    trackY(wy, 2.2f * sy);

                    // Add static sphere collider for medium/large boulders
                    if (s >= 0.85f) {
                        const float colRad = ((variant == 1) ? 1.25f : 0.95f) * s;
                        colliders.push_back({glm::vec3(wx, wy + colRad * 0.42f - sink, wz),
                                             Lu::Component::ShapeKind::Sphere,
                                             glm::vec3(colRad, colRad, colRad)});
                    }

                    // Scatter a pebble cluster beside the boulder
                    if (d01(rng) < 0.65f) {
                        const float pa = d01(rng) * 6.2831853f;
                        const float pr = 1.2f * s + 0.8f * d01(rng);
                        const float px = wx + std::cos(pa) * pr;
                        const float pz = wz + std::sin(pa) * pr;
                        pushInst(kPebbleCluster, {px, gen.sampleHeight(px, pz) - 0.03f, pz},
                                 glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                                 glm::vec3(0.85f + 0.65f * d01(rng)),
                                 tintMaterial(stoneMat, shade, shade, shade));
                    }
                }
            }

            // Rare ancient Standing Stone landmark (~1 in 6 chunks on meadows/highlands)
            if (!hasCampfire && d01(rng) < 0.18f) {
                const float wx = minX + (0.25f + 0.50f * d01(rng)) * chunkSz;
                const float wz = minZ + (0.25f + 0.50f * d01(rng)) * chunkSz;
                if (!inAnyClearing(wx, wz, 2.0f) && gen.sampleSlope(wx, wz) < 0.16f) {
                    const float wy = gen.sampleHeight(wx, wz);
                    const float s = 0.90f + 0.45f * d01(rng);
                    pushInst(kStandingStone, {wx, wy - 0.12f, wz},
                             glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                             glm::vec3(s), standingStoneMat);
                    colliders.push_back({glm::vec3(wx, wy + 1.6f * s, wz),
                                         Lu::Component::ShapeKind::Box,
                                         glm::vec3(0.45f * s, 1.8f * s, 0.30f * s)});
                    trackY(wy, 4.0f * s);
                }
            }

            // =================================================================
            // 3. MESO LAYER: Bushes & Fallen Logs
            // =================================================================
            const int bushCount = 16;
            for (int i = 0; i < bushCount; ++i) {
                const float wx = minX + d01(rng) * chunkSz;
                const float wz = minZ + d01(rng) * chunkSz;
                if (inAnyClearing(wx, wz, 0.5f)) continue;
                if (gen.sampleSlope(wx, wz) > 0.24f) continue;

                const BiomeSample b = gen.sampleBiome(wx, wz);
                const float chance = 0.85f * b.oak + 0.70f * b.pine + 0.80f * b.mossy + 0.35f * b.meadow + 0.12f * b.highland;
                if (d01(rng) > chance) continue;

                const float wy = gen.sampleHeight(wx, wz);
                const float s = 0.70f + 0.70f * d01(rng);
                const float tint = 0.82f + 0.32f * d01(rng);
                pushInst((d01(rng) > 0.5f) ? kBushA : kBushB,
                         {wx, wy - 0.08f, wz},
                         glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                         glm::vec3(s, s * (0.82f + 0.32f * d01(rng)), s),
                         tintMaterial(bushMat, tint, tint * 1.03f, tint * 0.94f));
                trackY(wy, 1.4f * s);
            }

            // Fallen mossy logs in forests & mossy valleys (0..3 per chunk)
            for (int i = 0; i < 3; ++i) {
                const float wx = minX + (0.12f + 0.76f * d01(rng)) * chunkSz;
                const float wz = minZ + (0.12f + 0.76f * d01(rng)) * chunkSz;
                if (inAnyClearing(wx, wz, 1.5f)) continue;
                if (gen.sampleSlope(wx, wz) > 0.14f) continue;

                const BiomeSample b = gen.sampleBiome(wx, wz);
                if (d01(rng) > (0.55f * b.pine + 0.65f * b.mossy + 0.35f * b.oak)) continue;

                const float wy = gen.sampleHeight(wx, wz);
                const float s = 0.85f + 0.45f * d01(rng);
                pushInst(kFallenLog, {wx, wy - 0.05f, wz},
                         glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                         glm::vec3(s), oakBarkMat);
                trackY(wy, 0.8f * s);
            }

            // =================================================================
            // 4. MICRO LAYER: Wildflower Meadows, Ferns & Pebbles
            // =================================================================
            const int flowerCount = 26;
            for (int i = 0; i < flowerCount; ++i) {
                const float wx = minX + d01(rng) * chunkSz;
                const float wz = minZ + d01(rng) * chunkSz;
                if (inAnyClearing(wx, wz, -5.0f)) continue; // Allow wildflowers near clearing edge!
                if (gen.sampleSlope(wx, wz) > 0.22f) continue;

                const BiomeSample b = gen.sampleBiome(wx, wz);
                const float chance = 0.92f * b.meadow + 0.65f * b.oak + 0.35f * b.mossy + 0.10f * b.pine;
                if (d01(rng) > chance) continue;

                const float wy = gen.sampleHeight(wx, wz);
                const float s = 0.85f + 0.55f * d01(rng);
                const float rPick = d01(rng);
                const PropBucket fb = (rPick < 0.44f) ? kFlowerGold
                                    : ((rPick < 0.76f) ? kFlowerLavender : kFlowerCrimson);
                pushInst(fb, {wx, wy - 0.02f, wz},
                         glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                         glm::vec3(s), wildflowerMat);
                trackY(wy, 0.65f * s);
            }

            const int fernCount = 22;
            for (int i = 0; i < fernCount; ++i) {
                const float wx = minX + d01(rng) * chunkSz;
                const float wz = minZ + d01(rng) * chunkSz;
                if (inAnyClearing(wx, wz, -4.0f)) continue;
                if (gen.sampleSlope(wx, wz) > 0.24f) continue;

                const BiomeSample b = gen.sampleBiome(wx, wz);
                const float chance = 0.88f * b.mossy + 0.78f * b.pine + 0.55f * b.oak + 0.14f * b.meadow;
                if (d01(rng) > chance) continue;

                const float wy = gen.sampleHeight(wx, wz);
                const float s = 0.75f + 0.65f * d01(rng);
                const float tint = 0.84f + 0.28f * d01(rng);
                pushInst(kFernRosette, {wx, wy - 0.03f, wz},
                         glm::angleAxis(d01(rng) * 6.2831853f, glm::vec3(0, 1, 0)),
                         glm::vec3(s), tintMaterial(fernMat, tint, tint * 1.04f, tint));
                trackY(wy, 0.8f * s);
            }

            // =================================================================
            // 5. Commit non-empty MultiMesh batches + optional procedural campfire
            // =================================================================
            PropChunkRecord rec{};
            rec.coord = coord;
            rec.colliderSpecs = std::move(colliders);

            if (minY > maxY) {
                minY = gen.sampleHeight(centerX, centerZ);
                maxY = minY + 6.0f;
            }
            const float centerY = 0.5f * (minY + maxY);
            const float halfY = 0.5f * (maxY - minY);
            const float cullR = std::sqrt(0.5f * chunkSz * chunkSz + halfY * halfY) + 4.0f;
            const glm::vec4 cullSphere(centerX, centerY, centerZ, cullR);

            uint32_t totalChunkInstances = 0;
            for (uint32_t bIdx = 0; bIdx < kBucketCount; ++bIdx) {
                auto& instVec = buckets[bIdx];
                if (instVec.empty()) continue;

                // Shuffle so distance thinning drops instances uniformly across the chunk
                std::shuffle(instVec.begin(), instVec.end(), rng);
                totalChunkInstances += static_cast<uint32_t>(instVec.size());

                if (vState.enableVisuals && shapes && vState.propRoot.is_valid() && vState.multiMeshPipe.is_valid()) {
                    flecs::entity meshEnt = meshForBucket(*shapes, static_cast<PropBucket>(bIdx));
                    if (!meshEnt.is_valid()) continue;

                    Lu::Component::MultiMeshParams mp{};
                    if (bIdx <= kBirchCanopy || bIdx == kBoulderA || bIdx == kBoulderB ||
                        bIdx == kBoulderC || bIdx == kStandingStone) {
                        mp.setDistanceCulling(cfg.macroPropMaxDrawDist);
                    } else if (bIdx == kFallenLog || bIdx == kBushA || bIdx == kBushB ||
                               bIdx == kMushroomRed || bIdx == kMushroomAmber) {
                        mp.setDistanceThinning(cfg.mesoPropMaxDrawDist * 0.55f, cfg.mesoPropMaxDrawDist, 0.25f, 2u);
                    } else {
                        mp.setDistanceThinning(cfg.microPropMaxDrawDist * 0.48f, cfg.microPropMaxDrawDist, 0.20f, 3u);
                    }

                    const bool isStaticRock = (bIdx == kFallenLog || bIdx == kBoulderA || bIdx == kBoulderB ||
                                               bIdx == kBoulderC || bIdx == kPebbleCluster || bIdx == kStandingStone ||
                                               bIdx == kMushroomRed || bIdx == kMushroomAmber);
                    const bool isFoliageCard = (bIdx == kPineCanopyA || bIdx == kPineCanopyB ||
                                                bIdx == kOakCanopyA || bIdx == kOakCanopyB ||
                                                bIdx == kBirchCanopy || bIdx == kBushA || bIdx == kBushB ||
                                                bIdx == kFernRosette);

                    flecs::entity parentRoot = isStaticRock ? vState.staticPropRoot : vState.propRoot;
                    flecs::entity pipeEnt = isStaticRock ? vState.multiMeshPipe
                                          : (isFoliageCard ? vState.windFoliagePipe : vState.windWoodPipe);

                    // Compute tight per-bucket world bounding sphere so VSM culling does not
                    // test sparse buckets (e.g. 2-4 trees) against the entire 64m chunk footprint.
                    glm::vec3 bMin(1e9f), bMax(-1e9f);
                    float maxInstScale = 1.0f;
                    for (const auto& inst : instVec) {
                        bMin = glm::min(bMin, inst.transform.position);
                        bMax = glm::max(bMax, inst.transform.position);
                        maxInstScale = std::max(maxInstScale, std::max({inst.transform.scale.x, inst.transform.scale.y, inst.transform.scale.z}));
                    }
                    const float estItemExtent = (bIdx <= kBirchCanopy) ? (11.5f * maxInstScale)
                                              : ((bIdx == kStandingStone || bIdx == kBoulderA || bIdx == kBoulderB || bIdx == kBoulderC)
                                                  ? (3.5f * maxInstScale) : (2.0f * maxInstScale));
                    const glm::vec3 bCenter = 0.5f * (bMin + bMax) + glm::vec3(0.0f, estItemExtent * 0.35f, 0.0f);
                    float bRadSq = 0.0f;
                    for (const auto& inst : instVec) {
                        const glm::vec3 d = inst.transform.position - bCenter;
                        bRadSq = std::max(bRadSq, glm::dot(d, d));
                    }
                    const glm::vec4 bucketCullSphere(bCenter, std::sqrt(bRadSq) + estItemExtent);

                    const std::string entName = "FantasyProp_" + std::to_string(coord.x) + "_" +
                                                std::to_string(coord.y) + "_B" + std::to_string(bIdx);
                    flecs::entity mmEnt = world.entity(entName.c_str())
                        .child_of(parentRoot)
                        .set(Lu::Component::MultiMesh{
                            meshEnt,
                            pipeEnt,
                            std::move(instVec),
                            bucketCullSphere,
                            Lu::Component::MultiMeshMode::Static
                        })
                        .set(mp);

                    if (!isStaticRock) {
                        const bool isLowPlant = (bIdx == kBushA || bIdx == kBushB || bIdx == kFernRosette ||
                                                 bIdx == kFlowerGold || bIdx == kFlowerLavender || bIdx == kFlowerCrimson);
                        mmEnt.set(Lu::Component::WindMultiMeshTag{
                            .branchAmp = isFoliageCard ? 0.08f : 0.05f,
                            .flutterAmp = isFoliageCard ? 0.05f : 0.0f,
                            .heightNorm = isLowPlant ? 1.25f : 8.0f,
                            .trampleStrength = isLowPlant ? 1.20f : 0.0f
                        });
                    }
                    rec.multiMeshEntities.push_back(mmEnt);
                }
            }

            // Procedural traveler campfire in clearing
            if (hasCampfire && vState.enableVisuals) {
                const std::string fireName = "FantasyCampfire_" + std::to_string(coord.x) + "_" + std::to_string(coord.y);
                flecs::entity fireEnt = world.entity(fireName.c_str())
                    .set(Lu::Component::Transform{campPos, glm::vec3(0.0f), glm::vec3(1.0f)})
                    .add<Lu::Component::TransformGpu>()
                    .set(Lu::Component::FireEmitter{
                        .preset = Lu::FirePreset::Campfire,
                        .scale = 0.92f,
                        .intensity = 1.15f,
                        .smokeCount = 48,
                        .sparkCount = 40,
                        .enablePointLight = true,
                        .seed = static_cast<float>((coord.x * 31 + coord.y * 17) & 255) * 0.1f
                    });
                rec.campfireEntities.push_back(fireEnt);
                ++vState.activeCampfireCount;
            }

            rec.instanceCount = totalChunkInstances;
            auto [it, inserted] = vState.propChunks.emplace(key, std::move(rec));
            vState.activeInstanceCount += totalChunkInstances;
            ++vState.totalPropChunksCreated;

            if (withColliders && inserted) {
                spawnChunkColliders(world, vState, it->second);
            }
        }

        static void evictPropChunk(VegetationStreamingState& vState, uint64_t key) {
            auto it = vState.propChunks.find(key);
            if (it == vState.propChunks.end()) return;

            auto& rec = it->second;
            evictChunkColliders(vState, rec);

            for (auto& e : rec.multiMeshEntities) {
                if (e.is_alive()) e.destruct();
            }
            for (auto& e : rec.campfireEntities) {
                if (e.is_alive()) {
                    e.destruct();
                    if (vState.activeCampfireCount > 0) --vState.activeCampfireCount;
                }
            }

            if (vState.activeInstanceCount >= rec.instanceCount) vState.activeInstanceCount -= rec.instanceCount;
            else vState.activeInstanceCount = 0;

            vState.propChunks.erase(it);
            ++vState.totalPropChunksEvicted;
        }

        static void prewarmAround(flecs::world& world, const glm::vec3& focusPos, int initialRadius = 2) {
            if (!world.has<TerrainStreamingState>() || !world.has<VegetationStreamingState>()) return;
            const auto& gen = world.get<TerrainStreamingState>().generator;
            const auto& cfg = gen.config();
            auto& vState = world.get_mut<VegetationStreamingState>();

            const glm::ivec2 fc = worldToPropChunk(focusPos.x, focusPos.z, cfg.propChunkSize);
            vState.lastFocusPropChunk = fc;

            const int r = std::min(initialRadius, cfg.propLoadRadiusChunks);
            for (int dz = -r; dz <= r; ++dz) {
                for (int dx = -r; dx <= r; ++dx) {
                    const int cheb = std::max(std::abs(dx), std::abs(dz));
                    const bool needCol = (cheb <= cfg.propColliderRadiusChunks);
                    spawnPropChunk(world, gen, vState, fc + glm::ivec2(dx, dz), needCol);
                }
            }
        }

        explicit VegetationStreamingModule(flecs::world& world) {
            world.component<VegetationStreamingState>();
            if (!world.has<VegetationStreamingState>()) {
                world.set<VegetationStreamingState>({});
            }

            auto& vState = world.get_mut<VegetationStreamingState>();
            if (vState.enableVisuals) {
                Lu::Assets::ScopedRootScope rootScope(world);
                if (!vState.multiMeshPipe.is_valid()) {
                    vState.multiMeshPipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                        .name = "MultiMeshPipe::FantasyStaticProps",
                        .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
                        .vertexShader = "shader/multi_mesh_basic.vert.spv",
                        .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                        .cullMode = VK_CULL_MODE_BACK_BIT
                    });
                }
                if (!vState.windWoodPipe.is_valid()) {
                    vState.windWoodPipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                        .name = "MultiMeshPipe::FantasyWindWood",
                        .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
                        .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                        .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                        .cullMode = VK_CULL_MODE_BACK_BIT,
                        .vsmVertexShader = "shader/vsm_multimesh_tree_wind.vert.spv"
                    });
                }
                if (!vState.windFoliagePipe.is_valid()) {
                    vState.windFoliagePipe = Lu::Assets::registerMultiMeshPipe(world, Lu::GraphicsPipelineConfig{
                        .name = "MultiMeshPipe::FantasyWindFoliage",
                        .capacity = Lu::Core::MAX_MULTI_MESH_INSTANCES,
                        .vertexShader = "shader/multi_mesh_tree_wind.vert.spv",
                        .fragmentShader = "shader/multi_mesh_pbr_foliage.frag.spv",
                        .cullMode = VK_CULL_MODE_NONE,
                        .vsmVertexShader = "shader/vsm_multimesh_tree_wind.vert.spv",
                        .vsmCullMode = VK_CULL_MODE_NONE
                    });
                }
                if (!vState.propRoot.is_valid()) {
                    vState.propRoot = world.entity("FantasyWindPropRoot")
                        .set(Lu::Component::Transform{})
                        .add<Lu::Component::TransformGpu>();
                }
                if (!vState.staticPropRoot.is_valid()) {
                    vState.staticPropRoot = world.entity("FantasyStaticPropRoot")
                        .add<Lu::Component::Static>()
                        .set(Lu::Component::Transform{})
                        .add<Lu::Component::TransformGpu>();
                }
            }

            auto focusQuery = world.query<const Lu::Component::Transform, const Lu::Component::PhysicsFocus>();

            // Flecs immediate PreUpdate system: streams open-world MultiMesh vegetation/stone
            // chunks and inner-ring Jolt static trunk/boulder colliders around PhysicsFocus.
            world.system("Fantasy::StreamVegetationAndColliders")
                .kind(flecs::PreUpdate)
                .immediate()
                .run([focusQuery](flecs::iter& it) {
                    while (it.next()) {
                        flecs::world w = it.world();
                        if (!w.has<TerrainStreamingState>() || !w.has<VegetationStreamingState>()) continue;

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
                        auto& vState = w.get_mut<VegetationStreamingState>();

                        const glm::ivec2 fc = worldToPropChunk(focusPos.x, focusPos.z, cfg.propChunkSize);
                        vState.lastFocusPropChunk = fc;

                        // ---- 1. Evict distant prop chunks (farthest first) ----
                        {
                            std::vector<std::pair<int, uint64_t>> toEvict;
                            for (const auto& [key, rec] : vState.propChunks) {
                                const int cheb = std::max(std::abs(rec.coord.x - fc.x),
                                                          std::abs(rec.coord.y - fc.y));
                                if (cheb > cfg.propEvictRadiusChunks) {
                                    toEvict.push_back({cheb, key});
                                }
                            }
                            std::sort(toEvict.begin(), toEvict.end(),
                                      [](const auto& a, const auto& b) { return a.first > b.first; });

                            uint32_t evicted = 0;
                            for (const auto& [_, key] : toEvict) {
                                if (evicted >= cfg.maxPropChunksEvictedPerFrame) break;
                                evictPropChunk(vState, key);
                                ++evicted;
                            }
                        }

                        // ---- 2. Sync inner-ring static Jolt colliders on existing prop chunks ----
                        for (auto& [_, rec] : vState.propChunks) {
                            const int cheb = std::max(std::abs(rec.coord.x - fc.x),
                                                      std::abs(rec.coord.y - fc.y));
                            if (!rec.collidersActive && cheb <= cfg.propColliderRadiusChunks) {
                                spawnChunkColliders(w, vState, rec);
                            } else if (rec.collidersActive && cheb > cfg.propColliderEvictRadiusChunks) {
                                evictChunkColliders(vState, rec);
                            }
                        }

                        // ---- 3. Create missing prop chunks (nearest first, budgeted) ----
                        {
                            std::vector<std::pair<int, glm::ivec2>> toCreate;
                            const int r = cfg.propLoadRadiusChunks;
                            for (int dz = -r; dz <= r; ++dz) {
                                for (int dx = -r; dx <= r; ++dx) {
                                    const glm::ivec2 c = fc + glm::ivec2(dx, dz);
                                    const uint64_t key = TerrainGenerator::chunkKey(c);
                                    if (vState.propChunks.find(key) == vState.propChunks.end()) {
                                        toCreate.push_back({dx * dx + dz * dz, c});
                                    }
                                }
                            }
                            std::sort(toCreate.begin(), toCreate.end(),
                                      [](const auto& a, const auto& b) { return a.first < b.first; });

                            uint32_t created = 0;
                            for (const auto& [_, c] : toCreate) {
                                if (created >= cfg.maxPropChunksCreatedPerFrame) break;
                                const int cheb = std::max(std::abs(c.x - fc.x), std::abs(c.y - fc.y));
                                const bool needCol = (cheb <= cfg.propColliderRadiusChunks);
                                spawnPropChunk(w, gen, vState, c, needCol);
                                ++created;
                            }
                        }
                    }
                });
        }

    private:
        static flecs::entity meshForBucket(const Shapes::ShapeCatalog& s, PropBucket b) {
            switch (b) {
                case kPineTrunkA:     return s.pineTrunkA;
                case kPineTrunkB:     return s.pineTrunkB;
                case kPineCanopyA:    return s.pineCanopyA;
                case kPineCanopyB:    return s.pineCanopyB;
                case kOakTrunkA:      return s.oakTrunkA;
                case kOakTrunkB:      return s.oakTrunkB;
                case kOakCanopyA:     return s.oakCanopyA;
                case kOakCanopyB:     return s.oakCanopyB;
                case kBirchTrunk:     return s.birchTrunk;
                case kBirchCanopy:    return s.birchCanopy;
                case kFallenLog:      return s.fallenLog;
                case kBushA:          return s.bushA;
                case kBushB:          return s.bushB;
                case kFernRosette:    return s.fernRosette;
                case kFlowerGold:     return s.wildflowerGold;
                case kFlowerLavender: return s.wildflowerLavender;
                case kFlowerCrimson:  return s.wildflowerCrimson;
                case kMushroomRed:    return s.mushroomRed;
                case kMushroomAmber:  return s.mushroomAmber;
                case kBoulderA:       return s.boulderA;
                case kBoulderB:       return s.boulderB;
                case kBoulderC:       return s.boulderC;
                case kPebbleCluster:  return s.pebbleCluster;
                case kStandingStone:  return s.standingStone;
                default:              return flecs::entity::null();
            }
        }
    };

} // namespace Fantasy
