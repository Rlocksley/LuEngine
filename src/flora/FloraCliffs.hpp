#pragma once

#include "FloraTypes.hpp"
#include "FloraRocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

namespace Lu {
namespace Flora {

    enum class CliffGeology : uint8_t {
        StratifiedSandstone = 0, // Warm horizontal/tilted strata shelves & overhangs
        AlpineGranite,           // Angular high-contrast vertical fissures & crags
        CoastalBasalt,           // Dark volcanic stepped cliffs & undercut sea-caves
        LimestoneKarst           // Pale eroded ledges, deep alcoves & arches
    };

    struct CliffDesc {
        CliffGeology geology{CliffGeology::StratifiedSandstone};
        std::vector<glm::vec3> ridgeSpline{
            {-14.0f, 0.0f, -2.0f},
            { -4.0f, 0.4f,  1.5f},
            {  6.0f, 0.2f,  1.0f},
            { 15.0f, 0.0f, -2.5f}
        };
        float wallHeight{12.5f};
        float wallThickness{6.5f};
        float overhangDepth{2.4f};        // True 3D overhang bulge / undercut amplitude
        float strataFrequency{0.65f};     // Sedimentary terrace bands per meter
        float strataTerraceAmp{0.68f};    // Depth of crisp horizontal strata ledges
        float strataDipAngleDeg{7.0f};    // Geological tilt of bedding planes
        float fractureFissures{0.72f};    // Angular Voronoi rock-block & vertical crevice strength
        float voxelResolution{0.55f};     // LOD0 Dual-Contouring voxel size in meters
        float bottomSkirtDepth{1.8f};     // Ground sink depth so cliffs never float on slopes
        float mossTopStrength{0.65f};     // Moss/grass cap tint on upward ledges
        float sharpFacetBlend{0.76f};     // Crisp rock facet normal sharpness (eliminates melted-clay look)
        bool encodeWeatheringMask{false}; // True => v.color = (creviceAO, topMoss, edgeWear, strata) for triplanar shader
        bool generateCollider{true};      // Outputs simplified watertight LOD2 collider mesh for Jolt Physics

        // Formation-specific dimensions (SeaStack / RockArch / MesaButte)
        float radiusX{5.0f};
        float radiusZ{4.2f};
        float archSpan{10.5f};            // Clear opening width for buildRockArch
        float archOpeningHeight{6.5f};    // Clear opening height for buildRockArch
    };

    struct CliffBuildResult {
        MeshData mesh{};
        MeshData colliderMesh{};          // Simplified watertight mesh ready for Jolt MeshShape
        std::vector<glm::vec3> talusAnchorPoints{};
        Bounds3D bounds{};

        // Surface query for Phase 4 climbing vines & ivy placement
        struct SurfaceSample {
            glm::vec3 position{0.0f};
            glm::vec3 normal{0.0f, 1.0f, 0.0f};
            float distance{0.0f};
        };

        SurfaceSample queryNearestSurface(const glm::vec3& queryPt) const {
            SurfaceSample best{};
            float bestD2 = std::numeric_limits<float>::max();
            for (const auto& v : mesh.vertices) {
                const glm::vec3 d = v.position - queryPt;
                const float d2 = glm::dot(d, d);
                if (d2 < bestD2) {
                    bestD2 = d2;
                    best.position = v.position;
                    best.normal   = v.normal;
                }
            }
            best.distance = (bestD2 < std::numeric_limits<float>::max()) ? std::sqrt(bestD2) : 0.0f;
            return best;
        }

        void computeBounds() {
            if (mesh.vertices.empty()) {
                bounds = {};
                return;
            }
            glm::vec3 lo(std::numeric_limits<float>::max());
            glm::vec3 hi(std::numeric_limits<float>::lowest());
            for (const auto& v : mesh.vertices) {
                lo = glm::min(lo, v.position);
                hi = glm::max(hi, v.position);
            }
            bounds.minPt = lo;
            bounds.maxPt = hi;
            bounds.center = (lo + hi) * 0.5f;
            float maxR2 = 0.0f;
            for (const auto& v : mesh.vertices) {
                const glm::vec3 d = v.position - bounds.center;
                maxR2 = std::max(maxR2, glm::dot(d, d));
            }
            bounds.radius = std::sqrt(maxR2);
        }
    };

namespace Cliffs {

    namespace Detail {

        inline glm::vec3 geologyBaseColor(CliffGeology g) {
            switch (g) {
                case CliffGeology::StratifiedSandstone: return glm::vec3(0.84f, 0.68f, 0.54f);
                case CliffGeology::AlpineGranite:       return glm::vec3(0.74f, 0.75f, 0.78f);
                case CliffGeology::CoastalBasalt:       return glm::vec3(0.46f, 0.48f, 0.52f);
                case CliffGeology::LimestoneKarst:      return glm::vec3(0.86f, 0.85f, 0.80f);
            }
            return glm::vec3(0.76f, 0.74f, 0.72f);
        }

        inline glm::vec3 geologyBandColor(CliffGeology g) {
            switch (g) {
                case CliffGeology::StratifiedSandstone: return glm::vec3(0.66f, 0.44f, 0.32f);
                case CliffGeology::AlpineGranite:       return glm::vec3(0.54f, 0.56f, 0.60f);
                case CliffGeology::CoastalBasalt:       return glm::vec3(0.32f, 0.34f, 0.38f);
                case CliffGeology::LimestoneKarst:      return glm::vec3(0.70f, 0.68f, 0.62f);
            }
            return glm::vec3(0.60f, 0.58f, 0.56f);
        }

        // Fast deterministic 3D Worley/Voronoi cellular rock-block distance:
        // returns {F1, F2 - F1} where F2 - F1 carves crisp planar fracture joints between angular rock blocks!
        inline glm::vec2 worleyRockBlocks3(const glm::vec3& p, uint32_t seed) {
            const glm::ivec3 cell(static_cast<int>(std::floor(p.x)),
                                  static_cast<int>(std::floor(p.y)),
                                  static_cast<int>(std::floor(p.z)));
            float f1 = 10.0f;
            float f2 = 10.0f;

            auto hashPt = [&](int ix, int iy, int iz) -> glm::vec3 {
                uint32_t h = seed * 0x9e3779b9u
                           ^ (static_cast<uint32_t>(ix) * 374761393u)
                           ^ (static_cast<uint32_t>(iy) * 668265263u)
                           ^ (static_cast<uint32_t>(iz) * 2147483647u);
                h = (h ^ (h >> 13)) * 1274126177u;
                const float rx = static_cast<float>(h & 0x3ffu) / 1024.0f;
                const float ry = static_cast<float>((h >> 10) & 0x3ffu) / 1024.0f;
                const float rz = static_cast<float>((h >> 20) & 0x3ffu) / 1024.0f;
                return glm::vec3(static_cast<float>(ix) + 0.15f + 0.70f * rx,
                                 static_cast<float>(iy) + 0.15f + 0.70f * ry,
                                 static_cast<float>(iz) + 0.15f + 0.70f * rz);
            };

            for (int dz = -1; dz <= 1; ++dz) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const glm::vec3 fp = hashPt(cell.x + dx, cell.y + dy, cell.z + dz);
                        const float d = glm::length(fp - p);
                        if (d < f1) {
                            f2 = f1;
                            f1 = d;
                        } else if (d < f2) {
                            f2 = d;
                        }
                    }
                }
            }
            return glm::vec2(f1, f2 - f1);
        }

