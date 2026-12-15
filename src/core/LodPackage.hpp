#pragma once

#include "Global.hpp"
#include "Constant.hpp"
#include "Buffer.hpp"
#include "Command.hpp"
#include "RenderSceneConfig.hpp"

namespace Lu {
    namespace Core {

        // Owns the scene's active Tier 1 LodConfig and its GPU uniform buffer (LodConfigGpu),
        // shared by MeshPackage, SkeletonPackage, MultiMeshPackage, and VirtualShadowPackage.
        class LodPackage {
        private:
            LodConfig currentConfig;
            DualBuffer<LodConfigGpu> configBuffer;
            uint32_t dirtyFrames{MAX_FRAMES_IN_FLIGHT};

        public:
            explicit LodPackage(const LodConfig& initialConfig = LodConfig::FromPreset(LodQualityPreset::High))
                : currentConfig(initialConfig),
                  configBuffer(1, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)
            {}

            void update(const LodConfig& newConfig) {
                currentConfig = newConfig;
                dirtyFrames = MAX_FRAMES_IN_FLIGHT;
            }

            void copy(const uint32_t frameIndex, const Command& cmd) {
                if (dirtyFrames == 0u) {
                    return;
                }
                configBuffer.push_back(frameIndex, currentConfig.toGpu());
                configBuffer.copyToGpu(frameIndex, cmd);
                --dirtyFrames;
            }

            const DualBuffer<LodConfigGpu>& getConfigBuffer() const { return configBuffer; }
            const LodConfig& getConfig() const { return currentConfig; }
        };

    } // namespace Core
} // namespace Lu
