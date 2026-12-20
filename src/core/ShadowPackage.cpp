#include "ShadowPackage.hpp"

#include <algorithm>
#include <cmath>

namespace Lu {
    namespace Core {

        namespace {
            VkFormat resolveShadowDepthFormat(VkFormat preferred) {
                std::vector<VkFormat> candidates;
                candidates.push_back(preferred);
                if (preferred != VK_FORMAT_D16_UNORM) candidates.push_back(VK_FORMAT_D16_UNORM);
                if (preferred != VK_FORMAT_D32_SFLOAT) candidates.push_back(VK_FORMAT_D32_SFLOAT);
                return findSupportedFormat(
                    candidates,
                    VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT |
                    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                    VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT);
            }

            // Extracts 6 normalized inward-facing world-space frustum planes from a Vulkan [0, 1] VP matrix.
            // Note: For Reverse-Z (near = 1.0, far = 0.0), plane 4 (near) is (row3 - row2) and plane 5 (far) is row2.
            void extractReverseZFrustumPlanes(const glm::mat4& vp, glm::vec4 outPlanes[6], bool extendNearForDir) {
                const glm::vec4 row0(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
                const glm::vec4 row1(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
                const glm::vec4 row2(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
                const glm::vec4 row3(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);

                outPlanes[0] = row3 + row0; // Left:   x >= -w
                outPlanes[1] = row3 - row0; // Right:  x <=  w
                outPlanes[2] = row3 + row1; // Top:    y >= -w
                outPlanes[3] = row3 - row1; // Bottom: y <=  w
                outPlanes[4] = row3 - row2; // Near (Reverse-Z: z <= w)
                outPlanes[5] = row2;        // Far  (Reverse-Z: z >= 0)

                for (int i = 0; i < 6; ++i) {
                    const float len = glm::length(glm::vec3(outPlanes[i]));
                    if (len > 1e-6f) {
                        outPlanes[i] /= len;
                    }
                }
                if (extendNearForDir) {
                    // Push near culling plane far back so tall off-slice casters still cast shadows (depthClamp handles clipping).
                    outPlanes[4].w += 1000.0f;
                }
            }

            // Builds a Vulkan Reverse-Z orthographic view-projection matrix:
            //   x in [-halfExtent, +halfExtent] -> [-1, +1]
            //   y in [-halfExtent, +halfExtent] -> [+1, -1] (Vulkan top-down)
            //   z in [zNear, zFar]              -> [1.0, 0.0] (Reverse-Z)
            glm::mat4 makeReverseZOrthoVP(const glm::vec3& eye,
                                          const glm::vec3& right,
                                          const glm::vec3& up,
                                          const glm::vec3& forward,
                                          float halfExtent,
                                          float zNear,
                                          float zFar) {
                glm::mat4 view(1.0f);
                view[0][0] = right.x;   view[1][0] = right.y;   view[2][0] = right.z;   view[3][0] = -glm::dot(right, eye);
                view[0][1] = up.x;      view[1][1] = up.y;      view[2][1] = up.z;      view[3][1] = -glm::dot(up, eye);
                view[0][2] = forward.x; view[1][2] = forward.y; view[2][2] = forward.z; view[3][2] = -glm::dot(forward, eye);
                view[0][3] = 0.0f;      view[1][3] = 0.0f;      view[2][3] = 0.0f;      view[3][3] = 1.0f;

                const float invExt = 1.0f / std::max(halfExtent, 1e-4f);
                const float invZ = 1.0f / std::max(zFar - zNear, 1e-4f);

                glm::mat4 proj(0.0f);
                proj[0][0] = invExt;
                proj[1][1] = -invExt; // Vulkan NDC Y points down
                proj[2][2] = -invZ;
                proj[3][2] = zFar * invZ;
                proj[3][3] = 1.0f;

                return proj * view;
            }

            // Builds a Vulkan Reverse-Z perspective view-projection matrix for a Spot Light:
            //   x, y mapped with fovY, aspect = 1, Y flipped for Vulkan top-down
            //   z in [zNear, zFar] -> [1.0, 0.0] (Reverse-Z)
            glm::mat4 makeReverseZPerspectiveVP(const glm::vec3& eye,
                                                const glm::vec3& right,
                                                const glm::vec3& up,
                                                const glm::vec3& forward,
                                                float fovY,
                                                float zNear,
                                                float zFar) {
                glm::mat4 view(1.0f);
                view[0][0] = right.x;   view[1][0] = right.y;   view[2][0] = right.z;   view[3][0] = -glm::dot(right, eye);
                view[0][1] = up.x;      view[1][1] = up.y;      view[2][1] = up.z;      view[3][1] = -glm::dot(up, eye);
                view[0][2] = forward.x; view[1][2] = forward.y; view[2][2] = forward.z; view[3][2] = -glm::dot(forward, eye);
                view[0][3] = 0.0f;      view[1][3] = 0.0f;      view[2][3] = 0.0f;      view[3][3] = 1.0f;

                const float safeFov = std::clamp(fovY, 0.05f, 3.05f);
                const float f = 1.0f / std::tan(safeFov * 0.5f);
                const float safeNear = std::max(zNear, 0.05f);
                const float safeFar = std::max(zFar, safeNear + 0.1f);
                const float invRange = 1.0f / (safeFar - safeNear);

                glm::mat4 proj(0.0f);
                proj[0][0] = f;
                proj[1][1] = -f; // Vulkan NDC Y points down
                proj[2][2] = -safeNear * invRange;
                proj[2][3] = 1.0f;
                proj[3][2] = (safeFar * safeNear) * invRange;
                return proj * view;
            }

            bool sphereIntersectsFrustum(const glm::vec3& center, float radius, const glm::vec4 planes[6]) {
                for (int i = 0; i < 6; ++i) {
                    if (glm::dot(glm::vec3(planes[i]), center) + planes[i].w < -radius) {
                        return false;
                    }
                }
                return true;
            }

            // Tight bounding sphere of a spotlight cone (apex, unit forward, range R, half-angle theta).
            void computeSpotConeBounds(const glm::vec3& apex,
                                       const glm::vec3& forward,
                                       float range,
                                       float halfAngle,
                                       glm::vec3& outCenter,
                                       float& outRadius) {
                const float clampedAngle = std::clamp(halfAngle, 0.01f, 1.55f);
                if (clampedAngle > 0.78539816f) { // > 45 deg
                    outCenter = apex + forward * (range * std::cos(clampedAngle));
                    outRadius = range * std::sin(clampedAngle);
                } else {
                    const float cosA = std::cos(clampedAngle);
                    const float dist = range / (2.0f * cosA * cosA);
                    outCenter = apex + forward * dist;
                    outRadius = dist;
                }
            }

            // 6 canonical cubemap face bases matching CameraPackage's right-handed winding
            // (right = cross(forward, upRef), up = cross(right, forward)) and shadow_sample.glsl cubemapToUV().
            struct CubeFaceBasis {
                glm::vec3 forward;
                glm::vec3 right;
                glm::vec3 up;
            };
            constexpr CubeFaceBasis kCubeFaces[6] = {
                { { 1.0f,  0.0f,  0.0f}, { 0.0f,  0.0f,  1.0f}, { 0.0f,  1.0f,  0.0f} }, // 0: +X
                { {-1.0f,  0.0f,  0.0f}, { 0.0f,  0.0f, -1.0f}, { 0.0f,  1.0f,  0.0f} }, // 1: -X
                { { 0.0f,  1.0f,  0.0f}, { 1.0f,  0.0f,  0.0f}, { 0.0f,  0.0f,  1.0f} }, // 2: +Y
                { { 0.0f, -1.0f,  0.0f}, { 1.0f,  0.0f,  0.0f}, { 0.0f,  0.0f, -1.0f} }, // 3: -Y
                { { 0.0f,  0.0f,  1.0f}, {-1.0f,  0.0f,  0.0f}, { 0.0f,  1.0f,  0.0f} }, // 4: +Z
                { { 0.0f,  0.0f, -1.0f}, { 1.0f,  0.0f,  0.0f}, { 0.0f,  1.0f,  0.0f} }  // 5: -Z
            };

            // Conservative frustum test of a 90-degree cubemap face pyramid (5 vertices) against main camera planes.
            bool cubeFaceIntersectsFrustum(const glm::vec3& apex,
                                           const CubeFaceBasis& face,
                                           float range,
                                           const glm::vec4 camPlanes[6]) {
                const float padRange = range + 0.5f;
                const glm::vec3 farCenter = apex + face.forward * padRange;
                const glm::vec3 rx = face.right * padRange;
                const glm::vec3 uy = face.up * padRange;
                const glm::vec3 verts[5] = {
                    apex,
                    farCenter - rx - uy,
                    farCenter + rx - uy,
                    farCenter + rx + uy,
                    farCenter - rx + uy
                };
                for (int p = 0; p < 6; ++p) {
                    const glm::vec3 n = glm::vec3(camPlanes[p]);
                    const float d = camPlanes[p].w;
                    bool anyInside = false;
                    for (int v = 0; v < 5; ++v) {
                        if (glm::dot(n, verts[v]) + d >= 0.0f) {
                            anyInside = true;
                            break;
                        }
                    }
                    if (!anyInside) return false;
                }
                return true;
            }

            void computeCascadeSplits(uint32_t cascadeCount, float nearClip, float maxDist, float outSplits[SHADOW_MAX_DIR_CASCADES + 1]) {
                outSplits[0] = nearClip;
                const float safeNear = std::max(nearClip, 0.1f);
                const float safeFar = std::max(maxDist, safeNear + 1.0f);
                const float lambda = 0.72f;
                for (uint32_t i = 1u; i <= cascadeCount; ++i) {
                    const float p = static_cast<float>(i) / static_cast<float>(cascadeCount);
                    const float logSplit = safeNear * std::pow(safeFar / safeNear, p);
                    const float linSplit = safeNear + (safeFar - safeNear) * p;
                    outSplits[i] = lambda * logSplit + (1.0f - lambda) * linSplit;
                }
            }
        } // namespace

        ShadowPackage::ShadowPackage(const ShadowConfig& inConfig,
                                     const CameraPackage& inCamera,
                                     const LightPackage& inLights,
                                     const TransformPackage& inTransforms,
                                     const GeometryPackage<Vertex::Mesh>& inMeshGeometry,
                                     const LodPackage& inLod)
            : config(inConfig)
            , camera(inCamera)
            , lights(inLights)
            , transforms(inTransforms)
            , meshGeometry(inMeshGeometry)
            , lod(inLod)
            , configBuffer(1u, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
            , lightDataBuffer(SHADOW_MAX_LIGHTS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , matrixBuffer(SHADOW_MAX_MATRICES, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , viewBuffer(SHADOW_MAX_TOTAL_VIEWS, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , meshVisibleItems(
                config.enabled() ? SHADOW_MAX_TOTAL_MESH_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , meshIndirectDraws(
                config.enabled() ? SHADOW_MAX_TOTAL_MESH_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)
            , meshDrawCounts(
                SHADOW_MAX_BATCHES,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
            , meshAlphaVisibleItems(
                config.enabled() ? SHADOW_MAX_TOTAL_ALPHA_MESH_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , meshAlphaIndirectDraws(
                config.enabled() ? SHADOW_MAX_TOTAL_ALPHA_MESH_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)
            , meshAlphaDrawCounts(
                SHADOW_MAX_BATCHES,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
            , skelVisibleItems(
                config.enabled() ? SHADOW_MAX_TOTAL_SKELETON_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , skelIndirectDraws(
                config.enabled() ? SHADOW_MAX_TOTAL_SKELETON_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)
            , skelDrawCounts(
                SHADOW_MAX_BATCHES,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
            , mmVisibleItems(
                config.enabled() ? SHADOW_MAX_TOTAL_MULTIMESH_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)
            , mmIndirectDraws(
                config.enabled() ? SHADOW_MAX_TOTAL_MULTIMESH_DRAWS : 1u,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT)
            , mmDrawCounts(
                SHADOW_MAX_BATCHES * SHADOW_MAX_PIPE_SLOTS,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT)
            , mmPipeSlotMapBuffer(
                MAX_MULTI_MESH_PIPELINES,
                VK_BUFFER_USAGE_STORAGE_BUFFER_BIT) {
            mmPipeToSlot.fill(0u);
            mmSlotActive.fill(false);
            resolvedAtlasFormat = resolveShadowDepthFormat(config.atlasFormat);
            createSamplers();

            // Allocate at full preset atlas resolution when enabled so VkImageView stays permanently valid
            // across all 3D package descriptor sets; LoadingPreset (Disabled) allocates a 1x1 dummy (0 MB).
            if (config.enabled()) {
                allocateAtlas(config.maxAtlasDim, config.maxAtlasDim);
                createDebugOverlayPipeline();
            } else {
                allocateAtlas(1u, 1u);
            }

            cpuLightData.assign(SHADOW_MAX_LIGHTS, ShadowLightData{});
            cpuMatrices.assign(1u, glm::mat4(1.0f));
            cpuViews.clear();
            cpuBatches.clear();
        }

        ShadowPackage::~ShadowPackage() {
            if (shadowCompareSampler != VK_NULL_HANDLE) {
                vkDestroySampler(vkDevice, shadowCompareSampler, nullptr);
                shadowCompareSampler = VK_NULL_HANDLE;
            }
            if (shadowNearestSampler != VK_NULL_HANDLE) {
                vkDestroySampler(vkDevice, shadowNearestSampler, nullptr);
                shadowNearestSampler = VK_NULL_HANDLE;
            }
            shadowAtlas.destroy();
        }

        void ShadowPackage::createSamplers() {
            // Hardware 2x2 bilinear comparison sampler for Reverse-Z shadow PCF (GREATER_OR_EQUAL).
            VkSamplerCreateInfo cmpInfo{};
            cmpInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            cmpInfo.magFilter = VK_FILTER_LINEAR;
            cmpInfo.minFilter = VK_FILTER_LINEAR;
            cmpInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            cmpInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            cmpInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            cmpInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            cmpInfo.compareEnable = VK_TRUE;
            cmpInfo.compareOp = VK_COMPARE_OP_GREATER_OR_EQUAL;
            cmpInfo.maxAnisotropy = 1.0f;
            cmpInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

            LU_CHECK_VULKAN(
                vkCreateSampler(vkDevice, &cmpInfo, nullptr, &shadowCompareSampler),
                "ShadowPackage",
                "vkCreateSampler(compare)"
            )

            // Nearest non-comparison sampler for debug overlay visualization.
            VkSamplerCreateInfo nearInfo{};
            nearInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
            nearInfo.magFilter = VK_FILTER_NEAREST;
            nearInfo.minFilter = VK_FILTER_NEAREST;
            nearInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
            nearInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            nearInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            nearInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            nearInfo.compareEnable = VK_FALSE;
            nearInfo.maxAnisotropy = 1.0f;
            nearInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;

            LU_CHECK_VULKAN(
                vkCreateSampler(vkDevice, &nearInfo, nullptr, &shadowNearestSampler),
                "ShadowPackage",
                "vkCreateSampler(nearest)"
            )
        }

        void ShadowPackage::allocateAtlas(uint32_t width, uint32_t height) {
            const uint32_t w = std::max(1u, width);
            const uint32_t h = std::max(1u, height);
            shadowAtlas = Image(
                w, h,
                resolvedAtlasFormat,
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                VK_SAMPLE_COUNT_1_BIT,
                VK_IMAGE_ASPECT_DEPTH_BIT
            );
            atlasLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            stats.atlasWidth = w;
            stats.atlasHeight = h;
        }

        void ShadowPackage::createDebugOverlayPipeline() {
            debugDescrSet
                .addSampledImage(0, shadowNearestSampler, shadowAtlas.vkImageView,
                                 VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                                 VK_SHADER_STAGE_FRAGMENT_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(glm::vec2))
                .build();

            debugPipe.create(
                debugDescrSet.getVkPipelineLayout(),
                false,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/shadow_debug_overlay.vert.spv",
                    .fragmentShader = "shader/shadow_debug_overlay.frag.spv",
                    .cullMode = VK_CULL_MODE_NONE,
                    .depthTestEnable = false,
                    .depthWriteEnable = false,
                    .hasColorAttachments = true,
                    .depthAttachmentFormat = depthVkFormat,
                    .blendEnable = false
                }
            );
            debugPipelineReady = true;
        }

        void ShadowPackage::bindMeshBuffer(const SlotBuffer<Mesh>& meshBuffer, const TexturePackage& textures) {
            if (!config.enabled() || meshPipelinesReady) return;

            meshCullDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, meshGeometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, meshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, meshVisibleItems, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, meshIndirectDraws, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, meshDrawCounts, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(7, lod.getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(8, meshAlphaVisibleItems, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(9, meshAlphaIndirectDraws, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(10, meshAlphaDrawCounts, VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ShadowCullPush))
                .build();

            meshCullPipe.create(
                meshCullDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "shadow_cull_mesh",
                    .computeShader = "shader/shadow_cull_mesh.comp.spv"
                }
            );

            meshDrawDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, meshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, meshVisibleItems, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowDrawPush))
                .build();

            const bool isD16 = (resolvedAtlasFormat == VK_FORMAT_D16_UNORM);
            const float biasConst = isD16 ? -1.0f : -1.5f;
            const float biasSlope = isD16 ? -4.0f : -2.5f;

            meshDrawPipe.create(
                meshDrawDescrSet.getVkPipelineLayout(),
                true /*depthVertexMode*/,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/shadow_mesh.vert.spv",
                    .cullMode = VK_CULL_MODE_BACK_BIT,
                    .frontFace = VK_FRONT_FACE_CLOCKWISE,
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthTestEnable = true,
                    .depthWriteEnable = true,
                    .depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = resolvedAtlasFormat,
                    .dynamicViewportCount = true,
                    .depthClampEnable = true,
                    .depthBiasEnable = true,
                    .depthBiasConstantFactor = biasConst,
                    .depthBiasSlopeFactor = biasSlope
                }
            );

            // Alpha-tested two-sided cutout mesh shadow pipeline.
            meshAlphaDrawDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, meshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, meshAlphaVisibleItems, VK_SHADER_STAGE_VERTEX_BIT)
                .addTextureArray(4, textures.getTextureArray(), VK_SHADER_STAGE_FRAGMENT_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowDrawPush))
                .build();

            meshAlphaDrawPipe.create(
                meshAlphaDrawDescrSet.getVkPipelineLayout(),
                false /*full vertex attrs for UV/color*/,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/shadow_mesh_alphatest.vert.spv",
                    .fragmentShader = "shader/shadow_mesh_alphatest.frag.spv",
                    .cullMode = VK_CULL_MODE_NONE,
                    .frontFace = VK_FRONT_FACE_CLOCKWISE,
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthTestEnable = true,
                    .depthWriteEnable = true,
                    .depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = resolvedAtlasFormat,
                    .dynamicViewportCount = true,
                    .depthClampEnable = true,
                    .depthBiasEnable = true,
                    .depthBiasConstantFactor = biasConst,
                    .depthBiasSlopeFactor = biasSlope
                }
            );

            meshPipelinesReady = true;
        }

        void ShadowPackage::bindSkeletonBuffers(const SlotBuffer<SkeletonMesh>& skelMeshBuffer,
                                                const SlotBuffer<SkeletonInstance>& skelBuffer,
                                                const GeometryPackage<Vertex::Skeleton>& skelGeometry) {
            if (!config.enabled() || skelPipelinesReady) return;

            skelCullDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, skelGeometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, skelMeshBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, skelBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, skelVisibleItems, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, skelIndirectDraws, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, skelDrawCounts, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(8, lod.getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ShadowSkelCullPush))
                .build();

            skelCullPipe.create(
                skelCullDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "shadow_cull_skeleton",
                    .computeShader = "shader/shadow_cull_skeleton.comp.spv"
                }
            );

            skelDrawDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, skelMeshBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, skelBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, skelVisibleItems, VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowDrawPush))
                .build();

            const bool isD16 = (resolvedAtlasFormat == VK_FORMAT_D16_UNORM);
            skelDrawPipe.create(
                skelDrawDescrSet.getVkPipelineLayout(),
                true /*depthVertexMode*/,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/shadow_skeleton.vert.spv",
                    .cullMode = VK_CULL_MODE_BACK_BIT,
                    .frontFace = VK_FRONT_FACE_CLOCKWISE,
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthTestEnable = true,
                    .depthWriteEnable = true,
                    .depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = resolvedAtlasFormat,
                    .dynamicViewportCount = true,
                    .depthClampEnable = true,
                    .depthBiasEnable = true,
                    .depthBiasConstantFactor = isD16 ? -1.0f : -1.5f,
                    .depthBiasSlopeFactor = isD16 ? -4.0f : -2.5f
                }
            );
            skelPipelinesReady = true;
        }

        void ShadowPackage::bindMultiMeshBuffers(const IBufferResource& mmBuffer,
                                                 const IBufferResource& mmParamsBuffer) {
            if (!config.enabled() || mmPipelinesReady) return;

            mmCullDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(2, meshGeometry.getGeometryInfoBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(3, mmBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(4, mmPipeSlotMapBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(5, mmVisibleItems, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(6, mmIndirectDraws, VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(7, mmDrawCounts, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(8, lod.getConfigBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addStorageBuffer(9, mmParamsBuffer, VK_SHADER_STAGE_COMPUTE_BIT)
                .addUniformBuffer(10, camera.getCameraBuffer(), VK_SHADER_STAGE_COMPUTE_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ShadowMMCullPush))
                .build();

            mmCullPipe.create(
                mmCullDescrSet.getVkPipelineLayout(),
                ComputePipelineConfig{
                    .name = "shadow_cull_multimesh",
                    .computeShader = "shader/shadow_cull_multimesh.comp.spv"
                }
            );

            mmDrawDescrSet
                .addStorageBuffer(0, viewBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(1, transforms.getTransformBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(2, mmBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(3, mmParamsBuffer, VK_SHADER_STAGE_VERTEX_BIT)
                .addStorageBuffer(4, mmVisibleItems, VK_SHADER_STAGE_VERTEX_BIT)
                .addUniformBuffer(5, camera.getCameraBuffer(), VK_SHADER_STAGE_VERTEX_BIT)
                .addPushConstantRange(VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ShadowMMDrawPush))
                .build();

            const bool isD16 = (resolvedAtlasFormat == VK_FORMAT_D16_UNORM);
            mmDrawPipes[0].create(
                mmDrawDescrSet.getVkPipelineLayout(),
                false /*full vertex attrs for UV/foliage*/,
                InternalGraphicsPipelineConfig{
                    .vertexShader = "shader/shadow_multimesh.vert.spv",
                    .cullMode = VK_CULL_MODE_BACK_BIT,
                    .frontFace = VK_FRONT_FACE_CLOCKWISE,
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthTestEnable = true,
                    .depthWriteEnable = true,
                    .depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = resolvedAtlasFormat,
                    .dynamicViewportCount = true,
                    .depthClampEnable = true,
                    .depthBiasEnable = true,
                    .depthBiasConstantFactor = isD16 ? -1.0f : -1.5f,
                    .depthBiasSlopeFactor = isD16 ? -4.0f : -2.5f
                }
            );
            mmSlotActive[0] = true;
            activeMmSlotCount = 1u;
            mmPipelinesReady = true;
        }

        void ShadowPackage::registerMultiMeshShadowPipeline(uint32_t pipeId,
                                                            const std::string& shadowVertShader,
                                                            VkCullModeFlags cullMode) {
            if (!config.enabled() || !mmPipelinesReady || pipeId >= MAX_MULTI_MESH_PIPELINES) return;
            uint32_t slot = 0u;
            for (uint32_t s = 1u; s < SHADOW_MAX_PIPE_SLOTS; ++s) {
                if (!mmSlotActive[s]) {
                    slot = s;
                    break;
                }
            }
            if (slot == 0u) return;

            const std::string vertPath = shadowVertShader.empty()
                ? "shader/shadow_multimesh.vert.spv"
                : shadowVertShader;
            const bool isD16 = (resolvedAtlasFormat == VK_FORMAT_D16_UNORM);
            mmDrawPipes[slot].create(
                mmDrawDescrSet.getVkPipelineLayout(),
                false,
                InternalGraphicsPipelineConfig{
                    .vertexShader = vertPath,
                    .cullMode = cullMode,
                    .frontFace = VK_FRONT_FACE_CLOCKWISE,
                    .sampleCount = VK_SAMPLE_COUNT_1_BIT,
                    .depthTestEnable = true,
                    .depthWriteEnable = true,
                    .depthCompareOp = VK_COMPARE_OP_GREATER_OR_EQUAL,
                    .hasColorAttachments = false,
                    .depthAttachmentFormat = resolvedAtlasFormat,
                    .dynamicViewportCount = true,
                    .depthClampEnable = true,
                    .depthBiasEnable = true,
                    .depthBiasConstantFactor = isD16 ? -1.0f : -1.5f,
                    .depthBiasSlopeFactor = isD16 ? -4.0f : -2.5f
                }
            );
            mmSlotActive[slot] = true;
            mmPipeToSlot[pipeId] = slot;
            activeMmSlotCount = std::max(activeMmSlotCount, slot + 1u);
            mmPipeMapDirty = true;
        }

        void ShadowPackage::unregisterMultiMeshShadowPipeline(uint32_t pipeId) {
            if (pipeId >= MAX_MULTI_MESH_PIPELINES) return;
            const uint32_t slot = mmPipeToSlot[pipeId];
            if (slot > 0u && slot < SHADOW_MAX_PIPE_SLOTS) {
                mmPipeToSlot[pipeId] = 0u;
                mmPipeMapDirty = true;
            }
        }

        void ShadowPackage::updateDescriptorSetWrites(uint32_t frameIndex) {
            if (meshPipelinesReady) {
                meshAlphaDrawDescrSet.updateDescriptorSetWrites(frameIndex);
            }
        }

        void ShadowPackage::transitionAtlas(VkCommandBuffer cb,
                                            VkImageLayout newLayout,
                                            VkPipelineStageFlags srcStage,
                                            VkPipelineStageFlags dstStage,
                                            VkAccessFlags srcAccess,
                                            VkAccessFlags dstAccess) {
            if (atlasLayout == newLayout) return;

            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = atlasLayout;
            barrier.newLayout = newLayout;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = shadowAtlas.vkImage;
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            barrier.subresourceRange.baseMipLevel = 0;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.baseArrayLayer = 0;
            barrier.subresourceRange.layerCount = 1;
            barrier.srcAccessMask = srcAccess;
            barrier.dstAccessMask = dstAccess;

            vkCmdPipelineBarrier(
                cb,
                srcStage, dstStage,
                0,
                0, nullptr,
                0, nullptr,
                1, &barrier
            );
            atlasLayout = newLayout;
        }

        uint32_t ShadowPackage::registerOrUpdateLight(flecs::entity_t entity,
                                                      const Component::Light& light,
                                                      uint32_t transformId,
                                                      const Component::ShadowSettings& settings) {
            if (!config.enabled() || !light.castShadows) {
                unregisterLight(entity);
                return 0xFFFFFFFFu;
            }

            const auto it = entityToSlot.find(entity);
            if (it != entityToSlot.end()) {
                RegisteredLight& entry = registeredLights[it->second];
                entry.light = light;
                entry.settings = settings;
                entry.transformId = transformId;
                return entry.shadowIndex;
            }

            uint32_t slot = 0xFFFFFFFFu;
            if (!freeSlots.empty()) {
                slot = freeSlots.back();
                freeSlots.pop_back();
            } else if (registeredLights.size() < SHADOW_MAX_LIGHTS) {
                slot = static_cast<uint32_t>(registeredLights.size());
                registeredLights.emplace_back();
            } else {
                return 0xFFFFFFFFu;
            }

            RegisteredLight& entry = registeredLights[slot];
            entry.entity = entity;
            entry.light = light;
            entry.settings = settings;
            entry.transformId = transformId;
            entry.shadowIndex = slot;
            entityToSlot[entity] = slot;
            return slot;
        }

        void ShadowPackage::unregisterLight(flecs::entity_t entity) {
            const auto it = entityToSlot.find(entity);
            if (it == entityToSlot.end()) return;
            const uint32_t slot = it->second;
            registeredLights[slot] = RegisteredLight{};
            freeSlots.push_back(slot);
            entityToSlot.erase(it);
        }

        void ShadowPackage::onSwapchainRecreated() {
            // Recreate debug overlay pipeline when swapchain extent changes (static viewport/scissor).
            if (config.enabled() && debugPipelineReady) {
                debugPipe.create(
                    debugDescrSet.getVkPipelineLayout(),
                    false,
                    InternalGraphicsPipelineConfig{
                        .vertexShader = "shader/shadow_debug_overlay.vert.spv",
                        .fragmentShader = "shader/shadow_debug_overlay.frag.spv",
                        .cullMode = VK_CULL_MODE_NONE,
                        .depthTestEnable = false,
                        .depthWriteEnable = false,
                        .hasColorAttachments = true,
                        .depthAttachmentFormat = depthVkFormat,
                        .blendEnable = false
                    }
                );
            }
        }

        void ShadowPackage::appendViewToBatches(const ShadowView& view) {
            if (cpuViews.size() >= SHADOW_MAX_TOTAL_VIEWS) return;
            const uint32_t maxPerBatch = std::clamp(maxShadowViewports, 1u, SHADOW_MAX_VIEWS_PER_BATCH);
            if (cpuBatches.empty() || cpuBatches.back().viewCount >= maxPerBatch) {
                if (cpuBatches.size() >= SHADOW_MAX_BATCHES) return;
                cpuBatches.push_back(ShadowBatch{static_cast<uint32_t>(cpuViews.size()), 0u});
            }
            ShadowView v = view;
            if (!GetShadowLodEnabled()) {
                v.flags |= (1u << 2u); // SHADOW_VIEW_FLAG_DISABLE_LOD
            }
            cpuViews.push_back(v);
            cpuBatches.back().viewCount++;
        }

        void ShadowPackage::prepareFrame(uint32_t frameIndex) {
            ++frameCounter;
            const uint32_t debugOverride = GetShadowDebugMode();
            const uint32_t activeDebugMode = (debugOverride != 0xFFFFFFFFu) ? debugOverride : config.debugMode;
            const uint32_t tapOverride = GetShadowPcfTapOverride();
            const uint32_t activeTaps = (tapOverride > 0u) ? tapOverride : config.pcfTapCount;
            const bool cachingEnabled = GetShadowStaticCachingEnabled();
            const bool gpuOcclusionEnabled = GetShadowGpuOcclusionEnabled();
            const uint32_t viewBudgetOverride = GetShadowViewBudget();
            const uint32_t maxViewsThisFrame = (viewBudgetOverride > 0u)
                ? std::min(viewBudgetOverride, SHADOW_MAX_TOTAL_VIEWS)
                : ((config.maxShadowViewsPerFrame > 0u)
                    ? std::min(config.maxShadowViewsPerFrame, SHADOW_MAX_TOTAL_VIEWS)
                    : SHADOW_MAX_TOTAL_VIEWS);

            if (cachingEnabled != prevCachingEnabled) {
                for (auto& e : registeredLights) e.cachedValid = false;
                prevCachingEnabled = cachingEnabled;
            }

            cpuConfig.atlasWidth = static_cast<float>(std::max(1u, shadowAtlas.width));
            cpuConfig.atlasHeight = static_cast<float>(std::max(1u, shadowAtlas.height));
            cpuConfig.rcpAtlasWidth = 1.0f / cpuConfig.atlasWidth;
            cpuConfig.rcpAtlasHeight = 1.0f / cpuConfig.atlasHeight;
            cpuConfig.enabled = config.enabled() ? 1u : 0u;
            cpuConfig.tapCount = activeTaps;
            cpuConfig.debugMode = activeDebugMode;
            cpuConfig.activeLightCount = static_cast<uint32_t>(entityToSlot.size());

            std::fill(cpuLightData.begin(), cpuLightData.end(), ShadowLightData{});
            cpuMatrices.clear();
            cpuViews.clear();
            cpuBatches.clear();
            usedAtlasWidth = 0u;
            usedAtlasHeight = 0u;
            stats.occludedLightsSkipped = 0u;
            stats.cachedViewsSkipped = 0u;

            if (!config.enabled() || entityToSlot.empty()) {
                cpuMatrices.push_back(glm::mat4(1.0f));
                stats.activeShadowLights = 0u;
                stats.renderedViewsThisFrame = 0u;
                stats.atlasUtilizationPct = 0.0f;
                stats.iterativeScaleFactor = 1.0f;
                return;
            }

            const Camera& cam = camera.getLatestCamera();
            if (cam.farClip <= cam.nearClip || cam.screenSize.x <= 0.0f) {
                cpuMatrices.push_back(glm::mat4(1.0f));
                return;
            }

            // Phase 6.2: Zero-stall GPU shadow-light occlusion bitmask readback from light_cull.comp.
            std::array<uint32_t, 8> gpuVisMask{};
            const bool hasGpuVisMask = gpuOcclusionEnabled && lights.tryReadShadowVisibilityMask(frameIndex, gpuVisMask);
            const auto isGpuOccluded = [&](RegisteredLight& entry) -> bool {
                if (!hasGpuVisMask) {
                    entry.occludedStreak = 0u;
                    return false;
                }
                // Never cull moving/dynamic lights with 2-frame-lagged GPU readback:
                // when a moving light peeks past a wall or pillar, skipping its shadow causes
                // a 2-frame unshadowed flash on walls.
                if (!entry.settings.staticCacheEnabled) {
                    entry.occludedStreak = 0u;
                    return false;
                }
                if (entry.graceFrames > 0u) {
                    --entry.graceFrames;
                    entry.occludedStreak = 0u;
                    return false;
                }
                const uint32_t idx = entry.shadowIndex;
                if (idx >= SHADOW_MAX_LIGHTS) return false;
                const bool visibleInMask = ((gpuVisMask[idx >> 5u] >> (idx & 31u)) & 1u) != 0u;
                if (visibleInMask) {
                    entry.occludedStreak = 0u;
                    return false;
                }
                if (entry.occludedStreak < 4u) {
                    ++entry.occludedStreak;
                    return false;
                }
                return true;
            };

            const auto& movedDynamicPositions = transforms.getMovedDynamicPositions();
            const auto hasDynamicOverlap = [&](const glm::vec3& center, float radius) -> bool {
                const float rPad = radius + 3.0f;
                const float r2 = rPad * rPad;
                for (const glm::vec3& p : movedDynamicPositions) {
                    const glm::vec3 d = p - center;
                    if (glm::dot(d, d) <= r2) return true;
                }
                return false;
            };

            // Precompute the 8 world-space frustum corners of the main camera (near & far planes).
            const glm::mat4 invCamVP = glm::inverse(cam.viewProjection);
            const glm::vec2 ndcXY[4] = {
                {-1.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 1.0f}, {-1.0f, 1.0f}
            };
            glm::vec3 nearCorners[4];
            glm::vec3 farCorners[4];
            for (int i = 0; i < 4; ++i) {
                glm::vec4 n = invCamVP * glm::vec4(ndcXY[i], 0.0f, 1.0f);
                glm::vec4 f = invCamVP * glm::vec4(ndcXY[i], 1.0f, 1.0f);
                nearCorners[i] = glm::vec3(n) / n.w;
                farCorners[i] = glm::vec3(f) / f.w;
            }

            const uint32_t cascadeCount = std::clamp(config.dirCascadeCount, 1u, SHADOW_MAX_DIR_CASCADES);
            const glm::vec3 camPos = glm::vec3(cam.camPos);

            // Pre-filter local lights against the main camera frustum & GPU occlusion bitmask.
            struct SpotCandidate {
                uint32_t slot{0u};
                glm::vec3 pos{0.0f};
                glm::vec3 forward{0.0f, -1.0f, 0.0f};
                float distToCam{0.0f};
            };
            std::vector<SpotCandidate> visibleSpots;
            visibleSpots.reserve(entityToSlot.size());
            for (uint32_t slot = 0u; slot < static_cast<uint32_t>(registeredLights.size()); ++slot) {
                auto& entry = registeredLights[slot];
                if (entry.shadowIndex == 0xFFFFFFFFu || entry.entity == 0) continue;
                if (entry.light.type != LightType::Spot) continue;

                const Transform& lt = transforms.getTransformById(entry.transformId);
                const glm::vec3 lightPos = glm::vec3(lt.position);
                glm::vec3 forward = glm::vec3(lt.model * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
                const float fLen = glm::length(forward);
                forward = (fLen > 1e-5f) ? (forward / fLen) : glm::vec3(0.0f, -1.0f, 0.0f);

                const float range = std::max(entry.light.radius, 0.25f);
                const float maxShadowDist = std::max(entry.settings.maxShadowDistance, 1.0f);
                const float distToCam = glm::distance(camPos, lightPos);
                if (distToCam - range > maxShadowDist) continue;

                glm::vec3 coneCenter(0.0f);
                float coneRadius = 0.0f;
                computeSpotConeBounds(lightPos, forward, range, entry.light.outerCutoff, coneCenter, coneRadius);
                if (!sphereIntersectsFrustum(coneCenter, coneRadius, cam.frustumPlanes)) continue;

                if (isGpuOccluded(entry)) {
                    ++stats.occludedLightsSkipped;
                    continue;
                }

                visibleSpots.push_back(SpotCandidate{slot, lightPos, forward, distToCam});
            }

            struct PointCandidate {
                uint32_t slot{0u};
                glm::vec3 pos{0.0f};
                float range{1.0f};
                float distToCam{0.0f};
                uint32_t visibleFaceMask{0u};
                uint32_t visibleFaceCount{0u};
            };
            std::vector<PointCandidate> visiblePoints;
            visiblePoints.reserve(entityToSlot.size());

            for (uint32_t slot = 0u; slot < static_cast<uint32_t>(registeredLights.size()); ++slot) {
                auto& entry = registeredLights[slot];
                if (entry.shadowIndex == 0xFFFFFFFFu || entry.entity == 0) continue;
                if (entry.light.type != LightType::Point) continue;

                const Transform& lt = transforms.getTransformById(entry.transformId);
                const glm::vec3 lightPos = glm::vec3(lt.position);
                const float range = std::max(entry.light.radius, 0.4f);
                const float maxShadowDist = std::max(entry.settings.maxShadowDistance, 1.0f);
                const float distToCam = glm::distance(camPos, lightPos);
                if (distToCam - range > maxShadowDist) continue;
                if (!sphereIntersectsFrustum(lightPos, range, cam.frustumPlanes)) continue;

                if (isGpuOccluded(entry)) {
                    ++stats.occludedLightsSkipped;
                    continue;
                }

                uint32_t faceMask = 0u;
                uint32_t faceCount = 0u;
                for (uint32_t f = 0u; f < 6u; ++f) {
                    if (cubeFaceIntersectsFrustum(lightPos, kCubeFaces[f], range, cam.frustumPlanes)) {
                        faceMask |= (1u << f);
                        ++faceCount;
                    }
                }
                if (faceMask == 0u) continue;

                visiblePoints.push_back(PointCandidate{slot, lightPos, range, distToCam, faceMask, faceCount});
            }

            // Prioritize closest point lights first so view-budget/atlas scaling favors nearby hero lights.
            std::sort(visiblePoints.begin(), visiblePoints.end(),
                      [](const PointCandidate& a, const PointCandidate& b) {
                          return a.distToCam < b.distToCam;
                      });

            // Pack all active shadow-casting lights using WickedEngine's iterative halving fallback.
            // Phase 6.4: Pack ONLY visible point-light faces (visibleFaceCount * faceRes x faceRes)!
            float iterativeScale = 1.0f;
            bool packedOk = false;
            while (iterativeScale > 0.03f) {
                rectPacker.clear();
                for (const auto& entry : registeredLights) {
                    if (entry.shadowIndex == 0xFFFFFFFFu || entry.entity == 0) continue;
                    if (entry.light.type == LightType::Directional) {
                        int res = static_cast<int>(static_cast<float>(config.maxShadowRes2D) * iterativeScale);
                        res = (res / 16) * 16;
                        if (res >= 16) {
                            rectPacker.addRect(entry.shadowIndex, res * static_cast<int>(cascadeCount), res);
                        }
                    }
                }
                for (const auto& sc : visibleSpots) {
                    const auto& entry = registeredLights[sc.slot];
                    const float range = std::max(entry.light.radius, 0.25f);
                    const float distScale = std::min(1.0f, range / std::max(0.001f, sc.distToCam)) * iterativeScale;
                    int res = static_cast<int>(static_cast<float>(config.maxShadowRes2D) * distScale);
                    res = (res / 16) * 16;
                    if (res >= 16) {
                        rectPacker.addRect(entry.shadowIndex, res, res);
                    }
                }
                // Pack static-cached point lights first in stable shadowIndex order, then dynamic lights,
                // so orbiting dynamic lights never displace static cached atlas rects.
                auto quantizeCubeRes = [](int rawRes) -> int {
                    if (rawRes >= 256) return 256;
                    if (rawRes >= 128) return 128;
                    if (rawRes >= 64)  return 64;
                    if (rawRes >= 32)  return 32;
                    if (rawRes >= 16)  return 16;
                    return 0;
                };
                for (int pass = 0; pass < 2; ++pass) {
                    const bool wantStatic = (pass == 0);
                    for (const auto& pc : visiblePoints) {
                        const auto& entry = registeredLights[pc.slot];
                        if (entry.settings.staticCacheEnabled != wantStatic) continue;
                        const float distScale = std::min(1.0f, pc.range / std::max(0.001f, pc.distToCam)) * iterativeScale;
                        const int rawRes = static_cast<int>(static_cast<float>(config.maxShadowResCube) * distScale);
                        const int faceRes = quantizeCubeRes(rawRes);
                        if (faceRes >= 16) {
                            rectPacker.addRect(entry.shadowIndex, faceRes * static_cast<int>(pc.visibleFaceCount), faceRes);
                        }
                    }
                }
                if (rectPacker.pack(static_cast<int>(shadowAtlas.width))) {
                    packedOk = true;
                    break;
                }
                iterativeScale *= 0.5f;
            }

            if (!packedOk || rectPacker.rects.empty()) {
                cpuMatrices.push_back(glm::mat4(1.0f));
                return;
            }

            usedAtlasWidth = static_cast<uint32_t>(rectPacker.width);
            usedAtlasHeight = static_cast<uint32_t>(rectPacker.height);

            // Build a quick lookup from shadowIndex -> packed rect.
            std::unordered_map<uint32_t, ShadowRectPacker::Rect> packedMap;
            packedMap.reserve(rectPacker.rects.size());
            uint64_t usedTexels = 0;
            for (const auto& r : rectPacker.rects) {
                if (r.packed) {
                    packedMap[r.id] = r;
                    usedTexels += static_cast<uint64_t>(r.w) * static_cast<uint64_t>(r.h);
                }
            }

            // Build Directional CSM views & matrices.
            for (const auto& entry : registeredLights) {
                if (entry.shadowIndex == 0xFFFFFFFFu || entry.entity == 0) continue;
                const auto pit = packedMap.find(entry.shadowIndex);
                if (pit == packedMap.end()) continue;
                const ShadowRectPacker::Rect& rect = pit->second;

                if (entry.light.type == LightType::Directional) {
                    if (cpuMatrices.size() + cascadeCount > SHADOW_MAX_MATRICES) continue;

                    const Transform& lt = transforms.getTransformById(entry.transformId);
                    glm::vec3 lightDir = glm::vec3(lt.model * glm::vec4(0.0f, 0.0f, -1.0f, 0.0f));
                    const float dirLen = glm::length(lightDir);
                    lightDir = (dirLen > 1e-5f) ? (lightDir / dirLen) : glm::vec3(0.0f, -1.0f, 0.0f);

                    const glm::vec3 upRef = (std::abs(lightDir.y) > 0.98f)
                        ? glm::vec3(0.0f, 0.0f, 1.0f)
                        : glm::vec3(0.0f, 1.0f, 0.0f);
                    const glm::vec3 right = glm::normalize(glm::cross(lightDir, upRef));
                    const glm::vec3 up = glm::normalize(glm::cross(right, lightDir));

                    const float maxShadowDist = std::min(cam.farClip, std::max(entry.settings.maxShadowDistance, 10.0f));
                    float splits[SHADOW_MAX_DIR_CASCADES + 1];
                    computeCascadeSplits(cascadeCount, cam.nearClip, maxShadowDist, splits);

                    const int cascadeRes = rect.h;
                    const uint32_t matrixOffset = static_cast<uint32_t>(cpuMatrices.size());
                    const float camRange = std::max(cam.farClip - cam.nearClip, 1e-4f);

                    for (uint32_t c = 0u; c < cascadeCount; ++c) {
                        const float t0 = std::clamp((splits[c] - cam.nearClip) / camRange, 0.0f, 1.0f);
                        const float t1 = std::clamp((splits[c + 1u] - cam.nearClip) / camRange, 0.0f, 1.0f);

                        glm::vec3 sliceCorners[8];
                        glm::vec3 center(0.0f);
                        for (int i = 0; i < 4; ++i) {
                            sliceCorners[i] = glm::mix(nearCorners[i], farCorners[i], t0);
                            sliceCorners[i + 4] = glm::mix(nearCorners[i], farCorners[i], t1);
                            center += sliceCorners[i] + sliceCorners[i + 4];
                        }
                        center /= 8.0f;

                        float radius = 0.0f;
                        for (int i = 0; i < 8; ++i) {
                            radius = std::max(radius, glm::length(sliceCorners[i] - center));
                        }
                        // Quantize radius to 0.25m increments so camera rotation never changes texel size.
                        radius = std::ceil(radius * 4.0f) * 0.25f;
                        radius = std::max(radius, 1.0f);

                        // Texel-snap cascade center in light space to eliminate shadow swimming.
                        const float texelSize = (2.0f * radius) / static_cast<float>(cascadeRes);
                        float lx = glm::dot(center, right);
                        float ly = glm::dot(center, up);
                        const float lz = glm::dot(center, lightDir);
                        lx = std::floor(lx / texelSize) * texelSize;
                        ly = std::floor(ly / texelSize) * texelSize;
                        const glm::vec3 snappedCenter = right * lx + up * ly + lightDir * lz;

                        const float zHalfRange = radius * 4.0f;
                        const glm::vec3 eye = snappedCenter - lightDir * zHalfRange;
                        const glm::mat4 vp = makeReverseZOrthoVP(eye, right, up, lightDir, radius, 0.0f, zHalfRange * 2.0f);
                        cpuMatrices.push_back(vp);

                        ShadowView sv{};
                        sv.viewProj = vp;
                        extractReverseZFrustumPlanes(vp, sv.frustumPlanes, true);
                        sv.lightPosAndRange = glm::vec4(snappedCenter, 0.0f); // w=0 -> directional
                        sv.viewportRect = glm::vec4(
                            static_cast<float>(rect.x + static_cast<int>(c) * cascadeRes),
                            static_cast<float>(rect.y),
                            static_cast<float>(cascadeRes),
                            static_cast<float>(cascadeRes)
                        );
                        sv.lightType = 2u;
                        sv.cascadeOrFace = c;
                        sv.lodBiasBits = 0u;
                        sv.flags = 0u;
                        appendViewToBatches(sv);
                    }

                    ShadowLightData sd{};
                    sd.atlasMulAdd = glm::vec4(
                        static_cast<float>(cascadeRes) * cpuConfig.rcpAtlasWidth,
                        static_cast<float>(cascadeRes) * cpuConfig.rcpAtlasHeight,
                        static_cast<float>(rect.x) * cpuConfig.rcpAtlasWidth,
                        static_cast<float>(rect.y) * cpuConfig.rcpAtlasHeight
                    );
                    sd.biasParams = glm::vec4(
                        entry.settings.normalBias,
                        entry.settings.depthBias,
                        entry.settings.sourceRadius,
                        maxShadowDist
                    );
                    sd.cubeDepthRemap = glm::vec4(0.0f);
                    sd.matrixOffset = matrixOffset;
                    sd.lightType = 2u;
                    sd.cascadeCount = cascadeCount;
                    sd.flags = 1u; // SHADOW_FLAG_VALID
                    cpuLightData[entry.shadowIndex] = sd;
                }
            }

            // Build Spot Light perspective shadow views & matrices (with Phase 6.3 static caching).
            for (const auto& sc : visibleSpots) {
                auto& entry = registeredLights[sc.slot];
                const auto pit = packedMap.find(entry.shadowIndex);
                if (pit == packedMap.end()) continue;
                if (cpuMatrices.size() + 1u > SHADOW_MAX_MATRICES) break;

                const ShadowRectPacker::Rect& rect = pit->second;
                const glm::vec3 upRef = (std::abs(sc.forward.y) > 0.98f)
                    ? glm::vec3(0.0f, 0.0f, 1.0f)
                    : glm::vec3(0.0f, 1.0f, 0.0f);
                const glm::vec3 right = glm::normalize(glm::cross(sc.forward, upRef));
                const glm::vec3 up = glm::normalize(glm::cross(right, sc.forward));

                const float range = std::max(entry.light.radius, 0.25f);
                const float fovY = std::clamp(entry.light.outerCutoff * 2.0f, 0.05f, 3.05f);
                const glm::mat4 vp = makeReverseZPerspectiveVP(sc.pos, right, up, sc.forward, fovY, 0.35f, range);
                const uint32_t matrixOffset = static_cast<uint32_t>(cpuMatrices.size());
                cpuMatrices.push_back(vp);

                const bool rectUnchanged =
                    entry.cachedRectX == rect.x && entry.cachedRectY == rect.y &&
                    entry.cachedRectW == rect.w && entry.cachedRectH == rect.h;
                const bool paramsUnchanged =
                    glm::dot(entry.cachedPos - sc.pos, entry.cachedPos - sc.pos) < 1e-6f &&
                    glm::dot(entry.cachedDir, sc.forward) > 0.99995f &&
                    std::abs(entry.cachedRadius - range) < 1e-3f &&
                    std::abs(entry.cachedOuterCutoff - entry.light.outerCutoff) < 1e-3f;
                const bool canReuseCache =
                    cachingEnabled && atlasPreviouslyCleared &&
                    entry.settings.staticCacheEnabled && entry.cachedValid &&
                    rectUnchanged && paramsUnchanged && !hasDynamicOverlap(sc.pos, range);

                if (canReuseCache) {
                    stats.cachedViewsSkipped += 1u;
                } else {
                    if (cpuViews.size() >= maxViewsThisFrame) {
                        if (!entry.cachedValid || !rectUnchanged) continue;
                        stats.cachedViewsSkipped += 1u;
                    } else {
                        ShadowView sv{};
                        sv.viewProj = vp;
                        extractReverseZFrustumPlanes(vp, sv.frustumPlanes, false);
                        sv.lightPosAndRange = glm::vec4(sc.pos, range);
                        sv.viewportRect = glm::vec4(
                            static_cast<float>(rect.x),
                            static_cast<float>(rect.y),
                            static_cast<float>(rect.w),
                            static_cast<float>(rect.h)
                        );
                        sv.lightType = 1u;
                        sv.cascadeOrFace = 0u;
                        sv.lodBiasBits = 0u;
                        sv.flags = 0u;
                        appendViewToBatches(sv);

                        entry.cachedValid = true;
                        entry.cachedPos = sc.pos;
                        entry.cachedDir = sc.forward;
                        entry.cachedRadius = range;
                        entry.cachedOuterCutoff = entry.light.outerCutoff;
                        entry.cachedRectX = rect.x;
                        entry.cachedRectY = rect.y;
                        entry.cachedRectW = rect.w;
                        entry.cachedRectH = rect.h;
                    }
                }

                ShadowLightData sd{};
                sd.atlasMulAdd = glm::vec4(
                    static_cast<float>(rect.w) * cpuConfig.rcpAtlasWidth,
                    static_cast<float>(rect.h) * cpuConfig.rcpAtlasHeight,
                    static_cast<float>(rect.x) * cpuConfig.rcpAtlasWidth,
                    static_cast<float>(rect.y) * cpuConfig.rcpAtlasHeight
                );
                sd.biasParams = glm::vec4(
                    entry.settings.normalBias,
                    entry.settings.depthBias,
                    entry.settings.sourceRadius,
                    std::max(entry.settings.maxShadowDistance, 1.0f)
                );
                sd.cubeDepthRemap = glm::vec4(0.0f);
                sd.matrixOffset = matrixOffset;
                sd.lightType = 1u;
                sd.cascadeCount = 1u;
                sd.flags = 1u | (canReuseCache ? 2u : 0u);
                cpuLightData[entry.shadowIndex] = sd;
            }

            // Build Point Light visible-face-only shadow views (Phase 6.3 static caching + Phase 6.4 compact face packing).
            constexpr float kCubeFov = 1.57079632679f; // 90 degrees
            constexpr float kCubeNear = 0.2f;
            for (const auto& pc : visiblePoints) {
                auto& entry = registeredLights[pc.slot];
                const auto pit = packedMap.find(entry.shadowIndex);
                if (pit == packedMap.end()) continue;

                const ShadowRectPacker::Rect& rect = pit->second;
                const int faceRes = rect.h;
                const float zFar = std::max(pc.range, kCubeNear + 0.2f);
                const float invRange = 1.0f / (zFar - kCubeNear);
                const float remapA = (zFar * kCubeNear) * invRange;
                const float remapB = -kCubeNear * invRange;

                // Build compact 18-bit faceRemap (3 bits per face: 0..5 = packed slot, 7 = culled).
                uint32_t faceRemap = 0u;
                uint32_t packedSlotCursor = 0u;
                for (uint32_t f = 0u; f < 6u; ++f) {
                    if (((pc.visibleFaceMask >> f) & 1u) != 0u) {
                        faceRemap |= ((packedSlotCursor & 7u) << (f * 3u));
                        ++packedSlotCursor;
                    } else {
                        faceRemap |= (7u << (f * 3u));
                    }
                }

                const bool rectUnchanged =
                    entry.cachedRectX == rect.x && entry.cachedRectY == rect.y &&
                    entry.cachedRectW == rect.w && entry.cachedRectH == rect.h;
                const bool paramsUnchanged =
                    glm::dot(entry.cachedPos - pc.pos, entry.cachedPos - pc.pos) < 1e-6f &&
                    std::abs(entry.cachedRadius - zFar) < 1e-3f &&
                    entry.cachedFaceMask == pc.visibleFaceMask &&
                    entry.cachedFaceRemap == faceRemap;
                const bool canReuseCache =
                    cachingEnabled && atlasPreviouslyCleared &&
                    entry.settings.staticCacheEnabled && entry.cachedValid &&
                    rectUnchanged && paramsUnchanged && !hasDynamicOverlap(pc.pos, zFar);

                uint32_t validFaceMask = 0u;
                if (canReuseCache) {
                    validFaceMask = pc.visibleFaceMask;
                    stats.cachedViewsSkipped += pc.visibleFaceCount;
                } else {
                    if (cpuViews.size() + pc.visibleFaceCount > maxViewsThisFrame) {
                        // Budget exceeded: reuse stale cache if rect still matches, otherwise defer to next frame.
                        if (entry.cachedValid && rectUnchanged && entry.cachedFaceRemap == faceRemap) {
                            validFaceMask = entry.cachedFaceMask;
                            stats.cachedViewsSkipped += pc.visibleFaceCount;
                        } else {
                            continue;
                        }
                    } else {
                        uint32_t slotIdx = 0u;
                        for (uint32_t f = 0u; f < 6u; ++f) {
                            if (((pc.visibleFaceMask >> f) & 1u) == 0u) continue;
                            if (cpuViews.size() >= SHADOW_MAX_TOTAL_VIEWS) break;

                            const CubeFaceBasis& basis = kCubeFaces[f];
                            const glm::mat4 vp = makeReverseZPerspectiveVP(
                                pc.pos, basis.right, basis.up, basis.forward, kCubeFov, kCubeNear, zFar);

                            ShadowView sv{};
                            sv.viewProj = vp;
                            extractReverseZFrustumPlanes(vp, sv.frustumPlanes, false);
                            sv.lightPosAndRange = glm::vec4(pc.pos, zFar);
                            sv.viewportRect = glm::vec4(
                                static_cast<float>(rect.x + static_cast<int>(slotIdx) * faceRes),
                                static_cast<float>(rect.y),
                                static_cast<float>(faceRes),
                                static_cast<float>(faceRes)
                            );
                            sv.lightType = 0u;
                            sv.cascadeOrFace = f;
                            sv.lodBiasBits = 0u;
                            sv.flags = 0u;
                            appendViewToBatches(sv);
                            validFaceMask |= (1u << f);
                            ++slotIdx;
                        }

                        if (validFaceMask == pc.visibleFaceMask) {
                            entry.cachedValid = true;
                            entry.cachedPos = pc.pos;
                            entry.cachedRadius = zFar;
                            entry.cachedRectX = rect.x;
                            entry.cachedRectY = rect.y;
                            entry.cachedRectW = rect.w;
                            entry.cachedRectH = rect.h;
                            entry.cachedFaceMask = validFaceMask;
                            entry.cachedFaceRemap = faceRemap;
                        }
                    }
                }

                if (validFaceMask == 0u) continue;

                ShadowLightData sd{};
                sd.atlasMulAdd = glm::vec4(
                    static_cast<float>(faceRes) * cpuConfig.rcpAtlasWidth,
                    static_cast<float>(faceRes) * cpuConfig.rcpAtlasHeight,
                    static_cast<float>(rect.x) * cpuConfig.rcpAtlasWidth,
                    static_cast<float>(rect.y) * cpuConfig.rcpAtlasHeight
                );
                sd.biasParams = glm::vec4(
                    entry.settings.normalBias,
                    entry.settings.depthBias,
                    entry.settings.sourceRadius,
                    std::max(entry.settings.maxShadowDistance, 1.0f)
                );
                sd.cubeDepthRemap = glm::vec4(remapA, remapB, 0.0f, 0.0f);
                sd.matrixOffset = faceRemap; // 18-bit packed visible-face slot remap (zero extra SSBO!)
                sd.lightType = 0u;
                sd.cascadeCount = 6u;
                sd.flags = 1u | (canReuseCache ? 2u : 0u) | ((validFaceMask & 0x3Fu) << 8u);
                cpuLightData[entry.shadowIndex] = sd;
            }

            // Invalidate cachedValid for any light not actively occupying its atlas rect this frame
            // so a light returning to a previously overwritten rect can never sample another light's depth.
            for (auto& entry : registeredLights) {
                if (entry.entity == 0 || entry.shadowIndex == 0xFFFFFFFFu) continue;
                const bool activeThisFrame = (cpuLightData[entry.shadowIndex].flags & 1u) != 0u;
                if (!cachingEnabled || !activeThisFrame) {
                    entry.cachedValid = false;
                }
            }

            if (cpuMatrices.empty()) {
                cpuMatrices.push_back(glm::mat4(1.0f));
            }

            stats.activeShadowLights = static_cast<uint32_t>(packedMap.size());
            stats.renderedViewsThisFrame = static_cast<uint32_t>(cpuViews.size());
            stats.iterativeScaleFactor = iterativeScale;
            const double totalTexels = static_cast<double>(shadowAtlas.width) * static_cast<double>(shadowAtlas.height);
            stats.atlasUtilizationPct = (totalTexels > 0.0)
                ? static_cast<float>((static_cast<double>(usedTexels) / totalTexels) * 100.0)
                : 0.0f;

            gShadowStatActiveLights.store(stats.activeShadowLights, std::memory_order_relaxed);
            gShadowStatOccludedLights.store(stats.occludedLightsSkipped, std::memory_order_relaxed);
            gShadowStatRenderedViews.store(stats.renderedViewsThisFrame, std::memory_order_relaxed);
            gShadowStatCachedViews.store(stats.cachedViewsSkipped, std::memory_order_relaxed);
            gShadowStatAtlasUtilX10.store(static_cast<uint32_t>(stats.atlasUtilizationPct * 10.0f), std::memory_order_relaxed);
            gShadowStatScaleX100.store(static_cast<uint32_t>(stats.iterativeScaleFactor * 100.0f), std::memory_order_relaxed);
        }

        void ShadowPackage::copy(uint32_t frameIndex, const Command& command) {
            configBuffer.clearCpu(frameIndex);
            configBuffer.push_back(frameIndex, cpuConfig);
            configBuffer.copyToGpu(frameIndex, command);

            if (!cpuLightData.empty()) {
                lightDataBuffer.clearCpu(frameIndex);
                lightDataBuffer.push_range_back(frameIndex, cpuLightData);
                lightDataBuffer.copyToGpu(frameIndex, command);
            }

            if (!cpuMatrices.empty()) {
                matrixBuffer.clearCpu(frameIndex);
                matrixBuffer.push_range_back(frameIndex, cpuMatrices);
                matrixBuffer.copyToGpu(frameIndex, command);
            }

            if (!cpuViews.empty()) {
                viewBuffer.clearCpu(frameIndex);
                viewBuffer.push_range_back(frameIndex, cpuViews);
                viewBuffer.copyToGpu(frameIndex, command);
            }

            if (mmPipelinesReady && mmPipeMapDirty) {
                mmPipeSlotMapBuffer.clearCpu(frameIndex);
                std::vector<uint32_t> mapVec(mmPipeToSlot.begin(), mmPipeToSlot.end());
                mmPipeSlotMapBuffer.push_range_back(frameIndex, mapVec);
                mmPipeSlotMapBuffer.copyToGpu(frameIndex, command);
            }
        }

        void ShadowPackage::execute(uint32_t frameIndex,
                                    const GeometryPackage<Vertex::Mesh>& inMeshGeometry,
                                    uint32_t meshBufferSize,
                                    const GeometryPackage<Vertex::Skeleton>& inSkeletonGeometry,
                                    uint32_t skeletonBufferSize,
                                    uint32_t multiMeshBufferSize,
                                    const Command& command) {
            VkCommandBuffer cb = command.vkCommandBuffer;

            if (!config.enabled()) {
                if (atlasLayout == VK_IMAGE_LAYOUT_UNDEFINED) {
                    transitionAtlas(
                        cb,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        0,
                        VK_ACCESS_SHADER_READ_BIT
                    );
                }
                return;
            }

            if (cpuBatches.empty() || !meshPipelinesReady) {
                if (atlasLayout != VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL) {
                    transitionAtlas(
                        cb,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT,
                        0,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                    );
                    VkRenderingAttachmentInfo depthAttachment{};
                    depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                    depthAttachment.imageView = shadowAtlas.vkImageView;
                    depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                    depthAttachment.clearValue.depthStencil = {0.0f, 0};

                    VkRenderingInfo ri{};
                    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                    ri.renderArea.offset = {0, 0};
                    ri.renderArea.extent = {shadowAtlas.width, shadowAtlas.height};
                    ri.layerCount = 1;
                    ri.pDepthAttachment = &depthAttachment;
                    vkCmdBeginRendering(cb, &ri);
                    vkCmdEndRendering(cb);

                    transitionAtlas(
                        cb,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_SHADER_READ_BIT
                    );
                }
                return;
            }

            const uint32_t batchCount = static_cast<uint32_t>(cpuBatches.size());
            const uint32_t sliceCapacity = SHADOW_MAX_TOTAL_MESH_DRAWS / std::max(batchCount, 1u);
            const uint32_t alphaSliceCapacity = SHADOW_MAX_TOTAL_ALPHA_MESH_DRAWS / std::max(batchCount, 1u);
            const uint32_t skelSliceCapacity = SHADOW_MAX_TOTAL_SKELETON_DRAWS / std::max(batchCount, 1u);
            const uint32_t mmSlotCapacity = SHADOW_MAX_TOTAL_MULTIMESH_DRAWS / std::max(batchCount * SHADOW_MAX_PIPE_SLOTS, 1u);

            // 1. Zero out per-batch draw counts for all active geometry domains.
            vkCmdFillBuffer(cb, meshDrawCounts.getVkBuffer(frameIndex), 0, static_cast<VkDeviceSize>(batchCount) * sizeof(uint32_t), 0u);
            vkCmdFillBuffer(cb, meshAlphaDrawCounts.getVkBuffer(frameIndex), 0, static_cast<VkDeviceSize>(batchCount) * sizeof(uint32_t), 0u);
            if (skelPipelinesReady && skeletonBufferSize > 0u) {
                vkCmdFillBuffer(cb, skelDrawCounts.getVkBuffer(frameIndex), 0, static_cast<VkDeviceSize>(batchCount) * sizeof(uint32_t), 0u);
            }
            if (mmPipelinesReady && multiMeshBufferSize > 0u) {
                vkCmdFillBuffer(cb, mmDrawCounts.getVkBuffer(frameIndex), 0,
                                static_cast<VkDeviceSize>(batchCount * SHADOW_MAX_PIPE_SLOTS) * sizeof(uint32_t), 0u);
            }

            {
                VkMemoryBarrier fillBarrier{};
                fillBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                fillBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
                fillBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(
                    cb,
                    VK_PIPELINE_STAGE_TRANSFER_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    0, 1, &fillBarrier, 0, nullptr, 0, nullptr
                );
            }

            // 2A. GPU-driven Mesh shadow culling (opaque + alpha-tested + Shadow LOD).
            if (meshBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, meshCullPipe.getVkPipeline());
                const VkDescriptorSet cullDs = meshCullDescrSet.getVkDescriptorSet(frameIndex);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                                        meshCullDescrSet.getVkPipelineLayout(), 0, 1, &cullDs, 0, nullptr);
                const uint32_t groups = (meshBufferSize + 255u) / 256u;

                for (uint32_t b = 0u; b < batchCount; ++b) {
                    ShadowCullPush pc{};
                    pc.batchIndex = b;
                    pc.viewStart = cpuBatches[b].viewStart;
                    pc.viewCount = cpuBatches[b].viewCount;
                    pc.meshCount = meshBufferSize;
                    pc.sliceOffset = b * sliceCapacity;
                    pc.sliceCapacity = sliceCapacity;
                    pc.alphaSliceOffset = b * alphaSliceCapacity;
                    pc.alphaSliceCapacity = alphaSliceCapacity;
                    vkCmdPushConstants(cb, meshCullDescrSet.getVkPipelineLayout(),
                                       VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                    vkCmdDispatch(cb, groups, 1u, 1u);
                }
            }

            // 2B. GPU-driven Skeleton shadow culling.
            if (skelPipelinesReady && skeletonBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, skelCullPipe.getVkPipeline());
                const VkDescriptorSet cullDs = skelCullDescrSet.getVkDescriptorSet(frameIndex);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                                        skelCullDescrSet.getVkPipelineLayout(), 0, 1, &cullDs, 0, nullptr);
                const uint32_t groups = (skeletonBufferSize + 255u) / 256u;

                for (uint32_t b = 0u; b < batchCount; ++b) {
                    ShadowSkelCullPush pc{};
                    pc.batchIndex = b;
                    pc.viewStart = cpuBatches[b].viewStart;
                    pc.viewCount = cpuBatches[b].viewCount;
                    pc.meshCount = skeletonBufferSize;
                    pc.sliceOffset = b * skelSliceCapacity;
                    pc.sliceCapacity = skelSliceCapacity;
                    vkCmdPushConstants(cb, skelCullDescrSet.getVkPipelineLayout(),
                                       VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                    vkCmdDispatch(cb, groups, 1u, 1u);
                }
            }

            // 2C. GPU-driven MultiMesh shadow culling (standard + custom foliage/wind slots).
            if (mmPipelinesReady && multiMeshBufferSize > 0u) {
                vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, mmCullPipe.getVkPipeline());
                const VkDescriptorSet cullDs = mmCullDescrSet.getVkDescriptorSet(frameIndex);
                vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE,
                                        mmCullDescrSet.getVkPipelineLayout(), 0, 1, &cullDs, 0, nullptr);
                const uint32_t groups = (multiMeshBufferSize + 255u) / 256u;

                for (uint32_t b = 0u; b < batchCount; ++b) {
                    ShadowMMCullPush pc{};
                    pc.batchIndex = b;
                    pc.viewStart = cpuBatches[b].viewStart;
                    pc.viewCount = cpuBatches[b].viewCount;
                    pc.multiMeshCount = multiMeshBufferSize;
                    pc.maxPipeSlots = SHADOW_MAX_PIPE_SLOTS;
                    pc.slotSliceCapacity = mmSlotCapacity;
                    vkCmdPushConstants(cb, mmCullDescrSet.getVkPipelineLayout(),
                                       VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                    vkCmdDispatch(cb, groups, 1u, 1u);
                }
            }

            // Barrier: compute culling writes -> indirect draw + vertex shader reads.
            {
                VkMemoryBarrier cullBarrier{};
                cullBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
                cullBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
                cullBarrier.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
                vkCmdPipelineBarrier(
                    cb,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                    VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                    0, 1, &cullBarrier, 0, nullptr, 0, nullptr
                );
            }

            // 3. Single render pass on the 2D shadow atlas (clearing only the packed active region).
            transitionAtlas(
                cb,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
            );

            const uint32_t clearW = std::min(std::max(usedAtlasWidth, 1u), shadowAtlas.width);
            const uint32_t clearH = std::min(std::max(usedAtlasHeight, 1u), shadowAtlas.height);
            const bool preserveCached = atlasPreviouslyCleared && stats.cachedViewsSkipped > 0u;

            VkRenderingAttachmentInfo depthAttachment{};
            depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depthAttachment.imageView = shadowAtlas.vkImageView;
            depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthAttachment.loadOp = preserveCached ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR;
            depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            depthAttachment.clearValue.depthStencil = {0.0f, 0}; // Reverse-Z far

            VkRenderingInfo renderingInfo{};
            renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            renderingInfo.renderArea.offset = {0, 0};
            renderingInfo.renderArea.extent = {clearW, clearH};
            renderingInfo.layerCount = 1;
            renderingInfo.colorAttachmentCount = 0;
            renderingInfo.pDepthAttachment = &depthAttachment;

            vkCmdBeginRendering(cb, &renderingInfo);

            // Phase 6.3: When preserving cached static light regions, clear ONLY dirty/dynamic viewports!
            if (preserveCached && !cpuViews.empty()) {
                VkClearAttachment clearAtt{};
                clearAtt.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
                clearAtt.clearValue.depthStencil = {0.0f, 0};
                std::vector<VkClearRect> clearRects;
                clearRects.reserve(cpuViews.size());
                for (const auto& sv : cpuViews) {
                    VkClearRect cr{};
                    cr.rect.offset = {static_cast<int32_t>(sv.viewportRect.x), static_cast<int32_t>(sv.viewportRect.y)};
                    cr.rect.extent = {static_cast<uint32_t>(sv.viewportRect.z), static_cast<uint32_t>(sv.viewportRect.w)};
                    cr.baseArrayLayer = 0u;
                    cr.layerCount = 1u;
                    clearRects.push_back(cr);
                }
                vkCmdClearAttachments(cb, 1u, &clearAtt, static_cast<uint32_t>(clearRects.size()), clearRects.data());
            }
            atlasPreviouslyCleared = true;

            const VkBuffer meshVb = inMeshGeometry.getVertexBuffer();
            const VkBuffer meshIb = inMeshGeometry.getIndexBuffer();
            const VkDeviceSize vbOffset = 0;

            for (uint32_t b = 0u; b < batchCount; ++b) {
                const uint32_t vStart = cpuBatches[b].viewStart;
                const uint32_t vCount = cpuBatches[b].viewCount;

                std::array<VkViewport, SHADOW_MAX_VIEWS_PER_BATCH> viewports{};
                std::array<VkRect2D, SHADOW_MAX_VIEWS_PER_BATCH> scissors{};
                for (uint32_t v = 0u; v < vCount; ++v) {
                    const glm::vec4& r = cpuViews[vStart + v].viewportRect;
                    viewports[v].x = r.x;
                    viewports[v].y = r.y;
                    viewports[v].width = r.z;
                    viewports[v].height = r.w;
                    viewports[v].minDepth = 0.0f;
                    viewports[v].maxDepth = 1.0f;

                    scissors[v].offset = {static_cast<int32_t>(r.x), static_cast<int32_t>(r.y)};
                    scissors[v].extent = {static_cast<uint32_t>(r.z), static_cast<uint32_t>(r.w)};
                }

                vkCmdSetViewportWithCount(cb, vCount, viewports.data());
                vkCmdSetScissorWithCount(cb, vCount, scissors.data());

                const ShadowDrawPush drawPc{vStart};
                const VkDeviceSize countOffset = static_cast<VkDeviceSize>(b) * sizeof(uint32_t);

                // 3A. Opaque & Alpha-Tested Static/Dynamic Meshes
                if (meshBufferSize > 0u) {
                    vkCmdBindVertexBuffers(cb, 0, 1, &meshVb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, meshIb, 0, VK_INDEX_TYPE_UINT32);

                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, meshDrawPipe.getVkPipeline());
                    const VkDescriptorSet drawDs = meshDrawDescrSet.getVkDescriptorSet(frameIndex);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            meshDrawDescrSet.getVkPipelineLayout(), 0, 1, &drawDs, 0, nullptr);
                    vkCmdPushConstants(cb, meshDrawDescrSet.getVkPipelineLayout(),
                                       VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(drawPc), &drawPc);
                    vkCmdDrawIndexedIndirectCount(
                        cb,
                        meshIndirectDraws.getVkBuffer(frameIndex),
                        static_cast<VkDeviceSize>(b * sliceCapacity) * sizeof(VkDrawIndexedIndirectCommand),
                        meshDrawCounts.getVkBuffer(frameIndex),
                        countOffset,
                        sliceCapacity,
                        sizeof(VkDrawIndexedIndirectCommand)
                    );

                    // Alpha-tested two-sided cutouts
                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, meshAlphaDrawPipe.getVkPipeline());
                    const VkDescriptorSet alphaDs = meshAlphaDrawDescrSet.getVkDescriptorSet(frameIndex);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            meshAlphaDrawDescrSet.getVkPipelineLayout(), 0, 1, &alphaDs, 0, nullptr);
                    vkCmdPushConstants(cb, meshAlphaDrawDescrSet.getVkPipelineLayout(),
                                       VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(drawPc), &drawPc);
                    vkCmdDrawIndexedIndirectCount(
                        cb,
                        meshAlphaIndirectDraws.getVkBuffer(frameIndex),
                        static_cast<VkDeviceSize>(b * alphaSliceCapacity) * sizeof(VkDrawIndexedIndirectCommand),
                        meshAlphaDrawCounts.getVkBuffer(frameIndex),
                        countOffset,
                        alphaSliceCapacity,
                        sizeof(VkDrawIndexedIndirectCommand)
                    );
                }

                // 3B. Instanced MultiMeshes (slot 0 = standard, slots 1..N = foliage/wind custom shaders)
                if (mmPipelinesReady && multiMeshBufferSize > 0u) {
                    vkCmdBindVertexBuffers(cb, 0, 1, &meshVb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, meshIb, 0, VK_INDEX_TYPE_UINT32);
                    const VkDescriptorSet mmDs = mmDrawDescrSet.getVkDescriptorSet(frameIndex);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            mmDrawDescrSet.getVkPipelineLayout(), 0, 1, &mmDs, 0, nullptr);

                    for (uint32_t s = 0u; s < activeMmSlotCount; ++s) {
                        if (!mmSlotActive[s]) continue;
                        vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, mmDrawPipes[s].getVkPipeline());
                        const uint32_t countIdx = b * SHADOW_MAX_PIPE_SLOTS + s;
                        const uint32_t drawOffset = countIdx * mmSlotCapacity;
                        const ShadowMMDrawPush mmPc{vStart, drawOffset};
                        vkCmdPushConstants(cb, mmDrawDescrSet.getVkPipelineLayout(),
                                           VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(mmPc), &mmPc);
                        vkCmdDrawIndexedIndirectCount(
                            cb,
                            mmIndirectDraws.getVkBuffer(frameIndex),
                            static_cast<VkDeviceSize>(drawOffset) * sizeof(VkDrawIndexedIndirectCommand),
                            mmDrawCounts.getVkBuffer(frameIndex),
                            static_cast<VkDeviceSize>(countIdx) * sizeof(uint32_t),
                            mmSlotCapacity,
                            sizeof(VkDrawIndexedIndirectCommand)
                        );
                    }
                }

                // 3C. Skinned Skeleton Characters
                if (skelPipelinesReady && skeletonBufferSize > 0u) {
                    const VkBuffer skelVb = inSkeletonGeometry.getVertexBuffer();
                    const VkBuffer skelIb = inSkeletonGeometry.getIndexBuffer();
                    vkCmdBindVertexBuffers(cb, 0, 1, &skelVb, &vbOffset);
                    vkCmdBindIndexBuffer(cb, skelIb, 0, VK_INDEX_TYPE_UINT32);

                    vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, skelDrawPipe.getVkPipeline());
                    const VkDescriptorSet skelDs = skelDrawDescrSet.getVkDescriptorSet(frameIndex);
                    vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                            skelDrawDescrSet.getVkPipelineLayout(), 0, 1, &skelDs, 0, nullptr);
                    vkCmdPushConstants(cb, skelDrawDescrSet.getVkPipelineLayout(),
                                       VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(drawPc), &drawPc);
                    vkCmdDrawIndexedIndirectCount(
                        cb,
                        skelIndirectDraws.getVkBuffer(frameIndex),
                        static_cast<VkDeviceSize>(b * skelSliceCapacity) * sizeof(VkDrawIndexedIndirectCommand),
                        skelDrawCounts.getVkBuffer(frameIndex),
                        countOffset,
                        skelSliceCapacity,
                        sizeof(VkDrawIndexedIndirectCommand)
                    );
                }
            }

