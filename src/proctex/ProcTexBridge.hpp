#pragma once

#include "ProcTexTypes.hpp"
#include "ProcTexPresets.hpp"
#include "ResourceHelpers.hpp"
#include "Texture.hpp"
#include "component/Material.hpp"
#include "flecs.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace Lu {
namespace ProcTex {

    constexpr const char* kDefaultCacheDir = "asset/texture/proctex";
    constexpr const char* kCacheVersionTag = "proctex_v1";

    struct RegisteredPbrSet {
        flecs::entity albedo{};           // VK_FORMAT_R8G8B8A8_SRGB  (RGB = sRGB Albedo, A = linear Alpha Cutout)
        flecs::entity normal{};           // VK_FORMAT_R8G8B8A8_UNORM (RGB = Tangent-Space Normal)
        flecs::entity roughnessPacked{};  // VK_FORMAT_R8G8B8A8_UNORM (R = Roughness, G = AO, B = Translucency, A = Height)
    };

    namespace Io {

        inline uint32_t crc32Update(uint32_t crc, const uint8_t* data, size_t len) {
            static uint32_t table[256];
            static bool initialized = false;
            if (!initialized) {
                for (uint32_t n = 0; n < 256; ++n) {
                    uint32_t c = n;
                    for (int k = 0; k < 8; ++k) {
                        c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
                    }
                    table[n] = c;
                }
                initialized = true;
            }
            uint32_t c = crc;
            for (size_t i = 0; i < len; ++i) {
                c = table[(c ^ data[i]) & 0xffu] ^ (c >> 8);
            }
            return c;
        }

        inline void appendBE32(std::vector<uint8_t>& out, uint32_t v) {
            out.push_back(static_cast<uint8_t>((v >> 24) & 0xffu));
            out.push_back(static_cast<uint8_t>((v >> 16) & 0xffu));
            out.push_back(static_cast<uint8_t>((v >> 8) & 0xffu));
            out.push_back(static_cast<uint8_t>(v & 0xffu));
        }

        inline void appendPngChunk(std::vector<uint8_t>& out, const char type[4],
                                   const uint8_t* data, size_t len) {
            appendBE32(out, static_cast<uint32_t>(len));
            const size_t typePos = out.size();
            out.insert(out.end(), type, type + 4);
            if (len > 0) out.insert(out.end(), data, data + len);
            const uint32_t crc = crc32Update(0xffffffffu, out.data() + typePos, 4 + len) ^ 0xffffffffu;
            appendBE32(out, crc);
        }

        inline bool writePngRgba(const std::filesystem::path& path,
                                 uint32_t width, uint32_t height,
                                 const std::vector<uint8_t>& rgba) {
            if (rgba.size() != static_cast<size_t>(width) * height * 4u) return false;
            const size_t rowBytes = static_cast<size_t>(width) * 4u;
            const size_t rawSize  = static_cast<size_t>(height) * (1u + rowBytes);
            std::vector<uint8_t> raw;
            raw.reserve(rawSize);
            for (uint32_t y = 0; y < height; ++y) {
                raw.push_back(0u); // filter type None
                const uint8_t* row = rgba.data() + static_cast<size_t>(y) * rowBytes;
                raw.insert(raw.end(), row, row + rowBytes);
            }

            std::vector<uint8_t> zlib;
            zlib.reserve(raw.size() + (raw.size() / 65535u + 2u) * 5u + 6u);
            zlib.push_back(0x78u);
            zlib.push_back(0x01u);

            uint32_t adlerA = 1u, adlerB = 0u;
            for (uint8_t b : raw) {
                adlerA = (adlerA + b) % 65521u;
                adlerB = (adlerB + adlerA) % 65521u;
            }

            size_t pos = 0;
            while (pos < raw.size()) {
                const size_t chunkLen = std::min<size_t>(65535u, raw.size() - pos);
                const bool isLast = (pos + chunkLen >= raw.size());
                zlib.push_back(isLast ? 0x01u : 0x00u);
                const uint16_t len16 = static_cast<uint16_t>(chunkLen);
                const uint16_t nlen16 = static_cast<uint16_t>(~len16);
                zlib.push_back(static_cast<uint8_t>(len16 & 0xffu));
                zlib.push_back(static_cast<uint8_t>((len16 >> 8) & 0xffu));
                zlib.push_back(static_cast<uint8_t>(nlen16 & 0xffu));
                zlib.push_back(static_cast<uint8_t>((nlen16 >> 8) & 0xffu));
                zlib.insert(zlib.end(), raw.begin() + pos, raw.begin() + pos + chunkLen);
                pos += chunkLen;
            }
            appendBE32(zlib, (adlerB << 16) | adlerA);

            std::vector<uint8_t> png;
            png.reserve(zlib.size() + 64u);
            static constexpr uint8_t kSig[8] = {137, 80, 78, 71, 13, 10, 26, 10};
            png.insert(png.end(), kSig, kSig + 8);

            std::vector<uint8_t> ihdr;
            appendBE32(ihdr, width);
            appendBE32(ihdr, height);
            ihdr.push_back(8u); // bit depth
            ihdr.push_back(6u); // RGBA
            ihdr.push_back(0u);
            ihdr.push_back(0u);
            ihdr.push_back(0u);
            appendPngChunk(png, "IHDR", ihdr.data(), ihdr.size());
            appendPngChunk(png, "IDAT", zlib.data(), zlib.size());
            appendPngChunk(png, "IEND", nullptr, 0);

            std::ofstream ofs(path, std::ios::binary);
            if (!ofs) return false;
            ofs.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
            return ofs.good();
        }

