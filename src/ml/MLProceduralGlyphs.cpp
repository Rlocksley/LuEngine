#include "MLProceduralGlyphs.hpp"
#include "Global.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <cmath>
#include <filesystem>

namespace Lu::ML {

    namespace {

        std::vector<std::string> discoverFontFiles() {
            std::vector<std::string> found;
            auto tryAdd = [&](const std::string& p) {
                if (std::filesystem::exists(p)) {
                    found.push_back(p);
                }
            };

            // Check bundled asset/ fonts first
            if (std::filesystem::exists("asset")) {
                for (const auto& entry : std::filesystem::recursive_directory_iterator("asset")) {
                    if (!entry.is_regular_file()) continue;
                    const auto ext = entry.path().extension().string();
                    if (ext == ".ttf" || ext == ".otf" || ext == ".TTF" || ext == ".OTF") {
                        found.push_back(entry.path().string());
                    }
                }
            }

            // Diverse Windows system fonts (sans-serif, bold, serif, monospace)
            const char* sysFonts[] = {
                "C:/Windows/Fonts/segoeui.ttf",
                "C:/Windows/Fonts/segoeuib.ttf",
                "C:/Windows/Fonts/arial.ttf",
                "C:/Windows/Fonts/arialbd.ttf",
                "C:/Windows/Fonts/consola.ttf",
                "C:/Windows/Fonts/verdana.ttf",
                "C:/Windows/Fonts/calibri.ttf",
                "C:/Windows/Fonts/georgia.ttf"
            };
            for (const char* p : sysFonts) tryAdd(p);
            return found;
        }

        void rasterizeGlyphCentered(FT_Face face, char ch, uint32_t dim, std::vector<float>& out) {
            out.assign(dim * dim, 0.0f);
            if (FT_Load_Char(face, static_cast<FT_ULong>(ch), FT_LOAD_RENDER) != 0) {
                return;
            }
            const FT_Bitmap& bm = face->glyph->bitmap;
            if (bm.width == 0 || bm.rows == 0 || !bm.buffer) return;

            const int offX = (static_cast<int>(dim) - static_cast<int>(bm.width)) / 2;
            const int offY = (static_cast<int>(dim) - static_cast<int>(bm.rows)) / 2;
            for (uint32_t r = 0; r < bm.rows; ++r) {
                const int dstY = offY + static_cast<int>(r);
                if (dstY < 0 || dstY >= static_cast<int>(dim)) continue;
                for (uint32_t c = 0; c < bm.width; ++c) {
                    const int dstX = offX + static_cast<int>(c);
                    if (dstX < 0 || dstX >= static_cast<int>(dim)) continue;
                    const uint8_t px = bm.buffer[r * static_cast<uint32_t>(std::abs(bm.pitch)) + c];
                    out[static_cast<size_t>(dstY) * dim + static_cast<size_t>(dstX)] = static_cast<float>(px) / 255.0f;
                }
            }
        }

        float sampleBilinear(const std::vector<float>& img, uint32_t dim, float x, float y) {
            if (x < 0.0f || y < 0.0f || x >= static_cast<float>(dim - 1u) || y >= static_cast<float>(dim - 1u)) {
                return 0.0f;
            }
            const uint32_t x0 = static_cast<uint32_t>(x);
            const uint32_t y0 = static_cast<uint32_t>(y);
            const uint32_t x1 = std::min(x0 + 1u, dim - 1u);
            const uint32_t y1 = std::min(y0 + 1u, dim - 1u);
            const float fx = x - static_cast<float>(x0);
            const float fy = y - static_cast<float>(y0);

            const float v00 = img[y0 * dim + x0];
            const float v10 = img[y0 * dim + x1];
            const float v01 = img[y1 * dim + x0];
            const float v11 = img[y1 * dim + x1];
            return (v00 * (1.0f - fx) + v10 * fx) * (1.0f - fy) +
                   (v01 * (1.0f - fx) + v11 * fx) * fy;
        }

    } // namespace

    ProceduralGlyphGenerator::ProceduralGlyphGenerator(
        GlyphDatasetMode mode,
        uint32_t imgSize,
        GlyphAugmentConfig augCfg,
        uint32_t trainSeed,
        uint32_t valSeed)
        : mode_(mode)
        , imgSize_(imgSize)
        , aug_(augCfg)
        , trainRng_(trainSeed)
        , valRng_(valSeed) {
        loadFonts();
    }

