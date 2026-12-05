#include "App.hpp"
#include "UITheme.hpp"
#include "UIThemeModule.hpp"
#include "UIAnchor.hpp"
#include "UICanvas.hpp"
#include "UIGraphEdge.hpp"
#include "UIGraphTopology.hpp"
#include "UIWindow.hpp"
#include "UIWindowModule.hpp"
#include "UIPanel.hpp"
#include "UILabel.hpp"
#include "UIButton.hpp"
#include "UIDropdown.hpp"
#include "UITextInput.hpp"
#include "UIDragDrop.hpp"
#include "UITooltip.hpp"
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
#include <unordered_set>
#include <vector>

namespace Demo28_0 {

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

struct NodeSpec {
    uint32_t id{0u};
    std::string shortCode{};
    std::string title{};
    std::string branch{};
    std::string description{};
    glm::vec2 pos{0.f, 0.f};
    bool major{false};
    bool isRoot{false};
    flecs::entity entity{};
};

struct EdgeSpec {
    uint32_t fromId{0u};
    uint32_t toId{0u};
    float bend{0.f};
    flecs::entity entity{};
};

struct WorkbenchState {
    Lu::UI::UIGraphTopology topology{};
    std::vector<NodeSpec> nodes{};
    std::vector<EdgeSpec> edges{};
    std::unordered_set<uint32_t> allocated{};
    std::unordered_set<uint32_t> hoverPathSet{};
    std::vector<uint32_t> searchMatches{};
    size_t searchCursor{0u};
    std::string searchQuery{};

    Lu::Component::UIEdgeCurve curveMode{Lu::Component::UIEdgeCurve::QuadraticBezier};
    Lu::Component::UICanvasGridStyle gridStyle{Lu::Component::UICanvasGridStyle::Constellation};
    Lu::UI::UIGraphTraversalMode traversalMode{Lu::UI::UIGraphTraversalMode::UndirectedConnected};
    bool showArrows{false};
    uint32_t hoveredNodeId{UINT32_MAX};

    flecs::entity mainCanvas{};
    flecs::entity miniWindow{};
    flecs::entity telemetryLabel{};
    flecs::entity statusLabel{};
    flecs::entity searchInfoLabel{};
    flecs::entity arrowsBtn{};
    flecs::entity modeBtn{};

    std::string statusMessage{"Ready — Hover any node to preview shortest path, click to allocate, drag to reposition."};
    glm::vec2 lastPan{0.f, 0.f};
    float lastZoom{1.f};
    bool visualDirty{true};
    uint32_t lastThemeVersion{0u};

    NodeSpec* findNode(const uint32_t id) {
        for (auto& n : nodes) {
            if (n.id == id) return &n;
        }
        return nullptr;
    }

    void resetAllocation() {
        allocated.clear();
        allocated.insert(0u);
        hoverPathSet.clear();
        visualDirty = true;
    }

    void updateStatusLabel() {
        if (!statusLabel.is_alive()) return;
        if (auto* lbl = statusLabel.try_get_mut<Lu::Component::UILabel>()) {
            lbl->text = statusMessage;
        }
    }

    void updateTelemetryLabel() {
        if (!telemetryLabel.is_alive()) return;
        char buf[256];
        std::snprintf(buf, sizeof(buf),
                      "Zoom: %3d%%  |  Pan: (%+5.0f, %+5.0f)  |  Allocated: %zu / %zu  |  Mode: %s",
                      static_cast<int>(std::round(lastZoom * 100.f)),
                      lastPan.x, lastPan.y,
                      allocated.size(), nodes.size(),
                      traversalMode == Lu::UI::UIGraphTraversalMode::UndirectedConnected
                          ? "Undirected Graph" : "Directed Prereqs");
        if (auto* lbl = telemetryLabel.try_get_mut<Lu::Component::UILabel>()) {
            lbl->text = buf;
        }
    }

