#pragma once

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>

namespace Lu {
namespace Core {

// Thread-safe loading telemetry shared between Game ECS (writer during level
// transition lambdas) and Loading ECS (reader driving UIProgressBar / UILabel).
class LoadingProgress {
public:
    struct Snapshot {
        float progress01{0.0f};
        std::string statusText;
        bool isGameReady{false};
    };

    void reset(const std::string& initialStatus = "Loading...") {
        progress01_.store(0.0f, std::memory_order_release);
        gameReady_.store(false, std::memory_order_release);
        std::lock_guard<std::mutex> lock(statusMutex_);
        statusText_ = initialStatus;
    }

    void set(float progress01, const std::string& statusText) {
        progress01_.store(std::clamp(progress01, 0.0f, 1.0f), std::memory_order_release);
        std::lock_guard<std::mutex> lock(statusMutex_);
        statusText_ = statusText;
    }

    void setProgress(float progress01) {
        progress01_.store(std::clamp(progress01, 0.0f, 1.0f), std::memory_order_release);
    }

    void setStatus(const std::string& statusText) {
        std::lock_guard<std::mutex> lock(statusMutex_);
        statusText_ = statusText;
    }

    void setGameReady(bool ready) {
        gameReady_.store(ready, std::memory_order_release);
    }

    float getProgress() const {
        return progress01_.load(std::memory_order_acquire);
    }

    std::string getStatus() const {
        std::lock_guard<std::mutex> lock(statusMutex_);
        return statusText_;
    }

    bool isGameReady() const {
        return gameReady_.load(std::memory_order_acquire);
    }

    Snapshot snapshot() const {
        Snapshot s;
        s.progress01 = progress01_.load(std::memory_order_acquire);
        s.isGameReady = gameReady_.load(std::memory_order_acquire);
        std::lock_guard<std::mutex> lock(statusMutex_);
        s.statusText = statusText_;
        return s;
    }

private:
    std::atomic<float> progress01_{0.0f};
    std::atomic<bool> gameReady_{false};
    mutable std::mutex statusMutex_;
    std::string statusText_{"Loading..."};
};

inline LoadingProgress& GetLoadingProgress() {
    static LoadingProgress instance;
    return instance;
}

} // namespace Core

inline Core::LoadingProgress& GetLoadingProgress() {
    return Core::GetLoadingProgress();
}

} // namespace Lu
