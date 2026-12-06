#include "App.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UISkillTree.hpp"
#include "UISkillTreeModule.hpp"
#include "UIWindow.hpp"
#include "UIWindowModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UITextInput.hpp"
#include "UIDragDrop.hpp"
#include "UITooltip.hpp"
#include "UIGauge.hpp"
#include "UIScrollList.hpp"
#include "UIStack.hpp"
#include "component/Transform2D.hpp"
#include "component/Transform2DGpu.hpp"
#include "component/InputState.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace Demo28_1 {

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

struct SectorInfo {
    const char* name;
    const char* statName;
    const char* notableStat;
    const char* keystoneName;
    const char* keystoneDesc;
    const char* masteryDesc;
    glm::vec4 color;
    uint8_t iconKind;
};

struct RuneInfo {
    uint32_t id{0u};
    std::string name{};
    std::string shortCode{};
    std::string bonusText{};
    glm::vec4 color{1.f};
    uint32_t statIndex{0u};
    int32_t statValue{0};
    flecs::entity entity{};
};

struct SkillTreeDemoState {
    std::vector<SectorInfo> sectors{};
    std::unordered_map<uint32_t, uint32_t> nodeSector{}; // nodeId -> sector 0..5
    std::unordered_map<uint32_t, uint32_t> socketRune{}; // socketNodeId -> runeId (0 = empty)
    std::vector<RuneInfo> runes{};

    flecs::entity treeEntity{};
    flecs::entity pointsLabel{};
    flecs::entity statusLabel{};
    flecs::entity zoomLabel{};
    flecs::entity lifeOrb{};
    flecs::entity manaOrb{};
    flecs::entity statsWindow{};
    flecs::entity statsList{};
    flecs::entity runesWindow{};
    flecs::entity commitBtn{};
    flecs::entity clearBtn{};

    std::vector<std::string> statSummaryLines{};
    bool statsDirty{true};
    float lastZoom{0.58f};

    void setStatus(const std::string& msg) {
        if (!statusLabel.is_alive()) return;
        if (auto* lbl = statusLabel.try_get_mut<Lu::Component::UILabel>()) {
            lbl->text = msg;
        }
    }

    void updatePointsLabel() {
        if (!pointsLabel.is_alive() || !treeEntity.is_alive()) return;
        const auto* cfg = treeEntity.try_get<Lu::Component::UISkillTree>();
        const auto* st  = treeEntity.try_get<Lu::Component::UISkillTreeState>();
        if (!cfg || !st) return;

        char buf[128];
        if (st->planMode) {
            std::snprintf(buf, sizeof(buf), "Points: %u / %u  (+%u Planned)",
                          st->spentPoints, cfg->rules.maxPoints, st->plannedExtraCost);
        } else {
            std::snprintf(buf, sizeof(buf), "Points: %u / %u", st->spentPoints, cfg->rules.maxPoints);
        }
        if (auto* lbl = pointsLabel.try_get_mut<Lu::Component::UILabel>()) {
            lbl->text = buf;
        }
    }

    void rebuildStatSummary() {
        statSummaryLines.clear();
        if (!treeEntity.is_alive()) return;
        const auto* cfg = treeEntity.try_get<Lu::Component::UISkillTree>();
        const auto* st  = treeEntity.try_get<Lu::Component::UISkillTreeState>();
        if (!cfg || !st) return;

        std::array<int32_t, 6> sectorTotals{0, 0, 0, 0, 0, 0};
        uint32_t activeKeystones = 0u;
        uint32_t activeMasteries = 0u;
        uint32_t activeSockets   = 0u;
        std::vector<std::string> notableHighlights{};

        for (const auto& [nid, rank] : st->ranks) {
            if (rank == 0u) continue;
            const auto it = st->nodeIndexById.find(nid);
            if (it == st->nodeIndexById.end()) continue;
            const auto& def = cfg->nodes[st->nodes[it->second].defIndex];
            const uint32_t sec = nodeSector.count(nid) ? nodeSector[nid] : 0u;

            switch (def.tier) {
                case Lu::Component::UISkillNodeTier::Minor:
                    sectorTotals[sec] += static_cast<int32_t>(4u * rank);
                    break;
                case Lu::Component::UISkillNodeTier::Notable:
                    sectorTotals[sec] += static_cast<int32_t>(12u * rank);
                    notableHighlights.push_back("- " + def.title + " (" + std::to_string(rank) + "/" + std::to_string(def.maxRank) + ")");
                    break;
                case Lu::Component::UISkillNodeTier::Keystone:
                    activeKeystones++;
                    notableHighlights.push_back("* [Keystone] " + def.title);
                    break;
                case Lu::Component::UISkillNodeTier::Mastery:
                    activeMasteries++;
                    notableHighlights.push_back("+ [Mastery] " + def.title);
                    break;
                case Lu::Component::UISkillNodeTier::Socket:
                    activeSockets++;
                    break;
                default:
                    break;
            }
        }

        // Add socketed rune bonuses
        uint32_t slottedCount = 0u;
        for (const auto& [sockId, rId] : socketRune) {
            if (rId == 0u) continue;
            for (const auto& r : runes) {
                if (r.id == rId) {
                    sectorTotals[r.statIndex] += r.statValue;
                    slottedCount++;
                    notableHighlights.push_back("# [Rune] " + r.name + ": " + r.bonusText);
                    break;
                }
            }
        }

        statSummaryLines.push_back("Allocated Nodes: " + std::to_string(st->allocatedSet.size()) +
                                   " / " + std::to_string(cfg->nodes.size()));
        statSummaryLines.push_back("Keystones: " + std::to_string(activeKeystones) +
                                   "  |  Masteries: " + std::to_string(activeMasteries) +
                                   "  |  Runes: " + std::to_string(slottedCount) + "/6");
        statSummaryLines.push_back("----------------------------------");
        for (size_t i = 0; i < sectors.size(); ++i) {
            statSummaryLines.push_back("+" + std::to_string(sectorTotals[i]) + "% " + sectors[i].statName +
                                       "  (" + sectors[i].name + ")");
        }
        if (!notableHighlights.empty()) {
            statSummaryLines.push_back("----------------------------------");
            for (const auto& line : notableHighlights) statSummaryLines.push_back(line);
        }

        // Update Vitality & Aether LiquidOrb globes dynamically
        if (lifeOrb.is_alive()) {
            if (auto* g = lifeOrb.try_get_mut<Lu::Component::UIRadialGauge>()) {
                g->value = std::clamp(0.48f + static_cast<float>(sectorTotals[3] + sectorTotals[2]) * 0.0045f, 0.25f, 0.98f);
            }
        }
        if (manaOrb.is_alive()) {
            if (auto* g = manaOrb.try_get_mut<Lu::Component::UIRadialGauge>()) {
                g->value = std::clamp(0.45f + static_cast<float>(sectorTotals[1] + sectorTotals[4]) * 0.0045f, 0.25f, 0.98f);
            }
        }

        // Rebuild stats UIScrollList cleanly
        if (statsList.is_alive()) {
            if (const auto* sl = statsList.try_get<Lu::Component::UIScrollList>()) {
                auto updated = *sl;
                updated.itemCount = static_cast<uint32_t>(statSummaryLines.size());
                statsList.set<Lu::Component::UIScrollList>(updated);
            }
        }
    }
};

