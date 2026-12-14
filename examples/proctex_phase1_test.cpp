#include "ProcTex.hpp"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#define PT_CHECK(cond, msg)                                                                  \
    do {                                                                                     \
        if (!(cond)) {                                                                       \
            std::cerr << "[FAIL] " << msg << " (" << __FILE__ << ":" << __LINE__ << ")\n";   \
            return 1;                                                                        \
        }                                                                                    \
    } while (0)

int main() {
    using namespace Lu::ProcTex;
    std::cout << std::unitbuf;
    std::cout << "=== LuEngine Phase 1: Lu::ProcTex Verification ===\n";

    // 1. Verify exact mathematical periodicity of core noise primitives at u=0 vs u=1 and v=0 vs v=1
    {
        float maxErr = 0.0f;
        for (int i = 0; i < 64; ++i) {
            const float t = static_cast<float>(i) / 64.0f;
            maxErr = std::max(maxErr, std::abs(Noise::periodicFbm(0.0f, t, 4, 4, 4, 42u) - Noise::periodicFbm(1.0f, t, 4, 4, 4, 42u)));
            maxErr = std::max(maxErr, std::abs(Noise::periodicFbm(t, 0.0f, 4, 4, 4, 42u) - Noise::periodicFbm(t, 1.0f, 4, 4, 4, 42u)));
            maxErr = std::max(maxErr, std::abs(Noise::periodicRidged(0.0f, t, 6, 6, 4, 99u) - Noise::periodicRidged(1.0f, t, 6, 6, 4, 99u)));
            maxErr = std::max(maxErr, std::abs(Noise::periodicRidged(t, 0.0f, 6, 6, 4, 99u) - Noise::periodicRidged(t, 1.0f, 6, 6, 4, 99u)));
            const auto w0 = Noise::periodicWorley(0.0f, t, 8, 8, 77u);
            const auto w1 = Noise::periodicWorley(1.0f, t, 8, 8, 77u);
            maxErr = std::max(maxErr, std::abs(w0.f1 - w1.f1));
            maxErr = std::max(maxErr, std::abs(w0.edge - w1.edge));
            maxErr = std::max(maxErr, std::abs(Noise::periodicAnisotropicFibers(0.0f, t, 24, 8, 3, 123u, 2)
                                             - Noise::periodicAnisotropicFibers(1.0f, t, 24, 8, 3, 123u, 2)));
            maxErr = std::max(maxErr, std::abs(Noise::periodicAnisotropicFibers(t, 0.0f, 24, 8, 3, 123u, 2)
                                             - Noise::periodicAnisotropicFibers(t, 1.0f, 24, 8, 3, 123u, 2)));
        }
        std::cout << "  [Periodicity] Max noise edge seam error = " << maxErr << "\n";
        PT_CHECK(maxErr < 1e-4f, "Periodic noise primitives must wrap seamlessly across [0,1]");
    }

    // 2. Generate & validate all 14 presets at 256x256 for fast exhaustive pixel checks
    constexpr uint32_t kTestSize = 256u;
    std::vector<PresetId> allPresets;
    const uint32_t count = static_cast<uint32_t>(PresetId::Count);
    allPresets.reserve(count);

    for (uint32_t idx = 0; idx < count; ++idx) {
        const PresetId id = static_cast<PresetId>(idx);
        allPresets.push_back(id);
        const PbrMaterialMaps maps = Presets::generatePreset(id, kTestSize, 0u);

        PT_CHECK(maps.width == kTestSize && maps.height == kTestSize, "Unexpected map dimensions");

        const size_t N = static_cast<size_t>(kTestSize) * kTestSize;
        size_t opaquePixels = 0;
        float maxTranslucency = 0.0f;
        float minNormalZ = 1.0f;

        for (size_t i = 0; i < N; ++i) {
            const glm::vec4& a = maps.albedo.data[i];
            const glm::vec3& n = maps.normal.data[i];
            const float r = maps.roughness.data[i];
            const float ao = maps.ao.data[i];
            const float h = maps.heightMap.data[i];
            const float tr = maps.translucency.data[i];

            PT_CHECK(std::isfinite(a.r) && std::isfinite(a.g) && std::isfinite(a.b) && std::isfinite(a.a),
                     "Non-finite albedo pixel");
            const float nLen = glm::length(n);
            PT_CHECK(std::isfinite(nLen) && std::abs(nLen - 1.0f) < 1e-3f && n.z > 0.0f,
                     "Invalid tangent-space normal");
            PT_CHECK(std::isfinite(r) && r >= 0.0f && r <= 1.0f, "Roughness out of [0,1]");
            PT_CHECK(std::isfinite(ao) && ao >= 0.0f && ao <= 1.0f, "AO out of [0,1]");
            PT_CHECK(std::isfinite(h) && h >= 0.0f && h <= 1.0f, "Height out of [0,1]");
            PT_CHECK(std::isfinite(tr) && tr >= 0.0f && tr <= 1.0f, "Translucency out of [0,1]");

            if (a.a >= 0.45f) ++opaquePixels;
            maxTranslucency = std::max(maxTranslucency, tr);
            minNormalZ = std::min(minNormalZ, n.z);
        }

        const float coverage = static_cast<float>(opaquePixels) / static_cast<float>(N);
        if (maps.hasAlphaCutout) {
            std::cout << "  [Botanical] " << presetName(id)
                      << " coverage=" << (coverage * 100.0f) << "% maxTrans=" << maxTranslucency
                      << " minNz=" << minNormalZ << "\n";
            PT_CHECK(coverage >= 0.15f && coverage <= 0.88f,
                     std::string("Botanical alpha coverage out of expected range for ") + presetName(id));
            PT_CHECK(maxTranslucency >= 0.40f,
                     std::string("Botanical translucency missing for ") + presetName(id));
        } else {
            std::cout << "  [Tileable]  " << presetName(id)
                      << " minNz=" << minNormalZ << "\n";
            PT_CHECK(coverage > 0.999f,
                     std::string("Opaque material should have full alpha for ") + presetName(id));
        }
    }

    // 3. Verify direct in-memory TextureCpu format encoding (SRGB for albedo, UNORM for linear maps)
    {
        const PbrMaterialMaps sample = Presets::generatePreset(PresetId::OakBarkGnarled, 128u);
        const auto texAlbedo = makeTextureCpu(128u, 128u, sample.packAlbedoRgbaSrgb(), VK_FORMAT_R8G8B8A8_SRGB);
        const auto texNormal = makeTextureCpu(128u, 128u, sample.packNormalRgbaUnorm(), VK_FORMAT_R8G8B8A8_UNORM);
        const auto texOrmth  = makeTextureCpu(128u, 128u, sample.packRoughnessPackedRgbaUnorm(), VK_FORMAT_R8G8B8A8_UNORM);
        PT_CHECK(texAlbedo.vkFormat == VK_FORMAT_R8G8B8A8_SRGB && texAlbedo.pixels != nullptr, "Albedo TextureCpu invalid");
        PT_CHECK(texNormal.vkFormat == VK_FORMAT_R8G8B8A8_UNORM && texNormal.pixels != nullptr, "Normal TextureCpu invalid");
        PT_CHECK(texOrmth.vkFormat  == VK_FORMAT_R8G8B8A8_UNORM && texOrmth.pixels != nullptr, "ORMTH TextureCpu invalid");
    }

    // 4. Verify multithreaded disk cache bake & stbi_load round-trip via Lu::Core::TextureCpu
    {
        const std::filesystem::path tmpCache = std::filesystem::temp_directory_path() / "lu_proctex_phase1_test";
        std::error_code ec;
        std::filesystem::remove_all(tmpCache, ec);

        const auto t0 = std::chrono::steady_clock::now();
        const bool baked = bakePresetsToDisk(allPresets, tmpCache, kTestSize, 0u, 0u, /*forceRegenerate=*/true);
        const auto t1 = std::chrono::steady_clock::now();
        const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
        std::cout << "  [Multithreaded Bake] 14 presets (42 PNGs @ " << kTestSize << "x" << kTestSize
                  << ") baked in " << ms << " ms\n";
        PT_CHECK(baked, "bakePresetsToDisk failed");

        for (PresetId id : allPresets) {
            const std::string base = presetName(id);
            Lu::Core::TextureCpu aTex((tmpCache / (base + "_albedo.png")).string());
            Lu::Core::TextureCpu nTex((tmpCache / (base + "_normal.png")).string());
            Lu::Core::TextureCpu oTex((tmpCache / (base + "_ormth.png")).string());
            PT_CHECK(aTex.width == kTestSize && aTex.height == kTestSize && aTex.pixels != nullptr, "Albedo PNG reload failed");
            PT_CHECK(nTex.width == kTestSize && nTex.height == kTestSize && nTex.pixels != nullptr, "Normal PNG reload failed");
            PT_CHECK(oTex.width == kTestSize && oTex.height == kTestSize && oTex.pixels != nullptr, "ORMTH PNG reload failed");
        }

        std::filesystem::remove_all(tmpCache, ec);
    }

    std::cout << "[PASS] Phase 1 Lu::ProcTex verification succeeded!\n";
    return 0;
}
