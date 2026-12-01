#include "Shape2D.hpp"

#include <algorithm>
#include <cmath>

namespace Lu{
    namespace Shape2D{

        namespace{
            constexpr float TWO_PI = 6.28318530717958647692f;
            constexpr float HALF_PI = 1.57079632679489661923f;

            // uv of a point inside the bounding box [boxMin, boxMin + boxSize]
            glm::vec2 boxUv(const glm::vec2 point, const glm::vec2 boxMin, const glm::vec2 boxSize){
                return (point - boxMin) / boxSize;
            }

            std::vector<glm::vec2> buildRoundedRectangleOutline(const RoundedRectangle& rect){
                const float r = std::clamp(rect.radius, 0.f, 0.5f * std::min(rect.size.x, rect.size.y));
                const uint32_t segments = std::max(rect.cornerSegments, 1u);

                // outline, clockwise on the screen, starting at the top-left corner: every corner is an arc of `segments + 1` points
                // (a corner with r == 0 degenerates to a single repeated point, which is removed)
                const glm::vec2 centers[4] = {
                    rect.offset + glm::vec2(r, r),                                 // top-left
                    rect.offset + glm::vec2(rect.size.x - r, r),                   // top-right
                    rect.offset + glm::vec2(rect.size.x - r, rect.size.y - r),     // bottom-right
                    rect.offset + glm::vec2(r, rect.size.y - r)                    // bottom-left
                };
                const float startAngle[4] = {2.f * HALF_PI, 3.f * HALF_PI, 0.f, HALF_PI};   // angle of the arc start, y down

                std::vector<glm::vec2> outline;
                for(uint32_t corner = 0; corner < 4; ++corner){
                    for(uint32_t i = 0; i <= segments; ++i){
                        const float angle = startAngle[corner] + HALF_PI * static_cast<float>(i) / static_cast<float>(segments);
                        const glm::vec2 point = centers[corner] + r * glm::vec2(std::cos(angle), std::sin(angle));
                        if(!outline.empty() && glm::distance(outline.back(), point) < 1e-4f) continue;
                        outline.push_back(point);
                    }
                }
                if(outline.size() > 1 && glm::distance(outline.front(), outline.back()) < 1e-4f) outline.pop_back();
                return outline;
            }
        }

        std::vector<Vertex::Vertex2D> Rectangle::getVertices() const {
            return {
                {offset,                          {0.f, 0.f}, color},   // top-left
                {offset + glm::vec2(size.x, 0.f), {1.f, 0.f}, color},   // top-right
                {offset + size,                   {1.f, 1.f}, color},   // bottom-right
                {offset + glm::vec2(0.f, size.y), {0.f, 1.f}, color}    // bottom-left
            };
        }

        std::vector<uint32_t> Rectangle::getIndices() const {
            return {0, 1, 2, 2, 3, 0};
        }

        std::vector<Vertex::Vertex2D> RoundedRectangle::getVertices() const {
            const std::vector<glm::vec2> outline = buildRoundedRectangleOutline(*this);
            std::vector<Vertex::Vertex2D> vertices;
            vertices.reserve(outline.size() + 1);

            const glm::vec2 center = offset + 0.5f * size;
            vertices.push_back({center, boxUv(center, offset, size), color});
            for(const glm::vec2& point : outline){
                vertices.push_back({point, boxUv(point, offset, size), color});
            }
            return vertices;
        }

        std::vector<uint32_t> RoundedRectangle::getIndices() const {
            const uint32_t count = static_cast<uint32_t>(buildRoundedRectangleOutline(*this).size());
            std::vector<uint32_t> indices;
            indices.reserve(count * 3);
            for(uint32_t i = 0; i < count; ++i){
                indices.push_back(0);
                indices.push_back(1 + i);
                indices.push_back(1 + (i + 1) % count);
            }
            return indices;
        }

        std::vector<Vertex::Vertex2D> Circle::getVertices() const {
            const uint32_t segs = std::max(segments, 3u);
            const glm::vec2 boxMin = center - glm::vec2(radius);
            const glm::vec2 boxSize = glm::vec2(2.f * radius);

            std::vector<Vertex::Vertex2D> vertices;
            vertices.reserve(segs + 1);
            vertices.push_back({center, boxUv(center, boxMin, boxSize), color});
            for(uint32_t i = 0; i < segs; ++i){
                const float angle = TWO_PI * static_cast<float>(i) / static_cast<float>(segs);
                const glm::vec2 point = center + radius * glm::vec2(std::cos(angle), std::sin(angle));
                vertices.push_back({point, boxUv(point, boxMin, boxSize), color});
            }
            return vertices;
        }

        std::vector<uint32_t> Circle::getIndices() const {
            const uint32_t segs = std::max(segments, 3u);
            std::vector<uint32_t> indices;
            indices.reserve(segs * 3);
            for(uint32_t i = 0; i < segs; ++i){
                indices.push_back(0);
                indices.push_back(1 + i);
                indices.push_back(1 + (i + 1) % segs);
            }
            return indices;
        }

        std::vector<Vertex::Vertex2D> Ring::getVertices() const {
            const uint32_t segs = std::max(segments, 3u);
            const float inner = std::clamp(innerRadius, 0.f, outerRadius);
            const glm::vec2 boxMin = center - glm::vec2(outerRadius);
            const glm::vec2 boxSize = glm::vec2(2.f * outerRadius);

            std::vector<Vertex::Vertex2D> vertices;
            vertices.reserve(segs * 2);
            for(uint32_t i = 0; i < segs; ++i){
                const float angle = TWO_PI * static_cast<float>(i) / static_cast<float>(segs);
                const glm::vec2 direction(std::cos(angle), std::sin(angle));
                const glm::vec2 outerPoint = center + outerRadius * direction;
                const glm::vec2 innerPoint = center + inner * direction;
                vertices.push_back({outerPoint, boxUv(outerPoint, boxMin, boxSize), color});    // 2 * i
                vertices.push_back({innerPoint, boxUv(innerPoint, boxMin, boxSize), color});    // 2 * i + 1
            }
            return vertices;
        }

        std::vector<uint32_t> Ring::getIndices() const {
            const uint32_t segs = std::max(segments, 3u);
            std::vector<uint32_t> indices;
            indices.reserve(segs * 6);
            for(uint32_t i = 0; i < segs; ++i){
                const uint32_t outerA = 2 * i, innerA = 2 * i + 1;
                const uint32_t outerB = 2 * ((i + 1) % segs), innerB = 2 * ((i + 1) % segs) + 1;
                indices.insert(indices.end(), {outerA, outerB, innerB});
                indices.insert(indices.end(), {innerB, innerA, outerA});
            }
            return indices;
        }
    }
}
