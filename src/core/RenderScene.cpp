#include "RenderScene.hpp"
#include "Swapchain.hpp"
#include "Framebuffers.hpp"
#include "DepthMaps.hpp"
#include "instance/MaterialInstance.hpp"

namespace Lu {
    namespace Core {

        RenderScene::RenderScene(WorldRenderBridge& renderBridge, const RenderSceneConfig& sceneConfig)
            : bridge(renderBridge),
              config(sceneConfig),
              descriptorPool(
                  sceneConfig.maxDescriptorSets,
                  sceneConfig.maxUniformBuffers,
                  sceneConfig.maxStorageBuffers,
                  sceneConfig.maxCombinedImageSamplers,
                  sceneConfig.maxStorageImages) {
            ScopedDescriptorPool poolScope(descriptorPool.get());
            pkg = std::make_unique<Packages>(config);
        }

        RenderScene::~RenderScene() {
            if (preRenderShutdownHook_) {
                preRenderShutdownHook_();
                preRenderShutdownHook_ = {};
            }
            preEcsRequestsHook_ = {};
            preRenderComputeHook_ = {};
            deletionQueue.flushAll();
            pkg.reset();
        }

        void RenderScene::flushDeletions(uint32_t frameIndex) {
            deletionQueue.flush(frameIndex);
        }

        void RenderScene::flushAllDeletions() {
            deletionQueue.flushAll();
        }

        void RenderScene::onSwapchainRecreated() {
            if (pkg) {
                pkg->lights.onSwapchainRecreated();
                pkg->shadow.onSwapchainRecreated();
                pkg->multiMesh.onSwapchainRecreated();
                pkg->volumetric.onSwapchainRecreated();
                pkg->worldUI.onSwapchainRecreated();
            }
        }

