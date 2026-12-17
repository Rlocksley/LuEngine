#include "App.hpp"
#include "Shape.hpp"
#include "MLModule.hpp"
#include "MLGraph.hpp"
#include "MLOperator.hpp"
#include "LevelScope.hpp"
#include "LevelTransition.hpp"
#include "Shader.hpp"

#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"
#include "FlyingCamera.hpp"

#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIGauge.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace MLSec2Demo {

static constexpr uint32_t kNumAgents = 16;

static std::string findUiFont() {
    const char* candidates[] = {
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/consola.ttf"
    };
    for (const char* path : candidates) {
        if (std::filesystem::exists(path)) return path;
    }
    return "";
}

// =============================================================================
// Section 2 Multi-Wave ComputationalGraphArchitecture G:
//   Input x [N, 4] (relTargetX, relTargetZ, velX, velZ)
//     -> Wave 1: LinearTanh(4 -> 8)  [params W1, b1]
//     -> Wave 2: LinearTanh(8 -> 2)  [params W2, b2]  (Output: action [N, 2])
//     -> Wave 3: HeatmapVis(h, a) -> Image2D (128x128 RGBA8, zero-copy UI preview)
// =============================================================================

struct AgentGraphIds {
    Lu::ML::TensorId inputId{Lu::ML::kInvalidTensorId};
    Lu::ML::TensorId actionId{Lu::ML::kInvalidTensorId};
    Lu::ML::TensorId heatmapId{Lu::ML::kInvalidTensorId};
    uint64_t paramFloatCount{0};
};

