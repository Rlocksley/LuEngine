#pragma once

#include "StrategyCore.hpp"
#include "StrategyCamera.hpp"
#include "StrategyUnits.hpp"
#include "StrategyBuildings.hpp"
#include "StrategyEconomy.hpp"
#include "StrategyCombat.hpp"

#include "UITheme.hpp"
#include "UIWindow.hpp"
#include "UIWindowModule.hpp"
#include "UITabContainer.hpp"
#include "UITable.hpp"
#include "UITreeView.hpp"
#include "UITechTree.hpp"
#include "UISplitPane.hpp"
#include "UIScrollList.hpp"
#include "UIDragDrop.hpp"
#include "UIButton.hpp"
#include "UILabel.hpp"
#include "UIPanel.hpp"
#include "UITextInput.hpp"
#include "UITooltip.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Strategy {

inline std::string toLowerStr(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) out.push_back(static_cast<char>(std::tolower(c)));
    return out;
}

struct EmpireLedgerRow {
    flecs::entity entity{};
    std::string   name{};
    std::string   category{};
    int32_t       hpVal{0};
    int32_t       maxHpVal{0};
    std::string   status{};
    glm::vec3     worldPos{0.f};
};

struct PolicyCardDef {
    uint32_t    id{0u};
    std::string name{};
    std::string effect{};
    uint32_t    groupMask{1u}; // 1=MIL, 2=ECO, 4=WILDCARD
    std::string tag{};
    glm::vec4   color{1.f};
};

struct PolicyDragPayload {
    bool          fromSlot{false};
    uint32_t      index{0u};
    PolicyCardDef card{};
};

struct CodexEntry {
    uint32_t    id{0u};
    std::string title{};
    std::string category{};
    std::string summary{};
    std::string stats{};
};

struct ProgressionState {
    flecs::entity techWindow{};
    flecs::entity techTree{};
    flecs::entity empireWindow{};
    flecs::entity ledgerTable{};
    flecs::entity policyDeckList{};
    flecs::entity policySummaryLabel{};

    std::unordered_set<uint32_t> completedTechs{};
    float                        researchFeedTimer{0.0f};
    float                        ledgerRefreshTimer{0.0f};

    // Live Empire Ledger
    std::vector<EmpireLedgerRow> allRows{};
    std::vector<uint32_t>        filteredIdx{};
    std::string                  ledgerFilter{};
    int32_t                      sortCol{1};
    bool                         sortAsc{true};

    // Royal Policy Cards (3 slots: Military, Economy, Wildcard)
    std::vector<PolicyCardDef>               deck{};
    std::array<std::optional<PolicyCardDef>, 3> slots{};
    std::array<uint32_t, 3>                  slotMasks{1u, 2u, 7u};
    std::array<std::string, 3>               slotEmptyHints{"[Drop Military]", "[Drop Economy]", "[Drop Wildcard]"};
    std::array<flecs::entity, 3>             slotZones{};
    std::array<flecs::entity, 3>             slotCardEnts{};
    std::array<flecs::entity, 3>             slotHintLabels{};

    // Field Codex
    std::unordered_map<uint32_t, CodexEntry> codex{};
    flecs::entity                            codexTitle{};
    flecs::entity                            codexCat{};
    flecs::entity                            codexSummary{};
    flecs::entity                            codexStats{};

    void recomputeModifiers(flecs::world w) {
        auto* gs = w.try_get_mut<StrategyGameState>();
        if (!gs) return;

        FactionModifiers m{};
        // Tech bonuses
        if (completedTechs.count(1))  m.woodGatherMult         += 0.25f; // Forestry
        if (completedTechs.count(2))  m.buildingHpMult         += 0.30f; // Masonry
        if (completedTechs.count(3))  m.footmanDmgMult         += 0.20f; // Bronze Arms
        if (completedTechs.count(4))  m.goldTaxMult            += 0.30f; // Guild Charter
        if (completedTechs.count(5)) { m.marksmanDmgMult += 0.20f; m.marksmanRangeBonus += 2.5f; } // Fletching
        if (completedTechs.count(6))  m.unitSpeedMult          += 0.15f; // Stone Roads
        if (completedTechs.count(8)) { m.rallyRadiusBonus += 6.0f; m.rallyHeals = true; } // Royal Guard
        if (completedTechs.count(9))  m.siegeDmgMult           += 0.60f; // Siege Engineering
        if (completedTechs.count(10)) m.imperialWonderUnlocked  = true;  // Imperial Wonder

        // Slotted Policy Card bonuses
        for (const auto& s : slots) {
            if (!s.has_value()) continue;
            switch (s->id) {
                case 1: m.footmanDmgMult  += 0.15f; break; // Agoge
                case 2: m.unitSpeedMult   += 0.15f; break; // Forced March
                case 3: m.goldTaxMult     += 0.25f; break; // Taxation
                case 4: m.woodGatherMult  += 0.20f; break; // Timber Guild
                case 5: m.buildingHpMult  += 0.20f; break; // Fortified Bastion
                case 6: m.scienceMult     += 0.50f; break; // Rationalism
                default: break;
            }
        }

        gs->playerMods = m;

        // Update Era name based on highest completed tech
        if (completedTechs.count(8) || completedTechs.count(9) || completedTechs.count(10)) {
            gs->currentAgeName = "DOMINION";
        } else if (completedTechs.count(6) || completedTechs.count(7)) {
            gs->currentAgeName = "CITADEL";
        } else {
            gs->currentAgeName = "SETTLEMENT";
        }

        if (policySummaryLabel.is_alive()) {
            char buf[256];
            std::snprintf(buf, sizeof(buf),
                          "Active Multipliers  |  Wood: %.0f%%  |  Gold: %.0f%%  |  Sci: %.0f%%  |  Foot Dmg: %.0f%%  |  Speed: %.0f%%",
                          m.woodGatherMult * 100.f, m.goldTaxMult * 100.f, m.scienceMult * 100.f,
                          m.footmanDmgMult * 100.f, m.unitSpeedMult * 100.f);
            if (auto* l = policySummaryLabel.try_get_mut<Lu::Component::UILabel>()) l->text = buf;
        }
    }

