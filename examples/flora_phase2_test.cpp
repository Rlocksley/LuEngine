#include "Flora.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>

#define FL_CHECK(cond, msg)                                                                  \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";   \
            return 1;                                                                        \
        }                                                                                    \
    } while (0)

namespace {

    bool validateMesh(const std::string& label, const Lu::Flora::MeshData& m, bool allowEmpty = false) {
        if (m.vertices.empty() || m.indices.empty()) {
            if (allowEmpty) return true;
            std::cerr << "[FAIL] " << label << " is empty\n";
            return false;
        }
        if ((m.indices.size() % 3u) != 0u) {
            std::cerr << "[FAIL] " << label << " index count not divisible by 3\n";
            return false;
        }
        for (const auto& v : m.vertices) {
            if (!std::isfinite(v.position.x) || !std::isfinite(v.position.y) || !std::isfinite(v.position.z)) {
                std::cerr << "[FAIL] " << label << " has non-finite position\n";
                return false;
            }
            const float nLen = glm::length(v.normal);
            if (!std::isfinite(nLen) || std::abs(nLen - 1.0f) > 0.02f) {
                std::cerr << "[FAIL] " << label << " has invalid normal length " << nLen << "\n";
                return false;
            }
            if (!std::isfinite(v.texCoord.x) || !std::isfinite(v.texCoord.y)) {
                std::cerr << "[FAIL] " << label << " has non-finite UV\n";
                return false;
            }
        }
        size_t cwAligned = 0;
        const size_t triCount = m.indices.size() / 3u;
        for (size_t i = 0; i < m.indices.size(); i += 3) {
            const uint32_t i0 = m.indices[i], i1 = m.indices[i + 1], i2 = m.indices[i + 2];
            if (i0 >= m.vertices.size() || i1 >= m.vertices.size() || i2 >= m.vertices.size()) {
                std::cerr << "[FAIL] " << label << " has out-of-range index\n";
                return false;
            }
            const glm::vec3 cr = glm::cross(m.vertices[i1].position - m.vertices[i0].position,
                                            m.vertices[i2].position - m.vertices[i0].position);
            if (glm::dot(cr, cr) < 1e-14f) {
                std::cerr << "[FAIL] " << label << " has degenerate triangle\n";
                return false;
            }
            const glm::vec3 avgN = m.vertices[i0].normal + m.vertices[i1].normal + m.vertices[i2].normal;
            // LuEngine VK_FRONT_FACE_CLOCKWISE: dot(cross(p1-p0, p2-p0), outwardNormal) <= 0
            if (glm::dot(cr, avgN) <= 0.05f) {
                ++cwAligned;
            }
        }
        if (cwAligned * 10u < triCount * 8u) {
            std::cerr << "[FAIL] " << label << " failed CW winding check (" << cwAligned << "/" << triCount << ")\n";
            return false;
        }
        return true;
    }

    // Section I Phase 1 topological watertightness audit:
    // Welds UV-seam vertices by quantized 3D position and verifies 0 open boundary edges
    // (guarantees zero open holes at branch collars, twig tips, roots, or trunk bases).
    size_t countOpenBoundaryEdges(const Lu::Flora::MeshData& m) {
        using PosKey = std::tuple<int64_t, int64_t, int64_t>;
        std::map<PosKey, uint32_t> posToId;
        std::vector<uint32_t> remap(m.vertices.size(), 0u);
        uint32_t nextId = 0u;
        for (size_t i = 0; i < m.vertices.size(); ++i) {
            const auto& p = m.vertices[i].position;
            const PosKey key{
                static_cast<int64_t>(std::llround(p.x * 10000.0f)),
                static_cast<int64_t>(std::llround(p.y * 10000.0f)),
                static_cast<int64_t>(std::llround(p.z * 10000.0f))
            };
            auto it = posToId.find(key);
            if (it == posToId.end()) {
                posToId.emplace(key, nextId);
                remap[i] = nextId++;
            } else {
                remap[i] = it->second;
            }
        }

        std::unordered_map<uint64_t, uint32_t> edgeCounts;
        edgeCounts.reserve(m.indices.size());
        auto addEdge = [&](uint32_t a, uint32_t b) {
            if (a == b) return;
            const uint32_t lo = std::min(a, b);
            const uint32_t hi = std::max(a, b);
            const uint64_t ek = (static_cast<uint64_t>(lo) << 32) | static_cast<uint64_t>(hi);
            ++edgeCounts[ek];
        };

        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const uint32_t a = remap[m.indices[i]];
            const uint32_t b = remap[m.indices[i + 1]];
            const uint32_t c = remap[m.indices[i + 2]];
            addEdge(a, b);
            addEdge(b, c);
            addEdge(c, a);
        }

