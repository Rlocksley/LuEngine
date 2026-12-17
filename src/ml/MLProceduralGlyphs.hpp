#pragma once

#include <cstdint>
#include <random>
#include <string>
#include <vector>

namespace Lu::ML {

    enum class GlyphDatasetMode : uint8_t {
        Digits0To9  = 0, // 10 classes: '0'..'9'
        LettersAToZ = 1  // 26 classes: 'A'..'Z'
    };

    struct GlyphAugmentConfig {
        float maxRotationDeg{15.0f};
        float minScale{0.85f};
        float maxScale{1.15f};
        float maxTranslatePx{2.5f};
        float maxShear{0.12f};
        float strokeJitterProb{0.35f}; // 3x3 soft dilation / erosion
        float noiseStddev{0.03f};
        bool  normalizeSigned{true};   // true: [-1, 1] (Tanh LeNet), false: [0, 1] (ReLU)
    };

    struct GlyphSample {
        std::vector<float> pixels{}; // [imgSize * imgSize]
        uint32_t label{0};
        char     glyphChar{'0'};
        uint32_t fontIndex{0};
    };

    struct GlyphBatch {
        uint32_t batchSize{0};
        uint32_t imgSize{32};
        std::vector<float>    images{}; // [batchSize * imgSize * imgSize] NCHW (C=1)
        std::vector<uint32_t> labels{}; // [batchSize]
        std::vector<char>     chars{};  // [batchSize]
    };

    // Zero-external-dataset FreeType procedural glyph generator with stochastic spatial augmentations.
    // Pre-rasterizes clean high-res base templates across multiple fonts for sub-millisecond batch generation.
    class ProceduralGlyphGenerator {
    public:
        explicit ProceduralGlyphGenerator(
            GlyphDatasetMode mode = GlyphDatasetMode::Digits0To9,
            uint32_t imgSize = 32u,
            GlyphAugmentConfig augCfg = {},
            uint32_t trainSeed = 1001u,
            uint32_t valSeed = 99991u);

        void setMode(GlyphDatasetMode mode);
        GlyphDatasetMode mode() const noexcept { return mode_; }
        uint32_t numClasses() const noexcept { return (mode_ == GlyphDatasetMode::Digits0To9) ? 10u : 26u; }
        uint32_t imgSize() const noexcept { return imgSize_; }
        uint32_t loadedFontCount() const noexcept { return static_cast<uint32_t>(fontTemplates_.size()); }
        GlyphAugmentConfig& augmentConfig() noexcept { return aug_; }
        const GlyphAugmentConfig& augmentConfig() const noexcept { return aug_; }

        char labelToChar(uint32_t label) const noexcept;

        // Resets the held-out validation RNG so validation accuracy measurements are reproducible.
        void resetValidationStream(uint32_t seed = 99991u);

        GlyphSample generateSampleForClass(uint32_t classIdx, bool fromValidationStream = false, bool applyAugment = true);
        GlyphSample generateRandomSample(bool fromValidationStream = false, bool applyAugment = true);
        GlyphBatch  generateBatch(uint32_t batchSize, bool fromValidationStream = false, bool applyAugment = true);

    private:
        struct BaseBitmap {
            static constexpr uint32_t kBaseDim = 48u;
            std::vector<float> data; // [48 * 48] in [0, 1]
        };
        struct FontBank {
            std::string fontName;
            std::vector<BaseBitmap> digits;  // 10 ('0'..'9')
            std::vector<BaseBitmap> letters; // 26 ('A'..'Z')
        };

        void loadFonts();
        GlyphSample sampleInternal(uint32_t classIdx, std::mt19937& rng, bool applyAugment) const;

        GlyphDatasetMode mode_{GlyphDatasetMode::Digits0To9};
        uint32_t imgSize_{32};
        GlyphAugmentConfig aug_{};
        std::mt19937 trainRng_{1001u};
        std::mt19937 valRng_{99991u};
        std::vector<FontBank> fontTemplates_{};
    };

} // namespace Lu::ML
