#pragma once

#include "Flora.hpp"
#include "flecs.h"

namespace Fantasy {
namespace Shapes {

    using MeshData = Lu::Flora::MeshData;

    // =========================================================================
    // Phase 5 AAA Shape Catalog backed by Lu::Flora (bent branching trees,
    // alpha-tested foliage cards, realistic understory plants & sculpted rocks).
    // =========================================================================
    struct ShapeCatalog {
        // Streamed open-world MultiMesh shapes (balanced LOD1 for dense 60+ FPS forests)
        flecs::entity pineTrunkA{}, pineTrunkB{};
        flecs::entity pineCanopyA{}, pineCanopyB{};
        flecs::entity oakTrunkA{}, oakTrunkB{};
        flecs::entity oakCanopyA{}, oakCanopyB{};
        flecs::entity birchTrunk{};
        flecs::entity birchCanopy{};
        flecs::entity fallenLog{};
        flecs::entity bushA{}, bushB{};
        flecs::entity fernRosette{};
        flecs::entity wildflowerGold{}, wildflowerLavender{}, wildflowerCrimson{};
        flecs::entity mushroomRed{}, mushroomAmber{};
        flecs::entity boulderA{}, boulderB{}, boulderC{};
        flecs::entity pebbleCluster{};
        flecs::entity standingStone{};

        // Hero LOD0 procedural builds kept for Phase 4 SkeletonMesh hero grove rigging
        Lu::Flora::FloraBuildResult heroOakBuild{};
        Lu::Flora::FloraBuildResult heroPineBuild{};
        Lu::Flora::FloraBuildResult heroBirchBuild{};
        Lu::Flora::FloraBuildResult heroWillowBuild{};
        Lu::Flora::FloraBuildResult heroBushBuild{};
    };

    inline ShapeCatalog registerAllFantasyShapes(flecs::world& world) {
        using namespace Lu::Flora;
        ShapeCatalog c{};

        // Hero LOD0 builds (used for SkeletonMesh hero grove around spawn clearing)
        c.heroPineBuild   = Species::buildPineTree(101u, LodLevel::LOD0);
        c.heroOakBuild    = Species::buildOakTree(202u, LodLevel::LOD0);
        c.heroBirchBuild  = Species::buildBirchTree(303u, LodLevel::LOD0);
        c.heroWillowBuild = Species::buildElderWillow(409u, LodLevel::LOD0);
        c.heroBushBuild   = Species::buildWoodyBush(505u, LodLevel::LOD0);

        // Streamed MultiMesh variants (LOD1 trees + LOD0/1 plants & rocks for crisp silhouettes at 60+ FPS)
        const auto pineA  = registerFloraBuild(world, "Mesh::Fantasy::PineA",  Species::buildPineTree(101u, LodLevel::LOD1));
        const auto pineB  = registerFloraBuild(world, "Mesh::Fantasy::PineB",  Species::buildPineTree(109u, LodLevel::LOD1));
        const auto oakA   = registerFloraBuild(world, "Mesh::Fantasy::OakA",   Species::buildOakTree(202u, LodLevel::LOD1));
        const auto oakB   = registerFloraBuild(world, "Mesh::Fantasy::OakB",   Species::buildOakTree(219u, LodLevel::LOD1));
        const auto birchA = registerFloraBuild(world, "Mesh::Fantasy::BirchA", Species::buildBirchTree(303u, LodLevel::LOD1));

        c.pineTrunkA  = pineA.woodMesh;
        c.pineCanopyA = pineA.foliageMesh;
        c.pineTrunkB  = pineB.woodMesh;
        c.pineCanopyB = pineB.foliageMesh;
        c.oakTrunkA   = oakA.woodMesh;
        c.oakCanopyA  = oakA.foliageMesh;
        c.oakTrunkB   = oakB.woodMesh;
        c.oakCanopyB  = oakB.foliageMesh;
        c.birchTrunk  = birchA.woodMesh;
        c.birchCanopy = birchA.foliageMesh;

        // Understory plants
        const auto bushA = registerFloraBuild(world, "Mesh::Fantasy::BushA", Species::buildWoodyBush(505u, LodLevel::LOD1));
        const auto bushB = registerFloraBuild(world, "Mesh::Fantasy::BushB", Species::buildWoodyBush(521u, LodLevel::LOD1));
        const auto fern  = registerFloraBuild(world, "Mesh::Fantasy::Fern",  Species::buildFernRosette(606u, LodLevel::LOD0));
        const auto flwG  = registerFloraBuild(world, "Mesh::Fantasy::FlwGold",     Species::buildWildflowerCluster(707u, {0.98f, 0.84f, 0.24f}, {0.55f, 0.28f, 0.06f}, LodLevel::LOD1));
        const auto flwL  = registerFloraBuild(world, "Mesh::Fantasy::FlwLavender", Species::buildWildflowerCluster(719u, {0.68f, 0.52f, 0.96f}, {0.35f, 0.20f, 0.52f}, LodLevel::LOD1));
        const auto flwC  = registerFloraBuild(world, "Mesh::Fantasy::FlwCrimson",  Species::buildWildflowerCluster(733u, {0.92f, 0.28f, 0.34f}, {0.42f, 0.14f, 0.12f}, LodLevel::LOD1));
        const auto mRed  = registerFloraBuild(world, "Mesh::Fantasy::MushRed",     Species::buildMushroomCluster(808u, {0.82f, 0.20f, 0.14f}, LodLevel::LOD1));
        const auto mAmb  = registerFloraBuild(world, "Mesh::Fantasy::MushAmber",   Species::buildMushroomCluster(823u, {0.84f, 0.58f, 0.22f}, LodLevel::LOD1));

        c.bushA              = bushA.foliageMesh;
        c.bushB              = bushB.foliageMesh;
        c.fernRosette        = fern.foliageMesh;
        c.wildflowerGold     = flwG.woodMesh;
        c.wildflowerLavender = flwL.woodMesh;
        c.wildflowerCrimson  = flwC.woodMesh;
        c.mushroomRed        = mRed.woodMesh;
        c.mushroomAmber      = mAmb.woodMesh;

        // Sculpted natural rocks, fallen log & runic standing stone
        c.fallenLog     = registerRockMesh(world, "Mesh::Fantasy::FallenLog",     Rocks::buildFallenLog(404u, 3.6f, 0.28f, LodLevel::LOD0));
        c.boulderA      = registerRockMesh(world, "Mesh::Fantasy::BoulderA",      Rocks::buildCliffBoulder(909u, {1.35f, 0.92f, 1.15f}, LodLevel::LOD1));
        c.boulderB      = registerRockMesh(world, "Mesh::Fantasy::BoulderB",      Rocks::buildCliffBoulder(937u, {1.75f, 1.20f, 1.45f}, LodLevel::LOD1));
        c.boulderC      = registerRockMesh(world, "Mesh::Fantasy::BoulderC",      Rocks::buildCliffBoulder(971u, {0.95f, 0.74f, 0.85f}, LodLevel::LOD1));
        c.pebbleCluster = registerRockMesh(world, "Mesh::Fantasy::PebbleCluster", Rocks::buildPebbleCluster(1010u, LodLevel::LOD0));
        c.standingStone = registerRockMesh(world, "Mesh::Fantasy::StandingStone", Rocks::buildRuneStandingStone(1111u, 4.0f, LodLevel::LOD0));

        return c;
    }

} // namespace Shapes
} // namespace Fantasy
