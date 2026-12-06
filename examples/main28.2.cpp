#include "App.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UIWindow.hpp"
#include "UIWindowModule.hpp"
#include "UIDrawer.hpp"
#include "UISplitPane.hpp"
#include "UITabContainer.hpp"
#include "UICollapsible.hpp"
#include "UITable.hpp"
#include "UITreeView.hpp"
#include "UITechTree.hpp"
#include "UIScrollList.hpp"
#include "UIStack.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIToggle.hpp"
#include "UITextInput.hpp"
#include "UIGauge.hpp"
#include "UIDragDrop.hpp"
#include "UITooltip.hpp"
#include "UIToastStack.hpp"
#include "UIToastStackModule.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/InputState.hpp"
#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <numeric>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace Demo28_2 {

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

static std::string toLowerCopy(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (const unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

struct LedgerRow {
    uint32_t id{0u};
    std::string name{};
    std::string category{};
    int32_t yieldVal{0};
    int32_t upkeep{0};
    std::string status{};
};

struct LeaderInfo {
    std::string name{};
    std::string empire{};
    std::string stance{};
    int32_t relation{0};
    glm::vec4 color{1.f};
    bool openBorders{false};
    bool alliance{false};
    bool tradePact{true};
};

struct ProdItem {
    std::string name{};
    std::string category{};
    float cost{120.f};
    float progress{0.f};
};

struct PediaEntry {
    uint32_t id{0u};
    std::string title{};
    std::string category{};
    std::string summary{};
    std::string stats{};
    std::string keywordTitle{};
    std::string keywordBody{};
};

struct PolicyCard {
    std::string name{};
    std::string effect{};
    uint32_t groupMask{1u}; // 1=Mil, 2=Eco, 4=Dip
    std::string typeTag{};
    glm::vec4 color{1.f};
};

struct PolicyCardPayload {
    bool fromSlot{false};
    uint32_t index{0u};
    PolicyCard card{};
};

struct StrategyState {
    uint32_t turn{142u};
    float sciencePerTurn{84.f};
    float culturePerTurn{62.f};
    float goldPerTurn{248.f};
    float treasury{1840.f};
    float faithPerTurn{46.f};
    float influencePerTurn{18.f};
    int32_t ironStock{14};
    float eraProgress{0.68f};

    // 10,000-row virtualized ledger
    std::vector<LedgerRow> allLedger{};
    std::vector<uint32_t> filteredIndices{};
    std::string ledgerFilter{};
    int32_t ledgerSortCol{2};
    bool ledgerSortAsc{false};

    // Leaders & diplomacy
    std::vector<LeaderInfo> leaders{};
    size_t selectedLeader{0u};

    // City production queue
    std::vector<ProdItem> prodQueue{};

    // Civilopedia
    std::unordered_map<uint32_t, PediaEntry> pedia{};

    // Policies
    std::vector<PolicyCard> policyDeck{};
    std::array<std::optional<PolicyCard>, 4> slottedCards{};
    std::array<uint32_t, 4> policySlotMasks{1u, 2u, 4u, 7u};
    std::array<std::string, 4> policySlotEmptyTexts{"[Drop Military Card]", "[Drop Economic Card]", "[Drop Diplomatic Card]", "[Drop Any Policy]"};
    std::array<flecs::entity, 4> policySlotZones{};
    std::array<flecs::entity, 4> policySlotCardEntities{};
    std::array<flecs::entity, 4> policySlotEmptyHints{};
    flecs::entity policyDeckList{};

    // Live UI entity handles
    flecs::entity turnLabel{};
    flecs::entity goldLabel{};
    flecs::entity scienceLabel{};
    flecs::entity statusLabel{};
    flecs::entity nextTurnWheel{};
    flecs::entity toastStack{};

    flecs::entity techWindow{};
    flecs::entity techTree{};
    flecs::entity commandWindow{};
    flecs::entity ledgerTable{};
    flecs::entity prodDrawer{};
    flecs::entity prodQueueList{};
    flecs::entity diploDrawer{};
    flecs::entity diploTree{};
    flecs::entity diploDetailTitle{};
    flecs::entity diploDetailBody{};
    flecs::entity lensDrawer{};

    flecs::entity pediaTitle{};
    flecs::entity pediaCat{};
    flecs::entity pediaSummary{};
    flecs::entity pediaStats{};
    flecs::entity pediaKeywordBtn{};

    void setStatus(const std::string& msg) {
        if (!statusLabel.is_alive()) return;
        if (auto* l = statusLabel.try_get_mut<Lu::Component::UILabel>()) l->text = msg;
    }

    void rebuildLedgerFilterAndSort() {
        const std::string q = toLowerCopy(ledgerFilter);
        filteredIndices.clear();
        filteredIndices.reserve(allLedger.size());
        for (uint32_t i = 0u; i < static_cast<uint32_t>(allLedger.size()); ++i) {
            const auto& r = allLedger[i];
            if (!q.empty()) {
                if (toLowerCopy(r.name).find(q) == std::string::npos &&
                    toLowerCopy(r.category).find(q) == std::string::npos &&
                    toLowerCopy(r.status).find(q) == std::string::npos) {
                    continue;
                }
            }
            filteredIndices.push_back(i);
        }

        const int32_t col = ledgerSortCol;
        const bool asc = ledgerSortAsc;
        std::sort(filteredIndices.begin(), filteredIndices.end(), [&](const uint32_t a, const uint32_t b) {
            const auto& ra = allLedger[a];
            const auto& rb = allLedger[b];
            bool less = false;
            switch (col) {
                case 0: less = ra.name < rb.name; break;
                case 1: less = ra.category < rb.category; break;
                case 2: less = ra.yieldVal < rb.yieldVal; break;
                case 3: less = ra.upkeep < rb.upkeep; break;
                case 4: less = ra.status < rb.status; break;
                default: less = ra.id < rb.id; break;
            }
            return asc ? less : !less;
        });

        if (ledgerTable.is_alive()) {
            if (auto* tbl = ledgerTable.try_get_mut<Lu::Component::UITable>()) {
                tbl->rowCount = static_cast<uint32_t>(filteredIndices.size());
                tbl->footerText = "Showing " + std::to_string(filteredIndices.size()) +
                                  " of " + std::to_string(allLedger.size()) +
                                  " Empire Ledger records (O(visible) virtualized rows)";
                tbl->dataVersion++;
            }
        }
    }

    void refreshDiplomacyView() {
        if (selectedLeader >= leaders.size()) return;
        const auto& L = leaders[selectedLeader];
        if (diploDrawer.is_alive()) {
            if (auto* d = diploDrawer.try_get_mut<Lu::Component::UIDrawer>()) {
                d->title = L.name + "  (" + L.empire + ")";
                d->subtitle = "Stance: " + L.stance + "  |  Relation: " + (L.relation >= 0 ? "+" : "") + std::to_string(L.relation);
            }
        }
        if (diploDetailTitle.is_alive()) {
            if (auto* l = diploDetailTitle.try_get_mut<Lu::Component::UILabel>()) {
                l->text = L.empire + " Diplomatic Desk";
            }
        }
        if (diploDetailBody.is_alive()) {
            if (auto* l = diploDetailBody.try_get_mut<Lu::Component::UILabel>()) {
                l->text = "Leader: " + L.name +
                          "\nStance: " + L.stance + " (" + (L.relation >= 0 ? "+" : "") + std::to_string(L.relation) + ")" +
                          "\nOpen Borders: " + (L.openBorders ? "Active" : "None") +
                          "\nResearch Alliance: " + (L.alliance ? "Active (+8 Sci)" : "None") +
                          "\nTrade Pact: " + (L.tradePact ? "Active (+14 Gold)" : "None");
            }
        }
        if (diploTree.is_alive()) {
            if (auto* tv = diploTree.try_get_mut<Lu::Component::UITreeView>()) {
                tv->nodes = {
                    {.id = 1, .parentId = 0, .label = "Active Treaties", .badge = "3", .iconKind = Lu::UI::IconKind::Star, .expanded = true},
                    {.id = 11, .parentId = 1, .label = "Open Borders", .badge = L.openBorders ? "ON" : "OFF", .iconKind = Lu::UI::IconKind::Check},
                    {.id = 12, .parentId = 1, .label = "Research Alliance", .badge = L.alliance ? "ON" : "OFF", .iconKind = Lu::UI::IconKind::Check},
                    {.id = 13, .parentId = 1, .label = "Trade Pact", .badge = L.tradePact ? "ON" : "OFF", .iconKind = Lu::UI::IconKind::Check},
                    {.id = 2, .parentId = 0, .label = "Relationship Modifiers", .badge = "3", .iconKind = Lu::UI::IconKind::Gear, .expanded = true},
                    {.id = 21, .parentId = 2, .label = "Delegation Sent", .badge = "+6"},
                    {.id = 22, .parentId = 2, .label = "Shared Trade Routes", .badge = "+12"},
                    {.id = 23, .parentId = 2, .label = "Border Tension", .badge = "-4"},
                    {.id = 3, .parentId = 0, .label = "Trade Ledger", .badge = "2", .iconKind = Lu::UI::IconKind::Plus, .expanded = false},
                    {.id = 31, .parentId = 3, .label = "Export: Silk (14t)", .badge = "+8g"},
                    {.id = 32, .parentId = 3, .label = "Import: Spices (22t)", .badge = "+4 Amen"}
                };
                tv->dataVersion++;
            }
        }
    }

    void refreshProdQueueList() {
        if (!prodQueueList.is_alive()) return;
        if (auto* sl = prodQueueList.try_get_mut<Lu::Component::UIScrollList>()) {
            sl->itemCount = static_cast<uint32_t>(prodQueue.size());
            sl->dataVersion++;
        }
    }

    static flecs::entity spawnPolicyCard(flecs::world w, flecs::entity parent,
                                         const glm::vec2 pos, const glm::vec2 sz, const uint32_t z,
                                         const PolicyCard& card, const bool fromSlot, const uint32_t idx) {
        using namespace Lu::Component;
        auto cardEnt = w.entity().set(flecs::Parent{parent})
            .set<Transform2D>({.position = pos, .positionZ = z})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = card.name + "\n" + card.effect,
                .fontSize = 12.f,
                .borderColor = card.color,
                .maxWidth = sz.x - 16.f,
                .useStyle = true,
                .variant = UIButtonVariant::Secondary,
                .badgeText = card.typeTag,
                .badgeColor = card.color,
                .size = sz
            })
            .set(UIDraggable{
                .size = sz,
                .mode = UIDragMode::Ghost,
                .group = card.groupMask,
                .ghostAlpha = 1.0f,
                .ghostScale = {1.04f, 1.04f}
            })
            .set(PolicyCardPayload{
                .fromSlot = fromSlot,
                .index = idx,
                .card = card
            });
        cardEnt.set<UITooltip>({
            .title = card.name + " [" + card.typeTag + "]",
            .subtitle = fromSlot ? "Active Policy Card" : "Available Policy Card",
            .body = card.effect + (fromSlot
                ? "\n\nDrag onto another compatible slot to swap, or drop onto the deck below to unequip."
                : "\n\nDrag onto a matching slot or Wildcard slot. Dropping on an occupied slot swaps the previous card back to the deck."),
            .accentColor = card.color,
            .maxWidth = 250.f,
            .delay = 0.16f
        });
        return cardEnt;
    }

    void refreshPolicySlot(const size_t slotIdx) {
        if (slotIdx >= 4u) return;
        if (policySlotCardEntities[slotIdx].id() != 0 && policySlotCardEntities[slotIdx].is_alive()) {
            policySlotCardEntities[slotIdx].destruct();
        }
        policySlotCardEntities[slotIdx] = flecs::entity{};

        const bool hasCard = slottedCards[slotIdx].has_value();
        if (policySlotEmptyHints[slotIdx].is_alive()) {
            if (auto* l = policySlotEmptyHints[slotIdx].try_get_mut<Lu::Component::UILabel>()) {
                l->text = hasCard ? "" : policySlotEmptyTexts[slotIdx];
            }
        }
        if (hasCard && policySlotZones[slotIdx].is_alive()) {
            policySlotCardEntities[slotIdx] = spawnPolicyCard(
                policySlotZones[slotIdx].world(),
                policySlotZones[slotIdx],
                {10.f, 30.f},
                {180.f, 102.f},
                5u,
                *slottedCards[slotIdx],
                true,
                static_cast<uint32_t>(slotIdx)
            );
        }
    }

    void refreshPolicyDeck() {
        if (!policyDeckList.is_alive()) return;
        if (auto* sl = policyDeckList.try_get_mut<Lu::Component::UIScrollList>()) {
            sl->itemCount = static_cast<uint32_t>(policyDeck.size());
            sl->dataVersion++;
        }
    }

    void refreshTopBar() {
        if (turnLabel.is_alive()) {
            if (auto* l = turnLabel.try_get_mut<Lu::Component::UILabel>()) {
                l->text = "TURN " + std::to_string(turn) + "  |  EXPLORATION " + std::to_string(static_cast<int>(eraProgress * 100.f)) + "%";
            }
        }
        if (goldLabel.is_alive()) {
            if (auto* b = goldLabel.try_get_mut<Lu::Component::UIButton>()) {
                b->text = "GOLD " + std::to_string(static_cast<int>(treasury)) + " (+" + std::to_string(static_cast<int>(goldPerTurn)) + ")";
                goldLabel.add<Lu::Component::UIButtonDirty>();
            }
        }
        if (scienceLabel.is_alive()) {
            if (auto* b = scienceLabel.try_get_mut<Lu::Component::UIButton>()) {
                b->text = "SCI +" + std::to_string(static_cast<int>(sciencePerTurn));
                scienceLabel.add<Lu::Component::UIButtonDirty>();
            }
        }
    }

    void selectPediaEntry(const uint32_t id) {
        const auto it = pedia.find(id);
        if (it == pedia.end()) return;
        const auto& e = it->second;
        if (pediaTitle.is_alive()) {
            if (auto* l = pediaTitle.try_get_mut<Lu::Component::UILabel>()) l->text = e.title;
        }
        if (pediaCat.is_alive()) {
            if (auto* l = pediaCat.try_get_mut<Lu::Component::UILabel>()) l->text = e.category;
        }
        if (pediaSummary.is_alive()) {
            if (auto* l = pediaSummary.try_get_mut<Lu::Component::UILabel>()) l->text = e.summary;
        }
        if (pediaStats.is_alive()) {
            if (auto* l = pediaStats.try_get_mut<Lu::Component::UILabel>()) l->text = e.stats;
        }
        if (pediaKeywordBtn.is_alive()) {
            if (auto* b = pediaKeywordBtn.try_get_mut<Lu::Component::UIButton>()) {
                b->text = "Inspect Keyword: " + e.keywordTitle;
                pediaKeywordBtn.add<Lu::Component::UIButtonDirty>();
            }
            pediaKeywordBtn.set<Lu::Component::UITooltip>({
                .title = e.keywordTitle,
                .subtitle = "Lockable Nested Keyword (Hold 0.65s or Middle-Click)",
                .body = e.keywordBody,
                .maxWidth = 280.f,
                .delay = 0.12f,
                .lockAfterSeconds = 0.65f
            });
        }
    }
};

