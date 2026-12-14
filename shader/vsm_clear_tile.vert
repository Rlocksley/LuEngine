#version 460
#include "vsm_common.glsl"

layout(set = 0, binding = 0) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 1) readonly buffer DirtyStaticPageListBuffer {
    uint dirtyStaticPages[];
};

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[4];
};

void main() {
    uint physIdx = dirtyStaticPages[gl_InstanceIndex];
    uint px = physIdx % vsmConfig.staticPoolPagesX;
    uint py = physIdx / vsmConfig.staticPoolPagesX;

    // Full-tile oversized triangle in local NDC [-1, 3]
    vec2 localNdc = vec2(
        (gl_VertexIndex == 1) ? 3.0 : -1.0,
        (gl_VertexIndex == 2) ? 3.0 : -1.0
    );

    // Hardware clip strictly to [-1, 1] inside the 128x128 tile
    gl_ClipDistance[0] =  localNdc.x + 1.0;
    gl_ClipDistance[1] = -localNdc.x + 1.0;
    gl_ClipDistance[2] =  localNdc.y + 1.0;
    gl_ClipDistance[3] = -localNdc.y + 1.0;

    vec2 poolPages = vec2(vsmConfig.staticPoolPagesX, vsmConfig.staticPoolPagesY);
    vec2 tileHalf = 1.0 / poolPages;
    vec2 tileCenter = (2.0 * (vec2(px, py) + vec2(0.5)) / poolPages) - 1.0;
    vec2 atlasNdc = localNdc * tileHalf + tileCenter;

    // Reverse-Z far plane clear value = 0.0
    gl_Position = vec4(atlasNdc, 0.0, 1.0);
}
