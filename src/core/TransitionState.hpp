#pragma once

#include "Global.hpp"
#include "WorldRenderBridge.hpp"

#include <atomic>
#include <condition_variable>
#include <mutex>

namespace Lu {
    namespace Core {

        // Cross-thread synchronization state shared between the 4 runtime threads:
        //   1. Active Render Thread (Main/GLFW)
        //   2. Background Render Worker Thread
        //   3. Game ECS Thread
        //   4. Loading ECS Thread
        struct TransitionState {
            // The mode currently active on the Active Render Thread (updated at frame-boundary handoff).
            std::atomic<RenderMode> activeRenderMode{RenderMode::Game};

            // Monotonic LoadingBarrier tokens.
            std::atomic<uint64_t> nextBarrierToken{1};
            std::atomic<uint64_t> pendingGameBarrierToken{0};
            std::atomic<uint64_t> completedGameBarrierToken{0};
            std::atomic<uint64_t> completedLoadingBarrierToken{0};

            // When true, auto-switches back to RenderMode::Game once completedGameBarrierToken >= pendingGameBarrierToken
            // and steady_clock::now() >= minSwitchTimeNs.
            // Set false if the Loading World wants to manually call FinishLevelTransition() (e.g. "Press Any Key").
            std::atomic<bool> autoSwitchToGame{true};
            std::atomic<int64_t> minSwitchTimeNs{0};

            // Wakes the Loading ECS thread when switching to Loading mode, pushing an out-of-ECS lambda
            // to loadingWorld, or shutting down.
            std::mutex loadingEcsWakeMutex;
            std::condition_variable loadingEcsWakeCv;

            void notifyLoadingEcs() {
                loadingEcsWakeCv.notify_all();
            }

            uint64_t allocateBarrierToken() {
                return nextBarrierToken.fetch_add(1, std::memory_order_acq_rel);
            }

            bool isGameReady() const {
                const uint64_t target = pendingGameBarrierToken.load(std::memory_order_acquire);
                if (target == 0) return true;
                return completedGameBarrierToken.load(std::memory_order_acquire) >= target;
            }
        };

        inline TransitionState& GetTransitionState() {
            static TransitionState state;
            return state;
        }

    } // namespace Core
} // namespace Lu