    void applyThemeVisuals(flecs::world w) {
        const auto* th = Lu::UI::Style::tryGetTheme(w);
        if (!th) return;

        const bool hasSearch = !searchQuery.empty();
        std::unordered_set<uint32_t> matchSet(searchMatches.begin(), searchMatches.end());
        const auto availSet = topology.computeAvailable(allocated, traversalMode);

        // Update node visuals (zero rebuild: mutate UIButton style directly)
        for (auto& n : nodes) {
            if (!n.entity.is_alive()) continue;
            auto* btn = n.entity.try_get_mut<Lu::Component::UIButton>();
            if (!btn) continue;

            const bool isAlloc = allocated.count(n.id) > 0;
            const bool isAvail = availSet.count(n.id) > 0;
            const bool inPath  = hoverPathSet.count(n.id) > 0;
            const bool isMatch = hasSearch && matchSet.count(n.id) > 0;
            const bool dimmed  = hasSearch && !isMatch && !inPath;

            Lu::Component::UIStateStyle st = n.major ? th->buttonPrimary : th->buttonSecondary;
            st.idle.shapeKind = n.major ? Lu::UI::ShapeKind::Hexagon : Lu::UI::ShapeKind::RoundRect;
            st.idle.cornerRadius = n.major ? 10.f : 999.f;
            st.hover.shapeKind = st.idle.shapeKind;
            st.hover.cornerRadius = st.idle.cornerRadius;
            st.pressed.shapeKind = st.idle.shapeKind;
            st.pressed.cornerRadius = st.idle.cornerRadius;

            if (isMatch) {
                st.idle.fill = glm::mix(st.idle.fill, th->warning, 0.35f);
                st.idle.border = th->warning;
                st.idle.borderWidth = 2.6f;
                st.idle.glow = glm::vec4(glm::vec3(th->warning), 0.72f);
                st.idle.pulseSpeed = 0.85f;
            } else if (inPath) {
                st.idle.fill = glm::mix(st.idle.fill, th->success, 0.28f);
                st.idle.border = th->success;
                st.idle.borderWidth = 2.4f;
                st.idle.glow = glm::vec4(glm::vec3(th->success), 0.58f);
                st.idle.pulseSpeed = 0.65f;
            } else if (isAlloc) {
                st.idle.fill = glm::mix(st.idle.fill, th->accent, n.isRoot ? 0.45f : 0.30f);
                st.idle.border = th->accent;
                st.idle.borderWidth = n.major ? 2.6f : 2.1f;
                st.idle.glow = glm::vec4(glm::vec3(th->accent), n.isRoot ? 0.65f : 0.42f);
                st.idle.pulseSpeed = n.isRoot ? 0.35f : 0.f;
            } else if (isAvail) {
                st.idle.fill = glm::vec4(glm::vec3(th->panelElevated.fill) * 1.15f, 1.f);
                st.idle.border = glm::mix(th->panel.border, th->accent, 0.55f);
                st.idle.borderWidth = 1.8f;
                st.idle.glow = glm::vec4(glm::vec3(th->accent), 0.20f);
                st.idle.pulseSpeed = 0.f;
            } else {
                st.idle.fill = glm::vec4(glm::vec3(th->panel.fill) * 0.80f, 1.f);
                st.idle.border = glm::vec4(glm::vec3(th->panel.border) * 0.65f, 0.85f);
                st.idle.borderWidth = 1.3f;
                st.idle.glow.a = 0.f;
                st.idle.pulseSpeed = 0.f;
            }

            if (dimmed) {
                st.idle.fill.a = 0.35f;
                st.idle.border.a = 0.30f;
                st.idle.glow.a = 0.f;
            }

            st.hover.border = isMatch ? th->warning : th->accent;
            st.hover.glow = glm::vec4(glm::vec3(st.hover.border), 0.62f);

            btn->useStyle = true;
            btn->customStyle = true;
            btn->style = st;
        }

        // Update edge visuals (zero rebuild: mutate UIGraphEdge directly)
        for (auto& e : edges) {
            if (!e.entity.is_alive()) continue;
            auto* ge = e.entity.try_get_mut<Lu::Component::UIGraphEdge>();
            if (!ge) continue;

            const bool fromAlloc = allocated.count(e.fromId) > 0;
            const bool toAlloc   = allocated.count(e.toId) > 0;
            const bool fromPath  = hoverPathSet.count(e.fromId) > 0;
            const bool toPath    = hoverPathSet.count(e.toId) > 0;
            const bool inPath    = (fromPath && toPath) || (fromAlloc && toPath) || (toAlloc && fromPath);
            const bool isMatchEdge = hasSearch && (matchSet.count(e.fromId) > 0 || matchSet.count(e.toId) > 0);

            ge->curve = curveMode;
            ge->arrowHead = showArrows || (traversalMode == Lu::UI::UIGraphTraversalMode::AllPrerequisites);

            if (inPath) {
                ge->visualState = Lu::Component::UIEdgeVisualState::PathPreview;
            } else if (isMatchEdge && hasSearch) {
                ge->visualState = Lu::Component::UIEdgeVisualState::Highlighted;
            } else if (hasSearch) {
                ge->visualState = Lu::Component::UIEdgeVisualState::Dimmed;
            } else if (fromAlloc && toAlloc) {
                ge->visualState = Lu::Component::UIEdgeVisualState::Allocated;
            } else if (fromAlloc || toAlloc) {
                ge->visualState = Lu::Component::UIEdgeVisualState::Available;
            } else {
                ge->visualState = Lu::Component::UIEdgeVisualState::Locked;
            }
        }
    }
};

struct Phase70Workbench {
    explicit Phase70Workbench(flecs::world& world) {
        using namespace Lu;
        using namespace Lu::Component;

        auto st = std::make_shared<WorkbenchState>();

        // -----------------------------------------------------------------------------------------
        // 1. Build Graph Topology (25 constellation nodes across 4 radial branches)
        // -----------------------------------------------------------------------------------------
        auto addNode = [&](uint32_t id, const char* code, const char* title,
                           const char* branch, const char* desc,
                           glm::vec2 pos, bool major = false, bool isRoot = false) {
            st->nodes.push_back(NodeSpec{
                .id = id, .shortCode = code, .title = title, .branch = branch,
                .description = desc, .pos = pos, .major = major, .isRoot = isRoot
            });
            st->topology.addNode(id, title, std::string(desc) + " " + branch, {branch, major ? "Major" : "Minor"});
            if (isRoot) st->topology.addRoot(id);
        };

        auto addEdge = [&](uint32_t a, uint32_t b, float bend = 0.f) {
            st->edges.push_back(EdgeSpec{.fromId = a, .toId = b, .bend = bend});
            st->topology.addEdge(a, b, true);
        };

        // Central Origin Core
        addNode(0, "CORE", "Aether Nexus", "Core", "Central origin conduit powering all four constellations.", {0.f, 0.f}, true, true);

        // North-East: Arcane Constellation
        addNode(1, "A1", "Spark Conduit",    "Arcane", "Channels raw mana velocity (+12% Cast Speed).",         {145.f, -95.f});
        addNode(2, "A2", "Prism Focus",      "Arcane", "Refracts elemental beams (+18% Spell Crit).",           {285.f, -150.f});
        addNode(3, "A3", "Astral Weave",     "Arcane", "Binds starlight filaments (+25% Mana Regen).",          {265.f, -20.f});
        addNode(4, "A4", "Nova Keystone",    "Arcane", "Keystone: Spells trigger concentric nova echoes.",      {435.f, -110.f}, true);
        addNode(5, "A5", "Temporal Drift",   "Arcane", "Reduces cooldown recovery by 15%.",                     {395.f, -255.f});
        addNode(6, "A6", "Singularity",      "Arcane", "Keystone: Converges projectiles into gravity wells.",   {565.f, -210.f}, true);

        // South-East: Forge Constellation
        addNode(7,  "F1", "Ember Rivet",     "Forge",  "Tempers alloy plating (+15% Armor).",                   {145.f, 95.f});
        addNode(8,  "F2", "Molten Core",     "Forge",  "Ignites weapon strikes (+20% Fire Damage).",            {290.f, 145.f});
        addNode(9,  "F3", "Anvil Stance",    "Forge",  "Unshakable footing (+30% Stun Threshold).",             {260.f, 25.f});
        addNode(10, "F4", "Titan Crucible",  "Forge",  "Keystone: Excess armor radiates scorching heat.",       {440.f, 115.f}, true);
        addNode(11, "F5", "Obsidian Edge",   "Forge",  "Hones critical strike multiplier (+35%).",              {395.f, 255.f});
        addNode(12, "F6", "Worldbreaker",    "Forge",  "Keystone: Heavy slams fracture terrain in arcs.",       {565.f, 205.f}, true);

        // South-West: Vanguard Constellation
        addNode(13, "V1", "Bastion Step",    "Vanguard", "Improves shield block angle (+12% Block).",           {-145.f, 95.f});
        addNode(14, "V2", "Iron Resolve",    "Vanguard", "Boosts maximum vitality (+14% Life).",                {-290.f, 145.f});
        addNode(15, "V3", "Phalanx Crest",   "Vanguard", "Allies nearby gain fortified ward.",                  {-260.f, 25.f});
        addNode(16, "V4", "Aegis Citadel",   "Vanguard", "Keystone: Blocking restores energy shield.",          {-440.f, 115.f}, true);
        addNode(17, "V5", "Counter Riposte", "Vanguard", "Retaliates on parried attacks.",                      {-395.f, 255.f});
        addNode(18, "V6", "Immortal Oath",   "Vanguard", "Keystone: Lethal hits leave you standing for 2s.",    {-565.f, 205.f}, true);

        // North-West: Aether Constellation
        addNode(19, "E1", "Zephyr Stride",   "Aether", "Accelerates movement (+10% Move Speed).",               {-145.f, -95.f});
        addNode(20, "E2", "Mist Veil",       "Aether", "Increases evasion rating (+20% Evasion).",              {-290.f, -150.f});
        addNode(21, "E3", "Phase Blink",     "Aether", "Dash leaves an illusory decoy.",                        {-265.f, -20.f});
        addNode(22, "E4", "Storm Strider",   "Aether", "Keystone: Moving charges chain lightning.",             {-435.f, -110.f}, true);
        addNode(23, "E5", "Gale Mastery",    "Aether", "Projectiles gain piercing wind velocity.",              {-395.f, -255.f});
        addNode(24, "E6", "Tempest Crown",   "Aether", "Keystone: Critical hits summon orbital cyclones.",      {-565.f, -210.f}, true);

        // Connect branches + cross-constellation orbital arcs
        addEdge(0, 1, 22.f);  addEdge(1, 2, -20.f); addEdge(1, 3, 24.f);
        addEdge(2, 4, 18.f);  addEdge(3, 4, -22.f); addEdge(2, 5, -24.f);
        addEdge(4, 6, 20.f);  addEdge(5, 6, -18.f);

        addEdge(0, 7, -22.f); addEdge(7, 8, 20.f);  addEdge(7, 9, -24.f);
        addEdge(8, 10, -18.f); addEdge(9, 10, 22.f); addEdge(8, 11, 24.f);
        addEdge(10, 12, -20.f); addEdge(11, 12, 18.f);

        addEdge(0, 13, 22.f); addEdge(13, 14, -20.f); addEdge(13, 15, 24.f);
        addEdge(14, 16, 18.f); addEdge(15, 16, -22.f); addEdge(14, 17, -24.f);
        addEdge(16, 18, 20.f); addEdge(17, 18, -18.f);

        addEdge(0, 19, -22.f); addEdge(19, 20, 20.f); addEdge(19, 21, -24.f);
        addEdge(20, 22, -18.f); addEdge(21, 22, 22.f); addEdge(20, 23, 24.f);
        addEdge(22, 24, -20.f); addEdge(23, 24, 18.f);

        // Cross-constellation bridges
        addEdge(3, 9, 32.f);
        addEdge(15, 21, -32.f);
        addEdge(5, 23, 45.f);
        addEdge(11, 17, -45.f);

        st->resetAllocation();

        // -----------------------------------------------------------------------------------------
        // 2. Full-Screen Spatial UICanvas (Layer::CanvasBackdrop)
        // -----------------------------------------------------------------------------------------
        st->mainCanvas = world.entity("Phase70MainCanvas")
            .set<Transform2D>({.position = {0.f, 58.f}, .positionZ = UI::Layer::CanvasBackdrop})
            .add<Transform2DGpu>()
            .set<UIAnchor>({
                .preset = UIAnchorPreset::StretchAll,
                .offset = {0.f, 58.f},
                .size = {0.f, 38.f},
                .matchParent = false
            })
            .set<UICanvas>({
                .size = {1280.f, 624.f},
                .centerOriginOnInit = true,
                .initialZoom = 0.92f,
                .minZoom = 0.25f,
                .maxZoom = 2.50f,
                .zoomStep = 0.16f,
                .smoothTime = 0.07f,
                .showGrid = true,
                .gridStyle = UICanvasGridStyle::Constellation,
                .gridSpacing = 48.f,
                .gridMajorEvery = 4.f,
                .contentBounds = {-1100.f, -750.f, 1100.f, 750.f},
                .createContent = [st](flecs::entity canvas, flecs::entity edgeLayer, flecs::entity nodeLayer) {
                    flecs::world w = canvas.world();

                    // Spawn interactive draggable nodes with Zoom-LOD labels
                    for (auto& n : st->nodes) {
                        const float dia = n.major ? 62.f : 44.f;
                        const uint32_t nodeId = n.id;

                        auto nodeEnt = w.entity()
                            .set(flecs::Parent{nodeLayer})
                            .set<Transform2D>({
                                .position = n.pos - glm::vec2(dia * 0.5f),
                                .positionZ = n.major ? 4u : 2u
                            })
                            .add<Transform2DGpu>()
                            .set<UIButton>({
                                .text = n.shortCode,
                                .fontSize = n.major ? 14.f : 12.f,
                                .clickShape = n.major ? ClickShape::Hexagon : ClickShape::Circle,
                                .size = {dia, dia},
                                .onClicked = [st, nodeId](flecs::entity) {
                                    if (st->allocated.count(nodeId) > 0) {
                                        st->statusMessage = "Node already allocated. Right-click to test orphan-safe refund.";
                                        st->updateStatusLabel();
                                        return;
                                    }
                                    const auto path = st->topology.findShortestPath(nodeId, st->allocated, st->traversalMode);
                                    if (path.empty()) {
                                        st->statusMessage = "Node unreachable under current traversal mode.";
                                    } else {
                                        for (uint32_t pid : path) st->allocated.insert(pid);
                                        st->hoverPathSet.clear();
                                        st->statusMessage = "Allocated shortest path (" + std::to_string(path.size()) + " node" +
                                                            (path.size() > 1 ? "s" : "") + ").";
                                    }
                                    st->visualDirty = true;
                                    st->updateStatusLabel();
                                    st->updateTelemetryLabel();
                                },
                                .onRightClicked = [st, nodeId](flecs::entity, UIMouseModifiers) {
                                    if (st->allocated.count(nodeId) == 0) return;
                                    if (nodeId == 0u) {
                                        st->statusMessage = "Cannot refund Origin Core (root anchor).";
                                    } else if (st->topology.canRemoveWithoutOrphans(nodeId, st->allocated, st->traversalMode)) {
                                        st->allocated.erase(nodeId);
                                        st->statusMessage = "Safely refunded node without creating orphans.";
                                        st->visualDirty = true;
                                        st->updateTelemetryLabel();
                                    } else {
                                        const auto deps = st->topology.collectDependentSubgraph(nodeId, st->allocated, st->traversalMode);
                                        st->statusMessage = "Blocked refund: " + std::to_string(deps.size() - 1) +
                                                            " dependent node(s) would become orphaned!";
                                    }
                                    st->updateStatusLabel();
                                },
                                .onHoverEnter = [st, nodeId](flecs::entity) {
                                    st->hoveredNodeId = nodeId;
                                    st->hoverPathSet.clear();
                                    if (st->allocated.count(nodeId) == 0) {
                                        const auto path = st->topology.findShortestPath(nodeId, st->allocated, st->traversalMode);
                                        for (uint32_t pid : path) st->hoverPathSet.insert(pid);
                                    }
                                    st->visualDirty = true;
                                },
                                .onHoverExit = [st, nodeId](flecs::entity) {
                                    if (st->hoveredNodeId == nodeId) {
                                        st->hoveredNodeId = UINT32_MAX;
                                        st->hoverPathSet.clear();
                                        st->visualDirty = true;
                                    }
                                }
                            })
                            .set<UIDraggable>({
                                .size = {dia, dia},
                                .mode = UIDragMode::Move,
                                .dragThreshold = 5.f,
                                .raiseOnDrag = false,
                                .escapeClipOnDrag = false,
                                .revertOnMiss = false,
                                .onDragEnd = [st, nodeId](flecs::entity e) {
                                    if (auto* nSpec = st->findNode(nodeId)) {
                                        if (const auto* tr = e.try_get<Transform2D>()) {
                                            const float d = nSpec->major ? 62.f : 44.f;
                                            nSpec->pos = tr->position + glm::vec2(d * 0.5f);
                                        }
                                    }
                                    st->statusMessage = "Repositioned node — UIGraphEdge dynamically tracked the move.";
                                    st->updateStatusLabel();
                                }
                            })
                            .set<UITooltip>({
                                .title = n.title,
                                .subtitle = n.branch + (n.major ? " Keystone" : " Node"),
                                .body = n.description + "\n\nL-Click: Allocate Path  |  R-Click: Safe Refund  |  Drag: Move",
                                .delay = 0.25f
                            });

                        // LOD Level 1: Node Title (visible when zoom >= 0.55)
                        w.entity()
                            .set(flecs::Parent{nodeEnt})
                            .set<Transform2D>({.position = {-42.f, dia + 4.f}, .positionZ = 6u})
                            .add<Transform2DGpu>()
                            .set<UILodVisibility>({.minZoom = 0.55f, .maxZoom = 10.f, .canvas = canvas})
                            .set<UILabel>({
                                .text = n.title,
                                .fontSize = 12.f,
                                .align = TextAlign::Center,
                                .maxWidth = dia + 84.f,
                                .dropShadow = true
                            });

                        // LOD Level 2: Branch / Detail Tag (visible when zoom >= 0.92)
                        w.entity()
                            .set(flecs::Parent{nodeEnt})
                            .set<Transform2D>({.position = {-42.f, dia + 20.f}, .positionZ = 6u})
                            .add<Transform2DGpu>()
                            .set<UILodVisibility>({.minZoom = 0.92f, .maxZoom = 10.f, .canvas = canvas})
                            .set<UILabel>({
                                .text = "[" + n.branch + "]",
                                .fontSize = 10.f,
                                .color = UI::srgb(0.60f, 0.70f, 0.82f, 0.90f),
                                .align = TextAlign::Center,
                                .maxWidth = dia + 84.f
                            });

                        n.entity = nodeEnt;
                    }

                    // Spawn analytical SDF UIGraphEdges connecting the nodes
                    for (auto& e : st->edges) {
                        auto* fromN = st->findNode(e.fromId);
                        auto* toN   = st->findNode(e.toId);
                        if (!fromN || !toN) continue;

                        e.entity = w.entity()
                            .set(flecs::Parent{edgeLayer})
                            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 1u})
                            .add<Transform2DGpu>()
                            .set<UIGraphEdge>({
                                .from = fromN->entity,
                                .to = toN->entity,
                                .curve = st->curveMode,
                                .curveBend = e.bend,
                                .thickness = 3.2f,
                                .visualState = UIEdgeVisualState::Locked,
                                .arrowHead = st->showArrows
                            });
                    }
                    st->visualDirty = true;
                },
                .onViewportChanged = [st](flecs::entity, glm::vec2 pan, float zoom) {
                    st->lastPan = pan;
                    st->lastZoom = zoom;
                    st->updateTelemetryLabel();
                }
            });