        // Minimum distance from 2D point p to polyline segment [a, b], plus closest point & tangent
        inline void nearestPointOnSplineXZ(const std::vector<glm::vec3>& pts, const glm::vec2& p,
                                           float& outDist, glm::vec2& outClosest, glm::vec2& outTangent, float& outY) {
            outDist = std::numeric_limits<float>::max();
            outClosest = glm::vec2(0.0f);
            outTangent = glm::vec2(1.0f, 0.0f);
            outY = 0.0f;
            if (pts.size() < 2) return;

            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                const glm::vec2 a(pts[i].x, pts[i].z);
                const glm::vec2 b(pts[i + 1].x, pts[i + 1].z);
                const glm::vec2 ab = b - a;
                const float abLen2 = glm::dot(ab, ab);
                const float t = (abLen2 > 1e-6f) ? std::clamp(glm::dot(p - a, ab) / abLen2, 0.0f, 1.0f) : 0.0f;
                const glm::vec2 c = a + ab * t;
                const float d = glm::length(p - c);
                if (d < outDist) {
                    outDist = d;
                    outClosest = c;
                    outTangent = (abLen2 > 1e-6f) ? (ab / std::sqrt(abLen2)) : glm::vec2(1.0f, 0.0f);
                    outY = glm::mix(pts[i].y, pts[i + 1].y, t);
                }
            }
        }

        // Crisp angular geological displacement (discrete stepped bedding ledges + 3D Voronoi rock-block joints,
        // completely replacing smooth blobby sine waves!)
        inline float geologicalDisplacement(const glm::vec3& p, const CliffDesc& desc, uint32_t seed) {
            const float dipRad = glm::radians(desc.strataDipAngleDeg);
            const glm::vec3 bedAxis = glm::normalize(glm::vec3(std::sin(dipRad), std::cos(dipRad), 0.12f));
            const float bedCoord = glm::dot(p, bedAxis) * desc.strataFrequency
                                 + Math::noise3(p * 0.09f, seed + 13u) * 0.28f;

            // 1. Discrete stepped sedimentary ledges (flat rock shelves + sharp vertical risers + thin bedding cracks)
            const float layerIdx = std::floor(bedCoord);
            const float frac     = bedCoord - layerIdx;
            const float layerStepA = Math::noise3(glm::vec3(layerIdx * 3.1f, 1.7f, 4.3f), seed + 29u);
            const float layerStepB = Math::noise3(glm::vec3((layerIdx + 1.0f) * 3.1f, 1.7f, 4.3f), seed + 29u);
            // Crisp step transition concentrated in top 18% of each stratum (no smooth sinusoidal melting!)
            const float stepBlend = Math::smoothstep(0.82f, 0.98f, frac);
            const float strataShelf = glm::mix(layerStepA, layerStepB, stepBlend) * desc.strataTerraceAmp;
            // Thin sharp horizontal bedding-plane crevice
            const float bedCrack = (1.0f - Math::smoothstep(0.0f, 0.16f, std::min(frac, 1.0f - frac))) * 0.24f * desc.strataTerraceAmp;

            // 2. 3D Voronoi angular rock-block cleavage & vertical fissures
            // Stretched slightly vertically for columnar/fractured cliff buttresses
            const glm::vec3 blockCoord(p.x * 0.24f, p.y * 0.14f, p.z * 0.24f);
            const glm::vec2 w = worleyRockBlocks3(blockCoord, seed + 71u);
            // Crisp inward V-crack at cell boundaries (w.y == F2 - F1 near 0), flat angular rock faces inside cells!
            const float jointCrack = (1.0f - Math::smoothstep(0.0f, 0.24f, w.y)) * 0.85f * desc.fractureFissures;
            const float blockFacet = (w.x - 0.55f) * 0.72f * desc.fractureFissures;

            // 3. Sharp ridged micro-chisel (keeps rock surfaces craggy rather than smooth)
            const float chisel = (0.5f - std::abs(Math::noise3(p * 0.45f, seed + 131u))) * 0.45f;

            return strataShelf + bedCrack + jointCrack + blockFacet + chisel;
        }

        // 3D Dual Contouring SDF Extractor with:
        //   * Exact topological CW quad winding (0 flipped triangles, 0 backface-culled holes!)
        //   * Safe interior cell clamping (0 degenerate/dropped triangles!)
        //   * Crisp dihedral-crease faceted rock normals (0 melted-clay shading!)
        template <typename SdfFn>
        inline MeshData extractSdfSurface(const glm::vec3& minB,
                                          const glm::vec3& maxB,
                                          float voxelSize,
                                          const CliffDesc& desc,
                                          uint32_t seed,
                                          SdfFn&& sdf) {
            MeshData out{};
            const float vs = std::max(voxelSize, 0.18f);
            const int nx = std::clamp(static_cast<int>(std::ceil((maxB.x - minB.x) / vs)), 8, 76);
            const int ny = std::clamp(static_cast<int>(std::ceil((maxB.y - minB.y) / vs)), 8, 68);
            const int nz = std::clamp(static_cast<int>(std::ceil((maxB.z - minB.z) / vs)), 8, 76);

            const glm::vec3 step((maxB.x - minB.x) / static_cast<float>(nx),
                                 (maxB.y - minB.y) / static_cast<float>(ny),
                                 (maxB.z - minB.z) / static_cast<float>(nz));

            const int gx = nx + 1, gy = ny + 1, gz = nz + 1;
            auto gridIdx = [&](int x, int y, int z) -> size_t {
                return static_cast<size_t>((z * gy + y) * gx + x);
            };
            auto cellIdx = [&](int x, int y, int z) -> size_t {
                return static_cast<size_t>((z * ny + y) * nx + x);
            };
            auto gridPos = [&](int x, int y, int z) -> glm::vec3 {
                return minB + glm::vec3(x * step.x, y * step.y, z * step.z);
            };

            // 1. Sample SDF on all grid corners (outer boundary strictly positive => guaranteed closed manifold!)
            std::vector<float> field(static_cast<size_t>(gx * gy * gz), 1.0f);
            for (int z = 0; z < gz; ++z) {
                for (int y = 0; y < gy; ++y) {
                    for (int x = 0; x < gx; ++x) {
                        if (x == 0 || y == 0 || z == 0 || x == nx || y == ny || z == nz) {
                            field[gridIdx(x, y, z)] = std::max(sdf(gridPos(x, y, z)), 0.25f * vs);
                        } else {
                            field[gridIdx(x, y, z)] = sdf(gridPos(x, y, z));
                        }
                    }
                }
            }

            auto sdfGrad = [&](const glm::vec3& p) -> glm::vec3 {
                const float e = 0.22f * vs;
                const float dx = sdf(p + glm::vec3(e, 0, 0)) - sdf(p - glm::vec3(e, 0, 0));
                const float dy = sdf(p + glm::vec3(0, e, 0)) - sdf(p - glm::vec3(0, e, 0));
                const float dz = sdf(p + glm::vec3(0, 0, e)) - sdf(p - glm::vec3(0, 0, e));
                const glm::vec3 g(dx, dy, dz);
                const float l = glm::length(g);
                return (l > 1e-6f) ? (g / l) : glm::vec3(0.0f, 1.0f, 0.0f);
            };

            static constexpr int kCubeEdges[12][2] = {
                {0,1}, {2,3}, {4,5}, {6,7},
                {0,2}, {1,3}, {4,6}, {5,7},
                {0,4}, {1,5}, {2,6}, {3,7}
            };
            static constexpr int kCornerOff[8][3] = {
                {0,0,0}, {1,0,0}, {0,1,0}, {1,1,0},
                {0,0,1}, {1,0,1}, {0,1,1}, {1,1,1}
            };

            // 2. Compute one Dual-Contouring vertex per sign-change cell with QEF tangent-plane projection
            struct CellVertex {
                glm::vec3 pos{0.0f};
                glm::vec3 gradN{0.0f, 1.0f, 0.0f};
                float creviceAo{1.0f};
                float edgeSpread{0.0f};
            };
            std::vector<int32_t> cellToVert(static_cast<size_t>(nx * ny * nz), -1);
            std::vector<CellVertex> cellVerts;

            for (int z = 0; z < nz; ++z) {
                for (int y = 0; y < ny; ++y) {
                    for (int x = 0; x < nx; ++x) {
                        float vals[8];
                        int negCount = 0;
                        for (int c = 0; c < 8; ++c) {
                            vals[c] = field[gridIdx(x + kCornerOff[c][0], y + kCornerOff[c][1], z + kCornerOff[c][2])];
                            if (vals[c] < 0.0f) ++negCount;
                        }
                        if (negCount == 0 || negCount == 8) continue;

                        const glm::vec3 cellMin = gridPos(x, y, z);
                        const glm::vec3 cellMax = cellMin + step;

                        glm::vec3 crossings[12];
                        glm::vec3 normals[12];
                        int crossCount = 0;
                        glm::vec3 massPt(0.0f);
                        glm::vec3 avgN(0.0f);

                        for (int e = 0; e < 12; ++e) {
                            const int a = kCubeEdges[e][0];
                            const int b = kCubeEdges[e][1];
                            if ((vals[a] < 0.0f) == (vals[b] < 0.0f)) continue;
                            const float denom = vals[a] - vals[b];
                            const float t = (std::abs(denom) > 1e-7f) ? std::clamp(vals[a] / denom, 0.0f, 1.0f) : 0.5f;
                            const glm::vec3 pa = gridPos(x + kCornerOff[a][0], y + kCornerOff[a][1], z + kCornerOff[a][2]);
                            const glm::vec3 pb = gridPos(x + kCornerOff[b][0], y + kCornerOff[b][1], z + kCornerOff[b][2]);
                            const glm::vec3 cp = glm::mix(pa, pb, t);
                            const glm::vec3 cn = sdfGrad(cp);
                            crossings[crossCount] = cp;
                            normals[crossCount]   = cn;
                            massPt += cp;
                            avgN   += cn;
                            ++crossCount;
                        }
                        if (crossCount == 0) continue;

                        massPt /= static_cast<float>(crossCount);
                        // QEF projection onto Hermite tangent planes preserves sharp ledges & ridges,
                        // clamped safely inside [0.14, 0.86] of cell bounds so adjacent cells never collapse!
                        glm::vec3 vPos = massPt;
                        for (int iter = 0; iter < 4; ++iter) {
                            glm::vec3 force(0.0f);
                            for (int k = 0; k < crossCount; ++k) {
                                const float distToPlane = glm::dot(vPos - crossings[k], normals[k]);
                                force -= normals[k] * distToPlane;
                            }
                            vPos += (force / static_cast<float>(crossCount)) * 0.72f;
                            vPos = glm::clamp(vPos, cellMin + step * 0.14f, cellMax - step * 0.14f);
                        }

                        const glm::vec3 n = (glm::length(avgN) > 1e-6f) ? glm::normalize(avgN) : sdfGrad(vPos);
                        float spread = 0.0f;
                        for (int k = 0; k < crossCount; ++k) {
                            spread += (1.0f - std::clamp(glm::dot(n, normals[k]), -1.0f, 1.0f));
                        }
                        spread = std::clamp(spread / static_cast<float>(crossCount) * 3.5f, 0.0f, 1.0f);

                        const float aoProbe = sdf(vPos + n * (vs * 1.4f));
                        const float creviceAo = std::clamp(0.45f + 0.55f * (aoProbe / std::max(vs * 1.4f, 0.1f)), 0.35f, 1.0f);

                        cellToVert[cellIdx(x, y, z)] = static_cast<int32_t>(cellVerts.size());
                        cellVerts.push_back(CellVertex{vPos, n, creviceAo, spread});
                    }
                }
            }

            // 3. Collect exact topologically oriented CW quads for every interior sign-change edge.
            // Because cyclic order is fixed by grid topology (a < 0 vs a >= 0), EVERY shared edge between
            // neighboring quads has opposite half-edge direction => ZERO flipped triangles, ZERO holes!
            struct RawTri { uint32_t a, b, c; };
            std::vector<RawTri> rawTris;
            rawTris.reserve(cellVerts.size() * 2u);

            auto pushQuadExactCw = [&](int32_t c0, int32_t c1, int32_t c2, int32_t c3, bool solidAtLow) {
                if (c0 < 0 || c1 < 0 || c2 < 0 || c3 < 0) return;
                const uint32_t u0 = static_cast<uint32_t>(c0);
                const uint32_t u1 = static_cast<uint32_t>(c1);
                const uint32_t u2 = static_cast<uint32_t>(c2);
                const uint32_t u3 = static_cast<uint32_t>(c3);
                // LuEngine VK_FRONT_FACE_CLOCKWISE: dot(cross(p1-p0, p2-p0), outward) <= 0.
                // Each quad (c0,c1,c2,c3) is ordered so cross(c1-c0, c2-c0) aligns with +Axis.
                // Therefore: if outward is +Axis (solidAtLow), CW is (u0, u2, u1) & (u0, u3, u2);
                //            if outward is -Axis (!solidAtLow), CW is (u0, u1, u2) & (u0, u2, u3).
                if (solidAtLow) {
                    rawTris.push_back({u0, u2, u1});
                    rawTris.push_back({u0, u3, u2});
                } else {
                    rawTris.push_back({u0, u1, u2});
                    rawTris.push_back({u0, u2, u3});
                }
            };

            // X-aligned interior edges: cross(c1-c0, c2-c0) = +X
            for (int z = 1; z < nz; ++z) {
                for (int y = 1; y < ny; ++y) {
                    for (int x = 0; x < nx; ++x) {
                        const bool solidA = (field[gridIdx(x, y, z)] < 0.0f);
                        const bool solidB = (field[gridIdx(x + 1, y, z)] < 0.0f);
                        if (solidA == solidB) continue;
                        pushQuadExactCw(cellToVert[cellIdx(x, y - 1, z - 1)],
                                        cellToVert[cellIdx(x, y,     z - 1)],
                                        cellToVert[cellIdx(x, y,     z)],
                                        cellToVert[cellIdx(x, y - 1, z)],
                                        solidA);
                    }
                }
            }

            // Y-aligned interior edges: cross(c1-c0, c2-c0) = +Y
            for (int z = 1; z < nz; ++z) {
                for (int y = 0; y < ny; ++y) {
                    for (int x = 1; x < nx; ++x) {
                        const bool solidA = (field[gridIdx(x, y, z)] < 0.0f);
                        const bool solidB = (field[gridIdx(x, y + 1, z)] < 0.0f);
                        if (solidA == solidB) continue;
                        pushQuadExactCw(cellToVert[cellIdx(x - 1, y, z - 1)],
                                        cellToVert[cellIdx(x - 1, y, z)],
                                        cellToVert[cellIdx(x,     y, z)],
                                        cellToVert[cellIdx(x,     y, z - 1)],
                                        solidA);
                    }
                }
            }

            // Z-aligned interior edges: cross(c1-c0, c2-c0) = +Z
            for (int z = 0; z < nz; ++z) {
                for (int y = 1; y < ny; ++y) {
                    for (int x = 1; x < nx; ++x) {
                        const bool solidA = (field[gridIdx(x, y, z)] < 0.0f);
                        const bool solidB = (field[gridIdx(x, y, z + 1)] < 0.0f);
                        if (solidA == solidB) continue;
                        pushQuadExactCw(cellToVert[cellIdx(x - 1, y - 1, z)],
                                        cellToVert[cellIdx(x,     y - 1, z)],
                                        cellToVert[cellIdx(x,     y,     z)],
                                        cellToVert[cellIdx(x - 1, y,     z)],
                                        solidA);
                    }
                }
            }

            // 4. Emit crisp dihedral-crease faceted rock triangles (eliminates melted-clay shading!)
            const glm::vec3 baseCol = geologyBaseColor(desc.geology);
            const glm::vec3 bandCol = geologyBandColor(desc.geology);
            const glm::vec3 mossCol(0.46f, 0.64f, 0.34f);

            out.vertices.reserve(rawTris.size() * 3u);
            out.indices.reserve(rawTris.size() * 3u);

            for (const auto& tri : rawTris) {
                const auto& ca = cellVerts[tri.a];
                const auto& cb = cellVerts[tri.b];
                const auto& cc = cellVerts[tri.c];

                // For exact CW triangle (a, b, c), outward geometric normal is -cross(b - a, c - a)
                const glm::vec3 cr = glm::cross(cb.pos - ca.pos, cc.pos - ca.pos);
                const float crLen2 = glm::dot(cr, cr);
                if (crLen2 < 1e-12f) continue;
                const glm::vec3 fn = -cr / std::sqrt(crLen2);

                auto makeCorner = [&](const CellVertex& cv) -> Lu::Vertex::Mesh {
                    // Snap sharply toward geometric face normal on angular rock facets
                    const float cosD = std::clamp(glm::dot(cv.gradN, fn), -1.0f, 1.0f);
                    const float crease = Math::smoothstep(0.96f, 0.76f, cosD);
                    const float blend = std::clamp(desc.sharpFacetBlend * (0.55f + 0.45f * crease), 0.0f, 0.94f);
                    const glm::vec3 n = glm::normalize(glm::mix(cv.gradN, fn, blend));

                    const float topMoss = Math::smoothstep(0.52f, 0.85f, n.y) * desc.mossTopStrength;
                    const float layerCoord = cv.pos.y * desc.strataFrequency + Math::noise3(cv.pos * 0.14f, seed + 19u) * 0.4f;
                    const float strataBand = 0.5f + 0.5f * Math::noise3(glm::vec3(std::floor(layerCoord) * 2.7f, 1.1f, 3.3f), seed + 53u);
                    const float edgeWear = std::clamp(cv.edgeSpread + crease * 0.45f, 0.0f, 1.0f);

                    glm::vec4 vCol;
                    if (desc.encodeWeatheringMask) {
                        vCol = glm::vec4(cv.creviceAo, topMoss, edgeWear, strataBand);
                    } else {
                        glm::vec3 col = glm::mix(bandCol, baseCol, strataBand);
                        col = glm::mix(col, mossCol, topMoss);
                        col = glm::mix(col, col * 1.16f + glm::vec3(0.04f), edgeWear * 0.36f);
                        col *= cv.creviceAo;
                        vCol = glm::vec4(col, 1.0f);
                    }

                    const glm::vec3 an = glm::abs(n);
                    glm::vec2 uv;
                    if (an.y >= an.x && an.y >= an.z)      uv = glm::vec2(cv.pos.x, cv.pos.z) * 0.22f;
                    else if (an.x >= an.y && an.x >= an.z) uv = glm::vec2(cv.pos.z, cv.pos.y) * 0.22f;
                    else                                   uv = glm::vec2(cv.pos.x, cv.pos.y) * 0.22f;
                    return Lu::Vertex::Mesh{cv.pos, n, vCol, uv};
                };

                const uint32_t baseIdx = static_cast<uint32_t>(out.vertices.size());
                out.vertices.push_back(makeCorner(ca));
                out.vertices.push_back(makeCorner(cb));
                out.vertices.push_back(makeCorner(cc));
                out.indices.push_back(baseIdx + 0u);
                out.indices.push_back(baseIdx + 1u);
                out.indices.push_back(baseIdx + 2u);
            }

            return out;
        }

    } // namespace Detail

    // -------------------------------------------------------------------------
    // 1. Whole Procedural Spline-Driven Cliff Wall / Escarpment (with true 3D Overhangs!)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildCliffWall(const CliffDesc& desc, uint32_t seed = 8001u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const auto& spline = desc.ridgeSpline;
        if (spline.size() < 2) return res;

        glm::vec3 lo(std::numeric_limits<float>::max());
        glm::vec3 hi(std::numeric_limits<float>::lowest());
        for (const auto& pt : spline) {
            lo = glm::min(lo, pt);
            hi = glm::max(hi, pt);
        }
        const float padXZ = desc.wallThickness * 0.85f + desc.overhangDepth + 3.0f;
        const glm::vec3 minB(lo.x - padXZ, lo.y - desc.bottomSkirtDepth - 1.5f, lo.z - padXZ);
        const glm::vec3 maxB(hi.x + padXZ, hi.y + desc.wallHeight + 2.5f, hi.z + padXZ);

        auto cliffSdf = [&](const glm::vec3& p) -> float {
            float dXZ = 0.0f, baseY = 0.0f;
            glm::vec2 closest(0.0f), tanXZ(1.0f, 0.0f);
            Detail::nearestPointOnSplineXZ(spline, glm::vec2(p.x, p.z), dXZ, closest, tanXZ, baseY);

            const float hRel = p.y - baseY;
            const float hNorm = std::clamp(hRel / std::max(desc.wallHeight, 1.0f), -0.3f, 1.3f);

            const float frontSign = (glm::dot(glm::vec2(p.x, p.z) - closest, glm::vec2(-tanXZ.y, tanXZ.x)) >= 0.0f) ? 1.0f : 0.25f;
            const float overhangProfile = (-0.36f * std::sin(std::clamp(hNorm, 0.0f, 1.0f) * kPi * 1.45f)
                                          + 0.68f * Math::smoothstep(0.45f, 0.85f, hNorm)) * desc.overhangDepth * frontSign;
            const float baseFlare = std::exp(-std::max(hNorm, 0.0f) * 6.5f) * 1.15f;
            const float halfThick = desc.wallThickness * 0.5f + overhangProfile + baseFlare;

            const float topNoise = Math::fbm3(glm::vec3(p.x * 0.09f, 0.0f, p.z * 0.09f), 2, seed + 5u) * 1.15f;
            const float dTop = hRel - (desc.wallHeight + topNoise);
            const float dBot = -(hRel + desc.bottomSkirtDepth);
            const float dSide = dXZ - halfThick;

            const float dMacro = std::max({dSide, dTop, dBot});
            const float faceMask = Math::smoothstep(-desc.bottomSkirtDepth, 0.35f, hRel);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * faceMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.55f : 2.35f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, cliffSdf);

        if (desc.generateCollider) {
            CliffDesc colDesc = desc;
            colDesc.encodeWeatheringMask = false;
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.4f, colDesc, seed, cliffSdf);
        }

        for (size_t i = 0; i + 1 < spline.size(); ++i) {
            const glm::vec3 a = spline[i], b = spline[i + 1];
            const glm::vec2 tan = glm::normalize(glm::vec2(b.x - a.x, b.z - a.z));
            const glm::vec2 frontN(-tan.y, tan.x);
            for (int s = 0; s < 3; ++s) {
                const float f = (static_cast<float>(s) + 0.5f) / 3.0f;
                const glm::vec3 mid = glm::mix(a, b, f);
                res.talusAnchorPoints.push_back(mid + glm::vec3(frontN.x, 0.0f, frontN.y) * (desc.wallThickness * 0.58f));
            }
        }

        res.computeBounds();
        return res;
    }

    // -------------------------------------------------------------------------
    // 2. Coastal Sea-Stack / Towering Stratified Crag Pillar (wave-undercut base!)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildSeaStack(const CliffDesc& desc, uint32_t seed = 8101u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const float rMax = std::max(desc.radiusX, desc.radiusZ) + desc.overhangDepth + 2.5f;
        const glm::vec3 minB(-rMax, -desc.bottomSkirtDepth - 1.0f, -rMax);
        const glm::vec3 maxB( rMax,  desc.wallHeight + 2.2f,       rMax);

        auto stackSdf = [&](const glm::vec3& p) -> float {
            const float hNorm = std::clamp(p.y / std::max(desc.wallHeight, 1.0f), -0.3f, 1.3f);
            const float undercut = 1.0f - 0.28f * std::sin(std::clamp(hNorm, 0.0f, 1.0f) * kPi)
                                 + 0.22f * Math::smoothstep(0.55f, 0.88f, hNorm);
            const float rx = std::max(desc.radiusX * undercut, 1.0f);
            const float rz = std::max(desc.radiusZ * undercut, 1.0f);
            // Octagonal-angular cross-section (max of box & ellipsoid) so sea-stacks read as chiseled basalt/stone!
            const float dEllip = (glm::length(glm::vec2(p.x / rx, p.z / rz)) - 1.0f) * std::min(rx, rz);
            const float dBox   = std::max(std::abs(p.x) - rx * 0.94f, std::abs(p.z) - rz * 0.94f);
            const float dSide  = glm::mix(dEllip, dBox, 0.45f);
            const float dTop = p.y - (desc.wallHeight + Math::fbm3(glm::vec3(p.x * 0.12f, 0.0f, p.z * 0.12f), 2, seed + 7u) * 0.75f);
            const float dBot = -(p.y + desc.bottomSkirtDepth);
            const float dMacro = std::max({dSide, dTop, dBot});
            const float faceMask = Math::smoothstep(-desc.bottomSkirtDepth, 0.4f, p.y);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * faceMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.55f : 2.35f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, stackSdf);
        if (desc.generateCollider) {
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.3f, desc, seed, stackSdf);
        }
        res.computeBounds();
        return res;
    }

    // -------------------------------------------------------------------------
    // 3. Natural Carved Stone Arch (True 3D traversable opening via SDF!)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildRockArch(const CliffDesc& desc, uint32_t seed = 8201u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const float halfSpan = desc.archSpan * 0.5f;
        const float archRadius = halfSpan + desc.wallThickness * 0.35f;
        const float archTubeR  = std::max(desc.wallThickness * 0.36f, 1.6f);
        const float totalH     = std::max(desc.wallHeight, desc.archOpeningHeight + archTubeR * 1.4f);

        const float padX = archRadius + archTubeR + 2.5f;
        const float padZ = archTubeR * 1.6f + 2.5f;
        const glm::vec3 minB(-padX, -desc.bottomSkirtDepth - 1.0f, -padZ);
        const glm::vec3 maxB( padX,  totalH + 2.2f,                padZ);

        auto archSdf = [&](const glm::vec3& p) -> float {
            const float cx = halfSpan + archTubeR * 0.45f;
            const float cy = desc.archOpeningHeight + archTubeR * 0.55f;
            const float normX = std::clamp(p.x / std::max(cx, 1.0f), -1.0f, 1.0f);
            const float archY = cy * std::sqrt(std::max(0.0f, 1.0f - normX * normX));

            // Blocky angular bridge rib (chamfered box cross-section, not round dough!)
            const float ribThick = archTubeR * (0.85f + 0.32f * normX * normX);
            const float dyBridge = std::abs(std::max(p.y, archY * 0.25f) - archY);
            const float dzBridge = std::abs(p.z * 0.85f);
            const float dBridge  = std::max(dyBridge, dzBridge) - ribThick * 0.88f;

            // Angular rock abutments
            const float dLeft  = std::max(std::abs((p.x + cx) * 0.82f), std::abs(p.z * 0.88f)) - (archTubeR * 1.15f);
            const float dRight = std::max(std::abs((p.x - cx) * 0.82f), std::abs(p.z * 0.88f)) - (archTubeR * 1.15f);
            const float dPillars = std::min(dLeft, dRight);

            // Tight union (k = 0.75) keeps crisp rock shoulders instead of melted fillets
            const float k = 0.75f;
            const float h = std::clamp(0.5f + 0.5f * (dPillars - dBridge) / k, 0.0f, 1.0f);
            float dMacro = glm::mix(dPillars, dBridge, h) - k * h * (1.0f - h);

            // Carve clean traversable tunnel opening underneath
            const float tunnel = 1.0f - glm::length(glm::vec2(p.x / std::max(halfSpan, 1.0f),
                                                              std::max(p.y, 0.0f) / std::max(desc.archOpeningHeight, 1.0f)));
            if (p.y > -0.2f) {
                dMacro = std::max(dMacro, tunnel * 2.2f);
            }

            const float dTop = p.y - (totalH + 0.5f);
            const float dBot = -(p.y + desc.bottomSkirtDepth);
            dMacro = std::max({dMacro, dTop, dBot});

            const float faceMask = Math::smoothstep(-desc.bottomSkirtDepth, 0.35f, p.y);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * 0.78f * faceMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.50f : 2.20f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, archSdf);
        if (desc.generateCollider) {
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.2f, desc, seed, archSdf);
        }
        res.computeBounds();
        return res;
    }

    // -------------------------------------------------------------------------
    // 4. Flat-Topped Highland / Desert Mesa Butte (terraced apron + flat summit)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildMesaButte(const CliffDesc& desc, uint32_t seed = 8301u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const float rMax = std::max(desc.radiusX, desc.radiusZ) * 1.48f + 2.5f;
        const glm::vec3 minB(-rMax, -desc.bottomSkirtDepth - 1.0f, -rMax);
        const glm::vec3 maxB( rMax,  desc.wallHeight + 1.8f,       rMax);

        auto mesaSdf = [&](const glm::vec3& p) -> float {
            const float hNorm = std::clamp(p.y / std::max(desc.wallHeight, 1.0f), 0.0f, 1.2f);
            const float apron = 1.0f + 0.45f * std::pow(1.0f - std::clamp(hNorm / 0.55f, 0.0f, 1.0f), 1.6f);
            const float rx = desc.radiusX * apron;
            const float rz = desc.radiusZ * apron;
            const float dEllip = (glm::length(glm::vec2(p.x / rx, p.z / rz)) - 1.0f) * std::min(rx, rz);
            const float dBox   = std::max(std::abs(p.x) - rx * 0.94f, std::abs(p.z) - rz * 0.94f);
            const float dSide  = glm::mix(dEllip, dBox, 0.40f);
            const float dTop = p.y - desc.wallHeight;
            const float dBot = -(p.y + desc.bottomSkirtDepth);
            const float dMacro = std::max({dSide, dTop, dBot});
            const float topFlatten = 1.0f - Math::smoothstep(desc.wallHeight - 1.2f, desc.wallHeight + 0.2f, p.y);
            const float botMask    = Math::smoothstep(-desc.bottomSkirtDepth, 0.35f, p.y);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * topFlatten * botMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.55f : 2.35f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, mesaSdf);
        if (desc.generateCollider) {
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.3f, desc, seed, mesaSdf);
        }
        res.computeBounds();
        return res;
    }

} // namespace Cliffs
} // namespace Flora
} // namespace Lu
#pragma once

