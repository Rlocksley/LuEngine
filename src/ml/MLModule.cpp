#include "MLModule.hpp"

namespace Lu::ML {

    MLBridge& GetBridge(const flecs::world& world) {
        const auto* ctx = world.try_get<Component::MLWorldContext>();
        LU_ASSERT(ctx && ctx->bridge, "Lu::ML", "GetBridge",
            "MLWorldContext is not initialized. Call App::enableML() or set Component::MLWorldContext.");
        return *ctx->bridge;
    }

    FunctionSpaceId RegisterFunctionSpace(
        const flecs::world& world,
        const std::string& persistentName,
        const ComputationalGraphArchitecture& arch) {
        auto& bridge = GetBridge(world);
        if (!persistentName.empty()) {
            const FunctionSpaceId existing = bridge.findNamedSpace(persistentName);
            if (existing != kInvalidFunctionSpaceId) {
                return existing;
            }
        }
        const FunctionSpaceId id = bridge.allocateSpaceId();
        if (!persistentName.empty()) {
            bridge.registerNamedSpace(persistentName, id);
        }
        bridge.enqueue(BridgeCmd::RegisterFunctionSpace{id, arch});
        return id;
    }

    FunctionPointId CreateFunctionPoint(
        const flecs::world& world,
        const std::string& persistentName,
        FunctionSpaceId spaceId,
        uint32_t maxBatchSize,
        ExecutionCadence cadence,
        const std::vector<float>& initialParams,
        const std::vector<TensorId>& readbackOutputs,
        uint32_t defaultActiveBatchSize) {
        auto& bridge = GetBridge(world);
        if (!persistentName.empty()) {
            const FunctionPointId existing = bridge.findNamedPoint(persistentName);
            if (existing != kInvalidFunctionPointId) {
                return existing;
            }
        }
        const FunctionPointId id = bridge.allocatePointId();
        if (!persistentName.empty()) {
            bridge.registerNamedPoint(persistentName, id);
        }
        BridgeCmd::CreateFunctionPoint cmd{};
        cmd.pointId = id;
        cmd.spaceId = spaceId;
        cmd.maxBatchSize = maxBatchSize;
        cmd.defaultActiveBatchSize = defaultActiveBatchSize;
        cmd.cadence = cadence;
        cmd.readbackOutputs = readbackOutputs;
        if (!initialParams.empty()) {
            cmd.initialParameters.resize(initialParams.size() * sizeof(float));
            std::memcpy(cmd.initialParameters.data(), initialParams.data(), cmd.initialParameters.size());
        }
        bridge.enqueue(std::move(cmd));
        return id;
    }

    void BindOutputImageToTexture(
        const flecs::world& world,
        FunctionPointId pointId,
        TensorId imageTensorId,
        flecs::entity textureEntity,
        VkFilter filter) {
        GetBridge(world).enqueue(BridgeCmd::BindOutputImageToTexture{
            pointId, imageTensorId, textureEntity.id(), filter
        });
    }

    void ScheduleBurst(
        const flecs::world& world,
        MLBurstJob job,
        uint32_t iterations,
        float maxBudgetMs) {
        GetBridge(world).enqueue(BridgeCmd::ScheduleBurst{
            std::move(job), iterations, maxBudgetMs
        });
    }

} // namespace Lu::ML

namespace Lu::Module {