static std::pair<Lu::ML::ComputationalGraphArchitecture, AgentGraphIds> buildAgentSteeringGraph() {
    using namespace Lu::ML;
    ComputationalGraphArchitecture arch("AgentSteeringPolicy");

    struct LinearPC {
        uint64_t xAddr, wAddr, bAddr, yAddr;
        uint32_t batchSize, inDim, outDim, applyTanh;
    };
    struct HeatmapPC {
        uint64_t hiddenAddr, actionAddr;
        uint32_t width, height, stepIndex, pad;
    };

    auto makeLinearOp = [](uint32_t outDim, bool applyTanh) {
        return std::make_shared<CustomComputeOperator>(
            "LinearTanh", "shader/ml/ml_agent_linear.comp.spv",
            static_cast<uint32_t>(sizeof(LinearPC)), 0u,
            [outDim](const std::vector<TensorPortDesc>&, const std::vector<TensorPortDesc>&) {
                TensorPortDesc out{};
                out.sampleShape = TensorShape::contiguous({outDim});
                out.dtype = DType::FP32;
                out.storageKind = TensorStorageKind::BufferND;
                out.batchMode = BatchAxisMode::SampleBatched;
                return std::vector<TensorPortDesc>{out};
            },
            [outDim](const ExecutionContext& ctx,
                     const std::vector<TensorView>&,
                     const std::vector<TensorView>&,
                     const std::vector<TensorView>&) {
                const uint32_t total = ctx.activeBatchSize * outDim;
                return DispatchGrid{(total + 63u) / 64u, 1u, 1u};
            },
            [outDim, applyTanh](const ExecutionContext& ctx,
                                const std::vector<TensorView>& in,
                                const std::vector<TensorView>& prm,
                                const std::vector<TensorView>& out,
                                void* dst) {
                LinearPC pc{};
                pc.xAddr = in[0].deviceAddress;
                pc.wAddr = prm[0].deviceAddress;
                pc.bAddr = prm[1].deviceAddress;
                pc.yAddr = out[0].deviceAddress;
                pc.batchSize = ctx.activeBatchSize;
                pc.inDim = in[0].shape.dims[in[0].shape.rank - 1];
                pc.outDim = outDim;
                pc.applyTanh = applyTanh ? 1u : 0u;
                std::memcpy(dst, &pc, sizeof(pc));
            });
    };

    auto heatmapOp = std::make_shared<CustomComputeOperator>(
        "AgentHeatmapVis", "shader/ml/ml_agent_heatmap.comp.spv",
        static_cast<uint32_t>(sizeof(HeatmapPC)), 1u,
        [](const std::vector<TensorPortDesc>&, const std::vector<TensorPortDesc>&) {
            TensorPortDesc out{};
            out.name = "heatmap_img";
            out.sampleShape = TensorShape::contiguous({128, 128});
            out.dtype = DType::U8Norm;
            out.storageKind = TensorStorageKind::Image2D;
            out.imageFormat = VK_FORMAT_R8G8B8A8_UNORM;
            out.batchMode = BatchAxisMode::BatchIndependent;
            return std::vector<TensorPortDesc>{out};
        },
        [](const ExecutionContext&,
           const std::vector<TensorView>&,
           const std::vector<TensorView>&,
           const std::vector<TensorView>&) {
            return DispatchGrid{(128u + 15u) / 16u, (128u + 15u) / 16u, 1u};
        },
        [](const ExecutionContext& ctx,
           const std::vector<TensorView>& in,
           const std::vector<TensorView>&,
           const std::vector<TensorView>&,
           void* dst) {
            HeatmapPC pc{};
            pc.hiddenAddr = in[0].deviceAddress;
            pc.actionAddr = in[1].deviceAddress;
            pc.width = 128;
            pc.height = 128;
            pc.stepIndex = static_cast<uint32_t>(ctx.stepIndex);
            pc.pad = 0;
            std::memcpy(dst, &pc, sizeof(pc));
        });

    AgentGraphIds ids{};
    ids.inputId = arch.addInput("obs", TensorShape::contiguous({4}), DType::FP32);
    const TensorId w1 = arch.addParameter("W1", TensorShape::contiguous({8, 4}), DType::FP32);
    const TensorId b1 = arch.addParameter("b1", TensorShape::contiguous({8}), DType::FP32);
    const TensorId w2 = arch.addParameter("W2", TensorShape::contiguous({2, 8}), DType::FP32);
    const TensorId b2 = arch.addParameter("b2", TensorShape::contiguous({2}), DType::FP32);

    const TensorId h = arch.addNode("HiddenLayer", makeLinearOp(8, true), {ids.inputId}, {w1, b1})[0];
    ids.actionId     = arch.addNode("ActionLayer", makeLinearOp(2, true), {h}, {w2, b2})[0];
    ids.heatmapId    = arch.addNode("HeatmapVis",  heatmapOp,             {h, ids.actionId})[0];

    arch.markOutput(ids.actionId);
    arch.markOutput(ids.heatmapId);
    ids.paramFloatCount = arch.buildParameterSpace().totalBytes / sizeof(float);
    return {arch, ids};
}

// =============================================================================
// Persistent Cross-Level Demo State (survives Simulation <-> Optimization LevelTransition)
// =============================================================================

struct PersistentDemoState {
    AgentGraphIds graphIds{};
    Lu::ML::FunctionSpaceId spaceId{Lu::ML::kInvalidFunctionSpaceId};
    std::array<Lu::ML::FunctionPointId, kNumAgents> agentPoints{};
    std::array<float, kNumAgents> agentFitness{};
    flecs::entity persistentHeatmapTex{};
    uint32_t generation{0};
    uint32_t perturbSeed{1337u};
    bool inOptimizationLevel{false};
    bool smokeTest{false};
    bool smokeBurstTriggered{false};
    bool smokeSwitchedBack{false};