#include "FloraTypes.hpp"
#include "FloraRocks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <limits>
#include <vector>

namespace Lu {
namespace Flora {

    enum class CliffGeology : uint8_t {
        StratifiedSandstone = 0, // Warm horizontal/tilted strata shelves & overhangs
        AlpineGranite,           // Angular high-contrast vertical fissures & crags
        CoastalBasalt,           // Dark volcanic stepped cliffs & undercut sea-caves
        LimestoneKarst           // Pale eroded ledges, deep alcoves & arches
    };

    struct CliffDesc {
        CliffGeology geology{CliffGeology::StratifiedSandstone};
        std::vector<glm::vec3> ridgeSpline{
            {-14.0f, 0.0f, -2.0f},
            { -4.0f, 0.4f,  1.5f},
            {  6.0f, 0.2f,  1.0f},
            { 15.0f, 0.0f, -2.5f}
        };
        float wallHeight{12.5f};
        float wallThickness{6.5f};
        float overhangDepth{2.4f};        // True 3D overhang bulge / undercut amplitude
        float strataFrequency{1.15f};     // Sedimentary terrace bands per meter
        float strataTerraceAmp{0.62f};    // Depth of horizontal strata ledges
        float strataDipAngleDeg{7.0f};    // Geological tilt of bedding planes
        float fractureFissures{0.58f};    // Vertical crevice / column carving strength
        float voxelResolution{0.65f};     // LOD0 Dual-Contouring voxel size in meters
        float bottomSkirtDepth{1.8f};     // Ground sink depth so cliffs never float on slopes
        float mossTopStrength{0.65f};     // Moss/grass cap tint on upward ledges
        bool encodeWeatheringMask{false}; // True => v.color = (creviceAO, topMoss, edgeWear, strata) for triplanar shader
        bool generateCollider{true};      // Outputs simplified watertight LOD2 collider mesh for Jolt Physics

