#include "MLAdjoint.hpp"
#include "Command.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <unordered_map>

namespace Lu::ML {

    // =========================================================================
    // AdjointGraphBuilder
    // =========================================================================

    TrainingGraphDesc AdjointGraphBuilder::buildTrainingGraph(
        const ComputationalGraphArchitecture& forwardArch,
        LossKind lossKind) {
        LU_ASSERT(!forwardArch.inputIds().empty() && !forwardArch.outputIds().empty(),
            "AdjointGraphBuilder", "buildTrainingGraph",
            "Forward graph must have at least one input and one output.");

        TrainingGraphDesc desc{};
        desc.lossKind = lossKind;
        desc.trainArch = ComputationalGraphArchitecture(forwardArch.name() + "_TrainAdjoint");

        // Map forward TensorId -> trainArch TensorId
        std::unordered_map<TensorId, TensorId> fwdToTrain;

        // 1. Copy Inputs, Parameters, and States
        for (TensorId tid : forwardArch.inputIds()) {
            const auto& t = forwardArch.tensors()[tid];
            fwdToTrain[tid] = desc.trainArch.addInput(
                t.name, t.sampleShape, t.dtype, t.storageKind, t.imageFormat, t.batchMode);
        }
        for (TensorId pid : forwardArch.parameterIds()) {
            const auto& t = forwardArch.tensors()[pid];
            fwdToTrain[pid] = desc.trainArch.addParameter(t.name, t.sampleShape, t.dtype);
        }
        for (TensorId sid : forwardArch.stateIds()) {
            const auto& t = forwardArch.tensors()[sid];
            fwdToTrain[sid] = desc.trainArch.addState(
                t.name, t.sampleShape, t.dtype, t.storageKind, t.imageFormat, t.batchMode);
        }

        // 2. Replay forward nodes in topological wave order
        const CompiledSchedule fwdSched = forwardArch.compileSchedule();
        std::vector<NodeId> topoNodes;
        for (const auto& wave : fwdSched.waves) {
            for (NodeId nid : wave) topoNodes.push_back(nid);
        }

        struct ReplayRecord {
            const GraphNodeDesc* fwdNode{nullptr};
            std::vector<TensorId> trainInputs{};
            std::vector<TensorId> trainParams{};
            std::vector<TensorId> trainOutputs{};
        };
        std::vector<ReplayRecord> replay;
        replay.reserve(topoNodes.size());

        for (NodeId nid : topoNodes) {
            const auto& fn = forwardArch.nodes()[nid];
            ReplayRecord rec{};
            rec.fwdNode = &fn;
            for (TensorId inId : fn.inputs)  rec.trainInputs.push_back(fwdToTrain.at(inId));
            for (TensorId pId  : fn.params)  rec.trainParams.push_back(fwdToTrain.at(pId));
            rec.trainOutputs = desc.trainArch.addNode(fn.name, fn.op, rec.trainInputs, rec.trainParams);
            LU_ASSERT(rec.trainOutputs.size() == fn.outputs.size(),
                "AdjointGraphBuilder", "buildTrainingGraph", "Forward replay output count mismatch.");
            for (size_t i = 0; i < fn.outputs.size(); ++i) {
                fwdToTrain[fn.outputs[i]] = rec.trainOutputs[i];
            }
            replay.push_back(std::move(rec));
        }

        desc.inputId = fwdToTrain.at(forwardArch.inputIds()[0]);
        desc.logitsOutputId = fwdToTrain.at(forwardArch.outputIds()[0]);
        desc.trainArch.markOutput(desc.logitsOutputId);

        const auto& logitsDesc = desc.trainArch.tensors()[desc.logitsOutputId];
        const uint32_t outDim = logitsDesc.sampleShape.dims[logitsDesc.sampleShape.rank - 1];

        // 3. Attach NonlinearFunctional (Loss + initial cotangent dLogits)
        TensorId dLogitsId = kInvalidTensorId;
        if (lossKind == LossKind::SoftmaxCrossEntropy) {
            desc.targetId = desc.trainArch.addInput(
                "target_class", TensorShape::contiguous({1}), DType::U32,
                TensorStorageKind::BufferND, VK_FORMAT_UNDEFINED, BatchAxisMode::SampleBatched);
            auto ceOuts = desc.trainArch.addNode(
                "SoftmaxCE_Sample", MakeSoftmaxCrossEntropySampleOp(outDim),
                {desc.logitsOutputId, desc.targetId});
            desc.probsOutputId = ceOuts[0];
            dLogitsId = ceOuts[1];
            desc.lossOutputId = ceOuts[2]; // [0]=meanLoss, [1]=accuracy after Reduce node
            const TensorId sampleAccId = ceOuts[3];

            auto redOuts = desc.trainArch.addNode(
                "SoftmaxCE_Reduce", MakeSoftmaxCrossEntropyReduceOp(),
                {desc.lossOutputId, sampleAccId});
            desc.trainArch.markOutput(desc.probsOutputId);
            desc.trainArch.markOutput(desc.lossOutputId);
            desc.trainArch.markOutput(redOuts[0]);
        } else {
            desc.targetId = desc.trainArch.addInput(
                "target_value", logitsDesc.sampleShape, DType::FP32,
                TensorStorageKind::BufferND, VK_FORMAT_UNDEFINED, BatchAxisMode::SampleBatched);
            auto mseOuts = desc.trainArch.addNode(
                "MSELoss", MakeMSELossOp(), {desc.logitsOutputId, desc.targetId});
            dLogitsId = mseOuts[0];
            desc.lossOutputId = mseOuts[1];
            desc.probsOutputId = desc.logitsOutputId;
            desc.trainArch.markOutput(desc.lossOutputId);
        }

        // 4. Reverse-mode Fréchet adjoint sweep (handles fan-out via deterministic AddOperator)
        std::unordered_map<TensorId, TensorId> cotangentMap;
        cotangentMap[desc.logitsOutputId] = dLogitsId;

        auto accumulateCotangent = [&](TensorId targetTid, TensorId incomingGradTid, const std::string& tag) {
            if (incomingGradTid == kInvalidTensorId) return;
            auto it = cotangentMap.find(targetTid);
            if (it == cotangentMap.end()) {
                cotangentMap[targetTid] = incomingGradTid;
            } else {
                const TensorId summed = desc.trainArch.addNode(
                    tag + "_accum", std::make_shared<AddOperator>(), {it->second, incomingGradTid})[0];
                it->second = summed;
            }
        };

        for (auto rit = replay.rbegin(); rit != replay.rend(); ++rit) {
            const auto& rec = *rit;
            if (!rec.fwdNode->op->supportsAdjoint()) continue;

            std::vector<TensorId> dOuts(rec.trainOutputs.size(), kInvalidTensorId);
            bool anyActive = false;
            for (size_t i = 0; i < rec.trainOutputs.size(); ++i) {
                auto it = cotangentMap.find(rec.trainOutputs[i]);
                if (it != cotangentMap.end()) {
                    dOuts[i] = it->second;
                    anyActive = true;
                }
            }
            if (!anyActive) continue;

            AdjointEmitResult adj = rec.fwdNode->op->emitAdjointNodes(
                desc.trainArch, rec.fwdNode->name,
                rec.trainInputs, rec.trainParams, rec.trainOutputs, dOuts);

            for (size_t i = 0; i < adj.dInputs.size() && i < rec.trainInputs.size(); ++i) {
                accumulateCotangent(rec.trainInputs[i], adj.dInputs[i],
                                    rec.fwdNode->name + "_in" + std::to_string(i));
            }
            for (size_t i = 0; i < adj.dParams.size() && i < rec.trainParams.size(); ++i) {
                accumulateCotangent(rec.trainParams[i], adj.dParams[i],
                                    rec.fwdNode->name + "_prm" + std::to_string(i));
            }
        }

        // 5. Mark input gradient (if present) and every parameter gradient tensor as outputs of trainArch
        if (auto itIn = cotangentMap.find(desc.inputId); itIn != cotangentMap.end()) {
            desc.inputGradId = itIn->second;
            desc.trainArch.markOutput(itIn->second);
        }

        const ParameterSpace paramSpace = desc.trainArch.buildParameterSpace();
        desc.paramGradIds.resize(paramSpace.slices.size(), kInvalidTensorId);
        for (size_t i = 0; i < paramSpace.slices.size(); ++i) {
            const TensorId pid = paramSpace.slices[i].tensorId;
            auto it = cotangentMap.find(pid);
            if (it != cotangentMap.end()) {
                desc.paramGradIds[i] = it->second;
                desc.trainArch.markOutput(it->second);
            }
        }

        return desc;
    }

