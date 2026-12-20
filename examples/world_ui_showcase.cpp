#include "App.hpp"
#include "Shape.hpp"
#include "WorldUIHelpers.hpp"
#include "component/Transform.hpp"
#include "component/TransformGpu.hpp"
#include "component/Static.hpp"
#include "component/Mesh.hpp"
#include "component/Material.hpp"
#include "component/Light.hpp"
#include "component/InputState.hpp"
#include "component/WorldUI.hpp"
#include "FlyingCamera.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace WorldUIShowcase {

static std::string findFont(int argc, char** argv) {
    std::vector<std::string> candidates;
    if (argc > 1) candidates.push_back(argv[1]);
    candidates.insert(candidates.end(), {
        "C:/Windows/Fonts/arial.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/TTF/DejaVuSans.ttf",
        "/Library/Fonts/Arial.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf"
    });
    for (const auto& path : candidates) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

// Generates a crisp 128x128 RGBA smiley emoji texture procedurally (no external PNG required).
static Lu::CpuTexture makeSmileyEmojiTexture() {
    constexpr uint32_t W = 128;
    constexpr uint32_t H = 128;
    std::shared_ptr<uint8_t[]> pixels(new uint8_t[W * H * 4u]());

    auto blend = [&](uint32_t x, uint32_t y, float r, float g, float b, float a) {
        if (a <= 0.0f) return;
        const size_t idx = (static_cast<size_t>(y) * W + x) * 4u;
        const float dstA = pixels[idx + 3] / 255.0f;
        const float outA = a + dstA * (1.0f - a);
        if (outA <= 0.0001f) return;
        const float dstR = pixels[idx + 0] / 255.0f;
        const float dstG = pixels[idx + 1] / 255.0f;
        const float dstB = pixels[idx + 2] / 255.0f;
        pixels[idx + 0] = static_cast<uint8_t>(std::clamp((r * a + dstR * dstA * (1.0f - a)) / outA, 0.0f, 1.0f) * 255.0f);
        pixels[idx + 1] = static_cast<uint8_t>(std::clamp((g * a + dstG * dstA * (1.0f - a)) / outA, 0.0f, 1.0f) * 255.0f);
        pixels[idx + 2] = static_cast<uint8_t>(std::clamp((b * a + dstB * dstA * (1.0f - a)) / outA, 0.0f, 1.0f) * 255.0f);
        pixels[idx + 3] = static_cast<uint8_t>(std::clamp(outA, 0.0f, 1.0f) * 255.0f);
    };

    for (uint32_t y = 0; y < H; ++y) {
        for (uint32_t x = 0; x < W; ++x) {
            const float px = (static_cast<float>(x) + 0.5f) / W - 0.5f;
            const float py = (static_cast<float>(y) + 0.5f) / H - 0.5f;
            const float dFace = std::sqrt(px * px + py * py);

            // Outer dark ring
            if (dFace < 0.48f) {
                const float edge = std::clamp((0.48f - dFace) * 60.0f, 0.0f, 1.0f);
                blend(x, y, 0.20f, 0.14f, 0.02f, edge);
            }
            // Golden face fill
            if (dFace < 0.44f) {
                const float edge = std::clamp((0.44f - dFace) * 60.0f, 0.0f, 1.0f);
                const float shade = std::clamp(1.05f - 0.65f * dFace, 0.72f, 1.0f);
                blend(x, y, 1.0f * shade, 0.84f * shade, 0.14f, edge);
            }
            // Eyes
            const float dLeftEye  = std::sqrt((px + 0.155f) * (px + 0.155f) + (py + 0.10f) * (py + 0.10f));
            const float dRightEye = std::sqrt((px - 0.155f) * (px - 0.155f) + (py + 0.10f) * (py + 0.10f));
            const float eyeA = std::max(
                std::clamp((0.068f - dLeftEye) * 80.0f, 0.0f, 1.0f),
                std::clamp((0.068f - dRightEye) * 80.0f, 0.0f, 1.0f)
            );
            blend(x, y, 0.16f, 0.11f, 0.03f, eyeA);

            // Smile arc
            const float smY = py - 0.06f;
            const float dSmile = std::sqrt(px * px + smY * smY);
            if (smY > 0.0f) {
                const float ring = std::abs(dSmile - 0.22f);
                const float smileA = std::clamp((0.038f - ring) * 80.0f, 0.0f, 1.0f);
                blend(x, y, 0.16f, 0.11f, 0.03f, smileA);
            }
            // Rosy cheeks
            const float dCheekL = std::sqrt((px + 0.25f) * (px + 0.25f) + (py - 0.06f) * (py - 0.06f));
            const float dCheekR = std::sqrt((px - 0.25f) * (px - 0.25f) + (py - 0.06f) * (py - 0.06f));
            const float cheekA = std::max(
                std::clamp((0.075f - dCheekL) * 20.0f, 0.0f, 0.35f),
                std::clamp((0.075f - dCheekR) * 20.0f, 0.0f, 0.35f)
            );
            blend(x, y, 0.98f, 0.42f, 0.30f, cheekA);
        }
    }

    Lu::CpuTexture tex{};
    tex.name = "Tex::SmileyEmoji";
    tex.width = W;
    tex.height = H;
    tex.pixels = std::move(pixels);
    tex.vkFormat = VK_FORMAT_R8G8B8A8_UNORM;
    return tex;
}

struct ShowcaseState {
    flecs::entity heroBar{};
    flecs::entity guardBar{};
    flecs::entity heroAlert{};
    flecs::entity guardAlert{};
    flecs::entity bounceEmoji{};
    flecs::entity shakeBadge{};
    flecs::entity typewriterText{};
    flecs::entity damageAnchor{};
    flecs::entity font{};
    float dmgTimer{0.0f};
    uint32_t dmgSeq{0};
    float heroHp{1.0f};
    float guardHp{0.78f};
};

struct WorldUIShowcaseModule {
    explicit WorldUIShowcaseModule(flecs::world& world) {
        world.import<Lu::Module::FlyingCamera>();

        const auto cubeMesh   = world.lookup("Mesh::Cube");
        const auto cylMesh    = world.lookup("Mesh::Cylinder");
        const auto sphereMesh = world.lookup("Mesh::Sphere");
        const auto pbrPipe    = world.lookup("MeshPipe::PBR");
        const auto font       = world.lookup("Font::Main");
        const auto emojiTex   = world.lookup("Tex::SmileyEmoji");

        // Flying camera overlooking the courtyard showcase
        world.entity("Flying Camera")
            .set(Lu::Component::FlyingCamera{
                .position = glm::vec3(0.0f, 5.5f, 16.0f),
                .angle = Lu::Component::FlyingCamera::lookAt(
                    glm::vec3(0.0f, 5.5f, 16.0f),
                    glm::vec3(0.0f, 2.0f, -2.0f)),
                .speed = 12.0f,
                .rotationSpeed = 0.004f,
                .fov = glm::radians(60.0f),
                .nearClip = 0.1f,
                .farClip = 250.0f
            })
            .add<Lu::Component::Transform>();

        // Sun directional light
        world.entity("SunLight")
            .set<Lu::Component::Transform>({glm::vec3(0.0f, 20.0f, 0.0f),
                                            glm::vec3(glm::radians(-52.0f), glm::radians(32.0f), 0.0f),
                                            glm::vec3(1.0f)})
            .set<Lu::Component::Light>({
                .type = Lu::LightType::Directional,
                .color = glm::vec4(1.0f, 0.96f, 0.89f, 2.4f),
                .castShadows = false
            });

        auto spawnBox = [&](const std::string& name, glm::vec3 pos, glm::vec3 scale, glm::vec4 color) {
            auto t = world.entity(name.c_str())
                .add<Lu::Component::Static>()
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), scale})
                .add<Lu::Component::TransformGpu>();
            world.entity()
                .set(flecs::Parent{t})
                .set(Lu::Component::Mesh{.mesh = cubeMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{.albedo = color, .ambient = glm::vec4(0.18f, 0.20f, 0.24f, 1.0f), .roughness = 0.8f});
            return t;
        };

        auto spawnCharacter = [&](const std::string& name, glm::vec3 pos, glm::vec4 bodyColor) {
            auto root = world.entity(name.c_str())
                .set<Lu::Component::Transform>({pos, 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f)})
                .add<Lu::Component::TransformGpu>();
            // Body cylinder
            world.entity()
                .set(flecs::Parent{root})
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 0.9f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.65f, 1.4f, 0.65f)})
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::Mesh{.mesh = cylMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{.albedo = bodyColor, .ambient = glm::vec4(0.2f), .roughness = 0.55f});
            // Head sphere
            world.entity()
                .set(flecs::Parent{root})
                .set<Lu::Component::Transform>({glm::vec3(0.0f, 1.9f, 0.0f), 0.0f, glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.55f)})
                .add<Lu::Component::TransformGpu>()
                .set(Lu::Component::Mesh{.mesh = sphereMesh, .pipeline = pbrPipe, .castShadows = false})
                .set(Lu::Component::Material{.albedo = glm::vec4(0.92f, 0.78f, 0.66f, 1.0f), .ambient = glm::vec4(0.2f), .roughness = 0.6f});
            return root;
        };

        // Ground courtyard
        spawnBox("Ground", glm::vec3(0.0f, -0.5f, -15.0f), glm::vec3(120.0f, 1.0f, 120.0f),
                 glm::vec4(0.32f, 0.35f, 0.39f, 1.0f));

        ShowcaseState state{};
        state.font = font;

        // =====================================================================
        // Station 1: Character Stack (Nameplate + Pill + Health Bar + Alert)
        // =====================================================================
        auto hero = spawnCharacter("Hero", glm::vec3(-4.0f, 0.0f, 3.0f), glm::vec4(0.22f, 0.52f, 0.85f, 1.0f));
        hero.set<Lu::Component::WorldAnchor3D>({
            .offset = {0.0f, 2.55f, 0.0f},
            .space = Lu::WorldUISpace::WorldBillboardSpherical,
            .scaleMode = Lu::WorldUIScaleMode::ConstantScreenSize,
            .depthMode = Lu::WorldUIDepthMode::DepthTested,
            .fadeStartDistance = 35.0f,
            .fadeEndDistance = 55.0f,
            .maxDistance = 60.0f
        });
        Lu::WorldUI::attachNameplate(world, hero, "Sir Gareth [Hero]", font, {0.0f, -26.0f}, {0.95f, 0.98f, 1.0f, 1.0f}, 18.0f, false);
        state.heroBar = Lu::WorldUI::attachHealthBar(world, hero, {112.0f, 11.0f}, {0.0f, 0.0f}, {0.22f, 0.84f, 0.36f, 1.0f}, state.heroHp);
        state.heroAlert = Lu::WorldUI::attachAlertIcon(world, hero, Lu::WorldSpriteKind::SdfExclamation, {1.0f, 0.25f, 0.20f, 1.0f}, {44.0f, 44.0f}, {0.0f, -56.0f}, 0.0f);

        auto guard = spawnCharacter("Guard", glm::vec3(-1.0f, 0.0f, 3.0f), glm::vec4(0.75f, 0.26f, 0.22f, 1.0f));
        guard.set<Lu::Component::WorldAnchor3D>({
            .offset = {0.0f, 2.55f, 0.0f},
            .space = Lu::WorldUISpace::WorldBillboardSpherical,
            .scaleMode = Lu::WorldUIScaleMode::ConstantScreenSize,
            .depthMode = Lu::WorldUIDepthMode::DepthTestedXRay,
            .xRayAlpha = 0.28f,
            .fadeStartDistance = 35.0f,
            .fadeEndDistance = 55.0f,
            .maxDistance = 60.0f
        });
        Lu::WorldUI::attachNameplate(world, guard, "Captain Aldric", font, {0.0f, -26.0f}, {1.0f, 0.94f, 0.82f, 1.0f}, 18.0f, false);
        state.guardBar = Lu::WorldUI::attachHealthBar(world, guard, {112.0f, 11.0f}, {0.0f, 0.0f}, {0.92f, 0.22f, 0.22f, 1.0f}, state.guardHp);
        state.guardAlert = Lu::WorldUI::attachAlertIcon(world, guard, Lu::WorldSpriteKind::SdfQuestionMark, {1.0f, 0.86f, 0.16f, 1.0f}, {46.0f, 46.0f}, {0.0f, -56.0f}, 0.0f);

        // =====================================================================
        // Station 2: Reaction & Popup Animation Gallery
        // =====================================================================
        auto makePedestal = [&](const std::string& name, glm::vec3 pos, glm::vec4 col = {0.48f, 0.50f, 0.54f, 1.0f}) {
            auto p = spawnBox(name, pos + glm::vec3(0.0f, 0.6f, 0.0f), glm::vec3(0.9f, 1.2f, 0.9f), col);
            p.set<Lu::Component::WorldAnchor3D>({
                .offset = {0.0f, 1.65f, 0.0f},
                .space = Lu::WorldUISpace::WorldBillboardSpherical,
                .scaleMode = Lu::WorldUIScaleMode::ConstantScreenSize,
                .depthMode = Lu::WorldUIDepthMode::DepthTested,
                .maxDistance = 70.0f
            });
            return p;
        };

        // PopBounce textured emoji
        auto pBounce = makePedestal("Ped_Bounce", glm::vec3(2.8f, 0.0f, 3.0f));
        Lu::WorldUI::attachNameplate(world, pBounce, "PopBounce (Emoji)", font, {0.0f, 36.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 14.0f, false);
        state.bounceEmoji = world.entity("EmojiBounce").child_of(pBounce)
            .set<Lu::Component::WorldSprite3D>({
                .kind = Lu::WorldSpriteKind::Texture,
                .texture = emojiTex,
                .size = {52.0f, 52.0f}
            })
            .set<Lu::Component::WorldPopupAnim>({
                .preset = Lu::WorldAnimPreset::PopBounce,
                .enterDuration = 0.55f,
                .holdDuration = 0.0f,
                .springStiffness = 260.0f,
                .springDamping = 11.0f
            });

        // PulseAlert radial gauge
        auto pPulse = makePedestal("Ped_Pulse", glm::vec3(5.6f, 0.0f, 3.0f));
        Lu::WorldUI::attachNameplate(world, pPulse, "PulseAlert (Gauge)", font, {0.0f, 36.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 14.0f, false);
        world.entity("RadialPulse").child_of(pPulse)
            .set<Lu::Component::WorldSprite3D>({
                .kind = Lu::WorldSpriteKind::SdfRadialGauge,
                .size = {52.0f, 52.0f},
                .color = {0.20f, 0.90f, 1.0f, 1.0f},
                .secondaryColor = {0.10f, 0.14f, 0.20f, 0.85f},
                .fillAmount = 0.72f,
                .borderWidth = 0.09f
            })
            .set<Lu::Component::WorldPopupAnim>({
                .preset = Lu::WorldAnimPreset::PulseAlert,
                .enterDuration = 0.4f,
                .amplitude = 1.2f,
                .frequency = 8.0f
            });

        // FloatBob star
        auto pBob = makePedestal("Ped_Bob", glm::vec3(8.4f, 0.0f, 3.0f));
        Lu::WorldUI::attachNameplate(world, pBob, "FloatBob (Star)", font, {0.0f, 36.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 14.0f, false);
        world.entity("StarBob").child_of(pBob)
            .set<Lu::Component::WorldSprite3D>({
                .kind = Lu::WorldSpriteKind::SdfStar,
                .size = {48.0f, 48.0f},
                .color = {1.0f, 0.86f, 0.20f, 1.0f},
                .borderColor = {0.25f, 0.12f, 0.0f, 0.95f},
                .borderWidth = 0.05f
            })
            .set<Lu::Component::WorldPopupAnim>({
                .preset = Lu::WorldAnimPreset::FloatBob,
                .enterDuration = 0.5f,
                .amplitude = 0.22f,
                .frequency = 3.2f
            });

        // Shake warning badge
        auto pShake = makePedestal("Ped_Shake", glm::vec3(11.2f, 0.0f, 3.0f));
        Lu::WorldUI::attachNameplate(world, pShake, "Shake [4]", font, {0.0f, 36.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 14.0f, false);
        state.shakeBadge = world.entity("ShakeWarn").child_of(pShake)
            .set<Lu::Component::WorldSprite3D>({
                .kind = Lu::WorldSpriteKind::SdfExclamation,
                .size = {48.0f, 48.0f},
                .color = {1.0f, 0.40f, 0.12f, 1.0f},
                .borderColor = {0.05f, 0.02f, 0.02f, 0.95f},
                .borderWidth = 0.06f
            })
            .set<Lu::Component::WorldPopupAnim>({
                .preset = Lu::WorldAnimPreset::Shake,
                .enterDuration = 0.65f,
                .amplitude = 1.0f,
                .frequency = 18.0f
            });

        // Typewriter dialogue bark
        auto pType = makePedestal("Ped_Type", glm::vec3(-7.6f, 0.0f, 3.0f));
        state.typewriterText = world.entity("TypeBark").child_of(pType)
            .set<Lu::Component::WorldText3D>({
                .text = "Halt! Who goes there?",
                .font = font,
                .color = {1.0f, 0.97f, 0.88f, 1.0f},
                .outlineColor = {0.0f, 0.0f, 0.0f, 0.95f},
                .outlineWidth = 0.10f,
                .fontSize = 18.0f,
                .align = Lu::TextAlign::Center,
                .showBackground = true,
                .backgroundColor = {0.08f, 0.10f, 0.15f, 0.82f},
                .backgroundPadding = {10.0f, 6.0f},
                .backgroundCornerRadius = 8.0f
            })
            .set<Lu::Component::WorldPopupAnim>({
                .preset = Lu::WorldAnimPreset::Typewriter,
                .enterDuration = 2.0f,
                .frequency = 12.0f
            });

        // =====================================================================
        // Station 3: Damage Number Fountain Anchor
        // =====================================================================
        state.damageAnchor = spawnBox("DmgFountain", glm::vec3(-2.5f, 2.2f, 3.0f), glm::vec3(0.15f), glm::vec4(0.9f, 0.6f, 0.2f, 1.0f));
        state.damageAnchor.set<Lu::Component::WorldAnchor3D>({
            .offset = {0.0f, 0.5f, 0.0f},
            .space = Lu::WorldUISpace::WorldBillboardSpherical,
            .scaleMode = Lu::WorldUIScaleMode::ConstantScreenSize,
            .depthMode = Lu::WorldUIDepthMode::AlwaysOnTop,
            .maxDistance = 60.0f
        });

        // =====================================================================
        // Station 4: Complete SDF Shape & Texture Gallery Row (z = -3)
        // =====================================================================
        const struct { Lu::WorldSpriteKind kind; const char* label; glm::vec4 col; } kGallery[] = {
            { Lu::WorldSpriteKind::Texture,         "Texture",     {1.0f, 1.0f, 1.0f, 1.0f} },
            { Lu::WorldSpriteKind::SdfRoundedRect,  "RoundedRect", {0.30f, 0.65f, 0.95f, 1.0f} },
            { Lu::WorldSpriteKind::SdfCircle,       "Circle",      {0.92f, 0.48f, 0.22f, 1.0f} },
            { Lu::WorldSpriteKind::SdfProgressBar,  "ProgressBar", {0.25f, 0.85f, 0.40f, 1.0f} },
            { Lu::WorldSpriteKind::SdfRadialGauge,  "RadialGauge", {0.35f, 0.82f, 1.0f, 1.0f} },
            { Lu::WorldSpriteKind::SdfQuestionMark, "Question",    {1.0f, 0.86f, 0.16f, 1.0f} },
            { Lu::WorldSpriteKind::SdfExclamation,  "Exclamation", {1.0f, 0.25f, 0.22f, 1.0f} },
            { Lu::WorldSpriteKind::SdfHeart,        "Heart",       {0.96f, 0.24f, 0.42f, 1.0f} },
            { Lu::WorldSpriteKind::SdfStar,         "Star",        {1.0f, 0.88f, 0.22f, 1.0f} },
            { Lu::WorldSpriteKind::SdfDiamond,      "Diamond",     {0.35f, 0.95f, 0.82f, 1.0f} },
            { Lu::WorldSpriteKind::SdfArrow,        "Arrow",       {0.92f, 0.92f, 0.96f, 1.0f} }
        };
        for (size_t i = 0; i < std::size(kGallery); ++i) {
            const float x = (static_cast<float>(i) - 5.0f) * 2.4f;
            auto p = makePedestal("Gallery_" + std::string(kGallery[i].label), glm::vec3(x, 0.0f, -3.5f));
            Lu::Component::WorldSprite3D sp{};
            sp.kind = kGallery[i].kind;
            sp.color = kGallery[i].col;
            sp.borderColor = {0.06f, 0.06f, 0.08f, 0.95f};
            sp.borderWidth = 0.05f;
            sp.size = (kGallery[i].kind == Lu::WorldSpriteKind::SdfProgressBar) ? glm::vec2(72.0f, 14.0f) : glm::vec2(46.0f, 46.0f);
            sp.fillAmount = 0.65f;
            sp.delayedFillAmount = 0.88f;
            if (kGallery[i].kind == Lu::WorldSpriteKind::Texture) {
                sp.texture = emojiTex;
                sp.borderWidth = 0.0f;
            }
            world.entity().child_of(p).set<Lu::Component::WorldSprite3D>(sp);
            Lu::WorldUI::attachNameplate(world, p, kGallery[i].label, font, {0.0f, 34.0f}, {0.9f, 0.93f, 0.98f, 1.0f}, 13.0f, false);
        }

        // =====================================================================
        // Station 5: Occlusion & X-Ray Wall Test (z = -9)
        // =====================================================================
        spawnBox("OcclusionWall", glm::vec3(0.0f, 2.2f, -9.0f), glm::vec3(11.0f, 4.4f, 0.8f),
                 glm::vec4(0.55f, 0.52f, 0.48f, 1.0f));

        const struct { const char* name; float x; Lu::WorldUIDepthMode mode; glm::vec4 col; } kDepthTests[] = {
            { "DepthTested",     -3.4f, Lu::WorldUIDepthMode::DepthTested,     {0.25f, 0.85f, 0.45f, 1.0f} },
            { "DepthTestedXRay",  0.0f, Lu::WorldUIDepthMode::DepthTestedXRay, {1.0f, 0.72f, 0.18f, 1.0f} },
            { "AlwaysOnTop",      3.4f, Lu::WorldUIDepthMode::AlwaysOnTop,     {0.96f, 0.30f, 0.30f, 1.0f} }
        };
        for (const auto& d : kDepthTests) {
            auto marker = spawnBox(std::string("Occ_") + d.name, glm::vec3(d.x, 1.2f, -12.0f), glm::vec3(0.7f, 2.4f, 0.7f), d.col);
            marker.set<Lu::Component::WorldAnchor3D>({
                .offset = {0.0f, 1.4f, 0.0f},
                .space = Lu::WorldUISpace::WorldBillboardSpherical,
                .scaleMode = Lu::WorldUIScaleMode::ConstantScreenSize,
                .depthMode = d.mode,
                .xRayAlpha = 0.32f,
                .maxDistance = 80.0f
            });
            world.entity().child_of(marker).set<Lu::Component::WorldSprite3D>({
                .kind = Lu::WorldSpriteKind::SdfDiamond,
                .size = {44.0f, 44.0f},
                .color = d.col,
                .borderColor = {0.04f, 0.04f, 0.04f, 0.95f},
                .borderWidth = 0.06f
            });
            Lu::WorldUI::attachNameplate(world, marker, d.name, font, {0.0f, -34.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 15.0f, false);
        }

        // =====================================================================
        // Station 6: Billboarding & Scaling Row (z = -18)
        // =====================================================================
        const struct { const char* name; Lu::WorldUISpace space; Lu::WorldUIScaleMode scale; glm::vec2 sz; } kModes[] = {
            { "ScreenProj",   Lu::WorldUISpace::ScreenSpaceProjected,       Lu::WorldUIScaleMode::ConstantScreenSize, {42.0f, 42.0f} },
            { "Spherical",    Lu::WorldUISpace::WorldBillboardSpherical,    Lu::WorldUIScaleMode::ConstantScreenSize, {42.0f, 42.0f} },
            { "CylindricalY", Lu::WorldUISpace::WorldBillboardCylindricalY, Lu::WorldUIScaleMode::WorldMeters,        {1.3f, 1.3f} },
            { "Oriented3D",   Lu::WorldUISpace::WorldOriented3D,            Lu::WorldUIScaleMode::WorldMeters,        {1.3f, 1.3f} },
            { "ClampedPersp", Lu::WorldUISpace::WorldBillboardSpherical,    Lu::WorldUIScaleMode::ClampedPerspective, {1.4f, 1.4f} }
        };
        for (size_t i = 0; i < std::size(kModes); ++i) {
            const float x = (static_cast<float>(i) - 2.0f) * 3.8f;
            auto p = spawnBox(std::string("Mode_") + kModes[i].name, glm::vec3(x, 0.6f, -18.0f), glm::vec3(0.9f, 1.2f, 0.9f), {0.35f, 0.40f, 0.48f, 1.0f});
            p.set<Lu::Component::WorldAnchor3D>({
                .offset = {0.0f, 1.8f, 0.0f},
                .space = kModes[i].space,
                .scaleMode = kModes[i].scale,
                .depthMode = Lu::WorldUIDepthMode::DepthTested,
                .minScale = 0.6f,
                .maxScale = 1.6f,
                .referenceDistance = 12.0f,
                .maxDistance = 80.0f
            });
            world.entity().child_of(p).set<Lu::Component::WorldSprite3D>({
                .kind = Lu::WorldSpriteKind::SdfRoundedRect,
                .size = kModes[i].sz,
                .color = {0.22f, 0.68f, 0.96f, 0.95f},
                .borderColor = {1.0f, 1.0f, 1.0f, 0.9f},
                .cornerRadius = 0.25f,
                .borderWidth = 0.06f
            });
            Lu::WorldUI::attachNameplate(world, p, kModes[i].name, font, {0.0f, 38.0f}, {1.0f, 1.0f, 1.0f, 1.0f}, 14.0f, false);
        }

        // =====================================================================
        // Station 7: Off-Screen Clamped Objective Waypoint
        // =====================================================================
        auto waypoint = spawnBox("ObjectiveWaypoint", glm::vec3(-18.0f, 3.0f, -26.0f), glm::vec3(1.0f, 6.0f, 1.0f), {0.95f, 0.78f, 0.16f, 1.0f});
        waypoint.set<Lu::Component::WorldAnchor3D>({
            .offset = {0.0f, 4.2f, 0.0f},
            .space = Lu::WorldUISpace::ScreenSpaceProjected,
            .scaleMode = Lu::WorldUIScaleMode::ConstantScreenSize,
            .depthMode = Lu::WorldUIDepthMode::AlwaysOnTop,
            .maxDistance = 200.0f,
            .clampToScreenEdge = true,
            .screenEdgeMargin = 48.0f
        });
        world.entity().child_of(waypoint).set<Lu::Component::WorldSprite3D>({
            .kind = Lu::WorldSpriteKind::SdfDiamond,
            .size = {34.0f, 34.0f},
            .color = {1.0f, 0.85f, 0.18f, 1.0f},
            .borderColor = {0.08f, 0.06f, 0.02f, 1.0f},
            .borderWidth = 0.08f
        });
        Lu::WorldUI::attachNameplate(world, waypoint, "OBJECTIVE", font, {0.0f, -28.0f}, {1.0f, 0.92f, 0.45f, 1.0f}, 13.0f, false);

        world.entity("ShowcaseState").set(state);

        // =====================================================================
        // Interactive Controls & Periodic Damage Number Fountain
        // =====================================================================
        world.system<ShowcaseState>("WorldUI::ShowcaseControls")
            .kind(flecs::OnUpdate)
            .each([](flecs::entity e, ShowcaseState& st) {
                const auto& input = e.world().get<Lu::Component::InputState>();
                const float dt = std::min(e.world().delta_time(), 0.1f);

                auto spawnDmg = [&](const std::string& txt, const glm::vec4 col, const float sz, const float vx) {
                    Lu::Component::WorldText3D t{};
                    t.text = txt;
                    t.font = st.font;
                    t.color = col;
                    t.outlineColor = {0.0f, 0.0f, 0.0f, 0.98f};
                    t.outlineWidth = 0.14f;
                    t.fontSize = sz;
                    t.align = Lu::TextAlign::Center;

                    Lu::Component::WorldPopupAnim a{};
                    a.preset = Lu::WorldAnimPreset::DamageNumberArc;
                    a.enterDuration = 1.15f;
                    a.arcVelocity = {vx, 3.2f};
                    a.autoDestroyOnFinish = true;

                    e.world().entity()
                        .child_of(st.damageAnchor)
                        .set<Lu::Component::WorldText3D>(std::move(t))
                        .set<Lu::Component::WorldPopupAnim>(a);
                };

                // Periodic floating damage numbers to stress autoDestroyOnFinish
                st.dmgTimer += dt;
                if (st.dmgTimer >= 1.4f) {
                    st.dmgTimer = 0.0f;
                    ++st.dmgSeq;
                    const float dir = (st.dmgSeq % 2u == 0u) ? 0.9f : -0.9f;
                    if (st.dmgSeq % 3u == 0u) {
                        spawnDmg("CRIT 148!", {1.0f, 0.85f, 0.15f, 1.0f}, 26.0f, dir * 1.1f);
                    } else if (st.dmgSeq % 3u == 1u) {
                        spawnDmg("-42", {1.0f, 1.0f, 1.0f, 1.0f}, 20.0f, dir * 0.7f);
                    } else {
                        spawnDmg("+25", {0.30f, 0.98f, 0.45f, 1.0f}, 21.0f, dir * 0.6f);
                    }
                }

                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) {
                    Lu::WorldUI::triggerPopup(st.heroAlert, Lu::WorldAnimPreset::PopWobble);
                    Lu::WorldUI::triggerPopup(st.guardAlert, Lu::WorldAnimPreset::PopWobble);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) {
                    st.heroHp  = std::max(0.1f, st.heroHp - 0.18f);
                    st.guardHp = std::max(0.1f, st.guardHp - 0.22f);
                    st.heroBar.get_mut<Lu::Component::WorldSprite3D>().fillAmount = st.heroHp;
                    st.heroBar.add<Lu::Component::WorldSpriteGpuDirty>();
                    st.guardBar.get_mut<Lu::Component::WorldSprite3D>().fillAmount = st.guardHp;
                    st.guardBar.add<Lu::Component::WorldSpriteGpuDirty>();
                    spawnDmg("-75!", {1.0f, 0.35f, 0.25f, 1.0f}, 25.0f, 0.8f);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) {
                    st.heroHp  = 1.0f;
                    st.guardHp = 1.0f;
                    st.heroBar.get_mut<Lu::Component::WorldSprite3D>().fillAmount = st.heroHp;
                    st.heroBar.add<Lu::Component::WorldSpriteGpuDirty>();
                    st.guardBar.get_mut<Lu::Component::WorldSprite3D>().fillAmount = st.guardHp;
                    st.guardBar.add<Lu::Component::WorldSpriteGpuDirty>();
                    spawnDmg("+HEAL", {0.28f, 0.98f, 0.48f, 1.0f}, 23.0f, -0.7f);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) {
                    Lu::WorldUI::triggerPopup(st.typewriterText, Lu::WorldAnimPreset::Typewriter);
                    Lu::WorldUI::triggerPopup(st.shakeBadge, Lu::WorldAnimPreset::Shake);
                }
                if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyR)) {
                    Lu::WorldUI::triggerPopup(st.heroAlert);
                    Lu::WorldUI::triggerPopup(st.guardAlert);
                    Lu::WorldUI::triggerPopup(st.bounceEmoji);
                    Lu::WorldUI::triggerPopup(st.shakeBadge);
                    Lu::WorldUI::triggerPopup(st.typewriterText);
                }
            });

        std::cout << "\n=== LuEngine World-Space UI Showcase (Section 6) ===\n"
                  << "  WASD + Mouse : Fly camera around all 7 stations\n"
                  << "  [1]          : Trigger PopWobble '?' / '!' NPC notice icons\n"
                  << "  [2]          : Deal damage (trailing bar decay + DamageNumberArc)\n"
                  << "  [3]          : Heal health bars back to 100%\n"
                  << "  [4]          : Replay Typewriter dialogue & Shake warning\n"
                  << "  [R]          : Replay all popup animations\n\n";
    }
};

} // namespace WorldUIShowcase