    void rebuildLedgerFilterAndSort() {
        const std::string q = toLowerStr(ledgerFilter);
        filteredIdx.clear();
        filteredIdx.reserve(allRows.size());
        for (uint32_t i = 0; i < static_cast<uint32_t>(allRows.size()); ++i) {
            const auto& r = allRows[i];
            if (!q.empty()) {
                if (toLowerStr(r.name).find(q) == std::string::npos &&
                    toLowerStr(r.category).find(q) == std::string::npos &&
                    toLowerStr(r.status).find(q) == std::string::npos) {
                    continue;
                }
            }
            filteredIdx.push_back(i);
        }

        const int32_t col = sortCol;
        const bool asc    = sortAsc;
        std::sort(filteredIdx.begin(), filteredIdx.end(), [&](uint32_t a, uint32_t b) {
            const auto& ra = allRows[a];
            const auto& rb = allRows[b];
            bool less = false;
            switch (col) {
                case 0: less = ra.name < rb.name; break;
                case 1: less = ra.category < rb.category; break;
                case 2: less = ra.hpVal < rb.hpVal; break;
                case 3: less = ra.status < rb.status; break;
                default: less = ra.name < rb.name; break;
            }
            return asc ? less : !less;
        });

        if (ledgerTable.is_alive()) {
            if (auto* tbl = ledgerTable.try_get_mut<Lu::Component::UITable>()) {
                tbl->rowCount   = static_cast<uint32_t>(filteredIdx.size());
                tbl->footerText = "Showing " + std::to_string(filteredIdx.size()) + " of " +
                                  std::to_string(allRows.size()) + " live Player Units & Structures (Click row to focus)";
                tbl->dataVersion++;
            }
        }
    }

    void refreshLiveLedger(flecs::world w) {
        allRows.clear();
        w.each([&](flecs::entity e, const StrategyUnit& su, const Lu::Component::Transform& tr) {
            if (su.faction != Faction::Player || su.hp <= 0.f) return;
            std::string st = e.has<Lu::Component::NavMoving>() ? "Marching" : "Idle";
            if (const auto* cc = e.try_get<CombatComponent>(); cc && cc->targetEntity.is_alive()) st = "In Combat";
            else if (const auto* wc = e.try_get<WorkerComponent>()) {
                if (wc->job == WorkerJob::Gather)    st = std::string("Gathering ") + resourceTypeName(wc->lastResourceType);
                if (wc->job == WorkerJob::Construct) st = "Constructing";
            }
            allRows.push_back({
                e,
                std::string(archetypeName(su.archetype)) + " #" + std::to_string(su.unitId),
                su.archetype == UnitArchetype::Villager ? "Worker" : "Military",
                static_cast<int32_t>(su.hp),
                static_cast<int32_t>(su.maxHp),
                st,
                tr.position
            });
        });
        w.each([&](flecs::entity e, const PlacedBuilding& pb) {
            if (pb.faction != Faction::Player || pb.hp <= 0.f) return;
            std::string st = pb.underConstruction
                ? ("Building " + std::to_string(static_cast<int>(pb.buildProgress * 100.f)) + "%")
                : "Active";
            if (const auto* pq = e.try_get<ProductionQueue>(); pq && !pq->queue.empty()) {
                st = "Training (" + std::to_string(pq->queue.size()) + ")";
            }
            allRows.push_back({
                e,
                buildingTypeName(pb.type),
                "Structure",
                static_cast<int32_t>(pb.hp),
                static_cast<int32_t>(pb.maxHp),
                st,
                pb.basePosition
            });
        });
        rebuildLedgerFilterAndSort();
    }

    static flecs::entity spawnPolicyCardEntity(
        flecs::world w, flecs::entity parent, glm::vec2 pos, glm::vec2 sz, uint32_t z,
        const PolicyCardDef& card, bool fromSlot, uint32_t idx)
    {
        using namespace Lu::Component;
        auto e = w.entity().set(flecs::Parent{parent})
            .set<Transform2D>({.position = pos, .positionZ = z})
            .add<Transform2DGpu>()
            .set(UIButton{
                .text        = card.name + "\n" + card.effect,
                .fontSize    = 11.5f,
                .borderColor = card.color,
                .maxWidth    = sz.x - 14.f,
                .useStyle    = true,
                .variant     = UIButtonVariant::Secondary,
                .badgeText   = card.tag,
                .badgeColor  = card.color,
                .size        = sz
            })
            .set(UIDraggable{
                .size       = sz,
                .mode       = UIDragMode::Ghost,
                .group      = card.groupMask,
                .ghostAlpha = 1.0f,
                .ghostScale = {1.03f, 1.03f}
            })
            .set(PolicyDragPayload{.fromSlot = fromSlot, .index = idx, .card = card});
        e.set<UITooltip>({
            .title       = card.name + " [" + card.tag + "]",
            .subtitle    = fromSlot ? "Active Royal Policy" : "Available Policy Card",
            .body        = card.effect + "\n\nDrag into a matching slot (or Wildcard slot) to activate immediately.",
            .accentColor = card.color,
            .maxWidth    = 240.f,
            .delay       = 0.16f
        });
        return e;
    }