        size_t openEdges = 0;
        for (const auto& kv : edgeCounts) {
            if (kv.second < 2u) ++openEdges;
        }
        return openEdges;
    }

    // Strict directed half-edge manifold check:
    // Verifies EVERY directed edge (a -> b) has an exact opposite half-edge (b -> a).
    // Catches BOTH open holes AND single backface-flipped triangles!
    size_t countDirectedManifoldErrors(const Lu::Flora::MeshData& m) {
        using PosKey = std::tuple<int64_t, int64_t, int64_t>;
        std::map<PosKey, uint32_t> posToId;
        std::vector<uint32_t> remap(m.vertices.size(), 0u);
        uint32_t nextId = 0u;
        for (size_t i = 0; i < m.vertices.size(); ++i) {
            const auto& p = m.vertices[i].position;
            const PosKey key{
                static_cast<int64_t>(std::llround(p.x * 10000.0f)),
                static_cast<int64_t>(std::llround(p.y * 10000.0f)),
                static_cast<int64_t>(std::llround(p.z * 10000.0f))
            };
            auto it = posToId.find(key);
            if (it == posToId.end()) {
                posToId.emplace(key, nextId);
                remap[i] = nextId++;
            } else {
                remap[i] = it->second;
            }
        }

        std::unordered_map<uint64_t, int32_t> halfEdgeCount;
        halfEdgeCount.reserve(m.indices.size());
        auto addDirEdge = [&](uint32_t a, uint32_t b) {
            if (a == b) return;
            const uint64_t dk = (static_cast<uint64_t>(a) << 32) | static_cast<uint64_t>(b);
            ++halfEdgeCount[dk];
        };

        for (size_t i = 0; i + 2 < m.indices.size(); i += 3) {
            const uint32_t a = remap[m.indices[i]];
            const uint32_t b = remap[m.indices[i + 1]];
            const uint32_t c = remap[m.indices[i + 2]];
            addDirEdge(a, b);
            addDirEdge(b, c);
            addDirEdge(c, a);
        }

        size_t mismatch = 0;
        for (const auto& kv : halfEdgeCount) {
            const uint32_t a = static_cast<uint32_t>(kv.first >> 32);
            const uint32_t b = static_cast<uint32_t>(kv.first & 0xffffffffu);
            const uint64_t opp = (static_cast<uint64_t>(b) << 32) | static_cast<uint64_t>(a);
            const auto it = halfEdgeCount.find(opp);
            if (it == halfEdgeCount.end() || it->second != kv.second) {
                ++mismatch;
            }
        }
        return mismatch;
    }

    bool validateFloraBuild(const std::string& label, const Lu::Flora::FloraBuildResult& res,
                            bool expectWood, bool expectFoliage, bool expectBranches) {
        if (!validateMesh(label + "::Wood", res.woodMesh, !expectWood)) return false;
        if (!validateMesh(label + "::Foliage", res.foliageMesh, !expectFoliage)) return false;
        if (res.woodSkinHints.size() != res.woodMesh.vertices.size()) {
            std::cerr << "[FAIL] " << label << " woodSkinHints size mismatch\n";
            return false;
        }
        if (res.foliageSkinHints.size() != res.foliageMesh.vertices.size()) {
            std::cerr << "[FAIL] " << label << " foliageSkinHints size mismatch\n";
            return false;
        }
        if (expectBranches) {
            if (res.branches.empty()) {
                std::cerr << "[FAIL] " << label << " missing branch hierarchy\n";
                return false;
            }
            for (size_t i = 0; i < res.branches.size(); ++i) {
                if (res.branches[i].parentBranch >= static_cast<int32_t>(i)) {
                    std::cerr << "[FAIL] " << label << " branch parent ordering violated at " << i << "\n";
                    return false;
                }
                if (res.branches[i].spine.size() < 2) {
                    std::cerr << "[FAIL] " << label << " branch spine has < 2 nodes at " << i << "\n";
                    return false;
                }
            }
        }
        return true;
    }

} // namespace