    // Cached GPU perturb pipeline for Mode B burst jobs
    struct PerturbGpu {
        VkPipelineLayout layout{VK_NULL_HANDLE};
        VkPipeline pipeline{VK_NULL_HANDLE};
        void ensureInit() {
            if (pipeline != VK_NULL_HANDLE) return;
            VkPushConstantRange pcRange{VK_SHADER_STAGE_COMPUTE_BIT, 0, 24u};
            VkPipelineLayoutCreateInfo plInfo{};
            plInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
            plInfo.pushConstantRangeCount = 1;
            plInfo.pPushConstantRanges = &pcRange;
            LU_CHECK_VULKAN(
                vkCreatePipelineLayout(Lu::Core::vkDevice, &plInfo, nullptr, &layout),
                "PerturbGpu", "vkCreatePipelineLayout");

            Lu::Core::Shader sh("shader/ml/ml_param_perturb.comp.spv");
            VkShaderModule mod = sh.createShaderModule();
            VkComputePipelineCreateInfo pipeInfo{};
            pipeInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
            pipeInfo.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            pipeInfo.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            pipeInfo.stage.module = mod;
            pipeInfo.stage.pName = "main";
            pipeInfo.layout = layout;
            LU_CHECK_VULKAN(
                vkCreateComputePipelines(Lu::Core::vkDevice, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &pipeline),
                "PerturbGpu", "vkCreateComputePipelines");
            vkDestroyShaderModule(Lu::Core::vkDevice, mod, nullptr);
        }
        ~PerturbGpu() {
            if (pipeline != VK_NULL_HANDLE && Lu::Core::vkDevice != VK_NULL_HANDLE) {
                vkDestroyPipeline(Lu::Core::vkDevice, pipeline, nullptr);
            }
            if (layout != VK_NULL_HANDLE && Lu::Core::vkDevice != VK_NULL_HANDLE) {
                vkDestroyPipelineLayout(Lu::Core::vkDevice, layout, nullptr);
            }
        }
    };
    std::shared_ptr<PerturbGpu> perturbGpu{std::make_shared<PerturbGpu>()};
};

struct AgentKinematics {
    uint32_t agentIndex{0};
    glm::vec2 pos{0.f, 0.f};
    glm::vec2 vel{0.f, 0.f};
    glm::vec2 lastAction{0.f, 0.f};
};

struct SimLevelRuntime {
    flecs::entity targetEntity{};
    flecs::entity hudStatsLabel{};
    flecs::entity heatmapTex{};
    float simTime{0.0f};
    uint64_t totalMlTicks{0};
};

struct OptLevelRuntime {
    flecs::entity headerLabel{};
    std::array<flecs::entity, kNumAgents> fitnessBars{};
};

static void enqueueGpuBurstPerturb(flecs::world& world, PersistentDemoState& pst, uint32_t iterations) {
    auto perturbGpu = pst.perturbGpu;
    const auto points = pst.agentPoints;
    const uint32_t baseSeed = (pst.perturbSeed += 97u);
    pst.generation++;

    struct PerturbPC {
        uint64_t paramAddr;
        uint32_t elemCount;
        uint32_t seed;
        float scale;
        float decay;
    };

    Lu::ML::ScheduleBurst(world,
        [perturbGpu, points, baseSeed](
            VkCommandBuffer cmd,
            std::unordered_map<Lu::ML::FunctionPointId, std::unique_ptr<Lu::ML::FunctionPoint>>& pointMap,
            Lu::ML::StagingRing&, uint32_t) {
            perturbGpu->ensureInit();
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, perturbGpu->pipeline);
            for (uint32_t i = 0; i < kNumAgents; ++i) {
                auto it = pointMap.find(points[i]);
                if (it == pointMap.end() || !it->second->hasParameters()) continue;
                auto& pbuf = it->second->parameterBuffer();
                PerturbPC pc{};
                pc.paramAddr = pbuf.deviceAddress();
                pc.elemCount = static_cast<uint32_t>(pbuf.byteSize() / sizeof(float));
                pc.seed = baseSeed + i * 31u;
                pc.scale = 0.25f;
                pc.decay = 0.96f;
                vkCmdPushConstants(cmd, perturbGpu->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
                vkCmdDispatch(cmd, (pc.elemCount + 63u) / 64u, 1u, 1u);
            }
            Lu::ML::BarrierPlanner::recordComputeBarrier(cmd);
        },
        iterations, 4.0f);
}