// Procedurally builds an original, balanced, AAA 1,000+ node Constellation Astrolabe Skill Tree
static void buildConstellationTree(Lu::Component::UISkillTree& tree, SkillTreeDemoState& st) {
    using namespace Lu::Component;
    constexpr float kPi = 3.1415926535f;
    constexpr float kTwoPi = 2.f * kPi;

    st.sectors = {
        {"Solaris",  "Crit & Fire Power",   "+12% Solar Crit & Burn",
         "Supernova Conduit", "Keystone: Critical hits unleash a solar shockwave dealing 35% area burn.",
         "Mastery: Ignite spreads across nearby enemies within 6m.",
         Lu::UI::srgb(0.98f, 0.66f, 0.20f, 1.f), Lu::UI::IconKind::Star},
        {"Astral",   "Arcane & Cast Speed", "+12% Spell Velocity & Mana",
         "Celestial Echo",    "Keystone: Every third spell echoes at 65% potency with zero mana cost.",
         "Mastery: +20% Mana Regeneration while channeling.",
         Lu::UI::srgb(0.24f, 0.78f, 0.98f, 1.f), Lu::UI::IconKind::Star},
        {"Aegis",    "Armor & Ward",        "+12% Fortified Ward & Block",
         "Unbreakable Bastion","Keystone: 30% of excess armor converts into regenerating Aegis Ward.",
         "Mastery: Blocking restores 4% maximum Ward.",
         Lu::UI::srgb(0.36f, 0.56f, 0.96f, 1.f), Lu::UI::IconKind::Lock},
        {"Verdant",  "Vitality & Regen",    "+12% Max Life & Recovery",
         "Worldtree Vigor",   "Keystone: Life regeneration applies simultaneously to stamina and shields.",
         "Mastery: +15% Healing received below half vitality.",
         Lu::UI::srgb(0.24f, 0.84f, 0.48f, 1.f), Lu::UI::IconKind::Plus},
        {"Tempest",  "Agility & Lightning", "+12% Move Speed & Chain",
         "Stormfront Strider","Keystone: Movement charges static stacks that chain lightning on strike.",
         "Mastery: +12% Evasion rating after dashing.",
         Lu::UI::srgb(0.72f, 0.42f, 0.98f, 1.f), Lu::UI::IconKind::ChevronRight},
        {"Obsidian", "Ferocity & Pierce",   "+12% Armor Shred & Lethality",
         "Shatter Sovereign", "Keystone: Strikes ignore 25% resistance against fortified targets.",
         "Mastery: +18% Critical Strike Multiplier vs bosses.",
         Lu::UI::srgb(0.94f, 0.30f, 0.34f, 1.f), Lu::UI::IconKind::Cross}
    };

    uint32_t nextNodeId = 1u;
    uint32_t nextClusterId = 1u;

    auto addNode = [&](UISkillNodeDef def, const uint32_t sec) -> uint32_t {
        def.id = nextNodeId++;
        st.nodeSector[def.id] = sec;
        tree.nodes.push_back(std::move(def));
        return nextNodeId - 1u;
    };

    auto addEdge = [&](uint32_t a, uint32_t b, UIEdgeCurve curve = UIEdgeCurve::Straight, float bend = 0.f) {
        tree.edges.push_back(UISkillEdgeDef{.fromId = a, .toId = b, .curve = curve, .curveBend = bend});
    };

    // 1. Inner Highway Ring (36 nodes at r = 210, with 3 Start Crests at 0°, 120°, 240°)
    constexpr uint32_t kInnerCount = 36u;
    constexpr float kInnerR = 210.f;
    std::vector<uint32_t> innerRing(kInnerCount);
    for (uint32_t i = 0; i < kInnerCount; ++i) {
        const float ang = (static_cast<float>(i) / static_cast<float>(kInnerCount)) * kTwoPi;
        const uint32_t sec = (i * 6u) / kInnerCount;
        const bool isStart = (i % 12u == 0u);
        const auto& S = st.sectors[sec];

        UISkillNodeDef n{};
        n.tier = isStart ? UISkillNodeTier::Start : UISkillNodeTier::Minor;
        n.position = {std::cos(ang) * kInnerR, std::sin(ang) * kInnerR};
        n.iconKind = isStart ? S.iconKind : Lu::UI::IconKind::None;
        n.title = isStart ? (std::string(S.name) + " Origin Crest") : (std::string(S.name) + " Astrolabe Link");
        n.subtitle = isStart ? "Origin Anchor" : S.name;
        n.description = isStart
            ? ("Starting constellation crest for the " + std::string(S.name) + " domain.")
            : ("+4% " + std::string(S.statName) + " along the Inner Astrolabe Ring.");
        n.tags = {S.name, S.statName, isStart ? "Origin" : "Ring"};
        n.accentColor = S.color;
        n.isRoot = isStart;
        n.startsAllocated = isStart;
        innerRing[i] = addNode(std::move(n), sec);
    }
    for (uint32_t i = 0; i < kInnerCount; ++i) {
        addEdge(innerRing[i], innerRing[(i + 1u) % kInnerCount], UIEdgeCurve::QuadraticBezier, 6.f);
    }

    // 2. Middle Highway Ring (72 nodes at r = 560)
    constexpr uint32_t kMidCount = 72u;
    constexpr float kMidR = 560.f;
    std::vector<uint32_t> midRing(kMidCount);
    for (uint32_t i = 0; i < kMidCount; ++i) {
        const float ang = (static_cast<float>(i) / static_cast<float>(kMidCount)) * kTwoPi;
        const uint32_t sec = (i * 6u) / kMidCount;
        const auto& S = st.sectors[sec];

        UISkillNodeDef n{};
        n.tier = UISkillNodeTier::Minor;
        n.position = {std::cos(ang) * kMidR, std::sin(ang) * kMidR};
        n.title = std::string(S.name) + " Meridian";
        n.subtitle = S.name;
        n.description = "+4% " + std::string(S.statName) + " along the Mid Meridian Ring.";
        n.tags = {S.name, S.statName, "Meridian"};
        n.accentColor = S.color;
        midRing[i] = addNode(std::move(n), sec);
    }
    for (uint32_t i = 0; i < kMidCount; ++i) {
        addEdge(midRing[i], midRing[(i + 1u) % kMidCount], UIEdgeCurve::QuadraticBezier, 4.f);
    }

    // 3. Outer Highway Ring (108 nodes at r = 940)
    constexpr uint32_t kOuterCount = 108u;
    constexpr float kOuterR = 940.f;
    std::vector<uint32_t> outerRing(kOuterCount);
    for (uint32_t i = 0; i < kOuterCount; ++i) {
        const float ang = (static_cast<float>(i) / static_cast<float>(kOuterCount)) * kTwoPi;
        const uint32_t sec = (i * 6u) / kOuterCount;
        const auto& S = st.sectors[sec];

        UISkillNodeDef n{};
        n.tier = UISkillNodeTier::Minor;
        n.position = {std::cos(ang) * kOuterR, std::sin(ang) * kOuterR};
        n.title = std::string(S.name) + " Horizon";
        n.subtitle = S.name;
        n.description = "+4% " + std::string(S.statName) + " along the Outer Horizon Ring.";
        n.tags = {S.name, S.statName, "Horizon"};
        n.accentColor = S.color;
        outerRing[i] = addNode(std::move(n), sec);
    }
    for (uint32_t i = 0; i < kOuterCount; ++i) {
        addEdge(outerRing[i], outerRing[(i + 1u) % kOuterCount], UIEdgeCurve::QuadraticBezier, 3.f);
    }

    // 4. Radial Spoke Bridges connecting Inner -> Mid -> Outer rings (12 spokes, 4+4 intermediate nodes each = 96 nodes)
    for (uint32_t s = 0; s < 12u; ++s) {
        const float ang = (static_cast<float>(s) / 12.f) * kTwoPi;
        const uint32_t sec = s / 2u;
        const auto& S = st.sectors[sec];

        // Inner -> Mid spoke
        uint32_t prev = innerRing[(s * 3u) % kInnerCount];
        for (uint32_t k = 1; k <= 4u; ++k) {
            const float r = glm::mix(kInnerR, kMidR, static_cast<float>(k) / 5.f);
            UISkillNodeDef n{};
            n.tier = UISkillNodeTier::Minor;
            n.position = {std::cos(ang) * r, std::sin(ang) * r};
            n.title = std::string(S.name) + " Conduit";
            n.subtitle = S.name;
            n.description = "+4% " + std::string(S.statName) + ".";
            n.tags = {S.name, S.statName, "Conduit"};
            n.accentColor = S.color;
            const uint32_t nid = addNode(std::move(n), sec);
            addEdge(prev, nid);
            prev = nid;
        }
        addEdge(prev, midRing[(s * 6u) % kMidCount]);

        // Mid -> Outer spoke
        prev = midRing[(s * 6u) % kMidCount];
        for (uint32_t k = 1; k <= 4u; ++k) {
            const float r = glm::mix(kMidR, kOuterR, static_cast<float>(k) / 5.f);
            UISkillNodeDef n{};
            n.tier = UISkillNodeTier::Minor;
            n.position = {std::cos(ang) * r, std::sin(ang) * r};
            n.title = std::string(S.name) + " Spire Link";
            n.subtitle = S.name;
            n.description = "+4% " + std::string(S.statName) + ".";
            n.tags = {S.name, S.statName, "Spire"};
            n.accentColor = S.color;
            const uint32_t nid = addNode(std::move(n), sec);
            addEdge(prev, nid);
            prev = nid;
        }
        addEdge(prev, outerRing[(s * 9u) % kOuterCount]);
    }

    // Helper: spawns an ornate Constellation Wheel Cluster (22 minor + 2 multi-rank Notable + 1 center Mastery = 25 nodes!)
    auto spawnClusterWheel = [&](const glm::vec2 center, const float wheelRadius,
                                 const uint32_t anchorNodeId, const uint32_t sec,
                                 const std::string& clusterTitle, const uint32_t wheelNodes) {
        const uint32_t cid = nextClusterId++;
        const auto& S = st.sectors[sec];

        tree.clusters.push_back(UISkillClusterDef{
            .id = cid,
            .title = clusterTitle,
            .center = center,
            .radius = wheelRadius + 24.f,
            .accentColor = S.color,
            .showOuterRing = true,
            .showInnerHalo = true,
            .titleMinZoom = 0.22f,
            .titleMaxZoom = 0.95f
        });

        const glm::vec2 anchorPos = tree.nodes[anchorNodeId - 1u].position;
        const float entryAng = std::atan2(anchorPos.y - center.y, anchorPos.x - center.x);

        std::vector<uint32_t> ringIds(wheelNodes);
        for (uint32_t i = 0; i < wheelNodes; ++i) {
            const float ang = entryAng + (static_cast<float>(i) / static_cast<float>(wheelNodes)) * kTwoPi;
            const bool isNotable = (i == wheelNodes / 2u) || (wheelNodes >= 16u && (i == wheelNodes / 3u || i == (2u * wheelNodes) / 3u));

            UISkillNodeDef n{};
            n.clusterId = cid;
            n.tier = isNotable ? UISkillNodeTier::Notable : UISkillNodeTier::Minor;
            n.position = center + glm::vec2(std::cos(ang), std::sin(ang)) * wheelRadius;
            n.iconKind = isNotable ? S.iconKind : Lu::UI::IconKind::None;
            n.title = isNotable ? (clusterTitle + " Apex") : (clusterTitle + " Spark");
            n.subtitle = isNotable ? (std::string(S.name) + " Notable (Multi-Rank)") : clusterTitle;
            n.description = isNotable
                ? (std::string(S.notableStat) + " per rank.\nAllocating unlocks the central Cluster Mastery.")
                : ("+4% " + std::string(S.statName) + ".");
            n.tags = {S.name, S.statName, clusterTitle, isNotable ? "Notable" : "Minor"};
            n.maxRank = isNotable ? 3u : 1u;
            n.accentColor = S.color;
            ringIds[i] = addNode(std::move(n), sec);
        }

        // Connect anchor -> entry node -> circular wheel
        addEdge(anchorNodeId, ringIds[0], UIEdgeCurve::Straight);
        for (uint32_t i = 0; i < wheelNodes; ++i) {
            addEdge(ringIds[i], ringIds[(i + 1u) % wheelNodes], UIEdgeCurve::QuadraticBezier, 5.f);
        }

        // Central Mastery node (unlocked automatically when any Notable in `cid` is allocated!)
        UISkillNodeDef m{};
        m.clusterId = cid;
        m.tier = UISkillNodeTier::Mastery;
        m.position = center;
        m.iconKind = Lu::UI::IconKind::Star;
        m.title = clusterTitle + " Mastery";
        m.subtitle = std::string(S.name) + " Cluster Mastery";
        m.description = std::string(S.masteryDesc) + "\n\nUnlocks automatically when any Notable in this cluster is allocated.";
        m.tags = {S.name, "Mastery", clusterTitle};
        m.accentColor = S.color;
        addNode(std::move(m), sec);
    };

    // 5. Spawn 30 Ornate Constellation Clusters (6 inner-mid + 12 mid-outer + 12 outer rim = ~720+ cluster nodes!)
    const std::array<const char*, 5> subNames{"Convergence", "Crucible", "Sanctum", "Vortex", "Dominion"};
    for (uint32_t sec = 0; sec < 6u; ++sec) {
        const float baseAng = (static_cast<float>(sec) + 0.5f) * (kTwoPi / 6.f);

        // 1 Inner-Mid cluster per sector (6 clusters × 19 nodes = 114 nodes)
        {
            const float ang = baseAng;
            const glm::vec2 c = {std::cos(ang) * 385.f, std::sin(ang) * 385.f};
            const uint32_t anchor = innerRing[(sec * 6u + 3u) % kInnerCount];
            spawnClusterWheel(c, 82.f, anchor, sec, std::string(st.sectors[sec].name) + " " + subNames[0], 18u);
        }

        // 2 Mid-Outer clusters per sector (12 clusters × 23 nodes = 276 nodes)
        for (uint32_t k = 0; k < 2u; ++k) {
            const float ang = baseAng + (k == 0 ? -0.22f : 0.22f);
            const glm::vec2 c = {std::cos(ang) * 755.f, std::sin(ang) * 755.f};
            const uint32_t anchor = midRing[(sec * 12u + (k == 0 ? 3u : 9u)) % kMidCount];
            spawnClusterWheel(c, 92.f, anchor, sec, std::string(st.sectors[sec].name) + " " + subNames[1 + k], 22u);
        }

        // 2 Outer Rim clusters per sector (12 clusters × 27 nodes = 324 nodes)
        for (uint32_t k = 0; k < 2u; ++k) {
            const float ang = baseAng + (k == 0 ? -0.26f : 0.26f);
            const glm::vec2 c = {std::cos(ang) * 1165.f, std::sin(ang) * 1165.f};
            const uint32_t anchor = outerRing[(sec * 18u + (k == 0 ? 4u : 14u)) % kOuterCount];
            spawnClusterWheel(c, 108.f, anchor, sec, std::string(st.sectors[sec].name) + " " + subNames[3 + k], 26u);
        }
    }

    // 6. 6 Interactive Rune / Jewel Sockets (at r = 685, mid-sector junctions)
    for (uint32_t sec = 0; sec < 6u; ++sec) {
        const float ang = static_cast<float>(sec) * (kTwoPi / 6.f) + (kTwoPi / 12.f);
        const auto& S = st.sectors[sec];
        const uint32_t anchor = midRing[(sec * 12u + 6u) % kMidCount];

        UISkillNodeDef sock{};
        sock.tier = UISkillNodeTier::Socket;
        sock.position = {std::cos(ang) * 655.f, std::sin(ang) * 655.f};
        sock.iconKind = Lu::UI::IconKind::Plus;
        sock.title = std::string(S.name) + " Rune Socket";
        sock.subtitle = "Interactive UIDropZone Socket";
        sock.description = "Drag any Astral Rune from the Rune Vault onto this socket to empower your build.";
        sock.tags = {S.name, "Socket", "Rune", "Jewel"};
        sock.accentColor = S.color;
        sock.socketAcceptMask = 1u << 0;
        const uint32_t sockId = addNode(std::move(sock), sec);
        addEdge(anchor, sockId, UIEdgeCurve::Straight);
    }

    // 7. 6 Dramatic Outer Keystones (at r = 1320, sector axes)
    for (uint32_t sec = 0; sec < 6u; ++sec) {
        const float ang = static_cast<float>(sec) * (kTwoPi / 6.f);
        const auto& S = st.sectors[sec];
        uint32_t prev = outerRing[(sec * 18u) % kOuterCount];

        // 3 lead-in minor nodes + 1 Keystone
        for (uint32_t k = 1u; k <= 3u; ++k) {
            const float r = glm::mix(kOuterR, 1290.f, static_cast<float>(k) / 4.f);
            UISkillNodeDef lead{};
            lead.tier = UISkillNodeTier::Minor;
            lead.position = {std::cos(ang) * r, std::sin(ang) * r};
            lead.title = std::string(S.name) + " Keystone Path";
            lead.subtitle = S.name;
            lead.description = "+4% " + std::string(S.statName) + ".";
            lead.tags = {S.name, S.statName, "Keystone"};
            lead.accentColor = S.color;
            const uint32_t lid = addNode(std::move(lead), sec);
            addEdge(prev, lid);
            prev = lid;
        }

        UISkillNodeDef ks{};
        ks.tier = UISkillNodeTier::Keystone;
        ks.position = {std::cos(ang) * 1320.f, std::sin(ang) * 1320.f};
        ks.iconKind = S.iconKind;
        ks.title = S.keystoneName;
        ks.subtitle = std::string(S.name) + " Keystone";
        ks.description = S.keystoneDesc;
        ks.tags = {S.name, "Keystone", S.statName};
        ks.accentColor = S.color;
        const uint32_t ksId = addNode(std::move(ks), sec);
        addEdge(prev, ksId);
    }
}

