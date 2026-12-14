#ifndef VSM_SAMPLE_GLSL
#define VSM_SAMPLE_GLSL

#include "vsm_common.glsl"

// Projects a normal-offset world position into VSM UV + Reverse-Z NDC depth.
// Returns false if outside the virtual map frustum.
bool projectToVsm(
    vec3 worldPos,
    vec3 worldNormal,
    vec3 toLight,
    VsmProjectionData proj,
    out vec2 outUv,
    out float outNdcZ
) {
    float nDotL = clamp(dot(worldNormal, toLight), 0.0, 1.0);
    float slopeScale = clamp(1.0 - nDotL, 0.0, 1.0);
    vec3 biasedPos = worldPos + worldNormal * (proj.shadowParams.w * (1.25 + 2.0 * slopeScale) * max(proj.shadowParams.y, 0.25));

    vec4 clip = proj.viewProj * vec4(biasedPos, 1.0);
    if (clip.w <= 1e-5) {
        outUv = vec2(0.0);
        outNdcZ = 1.0;
        return false;
    }
    vec3 ndc = clip.xyz / clip.w;
    if (ndc.x < -1.0 || ndc.x > 1.0 || ndc.y < -1.0 || ndc.y > 1.0 || ndc.z <= 0.0 || ndc.z >= 1.0) {
        outUv = vec2(0.0);
        outNdcZ = 1.0;
        return false;
    }
    outUv = ndc.xy * 0.5 + 0.5;
    outNdcZ = ndc.z;
    return true;
}

// Evaluates 1-tap VSM shadow visibility (1.0 = lit, 0.0 = shadowed) given a resolved page table entry.
float sampleVsmPhysical(
    vec2 uv,
    float ndcZ,
    VsmConfigGpu cfg,
    VsmProjectionData proj,
    uvec2 ptEntry,
    sampler2D staticAtlas,
    sampler2D dynamicAtlas
) {
    uint dim = cfg.virtualPagesDim;
    vec2 localUV = fract(uv * float(dim));

    bool useDynamic = ((ptEntry.x & VSM_FLAG_HAS_DYNAMIC) != 0u) && ((ptEntry.y & 0xFFFFu) != VSM_INVALID_PHYS_PAGE);
    uint physIdx = useDynamic ? (ptEntry.y & 0xFFFFu) : (ptEntry.x & 0xFFFFu);
    if (physIdx == VSM_INVALID_PHYS_PAGE) {
        return 1.0;
    }

    float sampledDepth = 0.0;
    if (useDynamic) {
        uint px = physIdx % cfg.dynamicPoolPagesX;
        uint py = physIdx / cfg.dynamicPoolPagesX;
        vec2 atlasUV = (vec2(float(px), float(py)) + localUV) / vec2(float(cfg.dynamicPoolPagesX), float(cfg.dynamicPoolPagesY));
        sampledDepth = texture(dynamicAtlas, atlasUV).r;
    } else {
        uint px = physIdx % cfg.staticPoolPagesX;
        uint py = physIdx / cfg.staticPoolPagesX;
        vec2 atlasUV = (vec2(float(px), float(py)) + localUV) / vec2(float(cfg.staticPoolPagesX), float(cfg.staticPoolPagesY));
        sampledDepth = texture(staticAtlas, atlasUV).r;
    }

    // Reverse-Z: 1.0 = near, 0.0 = far
    return (ndcZ + proj.shadowParams.z >= sampledDepth) ? 1.0 : 0.0;
}

#endif
