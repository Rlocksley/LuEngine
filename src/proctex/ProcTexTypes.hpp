#pragma once

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Lu {
namespace ProcTex {

    constexpr float kPi    = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;

    inline int wrapIndex(int i, int n) {
        const int r = i % n;
        return r < 0 ? r + n : r;
    }

    inline int clampIndex(int i, int n) {
        return std::clamp(i, 0, n - 1);
    }

    inline float linearToSrgb(float v) {
        const float c = std::clamp(v, 0.0f, 1.0f);
        return (c <= 0.0031308f) ? (c * 12.92f)
                                 : (1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f);
    }

    inline float srgbToLinear(float s) {
        const float c = std::clamp(s, 0.0f, 1.0f);
        return (c <= 0.04045f) ? (c / 12.92f)
                               : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }

    inline uint8_t linearToSrgbU8(float v) {
        return static_cast<uint8_t>(std::clamp(std::round(linearToSrgb(v) * 255.0f), 0.0f, 255.0f));
    }

    inline uint8_t linearToUnormU8(float v) {
        return static_cast<uint8_t>(std::clamp(std::round(std::clamp(v, 0.0f, 1.0f) * 255.0f), 0.0f, 255.0f));
    }

    // -------------------------------------------------------------------------
    // Single-channel linear floating-point image
    // -------------------------------------------------------------------------
    struct FloatImage1 {
        uint32_t width{0};
        uint32_t height{0};
        std::vector<float> data{};

        FloatImage1() = default;
        FloatImage1(uint32_t w, uint32_t h, float fill = 0.0f)
            : width(w), height(h), data(static_cast<size_t>(w) * h, fill) {}

        bool empty() const { return width == 0 || height == 0 || data.empty(); }

        float& at(uint32_t x, uint32_t y) {
            return data[static_cast<size_t>(y) * width + x];
        }
        float at(uint32_t x, uint32_t y) const {
            return data[static_cast<size_t>(y) * width + x];
        }

        float atWrapped(int x, int y, bool wrap = true) const {
            const int ix = wrap ? wrapIndex(x, static_cast<int>(width))  : clampIndex(x, static_cast<int>(width));
            const int iy = wrap ? wrapIndex(y, static_cast<int>(height)) : clampIndex(y, static_cast<int>(height));
            return data[static_cast<size_t>(iy) * width + static_cast<size_t>(ix)];
        }

        float sampleBilinear(float u, float v, bool wrap = true) const {
            const float fx = u * static_cast<float>(width)  - 0.5f;
            const float fy = v * static_cast<float>(height) - 0.5f;
            const int x0 = static_cast<int>(std::floor(fx));
            const int y0 = static_cast<int>(std::floor(fy));
            const float tx = fx - static_cast<float>(x0);
            const float ty = fy - static_cast<float>(y0);

            const float a = atWrapped(x0,     y0,     wrap);
            const float b = atWrapped(x0 + 1, y0,     wrap);
            const float c = atWrapped(x0,     y0 + 1, wrap);
            const float d = atWrapped(x0 + 1, y0 + 1, wrap);
            return glm::mix(glm::mix(a, b, tx), glm::mix(c, d, tx), ty);
        }

        void normalize(float outMin = 0.0f, float outMax = 1.0f) {
            if (data.empty()) return;
            float lo = data[0], hi = data[0];
            for (float v : data) {
                lo = std::min(lo, v);
                hi = std::max(hi, v);
            }
            const float span = std::max(hi - lo, 1e-6f);
            for (float& v : data) {
                v = outMin + ((v - lo) / span) * (outMax - outMin);
            }
        }
    };

    // -------------------------------------------------------------------------
    // 3-channel linear floating-point image (normals, RGB)
    // -------------------------------------------------------------------------
    struct FloatImage3 {
        uint32_t width{0};
        uint32_t height{0};
        std::vector<glm::vec3> data{};

        FloatImage3() = default;
        FloatImage3(uint32_t w, uint32_t h, const glm::vec3& fill = glm::vec3(0.0f, 0.0f, 1.0f))
            : width(w), height(h), data(static_cast<size_t>(w) * h, fill) {}

        bool empty() const { return width == 0 || height == 0 || data.empty(); }

        glm::vec3& at(uint32_t x, uint32_t y) {
            return data[static_cast<size_t>(y) * width + x];
        }
        const glm::vec3& at(uint32_t x, uint32_t y) const {
            return data[static_cast<size_t>(y) * width + x];
        }

        const glm::vec3& atWrapped(int x, int y, bool wrap = true) const {
            const int ix = wrap ? wrapIndex(x, static_cast<int>(width))  : clampIndex(x, static_cast<int>(width));
            const int iy = wrap ? wrapIndex(y, static_cast<int>(height)) : clampIndex(y, static_cast<int>(height));
            return data[static_cast<size_t>(iy) * width + static_cast<size_t>(ix)];
        }
    };

    // -------------------------------------------------------------------------
    // 4-channel linear floating-point image (RGBA albedo + alpha cutout)
    // -------------------------------------------------------------------------
    struct FloatImage4 {
        uint32_t width{0};
        uint32_t height{0};
        std::vector<glm::vec4> data{};

        FloatImage4() = default;
        FloatImage4(uint32_t w, uint32_t h, const glm::vec4& fill = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f))
            : width(w), height(h), data(static_cast<size_t>(w) * h, fill) {}

        bool empty() const { return width == 0 || height == 0 || data.empty(); }

        glm::vec4& at(uint32_t x, uint32_t y) {
            return data[static_cast<size_t>(y) * width + x];
        }
        const glm::vec4& at(uint32_t x, uint32_t y) const {
            return data[static_cast<size_t>(y) * width + x];
        }

        const glm::vec4& atWrapped(int x, int y, bool wrap = true) const {
            const int ix = wrap ? wrapIndex(x, static_cast<int>(width))  : clampIndex(x, static_cast<int>(width));
            const int iy = wrap ? wrapIndex(y, static_cast<int>(height)) : clampIndex(y, static_cast<int>(height));
            return data[static_cast<size_t>(iy) * width + static_cast<size_t>(ix)];
        }
    };

    // -------------------------------------------------------------------------
    // Complete PBR Material Map Suite
    // -------------------------------------------------------------------------
    struct PbrMaterialMaps {
        uint32_t width{0};
        uint32_t height{0};
        FloatImage4 albedo{};        // Linear RGB + alpha cutout in .a (1.0 if opaque)
        FloatImage3 normal{};        // Tangent-space unit normal in [-1, 1]
        FloatImage1 roughness{};     // Linear perceptual roughness in [0, 1]
        FloatImage1 ao{};            // Ambient occlusion / cavity in [0, 1]
        FloatImage1 heightMap{};     // Height / displacement in [0, 1]
        FloatImage1 translucency{};  // Subsurface scattering mask in [0, 1]
        bool hasAlphaCutout{false};
        bool tileable{true};

        PbrMaterialMaps() = default;
        PbrMaterialMaps(uint32_t w, uint32_t h, bool isTileable = true, bool alphaCutout = false)
            : width(w)
            , height(h)
            , albedo(w, h, glm::vec4(0.5f, 0.5f, 0.5f, 1.0f))
            , normal(w, h, glm::vec3(0.0f, 0.0f, 1.0f))
            , roughness(w, h, 0.8f)
            , ao(w, h, 1.0f)
            , heightMap(w, h, 0.5f)
            , translucency(w, h, 0.0f)
            , hasAlphaCutout(alphaCutout)
            , tileable(isTileable) {}

        // sRGB RGB + linear Alpha (upload as VK_FORMAT_R8G8B8A8_SRGB)
        std::vector<uint8_t> packAlbedoRgbaSrgb() const {
            const size_t n = static_cast<size_t>(width) * height;
            std::vector<uint8_t> out(n * 4u);
            for (size_t i = 0; i < n; ++i) {
                const glm::vec4& c = albedo.data[i];
                out[i * 4u + 0u] = linearToSrgbU8(c.r);
                out[i * 4u + 1u] = linearToSrgbU8(c.g);
                out[i * 4u + 2u] = linearToSrgbU8(c.b);
                out[i * 4u + 3u] = linearToUnormU8(c.a);
            }
            return out;
        }

        // Linear tangent-space normal encoded to [0, 255] (upload as VK_FORMAT_R8G8B8A8_UNORM)
        std::vector<uint8_t> packNormalRgbaUnorm() const {
            const size_t n = static_cast<size_t>(width) * height;
            std::vector<uint8_t> out(n * 4u);
            for (size_t i = 0; i < n; ++i) {
                const glm::vec3 nrm = glm::normalize(normal.data[i]);
                out[i * 4u + 0u] = linearToUnormU8(nrm.x * 0.5f + 0.5f);
                out[i * 4u + 1u] = linearToUnormU8(nrm.y * 0.5f + 0.5f);
                out[i * 4u + 2u] = linearToUnormU8(nrm.z * 0.5f + 0.5f);
                out[i * 4u + 3u] = 255u;
            }
            return out;
        }

        // Packed ORMTH map (upload as VK_FORMAT_R8G8B8A8_UNORM):
        //   R = Roughness (compatible with existing shaders reading .r!)
        //   G = Ambient Occlusion
        //   B = Translucency / Subsurface mask
        //   A = Height
        std::vector<uint8_t> packRoughnessPackedRgbaUnorm() const {
            const size_t n = static_cast<size_t>(width) * height;
            std::vector<uint8_t> out(n * 4u);
            for (size_t i = 0; i < n; ++i) {
                out[i * 4u + 0u] = linearToUnormU8(roughness.data[i]);
                out[i * 4u + 1u] = linearToUnormU8(ao.data[i]);
                out[i * 4u + 2u] = linearToUnormU8(translucency.data[i]);
                out[i * 4u + 3u] = linearToUnormU8(heightMap.data[i]);
            }
            return out;
        }

        static std::vector<uint8_t> packSingleChannelRgbaUnorm(const FloatImage1& img) {
            const size_t n = static_cast<size_t>(img.width) * img.height;
            std::vector<uint8_t> out(n * 4u);
            for (size_t i = 0; i < n; ++i) {
                const uint8_t b = linearToUnormU8(img.data[i]);
                out[i * 4u + 0u] = b;
                out[i * 4u + 1u] = b;
                out[i * 4u + 2u] = b;
                out[i * 4u + 3u] = 255u;
            }
            return out;
        }
    };

} // namespace ProcTex
} // namespace Lu
