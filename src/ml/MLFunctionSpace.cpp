#include "MLFunctionSpace.hpp"

#include <algorithm>
#include <cstring>

namespace Lu::ML {

    // =========================================================================
    // FunctionSpace & FunctionSpaceFunctor
    // =========================================================================

    FunctionSpace::FunctionSpace(
        ComputationalGraphArchitecture architecture,
        CompiledSchedule schedule,
        std::vector<WaveBarrierPlan> barrierPlans,
        ParameterSpace parameterSpace,
        std::vector<CompiledOperatorPipeline> pipelines)
        : architecture_(std::move(architecture))
        , schedule_(std::move(schedule))
        , barrierPlans_(std::move(barrierPlans))
        , parameterSpace_(std::move(parameterSpace))
        , pipelines_(std::move(pipelines)) {}

    FunctionSpace::~FunctionSpace() {
        for (auto& p : pipelines_) {
            p.destroy();
        }
    }

    std::shared_ptr<FunctionSpace> FunctionSpaceFunctor::realize(const ComputationalGraphArchitecture& arch) {
        CompiledSchedule sched = arch.compileSchedule();
        std::vector<WaveBarrierPlan> barriers = BarrierPlanner::buildPlan(arch, sched);
        ParameterSpace paramSpace = arch.buildParameterSpace();

        std::vector<CompiledOperatorPipeline> pipelines;
        pipelines.reserve(arch.nodes().size());
        for (const auto& node : arch.nodes()) {
            if (node.op->isZeroCopyView()) {
                pipelines.push_back(CompiledOperatorPipeline{});
            } else {
                pipelines.push_back(CompileOperatorPipeline(*node.op));
            }
        }

        return std::make_shared<FunctionSpace>(
            arch, std::move(sched), std::move(barriers), std::move(paramSpace), std::move(pipelines));
    }

    // =========================================================================
    // FunctionPoint
    // =========================================================================

    FunctionPoint::FunctionPoint(std::shared_ptr<FunctionSpace> space, uint32_t maxBatchSize)
        : space_(std::move(space))
        , maxBatchSize_(maxBatchSize > 0 ? maxBatchSize : 1u) {
        LU_ASSERT(space_ != nullptr, "FunctionPoint", "FunctionPoint", "FunctionSpace cannot be null.");
        allocateTensors();
        createImageDescriptors();
    }

    FunctionPoint::~FunctionPoint() {
        if (descriptorPool_ != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(Core::vkDevice, descriptorPool_, nullptr);
            descriptorPool_ = VK_NULL_HANDLE;
        }
    }

