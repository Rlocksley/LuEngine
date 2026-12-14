#pragma once

#include "FloraTypes.hpp"
#include "AnimationLibrary.hpp"
#include "Constant.hpp"
#include "ResourceHelpers.hpp"
#include "WorldRenderBridge.hpp"
#include "component/AnimationStateMachine.hpp"
#include "component/Material.hpp"
#include "component/Skeleton.hpp"
#include "component/TransformGpu.hpp"
#include "flecs.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace Lu {
namespace Flora {

    struct FloraSkeletonData {
        Lu::Core::SkeletonAsset asset{};
        std::vector<Lu::Vertex::Skeleton> woodVertices{};
        std::vector<uint32_t> woodIndices{};
        std::vector<Lu::Vertex::Skeleton> foliageVertices{};
        std::vector<uint32_t> foliageIndices{};

        // Per-bone metadata for procedural coupled-oscillator animation synthesis
        std::vector<uint8_t> boneDepth{};
        std::vector<float> boneNormalizedT{};
        std::vector<float> bonePhase{};
        std::vector<glm::vec3> boneWorldBindPos{};
    };

    struct WindClipPreset {
        std::string suffix{"CalmSway"};
        float duration{6.0f};
        float frameRate{30.0f};
        float meanLeanRad{0.015f};
        float trunkAmpRad{0.025f};
        float boughAmpRad{0.065f};
        float twistAmpRad{0.030f};
        int primaryHarmonic{1};
        int secondaryHarmonic{2};
        bool dampedImpact{false};
    };

    namespace SkeletonBuilder {

        inline glm::vec3 sampleSpinePos(const BranchRecord& br, float t) {
            if (br.spine.empty()) return glm::vec3(0.0f);
            const float ft = std::clamp(t, 0.0f, 1.0f) * static_cast<float>(br.spine.size() - 1);
            const size_t i0 = std::min(static_cast<size_t>(std::floor(ft)), br.spine.size() - 1);
            const size_t i1 = std::min(i0 + 1, br.spine.size() - 1);
            return glm::mix(br.spine[i0].position, br.spine[i1].position, ft - static_cast<float>(i0));
        }

        // Converts any Lu::Flora::FloraBuildResult into a skinned LuEngine SkeletonAsset + Vertex::Skeleton meshes.
        inline FloraSkeletonData buildFloraSkeleton(const std::string& name,
                                                    const FloraBuildResult& build,
                                                    int trunkBoneCount = 4,
                                                    int maxTotalBones = 48) {
            FloraSkeletonData out{};
            out.asset.name = name;

            const int clampedMax = std::clamp(maxTotalBones, 4, static_cast<int>(Lu::Core::MAX_BONES_PER_SKELETON));
            const int nTrunk = std::clamp(trunkBoneCount, 2, std::min(8, clampedMax));

            auto addBone = [&](const std::string& bName, int32_t parentIdx,
                               const glm::vec3& worldPos, uint8_t depth, float normT, float phase) -> uint32_t {
                const uint32_t idx = static_cast<uint32_t>(out.asset.nodes.size());
                Lu::Core::SkeletonNode node{};
                node.name = bName;
                node.parent = parentIdx;
                node.isBone = true;
                const glm::vec3 parentPos = (parentIdx >= 0) ? out.boneWorldBindPos[static_cast<size_t>(parentIdx)] : glm::vec3(0.0f);
                node.rest.position = glm::vec4(worldPos - parentPos, 0.0f);
                node.rest.rotation = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                node.rest.scale    = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);
                node.inverseBind   = glm::translate(glm::mat4(1.0f), -worldPos);

                out.asset.nodeByName[bName] = idx;
                out.asset.nodes.push_back(std::move(node));
                out.boneDepth.push_back(depth);
                out.boneNormalizedT.push_back(normT);
                out.bonePhase.push_back(phase);
                out.boneWorldBindPos.push_back(worldPos);
                return idx;
            };

