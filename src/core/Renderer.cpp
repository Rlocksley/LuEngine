#include "Renderer.hpp"
#include "Core.hpp"
#include "Constant.hpp"
#include "Channel.hpp"
#include "Swapchain.hpp"
#include "Framebuffers.hpp"
#include "DepthMaps.hpp"
#include "Exit.hpp"
#include "Texture.hpp"
#include "instance/MaterialInstance.hpp"
namespace Lu{
    namespace Core{
        Renderer::Renderer(WorldRenderBridge& renderBridge)
            : bridge(renderBridge),
            command{},
            camera(),
            transform(),
            lights(camera, transform),
            meshGeometry(
                MAX_MESH_VERTEX_BUFFER_SIZE,
                MAX_MESH_INDEX_BUFFER_SIZE,
                MAX_VERTICES_PER_MESH,
                MAX_INDICES_PER_MESH,
                MAX_MESH_INFOS
            ),
            texture(),
            mesh(camera, lights, transform, texture, meshGeometry),
            multiMesh(camera, transform, meshGeometry),
            skeletonGeometry(
                MAX_SKELETON_VERTEX_BUFFER_SIZE,
                MAX_SKELETON_INDEX_BUFFER_SIZE,
                MAX_VERTICES_PER_MESH,
                MAX_INDICES_PER_MESH,
                MAX_SKELETON_MESH_INFOS
            ),
            skeleton(camera, lights, transform, texture, skeletonGeometry),
            camera2D(),
            transform2D(),
            font(camera2D, transform2D, clip2D, texture),
            text(font),
            mesh2DGeometry(
                MAX_MESH2D_VERTEX_BUFFER_SIZE,
                MAX_MESH2D_INDEX_BUFFER_SIZE,
                MAX_VERTICES_PER_MESH_2D,
                MAX_INDICES_PER_MESH_2D,
                MAX_MESH2D_INFOS
            ),
            mesh2D(camera2D, transform2D, clip2D, texture, mesh2DGeometry),
            transparent2D(),
            oit() {
        }

        Renderer::~Renderer() {
            // run() may leave up to MAX_FRAMES_IN_FLIGHT submissions pending.
            LU_CHECK_VULKAN(vkDeviceWaitIdle(vkDevice), "Renderer::~Renderer", "vkDeviceWaitIdle")
            deletionQueue.flushAll();
        }

        void Renderer::run(FramerateMonitor& framerateMonitor) {
            while (Core::isRunning.load(std::memory_order_relaxed)) {
                // Reuse the command buffer and frame-indexed resources only
                // after this frame slot's previous submission has completed.
                command[frameIndex].waitForFence();
                deletionQueue.flush(frameIndex);
                const VkResult acquireResult = Core::getSwapchainImageIndex(frameIndex);
                if(acquireResult == VK_ERROR_OUT_OF_DATE_KHR)
                {
                    recreateSwapchain();
                    if (!Core::updateCore()) break;
                    continue;
                }
                // Poll OS/GLFW input right after VSync/acquire so input isn't aged by a full frame wait.
                if (!Core::updateCore()) {
                    break;
                }
                processEcsRequests();
                record();
                const VkResult presentResult = submit();
                framerateMonitor.recordRendererFrameAndPrint();
                frameIndex = (frameIndex + 1) % MAX_FRAMES_IN_FLIGHT;

                if(acquireResult == VK_SUBOPTIMAL_KHR || presentResult == VK_SUBOPTIMAL_KHR ||
                    presentResult == VK_ERROR_OUT_OF_DATE_KHR)
                {
                    recreateSwapchain();
                }
            }

            if(Core::isRunning.load(std::memory_order_relaxed)){
                Core::isRunning.store(false, std::memory_order_relaxed);
            }
        }

        void Renderer::recreateSwapchain() {
            Core::recreateSwapchain();
            lights.onSwapchainRecreated();
        }

