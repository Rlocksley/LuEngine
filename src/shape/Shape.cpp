#include "Shape.hpp"

#include <algorithm>
#include <cmath>

namespace Lu{
    namespace Shape{

        namespace {
            constexpr double PI = 3.14159265359;

            struct MeshGeometry {
                std::vector<Vertex::Mesh> vertices;
                std::vector<uint32_t> indices;
            };

            void appendOrientedTriangle(
                std::vector<Vertex::Mesh>& verts,
                std::vector<uint32_t>& idxs,
                const glm::vec3& p0, const glm::vec2& uv0,
                const glm::vec3& p1, const glm::vec2& uv1,
                const glm::vec3& p2, const glm::vec2& uv2,
                const glm::vec3& n0,
                const glm::vec3& n1,
                const glm::vec3& n2,
                const glm::vec3& faceNormal,
                const glm::vec4& color)
            {
                uint32_t base = static_cast<uint32_t>(verts.size());
                verts.push_back({p0, n0, color, uv0});
                verts.push_back({p1, n1, color, uv1});
                verts.push_back({p2, n2, color, uv2});
                // Match Cube's VK_FRONT_FACE_CLOCKWISE convention: dot(cross(p1 - p0, p2 - p0), normal) < 0
                glm::vec3 crossProd = glm::cross(p1 - p0, p2 - p0);
                if (glm::dot(crossProd, faceNormal) > 0.0f) {
                    idxs.push_back(base + 0);
                    idxs.push_back(base + 2);
                    idxs.push_back(base + 1);
                } else {
                    idxs.push_back(base + 0);
                    idxs.push_back(base + 1);
                    idxs.push_back(base + 2);
                }
            }

            void appendOrientedQuad(
                std::vector<Vertex::Mesh>& verts,
                std::vector<uint32_t>& idxs,
                const glm::vec3& p0, const glm::vec2& uv0,
                const glm::vec3& p1, const glm::vec2& uv1,
                const glm::vec3& p2, const glm::vec2& uv2,
                const glm::vec3& p3, const glm::vec2& uv3,
                const glm::vec3& normal,
                const glm::vec4& color)
            {
                appendOrientedTriangle(verts, idxs, p0, uv0, p1, uv1, p2, uv2, normal, normal, normal, normal, color);
                appendOrientedTriangle(verts, idxs, p0, uv0, p2, uv2, p3, uv3, normal, normal, normal, normal, color);
            }

            MeshGeometry buildGableRoof(const GableRoof& roof) {
                MeshGeometry geom;
                const float sx = roof.halfSize.x;
                const float sy = roof.halfSize.y;
                const float sz = roof.halfSize.z;
                const glm::vec3& offset = roof.offset;
                const glm::vec4& color = roof.color;

                const glm::vec3 fbl = glm::vec3(-sx, -sy, -sz) + offset;
                const glm::vec3 fbr = glm::vec3( sx, -sy, -sz) + offset;
                const glm::vec3 ft  = glm::vec3(0.0f, sy, -sz) + offset;

                const glm::vec3 bbl = glm::vec3(-sx, -sy,  sz) + offset;
                const glm::vec3 bbr = glm::vec3( sx, -sy,  sz) + offset;
                const glm::vec3 bt  = glm::vec3(0.0f, sy,  sz) + offset;

                const glm::vec3 leftNormal  = glm::normalize(glm::vec3(-2.0f * sy, sx, 0.0f));
                const glm::vec3 rightNormal = glm::normalize(glm::vec3( 2.0f * sy, sx, 0.0f));
                const glm::vec3 frontNormal = glm::vec3(0.0f, 0.0f, -1.0f);
                const glm::vec3 backNormal  = glm::vec3(0.0f, 0.0f,  1.0f);
                const glm::vec3 botNormal   = glm::vec3(0.0f, -1.0f, 0.0f);

                // Left sloped roof face
                appendOrientedQuad(geom.vertices, geom.indices,
                    bbl, {0.0f, 0.0f},
                    fbl, {1.0f, 0.0f},
                    ft,  {1.0f, 1.0f},
                    bt,  {0.0f, 1.0f},
                    leftNormal, color);

                // Right sloped roof face
                appendOrientedQuad(geom.vertices, geom.indices,
                    fbr, {0.0f, 0.0f},
                    bbr, {1.0f, 0.0f},
                    bt,  {1.0f, 1.0f},
                    ft,  {0.0f, 1.0f},
                    rightNormal, color);

                // Front gable triangle
                appendOrientedTriangle(geom.vertices, geom.indices,
                    fbl, {0.0f, 0.0f},
                    fbr, {1.0f, 0.0f},
                    ft,  {0.5f, 1.0f},
                    frontNormal, frontNormal, frontNormal, frontNormal, color);

                // Back gable triangle
                appendOrientedTriangle(geom.vertices, geom.indices,
                    bbr, {0.0f, 0.0f},
                    bbl, {1.0f, 0.0f},
                    bt,  {0.5f, 1.0f},
                    backNormal, backNormal, backNormal, backNormal, color);

                // Bottom quad
                appendOrientedQuad(geom.vertices, geom.indices,
                    fbl, {0.0f, 0.0f},
                    bbl, {0.0f, 1.0f},
                    bbr, {1.0f, 1.0f},
                    fbr, {1.0f, 0.0f},
                    botNormal, color);

                return geom;
            }