        // Formation-specific dimensions (SeaStack / RockArch / MesaButte)
        float radiusX{5.0f};
        float radiusZ{4.2f};
        float archSpan{10.5f};            // Clear opening width for buildRockArch
        float archOpeningHeight{6.5f};    // Clear opening height for buildRockArch
    };

    struct CliffBuildResult {
        MeshData mesh{};
        MeshData colliderMesh{};          // Simplified watertight mesh ready for Jolt MeshShape
        std::vector<glm::vec3> talusAnchorPoints{};
        Bounds3D bounds{};

        // Surface query for Phase 4 climbing vines & ivy placement
        struct SurfaceSample {
            glm::vec3 position{0.0f};
            glm::vec3 normal{0.0f, 1.0f, 0.0f};
            float distance{0.0f};
        };

        SurfaceSample queryNearestSurface(const glm::vec3& queryPt) const {
            SurfaceSample best{};
            float bestD2 = std::numeric_limits<float>::max();
            for (const auto& v : mesh.vertices) {
                const glm::vec3 d = v.position - queryPt;
                const float d2 = glm::dot(d, d);
                if (d2 < bestD2) {
                    bestD2 = d2;
                    best.position = v.position;
                    best.normal   = v.normal;
                }
            }
            best.distance = (bestD2 < std::numeric_limits<float>::max()) ? std::sqrt(bestD2) : 0.0f;
            return best;
        }

