#pragma once

#include "Global.hpp"
#include "WorldRenderBridge.hpp"
#include "TransitionState.hpp"
#include "LoadingProgress.hpp"
#include "Exit.hpp"

#include <chrono>
#include <functional>
#include <thread>

namespace Lu {

    struct LevelTransitionOptions {
        // When true, automatically returns to RenderMode::Game as soon as GPU uploads finish
        // (and minDisplaySeconds has elapsed). When false, the Loading World calls FinishLevelTransition().
        bool autoSwitchToGame{true};
        // Optional minimum time (in seconds) to display the loading screen (useful for fade/visual pacing).
        float minDisplaySeconds{0.0f};
    };

    // Enqueues an action on `world` (runs before `world.progress()` on that world's ECS thread).
    // Completely decoupled from RenderMode::Loading — use this freely during normal gameplay (e.g. inside an
    // observer) to import/unload modules or mutate world structure on the fly without any loading screen.
    inline void DeferWorldActionAndWake(const flecs::world& world, std::function<void(flecs::world&)> fn) {
        auto& bridge = Core::GetBridge(world);
        bridge.worldActions.push(std::move(fn));
        if (bridge.role == Core::WorldRole::Loading) {
            Core::GetTransitionState().notifyLoadingEcs();
        }
    }

    // Runs 2 priming progress(0.0f) ticks on gameWorld so Transform/Mesh/Skeleton/Light/UI systems emit
    // all initial Create* requests and TripleBuffer snapshots, then sends a FIFO LoadingBarrier request
    // so the Background Render Worker signals readiness once all GPU uploads have completed.
    inline void SignalLevelLoadReady(flecs::world& gameWorld, const LevelTransitionOptions& opts = {}) {
        auto& bridge = Core::GetBridge(gameWorld);
        auto& ts = Core::GetTransitionState();

        // Prime 2 ticks with dt = 0 so initial transforms, observers, and GPU Create* requests flush.
        gameWorld.progress(0.0f);
        gameWorld.progress(0.0f);

        const uint64_t token = ts.allocateBarrierToken();
        ts.autoSwitchToGame.store(opts.autoSwitchToGame, std::memory_order_release);
        ts.pendingGameBarrierToken.store(token, std::memory_order_release);

        bridge.channel.send(EcsRequest::LoadingBarrier{token});
        bridge.channel.transfer();
    }

    // Initiates a full dual-world level transition from any Game ECS system or observer:
    //  1. Switches immediately to RenderMode::Loading (Loading World renders next frame).
    //  2. On the Game ECS thread (before progress()), waits for the Active Render Thread to hand gameScene
    //     to the Background Render Worker, executes `transitionAction(gameWorld)` (where the user
    //     explicitly unloads/keeps/imports modules and assets), and runs SignalLevelLoadReady().
    inline void RequestLevelTransition(flecs::world& gameWorld,
                                       std::function<void(flecs::world&)> transitionAction,
                                       const LevelTransitionOptions& opts = {}) {
        auto& ts = Core::GetTransitionState();
        ts.autoSwitchToGame.store(opts.autoSwitchToGame, std::memory_order_release);
        ts.pendingGameBarrierToken.store(0, std::memory_order_release);
        GetLoadingProgress().reset("Loading...");

        if (opts.minDisplaySeconds > 0.0f) {
            const auto deadline = std::chrono::steady_clock::now() +
                std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                    std::chrono::duration<double>(opts.minDisplaySeconds));
            ts.minSwitchTimeNs.store(
                std::chrono::duration_cast<std::chrono::nanoseconds>(deadline.time_since_epoch()).count(),
                std::memory_order_release);
        } else {
            ts.minSwitchTimeNs.store(0, std::memory_order_release);
        }

        // Flip to Loading mode immediately and wake the Loading ECS thread.
        GetRenderMode().store(RenderMode::Loading, std::memory_order_release);
        ts.notifyLoadingEcs();

        // Schedule explicit teardown + import + priming + GPU barrier on the Game ECS thread.
        DeferWorldAction(gameWorld, [fn = std::move(transitionAction), opts](flecs::world& w) {
            auto& state = Core::GetTransitionState();
            // Wait for the Active Render Thread to complete its frame-boundary handoff to Loading mode
            // so outgoing Level N visuals don't flicker while being torn down.
            while (Core::isRunning.load(std::memory_order_relaxed) &&
                   state.activeRenderMode.load(std::memory_order_acquire) != RenderMode::Loading) {
                std::this_thread::yield();
            }
            if (!Core::isRunning.load(std::memory_order_relaxed)) return;

            if (fn) {
                fn(w);
            }
            SignalLevelLoadReady(w, opts);
        });
    }

    // Returns true once the Background Render Worker has finished uploading all Game World
    // resources & instances up to the latest LoadingBarrier.
    inline bool IsLevelLoadReady() {
        return Core::GetTransitionState().isGameReady();
    }

    // Manually completes a level transition (for use when LevelTransitionOptions::autoSwitchToGame == false).
    inline void FinishLevelTransition() {
        auto& ts = Core::GetTransitionState();
        ts.pendingGameBarrierToken.store(0, std::memory_order_release);
        GetRenderMode().store(RenderMode::Game, std::memory_order_release);
    }

} // namespace Lu
