#version 460
#include "vsm_common.glsl"

layout(location = 0) in vec2 inUv;
layout(location = 0) out vec4 outColor;

layout(push_constant) uniform PushConstants {
    uint debugMode; // 1 = Clipmap Heatmap, 2 = Cache Status, 3 = Page Grid Borders, 4 = Physical Atlas Inspector
} pc;

layout(set = 0, binding = 0) uniform VsmConfigBuffer {
    VsmConfigGpu vsmConfig;
};

layout(set = 0, binding = 1) readonly buffer VsmProjectionBuffer {
    VsmProjectionData projections[];
};

layout(set = 0, binding = 2) readonly buffer VsmPageTableBuffer {
    uvec2 pageTable[];
};

layout(set = 0, binding = 3) uniform sampler2D depthMap;
layout(set = 0, binding = 4) uniform sampler2D vsmStaticAtlas;
layout(set = 0, binding = 5) uniform sampler2D vsmDynamicAtlas;

vec3 clipmapColor(uint level) {
    if (level == 0u) return vec3(1.0, 0.18, 0.18); // Red (finest 12m)
    if (level == 1u) return vec3(1.0, 0.58, 0.12); // Orange (24m)
    if (level == 2u) return vec3(0.95, 0.90, 0.15); // Yellow (48m)
    if (level == 3u) return vec3(0.20, 0.88, 0.30); // Green (96m)
    if (level == 4u) return vec3(0.15, 0.80, 0.95); // Cyan (192m)
    return vec3(0.35, 0.38, 1.0);                   // Blue (384m)
}

void main() {
    if (vsmConfig.enabled == 0u || vsmConfig.activeVsmCount == 0u || pc.debugMode == 0u) {
        discard;
    }

    // Mode 4: Physical Atlas Inspector picture-in-picture in bottom-right corner
    if (pc.debugMode == 4u) {
        // Static Atlas PIP: [0.56..0.77, 0.68..0.97], Dynamic Atlas PIP: [0.78..0.99, 0.68..0.97]
        if (inUv.y >= 0.68 && inUv.y <= 0.97) {
            if (inUv.x >= 0.56 && inUv.x <= 0.77) {
                vec2 pipUv = vec2((inUv.x - 0.56) / 0.21, (inUv.y - 0.68) / 0.29);
                float d = texture(vsmStaticAtlas, pipUv).r;
                vec3 col = mix(vec3(0.02, 0.05, 0.08), vec3(0.15, 0.95, 0.45), pow(clamp(d * 1.8, 0.0, 1.0), 0.6));
                outColor = vec4(col, 0.92);
                return;
            }
            if (inUv.x >= 0.78 && inUv.x <= 0.99) {
                vec2 pipUv = vec2((inUv.x - 0.78) / 0.21, (inUv.y - 0.68) / 0.29);
                float d = texture(vsmDynamicAtlas, pipUv).r;
                vec3 col = mix(vec3(0.08, 0.02, 0.02), vec3(1.0, 0.45, 0.15), pow(clamp(d * 1.8, 0.0, 1.0), 0.6));
                outColor = vec4(col, 0.92);
                return;
            }
        }
        discard;
    }

    float depth = texture(depthMap, inUv).r;
    if (depth >= 1.0) discard;

    vec2 ndc = inUv * 2.0 - 1.0;
    vec4 worldH = vsmConfig.invCameraViewProj * vec4(ndc, depth, 1.0);
    if (abs(worldH.w) < 1e-6) discard;
    vec3 worldPos = worldH.xyz / worldH.w;

    // Find the finest covering directional clipmap (type == 2)
    uint dim = vsmConfig.virtualPagesDim;
    uint foundVsm = 0xFFFFFFFFu;
    uint foundLevel = 0u;
    vec2 foundUv = vec2(0.0);

    for (uint v = 0u; v < vsmConfig.activeVsmCount; ++v) {
        VsmProjectionData p = projections[v];
        if (p.meta.y != 2u) continue;
        vec4 clip = p.viewProj * vec4(worldPos, 1.0);
        if (clip.w <= 1e-5) continue;
        vec3 lNdc = clip.xyz / clip.w;
        if (abs(lNdc.x) <= 0.96 && abs(lNdc.y) <= 0.96 && lNdc.z > 0.0 && lNdc.z < 1.0) {
            foundVsm = v;
            foundLevel = uint(p.scrollDelta.z);
            foundUv = lNdc.xy * 0.5 + 0.5;
            break;
        }
    }

    if (foundVsm == 0xFFFFFFFFu) discard;

    VsmProjectionData proj = projections[foundVsm];
    uvec2 vPage = min(uvec2(foundUv * float(dim)), uvec2(dim - 1u));
    uvec2 tPage = vsmToroidalPage(vPage, proj.pageOffsetFlags.xy, dim);
    uvec2 pt = pageTable[proj.meta.z + tPage.y * dim + tPage.x];

    if (pc.debugMode == 1u) {
        // Clipmap Level Heatmap
        outColor = vec4(clipmapColor(foundLevel), 0.35);
        return;
    } else if (pc.debugMode == 2u) {
        // Cache Status: Green = Static Cache Hit, Yellow = Newly Rasterized Static, Red = Dynamic Overlay, Magenta = Miss
        bool hasDyn = ((pt.x & VSM_FLAG_HAS_DYNAMIC) != 0u) && ((pt.y & 0xFFFFu) != VSM_INVALID_PHYS_PAGE);
        bool hasStatic = (pt.x & 0xFFFFu) != VSM_INVALID_PHYS_PAGE;
        bool dirtyStatic = (pt.x & VSM_FLAG_STATIC_DIRTY) != 0u;
        vec3 col = vec3(0.95, 0.1, 0.95); // Magenta = unallocated
        if (hasDyn) col = vec3(1.0, 0.2, 0.15);        // Red = Dynamic / Skeleton / Foliage overlay
        else if (dirtyStatic) col = vec3(1.0, 0.9, 0.15); // Yellow = Newly rasterized static page
        else if (hasStatic) col = vec3(0.15, 0.92, 0.30); // Green = Static cache hit (0 draws!)
        outColor = vec4(col, 0.38);
        return;
    } else if (pc.debugMode == 3u) {
        // Virtual 128x128 Page Grid Borders in World Space
        vec2 localUv = fract(foundUv * float(dim));
        float edge = min(min(localUv.x, 1.0 - localUv.x), min(localUv.y, 1.0 - localUv.y));
        if (edge < 0.025) {
            outColor = vec4(clipmapColor(foundLevel), 0.85);
            return;
        }
        discard;
    }

    discard;
}