    // =========================================================================
    // DifferentiableTrainer
    // =========================================================================

    DifferentiableTrainer::DifferentiableTrainer(
        const ComputationalGraphArchitecture& forwardArch,
        LossKind lossKind,
        uint32_t maxTrainBatchSize,
        InitKind,
        uint32_t) {
        desc_ = AdjointGraphBuilder::buildTrainingGraph(forwardArch, lossKind);
        trainSpace_ = FunctionSpaceFunctor::realize(desc_.trainArch);
        trainPoint_ = std::make_unique<FunctionPoint>(trainSpace_, maxTrainBatchSize);

        const uint64_t totalElems = trainSpace_->parameterSpace().totalElements;
        sgd_ = std::make_unique<SGDDescentFlow>(totalElems);
        adamW_ = std::make_unique<AdamWDescentFlow>(totalElems);
    }

    void DifferentiableTrainer::recordResetParameters(
        VkCommandBuffer cmd, StagingRing& staging, uint32_t frameIndex,
        InitKind initKind, uint32_t seed) {
        stepCount_ = 0;
        const auto initTheta = InitializeParameters(trainSpace_->parameterSpace(), initKind, seed);
        if (!initTheta.empty() && trainPoint_->hasParameters()) {
            staging.uploadToBuffer(
                cmd, frameIndex,
                initTheta.data(), initTheta.size() * sizeof(float),
                trainPoint_->parameterBuffer());
        }
        sgd_->resetState(cmd);
        adamW_->resetState(cmd);
    }