    void ProceduralGlyphGenerator::loadFonts() {
        FT_Library ft = nullptr;
        LU_ASSERT(FT_Init_FreeType(&ft) == 0, "ProceduralGlyphGenerator", "loadFonts", "FT_Init_FreeType failed.");

        const auto paths = discoverFontFiles();
        for (const auto& path : paths) {
            FT_Face face = nullptr;
            if (FT_New_Face(ft, path.c_str(), 0, &face) != 0) continue;

            // Render at 34px inside 48x48 canvas (~70% fill, clean room for rotation/shear)
            FT_Set_Pixel_Sizes(face, 0, 34);

            FontBank bank{};
            bank.fontName = std::filesystem::path(path).filename().string();
            bank.digits.resize(10);
            for (uint32_t d = 0; d < 10; ++d) {
                rasterizeGlyphCentered(face, static_cast<char>('0' + d), BaseBitmap::kBaseDim, bank.digits[d].data);
            }
            bank.letters.resize(26);
            for (uint32_t l = 0; l < 26; ++l) {
                rasterizeGlyphCentered(face, static_cast<char>('A' + l), BaseBitmap::kBaseDim, bank.letters[l].data);
            }
            fontTemplates_.push_back(std::move(bank));
            FT_Done_Face(face);
        }

        FT_Done_FreeType(ft);
        LU_ASSERT(!fontTemplates_.empty(), "ProceduralGlyphGenerator", "loadFonts",
            "No readable .ttf/.otf font found for procedural glyph generation.");
    }

    void ProceduralGlyphGenerator::setMode(GlyphDatasetMode mode) {
        mode_ = mode;
    }

    char ProceduralGlyphGenerator::labelToChar(uint32_t label) const noexcept {
        if (mode_ == GlyphDatasetMode::Digits0To9) {
            return static_cast<char>('0' + (label % 10u));
        }
        return static_cast<char>('A' + (label % 26u));
    }

    void ProceduralGlyphGenerator::resetValidationStream(uint32_t seed) {
        valRng_.seed(seed);
    }

