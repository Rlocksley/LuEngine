#version 460
#include "vsm_common.glsl"

layout(location = 0) in vec2 inLocalUV;
layout(location = 1) flat in uint inStaticPhysIdx;

layout(set = 0, binding = 0) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 2) uniform sampler2D vsmStaticAtlas;

void main() {
    if (inStaticPhysIdx == VSM_INVALID_PHYS_PAGE) {
        gl_FragDepth = 0.0;
        return;
    }
    uint sx = inStaticPhysIdx % vsmConfig.staticPoolPagesX;
    uint sy = inStaticPhysIdx / vsmConfig.staticPoolPagesX;
    ivec2 texel = ivec2(
        int(sx * vsmConfig.pageSize) + clamp(int(floor(inLocalUV.x * float(vsmConfig.pageSize))), 0, int(vsmConfig.pageSize) - 1),
        int(sy * vsmConfig.pageSize) + clamp(int(floor(inLocalUV.y * float(vsmConfig.pageSize))), 0, int(vsmConfig.pageSize) - 1)
    );
    gl_FragDepth = texelFetch(vsmStaticAtlas, texel, 0).r;
}
