#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <queue>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Lu {
namespace UI {

enum class UIGraphTraversalMode : uint8_t {
    UndirectedConnected = 0, // Skill-tree style: reachable if root or adjacent to any allocated node
    AllPrerequisites    = 1, // Tech-tree / directed talent style: all incoming prerequisites must be allocated
    AnyPrerequisite     = 2  // Directed OR style: any incoming prerequisite (or zero prerequisites) suffices
};

struct UIGraphNodeMeta {
    uint32_t id{0u};
    std::string title{};
    std::string searchText{};
    std::vector<std::string> tags{};
};

struct UIGraphEdgeLink {
    uint32_t from{0u};
    uint32_t to{0u};
    bool directed{false};
};

// Shared, UI-agnostic graph topology, reachability, shortest-path, orphan-check, and search utility.
// Used by UISkillTree (Phase 7.1), UITechTree (Phase 7.2), and custom spatial node-graphs (Phase 7.0).
class UIGraphTopology {
public:
    void clear() {
        m_nodes.clear();
        m_nodeIndex.clear();
        m_edges.clear();
        m_undirectedAdj.clear();
        m_outgoing.clear();
        m_incoming.clear();
        m_roots.clear();
    }

    void addNode(const uint32_t id,
                 std::string title = {},
                 std::string searchText = {},
                 std::vector<std::string> tags = {}) {
        auto it = m_nodeIndex.find(id);
        if (it != m_nodeIndex.end()) {
            auto& meta = m_nodes[it->second];
            meta.title = std::move(title);
            meta.searchText = std::move(searchText);
            meta.tags = std::move(tags);
            return;
        }
        m_nodeIndex.emplace(id, m_nodes.size());
        m_nodes.push_back(UIGraphNodeMeta{
            .id = id,
            .title = std::move(title),
            .searchText = std::move(searchText),
            .tags = std::move(tags)
        });
    }

    void addEdge(const uint32_t from, const uint32_t to, const bool directed = false) {
        if (from == to) return;
        if (!hasNode(from)) addNode(from);
        if (!hasNode(to)) addNode(to);

        m_edges.push_back(UIGraphEdgeLink{.from = from, .to = to, .directed = directed});
        pushUnique(m_outgoing[from], to);
        pushUnique(m_incoming[to], from);
        pushUnique(m_undirectedAdj[from], to);
        pushUnique(m_undirectedAdj[to], from);
    }

    void setRoots(std::vector<uint32_t> roots) {
        m_roots.clear();
        for (const uint32_t r : roots) {
            addRoot(r);
        }
    }

    void addRoot(const uint32_t rootId) {
        if (!hasNode(rootId)) addNode(rootId);
        pushUnique(m_roots, rootId);
    }

    bool hasNode(const uint32_t id) const {
        return m_nodeIndex.find(id) != m_nodeIndex.end();
    }

    bool isRoot(const uint32_t id) const {
        return std::find(m_roots.begin(), m_roots.end(), id) != m_roots.end();
    }

    const std::vector<UIGraphNodeMeta>& nodes() const { return m_nodes; }
    const std::vector<UIGraphEdgeLink>& edges() const { return m_edges; }
    const std::vector<uint32_t>& roots() const { return m_roots; }

    const std::vector<uint32_t>& neighbors(const uint32_t id) const {
        static const std::vector<uint32_t> empty{};
        const auto it = m_undirectedAdj.find(id);
        return (it != m_undirectedAdj.end()) ? it->second : empty;
    }

    const std::vector<uint32_t>& prerequisites(const uint32_t id) const {
        static const std::vector<uint32_t> empty{};
        const auto it = m_incoming.find(id);
        return (it != m_incoming.end()) ? it->second : empty;
    }

    const std::vector<uint32_t>& dependents(const uint32_t id) const {
        static const std::vector<uint32_t> empty{};
        const auto it = m_outgoing.find(id);
        return (it != m_outgoing.end()) ? it->second : empty;
    }

    // Returns true if `nodeId` can be allocated immediately given `allocated`.
    bool isAvailable(const uint32_t nodeId,
                     const std::unordered_set<uint32_t>& allocated,
                     const UIGraphTraversalMode mode = UIGraphTraversalMode::UndirectedConnected) const {
        if (!hasNode(nodeId) || allocated.count(nodeId) > 0) return false;

        if (mode == UIGraphTraversalMode::UndirectedConnected) {
            if (isRoot(nodeId)) return true;
            for (const uint32_t n : neighbors(nodeId)) {
                if (allocated.count(n) > 0) return true;
            }
            return false;
        }

        const auto& prereqs = prerequisites(nodeId);
        if (prereqs.empty()) return true;

        if (mode == UIGraphTraversalMode::AllPrerequisites) {
            for (const uint32_t p : prereqs) {
                if (allocated.count(p) == 0) return false;
            }
            return true;
        }

        // AnyPrerequisite
        for (const uint32_t p : prereqs) {
            if (allocated.count(p) > 0) return true;
        }
        return false;
    }

