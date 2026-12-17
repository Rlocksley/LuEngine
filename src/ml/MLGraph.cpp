#include "MLGraph.hpp"

#include <algorithm>
#include <queue>

namespace Lu::ML {

    static constexpr VkDeviceSize alignUp16(VkDeviceSize v) noexcept {
        return (v + 15ull) & ~15ull;
    }

    TensorId ComputationalGraphArchitecture::addInput(
        const std::string& name,
        const TensorShape& sampleShape,
        DType dtype,
        TensorStorageKind storageKind,
        VkFormat imageFormat,
        BatchAxisMode batchMode) {
        const TensorId id = static_cast<TensorId>(tensors_.size());
        TensorPortDesc desc{};
        desc.name = name;
        desc.sampleShape = sampleShape;
        desc.dtype = dtype;
        desc.storageKind = storageKind;
        desc.imageFormat = (storageKind != TensorStorageKind::BufferND && imageFormat == VK_FORMAT_UNDEFINED)
            ? dtypeDefaultVkFormat(dtype, 1)
            : imageFormat;
        desc.batchMode = batchMode;
        desc.role = TensorRole::Input;
        tensors_.push_back(std::move(desc));
        inputIds_.push_back(id);
        if (!name.empty()) nameToTensor_[name] = id;
        return id;
    }

    TensorId ComputationalGraphArchitecture::addParameter(
        const std::string& name,
        const TensorShape& shape,
        DType dtype) {
        const TensorId id = static_cast<TensorId>(tensors_.size());
        TensorPortDesc desc{};
        desc.name = name;
        desc.sampleShape = shape;
        desc.dtype = dtype;
        desc.storageKind = TensorStorageKind::BufferND;
        desc.batchMode = BatchAxisMode::BatchIndependent;
        desc.role = TensorRole::Parameter;
        tensors_.push_back(std::move(desc));
        parameterIds_.push_back(id);
        if (!name.empty()) nameToTensor_[name] = id;
        return id;
    }

    TensorId ComputationalGraphArchitecture::addState(
        const std::string& name,
        const TensorShape& sampleShape,
        DType dtype,
        TensorStorageKind storageKind,
        VkFormat imageFormat,
        BatchAxisMode batchMode) {
        const TensorId id = static_cast<TensorId>(tensors_.size());
        TensorPortDesc desc{};
        desc.name = name;
        desc.sampleShape = sampleShape;
        desc.dtype = dtype;
        desc.storageKind = storageKind;
        desc.imageFormat = (storageKind != TensorStorageKind::BufferND && imageFormat == VK_FORMAT_UNDEFINED)
            ? dtypeDefaultVkFormat(dtype, 1)
            : imageFormat;
        desc.batchMode = batchMode;
        desc.role = TensorRole::State;
        tensors_.push_back(std::move(desc));
        stateIds_.push_back(id);
        if (!name.empty()) nameToTensor_[name] = id;
        return id;
    }

    std::vector<TensorId> ComputationalGraphArchitecture::addNode(
        const std::string& name,
        std::shared_ptr<ElementaryOperator> op,
        const std::vector<TensorId>& inputs,
        const std::vector<TensorId>& params) {
        LU_ASSERT(op != nullptr, "ComputationalGraphArchitecture", "addNode", "Operator cannot be null.");

        std::vector<TensorPortDesc> inDescs;
        inDescs.reserve(inputs.size());
        for (TensorId tid : inputs) {
            LU_ASSERT(tid < tensors_.size(), "ComputationalGraphArchitecture", "addNode", "Invalid input TensorId.");
            inDescs.push_back(tensors_[tid]);
        }

        std::vector<TensorPortDesc> paramDescs;
        paramDescs.reserve(params.size());
        for (TensorId pid : params) {
            LU_ASSERT(pid < tensors_.size(), "ComputationalGraphArchitecture", "addNode", "Invalid param TensorId.");
            paramDescs.push_back(tensors_[pid]);
        }

        std::vector<TensorPortDesc> outDescs = op->inferOutputs(inDescs, paramDescs);
        std::vector<TensorId> outIds;
        outIds.reserve(outDescs.size());
        for (auto& od : outDescs) {
            const TensorId outId = static_cast<TensorId>(tensors_.size());
            if (od.role != TensorRole::Output && od.role != TensorRole::State) {
                od.role = TensorRole::Transient;
            }
            if (od.name.empty()) {
                od.name = name + "_out" + std::to_string(outIds.size());
            }
            nameToTensor_[od.name] = outId;
            tensors_.push_back(std::move(od));
            outIds.push_back(outId);
        }

        GraphNodeDesc node{};
        node.id = static_cast<NodeId>(nodes_.size());
        node.name = name;
        node.op = std::move(op);
        node.inputs = inputs;
        node.params = params;
        node.outputs = outIds;
        nodes_.push_back(std::move(node));
        return outIds;
    }

