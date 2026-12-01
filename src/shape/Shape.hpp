#pragma once

#include "Global.hpp"
#include "Vertex.hpp"

namespace Lu{
    namespace Shape{

        struct Cube{
            glm::vec3 halfSize{0.5f};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        struct Sphere{
            float radius{1.0f};
            int latitudes{18};
            int longitudes{24};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};
            bool invertNormals{false};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Flat XY-plane quad facing +Z, intended for billboard particle systems.
        // Vertices span [-halfSize, +halfSize] in X and Y with full [0,1]x[0,1] UVs.
        struct Square {
            float halfSize{0.5f};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Pitched triangular-prism roof (ridge along Z axis at +halfSize.y, base at -halfSize.y).
        struct GableRoof {
            glm::vec3 halfSize{0.5f};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Four-sided pyramid / hip roof (apex at (0, +halfSize.y, 0), base at -halfSize.y).
        struct Pyramid {
            glm::vec3 halfSize{0.5f};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Vertical cylinder along Y axis spanning [-halfHeight, +halfHeight].
        struct Cylinder {
            float radius{0.5f};
            float halfHeight{0.5f};
            int segments{24};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Vertical cone along Y axis with base at -halfHeight and apex at +halfHeight.
        struct Cone {
            float radius{0.5f};
            float halfHeight{0.5f};
            int segments{24};
            glm::vec3 offset{0.0f};
            glm::vec4 color{1.0f};

            std::vector<Vertex::Mesh> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

    }
}