            MeshGeometry buildPyramid(const Pyramid& pyramid) {
                MeshGeometry geom;
                const float sx = pyramid.halfSize.x;
                const float sy = pyramid.halfSize.y;
                const float sz = pyramid.halfSize.z;
                const glm::vec3& offset = pyramid.offset;
                const glm::vec4& color = pyramid.color;

                const glm::vec3 fbl  = glm::vec3(-sx, -sy, -sz) + offset;
                const glm::vec3 fbr  = glm::vec3( sx, -sy, -sz) + offset;
                const glm::vec3 bbr  = glm::vec3( sx, -sy,  sz) + offset;
                const glm::vec3 bbl  = glm::vec3(-sx, -sy,  sz) + offset;
                const glm::vec3 apex = glm::vec3(0.0f, sy, 0.0f) + offset;

                const glm::vec3 frontN = glm::normalize(glm::vec3(0.0f, sz, -2.0f * sy));
                const glm::vec3 backN  = glm::normalize(glm::vec3(0.0f, sz,  2.0f * sy));
                const glm::vec3 leftN  = glm::normalize(glm::vec3(-2.0f * sy, sx, 0.0f));
                const glm::vec3 rightN = glm::normalize(glm::vec3( 2.0f * sy, sx, 0.0f));
                const glm::vec3 botN   = glm::vec3(0.0f, -1.0f, 0.0f);

                appendOrientedTriangle(geom.vertices, geom.indices, fbl, {0.0f, 0.0f}, fbr, {1.0f, 0.0f}, apex, {0.5f, 1.0f}, frontN, frontN, frontN, frontN, color);
                appendOrientedTriangle(geom.vertices, geom.indices, bbr, {0.0f, 0.0f}, bbl, {1.0f, 0.0f}, apex, {0.5f, 1.0f}, backN,  backN,  backN,  backN,  color);
                appendOrientedTriangle(geom.vertices, geom.indices, bbl, {0.0f, 0.0f}, fbl, {1.0f, 0.0f}, apex, {0.5f, 1.0f}, leftN,  leftN,  leftN,  leftN,  color);
                appendOrientedTriangle(geom.vertices, geom.indices, fbr, {0.0f, 0.0f}, bbr, {1.0f, 0.0f}, apex, {0.5f, 1.0f}, rightN, rightN, rightN, rightN, color);

                appendOrientedQuad(geom.vertices, geom.indices,
                    fbl, {0.0f, 0.0f},
                    bbl, {0.0f, 1.0f},
                    bbr, {1.0f, 1.0f},
                    fbr, {1.0f, 0.0f},
                    botN, color);

                return geom;
            }