        bool RenderScene::processEcsRequests(uint32_t frameIndex, uint32_t maxRequests, bool flushAllMultiMesh) {
            ScopedDescriptorPool poolScope(descriptorPool.get());
            auto vecEcsRequests = bridge.channel.drain(maxRequests);
            bool didWork = !vecEcsRequests.empty() || !pendingMultiMeshCreates.empty();
            bool texturesChanged = false;

            auto& p = *pkg;
            if (preEcsRequestsHook_) {
                bool mlTexDirty = false;
                preEcsRequestsHook_(p.texture, mlTexDirty);
                if (mlTexDirty) {
                    texturesChanged = true;
                }
            }
            for (auto& request : vecEcsRequests) {
                std::visit(variant_match{
                    [&](const EcsRequest::CreateTransform& req) {
                        p.transform.createTransform(req.entity, req.transform);
                    },
                    [&](const EcsRequest::DestroyTransform& req) {
                        p.transform.destroyTransform(req.entity);
                    },
                    [&](const EcsRequest::CreateMeshTransform& req) {
                        p.transform.createLocalTransform(req.entity, req.transform);
                    },
                    [&](const EcsRequest::DestroyMeshTransform& req) {
                        p.transform.destroyLocalTransform(req.entity);
                    },
                    [&](const EcsRequest::CreateMesh& req) {
                        uint32_t textureIds[5]{UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
                        for (uint32_t i = 0; i < 5; i++) {
                            if (req.material.textures[i] != 0) {
                                textureIds[i] = p.texture.getTextureId(req.material.textures[i]);
                            }
                        }
                        Material material(
                            textureIds,
                            req.material.albedo,
                            req.material.ambient,
                            req.material.emission,
                            req.material.roughness,
                            req.material.metallic
                        );
                        p.mesh.createMesh(
                            req.entity, req.pipe,
                            p.transform.getTransformId(req.parent),
                            p.transform.getLocalTransformId(req.parent),
                            p.meshGeometry.getGeometryInfoId(req.mesh),
                            material,
                            req.flags
                        );
                    },
                    [&](const EcsRequest::DestroyMesh& req) {
                        p.mesh.destroyMesh(req.entity);
                    },
                    [&](EcsRequest::CreateMultiMesh& req) {
                        pendingMultiMeshCreates.push_back(std::move(req));
                    },
                    [&](const EcsRequest::UpdateMultiMeshParams& req) {
                        p.multiMesh.updateMultiMeshParams(req.entity, req.params);
                    },
                    [&](const EcsRequest::DestroyMultiMesh& req) {
                        p.multiMesh.destroyMultiMesh(req.entity);
                    },
                    [&](const EcsRequest::CreateLight& req) {
                        const uint32_t transformId = p.transform.getTransformId(req.parent);
                        const uint32_t shadowIndex = p.shadow.registerOrUpdateLight(
                            req.entity, req.light, transformId, req.shadowSettings);
                        p.lights.createLight(
                            req.entity,
                            req.light,
                            transformId,
                            shadowIndex,
                            req.shadowSettings
                        );
                    },
                    [&](const EcsRequest::DestroyLight& req) {
                        p.shadow.unregisterLight(req.entity);
                        p.lights.destroyLight(req.entity);
                    },
                    [&](const EcsRequest::CreateSkeleton& req) {
                        p.skeleton.createSkeleton(req.entity, req.asset);
                    },
                    [&](const EcsRequest::DestroySkeleton& req) {
                        p.skeleton.destroySkeleton(req.entity);
                    },
                    [&](const EcsRequest::CreateSkeletonMesh& req) {
                        uint32_t textureIds[5]{UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
                        for (uint32_t i = 0; i < 5; i++) {
                            if (req.material.textures[i] != 0) {
                                textureIds[i] = p.texture.getTextureId(req.material.textures[i]);
                            }
                        }
                        Material material(textureIds, req.material.albedo, req.material.ambient,
                            req.material.emission, req.material.roughness, req.material.metallic);
                        p.skeleton.createSkeletonMesh(
                            req.entity, req.parent, req.pipe,
                            p.transform.getTransformId(req.parent),
                            p.transform.getLocalTransformId(req.parent),
                            p.skeletonGeometry.getGeometryInfoId(req.mesh),
                            material, req.nodeIndex
                        );
                    },
                    [&](const EcsRequest::DestroySkeletonMesh& req) {
                        p.skeleton.destroySkeletonMesh(req.entity);
                    },
                    [&](const EcsRequest::UpdateCamera& req) {
                        p.camera.update(req);
                    },
                    [&](const EcsRequest::UpdateCamera2D& req) {
                        p.camera2D.update(req);
                    },
                    [&](const EcsRequest::CreateTransform2D& req) {
                        p.transform2D.createTransform2D(req.entity, req.transform);
                    },
                    [&](const EcsRequest::UpdateTransform2D& req) {
                        p.transform2D.updateTransform2D(req.entity, req.transform);
                    },
                    [&](const EcsRequest::DestroyTransform2D& req) {
                        p.transform2D.destroyTransform2D(req.entity);
                    },
                    [&](const EcsRequest::CreateClip2D& req) { p.clip2D.createClip2D(req.entity, req.clip); },
                    [&](const EcsRequest::DestroyClip2D& req) { p.clip2D.destroyClip2D(req.entity); },
                    [&](const EcsRequest::CreateText& req) {
                        p.text.createText(
                            req.entity,
                            p.transform2D.getTransform2DId(req.parent),
                            p.font.getFontId(req.font),
                            p.font.getFontPipeId(req.pipe),
                            req.text, req.color, req.size, req.lineSpacing, req.align, req.maxWidth,
                            req.clip != 0 ? p.clip2D.getClip2DId(req.clip) : UINT32_MAX
                        );
                    },
                    [&](const EcsRequest::DestroyText& req) {
                        p.text.destroyText(req.entity);
                    },
                    [&](const EcsRequest::CreateMesh2D& req) {
                        p.mesh2D.createMesh2D(
                            req.entity, req.pipe,
                            p.transform2D.getTransform2DId(req.parent),
                            p.mesh2DGeometry.getGeometryInfoId(req.mesh),
                            req.texture != 0 ? p.texture.getTextureId(req.texture) : UINT32_MAX,
                            req.color, req.uvRect, req.params,
                            req.clip != 0 ? p.clip2D.getClip2DId(req.clip) : UINT32_MAX,
                            req.extra
                        );
                    },
                    [&](const EcsRequest::DestroyMesh2D& req) {
                        p.mesh2D.destroyMesh2D(req.entity);
                    },
                    [&](const EcsRequest::UpsertWorldSprite& req) {
                        p.worldUI.upsertWorldSprite(
                            req.entity,
                            p.transform.getTransformId(req.ownerTransformEntity),
                            req.anchor,
                            req.sprite,
                            req.texture != 0 ? p.texture.getTextureId(req.texture) : UINT32_MAX,
                            req.animOffsetDelta,
                            req.animScreenOffsetDelta,
                            req.animScaleMul,
                            req.animRotationOffset,
                            req.animAlphaMul
                        );
                    },
                    [&](const EcsRequest::DestroyWorldSprite& req) {
                        p.worldUI.destroyWorldSprite(req.entity);
                    },
                    [&](const EcsRequest::UpsertWorldText& req) {
                        p.worldUI.upsertWorldText(
                            req.entity,
                            p.transform.getTransformId(req.ownerTransformEntity),
                            req.anchor,
                            req.text,
                            p.font.getFontId(req.font),
                            req.animOffsetDelta,
                            req.animScreenOffsetDelta,
                            req.animScaleMul,
                            req.animRotationOffset,
                            req.animAlphaMul,
                            req.revealCount
                        );
                    },
                    [&](const EcsRequest::DestroyWorldText& req) {
                        p.worldUI.destroyWorldText(req.entity);
                    },
                    // ---- Resource Registration & Unregistration ----------------
                    [&](const EcsRequest::RegisterMeshGeometry& req) {
                        p.meshGeometry.addGeometry(req.entity, req.vertices, req.indices, req.lodSlices);
                    },
                    [&](const EcsRequest::UnregisterMeshGeometry& req) {
                        p.meshGeometry.removeGeometry(req.entity);
                    },
                    [&](const EcsRequest::RegisterMesh2DGeometry& req) {
                        p.mesh2DGeometry.addGeometry(req.entity, req.vertices, req.indices);
                    },
                    [&](const EcsRequest::UnregisterMesh2DGeometry& req) {
                        p.mesh2DGeometry.removeGeometry(req.entity);
                    },
                    [&](const EcsRequest::RegisterSkeletonGeometry& req) {
                        p.skeletonGeometry.addGeometry(req.entity, req.vertices, req.indices, req.lodSlices);
                    },
                    [&](const EcsRequest::UnregisterSkeletonGeometry& req) {
                        p.skeletonGeometry.removeGeometry(req.entity);
                    },
                    [&](const EcsRequest::RegisterSkeletonAsset& req) {
                        p.skeleton.createSkeletonAsset(req.entity, req.asset);
                    },
                    [&](const EcsRequest::UnregisterSkeletonAsset& req) {
                        p.skeleton.destroySkeletonAsset(req.entity);
                    },
                    [&](EcsRequest::RegisterTexture& req) {
                        p.texture.createTexture(req.entity, std::move(req.texture));
                        texturesChanged = true;
                    },
                    [&](const EcsRequest::UnregisterTexture& req) {
                        if (p.texture.destroyTexture(req.entity, frameIndex, deletionQueue)) {
                            texturesChanged = true;
                        }
                    },
                    [&](EcsRequest::RegisterFont& req) {
                        p.font.createFont(req.fontEntity, req.atlasEntity, std::move(req.atlas), req.debugName, p.texture);
                        texturesChanged = true;
                    },
                    [&](const EcsRequest::UnregisterFont& req) {
                        if (p.font.destroyFont(req.fontEntity, req.atlasEntity, p.texture, frameIndex, deletionQueue)) {
                            texturesChanged = true;
                        }
                    },
                    [&](const EcsRequest::RegisterMeshPipe& req) {
                        p.mesh.createMeshPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::RegisterTransparentMeshPipe& req) {
                        p.mesh.createTransparentMeshPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::UnregisterMeshPipe& req) {
                        p.mesh.destroyMeshPipeline(req.entity, frameIndex, deletionQueue);
                    },
                    [&](const EcsRequest::RegisterSkeletonPipe& req) {
                        p.skeleton.createSkeletonPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::RegisterTransparentSkeletonPipe& req) {
                        p.skeleton.createTransparentSkeletonPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::UnregisterSkeletonPipe& req) {
                        p.skeleton.destroySkeletonPipeline(req.entity, frameIndex, deletionQueue);
                    },
                    [&](const EcsRequest::RegisterMultiMeshPipe& req) {
                        p.multiMesh.createGraphicsPipeline(req.entity, req.config);
                        if (!req.config.shadowVertexShader.empty() || req.config.shadowCullMode != VK_CULL_MODE_FLAG_BITS_MAX_ENUM) {
                            const uint32_t pipeId = p.multiMesh.tryGetGraphicsPipeId(req.entity);
                            const VkCullModeFlags sCull = (req.config.shadowCullMode != VK_CULL_MODE_FLAG_BITS_MAX_ENUM)
                                ? req.config.shadowCullMode : req.config.cullMode;
                            p.shadow.registerMultiMeshShadowPipeline(pipeId, req.config.shadowVertexShader, sCull);
                        }
                    },
                    [&](const EcsRequest::RegisterTransparentMultiMeshPipe& req) {
                        p.multiMesh.createTransparentGraphicsPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::RegisterVolumetricMultiMeshPipe& req) {
                        p.multiMesh.createVolumetricGraphicsPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::UnregisterMultiMeshPipe& req) {
                        const uint32_t pipeId = p.multiMesh.tryGetGraphicsPipeId(req.entity);
                        p.shadow.unregisterMultiMeshShadowPipeline(pipeId);
                        p.multiMesh.destroyGraphicsPipeline(req.entity, frameIndex, deletionQueue);
                    },
                    [&](const EcsRequest::RegisterMultiMeshComputePipe& req) {
                        p.multiMesh.createComputePipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::UnregisterMultiMeshComputePipe& req) {
                        p.multiMesh.destroyComputePipeline(req.entity, frameIndex, deletionQueue);
                    },
                    [&](const EcsRequest::RegisterMesh2DPipe& req) {
                        p.mesh2D.createMesh2DPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::RegisterTransparentMesh2DPipe& req) {
                        p.mesh2D.createTransparentMesh2DPipeline(req.entity, req.config);
                    },
                    [&](const EcsRequest::UnregisterMesh2DPipe& req) {
                        p.mesh2D.destroyMesh2DPipeline(req.entity, frameIndex, deletionQueue);
                    },
                    [&](const EcsRequest::RegisterFontPipe& req) {
                        const FontPipeId pipeId = p.font.createFontPipe(req.entity, req.config);
                        p.text.setPipeCapacity(pipeId, req.config.capacity);
                    },
                    [&](const EcsRequest::UnregisterFontPipe& req) {
                        p.font.destroyFontPipe(req.entity, frameIndex, deletionQueue);
                    },
                    [&](const EcsRequest::UpdateLodConfig& req) {
                        p.lod.update(req.config);
                    },
                    [&](const EcsRequest::LoadingBarrier& req) {
                        if (req.token > pendingBarrierToken) {
                            pendingBarrierToken = req.token;
                        }
                    }
                }, request);
            }

            if (texturesChanged) {
                descriptorWritesDirty.fill(true);
            }
            if (descriptorWritesDirty[frameIndex]) {
                p.mesh.updateDescriptorSetWrites(frameIndex);
                p.multiMesh.updateDescriptorSetWrites(frameIndex);
                p.skeleton.updateDescriptorSetWrites(frameIndex);
                p.shadow.updateDescriptorSetWrites(frameIndex);
                p.font.updateDescriptorSetWrites(frameIndex);
                p.mesh2D.updateDescriptorSetWrites(frameIndex);
                p.worldUI.updateDescriptorSetWrites(frameIndex);
                descriptorWritesDirty[frameIndex] = false;
            }

            p.multiMesh.beginFrameUploads(frameIndex);

            while (!pendingMultiMeshCreates.empty()) {
                const auto& front = pendingMultiMeshCreates.front();
                const uint32_t reqBytes = front.rawPayload.valid()
                    ? static_cast<uint32_t>(front.rawPayload.byteSize())
                    : static_cast<uint32_t>(front.instances.size() * Core::multiMeshInstanceStride(front.format));
                if (reqBytes > p.multiMesh.remainingStagingBytes(frameIndex)) {
                    break;
                }
                EcsRequest::CreateMultiMesh request = std::move(pendingMultiMeshCreates.front());
                pendingMultiMeshCreates.pop_front();
                p.multiMesh.createMultiMesh(
                    frameIndex,
                    request.entity,
                    request.computePipe,
                    request.pipe,
                    p.transform.getTransformId(request.parent),
                    p.meshGeometry.getGeometryInfoId(request.mesh),
                    request.instances,
                    request.rawPayload,
                    request.cullSphere,
                    request.mode,
                    request.format,
                    p.texture,
                    request.castShadows
                );
            }

            // Apply the latest dynamic transforms after lifecycle requests have
            // established or removed entity-to-transform ID mappings.
            p.transform.updateTransforms(bridge.transformTripleBuffer, bridge.meshTransformTripleBuffer);
            p.transform2D.updateTransforms(bridge.transform2DTripleBuffer);

            // Prepare shadow atlas packing and views using latest camera & light transforms
            p.shadow.prepareFrame(frameIndex);

            // Latest animated skeleton poses (triple buffer) -> staging buffer of this frame
            p.skeleton.updatePoses(frameIndex, bridge.skeletonPoseTripleBuffer);

            // Latest CpuDynamic MultiMesh dirty-range patches -> staging buffer of this frame
            p.multiMesh.updateCpuInstances(frameIndex, bridge.multiMeshCpuTripleBuffer);

            // Writes the Dirty Elements to the InstanceBuffer
            p.transform.collectDirty(frameIndex);
            p.mesh.collectDirty(frameIndex);
            p.multiMesh.collectDirty(frameIndex);
            p.skeleton.collectDirty(frameIndex);
            p.transform2D.collectDirty(frameIndex);
            p.clip2D.collectDirty(frameIndex);
            p.text.collectDirty(frameIndex);
            p.mesh2D.collectDirty(frameIndex);
            p.worldUI.collectDirty(frameIndex);

            if (didWork || texturesChanged) {
                pendingUploadFrames = MAX_FRAMES_IN_FLIGHT;
            }
            if (pendingUploadFrames > 0) {
                --pendingUploadFrames;
                return true;
            }
            return false;
        }

        Camera2D RenderScene::recordCopyAndTransfer(uint32_t frameIndex, const Command& cmd, bool prepareTransparent2D) {
            auto& p = *pkg;

            // Copy To GPU
            p.meshGeometry.copy(frameIndex, cmd);
            p.mesh2DGeometry.copy(frameIndex, cmd);
            p.texture.copy(frameIndex, cmd);
            p.camera.copy(frameIndex, cmd);
            p.lod.copy(frameIndex, cmd);
            p.transform.copy(frameIndex, cmd);
            p.lights.copy(frameIndex, cmd);
            p.shadow.copy(frameIndex, cmd);
            p.mesh.copy(frameIndex, cmd);
            p.multiMesh.copy(frameIndex, cmd);
            p.skeletonGeometry.copy(frameIndex, cmd);
            p.skeleton.copy(frameIndex, cmd);
            const Camera2D cam2D = p.camera2D.copy(frameIndex, cmd);
            p.transform2D.copy(frameIndex, cmd);
            p.clip2D.copy(frameIndex, cmd);
            p.text.copy(frameIndex, cmd);
            p.mesh2D.copy(frameIndex, cmd);
            p.worldUI.copy(frameIndex, cmd);
            if (prepareTransparent2D) {
                p.transparent2D.prepare(frameIndex, cam2D, p.transform2D, p.mesh2DGeometry, p.mesh2D, p.text);
                p.transparent2D.copy(frameIndex, cmd);
            }

            copyBarrier(cmd);

            // Transfer InstanceBuffer elements -> GPU storage buffers via compute shader
            p.transform.transfer(frameIndex, cmd);
            p.mesh.transfer(frameIndex, cmd);
            p.multiMesh.transfer(frameIndex, cmd);
            p.skeleton.transfer(frameIndex, cmd);
            p.transform2D.transfer(frameIndex, cmd);
            p.clip2D.transfer(frameIndex, cmd);
            p.text.transfer(frameIndex, cmd);
            p.mesh2D.transfer(frameIndex, cmd);
            p.worldUI.transfer(frameIndex, cmd);

            transferBarrier(cmd);
            return cam2D;
        }

        void RenderScene::recordUploadsOnly(uint32_t frameIndex, const Command& cmd) {
            cmd.begin();
            recordCopyAndTransfer(frameIndex, cmd, /*prepareTransparent2D=*/false);
            cmd.end();
        }

        void RenderScene::recordFullFrame(uint32_t frameIndex, const Command& cmd) {
            auto& p = *pkg;
            cmd.begin();

            recordCopyAndTransfer(frameIndex, cmd, /*prepareTransparent2D=*/true);

            if (preRenderComputeHook_) {
                bool markDescriptorsDirty = false;
                preRenderComputeHook_(frameIndex, cmd, p.texture, markDescriptorsDirty);
                if (markDescriptorsDirty) {
                    descriptorWritesDirty.fill(true);
                    p.mesh.updateDescriptorSetWrites(frameIndex);
                    p.multiMesh.updateDescriptorSetWrites(frameIndex);
                    p.skeleton.updateDescriptorSetWrites(frameIndex);
                    p.shadow.updateDescriptorSetWrites(frameIndex);
                    p.font.updateDescriptorSetWrites(frameIndex);
                    p.mesh2D.updateDescriptorSetWrites(frameIndex);
                    descriptorWritesDirty[frameIndex] = false;
                }
            }

            // Mesh Culling
            p.mesh.cull(frameIndex, cmd);
            p.multiMesh.cull(frameIndex, cmd);
            p.skeleton.cull(frameIndex, cmd);
            p.mesh2D.cull(frameIndex, cmd);
            p.worldUI.cull(frameIndex, cmd);

            cullBarrier(cmd);

            // Move transforms / change materials of multimesh instances via compute shader
            p.multiMesh.move(frameIndex, cmd);

            cullBarrier(cmd);

            // Render mesh depth for tile light culling
            beginDepthPrepass(frameIndex, cmd);
            p.mesh.depth(frameIndex, p.meshGeometry, cmd);
            p.multiMesh.depth(frameIndex, p.meshGeometry, cmd);
            p.skeleton.depth(frameIndex, p.skeletonGeometry, cmd);
            endDepthPrepass(frameIndex, cmd);

            // Cull lights against the depth prepass
            p.lights.cull(frameIndex, cmd);

            // Execute unified 2D shadow atlas pass
            p.shadow.execute(
                frameIndex,
                p.meshGeometry, p.mesh.getMeshBufferSize(),
                p.skeletonGeometry, p.skeleton.getMeshBufferSize(),
                p.multiMesh.getMultiMeshBufferSize(),
                cmd
            );

            beginRendereringBarrier(cmd);

            const bool hasTransparent3D =
                p.mesh.hasTransparentPipelines() ||
                p.multiMesh.hasTransparentPipelines() ||
                p.skeleton.hasTransparentPipelines();
            const bool hasVolumetric = p.multiMesh.hasVolumetricPipelines();
            const bool has2D = p.mesh2D.hasOpaqueMeshes() || p.transparent2D.hasDraws(frameIndex);

            const bool useUnified1xPath = (vkSampleCountFlagBits == VK_SAMPLE_COUNT_1_BIT);

            if (useUnified1xPath) {
                if (hasTransparent3D) {
                    p.oit.ensureTargets();
                }
                if (hasVolumetric) {
                    p.volumetric.ensureTargets();
                }
                p.postProcess.ensureTargets();
                p.postProcess.transitionForSceneWrite(frameIndex, cmd);

                // Reuse the 1x depth prepass directly for Early-Z (solid + alpha-cutout writes).
                recordImageBarrier(
                    cmd.vkCommandBuffer,
                    depthMaps.images[frameIndex].vkImage,
                    VK_IMAGE_ASPECT_DEPTH_BIT,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                    VK_ACCESS_SHADER_READ_BIT,
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                );

                const bool keepDepth = hasTransparent3D || hasVolumetric || p.worldUI.hasActiveDraws();
                {
                    VkRenderingAttachmentInfo colorAttachment{};
                    colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                    colorAttachment.imageView = p.postProcess.getSceneImageView(frameIndex);
                    colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                    colorAttachment.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};

                    VkRenderingAttachmentInfo depthAttachment{};
                    depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                    depthAttachment.imageView = depthMaps.images[frameIndex].vkImageView;
                    depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    depthAttachment.storeOp = keepDepth
                        ? VK_ATTACHMENT_STORE_OP_STORE
                        : VK_ATTACHMENT_STORE_OP_DONT_CARE;

                    VkRenderingInfo ri{};
                    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                    ri.renderArea.offset = {0, 0};
                    ri.renderArea.extent = vkExtent2D;
                    ri.layerCount = 1;
                    ri.colorAttachmentCount = 1;
                    ri.pColorAttachments = &colorAttachment;
                    ri.pDepthAttachment = &depthAttachment;
                    vkCmdBeginRendering(cmd.vkCommandBuffer, &ri);

                    p.mesh.drawOpaque(frameIndex, p.meshGeometry, cmd);
                    p.multiMesh.drawOpaque(frameIndex, p.meshGeometry, cmd);
                    p.skeleton.drawOpaque(frameIndex, p.skeletonGeometry, cmd);
                    if (!hasTransparent3D && !hasVolumetric) {
                        p.shadow.drawDebugOverlay(frameIndex, cmd);
                    }
                    vkCmdEndRendering(cmd.vkCommandBuffer);
                }

                if (hasVolumetric) {
                    // Expose updated solid + alpha-cutout depth to half-res volumetric raymarching/upsample.
                    recordImageBarrier(
                        cmd.vkCommandBuffer,
                        depthMaps.images[frameIndex].vkImage,
                        VK_IMAGE_ASPECT_DEPTH_BIT,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_SHADER_READ_BIT
                    );
                    p.volumetric.beginPass(frameIndex, cmd);
                    p.multiMesh.drawVolumetric(frameIndex, p.meshGeometry, cmd);
                    p.volumetric.endPass(frameIndex, cmd);
                }

                if (hasTransparent3D) {
                    if (hasVolumetric) {
                        recordImageBarrier(
                            cmd.vkCommandBuffer,
                            depthMaps.images[frameIndex].vkImage,
                            VK_IMAGE_ASPECT_DEPTH_BIT,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                            VK_ACCESS_SHADER_READ_BIT,
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                        );
                    }
                    p.oit.beginAccumulation(
                        frameIndex,
                        cmd,
                        depthMaps.images[frameIndex].vkImage,
                        depthMaps.images[frameIndex].vkImageView,
                        /*preserveDepth=*/hasVolumetric
                    );
                    p.mesh.drawTransparent(frameIndex, p.meshGeometry, cmd);
                    p.multiMesh.drawTransparent(frameIndex, p.meshGeometry, cmd);
                    p.skeleton.drawTransparent(frameIndex, p.skeletonGeometry, cmd);
                    p.oit.endAccumulation(frameIndex, cmd);
                }

                if (hasVolumetric || hasTransparent3D) {
                    if (hasVolumetric && hasTransparent3D) {
                        // WBOIT re-used depthMaps in DEPTH_STENCIL_ATTACHMENT_OPTIMAL; transition it back
                        // to READ_ONLY before volumetric.composite() samples sceneDepth.
                        recordImageBarrier(
                            cmd.vkCommandBuffer,
                            depthMaps.images[frameIndex].vkImage,
                            VK_IMAGE_ASPECT_DEPTH_BIT,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                            VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                            VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                            VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                            VK_ACCESS_SHADER_READ_BIT
                        );
                    }

                    // Composite volumetric & WBOIT onto the 1x offscreen scene color target before FXAA.
                    recordImageBarrier(
                        cmd.vkCommandBuffer,
                        p.postProcess.getSceneImage(frameIndex),
                        VK_IMAGE_ASPECT_COLOR_BIT,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                    );

                    const uint32_t imageIndex = swapchain.imageIndex;
                    recordImageBarrier(
                        cmd.vkCommandBuffer,
                        framebuffers.depthImages[imageIndex].vkImage,
                        VK_IMAGE_ASPECT_DEPTH_BIT,
                        VK_IMAGE_LAYOUT_UNDEFINED,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                        0,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
                    );

                    VkRenderingAttachmentInfo compColor{};
                    compColor.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                    compColor.imageView = p.postProcess.getSceneImageView(frameIndex);
                    compColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                    compColor.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                    compColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

                    VkRenderingAttachmentInfo compDepth{};
                    compDepth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                    compDepth.imageView = framebuffers.depthImages[imageIndex].vkImageView;
                    compDepth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                    compDepth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                    compDepth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
                    compDepth.clearValue.depthStencil = {1.0f, 0};

                    VkRenderingInfo compRi{};
                    compRi.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                    compRi.renderArea.offset = {0, 0};
                    compRi.renderArea.extent = vkExtent2D;
                    compRi.layerCount = 1;
                    compRi.colorAttachmentCount = 1;
                    compRi.pColorAttachments = &compColor;
                    compRi.pDepthAttachment = &compDepth;
                    vkCmdBeginRendering(cmd.vkCommandBuffer, &compRi);

                    if (hasVolumetric) {
                        p.volumetric.composite(frameIndex, cmd);
                    }
                    if (hasTransparent3D) {
                        p.oit.composite(frameIndex, cmd);
                    }
                    p.shadow.drawDebugOverlay(frameIndex, cmd);
                    vkCmdEndRendering(cmd.vkCommandBuffer);
                }

                // Final swapchain pass: FXAA composite + razor-sharp 2D UI overlay.
                p.postProcess.transitionForSample(frameIndex, cmd);
                const uint32_t imageIndex = swapchain.imageIndex;
                VkImageMemoryBarrier scBarriers[2]{};
                scBarriers[0].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                scBarriers[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                scBarriers[0].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                scBarriers[0].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                scBarriers[0].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                scBarriers[0].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                scBarriers[0].image = swapchain.vkImages[imageIndex];
                scBarriers[0].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

                scBarriers[1].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                scBarriers[1].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
                scBarriers[1].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                scBarriers[1].newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                scBarriers[1].srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                scBarriers[1].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                scBarriers[1].image = framebuffers.depthImages[imageIndex].vkImage;
                scBarriers[1].subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

                vkCmdPipelineBarrier(
                    cmd.vkCommandBuffer,
                    VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                        VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                    0, 0, nullptr, 0, nullptr, 2, scBarriers
                );

                // Ensure depthMaps[frameIndex] is in DEPTH_STENCIL_READ_ONLY_OPTIMAL before WorldUI depth occlusion reads
                if (p.worldUI.hasActiveDraws() && !hasVolumetric) {
                    recordImageBarrier(
                        cmd.vkCommandBuffer,
                        depthMaps.images[frameIndex].vkImage,
                        VK_IMAGE_ASPECT_DEPTH_BIT,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                        VK_ACCESS_SHADER_READ_BIT
                    );
                }

                VkRenderingAttachmentInfo scColor{};
                scColor.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                scColor.imageView = swapchain.vkImageViews[imageIndex];
                scColor.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                scColor.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
                scColor.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

                VkRenderingAttachmentInfo scDepth{};
                scDepth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
                scDepth.imageView = framebuffers.depthImages[imageIndex].vkImageView;
                scDepth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
                scDepth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
                scDepth.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
                scDepth.clearValue.depthStencil = {1.0f, 0};

                VkRenderingInfo scRi{};
                scRi.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
                scRi.renderArea.offset = {0, 0};
                scRi.renderArea.extent = vkExtent2D;
                scRi.layerCount = 1;
                scRi.colorAttachmentCount = 1;
                scRi.pColorAttachments = &scColor;
                scRi.pDepthAttachment = &scDepth;
                vkCmdBeginRendering(cmd.vkCommandBuffer, &scRi);

                p.postProcess.drawFxaa(frameIndex, cmd, true);
                if (p.worldUI.hasActiveDraws()) {
                    p.worldUI.drawDepthTested(frameIndex, cmd);
                    p.worldUI.drawOverlay(frameIndex, cmd);
                }
                if (has2D) {
                    clearDepth(cmd);
                    p.mesh2D.drawOpaque(frameIndex, p.mesh2DGeometry, cmd);
                    p.transparent2D.draw(frameIndex, p.mesh2DGeometry, p.mesh2D, p.font, cmd);
                }
                endRendering(cmd);
            } else if (!hasTransparent3D && !hasVolumetric) {
                // Explicit MSAA (>1x) opaque-only path.
                beginRendering(frameIndex, cmd, false, false, true);

                p.mesh.drawOpaque(frameIndex, p.meshGeometry, cmd);
                p.multiMesh.drawOpaque(frameIndex, p.meshGeometry, cmd);
                p.skeleton.drawOpaque(frameIndex, p.skeletonGeometry, cmd);
                p.shadow.drawDebugOverlay(frameIndex, cmd);

                if (has2D) {
                    clearDepth(cmd);
                    p.mesh2D.drawOpaque(frameIndex, p.mesh2DGeometry, cmd);
                    p.transparent2D.draw(frameIndex, p.mesh2DGeometry, p.mesh2D, p.font, cmd);
                }

                endRendering(cmd);
            } else {
                // Explicit MSAA (>1x) path with volumetric and/or WBOIT transparency.
                if (hasTransparent3D) {
                    p.oit.ensureTargets();
                }
                if (hasVolumetric) {
                    p.volumetric.ensureTargets();
                }

                beginRendering(frameIndex, cmd, true, hasTransparent3D, false);
                p.mesh.drawOpaque(frameIndex, p.meshGeometry, cmd);
                p.multiMesh.drawOpaque(frameIndex, p.meshGeometry, cmd);
                p.skeleton.drawOpaque(frameIndex, p.skeletonGeometry, cmd);
                vkCmdEndRendering(cmd.vkCommandBuffer);

                if (hasVolumetric) {
                    p.volumetric.beginPass(frameIndex, cmd);
                    p.multiMesh.drawVolumetric(frameIndex, p.meshGeometry, cmd);
                    p.volumetric.endPass(frameIndex, cmd);
                }

                if (hasTransparent3D) {
                    const uint32_t imageIndex = swapchain.imageIndex;
                    p.oit.beginAccumulation(
                        frameIndex,
                        cmd,
                        framebuffers.depthImages[imageIndex].vkImage,
                        framebuffers.depthImages[imageIndex].vkImageView
                    );
                    p.mesh.drawTransparent(frameIndex, p.meshGeometry, cmd);
                    p.multiMesh.drawTransparent(frameIndex, p.meshGeometry, cmd);
                    p.skeleton.drawTransparent(frameIndex, p.skeletonGeometry, cmd);
                    p.oit.endAccumulation(frameIndex, cmd);
                }

                beginCompositeRendering(cmd);
                if (hasVolumetric) {
                    p.volumetric.composite(frameIndex, cmd);
                }
                if (hasTransparent3D) {
                    p.oit.composite(frameIndex, cmd);
                }
                p.shadow.drawDebugOverlay(frameIndex, cmd);
                if (has2D) {
                    p.mesh2D.drawOpaque(frameIndex, p.mesh2DGeometry, cmd);
                    p.transparent2D.draw(frameIndex, p.mesh2DGeometry, p.mesh2D, p.font, cmd);
                }
                endRendering(cmd);
            }

            cmd.end();
        }

        void RenderScene::beginDepthPrepass(uint32_t frameIndex, const Command& cmd) {
            const Image& depthMap = depthMaps.images[frameIndex];
            recordImageBarrier(
                cmd.vkCommandBuffer,
                depthMap.vkImage,
                VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_UNDEFINED,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                    VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT
            );

            VkRenderingAttachmentInfo depthAttachment{};
            depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depthAttachment.imageView = depthMap.vkImageView;
            depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
            depthAttachment.clearValue.depthStencil = {1.0f, 0};

            VkRenderingInfo renderingInfo{};
            renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            renderingInfo.renderArea.offset = {0, 0};
            renderingInfo.renderArea.extent = vkExtent2D;
            renderingInfo.layerCount = 1;
            renderingInfo.pDepthAttachment = &depthAttachment;

            vkCmdBeginRendering(cmd.vkCommandBuffer, &renderingInfo);
        }

        void RenderScene::endDepthPrepass(uint32_t frameIndex, const Command& cmd) {
            vkCmdEndRendering(cmd.vkCommandBuffer);
            recordImageBarrier(
                cmd.vkCommandBuffer,
                depthMaps.images[frameIndex].vkImage,
                VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT
            );
        }

        void RenderScene::clearDepth(const Command& cmd) {
            VkClearAttachment clearAttachment{};
            clearAttachment.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            clearAttachment.clearValue.depthStencil = {1.0f, 0};

            VkClearRect clearRect{};
            clearRect.rect.offset = {0, 0};
            clearRect.rect.extent = vkExtent2D;
            clearRect.baseArrayLayer = 0;
            clearRect.layerCount = 1;

            vkCmdClearAttachments(cmd.vkCommandBuffer, 1, &clearAttachment, 1, &clearRect);
        }

        void RenderScene::beginRendering(uint32_t frameIndex, const Command& cmd, bool preserveColor, bool preserveDepth, bool resolveIfMsaa) {
            const uint32_t imageIndex = swapchain.imageIndex;
            const bool multisampled = vkSampleCountFlagBits != VK_SAMPLE_COUNT_1_BIT;
            const bool shareDepthPrepass = !multisampled && !preserveDepth;
            const VkImage colorImage = multisampled
                ? framebuffers.colorImages[imageIndex].vkImage
                : swapchain.vkImages[imageIndex];
            const VkImageView colorImageView = multisampled
                ? framebuffers.colorImages[imageIndex].vkImageView
                : swapchain.vkImageViews[imageIndex];
            const VkImage depthImage = shareDepthPrepass
                ? depthMaps.images[frameIndex].vkImage
                : framebuffers.depthImages[imageIndex].vkImage;
            const VkImageView depthImageView = shareDepthPrepass
                ? depthMaps.images[frameIndex].vkImageView
                : framebuffers.depthImages[imageIndex].vkImageView;

            VkImageMemoryBarrier attachmentBarriers[3]{};
            uint32_t attachmentBarrierCount = 0;

            if (!multisampled || resolveIfMsaa) {
                VkImageMemoryBarrier& swapchainBarrier = attachmentBarriers[attachmentBarrierCount++];
                swapchainBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                swapchainBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                swapchainBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                swapchainBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                swapchainBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                swapchainBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                swapchainBarrier.image = swapchain.vkImages[imageIndex];
                swapchainBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            }

            if (multisampled) {
                VkImageMemoryBarrier& colorBarrier = attachmentBarriers[attachmentBarrierCount++];
                colorBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                colorBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                colorBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                colorBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                colorBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                colorBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                colorBarrier.image = colorImage;
                colorBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            }

            VkImageMemoryBarrier& depthBarrier = attachmentBarriers[attachmentBarrierCount++];
            depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            depthBarrier.srcAccessMask = shareDepthPrepass ? VK_ACCESS_SHADER_READ_BIT : 0;
            depthBarrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            depthBarrier.oldLayout = shareDepthPrepass
                ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
                : VK_IMAGE_LAYOUT_UNDEFINED;
            depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            depthBarrier.image = depthImage;
            depthBarrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

            vkCmdPipelineBarrier(
                cmd.vkCommandBuffer,
                shareDepthPrepass
                    ? (VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT)
                    : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0,
                0, nullptr,
                0, nullptr,
                attachmentBarrierCount,
                attachmentBarriers
            );

            VkRenderingAttachmentInfo colorAttachment{};
            colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            colorAttachment.imageView = colorImageView;
            colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            colorAttachment.storeOp = (preserveColor || !multisampled)
                ? VK_ATTACHMENT_STORE_OP_STORE
                : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            colorAttachment.clearValue.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
            if (multisampled && resolveIfMsaa) {
                colorAttachment.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                colorAttachment.resolveImageView = swapchain.vkImageViews[imageIndex];
                colorAttachment.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            }

            VkRenderingAttachmentInfo depthAttachment{};
            depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depthAttachment.imageView = depthImageView;
            depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthAttachment.loadOp = shareDepthPrepass
                ? VK_ATTACHMENT_LOAD_OP_LOAD
                : VK_ATTACHMENT_LOAD_OP_CLEAR;
            depthAttachment.storeOp = preserveDepth
                ? VK_ATTACHMENT_STORE_OP_STORE
                : VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depthAttachment.clearValue.depthStencil = {1.0f, 0};

            VkRenderingInfo renderingInfo{};
            renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            renderingInfo.renderArea.offset = {0, 0};
            renderingInfo.renderArea.extent = vkExtent2D;
            renderingInfo.layerCount = 1;
            renderingInfo.colorAttachmentCount = 1;
            renderingInfo.pColorAttachments = &colorAttachment;
            renderingInfo.pDepthAttachment = &depthAttachment;

            vkCmdBeginRendering(cmd.vkCommandBuffer, &renderingInfo);
        }

        void RenderScene::beginCompositeRendering(const Command& cmd) {
            const uint32_t imageIndex = swapchain.imageIndex;
            const bool multisampled = vkSampleCountFlagBits != VK_SAMPLE_COUNT_1_BIT;
            const VkImage colorImage = multisampled
                ? framebuffers.colorImages[imageIndex].vkImage
                : swapchain.vkImages[imageIndex];
            const VkImageView colorImageView = multisampled
                ? framebuffers.colorImages[imageIndex].vkImageView
                : swapchain.vkImageViews[imageIndex];

            VkImageMemoryBarrier attachmentBarriers[3]{};
            uint32_t attachmentBarrierCount = 0;

            if (multisampled) {
                VkImageMemoryBarrier& swapchainBarrier = attachmentBarriers[attachmentBarrierCount++];
                swapchainBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
                swapchainBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
                swapchainBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                swapchainBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
                swapchainBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                swapchainBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                swapchainBarrier.image = swapchain.vkImages[imageIndex];
                swapchainBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            }

            VkImageMemoryBarrier& colorBarrier = attachmentBarriers[attachmentBarrierCount++];
            colorBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            colorBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            colorBarrier.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_READ_BIT |
                VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            colorBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorBarrier.newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            colorBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            colorBarrier.image = colorImage;
            colorBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

            VkImageMemoryBarrier& depthBarrier = attachmentBarriers[attachmentBarrierCount++];
            depthBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            depthBarrier.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT;
            depthBarrier.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
            depthBarrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            depthBarrier.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            depthBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            depthBarrier.image = framebuffers.depthImages[imageIndex].vkImage;
            depthBarrier.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};

            vkCmdPipelineBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT |
                    VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                0,
                0, nullptr,
                0, nullptr,
                attachmentBarrierCount,
                attachmentBarriers
            );

            VkRenderingAttachmentInfo colorAttachment{};
            colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            colorAttachment.imageView = colorImageView;
            colorAttachment.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
            colorAttachment.storeOp = multisampled
                ? VK_ATTACHMENT_STORE_OP_DONT_CARE
                : VK_ATTACHMENT_STORE_OP_STORE;
            if (multisampled) {
                colorAttachment.resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT;
                colorAttachment.resolveImageView = swapchain.vkImageViews[imageIndex];
                colorAttachment.resolveImageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            }

            VkRenderingAttachmentInfo depthAttachment{};
            depthAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
            depthAttachment.imageView = framebuffers.depthImages[imageIndex].vkImageView;
            depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
            depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
            depthAttachment.clearValue.depthStencil = {1.0f, 0};

            VkRenderingInfo renderingInfo{};
            renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
            renderingInfo.renderArea.offset = {0, 0};
            renderingInfo.renderArea.extent = vkExtent2D;
            renderingInfo.layerCount = 1;
            renderingInfo.colorAttachmentCount = 1;
            renderingInfo.pColorAttachments = &colorAttachment;
            renderingInfo.pDepthAttachment = &depthAttachment;

            vkCmdBeginRendering(cmd.vkCommandBuffer, &renderingInfo);
        }

