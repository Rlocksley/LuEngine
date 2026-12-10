#pragma once

#include "Global.hpp"
#include "Channel.hpp"
#include "TripleBuffers.hpp"
#include "AnimationLibrary.hpp"
#include "FontMetricsRegistry.hpp"
#include "InputChannel.hpp"
#include "flecs.h"

#include <atomic>
#include <functional>
#include <mutex>
#include <vector>

namespace Lu {

    enum class RenderMode : uint8_t {
        Game = 0,
        Loading = 1
    };

    inline std::atomic<RenderMode>& GetRenderMode() {
        static std::atomic<RenderMode> mode{RenderMode::Game};
        return mode;
    }

    namespace Core {

        enum class WorldRole : uint8_t {
            Game = 0,
            Loading = 1
        };

        // General-purpose, thread-safe queue of actions executed on a world's ECS thread
        // immediately before `world.progress()` (outside Flecs deferred/progress mode).
        // Completely decoupled from RenderMode::Loading / level transitions so any observer
        // or system can import/unload modules or mutate world structure on the fly.
        class WorldActionQueue {
        public:
            void push(std::function<void(flecs::world&)> fn) {
                if (!fn) return;
                std::lock_guard<std::mutex> lock(mutex);
                actions.push_back(std::move(fn));
            }

            bool empty() const {
                std::lock_guard<std::mutex> lock(mutex);
                return actions.empty();
            }

            // Swaps into a local vector before invoking so an action may safely enqueue
            // follow-up actions for the next tick without deadlocking.
            size_t drainAndRun(flecs::world& world) {
                std::vector<std::function<void(flecs::world&)>> batch;
                {
                    std::lock_guard<std::mutex> lock(mutex);
                    if (actions.empty()) return 0;
                    batch.swap(actions);
                }
                for (auto& fn : batch) {
                    if (fn) {
                        fn(world);
                    }
                }
                return batch.size();
            }

        private:
            mutable std::mutex mutex;
            std::vector<std::function<void(flecs::world&)>> actions;
        };

        // Per-world communication and CPU-side render state shared between one flecs::world
        // and its paired RenderScene. Eliminates process-wide singletons so Game World and
        // Loading World can run the exact same ECS modules concurrently without interference.
        struct WorldRenderBridge {
            WorldRole role{WorldRole::Game};
            Channel channel{};
            TripleBuffer<std::vector<EcsRequest::UpdateTransform>> transformTripleBuffer{};
            TripleBuffer<std::vector<EcsRequest::UpdateMeshTransform>> meshTransformTripleBuffer{};
            TripleBuffer<std::vector<EcsRequest::UpdateTransform2D>> transform2DTripleBuffer{};
            TripleBuffer<SkeletonPoseSnapshot> skeletonPoseTripleBuffer{};
            TripleBuffer<MultiMeshCpuUpdateSnapshot> multiMeshCpuTripleBuffer{};
            AnimationLibrary animationLibrary{};
            FontMetricsRegistry fontMetrics{};
            InputChannel inputChannel{};
            WorldActionQueue worldActions{};

            explicit WorldRenderBridge(WorldRole worldRole = WorldRole::Game)
                : role(worldRole) {}

            WorldRenderBridge(const WorldRenderBridge&) = delete;
            WorldRenderBridge& operator=(const WorldRenderBridge&) = delete;
        };

        // Flecs world singleton pointing to the owning WorldRenderBridge.
        struct WorldBridgeRef {
            WorldRenderBridge* bridge{nullptr};
        };

        // Thread-local active bridge pointer, set by each ECS thread around its loop
        // so legacy parameterless GetChannel()/GetAnimationLibrary() calls route cleanly.
        inline thread_local WorldRenderBridge* gThreadBridge{nullptr};

        // Default fallback bridge (used only if a caller invokes a parameterless helper
        // outside an App-managed world, preserving backward compatibility for standalone tests).
        inline WorldRenderBridge& GetDefaultBridge() {
            static WorldRenderBridge defaultBridge(WorldRole::Game);
            return defaultBridge;
        }

