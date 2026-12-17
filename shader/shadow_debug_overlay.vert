#version 460

layout(location = 0) out vec2 outUv;

void main() {
    // Bottom-right picture-in-picture quad in Vulkan NDC (Y down: +1 is bottom).
    const vec2 corners[6] = vec2[6](
        vec2(0.52, 0.44),
        vec2(0.98, 0.44),
        vec2(0.98, 0.96),
        vec2(0.52, 0.44),
        vec2(0.98, 0.96),
        vec2(0.52, 0.96)
    );
    const vec2 uvs[6] = vec2[6](
        vec2(0.0, 0.0),
        vec2(1.0, 0.0),
        vec2(1.0, 1.0),
        vec2(0.0, 0.0),
        vec2(1.0, 1.0),
        vec2(0.0, 1.0)
    );
    gl_Position = vec4(corners[gl_VertexIndex], 0.0, 1.0);
    outUv = uvs[gl_VertexIndex];
}
