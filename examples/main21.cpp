#include "App.hpp"
#include "Shape2D.hpp"
#include "module/ButtonModule.hpp"
#include "module/ScrollMatrixModule.hpp"
#include "module/DragDropModule.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/Text2D.hpp"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace Demo {
static std::string findFont() {
    for (const auto& path : {
             "C:/Windows/Fonts/arial.ttf",
             "C:/Windows/Fonts/segoeui.ttf",
             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
             "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

// Demonstrates Module::UIDragDrop in both drag modes:
//   1. UIDragMode::Ghost inside a UIScrollMatrix (items drag cleanly out of the clipped matrix onto typed UIDropZones).
//   2. UIDragMode::Move for free-moving / snap-back 2D cards within a bounded board.
struct DragDropDemo {
    enum ItemGroup : uint32_t {
        Weapon = 1u << 0,
        Armor  = 1u << 1,
        Potion = 1u << 2,
        Card   = 1u << 3
    };

    struct ItemDef {
        std::string name;
        uint32_t group;
        glm::vec4 color;
    };

    explicit DragDropDemo(flecs::world& world) {
        const auto mesh = world.lookup("Mesh2D::Button");
        const auto sdfClip = world.lookup("Mesh2DPipe::SDFClip");
        const auto softSdf = world.lookup("Mesh2DPipe::SDFBackground");
        const auto font = world.lookup("Font::Main");
        const auto clipFont = world.lookup("FontPipe::Clip");
        const auto textPipe = world.lookup("FontPipe::Basic");

        auto titleT = world.entity("DragDropTitleTransform")
            .set<Lu::Component::Transform2D>({.position={48.f, 24.f}, .positionZ=20})
            .add<Lu::Component::Transform2DGpu>();
        world.entity("DragDropTitleText").set(flecs::Parent{titleT})
            .set(Lu::Component::Text2D{.text="DRAG & DROP", .font=font, .pipeline=textPipe,
                .color={0.78f, 0.88f, 1.f, 1.f}, .size=30.f});

        auto statusT = world.entity("DragDropStatusTransform")
            .set<Lu::Component::Transform2D>({.position={48.f, 66.f}, .positionZ=20})
            .add<Lu::Component::Transform2DGpu>();
        auto status = world.entity("DragDropStatusText").set(flecs::Parent{statusT})
            .set(Lu::Component::Text2D{.text="Drag items to equipment slots, or move cards on the right",
                .font=font, .pipeline=textPipe, .color={0.92f, 0.88f, 0.72f, 1.f}, .size=20.f});
        auto setStatus = [status, font, textPipe](const std::string& message) {
            status.set<Lu::Component::Text2D>({.text=message, .font=font, .pipeline=textPipe,
                .color={0.92f, 0.88f, 0.72f, 1.f}, .size=20.f});
        };

        auto addLabel = [&](const char* name, const char* text, glm::vec2 pos, float size = 17.f,
                            glm::vec4 color = {0.62f, 0.76f, 0.86f, 1.f}) {
            auto t = world.entity(name)
                .set<Lu::Component::Transform2D>({.position=pos, .positionZ=15})
                .add<Lu::Component::Transform2DGpu>();
            world.entity().set(flecs::Parent{t})
                .set(Lu::Component::Text2D{.text=text, .font=font, .pipeline=textPipe, .color=color, .size=size});
        };

        // ---- 1. Left side: UIScrollMatrix backpack with Ghost-mode UIDraggable slots ---------------
        addLabel("BackpackLabel", "Backpack (Ghost Drag, Clipped)", {48.f, 108.f});

        auto items = std::make_shared<std::vector<ItemDef>>(std::vector<ItemDef>{
            {"Blade",  Weapon, {0.42f, 0.16f, 0.18f, 1.f}},
            {"Helm",   Armor,  {0.18f, 0.30f, 0.46f, 1.f}},
            {"Heal",   Potion, {0.14f, 0.42f, 0.28f, 1.f}},
            {"Bow",    Weapon, {0.48f, 0.24f, 0.14f, 1.f}},
            {"Shield", Armor,  {0.20f, 0.34f, 0.50f, 1.f}},
            {"Mana",   Potion, {0.16f, 0.34f, 0.54f, 1.f}},
            {"Axe",    Weapon, {0.45f, 0.18f, 0.22f, 1.f}},
            {"Boots",  Armor,  {0.24f, 0.30f, 0.42f, 1.f}},
            {"Elixir", Potion, {0.34f, 0.18f, 0.48f, 1.f}},
            {"Spear",  Weapon, {0.50f, 0.22f, 0.16f, 1.f}},
            {"Cloak",  Armor,  {0.22f, 0.36f, 0.44f, 1.f}},
            {"Tonic",  Potion, {0.18f, 0.44f, 0.36f, 1.f}},
            {"Dagger", Weapon, {0.44f, 0.20f, 0.26f, 1.f}},
            {"Gloves", Armor,  {0.22f, 0.28f, 0.46f, 1.f}},
            {"Vial",   Potion, {0.20f, 0.40f, 0.42f, 1.f}},
        });

        constexpr uint32_t columns = 3;
        const glm::vec2 slotSize{68.f, 68.f};
        const glm::vec2 spacing{8.f, 8.f};
        const float padding = 8.f, scrollbarWidth = 8.f;
        const float matrixWidth = 2.f * padding + columns * slotSize.x + (columns - 1) * spacing.x + scrollbarWidth + 4.f;

        world.entity("BackpackMatrix")
            .set<Lu::Component::Transform2D>({.position={48.f, 134.f}, .positionZ=10})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIScrollMatrix{
                .size={matrixWidth, 300.f}, .columns=columns, .itemCount=static_cast<uint32_t>(items->size()),
                .itemSize=slotSize, .spacing=spacing, .padding=padding,
                .mesh=mesh, .meshPipeline=sdfClip,
                .backgroundColor={0.05f, 0.08f, 0.12f, 1.f}, .backgroundParams={12.f, 0.f, 0.f, 0.f},
                .scrollbarWidth=scrollbarWidth,
                .trackColor={1.f, 1.f, 1.f, 0.08f}, .trackParams={4.f, 0.f, 0.f, 0.f},
                .thumbParams={4.f, 0.f, 0.f, 0.f},
                .createItem=[=](flecs::entity slot, uint32_t i, uint32_t j, glm::vec2 itemSize) {
                    const ItemDef item = (*items)[i * columns + j];
                    const glm::vec4 hover = glm::min(item.color + glm::vec4(0.10f, 0.10f, 0.10f, 0.f), glm::vec4(1.f));
                    slot.set(Lu::Component::UIDraggable{
                        .mesh=mesh, .meshPipeline=sdfClip,
                        .font=font, .fontPipeline=clipFont,
                        .text=item.name, .color=item.color, .hoverColor=hover, .dragColor=hover,
                        .textColor={0.95f, 0.96f, 0.98f, 1.f}, .fontSize=15.f,
                        .meshParams={10.f, 2.f, 0.f, 0.12f},
                        .textTransform={.position={itemSize.x * 0.5f, itemSize.y * 0.5f - 8.f}, .positionZ=2},
                        .size=itemSize,
                        .mode=Lu::Component::UIDragMode::Ghost,
                        .group=item.group,
                        .ghostScale={1.08f, 1.08f},
                        .onDragStart=[setStatus, item](flecs::entity) {
                            setStatus("Dragging " + item.name + " (Esc cancels)");
                        },
                        .onDragCancel=[setStatus, item](flecs::entity) {
                            setStatus("Cancelled dragging " + item.name);
                        }
                    });
                }
            });

        // ---- 2. Center: Typed UIDropZone Equipment Slots --------------------------------------------
        addLabel("EquipLabel", "Drop Targets (Typed)", {320.f, 108.f});

        struct ZoneSpec { const char* id; const char* title; uint32_t mask; glm::vec2 pos; };
        const ZoneSpec zones[] = {
            {"WeaponZone", "Weapon Slot", Weapon,                 {320.f, 134.f}},
            {"ArmorZone",  "Armor Slot",  Armor,                  {320.f, 238.f}},
            {"PotionZone", "Potion Slot", Potion,                 {320.f, 342.f}},
            {"AnyZone",    "Any Item",    Weapon | Armor | Potion,{320.f, 446.f}},
        };

        for (const auto& spec : zones) {
            const glm::vec2 zoneSize{176.f, 84.f};
            world.entity(spec.id)
                .set<Lu::Component::Transform2D>({.position=spec.pos, .positionZ=10})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIDropZone{
                    .mesh=mesh, .meshPipeline=sdfClip,
                    .mesh2=mesh, .meshPipeline2=softSdf,
                    .font=font, .fontPipeline=textPipe,
                    .text=spec.title,
                    .color={0.08f, 0.12f, 0.18f, 1.f},
                    .hoverColor={0.12f, 0.34f, 0.42f, 1.f},
                    .rejectColor={0.34f, 0.10f, 0.14f, 1.f},
                    .textColor={0.86f, 0.90f, 0.96f, 1.f}, .fontSize=17.f,
                    .meshParams={12.f, 2.f, 0.f, 0.04f},
                    .hoverMeshParams={12.f, 2.f, 0.f, 0.18f},
                    .mesh2Param={20.f, 12.f, 10.f, 0.f},
                    .mesh2Color={0.22f, 0.72f, 0.95f, 0.f},
                    .hoverMesh2Color={0.22f, 0.80f, 1.f, 0.55f},
                    .textTransform={.position={zoneSize.x * 0.5f, zoneSize.y * 0.5f - 9.f}, .positionZ=2},
                    .size=zoneSize,
                    .acceptMask=spec.mask,
                    .onDrop=[setStatus, title=std::string(spec.title)](flecs::entity zone, flecs::entity dragged) {
                        const auto& d = dragged.get<Lu::Component::UIDraggable>();
                        auto updated = zone.get<Lu::Component::UIDropZone>();
                        updated.text = title + ": " + d.text;
                        updated.color = d.color * glm::vec4(0.85f, 0.85f, 0.85f, 1.f);
                        zone.set<Lu::Component::UIDropZone>(updated);
                        setStatus("Dropped " + d.text + " into " + title);
                    }
                });
        }

        // ---- 3. Right side: Bounded Move-mode Draggable Cards + Snap-to-zone Card -----------------
        addLabel("BoardLabel", "Move Mode Board (Bounded)", {540.f, 108.f});

        // Visual backdrop for the board.
        auto boardBg = world.entity("MoveBoardBg")
            .set<Lu::Component::Transform2D>({.position={540.f, 134.f}, .positionZ=2, .scale={372.f, 396.f}})
            .add<Lu::Component::Transform2DGpu>();
        world.entity().set(flecs::Parent{boardBg}).set(Lu::Component::Mesh2D{
            .mesh=mesh, .pipeline=sdfClip,
            .color={0.05f, 0.08f, 0.12f, 1.f}, .params={12.f, 2.f, 0.f, 0.f}
        });

        const glm::vec2 cardSize{132.f, 72.f};
        const glm::vec4 cardBounds{554.f, 148.f, 540.f + 372.f - cardSize.x - 14.f, 134.f + 396.f - cardSize.y - 14.f};

        // A single-slot dock zone and two Move cards:
        //   - Free Card stays wherever dropped on the board; dropping it into the dock replaces any current card.
        //   - Snap Card reverts to its origin position whenever dropped outside the dock (including when dragged back out).
        const glm::vec2 dockSize{220.f, 108.f};
        const glm::vec2 dockPos{616.f, 396.f};
        const glm::vec2 dockedCardPos = dockPos + glm::vec2((dockSize.x - cardSize.x) * 0.5f, 44.f);
        auto dockedCard = std::make_shared<flecs::entity>();

        auto syncDockAfterDrag = [dockedCard, dockedCardPos](flecs::entity card) {
            if (*dockedCard == card && card.is_alive()) {
                const auto& t = card.get<Lu::Component::Transform2D>();
                if (glm::distance(t.position, dockedCardPos) > 1.f) {
                    *dockedCard = flecs::entity{};
                }
            }
        };

        world.entity("MoveCardA")
            .set<Lu::Component::Transform2D>({.position={564.f, 160.f}, .positionZ=12})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIDraggable{
                .mesh=mesh, .meshPipeline=sdfClip,
                .mesh2=mesh, .meshPipeline2=softSdf,
                .font=font, .fontPipeline=textPipe,
                .text="Free Card",
                .color={0.14f, 0.24f, 0.36f, 1.f},
                .hoverColor={0.20f, 0.34f, 0.48f, 1.f},
                .dragColor={0.16f, 0.48f, 0.64f, 1.f},
                .textColor={0.94f, 0.96f, 0.99f, 1.f}, .fontSize=17.f,
                .meshParams={10.f, 2.f, 0.f, 0.12f},
                .mesh2Param={18.f, 12.f, 9.f, 0.f},
                .mesh2Color={0.22f, 0.72f, 0.95f, 0.f},
                .dragMesh2Color={0.22f, 0.80f, 1.f, 0.60f},
                .textTransform={.position={cardSize.x * 0.5f, cardSize.y * 0.5f - 9.f}, .positionZ=2},
                .size=cardSize,
                .mode=Lu::Component::UIDragMode::Move,
                .group=Card,
                .bounds=cardBounds,
                .onDragStart=[setStatus](flecs::entity) { setStatus("Moving Free Card within board bounds"); },
                .onDragEnd=[syncDockAfterDrag](flecs::entity card) { syncDockAfterDrag(card); }
            });

        world.entity("CardDockZone")
            .set<Lu::Component::Transform2D>({.position=dockPos, .positionZ=8})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIDropZone{
                .mesh=mesh, .meshPipeline=sdfClip,
                .font=font, .fontPipeline=textPipe,
                .text="Snap Dock (Cards)",
                .color={0.09f, 0.13f, 0.20f, 1.f},
                .hoverColor={0.14f, 0.38f, 0.30f, 1.f},
                .rejectColor={0.34f, 0.10f, 0.14f, 1.f},
                .textColor={0.82f, 0.88f, 0.94f, 1.f}, .fontSize=17.f,
                .meshParams={12.f, 2.f, 0.f, 0.04f},
                .hoverMeshParams={12.f, 2.f, 0.f, 0.16f},
                .textTransform={.position={dockSize.x * 0.5f, 14.f}, .positionZ=2},
                .size=dockSize,
                .acceptMask=Card,
                .onDrop=[setStatus, dockedCard, dockedCardPos](flecs::entity, flecs::entity card) {
                    std::string evictedName;
                    if (dockedCard->id() != 0 && dockedCard->is_alive() && *dockedCard != card) {
                        if (const auto* prevDrag = dockedCard->try_get<Lu::Component::UIDraggable>()) {
                            evictedName = prevDrag->text;
                        }
                        if (const auto* prevState = dockedCard->try_get<Lu::Component::UIDraggableState>()) {
                            auto pt = dockedCard->get<Lu::Component::Transform2D>();
                            pt.position = prevState->originPosition;
                            dockedCard->set<Lu::Component::Transform2D>(pt);
                        }
                    }

                    *dockedCard = card;
                    auto t = card.get<Lu::Component::Transform2D>();
                    t.position = dockedCardPos;
                    card.set<Lu::Component::Transform2D>(t);

                    const auto& d = card.get<Lu::Component::UIDraggable>();
                    if (!evictedName.empty()) {
                        setStatus("Docked " + d.text + " (returned " + evictedName + " to origin)");
                    } else {
                        setStatus("Docked " + d.text + "!");
                    }
                }
            });

        world.entity("SnapCardB")
            .set<Lu::Component::Transform2D>({.position={728.f, 160.f}, .positionZ=12})
            .add<Lu::Component::Transform2DGpu>()
            .set(Lu::Component::UIDraggable{
                .mesh=mesh, .meshPipeline=sdfClip,
                .mesh2=mesh, .meshPipeline2=softSdf,
                .font=font, .fontPipeline=textPipe,
                .text="Snap Card",
                .color={0.26f, 0.20f, 0.42f, 1.f},
                .hoverColor={0.36f, 0.28f, 0.56f, 1.f},
                .dragColor={0.44f, 0.32f, 0.68f, 1.f},
                .textColor={0.94f, 0.96f, 0.99f, 1.f}, .fontSize=17.f,
                .meshParams={10.f, 2.f, 0.f, 0.12f},
                .mesh2Param={18.f, 12.f, 9.f, 0.f},
                .mesh2Color={0.72f, 0.46f, 1.f, 0.f},
                .dragMesh2Color={0.78f, 0.54f, 1.f, 0.65f},
                .textTransform={.position={cardSize.x * 0.5f, cardSize.y * 0.5f - 9.f}, .positionZ=2},
                .size=cardSize,
                .mode=Lu::Component::UIDragMode::Move,
                .group=Card,
                .revertOnMiss=true,
                .revertMode=Lu::Component::UIRevertMode::Origin,
                .bounds=cardBounds,
                .onDragCancel=[setStatus](flecs::entity) {
                    setStatus("Snap Card returned");
                },
                .onDragEnd=[syncDockAfterDrag](flecs::entity card) { syncDockAfterDrag(card); }
            });

        addLabel("HintLabel", "Scroll wheel on backpack | Drag items onto matching slots | Esc cancels active drag",
                 {48.f, 560.f}, 16.f);
    }
};
} // namespace Demo