    // Computes all currently available (immediately allocatable) unallocated nodes.
    std::unordered_set<uint32_t> computeAvailable(
        const std::unordered_set<uint32_t>& allocated,
        const UIGraphTraversalMode mode = UIGraphTraversalMode::UndirectedConnected) const {
        std::unordered_set<uint32_t> avail;
        for (const auto& node : m_nodes) {
            if (isAvailable(node.id, allocated, mode)) {
                avail.insert(node.id);
            }
        }
        return avail;
    }

    // Computes the shortest ordered list of UNALLOCATED nodes required to reach `targetId` (ending with `targetId`).
    // Returns empty if `targetId` is already allocated or unreachable.
    std::vector<uint32_t> findShortestPath(
        const uint32_t targetId,
        const std::unordered_set<uint32_t>& allocated,
        const UIGraphTraversalMode mode = UIGraphTraversalMode::UndirectedConnected) const {
        if (!hasNode(targetId) || allocated.count(targetId) > 0) return {};

        if (mode == UIGraphTraversalMode::AllPrerequisites) {
            return collectPrerequisiteChain(targetId, allocated);
        }

        // Multi-source BFS from allocated nodes (and roots).
        std::queue<uint32_t> q;
        std::unordered_map<uint32_t, uint32_t> parent;
        std::unordered_set<uint32_t> visited;

        constexpr uint32_t kNoParent = UINT32_MAX;

        auto seed = [&](const uint32_t id) {
            if (visited.insert(id).second) {
                parent[id] = kNoParent;
                q.push(id);
            }
        };

        if (mode == UIGraphTraversalMode::UndirectedConnected) {
            for (const uint32_t a : allocated) {
                if (hasNode(a)) seed(a);
            }
            for (const uint32_t r : m_roots) {
                if (allocated.count(r) == 0) {
                    seed(r);
                }
            }
        } else {
            // AnyPrerequisite: seed from allocated nodes and zero-prerequisite nodes
            for (const uint32_t a : allocated) {
                if (hasNode(a)) seed(a);
            }
            for (const auto& node : m_nodes) {
                if (prerequisites(node.id).empty() && allocated.count(node.id) == 0) {
                    seed(node.id);
                }
            }
        }

        bool found = false;
        while (!q.empty()) {
            const uint32_t cur = q.front();
            q.pop();
            if (cur == targetId) {
                found = true;
                break;
            }
            const auto& nextList = (mode == UIGraphTraversalMode::UndirectedConnected)
                ? neighbors(cur)
                : dependents(cur);
            for (const uint32_t nxt : nextList) {
                if (visited.insert(nxt).second) {
                    parent[nxt] = cur;
                    q.push(nxt);
                }
            }
        }

        if (!found) return {};

        std::vector<uint32_t> path;
        for (uint32_t cur = targetId; cur != kNoParent; ) {
            if (allocated.count(cur) == 0) {
                path.push_back(cur);
            }
            const auto it = parent.find(cur);
            if (it == parent.end()) break;
            cur = it->second;
        }
        std::reverse(path.begin(), path.end());
        return path;
    }

    // Collects all unallocated prerequisites of `targetId` in topological order, ending with `targetId`.
    std::vector<uint32_t> collectPrerequisiteChain(
        const uint32_t targetId,
        const std::unordered_set<uint32_t>& allocated) const {
        if (!hasNode(targetId) || allocated.count(targetId) > 0) return {};

        std::vector<uint32_t> order;
        std::unordered_set<uint32_t> visiting;
        std::unordered_set<uint32_t> visited;

        auto dfs = [&](auto&& self, const uint32_t id) -> void {
            if (allocated.count(id) > 0 || visited.count(id) > 0 || visiting.count(id) > 0) return;
            visiting.insert(id);
            for (const uint32_t pre : prerequisites(id)) {
                self(self, pre);
            }
            visiting.erase(id);
            visited.insert(id);
            order.push_back(id);
        };

        dfs(dfs, targetId);
        return order;
    }