        inline bool savePbrMaterialMaps(const std::filesystem::path& dir,
                                        const std::string& baseName,
                                        const PbrMaterialMaps& maps) {
            return writePngRgba(dir / (baseName + "_albedo.png"), maps.width, maps.height, maps.packAlbedoRgbaSrgb())
                && writePngRgba(dir / (baseName + "_normal.png"), maps.width, maps.height, maps.packNormalRgbaUnorm())
                && writePngRgba(dir / (baseName + "_ormth.png"),  maps.width, maps.height, maps.packRoughnessPackedRgbaUnorm());
        }

    } // namespace Io

    // -------------------------------------------------------------------------
    // Direct in-memory TextureCpu construction with accurate VkFormat
    // -------------------------------------------------------------------------
    inline Lu::Core::TextureCpu makeTextureCpu(uint32_t width, uint32_t height,
                                               const std::vector<uint8_t>& rgba,
                                               VkFormat format) {
        const size_t bytes = static_cast<size_t>(width) * height * 4u;
        std::shared_ptr<uint8_t[]> buf(new uint8_t[bytes]);
        std::memcpy(buf.get(), rgba.data(), bytes);
        Lu::Core::TextureCpu tex(width, height, std::move(buf));
        tex.vkFormat = format;
        return tex;
    }

    // Registers an already-generated PbrMaterialMaps directly into LuEngine GPU textures (zero disk I/O)
    inline RegisteredPbrSet registerMaterialSet(flecs::world& world,
                                                const std::string& namePrefix,
                                                const PbrMaterialMaps& maps) {
        RegisteredPbrSet set{};
        set.albedo = Lu::Assets::registerTexture(
            world, namePrefix + "::Albedo",
            makeTextureCpu(maps.width, maps.height, maps.packAlbedoRgbaSrgb(), VK_FORMAT_R8G8B8A8_SRGB));
        set.normal = Lu::Assets::registerTexture(
            world, namePrefix + "::Normal",
            makeTextureCpu(maps.width, maps.height, maps.packNormalRgbaUnorm(), VK_FORMAT_R8G8B8A8_UNORM));
        set.roughnessPacked = Lu::Assets::registerTexture(
            world, namePrefix + "::ORMTH",
            makeTextureCpu(maps.width, maps.height, maps.packRoughnessPackedRgbaUnorm(), VK_FORMAT_R8G8B8A8_UNORM));
        return set;
    }

