#include "App.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UIWindow.hpp"
#include "UIWindowModule.hpp"
#include "UITabContainer.hpp"
#include "UIScrollMatrix.hpp"
#include "UIScrollList.hpp"
#include "UIMultiLineTextField.hpp"
#include "UIDragDrop.hpp"
#include "UITextInput.hpp"
#include "UIPopup.hpp"
#include "UIPopupModule.hpp"
#include "UITooltip.hpp"
#include "UIGauge.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIStack.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/Mesh2D.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace Demo27 {

static std::string findFont() {
    for (const auto& path : {
             "C:/Windows/Fonts/segoeui.ttf",
             "C:/Windows/Fonts/arial.ttf",
             "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
             "/usr/share/fonts/TTF/DejaVuSans.ttf"}) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

enum class EquipSlot : uint8_t {
    None = 0,
    Head,
    Chest,
    Hands,
    Weapon,
    Offhand,
    Ring,
    Consumable
};

static uint32_t slotMask(EquipSlot s) {
    switch (s) {
        case EquipSlot::Head:       return 1u << 0;
        case EquipSlot::Chest:      return 1u << 1;
        case EquipSlot::Hands:      return 1u << 2;
        case EquipSlot::Weapon:     return 1u << 3;
        case EquipSlot::Offhand:    return 1u << 4;
        case EquipSlot::Ring:       return 1u << 5;
        case EquipSlot::Consumable: return 1u << 6;
        default:                    return 1u << 7;
    }
}

static const char* slotName(EquipSlot s) {
    switch (s) {
        case EquipSlot::Head:       return "Head";
        case EquipSlot::Chest:      return "Chest";
        case EquipSlot::Hands:      return "Hands";
        case EquipSlot::Weapon:     return "Weapon";
        case EquipSlot::Offhand:    return "Offhand";
        case EquipSlot::Ring:       return "Ring";
        case EquipSlot::Consumable: return "Consumable";
        default:                    return "Misc";
    }
}

struct ItemData {
    uint32_t id{0u};
    std::string name{};
    std::string shortCode{};
    EquipSlot slot{EquipSlot::None};
    uint8_t rarity{0u}; // 0..5 -> UITheme::rarityColors
    uint8_t iconKind{Lu::UI::IconKind::Star};
    uint32_t itemLevel{450u};
    int32_t armor{0};
    int32_t attackPower{0};
    float critPct{0.f};
    uint32_t stack{1u};
    std::string flavor{};
};

// Tag attached to a draggable item entity so UIDropZone callbacks know its origin cleanly.
struct DragItemRef {
    bool fromEquip{false};
    int32_t bagIndex{-1};
    EquipSlot equipSlot{EquipSlot::None};
    uint32_t itemId{0u};
};

struct StashSpanItem {
    uint64_t id{0u};
    std::string name{};
    std::string code{};
    uint32_t row{0u};
    uint32_t col{0u};
    glm::uvec2 span{1u, 1u};
    uint8_t rarity{3u};
    uint8_t iconKind{Lu::UI::IconKind::Star};
    std::string desc{};
};

struct ActionSlot {
    std::string name{};
    std::string hotkey{};
    Lu::KeyCode key{Lu::KeyCode::key1};
    uint8_t icon{Lu::UI::IconKind::Star};
    float maxCd{3.f};
    float remaining{0.f};
    float mpCost{0.08f};
    float hpDelta{0.f};
    uint8_t rarity{2u};
    flecs::entity entity{};
};

struct MMORPGState {
    static constexpr uint32_t BagCols = 5u;
    static constexpr uint32_t BagRows = 6u;
    static constexpr uint32_t BagCount = BagCols * BagRows;

    static constexpr uint32_t StashCols = 6u;
    static constexpr uint32_t StashRows = 8u;

    std::array<std::optional<ItemData>, BagCount> bag{};
    std::array<std::optional<ItemData>, 6> equipped{}; // indexed by (uint8_t)EquipSlot - 1

    std::vector<StashSpanItem> stashItems{};
    std::string searchFilter{};

    float hp{0.86f};
    float mp{0.72f};
    uint32_t gold{4285u};
    uint32_t silver{64u};
    uint32_t copper{19u};
    int themeIdx{0};

    std::array<ActionSlot, 12> actions{};

    // Live entity handles
    flecs::entity hpBar{};
    flecs::entity mpBar{};
    flecs::entity invWindow{};
    flecs::entity equipWindow{};
    flecs::entity chatWindow{};
    flecs::entity bagMatrix{};
    flecs::entity stashMatrix{};
    flecs::entity equipContentRoot{};
    flecs::entity generalLog{};
    flecs::entity combatLog{};
    flecs::entity notesField{};
    flecs::entity chatTabs{};
    flecs::entity statsLabel{};
    flecs::entity destroyModal{};

    bool bagDirty{false};
    bool equipDirty{false};
    bool stashDirty{false};

    std::optional<ItemData>& equipAt(EquipSlot s) {
        const size_t idx = std::clamp<size_t>(static_cast<size_t>(s) - 1u, 0u, 5u);
        return equipped[idx];
    }

    uint32_t occupiedBagCount() const {
        uint32_t c = 0u;
        for (const auto& s : bag) if (s.has_value()) ++c;
        return c;
    }

    int32_t firstEmptyBagSlot() const {
        for (uint32_t i = 0; i < BagCount; ++i) {
            if (!bag[i].has_value()) return static_cast<int32_t>(i);
        }
        return -1;
    }

    void computeStats(uint32_t& outIlvl, int32_t& outArmor, int32_t& outAp, float& outCrit) const {
        uint32_t sumIlvl = 0u, count = 0u;
        int32_t armor = 120, ap = 85;
        float crit = 8.0f;
        for (const auto& eq : equipped) {
            if (!eq.has_value()) continue;
            sumIlvl += eq->itemLevel;
            ++count;
            armor += eq->armor;
            ap += eq->attackPower;
            crit += eq->critPct;
        }
        outIlvl = count > 0u ? (sumIlvl / count) : 0u;
        outArmor = armor;
        outAp = ap;
        outCrit = crit;
    }

    void logGeneral(const std::string& prefix, glm::vec4 prefixCol, const std::string& msg) {
        if (!generalLog.is_alive()) return;
        if (auto* tf = generalLog.try_get_mut<Lu::Component::UIMultiLineTextField>()) {
            tf->appendEntry({.timestamp = "[05:42]", .prefix = prefix, .prefixColor = prefixCol, .text = msg});
        }
    }

    void logCombat(const std::string& prefix, glm::vec4 prefixCol, const std::string& msg) {
        if (!combatLog.is_alive()) return;
        if (auto* tf = combatLog.try_get_mut<Lu::Component::UIMultiLineTextField>()) {
            tf->appendEntry({.timestamp = "[05:42]", .prefix = prefix, .prefixColor = prefixCol, .text = msg});
        }
    }
};

static bool matchesFilter(const ItemData& item, const std::string& filter) {
    if (filter.empty()) return true;
    auto toLow = [](std::string s) {
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    const std::string f = toLow(filter);
    return toLow(item.name).find(f) != std::string::npos ||
           toLow(slotName(item.slot)).find(f) != std::string::npos;
}

struct MMORPGShowcase {
    std::shared_ptr<MMORPGState> st;

    explicit MMORPGShowcase(flecs::world& world) : st(std::make_shared<MMORPGState>()) {
        using namespace Lu::Component;
        namespace UI = Lu::UI;

        world.component<DragItemRef>();

        // ---- Seed initial hero gear & backpack items ----
        st->equipAt(EquipSlot::Head)    = ItemData{1, "Crown of Starlight",     "CRN", EquipSlot::Head,    3, UI::IconKind::Star,  476, 180,  42, 3.2f, 1, "Woven from astral silver."};
        st->equipAt(EquipSlot::Chest)   = ItemData{2, "Aegis Breastplate",      "AEG", EquipSlot::Chest,   4, UI::IconKind::Lock,  489, 340,  58, 4.1f, 1, "Forged in the Sunwell."};
        st->equipAt(EquipSlot::Weapon)  = ItemData{3, "Dawnbreaker Greatsword", "DWN", EquipSlot::Weapon,  4, UI::IconKind::Plus,  492,  45, 210, 6.5f, 1, "Cleaves shadow on strike."};
        st->equipAt(EquipSlot::Ring)    = ItemData{4, "Signet of Eternity",     "SGN", EquipSlot::Ring,    3, UI::IconKind::Gear,  472,  35,  64, 4.8f, 1, "Hums with arcane resonance."};

        st->bag[0]  = ItemData{10, "Helm of the Eclipse",   "HLM", EquipSlot::Head,       4, UI::IconKind::Star,  495, 220,  55, 4.6f, 1, "Outshines lesser helms."};
        st->bag[1]  = ItemData{11, "Shadowsilk Jerkin",     "SHD", EquipSlot::Chest,      3, UI::IconKind::Lock,  470, 240,  82, 5.2f, 1, "Light yet resilient."};
        st->bag[2]  = ItemData{12, "Gauntlets of Valor",    "GNT", EquipSlot::Hands,      3, UI::IconKind::Plus,  480, 155,  70, 3.5f, 1, "Steady grip in battle."};
        st->bag[3]  = ItemData{13, "Voidfang Blade",        "VDF", EquipSlot::Weapon,     5, UI::IconKind::Cross, 505,  30, 265, 8.0f, 1, "Whispers of the abyss."};
        st->bag[4]  = ItemData{14, "Bulwark of Dawn",       "BLW", EquipSlot::Offhand,    3, UI::IconKind::Lock,  478, 290,  25, 2.0f, 1, "Blocks devastating blows."};
        st->bag[5]  = ItemData{15, "Band of Frostfire",     "FRF", EquipSlot::Ring,       2, UI::IconKind::Gear,  460,  20,  48, 3.9f, 1, "Twin-elemental loop."};
        st->bag[6]  = ItemData{16, "Elixir of Vitality",    "ELX", EquipSlot::Consumable, 1, UI::IconKind::Plus,  400,   0,   0, 0.0f, 8, "Restores 22% Health."};
        st->bag[7]  = ItemData{17, "Mana Draught",          "MNA", EquipSlot::Consumable, 2, UI::IconKind::Star,  400,   0,   0, 0.0f, 5, "Restores 28% Mana."};
        st->bag[8]  = ItemData{18, "Tome of Arcana",        "TME", EquipSlot::Offhand,    4, UI::IconKind::Star,  486,  75, 130, 5.8f, 1, "Pages glow with runes."};
        st->bag[9]  = ItemData{19, "Ironclad Grips",        "IRN", EquipSlot::Hands,      2, UI::IconKind::Gear,  458, 130,  44, 2.1f, 1, "Riveted dwarven steel."};
        st->bag[11] = ItemData{20, "Astral Compass",        "CMP", EquipSlot::Consumable, 3, UI::IconKind::Search,440,   0,   0, 0.0f, 1, "Reveals hidden vaults."};
        st->bag[13] = ItemData{21, "Cinderblade",           "CND", EquipSlot::Weapon,     2, UI::IconKind::Cross, 452,  15, 165, 4.0f, 1, "Smolders with embers."};

        st->stashItems = {
            {101, "Titanforged Cuirass",  "2x2", 0, 0, {2u, 2u}, 4, UI::IconKind::Lock,  "Heavy 2x2 chest armor stored in vault."},
            {102, "Runeblade Greatsword", "1x3", 0, 2, {1u, 3u}, 5, UI::IconKind::Cross, "Colossal 1x3 two-handed relic blade."},
            {103, "Dragonscale Warbelt",  "2x1", 0, 3, {2u, 1u}, 3, UI::IconKind::Gear,  "Reinforced 2x1 plate waistguard."},
            {104, "Astral Grimoire",      "2x2", 2, 3, {2u, 2u}, 3, UI::IconKind::Star,  "Ancient 2x2 spellbook of the spire."}
        };

        st->actions = {{
            {"Starfire Bolt", "1", Lu::KeyCode::key1, UI::IconKind::Star,  2.2f, 0.f, 0.09f,  0.00f, 2},
            {"Aegis Barrier", "2", Lu::KeyCode::key2, UI::IconKind::Lock,  5.0f, 0.f, 0.12f,  0.00f, 3},
            {"Vitality Surge","3", Lu::KeyCode::key3, UI::IconKind::Plus,  4.0f, 0.f, 0.14f,  0.18f, 1},
            {"Void Slash",    "4", Lu::KeyCode::key4, UI::IconKind::Cross, 3.5f, 0.f, 0.11f, -0.08f, 4},
            {"Arcane Nova",   "5", Lu::KeyCode::key5, UI::IconKind::Gear,  7.5f, 0.f, 0.22f,  0.00f, 3},
            {"Solar Flare",   "6", Lu::KeyCode::key6, UI::IconKind::Star,  9.0f, 0.f, 0.25f,  0.00f, 4},
            {"Blink Step",    "Q", Lu::KeyCode::keyQ, UI::IconKind::ChevronRight, 6.0f, 0.f, 0.08f, 0.f, 2},
            {"Frost Ward",    "E", Lu::KeyCode::keyE, UI::IconKind::Lock,  8.0f, 0.f, 0.10f,  0.05f, 2},
            {"Health Potion", "R", Lu::KeyCode::keyR, UI::IconKind::Plus, 10.0f, 0.f, 0.00f,  0.22f, 1},
            {"Mana Draught",  "F", Lu::KeyCode::keyF, UI::IconKind::Minus,10.0f, 0.f,-0.28f,  0.00f, 2},
            {"Inspect",       "V", Lu::KeyCode::keyV, UI::IconKind::Search,1.5f, 0.f, 0.00f,  0.00f, 0},
            {"Hearthstone",   "H", Lu::KeyCode::keyH, UI::IconKind::Star, 15.0f, 0.f, 0.00f,  0.10f, 3}
        }};

        // Helper: build rich tooltip + optional Shift/Alt comparison card
        auto attachItemTooltip = [st = st](flecs::entity e, const ItemData& item, bool allowCompare) {
            flecs::world w = e.world();
            const auto* th = UI::Style::tryGetTheme(w);
            const glm::vec4 rCol = th ? th->rarityColors[std::min<size_t>(item.rarity, 5u)] : UI::srgb(0.8f, 0.85f, 0.95f, 1.f);

            std::string body = "Slot: " + std::string(slotName(item.slot)) + "   |   iLvl " + std::to_string(item.itemLevel);
            if (item.armor > 0)       body += "\n+" + std::to_string(item.armor) + " Armor";
            if (item.attackPower > 0) body += "\n+" + std::to_string(item.attackPower) + " Attack Power";
            if (item.critPct > 0.f) {
                char buf[32]; std::snprintf(buf, sizeof(buf), "\n+%.1f%% Critical Strike", item.critPct);
                body += buf;
            }
            if (!item.flavor.empty()) body += "\n\"" + item.flavor + "\"";
            if (allowCompare && item.slot != EquipSlot::Consumable && item.slot != EquipSlot::None) {
                body += "\n[Hold Shift to compare equipped]";
            }

            UITooltip tip{
                .title = item.name,
                .subtitle = std::string(slotName(item.slot)) + "  •  iLvl " + std::to_string(item.itemLevel),
                .body = body,
                .accentColor = rCol,
                .maxWidth = 260.f,
                .delay = 0.14f
            };

            if (allowCompare && item.slot != EquipSlot::Consumable && item.slot != EquipSlot::None) {
                const EquipSlot s = item.slot;
                tip.compareSize = {245.f, 128.f};
                tip.createCompareContent = [st, s](flecs::entity root) {
                    flecs::world cw = root.world();
                    const auto* cth = UI::Style::tryGetTheme(cw);
                    const auto& eq = st->equipAt(s);
                    auto stack = cw.entity().set(flecs::Parent{root})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                        .add<Transform2DGpu>()
                        .set(UIStack{
                            .direction = UIStackDirection::Vertical,
                            .size = {218.f, 0.f},
                            .padding = {0.f, 0.f, 0.f, 0.f},
                            .spacing = {0.f, 4.f},
                            .itemCount = eq ? 3u : 2u,
                            .createItem = [eq, s, cth](flecs::entity row, uint32_t idx) {
                                if (idx == 0) {
                                    row.set(UILabel{.text = "CURRENTLY EQUIPPED", .fontSize = 11.f,
                                                    .color = cth ? cth->warning : UI::srgb(0.95f, 0.72f, 0.25f, 1.f)});
                                } else if (idx == 1) {
                                    const glm::vec4 col = (eq && cth) ? cth->rarityColors[std::min<size_t>(eq->rarity, 5u)]
                                                                      : UI::srgb(0.7f, 0.75f, 0.82f, 1.f);
                                    row.set(UILabel{.text = eq ? eq->name : (std::string("Empty ") + slotName(s) + " Slot"),
                                                    .fontSize = 14.f, .color = col});
                                } else if (idx == 2 && eq) {
                                    std::string stats = "iLvl " + std::to_string(eq->itemLevel);
                                    if (eq->armor > 0) stats += "  •  +" + std::to_string(eq->armor) + " Armor";
                                    if (eq->attackPower > 0) stats += "\n+" + std::to_string(eq->attackPower) + " Attack Power";
                                    if (eq->critPct > 0.f) {
                                        char b[32]; std::snprintf(b, sizeof(b), "  •  +%.1f%% Crit", eq->critPct);
                                        stats += b;
                                    }
                                    row.set(UILabel{.text = stats, .fontSize = 12.f,
                                                    .color = cth ? cth->textPrimary : UI::srgb(0.9f, 0.94f, 0.98f, 1.f),
                                                    .maxWidth = 216.f});
                                }
                            }
                        });
                    (void)stack;
                };
            }
            e.set<UITooltip>(std::move(tip));
        };

        // Helper: open destroy confirmation UIModal
        auto promptDestroy = [st = st, &world](int32_t bagIdx) {
            if (bagIdx < 0 || bagIdx >= static_cast<int32_t>(MMORPGState::BagCount)) return;
            if (!st->bag[bagIdx].has_value()) return;
            const std::string itemName = st->bag[bagIdx]->name;

            if (st->destroyModal.is_alive()) st->destroyModal.destruct();
            st->destroyModal = world.entity("DestroyItemModal")
                .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = UI::Layer::ModalScrim})
                .add<Transform2DGpu>()
                .set(UIModal{
                    .title = "Destroy Item?",
                    .size = {380.f, 180.f},
                    .dismissOnEscape = true,
                    .createContent = [itemName](flecs::entity slot, glm::vec2 sz) {
                        slot.world().entity().set(flecs::Parent{slot})
                            .set<Transform2D>({.position = {4.f, 8.f}, .positionZ = 1u})
                            .add<Transform2DGpu>()
                            .set(UILabel{
                                .text = "Permanently destroy \"" + itemName + "\"?\nThis action cannot be undone.",
                                .fontSize = 13.5f, .maxWidth = sz.x - 8.f
                            });
                    },
                    .actions = {
                        UIModalAction{.label = "Cancel", .onClick = [st](flecs::entity m) { if (m.is_alive()) m.destruct(); }},
                        UIModalAction{.label = "Destroy", .isDanger = true, .onClick = [st, bagIdx, itemName](flecs::entity m) {
                            if (bagIdx >= 0 && bagIdx < static_cast<int32_t>(MMORPGState::BagCount)) {
                                st->bag[bagIdx].reset();
                                st->bagDirty = true;
                                st->logGeneral("[Loot]", UI::srgb(0.96f, 0.36f, 0.36f, 1.f), "Destroyed " + itemName + ".");
                            }
                            if (m.is_alive()) m.destruct();
                        }}
                    }
                });
        };

        // Helper: equip item from bag index
        auto equipFromBag = [st = st](int32_t bagIdx) {
            if (bagIdx < 0 || bagIdx >= static_cast<int32_t>(MMORPGState::BagCount)) return;
            if (!st->bag[bagIdx].has_value()) return;
            ItemData item = *st->bag[bagIdx];
            if (item.slot == EquipSlot::Consumable) {
                st->hp = std::min(1.f, st->hp + 0.20f);
                st->mp = std::min(1.f, st->mp + 0.25f);
                st->logCombat("[Use]", UI::srgb(0.32f, 0.88f, 0.48f, 1.f), "Used " + item.name + ".");
                if (item.stack > 1u) {
                    --st->bag[bagIdx]->stack;
                } else {
                    st->bag[bagIdx].reset();
                }
                st->bagDirty = true;
                return;
            }
            if (item.slot == EquipSlot::None) return;
            auto prev = st->equipAt(item.slot);
            st->equipAt(item.slot) = item;
            st->bag[bagIdx] = prev;
            st->bagDirty = true;
            st->equipDirty = true;
            st->logCombat("[Equip]", UI::srgb(0.96f, 0.78f, 0.28f, 1.f), "Equipped " + item.name + " (" + slotName(item.slot) + ").");
        };

        // Helper: build item button style with rarity rim
        auto makeItemStyle = [](flecs::world w, uint8_t rarity, bool dimmed) {
            const auto* th = UI::Style::tryGetTheme(w);
            UIStateStyle style = th ? th->slot : UIStateStyle{};
            const glm::vec4 rCol = th ? th->rarityColors[std::min<size_t>(rarity, 5u)] : UI::srgb(0.75f, 0.82f, 0.90f, 1.f);
            const float a = dimmed ? 0.30f : 1.0f;
            style.idle.fill = glm::vec4(glm::mix(glm::vec3(style.idle.fill), glm::vec3(rCol), 0.16f), 0.96f * a);
            style.idle.border = glm::vec4(rCol.r, rCol.g, rCol.b, 0.88f * a);
            style.idle.borderWidth = 1.6f;
            style.idle.cornerRadius = 6.f;
            style.hover.fill = glm::vec4(glm::mix(glm::vec3(style.hover.fill), glm::vec3(rCol), 0.28f), 1.0f * a);
            style.hover.border = glm::vec4(rCol.r, rCol.g, rCol.b, 1.0f * a);
            style.hover.glow = glm::vec4(rCol.r, rCol.g, rCol.b, 0.35f * a);
            style.hover.borderWidth = 1.8f;
            style.hover.cornerRadius = 6.f;
            style.pressed = style.hover;
            return style;
        };

        // ---- Rebuild Backpack UIScrollMatrix ----
        auto rebuildBagMatrix = [st = st, attachItemTooltip, promptDestroy, equipFromBag, makeItemStyle]() {
            if (!st->bagMatrix.is_alive()) return;
            flecs::world w = st->bagMatrix.world();
            const auto* th = UI::Style::tryGetTheme(w);
            const glm::vec2 curSize = st->bagMatrix.try_get<UIScrollMatrix>()
                ? st->bagMatrix.get<UIScrollMatrix>().size : glm::vec2(320.f, 260.f);
            const float curScroll = st->bagMatrix.try_get<UIScrollMatrix>()
                ? st->bagMatrix.get<UIScrollMatrix>().scroll : 0.f;

            // Update Inventory window header badge
            if (st->invWindow.is_alive()) {
                if (auto* win = st->invWindow.try_get_mut<UIWindow>()) {
                    win->subtitle = std::to_string(st->occupiedBagCount()) + " / " + std::to_string(MMORPGState::BagCount);
                }
            }

            st->bagMatrix.set(UIScrollMatrix{
                .size = curSize,
                .mode = UIMatrixMode::FixedSlots,
                .columns = MMORPGState::BagCols,
                .rows = MMORPGState::BagRows,
                .itemSize = {54.f, 54.f},
                .spacing = {6.f, 6.f},
                .padding = 8.f,
                .scroll = curScroll,
                .scrollbarWidth = 6.f,
                .createItem = [st, th, attachItemTooltip, promptDestroy, equipFromBag, makeItemStyle](flecs::entity slot, uint32_t r, uint32_t c, glm::vec2 sz) {
                    const uint32_t idx = r * MMORPGState::BagCols + c;
                    flecs::world sw = slot.world();
                    const flecs::entity quad = UI::Style::resolveMesh(sw, {});
                    const flecs::entity pipe = UI::Style::resolveSurfacePipeline(sw, {}, 0.9f);
                    const flecs::entity softPipe = UI::Style::resolveSoftPipeline(sw, {});

                    // Every FixedSlot renders a recessed drop-ready socket + UIDropZone
                    const UISurface sockSurf = th ? th->slot.idle : UISurface{};
                    slot.set(UIDropZone{
                        .mesh = quad, .meshPipeline = pipe,
                        .mesh2 = quad, .meshPipeline2 = softPipe,
                        .color = glm::vec4(glm::vec3(sockSurf.fill) * 0.78f, 0.92f),
                        .hoverColor = UI::srgb(0.10f, 0.34f, 0.26f, 0.95f),
                        .rejectColor = UI::srgb(0.36f, 0.12f, 0.14f, 0.95f),
                        .meshParams = {6.f, 1.2f, 0.f, -0.06f},
                        .hoverMeshParams = {6.f, 1.8f, 0.f, 0.10f},
                        .mesh2Color = {0.f, 0.f, 0.f, 0.f},
                        .hoverMesh2Color = UI::srgb(0.22f, 0.85f, 0.56f, 0.45f),
                        .size = sz,
                        .acceptMask = 0xFFFFFFFFu,
                        .onDrop = [st, idx](flecs::entity, flecs::entity draggable) {
                            const auto* ref = draggable.try_get<DragItemRef>();
                            if (!ref) return;
                            if (!ref->fromEquip) {
                                if (ref->bagIndex >= 0 && ref->bagIndex != static_cast<int32_t>(idx)) {
                                    std::swap(st->bag[ref->bagIndex], st->bag[idx]);
                                    st->bagDirty = true;
                                }
                            } else {
                                auto& eqSlot = st->equipAt(ref->equipSlot);
                                if (eqSlot.has_value()) {
                                    if (!st->bag[idx].has_value()) {
                                        st->bag[idx] = eqSlot;
                                        eqSlot.reset();
                                        st->bagDirty = true;
                                        st->equipDirty = true;
                                    } else if (st->bag[idx]->slot == ref->equipSlot) {
                                        std::swap(st->bag[idx], eqSlot);
                                        st->bagDirty = true;
                                        st->equipDirty = true;
                                    }
                                }
                            }
                        }
                    });

                    // If occupied, spawn draggable item child inside this socket
                    if (idx < MMORPGState::BagCount && st->bag[idx].has_value()) {
                        const ItemData item = *st->bag[idx];
                        const bool dimmed = !matchesFilter(item, st->searchFilter);
                        auto itemEnt = sw.entity().set(flecs::Parent{slot})
                            .set<Transform2D>({.position = {2.f, 2.f}, .positionZ = 4u})
                            .add<Transform2DGpu>()
                            .set<DragItemRef>({.fromEquip = false, .bagIndex = static_cast<int32_t>(idx), .equipSlot = item.slot, .itemId = item.id});

                        itemEnt.set(UIButton{
                            .text = item.shortCode,
                            .fontSize = 11.5f,
                            .customStyle = true,
                            .style = makeItemStyle(sw, item.rarity, dimmed),
                            .iconKind = item.iconKind,
                            .iconSize = {14.f, 14.f},
                            .badgeText = item.stack > 1u ? std::to_string(item.stack) : "",
                            .size = sz - glm::vec2(4.f),
                            .onRightClicked = [st, idx, item, equipFromBag, promptDestroy](flecs::entity btnEnt, UIMouseModifiers) {
                                flecs::world mw = btnEnt.world();
                                const auto* inp = mw.try_get<InputState>();
                                const glm::vec2 pos = inp ? inp->getCursorPosition() : glm::vec2(400.f, 300.f);
                                Lu::UI::openContextMenu(mw, pos, {
                                    {.label = item.slot == EquipSlot::Consumable ? "Use Item" : "Equip",
                                     .iconKind = UI::IconKind::Check,
                                     .onSelect = [equipFromBag, idx]() { equipFromBag(static_cast<int32_t>(idx)); }},
                                    {.label = "Link in Chat",
                                     .iconKind = UI::IconKind::Star,
                                     .onSelect = [st, item]() {
                                         st->logGeneral("[Item]", UI::srgb(0.45f, 0.82f, 1.f, 1.f),
                                                        "[" + item.name + "] (iLvl " + std::to_string(item.itemLevel) + ")");
                                     }},
                                    {.isSeparator = true},
                                    {.label = "Destroy",
                                     .iconKind = UI::IconKind::Cross,
                                     .onSelect = [promptDestroy, idx]() { promptDestroy(static_cast<int32_t>(idx)); }}
                                });
                            },
                            .onDoubleClicked = [equipFromBag, idx](flecs::entity) {
                                equipFromBag(static_cast<int32_t>(idx));
                            }
                        });

                        // Move-mode UIDraggable with escapeClipOnDrag = true!
                        itemEnt.set(UIDraggable{
                            .size = sz - glm::vec2(4.f),
                            .mode = UIDragMode::Move,
                            .group = slotMask(item.slot),
                            .dragThreshold = 4.f,
                            .dragLayer = UI::Layer::DragLayer,
                            .raiseOnDrag = true,
                            .escapeClipOnDrag = true,
                            .revertOnMiss = true,
                            .onDropOutside = [promptDestroy, idx](flecs::entity, glm::vec2) {
                                promptDestroy(static_cast<int32_t>(idx));
                            }
                        });

                        attachItemTooltip(itemEnt, item, true);
                    }
                }
            });
        };

        // ---- Rebuild Paperdoll Equipment Window Content ----
        auto rebuildEquipContent = [st = st, attachItemTooltip, makeItemStyle]() {
            if (!st->equipContentRoot.is_alive()) return;
            flecs::world w = st->equipContentRoot.world();
            const auto* th = UI::Style::tryGetTheme(w);
            st->equipContentRoot.children([](flecs::entity ch) { ch.destruct(); });

            const glm::vec2 cSz = st->equipContentRoot.try_get<UIRect>()
                ? st->equipContentRoot.get<UIRect>().size : glm::vec2(320.f, 290.f);

            const flecs::entity quad = UI::Style::resolveMesh(w, {});
            const flecs::entity pipe = UI::Style::resolveSurfacePipeline(w, {}, 0.9f);
            const flecs::entity softPipe = UI::Style::resolveSoftPipeline(w, {});

            uint32_t ilvl = 0u; int32_t armor = 0, ap = 0; float crit = 0.f;
            st->computeStats(ilvl, armor, ap, crit);
            if (st->equipWindow.is_alive()) {
                if (auto* win = st->equipWindow.try_get_mut<UIWindow>()) {
                    win->subtitle = "iLvl " + std::to_string(ilvl);
                }
            }

            // Central Hero Crest & Stats card
            const float slotSz = 62.f;
            const float centerX = slotSz + 16.f;
            const float centerW = std::max(120.f, cSz.x - 2.f * (slotSz + 16.f));
            auto centerPanel = w.entity().set(flecs::Parent{st->equipContentRoot})
                .set<Transform2D>({.position = {centerX, 6.f}, .positionZ = 1u})
                .add<Transform2DGpu>()
                .set(UIPanel{
                    .size = {centerW, 214.f},
                    .glass = true,
                    .title = "AELINDRA",
                    .titleAlign = Lu::TextAlign::Center
                });

            char statsBuf[192];
            std::snprintf(statsBuf, sizeof(statsBuf),
                "Arcane Sentinel  •  Lv. 60\n\n"
                "Item Level:    %u\n"
                "Armor:         %d\n"
                "Attack Power:  %d\n"
                "Crit Strike:   %.1f%%",
                ilvl, armor, ap, crit);

            st->statsLabel = w.entity().set(flecs::Parent{centerPanel})
                .set<Transform2D>({.position = {12.f, 44.f}, .positionZ = 3u})
                .add<Transform2DGpu>()
                .set(UILabel{
                    .text = statsBuf, .fontSize = 12.5f,
                    .color = th ? th->textPrimary : UI::srgb(0.90f, 0.94f, 0.98f, 1.f),
                    .maxWidth = centerW - 24.f
                });

            // 6 Typed Paperdoll Equipment Slots (3 Left + 3 Right)
            const std::array<std::pair<EquipSlot, glm::vec2>, 6> layout{{
                {EquipSlot::Head,    {4.f, 6.f}},
                {EquipSlot::Chest,   {4.f, 82.f}},
                {EquipSlot::Hands,   {4.f, 158.f}},
                {EquipSlot::Weapon,  {cSz.x - slotSz - 4.f, 6.f}},
                {EquipSlot::Offhand, {cSz.x - slotSz - 4.f, 82.f}},
                {EquipSlot::Ring,    {cSz.x - slotSz - 4.f, 158.f}}
            }};

            for (const auto& [slotType, pos] : layout) {
                const UISurface sockSurf = th ? th->slot.idle : UISurface{};
                auto zone = w.entity().set(flecs::Parent{st->equipContentRoot})
                    .set<Transform2D>({.position = pos, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UIDropZone{
                        .mesh = quad, .meshPipeline = pipe,
                        .mesh2 = quad, .meshPipeline2 = softPipe,
                        .font = UI::Style::resolveFont(w, {}),
                        .fontPipeline = UI::Style::resolveFontPipeline(w, {}),
                        .text = st->equipAt(slotType).has_value() ? "" : slotName(slotType),
                        .color = glm::vec4(glm::vec3(sockSurf.fill) * 0.80f, 0.94f),
                        .hoverColor = UI::srgb(0.10f, 0.38f, 0.28f, 0.98f),
                        .rejectColor = UI::srgb(0.40f, 0.12f, 0.14f, 0.98f),
                        .textColor = th ? th->textMuted : UI::srgb(0.55f, 0.62f, 0.72f, 1.f),
                        .fontSize = 11.f,
                        .meshParams = {8.f, 1.4f, 0.f, -0.06f},
                        .hoverMeshParams = {8.f, 2.0f, 0.f, 0.12f},
                        .hoverMesh2Color = UI::srgb(0.24f, 0.90f, 0.56f, 0.55f),
                        .textTransform = {.position = {slotSz * 0.5f, slotSz * 0.5f - 6.f}, .positionZ = 2u},
                        .size = {slotSz, slotSz},
                        .acceptMask = slotMask(slotType),
                        .onDrop = [st, slotType](flecs::entity, flecs::entity draggable) {
                            const auto* ref = draggable.try_get<DragItemRef>();
                            if (!ref || ref->fromEquip || ref->bagIndex < 0) return;
                            auto& src = st->bag[ref->bagIndex];
                            if (!src.has_value() || src->slot != slotType) return;
                            const std::string equippedName = src->name;
                            std::swap(src, st->equipAt(slotType));
                            st->bagDirty = true;
                            st->equipDirty = true;
                            st->logCombat("[Equip]", UI::srgb(0.96f, 0.78f, 0.28f, 1.f),
                                          "Equipped " + equippedName + " into " + slotName(slotType) + ".");
                        }
                    });

                if (const auto& eq = st->equipAt(slotType); eq.has_value()) {
                    const ItemData item = *eq;
                    auto eqEnt = w.entity().set(flecs::Parent{zone})
                        .set<Transform2D>({.position = {3.f, 3.f}, .positionZ = 4u})
                        .add<Transform2DGpu>()
                        .set<DragItemRef>({.fromEquip = true, .bagIndex = -1, .equipSlot = slotType, .itemId = item.id});

                    eqEnt.set(UIButton{
                        .text = item.shortCode,
                        .fontSize = 12.f,
                        .customStyle = true,
                        .style = makeItemStyle(w, item.rarity, false),
                        .iconKind = item.iconKind,
                        .iconSize = {15.f, 15.f},
                        .size = {slotSz - 6.f, slotSz - 6.f},
                        .onRightClicked = [st, slotType](flecs::entity, UIMouseModifiers) {
                            const int32_t emptyIdx = st->firstEmptyBagSlot();
                            if (emptyIdx >= 0 && st->equipAt(slotType).has_value()) {
                                const std::string nm = st->equipAt(slotType)->name;
                                st->bag[emptyIdx] = st->equipAt(slotType);
                                st->equipAt(slotType).reset();
                                st->bagDirty = true;
                                st->equipDirty = true;
                                st->logCombat("[Equip]", UI::srgb(0.65f, 0.78f, 0.96f, 1.f), "Unequipped " + nm + ".");
                            }
                        }
                    });

                    eqEnt.set(UIDraggable{
                        .size = {slotSz - 6.f, slotSz - 6.f},
                        .mode = UIDragMode::Move,
                        .group = slotMask(slotType),
                        .dragThreshold = 4.f,
                        .dragLayer = UI::Layer::DragLayer,
                        .raiseOnDrag = true,
                        .escapeClipOnDrag = true,
                        .revertOnMiss = true
                    });

                    attachItemTooltip(eqEnt, item, false);
                }
            }
        };

        // ---- Rebuild Multi-Cell Span Stash UIScrollMatrix ----
        auto rebuildStashMatrix = [st = st, makeItemStyle]() {
            if (!st->stashMatrix.is_alive()) return;
            flecs::world w = st->stashMatrix.world();
            const auto* th = UI::Style::tryGetTheme(w);
            const glm::vec2 curSize = st->stashMatrix.try_get<UIScrollMatrix>()
                ? st->stashMatrix.get<UIScrollMatrix>().size : glm::vec2(320.f, 290.f);
            const float curScroll = st->stashMatrix.try_get<UIScrollMatrix>()
                ? st->stashMatrix.get<UIScrollMatrix>().scroll : 0.f;

            std::vector<UIMatrixSpanItem> occ;
            for (const auto& it : st->stashItems) occ.push_back({it.row, it.col, it.span, it.id});

            UIScrollMatrix mat{
                .size = curSize,
                .mode = UIMatrixMode::FixedSlots,
                .columns = MMORPGState::StashCols,
                .rows = MMORPGState::StashRows,
                .itemSize = {46.f, 46.f},
                .spacing = {4.f, 4.f},
                .padding = 8.f,
                .scroll = curScroll,
                .scrollbarWidth = 6.f,
                .spanOccupancy = occ
            };

            mat.createItem = [st, th, makeItemStyle](flecs::entity slot, uint32_t r, uint32_t c, glm::vec2 sz) {
                flecs::world sw = slot.world();
                const flecs::entity quad = UI::Style::resolveMesh(sw, {});
                const flecs::entity pipe = UI::Style::resolveSurfacePipeline(sw, {}, 0.9f);
                const UISurface sockSurf = th ? th->slot.idle : UISurface{};

                slot.set(UIDropZone{
                    .mesh = quad, .meshPipeline = pipe,
                    .color = glm::vec4(glm::vec3(sockSurf.fill) * 0.74f, 0.90f),
                    .hoverColor = UI::srgb(0.10f, 0.34f, 0.26f, 0.95f),
                    .rejectColor = UI::srgb(0.38f, 0.12f, 0.14f, 0.95f),
                    .meshParams = {4.f, 1.f, 0.f, -0.05f},
                    .hoverMeshParams = {4.f, 1.6f, 0.f, 0.10f},
                    .size = sz,
                    .acceptMask = 1u << 10,
                    .canAccept = [st, r, c](flecs::entity, flecs::entity draggable) {
                        const auto* ref = draggable.try_get<DragItemRef>();
                        if (!ref || !st->stashMatrix.is_alive()) return false;
                        const auto* m = st->stashMatrix.try_get<UIScrollMatrix>();
                        if (!m) return false;
                        for (const auto& si : st->stashItems) {
                            if (si.id == ref->itemId) {
                                return m->canPlace(r, c, si.span, si.id);
                            }
                        }
                        return false;
                    },
                    .onDrop = [st, r, c](flecs::entity, flecs::entity draggable) {
                        const auto* ref = draggable.try_get<DragItemRef>();
                        if (!ref) return;
                        for (auto& si : st->stashItems) {
                            if (si.id == ref->itemId) {
                                si.row = r;
                                si.col = c;
                                st->stashDirty = true;
                                break;
                            }
                        }
                    }
                });

                // Render multi-cell spanned item anchored at its top-left (row, col)
                for (const auto& si : st->stashItems) {
                    if (si.row == r && si.col == c) {
                        const glm::vec2 spanSz{
                            static_cast<float>(si.span.x) * sz.x + static_cast<float>(si.span.x - 1u) * 4.f,
                            static_cast<float>(si.span.y) * sz.y + static_cast<float>(si.span.y - 1u) * 4.f
                        };
                        auto spanEnt = sw.entity().set(flecs::Parent{slot})
                            .set<Transform2D>({.position = {2.f, 2.f}, .positionZ = 6u})
                            .add<Transform2DGpu>()
                            .set<DragItemRef>({.fromEquip = false, .bagIndex = -1, .itemId = static_cast<uint32_t>(si.id)});

                        spanEnt.set(UIButton{
                            .text = si.code,
                            .fontSize = 13.f,
                            .customStyle = true,
                            .style = makeItemStyle(sw, si.rarity, false),
                            .iconKind = si.iconKind,
                            .iconSize = {16.f, 16.f},
                            .size = spanSz - glm::vec2(4.f)
                        });
                        spanEnt.set(UIDraggable{
                            .size = spanSz - glm::vec2(4.f),
                            .mode = UIDragMode::Move,
                            .group = 1u << 10,
                            .dragThreshold = 4.f,
                            .dragLayer = UI::Layer::DragLayer,
                            .raiseOnDrag = true,
                            .escapeClipOnDrag = true,
                            .revertOnMiss = true
                        });
                        spanEnt.set(UITooltip{
                            .title = si.name,
                            .subtitle = "Multi-Cell Stash Item (" + si.code + ")",
                            .body = si.desc + "\nDrag onto any open top-left cell to relocate.",
                            .accentColor = th ? th->rarityColors[std::min<size_t>(si.rarity, 5u)] : UI::srgb(0.8f, 0.7f, 0.4f, 1.f),
                            .delay = 0.14f
                        });
                        break;
                    }
                }
            };

            st->stashMatrix.set(std::move(mat));
        };

        // =========================================================================================
        // 1. TOP-LEFT HERO UNIT FRAME (UIAnchor::TopLeft)
        // =========================================================================================
        auto unitFrame = world.entity("HeroUnitFrame")
            .set<Transform2D>({.positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopLeft, .offset = {16.f, 14.f}})
            .set(UIPanel{.size = {316.f, 92.f}, .glass = true});

        // Circular hero portrait with legendary rim
        auto portraitT = world.entity().set(flecs::Parent{unitFrame})
            .set<Transform2D>({.position = {12.f, 14.f}, .positionZ = 3u, .scale = {64.f, 64.f}})
            .add<Transform2DGpu>();
        world.entity().set(flecs::Parent{portraitT}).set(Mesh2D{
            .mesh = UI::Style::resolveMesh(world, {}),
            .pipeline = UI::Style::resolveSurfacePipeline(world, {}, 1.f),
            .color = UI::srgb(0.12f, 0.22f, 0.36f, 1.f),
            .params = {32.f, 2.5f, 0.f, 0.18f},
            .extra = UI::srgb(0.95f, 0.72f, 0.22f, 1.f)
        });
        world.entity().set(flecs::Parent{unitFrame})
            .set<Transform2D>({.position = {28.f, 30.f}, .positionZ = 4u, .scale = {32.f, 32.f}})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "", .color = UI::srgb(0.96f, 0.82f, 0.34f, 1.f),
                         .iconKind = UI::IconKind::Star, .iconSize = {32.f, 32.f}});

        world.entity().set(flecs::Parent{unitFrame})
            .set<Transform2D>({.position = {86.f, 12.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UILabel{.text = "Aelindra  •  Lv. 60 Sentinel", .fontSize = 14.f});

        st->hpBar = world.entity().set(flecs::Parent{unitFrame})
            .set<Transform2D>({.position = {86.f, 36.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UIProgressBar{
                .value = st->hp, .size = {216.f, 20.f}, .trailSmoothTime = 0.55f,
                .fillColor = UI::srgb(0.14f, 0.68f, 0.30f, 1.f),
                .fillEndColor = UI::srgb(0.26f, 0.86f, 0.44f, 1.f),
                .trailColor = UI::srgb(0.92f, 0.28f, 0.22f, 0.9f),
                .segments = 10u, .label = "86% HP"
            });

        st->mpBar = world.entity().set(flecs::Parent{unitFrame})
            .set<Transform2D>({.position = {86.f, 62.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UIProgressBar{
                .value = st->mp, .size = {216.f, 16.f},
                .fillColor = UI::srgb(0.14f, 0.44f, 0.88f, 1.f),
                .fillEndColor = UI::srgb(0.32f, 0.72f, 0.98f, 1.f),
                .shimmerSpeed = 0.85f, .label = "72% MP"
            });

        // =========================================================================================
        // 2. TOP-RIGHT COMPACT TOOLBAR (Window toggles + 4-Theme Switcher)
        // =========================================================================================
        auto topBar = world.entity("TopToolbar")
            .set<Transform2D>({.positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-16.f, 14.f}})
            .set(UIPanel{.size = {468.f, 44.f}, .glass = true});

        world.entity().set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {8.f, 6.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set(UIStack{
                .direction = UIStackDirection::Horizontal,
                .size = {452.f, 32.f},
                .padding = {0.f, 0.f, 0.f, 0.f},
                .spacing = {6.f, 0.f},
                .itemCount = 7u,
                .createItem = [st = st](flecs::entity slot, uint32_t idx) {
                    static const char* labels[7] = {"Char", "Bag", "Chat", "Arcane", "Gold", "Iron", "Slate"};
                    const bool isWin = (idx < 3u);
                    slot.set(UIButton{
                        .text = labels[idx],
                        .fontSize = 12.f,
                        .variant = isWin ? UIButtonVariant::Primary : UIButtonVariant::Secondary,
                        .size = {isWin ? 58.f : 60.f, 32.f},
                        .onClicked = [st, idx](flecs::entity e) {
                            flecs::world bw = e.world();
                            if (idx == 0 && st->equipWindow.is_alive()) {
                                if (auto* w = st->equipWindow.try_get_mut<UIWindow>()) { w->visible = !w->visible; if (w->visible) Lu::Module::UIWindowDetail::focusWindow(bw, st->equipWindow); }
                            } else if (idx == 1 && st->invWindow.is_alive()) {
                                if (auto* w = st->invWindow.try_get_mut<UIWindow>()) { w->visible = !w->visible; if (w->visible) Lu::Module::UIWindowDetail::focusWindow(bw, st->invWindow); }
                            } else if (idx == 2 && st->chatWindow.is_alive()) {
                                if (auto* w = st->chatWindow.try_get_mut<UIWindow>()) { w->visible = !w->visible; if (w->visible) Lu::Module::UIWindowDetail::focusWindow(bw, st->chatWindow); }
                            } else if (idx >= 3u) {
                                st->themeIdx = static_cast<int>(idx - 3u);
                                const UITheme themes[4] = {
                                    UI::Themes::ArcaneObsidian(), UI::Themes::ImperialGold(),
                                    UI::Themes::GrimIron(), UI::Themes::TacticalSlate()
                                };
                                UI::setTheme(bw, themes[st->themeIdx]);
                            }
                        }
                    });
                }
            });

        // =========================================================================================
        // 3. BOTTOM-CENTER 12-SLOT ACTION BAR (UIButton + UIDraggable(Ghost) + UIDropZone + RadialCooldown + Tooltip)
        // =========================================================================================
        auto actionBarPanel = world.entity("ActionBarPanel")
            .set<Transform2D>({.positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set(UIAnchor{.preset = UIAnchorPreset::BottomCenter, .offset = {0.f, -14.f}})
            .set(UIPanel{.size = {632.f, 64.f}, .glass = true});

        for (uint32_t i = 0; i < 12u; ++i) {
            const float x = 10.f + static_cast<float>(i) * 51.f;
            auto slotEnt = world.entity().set(flecs::Parent{actionBarPanel})
                .set<Transform2D>({.position = {x, 8.f}, .positionZ = 3u})
                .add<Transform2DGpu>();
            st->actions[i].entity = slotEnt;

            slotEnt.set(UIButton{
                .text = "",
                .customStyle = true,
                .style = makeItemStyle(world, st->actions[i].rarity, false),
                .iconKind = st->actions[i].icon,
                .iconSize = {22.f, 22.f},
                .hotkeyText = st->actions[i].hotkey,
                .size = {46.f, 46.f},
                .onClicked = [st = st, i](flecs::entity) {
                    auto& act = st->actions[i];
                    if (act.remaining > 0.f) return;
                    act.remaining = act.maxCd;
                    st->mp = std::clamp(st->mp - act.mpCost, 0.f, 1.f);
                    st->hp = std::clamp(st->hp + act.hpDelta, 0.05f, 1.f);
                    st->logCombat("[Cast]", UI::srgb(0.36f, 0.80f, 1.f, 1.f),
                                  "Cast " + act.name + " (" + std::to_string(static_cast<int>(act.maxCd)) + "s CD).");
                }
            });
            slotEnt.set(UIRadialGauge{
                .mode = UIRadialMode::CooldownSweep,
                .value = 0.f,
                .size = {46.f, 46.f}
            });
            slotEnt.set(UIDraggable{
                .size = {46.f, 46.f},
                .mode = UIDragMode::Ghost,
                .group = 1u << 9,
                .dragThreshold = 5.f,
                .dragLayer = UI::Layer::DragLayer
            });
            slotEnt.set(UIDropZone{
                .size = {46.f, 46.f},
                .acceptMask = (1u << 9) | slotMask(EquipSlot::Consumable),
                .onDrop = [st = st, i](flecs::entity, flecs::entity draggable) {
                    if (const auto* ref = draggable.try_get<DragItemRef>(); ref && !ref->fromEquip && ref->bagIndex >= 0) {
                        if (st->bag[ref->bagIndex].has_value()) {
                            st->actions[i].name = st->bag[ref->bagIndex]->name;
                            st->logGeneral("[ActionBar]", UI::srgb(0.42f, 0.88f, 0.62f, 1.f),
                                           "Bound " + st->actions[i].name + " to slot [" + st->actions[i].hotkey + "].");
                        }
                    }
                }
            });
            slotEnt.set(UITooltip{
                .title = st->actions[i].name,
                .subtitle = "Hotkey [" + st->actions[i].hotkey + "]  •  " + std::to_string(static_cast<int>(st->actions[i].maxCd)) + "s Cooldown",
                .body = "Click or press hotkey to cast.\nDrag a consumable from Backpack onto this slot to bind.",
                .delay = 0.16f
            });
        }

        // =========================================================================================
        // 4. MOVABLE PAPERDOLL EQUIPMENT WINDOW (Center-Left)
        // =========================================================================================
        st->equipWindow = world.entity("PaperdollWindow")
            .set<Transform2D>({.position = {356.f, 124.f}, .positionZ = UI::Layer::Window})
            .add<Transform2DGpu>()
            .set(UIWindow{
                .title = "CHARACTER",
                .subtitle = "iLvl 482",
                .titleIconKind = UI::IconKind::Star,
                .size = {344.f, 314.f},
                .minSize = {320.f, 290.f},
                .maxSize = {480.f, 420.f},
                .footerHeight = 32.f,
                .contentPadding = {10.f, 10.f},
                .glass = false,
                .createContent = [st = st, rebuildEquipContent](flecs::entity contentSlot, glm::vec2) {
                    st->equipContentRoot = contentSlot;
                    rebuildEquipContent();
                },
                .createFooter = [](flecs::entity footerSlot, glm::vec2 sz) {
                    footerSlot.world().entity().set(flecs::Parent{footerSlot})
                        .set<Transform2D>({.position = {2.f, 4.f}, .positionZ = 1u})
                        .add<Transform2DGpu>()
                        .set(UILabel{.text = "Drag gear from Inventory or Right-Click to unequip", .fontSize = 11.5f, .maxWidth = sz.x});
                },
                .onResize = [st = st](flecs::entity, glm::vec2) {
                    st->equipDirty = true;
                }
            });

        // =========================================================================================
        // 5. MOVABLE & RESIZABLE MULTI-TAB INVENTORY WINDOW (Right)
        //    Chromeless UITabContainer(Attached) hosting:
        //      Tab 1: Backpack (UIScrollMatrix FixedSlots + Search Filter)
        //      Tab 2: Stash    (UIScrollMatrix FixedSlots Multi-Cell Span)
        //      Tab 3: Quests   (UIScrollList)
        // =========================================================================================
        st->invWindow = world.entity("InventoryWindow")
            .set<Transform2D>({.position = {882.f, 76.f}, .positionZ = UI::Layer::ActiveWindow})
            .add<Transform2DGpu>()
            .set(UIWindow{
                .title = "INVENTORY",
                .subtitle = "12 / 30",
                .titleIconKind = UI::IconKind::Gear,
                .size = {382.f, 520.f},
                .minSize = {340.f, 340.f},
                .maxSize = {640.f, 660.f},
                .footerHeight = 38.f,
                .contentPadding = {10.f, 8.f},
                .glass = false,
                .createContent = [st = st, rebuildBagMatrix, rebuildStashMatrix](flecs::entity contentSlot, glm::vec2 cSz) {
                    flecs::world cw = contentSlot.world();
                    cw.entity("InventoryTabs").set(flecs::Parent{contentSlot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                        .add<Transform2DGpu>()
                        .set<UIFillParent>({})
                        .set(UITabContainer{
                            .size = cSz,
                            .tabPlacement = UITabPlacement::Top,
                            .tabStyle = UITabStyle::Attached,
                            .tabSize = {112.f, 32.f},
                            .tabSpacing = 3.f,
                            .useThemePanel = false,
                            .insetContentWell = true,
                            .contentPadding = {4.f, 4.f},
                            .tabs = {
                                // Tab 1: Backpack (Search + UIScrollMatrix FixedSlots)
                                {
                                    .title = "Backpack",
                                    .iconKind = UI::IconKind::Gear,
                                    .createContent = [st, rebuildBagMatrix](flecs::entity page, glm::vec2 pSz) {
                                        flecs::world pw = page.world();
                                        pw.entity("BagSearch").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {6.f, 6.f}, .positionZ = 3u})
                                            .add<Transform2DGpu>()
                                            .set(UITextInput{
                                                .placeholder = "Filter items (e.g. sword, chest, ring)...",
                                                .showSearchIcon = true,
                                                .showClearButton = true,
                                                .fontSize = 12.5f,
                                                .size = {std::max(120.f, pSz.x - 12.f), 32.f},
                                                .onChanged = [st](flecs::entity, const std::string& txt) {
                                                    st->searchFilter = txt;
                                                    st->bagDirty = true;
                                                }
                                            });

                                        st->bagMatrix = pw.entity("BackpackMatrix").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {0.f, 44.f}, .positionZ = 2u})
                                            .add<Transform2DGpu>()
                                            .set<UIFillParent>({.inset = {0.f, 22.f}});
                                        st->bagMatrix.set(UIScrollMatrix{.size = {pSz.x, std::max(80.f, pSz.y - 44.f)}});
                                        rebuildBagMatrix();
                                    }
                                },
                                // Tab 2: Stash (Multi-Cell Span UIScrollMatrix)
                                {
                                    .title = "Stash Grid",
                                    .iconKind = UI::IconKind::Lock,
                                    .createContent = [st, rebuildStashMatrix](flecs::entity page, glm::vec2 pSz) {
                                        flecs::world pw = page.world();
                                        st->stashMatrix = pw.entity("StashMatrix").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                                            .add<Transform2DGpu>()
                                            .set<UIFillParent>({});
                                        st->stashMatrix.set(UIScrollMatrix{.size = pSz});
                                        rebuildStashMatrix();
                                    }
                                },
                                // Tab 3: Quests (UIScrollList)
                                {
                                    .title = "Quests",
                                    .iconKind = UI::IconKind::Star,
                                    .badgeCount = 5u,
                                    .createContent = [](flecs::entity page, glm::vec2 pSz) {
                                        flecs::world pw = page.world();
                                        static const std::array<std::pair<const char*, const char*>, 6> quests{{
                                            {"[60] Citadel of the Astral Spire", "Defeat Archon Malakor (0/1)"},
                                            {"[60] Echoes of the Sunwell",       "Collect Astral Shards (7/10)"},
                                            {"[59] Forging Dawnbreaker",         "Speak with Master Halvor (1/1)"},
                                            {"[58] Shadowsilk Contraband",       "Intercept Void Couriers (3/5)"},
                                            {"[58] Beneath Ironhold",            "Explore the Sunken Vault (0/1)"},
                                            {"[57] Alchemist's Request",         "Deliver Vitality Elixirs (5/5)"}
                                        }};
                                        pw.entity("QuestScrollList").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                                            .add<Transform2DGpu>()
                                            .set<UIFillParent>({})
                                            .set(UIScrollList{
                                                .size = pSz,
                                                .itemCount = static_cast<uint32_t>(quests.size()),
                                                .itemHeight = 56.f,
                                                .spacing = 6.f,
                                                .padding = 8.f,
                                                .scrollbarWidth = 6.f,
                                                .createItem = [](flecs::entity slot, uint32_t i, glm::vec2 sz) {
                                                    slot.set(UIButton{
                                                        .text = std::string(quests[i].first) + "\n" + quests[i].second,
                                                        .fontSize = 12.f,
                                                        .align = Lu::TextAlign::Left,
                                                        .variant = UIButtonVariant::Secondary,
                                                        .iconKind = UI::IconKind::Star,
                                                        .iconSize = {14.f, 14.f},
                                                        .size = sz
                                                    });
                                                }
                                            });
                                    }
                                }
                            }
                        });
                },
                .createFooter = [st = st](flecs::entity footerSlot, glm::vec2 fSz) {
                    flecs::world fw = footerSlot.world();
                    char goldBuf[64];
                    std::snprintf(goldBuf, sizeof(goldBuf), "%ug  %us  %uc", st->gold, st->silver, st->copper);
                    fw.entity().set(flecs::Parent{footerSlot})
                        .set<Transform2D>({.position = {4.f, 6.f}, .positionZ = 1u})
                        .add<Transform2DGpu>()
                        .set(UILabel{.text = goldBuf, .fontSize = 13.f, .color = UI::srgb(0.96f, 0.78f, 0.28f, 1.f)});

                    fw.entity().set(flecs::Parent{footerSlot})
                        .set<Transform2D>({.position = {std::max(100.f, fSz.x - 86.f), 2.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set(UIButton{
                            .text = "Sort Bag",
                            .fontSize = 12.f,
                            .variant = UIButtonVariant::Secondary,
                            .size = {84.f, 26.f},
                            .onClicked = [st](flecs::entity) {
                                std::vector<ItemData> packed;
                                for (auto& s : st->bag) {
                                    if (s.has_value()) packed.push_back(*s);
                                    s.reset();
                                }
                                std::sort(packed.begin(), packed.end(), [](const ItemData& a, const ItemData& b) {
                                    if (a.rarity != b.rarity) return a.rarity > b.rarity;
                                    return a.itemLevel > b.itemLevel;
                                });
                                for (size_t i = 0; i < packed.size() && i < MMORPGState::BagCount; ++i) {
                                    st->bag[i] = packed[i];
                                }
                                st->bagDirty = true;
                                st->logGeneral("[Bag]", UI::srgb(0.45f, 0.85f, 0.96f, 1.f), "Sorted backpack by rarity & item level.");
                            }
                        });
                }
            });

        // =========================================================================================
        // 6. TRANSLUCENT FROSTED-GLASS TABBED CHAT & NOTES WINDOW (Bottom-Left)
        //    UITabContainer(Underline) + UIMultiLineTextField (ReadOnly Log + Editable Notes)
        // =========================================================================================
        st->chatWindow = world.entity("ChatWindow")
            .set<Transform2D>({.position = {16.f, 384.f}, .positionZ = UI::Layer::Window + UI::Layer::WindowStride})
            .add<Transform2DGpu>()
            .set(UIWindow{
                .title = "COMMUNICATIONS",
                .titleIconKind = UI::IconKind::Star,
                .size = {400.f, 254.f},
                .minSize = {300.f, 200.f},
                .maxSize = {620.f, 440.f},
                .titleBarHeight = 34.f,
                .footerHeight = 40.f,
                .contentPadding = {8.f, 6.f},
                .glass = true,
                .createContent = [st = st](flecs::entity contentSlot, glm::vec2 cSz) {
                    flecs::world cw = contentSlot.world();
                    st->chatTabs = cw.entity("ChatTabs").set(flecs::Parent{contentSlot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                        .add<Transform2DGpu>()
                        .set<UIFillParent>({})
                        .set(UITabContainer{
                            .size = cSz,
                            .tabPlacement = UITabPlacement::Top,
                            .tabStyle = UITabStyle::Underline,
                            .tabSize = {96.f, 28.f},
                            .tabSpacing = 4.f,
                            .useThemePanel = false,
                            .insetContentWell = true,
                            .contentPadding = {2.f, 2.f},
                            .glass = true,
                            .tabs = {
                                {
                                    .title = "General",
                                    .createContent = [st](flecs::entity page, glm::vec2 pSz) {
                                        st->generalLog = page.world().entity("GeneralLog").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                                            .add<Transform2DGpu>()
                                            .set<UIFillParent>({})
                                            .set(UIMultiLineTextField{
                                                .size = pSz, .readOnly = true, .fontSize = 12.5f,
                                                .entries = {
                                                    {"[05:40]", "[System]", UI::srgb(0.96f, 0.78f, 0.28f, 1.f), "Welcome to LuEngine Phase 6 AAA UI Showcase."},
                                                    {"[05:41]", "[Guild]",  UI::srgb(0.32f, 0.90f, 0.48f, 1.f), "Kaelen: Raid starts in 15 min — check your gear!"},
                                                    {"[05:41]", "[Tip]",    UI::srgb(0.36f, 0.80f, 1.f, 1.f),   "Drag items out of Backpack onto Character slots (unclipped!)."},
                                                    {"[05:42]", "[Tip]",    UI::srgb(0.36f, 0.80f, 1.f, 1.f),   "Hold Shift over bag gear for side-by-side comparison tooltips."}
                                                }
                                            });
                                    }
                                },
                                {
                                    .title = "Combat",
                                    .colorAccent = UI::srgb(0.96f, 0.40f, 0.34f, 1.f),
                                    .createContent = [st](flecs::entity page, glm::vec2 pSz) {
                                        st->combatLog = page.world().entity("CombatLog").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                                            .add<Transform2DGpu>()
                                            .set<UIFillParent>({})
                                            .set(UIMultiLineTextField{
                                                .size = pSz, .readOnly = true, .fontSize = 12.5f,
                                                .entries = {
                                                    {"[05:40]", "[Combat]", UI::srgb(0.96f, 0.42f, 0.36f, 1.f), "Combat log initialized. Press 1-6 or click action bar slots."}
                                                }
                                            });
                                    }
                                },
                                {
                                    .title = "Notes",
                                    .colorAccent = UI::srgb(0.46f, 0.88f, 0.60f, 1.f),
                                    .createContent = [st](flecs::entity page, glm::vec2 pSz) {
                                        st->notesField = page.world().entity("NotesField").set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                                            .add<Transform2DGpu>()
                                            .set<UIFillParent>({})
                                            .set(UIMultiLineTextField{
                                                .size = pSz, .readOnly = false, .fontSize = 12.5f,
                                                .text = "Raid Notes:\n- Equip Voidfang Blade before boss pull\n- Save Aegis Barrier for phase 2\n(Click here to edit multi-line notes!)",
                                                .placeholder = "Type multi-line notes..."
                                            });
                                    }
                                }
                            }
                        });
                },
                .createFooter = [st = st](flecs::entity footerSlot, glm::vec2 fSz) {
                    footerSlot.world().entity("ChatInput").set(flecs::Parent{footerSlot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set(UITextInput{
                            .placeholder = "Type a message and press Enter...",
                            .fontSize = 12.5f,
                            .size = {fSz.x, 30.f},
                            .onSubmit = [st](flecs::entity inp, const std::string& msg) {
                                if (msg.empty()) return;
                                uint32_t tab = 0u;
                                if (st->chatTabs.is_alive()) {
                                    if (const auto* tc = st->chatTabs.try_get<UITabContainer>()) tab = tc->activeTab;
                                }
                                if (tab == 1u) {
                                    st->logCombat("[Say]", UI::srgb(0.96f, 0.88f, 0.56f, 1.f), "Aelindra: " + msg);
                                } else {
                                    st->logGeneral("[Say]", UI::srgb(0.96f, 0.88f, 0.56f, 1.f), "Aelindra: " + msg);
                                }
                                if (auto* ti = inp.try_get_mut<UITextInput>()) {
                                    ti->text.clear();
                                    ti->cursor = 0u;
                                }
                            }
                        });
                }
            });

        // =========================================================================================
        // 7. PER-FRAME SYSTEM: Cooldowns, Hotkeys, Deferred Dirty Rebuilds, Unit Frame Sync
        // =========================================================================================
        world.system<const InputState>("MMORPG Demo Tick")
            .each([st = st, rebuildBagMatrix, rebuildEquipContent, rebuildStashMatrix](flecs::iter& it, size_t, const InputState& input) {
                const float dt = it.delta_time();
                flecs::world w = it.world();
                const auto* uiCtx = w.try_get<UIInputContext>();
                const bool typing = uiCtx && uiCtx->keyboardCapturedByUI;

                if (!typing) {
                    // Action bar hotkeys 1-6
                    for (uint32_t i = 0; i < 6u; ++i) {
                        if (input.wasKeyPressedThisFrame(st->actions[i].key) && st->actions[i].remaining <= 0.f) {
                            st->actions[i].remaining = st->actions[i].maxCd;
                            st->mp = std::clamp(st->mp - st->actions[i].mpCost, 0.f, 1.f);
                            st->hp = std::clamp(st->hp + st->actions[i].hpDelta, 0.05f, 1.f);
                            st->logCombat("[Cast]", UI::srgb(0.36f, 0.80f, 1.f, 1.f),
                                          "Cast " + st->actions[i].name + " (" + std::to_string(static_cast<int>(st->actions[i].maxCd)) + "s CD).");
                        }
                    }
                    // Window hotkeys C / B / T
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyC) && st->equipWindow.is_alive()) {
                        if (auto* win = st->equipWindow.try_get_mut<UIWindow>()) { win->visible = !win->visible; if (win->visible) Lu::Module::UIWindowDetail::focusWindow(w, st->equipWindow); }
                    }
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyB) && st->invWindow.is_alive()) {
                        if (auto* win = st->invWindow.try_get_mut<UIWindow>()) { win->visible = !win->visible; if (win->visible) Lu::Module::UIWindowDetail::focusWindow(w, st->invWindow); }
                    }
                }

                // Passive MP regen & action cooldown ticks
                st->mp = std::min(1.f, st->mp + dt * 0.025f);
                for (auto& act : st->actions) {
                    if (act.remaining > 0.f) {
                        act.remaining = std::max(0.f, act.remaining - dt);
                    }
                    if (act.entity.is_alive()) {
                        if (auto* rg = act.entity.try_get_mut<UIRadialGauge>()) {
                            rg->value = (act.maxCd > 0.f) ? (act.remaining / act.maxCd) : 0.f;
                        }
                    }
                }

                // Update HP/MP bars
                if (st->hpBar.is_alive()) {
                    if (auto* b = st->hpBar.try_get_mut<UIProgressBar>()) {
                        b->value = st->hp;
                        b->label = std::to_string(static_cast<int>(std::round(st->hp * 100.f))) + "% HP";
                    }
                }
                if (st->mpBar.is_alive()) {
                    if (auto* b = st->mpBar.try_get_mut<UIProgressBar>()) {
                        b->value = st->mp;
                        b->label = std::to_string(static_cast<int>(std::round(st->mp * 100.f))) + "% MP";
                    }
                }

                // Apply deferred inventory / paperdoll / stash rebuilds safely outside drop callbacks
                if (st->bagDirty)   { st->bagDirty = false;   rebuildBagMatrix(); }
                if (st->equipDirty) { st->equipDirty = false; rebuildEquipContent(); }
                if (st->stashDirty) { st->stashDirty = false; rebuildStashMatrix(); }
            });
    }
};

} // namespace Demo27

int main() {
    Lu::App("LuEngine UI Phase 6 - AAA MMORPG HUD, Tabbed Windows & Unclipped Drag-Drop", false, 1280, 720)
        .useDefaultUI(Demo27::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo27::MMORPGShowcase>()
        .run();
    return 0;
}