            MeshGeometry buildCylinder(const Cylinder& cylinder) {
                MeshGeometry geom;
                const int segments = std::max(cylinder.segments, 3);
                const float radius = cylinder.radius;
                const float halfHeight = cylinder.halfHeight;
                const glm::vec3& offset = cylinder.offset;
                const glm::vec4& color = cylinder.color;
                const float step = static_cast<float>(2.0 * PI) / static_cast<float>(segments);

                const glm::vec3 topCenter = glm::vec3(0.0f,  halfHeight, 0.0f) + offset;
                const glm::vec3 botCenter = glm::vec3(0.0f, -halfHeight, 0.0f) + offset;
                const glm::vec3 topN(0.0f,  1.0f, 0.0f);
                const glm::vec3 botN(0.0f, -1.0f, 0.0f);

                for (int i = 0; i < segments; ++i) {
                    float a0 = static_cast<float>(i) * step;
                    float a1 = static_cast<float>(i + 1) * step;
                    float u0 = static_cast<float>(i) / static_cast<float>(segments);
                    float u1 = static_cast<float>(i + 1) / static_cast<float>(segments);

                    glm::vec3 n0(std::cos(a0), 0.0f, std::sin(a0));
                    glm::vec3 n1(std::cos(a1), 0.0f, std::sin(a1));
                    glm::vec3 faceN = glm::normalize(n0 + n1);

                    glm::vec3 b0 = glm::vec3(radius * n0.x, -halfHeight, radius * n0.z) + offset;
                    glm::vec3 b1 = glm::vec3(radius * n1.x, -halfHeight, radius * n1.z) + offset;
                    glm::vec3 t0 = glm::vec3(radius * n0.x,  halfHeight, radius * n0.z) + offset;
                    glm::vec3 t1 = glm::vec3(radius * n1.x,  halfHeight, radius * n1.z) + offset;

                    // Side quad (two smooth-shaded triangles)
                    appendOrientedTriangle(geom.vertices, geom.indices, b0, {u0, 0.0f}, b1, {u1, 0.0f}, t1, {u1, 1.0f}, n0, n1, n1, faceN, color);
                    appendOrientedTriangle(geom.vertices, geom.indices, b0, {u0, 0.0f}, t1, {u1, 1.0f}, t0, {u0, 1.0f}, n0, n1, n0, faceN, color);

                    // Top cap slice
                    appendOrientedTriangle(geom.vertices, geom.indices,
                        topCenter, {0.5f, 0.5f},
                        t0, {0.5f + 0.5f * n0.x, 0.5f + 0.5f * n0.z},
                        t1, {0.5f + 0.5f * n1.x, 0.5f + 0.5f * n1.z},
                        topN, topN, topN, topN, color);

                    // Bottom cap slice
                    appendOrientedTriangle(geom.vertices, geom.indices,
                        botCenter, {0.5f, 0.5f},
                        b1, {0.5f + 0.5f * n1.x, 0.5f + 0.5f * n1.z},
                        b0, {0.5f + 0.5f * n0.x, 0.5f + 0.5f * n0.z},
                        botN, botN, botN, botN, color);
                }

                return geom;
            }

            MeshGeometry buildCone(const Cone& cone) {
                MeshGeometry geom;
                const int segments = std::max(cone.segments, 3);
                const float radius = cone.radius;
                const float halfHeight = cone.halfHeight;
                const glm::vec3& offset = cone.offset;
                const glm::vec4& color = cone.color;
                const float step = static_cast<float>(2.0 * PI) / static_cast<float>(segments);
                const float height = 2.0f * halfHeight;

                const glm::vec3 apex      = glm::vec3(0.0f,  halfHeight, 0.0f) + offset;
                const glm::vec3 botCenter = glm::vec3(0.0f, -halfHeight, 0.0f) + offset;
                const glm::vec3 botN(0.0f, -1.0f, 0.0f);

                for (int i = 0; i < segments; ++i) {
                    float a0 = static_cast<float>(i) * step;
                    float a1 = static_cast<float>(i + 1) * step;
                    float aMid = 0.5f * (a0 + a1);
                    float u0 = static_cast<float>(i) / static_cast<float>(segments);
                    float u1 = static_cast<float>(i + 1) / static_cast<float>(segments);

                    glm::vec3 c0(std::cos(a0), 0.0f, std::sin(a0));
                    glm::vec3 c1(std::cos(a1), 0.0f, std::sin(a1));

                    glm::vec3 n0 = glm::normalize(glm::vec3(c0.x * height, radius, c0.z * height));
                    glm::vec3 n1 = glm::normalize(glm::vec3(c1.x * height, radius, c1.z * height));
                    glm::vec3 nApex = glm::normalize(glm::vec3(std::cos(aMid) * height, radius, std::sin(aMid) * height));

                    glm::vec3 b0 = glm::vec3(radius * c0.x, -halfHeight, radius * c0.z) + offset;
                    glm::vec3 b1 = glm::vec3(radius * c1.x, -halfHeight, radius * c1.z) + offset;

                    appendOrientedTriangle(geom.vertices, geom.indices, b0, {u0, 0.0f}, b1, {u1, 0.0f}, apex, {0.5f * (u0 + u1), 1.0f}, n0, n1, nApex, nApex, color);

                    appendOrientedTriangle(geom.vertices, geom.indices,
                        botCenter, {0.5f, 0.5f},
                        b1, {0.5f + 0.5f * c1.x, 0.5f + 0.5f * c1.z},
                        b0, {0.5f + 0.5f * c0.x, 0.5f + 0.5f * c0.z},
                        botN, botN, botN, botN, color);
                }

                return geom;
            }
        }

