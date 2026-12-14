#version 460
#include "vsm_common.glsl"

layout(set = 0, binding = 0) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 1) readonly buffer DynamicCopyListBuffer {
    uvec2 dynamicCopyList[]; // x = dynPhysIdx, y = staticPhysIdx
};

layout(location = 0) out vec2 outLocalUV;
layout(location = 1) flat out uint outStaticPhysIdx;

out gl_PerVertex {
    vec4 gl_Position;
    float gl_ClipDistance[4];
};

void main() {
    uvec2 pair = dynamicCopyList[gl_InstanceIndex];
    uint dynPhys = pair.x;
    outStaticPhysIdx = pair.y;

    uint px = dynPhys % vsmConfig.dynamicPoolPagesX;
    uint py = dynPhys / vsmConfig.dynamicPoolPagesX;

    vec2 localNdc = vec2(
        (gl_VertexIndex == 1) ? 3.0 : -1.0,
        (gl_VertexIndex == 2) ? 3.0 : -1.0
    );
    outLocalUV = localNdc * 0.5 + 0.5;

    gl_ClipDistance[0] =  localNdc.x + 1.0;
    gl_ClipDistance[1] = -localNdc.x + 1.0;
    gl_ClipDistance[2] =  localNdc.y + 1.0;
    gl_ClipDistance[3] = -localNdc.y + 1.0;

    vec2 poolPages = vec2(vsmConfig.dynamicPoolPagesX, vsmConfig.dynamicPoolPagesY);
    vec2 tileHalf = 1.0 / poolPages;
    vec2 tileCenter = (2.0 * (vec2(px, py) + vec2(0.5)) / poolPages) - 1.0;
    vec2 atlasNdc = localNdc * tileHalf + tileCenter;

    gl_Position = vec4(atlasNdc, 0.0, 1.0);
}