struct Phase71SkillTreeShowcase {
    explicit Phase71SkillTreeShowcase(flecs::world& world) {
        using namespace Lu;
        using namespace Lu::Component;

        auto st = std::make_shared<SkillTreeDemoState>();

        st->runes = {
            {1u, "Sunfire Ruby",    "SUN", "+25% Crit & Fire Power",   UI::srgb(0.98f, 0.56f, 0.16f, 1.f), 0u, 25},
            {2u, "Void Sapphire",   "VOD", "+25% Arcane & Cast Speed", UI::srgb(0.20f, 0.76f, 0.98f, 1.f), 1u, 25},
            {3u, "Aegis Diamond",   "AEG", "+25% Armor & Ward",        UI::srgb(0.38f, 0.58f, 0.98f, 1.f), 2u, 25},
            {4u, "Verdant Jade",    "VRD", "+25% Vitality & Regen",    UI::srgb(0.22f, 0.86f, 0.48f, 1.f), 3u, 25},
            {5u, "Storm Amethyst",  "STM", "+25% Agility & Lightning", UI::srgb(0.76f, 0.38f, 0.98f, 1.f), 4u, 25},
            {6u, "Blood Garnet",    "BLD", "+25% Ferocity & Pierce",   UI::srgb(0.96f, 0.26f, 0.32f, 1.f), 5u, 25}
        };

        // -----------------------------------------------------------------------------------------
        // 1. Build 1,000+ Node General AAA UISkillTree
        // -----------------------------------------------------------------------------------------
        UISkillTree treeCfg{};
        treeCfg.size = {1280.f, 626.f};
        treeCfg.initialZoom = 0.56f;
        treeCfg.minZoom = 0.18f;
        treeCfg.maxZoom = 2.00f;
        treeCfg.gridStyle = UICanvasGridStyle::Constellation;
        treeCfg.gridSpacing = 64.f;
        treeCfg.rules.maxPoints = 90u;
        treeCfg.rules.allowMultiNodePathAllocation = true;
        treeCfg.rules.allowRightClickRefund = true;
        treeCfg.rules.cascadeRefund = false;
        treeCfg.rules.protectRootRefund = true;

        buildConstellationTree(treeCfg, *st);

        treeCfg.onAllocationChanged = [st](flecs::entity, uint32_t, uint32_t) {
            st->updatePointsLabel();
            st->statsDirty = true;
        };
        treeCfg.onPlanChanged = [st](flecs::entity, uint32_t plannedCost) {
            st->updatePointsLabel();
            st->setStatus("Plan Mode active: +" + std::to_string(plannedCost) + " planned point(s). Click Commit or Clear.");
        };
        treeCfg.onNodeHovered = [st](flecs::entity tree, uint32_t nodeId) {
            if (nodeId == UINT32_MAX || !tree.is_alive()) return;
            const auto* s = tree.try_get<UISkillTreeState>();
            const auto* c = tree.try_get<UISkillTree>();
            if (!s || !c) return;
            if (!s->hoverPathSet.empty()) {
                st->setStatus("Hover Path Preview: " + std::to_string(s->hoverPathSet.size()) +
                              " node(s) - Left-Click to allocate entire path.");
            }
        };
        treeCfg.onViewportChanged = [st](flecs::entity, glm::vec2, float zoom) {
            st->lastZoom = zoom;
            if (st->zoomLabel.is_alive()) {
                char buf[96];
                std::snprintf(buf, sizeof(buf), "Zoom: %3d%%  |  Nodes: 1,050+  |  1-4: Theme",
                              static_cast<int>(std::round(zoom * 100.f)));
                if (auto* lbl = st->zoomLabel.try_get_mut<UILabel>()) lbl->text = buf;
            }
        };
        treeCfg.onSocketDropped = [st](flecs::entity tree, uint32_t socketNodeId, flecs::entity draggable) {
            for (const auto& r : st->runes) {
                if (r.entity == draggable) {
                    st->socketRune[socketNodeId] = r.id;
                    if (auto* ts = tree.try_get_mut<UISkillTreeState>()) {
                        ts->setSocketVisual(socketNodeId, true, r.color);
                        const auto it = ts->nodeIndexById.find(socketNodeId);
                        if (it != ts->nodeIndexById.end() && ts->nodes[it->second].root.is_alive()) {
                            if (auto* tip = ts->nodes[it->second].root.try_get_mut<UITooltip>()) {
                                tip->subtitle = "Socketed: " + r.name;
                                tip->body = r.bonusText + "\n\nDrag another Astral Rune here to replace it.";
                                tip->accentColor = r.color;
                            }
                        }
                    }
                    st->setStatus("Socketed [" + r.name + "] into Rune Socket #" + std::to_string(socketNodeId) + " (" + r.bonusText + ")!");
                    st->statsDirty = true;
                    break;
                }
            }
        };

        st->treeEntity = world.entity("Phase71SkillTree")
            .set<Transform2D>({.position = {0.f, 56.f}, .positionZ = UI::Layer::CanvasBackdrop})
            .add<Transform2DGpu>()
            .set<UIAnchor>({
                .preset = UIAnchorPreset::StretchAll,
                .offset = {0.f, 56.f},
                .size = {0.f, 38.f},
                .matchParent = false
            })
            .set<UISkillTree>(std::move(treeCfg));

        // -----------------------------------------------------------------------------------------
        // 2. Top Command Bar (Layer::HUD)
        // -----------------------------------------------------------------------------------------
        auto topBar = world.entity("Phase71TopBar")
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set<UIAnchor>({.preset = UIAnchorPreset::StretchTop, .offset = {0.f, 0.f}, .size = {0.f, 56.f}, .matchParent = false})
            .set<UIPanel>({.size = {1280.f, 56.f}, .glass = true, .blockPointer = true});

        auto toolbar = world.entity("Phase71Toolbar")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {12.f, 11.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set<UIStack>({
                .direction = UIStackDirection::Horizontal,
                .size = {1256.f, 34.f},
                .spacing = {8.f, 8.f},
                .alignItems = UIAlign::Center,
                .clipOverflow = false
            });

        st->pointsLabel = world.entity("PointsReadout")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {170.f, 24.f}})
            .set<UILabel>({
                .text = "Points: 0 / 90",
                .fontSize = 14.f
            });