        // -----------------------------------------------------------------------------------------
        // 3. Top Control Toolbar (Layer::HUD)
        // -----------------------------------------------------------------------------------------
        auto topBar = world.entity("Phase70TopBar")
            .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set<UIAnchor>({.preset = UIAnchorPreset::StretchTop, .offset = {0.f, 0.f}, .size = {0.f, 58.f}, .matchParent = false})
            .set<UIPanel>({.size = {1280.f, 58.f}, .glass = true, .blockPointer = true});

        auto toolbar = world.entity("Phase70ToolbarStack")
            .set(flecs::Parent{topBar})
            .set<Transform2D>({.position = {12.f, 11.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set<UIStack>({
                .direction = UIStackDirection::Horizontal,
                .size = {1256.f, 36.f},
                .spacing = {8.f, 8.f},
                .alignItems = UIAlign::Center,
                .clipOverflow = false
            });

        // Curve Mode Segmented Control
        world.entity("CurveModeSeg")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {264.f, 34.f}})
            .set<UISegmentedControl>({
                .options = {"Straight", "Bezier", "Ortho H", "Ortho V"},
                .selectedIndex = 1u,
                .size = {264.f, 34.f},
                .fontSize = 12.f,
                .onChanged = [st](flecs::entity, uint32_t idx) {
                    st->curveMode = static_cast<UIEdgeCurve>(std::min(idx, 3u));
                    st->visualDirty = true;
                }
            });

        // Grid Style Segmented Control
        world.entity("GridStyleSeg")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {210.f, 34.f}})
            .set<UISegmentedControl>({
                .options = {"Grid", "Dots", "Constellation"},
                .selectedIndex = 2u,
                .size = {210.f, 34.f},
                .fontSize = 12.f,
                .onChanged = [st](flecs::entity, uint32_t idx) {
                    st->gridStyle = static_cast<UICanvasGridStyle>(std::min(idx, 2u));
                    if (st->mainCanvas.is_alive()) {
                        if (auto* c = st->mainCanvas.try_get_mut<UICanvas>()) {
                            c->gridStyle = st->gridStyle;
                        }
                    }
                }
            });

        // Arrows Toggle
        st->arrowsBtn = world.entity("ArrowsBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {82.f, 34.f}})
            .set<UIButton>({
                .text = "Arrows",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .mode = UIButtonMode::Toggle,
                .size = {82.f, 34.f},
                .onClicked = [st](flecs::entity e) {
                    if (const auto* b = e.try_get<UIButton>()) {
                        st->showArrows = b->selected;
                        st->visualDirty = true;
                        st->statusMessage = st->showArrows
                            ? "Directional arrowheads ON — trimmed cleanly to each target node's outer rim."
                            : (st->traversalMode == UI::UIGraphTraversalMode::AllPrerequisites
                                ? "Arrows toggle OFF (still shown while Directed prerequisite mode is active)."
                                : "Directional arrowheads OFF.");
                        st->updateStatusLabel();
                    }
                }
            })
            .set<UITooltip>({
                .title = "Directional Arrowheads",
                .subtitle = "UIGraphEdge::arrowHead",
                .body = "Toggles SDF directional arrowheads along every edge, auto-trimmed to the destination node's border.",
                .delay = 0.2f
            });

        // Traversal Mode Toggle
        st->modeBtn = world.entity("TraversalModeBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {92.f, 34.f}})
            .set<UIButton>({
                .text = "Directed",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .mode = UIButtonMode::Toggle,
                .size = {92.f, 34.f},
                .onClicked = [st](flecs::entity e) {
                    if (const auto* b = e.try_get<UIButton>()) {
                        st->traversalMode = b->selected ? UI::UIGraphTraversalMode::AllPrerequisites
                                                        : UI::UIGraphTraversalMode::UndirectedConnected;
                        st->hoverPathSet.clear();
                        st->visualDirty = true;
                        st->statusMessage = b->selected
                            ? "Directed Mode ON: Requires ALL incoming arrows (hover A4/A6/F4/F6 to see multi-branch chains)."
                            : "Undirected Graph Mode: Free shortest-path traversal in any direction along edges.";
                        st->updateStatusLabel();
                        st->updateTelemetryLabel();
                    }
                }
            })
            .set<UITooltip>({
                .title = "Directed Prerequisite Mode",
                .subtitle = "UIGraphTraversalMode::AllPrerequisites",
                .body = "OFF: Skill-tree style (any connected edge reaches a node).\nON: Tech-tree DAG style (ALL incoming arrows must be allocated first, e.g. A4 requires both A2 and A3).",
                .delay = 0.2f
            });

        // Search Input
        world.entity("GraphSearchInput")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {185.f, 34.f}})
            .set<UITextInput>({
                .placeholder = "Search nodes/tags...",
                .showSearchIcon = true,
                .showClearButton = true,
                .fontSize = 12.f,
                .size = {185.f, 34.f},
                .onChanged = [st](flecs::entity, const std::string& q) {
                    st->searchQuery = q;
                    st->searchMatches = st->topology.matchNodes(q);
                    st->searchCursor = 0u;
                    st->visualDirty = true;
                    if (!q.empty()) {
                        st->statusMessage = "Search \"" + q + "\": " + std::to_string(st->searchMatches.size()) + " match(es).";
                        st->updateStatusLabel();
                    }
                }
            });

        // Fly to Next Search Match
        world.entity("NextMatchBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {66.f, 34.f}})
            .set<UIButton>({
                .text = "Focus",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {66.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (st->searchMatches.empty() || !st->mainCanvas.is_alive()) return;
                    const uint32_t targetId = st->searchMatches[st->searchCursor % st->searchMatches.size()];
                    st->searchCursor = (st->searchCursor + 1u) % st->searchMatches.size();
                    if (auto* n = st->findNode(targetId)) {
                        if (auto* cs = st->mainCanvas.try_get_mut<UICanvasState>()) {
                            cs->focusOn(n->pos, 1.25f);
                        }
                        st->statusMessage = "Focused on match: " + n->title;
                        st->updateStatusLabel();
                    }
                }
            });

        // Fit All Camera Button
        world.entity("FitAllBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {68.f, 34.f}})
            .set<UIButton>({
                .text = "Fit All",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {68.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    if (!st->mainCanvas.is_alive()) return;
                    glm::vec2 mn{1e9f}, mx{-1e9f};
                    for (const auto& n : st->nodes) {
                        mn = glm::min(mn, n.pos - glm::vec2(48.f));
                        mx = glm::max(mx, n.pos + glm::vec2(48.f));
                    }
                    if (auto* cs = st->mainCanvas.try_get_mut<UICanvasState>()) {
                        if (const auto* c = st->mainCanvas.try_get<UICanvas>()) {
                            cs->fitBounds(mn, mx, c->minZoom, c->maxZoom, 54.f);
                        }
                    }
                }
            });

        // Reset Button
        world.entity("ResetGraphBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {64.f, 34.f}})
            .set<UIButton>({
                .text = "Reset",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Secondary,
                .size = {64.f, 34.f},
                .onClicked = [st](flecs::entity) {
                    st->resetAllocation();
                    if (st->mainCanvas.is_alive()) {
                        if (auto* cs = st->mainCanvas.try_get_mut<UICanvasState>()) {
                            cs->focusOn({0.f, 0.f}, 0.92f);
                        }
                    }
                    st->statusMessage = "Reset allocation & camera to Origin Core.";
                    st->updateStatusLabel();
                    st->updateTelemetryLabel();
                }
            });

        // Toggle Floating Sub-Graph Window
        world.entity("MiniWinBtn")
            .set(flecs::Parent{toolbar})
            .set<Transform2D>({.positionZ = 2u})
            .add<Transform2DGpu>()
            .set<UILayoutItem>({.size = {104.f, 34.f}})
            .set<UIButton>({
                .text = "Sub-Canvas",
                .fontSize = 12.f,
                .variant = UIButtonVariant::Primary,
                .size = {104.f, 34.f},
                .onClicked = [st](flecs::entity e) {
                    if (!st->miniWindow.is_alive()) return;
                    if (auto* win = st->miniWindow.try_get_mut<UIWindow>()) {
                        win->visible = !win->visible;
                        if (win->visible) Lu::Module::UIWindowDetail::focusWindow(e.world(), st->miniWindow);
                    }
                }
            });

        // -----------------------------------------------------------------------------------------
        // 4. Bottom Telemetry & Hint Bar (Layer::HUD)
        // -----------------------------------------------------------------------------------------
        auto bottomBar = world.entity("Phase70BottomBar")
            .set<Transform2D>({.position = {0.f, 682.f}, .positionZ = UI::Layer::HUD})
            .add<Transform2DGpu>()
            .set<UIAnchor>({.preset = UIAnchorPreset::StretchBottom, .offset = {0.f, 0.f}, .size = {0.f, 38.f}, .matchParent = false})
            .set<UIPanel>({.size = {1280.f, 38.f}, .glass = true, .blockPointer = true});

        st->telemetryLabel = world.entity("Phase70Telemetry")
            .set(flecs::Parent{bottomBar})
            .set<Transform2D>({.position = {14.f, 10.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set<UILabel>({
                .text = "Zoom: 92%  |  Allocated: 1 / 25",
                .fontSize = 12.f
            });

        st->statusLabel = world.entity("Phase70Status")
            .set(flecs::Parent{bottomBar})
            .set<Transform2D>({.position = {560.f, 10.f}, .positionZ = 3u})
            .add<Transform2DGpu>()
            .set<UILabel>({
                .text = st->statusMessage,
                .fontSize = 12.f,
                .color = UI::srgb(0.64f, 0.74f, 0.84f, 0.92f)
            });

        // -----------------------------------------------------------------------------------------
        // 5. Secondary Movable/Resizable UIWindow Hosting an Embedded UICanvas (UIFillParent)
        // -----------------------------------------------------------------------------------------
        st->miniWindow = world.entity("Phase70SubCanvasWindow")
            .set<Transform2D>({.position = {875.f, 400.f}, .positionZ = UI::Layer::Window})
            .add<Transform2DGpu>()
            .set<UIWindow>({
                .title = "Embedded Sub-Canvas (UIFillParent)",
                .subtitle = "Ortho DAG",
                .size = {385.f, 268.f},
                .minSize = {260.f, 190.f},
                .maxSize = {760.f, 540.f},
                .contentPadding = {6.f, 6.f},
                .glass = true,
                .visible = true,
                .createContent = [](flecs::entity contentSlot, glm::vec2 contentSize) {
                    flecs::world w = contentSlot.world();
                    w.entity("EmbeddedCanvas")
                        .set(flecs::Parent{contentSlot})
                        .set<Transform2D>({.position = {0.f, 0.f}, .positionZ = 2u})
                        .add<Transform2DGpu>()
                        .set<UIFillParent>({})
                        .set<UICanvas>({
                            .size = contentSize,
                            .centerOriginOnInit = true,
                            .initialZoom = 0.90f,
                            .minZoom = 0.40f,
                            .maxZoom = 2.0f,
                            .gridStyle = UICanvasGridStyle::Dotted,
                            .gridSpacing = 32.f,
                            .createContent = [](flecs::entity, flecs::entity edgeLayer, flecs::entity nodeLayer) {
                                flecs::world cw = nodeLayer.world();
                                struct MiniDagState {
                                    UI::UIGraphTopology topo{};
                                    std::unordered_set<uint32_t> alloc{0u};
                                    std::unordered_set<uint32_t> hoverPath{};
                                    std::array<flecs::entity, 5> nodes{};
                                    struct Link { uint32_t a, b; flecs::entity e; };
                                    std::vector<Link> links{};

                                    void refresh(flecs::world w) {
                                        const auto* th = UI::Style::tryGetTheme(w);
                                        const auto avail = topo.computeAvailable(alloc, UI::UIGraphTraversalMode::AllPrerequisites);
                                        for (uint32_t i = 0; i < 5u; ++i) {
                                            if (!nodes[i].is_alive()) continue;
                                            auto* btn = nodes[i].try_get_mut<UIButton>();
                                            if (!btn) continue;
                                            const bool isAlloc = alloc.count(i) > 0;
                                            const bool isAvail = avail.count(i) > 0;
                                            const bool inPath  = hoverPath.count(i) > 0;
                                            if (th) {
                                                UIStateStyle st = isAlloc ? th->buttonPrimary : th->buttonSecondary;
                                                if (inPath) {
                                                    st.idle.border = th->success;
                                                    st.idle.glow = glm::vec4(glm::vec3(th->success), 0.55f);
                                                    st.idle.pulseSpeed = 0.6f;
                                                } else if (isAlloc) {
                                                    st.idle.border = th->accent;
                                                    st.idle.glow = glm::vec4(glm::vec3(th->accent), 0.40f);
                                                } else if (isAvail) {
                                                    st.idle.border = glm::mix(th->panel.border, th->accent, 0.55f);
                                                } else {
                                                    st.idle.fill = glm::vec4(glm::vec3(th->panel.fill) * 0.75f, 1.f);
                                                    st.idle.border = glm::vec4(glm::vec3(th->panel.border) * 0.6f, 0.8f);
                                                }
                                                btn->useStyle = true;
                                                btn->customStyle = true;
                                                btn->style = st;
                                            }
                                        }
                                        for (auto& lk : links) {
                                            if (!lk.e.is_alive()) continue;
                                            auto* ge = lk.e.try_get_mut<UIGraphEdge>();
                                            if (!ge) continue;
                                            const bool fa = alloc.count(lk.a) > 0;
                                            const bool ta = alloc.count(lk.b) > 0;
                                            const bool fp = hoverPath.count(lk.a) > 0;
                                            const bool tp = hoverPath.count(lk.b) > 0;
                                            if ((fp && tp) || (fa && tp)) ge->visualState = UIEdgeVisualState::PathPreview;
                                            else if (fa && ta)            ge->visualState = UIEdgeVisualState::Allocated;
                                            else if (fa)                  ge->visualState = UIEdgeVisualState::Available;
                                            else                          ge->visualState = UIEdgeVisualState::Locked;
                                        }
                                    }
                                };
                                auto mini = std::make_shared<MiniDagState>();
                                struct MiniN { const char* name; const char* desc; glm::vec2 p; };
                                const std::array<MiniN, 5> defs{{
                                    {"Bronze",  "Root metallurgy (starting tech).",         {-135.f,   0.f}},
                                    {"Iron",    "Requires Bronze.",                         { -10.f, -52.f}},
                                    {"Masonry", "Requires Bronze.",                         { -10.f,  52.f}},
                                    {"Steel",   "Requires BOTH Iron and Masonry.",          { 125.f, -52.f}},
                                    {"Siege",   "Requires Masonry.",                        { 125.f,  52.f}}
                                }};
                                for (uint32_t i = 0; i < 5u; ++i) mini->topo.addNode(i, defs[i].name);
                                mini->topo.addRoot(0u);
                                const std::array<std::pair<uint32_t, uint32_t>, 5> edgeDefs{{
                                    {0, 1}, {0, 2}, {1, 3}, {2, 3}, {2, 4}
                                }};
                                for (auto [a, b] : edgeDefs) mini->topo.addEdge(a, b, true);

                                for (uint32_t i = 0; i < 5u; ++i) {
                                    mini->nodes[i] = cw.entity()
                                        .set(flecs::Parent{nodeLayer})
                                        .set<Transform2D>({.position = defs[i].p - glm::vec2(44.f, 18.f), .positionZ = 3u})
                                        .add<Transform2DGpu>()
                                        .set<UIButton>({
                                            .text = defs[i].name,
                                            .fontSize = 12.f,
                                            .variant = (i == 0) ? UIButtonVariant::Primary : UIButtonVariant::Secondary,
                                            .size = {88.f, 36.f},
                                            .onClicked = [mini, i](flecs::entity e) {
                                                if (mini->alloc.count(i) > 0) return;
                                                const auto chain = mini->topo.collectPrerequisiteChain(i, mini->alloc);
                                                for (uint32_t id : chain) mini->alloc.insert(id);
                                                mini->hoverPath.clear();
                                                mini->refresh(e.world());
                                            },
                                            .onRightClicked = [mini, i](flecs::entity e, UIMouseModifiers) {
                                                if (i == 0u || mini->alloc.count(i) == 0) return;
                                                if (mini->topo.canRemoveWithoutOrphans(i, mini->alloc, UI::UIGraphTraversalMode::AllPrerequisites)) {
                                                    mini->alloc.erase(i);
                                                    mini->refresh(e.world());
                                                }
                                            },
                                            .onHoverEnter = [mini, i](flecs::entity e) {
                                                mini->hoverPath.clear();
                                                if (mini->alloc.count(i) == 0) {
                                                    const auto chain = mini->topo.collectPrerequisiteChain(i, mini->alloc);
                                                    for (uint32_t id : chain) mini->hoverPath.insert(id);
                                                }
                                                mini->refresh(e.world());
                                            },
                                            .onHoverExit = [mini](flecs::entity e) {
                                                mini->hoverPath.clear();
                                                mini->refresh(e.world());
                                            }
                                        })
                                        .set<UITooltip>({
                                            .title = defs[i].name,
                                            .subtitle = "Sub-Canvas Tech DAG",
                                            .body = std::string(defs[i].desc) + "\nL-Click: Unlock Chain | R-Click: Refund",
                                            .delay = 0.2f
                                        });
                                }
                                for (auto [a, b] : edgeDefs) {
                                    auto edgeEnt = cw.entity()
                                        .set(flecs::Parent{edgeLayer})
                                        .set<Transform2D>({.positionZ = 1u})
                                        .add<Transform2DGpu>()
                                        .set<UIGraphEdge>({
                                            .from = mini->nodes[a], .to = mini->nodes[b],
                                            .curve = UIEdgeCurve::OrthogonalH,
                                            .thickness = 2.6f,
                                            .visualState = UIEdgeVisualState::Locked,
                                            .arrowHead = true
                                        });
                                    mini->links.push_back({a, b, edgeEnt});
                                }
                                mini->refresh(cw);
                            }
                        });
                }
            });

        // -----------------------------------------------------------------------------------------
        // 6. Per-Frame Tick: Theme Hotkeys (1-4) & Visual Sync
        // -----------------------------------------------------------------------------------------
        world.system<const InputState>("Phase70WorkbenchTick")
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

                const auto* th = UI::Style::tryGetTheme(w);
                const uint32_t themeVer = th ? th->version : 0u;
                if (st->visualDirty || themeVer != st->lastThemeVersion) {
                    st->visualDirty = false;
                    st->lastThemeVersion = themeVer;
                    st->applyThemeVisuals(w);
                }
            });
    }
};

} // namespace Demo28_0

int main() {
    Lu::App("LuEngine UI Phase 7.0 - Spatial Canvas, SDF Graph Edges & Topology Workbench", false, 1280, 720)
        .useDefaultUI(Demo28_0::findFont(), Lu::UI::Themes::ArcaneObsidian())
        .importModule<Demo28_0::Phase70Workbench>()
        .run();
    return 0;
}