    void DifferentiableTrainer::recordForwardAndAdjoint(
        VkCommandBuffer cmd, uint32_t activeBatchSize, uint32_t frameIndex, bool isTraining) {
        ExecutionContext ctx{};
        ctx.activeBatchSize = activeBatchSize;
        ctx.maxBatchSize = trainPoint_->maxBatchSize();
        ctx.isTraining = isTraining;
        ctx.frameIndex = frameIndex;
        ctx.stepIndex = stepCount_;
        trainPoint_->recordExecute(cmd, ctx);
    }

    void DifferentiableTrainer::recordTrainStep(
        VkCommandBuffer cmd, uint32_t activeBatchSize, uint32_t frameIndex) {
        ++stepCount_;
        recordForwardAndAdjoint(cmd, activeBatchSize, frameIndex, /*isTraining=*/true);

        // Barrier between adjoint gradient writes and optimizer parameter update reads/writes.
        BarrierPlanner::recordComputeBarrier(cmd);

        const auto& paramSpace = trainSpace_->parameterSpace();
        const VkDeviceAddress paramBase = trainPoint_->parameterBuffer().deviceAddress();

        if (optKind_ == OptimizerKind::AdamW) {
            adamW_->beginStep();
            for (size_t i = 0; i < paramSpace.slices.size(); ++i) {
                const TensorId gradTid = desc_.paramGradIds[i];
                if (gradTid == kInvalidTensorId) continue;
                const auto& slice = paramSpace.slices[i];
                const TensorView gradView = trainPoint_->resolveTensorView(gradTid, activeBatchSize);
                adamW_->recordSliceUpdate(
                    cmd,
                    paramBase + slice.byteOffset,
                    gradView.deviceAddress,
                    slice.elementOffset,
                    static_cast<uint32_t>(slice.elementCount));
            }
        } else {
            for (size_t i = 0; i < paramSpace.slices.size(); ++i) {
                const TensorId gradTid = desc_.paramGradIds[i];
                if (gradTid == kInvalidTensorId) continue;
                const auto& slice = paramSpace.slices[i];
                const TensorView gradView = trainPoint_->resolveTensorView(gradTid, activeBatchSize);
                sgd_->recordSliceUpdate(
                    cmd,
                    paramBase + slice.byteOffset,
                    gradView.deviceAddress,
                    slice.elementOffset,
                    static_cast<uint32_t>(slice.elementCount));
            }
        }

        BarrierPlanner::recordComputeBarrier(cmd);
    }

