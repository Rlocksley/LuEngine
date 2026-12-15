#ifndef LOD_COMMON_GLSL
#define LOD_COMMON_GLSL

#define MAX_LOD_LEVELS 4u

#define LOD_CONFIG_FLAG_DEBUG_COLORIZE (1u << 0)
#define LOD_CONFIG_FLAG_CROSS_FADE     (1u << 1)
#define LOD_CONFIG_FLAG_HYSTERESIS     (1u << 2)

#define GEOM_FLAG_LOCKED_LOD0          (1u << 0)
#define GEOM_FLAG_HAS_IMPOSTOR         (1u << 1)

#define MESH_FLAG_NO_LOD               (1u << 4)

struct GeometryLodSlice {
    uint  indexCount;
    uint  firstIndex;
    int   vertexOffset;
    float error;
};

// 96-byte GPU geometry descriptor matching C++ Lu::Core::GeometryInfo.
struct MeshInfo {
    vec4 boundingSphere; // xyz = local center, w = radius
    uint lodCount;
    uint vertexCount;
    uint flags;
    uint _pad0;
    GeometryLodSlice lods[MAX_LOD_LEVELS];
};

// 32-byte GPU LOD configuration matching C++ Lu::Core::LodConfigGpu.
struct LodConfigGpu {
    float pixelErrorThreshold;
    float lodBiasScale;
    float hysteresisRatio;
    float shadowTexelErrorThreshold;
    uint  maxLods;
    uint  flags;
    float crossFadeDuration;
    uint  forcedLod;
};

float computeLodPixelError(
    float objectError,
    float worldScale,
    float distToSurface,
    float nearClip,
    float projY,
    float screenHeight)
{
    float safeDist = max(distToSurface, max(nearClip, 1e-3));
    return (objectError * worldScale * abs(projY) * screenHeight) / (2.0 * safeDist);
}

// Selects the coarsest LOD whose projected screen-space error stays within pixelErrorThreshold,
// with optional hysteresis around prevLod to eliminate boundary flickering.
uint selectCameraLod(
    MeshInfo info,
    float worldScale,
    float distToSurface,
    float nearClip,
    float projY,
    float screenHeight,
    uint prevLod,
    LodConfigGpu cfg)
{
    uint availLods = min(info.lodCount, min(cfg.maxLods, MAX_LOD_LEVELS));
    if (availLods <= 1u || (info.flags & GEOM_FLAG_LOCKED_LOD0) != 0u) {
        return 0u;
    }

    if (cfg.forcedLod != 0xFFFFFFFFu) {
        return min(cfg.forcedLod, availLods - 1u);
    }

    float baseThreshold = max(cfg.pixelErrorThreshold * cfg.lodBiasScale, 1e-4);
    uint clampedPrev = min(prevLod, availLods - 1u);
    float hyst = ((cfg.flags & LOD_CONFIG_FLAG_HYSTERESIS) != 0u) ? clamp(cfg.hysteresisRatio, 0.0, 0.45) : 0.0;

    // Walk from coarsest to finest and pick the coarsest LOD that satisfies the error budget.
    for (int i = int(availLods) - 1; i >= 1; --i) {
        uint lod = uint(i);
        float pxErr = computeLodPixelError(info.lods[lod].error, worldScale, distToSurface, nearClip, projY, screenHeight);

        // Apply hysteresis deadband relative to previous frame's LOD:
        // - Stepping coarser (lod > prevLod) requires error strictly below threshold * (1 - hyst)
        // - Staying at or stepping finer than prevLod allows error up to threshold * (1 + hyst)
        float thresh = baseThreshold;
        if (hyst > 0.0) {
            if (lod > clampedPrev) {
                thresh = baseThreshold * (1.0 - hyst);
            } else {
                thresh = baseThreshold * (1.0 + hyst);
            }
        }

        if (pxErr <= thresh) {
            return lod;
        }
    }
    return 0u;
}