// Forward declarations of our two switchable Levels.
struct SimulationLevelModule;
struct OptimizationLevelModule;

static void switchToOptimizationLevel(flecs::world& world);
static void switchToSimulationLevel(flecs::world& world);

struct SimulationLevelModule {
    explicit SimulationLevelModule(flecs::world& world) {
        auto& pst = world.ensure<PersistentDemoState>();
        pst.inOptimizationLevel = false;

        auto scope = Lu::LevelScope(world, "SimLevel").root();
        auto& sim = world.ensure<SimLevelRuntime>();
        sim = {};

        // 3D Camera looking down at the 16-agent arena
        world.import<Lu::Module::FlyingCamera>();
        world.entity("SimCamera")
            .child_of(scope)
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.f, 18.f, 22.f),
                .angle = Lu::Component::FlyingCamera::lookAt(glm::vec3(0.f, 18.f, 22.f), glm::vec3(0.f, 0.f, 0.f)),
                .speed = 16.f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(55.f),
                .nearClip = 0.1f,
                .farClip = 150.f
            })
            .add<Lu::Component::Transform>();

        auto makeTr = [](glm::vec3 pos, glm::vec3 scl = glm::vec3(1.f),
                         glm::quat rot = glm::quat(1.f, 0.f, 0.f, 0.f)) {
            Lu::Component::Transform t{};
            t.position = pos;
            t.rotation = rot;
            t.scale = scl;
            return t;
        };

        // Sun light
        world.entity("SimSun")
            .child_of(scope)
            .set(makeTr(
                {10.f, 24.f, 10.f}, {1.f, 1.f, 1.f},
                glm::quatLookAt(glm::normalize(glm::vec3(-0.4f, -1.0f, -0.35f)), glm::vec3(0.f, 1.f, 0.f))))
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::Light{
                .type = Lu::LightType::Directional,
                .color = glm::vec3(1.0f, 0.96f, 0.90f),
                .intensity = 2.2f
            });

        const flecs::entity pbrPipe = world.lookup("MeshPipe::PBR");
        const flecs::entity cubeMesh = world.lookup("Mesh::Cube");
        const flecs::entity sphereMesh = world.lookup("Mesh::Sphere");

        // Arena floor
        world.entity("ArenaFloor")
            .child_of(scope)
            .set(makeTr({0.f, -0.25f, 0.f}, {30.f, 0.5f, 30.f}))
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe})
            .set(Lu::Component::Material{.albedo = {0.10f, 0.13f, 0.18f, 1.f}, .roughness = 0.7f});

        // Orbiting glowing target sphere
        sim.targetEntity = world.entity("OrbitTarget")
            .child_of(scope)
            .set(makeTr({6.f, 1.0f, 0.f}, {0.9f, 0.9f, 0.9f}))
            .add<Lu::Component::TransformGpu>()
            .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe})
            .set(Lu::Component::Material{
                .albedo = {1.0f, 0.85f, 0.25f, 1.f},
                .emission = {1.0f, 0.75f, 0.15f, 2.0f},
                .roughness = 0.2f
            });

        // Spawn 16 autonomous agents, each bound to its persistent GPU FunctionPoint f_{theta_i} at 24 Hz!
        for (uint32_t i = 0; i < kNumAgents; ++i) {
            const float ang = (static_cast<float>(i) / static_cast<float>(kNumAgents)) * 6.2831853f;
            const glm::vec2 startPos(std::cos(ang) * 9.0f, std::sin(ang) * 9.0f);
            const float hue = static_cast<float>(i) / static_cast<float>(kNumAgents);

            world.entity(("Agent_" + std::to_string(i)).c_str())
                .child_of(scope)
                .set(makeTr({startPos.x, 0.55f, startPos.y}, {0.85f, 0.85f, 0.85f}))
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe})
                .set(Lu::Component::Material{
                    .albedo = {0.25f + 0.65f * hue, 0.85f - 0.45f * hue, 0.95f, 1.f},
                    .roughness = 0.35f,
                    .metallic = 0.2f
                })
                .set(AgentKinematics{.agentIndex = i, .pos = startPos})
                .set(Lu::Component::MLFunctionPointRef{
                    .pointId = pst.agentPoints[i],
                    .spaceId = pst.spaceId,
                    .primaryInputId = pst.graphIds.inputId,
                    .primaryOutputId = pst.graphIds.actionId,
                    .activeBatchSize = 1u
                })
                .set(Lu::Component::MLInputData{})
                .set(Lu::Component::MLOutputSnapshot{});
        }

        // Reuse persistent Agent 0 heatmap texture entity (zero TexturePackage slot leaks across transitions)
        sim.heatmapTex = pst.persistentHeatmapTex;
        for (uint32_t i = 0; i < kNumAgents; ++i) {
            Lu::ML::GetBridge(world).enqueue(Lu::ML::BridgeCmd::UpdateCadence{
                pst.agentPoints[i], Lu::ML::ExecutionCadence::fixedHz(24.0f)
            });
        }

        // HUD Overlay
        auto hud = world.entity("SimHudPanel")
            .child_of(scope)
            .set<Lu::Component::Transform2D>({.position = {20.f, 20.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {430.f, 340.f},
                .glass = true,
                .title = "Simulation Level (16 Agents @ 24 Hz ML)"
            });

        Lu::Component::UISurface imgSurf{};
        imgSurf.fill = {1.f, 1.f, 1.f, 1.f};
        imgSurf.border = Lu::UI::srgb(0.28f, 0.82f, 0.98f, 1.f);
        imgSurf.borderWidth = 2.0f;
        imgSurf.cornerRadius = 6.0f;

        world.entity("SimHeatmapPreview")
            .child_of(hud)
            .set<Lu::Component::Transform2D>({.position = {16.f, 52.f}, .positionZ = 5u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {140.f, 140.f},
                .useThemeSurface = false,
                .surface = imgSurf,
                .texture = sim.heatmapTex
            });

        sim.hudStatsLabel = world.entity("SimStatsLabel")
            .child_of(hud)
            .set<Lu::Component::Transform2D>({.position = {170.f, 54.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Initializing 24 Hz DAGs...",
                .fontSize = 15.f,
                .color = Lu::UI::srgb(0.88f, 0.95f, 1.0f, 1.f),
                .maxWidth = 244.f
            });

        world.entity("BtnToOptLevel")
            .child_of(hud)
            .set<Lu::Component::Transform2D>({.position = {16.f, 212.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Switch to Optimization Level [Tab]",
                .size = {398.f, 44.f},
                .onClicked = [](flecs::entity e) {
                    auto w = e.world();
                    switchToOptimizationLevel(w);
                }
            });

        world.entity("BtnQuickPerturb")
            .child_of(hud)
            .set<Lu::Component::Transform2D>({.position = {16.f, 270.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "GPU Burst Mutate Weights [B]",
                .size = {398.f, 44.f},
                .onClicked = [](flecs::entity e) {
                    auto w = e.world();
                    if (auto* p = w.try_get_mut<PersistentDemoState>()) {
                        enqueueGpuBurstPerturb(w, *p, 8u);
                    }
                }
            });

        // Simulation update system
        world.system<AgentKinematics, Lu::Component::Transform, Lu::Component::MLInputData, const Lu::Component::MLOutputSnapshot>("SimAgentsStep")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, AgentKinematics& ag, Lu::Component::Transform& tr,
                     Lu::Component::MLInputData& inData, const Lu::Component::MLOutputSnapshot& outSnap) {
                auto w = e.world();
                auto* sim = w.try_get_mut<SimLevelRuntime>();
                auto* pst = w.try_get_mut<PersistentDemoState>();
                if (!sim || !pst) return;

                const float dt = std::min(w.delta_time(), 0.05f);
                const glm::vec2 targetPos(std::cos(sim->simTime * 0.55f) * 6.5f,
                                          std::sin(sim->simTime * 0.55f) * 6.5f);

                if (outSnap.updatedThisFrame) {
                    if (const float* act = outSnap.asTyped<float>(2)) {
                        ag.lastAction = glm::vec2(act[0], act[1]);
                    }
                    if (ag.agentIndex == 0) {
                        sim->totalMlTicks = outSnap.executionCount;
                    }
                }

                // Integrate 2D steering velocity smoothly at full render/ECS FPS
                ag.vel = glm::mix(ag.vel, ag.lastAction * 7.5f, std::min(1.0f, dt * 6.0f));
                ag.pos += ag.vel * dt;
                ag.pos = glm::clamp(ag.pos, glm::vec2(-13.5f), glm::vec2(13.5f));
                tr.position = glm::vec3(ag.pos.x, 0.55f, ag.pos.y);

                const glm::vec2 rel = (targetPos - ag.pos) / 14.0f;
                const float dist = glm::length(targetPos - ag.pos);
                const float fit = std::clamp(1.0f - dist / 20.0f, 0.0f, 1.0f);
                pst->agentFitness[ag.agentIndex] = glm::mix(pst->agentFitness[ag.agentIndex], fit, 0.1f);

                const float obs[4] = {rel.x, rel.y, ag.vel.x / 8.0f, ag.vel.y / 8.0f};
                inData.setTyped(obs, 4);
            });

        world.system("SimHudTick")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* sim = w.try_get_mut<SimLevelRuntime>();
                auto* pst = w.try_get_mut<PersistentDemoState>();
                if (!sim || !pst) return;

                sim->simTime += it.delta_time();
                const glm::vec2 targetPos(std::cos(sim->simTime * 0.55f) * 6.5f,
                                          std::sin(sim->simTime * 0.55f) * 6.5f);
                if (sim->targetEntity.is_alive()) {
                    if (auto* tr = sim->targetEntity.try_get_mut<Lu::Component::Transform>()) {
                        tr->position = glm::vec3(targetPos.x, 1.0f, targetPos.y);
                    }
                }

                float avgFit = 0.0f;
                for (float f : pst->agentFitness) avgFit += f;
                avgFit /= static_cast<float>(kNumAgents);

                if (sim->hudStatsLabel.is_alive()) {
                    char buf[256];
                    std::snprintf(buf, sizeof(buf),
                        "Agents: %u (1 Space)\n"
                        "ML Cadence: 24 Hz\n"
                        "Agent0 Ticks: %llu\n"
                        "Generation: %u\n"
                        "Burst Steps: %llu\n"
                        "Avg Fitness: %.3f",
                        kNumAgents,
                        static_cast<unsigned long long>(sim->totalMlTicks),
                        pst->generation,
                        static_cast<unsigned long long>(Lu::ML::GetBridge(w).burstStepsCompleted()),
                        avgFit);
                    if (auto* lbl = sim->hudStatsLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (lbl->text != buf) {
                            lbl->text = buf;
                            sim->hudStatsLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyTab)) {
                        switchToOptimizationLevel(w);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyB)) {
                        enqueueGpuBurstPerturb(w, *pst, 8u);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                    }
                }

                // Automated smoke test:
                // 1) Run 24 Hz agents in SimLevel -> switch to OptLevel via RequestLevelTransition
                // 2) Run Mode-B GPU burst in OptLevel -> switch back to SimLevel
                // 3) Verify post-transition ticks & exit cleanly with zero validation errors
                if (pst->smokeTest && !pst->smokeBurstTriggered && sim->totalMlTicks >= 3) {
                    pst->smokeBurstTriggered = true;
                    switchToOptimizationLevel(w);
                } else if (pst->smokeTest && pst->smokeSwitchedBack && sim->totalMlTicks >= 10) {
                    std::cout << "[SmokeTest PASS] Round-trip SimLevel <-> OptLevel + 16-agent 24 Hz DAG + Mode B Burst ("
                              << Lu::ML::GetBridge(w).burstStepsCompleted()
                              << " steps, ticks=" << sim->totalMlTicks
                              << ", avgFit=" << avgFit << ")\n";
                    Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                }
            });
    }
};