        void RenderScene::endRendering(const Command& cmd) {
            const uint32_t imageIndex = swapchain.imageIndex;
            vkCmdEndRendering(cmd.vkCommandBuffer);

            VkImageMemoryBarrier presentBarrier{};
            presentBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            presentBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
            presentBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
            presentBarrier.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            presentBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            presentBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            presentBarrier.image = swapchain.vkImages[imageIndex];
            presentBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

            vkCmdPipelineBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                0,
                0, nullptr,
                0, nullptr,
                1, &presentBarrier
            );
        }

        void RenderScene::copyBarrier(const Command& cmd) {
            recordBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
                    VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
                    VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                    VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT |
                    VK_ACCESS_SHADER_WRITE_BIT |
                    VK_ACCESS_INDIRECT_COMMAND_READ_BIT |
                    VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT |
                    VK_ACCESS_INDEX_READ_BIT
            );
        }

        void RenderScene::transferBarrier(const Command& cmd) {
            recordBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
            );
        }

        void RenderScene::cullBarrier(const Command& cmd) {
            recordBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
                    VK_PIPELINE_STAGE_VERTEX_SHADER_BIT |
                    VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT |
                    VK_PIPELINE_STAGE_COMMAND_PREPROCESS_BIT_EXT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_INDIRECT_COMMAND_READ_BIT |
                    VK_ACCESS_SHADER_READ_BIT |
                    VK_ACCESS_COMMAND_PREPROCESS_READ_BIT_EXT
            );
        }

        void RenderScene::beginRendereringBarrier(const Command& cmd) {
            recordBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT
            );
        }

        void RenderScene::recordBarrier(
            VkCommandBuffer commandBuffer,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess) {
            VkMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            barrier.srcAccessMask = srcAccess;
            barrier.dstAccessMask = dstAccess;
            vkCmdPipelineBarrier(
                commandBuffer,
                srcStage,
                dstStage,
                0,
                1,
                &barrier,
                0,
                nullptr,
                0,
                nullptr
            );
        }

        void RenderScene::recordImageBarrier(
            VkCommandBuffer commandBuffer,
            VkImage image,
            VkImageAspectFlags aspectMask,
            VkImageLayout oldLayout,
            VkImageLayout newLayout,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess) {
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.srcAccessMask = srcAccess;
            barrier.dstAccessMask = dstAccess;
            barrier.oldLayout = oldLayout;
            barrier.newLayout = newLayout;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = image;
            barrier.subresourceRange = {aspectMask, 0, 1, 0, 1};
            vkCmdPipelineBarrier(
                commandBuffer,
                srcStage,
                dstStage,
                0,
                0, nullptr,
                0, nullptr,
                1, &barrier
            );
        }

    } // namespace Core
} // namespace Lu