// Selects the coarsest LOD whose world-space geometric error stays within shadowTexelErrorThreshold
// shadow texels (independent of main camera position so static VSM pages stay cached).
uint selectShadowLod(
    MeshInfo info,
    float worldScale,
    float texelWorldSize,
    LodConfigGpu cfg)
{
    uint availLods = min(info.lodCount, min(cfg.maxLods, MAX_LOD_LEVELS));
    if (availLods <= 1u || (info.flags & GEOM_FLAG_LOCKED_LOD0) != 0u || cfg.shadowTexelErrorThreshold <= 0.0) {
        return 0u;
    }

    if (cfg.forcedLod != 0xFFFFFFFFu) {
        return min(cfg.forcedLod, availLods - 1u);
    }

    float maxWorldError = max(texelWorldSize * cfg.shadowTexelErrorThreshold * cfg.lodBiasScale, 1e-5);
    for (int i = int(availLods) - 1; i >= 1; --i) {
        uint lod = uint(i);
        if (info.lods[lod].error * worldScale <= maxWorldError) {
            return lod;
        }
    }
    return 0u;
}

vec3 lodDebugColor(uint lod) {
    if (lod == 0u) return vec3(0.15, 0.85, 0.25); // LOD0 = Green
    if (lod == 1u) return vec3(0.95, 0.85, 0.15); // LOD1 = Yellow
    if (lod == 2u) return vec3(0.98, 0.48, 0.10); // LOD2 = Orange
    return vec3(0.95, 0.15, 0.15);                // LOD3 = Red
}

// ---- Phase 7: Screen-Door Dithered Cross-Fade Helpers ----
// Packing inside VkDrawIndexedIndirectCommand::firstInstance (gl_InstanceIndex):
//   bits  0..21 : meshId (up to 4,194,303)
//   bit   22    : isOutgoing (0 = incoming/normal, 1 = outgoing cross-fade LOD)
//   bits 23..30 : fadeCode (0 = not transitioning / opaque; 1..255 = active fade t = fadeCode/256)
uint lodPackFirstInstance(uint meshId, bool outgoing, uint fadeCode) {
    return (meshId & 0x3FFFFFu)
         | (outgoing ? 0x400000u : 0u)
         | ((fadeCode & 0xFFu) << 23);
}

uint lodUnpackMeshId(uint packedInstance) {
    return packedInstance & 0x3FFFFFu;
}

float lodUnpackSignedFade(uint packedInstance) {
    uint fadeCode = (packedInstance >> 23) & 0xFFu;
    if (fadeCode == 0u) return 1.0; // Not transitioning
    float t = float(fadeCode) / 256.0;
    bool outgoing = ((packedInstance & 0x400000u) != 0u);
    return outgoing ? -t : t;
}

// 4x4 Bayer ordered dither threshold in (0, 1).
float lodBayer4x4(vec2 fragCoord) {
    ivec2 p = ivec2(fragCoord) & 3;
    const float kBayer[16] = float[16](
         0.5 / 16.0,  8.5 / 16.0,  2.5 / 16.0, 10.5 / 16.0,
        12.5 / 16.0,  4.5 / 16.0, 14.5 / 16.0,  6.5 / 16.0,
         3.5 / 16.0, 11.5 / 16.0,  1.5 / 16.0,  9.5 / 16.0,
        15.5 / 16.0,  7.5 / 16.0, 13.5 / 16.0,  5.5 / 16.0
    );
    return kBayer[p.y * 4 + p.x];
}

// Returns true if the fragment should be discarded for complementary screen-door cross-fade.
// signedFade == 1.0 -> fast path (never discards).
// signedFade in (0, 1) -> incoming LOD (keeps pixels where threshold < signedFade).
// signedFade in (-1, 0) -> outgoing LOD (keeps pixels where threshold >= abs(signedFade)).
bool lodShouldDiscardCrossFade(vec2 fragCoord, float signedFade) {
    if (signedFade >= 0.999) return false;
    float threshold = lodBayer4x4(fragCoord);
    if (signedFade > 0.0) {
        return threshold >= signedFade;
    } else {
        return threshold < abs(signedFade);
    }
}

#endif // LOD_COMMON_GLSL