int main(int argc, char** argv) {
    const std::string fontPath = WorldUIShowcase::findFont(argc, argv);
    if (fontPath.empty()) {
        std::cerr << "[WorldUIShowcase] No TrueType font found. Pass a .ttf path as argv[1].\n";
        return 1;
    }

    Lu::App("LuEngine — World-Space UI Showcase", false)
        .registerMeshPipe(Lu::GraphicsPipelineConfig{
            .name = "MeshPipe::PBR",
            .capacity = 100000,
            .vertexShader = "shader/mesh_basic.vert.spv",
            .fragmentShader = "shader/mesh_pbr.frag.spv"
        })
        .registerShape("Mesh::Cube", Lu::Shape::Cube{.halfSize = glm::vec3(0.5f)})
        .registerShape("Mesh::Sphere", Lu::Shape::Sphere{.radius = 0.55f, .latitudes = 20, .longitudes = 28})
        .registerShape("Mesh::Cylinder", Lu::Shape::Cylinder{.radius = 0.5f, .halfHeight = 0.5f, .segments = 24})
        .registerTexture(WorldUIShowcase::makeSmileyEmojiTexture())
        .registerFont("Font::Main", fontPath, 64)
        .importModule<WorldUIShowcase::WorldUIShowcaseModule>()
        .run();
}
