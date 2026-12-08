#pragma once

#include "StrategyCore.hpp"
#include "component/Light.hpp"

#include <cmath>
#include <string>

namespace Strategy {

struct StrategyBattlefieldModule {
    explicit StrategyBattlefieldModule(flecs::world& world) {
        const auto cubeMesh    = world.lookup(kMeshCube);
        const auto pyramidMesh = world.lookup(kMeshPyramid);
        const auto cylMesh     = world.lookup(kMeshCylinder);
        const auto coneMesh    = world.lookup(kMeshCone);
        const auto solidPipe   = world.lookup(kPipeSolid);
        const auto ghostPipe   = world.lookup(kPipeGhost);

        // ---------------------------------------------------------------------
        // 0. Tiled DetourTileCache NavMesh covering the 160 x 160 Battlefield
        // ---------------------------------------------------------------------
        const auto navMesh = world.entity("BattlefieldNavMesh")
            .set<Lu::Component::NavMesh>({
                .agentRadius     = 0.42f,
                .agentHeight     = 1.85f,
                .maxSlopeDegrees = 45.0f,
                .maxClimb        = 0.40f,
                .cellSize        = 0.40f,
                .cellHeight      = 0.20f,
                .tileSize        = 32u,
                .maxAgents       = 256u
            });

        if (auto* gs = world.try_get_mut<StrategyGameState>()) {
            gs->navMeshEntity = navMesh;
        }

        // ---------------------------------------------------------------------
        // 1. Main 160 x 160 Grass Battlefield Floor (top surface at y = 0.0)
        // ---------------------------------------------------------------------
        const auto floorEntity = spawnStaticProp(
            world,
            "BattlefieldGround",
            glm::vec3(0.0f, -kFloorHalfHeight, 0.0f),
            glm::vec3(kMapHalfExtent, kFloorHalfHeight, kMapHalfExtent),
            glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
            cubeMesh,
            solidPipe,
            makeSolidMaterial(glm::vec3(0.24f, 0.46f, 0.23f), 0.84f, 0.02f),
            true,
            glm::vec3(kMapHalfExtent, kFloorHalfHeight, kMapHalfExtent),
            true,
            navMesh);

        if (auto* gs = world.try_get_mut<StrategyGameState>()) {
            gs->floorEntity = floorEntity;
        }

        // Subtle dirt/meadow central valley path connecting SW Player Base to NE Enemy Base
        // Stops cleanly outside the two base plazas (radius 10.5 around +/-44) to avoid overlap.
        const auto roadMat = makeSolidMaterial(glm::vec3(0.46f, 0.39f, 0.29f), 0.88f, 0.02f);
        for (int i = -4; i <= 4; ++i) {
            const float f = static_cast<float>(i) * 7.5f;
            spawnStaticProp(
                world, "",
                glm::vec3(f, 0.015f, -f),
                glm::vec3(3.4f, 0.015f, 3.6f),
                glm::angleAxis(glm::radians(-45.0f), glm::vec3(0.0f, 1.0f, 0.0f)),
                cubeMesh, solidPipe, roadMat, false);
        }

        // ---------------------------------------------------------------------
        // 2. Player (SW) & Enemy (NE) Base Foundations / Territory Markers
        // ---------------------------------------------------------------------
        auto addBasePad = [&](const std::string& prefix, const glm::vec3& center, const glm::vec3& bannerColor) {
            // Stone plaza disc (top at y = 0.08, cleanly above ground at y = 0.00)
            spawnStaticProp(
                world, prefix + "Plaza",
                center + glm::vec3(0.0f, 0.04f, 0.0f),
                glm::vec3(10.5f, 0.04f, 10.5f),
                glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                cylMesh, solidPipe,
                makeSolidMaterial(glm::vec3(0.50f, 0.49f, 0.46f), 0.72f, 0.06f),
                false);

            // 4 corner banner pylons
            const float r = 10.2f;
            const glm::vec3 corners[4] = {{-r, 0, -r}, {r, 0, -r}, {-r, 0, r}, {r, 0, r}};
            for (int c = 0; c < 4; ++c) {
                const glm::vec3 p = center + corners[c];
                spawnStaticProp(
                    world, prefix + "Pylon" + std::to_string(c),
                    p + glm::vec3(0.0f, 1.2f, 0.0f),
                    glm::vec3(0.32f, 1.2f, 0.32f),
                    glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                    cylMesh, solidPipe,
                    makeSolidMaterial(glm::vec3(0.42f, 0.42f, 0.45f), 0.55f, 0.18f),
                    true, glm::vec3(0.35f, 1.2f, 0.35f), true, navMesh);
                spawnStaticProp(
                    world, "",
                    p + glm::vec3(0.0f, 2.7f, 0.0f),
                    glm::vec3(0.55f, 0.55f, 0.55f),
                    glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                    pyramidMesh, solidPipe,
                    makeSolidMaterial(bannerColor, 0.35f, 0.35f, bannerColor * 0.25f),
                    false);
            }

            // Subtle OIT territory ring (bottom at y = 0.11, cleanly above plaza top at y = 0.08)
            if (ghostPipe.is_alive()) {
                spawnStaticProp(
                    world, "",
                    center + glm::vec3(0.0f, 0.125f, 0.0f),
                    glm::vec3(11.6f, 0.015f, 11.6f),
                    glm::quat(1.0f, 0.0f, 0.0f, 0.0f),
                    cylMesh, ghostPipe,
                    makeGhostMaterial(bannerColor, 0.22f, 0.18f),
                    false);
            }
        };

        addBasePad("PlayerBase_", kPlayerBasePos, glm::vec3(0.22f, 0.56f, 0.96f));
        addBasePad("EnemyBase_",  kEnemyBasePos,  glm::vec3(0.90f, 0.22f, 0.22f));

        // ---------------------------------------------------------------------
        // 3. Tactical Central Valley Ridges / Chokepoint Obstacles (Static Colliders)
        // ---------------------------------------------------------------------
        struct RockSpec { glm::vec3 pos; glm::vec3 scale; float yawDeg; };
        const RockSpec centralRocks[] = {
            {{-16.0f, 2.2f, -12.0f}, {4.5f, 2.2f, 3.2f},  22.0f},
            {{-11.5f, 1.4f, -15.5f}, {3.2f, 1.4f, 2.6f}, -18.0f},
            {{ 16.0f, 2.2f,  12.0f}, {4.5f, 2.2f, 3.2f},  28.0f},
            {{ 11.5f, 1.4f,  15.5f}, {3.2f, 1.4f, 2.6f}, -12.0f},
            {{-26.0f, 1.8f,  10.0f}, {3.4f, 1.8f, 3.0f},  40.0f},
            {{ 26.0f, 1.8f, -10.0f}, {3.4f, 1.8f, 3.0f},  35.0f},
            {{  0.0f, 1.6f, -24.0f}, {5.0f, 1.6f, 2.8f},   8.0f},
            {{  0.0f, 1.6f,  24.0f}, {5.0f, 1.6f, 2.8f},  -8.0f}
        };
        const auto rockMat = makeSolidMaterial(glm::vec3(0.45f, 0.44f, 0.42f), 0.80f, 0.05f);
        uint32_t rockIdx = 0;
        for (const auto& r : centralRocks) {
            const glm::quat rot = glm::angleAxis(glm::radians(r.yawDeg), glm::vec3(0.0f, 1.0f, 0.0f));
            spawnStaticProp(
                world, "ValleyRock_" + std::to_string(rockIdx++),
                r.pos, r.scale, rot,
                pyramidMesh, solidPipe, rockMat,
                true, r.scale * glm::vec3(0.85f, 1.0f, 0.85f), true, navMesh);
        }

        // ---------------------------------------------------------------------
        // 4. Perimeter Mountain Ridge Framing the 160x160 Arena
        // ---------------------------------------------------------------------
        const auto cliffMat = makeSolidMaterial(glm::vec3(0.36f, 0.35f, 0.34f), 0.85f, 0.04f);
        const auto pineTrunkMat = makeSolidMaterial(glm::vec3(0.38f, 0.24f, 0.13f), 0.78f, 0.02f);
        const auto pineLeafMat  = makeSolidMaterial(glm::vec3(0.14f, 0.38f, 0.18f), 0.70f, 0.02f);

        for (int side = 0; side < 4; ++side) {
            for (int k = -7; k <= 7; ++k) {
                const float along = static_cast<float>(k) * 10.5f;
                const float h = 3.6f + static_cast<float>((std::abs(k * 7 + side * 3)) % 5) * 0.95f;
                const float w = 5.4f + static_cast<float>((std::abs(k + side)) % 3) * 0.8f;
                glm::vec3 pos(0.0f);
                if (side == 0) pos = {along, h, -kMapHalfExtent + 2.5f};
                if (side == 1) pos = {along, h,  kMapHalfExtent - 2.5f};
                if (side == 2) pos = {-kMapHalfExtent + 2.5f, h, along};
                if (side == 3) pos = { kMapHalfExtent - 2.5f, h, along};

                spawnStaticProp(
                    world, "",
                    pos, glm::vec3(w, h, w),
                    glm::angleAxis(glm::radians(static_cast<float>(k * 29 + side * 41)), glm::vec3(0.0f, 1.0f, 0.0f)),
                    pyramidMesh, solidPipe, cliffMat,
                    true, glm::vec3(w * 0.8f, h, w * 0.8f), true, navMesh);
            }
        }

        // Decorative pine clusters near map flanks (previews of Phase 4 timber groves)
        const glm::vec3 treeClusters[] = {
            {-58.0f, 0.0f,  16.0f}, {-61.0f, 0.0f,  21.0f}, {-55.0f, 0.0f,  24.0f},
            {-20.0f, 0.0f,  58.0f}, {-15.0f, 0.0f,  61.0f}, {-24.0f, 0.0f,  63.0f},
            { 58.0f, 0.0f, -16.0f}, { 61.0f, 0.0f, -21.0f}, { 55.0f, 0.0f, -24.0f},
            { 20.0f, 0.0f, -58.0f}, { 15.0f, 0.0f, -61.0f}, { 24.0f, 0.0f, -63.0f}
        };
        for (const auto& tp : treeClusters) {
            spawnStaticProp(world, "", tp + glm::vec3(0.0f, 0.9f, 0.0f), glm::vec3(0.28f, 0.9f, 0.28f),
                glm::quat(1.0f, 0.0f, 0.0f, 0.0f), cylMesh, solidPipe, pineTrunkMat, true, glm::vec3(0.35f, 0.9f, 0.35f));
            spawnStaticProp(world, "", tp + glm::vec3(0.0f, 2.2f, 0.0f), glm::vec3(1.15f, 1.2f, 1.15f),
                glm::quat(1.0f, 0.0f, 0.0f, 0.0f), coneMesh, solidPipe, pineLeafMat, false);
            spawnStaticProp(world, "", tp + glm::vec3(0.0f, 3.3f, 0.0f), glm::vec3(0.85f, 1.0f, 0.85f),
                glm::quat(1.0f, 0.0f, 0.0f, 0.0f), coneMesh, solidPipe, pineLeafMat, false);
        }

        // ---------------------------------------------------------------------
        // 5. Warm Directional Sunlight + Soft Atmospheric Fill Light
        // ---------------------------------------------------------------------
        Lu::Component::Transform sunTr{};
        sunTr.position = glm::vec3(45.0f, 80.0f, 40.0f);
        sunTr.rotation = glm::angleAxis(glm::radians(-52.0f), glm::normalize(glm::vec3(1.0f, 0.35f, 0.2f)));
        const auto sunRoot = world.entity("StrategySunTransform")
            .set<Lu::Component::Transform>(sunTr)
            .add<Lu::Component::TransformGpu>();
        world.entity("StrategySunLight")
            .set(flecs::Parent{sunRoot})
            .set<Lu::Component::Light>({
                .type      = Lu::LightType::Directional,
                .color     = glm::vec3(1.0f, 0.95f, 0.86f),
                .intensity = 2.35f,
                .radius    = 400.0f
            });

        Lu::Component::Transform fillTr{};
        fillTr.position = glm::vec3(-40.0f, 55.0f, -35.0f);
        const auto fillRoot = world.entity("StrategyFillTransform")
            .set<Lu::Component::Transform>(fillTr)
            .add<Lu::Component::TransformGpu>();
        world.entity("StrategyFillLight")
            .set(flecs::Parent{fillRoot})
            .set<Lu::Component::Light>({
                .type      = Lu::LightType::Point,
                .color     = glm::vec3(0.68f, 0.82f, 1.0f),
                .intensity = 120.0f,
                .radius    = 260.0f
            });
    }
};

} // namespace Strategy