    void FunctionPoint::allocateTensors() {
        const auto& arch = space_->architecture();
        const auto& sched = space_->schedule();
        const auto& paramSpace = space_->parameterSpace();

        // 1. Flat contiguous parameter buffer theta in R^P
        if (paramSpace.totalBytes > 0) {
            const uint32_t byteCount = static_cast<uint32_t>(paramSpace.totalBytes);
            parameterBuffer_ = BufferTensor(TensorShape::contiguous({byteCount}), DType::U8Norm);
        }

        // 2. Pooled transient BufferND slots (sized to the max byte requirement of all tensors in each slot)
        std::vector<VkDeviceSize> slotMaxBytes(sched.numTransientPoolSlots, 0);
        const auto& tensors = arch.tensors();
        for (TensorId tid = 0; tid < static_cast<TensorId>(tensors.size()); ++tid) {
            const uint32_t slot = sched.transientPoolSlot[tid];
            if (slot != UINT32_MAX) {
                const VkDeviceSize bytes = tensors[tid].concreteShape(maxBatchSize_).byteSize(tensors[tid].dtype);
                slotMaxBytes[slot] = std::max(slotMaxBytes[slot], bytes);
            }
        }
        transientPoolBuffers_.resize(sched.numTransientPoolSlots);
        for (uint32_t s = 0; s < sched.numTransientPoolSlots; ++s) {
            const VkDeviceSize sz = std::max<VkDeviceSize>(slotMaxBytes[s], 16);
            transientPoolBuffers_[s] = BufferTensor(TensorShape::contiguous({static_cast<uint32_t>(sz)}), DType::U8Norm);
        }

        // 3. Dedicated Input / Output / State buffers and all ImageTensors
        for (TensorId tid = 0; tid < static_cast<TensorId>(tensors.size()); ++tid) {
            if (sched.aliasOf[tid] != kInvalidTensorId) {
                continue; // zero-copy view shares root tensor's storage
            }
            const auto& desc = tensors[tid];
            if (desc.role == TensorRole::Parameter) {
                continue; // lives in parameterBuffer_
            }
            if (desc.storageKind == TensorStorageKind::BufferND) {
                if (sched.transientPoolSlot[tid] != UINT32_MAX) {
                    continue; // lives in transientPoolBuffers_
                }
                const TensorShape fullShape = desc.concreteShape(maxBatchSize_);
                dedicatedBuffers_.emplace(tid, BufferTensor(fullShape, desc.dtype));
            } else {
                const VkFormat fmt = (desc.imageFormat != VK_FORMAT_UNDEFINED)
                    ? desc.imageFormat
                    : dtypeDefaultVkFormat(desc.dtype, 1);
                if (desc.storageKind == TensorStorageKind::Image1D) {
                    const uint32_t w = desc.sampleShape.dims[0];
                    imageTensors_.emplace(tid, ImageTensor::create1D(w, fmt, desc.dtype));
                } else if (desc.storageKind == TensorStorageKind::Image2D) {
                    const uint32_t h = desc.sampleShape.dims[0];
                    const uint32_t w = (desc.sampleShape.rank >= 2) ? desc.sampleShape.dims[1] : desc.sampleShape.dims[0];
                    imageTensors_.emplace(tid, ImageTensor::create2D(w, h, fmt, desc.dtype));
                } else if (desc.storageKind == TensorStorageKind::Image3D) {
                    const uint32_t d = desc.sampleShape.dims[0];
                    const uint32_t h = (desc.sampleShape.rank >= 2) ? desc.sampleShape.dims[1] : 1u;
                    const uint32_t w = (desc.sampleShape.rank >= 3) ? desc.sampleShape.dims[2] : 1u;
                    imageTensors_.emplace(tid, ImageTensor::create3D(w, h, d, fmt, desc.dtype));
                } else if (desc.storageKind == TensorStorageKind::Image2DArray) {
                    const uint32_t layers = (desc.batchMode == BatchAxisMode::SampleBatched)
                        ? maxBatchSize_
                        : desc.sampleShape.dims[0];
                    const uint32_t h = (desc.batchMode == BatchAxisMode::SampleBatched)
                        ? desc.sampleShape.dims[0]
                        : ((desc.sampleShape.rank >= 2) ? desc.sampleShape.dims[1] : 1u);
                    const uint32_t w = (desc.batchMode == BatchAxisMode::SampleBatched)
                        ? ((desc.sampleShape.rank >= 2) ? desc.sampleShape.dims[1] : desc.sampleShape.dims[0])
                        : ((desc.sampleShape.rank >= 3) ? desc.sampleShape.dims[2] : 1u);
                    imageTensors_.emplace(tid, ImageTensor::create2DArray(w, h, layers, fmt, desc.dtype));
                }
            }
        }
    }

    void FunctionPoint::createImageDescriptors() {
        const auto& nodes = space_->architecture().nodes();
        const auto& tensors = space_->architecture().tensors();
        nodeDescriptorSets_.assign(nodes.size(), VK_NULL_HANDLE);

        uint32_t totalImageSets = 0;
        uint32_t totalStorageImages = 0;
        for (const auto& node : nodes) {
            const uint32_t imgCount = space_->pipelineForNode(node.id).storageImageBindingCount;
            if (imgCount > 0) {
                totalImageSets++;
                totalStorageImages += imgCount;
            }
        }
        if (totalImageSets == 0) return;

        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, totalStorageImages};
        VkDescriptorPoolCreateInfo poolInfo{};
        poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        poolInfo.maxSets = totalImageSets;
        poolInfo.poolSizeCount = 1;
        poolInfo.pPoolSizes = &poolSize;
        LU_CHECK_VULKAN(
            vkCreateDescriptorPool(Core::vkDevice, &poolInfo, nullptr, &descriptorPool_),
            "FunctionPoint", "vkCreateDescriptorPool");

