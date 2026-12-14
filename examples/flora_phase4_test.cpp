#include "Flora.hpp"
#include "WindModule.hpp"

#include <cmath>
#include <iostream>
#include <string>

#define P4_CHECK(cond, msg)                                                                  \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";   \
            return 1;                                                                        \
        }                                                                                    \
    } while (0)

int main() {
    using namespace Lu::Flora;
    std::cout << std::unitbuf;
    std::cout << "=== LuEngine Phase 4: Procedural SkeletonMesh & Wind Verification ===\n";

    struct SkelCase { const char* name; FloraBuildResult build; };
    const SkelCase cases[] = {
        {"OakHero",    Species::buildOakTree(2003u, LodLevel::LOD0)},
        {"PineHero",   Species::buildPineTree(1001u, LodLevel::LOD0)},
        {"BirchHero",  Species::buildBirchTree(3007u, LodLevel::LOD0)},
        {"WillowHero", Species::buildElderWillow(4009u, LodLevel::LOD0)},
        {"BushHero",   Species::buildWoodyBush(5203u, LodLevel::LOD0)}
    };

    for (const auto& sc : cases) {
        const FloraSkeletonData skel = SkeletonBuilder::buildFloraSkeleton(sc.name, sc.build, 4, 40);
        const uint32_t nodeCount = skel.asset.nodeCount();
        P4_CHECK(nodeCount >= 4u && nodeCount <= Lu::Core::MAX_BONES_PER_SKELETON,
                 std::string("Bone count out of bounds for ") + sc.name);

        // 1. Validate strict parent-before-child ordering & finite inverseBind matrices
        for (uint32_t i = 0; i < nodeCount; ++i) {
            const auto& node = skel.asset.nodes[i];
            P4_CHECK(node.parent < static_cast<int32_t>(i), "Parent index must precede child index");
            P4_CHECK(node.isBone, "Procedural flora node should be a bone");
            for (int c = 0; c < 4; ++c) {
                for (int r = 0; r < 4; ++r) {
                    P4_CHECK(std::isfinite(node.inverseBind[c][r]), "Non-finite inverseBind entry");
                }
            }
        }

        // 2. Validate Vertex::Skeleton skinning weights & bone indices on wood + foliage
        auto verifySkinned = [&](const std::vector<Lu::Vertex::Skeleton>& verts) -> bool {
            for (const auto& v : verts) {
                const float sum = v.weights.x + v.weights.y + v.weights.z + v.weights.w;
                if (!std::isfinite(sum) || std::abs(sum - 1.0f) > 1e-3f) return false;
                for (int k = 0; k < 4; ++k) {
                    if (v.weights[k] < -1e-5f) return false;
                    if (v.bones[k] < 0 || static_cast<uint32_t>(v.bones[k]) >= nodeCount) return false;
                }
            }
            return true;
        };
        P4_CHECK(verifySkinned(skel.woodVertices),    std::string("Invalid wood skin weights for ") + sc.name);
        P4_CHECK(verifySkinned(skel.foliageVertices), std::string("Invalid foliage skin weights for ") + sc.name);

        // 3. Validate procedural AnimationClip synthesis & seamless loop continuity
        for (const auto& preset : SkeletonBuilder::defaultWindClipPresets()) {
            const auto clip = SkeletonBuilder::synthesizeWindClip(skel, 0u, preset);
            P4_CHECK(clip.frameCount >= 10u && clip.nodeCount == nodeCount, "Invalid clip dimensions");
            P4_CHECK(clip.frames.size() == static_cast<size_t>(clip.frameCount) * nodeCount, "Clip frame buffer mismatch");

            float maxMidMotion = 0.0f;
            float maxLoopDiff  = 0.0f;
            for (uint32_t n = 1; n < nodeCount; ++n) {
                const glm::quat qStart = clip.frames[n].rotation;
                const glm::quat qEnd   = clip.frames[static_cast<size_t>(clip.frameCount - 1u) * nodeCount + n].rotation;
                const glm::quat qMid   = clip.frames[static_cast<size_t>(clip.frameCount / 3u) * nodeCount + n].rotation;
                const float loopDot = std::abs(glm::dot(qStart, qEnd));
                maxLoopDiff = std::max(maxLoopDiff, 1.0f - loopDot);

                const float midDot = std::abs(glm::dot(skel.asset.nodes[n].rest.rotation, qMid));
                maxMidMotion = std::max(maxMidMotion, 1.0f - midDot);
            }
            if (!preset.dampedImpact) {
                P4_CHECK(maxLoopDiff < 1e-4f,
                         std::string("Looping clip ") + clip.name + " is not seamlessly periodic");
            }
            P4_CHECK(maxMidMotion > 1e-5f,
                     std::string("Clip ") + clip.name + " has zero bone motion");
        }

        std::cout << "  [SkelFlora] " << sc.name
                  << " bones=" << nodeCount
                  << " woodVerts=" << skel.woodVertices.size()
                  << " foliageVerts=" << skel.foliageVertices.size()
                  << " (4 clips verified)\n";
    }

    // 4. Verify WindState presets & gust field sampling
    {
        Lu::Component::WindState ws{};
        ws.applyPreset(Lu::Component::WindPreset::Calm);
        const float gCalm = Lu::Module::Wind::sampleWorldGust({12.0f, -8.0f}, ws);
        ws.applyPreset(Lu::Component::WindPreset::Stormy);
        const float gStorm = Lu::Module::Wind::sampleWorldGust({12.0f, -8.0f}, ws);
        P4_CHECK(gStorm > gCalm, "Stormy wind gust must exceed calm wind gust");
        std::cout << "  [WindField] calmGust=" << gCalm << " stormyGust=" << gStorm << "\n";
    }

    // 5. Verify Section IV (Phase 6): Pivot-baked wind, unit-length rotated normals, gusts & wind shadows
    {
        GlobalWindState gws{};
        gws.setPreset(WeatherWindPreset::ThunderstormGale, true);
        gws.shadowVolumes.push_back(WindShadowVolume{
            .center = {0.0f, 5.0f, 0.0f}, .halfExtents = {3.0f, 6.0f, 8.0f},
            .shadowLength = 18.0f, .minAttenuation = 0.15f
        });
        gws.gustFronts.push_back(TravelingGustFront{
            .originXZ = {-12.0f, 0.0f}, .directionXZ = {1.0f, 0.0f},
            .speed = 10.0f, .bandWidth = 6.0f, .peakBoost = 0.8f, .age = 1.2f, .lifetime = 10.0f
        });

        const auto windward  = WindField::sampleWind({-10.0f, 3.0f, 0.0f}, gws);
        const auto leeward   = WindField::sampleWind({  7.0f, 3.0f, 0.0f}, gws);
        P4_CHECK(leeward.shadowFactor < windward.shadowFactor * 0.5f, "Leeward cliff wind shadow failed");

        const auto oak = Species::buildOakTree(2003u, LodLevel::LOD0);
        const auto pivots = WindField::bakePivotMetadata(oak);
        P4_CHECK(pivots.branchPivots.size() == oak.branches.size(), "Pivot count mismatch");

        float maxNormalErr = 0.0f;
        for (size_t i = 0; i < oak.foliageMesh.vertices.size(); i += 7) {
            glm::vec3 p = oak.foliageMesh.vertices[i].position;
            glm::vec3 n = oak.foliageMesh.vertices[i].normal;
            WindField::evaluatePivotWindVertex(p, n, oak.foliageSkinHints[i], pivots, gws, 2.35f);
            P4_CHECK(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z), "Non-finite pivot wind pos");
            maxNormalErr = std::max(maxNormalErr, std::abs(glm::length(n) - 1.0f));
        }
        P4_CHECK(maxNormalErr < 1e-3f, "Rotated wind normal deviated from unit length");
        std::cout << "  [PivotWind] branches=" << pivots.branchPivots.size()
                  << " maxNormalLenErr=" << maxNormalErr
                  << " leewardShadow=" << leeward.shadowFactor << "\n";
    }

    // 6. Verify Section IV (Phase 7): PersistentBendMap, shockwaves, DirectionalSpringRig & TreeChopState
    {
        PersistentBendMap bmap(128u, 64.0f, 3.5f);
        bmap.stampInteractor({4.0f, -2.0f}, 2.0f, 1.0f, {1.0f, 0.0f});
        const float b0 = glm::length(bmap.sampleBend({4.4f, -2.0f}));
        bmap.recenter({6.0f, -1.0f}); // Recentering must preserve stamped trail!
        const float bAfterShift = glm::length(bmap.sampleBend({4.4f, -2.0f}));
        P4_CHECK(b0 > 0.15f && bAfterShift > 0.10f, "PersistentBendMap lost trail during recenter");

        for (int s = 0; s < 35; ++s) bmap.stepViscoelasticRecovery(0.1f);
        const float bRecovered = glm::length(bmap.sampleBend({4.4f, -2.0f}));
        P4_CHECK(bRecovered < bAfterShift * 0.45f, "PersistentBendMap viscoelastic recovery too slow");

        FloraImpulseEvent blast{};
        blast.trigger({0.0f, 0.0f, 0.0f}, 24.0f, 1.5f, 15.0f);
        blast.update(0.3f);
        bmap.stampImpulseWave(blast);
        P4_CHECK(glm::length(bmap.sampleBend({4.5f, 0.0f})) > 0.1f, "Shockwave failed to stamp bend map");

        const auto willow = Species::buildElderWillow(4009u, LodLevel::LOD0);
        const auto wSkel  = SkeletonBuilder::buildFloraSkeleton("TestWillow", willow, 4, 60);
        P4_CHECK(wSkel.boneStiffness.size() == wSkel.asset.nodeCount(), "Bone stiffness array mismatch");
        DirectionalSpringRig rig{};
        rig.initFromSkeleton(wSkel);
        rig.applyShockwave(wSkel, {4.5f, 0.0f, 0.0f}, blast);
        rig.step(wSkel, 0.02f, SeasonalFloraMod::autumn().stiffnessScale);
        std::vector<glm::quat> overlays;
        rig.evaluateOverlayRotations(overlays);
        P4_CHECK(overlays.size() == wSkel.asset.nodeCount(), "Spring overlay count mismatch");

        TreeChopState chop{};
        chop.triggerChop({0.0f, 0.0f, 1.0f}, 0.7f);
        for (int s = 0; s < 50; ++s) chop.stepFallRotation(0.033f);
        P4_CHECK(chop.fallAngleRad > 0.8f, "TreeChopState failed to fall");

        std::cout << "  [Interaction] bend0=" << b0 << " afterShift=" << bAfterShift
                  << " after3.5s=" << bRecovered << " chopAngle=" << chop.fallAngleRad << " rad\n";
    }

    std::cout << "[PASS] Phase 4 Procedural SkeletonMesh & Wind verification succeeded!\n";
    return 0;
}