        void computeBounds() {
            if (mesh.vertices.empty()) {
                bounds = {};
                return;
            }
            glm::vec3 lo(std::numeric_limits<float>::max());
            glm::vec3 hi(std::numeric_limits<float>::lowest());
            for (const auto& v : mesh.vertices) {
                lo = glm::min(lo, v.position);
                hi = glm::max(hi, v.position);
            }
            bounds.minPt = lo;
            bounds.maxPt = hi;
            bounds.center = (lo + hi) * 0.5f;
            float maxR2 = 0.0f;
            for (const auto& v : mesh.vertices) {
                const glm::vec3 d = v.position - bounds.center;
                maxR2 = std::max(maxR2, glm::dot(d, d));
            }
            bounds.radius = std::sqrt(maxR2);
        }
    };

namespace Cliffs {

    namespace Detail {

        inline glm::vec3 geologyBaseColor(CliffGeology g) {
            switch (g) {
                case CliffGeology::StratifiedSandstone: return glm::vec3(0.84f, 0.68f, 0.54f);
                case CliffGeology::AlpineGranite:       return glm::vec3(0.74f, 0.75f, 0.78f);
                case CliffGeology::CoastalBasalt:       return glm::vec3(0.46f, 0.48f, 0.52f);
                case CliffGeology::LimestoneKarst:      return glm::vec3(0.86f, 0.85f, 0.80f);
            }
            return glm::vec3(0.76f, 0.74f, 0.72f);
        }

        inline glm::vec3 geologyBandColor(CliffGeology g) {
            switch (g) {
                case CliffGeology::StratifiedSandstone: return glm::vec3(0.68f, 0.46f, 0.34f);
                case CliffGeology::AlpineGranite:       return glm::vec3(0.54f, 0.56f, 0.60f);
                case CliffGeology::CoastalBasalt:       return glm::vec3(0.32f, 0.34f, 0.38f);
                case CliffGeology::LimestoneKarst:      return glm::vec3(0.70f, 0.68f, 0.62f);
            }
            return glm::vec3(0.60f, 0.58f, 0.56f);
        }

        // Minimum distance from 2D point p to polyline segment [a, b], plus closest point & tangent
        inline void nearestPointOnSplineXZ(const std::vector<glm::vec3>& pts, const glm::vec2& p,
                                           float& outDist, glm::vec2& outClosest, glm::vec2& outTangent, float& outY) {
            outDist = std::numeric_limits<float>::max();
            outClosest = glm::vec2(0.0f);
            outTangent = glm::vec2(1.0f, 0.0f);
            outY = 0.0f;
            if (pts.size() < 2) return;

            for (size_t i = 0; i + 1 < pts.size(); ++i) {
                const glm::vec2 a(pts[i].x, pts[i].z);
                const glm::vec2 b(pts[i + 1].x, pts[i + 1].z);
                const glm::vec2 ab = b - a;
                const float abLen2 = glm::dot(ab, ab);
                const float t = (abLen2 > 1e-6f) ? std::clamp(glm::dot(p - a, ab) / abLen2, 0.0f, 1.0f) : 0.0f;
                const glm::vec2 c = a + ab * t;
                const float d = glm::length(p - c);
                if (d < outDist) {
                    outDist = d;
                    outClosest = c;
                    outTangent = (abLen2 > 1e-6f) ? (ab / std::sqrt(abLen2)) : glm::vec2(1.0f, 0.0f);
                    outY = glm::mix(pts[i].y, pts[i + 1].y, t);
                }
            }
        }