        for (const auto& node : nodes) {
            const auto& pipe = space_->pipelineForNode(node.id);
            if (pipe.storageImageBindingCount == 0) continue;

            VkDescriptorSetAllocateInfo allocInfo{};
            allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            allocInfo.descriptorPool = descriptorPool_;
            allocInfo.descriptorSetCount = 1;
            allocInfo.pSetLayouts = &pipe.descriptorSetLayout;
            LU_CHECK_VULKAN(
                vkAllocateDescriptorSets(Core::vkDevice, &allocInfo, &nodeDescriptorSets_[node.id]),
                "FunctionPoint", "vkAllocateDescriptorSets");

            // Bind all image inputs followed by all image outputs in order [0 .. storageImageBindingCount-1].
            std::vector<VkDescriptorImageInfo> imgInfos;
            std::vector<VkWriteDescriptorSet> writes;
            auto bindImg = [&](TensorId tid) {
                if (tensors[tid].storageKind == TensorStorageKind::BufferND) return;
                auto it = imageTensors_.find(tid);
                LU_ASSERT(it != imageTensors_.end(), "FunctionPoint", "createImageDescriptors", "Missing ImageTensor.");
                VkDescriptorImageInfo info{};
                info.imageView = it->second.vkImageView();
                info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
                imgInfos.push_back(info);
            };
            for (TensorId tid : node.inputs) bindImg(tid);
            for (TensorId tid : node.outputs) bindImg(tid);

            LU_ASSERT(imgInfos.size() == pipe.storageImageBindingCount,
                "FunctionPoint", "createImageDescriptors",
                "Mismatch between operator storageImageBindingCount and connected ImageTensors.");

            writes.resize(imgInfos.size());
            for (size_t i = 0; i < imgInfos.size(); ++i) {
                writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                writes[i].dstSet = nodeDescriptorSets_[node.id];
                writes[i].dstBinding = static_cast<uint32_t>(i);
                writes[i].descriptorCount = 1;
                writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                writes[i].pImageInfo = &imgInfos[i];
            }
            vkUpdateDescriptorSets(Core::vkDevice, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
        }
    }

    BufferTensor* FunctionPoint::bufferTensor(TensorId id) noexcept {
        if (id < space_->schedule().aliasOf.size() && space_->schedule().aliasOf[id] != kInvalidTensorId) {
            id = space_->schedule().aliasOf[id];
        }
        auto it = dedicatedBuffers_.find(id);
        return (it != dedicatedBuffers_.end()) ? &it->second : nullptr;
    }

    const BufferTensor* FunctionPoint::bufferTensor(TensorId id) const noexcept {
        if (id < space_->schedule().aliasOf.size() && space_->schedule().aliasOf[id] != kInvalidTensorId) {
            id = space_->schedule().aliasOf[id];
        }
        auto it = dedicatedBuffers_.find(id);
        return (it != dedicatedBuffers_.end()) ? &it->second : nullptr;
    }

    ImageTensor* FunctionPoint::imageTensor(TensorId id) noexcept {
        auto it = imageTensors_.find(id);
        return (it != imageTensors_.end()) ? &it->second : nullptr;
    }

    const ImageTensor* FunctionPoint::imageTensor(TensorId id) const noexcept {
        auto it = imageTensors_.find(id);
        return (it != imageTensors_.end()) ? &it->second : nullptr;
    }

    TensorView FunctionPoint::resolveTensorView(TensorId id, uint32_t activeBatchSize) const {
        const auto& arch = space_->architecture();
        const auto& desc = arch.tensors()[id];

        if (id < space_->schedule().aliasOf.size() && space_->schedule().aliasOf[id] != kInvalidTensorId) {
            TensorView v = resolveTensorView(space_->schedule().aliasOf[id], activeBatchSize);
            v.shape = desc.concreteShape(activeBatchSize);
            v.byteSize = v.shape.byteSize(desc.dtype);
            return v;
        }

        if (desc.role == TensorRole::Parameter) {
            const auto* slice = space_->parameterSpace().find(desc.name);
            LU_ASSERT(slice != nullptr, "FunctionPoint", "resolveTensorView", "Parameter slice not found.");
            TensorView v{};
            v.storageKind = TensorStorageKind::BufferND;
            v.dtype = slice->dtype;
            v.shape = slice->shape;
            v.vkBuffer = parameterBuffer_.vkBuffer();
            v.deviceAddress = parameterBuffer_.deviceAddress() + slice->byteOffset;
            v.byteOffset = slice->byteOffset;
            v.byteSize = slice->byteSize;
            return v;
        }

        if (desc.storageKind != TensorStorageKind::BufferND) {
            auto it = imageTensors_.find(id);
            LU_ASSERT(it != imageTensors_.end(), "FunctionPoint", "resolveTensorView", "ImageTensor missing.");
            return it->second.view();
        }

        const uint32_t slot = space_->schedule().transientPoolSlot[id];
        const TensorShape activeShape = desc.concreteShape(activeBatchSize);
        if (slot != UINT32_MAX) {
            const auto& buf = transientPoolBuffers_[slot];
            TensorView v{};
            v.storageKind = TensorStorageKind::BufferND;
            v.dtype = desc.dtype;
            v.shape = activeShape;
            v.vkBuffer = buf.vkBuffer();
            v.deviceAddress = buf.deviceAddress();
            v.byteOffset = 0;
            v.byteSize = activeShape.byteSize(desc.dtype);
            return v;
        }

        auto it = dedicatedBuffers_.find(id);
        LU_ASSERT(it != dedicatedBuffers_.end(), "FunctionPoint", "resolveTensorView", "Dedicated BufferTensor missing.");
        TensorView v = it->second.view();
        v.shape = activeShape;
        v.byteSize = activeShape.byteSize(desc.dtype);
        return v;
    }