    // =========================================================================
    // VerifyFrechetAdjoint (Finite-Difference Directional Fréchet Verifier)
    // =========================================================================

    FrechetGradCheckResult VerifyFrechetAdjoint(
        const ComputationalGraphArchitecture& forwardArch,
        LossKind lossKind,
        uint32_t batchSize,
        uint32_t numSamplesToCheck,
        float eps,
        float relTolerance,
        uint32_t seed) {
        FrechetGradCheckResult result{};

        TrainingGraphDesc desc = AdjointGraphBuilder::buildTrainingGraph(forwardArch, lossKind);
        auto space = FunctionSpaceFunctor::realize(desc.trainArch);
        FunctionPoint point(space, batchSize);

        const auto& paramSpace = space->parameterSpace();
        std::vector<float> theta = InitializeParameters(paramSpace, InitKind::XavierUniform, seed);

        // Build deterministic synthetic inputs and targets
        std::mt19937 rng(seed + 7u);
        std::uniform_real_distribution<float> udist(-1.0f, 1.0f);

        const TensorShape inShape = desc.trainArch.tensors()[desc.inputId].concreteShape(batchSize);
        std::vector<float> hostInputs(static_cast<size_t>(inShape.elementCount()));
        for (float& v : hostInputs) v = udist(rng);

        const TensorShape outShape = desc.trainArch.tensors()[desc.logitsOutputId].concreteShape(batchSize);
        const uint32_t outDim = outShape.dims[outShape.rank - 1];
        std::vector<uint32_t> hostTargetU32(batchSize);
        std::vector<float> hostTargetF32(static_cast<size_t>(outShape.elementCount()));
        for (uint32_t i = 0; i < batchSize; ++i) hostTargetU32[i] = i % outDim;
        for (float& v : hostTargetF32) v = udist(rng);

        StagingRing staging(4ull * 1024ull * 1024ull);
        ReadbackRing readback(4ull * 1024ull * 1024ull);
        Core::Command cmd;

        auto evalLossAndGrads = [&](const std::vector<float>& curTheta,
                                    std::vector<float>* outFlatGrads) -> float {
            cmd.waitForFence();
            cmd.begin();
            staging.beginFrame(0);
            readback.beginFrame(0);

            staging.uploadToBuffer(cmd.vkCommandBuffer, 0, curTheta.data(),
                                   curTheta.size() * sizeof(float), point.parameterBuffer());
            staging.uploadToBuffer(cmd.vkCommandBuffer, 0, hostInputs.data(),
                                   hostInputs.size() * sizeof(float), *point.bufferTensor(desc.inputId));
            if (lossKind == LossKind::SoftmaxCrossEntropy) {
                staging.uploadToBuffer(cmd.vkCommandBuffer, 0, hostTargetU32.data(),
                                       hostTargetU32.size() * sizeof(uint32_t), *point.bufferTensor(desc.targetId));
            } else {
                staging.uploadToBuffer(cmd.vkCommandBuffer, 0, hostTargetF32.data(),
                                       hostTargetF32.size() * sizeof(float), *point.bufferTensor(desc.targetId));
            }

            ExecutionContext ctx{};
            ctx.activeBatchSize = batchSize;
            ctx.maxBatchSize = batchSize;
            ctx.isTraining = true;
            point.recordExecute(cmd.vkCommandBuffer, ctx);

            auto lossTicket = readback.recordReadback(
                cmd.vkCommandBuffer, 0, *point.bufferTensor(desc.lossOutputId), 0, sizeof(float), 1);

            std::vector<ReadbackRing::Ticket> gradTickets;
            if (outFlatGrads) {
                gradTickets.resize(paramSpace.slices.size());
                for (size_t i = 0; i < paramSpace.slices.size(); ++i) {
                    const TensorId gtid = desc.paramGradIds[i];
                    if (gtid != kInvalidTensorId) {
                        gradTickets[i] = readback.recordReadback(
                            cmd.vkCommandBuffer, 0, *point.bufferTensor(gtid), 0,
                            paramSpace.slices[i].byteSize, 2 + i);
                    }
                }
            }

            cmd.end();
            cmd.submit();
            cmd.waitForFence();

            float lossVal = 0.0f;
            readback.readTyped<float>(lossTicket, &lossVal, 1);

            if (outFlatGrads) {
                outFlatGrads->assign(curTheta.size(), 0.0f);
                for (size_t i = 0; i < paramSpace.slices.size(); ++i) {
                    if (gradTickets[i].valid()) {
                        const size_t baseIdx = static_cast<size_t>(paramSpace.slices[i].byteOffset / sizeof(float));
                        readback.readTyped<float>(
                            gradTickets[i], outFlatGrads->data() + baseIdx,
                            static_cast<size_t>(paramSpace.slices[i].elementCount));
                    }
                }
            }
            return lossVal;
        };

        std::vector<float> analyticGrads;
        result.baselineLoss = evalLossAndGrads(theta, &analyticGrads);

        // Collect all valid parameter float indices across all slices
        std::vector<size_t> validIndices;
        for (const auto& slice : paramSpace.slices) {
            const size_t base = static_cast<size_t>(slice.byteOffset / sizeof(float));
            for (size_t k = 0; k < slice.elementCount; ++k) {
                validIndices.push_back(base + k);
            }
        }

        std::shuffle(validIndices.begin(), validIndices.end(), rng);
        const uint32_t toCheck = std::min<uint32_t>(numSamplesToCheck, static_cast<uint32_t>(validIndices.size()));

        std::vector<float> perturbed = theta;
        for (uint32_t s = 0; s < toCheck; ++s) {
            const size_t idx = validIndices[s];
            const float orig = theta[idx];

            perturbed[idx] = orig + eps;
            const float lossPlus = evalLossAndGrads(perturbed, nullptr);

            perturbed[idx] = orig - eps;
            const float lossMinus = evalLossAndGrads(perturbed, nullptr);

            perturbed[idx] = orig;

            const float numGrad = (lossPlus - lossMinus) / (2.0f * eps);
            const float anaGrad = analyticGrads[idx];
            const float absErr = std::fabs(numGrad - anaGrad);
            const float scale = std::max(std::fabs(numGrad), std::fabs(anaGrad));
            const float relErr = (scale > 1e-2f) ? (absErr / scale) : absErr;

            result.maxAbsError = std::max(result.maxAbsError, absErr);
            result.maxRelError = std::max(result.maxRelError, relErr);
            result.checkedCoords++;
        }

        result.passed = (result.checkedCoords > 0) && (result.maxRelError <= relTolerance);
        char buf[256];
        std::snprintf(buf, sizeof(buf),
            "Frechet Grad Check [%s]: checked %u coords | maxRelErr=%.2e | maxAbsErr=%.2e | loss=%.4f",
            result.passed ? "PASS" : "FAIL",
            result.checkedCoords, result.maxRelError, result.maxAbsError, result.baselineLoss);
        result.summary = buf;
        return result;
    }

} // namespace Lu::ML