    // -------------------------------------------------------------------------
    // Multithreaded Disk Cache Baking
    // -------------------------------------------------------------------------
    inline bool bakePresetsToDisk(const std::vector<PresetId>& presets,
                                  const std::filesystem::path& cacheDir = kDefaultCacheDir,
                                  uint32_t size = 1024u,
                                  uint32_t seedOffset = 0u,
                                  uint32_t numThreads = 0u,
                                  bool forceRegenerate = false) {
        std::error_code ec;
        std::filesystem::create_directories(cacheDir, ec);
        if (ec) {
            std::cerr << "[ProcTex] Failed to create cache dir: " << cacheDir << "\n";
            return false;
        }

        const std::string stampName = std::string(".") + kCacheVersionTag + "_"
                                    + std::to_string(size) + "_" + std::to_string(seedOffset);
        const auto stampPath = cacheDir / stampName;
        const bool needRegenAll = forceRegenerate || !std::filesystem::exists(stampPath);

        std::vector<PresetId> pending;
        for (PresetId id : presets) {
            const std::string base = presetName(id);
            const bool exists = std::filesystem::exists(cacheDir / (base + "_albedo.png"))
                             && std::filesystem::exists(cacheDir / (base + "_normal.png"))
                             && std::filesystem::exists(cacheDir / (base + "_ormth.png"));
            if (needRegenAll || !exists) {
                pending.push_back(id);
            }
        }
        if (pending.empty()) return true;

        const uint32_t hw = std::max(1u, std::thread::hardware_concurrency());
        const uint32_t workers = std::min<uint32_t>(
            (numThreads > 0u) ? numThreads : hw,
            static_cast<uint32_t>(pending.size()));

        std::atomic<size_t> nextIdx{0};
        std::atomic<bool> allOk{true};

        std::vector<std::thread> threads;
        threads.reserve(workers);
        for (uint32_t t = 0; t < workers; ++t) {
            threads.emplace_back([&]() {
                while (true) {
                    const size_t i = nextIdx.fetch_add(1);
                    if (i >= pending.size()) break;
                    const PresetId id = pending[i];
                    const PbrMaterialMaps maps = Presets::generatePreset(id, size, seedOffset);
                    if (!Io::savePbrMaterialMaps(cacheDir, presetName(id), maps)) {
                        allOk.store(false);
                    }
                }
            });
        }
        for (auto& th : threads) th.join();

        if (allOk.load()) {
            std::ofstream ofs(stampPath);
            ofs << kCacheVersionTag << " size=" << size << " seed=" << seedOffset << "\n";
        }
        return allOk.load();
    }

    // Loads a cached preset from disk with exact linear VkFormat for Normal/ORMTH,
    // or falls back to direct in-memory synthesis if not present on disk.
    inline RegisteredPbrSet loadOrSynthesizePreset(flecs::world& world,
                                                   const std::string& namePrefix,
                                                   PresetId id,
                                                   const std::filesystem::path& cacheDir = kDefaultCacheDir,
                                                   uint32_t size = 1024u,
                                                   uint32_t seedOffset = 0u) {
        const std::string base = presetName(id);
        const auto albedoPath = cacheDir / (base + "_albedo.png");
        const auto normalPath = cacheDir / (base + "_normal.png");
        const auto ormthPath  = cacheDir / (base + "_ormth.png");

        if (std::filesystem::exists(albedoPath) &&
            std::filesystem::exists(normalPath) &&
            std::filesystem::exists(ormthPath)) {
            Lu::Core::TextureCpu albedoTex(albedoPath.string());
            albedoTex.vkFormat = VK_FORMAT_R8G8B8A8_SRGB;

            Lu::Core::TextureCpu normalTex(normalPath.string());
            normalTex.vkFormat = VK_FORMAT_R8G8B8A8_UNORM;

            Lu::Core::TextureCpu ormthTex(ormthPath.string());
            ormthTex.vkFormat = VK_FORMAT_R8G8B8A8_UNORM;

            RegisteredPbrSet set{};
            set.albedo          = Lu::Assets::registerTexture(world, namePrefix + "::Albedo", std::move(albedoTex));
            set.normal          = Lu::Assets::registerTexture(world, namePrefix + "::Normal", std::move(normalTex));
            set.roughnessPacked = Lu::Assets::registerTexture(world, namePrefix + "::ORMTH",  std::move(ormthTex));
            return set;
        }

        const PbrMaterialMaps maps = Presets::generatePreset(id, size, seedOffset);
        return registerMaterialSet(world, namePrefix, maps);
    }

    inline Lu::Component::Material makeMaterial(const RegisteredPbrSet& set,
                                                const glm::vec4& albedoTint = glm::vec4(1.0f),
                                                const glm::vec4& ambient = glm::vec4(0.18f, 0.20f, 0.22f, 1.0f),
                                                float roughness = 0.85f,
                                                float metallic = 0.0f) {
        Lu::Component::Material m{};
        m.textures[0] = set.albedo;
        m.textures[1] = set.normal;
        m.textures[2] = set.roughnessPacked;
        m.albedo = albedoTint;
        m.ambient = ambient;
        m.roughness = roughness;
        m.metallic = metallic;
        return m;
    }

} // namespace ProcTex
} // namespace Lu