    GlyphSample ProceduralGlyphGenerator::sampleInternal(uint32_t classIdx, std::mt19937& rng, bool applyAugment) const {
        const uint32_t nClasses = numClasses();
        const uint32_t label = classIdx % nClasses;
        std::uniform_int_distribution<uint32_t> fontDist(0u, static_cast<uint32_t>(fontTemplates_.size() - 1u));
        const uint32_t fontIdx = fontDist(rng);

        const auto& bank = fontTemplates_[fontIdx];
        const auto& src = (mode_ == GlyphDatasetMode::Digits0To9) ? bank.digits[label].data : bank.letters[label].data;

        float angleRad = 0.0f;
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float tx = 0.0f;
        float ty = 0.0f;
        float shearX = 0.0f;
        int morphOp = 0; // -1=erode, 0=none, +1=dilate

        if (applyAugment) {
            constexpr float kDegToRad = 3.14159265f / 180.0f;
            std::uniform_real_distribution<float> rotDist(-aug_.maxRotationDeg, aug_.maxRotationDeg);
            std::uniform_real_distribution<float> scDist(aug_.minScale, aug_.maxScale);
            std::uniform_real_distribution<float> trDist(-aug_.maxTranslatePx, aug_.maxTranslatePx);
            std::uniform_real_distribution<float> shDist(-aug_.maxShear, aug_.maxShear);
            std::uniform_real_distribution<float> u01(0.0f, 1.0f);

            angleRad = rotDist(rng) * kDegToRad;
            scaleX = scDist(rng);
            scaleY = scDist(rng);
            tx = trDist(rng);
            ty = trDist(rng);
            shearX = shDist(rng);
            if (u01(rng) < aug_.strokeJitterProb) {
                morphOp = (u01(rng) < 0.5f) ? 1 : -1;
            }
        }

        const float cosA = std::cos(-angleRad);
        const float sinA = std::sin(-angleRad);
        const float invSx = 1.0f / std::max(scaleX, 0.25f);
        const float invSy = 1.0f / std::max(scaleY, 0.25f);
        const float outCenter = 0.5f * static_cast<float>(imgSize_ - 1u);
        const float srcCenter = 0.5f * static_cast<float>(BaseBitmap::kBaseDim - 1u);
        const float baseRatio = static_cast<float>(BaseBitmap::kBaseDim) / static_cast<float>(imgSize_);

        std::vector<float> buf(imgSize_ * imgSize_, 0.0f);
        for (uint32_t y = 0; y < imgSize_; ++y) {
            const float dy = (static_cast<float>(y) - outCenter - ty) * baseRatio;
            for (uint32_t x = 0; x < imgSize_; ++x) {
                const float dx = (static_cast<float>(x) - outCenter - tx) * baseRatio;
                // Inverse shear -> inverse rotation -> inverse scale
                const float ux = dx - shearX * dy;
                const float uy = dy;
                const float rx = (cosA * ux - sinA * uy) * invSx + srcCenter;
                const float ry = (sinA * ux + cosA * uy) * invSy + srcCenter;
                buf[y * imgSize_ + x] = sampleBilinear(src, BaseBitmap::kBaseDim, rx, ry);
            }
        }

        // Optional soft morphological stroke thickness jitter
        if (morphOp != 0) {
            std::vector<float> morphed(buf.size(), 0.0f);
            for (uint32_t y = 0; y < imgSize_; ++y) {
                for (uint32_t x = 0; x < imgSize_; ++x) {
                    const float c = buf[y * imgSize_ + x];
                    float ext = c;
                    for (int oy = -1; oy <= 1; ++oy) {
                        const int ny = static_cast<int>(y) + oy;
                        if (ny < 0 || ny >= static_cast<int>(imgSize_)) continue;
                        for (int ox = -1; ox <= 1; ++ox) {
                            const int nx = static_cast<int>(x) + ox;
                            if (nx < 0 || nx >= static_cast<int>(imgSize_)) continue;
                            const float nb = buf[static_cast<size_t>(ny) * imgSize_ + static_cast<size_t>(nx)];
                            ext = (morphOp > 0) ? std::max(ext, nb) : std::min(ext, nb);
                        }
                    }
                    // Blend 45% toward dilated/eroded neighbor for subtle stroke thickness variation
                    morphed[y * imgSize_ + x] = c * 0.55f + ext * 0.45f;
                }
            }
            buf.swap(morphed);
        }

        // Optional light Gaussian noise & normalization
        std::normal_distribution<float> noiseDist(0.0f, aug_.noiseStddev);
        for (float& v : buf) {
            if (applyAugment && aug_.noiseStddev > 0.0f) {
                v = std::clamp(v + noiseDist(rng), 0.0f, 1.0f);
            }
            if (aug_.normalizeSigned) {
                v = v * 2.0f - 1.0f; // [-1, 1] for Tanh LeNet-5
            }
        }

        GlyphSample sample{};
        sample.pixels = std::move(buf);
        sample.label = label;
        sample.glyphChar = labelToChar(label);
        sample.fontIndex = fontIdx;
        return sample;
    }

    GlyphSample ProceduralGlyphGenerator::generateSampleForClass(
        uint32_t classIdx, bool fromValidationStream, bool applyAugment) {
        return sampleInternal(classIdx, fromValidationStream ? valRng_ : trainRng_, applyAugment);
    }

    GlyphSample ProceduralGlyphGenerator::generateRandomSample(
        bool fromValidationStream, bool applyAugment) {
        auto& rng = fromValidationStream ? valRng_ : trainRng_;
        std::uniform_int_distribution<uint32_t> clsDist(0u, numClasses() - 1u);
        return sampleInternal(clsDist(rng), rng, applyAugment);
    }

    GlyphBatch ProceduralGlyphGenerator::generateBatch(
        uint32_t batchSize, bool fromValidationStream, bool applyAugment) {
        GlyphBatch batch{};
        batch.batchSize = batchSize;
        batch.imgSize = imgSize_;
        batch.images.resize(static_cast<size_t>(batchSize) * imgSize_ * imgSize_);
        batch.labels.resize(batchSize);
        batch.chars.resize(batchSize);

        const size_t stride = static_cast<size_t>(imgSize_) * imgSize_;
        for (uint32_t i = 0; i < batchSize; ++i) {
            auto s = generateRandomSample(fromValidationStream, applyAugment);
            std::copy(s.pixels.begin(), s.pixels.end(), batch.images.begin() + static_cast<size_t>(i) * stride);
            batch.labels[i] = s.label;
            batch.chars[i] = s.glyphChar;
        }
        return batch;
    }

} // namespace Lu::ML