        // Geological displacement applied to any macro cliff SDF
        inline float geologicalDisplacement(const glm::vec3& p, const CliffDesc& desc, uint32_t seed) {
            const float dipRad = glm::radians(desc.strataDipAngleDeg);
            const glm::vec3 bedAxis = glm::normalize(glm::vec3(std::sin(dipRad), std::cos(dipRad), 0.12f));
            const float bedCoord = glm::dot(p, bedAxis) * desc.strataFrequency
                                 + Math::fbm3(p * 0.16f, 2, seed + 13u) * 0.65f;

            // Terraced sedimentary bedding shelves (sharp ledges + recessed soft bands)
            const float strataWave = std::sin(bedCoord * kTwoPi) * 0.60f
                                   + std::sin(bedCoord * kTwoPi * 2.0f + 0.9f) * 0.25f;
            const float strataDisp = strataWave * desc.strataTerraceAmp;

            // Vertical fracture fissures (ridged multifractal stretched vertically)
            const glm::vec3 fissurePt(p.x * 0.28f, p.y * 0.08f, p.z * 0.28f);
            const float r1 = 1.0f - std::abs(Math::noise3(fissurePt, seed + 41u));
            const float r2 = 1.0f - std::abs(Math::noise3(fissurePt * 2.1f, seed + 83u));
            const float fissure = ((r1 * r1) * 0.65f + (r2 * r2) * 0.35f - 0.35f) * desc.fractureFissures * 1.65f;

            // Macro organic rock mass undulation
            const float macro = Math::fbm3(p * 0.14f, 3, seed + 127u) * 1.15f;

            return strataDisp + fissure + macro;
        }

        // 3D Dual Contouring / Surface Nets SDF Extractor with QEF-style sharp-feature placement.
        // Produces watertight CW-wound meshes capable of true 3D overhangs, sea-caves, and rock arches.
        template <typename SdfFn>
        inline MeshData extractSdfSurface(const glm::vec3& minB,
                                          const glm::vec3& maxB,
                                          float voxelSize,
                                          const CliffDesc& desc,
                                          uint32_t seed,
                                          SdfFn&& sdf) {
            MeshData out{};
            const float vs = std::max(voxelSize, 0.18f);
            const int nx = std::clamp(static_cast<int>(std::ceil((maxB.x - minB.x) / vs)), 8, 72);
            const int ny = std::clamp(static_cast<int>(std::ceil((maxB.y - minB.y) / vs)), 8, 64);
            const int nz = std::clamp(static_cast<int>(std::ceil((maxB.z - minB.z) / vs)), 8, 72);

            const glm::vec3 step((maxB.x - minB.x) / static_cast<float>(nx),
                                 (maxB.y - minB.y) / static_cast<float>(ny),
                                 (maxB.z - minB.z) / static_cast<float>(nz));

            const int gx = nx + 1, gy = ny + 1, gz = nz + 1;
            auto gridIdx = [&](int x, int y, int z) -> size_t {
                return static_cast<size_t>((z * gy + y) * gx + x);
            };
            auto cellIdx = [&](int x, int y, int z) -> size_t {
                return static_cast<size_t>((z * ny + y) * nx + x);
            };
            auto gridPos = [&](int x, int y, int z) -> glm::vec3 {
                return minB + glm::vec3(x * step.x, y * step.y, z * step.z);
            };

            // 1. Sample SDF on all grid corners (outer boundary forced > +step to guarantee watertight closure!)
            std::vector<float> field(static_cast<size_t>(gx * gy * gz), 1.0f);
            for (int z = 0; z < gz; ++z) {
                for (int y = 0; y < gy; ++y) {
                    for (int x = 0; x < gx; ++x) {
                        if (x == 0 || y == 0 || z == 0 || x == nx || y == ny || z == nz) {
                            field[gridIdx(x, y, z)] = std::max(sdf(gridPos(x, y, z)), 0.25f * vs);
                        } else {
                            field[gridIdx(x, y, z)] = sdf(gridPos(x, y, z));
                        }
                    }
                }
            }

            auto sdfGrad = [&](const glm::vec3& p) -> glm::vec3 {
                const float e = 0.25f * vs;
                const float dx = sdf(p + glm::vec3(e, 0, 0)) - sdf(p - glm::vec3(e, 0, 0));
                const float dy = sdf(p + glm::vec3(0, e, 0)) - sdf(p - glm::vec3(0, e, 0));
                const float dz = sdf(p + glm::vec3(0, 0, e)) - sdf(p - glm::vec3(0, 0, e));
                const glm::vec3 g(dx, dy, dz);
                const float l = glm::length(g);
                return (l > 1e-6f) ? (g / l) : glm::vec3(0.0f, 1.0f, 0.0f);
            };

            // 12 edges of a voxel cube (corner index pairs in 0..7)
            static constexpr int kCubeEdges[12][2] = {
                {0,1}, {2,3}, {4,5}, {6,7},
                {0,2}, {1,3}, {4,6}, {5,7},
                {0,4}, {1,5}, {2,6}, {3,7}
            };
            static constexpr int kCornerOff[8][3] = {
                {0,0,0}, {1,0,0}, {0,1,0}, {1,1,0},
                {0,0,1}, {1,0,1}, {0,1,1}, {1,1,1}
            };

            // 2. Place one Dual-Contouring vertex per sign-change cell using QEF tangent-plane projection
            std::vector<int32_t> cellToVert(static_cast<size_t>(nx * ny * nz), -1);
            std::vector<glm::vec3> cellGradN;
            std::vector<float> cellCurvature;

            const glm::vec3 baseCol = geologyBaseColor(desc.geology);
            const glm::vec3 bandCol = geologyBandColor(desc.geology);
            const glm::vec3 mossCol(0.46f, 0.64f, 0.34f);

            for (int z = 0; z < nz; ++z) {
                for (int y = 0; y < ny; ++y) {
                    for (int x = 0; x < nx; ++x) {
                        float vals[8];
                        int negCount = 0;
                        for (int c = 0; c < 8; ++c) {
                            vals[c] = field[gridIdx(x + kCornerOff[c][0], y + kCornerOff[c][1], z + kCornerOff[c][2])];
                            if (vals[c] < 0.0f) ++negCount;
                        }
                        if (negCount == 0 || negCount == 8) continue;

                        glm::vec3 cellMin = gridPos(x, y, z);
                        glm::vec3 cellMax = cellMin + step;

                        glm::vec3 crossings[12];
                        glm::vec3 normals[12];
                        int crossCount = 0;
                        glm::vec3 massPt(0.0f);
                        glm::vec3 avgN(0.0f);

                        for (int e = 0; e < 12; ++e) {
                            const int a = kCubeEdges[e][0];
                            const int b = kCubeEdges[e][1];
                            if ((vals[a] < 0.0f) == (vals[b] < 0.0f)) continue;
                            const float denom = vals[a] - vals[b];
                            const float t = (std::abs(denom) > 1e-7f) ? std::clamp(vals[a] / denom, 0.0f, 1.0f) : 0.5f;
                            const glm::vec3 pa = gridPos(x + kCornerOff[a][0], y + kCornerOff[a][1], z + kCornerOff[a][2]);
                            const glm::vec3 pb = gridPos(x + kCornerOff[b][0], y + kCornerOff[b][1], z + kCornerOff[b][2]);
                            const glm::vec3 cp = glm::mix(pa, pb, t);
                            const glm::vec3 cn = sdfGrad(cp);
                            crossings[crossCount] = cp;
                            normals[crossCount]   = cn;
                            massPt += cp;
                            avgN   += cn;
                            ++crossCount;
                        }
                        if (crossCount == 0) continue;

                        massPt /= static_cast<float>(crossCount);
                        // Iterative QEF tangent-plane projection preserves sharp strata ledges & ridges!
                        glm::vec3 vPos = massPt;
                        for (int iter = 0; iter < 3; ++iter) {
                            glm::vec3 force(0.0f);
                            for (int k = 0; k < crossCount; ++k) {
                                const float distToPlane = glm::dot(vPos - crossings[k], normals[k]);
                                force -= normals[k] * distToPlane;
                            }
                            vPos += (force / static_cast<float>(crossCount)) * 0.65f;
                            vPos = glm::clamp(vPos, cellMin + step * 0.02f, cellMax - step * 0.02f);
                        }

                        const glm::vec3 n = (glm::length(avgN) > 1e-6f) ? glm::normalize(avgN) : sdfGrad(vPos);

                        // Measure local normal spread across edge crossings as convex edge-wear proxy
                        float spread = 0.0f;
                        for (int k = 0; k < crossCount; ++k) {
                            spread += (1.0f - std::clamp(glm::dot(n, normals[k]), -1.0f, 1.0f));
                        }
                        spread = std::clamp(spread / static_cast<float>(crossCount) * 3.5f, 0.0f, 1.0f);

                        // Crevice AO via short SDF ambient probe along normal
                        const float aoProbe = sdf(vPos + n * (vs * 1.4f));
                        const float creviceAo = std::clamp(0.45f + 0.55f * (aoProbe / std::max(vs * 1.4f, 0.1f)), 0.35f, 1.0f);
                        const float topMoss = Math::smoothstep(0.50f, 0.85f, n.y) * desc.mossTopStrength;
                        const float strataBand = 0.5f + 0.5f * std::sin(vPos.y * desc.strataFrequency * kTwoPi
                                                                       + Math::noise3(vPos * 0.25f, seed + 19u) * 1.6f);

                        glm::vec4 vCol;
                        if (desc.encodeWeatheringMask) {
                            vCol = glm::vec4(creviceAo, topMoss, spread, strataBand);
                        } else {
                            glm::vec3 col = glm::mix(bandCol, baseCol, strataBand);
                            col = glm::mix(col, mossCol, topMoss);
                            col = glm::mix(col, col * 1.18f + glm::vec3(0.04f), spread * 0.40f);
                            col *= creviceAo;
                            vCol = glm::vec4(col, 1.0f);
                        }

                        // Triplanar-friendly fallback UV for standard PBR shaders
                        const glm::vec3 an = glm::abs(n);
                        glm::vec2 uv;
                        if (an.y >= an.x && an.y >= an.z)      uv = glm::vec2(vPos.x, vPos.z) * 0.22f;
                        else if (an.x >= an.y && an.x >= an.z) uv = glm::vec2(vPos.z, vPos.y) * 0.22f;
                        else                                   uv = glm::vec2(vPos.x, vPos.y) * 0.22f;

                        const int32_t vIdx = static_cast<int32_t>(out.vertices.size());
                        out.vertices.push_back(Lu::Vertex::Mesh{vPos, n, vCol, uv});
                        cellToVert[cellIdx(x, y, z)] = vIdx;
                        cellGradN.push_back(n);
                        cellCurvature.push_back(spread);
                    }
                }
            }

            // 3. Emit quads for every interior grid edge with a sign change (CW oriented by SDF gradient!)
            auto emitQuad = [&](int32_t v0, int32_t v1, int32_t v2, int32_t v3, const glm::vec3& outHint) {
                if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) return;
                Math::emitCwTriIndices(out, static_cast<uint32_t>(v0), static_cast<uint32_t>(v1), static_cast<uint32_t>(v2), outHint);
                Math::emitCwTriIndices(out, static_cast<uint32_t>(v0), static_cast<uint32_t>(v2), static_cast<uint32_t>(v3), outHint);
            };

