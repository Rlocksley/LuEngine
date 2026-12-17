// Shared GPU data structures for LuEngine's Unified 2D Shadow Atlas (ShadowStrategy2).
// Mirrors ShadowConfigGpu, ShadowLightData, ShadowView, and ShadowMeshDrawItem in src/core/ShadowPackage.hpp.

#ifndef LU_SHADOW_COMMON_GLSL
#define LU_SHADOW_COMMON_GLSL

const uint SHADOW_INVALID_INDEX = 0xFFFFFFFFu;
const uint SHADOW_LIGHT_POINT = 0u;
const uint SHADOW_LIGHT_SPOT = 1u;
const uint SHADOW_LIGHT_DIRECTIONAL = 2u;

const uint SHADOW_FLAG_VALID = 1u << 0u;
const uint SHADOW_FLAG_STATIC_CACHED = 1u << 1u;

const uint SHADOW_VIEW_FLAG_DISABLE_LOD = 1u << 2u;

const uint MESH_FLAG_CAST_SHADOW = 1u << 0u;
const uint MESH_FLAG_IS_STATIC = 1u << 1u;
const uint MESH_FLAG_ALPHA_TESTED = 1u << 2u;
const uint MESH_FLAG_TWO_SIDED_SHADOW = 1u << 3u;

struct ShadowConfigGpu {
    float atlasWidth;
    float atlasHeight;
    float rcpAtlasWidth;
    float rcpAtlasHeight;
    uint enabled;
    uint tapCount;
    uint debugMode;
    uint activeLightCount;
};

struct ShadowLightData {
    vec4 atlasMulAdd;    // xy = (rectW, rectH) / atlasDim, zw = (rectX, rectY) / atlasDim
    vec4 biasParams;     // x = normalBias, y = depthBias, z = penumbraScale, w = maxShadowDistance
    vec4 cubeDepthRemap; // x = remapA, y = remapB, z = texelWorldSize, w = reserved
    uint matrixOffset;
    uint lightType;
    uint cascadeCount;
    uint flags;
};

struct ShadowView {
    mat4 viewProj;
    vec4 frustumPlanes[6];
    vec4 lightPosAndRange;
    vec4 viewportRect;
    uint lightType;
    uint cascadeOrFace;
    uint lodBiasBits;
    uint flags;
};

struct ShadowMeshDrawItem {
    uint meshId;
    uint viewportIndex;
};

// Computes world-space size of 1 shadow texel for an object in a given ShadowView (for selectShadowLod).
float shadowViewTexelWorldSize(ShadowView sv, vec3 worldCenter, float worldRadius) {
    float pxW = max(sv.viewportRect.z, 1.0);
    float projScale = max(length(vec3(sv.viewProj[0][0], sv.viewProj[1][0], sv.viewProj[2][0])), 1e-5);
    if (sv.lightType == SHADOW_LIGHT_DIRECTIONAL) {
        return (2.0 / projScale) / pxW;
    }
    float dist = max(length(worldCenter - sv.lightPosAndRange.xyz) - worldRadius, 0.25);
    return (2.0 * dist) / (pxW * projScale);
}

#endif // LU_SHADOW_COMMON_GLSL