struct OptimizationLevelModule {
    explicit OptimizationLevelModule(flecs::world& world) {
        auto& pst = world.ensure<PersistentDemoState>();
        pst.inOptimizationLevel = true;
        for (uint32_t i = 0; i < kNumAgents; ++i) {
            Lu::ML::GetBridge(world).enqueue(Lu::ML::BridgeCmd::UpdateCadence{
                pst.agentPoints[i], Lu::ML::ExecutionCadence::onDemand()
            });
        }

        auto scope = Lu::LevelScope(world, "OptLevel").root();
        auto& opt = world.ensure<OptLevelRuntime>();
        opt = {};

        auto root = world.entity("OptRootPanel")
            .child_of(scope)
            .set<Lu::Component::Transform2D>({.position = {60.f, 40.f}, .positionZ = 10u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIPanel{
                .size = {1160.f, 640.f},
                .glass = true,
                .title = "Optimization Level — Mode B MLBurstExecutor & Persistent FunctionPoints"
            });

        opt.headerLabel = world.entity("OptHeaderLabel")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {24.f, 54.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UILabel{
                .text = "Optimization Level Active — GPU parameter vectors theta_0..15 preserved across LevelTransition!",
                .fontSize = 18.f,
                .color = Lu::UI::srgb(0.42f, 0.90f, 0.98f, 1.f),
                .maxWidth = 1100.f
            });

        for (uint32_t i = 0; i < kNumAgents; ++i) {
            const uint32_t col = i / 8u;
            const uint32_t row = i % 8u;
            const float x = 24.f + static_cast<float>(col) * 560.f;
            const float y = 104.f + static_cast<float>(row) * 52.f;

            opt.fitnessBars[i] = world.entity(("OptFitBar_" + std::to_string(i)).c_str())
                .child_of(root)
                .set<Lu::Component::Transform2D>({.position = {x, y}, .positionZ = 6u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIProgressBar{
                    .value = pst.agentFitness[i],
                    .size = {530.f, 32.f},
                    .label = "Agent " + std::to_string(i) + " Fitness"
                });
        }

        world.entity("BtnRunBurst")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {24.f, 560.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Run Mode-B GPU Burst Perturb (16 Steps) [B]",
                .size = {530.f, 48.f},
                .onClicked = [](flecs::entity e) {
                    auto w = e.world();
                    if (auto* p = w.try_get_mut<PersistentDemoState>()) {
                        enqueueGpuBurstPerturb(w, *p, 16u);
                    }
                }
            });

        world.entity("BtnBackToSim")
            .child_of(root)
            .set<Lu::Component::Transform2D>({.position = {584.f, 560.f}, .positionZ = 6u})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIButton{
                .text = "Return to 3D Simulation Level [Tab]",
                .size = {530.f, 48.f},
                .onClicked = [](flecs::entity e) {
                    auto w = e.world();
                    switchToSimulationLevel(w);
                }
            });

        world.system("OptLevelTick")
            .kind(flecs::OnUpdate)
            .run([](flecs::iter& it) {
                auto w = it.world();
                auto* pst = w.try_get_mut<PersistentDemoState>();
                auto* opt = w.try_get_mut<OptLevelRuntime>();
                if (!pst || !opt) return;

                char buf[256];
                std::snprintf(buf, sizeof(buf),
                    "Generation: %u | Mode-B Burst Steps Completed: %llu | GPU Weights theta_0..15 Live & Persistent",
                    pst->generation,
                    static_cast<unsigned long long>(Lu::ML::GetBridge(w).burstStepsCompleted()));
                if (opt->headerLabel.is_alive()) {
                    if (auto* lbl = opt->headerLabel.try_get_mut<Lu::Component::UILabel>()) {
                        if (lbl->text != buf) {
                            lbl->text = buf;
                            opt->headerLabel.modified<Lu::Component::UILabel>();
                        }
                    }
                }

                if (const auto* input = w.try_get<Lu::Component::InputState>()) {
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyB)) {
                        enqueueGpuBurstPerturb(w, *pst, 16u);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyTab)) {
                        switchToSimulationLevel(w);
                    }
                    if (input->wasKeyPressedThisFrame(Lu::KeyCode::keyEsc)) {
                        Lu::Core::isRunning.store(false, std::memory_order_relaxed);
                    }
                }