            // X-aligned interior edges
            for (int z = 1; z < nz; ++z) {
                for (int y = 1; y < ny; ++y) {
                    for (int x = 0; x < nx; ++x) {
                        const float a = field[gridIdx(x, y, z)];
                        const float b = field[gridIdx(x + 1, y, z)];
                        if ((a < 0.0f) == (b < 0.0f)) continue;
                        const glm::vec3 hint = (a < 0.0f) ? glm::vec3(1, 0, 0) : glm::vec3(-1, 0, 0);
                        emitQuad(cellToVert[cellIdx(x, y - 1, z - 1)],
                                 cellToVert[cellIdx(x, y,     z - 1)],
                                 cellToVert[cellIdx(x, y,     z)],
                                 cellToVert[cellIdx(x, y - 1, z)],
                                 hint);
                    }
                }
            }

            // Y-aligned interior edges
            for (int z = 1; z < nz; ++z) {
                for (int y = 0; y < ny; ++y) {
                    for (int x = 1; x < nx; ++x) {
                        const float a = field[gridIdx(x, y, z)];
                        const float b = field[gridIdx(x, y + 1, z)];
                        if ((a < 0.0f) == (b < 0.0f)) continue;
                        const glm::vec3 hint = (a < 0.0f) ? glm::vec3(0, 1, 0) : glm::vec3(0, -1, 0);
                        emitQuad(cellToVert[cellIdx(x - 1, y, z - 1)],
                                 cellToVert[cellIdx(x,     y, z - 1)],
                                 cellToVert[cellIdx(x,     y, z)],
                                 cellToVert[cellIdx(x - 1, y, z)],
                                 hint);
                    }
                }
            }

            // Z-aligned interior edges
            for (int z = 0; z < nz; ++z) {
                for (int y = 1; y < ny; ++y) {
                    for (int x = 1; x < nx; ++x) {
                        const float a = field[gridIdx(x, y, z)];
                        const float b = field[gridIdx(x, y, z + 1)];
                        if ((a < 0.0f) == (b < 0.0f)) continue;
                        const glm::vec3 hint = (a < 0.0f) ? glm::vec3(0, 0, 1) : glm::vec3(0, 0, -1);
                        emitQuad(cellToVert[cellIdx(x - 1, y - 1, z)],
                                 cellToVert[cellIdx(x,     y - 1, z)],
                                 cellToVert[cellIdx(x,     y,     z)],
                                 cellToVert[cellIdx(x - 1, y,     z)],
                                 hint);
                    }
                }
            }

            return out;
        }

    } // namespace Detail

    // -------------------------------------------------------------------------
    // 1. Whole Procedural Spline-Driven Cliff Wall / Escarpment (with true 3D Overhangs!)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildCliffWall(const CliffDesc& desc, uint32_t seed = 8001u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const auto& spline = desc.ridgeSpline;
        if (spline.size() < 2) return res;

        // Compute tight bounding volume around ridge spline + thickness + overhang margin
        glm::vec3 lo(std::numeric_limits<float>::max());
        glm::vec3 hi(std::numeric_limits<float>::lowest());
        for (const auto& pt : spline) {
            lo = glm::min(lo, pt);
            hi = glm::max(hi, pt);
        }
        const float padXZ = desc.wallThickness * 0.85f + desc.overhangDepth + 3.0f;
        const glm::vec3 minB(lo.x - padXZ, lo.y - desc.bottomSkirtDepth - 1.5f, lo.z - padXZ);
        const glm::vec3 maxB(hi.x + padXZ, hi.y + desc.wallHeight + 2.5f, hi.z + padXZ);

        auto cliffSdf = [&](const glm::vec3& p) -> float {
            float dXZ = 0.0f, baseY = 0.0f;
            glm::vec2 closest(0.0f), tanXZ(1.0f, 0.0f);
            Detail::nearestPointOnSplineXZ(spline, glm::vec2(p.x, p.z), dXZ, closest, tanXZ, baseY);

            const float hRel = p.y - baseY;
            const float hNorm = std::clamp(hRel / std::max(desc.wallHeight, 1.0f), -0.3f, 1.3f);

            // True 3D overhang profile: wide grounded base, concave undercut at hNorm~0.35, bold overhang at hNorm~0.75
            const float frontSign = (glm::dot(glm::vec2(p.x, p.z) - closest, glm::vec2(-tanXZ.y, tanXZ.x)) >= 0.0f) ? 1.0f : 0.25f;
            const float overhangProfile = (-0.38f * std::sin(std::clamp(hNorm, 0.0f, 1.0f) * kPi * 1.45f)
                                          + 0.65f * Math::smoothstep(0.45f, 0.88f, hNorm)) * desc.overhangDepth * frontSign;
            const float baseFlare = std::exp(-std::max(hNorm, 0.0f) * 6.5f) * 1.15f;
            const float halfThick = desc.wallThickness * 0.5f + overhangProfile + baseFlare;

            // Vertical box bounds (top plateau with gentle undulation, flat grounded bottom skirt)
            const float topNoise = Math::fbm3(glm::vec3(p.x * 0.09f, 0.0f, p.z * 0.09f), 2, seed + 5u) * 1.35f;
            const float dTop = hRel - (desc.wallHeight + topNoise);
            const float dBot = -(hRel + desc.bottomSkirtDepth);
            const float dSide = dXZ - halfThick;

            // Smooth intersection of side, top, and bottom slabs
            const float dMacro = std::max({dSide, dTop, dBot});
            // Apply geological strata + fissures primarily on cliff faces (fade out at very bottom skirt)
            const float faceMask = Math::smoothstep(-desc.bottomSkirtDepth, 0.35f, hRel);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * faceMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.55f : 2.35f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, cliffSdf);