        world.entity("SkillSearch")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {210.f, 34.f}})
            .set<UITextInput>({
                .placeholder = "Search keystone, fire, life...",
                .showSearchIcon = true,
                .showClearButton = true,
                .fontSize = 12.f,
                .size = {210.f, 34.f},
                .onChanged = [st](flecs::entity, const std::string& q) {
                    if (!st->treeEntity.is_alive()) return;
                    if (auto* ts = st->treeEntity.try_get_mut<UISkillTreeState>()) {
                        ts->setSearchQuery(q);
                        if (!q.empty()) {
                            st->setStatus("Search \"" + q + "\": " + std::to_string(ts->searchMatches.size()) +
                                          " matching node(s) pulsing with macro beacons.");
                        } else {
                            st->setStatus("Search cleared.");
                        }
                    }
                }
            });

        world.entity("NextMatchBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {64.f, 34.f}})
            .set<UIButton>({
                .text = "Next",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {64.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (!st->treeEntity.is_alive()) return;
                    if (auto* ts = st->treeEntity.try_get_mut<UISkillTreeState>()) {
                        const uint32_t id = ts->focusNextMatch(1.05f);
                        if (id != UINT32_MAX) st->setStatus("Focused on search match #" + std::to_string(id) + ".");
                    }
                }
            })
            .set<UITooltip>({.title = "Focus Next Search Match", .body = "Smoothly flies the camera to the next highlighted match."});

        world.entity("PlanModeBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {90.f, 34.f}})
            .set<UIButton>({
                .text = "Plan Mode",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .mode = UIButtonMode::Toggle,
                .size = {90.f, 34.f},
                .onClicked = [st](flecs::entity e) {
                    if (const auto* b = e.try_get<UIButton>()) {
                        UI::SkillTree::setPlanMode(st->treeEntity, b->selected);
                        st->setStatus(b->selected
                            ? "Plan Mode ON: Click nodes to sketch a build path without spending live points."
                            : "Plan Mode OFF: Returned to live allocation.");
                    }
                }
            })
            .set<UITooltip>({.title = "Speculative Plan Mode", .body = "Sketch a multi-node build path in green ghost highlights before committing."});

        st->commitBtn = world.entity("CommitPlanBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {72.f, 34.f}})
            .set<UIButton>({
                .text = "Commit",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Primary,
                .size = {72.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (UI::SkillTree::commitPlan(st->treeEntity)) {
                        st->setStatus("Committed planned build to live allocation!");
                    }
                }
            });

        st->clearBtn = world.entity("ClearPlanBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {60.f, 34.f}})
            .set<UIButton>({
                .text = "Clear",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {60.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    UI::SkillTree::clearPlan(st->treeEntity);
                }
            });

        world.entity("UndoBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {58.f, 34.f}})
            .set<UIButton>({
                .text = "Undo",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {58.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (UI::SkillTree::undo(st->treeEntity)) st->setStatus("Undid last allocation.");
                }
            });

        world.entity("RedoBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {58.f, 34.f}})
            .set<UIButton>({
                .text = "Redo",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {58.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (UI::SkillTree::redo(st->treeEntity)) st->setStatus("Redid allocation.");
                }
            });

        world.entity("FitTreeBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {60.f, 34.f}})
            .set<UIButton>({
                .text = "Fit All",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {60.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (auto* ts = st->treeEntity.try_get_mut<UISkillTreeState>()) ts->fitTree(48.f);
                }
            });

        world.entity("ResetTreeBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {60.f, 34.f}})
            .set<UIButton>({
                .text = "Reset",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Danger,
                .size = {60.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    UI::SkillTree::resetAll(st->treeEntity);
                    st->setStatus("Reset skill tree to Origin Crests.");
                }
            });

        world.entity("ToggleRunesBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {68.f, 34.f}})
            .set<UIButton>({
                .text = "Runes",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Primary,
                .size = {68.f, 34.f},
                .onClicked = [st](flecs::entity e) {
                    if (!st->runesWindow.is_alive()) return;
                    if (auto* w = st->runesWindow.try_get_mut<UIWindow>()) {
                        w->visible = !w->visible;
                        if (w->visible) Module::UIWindowDetail::focusWindow(e.world(), st->runesWindow);
                    }
                }
            });

        world.entity("ToggleStatsBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {64.f, 34.f}})
            .set<UIButton>({
                .text = "Stats",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Primary,
                .size = {64.f, 34.f},
                .onClicked = [st](flecs::entity e) {
                    if (!st->statsWindow.is_alive()) return;
                    if (auto* w = st->statsWindow.try_get_mut<UIWindow>()) {
                        w->visible = !w->visible;
                        if (w->visible) Module::UIWindowDetail::focusWindow(e.world(), st->statsWindow);
                    }
                }
            });

        // -----------------------------------------------------------------------------------------
        // 3. Left Floating Rune Vault UIWindow (Draggable Runes -> Socket UIDropZones!)
        // -----------------------------------------------------------------------------------------
        st->runesWindow = world.entity("Phase71RuneVault")
            .set<Transform2D>({.position = {14.f, 72.f}, .positionZ = UI::Layer::Window})
            .add<Transform2DGpu>()
            .set<UIWindow>({
                .title = "Astral Rune Vault",
                .subtitle = "Drag to Socket",
                .size = {224.f, 320.f},
                .minSize = {200.f, 240.f},
                .contentPadding = {10.f, 10.f},
                .glass = true,
                .resizable = false,
                .visible = true,
                .createContent = [st](flecs::entity slot, glm::vec2 contentSize) {
                    flecs::world w = slot.world();
                    auto stack = w.entity().set(flecs::Parent{slot})
                        .set<Transform2D>({.positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set<UIStack>({
                            .direction = UIStackDirection::WrapHorizontal,
                            .size = contentSize,
                            .spacing = {10.f, 10.f},
                            .clipOverflow = false
                        });

                    for (auto& r : st->runes) {
                        const auto* th = UI::Style::tryGetTheme(w);
                        UIStateStyle rs = th ? th->buttonSecondary : UIStateStyle{};
                        rs.idle.shapeKind = UI::ShapeKind::Diamond;
                        rs.idle.fill = glm::vec4(glm::vec3(r.color) * 0.25f, 1.f);
                        rs.idle.border = r.color;
                        rs.idle.borderWidth = 2.2f;
                        rs.idle.glow = glm::vec4(glm::vec3(r.color), 0.48f);
                        rs.hover.shapeKind = UI::ShapeKind::Diamond;
                        rs.hover.border = r.color;
                        rs.hover.glow = glm::vec4(glm::vec3(r.color), 0.78f);
                        rs.pressed.shapeKind = UI::ShapeKind::Diamond;

                        auto runeEnt = w.entity().set(flecs::Parent{stack})
                            .set<Transform2D>({.positionZ = 3u})
                            .add<Transform2DGpu>()
                            .set<UILayoutItem>({.size = {58.f, 58.f}})
                            .set<UIButton>({
                                .text = r.shortCode,
                                .fontSize = 12.f,
                                .useStyle = true,
                                .customStyle = true,
                                .style = rs,
                                .size = {58.f, 58.f}
                            })
                            .set<UIDraggable>({
                                .size = {58.f, 58.f},
                                .mode = UIDragMode::Move,
                                .group = 1u << 0,
                                .dragThreshold = 4.f,
                                .raiseOnDrag = true,
                                .escapeClipOnDrag = true,
                                .revertOnMiss = true,
                                .revertMode = UIRevertMode::Origin
                            })
                            .set<UITooltip>({
                                .title = r.name,
                                .subtitle = "Socketable Astral Rune",
                                .body = r.bonusText + "\n\nDrag onto any Diamond Socket node in the skill tree.",
                                .accentColor = r.color,
                                .delay = 0.15f
                            });
                        r.entity = runeEnt;
                    }
                }
            });

        // -----------------------------------------------------------------------------------------
        // 4. Right Floating Allocated Stat Summary UIWindow
        // -----------------------------------------------------------------------------------------
        st->statsWindow = world.entity("Phase71StatsWindow")
            .set<Transform2D>({.position = {972.f, 72.f}, .positionZ = UI::Layer::Window + UI::Layer::WindowStride})
            .add<Transform2DGpu>()
            .set<UIWindow>({
                .title = "Build Inspector",
                .subtitle = "Live Stats",
                .size = {292.f, 380.f},
                .minSize = {240.f, 220.f},
                .contentPadding = {8.f, 8.f},
                .glass = true,
                .visible = true,
                .createContent = [st](flecs::entity slot, glm::vec2 contentSize) {
                    flecs::world w = slot.world();
                    st->statsList = w.entity("StatsSummaryList")
                        .set(flecs::Parent{slot})
                        .set<Transform2D>({.positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set<UIFillParent>({})
                        .set<UIScrollList>({
                            .size = contentSize,
                            .itemCount = 0u,
                            .itemHeight = 24.f,
                            .spacing = 2.f,
                            .createItem = [st](flecs::entity rowSlot, uint32_t idx, glm::vec2 rowSize) {
                                if (idx >= st->statSummaryLines.size()) return;
                                rowSlot.world().entity()
                                    .set(flecs::Parent{rowSlot})
                                    .set<Transform2D>({.position = {6.f, 3.f}, .positionZ = 2u})
                                    .add<Transform2DGpu>()
                                    .set<UILabel>({
                                        .text = st->statSummaryLines[idx],
                                        .fontSize = 12.f,
                                        .maxWidth = rowSize.x - 16.f,
                                        .fitParentWidth = true,
                                        .fitRightPadding = 8.f
                                    });
                            }
                        });
                }
            });

        // -----------------------------------------------------------------------------------------
        // 5. Bottom LiquidOrb Globes & Telemetry Bar
        // -----------------------------------------------------------------------------------------
        st->lifeOrb = world.entity("VitalityOrb")
            .set<Transform2D>({.position = {20.f, 562.f}, .positionZ = UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set<UIAnchor>({.preset = UIAnchorPreset::BottomLeft, .offset = {22.f, -52.f}, .size = {104.f, 104.f}, .matchParent = false})
            .set<UIRadialGauge>({
                .mode = UIRadialMode::LiquidOrb,
                .value = 0.54f,
                .radius = 52.f,
                .fillColor = UI::srgb(0.76f, 0.14f, 0.18f, 1.f),
                .fillEndColor = UI::srgb(0.98f, 0.36f, 0.28f, 1.f),
                .label = "LIFE"
            });

        st->manaOrb = world.entity("AetherOrb")
            .set<Transform2D>({.position = {1156.f, 562.f}, .positionZ = UI::Layer::HUD + 10u})
            .add<Transform2DGpu>()
            .set<UIAnchor>({.preset = UIAnchorPreset::BottomRight, .offset = {-22.f, -52.f}, .size = {104.f, 104.f}, .matchParent = false})
            .set<UIRadialGauge>({
                .mode = UIRadialMode::LiquidOrb,
                .value = 0.50f,
                .radius = 52.f,
                .fillColor = UI::srgb(0.14f, 0.42f, 0.88f, 1.f),
                .fillEndColor = UI::srgb(0.32f, 0.82f, 0.98f, 1.f),
                .label = "AETHER"
            });

        auto bottomBar = world.entity("Phase71BottomBar")
            .set<Transform2D>({.position = {0.f, 682.f}, .positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set<UIAnchor>({.preset = UIAnchorPreset::StretchBottom, .offset = {0.f, 0.f}, .size = {0.f, 38.f}, .matchParent = false})
            .set<UIPanel>({.size = {1280.f, 38.f}, .glass = true, .blockPointer = true});

        st->zoomLabel = world.entity("Phase71Zoom")
            .set(flecs::Parent{bottomBar})
            .set<Transform2D>({.position = {14.f, 10.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set<UILabel>({
                .text = "Zoom:  56%  |  Nodes: 1,050+  |  1-4: Theme",
                .fontSize = 12.f
            });

        st->statusLabel = world.entity("Phase71Status")
            .set(flecs::Parent{bottomBar})
            .set<Transform2D>({.position = {380.f, 10.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set<UILabel>({
                .text = "Hover any node to preview shortest path | L-Click: Allocate | R-Click: Safe Refund | Drag Runes to Diamond Sockets",
                .fontSize = 12.f,
                .color = UI::srgb(0.68f, 0.78f, 0.88f, 0.94f)
            });

        // -----------------------------------------------------------------------------------------
        // 6. Per-Frame Tick: Theme Hotkeys (1-4) & Deferred Stat Summary Rebuild
        // -----------------------------------------------------------------------------------------
        world.system<const InputState>("Phase71Tick")
            .each([st](flecs::iter& it, size_t, const InputState& input) {
                flecs::world w = it.world();
                const auto* uiCtx = w.try_get<UIInputContext>();
                const bool typing = uiCtx && uiCtx->keyboardCapturedByUI;

                if (!typing) {
                    if (input.wasKeyPressedThisFrame(KeyCode::key1)) Lu::UI::setTheme(w, UI::Themes::ArcaneObsidian());
                    if (input.wasKeyPressedThisFrame(KeyCode::key2)) Lu::UI::setTheme(w, UI::Themes::ImperialGold());
                    if (input.wasKeyPressedThisFrame(KeyCode::key3)) Lu::UI::setTheme(w, UI::Themes::GrimIron());
                    if (input.wasKeyPressedThisFrame(KeyCode::key4)) Lu::UI::setTheme(w, UI::Themes::TacticalSlate());
                }

                if (st->statsDirty && st->treeEntity.is_alive() && st->treeEntity.has<UISkillTreeState>()) {
                    st->statsDirty = false;
                    st->updatePointsLabel();
                    st->rebuildStatSummary();
                }
            });
    }
};

} // namespace Demo28_1

int main() {
    Lu::App("LuEngine UI Phase 7.1 - AAA General Skill Tree Library (1,050+ Nodes)", false, 1280, 720)
        .useDefaultUI(Demo28_1::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo28_1::Phase71SkillTreeShowcase>()
        .run();
    return 0;
}