int main() {
    Lu::App("LuEngine Drag & Drop", false, 960, 640)
        .registerShape2D("Mesh2D::Button", Lu::Shape2D::Rectangle{.size = glm::vec2(1.f, 1.f)})
        .registerMesh2DPipe(Lu::Graphics2DPipelineConfig{
            .name="Mesh2DPipe::SDFClip", .capacity=1024,
            .vertexShader="shader/mesh2d_ui.vert.spv", .fragmentShader="shader/mesh2d_ui.frag.spv",
            .depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL, .blendEnable=false, .alphaToCoverageEnable=true
        })
        .registerMesh2DPipe(Lu::Graphics2DPipelineConfig{
            .name="Mesh2DPipe::SDFBackground", .capacity=256,
            .vertexShader="shader/mesh2d_ui.vert.spv", .fragmentShader="shader/mesh2d_background.frag.spv",
            .cullMode=VK_CULL_MODE_NONE,
            .depthWriteEnable=false, .depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL,
            .blendEnable=true
        })
        .registerFont("Font::Main", Demo::findFont(), 48)
        .registerFontPipe(Lu::Graphics2DPipelineConfig{
            .name="FontPipe::Basic", .capacity=1024, .vertexShader="shader/font_basic.vert.spv",
            .fragmentShader="shader/font_basic.frag.spv", .cullMode=VK_CULL_MODE_NONE,
            .depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL
        })
        .registerFontPipe(Lu::Graphics2DPipelineConfig{
            .name="FontPipe::Clip", .capacity=1024, .vertexShader="shader/font_clip.vert.spv",
            .fragmentShader="shader/font_clip.frag.spv", .cullMode=VK_CULL_MODE_NONE,
            .depthCompareOp=VK_COMPARE_OP_LESS_OR_EQUAL
        })
        .importModule<Lu::Module::UIButton>()
        .importModule<Lu::Module::UIScrollMatrix>()
        .importModule<Lu::Module::UIDragDrop>()
        .importModule<Demo::DragDropDemo>()
        .run();
}