    void refreshPolicySlot(size_t idx) {
        if (idx >= 3u) return;
        if (slotCardEnts[idx].id() != 0 && slotCardEnts[idx].is_alive()) {
            slotCardEnts[idx].destruct();
        }
        slotCardEnts[idx] = flecs::entity{};

        const bool hasCard = slots[idx].has_value();
        if (slotHintLabels[idx].is_alive()) {
            if (auto* l = slotHintLabels[idx].try_get_mut<Lu::Component::UILabel>()) {
                l->text = hasCard ? "" : slotEmptyHints[idx];
            }
        }
        if (hasCard && slotZones[idx].is_alive()) {
            slotCardEnts[idx] = spawnPolicyCardEntity(
                slotZones[idx].world(), slotZones[idx], {10.f, 28.f}, {204.f, 88.f}, 5u,
                *slots[idx], true, static_cast<uint32_t>(idx));
        }
    }

    void refreshPolicyDeck() {
        if (!policyDeckList.is_alive()) return;
        if (auto* sl = policyDeckList.try_get_mut<Lu::Component::UIScrollList>()) {
            sl->itemCount = static_cast<uint32_t>(deck.size());
            sl->dataVersion++;
        }
    }

    void selectCodexEntry(uint32_t id) {
        auto it = codex.find(id);
        if (it == codex.end()) return;
        const auto& c = it->second;
        if (codexTitle.is_alive())   if (auto* l = codexTitle.try_get_mut<Lu::Component::UILabel>())   l->text = c.title;
        if (codexCat.is_alive())     if (auto* l = codexCat.try_get_mut<Lu::Component::UILabel>())     l->text = c.category;
        if (codexSummary.is_alive()) if (auto* l = codexSummary.try_get_mut<Lu::Component::UILabel>()) l->text = c.summary;
        if (codexStats.is_alive())   if (auto* l = codexStats.try_get_mut<Lu::Component::UILabel>())   l->text = c.stats;
    }
};