// Helper to build a Civ VII / CK3 style 3-level nested lockable tooltip on a top-bar yield pill
static void attachNestedYieldTooltip(flecs::entity target,
                                     const std::string& title,
                                     const std::string& breakdown,
                                     const glm::vec4 accent,
                                     const std::string& kw1Title, const std::string& kw1Body,
                                     const std::string& kw2Title, const std::string& kw2Body,
                                     const std::string& deepKwTitle, const std::string& deepKwBody) {
    target.set<Lu::Component::UITooltip>({
        .accentColor = accent,
        .delay = 0.14f,
        .lockAfterSeconds = 0.70f,
        .padding = {12.f, 10.f},
        .customSize = {276.f, 152.f},
        .createContent = [=](flecs::entity root) {
            flecs::world w = root.world();
            w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{.text = title, .fontSize = 15.f, .color = accent});

            w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 22.f}, .positionZ = 1u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{.text = breakdown, .fontSize = 12.f, .maxWidth = 250.f});

            // Depth-2 keyword chip #1 (which itself locks and opens Depth-3!)
            auto kw1 = w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 82.f}, .positionZ = 2u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text = kw1Title,
                    .fontSize = 11.f,
                    .useStyle = true,
                    .variant = Lu::Component::UIButtonVariant::Secondary,
                    .size = {122.f, 24.f}
                });
            kw1.set<Lu::Component::UITooltip>({
                .accentColor = accent,
                .delay = 0.10f,
                .lockAfterSeconds = 0.65f,
                .padding = {12.f, 10.f},
                .customSize = {256.f, 120.f},
                .createContent = [=](flecs::entity root2) {
                    flecs::world w2 = root2.world();
                    w2.entity().set(flecs::Parent{root2})
                        .set<Lu::Component::Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                        .add<Lu::Component::Transform2DGpu>()
                        .set(Lu::Component::UILabel{.text = kw1Title, .fontSize = 14.f, .color = accent});
                    w2.entity().set(flecs::Parent{root2})
                        .set<Lu::Component::Transform2D>({.position = {0.f, 22.f}, .positionZ = 1u})
                        .add<Lu::Component::Transform2DGpu>()
                        .set(Lu::Component::UILabel{.text = kw1Body, .fontSize = 12.f, .maxWidth = 232.f});

                    auto kw3 = w2.entity().set(flecs::Parent{root2})
                        .set<Lu::Component::Transform2D>({.position = {0.f, 68.f}, .positionZ = 2u})
                        .add<Lu::Component::Transform2DGpu>()
                        .set(Lu::Component::UIButton{
                            .text = deepKwTitle,
                            .fontSize = 11.f,
                            .useStyle = true,
                            .variant = Lu::Component::UIButtonVariant::Primary,
                            .size = {160.f, 24.f}
                        });
                    kw3.set<Lu::Component::UITooltip>({
                        .title = deepKwTitle + " (Depth 3)",
                        .subtitle = "Nested Encyclopedia Concept",
                        .body = deepKwBody,
                        .accentColor = accent,
                        .maxWidth = 240.f,
                        .delay = 0.08f
                    });
                }
            });

            // Depth-2 keyword chip #2
            auto kw2 = w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {128.f, 82.f}, .positionZ = 2u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UIButton{
                    .text = kw2Title,
                    .fontSize = 11.f,
                    .useStyle = true,
                    .variant = Lu::Component::UIButtonVariant::Secondary,
                    .size = {122.f, 24.f}
                });
            kw2.set<Lu::Component::UITooltip>({
                .title = kw2Title + " (Depth 2)",
                .subtitle = "Empire Modifier",
                .body = kw2Body,
                .accentColor = accent,
                .maxWidth = 250.f,
                .delay = 0.10f
            });

            w.entity().set(flecs::Parent{root})
                .set<Lu::Component::Transform2D>({.position = {0.f, 114.f}, .positionZ = 1u})
                .add<Lu::Component::Transform2DGpu>()
                .set(Lu::Component::UILabel{
                    .text = "Hold 0.7s or Middle-Click to Lock & Inspect",
                    .fontSize = 10.f,
                    .color = Lu::UI::srgb(0.66f, 0.64f, 0.56f, 1.f)
                });
        }
    });
}