    void ComputationalGraphArchitecture::markOutput(TensorId tensorId) {
        LU_ASSERT(tensorId < tensors_.size(), "ComputationalGraphArchitecture", "markOutput", "Invalid TensorId.");
        tensors_[tensorId].role = TensorRole::Output;
        if (std::find(outputIds_.begin(), outputIds_.end(), tensorId) == outputIds_.end()) {
            outputIds_.push_back(tensorId);
        }
    }

    TensorId ComputationalGraphArchitecture::findTensorByName(const std::string& name) const noexcept {
        const auto it = nameToTensor_.find(name);
        return (it != nameToTensor_.end()) ? it->second : kInvalidTensorId;
    }

    ParameterSpace ComputationalGraphArchitecture::buildParameterSpace() const {
        ParameterSpace space{};
        VkDeviceSize byteOffset = 0;
        uint64_t elemOffset = 0;

        for (TensorId pid : parameterIds_) {
            const auto& desc = tensors_[pid];
            const uint64_t count = desc.sampleShape.elementCount();
            const VkDeviceSize bytes = desc.sampleShape.byteSize(desc.dtype);

            ParameterSlice slice{};
            slice.name = desc.name;
            slice.tensorId = pid;
            slice.shape = desc.sampleShape;
            slice.dtype = desc.dtype;
            slice.byteOffset = byteOffset;
            slice.byteSize = bytes;
            slice.elementOffset = elemOffset;
            slice.elementCount = count;

            space.slices.push_back(std::move(slice));
            byteOffset = alignUp16(byteOffset + bytes);
            elemOffset += count;
        }

        space.totalElements = elemOffset;
        space.totalBytes = byteOffset;
        return space;
    }