struct StrategyProgressionModule {
    explicit StrategyProgressionModule(flecs::world& world) {
        using namespace Lu::Component;

        auto st = std::make_shared<ProgressionState>();

        // ---------------------------------------------------------------------
        // 1. Seed Royal Policy Deck & Field Codex Entries
        // ---------------------------------------------------------------------
        st->deck = {
            {1, "Agoge",             "+15% Footman Attack Damage",     1u, "MIL", Lu::UI::srgb(0.88f, 0.28f, 0.30f, 1.f)},
            {2, "Forced March",      "+15% All Unit Move Speed",       1u, "MIL", Lu::UI::srgb(0.88f, 0.28f, 0.30f, 1.f)},
            {3, "Royal Taxation",    "+25% Cottage Gold Income",       2u, "ECO", Lu::UI::srgb(0.94f, 0.76f, 0.24f, 1.f)},
            {4, "Timber Guild",      "+20% Wood Gather Yield",         2u, "ECO", Lu::UI::srgb(0.32f, 0.80f, 0.44f, 1.f)},
            {5, "Fortified Bastion", "+20% Structure Armor/HP",        1u, "MIL", Lu::UI::srgb(0.42f, 0.68f, 0.96f, 1.f)},
            {6, "Rationalism",       "+50% Science Generation",        2u, "ECO", Lu::UI::srgb(0.28f, 0.82f, 0.98f, 1.f)}
        };

        st->codex[101] = {101, "Villager", "UNITS",
            "Backbone of the settlement. Harvests Wood, Stone, Gold, and Food using WorkerAI HFSM, and constructs or repairs structures.",
            "HP: 60  |  Speed: 4.6  |  Cost: 50 Food  |  Trained at: Town Hall"};
        st->codex[102] = {102, "Footman", "UNITS",
            "Disciplined frontline melee infantry with steel armor and high durability. Excels at engaging Marksmen and sieging structures.",
            "HP: 120  |  ATK: 16  |  Range: 1.9m  |  Cost: 60F 30G  |  Trained at: Barracks"};
        st->codex[103] = {103, "Marksman", "UNITS",
            "Long-range infantry firing high-velocity bolts. Keep behind Footmen to shred approaching raiders from afar.",
            "HP: 80  |  ATK: 14  |  Range: 12.5m  |  Cost: 50W 40G 40F  |  Trained at: Barracks"};
        st->codex[104] = {104, "Royal Commander", "UNITS",
            "Your faction's King. High HP, heavy sword strikes, and the active Royal Rally Aura (F) granting +25% damage and +20% speed.",
            "HP: 280  |  ATK: 28  |  Aura: 14m (8s)  |  Cost: 150F 150G  |  Trained at: Town Hall"};
        st->codex[201] = {201, "Town Hall", "STRUCTURES",
            "Central keep, universal resource drop-off, passive Science generator, and Villager/Commander training hall. Protect it at all costs!",
            "HP: 800  |  Pop: +6  |  Cost: 200W 150S"};
        st->codex[202] = {202, "Watchtower", "STRUCTURES",
            "Fortified stone tower that automatically fires glowing bolts at hostile units within 16.5m. Collapses into physics debris if razed.",
            "HP: 400  |  ATK: 22  |  Range: 16.5m  |  Cost: 60W 100S"};
        st->codex[301] = {301, "Eurekas & Ages", "MECHANICS",
            "Completing real battlefield milestones (building Cottages, training soldiers, razing enemy towers) triggers +40% instant Tech Boosts.",
            "Ages: Settlement -> Citadel -> Dominion  |  Victory: Destroy Enemy Keep or Complete Wonder"};

        // ---------------------------------------------------------------------
        // 2. TECH TREE WINDOW (UITechTree with 3 Ages, 10 Techs & Eurekas)
        // ---------------------------------------------------------------------
        st->techWindow = world.entity("StrategyTechWindow")
            .set<Transform2D>({.position = {140.f, 72.f}, .positionZ = Lu::UI::Layer::Window})
            .add<Transform2DGpu>()
            .set(UIWindow{
                .title          = "ROYAL RESEARCH & AGES",
                .subtitle       = "Science automatically advances your active research queue",
                .size           = {1100.f, 540.f},
                .minSize        = {820.f, 440.f},
                .contentPadding = {10.f, 10.f},
                .visible        = false,
                .createContent  = [st](flecs::entity slot, glm::vec2 sz) {
                    flecs::world w = slot.world();
                    using Lu::UI::IconKind::Star;
                    using Lu::UI::IconKind::Gear;
                    using Lu::UI::IconKind::Plus;
                    using Lu::UI::IconKind::Search;
                    using Lu::UI::IconKind::Lock;

                    UITechTree cfg{};
                    cfg.size         = sz;
                    cfg.yieldPerTurn = 6.0f;
                    cfg.yieldName    = "Science";
                    cfg.boostLabel   = "EUREKA";
                    cfg.eras = {
                        {.name = "SETTLEMENT AGE", .startColumn = 0u, .columnCount = 2u, .accentColor = Lu::UI::srgb(0.86f, 0.70f, 0.30f, 1.f)},
                        {.name = "CITADEL AGE",    .startColumn = 2u, .columnCount = 2u, .accentColor = Lu::UI::srgb(0.28f, 0.78f, 0.94f, 1.f)},
                        {.name = "DOMINION AGE",   .startColumn = 4u, .columnCount = 1u, .accentColor = Lu::UI::srgb(0.76f, 0.44f, 0.96f, 1.f)}
                    };
                    cfg.nodes = {
                        {.id = 1,  .name = "Forestry",          .subtitle = "+25% Wood Gather",       .boostText = "Eureka: Gather 100 resources (+40%)",   .description = "Improved axes and logging saws boost all Wood deposits by +25%.",            .iconKind = Plus,   .column = 0, .row = 0, .cost = 25.f,  .progress = 0.f},
                        {.id = 2,  .name = "Masonry",           .subtitle = "+30% Building HP",       .boostText = "Eureka: Construct 1 structure (+40%)",  .description = "Reinforced stone mortar increases all future structure HP by +30%.",         .iconKind = Gear,   .column = 0, .row = 1, .cost = 28.f,  .progress = 0.f},
                        {.id = 3,  .name = "Bronze Arms",       .subtitle = "+20% Footman Dmg",       .boostText = "Eureka: Train 1 unit (+40%)",           .description = "Forged bronze blades sharpen Footman melee strikes by +20%.",                .iconKind = Star,   .column = 0, .row = 2, .cost = 25.f,  .progress = 0.f},
                        {.id = 4,  .name = "Guild Charter",     .subtitle = "+30% Cottage Gold",      .boostText = "Eureka: Own 2 Cottages (+40%)",         .description = "Merchant charters increase passive Gold tax from every Cottage by +30%.",    .iconKind = Plus,   .column = 1, .row = 0, .cost = 45.f,  .progress = 0.f, .prerequisites = {1}},
                        {.id = 5,  .name = "Fletching",         .subtitle = "+20% Marksman & +2.5m",  .boostText = "Eureka: Defeat 1 enemy unit (+40%)",    .description = "Balanced bolts increase Marksman damage by +20% and range by +2.5m.",       .iconKind = Search, .column = 1, .row = 1, .cost = 50.f,  .progress = 0.f, .prerequisites = {2, 3}},
                        {.id = 6,  .name = "Stone Roads",       .subtitle = "+15% Unit Speed",        .boostText = "Eureka: Build 2 Roads (+40%)",          .description = "Paved supply routes accelerate all friendly units by +15%.",                 .iconKind = Gear,   .column = 2, .row = 0, .cost = 70.f,  .progress = 0.f, .prerequisites = {4}},
                        {.id = 7,  .name = "Heavy Plate",       .subtitle = "+25% Infantry Max HP",   .boostText = "Eureka: Defeat 3 enemy units (+40%)",   .description = "Full steel cuirasses fortify Footmen and Commanders in melee.",              .iconKind = Star,   .column = 2, .row = 1, .cost = 75.f,  .progress = 0.f, .prerequisites = {5}},
                        {.id = 8,  .name = "Royal Guard",       .subtitle = "Rally +6m & Heals",      .boostText = "Eureka: Use Rally Aura (F) (+40%)",     .description = "Commander's Royal Rally expands by +6m and restores +25 HP to allies.",     .iconKind = Star,   .column = 3, .row = 0, .cost = 100.f, .progress = 0.f, .prerequisites = {6, 7}},
                        {.id = 9,  .name = "Siege Eng.",        .subtitle = "+60% Siege Damage",      .boostText = "Eureka: Raze 1 enemy building (+40%)",  .description = "Sapping tactics deal +60% bonus damage against enemy structures.",           .iconKind = Gear,   .column = 3, .row = 1, .cost = 105.f, .progress = 0.f, .prerequisites = {7}},
                        {.id = 10, .name = "Imperial Wonder",   .subtitle = "Dominion Victory Path",  .boostText = "Eureka: Reach 120 Science (+40%)",      .description = "Crowning architectural achievement unlocking the Dominion Victory!",           .iconKind = Lock,   .column = 4, .row = 0, .cost = 150.f, .progress = 0.f, .prerequisites = {8, 9}}
                    };
                    cfg.initialQueue = {1, 4, 6};
                    cfg.onTechCompleted = [st](flecs::entity treeEnt, uint32_t techId) {
                        flecs::world cw = treeEnt.world();
                        st->completedTechs.insert(techId);
                        st->recomputeModifiers(cw);

                        std::string techName = "Technology #" + std::to_string(techId);
                        if (const auto* t = treeEnt.try_get<UITechTree>()) {
                            for (const auto& n : t->nodes) if (n.id == techId) { techName = n.name; break; }
                        }
                        // Apply Heavy Plate HP bonus to existing Player military units immediately
                        if (techId == 7u) {
                            cw.each([](flecs::entity, StrategyUnit& su) {
                                if (su.faction == Faction::Player && su.archetype != UnitArchetype::Villager) {
                                    su.maxHp *= 1.25f;
                                    su.hp    = std::min(su.maxHp, su.hp * 1.25f);
                                }
                            });
                        }
                        if (auto* gs = cw.try_get_mut<StrategyGameState>()) {
                            gs->pushAlert("Tech Complete: " + techName, "Empire bonuses updated!", kPlayerBasePos, false, 1u);
                        }
                    };

                    st->techTree = w.entity("StrategyTechTreeWidget")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set<UIFillParent>({})
                        .set(std::move(cfg));
                }
            });

        // ---------------------------------------------------------------------
        // 3. EMPIRE COMMAND WINDOW (UITabContainer: Ledger, Policies, Codex)
        // ---------------------------------------------------------------------
        st->empireWindow = world.entity("StrategyEmpireWindow")
            .set<Transform2D>({.position = {190.f, 88.f}, .positionZ = Lu::UI::Layer::Window + 4u})
            .add<Transform2DGpu>()
            .set(UIWindow{
                .title          = "EMPIRE COMMAND SUITE",
                .subtitle       = "Live Empire Ledger  |  Royal Policy Cards  |  Field Codex",
                .size           = {960.f, 520.f},
                .minSize        = {760.f, 440.f},
                .contentPadding = {10.f, 10.f},
                .visible        = false,
                .createContent  = [st](flecs::entity slot, glm::vec2 sz) {
                    flecs::world w = slot.world();

                    UITabContainer tabs{};
                    tabs.size = sz;
                    tabs.tabs = {
                        // TAB 1: LIVE EMPIRE LEDGER
                        UITabDef{
                            .title = "Empire Ledger",
                            .createContent = [st](flecs::entity page, glm::vec2 psz) {
                                flecs::world pw = page.world();

                                pw.entity("LedgerSearchInput")
                                    .set(flecs::Parent{page})
                                    .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 3u})
                                    .add<Transform2DGpu>()
                                    .set(UITextInput{
                                        .placeholder     = "Filter units & buildings...",
                                        .showSearchIcon  = true,
                                        .showClearButton = true,
                                        .fontSize        = 12.f,
                                        .size            = {280.f, 30.f},
                                        .onChanged       = [st](flecs::entity, const std::string& q) {
                                            st->ledgerFilter = q;
                                            st->rebuildLedgerFilterAndSort();
                                        }
                                    });

                                UITable tbl{};
                                tbl.size         = {psz.x, psz.y - 38.f};
                                tbl.headerHeight = 30.f;
                                tbl.rowHeight    = 28.f;
                                tbl.footerHeight = 26.f;
                                tbl.columns = {
                                    {.title = "Entity",   .width = 210.f, .flexWeight = 1.f,
                                     .getCellText = [st](uint32_t r) { return r < st->filteredIdx.size() ? st->allRows[st->filteredIdx[r]].name : ""; }},
                                    {.title = "Category", .width = 120.f,
                                     .getCellText = [st](uint32_t r) { return r < st->filteredIdx.size() ? st->allRows[st->filteredIdx[r]].category : ""; }},
                                    {.title = "HP",       .width = 110.f,
                                     .getCellText = [st](uint32_t r) {
                                         if (r >= st->filteredIdx.size()) return std::string{};
                                         const auto& row = st->allRows[st->filteredIdx[r]];
                                         return std::to_string(row.hpVal) + " / " + std::to_string(row.maxHpVal);
                                     }},
                                    {.title = "Status",   .width = 220.f, .flexWeight = 1.f,
                                     .getCellText = [st](uint32_t r) { return r < st->filteredIdx.size() ? st->allRows[st->filteredIdx[r]].status : ""; }}
                                };
                                tbl.onSortRequested = [st](flecs::entity, uint32_t col, bool asc) {
                                    st->sortCol = static_cast<int32_t>(col);
                                    st->sortAsc = asc;
                                    st->rebuildLedgerFilterAndSort();
                                };
                                tbl.onRowSelected = [st](flecs::entity tEnt, uint32_t rowIdx) {
                                    if (rowIdx >= st->filteredIdx.size()) return;
                                    const auto& row = st->allRows[st->filteredIdx[rowIdx]];
                                    const auto* gs = tEnt.world().try_get<StrategyGameState>();
                                    if (gs && gs->cameraEntity.is_alive()) {
                                        if (auto* cam = gs->cameraEntity.try_get_mut<RtsCamera>()) {
                                            cam->focusOn(row.worldPos, 24.0f);
                                        }
                                    }
                                };

                                st->ledgerTable = pw.entity("StrategyEmpireLedgerTable")
                                    .set(flecs::Parent{page})
                                    .set<Transform2D>({.position = {0.f, 38.f}, .positionZ = 2u})
                                    .add<Transform2DGpu>()
                                    .set(std::move(tbl));
                            }
                        },

                        // TAB 2: ROYAL POLICY BOARD (Drag-and-Drop UIDraggable + UIDropZone)
                        UITabDef{
                            .title = "Royal Policies",
                            .createContent = [st](flecs::entity page, glm::vec2 psz) {
                                flecs::world pw = page.world();

                                st->policySummaryLabel = pw.entity("PolicySummaryLabel")
                                    .set(flecs::Parent{page})
                                    .set<Transform2D>({.position = {4.f, 4.f}, .positionZ = 3u})
                                    .add<Transform2DGpu>()
                                    .set(UILabel{
                                        .text     = "Drag Policy Cards into Military, Economy, or Wildcard slots to modify live empire stats!",
                                        .fontSize = 12.f,
                                        .color    = Lu::UI::srgb(0.95f, 0.84f, 0.44f, 1.f)
                                    });

                                const char* slotTitles[3] = {"MILITARY SLOT", "ECONOMY SLOT", "WILDCARD SLOT"};
                                for (size_t s = 0; s < 3u; ++s) {
                                    const float sx = 8.f + static_cast<float>(s) * 244.f;
                                    auto zone = pw.entity(("PolicySlot_" + std::to_string(s)).c_str())
                                        .set(flecs::Parent{page})
                                        .set<Transform2D>({.position = {sx, 32.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UIPanel{.size = {224.f, 128.f}, .useThemeSurface = true, .blockPointer = true})
                                        .set(UIDropZone{
                                            .size       = {224.f, 128.f},
                                            .acceptMask = st->slotMasks[s],
                                            .onDrop     = [st, s](flecs::entity zoneEnt, flecs::entity dragged) {
                                                const auto* pay = dragged.try_get<PolicyDragPayload>();
                                                if (!pay) return;
                                                PolicyCardDef incoming = pay->card;
                                                std::optional<PolicyCardDef> displaced = st->slots[s];
                                                if (pay->fromSlot) {
                                                    if (pay->index == s) return;
                                                    st->slots[pay->index] = displaced;
                                                    st->slots[s]          = incoming;
                                                    st->refreshPolicySlot(pay->index);
                                                    st->refreshPolicySlot(s);
                                                } else {
                                                    if (pay->index < st->deck.size()) {
                                                        st->deck.erase(st->deck.begin() + pay->index);
                                                    }
                                                    if (displaced.has_value()) st->deck.push_back(*displaced);
                                                    st->slots[s] = incoming;
                                                    st->refreshPolicySlot(s);
                                                    st->refreshPolicyDeck();
                                                }
                                                st->recomputeModifiers(zoneEnt.world());
                                            }
                                        });

                                    pw.entity().set(flecs::Parent{zone})
                                        .set<Transform2D>({.position = {10.f, 6.f}, .positionZ = 3u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = slotTitles[s], .fontSize = 11.f, .color = Lu::UI::srgb(0.86f, 0.78f, 0.50f, 1.f)});

                                    st->slotHintLabels[s] = pw.entity().set(flecs::Parent{zone})
                                        .set<Transform2D>({.position = {20.f, 60.f}, .positionZ = 3u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = st->slotEmptyHints[s], .fontSize = 12.f, .color = Lu::UI::srgb(0.60f, 0.64f, 0.70f, 1.f)});

                                    st->slotZones[s] = zone;
                                }

                                // Policy Deck (horizontal scroll list + drop zone to unequip)
                                pw.entity().set(flecs::Parent{page})
                                    .set<Transform2D>({.position = {8.f, 174.f}, .positionZ = 3u})
                                    .add<Transform2DGpu>()
                                    .set(UILabel{.text = "AVAILABLE POLICY DECK (Drag onto a slot above, or drop here to unequip)", .fontSize = 11.f});

                                st->policyDeckList = pw.entity("PolicyDeckList")
                                    .set(flecs::Parent{page})
                                    .set<Transform2D>({.position = {8.f, 198.f}, .positionZ = 2u})
                                    .add<Transform2DGpu>()
                                    .set(UIDropZone{
                                        .size       = {psz.x - 16.f, 140.f},
                                        .acceptMask = 0xFFFFFFFFu,
                                        .onDrop     = [st](flecs::entity zoneEnt, flecs::entity dragged) {
                                            const auto* pay = dragged.try_get<PolicyDragPayload>();
                                            if (!pay || !pay->fromSlot || pay->index >= 3u) return;
                                            if (st->slots[pay->index].has_value()) {
                                                st->deck.push_back(*st->slots[pay->index]);
                                                st->slots[pay->index].reset();
                                                st->refreshPolicySlot(pay->index);
                                                st->refreshPolicyDeck();
                                                st->recomputeModifiers(zoneEnt.world());
                                            }
                                        }
                                    })
                                    .set(UIScrollList{
                                        .size        = {psz.x - 16.f, 134.f},
                                        .itemCount   = static_cast<uint32_t>(st->deck.size()),
                                        .spacing     = 10.f,
                                        .createItem  = [st](flecs::entity itemSlot, uint32_t idx, glm::vec2 isz) {
                                            if (idx >= st->deck.size()) return;
                                            ProgressionState::spawnPolicyCardEntity(
                                                itemSlot.world(), itemSlot, {0.f, 8.f}, {isz.x - 4.f, isz.y - 16.f}, 3u,
                                                st->deck[idx], false, idx);
                                        },
                                        .direction   = UIScrollDirection::Horizontal,
                                        .itemWidth   = 196.f
                                    });
                            }
                        },

                        // TAB 3: FIELD CODEX (UISplitPane + UITreeView)
                        UITabDef{
                            .title = "Field Codex",
                            .createContent = [st](flecs::entity page, glm::vec2 psz) {
                                flecs::world pw = page.world();

                                UISplitPane split{};
                                split.size             = psz;
                                split.splitRatio       = 0.32f;
                                split.createFirst = [st](flecs::entity leftSlot, glm::vec2 lsz) {
                                    flecs::world lw = leftSlot.world();
                                    UITreeView tv{};
                                    tv.size = lsz;
                                    tv.nodes = {
                                        {.id = 1,   .parentId = 0, .label = "Units",      .expanded = true},
                                        {.id = 101, .parentId = 1, .label = "Villager"},
                                        {.id = 102, .parentId = 1, .label = "Footman"},
                                        {.id = 103, .parentId = 1, .label = "Marksman"},
                                        {.id = 104, .parentId = 1, .label = "Royal Commander"},
                                        {.id = 2,   .parentId = 0, .label = "Structures", .expanded = true},
                                        {.id = 201, .parentId = 2, .label = "Town Hall"},
                                        {.id = 202, .parentId = 2, .label = "Watchtower"},
                                        {.id = 3,   .parentId = 0, .label = "Mechanics",  .expanded = true},
                                        {.id = 301, .parentId = 3, .label = "Eurekas & Ages"}
                                    };
                                    tv.onSelect = [st](flecs::entity, uint32_t id) { st->selectCodexEntry(id); };
                                    lw.entity("CodexTreeView")
                                        .set(flecs::Parent{leftSlot})
                                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set<UIFillParent>({})
                                        .set(std::move(tv));
                                };
                                split.createSecond = [st](flecs::entity rightSlot, glm::vec2 rsz) {
                                    flecs::world rw = rightSlot.world();
                                    st->codexCat = rw.entity().set(flecs::Parent{rightSlot})
                                        .set<Transform2D>({.position = {16.f, 14.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = "UNITS", .fontSize = 11.f, .color = Lu::UI::srgb(0.95f, 0.82f, 0.42f, 1.f)});
                                    st->codexTitle = rw.entity().set(flecs::Parent{rightSlot})
                                        .set<Transform2D>({.position = {16.f, 34.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = "Royal Commander", .fontSize = 20.f});
                                    st->codexSummary = rw.entity().set(flecs::Parent{rightSlot})
                                        .set<Transform2D>({.position = {16.f, 72.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = "Select any entry on the left to inspect its battlefield role and stats.", .fontSize = 13.f, .maxWidth = rsz.x - 36.f});
                                    st->codexStats = rw.entity().set(flecs::Parent{rightSlot})
                                        .set<Transform2D>({.position = {16.f, 152.f}, .positionZ = 2u})
                                        .add<Transform2DGpu>()
                                        .set(UILabel{.text = "", .fontSize = 12.f, .color = Lu::UI::srgb(0.45f, 0.86f, 1.0f, 1.f), .maxWidth = rsz.x - 36.f});
                                    st->selectCodexEntry(104);
                                };

                                pw.entity("CodexSplitPane")
                                    .set(flecs::Parent{page})
                                    .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                                    .add<Transform2DGpu>()
                                    .set<UIFillParent>({})
                                    .set(std::move(split));
                            }
                        }
                    };

                    w.entity("StrategyEmpireTabs")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set<UIFillParent>({})
                        .set(std::move(tabs));
                }
            });

        if (auto* gs = world.try_get_mut<StrategyGameState>()) {
            gs->techWindowEntity   = st->techWindow;
            gs->empireWindowEntity = st->empireWindow;
        }

        // ---------------------------------------------------------------------
        // 4. Per-Frame Progression System: Live Science Feed, Eurekas & Ledger Sync
        // ---------------------------------------------------------------------
        world.system<StrategyGameState, const Lu::Component::InputState>("StrategyProgressionTick")
            .kind(flecs::OnUpdate)
            .each([st](flecs::iter& it, size_t, StrategyGameState& gs, const Lu::Component::InputState& input) {
                flecs::world w = it.world();

                // Hotkeys: 'T' toggles Tech Tree, 'C' toggles Empire Command
                const auto* uiCtx = w.try_get<Lu::Component::UIInputContext>();
                if (!uiCtx || !uiCtx->keyboardCapturedByUI) {
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyT) && st->techWindow.is_alive()) {
                        if (auto* win = st->techWindow.try_get_mut<UIWindow>()) {
                            win->visible = !win->visible;
                            if (win->visible) Lu::Module::UIWindowDetail::focusWindow(w, st->techWindow);
                        }
                    }
                    if (input.wasKeyPressedThisFrame(Lu::KeyCode::keyC) && st->empireWindow.is_alive()) {
                        if (auto* win = st->empireWindow.try_get_mut<UIWindow>()) {
                            win->visible = !win->visible;
                            if (win->visible) {
                                Lu::Module::UIWindowDetail::focusWindow(w, st->empireWindow);
                                st->refreshLiveLedger(w);
                            }
                        }
                    }
                }

                const float dt = gs.effectiveDt(it.delta_time());
                if (dt <= 0.0f) return;

                // Feed accumulated Science into active UITechTree queue once per second
                st->researchFeedTimer += dt;
                if (st->researchFeedTimer >= 1.0f && st->techTree.is_alive()) {
                    st->researchFeedTimer -= 1.0f;
                    if (auto* eco = w.try_get_mut<EconomyManagerState>()) {
                        auto& pe = eco->get(Faction::Player);
                        if (pe.science >= 1.0f) {
                            const float spendSci = std::floor(pe.science);
                            if (const auto* ts = st->techTree.try_get<UITechTreeState>(); ts && !ts->researchQueue.empty()) {
                                pe.science -= spendSci;
                                Lu::UI::TechTree::advanceResearch(st->techTree, spendSci);
                            }
                        }

                        // Live Gameplay Eurekas (+40% instant tech boost + StrategyBadge toast!)
                        auto checkEureka = [&](uint32_t techId, bool cond, const char* msg) {
                            if (!cond) return;
                            if (Lu::UI::TechTree::triggerBoost(st->techTree, techId, 0.40f)) {
                                gs.pushAlert("Eureka Triggered!", msg, kPlayerBasePos, false, 1u);
                            }
                        };

                        uint32_t playerBuildings = 0, cottages = 0, roads = 0;
                        w.each<const PlacedBuilding>([&](flecs::entity, const PlacedBuilding& pb) {
                            if (pb.faction != Faction::Player || pb.underConstruction) return;
                            playerBuildings++;
                            if (pb.type == BuildingType::Cottage) cottages++;
                            if (pb.type == BuildingType::Road)    roads++;
                        });
                        const auto* cs = w.try_get<StrategyCombatState>();
                        const uint32_t kills = cs ? cs->unitsKilled[static_cast<size_t>(Faction::Player)] : 0u;
                        const uint32_t razed = cs ? cs->buildingsRazed[static_cast<size_t>(Faction::Player)] : 0u;

                        checkEureka(1,  pe.totalGathered >= 100,   "Forestry +40% (Gathered 100 resources)");
                        checkEureka(2,  playerBuildings >= 5,      "Masonry +40% (Built a new structure)");
                        checkEureka(3,  pe.unitsTrained >= 1,      "Bronze Arms +40% (Trained a unit)");
                        checkEureka(4,  cottages >= 2,             "Guild Charter +40% (Own 2 Cottages)");
                        checkEureka(5,  kills >= 1,                "Fletching +40% (Defeated an enemy unit)");
                        checkEureka(6,  roads >= 2,                "Stone Roads +40% (Built 2 Roads)");
                        checkEureka(7,  kills >= 3,                "Heavy Plate +40% (Defeated 3 enemies)");
                        checkEureka(8,  gs.rallyUsedEver,          "Royal Guard +40% (Used Rally Aura)");
                        checkEureka(9,  razed >= 1,                "Siege Eng. +40% (Razed enemy structure)");
                        checkEureka(10, pe.science >= 120.f,       "Imperial Wonder +40% (120 Science)");
                    }
                }

                // Periodically refresh Live Empire Ledger while Empire Window is open
                if (st->empireWindow.is_alive()) {
                    if (const auto* win = st->empireWindow.try_get<UIWindow>(); win && win->visible) {
                        st->ledgerRefreshTimer += it.delta_time();
                        if (st->ledgerRefreshTimer >= 0.75f) {
                            st->ledgerRefreshTimer = 0.0f;
                            st->refreshLiveLedger(w);
                        }
                    }
                }
            });
    }
};

} // namespace Strategy