    // Returns all allocated nodes (including `nodeId`) that would become orphaned if `nodeId` were removed.
    std::unordered_set<uint32_t> collectDependentSubgraph(
        const uint32_t nodeId,
        const std::unordered_set<uint32_t>& allocated,
        const UIGraphTraversalMode mode = UIGraphTraversalMode::UndirectedConnected) const {
        std::unordered_set<uint32_t> removed;
        if (allocated.count(nodeId) == 0) return removed;

        if (mode == UIGraphTraversalMode::UndirectedConnected) {
            // BFS from all remaining allocated roots without crossing `nodeId`.
            std::unordered_set<uint32_t> stillConnected;
            std::queue<uint32_t> q;
            for (const uint32_t r : m_roots) {
                if (r != nodeId && allocated.count(r) > 0) {
                    if (stillConnected.insert(r).second) q.push(r);
                }
            }
            while (!q.empty()) {
                const uint32_t cur = q.front();
                q.pop();
                for (const uint32_t n : neighbors(cur)) {
                    if (n != nodeId && allocated.count(n) > 0 && stillConnected.insert(n).second) {
                        q.push(n);
                    }
                }
            }
            for (const uint32_t a : allocated) {
                if (stillConnected.count(a) == 0) {
                    removed.insert(a);
                }
            }
            return removed;
        }

        // Directed modes: iteratively remove allocated dependents whose prerequisite invariant breaks.
        removed.insert(nodeId);
        bool changed = true;
        while (changed) {
            changed = false;
            for (const uint32_t a : allocated) {
                if (removed.count(a) > 0) continue;
                const auto& prereqs = prerequisites(a);
                if (prereqs.empty()) continue;

                bool broken = false;
                if (mode == UIGraphTraversalMode::AllPrerequisites) {
                    for (const uint32_t p : prereqs) {
                        if (removed.count(p) > 0 || allocated.count(p) == 0) {
                            broken = true;
                            break;
                        }
                    }
                } else {
                    // AnyPrerequisite: broken if NO remaining allocated prereq exists
                    bool anyAlive = false;
                    for (const uint32_t p : prereqs) {
                        if (allocated.count(p) > 0 && removed.count(p) == 0) {
                            anyAlive = true;
                            break;
                        }
                    }
                    broken = !anyAlive;
                }

                if (broken) {
                    removed.insert(a);
                    changed = true;
                }
            }
        }
        return removed;
    }

    // Returns true iff removing `nodeId` alone leaves zero orphaned allocated nodes.
    bool canRemoveWithoutOrphans(
        const uint32_t nodeId,
        const std::unordered_set<uint32_t>& allocated,
        const UIGraphTraversalMode mode = UIGraphTraversalMode::UndirectedConnected) const {
        if (allocated.count(nodeId) == 0) return false;
        const auto dep = collectDependentSubgraph(nodeId, allocated, mode);
        return dep.size() == 1 && dep.count(nodeId) == 1;
    }

    // Case-insensitive search across node title, searchText, and tags, with optional required tag filter.
    std::vector<uint32_t> matchNodes(const std::string& query,
                                     const std::vector<std::string>& requiredTags = {}) const {
        const std::string qLower = toLower(query);
        std::vector<std::string> reqLower;
        reqLower.reserve(requiredTags.size());
        for (const auto& t : requiredTags) {
            if (!t.empty()) reqLower.push_back(toLower(t));
        }

        std::vector<uint32_t> matches;
        if (qLower.empty() && reqLower.empty()) return matches;

        for (const auto& node : m_nodes) {
            if (!reqLower.empty()) {
                bool allTagsMatch = true;
                for (const auto& req : reqLower) {
                    bool foundTag = false;
                    for (const auto& nt : node.tags) {
                        if (toLower(nt) == req) {
                            foundTag = true;
                            break;
                        }
                    }
                    if (!foundTag) {
                        allTagsMatch = false;
                        break;
                    }
                }
                if (!allTagsMatch) continue;
            }

            if (!qLower.empty()) {
                bool textHit = (toLower(node.title).find(qLower) != std::string::npos) ||
                               (toLower(node.searchText).find(qLower) != std::string::npos);
                if (!textHit) {
                    for (const auto& nt : node.tags) {
                        if (toLower(nt).find(qLower) != std::string::npos) {
                            textHit = true;
                            break;
                        }
                    }
                }
                if (!textHit) continue;
            }

            matches.push_back(node.id);
        }
        return matches;
    }

private:
    static void pushUnique(std::vector<uint32_t>& vec, const uint32_t value) {
        if (std::find(vec.begin(), vec.end(), value) == vec.end()) {
            vec.push_back(value);
        }
    }

    static std::string toLower(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (const unsigned char c : s) {
            out.push_back(static_cast<char>(std::tolower(c)));
        }
        return out;
    }

    std::vector<UIGraphNodeMeta> m_nodes{};
    std::unordered_map<uint32_t, size_t> m_nodeIndex{};
    std::vector<UIGraphEdgeLink> m_edges{};
    std::unordered_map<uint32_t, std::vector<uint32_t>> m_undirectedAdj{};
    std::unordered_map<uint32_t, std::vector<uint32_t>> m_outgoing{};
    std::unordered_map<uint32_t, std::vector<uint32_t>> m_incoming{};
    std::vector<uint32_t> m_roots{};
};

} // namespace UI

namespace Component {
    using UIGraphTopology = UI::UIGraphTopology;
} // namespace Component

} // namespace Lu