        std::vector<Vertex::Mesh> Cube::getVertices() const {
            const auto& size = halfSize;
            return {
                // Front face
                {{-1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, 0.0f, -1.0f}, color, {0.0f, 0.0f}},
                {{ 1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, 0.0f, -1.0f}, color, {1.0f, 0.0f}},
                {{ 1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, 0.0f, -1.0f}, color, {1.0f, 1.0f}},
                {{-1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, 0.0f, -1.0f}, color, {0.0f, 1.0f}},

                // Back face
                {{-1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], 1.0f * size[2] + offset[2]}, {0.0f, 0.0f, 1.0f}, color, {1.0f, 0.0f}},
                {{ 1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], 1.0f * size[2] + offset[2]}, {0.0f, 0.0f, 1.0f}, color, {0.0f, 0.0f}},
                {{ 1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1], 1.0f * size[2] + offset[2]}, {0.0f, 0.0f, 1.0f}, color, {0.0f, 1.0f}},
                {{-1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1], 1.0f * size[2] + offset[2]}, {0.0f, 0.0f, 1.0f}, color, {1.0f, 1.0f}},

                // Left face
                {{-1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {-1.0f, 0.0f, 0.0f}, color, {1.0f, 0.0f}},
                {{-1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {-1.0f, 0.0f, 0.0f}, color, {1.0f, 1.0f}},
                {{-1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {-1.0f, 0.0f, 0.0f}, color, {0.0f, 1.0f}},
                {{-1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {-1.0f, 0.0f, 0.0f}, color, {0.0f, 0.0f}},

                // Right face
                {{1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {1.0f, 0.0f, 0.0f}, color, {0.0f, 0.0f}},
                {{1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {1.0f, 0.0f, 0.0f}, color, {0.0f, 1.0f}},
                {{1.0f * size[0] + offset[0],  1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {1.0f, 0.0f, 0.0f}, color, {1.0f, 1.0f}},
                {{1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {1.0f, 0.0f, 0.0f}, color, {1.0f, 0.0f}},

                // Top face
                {{-1.0f * size[0] + offset[0], 1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, 1.0f, 0.0f}, color, {0.0f, 1.0f}},
                {{ 1.0f * size[0] + offset[0], 1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, 1.0f, 0.0f}, color, {1.0f, 1.0f}},
                {{ 1.0f * size[0] + offset[0], 1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {0.0f, 1.0f, 0.0f}, color, {1.0f, 0.0f}},
                {{-1.0f * size[0] + offset[0], 1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {0.0f, 1.0f, 0.0f}, color, {0.0f, 0.0f}},

                // Bottom face
                {{-1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, -1.0f, 0.0f}, color, {0.0f, 0.0f}},
                {{ 1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1], -1.0f * size[2] + offset[2]}, {0.0f, -1.0f, 0.0f}, color, {1.0f, 0.0f}},
                {{ 1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {0.0f, -1.0f, 0.0f}, color, {1.0f, 1.0f}},
                {{-1.0f * size[0] + offset[0], -1.0f * size[1] + offset[1],  1.0f * size[2] + offset[2]}, {0.0f, -1.0f, 0.0f}, color, {0.0f, 1.0f}}
            };
        }

        std::vector<uint32_t> Cube::getIndices() const {
            return {
                // Front face
                0, 1, 2, 2, 3, 0,
                // Back face
                4, 7, 6, 6, 5, 4,
                // Left face
                8, 10, 11, 9, 10, 8,
                // Right face
                12, 14, 13, 15, 14, 12,
                // Top face
                16, 17, 18, 18, 19, 16,
                // Bottom face
                20, 23, 22, 22, 21, 20
            };
        }

        std::vector<Vertex::Mesh> Sphere::getVertices() const {
            const int lat = std::max(latitudes, 2);
            const int lon = std::max(longitudes, 3);
            const float lengthInv = 1.0f / radius;

            const double deltaLatitude = PI / lat;
            const double deltaLongitude = 2.0 * PI / lon;

            std::vector<Vertex::Mesh> vertices;
            vertices.reserve(static_cast<size_t>(lat + 1) * static_cast<size_t>(lon + 1));

            for (int i = 0; i <= lat; ++i) {
                const double latitudeAngle = PI / 2.0 - i * deltaLatitude;
                const float xy = radius * std::cos(static_cast<float>(latitudeAngle));
                const float z = radius * std::sin(static_cast<float>(latitudeAngle));

                for (int j = 0; j <= lon; ++j) {
                    const double longitudeAngle = j * deltaLongitude;
                    const float x = xy * std::cos(static_cast<float>(longitudeAngle));
                    const float y = xy * std::sin(static_cast<float>(longitudeAngle));

                    glm::vec3 normal(x * lengthInv, y * lengthInv, z * lengthInv);
                    if (invertNormals) normal = -normal;

                    Lu::Vertex::Mesh vertex;
                    vertex.position = glm::vec3(x, y, z) + offset;
                    vertex.normal = normal;
                    vertex.texCoord = glm::vec2(static_cast<float>(j) / lon, static_cast<float>(i) / lat);
                    vertex.color = color;
                    vertices.push_back(vertex);
                }
            }
            return vertices;
        }

        std::vector<uint32_t> Sphere::getIndices() const {
            const int lat = std::max(latitudes, 2);
            const int lon = std::max(longitudes, 3);

            std::vector<uint32_t> indices;
            for (int i = 0; i < lat; ++i) {
                unsigned int k1 = i * (lon + 1);
                unsigned int k2 = k1 + lon + 1;
                for (int j = 0; j < lon; ++j, ++k1, ++k2) {
                    if (i != 0) {
                        indices.push_back(k2);
                        indices.push_back(k1);
                        indices.push_back(k1 + 1);
                    }
                    if (i != (lat - 1)) {
                        indices.push_back(k2);
                        indices.push_back(k1 + 1);
                        indices.push_back(k2 + 1);
                    }
                }
            }

            if (invertNormals) {
                for (size_t i = 0; i + 2 < indices.size(); i += 3) {
                    std::swap(indices[i + 1], indices[i + 2]);
                }
            }
            return indices;
        }

        std::vector<Vertex::Mesh> Square::getVertices() const {
            const float h = halfSize;
            return {
                // bottom-left
                {{-h + offset.x, -h + offset.y, offset.z}, {0.0f, 0.0f, 1.0f}, color, {0.0f, 1.0f}},
                // bottom-right
                {{ h + offset.x, -h + offset.y, offset.z}, {0.0f, 0.0f, 1.0f}, color, {1.0f, 1.0f}},
                // top-right
                {{ h + offset.x,  h + offset.y, offset.z}, {0.0f, 0.0f, 1.0f}, color, {1.0f, 0.0f}},
                // top-left
                {{-h + offset.x,  h + offset.y, offset.z}, {0.0f, 0.0f, 1.0f}, color, {0.0f, 0.0f}},
            };
        }

        std::vector<uint32_t> Square::getIndices() const {
            return {
                0, 1, 2,
                2, 3, 0
            };
        }

        std::vector<Vertex::Mesh> GableRoof::getVertices() const {
            return buildGableRoof(*this).vertices;
        }

        std::vector<uint32_t> GableRoof::getIndices() const {
            return buildGableRoof(*this).indices;
        }

        std::vector<Vertex::Mesh> Pyramid::getVertices() const {
            return buildPyramid(*this).vertices;
        }

        std::vector<uint32_t> Pyramid::getIndices() const {
            return buildPyramid(*this).indices;
        }

        std::vector<Vertex::Mesh> Cylinder::getVertices() const {
            return buildCylinder(*this).vertices;
        }

        std::vector<uint32_t> Cylinder::getIndices() const {
            return buildCylinder(*this).indices;
        }

        std::vector<Vertex::Mesh> Cone::getVertices() const {
            return buildCone(*this).vertices;
        }

        std::vector<uint32_t> Cone::getIndices() const {
            return buildCone(*this).indices;
        }

    }
}