            // 1. Root & Trunk bone chain (indices 0 .. nTrunk-1)
            const bool hasTrunk = !build.branches.empty() && !build.branches[0].spine.empty();
            addBone("Root", -1, glm::vec3(0.0f), 0, 0.0f, 0.0f);
            for (int i = 1; i < nTrunk; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(nTrunk - 1);
                const glm::vec3 pos = hasTrunk ? sampleSpinePos(build.branches[0], t) : glm::vec3(0.0f, t * 2.0f, 0.0f);
                addBone("Trunk_" + std::to_string(i), i - 1, pos, 0, t, t * 0.4f);
            }

            // 2. Primary Bough bone chains (2 bones per primary bough: base collar + mid-limb)
            // Map each branchIndex -> {parentBone, boughBone0, boughBone1}
            struct BranchRigMap {
                int32_t anchorTrunkBone{0};
                int32_t bone0{-1};
                int32_t bone1{-1};
            };
            std::vector<BranchRigMap> branchRig(build.branches.size());

            for (size_t b = 1; b < build.branches.size(); ++b) {
                const auto& br = build.branches[b];
                if (br.depth == 1) {
                    const int trunkIdx = std::clamp(
                        static_cast<int>(std::round(br.parentAttachT * static_cast<float>(nTrunk - 1))),
                        1, nTrunk - 1);
                    branchRig[b].anchorTrunkBone = trunkIdx;

                    if (static_cast<int>(out.asset.nodes.size()) + 2 <= clampedMax) {
                        const glm::vec3 p0 = sampleSpinePos(br, 0.05f);
                        const glm::vec3 p1 = sampleSpinePos(br, 0.58f);
                        const float phase = static_cast<float>(b) * kGoldenAngleRad;
                        const uint32_t b0 = addBone("Bough_" + std::to_string(b) + "_0", trunkIdx, p0, 1, 0.25f, phase);
                        const uint32_t b1 = addBone("Bough_" + std::to_string(b) + "_1", static_cast<int32_t>(b0), p1, 2, 0.85f, phase + 0.65f);
                        branchRig[b].bone0 = static_cast<int32_t>(b0);
                        branchRig[b].bone1 = static_cast<int32_t>(b1);
                    }
                } else {
                    // Inherit owning Level-1 bough rig from parent chain
                    int32_t cur = br.parentBranch;
                    while (cur > 0 && build.branches[static_cast<size_t>(cur)].depth > 1) {
                        cur = build.branches[static_cast<size_t>(cur)].parentBranch;
                    }
                    if (cur > 0 && cur < static_cast<int32_t>(branchRig.size())) {
                        branchRig[b] = branchRig[static_cast<size_t>(cur)];
                    } else {
                        branchRig[b].anchorTrunkBone = nTrunk - 1;
                    }
                }
            }