static Lu::Component::UITechTree buildTechTreeConfig(std::shared_ptr<StrategyState> st) {
    using Lu::UI::IconKind::Star;
    using Lu::UI::IconKind::Gear;
    using Lu::UI::IconKind::Plus;
    using Lu::UI::IconKind::Search;
    using Lu::UI::IconKind::Lock;

    Lu::Component::UITechTree cfg{};
    cfg.size = {1040.f, 470.f};
    cfg.yieldPerTurn = st->sciencePerTurn;
    cfg.yieldName = "Science";
    cfg.boostLabel = "EUREKA";

    cfg.eras = {
        {.name = "ANTIQUITY AGE",   .startColumn = 0u, .columnCount = 2u, .accentColor = Lu::UI::srgb(0.84f, 0.68f, 0.30f, 1.f)},
        {.name = "EXPLORATION AGE", .startColumn = 2u, .columnCount = 2u, .accentColor = Lu::UI::srgb(0.28f, 0.78f, 0.94f, 1.f)},
        {.name = "MODERN AGE",      .startColumn = 4u, .columnCount = 2u, .accentColor = Lu::UI::srgb(0.74f, 0.44f, 0.96f, 1.f)}
    };

    cfg.nodes = {
        // Antiquity Col 0
        {.id = 1, .name = "Writing", .subtitle = "Library, Campus", .boostText = "Eureka: Meet another Empire (+40%)", .description = "Unlocks the Campus district and Library for foundational Science yields.", .iconKind = Star, .column = 0, .row = 0, .cost = 120.f, .progress = 120.f, .completed = true},
        {.id = 2, .name = "Bronze Working", .subtitle = "Barracks, Spearman", .boostText = "Eureka: Train 3 Warriors (+40%)", .description = "Reveals Iron on the map and unlocks disciplined infantry formations.", .iconKind = Gear, .column = 0, .row = 1, .cost = 120.f, .progress = 120.f, .completed = true},
        {.id = 3, .name = "Sailing", .subtitle = "Galley, Fishing Boats", .boostText = "Eureka: Found a Coastal City (+40%)", .description = "Enables coastal navigation and maritime food harvesting.", .iconKind = Search, .column = 0, .row = 2, .cost = 110.f, .progress = 110.f, .completed = true},

        // Antiquity Col 1
        {.id = 4, .name = "Mathematics", .subtitle = "Academy, Petra", .boostText = "Eureka: Build 3 Specialty Districts (+40%)", .description = "Advances geometric engineering, boosting naval movement and Campus adjacency.", .iconKind = Star, .column = 1, .row = 0, .cost = 210.f, .progress = 210.f, .completed = true, .prerequisites = {1}},
        {.id = 5, .name = "Iron Working", .subtitle = "Legion, Forge", .boostText = "Eureka: Build an Iron Mine (+40%)", .description = "Forges heavy steel weaponry and unlocks the Legion unique unit.", .iconKind = Gear, .column = 1, .row = 1, .cost = 220.f, .progress = 145.f, .boosted = true, .prerequisites = {2}},
        {.id = 6, .name = "Celestial Nav", .subtitle = "Harbor, Lighthouse", .boostText = "Eureka: Improve 2 Sea Resources (+40%)", .description = "Charts open-water trade lanes and unlocks Harbor trade capacity.", .iconKind = Search, .column = 1, .row = 2, .cost = 200.f, .progress = 80.f, .boosted = true, .prerequisites = {3}},

        // Exploration Col 2
        {.id = 7, .name = "Education", .subtitle = "University, +2 Sci", .boostText = "Eureka: Earn a Great Scientist (+40%)", .description = "Establishes imperial Universities that multiply Campus yields.", .iconKind = Star, .column = 2, .row = 0, .cost = 360.f, .progress = 0.f, .prerequisites = {4}},
        {.id = 8, .name = "Machinery", .subtitle = "Crossbowman, Lumber Mill", .boostText = "Eureka: Own 3 Archers (+40%)", .description = "Introduces geared siege engines and improved riverside lumber production.", .iconKind = Gear, .column = 2, .row = 1, .cost = 380.f, .progress = 0.f, .prerequisites = {4, 5}},
        {.id = 9, .name = "Cartography", .subtitle = "Caravel, Ocean Crossing", .boostText = "Eureka: Build 2 Harbors (+40%)", .description = "Allows all naval and embarked units to cross deep ocean tiles.", .iconKind = Search, .column = 2, .row = 2, .cost = 390.f, .progress = 0.f, .prerequisites = {6}},

        // Exploration Col 3
        {.id = 10, .name = "Astronomy", .subtitle = "Observatory, +1 Sight", .boostText = "Eureka: Build a University near Mountains (+40%)", .description = "Maps celestial mechanics for deep-space navigation and scholarly prestige.", .iconKind = Star, .column = 3, .row = 0, .cost = 520.f, .progress = 0.f, .prerequisites = {7}},
        {.id = 11, .name = "Gunpowder", .subtitle = "Musketman, Armory", .boostText = "Eureka: Build an Armory (+40%)", .description = "Transforms siegecraft and infantry doctrine with black-powder arms.", .iconKind = Gear, .column = 3, .row = 1, .cost = 540.f, .progress = 0.f, .prerequisites = {8}},
        {.id = 12, .name = "Banking", .subtitle = "Bank, Guild Charter", .boostText = "Eureka: Establish 4 Trade Routes (+40%)", .description = "Standardizes imperial credit, boosting Gold income across all cities.", .iconKind = Plus, .column = 3, .row = 2, .cost = 500.f, .progress = 0.f, .prerequisites = {9}},

        // Modern Col 4
        {.id = 13, .name = "Scientific Theory", .subtitle = "Research Lab, Oxford", .boostText = "Eureka: Build 3 Universities (+40%)", .description = "Codifies empirical experimentation and accelerates late-game research.", .iconKind = Star, .column = 4, .row = 0, .cost = 760.f, .progress = 0.f, .prerequisites = {10}},
        {.id = 14, .name = "Industrialization", .subtitle = "Factory, Coal Power", .boostText = "Eureka: Build 3 Workshops (+40%)", .description = "Mechanizes empire-wide production with regional Factory bonuses.", .iconKind = Gear, .column = 4, .row = 1, .cost = 780.f, .progress = 0.f, .prerequisites = {11, 12}},

        // Modern Col 5
        {.id = 15, .name = "Orbital Mechanics", .subtitle = "Spaceport, Satellite", .boostText = "Eureka: Complete 2 Research Labs (+40%)", .description = "Launches the Empire into the Space Race toward a Science Victory.", .iconKind = Lock, .column = 5, .row = 0, .cost = 1150.f, .progress = 0.f, .prerequisites = {13, 14}}
    };

    cfg.initialQueue = {5, 8, 11};
    cfg.onQueueChanged = [st](flecs::entity treeEnt, uint32_t techId) {
        if (const auto* ts = treeEnt.try_get<Lu::Component::UITechTreeState>()) {
            st->setStatus("Research queue updated (" + std::to_string(ts->researchQueue.size()) +
                          " queued)  |  Target ID #" + std::to_string(techId));
        }
    };
    cfg.onTechCompleted = [st](flecs::entity treeEnt, uint32_t techId) {
        std::string name = "Tech #" + std::to_string(techId);
        if (const auto* t = treeEnt.try_get<Lu::Component::UITechTree>()) {
            for (const auto& n : t->nodes) {
                if (n.id == techId) { name = n.name; break; }
            }
        }
        st->sciencePerTurn += 6.f;
        st->eraProgress = std::min(1.f, st->eraProgress + 0.08f);
        st->refreshTopBar();
        st->setStatus("DISCOVERY COMPLETE: " + name + " (+6 Science/turn)!");
        if (st->toastStack.is_alive()) {
            Lu::UI::pushToast(st->toastStack, Lu::Component::UIToastDef{
                .style = Lu::Component::UIToastStyle::StrategyBadge,
                .severity = Lu::Component::UIToastSeverity::Success,
                .title = "Tech Complete: " + name,
                .body = "Click to open Tech Tree",
                .iconKind = Lu::UI::IconKind::Star,
                .duration = 0.f,
                .onClick = [st]() {
                    if (st->techWindow.is_alive()) {
                        if (auto* w = st->techWindow.try_get_mut<Lu::Component::UIWindow>()) w->visible = true;
                    }
                }
            });
        }
    };
    return cfg;
}

