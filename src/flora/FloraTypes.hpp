#pragma once

#include "Vertex.hpp"

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace Lu {
namespace Flora {

    constexpr float kPi    = 3.14159265358979323846f;
    constexpr float kTwoPi = 6.28318530717958647692f;
    constexpr float kGoldenAngleRad = 2.39996322972865332f; // ~137.508 deg phyllotaxis

    enum class LodLevel : uint8_t {
        LOD0 = 0, // Hero / close-up (0 - 35 m)
        LOD1 = 1, // Mid-distance (35 - 95 m)
        LOD2 = 2  // Distant horizon (95 - 220 m)
    };

    enum class CollarMode : uint8_t {
        None = 0,             // Legacy tuck + base cap
        ProjectedSkirt,       // Parent-inscribed clamp + conformal elliptical collar + normal blend
        ProjectedSkirtWelded  // Conformal projected skirt + deep core anchor + seamless normal transfer
    };

    enum class GrowthSolver : uint8_t {
        RecursiveGrammar = 0,      // Multi-order recursive branching with fBm splines & forking
        HybridSpaceColonization    // Guided by crown attraction points & sibling self-avoidance
    };

    struct MeshData {
        std::vector<Lu::Vertex::Mesh> vertices{};
        std::vector<uint32_t> indices{};

        bool empty() const { return vertices.empty() || indices.empty(); }
        uint32_t triangleCount() const { return static_cast<uint32_t>(indices.size() / 3u); }

        void append(const MeshData& other) {
            const uint32_t base = static_cast<uint32_t>(vertices.size());
            vertices.insert(vertices.end(), other.vertices.begin(), other.vertices.end());
            indices.reserve(indices.size() + other.indices.size());
            for (uint32_t idx : other.indices) {
                indices.push_back(base + idx);
            }
        }
    };

    // Per-vertex skeletal & wind-hierarchy metadata (consumed by Phase 4 SkeletonBuilder & GPU wind)
    struct VertexSkinHint {
        int32_t branchIndex{0};      // Index into FloraBuildResult::branches
        float arcT{0.0f};            // Normalized position along branch spine [0, 1]
        uint8_t hierarchyDepth{0};   // 0 = trunk, 1 = primary bough, 2 = limb, 3 = twig/leaf
        float windStiffness{0.0f};   // Macro bend factor [0 = root locked, 1 = crown tip]
        float flutterWeight{0.0f};   // Leaf edge flutter amplitude [0 = stem, 1 = leaf tip]
    };

    struct BranchSpineNode {
        glm::vec3 position{0.0f};
        glm::vec3 tangent{0.0f, 1.0f, 0.0f};
        float radius{0.1f};
        float arcLength{0.0f}; // Cumulative length from branch base
        float normalizedT{0.0f};
    };

    struct BranchRecord {
        int32_t parentBranch{-1};     // Always < own index (-1 for root trunk)
        float parentAttachT{0.0f};    // Normalized t along parent where this branch attaches
        uint8_t depth{0};             // 0 = trunk, 1 = bough, 2 = limb, 3 = twig
        float totalLength{0.0f};
        float baseRadius{0.1f};
        std::vector<BranchSpineNode> spine{};
    };

    struct Bounds3D {
        glm::vec3 minPt{0.0f};
        glm::vec3 maxPt{0.0f};
        glm::vec3 center{0.0f};
        float radius{0.0f};
    };

    // Surface query sample shared between Phase 3 cliffs and Phase 4 climbing vines
    struct SurfaceSample {
        glm::vec3 position{0.0f};
        glm::vec3 normal{0.0f, 1.0f, 0.0f};
        float distance{0.0f};
    };

    // Complete procedural flora output: separate wood (opaque bark) and foliage (alpha-cutout cards)
    // plus branch spine hierarchy & per-vertex skinning/wind hints for Phase 4.
    struct FloraBuildResult {
        MeshData woodMesh{};
        MeshData foliageMesh{};
        std::vector<BranchRecord> branches{};
        std::vector<VertexSkinHint> woodSkinHints{};
        std::vector<VertexSkinHint> foliageSkinHints{};
        Bounds3D bounds{};

        uint32_t totalTriangles() const {
            return woodMesh.triangleCount() + foliageMesh.triangleCount();
        }

        void computeBounds() {
            glm::vec3 lo(std::numeric_limits<float>::max());
            glm::vec3 hi(std::numeric_limits<float>::lowest());
            bool any = false;
            auto expand = [&](const MeshData& m) {
                for (const auto& v : m.vertices) {
                    lo = glm::min(lo, v.position);
                    hi = glm::max(hi, v.position);
                    any = true;
                }
            };
            expand(woodMesh);
            expand(foliageMesh);
            if (!any) {
                bounds = {};
                return;
            }
            bounds.minPt = lo;
            bounds.maxPt = hi;
            bounds.center = (lo + hi) * 0.5f;
            float maxR2 = 0.0f;
            auto checkR = [&](const MeshData& m) {
                for (const auto& v : m.vertices) {
                    const glm::vec3 d = v.position - bounds.center;
                    maxR2 = std::max(maxR2, glm::dot(d, d));
                }
            };
            checkR(woodMesh);
            checkR(foliageMesh);
            bounds.radius = std::sqrt(maxR2);
        }
    };

    // Deterministic RNG & 3D noise helpers shared across Lu::Flora
    namespace Math {

        struct Rng {
            uint32_t state{0x12345678u};

            explicit Rng(uint32_t seed) : state(seed ? seed : 0x9e3779b9u) {}

            uint32_t nextU32() {
                uint32_t x = state;
                x ^= x << 13;
                x ^= x >> 17;
                x ^= x << 5;
                state = x;
                return x;
            }

            float nextFloat() {
                return static_cast<float>(nextU32() & 0x00ffffffu) / static_cast<float>(0x01000000u);
            }

            float range(float lo, float hi) {
                return lo + (hi - lo) * nextFloat();
            }

            int rangeInt(int lo, int hiInclusive) {
                if (hiInclusive <= lo) return lo;
                return lo + static_cast<int>(nextU32() % static_cast<uint32_t>(hiInclusive - lo + 1));
            }
        };

        inline float smoothstep(float e0, float e1, float x) {
            const float t = std::clamp((x - e0) / std::max(e1 - e0, 1e-6f), 0.0f, 1.0f);
            return t * t * (3.0f - 2.0f * t);
        }

        // Smooth 3D value noise in [-1, 1]
        inline float noise3(const glm::vec3& p, uint32_t seed) {
            const glm::vec3 i = glm::floor(p);
            const glm::vec3 f = p - i;
            const glm::vec3 u = f * f * (3.0f - 2.0f * f);

            auto sample = [&](int dx, int dy, int dz) {
                const int cx = static_cast<int>(i.x) + dx;
                const int cy = static_cast<int>(i.y) + dy;
                const int cz = static_cast<int>(i.z) + dz;
                uint32_t h = seed * 0x9e3779b9u
                           ^ (static_cast<uint32_t>(cx) * 374761393u)
                           ^ (static_cast<uint32_t>(cy) * 668265263u)
                           ^ (static_cast<uint32_t>(cz) * 2147483647u);
                h = (h ^ (h >> 13)) * 1274126177u;
                h ^= (h >> 16);
                return static_cast<float>(h & 0x00ffffffu) / static_cast<float>(0x01000000u);
            };

            const float n000 = sample(0, 0, 0), n100 = sample(1, 0, 0);
            const float n010 = sample(0, 1, 0), n110 = sample(1, 1, 0);
            const float n001 = sample(0, 0, 1), n101 = sample(1, 0, 1);
            const float n011 = sample(0, 1, 1), n111 = sample(1, 1, 1);

            const float nx00 = glm::mix(n000, n100, u.x);
            const float nx10 = glm::mix(n010, n110, u.x);
            const float nx01 = glm::mix(n001, n101, u.x);
            const float nx11 = glm::mix(n011, n111, u.x);

            const float nxy0 = glm::mix(nx00, nx10, u.y);
            const float nxy1 = glm::mix(nx01, nx11, u.y);
            return glm::mix(nxy0, nxy1, u.z) * 2.0f - 1.0f;
        }

        inline float fbm3(const glm::vec3& p, int octaves, uint32_t seed) {
            float sum = 0.0f;
            float amp = 0.5f;
            float norm = 0.0f;
            glm::vec3 q = p;
            for (int i = 0; i < octaves; ++i) {
                sum += noise3(q, seed + static_cast<uint32_t>(i) * 97u) * amp;
                norm += amp;
                q *= 2.03f;
                amp *= 0.5f;
            }
            return sum / std::max(norm, 1e-6f);
        }

        // Smooth 3D vector fBm in [-1, 1]^3 for multi-octave organic branch curvature
        inline glm::vec3 fbm3Vec(const glm::vec3& p, int octaves, uint32_t seed) {
            return glm::vec3(
                fbm3(p, octaves, seed + 13u),
                fbm3(p + glm::vec3(17.3f, -9.1f, 5.7f), octaves, seed + 157u),
                fbm3(p + glm::vec3(-11.4f, 23.8f, -14.2f), octaves, seed + 313u)
            );
        }

        // Centripetal-like Catmull-Rom interpolation for smooth branch spine refinement
        inline glm::vec3 catmullRom(const glm::vec3& p0, const glm::vec3& p1,
                                    const glm::vec3& p2, const glm::vec3& p3, float t) {
            const float t2 = t * t;
            const float t3 = t2 * t;
            return 0.5f * (
                (2.0f * p1) +
                (-p0 + p2) * t +
                (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
                (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3
            );
        }

        // Strict LuEngine VK_FRONT_FACE_CLOCKWISE triangle append:
        // Ensures dot(cross(p1 - p0, p2 - p0), outwardHint) <= 0.
        inline void appendOrientedTri(MeshData& out,
                                      const glm::vec3& p0, const glm::vec3& n0, const glm::vec4& c0, const glm::vec2& uv0,
                                      const glm::vec3& p1, const glm::vec3& n1, const glm::vec4& c1, const glm::vec2& uv1,
                                      const glm::vec3& p2, const glm::vec3& n2, const glm::vec4& c2, const glm::vec2& uv2,
                                      const glm::vec3& outwardHint) {
            const glm::vec3 cr = glm::cross(p1 - p0, p2 - p0);
            if (glm::dot(cr, cr) < 1e-12f) return;

            auto safeNorm = [](const glm::vec3& v) {
                const float l = glm::length(v);
                return (l > 1e-6f) ? (v / l) : glm::vec3(0.0f, 1.0f, 0.0f);
            };

            const uint32_t base = static_cast<uint32_t>(out.vertices.size());
            out.vertices.push_back({p0, safeNorm(n0), c0, uv0});
            out.vertices.push_back({p1, safeNorm(n1), c1, uv1});
            out.vertices.push_back({p2, safeNorm(n2), c2, uv2});

            if (glm::dot(cr, outwardHint) > 0.0f) {
                out.indices.push_back(base + 0u);
                out.indices.push_back(base + 2u);
                out.indices.push_back(base + 1u);
            } else {
                out.indices.push_back(base + 0u);
                out.indices.push_back(base + 1u);
                out.indices.push_back(base + 2u);
            }
        }

        // Indexed CW triangle emission using existing vertex indices
        inline void emitCwTriIndices(MeshData& out, uint32_t i0, uint32_t i1, uint32_t i2,
                                     const glm::vec3& outwardHint) {
            const glm::vec3& p0 = out.vertices[i0].position;
            const glm::vec3& p1 = out.vertices[i1].position;
            const glm::vec3& p2 = out.vertices[i2].position;
            const glm::vec3 cr = glm::cross(p1 - p0, p2 - p0);
            if (glm::dot(cr, cr) < 1e-12f) return;
            if (glm::dot(cr, outwardHint) > 0.0f) {
                out.indices.push_back(i0);
                out.indices.push_back(i2);
                out.indices.push_back(i1);
            } else {
                out.indices.push_back(i0);
                out.indices.push_back(i1);
                out.indices.push_back(i2);
            }
        }

    } // namespace Math

} // namespace Flora
} // namespace Lu