            // 3. Convert MeshData + VertexSkinHints -> smoothly skinned Lu::Vertex::Skeleton
            auto skinSubMesh = [&](const MeshData& src,
                                   const std::vector<VertexSkinHint>& hints,
                                   std::vector<Lu::Vertex::Skeleton>& dstVerts,
                                   std::vector<uint32_t>& dstIndices) {
                dstIndices = src.indices;
                dstVerts.clear();
                dstVerts.reserve(src.vertices.size());

                for (size_t i = 0; i < src.vertices.size(); ++i) {
                    const auto& v = src.vertices[i];
                    const VertexSkinHint h = (i < hints.size()) ? hints[i] : VertexSkinHint{};

                    Lu::Vertex::Skeleton sv{};
                    sv.position  = v.position;
                    sv.normal    = v.normal;
                    sv.color     = v.color;
                    sv.texCoord  = v.texCoord;
                    sv.bones     = glm::ivec4(0, 0, 0, 0);
                    sv.weights   = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
                    sv.nodeIndex = -1;

                    if (h.branchIndex <= 0 || h.branchIndex >= static_cast<int32_t>(branchRig.size())) {
                        // Trunk / root vertex
                        if (h.arcT <= 0.04f) {
                            sv.bones = glm::ivec4(0, 0, 0, 0);
                            sv.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
                        } else {
                            const float ft = std::clamp(h.arcT, 0.0f, 1.0f) * static_cast<float>(nTrunk - 1);
                            const int b0 = std::clamp(static_cast<int>(std::floor(ft)), 0, nTrunk - 1);
                            const int b1 = std::min(b0 + 1, nTrunk - 1);
                            const float a = Math::smoothstep(0.0f, 1.0f, ft - static_cast<float>(b0));
                            sv.bones = glm::ivec4(b0, b1, 0, 0);
                            sv.weights = glm::vec4(1.0f - a, a, 0.0f, 0.0f);
                        }
                    } else {
                        const auto& rig = branchRig[static_cast<size_t>(h.branchIndex)];
                        if (rig.bone0 >= 0 && rig.bone1 >= 0) {
                            const uint8_t d = build.branches[static_cast<size_t>(h.branchIndex)].depth;
                            if (d == 1) {
                                if (h.arcT < 0.20f) {
                                    const float a = Math::smoothstep(0.0f, 0.20f, h.arcT);
                                    sv.bones = glm::ivec4(rig.anchorTrunkBone, rig.bone0, 0, 0);
                                    sv.weights = glm::vec4(1.0f - a, a, 0.0f, 0.0f);
                                } else {
                                    const float a = Math::smoothstep(0.20f, 0.85f, h.arcT);
                                    sv.bones = glm::ivec4(rig.bone0, rig.bone1, 0, 0);
                                    sv.weights = glm::vec4(1.0f - a, a, 0.0f, 0.0f);
                                }
                            } else {
                                // Secondary limbs, twigs & foliage cards follow outer bough bones smoothly
                                const float a = Math::smoothstep(0.0f, 0.75f, h.arcT);
                                sv.bones = glm::ivec4(rig.bone0, rig.bone1, 0, 0);
                                sv.weights = glm::vec4(0.25f * (1.0f - a), 0.75f + 0.25f * a, 0.0f, 0.0f);
                            }
                        } else {
                            sv.bones = glm::ivec4(rig.anchorTrunkBone, 0, 0, 0);
                            sv.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);
                        }
                    }

                    // Guarantee strict weight normalization
                    const float wSum = sv.weights.x + sv.weights.y + sv.weights.z + sv.weights.w;
                    if (wSum > 1e-6f) sv.weights /= wSum;
                    else sv.weights = glm::vec4(1.0f, 0.0f, 0.0f, 0.0f);

                    dstVerts.push_back(sv);
                }
            };