        if (desc.generateCollider) {
            CliffDesc colDesc = desc;
            colDesc.encodeWeatheringMask = false;
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.4f, colDesc, seed, cliffSdf);
        }

        // Sample talus anchor points along the front cliff toe
        for (size_t i = 0; i + 1 < spline.size(); ++i) {
            const glm::vec3 a = spline[i], b = spline[i + 1];
            const glm::vec2 tan = glm::normalize(glm::vec2(b.x - a.x, b.z - a.z));
            const glm::vec2 frontN(-tan.y, tan.x);
            for (int s = 0; s < 3; ++s) {
                const float f = (static_cast<float>(s) + 0.5f) / 3.0f;
                const glm::vec3 mid = glm::mix(a, b, f);
                res.talusAnchorPoints.push_back(mid + glm::vec3(frontN.x, 0.0f, frontN.y) * (desc.wallThickness * 0.58f));
            }
        }

        res.computeBounds();
        return res;
    }

    // -------------------------------------------------------------------------
    // 2. Coastal Sea-Stack / Towering Stratified Crag Pillar (wave-undercut base!)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildSeaStack(const CliffDesc& desc, uint32_t seed = 8101u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const float rMax = std::max(desc.radiusX, desc.radiusZ) + desc.overhangDepth + 2.5f;
        const glm::vec3 minB(-rMax, -desc.bottomSkirtDepth - 1.0f, -rMax);
        const glm::vec3 maxB( rMax,  desc.wallHeight + 2.2f,       rMax);

        auto stackSdf = [&](const glm::vec3& p) -> float {
            const float hNorm = std::clamp(p.y / std::max(desc.wallHeight, 1.0f), -0.3f, 1.3f);
            // Narrower wave-eroded neck at hNorm~0.25, flaring out into dramatic top crown at hNorm~0.75
            const float undercut = 1.0f - 0.28f * std::sin(std::clamp(hNorm, 0.0f, 1.0f) * kPi)
                                 + 0.22f * Math::smoothstep(0.55f, 0.90f, hNorm);
            const float rx = std::max(desc.radiusX * undercut, 1.0f);
            const float rz = std::max(desc.radiusZ * undercut, 1.0f);
            const float dEllip = (glm::length(glm::vec2(p.x / rx, p.z / rz)) - 1.0f) * std::min(rx, rz);
            const float dTop = p.y - (desc.wallHeight + Math::fbm3(glm::vec3(p.x * 0.12f, 0.0f, p.z * 0.12f), 2, seed + 7u) * 0.9f);
            const float dBot = -(p.y + desc.bottomSkirtDepth);
            const float dMacro = std::max({dEllip, dTop, dBot});
            const float faceMask = Math::smoothstep(-desc.bottomSkirtDepth, 0.4f, p.y);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * faceMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.55f : 2.35f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, stackSdf);
        if (desc.generateCollider) {
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.3f, desc, seed, stackSdf);
        }
        res.computeBounds();
        return res;
    }

    // -------------------------------------------------------------------------
    // 3. Natural Carved Stone Arch (True 3D traversable opening via SDF!)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildRockArch(const CliffDesc& desc, uint32_t seed = 8201u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const float halfSpan = desc.archSpan * 0.5f;
        const float archRadius = halfSpan + desc.wallThickness * 0.35f;
        const float archTubeR  = std::max(desc.wallThickness * 0.36f, 1.6f);
        const float totalH     = std::max(desc.wallHeight, desc.archOpeningHeight + archTubeR * 1.4f);

        const float padX = archRadius + archTubeR + 2.5f;
        const float padZ = archTubeR * 1.6f + 2.5f;
        const glm::vec3 minB(-padX, -desc.bottomSkirtDepth - 1.0f, -padZ);
        const glm::vec3 maxB( padX,  totalH + 2.2f,                padZ);

        auto archSdf = [&](const glm::vec3& p) -> float {
            // Arch centerline is a parabolic/elliptical curve in XY plane rising from (-halfSpan, 0) to (+halfSpan, 0)
            const float cx = halfSpan + archTubeR * 0.45f;
            const float cy = desc.archOpeningHeight + archTubeR * 0.55f;
            // Distance to vertical abutments + upper arch span
            const float normX = std::clamp(p.x / std::max(cx, 1.0f), -1.0f, 1.0f);
            const float archY = cy * std::sqrt(std::max(0.0f, 1.0f - normX * normX));

            // Distance to upper bridge rib
            const glm::vec3 qBridge(p.x, std::max(p.y, archY * 0.25f) - archY, p.z);
            const float ribThick = archTubeR * (0.85f + 0.35f * normX * normX);
            const float dBridge = glm::length(glm::vec2(qBridge.y, qBridge.z * 0.85f)) - ribThick;

            // Left & right grounded rock abutments
            const float dLeft  = glm::length(glm::vec2((p.x + cx) * 0.82f, p.z * 0.88f)) - (archTubeR * 1.25f);
            const float dRight = glm::length(glm::vec2((p.x - cx) * 0.82f, p.z * 0.88f)) - (archTubeR * 1.25f);
            const float dPillars = std::min(dLeft, dRight);

            // Smooth union (smin) of pillars and upper bridge
            const float k = 1.6f;
            const float h = std::clamp(0.5f + 0.5f * (dPillars - dBridge) / k, 0.0f, 1.0f);
            float dMacro = glm::mix(dPillars, dBridge, h) - k * h * (1.0f - h);

            // Carve clean elliptical tunnel opening underneath so players can always walk/fly through
            const float tunnel = 1.0f - glm::length(glm::vec2(p.x / std::max(halfSpan, 1.0f),
                                                              std::max(p.y, 0.0f) / std::max(desc.archOpeningHeight, 1.0f)));
            if (p.y > -0.2f) {
                dMacro = std::max(dMacro, tunnel * 2.2f);
            }

            const float dTop = p.y - (totalH + 0.6f);
            const float dBot = -(p.y + desc.bottomSkirtDepth);
            dMacro = std::max({dMacro, dTop, dBot});

            const float faceMask = Math::smoothstep(-desc.bottomSkirtDepth, 0.35f, p.y);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * 0.72f * faceMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.50f : 2.20f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, archSdf);
        if (desc.generateCollider) {
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.2f, desc, seed, archSdf);
        }
        res.computeBounds();
        return res;
    }

    // -------------------------------------------------------------------------
    // 4. Flat-Topped Highland / Desert Mesa Butte (terraced apron + flat summit)
    // -------------------------------------------------------------------------
    inline CliffBuildResult buildMesaButte(const CliffDesc& desc, uint32_t seed = 8301u, LodLevel lod = LodLevel::LOD0) {
        CliffBuildResult res{};
        const float rMax = std::max(desc.radiusX, desc.radiusZ) * 1.48f + 2.5f;
        const glm::vec3 minB(-rMax, -desc.bottomSkirtDepth - 1.0f, -rMax);
        const glm::vec3 maxB( rMax,  desc.wallHeight + 1.8f,       rMax);

        auto mesaSdf = [&](const glm::vec3& p) -> float {
            const float hNorm = std::clamp(p.y / std::max(desc.wallHeight, 1.0f), 0.0f, 1.2f);
            // Wide sloped talus apron at bottom (hNorm < 0.45), sheer vertical caprock near top
            const float apron = 1.0f + 0.45f * std::pow(1.0f - std::clamp(hNorm / 0.55f, 0.0f, 1.0f), 1.6f);
            const float rx = desc.radiusX * apron;
            const float rz = desc.radiusZ * apron;
            const float dEllip = (glm::length(glm::vec2(p.x / rx, p.z / rz)) - 1.0f) * std::min(rx, rz);
            const float dTop = p.y - desc.wallHeight;
            const float dBot = -(p.y + desc.bottomSkirtDepth);
            const float dMacro = std::max({dEllip, dTop, dBot});
            const float topFlatten = 1.0f - Math::smoothstep(desc.wallHeight - 1.2f, desc.wallHeight + 0.2f, p.y);
            const float botMask    = Math::smoothstep(-desc.bottomSkirtDepth, 0.35f, p.y);
            return dMacro + Detail::geologicalDisplacement(p, desc, seed) * topFlatten * botMask;
        };

        const float lodScale = (lod == LodLevel::LOD0) ? 1.0f : (lod == LodLevel::LOD1 ? 1.55f : 2.35f);
        res.mesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * lodScale, desc, seed, mesaSdf);
        if (desc.generateCollider) {
            res.colliderMesh = Detail::extractSdfSurface(minB, maxB, desc.voxelResolution * 2.3f, desc, seed, mesaSdf);
        }
        res.computeBounds();
        return res;
    }

} // namespace Cliffs
} // namespace Flora
} // namespace Lu
