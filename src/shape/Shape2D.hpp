#pragma once

#include "Global.hpp"
#include "Vertex.hpp"

// 2D shapes for Mesh2D (GUI). Register them with App::registerShape2D(name, Shape{...}).
//
// Conventions (same as Transform2D / Text): units are pixels, x points right, y points down, the origin of the
// geometry is the position of the Transform2D of the parent entity. Rectangles are described by their top-left corner
// and size, round shapes by their center. UVs map the bounding box of the shape to [0,1]x[0,1] (top-left = (0,0)).
// All triangles are clockwise on the screen, so the default pipeline settings (back face culling) work.
namespace Lu{
    namespace Shape2D{

        // Rectangle from `offset` (top-left) to `offset + size`.
        struct Rectangle{
            glm::vec2 size{1.f};
            glm::vec2 offset{0.f};
            glm::vec4 color{1.f};

            std::vector<Vertex::Vertex2D> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Rectangle with rounded corners (real geometry, no shader needed). `radius` is clamped to half of the shorter side,
        // cornerSegments is the number of segments of each corner arc.
        struct RoundedRectangle{
            glm::vec2 size{1.f};
            float radius{0.f};
            uint32_t cornerSegments{8u};
            glm::vec2 offset{0.f};
            glm::vec4 color{1.f};

            std::vector<Vertex::Vertex2D> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Filled circle (triangle fan) around `center`.
        struct Circle{
            float radius{0.5f};
            uint32_t segments{48u};
            glm::vec2 center{0.f};
            glm::vec4 color{1.f};

            std::vector<Vertex::Vertex2D> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };

        // Ring (annulus) between innerRadius and outerRadius around `center`, e.g. for outlines and radio buttons.
        struct Ring{
            float outerRadius{0.5f};
            float innerRadius{0.25f};
            uint32_t segments{48u};
            glm::vec2 center{0.f};
            glm::vec4 color{1.f};

            std::vector<Vertex::Vertex2D> getVertices() const;
            std::vector<uint32_t> getIndices() const;
        };
    }
}