            vkCmdEndRendering(cb);

            transitionAtlas(
                cb,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT
            );
        }

        void ShadowPackage::drawDebugOverlay(uint32_t frameIndex, const Command& command) {
            if (!config.enabled() || !debugPipelineReady || cpuConfig.debugMode != 1u) return;

            VkCommandBuffer cb = command.vkCommandBuffer;
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, debugPipe.getVkPipeline());
            const VkDescriptorSet dbgDs = debugDescrSet.getVkDescriptorSet(frameIndex);
            vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    debugDescrSet.getVkPipelineLayout(), 0, 1, &dbgDs, 0, nullptr);

            const float uvW = (usedAtlasWidth > 0u)
                ? (static_cast<float>(usedAtlasWidth) * cpuConfig.rcpAtlasWidth)
                : 1.0f;
            const float uvH = (usedAtlasHeight > 0u)
                ? (static_cast<float>(usedAtlasHeight) * cpuConfig.rcpAtlasHeight)
                : 1.0f;
            const glm::vec2 usedUvScale(uvW, uvH);
            vkCmdPushConstants(cb, debugDescrSet.getVkPipelineLayout(),
                               VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(usedUvScale), &usedUvScale);
            vkCmdDraw(cb, 6u, 1u, 0u, 0u);
        }

    } // namespace Core
} // namespace Lu