                if (pst->smokeTest && !pst->smokeSwitchedBack) {
                    if (pst->generation == 0) {
                        enqueueGpuBurstPerturb(w, *pst, 8u);
                    } else if (Lu::ML::GetBridge(w).burstStepsCompleted() >= 8) {
                        pst->smokeSwitchedBack = true;
                        switchToSimulationLevel(w);
                    }
                }
            });
    }
};

static void switchToOptimizationLevel(flecs::world& world) {
    Lu::RequestLevelTransition(world, [](flecs::world& w) {
        Lu::LevelScope::destroy(w, "SimLevel");
        Lu::UnloadModuleScope(w, "MLSec2Demo::SimulationLevelModule");
        w.import<OptimizationLevelModule>();
    });
}

static void switchToSimulationLevel(flecs::world& world) {
    Lu::RequestLevelTransition(world, [](flecs::world& w) {
        Lu::LevelScope::destroy(w, "OptLevel");
        Lu::UnloadModuleScope(w, "MLSec2Demo::OptimizationLevelModule");
        w.import<SimulationLevelModule>();
    });
}

struct BootstrapConfig {
    static inline bool smokeTest{false};
};

struct Section2BootstrapModule {
    explicit Section2BootstrapModule(flecs::world& world) {
        auto& pst = world.ensure<PersistentDemoState>();
        pst.smokeTest = BootstrapConfig::smokeTest;

        auto [arch, ids] = buildAgentSteeringGraph();
        pst.graphIds = ids;
        pst.spaceId = Lu::ML::RegisterFunctionSpace(world, "AgentSteeringSpace", arch);

        std::mt19937 rng(42u);
        std::uniform_real_distribution<float> dist(-0.9f, 0.9f);
        for (uint32_t i = 0; i < kNumAgents; ++i) {
            std::vector<float> initParams(ids.paramFloatCount, 0.0f);
            for (float& v : initParams) v = dist(rng);
            // Bias first two weights slightly toward target so agents immediately show lively motion
            if (initParams.size() >= 2) {
                initParams[0] = 0.8f;
                initParams[1] = 0.8f;
            }
            pst.agentPoints[i] = Lu::ML::CreateFunctionPoint(
                world,
                "AgentPoint_" + std::to_string(i),
                pst.spaceId,
                /*maxBatchSize=*/4u,
                Lu::ML::ExecutionCadence::fixedHz(24.0f),
                initParams,
                {ids.actionId},
                /*defaultActiveBatchSize=*/1u);
            pst.agentFitness[i] = 0.5f;
        }

        pst.persistentHeatmapTex = world.entity("ML::PersistentAgent0HeatmapTex");
        Lu::ML::BindOutputImageToTexture(world, pst.agentPoints[0], pst.graphIds.heatmapId, pst.persistentHeatmapTex);

        world.import<SimulationLevelModule>();
    }
};

} // namespace MLSec2Demo

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--smoke") {
            MLSec2Demo::BootstrapConfig::smokeTest = true;
        }
    }

    Lu::App("LuEngine — ML Section 2: Multi-Agent DAG Runtime & Level Switching", false, 1280, 740)
        .enableML()
        .useDefaultUI(MLSec2Demo::findUiFont(), Lu::UI::Themes::ArcaneObsidian())
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 10000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.6f, .latitudes = 14, .longitudes = 16})
        .importModule<MLSec2Demo::Section2BootstrapModule>()
        .run();

    return 0;
}