struct Phase72GrandStrategyShowcase {
    explicit Phase72GrandStrategyShowcase(flecs::world& world) {
        using namespace Lu::Component;

        auto st = std::make_shared<StrategyState>();

    // Populate 10,000-row virtualized Empire Ledger dataset
    {
        static const char* kPrefixes[] = {"Roma", "Ostia", "Ravenna", "Carthago", "Alexandria", "Byzantium", "Antioch", "Lugdunum", "Tarraco", "Mediolanum"};
        static const char* kCats[]     = {"City", "Trade Route", "Legion", "District", "Wonder"};
        static const char* kStatuses[] = {"Thriving", "Growing", "Active", "Fortified", "Constructing"};
        st->allLedger.reserve(10000);
        for (uint32_t i = 0u; i < 10000u; ++i) {
            LedgerRow r{};
            r.id = i + 1u;
            r.category = kCats[i % 5u];
            r.name = std::string(kPrefixes[i % 10u]) + " #" + std::to_string(i + 1u);
            r.yieldVal = static_cast<int32_t>(12 + ((i * 37u) % 185u));
            r.upkeep   = static_cast<int32_t>(1 + ((i * 13u) % 24u));
            r.status   = kStatuses[(i / 3u) % 5u];
            st->allLedger.push_back(std::move(r));
        }
        st->rebuildLedgerFilterAndSort();
    }

    // Leaders
    st->leaders = {
        {"Augustus",    "Roman Empire",    "Allied",    +68, Lu::UI::srgb(0.86f, 0.28f, 0.30f, 1.f), true,  true,  true},
        {"Hatshepsut",  "Egyptian Crown",  "Friendly",  +42, Lu::UI::srgb(0.92f, 0.72f, 0.24f, 1.f), true,  false, true},
        {"Charlemagne", "Frankish Realm",  "Neutral",    +8, Lu::UI::srgb(0.28f, 0.62f, 0.94f, 1.f), false, false, true},
        {"Machiavelli", "Florentine Rep.", "Guarded",   -16, Lu::UI::srgb(0.68f, 0.40f, 0.92f, 1.f), false, false, false},
        {"Pachacuti",   "Incan Empire",    "Friendly",  +34, Lu::UI::srgb(0.26f, 0.80f, 0.50f, 1.f), true,  false, true},
        {"Himiko",      "Yamatai Kingdom", "Allied",    +55, Lu::UI::srgb(0.94f, 0.52f, 0.26f, 1.f), true,  true,  true}
    };

    // Initial City Production Queue
    st->prodQueue = {
        {"Imperial University", "District", 180.f, 108.f},
        {"Roman Legion",        "Unit",     120.f, 0.f},
        {"Grand Aqueduct",      "Building", 150.f, 0.f}
    };

    // Civilopedia entries
    st->pedia[101] = {101, "Campus District", "DISTRICTS",
        "A dedicated center of scholarship and empirical inquiry. Gains +1 Science from each adjacent Mountain tile and +2 from Geothermal Fissures.",
        "Cost: 110 Prod  |  Upkeep: 1 Gold  |  Yield: +2 Base Science, +1 Great Scientist Pt",
        "Adjacency Bonus", "Districts gain extra yields from neighboring terrain, natural wonders, and complementary districts."};
    st->pedia[102] = {102, "Harbor District", "DISTRICTS",
        "Constructed on coastal tiles to anchor naval fleets and expand imperial maritime trade capacity.",
        "Cost: 110 Prod  |  Upkeep: 0 Gold  |  Yield: +1 Trade Route, +2 Gold per Coastal Resource",
        "Trade Capacity", "Each Trade Route generates Gold, Food, and Science while spreading Diplomatic Visibility."};
    st->pedia[201] = {201, "Roman Legion", "MILITARY UNITS",
        "Heavy infantry replacing the Swordsman. Capable of constructing Roman Forts and clearing terrain obstacles on campaign.",
        "Combat Strength: 40  |  Movement: 2  |  Cost: 120 Prod  |  Requires: 10 Iron",
        "Fortification", "Fortified units gain +3 Combat Strength per turn (up to +6) when defending."};
    st->pedia[202] = {202, "Ocean Caravel", "MILITARY UNITS",
        "Exploration-age melee naval vessel with long sight range capable of crossing deep Ocean tiles.",
        "Combat Strength: 55  |  Movement: 4  |  Cost: 240 Prod  |  Sight: 3",
        "Ocean Navigation", "Unlocked by Cartography, allowing fleets to discover distant continents."};
    st->pedia[301] = {301, "Colosseum", "WORLD WONDERS",
        "Iconic civic amphitheater radiating Culture, Loyalty, and Amenities to every city within 6 tiles.",
        "Cost: 400 Prod  |  Yield: +2 Culture, +2 Loyalty, +2 Amenities (6-tile radius)",
        "Amenities", "Happy cities (+3 Amenities) gain +10% to all yields; Ecstatic cities (+5) gain +20%."};
    st->pedia[401] = {401, "Golden Age", "GAME CONCEPTS",
        "Achieved by exceeding the Era Score threshold before an Age Transition. Grants powerful Empire Dedications and Loyalty pressure.",
        "Threshold: 60 Era Score  |  Loyalty Pressure: 1.5x per Citizen",
        "Age Transition", "Every Age concludes with a Crisis evaluation and unlocks new Legacy Path rewards."};

    // Policy Card Deck
    st->policyDeck = {
        {"Agoge",           "+50% Prod to Melee Units",     1u, "MIL", Lu::UI::srgb(0.86f, 0.28f, 0.30f, 1.f)},
        {"Conscription",    "-1 Gold Unit Maintenance",     1u, "MIL", Lu::UI::srgb(0.86f, 0.28f, 0.30f, 1.f)},
        {"Rationalism",     "+50% Science from Buildings",  2u, "ECO", Lu::UI::srgb(0.92f, 0.72f, 0.24f, 1.f)},
        {"Caravansaries",   "+2 Gold all Trade Routes",     2u, "ECO", Lu::UI::srgb(0.92f, 0.72f, 0.24f, 1.f)},
        {"Charismatic",     "+2 Influence pts/turn",        4u, "DIP", Lu::UI::srgb(0.28f, 0.78f, 0.56f, 1.f)},
        {"Merchant Confed", "+1 Gold per Envoy",            4u, "DIP", Lu::UI::srgb(0.28f, 0.78f, 0.56f, 1.f)}
    };

    // =========================================================================
    // 1. TOP EMPIRE TELEMETRY BAR (UIAnchor::StretchTop + Lockable Nested Tooltips)
    // =========================================================================
    auto topBar = world.entity("TopEmpireBar")
        .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 20u})
        .add<Transform2DGpu>()
        .set(UIAnchor{.preset = UIAnchorPreset::StretchTop, .size = {0.f, 46.f}})
        .set(UIPanel{.size = {1600.f, 46.f}, .useThemeSurface = true, .blockPointer = true});

    auto makeYieldPill = [&](const float x, const float w, const std::string& text,
                             const glm::vec4 accent,
                             const std::string& tipTitle, const std::string& tipBody,
                             const std::string& kw1T, const std::string& kw1B,
                             const std::string& kw2T, const std::string& kw2B,
                             const std::string& kw3T, const std::string& kw3B) {
        auto btn = world.entity().set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {x, 8.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = text,
                .fontSize = 12.f,
                .useStyle = true,
                .variant = UIButtonVariant::Secondary,
                .size = {w, 30.f}
            });
        attachNestedYieldTooltip(btn, tipTitle, tipBody, accent, kw1T, kw1B, kw2T, kw2B, kw3T, kw3B);
        return btn;
    };

    st->scienceLabel = makeYieldPill(12.f, 94.f, "SCI +84",
        Lu::UI::srgb(0.26f, 0.78f, 0.98f, 1.f),
        "Imperial Science (+84.0 / turn)",
        "Cities & Districts: +52.0\nRationalism Policy: +20.0\nResearch Alliances: +12.0",
        "Campus Adjacency", "Mountains (+1), Reefs (+2), and adjacent Districts (+0.5) multiply Library output.",
        "Rationalism", "Economic Policy Card: +50% Science in cities with 15+ Population.",
        "Great Scientists", "Accumulating Campus Great People Points recruits historical scholars with instant Eurekas.");

    makeYieldPill(112.f, 94.f, "CUL +62",
        Lu::UI::srgb(0.76f, 0.44f, 0.96f, 1.f),
        "Imperial Culture (+62.0 / turn)",
        "Monuments & Amphitheaters: +38.0\nColosseum Aura: +14.0\nGreat Works: +10.0",
        "Border Growth", "Higher Culture accelerates tile acquisition and defends against foreign Tourism.",
        "Civic Tree", "Culture unlocks Governments, Policy Cards, and Empire-wide Envoys.",
        "Tourism Pressure", "Cultural Victory requires attracting more Visiting Tourists than rival Domestic Tourists.");

    st->goldLabel = makeYieldPill(212.f, 148.f, "GOLD 1840 (+248)",
        Lu::UI::srgb(0.95f, 0.74f, 0.24f, 1.f),
        "Imperial Treasury (+248.0 / turn)",
        "Trade Routes: +142.0\nMarkets & Banks: +138.0\nUnit & Building Upkeep: -32.0",
        "Trade Routes", "International routes yield Gold & Science while establishing Trading Posts.",
        "Unit Upkeep", "Each military unit consumes Gold per turn; Conscription reduces upkeep by 1.",
        "Gold Purchasing", "Spend Treasury directly to rush units, buildings, or tile acquisitions instantly.");

    makeYieldPill(366.f, 88.f, "FTH +46",
        Lu::UI::srgb(0.92f, 0.90f, 0.78f, 1.f),
        "Imperial Faith (+46.0 / turn)",
        "Holy Sites: +32.0\nPantheon Belief: +14.0",
        "Patronage", "Spend Faith to immediately patronize Great People or Naturalists.",
        "Golden Age", "Monumentality Dedication lets you purchase civilian units with Faith.",
        "Religious Pressure", "Citizens follow the dominant Religion radiating within 10 tiles.");

    makeYieldPill(460.f, 84.f, "INF +18",
        Lu::UI::srgb(0.32f, 0.82f, 0.56f, 1.f),
        "Diplomatic Influence (+18 / turn)",
        "Base Government: +10\nCharismatic Policy: +8",
        "City-State Envoys", "Assign Envoys to claim Suzerain bonuses and levy auxiliary troops.",
        "Treaty Costs", "Influence funds Research Alliances, Open Borders, and Diplomatic Endeavors.",
        "Suzerain Bonus", "Being Suzerain grants unique empire-wide abilities and strategic resources.");

    makeYieldPill(550.f, 78.f, "IRON 14",
        Lu::UI::srgb(0.76f, 0.78f, 0.82f, 1.f),
        "Strategic Iron (14 / 40 Stockpile)",
        "Iron Mines: +4 / turn\nLegion Maintenance: -1 / turn",
        "Strategic Mines", "Improved Iron hills add +2 Production and +2 Iron per turn.",
        "Legion Upgrade", "Training a Roman Legion requires 10 Iron from the imperial stockpile.",
        "Resource Cap", "Barracks and Armories expand maximum strategic resource storage.");

    // Center-right turn & era readout
    st->turnLabel = world.entity().set(flecs::Parent{topBar})
        .set<Transform2D>({.position = {650.f, 15.f}, .positionZ = 4u})
        .add<Transform2DGpu>()
        .set(UILabel{.text = "TURN 142  |  EXPLORATION 68%", .fontSize = 13.f, .color = Lu::UI::srgb(0.94f, 0.82f, 0.44f, 1.f)});

    // Quick-toggle action buttons on top bar
    auto addTopToggle = [&](const float x, const float w, const std::string& label, std::function<void()> fn) {
        world.entity().set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {x, 8.f}, .positionZ = 4u})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text = label,
                .fontSize = 12.f,
                .useStyle = true,
                .variant = UIButtonVariant::Primary,
                .size = {w, 30.f},
                .onClicked = [fn = std::move(fn)](flecs::entity) { fn(); }
            });
    };

    addTopToggle(930.f, 108.f, "Tech Tree", [st]() {
        if (st->techWindow.is_alive()) {
            if (auto* w = st->techWindow.try_get_mut<UIWindow>()) w->visible = !w->visible;
        }
    });
    addTopToggle(1044.f, 128.f, "Empire Command", [st]() {
        if (st->commandWindow.is_alive()) {
            if (auto* w = st->commandWindow.try_get_mut<UIWindow>()) w->visible = !w->visible;
        }
    });
    addTopToggle(1178.f, 112.f, "Production", [st]() { Lu::UI::toggleDrawer(st->prodDrawer); });
    addTopToggle(1296.f, 100.f, "Diplomacy",  [st]() { Lu::UI::toggleDrawer(st->diploDrawer); });
    addTopToggle(1402.f, 88.f,  "Lenses",     [st]() { Lu::UI::toggleDrawer(st->lensDrawer); });

    // =========================================================================
    // 2. TOP-RIGHT LEADER DIPLOMACY RIBBON (Horizontal UIScrollList)
    // =========================================================================
    auto ribbonPanel = world.entity("LeaderRibbonPanel")
        .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 15u})
        .add<Transform2DGpu>()
        .set(UIAnchor{.preset = UIAnchorPreset::TopRight, .offset = {-14.f, 54.f}, .size = {444.f, 64.f}})
        .set(UIPanel{.size = {444.f, 64.f}, .useThemeSurface = true, .glass = true, .blockPointer = true});

    world.entity("LeaderRibbonList")
        .set(flecs::Parent{ribbonPanel})
        .set<Transform2D>({.position = {4.f, 4.f}, .positionZ = 4u})
        .add<Transform2DGpu>()
        .set(UIScrollList{
            .size = {436.f, 56.f},
            .itemCount = static_cast<uint32_t>(st->leaders.size()),
            .itemHeight = 42.f,
            .spacing = 6.f,
            .padding = 4.f,
            .autoMeasureRows = false,
            .wheelSpeed = 52.f,
            .scrollSmoothTime = 0.08f,
            .scrollbar = true,
            .scrollbarWidth = 6.f,
            .createItem = [st](flecs::entity slot, uint32_t idx, glm::vec2 itemSize) {
                if (idx >= st->leaders.size()) return;
                const auto& L = st->leaders[idx];
                auto btn = slot.world().entity().set(flecs::Parent{slot})
                    .set<Transform2D>({.positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UIButton{
                        .text = L.name,
                        .fontSize = 11.f,
                        .useStyle = true,
                        .variant = UIButtonVariant::Secondary,
                        .iconKind = Lu::UI::IconKind::Star,
                        .iconSize = {12.f, 12.f},
                        .iconColor = L.color,
                        .badgeText = (L.relation >= 0 ? "+" : "") + std::to_string(L.relation),
                        .badgeColor = L.color,
                        .size = itemSize,
                        .onClicked = [st, idx](flecs::entity) {
                            st->selectedLeader = idx;
                            st->refreshDiplomacyView();
                            Lu::UI::openDrawer(st->diploDrawer);
                            st->setStatus("Opened Diplomacy with " + st->leaders[idx].name + " (" + st->leaders[idx].empire + ")");
                        }
                    });
                btn.set<UITooltip>({
                    .title = L.name + " - " + L.empire,
                    .subtitle = "Stance: " + L.stance,
                    .body = "Click to open Diplomacy Drawer (exclusiveGroup: RightHud).",
                    .accentColor = L.color,
                    .maxWidth = 250.f,
                    .delay = 0.14f
                });
            },
            .direction = UIScrollDirection::Horizontal,
            .itemWidth = 104.f
        });

    // =========================================================================
    // 3. RIGHT-SIDE CITY PRODUCTION DRAWER (UIDrawer, exclusiveGroup="RightHud")
    // =========================================================================
    st->prodDrawer = world.entity("CityProdDrawer")
        .set<Transform2D>({.positionZ = 0u})
        .add<Transform2DGpu>()
        .set(UIDrawer{
            .edge = UIDrawerEdge::Right,
            .extent = 376.f,
            .marginStart = 50.f,
            .marginEnd = 36.f,
            .title = "ROMA - CITY PRODUCTION",
            .subtitle = "36 Prod/turn  |  Pop 14  |  +3 Amenities",
            .titleIconKind = Lu::UI::IconKind::Gear,
            .open = false,
            .showPinButton = true,
            .showCloseButton = true,
            .exclusiveGroup = "RightHud",
            .createContent = [st](flecs::entity contentSlot, glm::vec2 contentSize) {
                flecs::world w = contentSlot.world();
                // Queue header
                w.entity().set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UILabel{.text = "ACTIVE PRODUCTION QUEUE", .fontSize = 12.f, .color = Lu::UI::srgb(0.92f, 0.78f, 0.36f, 1.f)});

                st->prodQueueList = w.entity().set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.position = {0.f, 20.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UIScrollList{
                        .size = {contentSize.x, 168.f},
                        .itemCount = static_cast<uint32_t>(st->prodQueue.size()),
                        .itemHeight = 46.f,
                        .spacing = 6.f,
                        .padding = 4.f,
                        .autoMeasureRows = false,
                        .scrollbar = true,
                        .createItem = [st](flecs::entity slot, uint32_t idx, glm::vec2 sz) {
                            if (idx >= st->prodQueue.size()) return;
                            const auto& item = st->prodQueue[idx];
                            flecs::world sw = slot.world();
                            sw.entity().set(flecs::Parent{slot})
                                .set<Transform2D>({.positionZ = 1u})
                                .add<Transform2DGpu>()
                                .set(UIPanel{.size = sz, .useThemeSurface = true});
                            const int turns = std::max(1, static_cast<int>(std::ceil(std::max(0.f, item.cost - item.progress) / 36.f)));
                            sw.entity().set(flecs::Parent{slot})
                                .set<Transform2D>({.position = {8.f, 5.f}, .positionZ = 3u})
                                .add<Transform2DGpu>()
                                .set(UILabel{.text = std::to_string(idx + 1u) + ". " + item.name + "  (" + std::to_string(turns) + "t)", .fontSize = 12.f});
                            sw.entity().set(flecs::Parent{slot})
                                .set<Transform2D>({.position = {8.f, 26.f}, .positionZ = 3u})
                                .add<Transform2DGpu>()
                                .set(UIProgressBar{
                                    .value = std::clamp(item.progress / std::max(1.f, item.cost), 0.f, 1.f),
                                    .size = {sz.x - 46.f, 12.f},
                                    .cornerRadius = 4.f,
                                    .shimmerSpeed = (idx == 0u) ? 0.6f : 0.f
                                });
                            sw.entity().set(flecs::Parent{slot})
                                .set<Transform2D>({.position = {sz.x - 30.f, 10.f}, .positionZ = 4u})
                                .add<Transform2DGpu>()
                                .set(UIButton{
                                    .useStyle = true,
                                    .variant = UIButtonVariant::Ghost,
                                    .iconKind = Lu::UI::IconKind::Cross,
                                    .iconSize = {12.f, 12.f},
                                    .size = {24.f, 24.f},
                                    .onClicked = [st, idx](flecs::entity) {
                                        if (idx < st->prodQueue.size()) {
                                            st->prodQueue.erase(st->prodQueue.begin() + idx);
                                            st->refreshProdQueueList();
                                        }
                                    }
                                });
                        },
                        .virtualized = true
                    });

                // Collapsible Build Categories inside a vertical UIScrollList
                w.entity().set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.position = {0.f, 198.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UILabel{.text = "BUILD CATALOG (Click to Queue)", .fontSize = 12.f, .color = Lu::UI::srgb(0.92f, 0.78f, 0.36f, 1.f)});

                struct CatDef { std::string title; std::vector<ProdItem> items; bool open; };
                std::vector<CatDef> cats = {
                    {"Districts", {{"Campus", "District", 110.f, 0.f}, {"Harbor", "District", 110.f, 0.f}, {"Industrial Zone", "District", 130.f, 0.f}}, true},
                    {"Buildings", {{"Library", "Building", 90.f, 0.f}, {"Market", "Building", 120.f, 0.f}, {"Armory", "Building", 160.f, 0.f}}, true},
                    {"Units",     {{"Roman Legion", "Unit", 120.f, 0.f}, {"Crossbowman", "Unit", 180.f, 0.f}, {"Caravel", "Unit", 240.f, 0.f}}, false},
                    {"Wonders",   {{"Colosseum", "Wonder", 400.f, 0.f}, {"Oxford University", "Wonder", 520.f, 0.f}}, false}
                };

                auto catList = w.entity().set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.position = {0.f, 218.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UIScrollList{
                        .size = {contentSize.x, std::max(140.f, contentSize.y - 222.f)},
                        .itemCount = static_cast<uint32_t>(cats.size()),
                        .itemHeight = 32.f,
                        .spacing = 4.f,
                        .padding = 2.f,
                        .autoMeasureRows = true,
                        .createItem = [st, cats](flecs::entity slot, uint32_t idx, glm::vec2 sz) {
                            const auto& c = cats[idx];
                            const float bodyH = static_cast<float>(c.items.size()) * 36.f + 8.f;
                            slot.world().entity().set(flecs::Parent{slot})
                                .set<Transform2D>({.positionZ = 2u})
                                .add<Transform2DGpu>()
                                .set(UICollapsible{
                                    .title = c.title,
                                    .badgeText = std::to_string(c.items.size()),
                                    .width = sz.x,
                                    .headerHeight = 32.f,
                                    .contentHeight = bodyH,
                                    .expanded = c.open,
                                    .createContent = [st, items = c.items](flecs::entity body, float innerW) {
                                        flecs::world bw = body.world();
                                        for (size_t i = 0; i < items.size(); ++i) {
                                            const auto& it = items[i];
                                            bw.entity().set(flecs::Parent{body})
                                                .set<Transform2D>({.position = {4.f, 4.f + static_cast<float>(i) * 34.f}, .positionZ = 2u})
                                                .add<Transform2DGpu>()
                                                .set(UIButton{
                                                    .text = it.name + "  [" + std::to_string(static_cast<int>(it.cost)) + " Prod]",
                                                    .fontSize = 12.f,
                                                    .align = Lu::TextAlign::Left,
                                                    .useStyle = true,
                                                    .variant = UIButtonVariant::Secondary,
                                                    .iconKind = Lu::UI::IconKind::Plus,
                                                    .iconSize = {12.f, 12.f},
                                                    .size = {innerW - 8.f, 30.f},
                                                    .onClicked = [st, it](flecs::entity) {
                                                        st->prodQueue.push_back(it);
                                                        st->refreshProdQueueList();
                                                        st->setStatus("Queued " + it.name + " in Roma");
                                                    }
                                                });
                                        }
                                    }
                                });
                        }
                    });
                (void)catList;
            }
        });

    // =========================================================================
    // 4. RIGHT-SIDE DIPLOMACY DRAWER (UIDrawer + UISplitPane + UITreeView)
    // =========================================================================
    st->diploDrawer = world.entity("DiplomacyDrawer")
        .set<Transform2D>({.positionZ = 0u})
        .add<Transform2DGpu>()
        .set(UIDrawer{
            .edge = UIDrawerEdge::Right,
            .extent = 460.f,
            .marginStart = 50.f,
            .marginEnd = 36.f,
            .title = "AUGUSTUS  (Roman Empire)",
            .subtitle = "Stance: Allied  |  Relation: +68",
            .titleIconKind = Lu::UI::IconKind::Star,
            .open = false,
            .showPinButton = true,
            .showCloseButton = true,
            .exclusiveGroup = "RightHud",
            .createContent = [st](flecs::entity contentSlot, glm::vec2 contentSize) {
                flecs::world w = contentSlot.world();
                w.entity().set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set<UIFillParent>({})
                    .set(UISplitPane{
                        .orientation = UISplitOrientation::Vertical,
                        .size = contentSize,
                        .splitRatio = 0.52f,
                        .minFirst = 150.f,
                        .minSecond = 160.f,
                        .createFirst = [st](flecs::entity firstSlot, glm::vec2 fSz) {
                            st->diploTree = firstSlot.world().entity().set(flecs::Parent{firstSlot})
                                .set<Transform2D>({.positionZ = 2u})
                                .add<Transform2DGpu>()
                                .set<UIFillParent>({})
                                .set(UITreeView{.size = fSz, .rowHeight = 28.f});
                        },
                        .createSecond = [st](flecs::entity secondSlot, glm::vec2 sSz) {
                            flecs::world sw = secondSlot.world();
                            sw.entity().set(flecs::Parent{secondSlot})
                                .set<Transform2D>({.positionZ = 0u})
                                .add<Transform2DGpu>()
                                .set(UIPanel{.size = sSz, .useThemeSurface = true});
                            st->diploDetailTitle = sw.entity().set(flecs::Parent{secondSlot})
                                .set<Transform2D>({.position = {12.f, 10.f}, .positionZ = 2u})
                                .add<Transform2DGpu>()
                                .set(UILabel{.text = "Diplomatic Desk", .fontSize = 15.f, .color = Lu::UI::srgb(0.92f, 0.78f, 0.36f, 1.f)});
                            st->diploDetailBody = sw.entity().set(flecs::Parent{secondSlot})
                                .set<Transform2D>({.position = {12.f, 34.f}, .positionZ = 2u})
                                .add<Transform2DGpu>()
                                .set(UILabel{.text = "", .fontSize = 12.f, .maxWidth = sSz.x - 24.f, .fitParentWidth = true});

                            auto addTreatyBtn = [&](const float x, const float y, const std::string& label, std::function<void()> fn) {
                                sw.entity().set(flecs::Parent{secondSlot})
                                    .set<Transform2D>({.position = {x, y}, .positionZ = 3u})
                                    .add<Transform2DGpu>()
                                    .set(UIButton{
                                        .text = label,
                                        .fontSize = 12.f,
                                        .useStyle = true,
                                        .variant = UIButtonVariant::Secondary,
                                        .size = {196.f, 30.f},
                                        .onClicked = [fn = std::move(fn)](flecs::entity) { fn(); }
                                    });
                            };
                            addTreatyBtn(12.f, 134.f, "Toggle Open Borders", [st]() {
                                auto& L = st->leaders[st->selectedLeader];
                                L.openBorders = !L.openBorders;
                                L.relation += L.openBorders ? 8 : -8;
                                st->refreshDiplomacyView();
                            });
                            addTreatyBtn(216.f, 134.f, "Toggle Research Alliance", [st]() {
                                auto& L = st->leaders[st->selectedLeader];
                                L.alliance = !L.alliance;
                                L.relation += L.alliance ? 15 : -15;
                                st->sciencePerTurn += L.alliance ? 8.f : -8.f;
                                st->refreshTopBar();
                                st->refreshDiplomacyView();
                            });
                            addTreatyBtn(12.f, 172.f, "Toggle Trade Pact", [st]() {
                                auto& L = st->leaders[st->selectedLeader];
                                L.tradePact = !L.tradePact;
                                st->goldPerTurn += L.tradePact ? 14.f : -14.f;
                                st->refreshTopBar();
                                st->refreshDiplomacyView();
                            });
                            addTreatyBtn(216.f, 172.f, "Send Delegation (-25g)", [st]() {
                                if (st->treasury >= 25.f) {
                                    st->treasury -= 25.f;
                                    st->leaders[st->selectedLeader].relation += 10;
                                    st->refreshTopBar();
                                    st->refreshDiplomacyView();
                                    st->setStatus("Delegation welcomed by " + st->leaders[st->selectedLeader].name);
                                }
                            });
                        }
                    });
                st->refreshDiplomacyView();
            }
        });

    // =========================================================================
    // 5. BOTTOM-LEFT MAP LENSES DRAWER (UIDrawer, edge=Left)
    // =========================================================================
    st->lensDrawer = world.entity("MapLensesDrawer")
        .set<Transform2D>({.positionZ = 0u})
        .add<Transform2DGpu>()
        .set(UIDrawer{
            .edge = UIDrawerEdge::Left,
            .extent = 270.f,
            .crossLength = 340.f,
            .marginStart = 536.f,
            .title = "MAP LENSES",
            .subtitle = "Strategic Overlay Filters",
            .titleIconKind = Lu::UI::IconKind::Search,
            .open = false,
            .showPinButton = false,
            .glass = true,
            .createContent = [st](flecs::entity contentSlot, glm::vec2 contentSize) {
                flecs::world w = contentSlot.world();
                static const char* kLenses[] = {"Settler Water & Loyalty", "Continent Borders", "Empire Districts", "Tile Appeal", "Trade Routes", "Strategic Resources"};
                for (int i = 0; i < 6; ++i) {
                    w.entity().set(flecs::Parent{contentSlot})
                        .set<Transform2D>({.position = {4.f, static_cast<float>(i) * 42.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set(UIToggle{
                            .checked = (i == 2 || i == 4),
                            .label = kLenses[i],
                            .style = UIToggleStyle::Switch,
                            .onChanged = [st, name = std::string(kLenses[i])](flecs::entity, bool on) {
                                st->setStatus(std::string("Map Lens [") + name + "]: " + (on ? "ENABLED" : "OFF"));
                            }
                        });
                }
                (void)contentSize;
            }
        });

    // =========================================================================
    // 6. MOVABLE/RESIZABLE EMPIRE COMMAND WINDOW (UITable + Civilopedia + Policies)
    // =========================================================================
    st->commandWindow = world.entity("EmpireCommandWindow")
        .set<Transform2D>({.position = {28.f, 70.f}, .positionZ = Lu::UI::Layer::Window + 200u})
        .add<Transform2DGpu>()
        .set(UIWindow{
            .title = "EMPIRE COMMAND",
            .subtitle = "10,000-Row Ledger  |  Civilopedia  |  Policies",
            .titleIconKind = Lu::UI::IconKind::Star,
            .size = {940.f, 540.f},
            .minSize = {640.f, 380.f},
            .footerHeight = 30.f,
            .closable = true,
            .collapsible = true,
            .createContent = [st](flecs::entity contentSlot, glm::vec2 contentSize) {
                flecs::world w = contentSlot.world();
                w.entity().set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set<UIFillParent>({})
                    .set(UITabContainer{
                        .size = contentSize,
                        .tabPlacement = UITabPlacement::Top,
                        .tabStyle = UITabStyle::Attached,
                        .tabSize = {220.f, 36.f},
                        .keepPagesAlive = true,
                        .useThemePanel = false,
                        .insetContentWell = true,
                        .tabs = {
                            // TAB 1: 10,000-Row Virtualized Sortable UITable
                            UITabDef{
                                .title = "Empire Ledger (10,000 Rows)",
                                .createContent = [st](flecs::entity page, glm::vec2 pSz) {
                                    flecs::world pw = page.world();
                                    // Live search filter input
                                    pw.entity().set(flecs::Parent{page})
                                        .set<Transform2D>({.position = {4.f, 4.f}, .positionZ = 4u})
                                        .add<Transform2DGpu>()
                                        .set(UITextInput{
                                            .placeholder = "Filter 10,000 rows (e.g. Roma, Wonder, Legion)...",
                                            .showSearchIcon = true,
                                            .showClearButton = true,
                                            .size = {340.f, 30.f},
                                            .onChanged = [st](flecs::entity, const std::string& val) {
                                                st->ledgerFilter = val;
                                                st->rebuildLedgerFilterAndSort();
                                            }
                                        });

                                    // Virtualized UITable filling the rest of the tab
                                    auto tblHost = pw.entity().set(flecs::Parent{page})
                                        .set<Transform2D>({.position = {4.f, 40.f}, .positionZ = 3u})
                                        .add<Transform2DGpu>()
                                        .set<UIRect>({{std::max(100.f, pSz.x - 8.f), std::max(100.f, pSz.y - 44.f)}});

                                    st->ledgerTable = pw.entity().set(flecs::Parent{tblHost})
                                        .set<Transform2D>({.positionZ = 1u})
                                        .add<Transform2DGpu>()
                                        .set(UITable{
                                            .size = {std::max(100.f, pSz.x - 8.f), std::max(100.f, pSz.y - 44.f)},
                                            .headerHeight = 32.f,
                                            .rowHeight = 28.f,
                                            .footerHeight = 26.f,
                                            .columns = {
                                                {.title = "Asset Name", .width = 200.f, .flexWeight = 2.0f,
                                                 .getCellText = [st](uint32_t r) { return r < st->filteredIndices.size() ? st->allLedger[st->filteredIndices[r]].name : ""; }},
                                                {.title = "Category",   .width = 120.f, .flexWeight = 1.0f,
                                                 .getCellText = [st](uint32_t r) { return r < st->filteredIndices.size() ? st->allLedger[st->filteredIndices[r]].category : ""; }},
                                                {.title = "Yield",      .width = 90.f,  .align = Lu::TextAlign::Right,
                                                 .getCellText = [st](uint32_t r) { return r < st->filteredIndices.size() ? ("+" + std::to_string(st->allLedger[st->filteredIndices[r]].yieldVal)) : ""; },
                                                 .getCellColor = [](uint32_t) { return Lu::UI::srgb(0.36f, 0.86f, 0.54f, 1.f); }},
                                                {.title = "Upkeep",     .width = 90.f,  .align = Lu::TextAlign::Right,
                                                 .getCellText = [st](uint32_t r) { return r < st->filteredIndices.size() ? ("-" + std::to_string(st->allLedger[st->filteredIndices[r]].upkeep) + "g") : ""; },
                                                 .getCellColor = [](uint32_t) { return Lu::UI::srgb(0.96f, 0.72f, 0.28f, 1.f); }},
                                                {.title = "Status",     .width = 120.f, .flexWeight = 1.0f,
                                                 .getCellText = [st](uint32_t r) { return r < st->filteredIndices.size() ? st->allLedger[st->filteredIndices[r]].status : ""; }}
                                            },
                                            .rowCount = static_cast<uint32_t>(st->filteredIndices.size()),
                                            .sortColumn = st->ledgerSortCol,
                                            .sortAscending = st->ledgerSortAsc,
                                            .footerText = "Showing 10000 of 10000 Empire Ledger records (O(visible) virtualized rows)",
                                            .onSortRequested = [st](flecs::entity, uint32_t col, bool asc) {
                                                st->ledgerSortCol = static_cast<int32_t>(col);
                                                st->ledgerSortAsc = asc;
                                                st->rebuildLedgerFilterAndSort();
                                                st->setStatus("Sorted 10,000-row Empire Ledger by column " + std::to_string(col + 1u) + (asc ? " (ASC)" : " (DESC)"));
                                            },
                                            .onRowSelected = [st](flecs::entity, uint32_t r) {
                                                if (r < st->filteredIndices.size()) {
                                                    const auto& row = st->allLedger[st->filteredIndices[r]];
                                                    st->setStatus("Selected Ledger Entry: " + row.name + " [" + row.category + "]  +" + std::to_string(row.yieldVal));
                                                }
                                            }
                                        });
                                }
                            },
                            // TAB 2: Civilopedia (UISplitPane + UITreeView)
                            UITabDef{
                                .title = "Civilopedia",
                                .createContent = [st](flecs::entity page, glm::vec2 pSz) {
                                    flecs::world pw = page.world();
                                    pw.entity().set(flecs::Parent{page})
                                        .set<Transform2D>({.positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set<UIFillParent>({.inset = {4.f, 4.f}})
                                        .set(UISplitPane{
                                            .orientation = UISplitOrientation::Horizontal,
                                            .size = pSz - glm::vec2(8.f),
                                            .splitRatio = 0.34f,
                                            .minFirst = 180.f,
                                            .minSecond = 260.f,
                                            .createFirst = [st](flecs::entity leftSlot, glm::vec2 lSz) {
                                                leftSlot.world().entity().set(flecs::Parent{leftSlot})
                                                    .set<Transform2D>({.positionZ = 2u})
                                                    .add<Transform2DGpu>()
                                                    .set<UIFillParent>({})
                                                    .set(UITreeView{
                                                        .size = lSz,
                                                        .rowHeight = 29.f,
                                                        .nodes = {
                                                            {.id = 1,   .parentId = 0, .label = "Districts",      .badge = "2", .iconKind = Lu::UI::IconKind::Gear,   .expanded = true},
                                                            {.id = 101, .parentId = 1, .label = "Campus District", .iconKind = Lu::UI::IconKind::Star},
                                                            {.id = 102, .parentId = 1, .label = "Harbor District", .iconKind = Lu::UI::IconKind::Search},
                                                            {.id = 2,   .parentId = 0, .label = "Military Units",  .badge = "2", .iconKind = Lu::UI::IconKind::Star,   .expanded = true},
                                                            {.id = 201, .parentId = 2, .label = "Roman Legion",    .iconKind = Lu::UI::IconKind::Plus},
                                                            {.id = 202, .parentId = 2, .label = "Ocean Caravel",   .iconKind = Lu::UI::IconKind::Search},
                                                            {.id = 3,   .parentId = 0, .label = "World Wonders",   .badge = "1", .iconKind = Lu::UI::IconKind::Star,   .expanded = true},
                                                            {.id = 301, .parentId = 3, .label = "Colosseum",       .iconKind = Lu::UI::IconKind::Star},
                                                            {.id = 4,   .parentId = 0, .label = "Game Concepts",   .badge = "1", .iconKind = Lu::UI::IconKind::Lock,   .expanded = true},
                                                            {.id = 401, .parentId = 4, .label = "Golden Age",      .iconKind = Lu::UI::IconKind::Star}
                                                        },
                                                        .selectedId = 101,
                                                        .onSelect = [st](flecs::entity, uint32_t nodeId) {
                                                            st->selectPediaEntry(nodeId);
                                                        }
                                                    });
                                            },
                                            .createSecond = [st](flecs::entity rightSlot, glm::vec2 rSz) {
                                                flecs::world rw = rightSlot.world();
                                                rw.entity().set(flecs::Parent{rightSlot})
                                                    .set<Transform2D>({.positionZ = 0u})
                                                    .add<Transform2DGpu>()
                                                    .set(UIPanel{.size = rSz, .useThemeSurface = true});
                                                st->pediaCat = rw.entity().set(flecs::Parent{rightSlot})
                                                    .set<Transform2D>({.position = {16.f, 14.f}, .positionZ = 2u})
                                                    .add<Transform2DGpu>()
                                                    .set(UILabel{.text = "DISTRICTS", .fontSize = 11.f, .color = Lu::UI::srgb(0.92f, 0.78f, 0.36f, 1.f)});
                                                st->pediaTitle = rw.entity().set(flecs::Parent{rightSlot})
                                                    .set<Transform2D>({.position = {16.f, 32.f}, .positionZ = 2u})
                                                    .add<Transform2DGpu>()
                                                    .set(UILabel{.text = "Campus District", .fontSize = 20.f});
                                                st->pediaSummary = rw.entity().set(flecs::Parent{rightSlot})
                                                    .set<Transform2D>({.position = {16.f, 68.f}, .positionZ = 2u})
                                                    .add<Transform2DGpu>()
                                                    .set(UILabel{.text = "", .fontSize = 13.f, .maxWidth = rSz.x - 32.f, .fitParentWidth = true});
                                                st->pediaStats = rw.entity().set(flecs::Parent{rightSlot})
                                                    .set<Transform2D>({.position = {16.f, 152.f}, .positionZ = 2u})
                                                    .add<Transform2DGpu>()
                                                    .set(UILabel{.text = "", .fontSize = 12.f, .color = Lu::UI::srgb(0.36f, 0.86f, 0.54f, 1.f), .maxWidth = rSz.x - 32.f, .fitParentWidth = true});
                                                st->pediaKeywordBtn = rw.entity().set(flecs::Parent{rightSlot})
                                                    .set<Transform2D>({.position = {16.f, 206.f}, .positionZ = 3u})
                                                    .add<Transform2DGpu>()
                                                    .set(UIButton{
                                                        .text = "Inspect Keyword: Adjacency Bonus",
                                                        .fontSize = 12.f,
                                                        .useStyle = true,
                                                        .variant = UIButtonVariant::Primary,
                                                        .size = {260.f, 32.f}
                                                    });
                                                st->selectPediaEntry(101);
                                            }
                                        });
                                }
                            },
                            // TAB 3: Government & Policies (UIDragDrop Ghost + Docked Card Swapping + Horizontal UIScrollList)
                            UITabDef{
                                .title = "Government & Policies",
                                .createContent = [st](flecs::entity page, glm::vec2 pSz) {
                                    flecs::world pw = page.world();
                                    pw.entity().set(flecs::Parent{page})
                                        .set<Transform2D>({.position = {10.f, 8.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = "ACTIVE GOVERNMENT: MERCHANT REPUBLIC  (Drag Policy Cards into Matching Slots to Equip or Swap)", .fontSize = 13.f, .color = Lu::UI::srgb(0.92f, 0.78f, 0.36f, 1.f)});

                                    struct SlotInfo { std::string title; uint32_t acceptMask; glm::vec4 col; };
                                    const std::array<SlotInfo, 4> slotInfos{{
                                        {"MILITARY SLOT",   1u, Lu::UI::srgb(0.86f, 0.28f, 0.30f, 1.f)},
                                        {"ECONOMIC SLOT",   2u, Lu::UI::srgb(0.92f, 0.72f, 0.24f, 1.f)},
                                        {"DIPLOMATIC SLOT", 4u, Lu::UI::srgb(0.28f, 0.78f, 0.56f, 1.f)},
                                        {"WILDCARD SLOT",   7u, Lu::UI::srgb(0.74f, 0.44f, 0.96f, 1.f)}
                                    }};

                                    const flecs::entity quad = Lu::UI::Style::resolveMesh(pw, {});
                                    const flecs::entity surfPipe = Lu::UI::Style::resolveSurfacePipeline(pw, {}, 0.92f);
                                    const flecs::entity softPipe = Lu::UI::Style::resolveSoftPipeline(pw, {});

                                    const float slotW = 200.f;
                                    const float slotH = 142.f;
                                    for (size_t i = 0; i < 4; ++i) {
                                        const float sx = 10.f + static_cast<float>(i) * (slotW + 14.f);
                                        const glm::vec4 slotTint = slotInfos[i].col;
                                        auto dz = pw.entity().set(flecs::Parent{page})
                                            .set<Transform2D>({.position = {sx, 34.f}, .positionZ = 2u})
                                            .add<Transform2DGpu>()
                                            .set(UIDropZone{
                                                .mesh = quad,
                                                .meshPipeline = surfPipe,
                                                .mesh2 = quad,
                                                .meshPipeline2 = softPipe,
                                                .color = Lu::UI::srgb(0.06f, 0.09f, 0.14f, 0.92f),
                                                .hoverColor = Lu::UI::srgb(0.11f, 0.24f, 0.30f, 0.96f),
                                                .rejectColor = Lu::UI::srgb(0.30f, 0.09f, 0.11f, 0.96f),
                                                .meshParams = {10.f, 0.f, 0.25f, 0.f},
                                                .hoverMeshParams = {10.f, 0.f, 0.45f, 0.25f},
                                                .mesh2Param = {14.f, 12.f, 10.f, 0.f},
                                                .mesh2Color = {slotTint.r, slotTint.g, slotTint.b, 0.18f},
                                                .hoverMesh2Color = {slotTint.r, slotTint.g, slotTint.b, 0.65f},
                                                .size = {slotW, slotH},
                                                .acceptMask = slotInfos[i].acceptMask,
                                                .canAccept = [i](flecs::entity, flecs::entity dragged) {
                                                    const auto* p = dragged.try_get<PolicyCardPayload>();
                                                    if (!p) return false;
                                                    return !(p->fromSlot && p->index == static_cast<uint32_t>(i));
                                                },
                                                .onDrop = [st, i](flecs::entity, flecs::entity dragged) {
                                                    const auto* p = dragged.try_get<PolicyCardPayload>();
                                                    if (!p) return;
                                                    const PolicyCard incoming = p->card;

                                                    if (!p->fromSlot) {
                                                        // Dragged from the horizontal Policy Deck scrolllist
                                                        const uint32_t deckIdx = p->index;
                                                        if (deckIdx >= st->policyDeck.size()) return;

                                                        if (st->slottedCards[i].has_value()) {
                                                            // Swap: previous card in this slot moves into the deck slot below
                                                            const PolicyCard evicted = *st->slottedCards[i];
                                                            st->policyDeck[deckIdx] = evicted;
                                                            st->slottedCards[i] = incoming;
                                                            st->refreshPolicySlot(i);
                                                            st->refreshPolicyDeck();
                                                            st->setStatus("Equipped " + incoming.name + " (returned " + evicted.name + " to deck)");
                                                        } else {
                                                            st->policyDeck.erase(st->policyDeck.begin() + deckIdx);
                                                            st->slottedCards[i] = incoming;
                                                            st->refreshPolicySlot(i);
                                                            st->refreshPolicyDeck();
                                                            st->setStatus("Equipped Policy: " + incoming.name);
                                                        }
                                                    } else {
                                                        // Dragged from another active Policy Slot
                                                        const size_t srcSlot = p->index;
                                                        if (srcSlot >= 4u || srcSlot == i || !st->slottedCards[srcSlot].has_value()) return;

                                                        if (!st->slottedCards[i].has_value()) {
                                                            st->slottedCards[i] = st->slottedCards[srcSlot];
                                                            st->slottedCards[srcSlot].reset();
                                                            st->refreshPolicySlot(srcSlot);
                                                            st->refreshPolicySlot(i);
                                                            st->setStatus("Moved " + incoming.name + " to new slot");
                                                        } else {
                                                            const PolicyCard displaced = *st->slottedCards[i];
                                                            if ((st->policySlotMasks[srcSlot] & displaced.groupMask) != 0u) {
                                                                // Both cards fit each other's slots -> direct swap
                                                                st->slottedCards[i] = incoming;
                                                                st->slottedCards[srcSlot] = displaced;
                                                                st->refreshPolicySlot(srcSlot);
                                                                st->refreshPolicySlot(i);
                                                                st->setStatus("Swapped " + incoming.name + " <-> " + displaced.name);
                                                            } else {
                                                                // Displaced card doesn't fit source slot -> return it to deck below
                                                                st->policyDeck.push_back(displaced);
                                                                st->slottedCards[i] = incoming;
                                                                st->slottedCards[srcSlot].reset();
                                                                st->refreshPolicySlot(srcSlot);
                                                                st->refreshPolicySlot(i);
                                                                st->refreshPolicyDeck();
                                                                st->setStatus("Equipped " + incoming.name + " (returned " + displaced.name + " to deck)");
                                                            }
                                                        }
                                                    }
                                                }
                                            });
                                        st->policySlotZones[i] = dz;

                                        // Colored top accent bar inside slot
                                        pw.entity().set(flecs::Parent{dz})
                                            .set<Transform2D>({.position = {8.f, 2.f}, .positionZ = 3u})
                                            .add<Transform2DGpu>()
                                            .set(UIPanel{
                                                .size = {slotW - 16.f, 3.f},
                                                .useThemeSurface = false,
                                                .surface = UISurface{
                                                    .fill = slotInfos[i].col,
                                                    .border = {0.f, 0.f, 0.f, 0.f},
                                                    .glow = {0.f, 0.f, 0.f, 0.f},
                                                    .cornerRadius = 2.f,
                                                    .borderWidth = 0.f
                                                },
                                                .blockPointer = false
                                            });

                                        pw.entity().set(flecs::Parent{dz})
                                            .set<Transform2D>({.position = {10.f, 9.f}, .positionZ = 4u})
                                            .add<Transform2DGpu>()
                                            .set(UILabel{.text = slotInfos[i].title, .fontSize = 11.f, .color = slotInfos[i].col});

                                        st->policySlotEmptyHints[i] = pw.entity().set(flecs::Parent{dz})
                                            .set<Transform2D>({.position = {10.f, 68.f}, .positionZ = 4u})
                                            .add<Transform2DGpu>()
                                            .set(UILabel{
                                                .text = st->policySlotEmptyTexts[i],
                                                .fontSize = 12.f,
                                                .color = Lu::UI::srgb(0.46f, 0.54f, 0.64f, 0.85f),
                                                .maxWidth = slotW - 20.f
                                            });

                                        st->refreshPolicySlot(i);
                                    }

                                    pw.entity().set(flecs::Parent{page})
                                        .set<Transform2D>({.position = {10.f, 188.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = "AVAILABLE POLICY CARD DECK (Horizontal Scroll  |  Drop Slotted Cards Here to Unequip)", .fontSize = 12.f, .color = Lu::UI::srgb(0.76f, 0.72f, 0.62f, 1.f)});

                                    const glm::vec2 deckSize{std::max(300.f, pSz.x - 20.f), 146.f};
                                    auto deckZone = pw.entity().set(flecs::Parent{page})
                                        .set<Transform2D>({.position = {10.f, 210.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UIDropZone{
                                            .mesh = quad,
                                            .meshPipeline = surfPipe,
                                            .color = Lu::UI::srgb(0.04f, 0.06f, 0.10f, 0.65f),
                                            .hoverColor = Lu::UI::srgb(0.09f, 0.20f, 0.24f, 0.85f),
                                            .rejectColor = {0.f, 0.f, 0.f, -1.f},
                                            .meshParams = {10.f, 0.f, 0.15f, 0.f},
                                            .hoverMeshParams = {10.f, 0.f, 0.35f, 0.15f},
                                            .size = deckSize,
                                            .acceptMask = 7u,
                                            .canAccept = [](flecs::entity, flecs::entity dragged) {
                                                const auto* p = dragged.try_get<PolicyCardPayload>();
                                                return p != nullptr && p->fromSlot;
                                            },
                                            .onDrop = [st](flecs::entity, flecs::entity dragged) {
                                                const auto* p = dragged.try_get<PolicyCardPayload>();
                                                if (!p || !p->fromSlot || p->index >= 4u) return;
                                                if (!st->slottedCards[p->index].has_value()) return;
                                                const PolicyCard removed = *st->slottedCards[p->index];
                                                st->policyDeck.push_back(removed);
                                                st->slottedCards[p->index].reset();
                                                st->refreshPolicySlot(p->index);
                                                st->refreshPolicyDeck();
                                                st->setStatus("Unequipped Policy: " + removed.name + " (returned to deck)");
                                            }
                                        });

                                    st->policyDeckList = pw.entity().set(flecs::Parent{deckZone})
                                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UIScrollList{
                                            .size = deckSize,
                                            .itemCount = static_cast<uint32_t>(st->policyDeck.size()),
                                            .itemHeight = 102.f,
                                            .spacing = 12.f,
                                            .padding = 10.f,
                                            .autoMeasureRows = false,
                                            .scrollbar = true,
                                            .createItem = [st](flecs::entity slot, uint32_t idx, glm::vec2 sz) {
                                                if (idx >= st->policyDeck.size()) return;
                                                StrategyState::spawnPolicyCard(
                                                    slot.world(), slot, {0.f, 0.f}, sz, 2u,
                                                    st->policyDeck[idx], false, idx);
                                            },
                                            .direction = UIScrollDirection::Horizontal,
                                            .itemWidth = 180.f,
                                            .virtualized = true
                                        });
                                }
                            }
                        }
                    });
            },
            .createFooter = [st](flecs::entity footerSlot, glm::vec2) {
                st->statusLabel = footerSlot.world().entity().set(flecs::Parent{footerSlot})
                    .set<Transform2D>({.position = {4.f, 7.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UILabel{
                        .text = "Ready  |  Keys 1-4: Switch Theme  |  Hover top yields 0.7s to Lock Nested Tooltips",
                        .fontSize = 12.f,
                        .color = Lu::UI::srgb(0.76f, 0.74f, 0.66f, 1.f)
                    });
            }
        });

    // =========================================================================
    // 7. ERA-BANDED TECH TREE OVERLAY WINDOW (UITechTree)
    // =========================================================================
    st->techWindow = world.entity("TechTreeWindow")
        .set<Transform2D>({.position = {220.f, 120.f}, .positionZ = Lu::UI::Layer::Window + 400u})
        .add<Transform2DGpu>()
        .set(UIWindow{
            .title = "TECHNOLOGY TREE  -  AGES OF DISCOVERY",
            .subtitle = "Pan / Zoom  |  Click: Queue Chain  |  Right-Click: Dequeue",
            .titleIconKind = Lu::UI::IconKind::Star,
            .size = {1080.f, 540.f},
            .minSize = {680.f, 360.f},
            .footerHeight = 36.f,
            .closable = true,
            .collapsible = false,
            .visible = false,
            .createContent = [st](flecs::entity contentSlot, glm::vec2 contentSize) {
                auto cfg = buildTechTreeConfig(st);
                cfg.size = contentSize;
                st->techTree = contentSlot.world().entity("ImperialTechTree")
                    .set(flecs::Parent{contentSlot})
                    .set<Transform2D>({.positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set<UIFillParent>({})
                    .set(std::move(cfg));
            },
            .createFooter = [st](flecs::entity footerSlot, glm::vec2) {
                flecs::world fw = footerSlot.world();
                fw.entity().set(flecs::Parent{footerSlot})
                    .set<Transform2D>({.position = {4.f, 4.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UIButton{
                        .text = "Trigger Eureka (+40%)",
                        .fontSize = 12.f,
                        .useStyle = true,
                        .variant = UIButtonVariant::Secondary,
                        .size = {164.f, 26.f},
                        .onClicked = [st](flecs::entity) {
                            if (const auto* ts = st->techTree.try_get<UITechTreeState>()) {
                                if (!ts->researchQueue.empty()) {
                                    const uint32_t activeId = ts->researchQueue.front();
                                    if (Lu::UI::TechTree::triggerBoost(st->techTree, activeId)) {
                                        st->setStatus("Eureka Boost triggered (+40% progress) on active Tech!");
                                    }
                                }
                            }
                        }
                    });
                fw.entity().set(flecs::Parent{footerSlot})
                    .set<Transform2D>({.position = {178.f, 4.f}, .positionZ = 2u})
                    .add<Transform2DGpu>()
                    .set(UIButton{
                        .text = "Advance +1 Turn Research",
                        .fontSize = 12.f,
                        .useStyle = true,
                        .variant = UIButtonVariant::Primary,
                        .size = {184.f, 26.f},
                        .onClicked = [st](flecs::entity) {
                            Lu::UI::TechTree::advanceResearch(st->techTree, st->sciencePerTurn);
                        }
                    });
            }
        });

    // =========================================================================
    // 8. BOTTOM-RIGHT NEXT-TURN ACTION WHEEL + CIRCULAR STRATEGY ALERT BADGES
    // =========================================================================
    st->toastStack = world.entity("StrategyToastStack")
        .set<Transform2D>({.positionZ = Lu::UI::Layer::Toast})
        .add<Transform2DGpu>()
        .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-24.f, -138.f}, .size = {320.f, 10.f}})
        .set(UIToastStack{.width = 300.f, .badgeDiameter = 48.f, .badgePillWidth = 228.f, .growUpward = true, .maxVisible = 5u});

    auto nextTurnBtn = world.entity("NextTurnButton")
        .set<Transform2D>({.positionZ = Lu::UI::Layer::HUD + 30u})
        .add<Transform2DGpu>()
        .set(UIAnchor{.preset = UIAnchorPreset::BottomRight, .offset = {-114.f, -114.f}, .size = {96.f, 96.f}})
        .set(UIButton{
            .text = "NEXT\nTURN",
            .fontSize = 13.f,
            .useStyle = true,
            .variant = UIButtonVariant::Primary,
            .clickShape = ClickShape::Circle,
            .size = {96.f, 96.f},
            .onClicked = [st](flecs::entity) {
                st->turn++;
                st->treasury += st->goldPerTurn;
                st->eraProgress = std::fmod(st->eraProgress + 0.04f, 1.0f);
                if (st->nextTurnWheel.is_alive()) {
                    if (auto* rg = st->nextTurnWheel.try_get_mut<UIRadialGauge>()) {
                        rg->value = st->eraProgress;
                    }
                }
                // Advance active tech
                if (st->techTree.is_alive()) {
                    Lu::UI::TechTree::advanceResearch(st->techTree, st->sciencePerTurn);
                }
                // Advance active city production
                if (!st->prodQueue.empty()) {
                    st->prodQueue.front().progress += 36.f;
                    if (st->prodQueue.front().progress >= st->prodQueue.front().cost) {
                        const std::string doneName = st->prodQueue.front().name;
                        st->prodQueue.erase(st->prodQueue.begin());
                        Lu::UI::pushToast(st->toastStack, UIToastDef{
                            .style = UIToastStyle::StrategyBadge,
                            .severity = UIToastSeverity::Info,
                            .title = "Roma Built: " + doneName,
                            .body = "Click to open City Production",
                            .iconKind = Lu::UI::IconKind::Gear,
                            .duration = 0.f,
                            .onClick = [st]() { Lu::UI::openDrawer(st->prodDrawer); }
                        });
                    }
                    st->refreshProdQueueList();
                }
                st->refreshTopBar();
                st->setStatus("Turn " + std::to_string(st->turn) + " begun  |  +" + std::to_string(static_cast<int>(st->goldPerTurn)) + " Gold, +" + std::to_string(static_cast<int>(st->sciencePerTurn)) + " Science");
            }
        });

    st->nextTurnWheel = world.entity("NextTurnRing")
        .set(flecs::Parent{nextTurnBtn})
        .set<Transform2D>({.position = {-6.f, -6.f}, .positionZ = 6u})
        .add<Transform2DGpu>()
        .set(UIRadialGauge{
            .mode = UIRadialMode::Ring,
            .value = st->eraProgress,
            .size = {108.f, 108.f},
            .thickness = 6.f,
            .showBack = false,
            .showFrame = false
        });

    // Seed two initial Civ VI-style circular strategy alert badges
    Lu::UI::pushToast(st->toastStack, UIToastDef{
        .style = UIToastStyle::StrategyBadge,
        .severity = UIToastSeverity::Warning,
        .title = "Choose Technology",
        .body = "Click to open Tech Tree  |  Right-click dismiss",
        .iconKind = Lu::UI::IconKind::Star,
        .duration = 0.f,
        .onClick = [st]() {
            if (st->techWindow.is_alive()) {
                if (auto* w = st->techWindow.try_get_mut<UIWindow>()) w->visible = true;
            }
        }
    });
    Lu::UI::pushToast(st->toastStack, UIToastDef{
        .style = UIToastStyle::StrategyBadge,
        .severity = UIToastSeverity::Info,
        .title = "Diplomacy Proposal",
        .body = "Augustus awaits in Diplomacy Drawer",
        .iconKind = Lu::UI::IconKind::Gear,
        .duration = 0.f,
        .onClick = [st]() { Lu::UI::openDrawer(st->diploDrawer); }
    });

    // Live 1-4 Theme Switcher
    world.system<const InputState>("Theme Hotkeys 28.2")
        .each([st](flecs::iter& it, size_t, const InputState& input) {
            flecs::world w = it.world();
            if (const auto* ctx = w.try_get<UIInputContext>(); ctx && ctx->keyboardCapturedByUI) return;
            if (input.wasKeyPressedThisFrame(Lu::KeyCode::key1)) { Lu::UI::setTheme(w, Lu::UI::Themes::ImperialGold());   st->setStatus("Theme: ImperialGold (4X Strategy)"); }
            if (input.wasKeyPressedThisFrame(Lu::KeyCode::key2)) { Lu::UI::setTheme(w, Lu::UI::Themes::ArcaneObsidian()); st->setStatus("Theme: ArcaneObsidian (Modern Fantasy)"); }
            if (input.wasKeyPressedThisFrame(Lu::KeyCode::key3)) { Lu::UI::setTheme(w, Lu::UI::Themes::GrimIron());       st->setStatus("Theme: GrimIron (Dark ARPG)"); }
            if (input.wasKeyPressedThisFrame(Lu::KeyCode::key4)) { Lu::UI::setTheme(w, Lu::UI::Themes::TacticalSlate());  st->setStatus("Theme: TacticalSlate (Sci-Fi Telemetry)"); }
        });
    }
};

} // namespace Demo28_2

int main() {
    Lu::App("LuEngine UI Phase 7.2 - AAA 4X Grand Strategy Command Showcase", false, 1600, 920)
        .useDefaultUI(Demo28_2::findFont(), Lu::UI::Themes::ImperialGold())
        .importModule<Demo28_2::Phase72GrandStrategyShowcase>()
        .run();
    return 0;
}
