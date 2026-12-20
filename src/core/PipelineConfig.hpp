#pragma once

#include "Global.hpp"

namespace Lu{

    // Non-transparent (opaque) 3D graphics pipeline configuration.
    // Always writes depth (when depthTestEnable is true) and disables color blending.
    struct GraphicsPipelineConfig{
        std::string name;
        uint32_t capacity{0};

        std::string vertexShader;
        std::string fragmentShader;

        VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        VkPolygonMode polygonMode{VK_POLYGON_MODE_FILL};
        VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
        VkFrontFace frontFace{VK_FRONT_FACE_CLOCKWISE};
        bool depthTestEnable{true};
        VkCompareOp depthCompareOp{VK_COMPARE_OP_LESS_OR_EQUAL};
        // Set false for alpha-tested (discard) pipelines when sharing the depth prepass with the main pass.
        bool enableDepthPrepass{true};

        // Optional custom shadow vertex shader (e.g. for vertex-deforming foliage, cloth, water).
        // Empty = automatically uses the package's standard shadow shader.
        std::string shadowVertexShader{};
        // Optional shadow-pass cull mode override (VK_CULL_MODE_FLAG_BITS_MAX_ENUM = inherit cullMode / default).
        VkCullModeFlags shadowCullMode{VK_CULL_MODE_FLAG_BITS_MAX_ENUM};
    };

    // Transparent 3D graphics pipeline configuration (Weighted Blended OIT).
    // Renders into the WBOIT accumulation and revealage targets with depth writes disabled.
    struct TransparentGraphicsPipelineConfig{
        std::string name;
        uint32_t capacity{0};

        std::string vertexShader;
        std::string fragmentShader;

        VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        VkPolygonMode polygonMode{VK_POLYGON_MODE_FILL};
        VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
        VkFrontFace frontFace{VK_FRONT_FACE_CLOCKWISE};
        bool depthTestEnable{true};
        VkCompareOp depthCompareOp{VK_COMPARE_OP_LESS_OR_EQUAL};

        // Optional custom shadow vertex shader (empty = package standard shadow shader).
        std::string shadowVertexShader{};
        VkCullModeFlags shadowCullMode{VK_CULL_MODE_FLAG_BITS_MAX_ENUM};
    };

    // Half-resolution volumetric 3D graphics pipeline configuration (SDF fire, smoke, glow, fog).
    // Renders into the 1/2-res R16G16B16A16_SFLOAT target (1x MSAA, no depth attachment; shaders sample
    // full-res SceneDepthMap at binding 8) and composites via depth-aware bilateral upsampling.
    struct VolumetricGraphicsPipelineConfig{
        std::string name;
        uint32_t capacity{0};

        std::string vertexShader;
        std::string fragmentShader;

        VkPrimitiveTopology topology{VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
        VkPolygonMode polygonMode{VK_POLYGON_MODE_FILL};
        VkCullModeFlags cullMode{VK_CULL_MODE_NONE};
        VkFrontFace frontFace{VK_FRONT_FACE_CLOCKWISE};
        // Premultiplied "over" default: result = src.rgb + dst.rgb * (1 - src.a).
        // Output alpha = 0 for purely additive glow/sparks, alpha > 0 for fire/smoke.
        VkBlendFactor srcColorBlendFactor{VK_BLEND_FACTOR_ONE};
        VkBlendFactor dstColorBlendFactor{VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};
        VkBlendFactor srcAlphaBlendFactor{VK_BLEND_FACTOR_ONE};
        VkBlendFactor dstAlphaBlendFactor{VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};
    };

    // Non-transparent (opaque) 2D graphics pipeline configuration (Mesh2DPipe).
    // Always writes depth (when depthTestEnable is true) and disables color blending.
    // Supports alphaToCoverageEnable (with MSAA) for crisp, order-independent SDF edges.
    struct Graphics2DPipelineConfig{
        std::string name;
        uint32_t capacity{0};

        std::string vertexShader;
        std::string fragmentShader;

        VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
        VkFrontFace frontFace{VK_FRONT_FACE_CLOCKWISE};
        bool depthTestEnable{true};
        VkCompareOp depthCompareOp{VK_COMPARE_OP_LESS_OR_EQUAL};
        // Alpha to coverage (needs MSAA): anti-aliased edges independent of draw order.
        bool alphaToCoverageEnable{false};
    };

    // Transparent 2D graphics pipeline configuration (Transparent Mesh2DPipe / FontPipe).
    // Always enables color blending and disables depth writes.
    // Rendered sorted back-to-front by Transform2D::positionZ (interleaved across Mesh2D and Font).
    struct TransparentGraphics2DPipelineConfig{
        std::string name;
        uint32_t capacity{0};

        std::string vertexShader;
        std::string fragmentShader;

        VkCullModeFlags cullMode{VK_CULL_MODE_BACK_BIT};
        VkFrontFace frontFace{VK_FRONT_FACE_CLOCKWISE};
        bool depthTestEnable{true};
        VkCompareOp depthCompareOp{VK_COMPARE_OP_LESS_OR_EQUAL};
        // Colour blend factors. Defaults = classic Porter-Duff alpha blending.
        VkBlendFactor srcColorBlendFactor{VK_BLEND_FACTOR_SRC_ALPHA};
        VkBlendFactor dstColorBlendFactor{VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA};
    };

    // Describes a font that is rasterized with FreeType into one atlas texture (App::registerFont).
    struct FontConfig{
        std::string name;                 // name of the flecs entity that Component::Text::font refers to
        std::string filePath;             // .ttf / .otf / ... file (anything FreeType can open)
        uint32_t pixelSize{48};           // size the glyphs are rasterized at; texts are scaled from it
        // true: signed distance field atlas (FreeType >= 2.11), stays sharp when scaled/rotated
        // false: plain 8 bit coverage bitmap, best at exactly Component::Text::size == pixelSize
        bool sdf{true};
        // inclusive unicode ranges that go into the atlas (default: printable ASCII + Latin-1 supplement)
        std::vector<std::pair<uint32_t, uint32_t>> codepointRanges{{32, 126}, {160, 255}};
    };

    struct ComputePipelineConfig{
        std::string name;
        std::string computeShader;
    };
}
