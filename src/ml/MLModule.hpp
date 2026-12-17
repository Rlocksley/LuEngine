#pragma once

#include "MLBridge.hpp"
#include "flecs.h"

#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Lu::Component {

    // World-scoped Flecs singleton holding the shared MLBridge (persists across LevelTransition).
    struct MLWorldContext {
        std::shared_ptr<ML::MLBridge> bridge{};
    };

    // Attaches an entity (agent or UI controller) to a GPU FunctionPoint f_theta in F(G).
    struct MLFunctionPointRef {
        ML::FunctionPointId pointId{ML::kInvalidFunctionPointId};
        ML::FunctionSpaceId spaceId{ML::kInvalidFunctionSpaceId};
        ML::TensorId primaryInputId{0};
        ML::TensorId primaryOutputId{0};
        uint32_t activeBatchSize{1};
    };

    // Optional runtime cadence override component.
    struct MLCadenceConfig {
        ML::ExecutionCadence cadence{ML::ExecutionCadence::everyFrame()};
        bool dirty{true};
    };

    // CPU-side input bytes staged for upload on MLDispatch.
    struct MLInputData {
        std::vector<uint8_t> bytes{};
        bool dirty{false};

        template<typename T>
        void setTyped(const T* data, size_t count) {
            bytes.resize(count * sizeof(T));
            if (count > 0) std::memcpy(bytes.data(), data, count * sizeof(T));
            dirty = true;
        }
    };

    // Latest non-blocking completed output snapshot pulled from MLBridge during MLPreStep.
    struct MLOutputSnapshot {
        uint64_t lastSeenSequence{0};
        uint64_t executionCount{0};
        std::vector<uint8_t> bytes{};
        bool updatedThisFrame{false};

        template<typename T>
        const T* asTyped(size_t expectedCount) const noexcept {
            if (bytes.size() < expectedCount * sizeof(T)) return nullptr;
            return reinterpret_cast<const T*>(bytes.data());
        }
    };

    // One-shot trigger component (consumed during MLDispatch for OnDemand FunctionPoints).
    struct MLTriggerOnce {
        uint32_t activeBatchSize{1};
        bool isTraining{false};
    };

} // namespace Lu::Component

namespace Lu::ML {

    // High-level ergonomic ECS helpers operating on the world-scoped MLWorldContext.
    MLBridge& GetBridge(const flecs::world& world);

    FunctionSpaceId RegisterFunctionSpace(
        const flecs::world& world,
        const std::string& persistentName,
        const ComputationalGraphArchitecture& arch);

    FunctionPointId CreateFunctionPoint(
        const flecs::world& world,
        const std::string& persistentName,
        FunctionSpaceId spaceId,
        uint32_t maxBatchSize,
        ExecutionCadence cadence,
        const std::vector<float>& initialParams = {},
        const std::vector<TensorId>& readbackOutputs = {},
        uint32_t defaultActiveBatchSize = 1);

    void BindOutputImageToTexture(
        const flecs::world& world,
        FunctionPointId pointId,
        TensorId imageTensorId,
        flecs::entity textureEntity,
        VkFilter filter = VK_FILTER_LINEAR);

    void ScheduleBurst(
        const flecs::world& world,
        MLBurstJob job,
        uint32_t iterations = 1,
        float maxBudgetMs = 4.0f);

} // namespace Lu::ML

namespace Lu::Module {

    // Flecs 4.1 ML SubEngine module:
    //  - Declares MLPreStep (before OnUpdate) and MLDispatch (after OnUpdate, before EcsRequestTransfer).
    //  - Pulls completed readbacks into Component::MLOutputSnapshot in MLPreStep.
    //  - Pushes dirty Component::MLInputData, MLCadenceConfig, and MLTriggerOnce into MLBridge in MLDispatch.
    struct MLModule {
        explicit MLModule(flecs::world& world);
    };

} // namespace Lu::Module
