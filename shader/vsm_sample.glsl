#ifndef VSM_SAMPLE_GLSL
#define VSM_SAMPLE_GLSL

#include "vsm_common.glsl"

// 16-tap Poisson disk offsets in [-1, 1]^2 for smooth, anti-aliased PCF & SMRT/PCSS filtering
const vec2 VSM_POISSON_16[16] = vec2[](
    vec2(-0.94201624, -0.39906216),
    vec2( 0.94558609, -0.76890725),
    vec2(-0.09418410, -0.92938870),
    vec2( 0.34495938,  0.29387760),
    vec2(-0.91588581,  0.45771432),
    vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543,  0.27676845),
    vec2( 0.97484398,  0.75648379),
    vec2( 0.44323325, -0.97511554),
    vec2( 0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023),
    vec2( 0.79197514,  0.19090188),
    vec2(-0.24188840,  0.99706507),
    vec2(-0.81409955,  0.91437590),
    vec2( 0.19984126,  0.78641367),
    vec2( 0.14383161, -0.14100790)
);

const vec2 VSM_POISSON_4[4] = vec2[](
    vec2(-0.68, -0.32),
    vec2( 0.74, -0.45),
    vec2(-0.25,  0.82),
    vec2( 0.52,  0.65)
);

float vsmInterleavedGradientNoise(vec2 fragCoord) {
    return fract(52.9829189 * fract(dot(fragCoord, vec2(0.06711056, 0.00583715))));
}

bool projectToVsm(
    vec3 worldPos,
    vec3 worldNormal,
    vec3 toLight,
    VsmProjectionData proj,
    out vec2 outUv,
    out float outNdcZ
) {
    // Always bias toward the light hemisphere: on two-sided translucent foliage (leaves, grass)
    // where !gl_FrontFacing flips worldNormal away from the light, pushing along -toLight would
    // shove the sample behind the leaf itself and cause severe self-shadowing & clipmap flicker.
    float rawNDotL = dot(worldNormal, toLight);
    vec3 biasNormal = (rawNDotL < 0.0) ? -worldNormal : worldNormal;
    float nDotL = abs(rawNDotL);
    float slopeScale = clamp(1.0 - nDotL, 0.0, 1.0);
    vec3 biasedPos = worldPos + biasNormal * (proj.shadowParams.w * (1.25 + 2.25 * slopeScale) * max(proj.shadowParams.y, 0.25));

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

// Fetches raw Reverse-Z depth from the physical atlas for a resolved page table entry.
// Returns -1.0 if the page is not resident.
float fetchVsmPhysicalDepth(
    vec2 uv,
    VsmConfigGpu cfg,
    uvec2 ptEntry,
    sampler2D staticAtlas,
    sampler2D dynamicAtlas
) {
    uint dim = cfg.virtualPagesDim;
    vec2 localUV = fract(uv * float(dim));

    bool useDynamic = ((ptEntry.x & VSM_FLAG_HAS_DYNAMIC) != 0u) && ((ptEntry.y & 0xFFFFu) != VSM_INVALID_PHYS_PAGE);
    uint physIdx = useDynamic ? (ptEntry.y & 0xFFFFu) : (ptEntry.x & 0xFFFFu);
    if (physIdx == VSM_INVALID_PHYS_PAGE) {
        return -1.0;
    }

    if (useDynamic) {
        uint px = physIdx % cfg.dynamicPoolPagesX;
        uint py = physIdx / cfg.dynamicPoolPagesX;
        vec2 atlasUV = (vec2(float(px), float(py)) + localUV) / vec2(float(cfg.dynamicPoolPagesX), float(cfg.dynamicPoolPagesY));
        return texture(dynamicAtlas, atlasUV).r;
    } else {
        uint px = physIdx % cfg.staticPoolPagesX;
        uint py = physIdx / cfg.staticPoolPagesX;
        vec2 atlasUV = (vec2(float(px), float(py)) + localUV) / vec2(float(cfg.staticPoolPagesX), float(cfg.staticPoolPagesY));
        return texture(staticAtlas, atlasUV).r;
    }
}

// Scales receiver depth bias for nonlinear Reverse-Z perspective lights (Point/Spot) so distant
// shadows are not erased by a flat NDC offset while keeping directional ortho bias unchanged.
float vsmEffectiveDepthBias(uint lightType, float ndcZ, float baseBias) {
    if (lightType == 2u) return baseBias;
    return min(baseBias, ndcZ * 0.015 + 1e-5);
}

float sampleVsmTap(
    vec2 uv,
    float ndcZ,
    float bias,
    VsmConfigGpu cfg,
    uvec2 ptEntry,
    sampler2D staticAtlas,
    sampler2D dynamicAtlas
) {
    float sampledDepth = fetchVsmPhysicalDepth(uv, cfg, ptEntry, staticAtlas, dynamicAtlas);
    if (sampledDepth < 0.0) return 1.0;
    // Reverse-Z: 1.0 = near, 0.0 = far
    return (ndcZ + bias >= sampledDepth) ? 1.0 : 0.0;
}

#endif