            skinSubMesh(build.woodMesh,    build.woodSkinHints,    out.woodVertices,    out.woodIndices);
            skinSubMesh(build.foliageMesh, build.foliageSkinHints, out.foliageVertices, out.foliageIndices);
            return out;
        }

        // Synthesizes a seamless looping (or damped-impact) procedural AnimationClip using
        // coupled harmonic cantilever oscillation along the tree bone hierarchy.
        inline Lu::Core::AnimationClip synthesizeWindClip(const FloraSkeletonData& skelData,
                                                          Lu::Core::SkeletonAssetId skeletonId,
                                                          const WindClipPreset& preset,
                                                          const glm::vec2& windDirXZ = glm::vec2(0.92f, 0.38f)) {
            Lu::Core::AnimationClip clip{};
            clip.name       = skelData.asset.name + "::" + preset.suffix;
            clip.skeleton   = skeletonId;
            clip.duration   = preset.duration;
            clip.frameRate  = preset.frameRate;
            clip.nodeCount  = skelData.asset.nodeCount();
            clip.frameCount = static_cast<uint32_t>(std::round(preset.duration * preset.frameRate)) + 1u;
            clip.frames.resize(static_cast<size_t>(clip.frameCount) * clip.nodeCount);

            const glm::vec2 wDir = (glm::length(windDirXZ) > 1e-4f) ? glm::normalize(windDirXZ) : glm::vec2(1.0f, 0.0f);
            // Axis perpendicular to wind in XZ plane (rotating around this bends along windDir)
            const glm::vec3 bendAxis = glm::normalize(glm::vec3(-wDir.y, 0.0f, wDir.x));
            const glm::vec3 crossAxis = glm::normalize(glm::vec3(wDir.x, 0.0f, wDir.y));

            for (uint32_t f = 0; f < clip.frameCount; ++f) {
                // Exact periodic u in [0, 1] so frame[0] == frame[frameCount - 1]
                const float u = (clip.frameCount > 1u)
                    ? (static_cast<float>(f) / static_cast<float>(clip.frameCount - 1u))
                    : 0.0f;
                const float theta1 = u * kTwoPi * static_cast<float>(preset.primaryHarmonic);
                const float theta2 = u * kTwoPi * static_cast<float>(preset.secondaryHarmonic);
                const float tSec   = u * preset.duration;

                for (uint32_t n = 0; n < clip.nodeCount; ++n) {
                    Lu::Core::NodePose pose = skelData.asset.nodes[n].rest;
                    if (n == 0u) {
                        // Root bone stays firmly anchored on terrain
                        clip.frames[static_cast<size_t>(f) * clip.nodeCount + n] = pose;
                        continue;
                    }

                    const uint8_t depth = skelData.boneDepth[n];
                    const float normT   = skelData.boneNormalizedT[n];
                    const float phase   = skelData.bonePhase[n];

                    float bendAngle = 0.0f;
                    float swayAngle = 0.0f;
                    float twistAngle = 0.0f;

                    if (preset.dampedImpact) {
                        // One-shot damped spring recoil when brushed by hero
                        const float env = std::exp(-3.4f * tSec) * (1.0f - Math::smoothstep(0.85f, 1.0f, u));
                        const float osc = std::sin(tSec * 12.5f - phase * 0.35f);
                        const float scale = (depth == 0) ? 0.45f : (depth == 1 ? 0.85f : 1.25f);
                        bendAngle = preset.boughAmpRad * scale * env * osc;
                        swayAngle = preset.twistAmpRad * scale * env * std::cos(tSec * 9.0f + phase);
                    } else {
                        // Coupled hierarchical harmonic wind sway with phase lag
                        const float lag = static_cast<float>(depth) * 0.55f + normT * 0.45f;
                        const float primary   = std::sin(theta1 - lag);
                        const float secondary = std::sin(theta2 - lag * 1.4f + phase) * 0.45f;
                        const float crossWave = std::cos(theta1 + phase * 1.3f) * 0.65f
                                              + std::sin(theta2 - phase * 0.7f) * 0.35f;

                        if (depth == 0) {
                            const float hScale = 0.35f + 0.65f * normT;
                            bendAngle = (preset.meanLeanRad + preset.trunkAmpRad * (primary + secondary * 0.5f)) * hScale;
                            swayAngle = preset.trunkAmpRad * 0.35f * crossWave * hScale;
                        } else {
                            const float bScale = (depth == 1) ? 0.75f : 1.15f;
                            bendAngle  = (preset.meanLeanRad * 0.5f + preset.boughAmpRad * (primary * 0.7f + secondary)) * bScale;
                            swayAngle  = preset.boughAmpRad * 0.55f * crossWave * bScale;
                            twistAngle = preset.twistAmpRad * std::sin(theta2 + phase * 1.7f) * bScale;
                        }
                    }

                    const glm::quat qBend  = glm::angleAxis(bendAngle,  bendAxis);
                    const glm::quat qSway  = glm::angleAxis(swayAngle,  crossAxis);
                    const glm::quat qTwist = glm::angleAxis(twistAngle, glm::vec3(0.0f, 1.0f, 0.0f));
                    pose.rotation = glm::normalize(qBend * qSway * qTwist * pose.rotation);

                    clip.frames[static_cast<size_t>(f) * clip.nodeCount + n] = pose;
                }
            }
            return clip;
        }

        inline std::vector<WindClipPreset> defaultWindClipPresets() {
            return {
                WindClipPreset{"CalmSway",     6.0f, 30.0f, 0.010f, 0.018f, 0.048f, 0.020f, 1, 2, false},
                WindClipPreset{"ModerateWind", 4.0f, 30.0f, 0.032f, 0.048f, 0.115f, 0.045f, 1, 3, false},
                WindClipPreset{"GaleSway",     3.0f, 30.0f, 0.075f, 0.095f, 0.210f, 0.080f, 2, 3, false},
                WindClipPreset{"BrushImpact",  1.2f, 30.0f, 0.000f, 0.060f, 0.190f, 0.060f, 1, 2, true}
            };
        }

        // Registers a procedural FloraSkeletonData + its 4 wind AnimationClips + WindLocomotion BlendSpace1D graph
        // and creates a reusable Flecs Prefab ("Skeleton::<name>").
        inline flecs::entity registerProceduralFloraSkeleton(flecs::world& world,
                                                             const FloraSkeletonData& skelData,
                                                             const Lu::Component::Material& woodMat,
                                                             const Lu::Component::Material& foliageMat,
                                                             flecs::entity woodSkelPipe,
                                                             flecs::entity foliageSkelPipe,
                                                             const std::string& graphName = "") {
            Lu::Assets::ScopedRootScope root(world);
            const std::string& name = skelData.asset.name;
            const std::string prefabName = "Skeleton::" + name;
            if (const auto existing = world.lookup(prefabName.c_str())) return existing;

            // 1. Register SkeletonAsset in AnimationLibrary & GPU SkeletonPackage
            auto& library = Lu::Core::GetAnimationLibrary(world);
            Lu::Core::SkeletonAsset assetCopy = skelData.asset;
            const Lu::Core::SkeletonAssetId skelId = library.addSkeleton(std::move(assetCopy)).id;
            const Lu::Core::SkeletonAsset& registered = library.skeleton(skelId);

            const flecs::entity assetEnt = world.entity(("SkeletonAsset::" + name).c_str());
            Lu::GetChannel(world).send(Lu::EcsRequest::RegisterSkeletonAsset{assetEnt.id(), registered});

            // 2. Synthesize & register all 4 procedural wind clips
            for (const auto& preset : defaultWindClipPresets()) {
                library.addClip(synthesizeWindClip(skelData, skelId, preset));
            }

            // 3. Build WindLocomotion BlendSpace1D AnimationGraph
            const std::string gName = graphName.empty() ? (name + "WindGraph") : graphName;
            Lu::AnimationGraphBuilder(gName, name)
                .clip("CalmSway",     "CalmSway")
                .clip("ModerateWind", "ModerateWind")
                .clip("GaleSway",     "GaleSway")
                .blend1D("WindLocomotion", "windIntensity", {
                    {"CalmSway",     0.0f},
                    {"ModerateWind", 0.5f},
                    {"GaleSway",     1.0f}
                })
                .clip("BrushImpact", "BrushImpact", /*looping=*/false)
                .start("WindLocomotion")
                .build();

            // 4. Create Prefab & register wood + foliage SkeletonGeometry submeshes
            const flecs::entity prefab = world.entity(prefabName.c_str())
                .add(flecs::Prefab)
                .add<Lu::Component::TransformGpu>()
                .set<Lu::Component::Skeleton>({assetEnt});

            if (!skelData.woodVertices.empty() && !skelData.woodIndices.empty() && woodSkelPipe.is_valid()) {
                const flecs::entity woodGeo = world.entity((prefabName + "::WoodGeo").c_str());
                Lu::GetChannel(world).send(Lu::EcsRequest::RegisterSkeletonGeometry{
                    woodGeo.id(), skelData.woodVertices, skelData.woodIndices
                });
                world.entity((prefabName + "::WoodMesh").c_str())
                    .child_of(prefab)
                    .set<Lu::Component::SkeletonMesh>({woodGeo, woodSkelPipe, UINT32_MAX})
                    .set<Lu::Component::Material>(woodMat);
            }

            if (!skelData.foliageVertices.empty() && !skelData.foliageIndices.empty() && foliageSkelPipe.is_valid()) {
                const flecs::entity leafGeo = world.entity((prefabName + "::FoliageGeo").c_str());
                Lu::GetChannel(world).send(Lu::EcsRequest::RegisterSkeletonGeometry{
                    leafGeo.id(), skelData.foliageVertices, skelData.foliageIndices
                });
                world.entity((prefabName + "::FoliageMesh").c_str())
                    .child_of(prefab)
                    .set<Lu::Component::SkeletonMesh>({leafGeo, foliageSkelPipe, UINT32_MAX})
                    .set<Lu::Component::Material>(foliageMat);
            }

            return prefab;
        }

    } // namespace SkeletonBuilder
} // namespace Flora
} // namespace Lu