    void FunctionPoint::recordExecute(VkCommandBuffer cmd, const ExecutionContext& ctx) {
        LU_ASSERT(ctx.activeBatchSize >= 1 && ctx.activeBatchSize <= maxBatchSize_,
            "FunctionPoint", "recordExecute", "activeBatchSize out of [1, maxBatchSize] range.");

        const auto& arch = space_->architecture();
        const auto& sched = space_->schedule();
        const auto& plans = space_->barrierPlans();
        const auto& nodes = arch.nodes();

        std::array<uint8_t, 256> pushConstantScratch{};

        for (size_t w = 0; w < sched.waves.size(); ++w) {
            const auto& plan = plans[w];
            if (plan.needsComputeToComputeBarrier) {
                BarrierPlanner::recordComputeBarrier(cmd);
            }

            // Ensure any ImageTensors touched in this wave are in VK_IMAGE_LAYOUT_GENERAL.
            for (TensorId imgId : plan.imageTensorsToGeneralBeforeWave) {
                if (auto* img = imageTensor(imgId)) {
                    if (img->currentLayout() != VK_IMAGE_LAYOUT_GENERAL) {
                        img->recordLayoutTransition(
                            cmd,
                            VK_IMAGE_LAYOUT_GENERAL,
                            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT,
                            VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                            VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                            VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT);
                    }
                }
            }

            for (NodeId nid : sched.waves[w]) {
                const auto& node = nodes[nid];
                if (node.op->isZeroCopyView()) {
                    continue; // pure BDA metadata view: zero GPU dispatch cost
                }
                const auto& pipe = space_->pipelineForNode(nid);

                std::vector<TensorView> inViews, paramViews, outViews;
                inViews.reserve(node.inputs.size());
                paramViews.reserve(node.params.size());
                outViews.reserve(node.outputs.size());
                for (TensorId tid : node.inputs) inViews.push_back(resolveTensorView(tid, ctx.activeBatchSize));
                for (TensorId tid : node.params) paramViews.push_back(resolveTensorView(tid, ctx.activeBatchSize));
                for (TensorId tid : node.outputs) outViews.push_back(resolveTensorView(tid, ctx.activeBatchSize));

                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipe.pipeline);
                if (nodeDescriptorSets_[nid] != VK_NULL_HANDLE) {
                    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
                                            pipe.pipelineLayout, 0, 1, &nodeDescriptorSets_[nid], 0, nullptr);
                }

                const uint32_t pcSize = node.op->pushConstantSize();
                if (pcSize > 0) {
                    LU_ASSERT(pcSize <= pushConstantScratch.size(),
                        "FunctionPoint", "recordExecute", "Push constant size exceeds 256-byte scratch buffer.");
                    std::memset(pushConstantScratch.data(), 0, pcSize);
                    node.op->writePushConstants(ctx, inViews, paramViews, outViews, pushConstantScratch.data());
                    vkCmdPushConstants(cmd, pipe.pipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT,
                                       0, pcSize, pushConstantScratch.data());
                }

                const DispatchGrid grid = node.op->computeWorkgroups(ctx, inViews, paramViews, outViews);
                vkCmdDispatch(cmd, grid.x, grid.y, grid.z);
            }

            // Transition output ImageTensors to SHADER_READ_ONLY_OPTIMAL after the final wave so UI/3D can sample them zero-copy.
            for (TensorId imgId : plan.outputImagesToShaderReadAfterGraph) {
                if (auto* img = imageTensor(imgId)) {
                    img->recordLayoutTransition(
                        cmd,
                        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                        VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,
                        VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT,
                        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                }
            }
        }
    }

} // namespace Lu::ML