int main() {
    using namespace Lu::Flora;
    std::cout << std::unitbuf;
    std::cout << "=== LuEngine Phase 2: Lu::Flora Verification ===\n";

    // 1. Verify all 10 AAA tree species (Section I Phases 1 & 2) across LOD0 -> LOD1 -> LOD2
    struct TreeCase { const char* name; TreeSpeciesDesc desc; uint32_t seed; bool expectFoliage; };
    const TreeCase treeCases[] = {
        {"PineTree",       Species::pineTreeDesc(),       1001u, true},
        {"OakTree",        Species::oakTreeDesc(),        2003u, true},
        {"BirchTree",      Species::birchTreeDesc(),      3007u, true},
        {"ElderWillow",    Species::elderWillowDesc(),    4009u, true},
        {"AlpineSpruce",   Species::alpineSpruceDesc(),   4101u, true},
        {"CoastalPine",    Species::coastalPineDesc(),    4201u, true},
        {"AncientRedwood", Species::ancientRedwoodDesc(), 4301u, true},
        {"MultiStemBirch", Species::multiStemBirchDesc(), 4401u, true},
        {"AutumnMaple",    Species::autumnMapleDesc(),    4501u, true},
        {"DeadSnag",       Species::deadSnagDesc(),       4601u, false}
    };

    for (const auto& tc : treeCases) {
        const FloraLodChain chain = buildTreeLodChain(tc.desc, tc.seed);
        for (int l = 0; l < 3; ++l) {
            FL_CHECK(validateFloraBuild(std::string(tc.name) + "_LOD" + std::to_string(l),
                                        chain.lods[l], /*expectWood=*/true, /*expectFoliage=*/tc.expectFoliage, /*expectBranches=*/true),
                     std::string("Tree validation failed for ") + tc.name);
            const size_t openEdges = countOpenBoundaryEdges(chain.lods[l].woodMesh);
            FL_CHECK(openEdges == 0u,
                     std::string("Wood mesh has ") + std::to_string(openEdges) + " open boundary hole edges for " + tc.name + "_LOD" + std::to_string(l));
        }
        const uint32_t t0 = chain.lods[0].totalTriangles();
        const uint32_t t1 = chain.lods[1].totalTriangles();
        const uint32_t t2 = chain.lods[2].totalTriangles();
        std::cout << "  [Tree] " << tc.name
                  << " branches(LOD0)=" << chain.lods[0].branches.size()
                  << " tris[LOD0=" << t0 << ", LOD1=" << t1 << ", LOD2=" << t2 << "]"
                  << " openWoodEdges=0"
                  << " radius=" << chain.lods[0].bounds.radius << "m\n";
        FL_CHECK(t0 > t1 && t1 > t2 && t2 > 20u,
                 std::string("Non-monotonic LOD triangle reduction for ") + tc.name);
    }

    // 1b. Verify slope-conforming exposed roots & 2x2 multi-atlas foliage UVs
    {
        TreeSpeciesDesc slopedOak = Species::oakTreeDesc();
        slopedOak.foliageAtlasTiles = glm::ivec2(2, 2);
        slopedOak.terrainHeightSampler = [](float x, float z) { return 0.45f * x - 0.15f * z; };
        const auto built = TreeGrammar::buildTree(slopedOak, 2049u, LodLevel::LOD0);
        FL_CHECK(validateFloraBuild("SlopedOak", built, true, true, true), "SlopedOak invalid");
        FL_CHECK(countOpenBoundaryEdges(built.woodMesh) == 0u, "SlopedOak wood mesh must be watertight");
        std::cout << "  [SlopedOak] tris=" << built.totalTriangles()
                  << " branches=" << built.branches.size() << " openWoodEdges=0\n";
    }

    // 2. Verify realistic understory plants
    {
        const auto fern = Species::buildFernRosette(5101u, LodLevel::LOD0);
        const auto bush = Species::buildWoodyBush(5203u, LodLevel::LOD0);
        const auto flw  = Species::buildWildflowerCluster(5309u, {0.98f, 0.80f, 0.18f}, {0.55f, 0.28f, 0.06f}, LodLevel::LOD0);
        const auto mush = Species::buildMushroomCluster(5413u, {0.76f, 0.16f, 0.11f}, LodLevel::LOD0);

        FL_CHECK(validateFloraBuild("FernRosette", fern, false, true, true), "FernRosette invalid");
        FL_CHECK(validateFloraBuild("WoodyBush",   bush, true,  true, true), "WoodyBush invalid");
        FL_CHECK(validateFloraBuild("Wildflower",  flw,  true,  false, true), "Wildflower invalid");
        FL_CHECK(validateFloraBuild("Mushroom",    mush, true,  false, true), "Mushroom invalid");
        std::cout << "  [Plants] Fern=" << fern.totalTriangles()
                  << " Bush=" << bush.totalTriangles()
                  << " Wildflower=" << flw.totalTriangles()
                  << " Mushroom=" << mush.totalTriangles() << " tris\n";
    }

    // 3. Verify sculpted natural rocks, logs & monoliths across LODs
    {
        const auto b0 = Rocks::buildCliffBoulder(6001u, {1.4f, 0.95f, 1.25f}, LodLevel::LOD0);
        const auto b1 = Rocks::buildCliffBoulder(6001u, {1.4f, 0.95f, 1.25f}, LodLevel::LOD1);
        const auto b2 = Rocks::buildCliffBoulder(6001u, {1.4f, 0.95f, 1.25f}, LodLevel::LOD2);
        const auto peb  = Rocks::buildPebbleCluster(6103u, LodLevel::LOD0);
        const auto log  = Rocks::buildFallenLog(6209u, 3.8f, 0.28f, LodLevel::LOD0);
        const auto rune = Rocks::buildRuneStandingStone(6311u, 4.2f, LodLevel::LOD0);

        FL_CHECK(validateMesh("BoulderLOD0", b0), "Boulder LOD0 invalid");
        FL_CHECK(validateMesh("BoulderLOD1", b1), "Boulder LOD1 invalid");
        FL_CHECK(validateMesh("BoulderLOD2", b2), "Boulder LOD2 invalid");
        FL_CHECK(b0.triangleCount() > b1.triangleCount() && b1.triangleCount() > b2.triangleCount(),
                 "Boulder LOD reduction must be monotonic");
        FL_CHECK(validateMesh("PebbleCluster", peb), "PebbleCluster invalid");
        FL_CHECK(validateMesh("FallenLog", log), "FallenLog invalid");
        FL_CHECK(validateMesh("RuneStandingStone", rune), "RuneStandingStone invalid");
        std::cout << "  [Rocks] Boulder[LOD0=" << b0.triangleCount()
                  << ", LOD1=" << b1.triangleCount()
                  << ", LOD2=" << b2.triangleCount()
                  << "] Pebbles=" << peb.triangleCount()
                  << " FallenLog=" << log.triangleCount()
                  << " RuneStone=" << rune.triangleCount() << " tris\n";
    }

    // 4. Verify Section II (Phase 3): all 8 Geological Stone Families + 4 Whole Procedural Cliff Formations
    {
        struct RockCase { const char* name; RockType type; };
        const RockCase rockCases[] = {
            {"GraniteBoulder",      RockType::GraniteBoulder},
            {"BasaltColumnCluster", RockType::BasaltColumnCluster},
            {"SedimentarySlab",     RockType::SedimentarySlab},
            {"AlpineSlateShard",    RockType::AlpineSlateShard},
            {"RiverCobble",         RockType::RiverCobble},
            {"TalusScree",          RockType::TalusScree},
            {"CrystalOutcrop",      RockType::CrystalOutcrop},
            {"StandingStoneRuin",   RockType::StandingStoneRuin}
        };
        for (size_t i = 0; i < std::size(rockCases); ++i) {
            RockDesc rd{};
            rd.type = rockCases[i].type;
            const auto r0 = Rocks::buildRock(rd, 7001u + static_cast<uint32_t>(i) * 19u, LodLevel::LOD0);
            const auto r2 = Rocks::buildRock(rd, 7001u + static_cast<uint32_t>(i) * 19u, LodLevel::LOD2);
            FL_CHECK(validateMesh(std::string("Rock_") + rockCases[i].name + "_LOD0", r0), "Rock LOD0 invalid");
            FL_CHECK(validateMesh(std::string("Rock_") + rockCases[i].name + "_LOD2", r2), "Rock LOD2 invalid");
            FL_CHECK(r0.triangleCount() > r2.triangleCount(),
                     std::string("Rock LOD0 must exceed LOD2 for ") + rockCases[i].name);
            std::cout << "  [Stone] " << rockCases[i].name
                      << " tris[LOD0=" << r0.triangleCount() << ", LOD2=" << r2.triangleCount() << "]\n";
        }

        CliffDesc cd{};
        const auto wall0  = Cliffs::buildCliffWall(cd, 8001u, LodLevel::LOD0);
        const auto wall2  = Cliffs::buildCliffWall(cd, 8001u, LodLevel::LOD2);
        const auto stack0 = Cliffs::buildSeaStack(cd, 8101u, LodLevel::LOD0);
        const auto arch0  = Cliffs::buildRockArch(cd, 8201u, LodLevel::LOD0);
        const auto mesa0  = Cliffs::buildMesaButte(cd, 8301u, LodLevel::LOD0);

        FL_CHECK(validateMesh("CliffWall_LOD0", wall0.mesh), "CliffWall LOD0 invalid");
        FL_CHECK(validateMesh("CliffWall_Collider", wall0.colliderMesh), "CliffWall collider invalid");
        FL_CHECK(wall0.mesh.triangleCount() > wall2.mesh.triangleCount(), "CliffWall LOD reduction failed");
        FL_CHECK(!wall0.talusAnchorPoints.empty(), "CliffWall missing talus anchors");
        FL_CHECK(countDirectedManifoldErrors(wall0.mesh) == 0u, "CliffWall LOD0 must be directed-manifold watertight (0 holes, 0 flipped tris)");
        FL_CHECK(validateMesh("SeaStack_LOD0", stack0.mesh), "SeaStack invalid");
        FL_CHECK(countDirectedManifoldErrors(stack0.mesh) == 0u, "SeaStack must be directed-manifold watertight");
        FL_CHECK(validateMesh("RockArch_LOD0", arch0.mesh), "RockArch invalid");
        FL_CHECK(countDirectedManifoldErrors(arch0.mesh) == 0u, "RockArch must be directed-manifold watertight");
        FL_CHECK(validateMesh("MesaButte_LOD0", mesa0.mesh), "MesaButte invalid");
        FL_CHECK(countDirectedManifoldErrors(mesa0.mesh) == 0u, "MesaButte must be directed-manifold watertight");

        std::cout << "  [Cliffs] Wall[LOD0=" << wall0.mesh.triangleCount()
                  << ", LOD2=" << wall2.mesh.triangleCount()
                  << ", collider=" << wall0.colliderMesh.triangleCount()
                  << "] SeaStack=" << stack0.mesh.triangleCount()
                  << " RockArch=" << arch0.mesh.triangleCount()
                  << " MesaButte=" << mesa0.mesh.triangleCount()
                  << " (all directed-manifold watertight, flippedOrOpenHalfEdges=0)\n";
    }

    // 4. Verify Section II (Phase 3): all 8 Geological Stone Families + 4 Whole Procedural Cliff Formations
    {
        struct RockCase { const char* name; RockType type; };
        const RockCase rockCases[] = {
            {"GraniteBoulder",      RockType::GraniteBoulder},
            {"BasaltColumnCluster", RockType::BasaltColumnCluster},
            {"SedimentarySlab",     RockType::SedimentarySlab},
            {"AlpineSlateShard",    RockType::AlpineSlateShard},
            {"RiverCobble",         RockType::RiverCobble},
            {"TalusScree",          RockType::TalusScree},
            {"CrystalOutcrop",      RockType::CrystalOutcrop},
            {"StandingStoneRuin",   RockType::StandingStoneRuin}
        };
        for (size_t i = 0; i < std::size(rockCases); ++i) {
            RockDesc rd{};
            rd.type = rockCases[i].type;
            const auto r0 = Rocks::buildRock(rd, 7001u + static_cast<uint32_t>(i) * 19u, LodLevel::LOD0);
            const auto r2 = Rocks::buildRock(rd, 7001u + static_cast<uint32_t>(i) * 19u, LodLevel::LOD2);
            FL_CHECK(validateMesh(std::string("Rock_") + rockCases[i].name + "_LOD0", r0), "Rock LOD0 invalid");
            FL_CHECK(validateMesh(std::string("Rock_") + rockCases[i].name + "_LOD2", r2), "Rock LOD2 invalid");
            FL_CHECK(r0.triangleCount() > r2.triangleCount(),
                     std::string("Rock LOD0 must exceed LOD2 for ") + rockCases[i].name);
            std::cout << "  [Stone] " << rockCases[i].name
                      << " tris[LOD0=" << r0.triangleCount() << ", LOD2=" << r2.triangleCount() << "]\n";
        }

        CliffDesc cd{};
        const auto wall0  = Cliffs::buildCliffWall(cd, 8001u, LodLevel::LOD0);
        const auto wall2  = Cliffs::buildCliffWall(cd, 8001u, LodLevel::LOD2);
        const auto stack0 = Cliffs::buildSeaStack(cd, 8101u, LodLevel::LOD0);
        const auto arch0  = Cliffs::buildRockArch(cd, 8201u, LodLevel::LOD0);
        const auto mesa0  = Cliffs::buildMesaButte(cd, 8301u, LodLevel::LOD0);

        FL_CHECK(validateMesh("CliffWall_LOD0", wall0.mesh), "CliffWall LOD0 invalid");
        FL_CHECK(validateMesh("CliffWall_Collider", wall0.colliderMesh), "CliffWall collider invalid");
        FL_CHECK(wall0.mesh.triangleCount() > wall2.mesh.triangleCount(), "CliffWall LOD reduction failed");
        FL_CHECK(!wall0.talusAnchorPoints.empty(), "CliffWall missing talus anchors");
        FL_CHECK(countOpenBoundaryEdges(wall0.mesh) == 0u, "CliffWall LOD0 must be watertight");
        FL_CHECK(validateMesh("SeaStack_LOD0", stack0.mesh), "SeaStack invalid");
        FL_CHECK(countOpenBoundaryEdges(stack0.mesh) == 0u, "SeaStack must be watertight");
        FL_CHECK(validateMesh("RockArch_LOD0", arch0.mesh), "RockArch invalid");
        FL_CHECK(countOpenBoundaryEdges(arch0.mesh) == 0u, "RockArch must be watertight");
        FL_CHECK(validateMesh("MesaButte_LOD0", mesa0.mesh), "MesaButte invalid");
        FL_CHECK(countOpenBoundaryEdges(mesa0.mesh) == 0u, "MesaButte must be watertight");

        std::cout << "  [Cliffs] Wall[LOD0=" << wall0.mesh.triangleCount()
                  << ", LOD2=" << wall2.mesh.triangleCount()
                  << ", collider=" << wall0.colliderMesh.triangleCount()
                  << "] SeaStack=" << stack0.mesh.triangleCount()
                  << " RockArch=" << arch0.mesh.triangleCount()
                  << " MesaButte=" << mesa0.mesh.triangleCount()
                  << " (all watertight, openEdges=0)\n";
    }

    std::cout << "[PASS] Phase 2 Lu::Flora verification succeeded!\n";
    return 0;
}