        // Registered active bridges for GLFW input routing (set by App).
        struct InputRoutingState {
            std::atomic<WorldRenderBridge*> gameBridge{nullptr};
            std::atomic<WorldRenderBridge*> loadingBridge{nullptr};
        };

        inline InputRoutingState& GetInputRoutingState() {
            static InputRoutingState state;
            return state;
        }

        inline void SetThreadActiveBridge(WorldRenderBridge* bridge) {
            gThreadBridge = bridge;
            gThreadChannel = bridge ? &bridge->channel : nullptr;
            gThreadAnimationLibrary = bridge ? &bridge->animationLibrary : nullptr;
            gThreadInputChannel = bridge ? &bridge->inputChannel : nullptr;
        }

        inline void SetDefaultBridge(WorldRenderBridge* bridge) {
            gDefaultChannel.store(bridge ? &bridge->channel : nullptr, std::memory_order_release);
            gDefaultAnimationLibrary.store(bridge ? &bridge->animationLibrary : nullptr, std::memory_order_release);
            gDefaultInputChannel.store(bridge ? &bridge->inputChannel : nullptr, std::memory_order_release);
        }

        inline void SetInputRoutingBridges(WorldRenderBridge* game, WorldRenderBridge* loading) {
            auto& state = GetInputRoutingState();
            state.gameBridge.store(game, std::memory_order_release);
            state.loadingBridge.store(loading, std::memory_order_release);
            SetDefaultBridge(game);
        }

        inline InputChannel& GetActiveInputChannel() {
            const auto& state = GetInputRoutingState();
            const RenderMode mode = GetRenderMode().load(std::memory_order_acquire);
            WorldRenderBridge* target = (mode == RenderMode::Loading)
                ? state.loadingBridge.load(std::memory_order_acquire)
                : state.gameBridge.load(std::memory_order_acquire);
            if (!target) {
                target = state.gameBridge.load(std::memory_order_acquire);
            }
            if (target) {
                return target->inputChannel;
            }
            return GetDefaultBridge().inputChannel;
        }

        inline void AttachWorldBridge(flecs::world& world, WorldRenderBridge& bridge) {
            world.set<WorldBridgeRef>({&bridge});
        }

        inline WorldRenderBridge& GetBridge(const flecs::world& world) {
            if (const auto* ref = world.try_get<WorldBridgeRef>(); ref && ref->bridge) {
                return *ref->bridge;
            }
            if (gThreadBridge) {
                return *gThreadBridge;
            }
            return GetDefaultBridge();
        }

        inline WorldRenderBridge& GetCurrentBridge() {
            if (gThreadBridge) {
                return *gThreadBridge;
            }
            if (auto* game = GetInputRoutingState().gameBridge.load(std::memory_order_acquire)) {
                return *game;
            }
            return GetDefaultBridge();
        }

        inline AnimationLibrary& GetAnimationLibrary(const flecs::world& world) {
            return GetBridge(world).animationLibrary;
        }

        inline InputChannel& GetInputChannel(const flecs::world& world) {
            return GetBridge(world).inputChannel;
        }

    } // namespace Core

    inline Channel& GetChannel(const flecs::world& world) {
        return Core::GetBridge(world).channel;
    }

    inline void DeferWorldAction(const flecs::world& world, std::function<void(flecs::world&)> fn) {
        Core::GetBridge(world).worldActions.push(std::move(fn));
    }

    inline Core::TextMetrics MeasureText(const flecs::world& world, const flecs::entity fontEntity,
                                         const std::string& text, const float size,
                                         const float lineSpacing = 1.0f, const float maxWidth = 0.0f) {
        return Core::GetBridge(world).fontMetrics.measureText(fontEntity.id(), text, size, lineSpacing, maxWidth);
    }

} // namespace Lu
