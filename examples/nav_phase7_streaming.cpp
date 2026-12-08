#include "flecs.h"
#include "Shape.hpp"
#include "NavMeshModule.hpp"
#include "NavAgentModule.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <thread>
#include <vector>

namespace {

Lu::Component::Transform makeTransform(
    const glm::vec3& pos,
    const glm::vec3& scale = glm::vec3(1.0f)) {
    return Lu::Component::Transform(pos, glm::vec3(0.0f), scale);
}

float hillHeight(float x, float z) {
    return 1.2f * std::sin(x * 0.08f) * std::cos(z * 0.08f) + 0.5f * std::sin((x + z) * 0.05f);
}

} // namespace

int main() {
    flecs::world world;
    world.import<Lu::Module::NavMeshModule>();
    world.import<Lu::Module::NavAgentModule>();

    const Lu::Shape::Cube unitCube{.halfSize = {0.5f, 0.5f, 0.5f}};
    auto cubeGeom = world.entity("Mesh::Cube").set<Lu::Component::CpuMeshGeometry>({
        Lu::Core::NavSourceMesh::fromVertices(unitCube.getVertices(), unitCube.getIndices()),
        /*isClockwise=*/true
    });

    auto spawnBox = [&](const char* name, const glm::vec3& pos, const glm::vec3& size, flecs::entity nav) {
        auto parent = world.entity((std::string(name) + "_P").c_str())
            .set<Lu::Component::Transform>(makeTransform(pos, size));
        return world.entity(name)
            .child_of(parent)
            .set<Lu::Component::Mesh>({cubeGeom, flecs::entity{}})
            .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
            .add<Lu::Component::NavMemberOf>(nav);
    };

    // ---- Test 1: Asynchronous Full-Mesh Baking (asyncBake = true) -----------
    const std::string cachePath = "nav_phase7_test_cache.lunav";
    std::error_code ec;
    std::filesystem::remove(cachePath, ec);

    uint32_t bakedPolys = 0;
    {
        auto asyncNav = world.entity("AsyncNav")
            .set<Lu::Component::NavMesh>({
                .agentRadius = 0.35f,
                .agentHeight = 1.80f,
                .cellSize    = 0.25f,
                .cellHeight  = 0.15f,
                .tileSize    = 32,
                .asyncBake   = true,
            })
            .set<Lu::Component::NavCacheFile>({.path = cachePath, .autoLoad = true, .autoSave = true});

        spawnBox("AsyncFloor",  {0.0f, -0.5f, 0.0f}, {24.0f, 1.0f, 24.0f}, asyncNav);
        spawnBox("AsyncPillar", {0.0f,  1.5f, 0.0f}, { 3.0f, 3.0f,  3.0f}, asyncNav);

        int ticks = 0;
        while (!asyncNav.has<Lu::Component::NavMeshReady>() && ticks < 200) {
            world.progress(1.0f / 60.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            ++ticks;
        }
        if (!asyncNav.has<Lu::Component::NavMeshReady>() || asyncNav.has<Lu::Component::NavBakePending>()) {
            std::cerr << "[FAIL] Test 1 (AsyncBake): NavMesh did not become ready.\n";
            return 1;
        }

        const auto& rt = *asyncNav.get<Lu::Component::NavMeshState>().runtime;
        bakedPolys = rt.polyCount;
        auto path = Lu::Navigation::NavPathfinder::findStraightPath(rt, {-8.0f, 0.0f, 0.0f}, {8.0f, 0.0f, 0.0f});
        if (!path.found || path.partial) {
            std::cerr << "[FAIL] Test 1 (AsyncBake): pathfinding failed on async-baked NavMesh.\n";
            return 2;
        }
        if (!std::filesystem::exists(cachePath)) {
            std::cerr << "[FAIL] Test 2 (CacheSave): .lunav cache file was not created.\n";
            return 3;
        }
    }

    // ---- Test 2: Instant .lunav Binary Cache Load & Hash Invalidation -------
    {
        // 2A: Matching config loads directly from .lunav cache
        auto cachedNav = world.entity("CachedNav")
            .set<Lu::Component::NavMesh>({
                .agentRadius = 0.35f,
                .agentHeight = 1.80f,
                .cellSize    = 0.25f,
                .cellHeight  = 0.15f,
                .tileSize    = 32,
                .asyncBake   = false,
            })
            .set<Lu::Component::NavCacheFile>({.path = cachePath, .autoLoad = true, .autoSave = false});

        spawnBox("CachedFloor",  {0.0f, -0.5f, 0.0f}, {24.0f, 1.0f, 24.0f}, cachedNav);
        spawnBox("CachedPillar", {0.0f,  1.5f, 0.0f}, { 3.0f, 3.0f,  3.0f}, cachedNav);

        const auto t0 = std::chrono::steady_clock::now();
        world.progress(1.0f / 60.0f);
        const auto loadUs = std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - t0).count();

        if (!cachedNav.has<Lu::Component::NavMeshReady>()) {
            std::cerr << "[FAIL] Test 2A (CacheLoad): CachedNav not ready.\n";
            return 4;
        }
        const auto& crt = *cachedNav.get<Lu::Component::NavMeshState>().runtime;
        if (crt.polyCount != bakedPolys) {
            std::cerr << "[FAIL] Test 2A (CacheLoad): polyCount mismatch (" << crt.polyCount << " vs " << bakedPolys << ").\n";
            return 5;
        }
        auto path = Lu::Navigation::NavPathfinder::findStraightPath(crt, {-8.0f, 0.0f, 0.0f}, {8.0f, 0.0f, 0.0f});
        if (!path.found || path.partial) {
            std::cerr << "[FAIL] Test 2A (CacheLoad): pathfinding failed on cached NavMesh.\n";
            return 6;
        }

        // 2B: Mismatched config hash (agentRadius changed) rejects stale cache cleanly
        Lu::Component::NavMesh mismatchedCfg{};
        mismatchedCfg.agentRadius = 0.65f;
        mismatchedCfg.tileSize = 32;
        auto badLoad = Lu::Navigation::NavBuilder::loadBinary(cachePath, mismatchedCfg, 0xDEADBEEFull);
        if (badLoad.valid()) {
            std::cerr << "[FAIL] Test 2B (CacheHash): expected hash mismatch to reject stale cache.\n";
            return 7;
        }
        (void)loadUs;
    }
    std::filesystem::remove(cachePath, ec);

    // ---- Test 3: Open-World NavFocus Streaming with Hysteresis --------------
    {
        auto streamNav = world.entity("OpenWorldNav")
            .set<Lu::Component::NavMesh>({
                .agentRadius = 0.35f,
                .agentHeight = 1.80f,
                .cellSize    = 0.30f,
                .cellHeight  = 0.15f,
                .tileSize    = 32, // 32 * 0.30 = 9.6m tiles -> 96x96m world = 10x10 = 100 tiles
                .maxAgents   = 64,
            })
            .set<Lu::Component::NavStreaming>({
                .activateRadius   = 14.0f,
                .deactivateRadius = 22.0f,
                .updateInterval   = 0.05f,
                .maxTilesPerFrame = 8,
            });

        // 4x4 grid of 24m x 24m TerrainChunks covering [-48, +48] in X and Z
        constexpr uint32_t kSamples = 17; // 16 cells * 1.5m = 24m per chunk
        constexpr float kCell = 1.5f;
        for (int cz = 0; cz < 4; ++cz) {
            for (int cx = 0; cx < 4; ++cx) {
                Lu::Component::TerrainChunk tc{};
                tc.coord = {cx, cz};
                tc.origin = {-48.0f + cx * 24.0f, 0.0f, -48.0f + cz * 24.0f};
                tc.sampleCount = kSamples;
                tc.cellSize = kCell;
                tc.heightScale = 1.0f;
                tc.heights.resize(kSamples * kSamples);
                for (uint32_t z = 0; z < kSamples; ++z) {
                    for (uint32_t x = 0; x < kSamples; ++x) {
                        const float wx = tc.origin.x + x * kCell;
                        const float wz = tc.origin.z + z * kCell;
                        tc.heights[z * kSamples + x] = hillHeight(wx, wz);
                    }
                }
                world.entity()
                    .set<Lu::Component::TerrainChunk>(std::move(tc))
                    .set<Lu::Component::NavSurface>({.area = Lu::NavArea::Walkable})
                    .add<Lu::Component::NavMemberOf>(streamNav);
            }
        }

        // Focus starts in SW corner (-32, 0, -32)
        auto focus = world.entity("PlayerFocus")
            .set<Lu::Component::Transform>(makeTransform({-32.0f, 0.0f, -32.0f}))
            .add<Lu::Component::NavFocus>();

        for (int f = 0; f < 80; ++f) {
            world.progress(1.0f / 30.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        const auto& srt = *streamNav.get<Lu::Component::NavMeshState>().runtime;
        if (srt.tileCount == 0 || srt.tileCount >= 50) {
            std::cerr << "[FAIL] Test 3A (Streaming SW): expected partial local tiles, got " << srt.tileCount << '\n';
            return 8;
        }
        auto swPath = Lu::Navigation::NavPathfinder::findStraightPath(srt, {-36.0f, 0.0f, -36.0f}, {-28.0f, 0.0f, -28.0f});
        auto nePathBefore = Lu::Navigation::NavPathfinder::findStraightPath(srt, {28.0f, 0.0f, 28.0f}, {36.0f, 0.0f, 36.0f});
        if (!swPath.found || nePathBefore.found) {
            std::cerr << "[FAIL] Test 3A (Streaming SW): swFound=" << swPath.found << " neFoundBefore=" << nePathBefore.found << '\n';
            return 9;
        }

        // Move focus across the 96x96m world to NE corner (+32, 0, +32)
        focus.set<Lu::Component::Transform>(makeTransform({32.0f, 0.0f, 32.0f}));
        for (int f = 0; f < 100; ++f) {
            world.progress(1.0f / 30.0f);
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }

        auto swPathAfter = Lu::Navigation::NavPathfinder::findStraightPath(srt, {-36.0f, 0.0f, -36.0f}, {-28.0f, 0.0f, -28.0f});
        auto nePathAfter = Lu::Navigation::NavPathfinder::findStraightPath(srt, {28.0f, 0.0f, 28.0f}, {36.0f, 0.0f, 36.0f});
        if (swPathAfter.found || !nePathAfter.found || srt.tileCount >= 50) {
            std::cerr << "[FAIL] Test 3B (Streaming NE): swFoundAfter=" << swPathAfter.found
                      << " neFoundAfter=" << nePathAfter.found << " tiles=" << srt.tileCount << '\n';
            return 10;
        }
    }

    std::cout << "[PASS] Phase 7 async bake, .lunav binary cache, and open-world NavFocus streaming test succeeded.\n";
    return 0;
}
