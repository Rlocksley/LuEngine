#pragma once

#include "Global.hpp"
#include "FontAtlas.hpp"
#include "TextLayout.hpp"
#include "flecs.h"

#include <cmath>
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_map>

namespace Lu {
    namespace Core {

        // Per-world, thread-safe CPU registry of rasterized FontData metrics.
        // Allows ECS systems (e.g. UI layout) to measure text immediately and lock-safely
        // in both Game World and Loading World without ever touching Renderer or FontPackage.
        class FontMetricsRegistry {
        public:
            void registerFont(const flecs::entity_t fontEntity, std::shared_ptr<const FontData> fontData) {
                std::unique_lock lock(mutex);
                fonts[fontEntity] = std::move(fontData);
            }

            void unregisterFont(const flecs::entity_t fontEntity) {
                std::unique_lock lock(mutex);
                fonts.erase(fontEntity);
            }

            std::shared_ptr<const FontData> tryGetFont(const flecs::entity_t fontEntity) const {
                std::shared_lock lock(mutex);
                const auto it = fonts.find(fontEntity);
                return it != fonts.end() ? it->second : nullptr;
            }

            TextMetrics measureText(const flecs::entity_t fontEntity, const std::string& text,
                                    const float size, const float lineSpacing = 1.0f,
                                    const float maxWidth = 0.0f) const {
                const auto data = (fontEntity != 0) ? tryGetFont(fontEntity) : nullptr;
                if (!data) {
                    const float fallbackLine = size * lineSpacing * 1.25f;
                    const float estWidth = static_cast<float>(text.size()) * size * 0.55f;
                    uint32_t estLines = 1u;
                    if (maxWidth > 1.f && estWidth > maxWidth) {
                        estLines = static_cast<uint32_t>(std::ceil(estWidth / maxWidth));
                    }
                    return TextMetrics{
                        {maxWidth > 1.f ? std::min(estWidth, maxWidth) : estWidth,
                         static_cast<float>(estLines) * fallbackLine},
                        estLines,
                        fallbackLine,
                        false
                    };
                }
                return measureTextLayout(*data, text, size, lineSpacing, maxWidth);
            }

        private:
            mutable std::shared_mutex mutex;
            std::unordered_map<flecs::entity_t, std::shared_ptr<const FontData>> fonts;
        };

    } // namespace Core
} // namespace Lu