        void Renderer::processEcsRequests(){
            auto vecEcsRequests = bridge.channel.drain(MAX_ECS_REQUESTS_PROCESSED_PER_FRAME);
            bool texturesChanged = false;
            for(auto& request : vecEcsRequests){
                std::visit(variant_match{
                     
                        [&](const EcsRequest::CreateTransform& req){
                            transform.createTransform(req.entity, req.transform);
                        },

                        [&](const EcsRequest::DestroyTransform& req){
                            transform.destroyTransform(req.entity);    
                        },

                        [&](const EcsRequest::CreateMeshTransform& req){
                            transform.createLocalTransform(req.entity, req.transform);
                        },

                        [&](const EcsRequest::DestroyMeshTransform& req){
                            transform.destroyLocalTransform(req.entity);
                        },
                        
                        [&](const EcsRequest::CreateMesh& req){
                            uint32_t textureIds[5]{UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};

                            for(uint32_t i = 0; i < 5; i++){
                                if(req.material.textures[i] != 0){
                                    textureIds[i] = texture.getTextureId(req.material.textures[i]);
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
                     
                            mesh.createMesh(
                                req.entity, req.pipe,
                                transform.getTransformId(req.parent),
                                transform.getLocalTransformId(req.parent),
                                meshGeometry.getGeometryInfoId(req.mesh),
                                material
                            );
                        },
                        
                        [&](const EcsRequest::DestroyMesh& req){
                            mesh.destroyMesh(req.entity);    
                        },

                        [&](EcsRequest::CreateMultiMesh& req){
                            pendingMultiMeshCreates.push_back(std::move(req));
                        },

                        [&](const EcsRequest::DestroyMultiMesh& req){
                            multiMesh.destroyMultiMesh(req.entity);
                        },

                        [&](const EcsRequest::CreateLight& req){
                            lights.createLight(
                                req.entity, 
                                req.light, 
                                transform.getTransformId(req.parent)
                            );
                        },

                        [&](const EcsRequest::DestroyLight& req){
                            lights.destroyLight(req.entity);
                        },
                        
                        [&](const EcsRequest::CreateSkeleton& req){
                            skeleton.createSkeleton(req.entity, req.asset);
                        },

                        [&](const EcsRequest::DestroySkeleton& req){
                            skeleton.destroySkeleton(req.entity);
                        },

                        [&](const EcsRequest::CreateSkeletonMesh& req){
                            uint32_t textureIds[5]{UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX,UINT32_MAX};
                            for(uint32_t i = 0; i < 5; i++){
                                if(req.material.textures[i] != 0){
                                    textureIds[i] = texture.getTextureId(req.material.textures[i]);
                                }
                            }
                            Material material(textureIds, req.material.albedo, req.material.ambient,
                                req.material.emission, req.material.roughness, req.material.metallic);
                            skeleton.createSkeletonMesh(
                                req.entity, req.parent, req.pipe,
                                transform.getTransformId(req.parent),
                                transform.getLocalTransformId(req.parent),
                                skeletonGeometry.getGeometryInfoId(req.mesh),
                                material, req.nodeIndex
                            );
                        },

                        [&](const EcsRequest::DestroySkeletonMesh& req){
                            skeleton.destroySkeletonMesh(req.entity);
                        },

                        [&](const EcsRequest::UpdateCamera& req){
                            camera.update(req);
                        },

                        [&](const EcsRequest::UpdateCamera2D& req){
                            camera2D.update(req);
                        },

                        [&](const EcsRequest::CreateTransform2D& req){
                            transform2D.createTransform2D(req.entity, req.transform);
                        },

                        [&](const EcsRequest::UpdateTransform2D& req){
                            transform2D.updateTransform2D(req.entity, req.transform);
                        },

                        [&](const EcsRequest::DestroyTransform2D& req){
                            transform2D.destroyTransform2D(req.entity);
                        },

                        [&](const EcsRequest::CreateClip2D& req){ clip2D.createClip2D(req.entity, req.clip); },
                        [&](const EcsRequest::DestroyClip2D& req){ clip2D.destroyClip2D(req.entity); },

                        [&](const EcsRequest::CreateText& req){
                            text.createText(
                                req.entity,
                                transform2D.getTransform2DId(req.parent),
                                font.getFontId(req.font),
                                font.getFontPipeId(req.pipe),
                                req.text, req.color, req.size, req.lineSpacing, req.align, req.maxWidth,
                                req.clip != 0 ? clip2D.getClip2DId(req.clip) : UINT32_MAX
                            );
                        },

                        [&](const EcsRequest::DestroyText& req){
                            text.destroyText(req.entity);
                        },

                        [&](const EcsRequest::CreateMesh2D& req){
                            mesh2D.createMesh2D(
                                req.entity, req.pipe,
                                transform2D.getTransform2DId(req.parent),
                                mesh2DGeometry.getGeometryInfoId(req.mesh),
                                req.texture != 0 ? texture.getTextureId(req.texture) : UINT32_MAX,
                                req.color, req.uvRect, req.params,
                                req.clip != 0 ? clip2D.getClip2DId(req.clip) : UINT32_MAX,
                                req.extra
                            );
                        },

                        [&](const EcsRequest::DestroyMesh2D& req){
                            mesh2D.destroyMesh2D(req.entity);
                        },

                        // ---- Resource Registration & Unregistration ----------------
                        [&](const EcsRequest::RegisterMeshGeometry& req){
                            meshGeometry.addGeometry(req.entity, req.vertices, req.indices);
                        },
                        [&](const EcsRequest::UnregisterMeshGeometry& req){
                            meshGeometry.removeGeometry(req.entity);
                        },
                        [&](const EcsRequest::RegisterMesh2DGeometry& req){
                            mesh2DGeometry.addGeometry(req.entity, req.vertices, req.indices);
                        },
                        [&](const EcsRequest::UnregisterMesh2DGeometry& req){
                            mesh2DGeometry.removeGeometry(req.entity);
                        },
                        [&](const EcsRequest::RegisterSkeletonGeometry& req){
                            skeletonGeometry.addGeometry(req.entity, req.vertices, req.indices);
                        },
                        [&](const EcsRequest::UnregisterSkeletonGeometry& req){
                            skeletonGeometry.removeGeometry(req.entity);
                        },
                        [&](const EcsRequest::RegisterSkeletonAsset& req){
                            skeleton.createSkeletonAsset(req.entity, req.asset);
                        },
                        [&](const EcsRequest::UnregisterSkeletonAsset& req){
                            skeleton.destroySkeletonAsset(req.entity);
                        },
                        [&](EcsRequest::RegisterTexture& req){
                            texture.createTexture(req.entity, std::move(req.texture));
                            texturesChanged = true;
                        },
                        [&](const EcsRequest::UnregisterTexture& req){
                            if (texture.destroyTexture(req.entity, frameIndex, deletionQueue)) {
                                texturesChanged = true;
                            }
                        },
                        [&](EcsRequest::RegisterFont& req){
                            font.createFont(req.fontEntity, req.atlasEntity, std::move(req.atlas), req.debugName, texture);
                            texturesChanged = true;
                        },
                        [&](const EcsRequest::UnregisterFont& req){
                            if (font.destroyFont(req.fontEntity, req.atlasEntity, texture, frameIndex, deletionQueue)) {
                                texturesChanged = true;
                            }
                        },
                        [&](const EcsRequest::RegisterMeshPipe& req){
                            mesh.createMeshPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::RegisterTransparentMeshPipe& req){
                            mesh.createTransparentMeshPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::UnregisterMeshPipe& req){
                            mesh.destroyMeshPipeline(req.entity, frameIndex, deletionQueue);
                        },
                        [&](const EcsRequest::RegisterSkeletonPipe& req){
                            skeleton.createSkeletonPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::RegisterTransparentSkeletonPipe& req){
                            skeleton.createTransparentSkeletonPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::UnregisterSkeletonPipe& req){
                            skeleton.destroySkeletonPipeline(req.entity, frameIndex, deletionQueue);
                        },
                        [&](const EcsRequest::RegisterMultiMeshPipe& req){
                            multiMesh.createGraphicsPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::RegisterTransparentMultiMeshPipe& req){
                            multiMesh.createTransparentGraphicsPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::UnregisterMultiMeshPipe& req){
                            multiMesh.destroyGraphicsPipeline(req.entity, frameIndex, deletionQueue);
                        },
                        [&](const EcsRequest::RegisterMultiMeshComputePipe& req){
                            multiMesh.createComputePipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::UnregisterMultiMeshComputePipe& req){
                            multiMesh.destroyComputePipeline(req.entity, frameIndex, deletionQueue);
                        },
                        [&](const EcsRequest::RegisterMesh2DPipe& req){
                            mesh2D.createMesh2DPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::RegisterTransparentMesh2DPipe& req){
                            mesh2D.createTransparentMesh2DPipeline(req.entity, req.config);
                        },
                        [&](const EcsRequest::UnregisterMesh2DPipe& req){
                            mesh2D.destroyMesh2DPipeline(req.entity, frameIndex, deletionQueue);
                        },
                        [&](const EcsRequest::RegisterFontPipe& req){
                            const FontPipeId pipeId = font.createFontPipe(req.entity, req.config);
                            text.setPipeCapacity(pipeId, req.config.capacity);
                        },
                        [&](const EcsRequest::UnregisterFontPipe& req){
                            font.destroyFontPipe(req.entity, frameIndex, deletionQueue);
                        },
                        [&](const EcsRequest::LoadingBarrier&){
                            // Handled by RenderScene barrier tracking in Phase 5/6.
                        }

                    }, 
                    request
                );
            }

            if (texturesChanged) {
                mesh.updateDescriptorSetWrites();
                skeleton.updateDescriptorSetWrites();
                font.updateDescriptorSetWrites();
                mesh2D.updateDescriptorSetWrites();
            }

            if(!pendingMultiMeshCreates.empty()){
                EcsRequest::CreateMultiMesh request = std::move(pendingMultiMeshCreates.front());
                pendingMultiMeshCreates.pop_front();
                multiMesh.createMultiMesh(
                    request.entity,
                    request.computePipe,
                    request.pipe,
                    transform.getTransformId(request.parent),
                    meshGeometry.getGeometryInfoId(request.mesh),
                    request.instances,
                    request.cullSphere
                );
            }

            // Apply the latest dynamic transforms after lifecycle requests have
            // established or removed entity-to-transform ID mappings.
            transform.updateTransforms(bridge.transformTripleBuffer, bridge.meshTransformTripleBuffer);
            transform2D.updateTransforms(bridge.transform2DTripleBuffer);

            // Latest animated skeleton poses (triple buffer) -> staging buffer of this frame
            skeleton.updatePoses(frameIndex, bridge.skeletonPoseTripleBuffer);

            //Writes the Dirty Elements to the InstanceBuffer
            transform.collectDirty(frameIndex);
            mesh.collectDirty(frameIndex);
            multiMesh.collectDirty(frameIndex);
            skeleton.collectDirty(frameIndex);
            transform2D.collectDirty(frameIndex);
            clip2D.collectDirty(frameIndex);
            text.collectDirty(frameIndex);
            mesh2D.collectDirty(frameIndex);
        }

        void Renderer::record(){
            const auto& cmd = command[frameIndex];

            //begin command buffer recording
            cmd.begin();


            //Copy To GPU
            meshGeometry.copy(frameIndex, cmd);
            mesh2DGeometry.copy(frameIndex, cmd);
            texture.copy(frameIndex, cmd);
            camera.copy(frameIndex, cmd);
            transform.copy(frameIndex, cmd);
            lights.copy(frameIndex, cmd);
            mesh.copy(frameIndex, cmd);
            multiMesh.copy(frameIndex, cmd);
            skeletonGeometry.copy(frameIndex, cmd);
            skeleton.copy(frameIndex, cmd);
            const Camera2D cam2D = camera2D.copy(frameIndex, cmd);
            transform2D.copy(frameIndex, cmd);
            clip2D.copy(frameIndex, cmd);
            text.copy(frameIndex, cmd);
            mesh2D.copy(frameIndex, cmd);
            transparent2D.prepare(frameIndex, cam2D, transform2D, mesh2DGeometry, mesh2D, text);
            transparent2D.copy(frameIndex, cmd);

            //Pipeline Barrier
            copyBarrier(cmd);

            //Transfer 
            //InstanceBuffer Elements (Type,Id) 
            //to Buffer Elements (Type) 
            //via compute shader
            transform.transfer(frameIndex, cmd);
            mesh.transfer(frameIndex, cmd);
            multiMesh.transfer(frameIndex, cmd);
            skeleton.transfer(frameIndex, cmd);   // poses -> SkeletonBuffer
            transform2D.transfer(frameIndex, cmd);
            clip2D.transfer(frameIndex, cmd);
            text.transfer(frameIndex, cmd);       // glyph instances -> FontBuffer
            mesh2D.transfer(frameIndex, cmd);

            //Pipeline Barrier
            transferBarrier(cmd);

            //Mesh Culling
            mesh.cull(frameIndex, cmd);
            multiMesh.cull(frameIndex, cmd);
            skeleton.cull(frameIndex, cmd);
            mesh2D.cull(frameIndex, cmd);         // opaque 2D meshes; transparent 2D + text are Z-sorted in transparent2D

            //Pipeline Barrier
            cullBarrier(cmd);

            //move transforms/change materials of 
            //multimesh meshinstances via compute shader
            multiMesh.move(frameIndex, cmd);

            //Pipeline Barrier
            cullBarrier(cmd);

            // Render mesh depth for tile light culling.
            beginDepthPrepass(cmd);
            mesh.depth(frameIndex, meshGeometry, cmd);
            skeleton.depth(frameIndex, skeletonGeometry, cmd);
            endDepthPrepass(cmd);

            // Cull lights against the depth prepass.
            lights.cull(frameIndex, cmd);

            beginRendereringBarrier(cmd);

            const bool hasTransparent3D =
                mesh.hasTransparentPipelines() ||
                multiMesh.hasTransparentPipelines() ||
                skeleton.hasTransparentPipelines();
            const bool has2D = mesh2D.hasOpaqueMeshes() || transparent2D.hasDraws(frameIndex);

            if (!hasTransparent3D) {
                // Single-pass rendering when no transparent 3D pipelines are registered.
                beginRendering(cmd, false, false, true);

                mesh.drawOpaque(frameIndex, meshGeometry, cmd);
                multiMesh.drawOpaque(frameIndex, meshGeometry, cmd);
                skeleton.drawOpaque(frameIndex, skeletonGeometry, cmd);

                // 2D (opaque Mesh2D Pass 1 -> Z-sorted transparent Mesh2D + Font Pass 2):
                // the 3D scene is complete, so clear the depth image.
                if (has2D) {
                    clearDepth(cmd);
                    mesh2D.drawOpaque(frameIndex, mesh2DGeometry, cmd);
                    transparent2D.draw(frameIndex, mesh2DGeometry, mesh2D, font, cmd);
                }

                endRendering(cmd);
            } else {
                oit.ensureTargets();

                // Pass 1: Opaque 3D geometry (preserve color + depth for WBOIT & composite)
                beginRendering(cmd, true, true, false);
                mesh.drawOpaque(frameIndex, meshGeometry, cmd);
                multiMesh.drawOpaque(frameIndex, meshGeometry, cmd);
                skeleton.drawOpaque(frameIndex, skeletonGeometry, cmd);
                vkCmdEndRendering(cmd.vkCommandBuffer);

                // Pass 2: WBOIT transparent 3D accumulation (depth tested against opaque depth)
                const uint32_t imageIndex = swapchain.imageIndex;
                oit.beginAccumulation(
                    frameIndex,
                    cmd,
                    framebuffers.depthImages[imageIndex].vkImage,
                    framebuffers.depthImages[imageIndex].vkImageView
                );
                mesh.drawTransparent(frameIndex, meshGeometry, cmd);
                multiMesh.drawTransparent(frameIndex, meshGeometry, cmd);
                skeleton.drawTransparent(frameIndex, skeletonGeometry, cmd);
                oit.endAccumulation(frameIndex, cmd);

                // Pass 3: WBOIT composite onto preserved color + 2D + final MSAA resolve
                beginCompositeRendering(cmd);
                oit.composite(frameIndex, cmd);
                if (has2D) {
                    mesh2D.drawOpaque(frameIndex, mesh2DGeometry, cmd);
                    transparent2D.draw(frameIndex, mesh2DGeometry, mesh2D, font, cmd);
                }
                endRendering(cmd);
            }

            //end command buffer recording
            cmd.end();
        }

        void Renderer::beginDepthPrepass(const Command& cmd) const {
            const Image& depthMap = depthMaps.images[frameIndex];

            // The depth is cleared, so the old contents (and layout) of this frame slot are
            // irrelevant. Its last use was MAX_FRAMES_IN_FLIGHT frames ago and has completed
            // (Command::waitForFence in run()), so there is no hazard to synchronize with:
            // this is only the layout transition, which doesn't wait for any previous work.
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

        void Renderer::clearDepth(const Command& cmd) {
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

        void Renderer::endDepthPrepass(const Command& cmd) const {
            vkCmdEndRendering(cmd.vkCommandBuffer);

            // Depth writes of the prepass -> read by the light culling compute shader (same frame).
            recordImageBarrier(
                cmd.vkCommandBuffer,
                depthMaps.images[frameIndex].vkImage,
                VK_IMAGE_ASPECT_DEPTH_BIT,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT
            );
        }

        VkResult Renderer::submit(){
            const auto& cmd = command[frameIndex];

            cmd.submitGraphics(frameIndex);
            return cmd.presentGraphics();
        }


        void Renderer::beginRendering(const Command& cmd, bool preserveColor, bool preserveDepth, bool resolveIfMsaa){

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
                VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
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
            depthAttachment.imageView = framebuffers.depthImages[imageIndex].vkImageView;
            depthAttachment.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
            depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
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

        void Renderer::beginCompositeRendering(const Command& cmd){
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

        void Renderer::endRendering(const Command& cmd){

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

        void Renderer::copyBarrier(const Command& cmd) {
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

        void Renderer::transferBarrier(const Command& cmd) {
            recordBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
            );
        }


        void Renderer::cullBarrier(const Command& cmd) {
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

        void Renderer::beginRendereringBarrier(const Command& cmd) {
            recordBarrier(
                cmd.vkCommandBuffer,
                VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                VK_ACCESS_SHADER_WRITE_BIT,
                VK_ACCESS_SHADER_READ_BIT
            );
        }

        void Renderer::recordBarrier(
            VkCommandBuffer commandBuffer,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess
        ) {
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

        void Renderer::recordImageBarrier(
            VkCommandBuffer commandBuffer,
            VkImage image,
            VkImageAspectFlags aspectMask,
            VkImageLayout oldLayout,
            VkImageLayout newLayout,
            VkPipelineStageFlags srcStage,
            VkPipelineStageFlags dstStage,
            VkAccessFlags srcAccess,
            VkAccessFlags dstAccess
        ) {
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
    }
}