    MLModule::MLModule(flecs::world& world) {
        world.component<Component::MLWorldContext>().add(flecs::Singleton);
        world.component<Component::MLFunctionPointRef>();
        world.component<Component::MLCadenceConfig>();
        world.component<Component::MLInputData>();
        world.component<Component::MLOutputSnapshot>();
        world.component<Component::MLTriggerOnce>();

        // Ensure a bridge exists even if MLModule was imported without App::enableML().
        if (!world.has<Component::MLWorldContext>()) {
            world.set<Component::MLWorldContext>({std::make_shared<ML::MLBridge>()});
        }

        // ECS Pipeline Phases: MLPreStep (runs in PreUpdate before OnUpdate)
        // and MLDispatch (runs in PostUpdate after OnUpdate, before EcsRequestTransfer).
        auto mlPreStep = world.entity("MLPreStep")
            .add(flecs::Phase)
            .depends_on(flecs::PreUpdate);
        world.entity(flecs::OnUpdate).depends_on(mlPreStep);

        auto mlDispatch = world.entity("MLDispatch")
            .add(flecs::Phase)
            .depends_on(flecs::OnUpdate);
        world.entity(flecs::PostUpdate).depends_on(mlDispatch);

        // 1. MLPreStep: Poll non-blocking completed GPU->CPU outputs into MLOutputSnapshot.
        world.system<const Component::MLFunctionPointRef, Component::MLOutputSnapshot>("MLPullReadbacks")
            .kind(mlPreStep)
            .each([](flecs::entity e, const Component::MLFunctionPointRef& ref, Component::MLOutputSnapshot& snap) {
                snap.updatedThisFrame = false;
                if (ref.pointId == ML::kInvalidFunctionPointId) return;
                const auto* ctx = e.world().try_get<Component::MLWorldContext>();
                if (!ctx || !ctx->bridge) return;

                uint64_t execCount = snap.executionCount;
                if (ctx->bridge->tryGetReadback(ref.pointId, ref.primaryOutputId,
                                                snap.lastSeenSequence, snap.bytes, &execCount)) {
                    snap.executionCount = execCount;
                    snap.updatedThisFrame = true;
                }
            });

        // 2. MLDispatch: Push dirty input buffers into MLBridge.
        world.system<const Component::MLFunctionPointRef, Component::MLInputData>("MLPushInputs")
            .kind(mlDispatch)
            .each([](flecs::entity e, const Component::MLFunctionPointRef& ref, Component::MLInputData& input) {
                if (!input.dirty || ref.pointId == ML::kInvalidFunctionPointId) return;
                const auto* ctx = e.world().try_get<Component::MLWorldContext>();
                if (!ctx || !ctx->bridge) return;

                ctx->bridge->enqueue(ML::BridgeCmd::UploadInput{
                    ref.pointId, ref.primaryInputId, input.bytes
                });
                input.dirty = false;
            });

        // 3. MLDispatch: Push cadence overrides.
        world.system<const Component::MLFunctionPointRef, Component::MLCadenceConfig>("MLPushCadence")
            .kind(mlDispatch)
            .each([](flecs::entity e, const Component::MLFunctionPointRef& ref, Component::MLCadenceConfig& cfg) {
                if (!cfg.dirty || ref.pointId == ML::kInvalidFunctionPointId) return;
                const auto* ctx = e.world().try_get<Component::MLWorldContext>();
                if (!ctx || !ctx->bridge) return;

                ctx->bridge->enqueue(ML::BridgeCmd::UpdateCadence{ref.pointId, cfg.cadence});
                cfg.dirty = false;
            });

        // 4. MLDispatch: Consume one-shot OnDemand triggers.
        world.system<const Component::MLFunctionPointRef, const Component::MLTriggerOnce>("MLConsumeTriggers")
            .kind(mlDispatch)
            .immediate()
            .run([](flecs::iter& it) {
                std::vector<flecs::entity> toClear;
                const auto* ctx = it.world().try_get<Component::MLWorldContext>();
                while (it.next()) {
                    auto refs = it.field<const Component::MLFunctionPointRef>(0);
                    auto trigs = it.field<const Component::MLTriggerOnce>(1);
                    for (auto i : it) {
                        if (ctx && ctx->bridge && refs[i].pointId != ML::kInvalidFunctionPointId) {
                            ctx->bridge->enqueue(ML::BridgeCmd::TriggerRun{
                                refs[i].pointId, trigs[i].activeBatchSize, trigs[i].isTraining
                            });
                        }
                        toClear.push_back(it.entity(i));
                    }
                }
                for (auto e : toClear) {
                    if (e.is_alive()) e.remove<Component::MLTriggerOnce>();
                }
            });
    }

} // namespace Lu::Module
