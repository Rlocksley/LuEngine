#pragma once

#include "Global.hpp"
#include <cstdint>

namespace Fantasy {

    // Deterministic world-wide configuration shared by terrain, physics heightfields,
    // grass streaming (Phase 2), and vegetation/prop streaming (Phase 5).
    struct WorldConfig {
        uint32_t seed{421337u};

        // Unified terrain/physics chunk dimensions:
        // 32 cells * 1.0m = 32m x 32m per chunk (sampleCount = 33, valid for Jolt blockSize = 2).
        uint32_t terrainSampleCount{33u};
        float terrainCellSize{1.0f};

        // Visual terrain streaming rings (in chunks around PhysicsFocus) with hysteresis.
        int visualLoadRadiusChunks{5};       // 11x11 chunks (~352m x 352m visible horizon)
        int visualEvictRadiusChunks{6};      // Evict beyond 6 chunks to prevent thrashing

        // Physics HeightField streaming rings (in chunks around PhysicsFocus) with hysteresis.
        int physicsLoadRadiusChunks{2};      // 5x5 chunks (~160m x 160m physics collision grid)
        int physicsEvictRadiusChunks{3};     // Evict beyond 3 chunks

        // Per-frame streaming budgets to keep frame times smooth during traversal.
        uint32_t maxVisualChunksCreatedPerFrame{4u};
        uint32_t maxVisualChunksEvictedPerFrame{6u};
        uint32_t maxPhysicsChunksCreatedPerFrame{4u};
        uint32_t maxPhysicsChunksEvictedPerFrame{6u};

        // Phase 2: Flecs-streamed Foliage48 grass MultiMesh settings.
        float grassChunkSize{16.0f};
        uint32_t grassBladesPerChunk{3200u};
        int grassLoadRadiusChunks{4};         // 9x9 chunks (144m x 144m grass blanket)
        int grassEvictRadiusChunks{5};        // Hysteresis eviction beyond 5 chunks
        uint32_t maxGrassChunksCreatedPerFrame{3u};
        uint32_t maxGrassChunksEvictedPerFrame{6u};
        float grassThinStartDist{16.0f};
        float grassMaxDrawDist{72.0f};
        float grassMinDensity{0.18f};
        uint32_t grassMinChunkBlades{256u};
        float grassWindStrength{0.55f};
        float grassWindSpeed{1.65f};
        float grassMaxSlope{0.26f};

        // Phase 5: Flecs-streamed open-world vegetation, stones, campfires & trunk/boulder colliders.
        float propChunkSize{64.0f};            // 2x2 terrain chunks per prop chunk (keeps total MultiMeshes well below MAX_MULTI_MESHES)
        int propLoadRadiusChunks{3};           // 7x7 chunks (~448m x 448m forested horizon)
        int propEvictRadiusChunks{4};          // Hysteresis eviction beyond 4 chunks
        int propColliderRadiusChunks{1};       // 3x3 chunks (~192m x 192m active Jolt trunk/boulder colliders)
        int propColliderEvictRadiusChunks{2};  // Evict colliders beyond 2 chunks
        uint32_t maxPropChunksCreatedPerFrame{2u};
        uint32_t maxPropChunksEvictedPerFrame{4u};
        float macroPropMaxDrawDist{230.0f};    // Trees, boulders, standing stones
        float mesoPropMaxDrawDist{120.0f};     // Bushes, fallen logs, mushrooms
        float microPropMaxDrawDist{72.0f};     // Ferns, wildflowers, pebbles

        // Spawn clearing radius around (0, 0) where terrain flattens gently for the campfire.
        float spawnClearingRadius{6.0f};
        float spawnClearingBlend{8.0f};

        float chunkWorldSize() const {
            return static_cast<float>(terrainSampleCount - 1u) * terrainCellSize;
        }
    };

    enum class BiomeId : uint8_t {
        SunlitMeadow    = 0,
        AncientPine     = 1,
        OakGlade        = 2,
        MossyValley     = 3,
        RockyHighlands  = 4,
    };

    inline const char* biomeName(BiomeId id) {
        switch (id) {
            case BiomeId::SunlitMeadow:   return "Sunlit Meadow";
            case BiomeId::AncientPine:    return "Ancient Pine Forest";
            case BiomeId::OakGlade:       return "Oak Glade";
            case BiomeId::MossyValley:    return "Mossy Valley";
            case BiomeId::RockyHighlands: return "Rocky Highlands";
            default:                      return "Wilderness";
        }
    }

    // Terrain physics material indices matching TerrainChunk::materials palette.
    enum TerrainMatIndex : uint8_t {
        kMatGrass = 0,
        kMatDirt  = 1,
        kMatRock  = 2,
    };

} // namespace Fantasy