    CompiledSchedule ComputationalGraphArchitecture::compileSchedule() const {
        CompiledSchedule sched{};
        const size_t numNodes = nodes_.size();
        const size_t numTensors = tensors_.size();

        // Map each tensor to its producing node (or kInvalidNodeId for external inputs/params/states).
        std::vector<NodeId> producer(numTensors, kInvalidNodeId);
        for (const auto& node : nodes_) {
            for (TensorId outId : node.outputs) {
                producer[outId] = node.id;
            }
        }

        // Build DAG adjacency and in-degrees.
        std::vector<std::vector<NodeId>> dependents(numNodes);
        std::vector<uint32_t> inDegree(numNodes, 0);
        for (const auto& node : nodes_) {
            std::vector<NodeId> uniqueParents;
            for (TensorId inId : node.inputs) {
                const NodeId p = producer[inId];
                if (p != kInvalidNodeId &&
                    std::find(uniqueParents.begin(), uniqueParents.end(), p) == uniqueParents.end()) {
                    uniqueParents.push_back(p);
                    dependents[p].push_back(node.id);
                    inDegree[node.id]++;
                }
            }
        }

        // Wave-grouped Kahn's topological sort (all zero-in-degree nodes form one parallel wave).
        std::vector<NodeId> currentWave;
        for (NodeId i = 0; i < static_cast<NodeId>(numNodes); ++i) {
            if (inDegree[i] == 0) {
                currentWave.push_back(i);
            }
        }

        size_t visitedCount = 0;
        while (!currentWave.empty()) {
            sched.waves.push_back(currentWave);
            visitedCount += currentWave.size();
            std::vector<NodeId> nextWave;
            for (NodeId u : currentWave) {
                for (NodeId v : dependents[u]) {
                    if (--inDegree[v] == 0) {
                        nextWave.push_back(v);
                    }
                }
            }
            currentWave = std::move(nextWave);
        }

        LU_ASSERT(visitedCount == numNodes,
            "ComputationalGraphArchitecture", "compileSchedule",
            "Cycle detected in ComputationalGraphArchitecture DAG.");

        // Compute liveness intervals [firstWave, lastWave] per tensor.
        sched.tensorLiveness.resize(numTensors);
        for (uint32_t w = 0; w < static_cast<uint32_t>(sched.waves.size()); ++w) {
            for (NodeId nid : sched.waves[w]) {
                const auto& node = nodes_[nid];
                for (TensorId tid : node.outputs) {
                    sched.tensorLiveness[tid].firstWave = std::min(sched.tensorLiveness[tid].firstWave, w);
                    sched.tensorLiveness[tid].lastWave  = std::max(sched.tensorLiveness[tid].lastWave, w);
                }
                for (TensorId tid : node.inputs) {
                    sched.tensorLiveness[tid].firstWave = std::min(sched.tensorLiveness[tid].firstWave, w);
                    sched.tensorLiveness[tid].lastWave  = std::max(sched.tensorLiveness[tid].lastWave, w);
                }
            }
        }

        // Resolve zero-copy view aliases (e.g. Flatten / ReshapeView) and extend root tensor liveness.
        sched.aliasOf.assign(numTensors, kInvalidTensorId);
        std::vector<bool> rootPinned(numTensors, false);
        for (uint32_t w = 0; w < static_cast<uint32_t>(sched.waves.size()); ++w) {
            for (NodeId nid : sched.waves[w]) {
                const auto& node = nodes_[nid];
                if (node.op->isZeroCopyView() && !node.inputs.empty() && !node.outputs.empty()) {
                    TensorId root = node.inputs[0];
                    while (sched.aliasOf[root] != kInvalidTensorId) {
                        root = sched.aliasOf[root];
                    }
                    const TensorId outTid = node.outputs[0];
                    sched.aliasOf[outTid] = root;
                    if (tensors_[outTid].role == TensorRole::Output) {
                        rootPinned[root] = true;
                    }
                    sched.tensorLiveness[root].firstWave =
                        std::min(sched.tensorLiveness[root].firstWave, sched.tensorLiveness[outTid].firstWave);
                    sched.tensorLiveness[root].lastWave =
                        std::max(sched.tensorLiveness[root].lastWave, sched.tensorLiveness[outTid].lastWave);
                }
            }
        }

        // Liveness-interval greedy pooling for transient BufferND tensors.
        sched.transientPoolSlot.assign(numTensors, UINT32_MAX);
        std::vector<uint32_t> slotLastWave; // tracks the last wave each pool slot is occupied
        for (TensorId tid = 0; tid < static_cast<TensorId>(numTensors); ++tid) {
            const auto& desc = tensors_[tid];
            if (sched.aliasOf[tid] != kInvalidTensorId || rootPinned[tid]) {
                continue; // zero-copy view shares root tensor's memory; pinned roots stay dedicated
            }
            if (desc.role != TensorRole::Transient || desc.storageKind != TensorStorageKind::BufferND) {
                continue;
            }
            const auto& live = sched.tensorLiveness[tid];
            if (live.firstWave == UINT32_MAX) continue;

            uint32_t assigned = UINT32_MAX;
            for (uint32_t s = 0; s < static_cast<uint32_t>(slotLastWave.size()); ++s) {
                if (slotLastWave[s] < live.firstWave) {
                    assigned = s;
                    slotLastWave[s] = live.lastWave;
                    break;
                }
            }
            if (assigned == UINT32_MAX) {
                assigned = static_cast<uint32_t>(slotLastWave.size());
                slotLastWave.push_back(live.lastWave);
            }
            sched.transientPoolSlot[tid] = assigned;
        }
        sched.numTransientPoolSlots = static_cast<uint32_t>(slotLastWave.size());

        return sched;
    }

} // namespace Lu::ML
